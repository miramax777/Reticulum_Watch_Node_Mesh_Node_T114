#pragma once
#include <stddef.h>
#include <stdint.h>

// Announces of lxmf.delivery destinations the node heard (15 Dec 2026), for the announce
// feed on the watch's main screen: newest first, one entry per destination, kept in RAM
// only (the feed is about who is around now). Arduino-free; the caller locks (the RNS
// task adds, the loop task reads). Host test: host/console_test.cpp.
namespace reticulim {
struct HeardInfo {
    uint8_t hash[16] = {};
    char name[33] = {};      // display name from the announce, UTF-8 ("" if none)
    uint32_t time = 0;       // Unix seconds of the last announce (0: no clock then)
    uint8_t hops = 0;
    int8_t rssi = -128;      // dBm of the last one (-128: unknown)
    int8_t snrQuarter = -128;// SNR * 4 (-128: unknown)
    uint16_t count = 0;      // announces heard from it since boot
    uint32_t ms = 0;         // the node's millis() when heard (19 Dec 2026, for datedBefore)
};

constexpr unsigned HeardMax = 24;

class HeardList {
public:
    // Adds or refreshes an entry and moves it to the front; the oldest drops out when full.
    void add(const HeardInfo& info);
    unsigned count() const { return count_; }
    // index 0 = newest; false past the end.
    bool at(unsigned index, HeardInfo& out) const;
    void clear() { count_ = 0; }
    // The clock was just set (19 Dec 2026): entries heard before it (time 0) get the Unix time
    // they were heard at, from their millis(). Seen 16 Dec: the feed showed "—" for an
    // announce heard before the watch gave the time. Returns how many changed.
    unsigned datedBefore(uint32_t unixNow, uint32_t msNow);

private:
    HeardInfo items_[HeardMax];
    unsigned count_ = 0;
};

// "HEARD <index> <count> <hash> <time> <hops> <rssi> <snr*4> <name hex>" (the reply of
// HEARD <index>); returns the length.
size_t heardText(unsigned index, unsigned count, const HeardInfo& h, char* out, size_t cap);
}
