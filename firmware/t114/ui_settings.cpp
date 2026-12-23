#include "ui_settings.h"
#include <stdio.h>
#include <string.h>

namespace reticulim {
size_t uiSettingsText(const UiSettings& s, char* out, size_t cap) {
    if (!out || !cap) return 0;
    const int n = snprintf(out, cap, "led=%u silent=%u gps=%u", s.led, s.silent ? 1 : 0, s.gps ? 1 : 0);
    return n < 0 ? 0 : static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}

namespace {
// "1"/"on" or "0"/"off"
bool onOff(const char* v, size_t n, bool& out) {
    if ((n == 1 && *v == '1') || (n == 2 && !strncmp(v, "on", 2))) out = true;
    else if ((n == 1 && *v == '0') || (n == 3 && !strncmp(v, "off", 3))) out = false;
    else return false;
    return true;
}

bool uiToken(const char* token, size_t n, UiSettings& u, bool& mine) {
    mine = false;
    if (n > 4 && !strncmp(token, "led=", 4)) {
        mine = true;
        unsigned v = 0;
        for (size_t i = 4; i < n; ++i) {
            if (token[i] < '0' || token[i] > '9' || i > 6) return false;
            v = v * 10 + static_cast<unsigned>(token[i] - '0');
        }
        if (v > 100) return false;
        u.led = static_cast<uint8_t>(v);
        return true;
    }
    if (n > 7 && !strncmp(token, "silent=", 7)) {
        mine = true;
        return onOff(token + 7, n - 7, u.silent);
    }
    if (n > 4 && !strncmp(token, "gps=", 4)) {
        mine = true;
        return onOff(token + 4, n - 4, u.gps);
    }
    return false;
}
}

bool settingsParse(const char* args, RadioSettings& radio, UiSettings& ui, const char** bad) {
    RadioSettings r = radio;
    UiSettings u = ui;
    const char* p = args ? args : "";
    for (;;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        const char* token = p;
        while (*p && *p != ' ') ++p;
        const size_t n = static_cast<size_t>(p - token);
        if (bad) *bad = token;
        if (n == 8 && !strncmp(token, "defaults", 8)) {
            r = RadioSettings();
            u = UiSettings();
            continue;
        }
        bool mine = false;
        if (uiToken(token, n, u, mine)) continue;
        if (mine) return false;
        char one[48];
        if (n >= sizeof(one)) return false;
        memcpy(one, token, n);
        one[n] = 0;
        const char* inner = nullptr;
        if (!radioSettingsParse(one, r, &inner)) return false;
    }
    radio = r;
    ui = u;
    if (bad) *bad = nullptr;
    return true;
}

uint8_t ledDuty(uint8_t percent) {
    if (!percent) return 0;
    if (percent > 100) percent = 100;
    const unsigned duty = (255u * percent * percent + 5000) / 10000;
    return static_cast<uint8_t>(duty ? duty : 1);
}

size_t uiSettingsPack(const UiSettings& s, uint8_t out[UiRecordSize]) {
    out[0] = ConfigUi;
    out[1] = 2;
    out[2] = s.led;
    out[3] = s.silent ? 1 : 0;
    out[4] = s.gps ? 1 : 0;
    return UiRecordSize;
}

bool uiSettingsUnpack(const uint8_t* data, size_t size, UiSettings& s) {
    if (!data || size < 4 || data[0] != ConfigUi || data[2] > 100 || data[3] > 1) return false;
    if (data[1] == 1) { // before gps (13 Dec 2026, first build)
        s.led = data[2];
        s.silent = data[3] == 1;
        s.gps = false;
        return true;
    }
    if (data[1] != 2 || size < UiRecordSize || data[4] > 1) return false;
    s.led = data[2];
    s.silent = data[3] == 1;
    s.gps = data[4] == 1;
    return true;
}
}
