#pragma once
#include <stdint.h>

// The T114's 1.14" TFT (ST7789, 240x135) and its USER button (11 Dec 2026). The rules are in
// ui_logic.h; this part reads the button, powers the screen only while it shows something
// and draws. Everything runs in the Arduino loop task (screenPoll), except the pairing
// calls, which come from Bluefruit's task (nus_link.cpp).
namespace reticulim {
struct ScreenInfo {
    unsigned messages = 0, contacts = 0;
    bool watch = false; // a BLE link is up
    char name[33] = {}; // display name, UTF-8
    bool gps = false;    // GPS switched on (14 Dec 2026: an icon top right, none when off)
    bool gpsFix = false; // with a current fix (green icon; yellow while it searches)
};
using ScreenFill = void (*)(ScreenInfo& info);

void screenBegin(ScreenFill fill); // button pin; the screen stays off
void screenSetSilent(bool silent); // loop task: silent mode (ui_settings.h)
void screenPoll();                 // loop task, every pass

// Numeric Comparison (Bluefruit's task): start with the 6 ASCII digits, then poll for the
// user's confirmation (a 2 s hold of USER while the digits are shown), end with the result.
void uiPairingStart(const uint8_t digits[6]);
bool uiPairingConfirmed();
void uiPairingEnd(bool ok);
}
