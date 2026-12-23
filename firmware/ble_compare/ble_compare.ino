// Nordic UART pairing fixture for the Heltec T114.
#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#ifdef CMP_PASSKEY_INPUT
#include "watch_passkey.h"
#endif

BLEUart uart;
#ifdef CMP_ACCESSORY
BLEService heartRate(UUID16_SVC_HEART_RATE);
BLECharacteristic measurement(UUID16_CHR_HEART_RATE_MEASUREMENT);
#endif
static const char* initError = nullptr;
static uint32_t initCode = 0;
static uint32_t lastAdvAttempt = 0;
static uint32_t advAttempts = 0;

static void startAdvertising() {
  lastAdvAttempt = millis();
  ++advAttempts;
  if (!Bluefruit.Advertising.start(0) && Serial)
    Serial.println("RNode CMP: advertising start failed.");
}

static bool compareNumber(uint16_t handle, const uint8_t digits[6], bool matchRequested) {
  if (!matchRequested) {
#ifdef CMP_KEYBOARD_DISPLAY
    Serial.print("Enter on peer: ");
    Serial.write(digits, 6);
    Serial.println();
#else
    Serial.println("Numeric Comparison was not selected.");
#endif
    return false;
  }
  while (Serial.available()) Serial.read();
  Serial.print("Compare with watch: ");
  Serial.write(digits, 6);
  Serial.println(". If equal, press USER on T114 or type y over USB (25 s).");
  const uint32_t start = millis();
  // A held button from before the prompt cannot approve the new comparison.
  bool released = false;
  uint32_t lastHigh = start;
  while (millis() - start < 25000) {
    if (!Bluefruit.connected(handle)) {
      Serial.println("Link closed before local confirmation.");
      return false;
    }
    if (digitalRead(PIN_BUTTON1) == HIGH) {
      released = true;
      lastHigh = millis();
    } else if (released && millis() - lastHigh >= 40) {
      Serial.println("Local confirmation: USER.");
      return true;
    }
    if (Serial.available()) {
      int c = Serial.read();
      if (c == 'y' || c == 'Y') {
        Serial.println("Local confirmation: USB.");
        return true;
      }
      if (c == 'n' || c == 'N') {
        Serial.println("Local confirmation declined.");
        return false;
      }
      if (c != '\r' && c != '\n') Serial.println("Compare numbers, then press USER or type y/n.");
    }
    delay(10);
  }
  Serial.println("Local confirmation timed out.");
  return false;
}

static void pairingComplete(uint16_t, uint8_t status) {
  Serial.print("Pairing status: ");
  Serial.println(status);
}

