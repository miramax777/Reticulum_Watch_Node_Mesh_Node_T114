#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <stdint.h>
#include <string.h>
#include "blocklist.h"
#include "inbox.h"
#include "lxmf_message.h"
#include "store.h"
#include "telemetry.h"

// Incoming LXMF messages for the node's lxmf.delivery destination (step 3c), shared by
// the firmware (rns_node.cpp) and the host test (host/rns_lxmf.cpp). Arduino-free.
namespace reticulim {
// InboxPut (inbox.h) stores the message with its whole content.
struct LxmfReceived {
    bool parsed = false;
    bool sourceKnown = false;  // the sender's identity is known from its announce
    bool verified = false;     // signature checked
    Result stored = Result::Invalid;
    bool proved = false;       // delivery proof sent
    bool link = false;         // came over a link (DIRECT), else one packet (OPPORTUNISTIC)
    bool blocked = false;      // the sender is on the blocklist: dropped, nothing checked
    uint8_t hash[32] = {};     // LXMF message hash (message id)
    uint8_t source[16] = {};
    uint32_t timestamp = 0;
    size_t contentSize = 0;    // bytes of the text
    // 20 Dec 2026: FIELD_TELEMETRY with a location (Sideband, a beacon): position holds it.
    bool hasPosition = false;
    Position position;
    // No title, no text, only fields (telemetry, a request): not put into the inbox (the
    // watch would show an empty message; Sideband keeps such messages silent too), proved
    // like a stored one.
    bool fieldsOnly = false;
    bool telemetryRequest = false; // FIELD_COMMANDS with TELEMETRY_REQUEST (not answered)
    // Console preview (inboxRecord, lxmf_message.h): time, flags, the first 187 bytes of
    // the text; InboxTruncated there means only the preview is cut.
    uint8_t record[MaxBody] = {};
    size_t recordSize = 0;
};

// Handles one packet for lxmf.delivery: data as the packet callback passes it (decrypted).
// As LXMRouter (lxmf_delivery): a message with an invalid signature is dropped; one from
// an unknown source is kept, marked unverified. Unlike LXMRouter, which proves every
// packet first, the proof goes out only once the record is stored (new or already
// there), so a sender keeps retrying while the inbox is full or the write failed.
// A message of fields only (fieldsOnly) is proved without a record.
// blocked (optional): a sender it returns true for is dropped before the signature check
// and the store, and gets no proof: to it the node stays silent (the user's choice, 13 Dec
// 2026; it may send again, at its own cost).
LxmfReceived lxmfReceive(const RNS::Bytes& data, const RNS::Packet& packet, InboxPut put,
                         Blocked blocked = nullptr);

// The same for a complete packed message (with the destination hash) without a packet to
// prove: a link resource (its transfer proof is the delivery confirmation). via: ViaPacket,
// ViaLink, ViaResource (inbox.h); rssi/snr NaN when unknown.
LxmfReceived lxmfAccept(const RNS::Bytes& packed, uint8_t via, float rssi, float snr, InboxPut put,
                        Blocked blocked = nullptr);

// One console line (without prefix) for a received message: via is "packet", "link" or
// "resource"; rssi/snr NaN when unknown. out needs about 420 bytes for the longest line.
void lxmfDescribe(const LxmfReceived& r, const char* via, float rssi, float snr, char* out, size_t cap);

// NaN test on the bits. The Heltec platform compiles with -Ofast (-ffast-math), which lets
// GCC fold isnan() to false: a resource then printed "rssi=0.0 snr=0.0" (27 Nov).
inline bool notANumber(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return (bits & 0x7f800000u) == 0x7f800000u && (bits & 0x007fffffu);
}
}
