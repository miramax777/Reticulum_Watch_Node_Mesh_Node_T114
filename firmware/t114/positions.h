#pragma once
#include <stddef.h>
#include <stdint.h>
#include "telemetry.h"

// Last known positions of others (20 Dec 2026): what came in FIELD_TELEMETRY (Sideband's
// telemetry, an answer to ASKLOC, a beacon), one entry per sender, newest first, for the
// watch's "Where" screen and radar. RAM only: the watch keeps its own copy. Arduino-free;
// the caller locks (the RNS task adds, the loop task reads). Host test: host/gps_test.cpp.
namespace reticulim {
struct PositionEntry {
    uint8_t hash[16] = {};   // the sender's lxmf.delivery
    Position position;       // sidebandPosition (telemetry.h)
    uint32_t received = 0;   // Unix seconds when it came (0: no clock then)
    bool verified = false;   // signature checked (false: the sender's key was not known)
};

constexpr unsigned PositionMax = 16;

class PositionBook {
public:
    // Adds or replaces the sender's entry and moves it to the front; the oldest drops out
    // when full.
    void add(const PositionEntry& entry);
    unsigned count() const { return count_; }
    bool at(unsigned index, PositionEntry& out) const; // 0 = newest
    // index of the sender's entry, -1 if none
    int find(const uint8_t hash[16]) const;
    void clear() { count_ = 0; }

private:
    PositionEntry items_[PositionMax];
    unsigned count_ = 0;
};

// "LOC <index> <count> <hash> <lat> <lon> <alt> <accuracy> <speed> <course> <fix> <time>
// <received> <battery> <verified>" (the reply of LOC <index> and LOC <hash>): lat/lon
// degrees * 1e6, altitude cm, accuracy cm, speed km/h * 100, course degrees * 100, fix =
// Unix time of the fix (0: unknown), time = of the telemetry, received = when the node got
// it, battery percent (-1: unknown), verified 1/0. Returns the length.
size_t positionText(unsigned index, unsigned count, const PositionEntry& e, char* out, size_t cap);
}
