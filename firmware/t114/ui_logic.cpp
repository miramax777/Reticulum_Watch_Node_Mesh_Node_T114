#include "ui_logic.h"
#include <string.h>

namespace reticulim {
UserButton::Event UserButton::update(uint32_t now, bool pressed) {
    if (pressed != raw_) {
        raw_ = pressed;
        changed_ = now;
    }
    if (raw_ != stable_ && now - changed_ >= DebounceMs) {
        stable_ = raw_;
        since_ = now;
        held_ = false;
        return stable_ ? Press : Release;
    }
    if (stable_ && !held_ && now - since_ >= HoldMs) {
        held_ = true;
        return Hold;
    }
    return None;
}

void Ui::show(uint32_t now, Screen s) {
    if (s != screen_) changed_ = true;
    screen_ = s;
    shownAt_ = now;
}

void Ui::pairingStart(uint32_t now, const char digits[6]) {
    pairing_ = true;
    confirmed_ = false;
    armed_ = false;
    memcpy(digits_, digits, 6);
    digits_[6] = 0;
    // Nothing on the screen yet: the digits only after a press. A config screen that is
    // on goes off, so the digits never appear without a press.
    if (screen_ != Off) show(now, Off);
}

void Ui::pairingEnd(uint32_t now, bool ok) {
    const bool wasPairing = pairing_;
    pairing_ = false;
    armed_ = false;
    if (!ok) confirmed_ = false;
    if (screen_ == Code || screen_ == Confirmed || (wasPairing && confirmed_)) show(now, ok ? Paired : Failed);
    memset(digits_, 0, sizeof(digits_));
}

void Ui::button(uint32_t now, UserButton::Event event) {
    switch (event) {
    case UserButton::Press:
        if (pairing_ && !confirmed_) {
            if (screen_ == Code) {
                armed_ = true; // a new press with the digits in view
                changed_ = true;
            } else {
                show(now, Code);
            }
        } else if (!pairing_ && !silent_) {
            show(now, Config); // also restarts its time
            changed_ = true;
        }
        break;
    case UserButton::Hold:
        if (pairing_ && armed_ && screen_ == Code && !confirmed_) {
            confirmed_ = true;
            armed_ = false;
            show(now, Confirmed);
        }
        break;
    case UserButton::Release:
        if (armed_) changed_ = true; // the progress bar goes away
        armed_ = false;
        break;
    case UserButton::None:
        break;
    }
}

void Ui::setSilent(uint32_t now, bool silent) {
    silent_ = silent;
    if (silent && (screen_ == Config || screen_ == Paired || screen_ == Failed)) show(now, Off);
}

void Ui::tick(uint32_t now) {
    if ((screen_ == Config && now - shownAt_ >= ConfigMs) ||
        ((screen_ == Paired || screen_ == Failed) && now - shownAt_ >= ResultMs) ||
        (screen_ == Confirmed && now - shownAt_ >= ConfirmedMaxMs)) // no PAIR_COMPLETE came
        show(now, Off);
}
}
