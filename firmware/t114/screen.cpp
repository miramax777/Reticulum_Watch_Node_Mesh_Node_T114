#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <stdio.h>
#include <string.h>
#include "radio.h"
#include "battery.h"
#include "font_cyr.h"
#include "radio_settings.h"
#include "screen.h"
#include "ui_logic.h"

// Wiring and power as the Heltec T114 examples (Heltec_nrf_lorawan, LoRaWan_TFT/display.cpp)
// and the HT-n5262 variant: SPI1 (SCK 40, MOSI 41), CS 11, DC 12, RST 2; the panel's VDD
// (pin 3) and backlight (pin 15) are switched on by driving them low.
namespace reticulim {
namespace {
Adafruit_ST7789 tft(&SPI1, PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
ScreenFill fillInfo;
bool begun; // screenBegin ran (not in safe mode)
UserButton button;
Ui ui;
bool powered;
uint32_t barDrawn; // millis() of the last progress bar update
int barWidth = -1;

// Pairing events from Bluefruit's task, taken over by the loop task.
volatile bool startPending, confirmedFlag;
volatile int8_t endPending = -1; // -1 none, 0 failed, 1 paired
char pendingDigits[6];

constexpr int Width = 240, Height = 135;

void powerOn() {
    if (powered) return;
    pinMode(PIN_TFT_VDD_CTL, OUTPUT);
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    digitalWrite(PIN_TFT_VDD_CTL, TFT_VDD_ENABLE);
    digitalWrite(PIN_TFT_LEDA_CTL, TFT_LEDA_ENABLE);
    tft.init(135, 240);
    tft.setRotation(3);
    tft.setSPISpeed(40000000);
    tft.setTextWrap(false);
    powered = true;
}

void powerOff() {
    if (!powered) return;
    SPI1.end();
    // As displayEnd() in the Heltec example: no pin may feed the unpowered panel.
    digitalWrite(PIN_TFT_CS, LOW);
    digitalWrite(PIN_TFT_DC, LOW);
    digitalWrite(PIN_TFT_RST, LOW);
    digitalWrite(PIN_TFT_VDD_CTL, !TFT_VDD_ENABLE);
    digitalWrite(PIN_TFT_LEDA_CTL, !TFT_LEDA_ENABLE);
    powered = false;
}

// UTF-8 text in cells of the classic font (6 x 8 pixels times size): ASCII and Latin
// look-alikes through the GFX font, other Cyrillic letters from font_cyr.cpp.
// right: the text stops before this x (whole cells only).
void line(int y, uint8_t size, uint16_t color, const char* text, bool center = false, int right = Width) {
    const int cell = 6 * size;
    const int width = static_cast<int>(utf8Chars(text)) * cell;
    int x = center ? (Width - width) / 2 : 4;
    if (x < 0) x = 0;
    uint32_t code;
    for (size_t step; (step = utf8Next(text, code)) != 0 && x + cell <= right; text += step, x += cell) {
        char ascii = '?';
        uint8_t rows[8];
        if (glyphFor(code, ascii, rows) == GlyphClassic) {
            tft.drawChar(x, y, ascii, color, ST77XX_BLACK, size);
            continue;
        }
        tft.fillRect(x, y, cell, 8 * size, ST77XX_BLACK);
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 5; ++c)
                if (rows[r] & (0x10 >> c)) tft.fillRect(x + c * size, y + r * size, size, size, color);
    }
}

void bandwidthText(uint32_t bw, char* out, size_t cap) {
    if (bw % 1000 == 0) snprintf(out, cap, "%luk", static_cast<unsigned long>(bw / 1000));
    else if (bw % 100 == 0) snprintf(out, cap, "%lu.%luk", static_cast<unsigned long>(bw / 1000),
                                     static_cast<unsigned long>(bw % 1000 / 100));
    else snprintf(out, cap, "%lu.%02luk", static_cast<unsigned long>(bw / 1000),
                  static_cast<unsigned long>(bw % 1000 / 10));
}

// Top right (14 Dec 2026): "GPS" and a location pin, green with a fix, yellow while the
// module searches. Drawn only while the GPS is on.
constexpr int GpsIconLeft = Width - 34;

void gpsIcon(bool fix) {
    const uint16_t color = fix ? ST77XX_GREEN : ST77XX_YELLOW;
    tft.setTextSize(1);
    tft.setTextColor(color, ST77XX_BLACK);
    tft.setCursor(GpsIconLeft, 6);
    tft.print("GPS");
    const int cx = Width - 8;
    tft.fillCircle(cx, 8, 6, color);
    tft.fillTriangle(cx - 5, 11, cx + 5, 11, cx, 18, color);
    tft.fillCircle(cx, 8, 2, ST77XX_BLACK);
}

void drawConfig() {
    const RadioStatus r = radioStatus();
    const RadioSettings& s = r.settings;
    ScreenInfo info;
    if (fillInfo) fillInfo(info);
    char text[32], bw[12];
    tft.fillScreen(ST77XX_BLACK);
    // The display name (Cyrillic through font_cyr.cpp); 20 cells fit the line, 16 next to the
    // GPS icon.
    line(2, 2, ST77XX_CYAN, info.name[0] ? info.name : "Reticulim T114", false, info.gps ? GpsIconLeft - 2 : Width);
    if (info.gps) gpsIcon(info.gpsFix);
    snprintf(text, sizeof(text), "%lu.%03lu MHz", static_cast<unsigned long>(s.frequency / 1000000),
             static_cast<unsigned long>(s.frequency / 1000 % 1000));
    line(21, 2, ST77XX_WHITE, text);
    bandwidthText(s.bandwidth, bw, sizeof(bw));
    snprintf(text, sizeof(text), "BW%s SF%u CR4/%u", bw, s.sf, s.cr);
    line(40, 2, ST77XX_WHITE, text);
    snprintf(text, sizeof(text), "TX %ddBm AIR %u.%u%%", s.txPower, s.airtimeTenths / 10, s.airtimeTenths % 10);
    line(59, 2, ST77XX_WHITE, text);
    const uint32_t usedTenths = r.airtimeMs / 3600; // 0.1 % of an hour
    snprintf(text, sizeof(text), "used %lu.%lu%% /hour", static_cast<unsigned long>(usedTenths / 10),
             static_cast<unsigned long>(usedTenths % 10));
    line(78, 2, ST77XX_WHITE, text);
    const BandRule* band = radioBand(s);
    const uint8_t warn = radioWarnings(s);
    if (warn & WarnBand) {
        line(97, 2, ST77XX_YELLOW, "! no EU sub-band");
    } else if (warn) {
        // above the sub-band's rule, at most 20 characters: "!air>10.0% pwr>27dBm"
        char air[12] = "", power[12] = "";
        if (warn & WarnAirtime) snprintf(air, sizeof(air), "air>%u.%u%% ", band->dutyTenths / 10, band->dutyTenths % 10);
        if (warn & WarnPower) snprintf(power, sizeof(power), "pwr>%ddBm", band->maxDbm);
        snprintf(text, sizeof(text), "!%s%s", air, power);
        line(97, 2, ST77XX_YELLOW, text);
    } else {
        snprintf(text, sizeof(text), "rule %u.%u%% %ddBm ok", band->dutyTenths / 10, band->dutyTenths % 10, band->maxDbm);
        line(97, 2, ST77XX_GREEN, text);
    }
    snprintf(text, sizeof(text), "watch %s msg %u ct %u", info.watch ? "on" : "-", info.messages, info.contacts);
    line(116, 2, ST77XX_WHITE, text);
    // Battery along the bottom edge (13 Dec 2026): length proportional to the charge,
    // red below 3 %, yellow up to 50 %, green above (battery_level.h).
    const Battery b = batteryRead();
    const BatteryColor kind = batteryColor(b.percent);
    const uint16_t color = kind == BatteryRed ? ST77XX_RED : kind == BatteryYellow ? ST77XX_YELLOW : ST77XX_GREEN;
    tft.fillRect(0, Height - 3, batteryBarWidth(b.percent, Width), 3, color);
}

void drawCode() {
    tft.fillScreen(ST77XX_BLACK);
    line(4, 2, ST77XX_YELLOW, "PAIRING", true);
    const char* d = ui.digits();
    char text[8];
    snprintf(text, sizeof(text), "%.3s %.3s", d, d + 3);
    line(30, 4, ST77XX_WHITE, text, true);
    line(76, 2, ST77XX_WHITE, "Same on the watch?", true);
    line(96, 2, ST77XX_WHITE, "Hold USER 2 s", true);
    barWidth = -1;
}

// While a confirming press is held: a bar filling in UserButton::HoldMs.
void drawBar() {
    const int full = 200;
    int width = 0;
    if (ui.armed()) {
        const uint32_t held = button.heldMs(millis());
        width = held >= UserButton::HoldMs ? full : static_cast<int>(held * full / UserButton::HoldMs);
    }
    if (width == barWidth) return;
    tft.fillRect(20, 118, full, 12, ST77XX_BLACK);
    if (width) tft.fillRect(20, 118, width, 12, ST77XX_GREEN);
    tft.drawRect(20, 118, full, 12, ui.armed() ? ST77XX_GREEN : ST77XX_BLACK);
    barWidth = width;
}

void drawResult(Ui::Screen s) {
    tft.fillScreen(ST77XX_BLACK);
    if (s == Ui::Confirmed) {
        line(30, 3, ST77XX_GREEN, "CONFIRMED", true);
        line(80, 2, ST77XX_WHITE, "finishing pairing", true);
    } else if (s == Ui::Paired) {
        line(45, 4, ST77XX_GREEN, "PAIRED", true);
    } else {
        line(45, 3, ST77XX_RED, "NOT PAIRED", true);
    }
}

void draw() {
    const Ui::Screen s = ui.screen();
    if (s == Ui::Off) {
        powerOff();
        return;
    }
    powerOn();
    switch (s) {
    case Ui::Config: drawConfig(); break;
    case Ui::Code: drawCode(); drawBar(); break;
    default: drawResult(s); break;
    }
}
}

void screenBegin(ScreenFill fill) {
    fillInfo = fill;
    begun = true;
    pinMode(PIN_BUTTON1, INPUT_PULLUP); // USER, pressed = LOW
    pinMode(PIN_TFT_VDD_CTL, OUTPUT);
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    digitalWrite(PIN_TFT_VDD_CTL, !TFT_VDD_ENABLE); // off until something is shown
    digitalWrite(PIN_TFT_LEDA_CTL, !TFT_LEDA_ENABLE);
}

void screenSetSilent(bool silent) {
    ui.setSilent(millis(), silent);
    if (ui.changed()) draw();
}

void screenPoll() {
    if (!begun) return;
    const uint32_t now = millis();
    taskENTER_CRITICAL();
    const bool start = startPending;
    const int8_t end = endPending;
    char digits[6];
    memcpy(digits, pendingDigits, sizeof(digits));
    startPending = false;
    endPending = -1;
    taskEXIT_CRITICAL();
    if (start) ui.pairingStart(now, digits);
    if (end >= 0) ui.pairingEnd(now, end == 1);
    ui.button(now, button.update(now, digitalRead(PIN_BUTTON1) == LOW));
    ui.tick(now);
    confirmedFlag = ui.pairing() && ui.confirmed();
    if (ui.changed()) {
        draw();
        barDrawn = now;
    } else if (ui.screen() == Ui::Code && powered && now - barDrawn >= 50) {
        drawBar();
        barDrawn = now;
    }
}

void uiPairingStart(const uint8_t digits[6]) {
    taskENTER_CRITICAL();
    memcpy(pendingDigits, digits, sizeof(pendingDigits));
    startPending = true;
    endPending = -1;
    confirmedFlag = false;
    taskEXIT_CRITICAL();
}

bool uiPairingConfirmed() { return confirmedFlag; }

void uiPairingEnd(bool ok) {
    taskENTER_CRITICAL();
    endPending = ok ? 1 : 0;
    taskEXIT_CRITICAL();
}
}
