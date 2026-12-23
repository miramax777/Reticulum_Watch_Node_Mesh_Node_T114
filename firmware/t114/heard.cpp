#include "heard.h"
#include <stdio.h>
#include <string.h>

namespace reticulim {
void HeardList::add(const HeardInfo& info) {
    unsigned found = count_;
    for (unsigned i = 0; i < count_; ++i)
        if (!memcmp(items_[i].hash, info.hash, sizeof(info.hash))) found = i;
    HeardInfo next = info;
    if (found < count_) {
        next.count = items_[found].count < 0xffff ? items_[found].count + 1 : 0xffff;
        if (!next.name[0]) memcpy(next.name, items_[found].name, sizeof(next.name)); // keep a known name
    } else {
        next.count = 1;
        if (count_ < HeardMax) ++count_;
        found = count_ - 1; // the last slot (the oldest falls out when full)
    }
    for (unsigned i = found; i > 0; --i) items_[i] = items_[i - 1];
    items_[0] = next;
}

unsigned HeardList::datedBefore(uint32_t unixNow, uint32_t msNow) {
    unsigned n = 0;
    for (unsigned i = 0; i < count_; ++i) {
        if (items_[i].time) continue;
        const uint32_t ago = (msNow - items_[i].ms) / 1000;
        if (ago < unixNow) {
            items_[i].time = unixNow - ago;
            ++n;
        }
    }
    return n;
}

bool HeardList::at(unsigned index, HeardInfo& out) const {
    if (index >= count_) return false;
    out = items_[index];
    return true;
}

size_t heardText(unsigned index, unsigned count, const HeardInfo& h, char* out, size_t cap) {
    if (!out || !cap) return 0;
    char hash[33], name[67];
    for (unsigned i = 0; i < 16; ++i) snprintf(hash + 2 * i, 3, "%02x", h.hash[i]);
    size_t n = 0;
    for (const char* p = h.name; *p && n + 2 < sizeof(name); ++p, n += 2)
        snprintf(name + n, 3, "%02x", static_cast<uint8_t>(*p));
    name[n] = 0;
    const int w = snprintf(out, cap, "HEARD %u %u %s %lu %u %d %d %s", index, count, hash,
                           static_cast<unsigned long>(h.time), h.hops, h.rssi, h.snrQuarter, name);
    return w < 0 ? 0 : static_cast<size_t>(w) < cap ? static_cast<size_t>(w) : cap - 1;
}
}
