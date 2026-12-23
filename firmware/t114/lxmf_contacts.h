#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <stdint.h>
#include "contacts.h"

// Contacts between Reticulum and the ring log (11 Dec 2026). Shared by the firmware
// (rns_node.cpp) and the host test (host/rns_pipe_node.cpp); no Arduino.
namespace reticulim {
// Called by the LXMF code after a verified exchange with an lxmf.delivery destination:
// a message from it with a checked signature (lxmf_service.cpp) or its proof of one of
// ours (lxmf_send.cpp). Runs in the RNS task.
using Seen = void (*)(const uint8_t destination[16]);

// The contact as Reticulum knows it now: public key and announce data of destination,
// last = now (0 if the clock is not set). False if its identity is not known or it is not
// that identity's lxmf.delivery.
bool contactFromKnown(const uint8_t destination[16], uint32_t now, ContactInfo& out);

// Hands a saved contact back to Reticulum (Identity::remember), so the node can send to
// it and check its signatures before it announces again. False if the record does not
// fit (key not that destination's lxmf.delivery).
bool contactRemember(const ContactInfo& contact);
}
