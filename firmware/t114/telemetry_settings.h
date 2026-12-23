#pragma once
#include <stddef.h>
#include <stdint.h>
#include "telemetry.h"

// What the node puts into the telemetry it sends (SENDLOC, the watch's "send position";
// 15 Dec 2026). Kept on the ring (ring::Config, kind ConfigTelemetry), so it survives a
// reinstall of the watch app; the watch shows it on its telemetry screen. Position and
// time always go. Arduino-free; host test: host/gps_test.cpp.
namespace reticulim {
enum TelemetryPrecision : uint8_t { PrecisionExact = 0, Precision100m = 1, Precision1km = 2 };

struct TelemetrySettings {
    uint8_t precision = PrecisionExact;
    bool altitude = true, speed = true, course = true; // off: sent as 0
    bool battery = true;      // charge and "charging" (USB power present)
    bool temperature = false; // the nRF52 die sensor: the board, not the air
    bool signal = false;      // RSSI/SNR the node last heard from the recipient, in the text
    bool status = false;      // the status text below
    bool node = false;        // heap and ring use (Sideband: RAM and NVM)
    char text[33] = {};       // status, UTF-8, at most 32 bytes
    bool operator==(const TelemetrySettings& o) const;
    bool operator!=(const TelemetrySettings& o) const { return !(*this == o); }
};

// "prec=0 alt=1 spd=1 crs=1 bat=1 temp=0 sig=0 status=0 node=0 text=<hex>" (reply of TEL)
size_t telemetrySettingsText(const TelemetrySettings& s, char* out, size_t cap);

// TEL arguments: the keys above with 0/1 (prec 0..2), text=<UTF-8 as hex> (empty: none),
// "defaults". On error false, *bad = the token, s unchanged.
bool telemetrySettingsParse(const char* args, TelemetrySettings& s, const char** bad);

// Rounds the position to the precision (0.001 deg ~ 111 m, 0.01 deg ~ 1.1 km of latitude),
// raises the accuracy to match, and zeroes what is switched off.
void telemetryApply(const TelemetrySettings& s, Position& p);

// What the RNS side and the board add (TelemetryExtras in telemetry.h) is chosen by the
// settings in node.cpp.

constexpr uint8_t ConfigTelemetry = 4;
constexpr size_t TelemetryRecordMax = 4 + 32; // kind | version | precision | flags | text
size_t telemetrySettingsPack(const TelemetrySettings& s, uint8_t out[TelemetryRecordMax]);
bool telemetrySettingsUnpack(const uint8_t* data, size_t size, TelemetrySettings& s);
}
