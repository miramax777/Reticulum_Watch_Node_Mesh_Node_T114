#pragma once
#include <stddef.h>
#include <stdint.h>
#include "nmea.h"

// Position for Sideband (13 Dec 2026): the LXMF field FIELD_TELEMETRY (0x02) as Sideband's
// Telemeter packs it (sbapp/sideband/sense.py, 709a5c8): a msgpack map
//   {0x01 time: <Unix seconds>,
//    0x02 location: [lat, lon, alt, speed, bearing, accuracy as big-endian bytes, last_update],
//    0x04 battery: [percent, charging, nil]}
// lat/lon degrees * 1e6 (int32), altitude m * 100 (int32), speed km/h * 100 (uint32),
// bearing degrees * 100 (int32), accuracy m * 100 (uint16). Sideband keeps it as the
// sender's telemetry and shows the position on its map (also from non-trusted peers by
// default: telemetry_receive_trusted_only = False). Arduino-free; host test:
// host/gps_test.cpp, against Sideband itself in host/check_send.py.
namespace reticulim {
// A position as it goes into the queue record of SENDLOC: 31 bytes, little-endian.
struct Position {
    int32_t lat = 0, lon = 0, altCm = 0; // altitude above the WGS84 ellipsoid
    uint32_t speedCkmh = 0;
    int32_t courseCdeg = 0;
    uint16_t accuracyCm = 0;
    uint32_t utc = 0;      // time of the fix (Sideband: last_update)
    uint32_t time = 0;     // when SENDLOC took it (Sideband: the telemetry time); 0: utc
    int8_t battery = -1;   // percent, -1: unknown
};
constexpr size_t PositionSize = 31;
Position positionFrom(const GpsFix& fix, uint32_t now, int8_t battery);
void positionPack(const Position& p, uint8_t out[PositionSize]);
bool positionUnpack(const uint8_t* data, size_t size, Position& p);

// More of what Sideband shows in its telemetry card (15 Dec 2026, telemetry_settings.h
// decides what goes): "charging" with the battery, temperature (°C), an information text
// (UTF-8: the status and the signal), heap and ring use (Sideband: RAM and NVM, bytes).
struct TelemetryExtras {
    bool charging = false;
    bool hasTemperature = false;
    double temperatureC = 0;
    const char* info = nullptr;
    bool hasRam = false, hasNvm = false;
    uint32_t ramCapacity = 0, ramUsed = 0, nvmCapacity = 0, nvmUsed = 0;
};

// Sideband telemetry bytes; returns the size, 0 if out is too small.
size_t sidebandTelemetry(const Position& p, uint8_t* out, size_t cap);
size_t sidebandTelemetry(const Position& p, const TelemetryExtras& extras, uint8_t* out, size_t cap);
constexpr size_t TelemetryMax = 176; // the largest with every extra (a 64-byte information text): 169

// The LXMF fields map {0x02: bin(telemetry)} as umsgpack packs it: LXMF hashes the payload
// re-packed with umsgpack, so these bytes must be exactly what it would produce.
size_t lxmfTelemetryFields(const uint8_t* telemetry, size_t size, uint8_t* out, size_t cap);

// ---- incoming (20 Dec 2026): positions others send -----------------------------------------
// What the fields map of a received LXMF message carries (LXMF field ids):
// FIELD_TELEMETRY 0x02 (Sideband's "send telemetry", "embed telemetry to all trusted", the
// answer to a telemetry request, our own beacon), FIELD_COMMANDS 0x09 (a request).
struct FieldsInfo {
    unsigned count = 0;                 // entries in the map
    const uint8_t* telemetry = nullptr; // the bytes of FIELD_TELEMETRY (bin or str)
    size_t telemetrySize = 0;
    bool commands = false;              // FIELD_COMMANDS present
    bool telemetryRequest = false;      // ... with TELEMETRY_REQUEST (0x01) in it
};
// false if fields is not a msgpack map.
bool lxmfFieldsInfo(const uint8_t* fields, size_t size, FieldsInfo& out);

// The location of Sideband telemetry bytes (the map above: 0x01 time, 0x02 location as
// struct-packed bins, or as plain numbers in degrees, metres, km/h; 0x04 battery) into p:
// lat/lon degrees * 1e6, altitude cm (above the ellipsoid, as sent), speed km/h * 100,
// course degrees * 100, accuracy cm, utc = last_update, time = the telemetry time,
// battery percent or -1. false without a usable location (none, nil, out of range).
bool sidebandPosition(const uint8_t* telemetry, size_t size, Position& p);

// The fields of a telemetry request as Sideband sends it (sideband/core.py,
// request_latest_telemetry): {FIELD_COMMANDS: [{TELEMETRY_REQUEST: [timebase, false]}]},
// false = not a collector request: the peer answers with its own latest telemetry, if it
// allows requests from us (Sideband: "allow requests" in the conversation, or from all
// trusted). As umsgpack packs it.
size_t lxmfTelemetryRequestFields(uint32_t timebase, uint8_t* out, size_t cap);
constexpr size_t TelemetryRequestMax = 12;
}
