#include <Arduino.h>
#include "gps.h"
#include "rns_node.h"

namespace reticulim {
namespace {
constexpr uint8_t PinRx = PIN_SERIAL2_RX;  // 37, P1.05: the module's TX
constexpr uint8_t PinTx = PIN_SERIAL2_TX;  // 39, P1.07: the module's RX
constexpr uint8_t PinStandby = 32 + 2;     // P1.02, high: awake
constexpr uint8_t PinReset = 32 + 6;       // P1.06, low for 100 ms resets the L76K
constexpr uint32_t SwapAfterMs = 5000;

bool enabled, powered, data, swapped, everFixed, clockSet;
uint32_t listenSince, lastFixMs;
NmeaParser parser;

// "$<body>*<checksum>\r\n" to the module.
void command(const char* body) {
    uint8_t sum = 0;
    for (const char* p = body; *p; ++p) sum ^= static_cast<uint8_t>(*p);
    char tail[8];
    snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
    Serial2.write('$');
    Serial2.write(body);
    Serial2.write(tail);
}

void listen() {
    Serial2.end();
    if (swapped) Serial2.setPins(PinTx, PinRx);
    else Serial2.setPins(PinRx, PinTx);
    Serial2.begin(9600);
    listenSince = millis();
}

void powerUp() {
    pinMode(PIN_VEXT_CTL, OUTPUT);
    digitalWrite(PIN_VEXT_CTL, VEXT_ENABLE);
    pinMode(PinStandby, OUTPUT);
    digitalWrite(PinStandby, HIGH);
    pinMode(PinReset, OUTPUT);
    digitalWrite(PinReset, HIGH);
    powered = true;
    data = false;
    swapped = false;
    parser = NmeaParser();
    listen();
}

void powerDown() {
    Serial2.end();
    pinMode(PinRx, INPUT);
    pinMode(PinTx, INPUT);
    pinMode(PinStandby, INPUT);
    pinMode(PinReset, INPUT);
    digitalWrite(PIN_VEXT_CTL, !VEXT_ENABLE);
    powered = false;
    data = false;
}
}

void gpsSetEnabled(bool on) {
    if (on == enabled) return;
    enabled = on;
    if (on) powerUp();
    else powerDown();
    if (Serial) Serial.println(on ? "# GPS on: waiting for NMEA on Serial2 (RX pin 37)" : "# GPS off");
}

void gpsPoll() {
    if (!powered) return;
    // A command can keep the loop busy for a while; 64 bytes per call keep each call short.
    for (int i = 0; i < 64 && Serial2.available(); ++i) {
        const int c = Serial2.read();
        if (c < 0) break;
        if (!data) {
            data = true;
            // RMC and GGA every second, GSV (satellites in view, for the GPS command) every 5 s, nothing
            // else (L76K/CASIC PCAS03; Meshtastic sends RMC+GGA only): about 250 instead of
            // ~600 bytes a second, for the 64-byte receive buffer of Serial2 when a command
            // holds the loop for a while.
            command("PCAS03,1,0,0,5,1,0,0,0,0,0,,,0,0");
            if (Serial) Serial.println(swapped ? "# GPS data on pin 39 (RX and TX swapped)" : "# GPS data on pin 37");
        }
        if (parser.feed(static_cast<char>(c)) && parser.fix().valid) {
            lastFixMs = millis();
            if (!everFixed) {
                everFixed = true;
                if (Serial) Serial.println("# GPS first fix");
            }
            // No watch yet: the GPS clock lets LXMF messages go out (timestamps).
            if (!clockSet && parser.fix().utc) {
                if (rnsStatus().clock) {
                    clockSet = true; // the watch was first
                } else if (rnsSetTime(parser.fix().utc)) {
                    clockSet = true;
                    if (Serial) Serial.println("# GPS time set the clock");
                }
            }
        }
    }
    if (!data && millis() - listenSince >= SwapAfterMs) {
        swapped = !swapped;
        listen();
    }
}

GpsState gpsState() {
    GpsState s;
    s.enabled = enabled;
    s.data = data;
    s.swapped = swapped;
    s.fix = parser.fix();
    s.everFixed = everFixed;
    const uint32_t age = millis() - lastFixMs;
    s.current = everFixed && s.fix.valid && age < GpsCurrentMs;
    s.ageS = everFixed ? age / 1000 : 0;
    s.sentences = parser.sentences();
    s.errors = parser.errors();
    return s;
}
}
