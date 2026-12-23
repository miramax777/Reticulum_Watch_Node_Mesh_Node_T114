#include "telemetry.h"
#include <string.h>
#include "lxmf_message.h"

namespace reticulim {
namespace {
struct Out {
    Out(uint8_t* out, size_t size) : p(out), cap(size) {}
    uint8_t* p;
    size_t cap, n = 0;
    bool ok = true;
    void byte(uint8_t b) {
        if (n < cap) p[n++] = b;
        else ok = false;
    }
    void be(uint32_t v, unsigned bytes) {
        for (unsigned i = bytes; i-- > 0;) byte(static_cast<uint8_t>(v >> (8 * i)));
    }
    // msgpack unsigned as umsgpack packs it: the shortest form
    void uint(uint32_t v) {
        if (v < 128) byte(static_cast<uint8_t>(v));
        else if (v < 256) { byte(0xcc); byte(static_cast<uint8_t>(v)); }
        else if (v < 65536) { byte(0xcd); be(v, 2); }
        else { byte(0xce); be(v, 4); }
    }
    void bin(const uint8_t* data, size_t size) {
        if (size < 256) { byte(0xc4); byte(static_cast<uint8_t>(size)); }
        else { byte(0xc5); be(static_cast<uint32_t>(size), 2); }
        for (size_t i = 0; i < size; ++i) byte(data[i]);
    }
    void float64(double v) {
        uint64_t bits;
        memcpy(&bits, &v, sizeof(bits));
        byte(0xcb);
        be(static_cast<uint32_t>(bits >> 32), 4);
        be(static_cast<uint32_t>(bits), 4);
    }
    void str(const char* text) { // UTF-8, as umsgpack packs a str
        const size_t n = strlen(text);
        if (n < 32) byte(static_cast<uint8_t>(0xa0 | n));
        else if (n < 256) { byte(0xd9); byte(static_cast<uint8_t>(n)); }
        else { byte(0xda); be(static_cast<uint32_t>(n), 2); }
        for (size_t i = 0; i < n; ++i) byte(static_cast<uint8_t>(text[i]));
    }
    void memoryEntry(const char* label, uint32_t capacity, uint32_t used) {
        byte(0x91);  // one entry
        byte(0x92);  // [label, [capacity, used]]
        str(label);
        byte(0x92);
        uint(capacity);
        uint(used);
    }
    void bin32(uint32_t v, unsigned bytes) { // struct.pack("!i"/"!I"/"!H") as msgpack bin
        uint8_t b[4];
        for (unsigned i = 0; i < bytes; ++i) b[i] = static_cast<uint8_t>(v >> (8 * (bytes - 1 - i)));
        bin(b, bytes);
    }
};

void put32(uint8_t* p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
}

Position positionFrom(const GpsFix& f, uint32_t now, int8_t battery) {
    Position p;
    p.lat = f.lat;
    p.lon = f.lon;
    // Sideband keeps the height above the ellipsoid (as Android reports it) and subtracts
    // the geoid itself when it shows the altitude; GGA gives it above sea level.
    p.altCm = f.hasAlt ? f.altCm + f.geoidCm : 0;
    p.speedCkmh = f.speedCkmh;
    p.courseCdeg = f.courseCdeg;
    // About 5 m per unit of HDOP (a common estimate for single-frequency receivers).
    const uint32_t accuracy = f.hdopCenti ? static_cast<uint32_t>(f.hdopCenti) * 5 : 2500;
    p.accuracyCm = static_cast<uint16_t>(accuracy > 65535 ? 65535 : accuracy);
    p.utc = f.utc;
    p.time = now;
    p.battery = battery;
    return p;
}

void positionPack(const Position& p, uint8_t out[PositionSize]) {
    put32(out, static_cast<uint32_t>(p.lat));
    put32(out + 4, static_cast<uint32_t>(p.lon));
    put32(out + 8, static_cast<uint32_t>(p.altCm));
    put32(out + 12, p.speedCkmh);
    put32(out + 16, static_cast<uint32_t>(p.courseCdeg));
    out[20] = static_cast<uint8_t>(p.accuracyCm);
    out[21] = static_cast<uint8_t>(p.accuracyCm >> 8);
    put32(out + 22, p.utc);
    put32(out + 26, p.time);
    out[30] = static_cast<uint8_t>(p.battery);
}

bool positionUnpack(const uint8_t* d, size_t size, Position& p) {
    if (!d || size < PositionSize) return false;
    p.lat = static_cast<int32_t>(le32(d));
    p.lon = static_cast<int32_t>(le32(d + 4));
    p.altCm = static_cast<int32_t>(le32(d + 8));
    p.speedCkmh = le32(d + 12);
    p.courseCdeg = static_cast<int32_t>(le32(d + 16));
    p.accuracyCm = static_cast<uint16_t>(d[20] | d[21] << 8);
    p.utc = le32(d + 22);
    p.time = le32(d + 26);
    p.battery = static_cast<int8_t>(d[30]);
    return p.lat >= -90000000 && p.lat <= 90000000 && p.lon >= -180000000 && p.lon <= 180000000;
}

size_t sidebandTelemetry(const Position& p, uint8_t* out, size_t cap) {
    return sidebandTelemetry(p, TelemetryExtras(), out, cap);
}

size_t sidebandTelemetry(const Position& p, const TelemetryExtras& x, uint8_t* out, size_t cap) {
    Out o{out, cap};
    const bool battery = p.battery >= 0 && p.battery <= 100;
    const bool info = x.info && *x.info;
    const unsigned entries = 2 + battery + x.hasTemperature + info + x.hasRam + x.hasNvm;
    o.byte(static_cast<uint8_t>(0x80 | entries));           // fixmap
    o.byte(0x01);                                            // SID_TIME
    o.uint(p.time ? p.time : p.utc);
    o.byte(0x02);                                            // SID_LOCATION
    o.byte(0x97);                                            // fixarray of 7
    o.bin32(static_cast<uint32_t>(p.lat), 4);
    o.bin32(static_cast<uint32_t>(p.lon), 4);
    o.bin32(static_cast<uint32_t>(p.altCm), 4);
    o.bin32(p.speedCkmh, 4);
    o.bin32(static_cast<uint32_t>(p.courseCdeg), 4);
    o.bin32(p.accuracyCm, 2);
    o.uint(p.utc);                                           // last_update
    if (battery) {
        o.byte(0x04);                                        // SID_BATTERY
        o.byte(0x93);
        o.uint(static_cast<uint32_t>(p.battery));            // charge_percent (round() takes ints)
        o.byte(x.charging ? 0xc3 : 0xc2);                    // charging: USB power present
        o.byte(0xc0);                                        // temperature: nil
    }
    if (x.hasTemperature) {
        o.byte(0x07);                                        // SID_TEMPERATURE: {"c": value}
        o.float64(x.temperatureC);
    }
    if (info) {
        o.byte(0x0f);                                        // SID_INFORMATION: {"contents": str}
        o.str(x.info);
    }
    if (x.hasRam) {                                          // SID_RAM: [[label, [capacity, used]]]
        o.byte(0x14);
        o.memoryEntry("Heap", x.ramCapacity, x.ramUsed);
    }
    if (x.hasNvm) {                                          // SID_NVM: the same shape
        o.byte(0x15);
        o.memoryEntry("Ring", x.nvmCapacity, x.nvmUsed);
    }
    return o.ok ? o.n : 0;
}

size_t lxmfTelemetryRequestFields(uint32_t timebase, uint8_t* out, size_t cap) {
    Out o{out, cap};
    o.byte(0x81); // {FIELD_COMMANDS:
    o.byte(0x09);
    o.byte(0x91); //   [{TELEMETRY_REQUEST:
    o.byte(0x81);
    o.byte(0x01);
    o.byte(0x92); //     [timebase, false]}]}
    o.uint(timebase);
    o.byte(0xc2);
    return o.ok ? o.n : 0;
}

namespace {
// A msgpack reader over one buffer: every call checks the bounds; a failed read leaves
// ok false (msgpackSkip, lxmf_message.h, skips what is not needed).
struct In {
    In(const uint8_t* data, size_t size) : d(data), n(size) {}
    const uint8_t* d;
    size_t n, pos = 0;
    bool ok = true;
    bool has(size_t k) const { return ok && pos <= n && k <= n - pos; }
    uint8_t peek() const { return has(1) ? d[pos] : 0xc1; }
    uint32_t be(size_t at, unsigned bytes) const {
        uint32_t v = 0;
        for (unsigned i = 0; i < bytes; ++i) v = v << 8 | d[at + i];
        return v;
    }
    bool skip() {
        const size_t k = has(1) ? msgpackSkip(d + pos, n - pos) : 0;
        if (!k) return ok = false;
        pos += k;
        return true;
    }
    // map or array header: the number of entries (pairs for a map)
    bool header(bool map, uint32_t& count) {
        if (!has(1)) return ok = false;
        const uint8_t t = d[pos];
        const uint8_t fix = map ? 0x80 : 0x90, b16 = map ? 0xde : 0xdc, b32 = map ? 0xdf : 0xdd;
        if ((t & 0xf0) == fix) { count = t & 0x0f; pos += 1; return true; }
        if (t == b16 && has(3)) { count = be(pos + 1, 2); pos += 3; return true; }
        if (t == b32 && has(5)) { count = be(pos + 1, 4); pos += 5; return true; }
        return ok = false;
    }
    bool nil() {
        if (peek() != 0xc0) return false;
        ++pos;
        return true;
    }
    // an integer or a float; false (and the object skipped) for anything else
    bool number(double& v) {
        if (!has(1)) return ok = false;
        const uint8_t t = d[pos];
        size_t k = 1;
        if (t <= 0x7f) v = t;
        else if (t >= 0xe0) v = static_cast<int8_t>(t);
        else if (t == 0xcc && has(2)) { v = d[pos + 1]; k = 2; }
        else if (t == 0xcd && has(3)) { v = be(pos + 1, 2); k = 3; }
        else if (t == 0xce && has(5)) { v = be(pos + 1, 4); k = 5; }
        else if (t == 0xcf && has(9)) { v = static_cast<double>(static_cast<uint64_t>(be(pos + 1, 4)) << 32 | be(pos + 5, 4)); k = 9; }
        else if (t == 0xd0 && has(2)) { v = static_cast<int8_t>(d[pos + 1]); k = 2; }
        else if (t == 0xd1 && has(3)) { v = static_cast<int16_t>(be(pos + 1, 2)); k = 3; }
        else if (t == 0xd2 && has(5)) { v = static_cast<int32_t>(be(pos + 1, 4)); k = 5; }
        else if (t == 0xd3 && has(9)) {
            v = static_cast<double>(static_cast<int64_t>(static_cast<uint64_t>(be(pos + 1, 4)) << 32 | be(pos + 5, 4)));
            k = 9;
        } else if (t == 0xca && has(5)) {
            const uint32_t bits = be(pos + 1, 4);
            float f;
            memcpy(&f, &bits, sizeof(f));
            v = f;
            k = 5;
        } else if (t == 0xcb && has(9)) {
            const uint64_t bits = static_cast<uint64_t>(be(pos + 1, 4)) << 32 | be(pos + 5, 4);
            memcpy(&v, &bits, sizeof(v));
            k = 9;
        } else {
            skip();
            return false;
        }
        pos += k;
        return true;
    }
    // bin or str: its bytes; false (and skipped) for anything else
    bool bytes(const uint8_t*& data, size_t& size) {
        if (!has(1)) return ok = false;
        const uint8_t t = d[pos];
        size_t header = 0, length = 0;
        if (t >= 0xa0 && t <= 0xbf) { header = 1; length = t & 0x1f; }
        else if ((t == 0xc4 || t == 0xd9) && has(2)) { header = 2; length = d[pos + 1]; }
        else if ((t == 0xc5 || t == 0xda) && has(3)) { header = 3; length = be(pos + 1, 2); }
        else if ((t == 0xc6 || t == 0xdb) && has(5)) { header = 5; length = be(pos + 1, 4); }
        else {
            skip();
            return false;
        }
        if (!has(header + length)) return ok = false;
        data = d + pos + header;
        size = length;
        pos += header + length;
        return true;
    }
};

// One element of the location: struct.pack bytes (signed or not, by the format), or a
// plain number (older Sideband: degrees, metres) times scale. false: unusable.
bool element(In& in, unsigned width, bool isSigned, double scale, double& out) {
    const uint8_t t = in.peek();
    const bool binary = (t >= 0xa0 && t <= 0xbf) || t == 0xc4 || t == 0xc5 || t == 0xc6 || t == 0xd9 || t == 0xda;
    if (binary) {
        const uint8_t* b;
        size_t k;
        if (!in.bytes(b, k) || k != width) return false;
        uint32_t v = 0;
        for (unsigned i = 0; i < width; ++i) v = v << 8 | b[i];
        if (isSigned && width == 4) out = static_cast<int32_t>(v);
        else if (isSigned && width == 2) out = static_cast<int16_t>(v);
        else out = v;
        return true;
    }
    if (in.nil()) return false;
    double v;
    if (!in.number(v)) return false;
    out = v * scale;
    return true;
}

bool array(uint8_t t) { return (t & 0xf0) == 0x90 || t == 0xdc || t == 0xdd; }

int32_t clamp32(double v) {
    return v < -2147483647.0 ? -2147483647 : v > 2147483647.0 ? 2147483647 : static_cast<int32_t>(v < 0 ? v - 0.5 : v + 0.5);
}
}

bool lxmfFieldsInfo(const uint8_t* fields, size_t size, FieldsInfo& out) {
    out = FieldsInfo();
    if (!fields || !size) return false;
    In in(fields, size);
    uint32_t count = 0;
    if (!in.header(true, count)) return false;
    out.count = count;
    for (uint32_t i = 0; i < count && in.ok; ++i) {
        double key;
        if (!in.number(key)) { // not an integer key: its value too
            in.skip();
            continue;
        }
        if (key == 0x02) {
            const uint8_t* b;
            size_t k;
            if (in.bytes(b, k)) {
                out.telemetry = b;
                out.telemetrySize = k;
            }
        } else if (key == 0x09) {
            out.commands = true;
            const size_t start = in.pos;
            uint32_t n = 0;
            if (in.header(false, n)) {
                for (uint32_t c = 0; c < n && in.ok; ++c) {
                    uint32_t m = 0;
                    if (!in.header(true, m)) break;
                    for (uint32_t j = 0; j < m && in.ok; ++j) {
                        double command;
                        if (in.number(command) && command == 0x01) out.telemetryRequest = true;
                        in.skip();
                    }
                }
            }
            if (!in.ok) { // a damaged command list: skip it whole
                in.ok = true;
                in.pos = start;
                in.skip();
            }
        } else {
            in.skip();
        }
    }
    return in.ok;
}

bool sidebandPosition(const uint8_t* telemetry, size_t size, Position& p) {
    p = Position();
    if (!telemetry || !size) return false;
    In in(telemetry, size);
    uint32_t count = 0;
    if (!in.header(true, count)) return false;
    bool located = false;
    double time = 0;
    for (uint32_t i = 0; i < count && in.ok; ++i) {
        double sensor;
        if (!in.number(sensor)) {
            in.skip();
            continue;
        }
        if (sensor == 0x01) { // SID_TIME
            if (!in.number(time)) time = 0;
        } else if (sensor == 0x02) { // SID_LOCATION
            uint32_t n = 0;
            if (!array(in.peek())) { // nil (no fix) or something else
                in.skip();
                continue;
            }
            if (!in.header(false, n)) break;
            double v[7] = {};
            bool good = n >= 6;
            // lat, lon (!i, 1e6), altitude (!i, 1e2), speed (!I, 1e2), bearing (!i, 1e2),
            // accuracy (!H, 1e2), last_update
            static const unsigned width[6] = {4, 4, 4, 4, 4, 2};
            static const bool sign[6] = {true, true, true, false, true, false};
            static const double scale[6] = {1e6, 1e6, 1e2, 1e2, 1e2, 1e2};
            for (uint32_t e = 0; e < n && in.ok; ++e) {
                if (e < 6) {
                    if (!element(in, width[e], sign[e], scale[e], v[e]) && e < 2) good = false;
                } else if (e == 6) {
                    if (!in.nil() && !in.number(v[6])) v[6] = 0;
                } else {
                    in.skip();
                }
            }
            if (!good) continue;
            if (v[0] < -90e6 || v[0] > 90e6 || v[1] < -180e6 || v[1] > 180e6) continue;
            p.lat = clamp32(v[0]);
            p.lon = clamp32(v[1]);
            p.altCm = clamp32(v[2]);
            p.speedCkmh = v[3] > 0 ? static_cast<uint32_t>(clamp32(v[3])) : 0;
            p.courseCdeg = clamp32(v[4]);
            p.accuracyCm = static_cast<uint16_t>(v[5] < 0 ? 0 : v[5] > 65535 ? 65535 : v[5]);
            p.utc = v[6] > 0 && v[6] < 4294967295.0 ? static_cast<uint32_t>(v[6]) : 0;
            located = true;
        } else if (sensor == 0x04) { // SID_BATTERY: [percent, charging, temperature]
            uint32_t n = 0;
            if (!array(in.peek())) {
                in.skip();
                continue;
            }
            if (!in.header(false, n)) break;
            for (uint32_t e = 0; e < n && in.ok; ++e) {
                double percent;
                if (e) in.skip();
                else if (in.number(percent) && percent >= 0 && percent <= 100) p.battery = static_cast<int8_t>(percent + 0.5);
            }
        } else {
            in.skip();
        }
    }
    p.time = time > 0 && time < 4294967295.0 ? static_cast<uint32_t>(time) : 0;
    return in.ok && located;
}

size_t lxmfTelemetryFields(const uint8_t* telemetry, size_t size, uint8_t* out, size_t cap) {
    Out o{out, cap};
    o.byte(0x81); // {FIELD_TELEMETRY: bin}
    o.byte(0x02);
    o.bin(telemetry, size);
    return o.ok ? o.n : 0;
}
}
