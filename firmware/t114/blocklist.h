#pragma once
#include <stdint.h>
#include "ring.h"
#include "store.h"

// Blocked senders (13 Dec 2026): lxmf.delivery destinations whose messages the node drops
// as soon as it has read the sender from them, before the signature check, the flash write,
// the contact, the LED and the screen. Record ring::Block: destination (16) | Unix time of
// blocking (4, LE). Arduino- and Reticulum-free; host test: host/console_test.cpp.
namespace reticulim {
constexpr unsigned BlockMax = 64;

class Blocklist {
public:
    explicit Blocklist(Ring& ring) : ring_(ring) {}
    bool ready() const { return ring_.ready(); }
    // Stored, Duplicate (already blocked), Full (BlockMax), Io.
    Result add(const uint8_t hash[16], uint32_t now);
    Result remove(const uint8_t hash[16]); // Forgotten, Missing, Io
    bool contains(const uint8_t hash[16]);
    unsigned count();
    // Hashes in log order after skipping skip.
    unsigned list(unsigned skip, uint8_t (*hashes)[16], unsigned max);

private:
    Ring& ring_;
};

// For the RNS task: true if messages from this sender are to be dropped.
using Blocked = bool (*)(const uint8_t source[16]);
}
