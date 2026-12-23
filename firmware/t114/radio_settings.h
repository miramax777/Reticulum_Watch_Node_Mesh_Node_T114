#pragma once
#include <stddef.h>
#include <stdint.h>

// Radio settings of the node (11 Dec 2026): frequency, bandwidth, spreading factor, coding
// rate, TX power and airtime limit. Kept on the ring log (record ring::Config, kind 1),
// changed with SET on the console or from the watch, applied at once (radio.cpp).
// Arduino-free; host test: host/radio_test.cpp.
namespace reticulim {
struct RadioSettings {
    uint32_t frequency = 868300000; // Hz
    uint32_t bandwidth = 125000;    // Hz, one of the SX1262 steps (radioBandwidths)
    uint8_t sf = 7;                 // 5..12
    uint8_t cr = 5;                 // 5..8 for 4/5..4/8
    int8_t txPower = 14;            // dBm, -9..22 (SX1262)
    uint16_t airtimeTenths = 10;    // airtime limit per hour, 0.1 %: 10 = 1.0 %
    bool operator==(const RadioSettings& o) const {
        return frequency == o.frequency && bandwidth == o.bandwidth && sf == o.sf && cr == o.cr &&
               txPower == o.txPower && airtimeTenths == o.airtimeTenths;
    }
    bool operator!=(const RadioSettings& o) const { return !(*this == o); }
};

// The SX1262 bandwidths, Hz (7.8 to 500 kHz).
extern const uint32_t radioBandwidths[10];

// Valid settings: nullptr, else the name of the first bad field ("freq", "bw", ...).
const char* radioSettingsError(const RadioSettings& s);

// As RNode_Firmware updateBitrate() (Utilities.h, 56775c5), so the node and a stock RNode
// with the same settings agree: bit rate (also Python RNS's RNodeInterface figure) and a
// preamble of about 24 ms, at least 18 symbols (6 ms less above 30 kbit/s).
uint32_t radioBitrate(const RadioSettings& s);
uint16_t radioPreamble(const RadioSettings& s);

// EU 863-870 MHz rules for non-specific short range devices (ERC/REC 70-03 annex 1, ETSI
// EN 300 220): sub-band, duty cycle and ERP. The whole channel (frequency +- bandwidth/2)
// must lie inside one sub-band.
struct BandRule {
    uint32_t low, high;       // Hz
    uint16_t dutyTenths;      // 0.1 %
    int8_t maxDbm;            // ERP
};
const BandRule* radioBand(const RadioSettings& s);

// Warnings, not refusals (the user's choice, 11 Dec 2026): bits of RadioWarn.
enum RadioWarn : uint8_t { WarnBand = 1, WarnAirtime = 2, WarnPower = 4 };
uint8_t radioWarnings(const RadioSettings& s);

// "freq=868300000 bw=125000 sf=7 cr=5 txp=14 air=1.0 rule=1.0/14 warn=-": the reply of
// CONFIG and SET. rule = duty cycle %/max dBm of the sub-band or "none"; warn = band,
// airtime, power separated by commas, or "-". Returns the length (cut to cap).
size_t radioSettingsText(const RadioSettings& s, char* out, size_t cap);

// Applies "key=value ..." to s: freq (Hz, or MHz with a decimal point), bw (Hz, or kHz
// below 1000: 125, 62.5, 7.8), sf, cr (5..8 or 4/5..4/8), txp (dBm), air (percent, one
// decimal). "defaults" first resets s. On error returns false with *bad = the token; s is
// unchanged then. Validity of the result is checked by radioSettingsError.
bool radioSettingsParse(const char* args, RadioSettings& s, const char** bad);

// Ring record payload: kind 1 | version 1 | frequency (4) | bandwidth (4) | sf | cr |
// txPower | airtime (2), little-endian. Unpack checks the version and the values.
constexpr uint8_t ConfigRadio = 1;
constexpr size_t RadioRecordSize = 15;
size_t radioSettingsPack(const RadioSettings& s, uint8_t out[RadioRecordSize]);
bool radioSettingsUnpack(const uint8_t* data, size_t size, RadioSettings& s);
}
