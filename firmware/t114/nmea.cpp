#include "nmea.h"
#include <stdio.h>
#include <string.h>

namespace reticulim {
namespace {
int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// Decimal "123.4567" as value * 10^decimals (more digits are dropped, fewer padded).
bool decimal(const char* s, unsigned decimals, int64_t& out) {
    if (!s || !*s) return false;
    bool negative = false;
    if (*s == '-') {
        negative = true;
        ++s;
    }
    int64_t whole = 0, fraction = 0;
    unsigned digits = 0;
    bool any = false, dot = false;
    for (; *s; ++s) {
        if (*s == '.' && !dot) {
            dot = true;
            continue;
        }
        if (*s < '0' || *s > '9') return false;
        any = true;
        if (!dot) {
            whole = whole * 10 + (*s - '0');
            if (whole > 100000000) return false;
        } else if (digits < decimals) {
            fraction = fraction * 10 + (*s - '0');
            ++digits;
        }
    }
    if (!any) return false;
    for (; digits < decimals; ++digits) fraction *= 10;
    int64_t scale = 1;
    for (unsigned i = 0; i < decimals; ++i) scale *= 10;
    out = whole * scale + fraction;
    if (negative) out = -out;
    return true;
}

// "4807.03812" + "N" -> degrees * 1e6 (ddmm.mmmmm for latitude, dddmm.mmmmm for longitude).
bool coordinate(const char* value, const char* hemisphere, int32_t& out) {
    int64_t minutesE5 = 0;
    if (!decimal(value, 5, minutesE5) || minutesE5 < 0 || !hemisphere || !*hemisphere) return false;
    const int64_t degrees = minutesE5 / 10000000;        // ddd of dddmm.mmmmm
    const int64_t minutes = minutesE5 % 10000000;        // mm.mmmmm * 1e5
    if (minutes >= 6000000) return false;                // 60 minutes
    int64_t e6 = degrees * 1000000 + (minutes + 3) / 6;  // minutes / 60, rounded
    const char h = *hemisphere;
    if (h == 'S' || h == 'W') e6 = -e6;
    else if (h != 'N' && h != 'E') return false;
    if (e6 > 180000000 || e6 < -180000000) return false;
    out = static_cast<int32_t>(e6);
    return true;
}

unsigned two(const char* s) { return static_cast<unsigned>((s[0] - '0') * 10 + (s[1] - '0')); }
bool digits(const char* s, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}
}

// $xxGSV,<sentences>,<number>,<in view>,{<prn>,<elevation>,<azimuth>,<snr>}*[,<signal id>]
bool NmeaParser::satellites(const char* const* f, unsigned n) {
    int64_t total = 0, number = 0, view = 0;
    if (n < 4 || !decimal(f[1], 0, total) || !decimal(f[2], 0, number) || !decimal(f[3], 0, view) || total < 1 ||
        number < 1 || number > total || view < 0 || view > 99)
        return false;
    Sky* s = nullptr;
    for (Sky& k : sky_) {
        if (k.talker[0] == f[0][0] && k.talker[1] == f[0][1]) {
            s = &k;
            break;
        }
        if (!s && !k.talker[0]) s = &k; // first free entry, unless the talker comes later
    }
    if (!s) return false;
    if (!s->talker[0]) {
        s->talker[0] = f[0][0];
        s->talker[1] = f[0][1];
    }
    if (number == 1) s->building = 0;
    // 4 fields per satellite; NMEA 4.1 adds one signal id field at the end
    for (unsigned k = 0; 4 + 4 * k + 3 < n; ++k) {
        int64_t snr = 0;
        if (decimal(f[4 + 4 * k + 3], 0, snr) && snr > s->building && snr < 100) s->building = static_cast<uint8_t>(snr);
    }
    s->inView = static_cast<uint8_t>(view);
    if (number == total) s->snr = s->building;
    unsigned sum = 0, best = 0;
    for (const Sky& k : sky_) {
        sum += k.inView;
        if (k.snr > best) best = k.snr;
    }
    fix_.inView = static_cast<uint8_t>(sum > 255 ? 255 : sum);
    fix_.snrMax = static_cast<uint8_t>(best);
    fix_.hasView = true;
    return true;
}

size_t gpsFixText(const GpsFix& f, bool current, uint32_t ageS, char* out, size_t cap) {
    if (!out || !cap) return 0;
    char sky[24] = "";
    if (f.hasView) snprintf(sky, sizeof(sky), " view=%u snr=%u", f.inView, f.snrMax);
    int n;
    if (!current) {
        n = snprintf(out, cap, "fix=0 sats=%u%s hdop=%u.%02u", f.sats, sky, f.hdopCenti / 100, f.hdopCenti % 100);
    } else {
        const uint32_t lat = static_cast<uint32_t>(f.lat < 0 ? -static_cast<int64_t>(f.lat) : f.lat);
        const uint32_t lon = static_cast<uint32_t>(f.lon < 0 ? -static_cast<int64_t>(f.lon) : f.lon);
        const uint32_t alt = static_cast<uint32_t>(f.altCm < 0 ? -static_cast<int64_t>(f.altCm) : f.altCm);
        const uint32_t speed = (f.speedCkmh + 5) / 10; // tenths
        const uint32_t course = static_cast<uint32_t>(f.courseCdeg < 0 ? 0 : f.courseCdeg + 5) / 10;
        n = snprintf(out, cap,
                     "fix=1 lat=%s%lu.%06lu lon=%s%lu.%06lu alt=%s%lu.%lum sats=%u%s hdop=%u.%02u "
                     "speed=%lu.%lukm/h course=%lu.%lu age=%lus",
                     f.lat < 0 ? "-" : "", static_cast<unsigned long>(lat / 1000000),
                     static_cast<unsigned long>(lat % 1000000), f.lon < 0 ? "-" : "",
                     static_cast<unsigned long>(lon / 1000000), static_cast<unsigned long>(lon % 1000000),
                     f.altCm < 0 ? "-" : "", static_cast<unsigned long>(alt / 100),
                     static_cast<unsigned long>(alt % 100 / 10), f.sats, sky, f.hdopCenti / 100, f.hdopCenti % 100,
                     static_cast<unsigned long>(speed / 10), static_cast<unsigned long>(speed % 10),
                     static_cast<unsigned long>(course / 10), static_cast<unsigned long>(course % 10),
                     static_cast<unsigned long>(ageS));
    }
    return n < 0 ? 0 : static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}

uint32_t unixTime(unsigned year, unsigned month, unsigned day, unsigned hour, unsigned minute, unsigned second) {
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60)
        return 0;
    // days from civil (Howard Hinnant)
    const int y = static_cast<int>(year) - (month <= 2);
    const int era = y / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = static_cast<int64_t>(era) * 146097 + doe - 719468;
    const int64_t t = days * 86400 + hour * 3600 + minute * 60 + second;
    return t > 0 && t < 0xffffffffLL ? static_cast<uint32_t>(t) : 0;
}

