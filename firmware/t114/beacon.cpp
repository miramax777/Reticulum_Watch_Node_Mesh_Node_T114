#include "beacon.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "rnode_frame.h"

namespace reticulim {
int BeaconSettings::find(const uint8_t hash[16]) const {
    for (unsigned i = 0; i < count && i < BeaconMax; ++i)
        if (!memcmp(to[i], hash, 16)) return static_cast<int>(i);
    return -1;
}

bool BeaconSettings::add(const uint8_t hash[16]) {
    if (find(hash) >= 0) return true;
    if (count >= BeaconMax) return false;
    memcpy(to[count++], hash, 16);
    return true;
}

bool BeaconSettings::remove(const uint8_t hash[16]) {
    const int i = find(hash);
    if (i < 0) return false;
    for (unsigned k = static_cast<unsigned>(i); k + 1 < count; ++k) memcpy(to[k], to[k + 1], 16);
    memset(to[--count], 0, 16);
    return true;
}

bool beaconIntervalValid(uint32_t seconds) {
    for (uint16_t v : BeaconIntervals)
        if (v == seconds) return true;
    return false;
}

size_t beaconSettingsText(const BeaconSettings& s, char* out, size_t cap) {
    if (!out || !cap) return 0;
    const int w = snprintf(out, cap, "interval=%u still=%u", s.interval, s.still ? 1 : 0);
    return w < 0 ? 0 : static_cast<size_t>(w) < cap ? static_cast<size_t>(w) : cap - 1;
}

bool beaconSettingsParse(const char* args, BeaconSettings& s, const char** bad) {
    BeaconSettings t = s;
    const char* p = args ? args : "";
    bool any = false;
    for (;;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        const char* token = p;
        while (*p && *p != ' ') ++p;
        const size_t n = static_cast<size_t>(p - token);
        if (bad) *bad = token;
        const char* eq = static_cast<const char*>(memchr(token, '=', n));
        if (!eq) return false;
        const size_t kn = static_cast<size_t>(eq - token), vn = n - kn - 1;
        const char* v = eq + 1;
        if (kn == 8 && !strncmp(token, "interval", 8)) {
            if (!vn || vn > 5) return false;
            uint32_t value = 0;
            for (size_t i = 0; i < vn; ++i) {
                if (v[i] < '0' || v[i] > '9') return false;
                value = value * 10 + static_cast<uint32_t>(v[i] - '0');
            }
            if (!beaconIntervalValid(value)) return false;
            t.interval = static_cast<uint16_t>(value);
        } else if (kn == 5 && !strncmp(token, "still", 5)) {
            if (vn != 1 || (*v != '0' && *v != '1')) return false;
            t.still = *v == '1';
        } else {
            return false;
        }
        any = true;
    }
    if (!any) {
        if (bad) *bad = p;
        return false;
    }
    s = t;
    if (bad) *bad = nullptr;
    return true;
}

size_t beaconSettingsPack(const BeaconSettings& s, uint8_t out[BeaconRecordMax]) {
    const unsigned count = s.count < BeaconMax ? s.count : BeaconMax;
    out[0] = ConfigBeacon;
    out[1] = 1;
    out[2] = static_cast<uint8_t>(s.interval);
    out[3] = static_cast<uint8_t>(s.interval >> 8);
    out[4] = s.still ? 1 : 0;
    out[5] = static_cast<uint8_t>(count);
    memcpy(out + 6, s.to, 16 * count);
    return 6 + 16 * count;
}

bool beaconSettingsUnpack(const uint8_t* data, size_t size, BeaconSettings& s) {
    if (!data || size < 6 || data[0] != ConfigBeacon || data[1] != 1) return false;
    const unsigned count = data[5];
    const uint16_t interval = static_cast<uint16_t>(data[2] | data[3] << 8);
    if (count > BeaconMax || size != 6 + 16 * count || !beaconIntervalValid(interval) || data[4] > 1) return false;
    BeaconSettings t;
    t.interval = interval;
    t.still = data[4] == 1;
    t.count = static_cast<uint8_t>(count);
    memcpy(t.to, data + 6, 16 * count);
    s = t;
    return true;
}

size_t beaconPacketSize(size_t telemetrySize) {
    // msgpack: array(4) 1 | float64 9 | bin8 "" 2 | bin8 "" 2 | map(1) 1 | key 2 1 | bin8/16 header
    const size_t header = telemetrySize < 256 ? 2 : 3;
    const size_t payload = 1 + 9 + 2 + 2 + 1 + 1 + header + telemetrySize;
    const size_t data = 16 + 64 + payload;
    const size_t padded = (data / 16 + 1) * 16; // PKCS7 always adds 1..16 bytes
    return 19 + 32 + 16 + padded + 32;
}

uint32_t beaconMessageMs(const RadioSettings& radio, size_t telemetrySize) {
    const size_t packet = beaconPacketSize(telemetrySize);
    const uint16_t preamble = radioPreamble(radio);
    uint32_t us = 0;
    if (packet <= rnode::FrameData) {
        us = loraAirtimeUs(packet + 1, radio.sf, radio.bandwidth, radio.cr, preamble);
    } else {
        us = loraAirtimeUs(rnode::FrameMax, radio.sf, radio.bandwidth, radio.cr, preamble) +
             loraAirtimeUs(packet - rnode::FrameData + 1, radio.sf, radio.bandwidth, radio.cr, preamble);
    }
    return (us + 999) / 1000;
}

unsigned beaconCapacity(const RadioSettings& radio, uint32_t intervalS, size_t telemetrySize) {
    const uint32_t ms = beaconMessageMs(radio, telemetrySize);
    if (!ms || !intervalS) return 0;
    const uint64_t budgetPerHour = static_cast<uint64_t>(radio.airtimeTenths) * 3600 / 2; // ms: tenths of % of 3.6e6 ms, halved
    const uint64_t perRecipientPerHour = static_cast<uint64_t>(ms) * 3600 / intervalS;
    const uint64_t n = budgetPerHour / perRecipientPerHour;
    return n > BeaconMax ? BeaconMax : static_cast<unsigned>(n);
}

unsigned beaconSharePercent(const RadioSettings& radio, uint32_t intervalS, unsigned count, size_t telemetrySize) {
    const uint32_t ms = beaconMessageMs(radio, telemetrySize);
    if (!intervalS || !radio.airtimeTenths || !count) return 0;
    // beacon ms an hour = count * ms * 3600 / interval; the limit = tenths * 3600 ms
    const uint64_t num = static_cast<uint64_t>(count) * ms * 100;
    const uint64_t den = static_cast<uint64_t>(intervalS) * radio.airtimeTenths;
    return static_cast<unsigned>((num + den - 1) / den);
}

unsigned beaconRotation(unsigned count, unsigned allowed, unsigned* start, unsigned out[]) {
    if (!count || !start) return 0;
    if (allowed >= count) {
        for (unsigned i = 0; i < count; ++i) out[i] = i;
        *start = 0;
        return count;
    }
    const unsigned first = *start % count;
    for (unsigned i = 0; i < allowed; ++i) out[i] = (first + i) % count;
    *start = (first + allowed) % count;
    return allowed;
}

uint32_t beaconDistanceM(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2) {
    const double r = 6371000.0, k = 3.14159265358979323846 / 180e6;
    const double phi = (static_cast<double>(lat1) + lat2) / 2 * k;
    const double dx = (static_cast<double>(lon2) - lon1) * k * cos(phi);
    const double dy = (static_cast<double>(lat2) - lat1) * k;
    return static_cast<uint32_t>(sqrt(dx * dx + dy * dy) * r + 0.5);
}
}
