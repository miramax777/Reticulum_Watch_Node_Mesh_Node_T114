// Secure BLE channel for the watch: the ble_compare bench (base variant, SoftDevice S140)
// moved into the main firmware. Verified there with Bip 6 on 24 Nov 2026: fresh Numeric
// Comparison L4 on a freshly rebooted watch, bond restore after reconnect and node reset.
#include <Arduino.h>
#include <bluefruit.h>
#include <string.h>
#include "nus_link.h"
#include "screen.h"

namespace reticulim {
namespace {
// 22 Dec 2026: the RX FIFO for writes of up to 244 bytes (default 256)
BLEUart uart(1024);

// Bench round trip of the watch test app (Reticulum Client GATT, mode D):
// RNode KISS framing FEND, CMD_DETECT, DETECT_REQ / DETECT_RESP, FEND.
const uint8_t DetectRequest[] = {0xc0, 0x08, 0x73, 0xc0};
const uint8_t DetectResponse[] = {0xc0, 0x08, 0x46, 0xc0};
constexpr uint32_t ConfirmWindowMs = 25000; // the SMP timeout is 30 s
constexpr size_t TxChunk = 20;              // MTU 23 - 3; also the TX characteristic limit
constexpr uint32_t WriteRetryMs = 3000;     // per 20-byte piece, then the reply counts as lost

// RX ring: filled by the Bluefruit callback task, drained by the loop task. 4 KB since
// 22 Dec 2026: binary voice transfers come in 244-byte writes; 8 KB since 0.11.4: Write
// Commands may bring several of them in one connection event.
constexpr size_t RingSize = 8192;
uint8_t ring[RingSize];
size_t head, tail;
bool lost;
volatile uint16_t link = BLE_CONN_HANDLE_INVALID;
volatile uint32_t session;
volatile bool secured;        // encrypted: ask for the larger MTU (blePoll)
volatile bool linkAsked;      // asked on this link
volatile uint16_t ownInterval; // the watch's interval before bleFast(true)
volatile bool fastWanted, fastIsOn;
// RX writes for bleRxStats (written in Bluefruit's callback task)
volatile uint32_t rxWrites, rxBytes, rxFirstMs, rxLastMs, rxGapMaxMs, rxRequests, rxCommands, rxRingMax;

void push(const uint8_t* data, size_t count) {
    taskENTER_CRITICAL();
    for (size_t i = 0; i < count; ++i) {
        const size_t next = (head + 1) % RingSize;
        if (next == tail) { lost = true; break; }
        ring[head] = data[i];
        head = next;
    }
    const size_t fill = (head + RingSize - tail) % RingSize; // 0.11.4: how full it got (bleRxStats)
    if (fill > rxRingMax) rxRingMax = fill;
    taskEXIT_CRITICAL();
}

// Event notes for the USB console. They start with '#', so a console client can skip
// them. Callbacks run in Bluefruit's tasks with small stacks: no printf here.
void note(const char* text) {
    if (!Serial) return;
    Serial.print("# BLE ");
    Serial.println(text);
}
void note(const char* text, uint32_t value, int base = DEC) {
    if (!Serial) return;
    Serial.print("# BLE ");
    Serial.print(text);
    if (base == HEX) Serial.print("0x");
    Serial.println(value, base);
}

bool confirmNumber(uint16_t conn, const uint8_t digits[6], bool match) {
    if (!match) {
        note("pairing without Numeric Comparison declined");
        return false;
    }
    if (Serial) {
        Serial.print("# BLE COMPARE ");
        Serial.write(digits, 6);
        Serial.println(" - press USER to show it on the node's screen; if the watch shows the same,"
                       " confirm there and hold USER 2 s");
    }
    // The loop task reads the button and the screen shows the digits (ui_logic.h): only a
    // press made with the digits in view, held 2 s, confirms.
    uiPairingStart(digits);
    const uint32_t start = millis();
    while (millis() - start < ConfirmWindowMs) {
        if (!Bluefruit.connected(conn)) {
            note("link closed before USER");
            uiPairingEnd(false);
            return false;
        }
        if (uiPairingConfirmed()) {
            note("USER held 2 s: confirmed");
            return true;
        }
        delay(10);
    }
    note("USER not held in time, pairing declined");
    uiPairingEnd(false);
    return false;
}

void paired(uint16_t, uint8_t status) {
    note("PAIR_COMPLETE status=", status);
    uiPairingEnd(status == BLE_GAP_SEC_STATUS_SUCCESS);
}

void onEvent(ble_evt_t* event) {
    const ble_gap_evt_t& gap = event->evt.gap_evt;
    switch (event->header.evt_id) {
    case BLE_GAP_EVT_CONNECTED:
        taskENTER_CRITICAL();
        head = tail = 0;
        lost = false;
        link = gap.conn_handle;
        ++session;
        secured = linkAsked = fastIsOn = fastWanted = false;
        ownInterval = gap.params.connected.conn_params.max_conn_interval;
        taskEXIT_CRITICAL();
        note("CONNECTED interval_x1.25ms=", gap.params.connected.conn_params.max_conn_interval);
        break;
    case BLE_GAP_EVT_DISCONNECTED:
        link = BLE_CONN_HANDLE_INVALID;
        secured = false;
        note("DISCONNECTED hci_reason=", gap.params.disconnected.reason, HEX);
        break;
    case BLE_GAP_EVT_CONN_PARAM_UPDATE:
        note("LINK interval_x1.25ms=", gap.params.conn_param_update.conn_params.max_conn_interval);
        break;
    case BLE_GAP_EVT_DATA_LENGTH_UPDATE:
        note("LINK data_length=", gap.params.data_length_update.effective_params.max_tx_octets);
        break;
    case BLE_GAP_EVT_PHY_UPDATE:
        note("LINK phy=", gap.params.phy_update.tx_phy);
        break;
    case BLE_GATTS_EVT_EXCHANGE_MTU_REQUEST:
        note("LINK mtu asked by the watch=", event->evt.gatts_evt.params.exchange_mtu_request.client_rx_mtu);
        break;
    case BLE_GATTC_EVT_EXCHANGE_MTU_RSP:
        note("LINK mtu answered by the watch=", event->evt.gattc_evt.params.exchange_mtu_rsp.server_rx_mtu);
        break;
    case BLE_GAP_EVT_CONN_SEC_UPDATE: {
        const auto& sec = gap.params.conn_sec_update.conn_sec;
        if (!Serial) break;
        Serial.print("# BLE SEC_UPDATE level=");
        Serial.print(sec.sec_mode.lv);
        Serial.print(" key_bytes=");
        Serial.println(sec.encr_key_size);
        if (sec.sec_mode.lv >= 4) secured = true;
        break;
    }
    case BLE_GATTS_EVT_WRITE: { // 0.11.2: Write Request or Write Command (bleRxStats)
        const uint8_t op = event->evt.gatts_evt.params.write.op;
        if (op == BLE_GATTS_OP_WRITE_REQ) ++rxRequests;
        else if (op == BLE_GATTS_OP_WRITE_CMD) ++rxCommands;
        break;
    }
    default:
        break;
    }
}

void subscribed(uint16_t, bool enabled) {
    note(enabled ? "TX notifications=1" : "TX notifications=0");
}

// Runs in Bluefruit's callback task: copy only; commands are executed by the loop task.
// A single 4-byte write equal to KISS DETECT is the test app's probe and is answered
// here. Text commands are ASCII, so they never contain the FEND byte 0xC0.
void received(uint16_t conn) {
    uint8_t chunk[64];
    bool first = true;
    const uint32_t now = millis();
    if (rxWrites) {
        if (now - rxLastMs > rxGapMaxMs) rxGapMaxMs = now - rxLastMs;
    } else {
        rxFirstMs = now;
    }
    ++rxWrites;
    rxLastMs = now;
    while (uart.available()) {
        const size_t count = uart.read(chunk, sizeof(chunk));
        if (!count) break;
        if (first && count == sizeof(DetectRequest) && !uart.available() &&
            !memcmp(chunk, DetectRequest, count)) {
            note("RX bytes=4 KISS DETECT");
            note("TX DETECT_RESP bytes=", uart.write(conn, DetectResponse, sizeof(DetectResponse)));
            return;
        }
        first = false;
        rxBytes += count;
        push(chunk, count);
    }
}
}

size_t bleRead(uint8_t* out, size_t capacity, bool* dropped) {
    size_t count = 0;
    taskENTER_CRITICAL();
    while (count < capacity && tail != head) {
        out[count++] = ring[tail];
        tail = (tail + 1) % RingSize;
    }
    if (dropped) *dropped = lost;
    lost = false;
    taskEXIT_CRITICAL();
    return count;
}

uint32_t bleSession() {
    return session;
}

bool bleConnected() {
    return link != BLE_CONN_HANDLE_INVALID;
}

bool bleWrite(const char* text, size_t length) {
    const uint16_t conn = link;
    if (conn == BLE_CONN_HANDLE_INVALID) return false;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(text);
    for (size_t offset = 0; offset < length; offset += TxChunk) {
        const size_t count = length - offset < TxChunk ? length - offset : TxChunk;
        // One write waits at most 100 ms for a notification buffer (BLE_GENERIC_TIMEOUT),
        // and Bluefruit has one per link (hvn_qsize 1). With a long connection interval
        // that is too short: 25 Nov a reply was lost ("# BLE REPLY not sent: IDENTITY …").
        // Nothing went out on a failed write, so the same piece is tried again.
        const uint32_t start = millis();
        while (uart.write(conn, bytes + offset, count) != count) {
            if (link != conn || !uart.notifyEnabled(conn) || millis() - start > WriteRetryMs)
                return false;
            delay(1);
        }
    }
    return true;
}

void bleConfigure() { Bluefruit.configPrphBandwidth(BANDWIDTH_MAX); }

void blePoll() {
    const uint16_t conn = link;
    if (conn == BLE_CONN_HANDLE_INVALID) return;
    BLEConnection* c = Bluefruit.Connection(conn);
    if (!c) return;
    if (secured && !linkAsked) {
        linkAsked = true;
        // the watch may have asked already (BLE_GATTS_EVT_EXCHANGE_MTU_REQUEST); then this is a no-op
        const bool mtu = c->getMtu() >= 247 || c->requestMtuExchange(247);
        const bool length = c->requestDataLengthUpdate();
        if (Serial) {
            Serial.print("# BLE LINK asked: mtu 247 ");
            Serial.print(mtu ? "sent" : "refused");
            Serial.print(", data length ");
            Serial.println(length ? "sent" : "refused");
        }
    }
    if (fastWanted != fastIsOn) {
        fastIsOn = fastWanted;
        const uint16_t interval = fastIsOn ? 12 : ownInterval; // 15 ms, or the watch's own
        const bool sent = interval && c->requestConnectionParameter(interval);
        if (Serial) {
            Serial.print("# BLE LINK asked: interval_x1.25ms=");
            Serial.print(interval);
            Serial.println(sent ? " sent" : " refused");
        }
    }
}

BleLinkInfo bleLinkInfo() {
    BleLinkInfo info{false, 23, 0, 27, 1};
    const uint16_t conn = link;
    BLEConnection* c = conn == BLE_CONN_HANDLE_INVALID ? nullptr : Bluefruit.Connection(conn);
    if (!c) return info;
    info.connected = true;
    info.mtu = c->getMtu();
    info.interval = c->getConnectionInterval();
    info.dataLength = c->getDataLength();
    info.phy = c->getPHY();
    return info;
}

void bleFast(bool fast) { fastWanted = fast; }

BleRxStats bleRxStats(bool reset) {
    taskENTER_CRITICAL();
    const BleRxStats s{rxWrites, rxBytes, rxFirstMs, rxLastMs, rxGapMaxMs, rxRequests, rxCommands, rxRingMax};
    if (reset) rxWrites = rxBytes = rxGapMaxMs = rxRequests = rxCommands = rxRingMax = 0;
    taskEXIT_CRITICAL();
    return s;
}

bool bleStart() {
    pinMode(PIN_BUTTON1, INPUT_PULLUP); // USER, pressed = LOW
    Bluefruit.setName("RNode Reticulim"); // the watch app matches names starting with "RNode"
    Bluefruit.setEventCallback(onEvent);
    // DisplayYesNo on both sides selects Numeric Comparison.
    Bluefruit.Security.setIOCaps(true, true, false);
    Bluefruit.Security.setPairPasskeyCallback(confirmNumber);
    Bluefruit.Security.setPairCompleteCallback(paired);
    // Level 4 for both directions: RX writes and the TX CCCD need LESC with MITM.
    uart.setPermission(SECMODE_ENC_WITH_LESC_MITM, SECMODE_ENC_WITH_LESC_MITM);
    if (uart.begin() != ERROR_NONE) return false;
    uart.setRxCallback(received);
    uart.setNotifyCallback(subscribed);
    if (!Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE) ||
        !Bluefruit.Advertising.addName() || !Bluefruit.ScanResponse.addService(uart))
        return false;
    Bluefruit.Advertising.setInterval(160, 160); // 100 ms; USB-powered bench for now
    Bluefruit.Advertising.setFastTimeout(0);
    Bluefruit.Advertising.restartOnDisconnect(true);
    return Bluefruit.Advertising.start(0);
}
}
