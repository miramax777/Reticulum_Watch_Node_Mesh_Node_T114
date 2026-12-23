#pragma once
#include <stddef.h>
#include <stdint.h>

// LXMF messages (LXMF 1.3.1, LXMessage.pack / unpack_from_bytes), Arduino-free.
// Host tests: host/lxmf_test.cpp, and test-host.sh --rns against Python LXMF.
//
// Packed message: destination hash (16) | source hash (16) | Ed25519 signature (64) |
// msgpack payload [timestamp, title, content, fields] or, with a stamp, 5 elements.
// message hash = SHA-256(destination | source | payload without the stamp), and the
// signature covers destination | source | payload without the stamp | message hash.
// Without the stamp means the 4-element array: LXMF re-packs payload[:4]; for an encoder
// as canonical as Python's umsgpack these are the original bytes of the first four
// elements behind a 0x94 header, which is what lxmfHashedPart() produces.
// An opportunistic message travels as one Reticulum packet to the destination and leaves
// out the destination hash (the packet's destination); a link packet carries all of it.
namespace reticulim {
constexpr size_t LxmfHashSize = 16;      // destination and source hashes
constexpr size_t LxmfSignatureSize = 64;
constexpr size_t LxmfHeaderSize = 2 * LxmfHashSize + LxmfSignatureSize;

struct LxmfView {
    const uint8_t* destination = nullptr;
    const uint8_t* source = nullptr;
    const uint8_t* signature = nullptr;
    const uint8_t* payload = nullptr; // msgpack array as received
    size_t payloadSize = 0;
    size_t fourElements = 0;          // payload bytes up to the end of the 4th element
    bool stamped = false;             // a 5th element (stamp) follows
    double timestamp = 0;             // Unix seconds (float64 in Python)
    const uint8_t* title = nullptr;
    size_t titleSize = 0;
    const uint8_t* content = nullptr;
    size_t contentSize = 0;
    const uint8_t* fields = nullptr;  // the msgpack fields map as received (20 Dec 2026)
    size_t fieldsSize = 0;
};

// Parses a packed message (with the destination hash). Pointers refer into packed.
bool lxmfParse(const uint8_t* packed, size_t size, LxmfView& out);

// Writes the hashed part (destination | source | 4-element payload) into out, returns
// its size or 0 if out is too small. message hash = SHA-256 of it.
size_t lxmfHashedPart(const LxmfView& view, uint8_t* out, size_t cap);

// Payload of an outgoing message as LXMF packs it (umsgpack): [timestamp as float64,
// empty title (bin), content (bin), fields]. fields: an already packed msgpack map, {}
// without it (telemetry.h makes the one for a position). Returns its size, 0 if out is
// too small.
size_t lxmfPayload(double timestamp, const uint8_t* content, size_t size, uint8_t* out, size_t cap,
                   const uint8_t* fields = nullptr, size_t fieldsSize = 0);

// Skips one msgpack object at data[0..size), returns its encoded size or 0 if it is
// malformed, truncated or nested deeper than 8 levels.
size_t msgpackSkip(const uint8_t* data, size_t size);

// Inbox record body (Store::MaxBody = 192 bytes): Unix time (4, big-endian), flags (1),
// then the content, cut to the rest of the space.
constexpr uint8_t InboxVerified = 0x01;   // signature checked against the known source
constexpr uint8_t InboxTruncated = 0x02;  // content longer than the record
constexpr uint8_t InboxTitle = 0x04;      // the message had a title (not stored)
constexpr uint8_t InboxUnknownSource = 0x08; // source never announced: not verified
constexpr size_t InboxHeader = 5;
size_t inboxRecord(const LxmfView& view, uint8_t flags, uint8_t* out, size_t cap);
}
