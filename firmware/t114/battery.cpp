#include <Arduino.h>
#include "battery.h"

namespace reticulim {
Battery batteryRead() {
    pinMode(PIN_BAT_ADC_CTL, OUTPUT);
    digitalWrite(PIN_BAT_ADC_CTL, HIGH); // divider on
    analogReadResolution(12);
    analogReference(AR_INTERNAL_3_0);
    // A x4.9 divider of high resistors (390k/100k would be ~80 kOhm seen from the pin): the
    // SAADC's default 3 us acquisition is rated for sources up to 10 kOhm, 40 us up to
    // 800 kOhm (nRF52840 spec, TACQ).
    analogSampleTime(40);
    delay(10); // let the divider settle (Heltec example)
    uint32_t sum = 0;
    constexpr unsigned Samples = 16;
    for (unsigned i = 0; i < Samples; ++i) sum += static_cast<uint32_t>(analogRead(PIN_BAT_ADC));
    digitalWrite(PIN_BAT_ADC_CTL, LOW); // no drain between readings
    Battery b;
    // counts * 3000 mV / 4096 * BAT_AMPLIFY, from the average
    const float mv = static_cast<float>(sum) / Samples * 3000.0f / 4096.0f * BAT_AMPLIFY;
    b.mv = static_cast<uint16_t>(mv + 0.5f);
    b.percent = batteryPercent(b.mv);
    return b;
}
}
