#include "positions.h"
#include <stdio.h>
#include <string.h>

namespace reticulim {
void PositionBook::add(const PositionEntry& entry) {
    const int found = find(entry.hash);
    unsigned last = found >= 0 ? static_cast<unsigned>(found) : count_ < PositionMax ? count_++ : PositionMax - 1;
    for (; last > 0; --last) items_[last] = items_[last - 1];
    items_[0] = entry;
}

bool PositionBook::at(unsigned index, PositionEntry& out) const {
    if (index >= count_) return false;
    out = items_[index];
    return true;
}

int PositionBook::find(const uint8_t hash[16]) const {
    for (unsigned i = 0; i < count_; ++i)
        if (!memcmp(items_[i].hash, hash, 16)) return static_cast<int>(i);
    return -1;
}

size_t positionText(unsigned index, unsigned count, const PositionEntry& e, char* out, size_t cap) {
    if (!out || !cap) return 0;
    char hash[33];
    for (unsigned i = 0; i < 16; ++i) snprintf(hash + 2 * i, 3, "%02x", e.hash[i]);
    const Position& p = e.position;
    const int n = snprintf(out, cap, "LOC %u %u %s %ld %ld %ld %u %lu %ld %lu %lu %lu %d %u", index, count, hash,
                           static_cast<long>(p.lat), static_cast<long>(p.lon), static_cast<long>(p.altCm),
                           static_cast<unsigned>(p.accuracyCm), static_cast<unsigned long>(p.speedCkmh),
                           static_cast<long>(p.courseCdeg), static_cast<unsigned long>(p.utc),
                           static_cast<unsigned long>(p.time), static_cast<unsigned long>(e.received),
                           static_cast<int>(p.battery), e.verified ? 1u : 0u);
    return n < 0 ? 0 : static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}
}
