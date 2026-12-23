// Host test of the LoRa framing (RNode_Firmware 56775c51 transmit()/receive_callback()),
// the airtime budget and the LXMF announce data of step 3b.
#include "../t114/lxmf_data.h"
#include "../t114/radio_settings.h"
#include "../t114/ui_settings.h"
#include "../t114/rnode_frame.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace reticulim;
using rnode::Frame;

namespace {
std::vector<uint8_t> pattern(size_t n) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = static_cast<uint8_t>(i * 7 + 3);
    return v;
}

// The receive side must give back exactly the packet the transmit side split.
void roundTrip(size_t n, uint8_t random) {
    std::vector<uint8_t> p = pattern(n);
    Frame f[2];
    const size_t count = rnode::split(p.data(), n, random, f);
    assert(count == (n <= 254 ? 1u : 2u));
    for (size_t i = 0; i < count; ++i) {
        assert(f[i].length >= 2 && f[i].length <= 255);
        assert((f[i].data[0] & 0xf0) == (random & 0xf0));
        assert(((f[i].data[0] & rnode::FlagSplit) != 0) == (count == 2));
        assert((f[i].data[0] & 0x0e) == 0);
    }
    if (count == 2) assert(f[0].length == 255 && f[1].length == 1 + n - 254);
    rnode::Reassembler r;
    for (size_t i = 0; i < count; ++i) {
        const bool done = r.feed(f[i].data, f[i].length);
        assert(done == (i + 1 == count));
    }
    assert(r.size() == n && !memcmp(r.packet(), p.data(), n));
    assert(r.dropped() == 0);
}
}