static void logLink(ble_evt_t* event) {
  const ble_gap_evt_t& gap = event->evt.gap_evt;
#ifdef CMP_PASSKEY_INPUT
  watchPasskeyEvent(event);
#endif
#ifdef CMP_KEY_COPY
  switch (event->header.evt_id) {
#ifdef CMP_ACCESSORY
    case BLE_GATTS_EVT_WRITE: {
      const auto& write = event->evt.gatts_evt.params.write;
      if (write.handle == measurement.handles().cccd_handle && write.len == 2)
        Serial.printf("[%lu ms] HR notifications=%u\n", (unsigned long)millis(), write.data[0] & 1);
      break;
    }
#endif
#ifndef CMP_PASSKEY_INPUT
    case BLE_GAP_EVT_SEC_PARAMS_REQUEST: {
      const auto& peer = gap.params.sec_params_request.peer_params;
      Serial.printf("[%lu ms] SEC_PARAMS peer_io=%u peer_bond=%u peer_mitm=%u peer_lesc=%u\n",
                    (unsigned long)millis(), peer.io_caps, peer.bond, peer.mitm, peer.lesc);
      break;
    }
#endif
    case BLE_GAP_EVT_PASSKEY_DISPLAY:
      Serial.printf("[%lu ms] PASSKEY_DISPLAY match=%u\n", (unsigned long)millis(),
                    gap.params.passkey_display.match_request);
      break;
    case BLE_GAP_EVT_SEC_INFO_REQUEST:
      Serial.printf("[%lu ms] SEC_INFO requested saved key\n", (unsigned long)millis());
      break;
    case BLE_GAP_EVT_DISCONNECTED:
      Serial.printf("[%lu ms] ", (unsigned long)millis());
      break;
  }
#endif
  switch (event->header.evt_id) {
    case BLE_GAP_EVT_CONNECTED:
      Serial.println("RNode CMP trace 3: connected");
#ifdef CMP_SECURITY_REQUEST
      if (gap.params.connected.role == BLE_GAP_ROLE_PERIPH) {
        BLEConnection* connection = Bluefruit.Connection(gap.conn_handle);
        bool accepted = connection && connection->requestPairing();
        Serial.printf("[%lu ms] SEC_REQUEST accepted=%u\n", (unsigned long)millis(), accepted);
      }
#endif
      break;
    case BLE_GAP_EVT_CONN_SEC_UPDATE: {
      const auto& sec = gap.params.conn_sec_update.conn_sec;
      Serial.printf("SEC_UPDATE mode=%u level=%u key_bytes=%u\n",
                    sec.sec_mode.sm, sec.sec_mode.lv, sec.encr_key_size);
      break;
    }
    case BLE_GAP_EVT_DISCONNECTED:
      Serial.printf("DISCONNECTED reason=0x%02x\n", gap.params.disconnected.reason);
      break;
    default: break;
  }
}

static void subscriptionChanged(uint16_t handle, bool enabled) {
  if (!enabled) return;
  const uint8_t sample = 0x54;
  const size_t written = uart.write(handle, &sample, 1);
  Serial.println(written == 1 ? "TX subscribed; sample queued." : "TX subscribed; sample write failed.");
}

void setup() {
  pinMode(PIN_BUTTON1, INPUT_PULLUP);
  Serial.begin(115200);
  if (!Bluefruit.begin()) {
    initError = "Bluefruit.begin";
    return;
  }
  Bluefruit.setName("RNode CMP");
  Bluefruit.setEventCallback(logLink);
#if defined(CMP_JUST_WORKS)
  Bluefruit.Security.setIOCaps(false, false, false);
  Bluefruit.Security.setMITM(false);
#elif defined(CMP_KEYBOARD_DISPLAY)
  Bluefruit.Security.setIOCaps(true, true, true);
  Bluefruit.Security.setPairPasskeyCallback(compareNumber);
  // watchPasskeyEvent handles AUTH_KEY_REQUEST if the peer selects input here.
#elif defined(CMP_PASSKEY_INPUT)
  Bluefruit.Security.setIOCaps(false, false, true);
  Bluefruit.Security.setMITM(true);
  // The raw AUTH_KEY_REQUEST handler owns the single reply, including cancellation.
#else
  Bluefruit.Security.setIOCaps(true, true, false);
  Bluefruit.Security.setPairPasskeyCallback(compareNumber);
#endif
  Bluefruit.Security.setPairCompleteCallback(pairingComplete);
#ifdef CMP_JUST_WORKS
  uart.setPermission(SECMODE_ENC_NO_MITM, SECMODE_ENC_NO_MITM);
#else
  uart.setPermission(SECMODE_ENC_WITH_LESC_MITM, SECMODE_ENC_WITH_LESC_MITM);
#endif
  initCode = uart.begin();
  if (initCode != ERROR_NONE) {
    initError = "uart.begin";
    return;
  }
  uart.setNotifyCallback(subscriptionChanged);
#ifdef CMP_ACCESSORY
  // Keep the UART handles stable. The sensor service is for discovery only.
  initCode = heartRate.begin();
  if (initCode != ERROR_NONE) {
    initError = "heartRate.begin";
    return;
  }
  measurement.setProperties(CHR_PROPS_NOTIFY);
  measurement.setPermission(SECMODE_ENC_WITH_LESC_MITM, SECMODE_NO_ACCESS);
  measurement.setFixedLen(2);
  initCode = measurement.begin();
  if (initCode != ERROR_NONE) {
    initError = "measurement.begin";
    return;
  }
  const uint16_t appearance = BLE_APPEARANCE_HEART_RATE_SENSOR_HEART_RATE_BELT;
  if (!Bluefruit.setAppearance(appearance) || !Bluefruit.Advertising.addAppearance(appearance) ||
      !Bluefruit.Advertising.addService(heartRate)) {
    initError = "heart rate advertising";
    return;
  }
#endif
  if (!Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE) ||
      !Bluefruit.Advertising.addName() || !Bluefruit.ScanResponse.addService(uart)) {
    initError = "advertising payload";
    return;
  }
  // One continuous 100 ms interval for this USB-powered bench test.
  Bluefruit.Advertising.setInterval(160, 160);
  Bluefruit.Advertising.setFastTimeout(0);
  // The loop owns restarts after disconnect and retries failed starts.
  Bluefruit.Advertising.restartOnDisconnect(false);
  startAdvertising();
}

