#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <stdint.h>
#include "blocklist.h"
#include "inbox.h"
#include "lxmf_contacts.h"
#include "store.h"
#include "telemetry.h"

// The node's lxmf.delivery service (step 3c), shared by the firmware (rns_node.cpp) and
// the host tests (host/rns_lxmf.cpp, host/rns_pipe_node.cpp); no Arduino.
// - OPPORTUNISTIC: one encrypted packet to the destination (lxmf_receive.cpp).
// - DIRECT, as LXMF sends by default (Sideband, NomadNet): the sender opens a link and
//   sends the message as one link packet, or as a resource when it is too long for one
//   (LXMRouter.delivery_link_established). Resources are accepted up to ResourceMax bytes,
//   uncompressed only: microReticulum has no bz2. LXMF 1.3.1 does not compress for a
//   recipient whose announce lists no compression support, and the node's announce lists
//   none ([name, nil, [], nil]).
// - Path requests are answered with the announce, so the default app data keeps the
//   display name in those path responses.
namespace reticulim {
constexpr size_t ResourceMax = 4096; // biggest message accepted over a link, in bytes

using Note = void (*)(const char* text); // one console line per event

// Installs the callbacks on delivery. Call once, from the RNS task. seen (optional) gets
// the source of every message whose signature was checked and that is in the inbox.
void lxmfServe(RNS::Destination& delivery, const char* displayName, InboxPut put, Note note,
               Seen seen = nullptr, Blocked blocked = nullptr);
// A new display name for path responses (the default app data); RNS task.
void lxmfSetDisplayName(RNS::Destination& delivery, const char* displayName);
// Path requests for unknown senders, due 3 s, 20 s and 60 s after their message (see
// lxmf_service.cpp). Call often from the RNS task.
void lxmfServicePoll();
uint32_t lxmfReceivedCount(); // messages stored (new ones) since start

// 20 Dec 2026: gets every position received (FIELD_TELEMETRY with a location), with or
// without text, from a sender whose signature checked or whose key is not known yet
// (verified false). RNS task.
using PositionSink = void (*)(const uint8_t source[16], const Position& position, bool verified);
void lxmfOnPosition(PositionSink sink);
}
