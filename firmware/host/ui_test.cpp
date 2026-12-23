// Host test of the node's screen and USER button logic (t114/ui_logic.cpp).
#include "../t114/battery_level.h"
#include "../t114/font_cyr.h"
#include "../t114/ui_logic.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace reticulim;

namespace {
// Drives the button with a level for a duration in 5 ms steps, feeding events to the Ui.
struct Bench {
    UserButton b;
    Ui ui;
    uint32_t now = 1000;
    unsigned presses = 0, releases = 0, holds = 0;
    void level(bool pressed, uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 5) {
            now += 5;
            const UserButton::Event e = b.update(now, pressed);
            presses += e == UserButton::Press;
            releases += e == UserButton::Release;
            holds += e == UserButton::Hold;
            ui.button(now, e);
            ui.tick(now);
        }
    }
};
}

int main() {
    {   // debounce and events
        Bench t;
        t.level(true, 20); t.level(false, 20); // a 20 ms bounce: nothing
        assert(!t.presses && !t.releases);
        t.level(true, 300); t.level(false, 100);
        assert(t.presses == 1 && t.releases == 1 && !t.holds);
        t.level(true, 2500);
        assert(t.presses == 2 && t.holds == 1);
        t.level(true, 3000);
        assert(t.holds == 1); // one Hold per press
        t.level(false, 100);
        assert(t.releases == 2);
    }
    {   // outside pairing: a press shows the config, it goes off after ConfigMs
        Bench t;
        assert(t.ui.screen() == Ui::Off);
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Config && t.ui.changed());
        t.level(false, Ui::ConfigMs - 500);
        assert(t.ui.screen() == Ui::Config);
        t.level(true, 100); t.level(false, 100); // a new press restarts the time
        t.level(false, Ui::ConfigMs - 500);
        assert(t.ui.screen() == Ui::Config);
        t.level(false, 1000);
        assert(t.ui.screen() == Ui::Off);
        t.level(true, 2500); t.level(false, 100); // a hold outside pairing: only the config
        assert(t.ui.screen() == Ui::Config && !t.ui.confirmed());
    }
    {   // pairing: nothing shown without a press; the first press shows the code and
        // cannot confirm even when held; a second press held 2 s confirms
        Bench t;
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Config);
        t.ui.pairingStart(t.now, "123456");
        assert(t.ui.screen() == Ui::Off && t.ui.pairing()); // the config went off
        t.level(false, 1000);
        assert(t.ui.screen() == Ui::Off);
        t.level(true, 3000); // shows the code, held long: still no confirmation
        assert(t.ui.screen() == Ui::Code && !t.ui.confirmed() && !strcmp(t.ui.digits(), "123456"));
        t.level(false, 200);
        t.level(true, 1000); // armed, released early: no
        assert(t.ui.armed());
        t.level(false, 200);
        assert(!t.ui.armed() && !t.ui.confirmed() && t.ui.screen() == Ui::Code);
        t.level(true, 2100);
        assert(t.ui.confirmed() && t.ui.screen() == Ui::Confirmed);
        t.level(false, 200);
        t.ui.pairingEnd(t.now, true);
        assert(t.ui.screen() == Ui::Paired && !t.ui.pairing() && !*t.ui.digits());
        t.level(false, Ui::ResultMs + 10);
        assert(t.ui.screen() == Ui::Off);
    }
    {   // pairing that times out with the code on the screen; one without any press
        Bench t;
        t.ui.pairingStart(t.now, "654321");
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Code);
        t.ui.pairingEnd(t.now, false);
        assert(t.ui.screen() == Ui::Failed && !t.ui.confirmed());
        t.level(false, Ui::ResultMs + 10);
        assert(t.ui.screen() == Ui::Off);
        t.ui.pairingStart(t.now, "111111");
        t.ui.pairingEnd(t.now, false);
        assert(t.ui.screen() == Ui::Off); // never shown: stays off
        // a confirmed pairing whose PAIR_COMPLETE never comes goes off by itself
        t.ui.pairingStart(t.now, "222222");
        t.level(true, 100); t.level(false, 100); t.level(true, 2100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Confirmed);
        t.level(false, Ui::ConfirmedMaxMs + 10);
        assert(t.ui.screen() == Ui::Off);
    }
    {   // screen text: UTF-8 and the Cyrillic glyphs
        uint32_t code = 0;
        assert(utf8Next("\xd0\x9d", code) == 2 && code == 0x41d);
        assert(utf8Next("\xe2\x82\xac", code) == 3 && code == 0x20ac);
        assert(utf8Next("\xf0\x9f\x98\x80", code) == 4 && code == 0x1f600);
        assert(utf8Next("\xd0" "A", code) == 1 && code == '?');
        assert(utf8Next("\xff", code) == 1 && code == '?' && utf8Next("", code) == 0);
        assert(utf8Chars("\xd0\x9d\xd0\xbe\xd0\xb4\xd0\xb0 T114") == 9);
        char ascii = 0;
        uint8_t rows[8] = {};
        unsigned own = 0, classic = 0;
        // every letter of the Russian and Ukrainian alphabets has a glyph of its own or a
        // Latin look-alike, never the '?' of an unknown character
        for (uint32_t c = 0x410; c < 0x450; ++c) {
            const GlyphKind k = glyphFor(c, ascii, rows);
            assert(k == GlyphOwn || ascii != '?');
            own += k == GlyphOwn;
            classic += k == GlyphClassic;
        }
        for (uint32_t c : {0x401u, 0x451u, 0x404u, 0x454u, 0x406u, 0x456u, 0x407u, 0x457u, 0x490u, 0x491u})
            assert(glyphFor(c, ascii, rows) == GlyphOwn || ascii != '?');
        assert(own == 46 && classic == 18); // 64 letters: 18 look like Latin ones
        assert(glyphFor(0x410, ascii, rows) == GlyphClassic && ascii == 'A');
        assert(glyphFor(0x443, ascii, rows) == GlyphClassic && ascii == 'y');
        assert(glyphFor(0x411, ascii, rows) == GlyphOwn && rows[0] == 0x1f && rows[3] == 0x1e && rows[6] == 0x1e);
        assert(glyphFor(0x491, ascii, rows) == GlyphOwn && rows[1] == 0x01 && rows[2] == 0x1f);
        assert(glyphFor('x', ascii, rows) == GlyphClassic && ascii == 'x');
        assert(glyphFor(0x3b1, ascii, rows) == GlyphClassic && ascii == '?'); // Greek: not in the font
        for (uint32_t c = 0x400; c < 0x4ff; ++c)
            if (glyphFor(c, ascii, rows) == GlyphOwn)
                for (uint8_t r : rows) assert(r < 0x20); // 5 columns
        assert(cyrillicGlyphCount() == 54 + 24);
    }
    {   // silent mode: no config screen, the pairing code still on a press
        Bench t;
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Config);
        t.ui.setSilent(t.now, true);
        assert(t.ui.screen() == Ui::Off);
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Off);
        t.ui.pairingStart(t.now, "135790");
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Code);
        t.level(true, 2100); t.level(false, 100);
        assert(t.ui.confirmed());
        t.ui.pairingEnd(t.now, true);
        assert(t.ui.screen() == Ui::Paired); // the result of a pairing the user started
        t.ui.setSilent(t.now, false);
        t.level(false, Ui::ResultMs + 10);
        t.level(true, 100); t.level(false, 100);
        assert(t.ui.screen() == Ui::Config);
    }
    {   // battery level and bar
        assert(batteryPercent(4300) == 100 && batteryPercent(4190) == 100 && batteryPercent(3720) == 50);
        assert(batteryPercent(3100) == 0 && batteryPercent(2500) == 0 && batteryPercent(3300) == 10);
        assert(batteryPercent(3760) == 55 && batteryPercent(4120) == 95);
        for (uint16_t mv = 3000; mv < 4300; ++mv) assert(batteryPercent(mv) <= batteryPercent(mv + 1));
        assert(batteryColor(0) == BatteryRed && batteryColor(2) == BatteryRed && batteryColor(3) == BatteryYellow);
        assert(batteryColor(50) == BatteryYellow && batteryColor(51) == BatteryGreen && batteryColor(100) == BatteryGreen);
        assert(batteryBarWidth(100, 240) == 240 && batteryBarWidth(50, 240) == 120 && batteryBarWidth(1, 240) == 2);
        assert(batteryBarWidth(0, 240) == 1 && batteryBarWidth(150, 240) == 240);
    }
    puts("OK: node screen and USER button (debounce, press/hold, config 10 s, pairing code only after a press, "
         "confirm only by a later 2 s hold, results; silent mode; UTF-8 and Cyrillic glyphs; battery level and bar)");
}
