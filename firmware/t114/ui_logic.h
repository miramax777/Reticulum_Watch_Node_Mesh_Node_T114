#pragma once
#include <stdint.h>

// What the node's screen shows and what the USER button does (11 Dec 2026), without
// Arduino: screen.cpp feeds it the button level and the pairing events and draws the
// screen it asks for. Host test: host/ui_test.cpp.
//
// The user's rules:
// - The screen is off unless something was asked for.
// - Pairing (Numeric Comparison): a press shows the 6 digits; holding USER for HoldMs
//   while the digits are on the screen confirms. The press that brought the digits up
//   cannot confirm (it was pressed without seeing them).
// - Otherwise a press shows the saved radio settings for ConfigMs.
// - Silent mode (13 Dec 2026): presses outside pairing show nothing; the pairing code still
//   comes up on a press, or pairing would need the console.
namespace reticulim {
class UserButton {
public:
    enum Event : uint8_t { None, Press, Release, Hold };
    static constexpr uint32_t DebounceMs = 30;
    static constexpr uint32_t HoldMs = 2000;
    // Call every few milliseconds with the raw level (true = pressed). At most one event.
    Event update(uint32_t now, bool pressed);
    bool down() const { return stable_; }
    uint32_t heldMs(uint32_t now) const { return stable_ ? now - since_ : 0; }

private:
    bool raw_ = false, stable_ = false, held_ = false;
    uint32_t changed_ = 0, since_ = 0;
};

class Ui {
public:
    enum Screen : uint8_t { Off, Config, Code, Confirmed, Paired, Failed };
    static constexpr uint32_t ConfigMs = 10000;
    static constexpr uint32_t ResultMs = 3000;
    static constexpr uint32_t ConfirmedMaxMs = 30000;

    void pairingStart(uint32_t now, const char digits[6]);
    // Pairing over: from Bluefruit's PAIR_COMPLETE (ok = status 0) or a declined/timed-out
    // comparison (ok = false). Shows the result unless the screen is off.
    void pairingEnd(uint32_t now, bool ok);
    void button(uint32_t now, UserButton::Event event);
    void tick(uint32_t now);
    void setSilent(uint32_t now, bool silent);

    Screen screen() const { return screen_; }
    bool pairing() const { return pairing_; }
    bool confirmed() const { return confirmed_; } // the BLE task's answer to the comparison
    bool armed() const { return armed_; }         // this press may confirm (progress bar)
    const char* digits() const { return digits_; }
    // Screen changed since the last call (redraw).
    bool changed() {
        const bool c = changed_;
        changed_ = false;
        return c;
    }

private:
    void show(uint32_t now, Screen s);
    Screen screen_ = Off;
    bool pairing_ = false, confirmed_ = false, armed_ = false, changed_ = false, silent_ = false;
    uint32_t shownAt_ = 0;
    char digits_[7] = {};
};
}
