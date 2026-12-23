#pragma once
#include <stddef.h>
#include <stdint.h>
#include "radio_settings.h"

// GPS beacon (16 Dec 2026): the node sends its position to a list of contacts at a fixed
// interval, also while the watch is closed. One pulse = one GPS reading and one telemetry
// (by the TEL settings), then one message per recipient, one after the other (the next
// after the previous one's proof or timeout: LoRa is half duplex, a proof arriving while
// the node sends the next message would be lost). Beacon messages carry no text, so
// Sideband updates the map without a notification; they are not repeated and never go
// through the flash queue (a pulse every few minutes would wear the queue pages out).
// Kept on the ring (ring::Config, kind ConfigBeacon). Arduino-free; host test:
// host/gps_test.cpp.
namespace reticulim {
constexpr unsigned BeaconMax = 8;
// The intervals offered (seconds): 1, 2, 5, 10, 15, 30, 60 min.
constexpr uint16_t BeaconIntervals[] = {60, 120, 300, 600, 900, 1800, 3600};
constexpr uint16_t BeaconDefaultInterval = 600;
// Still: skip a pulse while the position moved less than this since the last one sent,
// but send at least every BeaconStillEvery-th interval (a sign of life).
constexpr uint32_t BeaconStillMeters = 50;
constexpr unsigned BeaconStillEvery = 6;

struct BeaconSettings {
    uint16_t interval = BeaconDefaultInterval; // seconds, one of BeaconIntervals
    bool still = true;                         // skip pulses while not moving
    uint8_t count = 0;
    uint8_t to[BeaconMax][16] = {};            // lxmf.delivery destinations
    int find(const uint8_t hash[16]) const;    // index or -1
    bool add(const uint8_t hash[16]);          // false when full (already there: true)
    bool remove(const uint8_t hash[16]);       // false when not there
};

bool beaconIntervalValid(uint32_t seconds);

// "interval=600 still=1" (the settings part of the BEACON reply; the list follows apart).
size_t beaconSettingsText(const BeaconSettings& s, char* out, size_t cap);
// BEACON SET arguments: interval=<s> still=<0|1>. On error false, *bad = the token, s
// unchanged.
bool beaconSettingsParse(const char* args, BeaconSettings& s, const char** bad);

constexpr uint8_t ConfigBeacon = 5;
constexpr size_t BeaconRecordMax = 6 + 16 * BeaconMax; // kind | version | interval(2) | flags | count | hashes
size_t beaconSettingsPack(const BeaconSettings& s, uint8_t out[BeaconRecordMax]);
bool beaconSettingsUnpack(const uint8_t* data, size_t size, BeaconSettings& s);

// Bytes of the Reticulum packet for one beacon message with telemetry of this size: LXMF
// (source 16, signature 64, msgpack [time, title, content, {2: telemetry}]) encrypted for a
// single destination (ephemeral key 32, IV 16, padded data, HMAC 32) plus the header (19).
size_t beaconPacketSize(size_t telemetrySize);
// Airtime of that packet with these radio settings (one or two RNode frames), ms.
uint32_t beaconMessageMs(const RadioSettings& radio, size_t telemetrySize);
// How many recipients the beacon may have: its messages may use at most half of the
// airtime limit (the rest stays for messages, proofs and announces). 0..BeaconMax.
unsigned beaconCapacity(const RadioSettings& radio, uint32_t intervalS, size_t telemetrySize);
// Percent (rounded up) of the whole airtime limit that count recipients take (16 Dec
// 2026): up to 50 the beacon stays within its half.
unsigned beaconSharePercent(const RadioSettings& radio, uint32_t intervalS, unsigned count, size_t telemetrySize);
// A pulse over the airtime (more recipients than capacity, after the radio settings
// changed): this pulse goes to `allowed` of them, starting at *start, which then moves on
// so the next pulse serves the others. Fills out[] with indexes; returns their number.
unsigned beaconRotation(unsigned count, unsigned allowed, unsigned* start, unsigned out[]);

// Distance between two positions in micro-degrees, metres (equirectangular, good enough
// below a few km).
uint32_t beaconDistanceM(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2);
}
