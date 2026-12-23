#pragma once
#include <stdint.h>
#include "battery_level.h"

// Battery voltage of the T114 (13 Dec 2026). As the Heltec examples (LoRaWan_TFT
// batteryInMV) and the HT-n5262 variant: the divider on PIN_BAT_ADC (4) is switched on by
// PIN_BAT_ADC_CTL (6) high, read against the internal 3.0 V range, times BAT_AMPLIFY (4.9).
// Loop task only (it waits 10 ms for the divider). With USB and no cell the charger's
// output is measured, so the value means little then.
namespace reticulim {
struct Battery {
    uint16_t mv = 0;
    uint8_t percent = 0;
};
Battery batteryRead();
}
