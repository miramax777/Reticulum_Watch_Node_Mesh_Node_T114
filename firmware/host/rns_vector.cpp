// The public fixture of address_vector.cpp, through microReticulum (native build) with the
// key prepared exactly as the firmware does it (reticulumPrivateKey, rns_node.cpp), and the
// same start-up sequence as the RNS task: Reticulum, start(), Identity, the lxmf.delivery
// Destination, then a few loop() rounds, with a no-op filesystem and no interfaces.
#include "../t114/address.h"
#include <microReticulum.h>
#include <microStore/Adapters/NoopFileSystem.h>
#include <cstdio>

int main() {
    uint8_t fixture[64], key[64];
    for (unsigned i = 0; i < 64; ++i) fixture[i] = static_cast<uint8_t>(i);
    reticulumPrivateKey(fixture, key);
    // Same as rns_node.cpp: Transport::start needs a registered filesystem; a no-op one
    // keeps it from aborting (ephemeral transport identity, nothing stored).
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    try {
        RNS::Reticulum reticulum;
        reticulum.start();
        RNS::Identity node(false);
        if (!node.load_private_key(RNS::Bytes(key, sizeof(key)))) return 1;
        RNS::Destination delivery(node, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        if (delivery.hash() != RNS::Destination::hash(node, "lxmf", "delivery")) return 2;
        for (int i = 0; i < 50; ++i) reticulum.loop();
        printf("%s %s\n", node.hash().toHex().c_str(), delivery.hash().toHex().c_str());
    } catch (const std::exception& e) {
        fprintf(stderr, "exception: %s\n", e.what());
        return 3;
    }
}
