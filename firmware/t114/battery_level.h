#pragma once
#include <stdint.h>

// Battery level of the node (13 Dec 2026): charge from the cell voltage and the screen's
// battery bar. Arduino-free; the measurement is in battery.cpp, host test host/ui_test.cpp.
namespace reticulim {
// Open-circuit voltage of a 1S LiPo at 100 %, 90 %, ... 0 %, in mV: a typical curve, the
// same points as the default OCV table of Meshtastic. Under load or while charging the
// reading is off by some percent; for a gauge on a bench node that is good enough.
constexpr uint16_t BatteryOcvMv[11] = {4190, 4050, 3990, 3890, 3800, 3720, 3630, 3530, 3420, 3300, 3100};

// 0..100, linear between the points.
inline uint8_t batteryPercent(uint16_t mv) {
    if (mv >= BatteryOcvMv[0]) return 100;
    if (mv <= BatteryOcvMv[10]) return 0;
    for (unsigned i = 1; i < 11; ++i) {
        if (mv >= BatteryOcvMv[i]) {
            const uint32_t span = BatteryOcvMv[i - 1] - BatteryOcvMv[i];
            const uint32_t above = mv - BatteryOcvMv[i];
            return static_cast<uint8_t>((10 - i) * 10 + (above * 10 + span / 2) / span);
        }
    }
    return 0;
}

// The user's colours: red below 3 %, yellow from 3 % to 50 %, green above 50 %.
enum BatteryColor : uint8_t { BatteryRed, BatteryYellow, BatteryGreen };
inline BatteryColor batteryColor(uint8_t percent) {
    return percent < 3 ? BatteryRed : percent <= 50 ? BatteryYellow : BatteryGreen;
}

// Bar length for the full width: proportional, at least one pixel so an empty cell still
// shows a red mark in the left corner.
inline int batteryBarWidth(uint8_t percent, int full) {
    const int width = full * (percent > 100 ? 100 : percent) / 100;
    return width < 1 ? 1 : width;
}
}
