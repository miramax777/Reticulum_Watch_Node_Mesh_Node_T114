#pragma once
#include <stddef.h>
#include <stdint.h>

// NMEA 0183 from the T114's GPS (L76K, 13 Dec 2026): RMC (position, speed, course, UTC date
// and time), GGA (fix quality, satellites, HDOP, altitude), any talker (GP, GN, BD, GL), and
// since 14 Dec GSV (satellites in view and their signal, per system): for "no fix" on the
// board it tells a module that sees no sky from one that hears satellites too weakly.
// Arduino-free; host test: host/gps_test.cpp.
namespace reticulim {
struct GpsFix {
    bool valid = false;      // the last RMC had status A
    int32_t lat = 0;         // degrees * 1e6, north positive
    int32_t lon = 0;         // degrees * 1e6, east positive
    int32_t altCm = 0;       // altitude above mean sea level, cm (GGA)
    int32_t geoidCm = 0;     // geoid above the WGS84 ellipsoid, cm (GGA); 0 if not given
    bool hasAlt = false;
    uint32_t speedCkmh = 0;  // km/h * 100 (Sideband's unit)
    int32_t courseCdeg = 0;  // degrees * 100
    uint16_t hdopCenti = 0;  // HDOP * 100
    uint8_t sats = 0;        // satellites in use (GGA)
    uint32_t utc = 0;        // Unix seconds of the last RMC with a date, 0: none yet
    uint8_t inView = 0;      // satellites in view, all systems (GSV)
    uint8_t snrMax = 0;      // best signal of them, dB-Hz (GSV; 0: none heard)
    bool hasView = false;    // a GSV came in
};

class NmeaParser {
public:
    // One received byte. True when a sentence with a good checksum changed the fix.
    bool feed(char c);
    const GpsFix& fix() const { return fix_; }
    uint32_t sentences() const { return sentences_; } // good sentences of any kind
    uint32_t errors() const { return errors_; }       // bad checksum or unreadable

private:
    bool sentence();
    bool satellites(const char* const* f, unsigned n);
    // GSV per system (talker GP, BD, GB, GL, GA, GQ): one cycle is 1..total sentences.
    struct Sky {
        char talker[2] = {};
        uint8_t inView = 0, snr = 0, building = 0;
    };
    Sky sky_[6];
    char line_[100] = {};
    size_t length_ = 0;
    bool inside_ = false;
    GpsFix fix_;
    uint32_t sentences_ = 0, errors_ = 0;
};

// The fix for the GPS command: "fix=1 lat=48.768724 lon=9.192387 alt=312.4m sats=7 view=12
// snr=38 hdop=1.20 speed=18.5km/h course=123.5 age=2s", without a fix "fix=0 sats=0
// view=9 snr=24 hdop=25.50" (view/snr only after a GSV; ageS: seconds since the last RMC
// with a fix). Returns the length.
size_t gpsFixText(const GpsFix& fix, bool current, uint32_t ageS, char* out, size_t cap);

// Unix seconds for a UTC date and time (no leap seconds), 0 for an invalid date.
uint32_t unixTime(unsigned year, unsigned month, unsigned day, unsigned hour, unsigned minute, unsigned second);
}
