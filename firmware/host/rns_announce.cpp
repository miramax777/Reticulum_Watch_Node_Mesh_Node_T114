// Announce interoperability of the firmware's Reticulum setup with Python RNS (step 3b),
// natively built microReticulum, checked by host/check_announce.py:
//   rns_announce emit     prints the node's lxmf.delivery announce (fixture key bytes(range(64)),
//                         prepared as rns_node.cpp does, app data from lxmfAnnounceData) as hex
//   rns_announce receive  reads announce packets as hex lines on stdin, passes them in through
//                         an interface as the LoRa interface does, and prints one line per
//                         announce handler call: HEARD <destination> <aspect> <name or ->
//   rns_announce path     with the default app data set as rns_node.cpp does, reads raw packets
//                         (path requests) on stdin and prints every packet the node sends as
//                         OUT <hex> (the path response announce)
#include "../t114/address.h"
#include "../t114/lxmf_data.h"
#include "../t114/rns_node.h"
#include <microReticulum.h>
#include <microStore/Adapters/NoopFileSystem.h>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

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
        if (print) printf("OUT %s\n", data.toHex().c_str());
        handle_outgoing(data);
        return true;
    }

public:
    bool print = false;
};

// Same classification and name rule as AnnounceReport in rns_node.cpp.
class Printer : public RNS::AnnounceHandler {
public:
    Printer() : RNS::AnnounceHandler(nullptr) {}
    void received_announce(const RNS::Bytes& destination, const RNS::Identity& identity,
                           const RNS::Bytes& appData) override {
        static const char* const names[] = {"lxmf.delivery", "lxmf.propagation", "nomadnetwork.node"};
        const char* aspect = identity ? "other" : "unknown";
        for (const char* name : names)
            if (identity && destination == RNS::Destination::hash_from_name_and_identity(name, identity))
                aspect = name;
        char name[33] = "-";
        if (!strcmp(aspect, "lxmf.delivery") && appData &&
            !reticulim::lxmfDisplayName(appData.data(), appData.size(), name, sizeof(name)))
            strcpy(name, "-");
        printf("HEARD %s %s %s\n", destination.toHex().c_str(), aspect, name);
    }
};

bool nodeIdentity(RNS::Identity& identity) {
    uint8_t fixture[64], key[64];
    for (unsigned i = 0; i < 64; ++i) fixture[i] = static_cast<uint8_t>(i);
    reticulumPrivateKey(fixture, key);
    return identity.load_private_key(RNS::Bytes(key, sizeof(key)));
}
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode != "emit" && mode != "receive" && mode != "path") {
        fprintf(stderr, "usage: rns_announce emit|receive|path\n");
        return 64;
    }
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    try {
        RNS::Interface test(new TestInterface());
        test.mode(RNS::Type::Interface::MODE_FULL);
        RNS::Transport::register_interface(test);
        test.start();
        RNS::Reticulum reticulum;
        reticulum.start();
        RNS::Identity node(false);
        if (!nodeIdentity(node)) return 1;
        RNS::Destination delivery(node, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        if (mode == "emit") {
            uint8_t data[64];
            const size_t size = reticulim::lxmfAnnounceData(reticulim::NodeDisplayName, data, sizeof(data));
            RNS::Packet packet = delivery.announce(RNS::Bytes(data, size), false, {RNS::Type::NONE}, {}, false);
            packet.pack();
            printf("%s\n", packet.raw().toHex().c_str());
            return 0;
        }
        if (mode == "path") {
            uint8_t data[64];
            const size_t size = reticulim::lxmfAnnounceData(reticulim::NodeDisplayName, data, sizeof(data));
            delivery.set_default_app_data(RNS::Bytes(data, size));
            static_cast<TestInterface*>(test.get())->print = true;
        } else {
            RNS::Transport::register_announce_handler(RNS::HAnnounceHandler(new Printer()));
        }
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.empty()) continue;
            RNS::Bytes raw;
            raw.assignHex(line.c_str());
            static_cast<TestInterface*>(test.get())->inject(raw);
            for (int i = 0; i < 5; ++i) reticulum.loop();
        }
        fflush(stdout);
    } catch (const std::exception& e) {
        fprintf(stderr, "exception: %s\n", e.what());
        return 3;
    }
}
