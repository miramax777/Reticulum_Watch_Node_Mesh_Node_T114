#pragma once
#include <stddef.h>
#include <stdint.h>

// LXMF announce data (LXMF 1.3.1, LXMRouter.get_announce_app_data and
// LXMF.display_name_from_app_data). Arduino-free; host test: host/radio_test.cpp, and
// test-host.sh --rns compares the bytes with Python.
namespace reticulim {
// msgpack [display_name (bin), stamp_cost, supported_functionality, stamp_cost] for an
// lxmf.delivery announce. The node has no stamp cost and no LXMF compression (the
// receiver reads an empty functionality list as "no compression"): [name, nil, [], nil].
// Returns the size, or 0 if the name is longer than 255 bytes or out is too small.
size_t lxmfAnnounceData(const char* name, uint8_t* out, size_t cap);

// Size of announce app_data without the extension payload that Python RNS 1.6 appends to
// every announce (Destination._announce with STAMP_DESTINATIONS): 18 bytes, marker 0xc1,
// flags, a 14-byte stamp, the link cost (last byte: integer part, top bit "extended").
// Python strips it after checking the stamp; microReticulum 0.5.1 does not know it and
// passes it on. 0xc1 is neither UTF-8 nor msgpack, so plain names cannot look like it.
size_t announceAppDataSize(const uint8_t* data, size_t length);

// Display name from announce app_data (extension payload ignored): the 0.5+ msgpack list
// (first element bin, str or nil) or the legacy plain UTF-8 text. Invalid UTF-8 gives no
// name, as in Python.
// The output is printable: NUL removed, control characters become spaces, '"' becomes
// '\'', surrounding spaces stripped, truncated on a UTF-8 character boundary.
// Returns false (and an empty out) if there is no name.
bool lxmfDisplayName(const uint8_t* data, size_t length, char* out, size_t cap);

// The node's own display name (command NAME, 12 Dec 2026): 1..NodeNameMax bytes of valid
// UTF-8 without control characters, not starting or ending with a space.
constexpr size_t NodeNameMax = 32;
bool nodeNameValid(const uint8_t* name, size_t length);
}
