#pragma once

// The BLE task publishes requests. The Arduino loop reads USB without blocking BLE.
struct WatchKeyRequest {
  uint16_t handle;
  uint32_t generation;
  uint32_t started;
};
static WatchKeyRequest watchKey = {BLE_CONN_HANDLE_INVALID, 0, 0};
static const uint32_t keyTimeoutMs = 25000;

static void watchPasskeyEvent(ble_evt_t* event) {
  const ble_gap_evt_t& gap = event->evt.gap_evt;
  switch (event->header.evt_id) {
    case BLE_GAP_EVT_SEC_PARAMS_REQUEST: {
      const auto& peer = gap.params.sec_params_request.peer_params;
#ifdef CMP_KEYBOARD_DISPLAY
      const unsigned localIO = BLE_GAP_IO_CAPS_KEYBOARD_DISPLAY;
#else
      const unsigned localIO = BLE_GAP_IO_CAPS_KEYBOARD_ONLY;
#endif
      Serial.printf("INPUT SEC_PARAMS local_io=%u peer_io=%u peer_lesc=%u peer_mitm=%u peer_bond=%u\n",
                    localIO, peer.io_caps, peer.lesc, peer.mitm, peer.bond);
      break;
    }
    case BLE_GAP_EVT_AUTH_KEY_REQUEST: {
      uint8_t type = gap.params.auth_key_request.key_type;
      if (type != BLE_GAP_AUTH_KEY_TYPE_PASSKEY) {
        uint32_t rc = sd_ble_gap_auth_key_reply(gap.conn_handle, BLE_GAP_AUTH_KEY_TYPE_NONE, nullptr);
        Serial.printf("INPUT unsupported key type=%u rc=0x%lx\n", type, (unsigned long)rc);
        break;
      }
      vTaskSuspendAll();
      watchKey.handle = gap.conn_handle;
      ++watchKey.generation;
      watchKey.started = millis();
      xTaskResumeAll();
      break;
    }
    case BLE_GAP_EVT_AUTH_STATUS:
    case BLE_GAP_EVT_DISCONNECTED:
      vTaskSuspendAll();
      if (watchKey.handle == gap.conn_handle) watchKey.handle = BLE_CONN_HANDLE_INVALID;
      xTaskResumeAll();
      break;
  }
}

static void finishWatchPasskey(const WatchKeyRequest& request, const uint8_t* digits) {
  // The BLE task can end this request and reuse its handle while the user types.
  vTaskSuspendAll();
  if (watchKey.handle != request.handle || watchKey.generation != request.generation) {
    xTaskResumeAll();
    return;
  }
  if (millis() - request.started >= keyTimeoutMs) digits = nullptr;
  watchKey.handle = BLE_CONN_HANDLE_INVALID;
  uint32_t rc = sd_ble_gap_auth_key_reply(request.handle, digits ? BLE_GAP_AUTH_KEY_TYPE_PASSKEY
                                                                 : BLE_GAP_AUTH_KEY_TYPE_NONE, digits);
  xTaskResumeAll();
  Serial.printf("INPUT_REPLY submitted=%u rc=0x%lx\n", digits ? 1 : 0, (unsigned long)rc);
}

static void serviceWatchPasskey() {
  static uint8_t digits[6];
  static uint8_t count = 0;
  static bool invalid = false;
  static uint32_t displayed = 0;
  vTaskSuspendAll();
  WatchKeyRequest request = watchKey;
  xTaskResumeAll();
  if (request.handle == BLE_CONN_HANDLE_INVALID) return;
  if (millis() - request.started >= keyTimeoutMs) {
    Serial.println("INPUT timed out.");
    finishWatchPasskey(request, nullptr);
    return;
  }
  if (!Serial) return;
  if (displayed != request.generation) {
    displayed = request.generation;
    count = 0;
    invalid = false;
    for (int buffered = Serial.available(); buffered > 0; --buffered) Serial.read();
    Serial.println("INPUT requested: type the 6 watch digits, then Enter (25 s). n cancels.");
  }
  for (int buffered = Serial.available(); buffered > 0; --buffered) {
    int c = Serial.read();
    if (c == 'n' || c == 'N') {
      finishWatchPasskey(request, nullptr);
      return;
    }
    if (c == '\r' || c == '\n') {
      if (!invalid && count == sizeof(digits)) {
        finishWatchPasskey(request, digits);
        return;
      }
      if (count || invalid) Serial.println("INPUT expects exactly 6 digits. Retype the line.");
      count = 0;
      invalid = false;
    } else if (c == 8 || c == 127) {
      if (count) --count;
    } else if (c >= '0' && c <= '9' && count < sizeof(digits)) {
      digits[count++] = c;
    } else {
      invalid = true;
    }
  }
}