int main() {
    // split(): limits and the RNode split threshold (size > SINGLE_MTU - HEADER_L).
    Frame f[2];
    std::vector<uint8_t> big = pattern(509);
    assert(rnode::split(big.data(), 0, 0, f) == 0);
    assert(rnode::split(big.data(), 509, 0, f) == 0);
    for (size_t n : {1u, 2u, 100u, 253u, 254u, 255u, 256u, 400u, 507u, 508u})
        for (uint8_t random : {0x00, 0x5a, 0xff}) roundTrip(n, random);

    // Frames as RNode sends them: header 0x30 (single), 0x71 (split, sequence 7).
    rnode::Reassembler r;
    const uint8_t single[] = {0x30, 'a', 'b', 'c'};
    assert(r.feed(single, sizeof(single)) && r.size() == 3 && !memcmp(r.packet(), "abc", 3));
    assert(!r.feed(single, 1)); // header only: nothing to deliver
    std::vector<uint8_t> first(255, 0x11), second = {0x71, 0x22, 0x23};
    first[0] = 0x71;
    assert(!r.feed(first.data(), first.size()));
    assert(r.feed(second.data(), second.size()) && r.size() == 256);
    assert(r.packet()[253] == 0x11 && r.packet()[254] == 0x22 && r.packet()[255] == 0x23);

    // A split packet broken by a single frame: the partial packet is dropped and the
    // single frame still arrives (RNode: "!isSplitPacket(header)" clears read_len).
    assert(!r.feed(first.data(), first.size()));
    assert(r.feed(single, sizeof(single)) && r.size() == 3 && r.dropped() == 1);
    // First part of another split packet (other sequence) restarts the assembly.
    std::vector<uint8_t> other(first);
    other[0] = 0x91;
    assert(!r.feed(first.data(), first.size()));
    assert(!r.feed(other.data(), other.size()) && r.dropped() == 2);
    second[0] = 0x91;
    assert(r.feed(second.data(), second.size()) && r.size() == 256);
    // A lone second part (no first part) starts an assembly that a later frame drops.
    second[0] = 0xa1;
    assert(!r.feed(second.data(), second.size()));
    assert(r.feed(single, sizeof(single)) && r.dropped() == 3);
    puts("OK: RNode LoRa framing (split threshold 254, sequence nibble, reassembly)");

    // Time on air (SX126x datasheet 6.1.4), worked by hand:
    // 188 bytes (our announce frame), SF7, 125 kHz, 4/5, 24 symbols preamble:
    // symbol 1.024 ms; ceil((8*188 + 16 - 28 + 8 + 20) / 28) = 55 coded blocks;
    // (24 + 8) + 4.25 + 55 * 5 = 311.25 symbols = 318.72 ms.
    assert(loraAirtimeUs(188, 7, 125000, 5, 24) == 318720);
    // 255 bytes (longest frame): ceil(2056 / 28) = 74; 36.25 + 370 = 406.25 symbols = 416 ms.
    assert(loraAirtimeUs(255, 7, 125000, 5, 24) == 416000);
    // SF12/125 kHz has 32.768 ms symbols: low data rate optimisation, divisor 4 * 10.
    // 10 bytes: ceil((80 + 16 - 48 + 8 + 20) / 40) = 2; 36.25 + 10 = 46.25 symbols.
    assert(loraAirtimeUs(10, 12, 125000, 5, 24) == 1515520);
    // BW 500 kHz would be four times shorter: the measured TX time tells them apart.
    assert(loraAirtimeUs(188, 7, 500000, 5, 24) == 318720 / 4);
    assert(loraAirtimeUs(188, 4, 125000, 5, 24) == 0 && loraAirtimeUs(188, 7, 0, 5, 24) == 0);
    puts("OK: LoRa time on air (SF7 announce 318.72 ms, longest frame 416 ms, SF12 with LDRO)");

    // Airtime: 1% of an hour in 60 one-minute bins, wrapping millis().
    AirtimeBudget a;
    uint32_t t = 0xfffff000u; // close to the uint32_t wrap
    assert(a.allows(t, 36000) && !a.allows(t, 36001));
    a.add(t, 30000);
    assert(a.used(t) == 30000 && a.allows(t, 6000) && !a.allows(t, 6001));
    t += 30UL * 60000; // half an hour later, still inside the window
    assert(a.used(t) == 30000);
    a.add(t, 6000);
    assert(!a.allows(t, 1));
    t += 31UL * 60000; // the first 30 s left the window, the 6 s did not
    assert(a.used(t) == 6000);
    t += 2UL * 3600000; // long idle period clears everything
    assert(a.used(t) == 0);
    puts("OK: airtime budget (1% per hour, sliding window, millis() wrap)");

    // LXMF announce data: [name, nil, [], nil] as msgpack.
    uint8_t data[300];
    const size_t n = lxmfAnnounceData("Reticulim T114", data, sizeof(data));
    const uint8_t expected[] = {0x94, 0xc4, 14, 'R', 'e', 't', 'i', 'c', 'u', 'l', 'i', 'm', ' ',
                                'T', '1', '1', '4', 0xc0, 0x90, 0xc0};
    assert(n == sizeof(expected) && !memcmp(data, expected, n));
    assert(lxmfAnnounceData("x", data, 6) == 0);
    char name[33];
    assert(lxmfDisplayName(data, n, name, sizeof(name)) && !strcmp(name, "Reticulim T114"));

    // Display names as other LXMF clients announce them.
    const uint8_t lxmf131[] = {0x94, 0xc4, 4, 'A', 'n', 'n', 'a', 0xc0, 0x91, 0x00, 0xc0};
    assert(lxmfDisplayName(lxmf131, sizeof(lxmf131), name, sizeof(name)) && !strcmp(name, "Anna"));
    const uint8_t fixstr[] = {0x92, 0xa3, 'B', 'o', 'b', 0x08};
    assert(lxmfDisplayName(fixstr, sizeof(fixstr), name, sizeof(name)) && !strcmp(name, "Bob"));
    const uint8_t nilName[] = {0x92, 0xc0, 0xc0};
    assert(!lxmfDisplayName(nilName, sizeof(nilName), name, sizeof(name)) && !name[0]);
    const uint8_t legacy[] = {'O', 'l', 'd', ' ', 'n', 'o', 'd', 'e'};
    assert(lxmfDisplayName(legacy, sizeof(legacy), name, sizeof(name)) && !strcmp(name, "Old node"));
    const uint8_t cyrillic[] = {0x94, 0xc4, 12, 0xd0, 0x9f, 0xd1, 0x80, 0xd0, 0xb8, 0xd0, 0xb2,
                                0xd0, 0xb5, 0xd1, 0x82, 0xc0, 0x90, 0xc0}; // "Привет"
    assert(lxmfDisplayName(cyrillic, sizeof(cyrillic), name, sizeof(name)) &&
           !strcmp(name, "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82"));
    char small[6]; // room for two 2-byte characters: truncated on a character boundary
    assert(lxmfDisplayName(cyrillic, sizeof(cyrillic), small, sizeof(small)) &&
           !strcmp(small, "\xd0\x9f\xd1\x80"));
    const uint8_t control[] = {0x91, 0xa6, ' ', 'a', '\n', '"', 0, 'b'};
    assert(lxmfDisplayName(control, sizeof(control), name, sizeof(name)) && !strcmp(name, "a '\x62"));
    const uint8_t badUtf8[] = {0x91, 0xc4, 2, 0xd0, 0x41};
    assert(!lxmfDisplayName(badUtf8, sizeof(badUtf8), name, sizeof(name)));
    const uint8_t truncated[] = {0x91, 0xc4, 9, 'a'};
    assert(!lxmfDisplayName(truncated, sizeof(truncated), name, sizeof(name)));

    // Python RNS 1.6 appends an 18-byte stamp extension to every announce's app data
    // (bytes from a real RNS 1.6.1 announce with app_data b"Old node").
    const uint8_t stamped[] = {'O', 'l', 'd', ' ', 'n', 'o', 'd', 'e', 0xc1, 0x00, 0xb0, 0xc8,
                               0xe8, 0xcd, 0xa2, 0x50, 0xfc, 0x25, 0xba, 0xc2, 0xc0, 0xac, 0x33,
                               0x29, 0x80, 0x0c};
    assert(announceAppDataSize(stamped, sizeof(stamped)) == 8);
    assert(lxmfDisplayName(stamped, sizeof(stamped), name, sizeof(name)) && !strcmp(name, "Old node"));
    assert(announceAppDataSize(stamped + 8, 18) == 0);   // extension only (no app data)
    assert(announceAppDataSize(stamped, 17) == 17);      // too short for an extension
    uint8_t extended[sizeof(stamped)];
    memcpy(extended, stamped, sizeof(stamped));
    extended[sizeof(extended) - 1] |= 0x80;              // unknown (extended) format: kept
    assert(announceAppDataSize(extended, sizeof(extended)) == sizeof(extended));
    assert(announceAppDataSize(expected, sizeof(expected)) == sizeof(expected)); // ours: none
    puts("OK: LXMF announce data (node name, LXMF 0.5+ and legacy names, UTF-8 safety)");
    {   // the node's own name (NAME)
        auto ok = [](const std::string& n) { return nodeNameValid(reinterpret_cast<const uint8_t*>(n.data()), n.size()); };
        assert(ok("Reticulim T114") && ok("Нода Дениса") && ok("x") && ok(std::string(32, 'a')));
        assert(!ok("") && !ok(std::string(33, 'a')) && !ok(" lead") && !ok("trail ") && !ok("tab\there"));
        assert(!ok("\xd0") && !ok("\xc0\xaf") && !ok("\xed\xa0\x80") && !ok("\xc2\x85") && !ok("a\x7f"));
        assert(ok("\xf0\x9f\x98\x80 ok") && !ok("\xff"));
        assert(nodeNameValid(nullptr, 0) == false);
        puts("OK: node name check (UTF-8, 1..32 bytes, no control characters or edge spaces)");
    }

    // Radio settings (11 Dec 2026)
    {
        RadioSettings d;
        char text[160];
        radioSettingsText(d, text, sizeof(text));
        assert(std::string(text) == "freq=868300000 bw=125000 sf=7 cr=5 txp=14 air=1.0 rule=1.0/14 warn=-");
        assert(!radioSettingsError(d) && radioBitrate(d) == 5468 && radioPreamble(d) == 24);
        // RNode updateBitrate(): at least 18 symbols, 24 ms, 6 ms above 30 kbit/s
        RadioSettings s12 = d; s12.sf = 12;
        assert(radioPreamble(s12) == 18 && radioBitrate(s12) == 292);
        RadioSettings w7 = d; w7.bandwidth = 500000;
        assert(radioBitrate(w7) == 21875 && radioPreamble(w7) == 94);
        RadioSettings w5 = w7; w5.sf = 5;
        assert(radioBitrate(w5) == 62500 && radioPreamble(w5) == 94);
        assert(loraAirtimeUs(20, 12, 125000, 5, 8) == 1318912); // Semtech calculator, LDRO on
        // parsing
        RadioSettings s = d;
        const char* bad = nullptr;
        assert(radioSettingsParse("freq=869.525 air=10", s, &bad) && !bad);
        assert(s.frequency == 869525000 && s.airtimeTenths == 100);
        radioSettingsText(s, text, sizeof(text));
        assert(std::string(text) == "freq=869525000 bw=125000 sf=7 cr=5 txp=14 air=10.0 rule=10.0/27 warn=-");
        assert(radioSettingsParse("txp=22 bw=250", s, &bad) && s.txPower == 22 && s.bandwidth == 250000);
        assert(radioWarnings(s) == 0); // 869.400-869.650: inside, 22 dBm below 27
        assert(radioSettingsParse("bw=500", s, &bad) && radioWarnings(s) == WarnBand && !radioBand(s));
        radioSettingsText(s, text, sizeof(text));
        assert(std::string(text).find("rule=none warn=band") != std::string::npos);
        assert(radioSettingsParse("defaults txp=20 air=2.5", s, &bad) && s.frequency == 868300000);
        assert(s.airtimeTenths == 25 && radioWarnings(s) == (WarnAirtime | WarnPower));
        radioSettingsText(s, text, sizeof(text));
        assert(std::string(text).find("air=2.5 rule=1.0/14 warn=airtime,power") != std::string::npos);
        assert(radioSettingsParse("freq=868 bw=62.5 sf=9 cr=4/8 txp=-9 air=0.1%", s, &bad));
        assert(s.frequency == 868000000 && s.bandwidth == 62500 && s.sf == 9 && s.cr == 8 && s.txPower == -9 &&
               s.airtimeTenths == 1);
        assert(radioWarnings(s) == WarnBand); // 867.969..868.031 crosses the 868.0 border
        assert(radioSettingsParse("bw=7.8 freq=868100000", s, &bad) && s.bandwidth == 7800 && s.frequency == 868100000);
        assert(radioSettingsParse("bw=41.7", s, &bad) && s.bandwidth == 41700);
        const RadioSettings before = s;
        assert(!radioSettingsParse("sf=8 bw=100", s, &bad) && s == before && std::string(bad) == "bw=100");
        assert(!radioSettingsParse("freq=abc", s, &bad) && std::string(bad) == "freq=abc" && s == before);
        assert(!radioSettingsParse("mode=x", s, &bad) && !radioSettingsParse("sf=", s, &bad));
        assert(!radioSettingsParse("air=0.05", s, &bad) && !radioSettingsParse("sf=7.5", s, &bad));
        assert(radioSettingsParse("sf=13", s, &bad) && std::string(radioSettingsError(s)) == "sf");
        s = before;
        assert(radioSettingsParse("txp=23", s, &bad) && std::string(radioSettingsError(s)) == "txp");
        s = before;
        assert(radioSettingsParse("air=0", s, &bad) && std::string(radioSettingsError(s)) == "air");
        s = before;
        assert(radioSettingsParse("freq=100", s, &bad) && std::string(radioSettingsError(s)) == "freq");
        assert(radioSettingsParse("", s, &bad) && radioSettingsParse("   ", s, &bad));
        // record
        uint8_t rec[RadioRecordSize];
        RadioSettings back;
        assert(radioSettingsPack(before, rec) == RadioRecordSize && radioSettingsUnpack(rec, sizeof(rec), back) && back == before);
        rec[1] = 2;
        assert(!radioSettingsUnpack(rec, sizeof(rec), back));
        rec[1] = 1; rec[10] = 13; // sf 13
        assert(!radioSettingsUnpack(rec, sizeof(rec), back) && !radioSettingsUnpack(rec, 10, back));
        AirtimeBudget budget;
        budget.add(1000, 30000);
        budget.setLimit(360000); // 10 %
        assert(budget.allows(2000, 300000) && !budget.allows(2000, 330001) && budget.used(2000) == 30000);
        puts("OK: radio settings (RNode bit rate and preamble, parse, EU sub-bands and warnings, record, budget limit)");
        // light settings and the combined SET arguments
        UiSettings ui;
        RadioSettings radio;
        uiSettingsText(ui, text, sizeof(text));
        assert(std::string(text) == "led=30 silent=0 gps=0"); // GPS off by default (14 Dec 2026)
        assert(settingsParse("led=5 silent=on txp=10", radio, ui, &bad) && ui.led == 5 && ui.silent && radio.txPower == 10);
        assert(settingsParse("silent=off", radio, ui, &bad) && !ui.silent && ui.led == 5);
        assert(settingsParse("gps=on", radio, ui, &bad) && ui.gps && settingsParse("gps=off", radio, ui, &bad) && !ui.gps &&
               settingsParse("gps=1", radio, ui, &bad) && ui.gps);
        assert(!settingsParse("gps=yes", radio, ui, &bad) && std::string(bad) == "gps=yes" && ui.gps);
        const UiSettings u0 = ui;
        const RadioSettings r0 = radio;
        assert(!settingsParse("led=101", radio, ui, &bad) && std::string(bad) == "led=101" && ui == u0);
        assert(!settingsParse("led=50 silent=2", radio, ui, &bad) && ui == u0 && radio == r0);
        assert(!settingsParse("led=50 bw=100", radio, ui, &bad) && std::string(bad) == "bw=100" && ui == u0);
        assert(settingsParse("defaults", radio, ui, &bad) && ui == UiSettings() && radio == RadioSettings());
        assert(ledDuty(0) == 0 && ledDuty(100) == 255 && ledDuty(1) == 1 && ledDuty(50) == 64 && ledDuty(30) == 23);
        uint8_t urec[UiRecordSize];
        UiSettings uback;
        ui.led = 77; ui.silent = true; ui.gps = false;
        assert(uiSettingsPack(ui, urec) == UiRecordSize && uiSettingsUnpack(urec, sizeof(urec), uback) && uback == ui);
        assert(!uiSettingsUnpack(urec, UiRecordSize - 1, uback)); // version 2 needs the gps byte
        const uint8_t v1[4] = {ConfigUi, 1, 40, 1}; // the first build of 13 Dec: no gps byte
        assert(uiSettingsUnpack(v1, sizeof(v1), uback) && uback.led == 40 && uback.silent && !uback.gps);
        urec[4] = 2;
        assert(!uiSettingsUnpack(urec, sizeof(urec), uback));
        urec[4] = 0;
        urec[2] = 101;
        assert(!uiSettingsUnpack(urec, sizeof(urec), uback));
        puts("OK: light settings (led, silent, gps, combined SET with the radio, LED duty, record v1 and v2)");
    }
}