bool NmeaParser::feed(char c) {
    if (c == '$') {
        inside_ = true;
        length_ = 0;
        return false;
    }
    if (!inside_) return false;
    if (c == '\r' || c == '\n') {
        inside_ = false;
        line_[length_] = 0;
        return sentence();
    }
    if (length_ + 1 >= sizeof(line_)) {
        inside_ = false;
        ++errors_;
        return false;
    }
    line_[length_++] = c;
    return false;
}

bool NmeaParser::sentence() {
    // checksum: XOR of everything between '$' and '*'
    char* star = strchr(line_, '*');
    if (!star || strlen(star) < 3) {
        ++errors_;
        return false;
    }
    uint8_t sum = 0;
    for (char* p = line_; p < star; ++p) sum ^= static_cast<uint8_t>(*p);
    const int hi = hexDigit(star[1]), lo = hexDigit(star[2]);
    if (hi < 0 || lo < 0 || sum != static_cast<uint8_t>(hi << 4 | lo)) {
        ++errors_;
        return false;
    }
    *star = 0;
    ++sentences_;
    // split on commas, keeping empty fields (a GSV with 4 satellites and a signal id has 21)
    const char* f[24] = {};
    unsigned n = 0;
    for (char* p = line_; n < 24;) {
        f[n++] = p;
        char* comma = strchr(p, ',');
        if (!comma) break;
        *comma = 0;
        p = comma + 1;
    }
    if (strlen(f[0]) != 5) return false;
    const char* type = f[0] + 2; // after the talker
    int64_t v = 0;
    if (!strcmp(type, "RMC") && n >= 10) {
        const bool active = !strcmp(f[2], "A");
        if (active) {
            int32_t lat, lon;
            if (!coordinate(f[3], f[4], lat) || !coordinate(f[5], f[6], lon)) return false;
            fix_.lat = lat;
            fix_.lon = lon;
            fix_.speedCkmh = decimal(f[7], 2, v) && v >= 0 ? static_cast<uint32_t>(v * 1852 / 1000) : 0; // knots
            fix_.courseCdeg = decimal(f[8], 2, v) ? static_cast<int32_t>(v) : 0;
        }
        fix_.valid = active;
        if (strlen(f[1]) >= 6 && digits(f[1], 6) && strlen(f[9]) == 6 && digits(f[9], 6)) {
            const uint32_t t = unixTime(2000 + two(f[9] + 4), two(f[9] + 2), two(f[9]), two(f[1]), two(f[1] + 2),
                                        two(f[1] + 4));
            if (t) fix_.utc = t;
        }
        return true;
    }
    if (!strcmp(type, "GSV")) return satellites(f, n);
    if (!strcmp(type, "GGA") && n >= 10) {
        const unsigned quality = *f[6] ? static_cast<unsigned>(*f[6] - '0') : 0;
        fix_.sats = decimal(f[7], 0, v) && v >= 0 && v < 100 ? static_cast<uint8_t>(v) : 0;
        fix_.hdopCenti = decimal(f[8], 2, v) && v >= 0 && v < 65535 ? static_cast<uint16_t>(v) : 0;
        if (quality > 0 && decimal(f[9], 2, v)) {
            fix_.altCm = static_cast<int32_t>(v);
            fix_.hasAlt = true;
            fix_.geoidCm = n >= 12 && decimal(f[11], 2, v) ? static_cast<int32_t>(v) : 0;
        }
        return true;
    }
    return false;
}
}
