// LXMF sending of the firmware (t114/lxmf_send.cpp) on natively built microReticulum,
// driven line by line by host/check_send.py (step 3c). The node is the public fixture
// bytes(range(64)); the queue is the firmware's Store on the host NOR model. Commands:
//   IN <hex>              a raw packet arrives (announce, proof)
//   PUT <id> <dest> <hex> queue a message (as the console command)
//   PUTLOC <id> <dest> <hex> queue a position record (Position + text, kind 1)
//   PUTTEL <id> <dest> <hex> queue a telemetry record (length, telemetry, text: kind 2)
//   POLL <ms> <0|1>       LxmfSender::poll(now, clock known), then a few loop() rounds
//   WAIT <ms>             run Reticulum for that long in real time (receipt timeouts)
//   GET <id>              STATE queued|delivered|cancelled|missing
//   BEACON <telemetry hex> <dest>[,<dest>...]  a beacon pulse (BeaconSender::start)
//   BPOLL <ms> <0|1>      BeaconSender::poll, then a few loop() rounds
// Output: OUT <hex> per sent packet, NOTE <text> per sender event, READY after each command.
#include "../t114/address.h"
#include "../t114/lxmf_send.h"
#include "nor.h"
#include <microStore/Adapters/NoopFileSystem.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

using namespace reticulim;

namespace {
class TestInterface : public RNS::InterfaceImpl {
public:
    TestInterface() : RNS::InterfaceImpl("Test") {
        _IN = true;
        _OUT = true;
        _bitrate = 5468;
        _HW_MTU = 508;
        _online = true;
    }
    void inject(const RNS::Bytes& raw) { handle_incoming(raw); }

protected:
    bool send_outgoing(const RNS::Bytes& data) override {
        printf("OUT %s\n", data.toHex().c_str());
        handle_outgoing(data);
        return true;
    }
};

Nor flash;
Store queue(flash);

bool key(uint8_t k[64]) {
    for (unsigned i = 0; i < 64; ++i) k[i] = static_cast<uint8_t>(0x40 + i);
    return true;
}

bool pending(unsigned index, Message& out) {
    const Message* m = queue.pending(index);
    if (!m) return false;
    out = *m;
    return true;
}
Result delivered(const uint8_t id[16]) { return queue.markDelivered(id); }
Result expired(const uint8_t id[16]) { return queue.cancel(id); }
void note(const char* text) { printf("NOTE %s\n", text); }

bool decode(const std::string& s, uint8_t* out, size_t size) {
    if (s.size() != 2 * size) return false;
    for (size_t i = 0; i < size; ++i) out[i] = static_cast<uint8_t>(std::stoi(s.substr(2 * i, 2), nullptr, 16));
    return true;
}
}

int main() {
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    if (!queue.open(key)) return 1;
    try {
        RNS::Interface test(new TestInterface());
        test.mode(RNS::Type::Interface::MODE_FULL);
        RNS::Transport::register_interface(test);
        test.start();
        RNS::Reticulum reticulum;
        reticulum.start();
        uint8_t fixture[64], k[64];
        for (unsigned i = 0; i < 64; ++i) fixture[i] = static_cast<uint8_t>(i);
        reticulumPrivateKey(fixture, k);
        RNS::Identity node(false);
        if (!node.load_private_key(RNS::Bytes(k, sizeof(k)))) return 2;
        RNS::Destination delivery(node, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        SenderTiming timing;
        timing.receiptTimeoutS = 1;
        timing.firstRetryMs = 1000;
        timing.pathRequestMs = 1000;
        LxmfSender sender(node, delivery, Outbox{pending, delivered, expired}, note, timing);
        BeaconTiming beaconTiming;
        beaconTiming.receiptTimeoutS = 1;
        beaconTiming.gapMs = 1000;
        BeaconSender beacon(node, delivery, note, beaconTiming);
        auto loop = [&](int rounds) { for (int i = 0; i < rounds; ++i) reticulum.loop(); };
        printf("READY\n");
        fflush(stdout);
        std::string line;
        while (std::getline(std::cin, line)) {
            const size_t space = line.find(' ');
            const std::string command = line.substr(0, space);
            const std::string rest = space == std::string::npos ? "" : line.substr(space + 1);
            if (command == "IN") {
                RNS::Bytes raw;
                raw.assignHex(rest.c_str());
                static_cast<TestInterface*>(test.get())->inject(raw);
                loop(5);
            } else if (command == "PUT" || command == "PUTLOC" || command == "PUTTEL" || command == "PUTFIELDS") {
                uint8_t id[16], dest[16], body[MaxBody];
                const std::string idHex = rest.substr(0, 32), destHex = rest.substr(33, 32), bodyHex = rest.substr(66);
                const size_t size = bodyHex.size() / 2;
                const bool ok = decode(idHex, id, 16) && decode(destHex, dest, 16) && size <= MaxBody &&
                                decode(bodyHex, body, size);
                const uint8_t kind = command == "PUT" ? MessageText : command == "PUTLOC" ? MessageLocation
                                   : command == "PUTTEL" ? MessageTelemetry : MessageFields;
                printf("PUT %s\n", ok ? describe(queue.put(id, dest, body, size, kind)) : "bad");
            } else if (command == "POLL") {
                const size_t sep = rest.find(' ');
                sender.poll(static_cast<uint32_t>(std::stoul(rest.substr(0, sep))), rest.substr(sep + 1) == "1");
                loop(5);
            } else if (command == "WAIT") {
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::stoi(rest));
                while (std::chrono::steady_clock::now() < end) {
                    loop(1);
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            } else if (command == "BEACON") {
                const size_t sep = rest.find(' ');
                const std::string blobHex = rest.substr(0, sep), list = rest.substr(sep + 1);
                uint8_t blob[BeaconTelemetryMax], to[BeaconRecipientsMax][16];
                unsigned count = 0;
                const size_t size = blobHex.size() / 2;
                bool ok = size <= sizeof(blob) && decode(blobHex, blob, size);
                for (size_t at = 0; ok && at < list.size() && count < BeaconRecipientsMax; at += 33)
                    ok = decode(list.substr(at, 32), to[count++], 16);
                if (ok) beacon.start(blob, size, to, count);
                printf("BEACON %s %u\n", ok ? "started" : "bad", count);
            } else if (command == "BPOLL") {
                const size_t sep = rest.find(' ');
                beacon.poll(static_cast<uint32_t>(std::stoul(rest.substr(0, sep))), rest.substr(sep + 1) == "1");
                loop(5);
            } else if (command == "GET") {
                uint8_t id[16];
                const Message* m = decode(rest, id, 16) ? queue.find(id) : nullptr;
                printf("STATE %s\n", !m ? "missing" : m->delivered ? "delivered" : m->cancelled ? "cancelled" : "queued");
            }
            printf("READY\n");
            fflush(stdout);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "exception: %s\n", e.what());
        return 3;
    }
}
