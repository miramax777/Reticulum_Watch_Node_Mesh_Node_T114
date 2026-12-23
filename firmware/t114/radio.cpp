#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>
#include <math.h>
#include "radio.h"

namespace reticulim {
namespace {
// T114 SX1262 wiring from RNode_Firmware Boards.h (BOARD_HELTEC_T114). The HT-n5262
// variant's default SPI pins are the radio's: MISO 23, MOSI 22, SCK 19.
constexpr int PinCs = 24;
constexpr int PinDio1 = 20; // all IRQs routed here (RX done while receiving, TX done)
constexpr int PinReset = 25;
constexpr int PinBusy = 17;
constexpr float TcxoVolts = 1.8f;      // RNode enableTCXO(): MODE_TCXO_1_8V_6X on the T114
constexpr bool UseLdo = true;          // RNode never switches the regulator (LDO after reset)
constexpr float CurrentLimitMa = 100;  // RNode OCP_TUNED 0x28
constexpr uint32_t StackWords = 768;   // 3 KB
constexpr UBaseType_t RxDepth = 6;     // received frames waiting for the RNS task

struct TxRequest {
    const rnode::Frame* frames;
    size_t count;
    RadioResult result;
};

struct ConfigRequest {
    RadioSettings settings;
    int16_t state;
};

// Exposes the chip's packet type for the diagnostics in RADIO.
class Chip : public SX1262 {
public:
    using SX1262::SX1262;
    uint8_t packetType() { return getPacketType(); }
};

Chip* radio;
QueueHandle_t rxQueue;
QueueHandle_t txQueue;
SemaphoreHandle_t txDone; // one sender (the RNS task), one request at a time
QueueHandle_t configQueue;
SemaphoreHandle_t configDone;
SemaphoreHandle_t configLock; // one caller of radioApply at a time
RadioSettings active;         // radio task (and before it starts: radioSetInitial)
uint16_t preamble = 24;
TaskHandle_t task;
RadioStatus local;  // radio task only
RadioStatus shared; // copy for other tasks
AirtimeBudget airtime;

void publish() {
    local.airtimeMs = airtime.used(millis());
    local.airtimeLimitMs = airtime.limit();
    local.stackFree = uxTaskGetStackHighWaterMark(nullptr) * 4;
    taskENTER_CRITICAL();
    shared = local;
    taskEXIT_CRITICAL();
}

int16_t tenths(float value) { return static_cast<int16_t>(lroundf(value * 10.0f)); }

// Computed from the settings, not with RadioLib's getTimeOnAir(): on the board that gave 0
// (first 3b run: tx=1, air_ms=0), which also disabled the airtime budget.
uint32_t airtimeMs(size_t length) {
    return (loraAirtimeUs(length, active.sf, active.bandwidth, active.cr, preamble) + 999) / 1000;
}

uint32_t hourShare(uint16_t tenths) { return 3600UL * tenths; } // ms per hour for 0.1 % steps

// All modulation settings in one go; the chip stays in standby until startReceive.
int16_t configure(const RadioSettings& s) {
    int16_t state = radio->standby();
    if (state == RADIOLIB_ERR_NONE) state = radio->setFrequency(s.frequency / 1e6f);
    if (state == RADIOLIB_ERR_NONE) state = radio->setBandwidth(s.bandwidth / 1e3f);
    if (state == RADIOLIB_ERR_NONE) state = radio->setSpreadingFactor(s.sf);
    if (state == RADIOLIB_ERR_NONE) state = radio->setCodingRate(s.cr);
    if (state == RADIOLIB_ERR_NONE) state = radio->setOutputPower(s.txPower);
    if (state == RADIOLIB_ERR_NONE) state = radio->setPreambleLength(radioPreamble(s));
    return state;
}

void applyRequest(ConfigRequest& request) {
    const RadioSettings previous = active;
    int16_t state = configure(request.settings);
    if (state == RADIOLIB_ERR_NONE) {
        active = request.settings;
    } else {
        configure(previous); // back to what worked
    }
    preamble = radioPreamble(active);
    airtime.setLimit(hourShare(active.airtimeTenths));
    const int16_t rx = radio->startReceive();
    if (state == RADIOLIB_ERR_NONE && rx != RADIOLIB_ERR_NONE) state = rx;
    if (state == RADIOLIB_ERR_NONE) ++local.applied;
    else local.error = state;
    local.settings = active;
    request.state = state;
}

// RX done: read the frame and queue it. readData() clears the IRQ flags, so DIO1 drops;
// the chip stays in continuous receive.
void readFrame() {
    RadioFrame frame;
    size_t length = radio->getPacketLength();
    if (length > rnode::FrameMax) length = rnode::FrameMax;
    const int16_t state = radio->readData(frame.data, length);
    if (state == RADIOLIB_ERR_CRC_MISMATCH) {
        ++local.rxCrc;
        return;
    }
    if (state != RADIOLIB_ERR_NONE) {
        ++local.rxErrors;
        local.error = state;
        return;
    }
    frame.length = static_cast<uint8_t>(length);
    frame.rssiTenths = tenths(radio->getRSSI());
    frame.snrTenths = tenths(radio->getSNR());
    local.heard = true;
    local.rssiTenths = frame.rssiTenths;
    local.snrTenths = frame.snrTenths;
    ++local.rxFrames;
    if (xQueueSend(rxQueue, &frame, 0) != pdTRUE) ++local.rxDropped;
}

// A frame whose header has arrived but which is not complete yet.
bool receiving() {
    const uint32_t irq = radio->getIrqFlags();
    return (irq & RADIOLIB_SX126X_IRQ_HEADER_VALID) && !(irq & RADIOLIB_SX126X_IRQ_RX_DONE);
}

RadioResult transmit(const TxRequest& request) {
    // Listen before talk, simply: let a reception that is past its header finish (at most
    // one longest frame), keeping the frame. No CSMA slots as in RNode yet.
    const uint32_t start = millis();
    const uint32_t limit = airtimeMs(rnode::FrameMax) + 50;
    while (millis() - start <= limit) {
        if (digitalRead(PinDio1)) {
            readFrame();
            continue;
        }
        if (!receiving()) break;
        vTaskDelay(1);
    }
    uint32_t total = 0;
    for (size_t i = 0; i < request.count; ++i) total += airtimeMs(request.frames[i].length);
    if (!airtime.allows(millis(), total)) {
        ++local.txDutyBlocked;
        return RadioDutyCycle;
    }
    RadioResult result = RadioOk;
    for (size_t i = 0; i < request.count && result == RadioOk; ++i) {
        const rnode::Frame& frame = request.frames[i];
        const uint32_t ms = airtimeMs(frame.length);
        local.packetType = radio->packetType();
        local.radiolibToaUs = static_cast<int32_t>(radio->getTimeOnAir(frame.length));
        const int16_t state = radio->startTransmit(frame.data, frame.length);
        if (state != RADIOLIB_ERR_NONE) {
            ++local.txFailed;
            local.error = state;
            result = RadioTxError;
            break;
        }
        const uint32_t begun = millis();
        while (!digitalRead(PinDio1) && millis() - begun < 2 * ms + 100) vTaskDelay(1);
        const bool done = digitalRead(PinDio1);
        local.lastTxMs = millis() - begun;
        local.lastTxExpectedMs = ms;
        local.lastTxIrq = static_cast<uint16_t>(radio->getIrqFlags());
        radio->finishTransmit();
        airtime.add(millis(), ms);
        if (done) {
            ++local.txFrames;
            if (local.lastTxMs * 4 < ms * 3) ++local.txShort;
        } else {
            ++local.txFailed;
            result = RadioTimeout;
        }
    }
    const int16_t state = radio->startReceive();
    if (state != RADIOLIB_ERR_NONE) local.error = state;
    return result;
}

void fail(int16_t state) {
    local.state = RadioStatus::Failed;
    local.error = state;
    publish();
    for (;;) vTaskDelay(portMAX_DELAY);
}

void run(void*) {
    local.state = RadioStatus::Starting;
    publish();
    SPI.begin();
    static Module module(PinCs, PinDio1, PinReset, PinBusy, SPI);
    static Chip chip(&module);
    radio = &chip;
    preamble = radioPreamble(active);
    airtime.setLimit(hourShare(active.airtimeTenths));
    local.settings = active;
    int16_t state = chip.begin(active.frequency / 1e6f, active.bandwidth / 1e3f, active.sf, active.cr,
                               RADIOLIB_SX126X_SYNC_WORD_PRIVATE, // 0x12: registers 0x1424 as RNode
                               active.txPower, preamble, TcxoVolts, UseLdo);
    if (state == RADIOLIB_ERR_NONE) state = chip.setDio2AsRfSwitch(true);
    if (state == RADIOLIB_ERR_NONE) state = chip.setCurrentLimit(CurrentLimitMa);
    if (state == RADIOLIB_ERR_NONE) state = chip.setRxBoostedGainMode(true); // RNode: LNA boost
    if (state == RADIOLIB_ERR_NONE) state = chip.startReceive();
    if (state != RADIOLIB_ERR_NONE) fail(state);
    local.state = RadioStatus::Ready;
    publish();
    uint32_t published = millis();
    for (;;) {
        TxRequest* request = nullptr;
        if (xQueueReceive(txQueue, &request, pdMS_TO_TICKS(2)) == pdTRUE && request) {
            request->result = transmit(*request);
            publish();
            xSemaphoreGive(txDone); // the request lives on the sender's stack: last access
        }
        ConfigRequest* config = nullptr;
        if (xQueueReceive(configQueue, &config, 0) == pdTRUE && config) {
            applyRequest(*config);
            publish();
            xSemaphoreGive(configDone);
        }
        if (digitalRead(PinDio1)) {
            readFrame();
            publish();
        }
        if (millis() - published >= 1000) {
            published = millis();
            publish();
        }
    }
}
}

bool radioStart() {
    if (task) return true;
    rxQueue = xQueueCreate(RxDepth, sizeof(RadioFrame));
    txQueue = xQueueCreate(1, sizeof(TxRequest*));
    txDone = xSemaphoreCreateBinary();
    configQueue = xQueueCreate(1, sizeof(ConfigRequest*));
    configDone = xSemaphoreCreateBinary();
    configLock = xSemaphoreCreateMutex();
    if (!rxQueue || !txQueue || !txDone || !configQueue || !configDone || !configLock) return false;
    // Above the loop and RNS tasks (TASK_PRIO_LOW), below Bluefruit (TASK_PRIO_HIGH).
    return xTaskCreate(run, "radio", StackWords, nullptr, TASK_PRIO_NORMAL, &task) == pdPASS;
}

RadioStatus radioStatus() {
    taskENTER_CRITICAL();
    RadioStatus copy = shared;
    taskEXIT_CRITICAL();
    return copy;
}

bool radioReady() { return radioStatus().state == RadioStatus::Ready; }

void radioSetInitial(const RadioSettings& settings) {
    if (task || radioSettingsError(settings)) return;
    active = settings;
    local.settings = settings;
    shared.settings = settings;
}

bool radioApply(const RadioSettings& settings, int16_t* error) {
    if (error) *error = 0;
    if (radioSettingsError(settings)) return false;
    if (!task || !radioReady()) { // not running (yet): only for the start
        if (task) return false;
        radioSetInitial(settings);
        return true;
    }
    xSemaphoreTake(configLock, portMAX_DELAY);
    ConfigRequest request{settings, RADIOLIB_ERR_UNKNOWN};
    ConfigRequest* pointer = &request;
    bool done = xQueueSend(configQueue, &pointer, pdMS_TO_TICKS(2000)) == pdTRUE;
    // The radio task answers within one loop (2 ms) unless a transmission is on: at most a
    // few seconds at SF12. It must answer: the request is on this stack.
    if (done) xSemaphoreTake(configDone, portMAX_DELAY);
    xSemaphoreGive(configLock);
    if (error) *error = done ? request.state : RADIOLIB_ERR_UNKNOWN;
    return done && request.state == RADIOLIB_ERR_NONE;
}

RadioSettings radioSettings() { return radioStatus().settings; }

uint32_t radioBitrateNow() { return radioBitrate(radioSettings()); }

bool radioReceive(RadioFrame& out) {
    return rxQueue && xQueueReceive(rxQueue, &out, 0) == pdTRUE;
}

RadioResult radioTransmit(const rnode::Frame* frames, size_t count) {
    if (!radioReady() || !frames || !count) return RadioNotReady;
    TxRequest request{frames, count, RadioNotReady};
    TxRequest* pointer = &request;
    if (xQueueSend(txQueue, &pointer, portMAX_DELAY) != pdTRUE) return RadioNotReady;
    // The radio task bounds every wait (listen, each frame), so this always returns, and
    // it must: the request is on this stack.
    xSemaphoreTake(txDone, portMAX_DELAY);
    return request.result;
}
}
