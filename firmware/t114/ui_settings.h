#pragma once
#include <stddef.h>
#include <stdint.h>
#include "radio_settings.h"

// Light settings of the node (13 Dec 2026): brightness of the green LED, which blinks while
// received messages wait in the inbox, and the silent mode (LED off, the screen only for a
// pairing code); since the same day also the GPS power (gps.h). Kept on the ring
// (ring::Config, kind ConfigUi), set with SET together with the radio settings.
// Arduino-free; host test: host/radio_test.cpp.
namespace reticulim {
struct UiSettings {
    uint8_t led = 30;    // percent, 0 = never on
    bool silent = false; // no LED, no screen except the pairing code
    bool gps = false;    // GPS module powered (~30 mA more: Heltec lists 20 mA TFT on, 51 mA with GPS);
                         // off by default since 14 Dec 2026, switched on with SET gps=1 or from the watch
    bool operator==(const UiSettings& o) const { return led == o.led && silent == o.silent && gps == o.gps; }
    bool operator!=(const UiSettings& o) const { return !(*this == o); }
};

// "led=30 silent=0 gps=1"
size_t uiSettingsText(const UiSettings& s, char* out, size_t cap);

// SET arguments for both: led=0..100, silent=0|1|on|off, gps=0|1|on|off go to ui, every
// other key=value to
// the radio (radioSettingsParse); "defaults" resets both. On error false, *bad = the token,
// and neither is changed.
bool settingsParse(const char* args, RadioSettings& radio, UiSettings& ui, const char** bad);

// LED duty (0..255) for a brightness percent: squared, so the steps look even to the eye;
// at least 1 above 0 %.
uint8_t ledDuty(uint8_t percent);

constexpr uint8_t ConfigUi = 3;
// kind | version 2 | led | silent | gps; version 1 (4 bytes, before gps) reads with gps off.
constexpr size_t UiRecordSize = 5;
size_t uiSettingsPack(const UiSettings& s, uint8_t out[UiRecordSize]);
bool uiSettingsUnpack(const uint8_t* data, size_t size, UiSettings& s);
}