void loop() {
  // Replay current state when the USB terminal opens, even long after boot.
  static bool wasOpen = false;
  static bool lastAdvertising = false;
  static uint8_t lastConnections = 0;
  bool open = bool(Serial);
#if defined(CMP_KEYBOARD_DISPLAY)
  if (open && !wasOpen) Serial.println("RNode CMP KEYBOARD DISPLAY: level 4.");
#elif defined(CMP_ACCESSORY) && defined(CMP_PASSKEY_INPUT)
  if (open && !wasOpen) Serial.println("RNode CMP ACCESSORY INPUT: type watch code over USB, level 4.");
#elif defined(CMP_ACCESSORY) && !defined(CMP_SECURITY_REQUEST)
  if (open && !wasOpen) Serial.println("RNode CMP ACCESSORY PASSIVE: waiting for watch security, NC level 4.");
#elif defined(CMP_ACCESSORY)
  if (open && !wasOpen) Serial.println("RNode CMP ACCESSORY: heart rate discovery, no measurements, NC level 4.");
#elif defined(CMP_SECURITY_REQUEST)
  if (open && !wasOpen) Serial.println("RNode CMP NC REQUEST: security request on connect.");
#elif defined(CMP_KEY_COPY)
  if (open && !wasOpen) Serial.println("RNode CMP NC COPY: compare numbers, bonded, level 4.");
#elif defined(CMP_JUST_WORKS)
  if (open && !wasOpen) Serial.println("RNode CMP JW: encrypted TX, no passkey, session only.");
#elif defined(CMP_PASSKEY_INPUT)
  if (open && !wasOpen) Serial.println("RNode CMP INPUT: watch displays code; enter it over USB.");
#endif
#ifdef CMP_PASSKEY_INPUT
  serviceWatchPasskey();
#endif
  if (initError) {
    if (open && !wasOpen)
      Serial.printf("RNode CMP trace 3: init failed at %s (detail=0x%lx)\n",
                    initError, (unsigned long)initCode);
  } else {
    uint8_t connections = Bluefruit.Periph.connected();
    bool advertising = Bluefruit.Advertising.isRunning();
    if (open && (!wasOpen || connections != lastConnections || advertising != lastAdvertising)) {
      Serial.printf("RNode CMP trace 3: advertising=%u connections=%u attempts=%lu\n",
                    advertising, connections, (unsigned long)advAttempts);
    }
    lastConnections = connections;
    lastAdvertising = advertising;
    if (!advertising && connections == 0 && millis() - lastAdvAttempt >= 5000)
      startAdvertising();
  }
  wasOpen = open;
  delay(100);
}
