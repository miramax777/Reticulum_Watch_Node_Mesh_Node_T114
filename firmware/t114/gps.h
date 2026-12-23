#pragma once
#include <stdint.h>
#include "nmea.h"

// The T114's GPS module (L76K on the GPS connector, 13 Dec 2026), loop task only.
// Power: VEXT (P0.21) high, STANDBY (P1.02) high = awake, RESET (P1.06) high = running.
// NMEA at 9600 baud on Serial2: module TX to P1.05 (pin 37), module RX to P1.07 (pin 39),
// as the Heltec variant and Meshtastic's T114 variant have it. If no byte arrives for
// 5 s the two pins are swapped (a module wired the other way round) and tried again.
// Switched off (SET gps=0) the pins float, so nothing feeds the unpowered module.
namespace reticulim {
struct GpsState {
    bool enabled = false;      // gps=1
    bool data = false;         // NMEA bytes seen since power-up
    bool swapped = false;      // RX on pin 39, TX on pin 37
    bool current = false;      // a fix newer than GpsCurrentMs
    uint32_t ageS = 0;         // seconds since the last fix (if there was one)
    bool everFixed = false;
    GpsFix fix;
    uint32_t sentences = 0, errors = 0;
};
constexpr uint32_t GpsCurrentMs = 30000;

void gpsSetEnabled(bool on);  // power up (and start listening) or power down
void gpsPoll();               // reads the NMEA bytes; sets the clock from the first fix
GpsState gpsState();
}
