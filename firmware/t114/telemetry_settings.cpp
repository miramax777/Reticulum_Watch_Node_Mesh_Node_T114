#include "telemetry_settings.h"
#include <stdio.h>
#include <string.h>
#include "lxmf_data.h"

namespace reticulim {
namespace {
struct Flag {
    const char* key;
    bool TelemetrySettings::*field;
};
const Flag flags[] = {
    {"alt", &TelemetrySettings::altitude}, {"spd", &TelemetrySettings::speed},
    {"crs", &TelemetrySettings::course},   {"bat", &TelemetrySettings::battery},
    {"temp", &TelemetrySettings::temperature}, {"sig", &TelemetrySettings::signal},
    {"status", &TelemetrySettings::status}, {"node", &TelemetrySettings::node},
};

int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// A status text is a display name without the 1-byte minimum: empty is allowed.
bool textValid(const uint8_t* text, size_t n) {
    return n == 0 || nodeNameValid(text, n);
}

int32_t roundTo(int32_t value, int32_t step) {
    const int64_t v = value;
    const int64_t r = v >= 0 ? (v + step / 2) / step * step : -((-v + step / 2) / step * step);
    return static_cast<int32_t>(r);
}
}

bool TelemetrySettings::operator==(const TelemetrySettings& o) const {
    for (const Flag& f : flags)
        if (this->*f.field != o.*f.field) return false;
    return precision == o.precision && !strcmp(text, o.text);
}

size_t telemetrySettingsText(const TelemetrySettings& s, char* out, size_t cap) {
    if (!out || !cap) return 0;
    char hex[65];
    size_t n = 0;
    for (const char* p = s.text; *p && n + 2 < sizeof(hex); ++p, n += 2)
        snprintf(hex + n, 3, "%02x", static_cast<uint8_t>(*p));
    hex[n] = 0;
    const int w = snprintf(out, cap, "prec=%u alt=%u spd=%u crs=%u bat=%u temp=%u sig=%u status=%u node=%u text=%s",
                           s.precision, s.altitude, s.speed, s.course, s.battery, s.temperature, s.signal,
                           s.status, s.node, hex);
    return w < 0 ? 0 : static_cast<size_t>(w) < cap ? static_cast<size_t>(w) : cap - 1;
}

bool telemetrySettingsParse(const char* args, TelemetrySettings& s, const char** bad) {
    TelemetrySettings t = s;
    const char* p = args ? args : "";
    for (;;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        const char* token = p;
        while (*p && *p != ' ') ++p;
        const size_t n = static_cast<size_t>(p - token);
        if (bad) *bad = token;
        if (n == 8 && !strncmp(token, "defaults", 8)) {
            t = TelemetrySettings();
            continue;
        }
        const char* eq = static_cast<const char*>(memchr(token, '=', n));
        if (!eq) return false;
        const size_t kn = static_cast<size_t>(eq - token), vn = n - kn - 1;
        const char* v = eq + 1;
        if (kn == 4 && !strncmp(token, "prec", 4)) {
            if (vn != 1 || *v < '0' || *v > '2') return false;
            t.precision = static_cast<uint8_t>(*v - '0');
            continue;
        }
        if (kn == 4 && !strncmp(token, "text", 4)) {
            uint8_t bytes[32];
            if (vn % 2 || vn / 2 > sizeof(bytes)) return false;
            for (size_t i = 0; i < vn / 2; ++i) {
                const int hi = hexDigit(v[2 * i]), lo = hexDigit(v[2 * i + 1]);
                if (hi < 0 || lo < 0) return false;
                bytes[i] = static_cast<uint8_t>(hi << 4 | lo);
            }
            if (!textValid(bytes, vn / 2)) return false;
            memcpy(t.text, bytes, vn / 2);
            t.text[vn / 2] = 0;
            continue;
        }
        bool known = false;
        for (const Flag& f : flags) {
            if (strlen(f.key) != kn || strncmp(token, f.key, kn)) continue;
            if (vn != 1 || (*v != '0' && *v != '1')) return false;
            t.*f.field = *v == '1';
            known = true;
        }
        if (!known) return false;
    }
    s = t;
    if (bad) *bad = nullptr;
    return true;
}

void telemetryApply(const TelemetrySettings& s, Position& p) {
    if (s.precision == Precision100m || s.precision == Precision1km) {
        const int32_t step = s.precision == Precision100m ? 1000 : 10000; // degrees * 1e6
        p.lat = roundTo(p.lat, step);
        p.lon = roundTo(p.lon, step);
        const uint16_t floor = s.precision == Precision100m ? 11100 : 65535; // cm (uint16 tops at 655 m)
        if (p.accuracyCm < floor) p.accuracyCm = floor;
    }
    if (!s.altitude) p.altCm = 0;
    if (!s.speed) p.speedCkmh = 0;
    if (!s.course) p.courseCdeg = 0;
    if (!s.battery) p.battery = -1;
}

size_t telemetrySettingsPack(const TelemetrySettings& s, uint8_t out[TelemetryRecordMax]) {
    uint8_t bits = 0;
    for (unsigned i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i)
        if (s.*flags[i].field) bits |= static_cast<uint8_t>(1u << i);
    const size_t n = strlen(s.text);
    out[0] = ConfigTelemetry;
    out[1] = 1;
    out[2] = s.precision;
    out[3] = bits;
    memcpy(out + 4, s.text, n);
    return 4 + n;
}

bool telemetrySettingsUnpack(const uint8_t* data, size_t size, TelemetrySettings& s) {
    if (!data || size < 4 || size > TelemetryRecordMax || data[0] != ConfigTelemetry || data[1] != 1 || data[2] > 2)
        return false;
    if (!textValid(data + 4, size - 4)) return false;
    TelemetrySettings t;
    t.precision = data[2];
    for (unsigned i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i) t.*flags[i].field = (data[3] >> i) & 1;
    memcpy(t.text, data + 4, size - 4);
    t.text[size - 4] = 0;
    s = t;
    return true;
}
}
