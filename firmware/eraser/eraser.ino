// Reticulim storage eraser for the Heltec Mesh Node T114 (nRF52840 with the Adafruit UF2 bootloader).
//
// Flash this UF2 once before installing the Reticulim firmware on a node that ran any other
// firmware (Meshtastic, MeshCore, RNode, the factory firmware, unknown), or to start Reticulim
// from scratch. It erases every flash page between the end of the application area and the
// bootloader:
//   0xDE000-0xED000  Reticulim ring log (inbox, contacts, blocklist, settings), identity and
//                    outgoing queue - or whatever the previous firmware kept there
//   0xED000-0xF4000  InternalFS, the LittleFS of the Adafruit core (Bluefruit bonds, settings of
//                    the previous firmware)
// The MBR, the SoftDevice, the bootloader, its settings page and UICR are never touched. The old
// application code is left as it is; the next UF2 overwrites it.
//
// Afterwards it clears GPREGRET2 (Reticulim keeps its boot stage there, so a value left by another
// firmware could start the first boot in safe mode) and restarts into the UF2 bootloader: the
// HT-n5262 drive appears again, ready for the firmware. Running it again is harmless: blank pages
// are skipped.
//
// Status: green LED blinks fast while erasing, stays lit when done, blinks slowly on an error;
// the TFT shows the progress; a USB terminal (115200) gets the same lines.
// The SoftDevice is not enabled (no Bluefruit), so the NVMC is used directly.
#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

namespace {

constexpr uint32_t PageSize = 4096;
constexpr uint32_t EraseStart = 0xDE000;    // first page after the application area (t114.ld)
constexpr uint32_t DefaultBootloader = 0xF4000;
constexpr uint8_t LedOn = LOW;              // the T114's green LED (P1.03) is active low
constexpr uint8_t LedOff = HIGH;

Adafruit_ST7789 tft(&SPI1, PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
bool screen;

void screenBegin() {
    pinMode(PIN_TFT_VDD_CTL, OUTPUT);
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    digitalWrite(PIN_TFT_VDD_CTL, TFT_VDD_ENABLE);
    digitalWrite(PIN_TFT_LEDA_CTL, TFT_LEDA_ENABLE);
    delay(20);
    tft.init(135, 240);
    tft.setRotation(3);
    tft.setTextWrap(false);
    tft.fillScreen(ST77XX_BLACK);
    screen = true;
}

void show(uint8_t row, uint16_t color, const char* text) {
    Serial.println(text);
    if (!screen) return;
    tft.fillRect(0, 4 + row * 26, 240, 24, ST77XX_BLACK);
    tft.setTextSize(2);
    tft.setTextColor(color, ST77XX_BLACK);
    tft.setCursor(4, 8 + row * 26);
    tft.print(text);
}

void progress(uint32_t done, uint32_t total) {
    if (!screen || !total) return;
    // in row 2, which the "Done" line replaces afterwards
    const int width = static_cast<int>(232 * done / total);
    tft.drawRect(3, 62, 234, 12, ST77XX_WHITE);
    tft.fillRect(4, 63, width, 10, ST77XX_GREEN);
}

void feedWatchdog() {
    // A watchdog started by the previous firmware survives a soft reset; keep it fed.
    if (!(NRF_WDT->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk)) return;
    for (unsigned i = 0; i < 8; ++i)
        if (NRF_WDT->RREN & (1u << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
}

void nvmcWait() {
    while (NRF_NVMC->READY == NVMC_READY_READY_Busy) {
    }
}

bool blank(uint32_t address) {
    const uint32_t* word = reinterpret_cast<const uint32_t*>(address);
    for (uint32_t i = 0; i < PageSize / 4; ++i)
        if (word[i] != 0xFFFFFFFFu) return false;
    return true;
}

void erasePage(uint32_t address) {
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een << NVMC_CONFIG_WEN_Pos;
    nvmcWait();
    NRF_NVMC->ERASEPAGE = address;
    nvmcWait();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren << NVMC_CONFIG_WEN_Pos;
    nvmcWait();
}

[[noreturn]] void fail(const char* line1, const char* line2) {
    show(3, ST77XX_RED, line1);
    show(4, ST77XX_RED, line2);
    Serial.println("Double-press RST and try again.");
    for (;;) {
        digitalWrite(LED_BUILTIN, LedOn);
        delay(600);
        digitalWrite(LED_BUILTIN, LedOff);
        delay(600);
        feedWatchdog();
    }
}

}  // namespace

void setup() {
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, LedOff);
    Serial.begin(115200);
    screenBegin();
    show(0, ST77XX_CYAN, "RETICULIM ERASER");

    // The bootloader's start address is in UICR (BOOTLOADERADDR); everything from EraseStart up to
    // it is application data. Refuse anything unexpected rather than guess.
    uint32_t end = NRF_UICR->NRFFW[0];
    if (end == 0xFFFFFFFFu) end = DefaultBootloader;
    if (end % PageSize || end <= 0xED000 || end > 0xFE000) fail("Unexpected", "bootloader address");
    const uint32_t pages = (end - EraseStart) / PageSize;

    char text[32];
    snprintf(text, sizeof(text), "Erasing %lu pages", static_cast<unsigned long>(pages));
    show(1, ST77XX_WHITE, text);
    uint32_t erased = 0;
    for (uint32_t i = 0; i < pages; ++i) {
        const uint32_t address = EraseStart + i * PageSize;
        feedWatchdog();
        digitalWrite(LED_BUILTIN, (i & 1) ? LedOn : LedOff);
        if (!blank(address)) {
            erasePage(address);
            ++erased;
        }
        if (!blank(address)) {
            snprintf(text, sizeof(text), "at 0x%05lX", static_cast<unsigned long>(address));
            fail("Erase failed", text);
        }
        progress(i + 1, pages);
    }
    NRF_POWER->GPREGRET2 = 0;
    snprintf(text, sizeof(text), "Done: %lu erased", static_cast<unsigned long>(erased));
    show(2, ST77XX_GREEN, text);
    snprintf(text, sizeof(text), "0x%05lX-0x%05lX blank", static_cast<unsigned long>(EraseStart),
             static_cast<unsigned long>(end));
    Serial.println(text);
    digitalWrite(LED_BUILTIN, LedOn);
    show(3, ST77XX_YELLOW, "Opening UF2 drive");
    show(4, ST77XX_YELLOW, "Now copy firmware");
    for (int i = 0; i < 30; ++i) {  // 3 s to read the screen
        feedWatchdog();
        delay(100);
    }
    enterUf2Dfu();  // core: reset into the UF2 bootloader (HT-n5262 drive)
}

void loop() {}
