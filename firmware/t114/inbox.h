#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ring.h"
#include "store.h"

// Received LXMF messages on the ring log (30 Nov 2026): the whole text, up to
// InboxMaxContent bytes, instead of the 187 bytes of the former inbox Store.
// Arduino-free; host tests: console_test.cpp, and test-host.sh --rns (rns_lxmf,
// rns_pipe_node against Python LXMF).
//
// Message record (ring::Message): id (16) | source (16) | Unix time (4, LE) | flags (1) |
// RSSI dBm (1, signed) | SNR in quarter dB (1, signed) | via (1) | content (UTF-8).
namespace reticulim {
constexpr uint8_t ViaPacket = 0, ViaLink = 1, ViaResource = 2;
constexpr int8_t SignalUnknown = -128;
constexpr uint32_t InboxFields = 40;
constexpr uint32_t InboxMaxContent = ring::MaxPayload - InboxFields; // 4024 bytes

// One received message as lxmf_receive.cpp hands it over; pointers stay valid during the
// call only.
struct InboxEntry {
    const uint8_t* id = nullptr;     // 16: first bytes of the LXMF message hash
    const uint8_t* source = nullptr; // 16: the sender's lxmf.delivery hash
    uint32_t time = 0;               // Unix seconds from the message
    uint8_t flags = 0;               // InboxVerified, InboxTitle, InboxUnknownSource (lxmf_message.h)
    int8_t rssi = SignalUnknown;     // dBm
    int8_t snr = SignalUnknown;      // quarter dB
    uint8_t via = ViaPacket;
    const uint8_t* content = nullptr;
    size_t size = 0;
};
// Stores one message: node.cpp puts it into the Inbox under its lock.
using InboxPut = Result (*)(const InboxEntry& entry);

struct InboxMessage {
    RecordRef ref; // valid until the next write to the ring
    uint8_t id[16] = {}, source[16] = {};
    uint32_t time = 0;
    uint8_t flags = 0;
    int8_t rssi = SignalUnknown, snr = SignalUnknown;
    uint8_t via = ViaPacket;
    uint32_t size = 0; // content bytes
};

class Inbox {
public:
    explicit Inbox(Ring& ring) : ring_(ring) {}
    bool ready() const { return ring_.ready(); }
    // Stored, Duplicate (same id already there), Invalid, Io (flash). Content beyond
    // InboxMaxContent is cut on a character boundary and flagged InboxTruncated.
    Result put(const InboxEntry& entry);
    unsigned count();
    bool oldest(InboxMessage& out); // first arrived
    // Up to max messages in order of arrival after skipping skip of them; returns how many.
    unsigned list(unsigned skip, InboxMessage* out, unsigned max);
    bool find(const uint8_t id[16], InboxMessage& out);
    bool content(const InboxMessage& m, uint32_t offset, uint8_t* out, uint32_t size);
    // Forgotten, Missing, Io.
    Result remove(const uint8_t id[16]);
    // Every message (DONE ALL); returns how many went, -1 on a flash error.
    int clear();

private:
    bool load(const RecordRef& r, InboxMessage& out);
    Ring& ring_;
};
}
