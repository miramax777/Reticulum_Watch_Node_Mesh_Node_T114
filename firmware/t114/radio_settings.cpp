#include "radio_settings.h"
#include <stdio.h>
#include <string.h>

namespace reticulim {
const uint32_t radioBandwidths[10] = {7800, 10400, 15600, 20800, 31250, 41700, 62500, 125000, 250000, 500000};

namespace {
const BandRule bands[] = {
    {863000000, 865000000, 1, 14},   // 0.1 %, 25 mW
    {865000000, 868000000, 10, 14},  // 1 %, 25 mW
    {868000000, 868600000, 10, 14},  // 1 %, 25 mW (the 868.3 MHz default)
    {868700000, 869200000, 1, 14},   // 0.1 %, 25 mW
    {869400000, 869650000, 100, 27}, // 10 %, 500 mW (869.525 MHz)
    {869700000, 870000000, 10, 14},  // 1 %, 25 mW
};

bool knownBandwidth(uint32_t bw) {
    for (uint32_t b : radioBandwidths)
        if (b == bw) return true;
    return false;
}

void put32(uint8_t* p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

// "869.525" with multiplier 1000000 -> 869525000. False for other characters, an empty
// number, a fraction finer than the multiplier, or overflow. *point: a '.' was seen.
bool scaled(const char* s, size_t n, uint64_t multiplier, uint64_t& out, bool* point = nullptr) {
    uint64_t whole = 0, fraction = 0, divisor = 1;
    bool dot = false, digits = false;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (c == '.' && !dot) {
            dot = true;
            continue;
        }
        if (c < '0' || c > '9') return false;
        digits = true;
        if (!dot) {
            whole = whole * 10 + static_cast<uint64_t>(c - '0');
            if (whole > 0xffffffffULL) return false;
        } else {
            if (divisor > 1000000000ULL) return false;
            fraction = fraction * 10 + static_cast<uint64_t>(c - '0');
            divisor *= 10;
        }
    }
    if (!digits) return false;
    if ((fraction * multiplier) % divisor) return false;
    out = whole * multiplier + fraction * multiplier / divisor;
    if (point) *point = dot;
    return out <= 0xffffffffULL;
}
}

const char* radioSettingsError(const RadioSettings& s) {
    if (s.frequency < 150000000 || s.frequency > 960000000) return "freq";
    if (!knownBandwidth(s.bandwidth)) return "bw";
    if (s.sf < 5 || s.sf > 12) return "sf";
    if (s.cr < 5 || s.cr > 8) return "cr";
    if (s.txPower < -9 || s.txPower > 22) return "txp";
    if (s.airtimeTenths < 1 || s.airtimeTenths > 1000) return "air";
    return nullptr;
}

uint32_t radioBitrate(const RadioSettings& s) {
    if (s.sf < 5 || s.sf > 12 || s.cr < 5 || s.cr > 8) return 0;
    // sf * (4/cr) / (2^sf / (bw / 1000)) * 1000, truncated as the (uint32_t) cast in RNode
    return static_cast<uint32_t>(static_cast<uint64_t>(s.sf) * 4 * s.bandwidth / (static_cast<uint64_t>(s.cr) << s.sf));
}

uint16_t radioPreamble(const RadioSettings& s) {
    if (!s.bandwidth || s.sf < 5 || s.sf > 12) return 18;
    const uint64_t targetMs = radioBitrate(s) > 30000 ? 24 - 18 : 24;
    const uint64_t symbolScale = static_cast<uint64_t>(1000) << s.sf; // symbol time = this / bw ms
    const uint64_t symbols = (targetMs * s.bandwidth + symbolScale - 1) / symbolScale; // ceil
    return static_cast<uint16_t>(symbols < 18 ? 18 : symbols);
}

const BandRule* radioBand(const RadioSettings& s) {
    const uint32_t half = s.bandwidth / 2;
    if (s.frequency < half) return nullptr;
    const uint32_t low = s.frequency - half, high = s.frequency + half;
    for (const BandRule& b : bands)
        if (low >= b.low && high <= b.high) return &b;
    return nullptr;
}

uint8_t radioWarnings(const RadioSettings& s) {
    const BandRule* b = radioBand(s);
    if (!b) return WarnBand;
    uint8_t w = 0;
    if (s.airtimeTenths > b->dutyTenths) w |= WarnAirtime;
    if (s.txPower > b->maxDbm) w |= WarnPower;
    return w;
}

size_t radioSettingsText(const RadioSettings& s, char* out, size_t cap) {
    if (!out || !cap) return 0;
    const BandRule* b = radioBand(s);
    char rule[24];
    if (b) snprintf(rule, sizeof(rule), "%u.%u/%d", b->dutyTenths / 10, b->dutyTenths % 10, b->maxDbm);
    else snprintf(rule, sizeof(rule), "none");
    const uint8_t w = radioWarnings(s);
    char warn[24] = "";
    if (w & WarnBand) strcat(warn, "band");
    if (w & WarnAirtime) strcat(warn, *warn ? ",airtime" : "airtime");
    if (w & WarnPower) strcat(warn, *warn ? ",power" : "power");
    const int n = snprintf(out, cap, "freq=%lu bw=%lu sf=%u cr=%u txp=%d air=%u.%u rule=%s warn=%s",
                           static_cast<unsigned long>(s.frequency), static_cast<unsigned long>(s.bandwidth), s.sf,
                           s.cr, s.txPower, s.airtimeTenths / 10, s.airtimeTenths % 10, rule, *warn ? warn : "-");
    return n < 0 ? 0 : static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}

bool radioSettingsParse(const char* args, RadioSettings& s, const char** bad) {
    RadioSettings next = s;
    const char* p = args ? args : "";
    for (;;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        const char* token = p;
        while (*p && *p != ' ') ++p;
        const size_t length = static_cast<size_t>(p - token);
        if (bad) *bad = token;
        if (length == 8 && !strncmp(token, "defaults", 8)) {
            next = RadioSettings();
            continue;
        }
        const char* eq = static_cast<const char*>(memchr(token, '=', length));
        if (!eq || eq == token || eq + 1 == p) return false;
        const size_t key = static_cast<size_t>(eq - token);
        const char* value = eq + 1;
        const size_t vn = static_cast<size_t>(p - value);
        uint64_t v = 0;
        bool point = false;
        const bool hasPoint = memchr(value, '.', vn) != nullptr;
        if (key == 4 && !strncmp(token, "freq", 4)) {
            if (hasPoint) {
                if (!scaled(value, vn, 1000000, v)) return false; // MHz
            } else {
                if (!scaled(value, vn, 1, v)) return false;
                if (v < 1000000) v *= 1000000; // whole MHz
            }
            if (v > 0xffffffffULL) return false;
            next.frequency = static_cast<uint32_t>(v);
        } else if (key == 2 && !strncmp(token, "bw", 2)) {
            if (!hasPoint && !scaled(value, vn, 1, v)) return false;
            if (hasPoint || v < 1000) {
                if (!scaled(value, vn, 1000, v)) return false; // kHz: 125, 62.5, 7.8
            }
            if (!knownBandwidth(static_cast<uint32_t>(v))) return false;
            next.bandwidth = static_cast<uint32_t>(v);
        } else if (key == 2 && !strncmp(token, "sf", 2)) {
            if (!scaled(value, vn, 1, v, &point) || point || v > 255) return false;
            next.sf = static_cast<uint8_t>(v);
        } else if (key == 2 && !strncmp(token, "cr", 2)) {
            if (vn == 3 && value[0] == '4' && value[1] == '/' && value[2] >= '5' && value[2] <= '8') v = value[2] - '0';
            else if (!scaled(value, vn, 1, v, &point) || point || v > 255) return false;
            next.cr = static_cast<uint8_t>(v);
        } else if (key == 3 && !strncmp(token, "txp", 3)) {
            const bool negative = value[0] == '-';
            if (!scaled(value + negative, vn - negative, 1, v, &point) || point || v > 127) return false;
            next.txPower = static_cast<int8_t>(negative ? -static_cast<int>(v) : static_cast<int>(v));
        } else if (key == 3 && !strncmp(token, "air", 3)) {
            const size_t n = vn && value[vn - 1] == '%' ? vn - 1 : vn;
            if (!scaled(value, n, 10, v) || v > 0xffff) return false;
            next.airtimeTenths = static_cast<uint16_t>(v);
        } else {
            return false;
        }
    }
    s = next;
    if (bad) *bad = nullptr;
    return true;
}

size_t radioSettingsPack(const RadioSettings& s, uint8_t out[RadioRecordSize]) {
    out[0] = ConfigRadio;
    out[1] = 1; // version
    put32(out + 2, s.frequency);
    put32(out + 6, s.bandwidth);
    out[10] = s.sf;
    out[11] = s.cr;
    out[12] = static_cast<uint8_t>(s.txPower);
    out[13] = static_cast<uint8_t>(s.airtimeTenths);
    out[14] = static_cast<uint8_t>(s.airtimeTenths >> 8);
    return RadioRecordSize;
}

bool radioSettingsUnpack(const uint8_t* data, size_t size, RadioSettings& s) {
    if (!data || size < RadioRecordSize || data[0] != ConfigRadio || data[1] != 1) return false;
    RadioSettings r;
    r.frequency = le32(data + 2);
    r.bandwidth = le32(data + 6);
    r.sf = data[10];
    r.cr = data[11];
    r.txPower = static_cast<int8_t>(data[12]);
    r.airtimeTenths = static_cast<uint16_t>(data[13] | data[14] << 8);
    if (radioSettingsError(r)) return false;
    s = r;
    return true;
}
}
