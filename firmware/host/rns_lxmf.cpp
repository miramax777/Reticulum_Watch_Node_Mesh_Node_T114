// LXMF reception of the firmware (t114/lxmf_receive.cpp) on natively built microReticulum,
// checked by host/check_lxmf.py against Python RNS/LXMF (step 3c). Reads raw Reticulum
// packets as "IN <hex>" lines on stdin and passes them in through an interface, as the
// LoRa interface does. Prints one line per delivery packet:
//   LXMF <hash> src=<source> parsed=. known=. verified=. stored=<result> proved=. record=<hex>
//        stored_size=<content bytes in the inbox> stored_flags=<hex>
// (record = the console preview) and one line per packet the node sends: OUT <hex>
// (delivery proofs). The node is the public fixture bytes(range(64)); the inbox is the
// firmware's Inbox on the ring log, on the host NOR model.
#include "../t114/address.h"
#include "../t114/lxmf_receive.h"
#include "ring_nor.h"
#include <microStore/Adapters/NoopFileSystem.h>
#include <cstdio>
#include <iostream>
#include <string>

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

RingNor flash(13);
Ring ringLog(flash);
Inbox inbox(ringLog);

Result put(const InboxEntry& entry) { return inbox.put(entry); }

const char* resultName(Result r) {
    switch (r) {
    case Result::Stored: return "stored";
    case Result::Duplicate: return "duplicate";
    case Result::Full: return "full";
    case Result::Conflict: return "conflict";
    case Result::Io: return "io";
    default: return "invalid";
    }
}

void onPacket(const RNS::Bytes& data, const RNS::Packet& packet) {
    const LxmfReceived r = lxmfReceive(data, packet, put);
    InboxMessage m;
    const bool kept = inbox.find(r.hash, m);
    printf("LXMF %s src=%s parsed=%d known=%d verified=%d stored=%s proved=%d record=%s stored_size=%d stored_flags=%02x\n",
           RNS::Bytes(r.hash, sizeof(r.hash)).toHex().c_str(),
           RNS::Bytes(r.source, sizeof(r.source)).toHex().c_str(), r.parsed, r.sourceKnown,
           r.verified, r.parsed ? resultName(r.stored) : "-", r.proved,
           RNS::Bytes(r.record, r.recordSize).toHex().c_str(), kept ? static_cast<int>(m.size) : -1,
           kept ? m.flags : 0);
}
}

int main() {
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    if (!ringLog.mount()) return 1;
    try {
        RNS::Interface test(new TestInterface());
        test.mode(RNS::Type::Interface::MODE_FULL);
        RNS::Transport::register_interface(test);
        test.start();
        RNS::Reticulum reticulum;
        reticulum.start();
        uint8_t fixture[64], key[64];
        for (unsigned i = 0; i < 64; ++i) fixture[i] = static_cast<uint8_t>(i);
        reticulumPrivateKey(fixture, key);
        RNS::Identity node(false);
        if (!node.load_private_key(RNS::Bytes(key, sizeof(key)))) return 2;
        RNS::Destination delivery(node, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        delivery.set_packet_callback(onPacket);
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.compare(0, 3, "IN ")) continue;
            RNS::Bytes raw;
            raw.assignHex(line.c_str() + 3);
            static_cast<TestInterface*>(test.get())->inject(raw);
            for (int i = 0; i < 5; ++i) reticulum.loop();
            fflush(stdout);
        }
        printf("INBOX %u\n", inbox.count());
    } catch (const std::exception& e) {
        fprintf(stderr, "exception: %s\n", e.what());
        return 3;
    }
}
