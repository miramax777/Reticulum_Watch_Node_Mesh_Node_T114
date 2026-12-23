// NMEA parser and Sideband telemetry bytes (13 Dec 2026). Exact bytes for one fix are
// checked here; host/check_send.py decodes the same bytes with Sideband's own Telemeter.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "../t114/nmea.h"
#include "../t114/telemetry.h"
#include "../t114/telemetry_settings.h"
#include "../t114/beacon.h"
#include "../t114/positions.h"

using namespace reticulim;

static int failures = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            ++failures;                                                  \
        }                                                                \
    } while (0)

// Feeds a sentence body, adding '$', the checksum and CR LF; returns the last feed result.
static bool feedBody(NmeaParser& p, const char* body, bool badSum = false) {
    unsigned char sum = 0;
    for (const char* c = body; *c; ++c) sum ^= static_cast<unsigned char>(*c);
    if (badSum) sum ^= 1;
    char line[128];
    snprintf(line, sizeof line, "$%s*%02X\r\n", body, sum);
    bool changed = false;
    for (const char* c = line; *c; ++c) changed = p.feed(*c) || changed;
    return changed;
}

// gps_test emit: telemetry with every extra, as hex, for host/check_telemetry.py (Sideband).
static int emit() {
    Position p;
    p.lat = 39477765;
    p.lon = -327740;
    p.altCm = 4780;
    p.speedCkmh = 230;
    p.courseCdeg = 5830;
    p.accuracyCm = 1250;
    p.utc = 1797264482;
    p.time = 1797264490;
    p.battery = 94;
    TelemetrySettings s;
    s.precision = Precision100m;
    s.speed = false;
    telemetryApply(s, p);
    TelemetryExtras x;
    x.charging = true;
    x.hasTemperature = true;
    x.temperatureC = 27.25;
    x.info = "\xd0\x92 \xd0\xbf\xd0\xbe\xd1\x85\xd0\xbe\xd0\xb4\xd0\xb5 \xc2\xb7 RSSI -36 dBm SNR 12.0 dB"; // "В походе · RSSI ..."
    x.hasRam = true;
    x.ramCapacity = 178336;
    x.ramUsed = 59596;
    x.hasNvm = true;
    x.nvmCapacity = 49152;
    x.nvmUsed = 3180;
    uint8_t t[TelemetryMax];
    const size_t n = sidebandTelemetry(p, x, t, sizeof t);
    if (!n) return 1;
    for (size_t i = 0; i < n; ++i) printf("%02x", t[i]);
    printf("\n");
    return 0;
}

// gps_test parse <hex>: the position of telemetry bytes (host/check_telemetry.py feeds what
// Sideband's own Telemeter packs) as "lat lon alt speed course accuracy utc time battery".
static int parse(const char* hexText) {
    std::string h(hexText);
    std::string bytes;
    for (size_t i = 0; i + 1 < h.size(); i += 2) bytes.push_back(static_cast<char>(strtoul(h.substr(i, 2).c_str(), nullptr, 16)));
    Position p;
    if (!sidebandPosition(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), p)) {
        printf("none\n");
        return 0;
    }
    printf("%ld %ld %ld %lu %ld %u %lu %lu %d\n", (long) p.lat, (long) p.lon, (long) p.altCm, (unsigned long) p.speedCkmh,
           (long) p.courseCdeg, (unsigned) p.accuracyCm, (unsigned long) p.utc, (unsigned long) p.time, (int) p.battery);
    return 0;
}

// 20 Dec 2026: positions others send (FIELD_TELEMETRY), the request ASKLOC sends, the book.
static void receiveTests() {
    Position pos;
    pos.lat = 39478123;
    pos.lon = -328456;
    pos.altCm = 4780;
    pos.speedCkmh = 412;
    pos.courseCdeg = 27050;
    pos.accuracyCm = 850;
    pos.utc = 1797264482;
    pos.time = 1797264490;
    pos.battery = 64;
    TelemetryExtras x;
    x.hasTemperature = true;
    x.temperatureC = 21.5;
    x.info = "статус";
    x.hasRam = true;
    x.ramCapacity = 1000;
    x.ramUsed = 10;
    uint8_t t[TelemetryMax];
    const size_t n = sidebandTelemetry(pos, x, t, sizeof t);
    Position back;
    CHECK(n && sidebandPosition(t, n, back));
    CHECK(back.lat == pos.lat && back.lon == pos.lon && back.altCm == pos.altCm && back.speedCkmh == pos.speedCkmh);
    CHECK(back.courseCdeg == pos.courseCdeg && back.accuracyCm == pos.accuracyCm && back.utc == pos.utc);
    CHECK(back.time == pos.time && back.battery == 64);
    for (size_t cut = 0; cut < n; ++cut) CHECK(!sidebandPosition(t, cut, back)); // truncated: refused, no overrun
    // older Sideband: plain numbers in degrees and metres; nil location: none; no battery
    static const uint8_t plain[] = {0x82, 0x01, 0x05, 0x02, 0x97, 0xcb, 0x40, 0x43, 0xbd, 0x2f, 0x1a, 0x9f, 0xbe, 0x77,
                                    0xcb, 0xbf, 0xd4, 0xfd, 0xf3, 0xb6, 0x45, 0xa1, 0xcb, 0x10, 0x00, 0x00, 0x00, 0x7f};
    CHECK(sidebandPosition(plain, sizeof plain, back));
    CHECK(back.lat == 39478000 && back.lon == -328000 && back.altCm == 1600 && back.speedCkmh == 0 && back.battery == -1);
    CHECK(back.utc == 127 && back.time == 5);
    static const uint8_t none[] = {0x82, 0x01, 0x05, 0x02, 0xc0};
    CHECK(!sidebandPosition(none, sizeof none, back));
    static const uint8_t far[] = {0x81, 0x02, 0x92, 0xc4, 0x04, 0x7f, 0xff, 0xff, 0xff, 0xc4, 0x04, 0x00, 0x00, 0x00, 0x00};
    CHECK(!sidebandPosition(far, sizeof far, back)); // latitude 2147 degrees
    // a battery that is a map, an unknown sensor that is a map: skipped
    static const uint8_t odd[] = {0x83, 0x04, 0x81, 0x01, 0x02, 0x30, 0x81, 0xa1, 0x61, 0x01,
                                  0x02, 0x96, 0xc4, 0x04, 0x00, 0x00, 0x00, 0x01, 0xc4, 0x04, 0x00, 0x00, 0x00, 0x02,
                                  0xc0, 0xc0, 0xc0, 0xc0};
    CHECK(sidebandPosition(odd, sizeof odd, back) && back.lat == 1 && back.lon == 2 && back.battery == -1);

    // the fields map
    uint8_t fields[TelemetryMax + 8];
    const size_t f = lxmfTelemetryFields(t, n, fields, sizeof fields);
    FieldsInfo info;
    CHECK(lxmfFieldsInfo(fields, f, info) && info.count == 1 && info.telemetry == fields + 4 && info.telemetrySize == n);
    CHECK(!info.commands && !info.telemetryRequest);
    CHECK(!lxmfFieldsInfo(fields, 0, info));
    static const uint8_t empty[] = {0x80};
    CHECK(lxmfFieldsInfo(empty, 1, info) && info.count == 0 && !info.telemetry);

    // the request: {9: [{1: [timebase, false]}]}
    uint8_t request[TelemetryRequestMax];
    const size_t r = lxmfTelemetryRequestFields(1797178090, request, sizeof request);
    static const uint8_t expected[] = {0x81, 0x09, 0x91, 0x81, 0x01, 0x92, 0xce, 0x6b, 0x1e, 0xc2, 0xea, 0xc2};
    CHECK(r == sizeof expected && !memcmp(request, expected, r));
    CHECK(lxmfTelemetryRequestFields(0, request, sizeof request) == 8 && request[6] == 0x00);
    CHECK(lxmfTelemetryRequestFields(1797178090, request, sizeof expected - 1) == 0);
    CHECK(lxmfFieldsInfo(expected, sizeof expected, info) && info.commands && info.telemetryRequest && !info.telemetry);
    // a request with the old form ({1: timebase}) and telemetry next to it
    static const uint8_t both[] = {0x82, 0x09, 0x91, 0x81, 0x01, 0x05, 0x02, 0xc4, 0x02, 0x80, 0x00};
    CHECK(lxmfFieldsInfo(both, sizeof both, info) && info.telemetryRequest && info.telemetry == both + 9 && info.telemetrySize == 2);
    // commands that are not a list: skipped, the rest still read
    static const uint8_t odd2[] = {0x82, 0x09, 0x05, 0x02, 0xc4, 0x01, 0x80};
    CHECK(lxmfFieldsInfo(odd2, sizeof odd2, info) && info.commands && !info.telemetryRequest && info.telemetrySize == 1);

    // the book: newest first, one per sender, the oldest drops out
    PositionBook book;
    PositionEntry e;
    for (unsigned i = 0; i < PositionMax + 3; ++i) {
        memset(e.hash, 0, 16);
        e.hash[0] = static_cast<uint8_t>(i);
        e.position.lat = static_cast<int32_t>(i);
        book.add(e);
    }
    CHECK(book.count() == PositionMax);
    PositionEntry got;
    CHECK(book.at(0, got) && got.hash[0] == PositionMax + 2 && book.at(PositionMax - 1, got) && got.hash[0] == 3);
    CHECK(!book.at(PositionMax, got));
    e.hash[0] = 7;
    e.position.lat = -70;
    book.add(e);
    CHECK(book.count() == PositionMax && book.at(0, got) && got.position.lat == -70 && book.find(e.hash) == 0);
    CHECK(book.at(1, got) && got.hash[0] == PositionMax + 2);
    e.hash[0] = 2;
    CHECK(book.find(e.hash) == -1);
    PositionEntry shown;
    for (unsigned i = 0; i < 16; ++i) shown.hash[i] = static_cast<uint8_t>(0xb0 + i);
    shown.position = pos;
    shown.received = 1797264500;
    shown.verified = true;
    char line[200];
    positionText(3, 9, shown, line, sizeof line);
    CHECK(!strcmp(line, "LOC 3 9 b0b1b2b3b4b5b6b7b8b9babbbcbdbebf 39478123 -328456 4780 850 412 27050 1797264482 "
                        "1797264490 1797264500 64 1"));
}

static void settingsTests() {
    TelemetrySettings s;
    char text[200];
    telemetrySettingsText(s, text, sizeof text);
    CHECK(!strcmp(text, "prec=0 alt=1 spd=1 crs=1 bat=1 temp=0 sig=0 status=0 node=0 text="));
    const char* bad = nullptr;
    CHECK(telemetrySettingsParse("prec=2 temp=1 sig=1 status=1 node=1 bat=0 text=d092d0bfd0bed185d0bed0b4d0b5", s, &bad));
    CHECK(s.precision == 2 && s.temperature && s.signal && s.status && s.node && !s.battery && !strcmp(s.text, "\xd0\x92\xd0\xbf\xd0\xbe\xd1\x85\xd0\xbe\xd0\xb4\xd0\xb5"));
    const TelemetrySettings before = s;
    CHECK(!telemetrySettingsParse("prec=3", s, &bad) && s == before && !strcmp(bad, "prec=3"));
    CHECK(!telemetrySettingsParse("alt=2", s, &bad) && s == before);
    CHECK(!telemetrySettingsParse("text=2020", s, &bad) && s == before);  // edge spaces
    CHECK(!telemetrySettingsParse("text=0a", s, &bad) && s == before);    // control character
    CHECK(!telemetrySettingsParse("color=1", s, &bad) && s == before);
    const std::string tooLong = "text=" + std::string(66, '6'); // 33 bytes
    CHECK(!telemetrySettingsParse(tooLong.c_str(), s, &bad) && s == before);
    CHECK(telemetrySettingsParse("text=", s, &bad) && s.text[0] == 0);
    CHECK(telemetrySettingsParse("defaults", s, &bad) && s == TelemetrySettings());
    // record round trip
    s.precision = 1;
    s.course = false;
    s.node = true;
    memcpy(s.text, "abc", 4);
    uint8_t rec[TelemetryRecordMax];
    const size_t n = telemetrySettingsPack(s, rec);
    TelemetrySettings back;
    CHECK(n == 7 && telemetrySettingsUnpack(rec, n, back) && back == s);
    rec[2] = 3;
    CHECK(!telemetrySettingsUnpack(rec, n, back));
    // precision: 0.001 deg / 0.01 deg, accuracy raised, fields switched off
    Position p;
    p.lat = 39477765;
    p.lon = -327740;
    p.altCm = 4780;
    p.speedCkmh = 230;
    p.courseCdeg = 5830;
    p.accuracyCm = 1250;
    p.battery = 50;
    Position q = p;
    TelemetrySettings t;
    telemetryApply(t, q);
    CHECK(q.lat == p.lat && q.lon == p.lon && q.accuracyCm == 1250 && q.altCm == 4780 && q.battery == 50);
    t.precision = Precision100m;
    t.altitude = false;
    t.battery = false;
    q = p;
    telemetryApply(t, q);
    CHECK(q.lat == 39478000 && q.lon == -328000 && q.accuracyCm == 11100 && q.altCm == 0 && q.speedCkmh == 230 &&
          q.battery == -1);
    t.precision = Precision1km;
    t.speed = t.course = false;
    q = p;
    telemetryApply(t, q);
    CHECK(q.lat == 39480000 && q.lon == -330000 && q.accuracyCm == 65535 && q.speedCkmh == 0 && q.courseCdeg == 0);
}

// GPS beacon (16 Dec 2026): settings, record, the airtime estimate and the capacity.
static void beaconTests() {
    BeaconSettings s;
    char text[64];
    beaconSettingsText(s, text, sizeof text);
    CHECK(!strcmp(text, "interval=600 still=1") && s.count == 0);
    const char* bad = nullptr;
    CHECK(beaconSettingsParse("interval=300 still=0", s, &bad) && s.interval == 300 && !s.still);
    const BeaconSettings before = s;
    CHECK(!beaconSettingsParse("interval=301", s, &bad) && s.interval == 300 && !strcmp(bad, "interval=301"));
    CHECK(!beaconSettingsParse("still=2", s, &bad) && !beaconSettingsParse("speed=1", s, &bad) && !s.still);
    CHECK(!beaconSettingsParse("", s, &bad) && !beaconSettingsParse("interval=", s, &bad));
    CHECK(s.interval == before.interval && s.still == before.still);
    for (uint16_t v : BeaconIntervals) CHECK(beaconIntervalValid(v));
    CHECK(!beaconIntervalValid(0) && !beaconIntervalValid(30) && !beaconIntervalValid(7200));
    // the list: add (twice is once), full at 8, remove keeps the order
    uint8_t h[10][16];
    for (unsigned i = 0; i < 10; ++i) memset(h[i], 0x10 + i, 16);
    for (unsigned i = 0; i < 8; ++i) CHECK(s.add(h[i]));
    CHECK(s.add(h[3]) && s.count == 8 && !s.add(h[8]) && s.count == 8);
    CHECK(s.remove(h[2]) && !s.remove(h[2]) && s.count == 7 && s.find(h[3]) == 2 && s.find(h[7]) == 6);
    // record round trip; bad records refused
    uint8_t rec[BeaconRecordMax];
    size_t n = beaconSettingsPack(s, rec);
    BeaconSettings back;
    CHECK(n == 6 + 16 * 7 && beaconSettingsUnpack(rec, n, back) && back.count == 7 && back.interval == 300 &&
          !back.still && !memcmp(back.to, s.to, 16 * 7));
    CHECK(!beaconSettingsUnpack(rec, n - 1, back));
    rec[2] = 7;
    CHECK(!beaconSettingsUnpack(rec, n, back));
    BeaconSettings empty;
    n = beaconSettingsPack(empty, rec);
    CHECK(n == 6 && beaconSettingsUnpack(rec, n, back) && back.count == 0 && back.interval == 600 && back.still);
    // packet and airtime: 72 bytes of telemetry make a 275-byte packet (the size rnstatus
    // saw from SENDLOC on 14 Dec): two frames, 416 + 73 ms at SF7/125 kHz
    CHECK(beaconPacketSize(72) == 275);
    RadioSettings r;
    CHECK(beaconMessageMs(r, 72) == 489);
    CHECK(beaconPacketSize(20) <= 254 && beaconMessageMs(r, 20) < 416);
    // capacity: half of 1 % (18 s an hour); 489 ms each
    CHECK(beaconCapacity(r, 600, 72) == 6 && beaconCapacity(r, 300, 72) == 3 && beaconCapacity(r, 900, 72) == 8);
    CHECK(beaconCapacity(r, 60, 72) == 0);
    r.airtimeTenths = 100; // 10 % at 869.525 MHz
    CHECK(beaconCapacity(r, 60, 72) == 6 && beaconCapacity(r, 300, 72) == 8);
    r.airtimeTenths = 30; // the user's 3 %
    CHECK(beaconCapacity(r, 300, 72) == 8 && beaconCapacity(r, 120, 72) == 3);
    r.airtimeTenths = 10;
    r.sf = 9; // slower: fewer
    CHECK(beaconCapacity(r, 600, 72) < 6);
    // share of the airtime limit: 1 recipient every 10 min at 3 %: 469 ms * 6 / 108 s = 2.6 -> 3
    RadioSettings air3;
    air3.airtimeTenths = 30;
    CHECK(beaconMessageMs(air3, 53) == 469);
    CHECK(beaconSharePercent(air3, 600, 1, 53) == 3 && beaconSharePercent(air3, 600, 0, 53) == 0);
    CHECK(beaconSharePercent(RadioSettings(), 300, 3, 72) == 49 && beaconSharePercent(RadioSettings(), 300, 4, 72) == 66);
    // rotation: 5 recipients, 2 allowed: 0 1 | 2 3 | 4 0 | 1 2; all allowed: everyone, start reset
    unsigned start = 0, pick[BeaconMax];
    CHECK(beaconRotation(5, 2, &start, pick) == 2 && pick[0] == 0 && pick[1] == 1 && start == 2);
    CHECK(beaconRotation(5, 2, &start, pick) == 2 && pick[0] == 2 && pick[1] == 3);
    CHECK(beaconRotation(5, 2, &start, pick) == 2 && pick[0] == 4 && pick[1] == 0);
    CHECK(beaconRotation(5, 2, &start, pick) == 2 && pick[0] == 1 && pick[1] == 2);
    CHECK(beaconRotation(3, 8, &start, pick) == 3 && pick[2] == 2 && start == 0);
    // distance: 0.001 deg of latitude is 111 m; of longitude at 39.5 deg about 86 m
    CHECK(beaconDistanceM(39477000, -327000, 39477000, -327000) == 0);
    const uint32_t dLat = beaconDistanceM(39477000, -327000, 39478000, -327000);
    const uint32_t dLon = beaconDistanceM(39477000, -327000, 39477000, -326000);
    CHECK(dLat >= 110 && dLat <= 112 && dLon >= 85 && dLon <= 87);
    CHECK(beaconDistanceM(39477000, -327000, 39477300, -327300) < BeaconStillMeters);
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "emit")) return emit();
    if (argc > 2 && !strcmp(argv[1], "parse")) return parse(argv[2]);
    if (argc > 2 && !strcmp(argv[1], "request")) { // the ASKLOC fields, as hex
        uint8_t r[TelemetryRequestMax];
        const size_t k = lxmfTelemetryRequestFields(static_cast<uint32_t>(strtoul(argv[2], nullptr, 10)), r, sizeof r);
        for (size_t i = 0; i < k; ++i) printf("%02x", r[i]);
        printf("\n");
        return k ? 0 : 1;
    }
    receiveTests();
    settingsTests();
    beaconTests();
    // Unix time
    CHECK(unixTime(1970, 1, 1, 0, 0, 0) == 0); // the epoch itself is 0 = "none"
    CHECK(unixTime(2000, 1, 1, 0, 0, 0) == 946684800u);
    CHECK(unixTime(2024, 2, 29, 12, 0, 0) == 1709208000u);
    CHECK(unixTime(2026, 12, 13, 10, 30, 15) == 1797157815u);
    CHECK(unixTime(2026, 13, 1, 0, 0, 0) == 0);

    // A fix: Stuttgart-ish, from a real L76K style output (GN talker).
    NmeaParser p;
    CHECK(!p.fix().valid);
    CHECK(feedBody(p, "GNGGA,103015.000,4846.12345,N,00911.54321,E,1,07,1.20,312.4,M,47.9,M,,"));
    CHECK(p.fix().sats == 7);
    CHECK(p.fix().hdopCenti == 120);
    CHECK(p.fix().hasAlt && p.fix().altCm == 31240 && p.fix().geoidCm == 4790);
    CHECK(!p.fix().valid); // GGA alone does not make a fix
    CHECK(feedBody(p, "GNRMC,103015.000,A,4846.12345,N,00911.54321,E,10.00,123.45,131226,,,A"));
    const GpsFix& f = p.fix();
    CHECK(f.valid);
    CHECK(f.lat == 48768724);  // 48 + 46.12345 / 60 = 48.7687241..
    CHECK(f.lon == 9192387);   // 9 + 11.54321 / 60 = 9.1923868..
    CHECK(f.speedCkmh == 1852); // 10 kn = 18.52 km/h
    CHECK(f.courseCdeg == 12345);
    CHECK(f.utc == 1797157815u);
    CHECK(p.sentences() == 2 && p.errors() == 0);

    char text[160];
    gpsFixText(f, true, 2, text, sizeof text);
    CHECK(!strcmp(text, "fix=1 lat=48.768724 lon=9.192387 alt=312.4m sats=7 hdop=1.20 speed=18.5km/h course=123.5 age=2s"));
    if (strcmp(text, "fix=1 lat=48.768724 lon=9.192387 alt=312.4m sats=7 hdop=1.20 speed=18.5km/h course=123.5 age=2s"))
        printf("%s\n", text);
    gpsFixText(f, false, 0, text, sizeof text);
    CHECK(!strcmp(text, "fix=0 sats=7 hdop=1.20"));
    CHECK(gpsFixText(f, true, 2, text, 10) == 9 && strlen(text) == 9);

    // southern and western hemispheres, 4 decimal minutes
    NmeaParser q;
    CHECK(feedBody(q, "GPRMC,000000.00,A,3352.1234,S,15112.5678,W,0.0,,010125,,,A"));
    CHECK(q.fix().lat == -33868723);
    CHECK(q.fix().lon == -151209463);
    CHECK(q.fix().courseCdeg == 0 && q.fix().speedCkmh == 0);
    CHECK(q.fix().utc == unixTime(2025, 1, 1, 0, 0, 0));
    gpsFixText(q.fix(), true, 0, text, sizeof text);
    CHECK(!strncmp(text, "fix=1 lat=-33.868723 lon=-151.209463 alt=0.0m sats=0", 52));
    GpsFix below = q.fix();
    below.altCm = -1250; // Dead Sea style
    below.lat = -500;    // -0.000500
    gpsFixText(below, true, 0, text, sizeof text);
    CHECK(!strncmp(text, "fix=1 lat=-0.000500 lon=-151.209463 alt=-12.5m", 46));

    // no fix yet: status V keeps valid false but the time is taken
    NmeaParser v;
    CHECK(feedBody(v, "GNRMC,235959.000,V,,,,,,,311226,,,N"));
    CHECK(!v.fix().valid);
    CHECK(v.fix().utc == unixTime(2026, 12, 31, 23, 59, 59));
    CHECK(feedBody(v, "GNGGA,235959.000,,,,,0,00,25.5,,,,,,"));
    CHECK(!v.fix().hasAlt && v.fix().sats == 0 && v.fix().hdopCenti == 2550);
    // a fix that is lost again
    CHECK(feedBody(v, "GNRMC,000001.000,A,0000.00000,N,00000.00000,E,0.0,0.0,010127,,,A"));
    CHECK(v.fix().valid && v.fix().lat == 0 && v.fix().lon == 0);
    CHECK(feedBody(v, "GNRMC,000002.000,V,,,,,,,010127,,,N"));
    CHECK(!v.fix().valid);

    // bad checksum, missing checksum, garbage, too long, other sentences
    NmeaParser e;
    CHECK(!feedBody(e, "GNRMC,103015.000,A,4846.12345,N,00911.54321,E,0.0,0.0,131226,,,A", true));
    CHECK(!e.fix().valid && e.errors() == 1);
    for (const char* c = "$GNRMC,1,A\r\n"; *c; ++c) e.feed(*c);
    CHECK(e.errors() == 2);
    for (int i = 0; i < 300; ++i) e.feed('x'); // outside a sentence: ignored
    e.feed('$');
    for (int i = 0; i < 150; ++i) e.feed('A'); // too long
    e.feed('\n');
    CHECK(e.errors() == 3);
    CHECK(!feedBody(e, "GPGSA,A,1,,,,,,,,,,,,,25.5,25.5,25.5")); // other sentences: counted, ignored
    CHECK(e.sentences() == 1);
    CHECK(!feedBody(e, "GNRMC,103015.000,A,4875.00000,N,00911.54321,E,0.0,0.0,131226,,,A")); // 75 min
    CHECK(!e.fix().valid);
    CHECK(!feedBody(e, "GNRMC,103015.000,A,4846.12345,X,00911.54321,E,0.0,0.0,131226,,,A"));
    // sentences glued together without CR LF before the next '$' are dropped, the next one counts
    for (const char* c = "$GNGGA,1,2"; *c; ++c) e.feed(*c);
    CHECK(feedBody(e, "GNRMC,103015.000,A,4846.12345,N,00911.54321,E,0.0,0.0,131226,,,A"));
    CHECK(e.fix().valid);

    // Satellites in view (GSV): per system, the best signal of a whole cycle
    NmeaParser g;
    CHECK(feedBody(g, "GNGGA,235959.000,,,,,0,00,25.5,,,,,,"));
    gpsFixText(g.fix(), false, 0, text, sizeof text);
    CHECK(!strcmp(text, "fix=0 sats=0 hdop=25.50")); // no GSV yet: no view/snr
    CHECK(feedBody(g, "GPGSV,3,1,11,01,45,120,30,02,30,200,25,03,10,300,,04,70,010,40"));
    CHECK(g.fix().inView == 11 && g.fix().snrMax == 0); // the cycle is not complete yet
    CHECK(feedBody(g, "GPGSV,3,2,11,05,10,100,22,06,20,110,,07,30,120,18,08,40,130,35,1")); // NMEA 4.1 signal id
    CHECK(feedBody(g, "GPGSV,3,3,11,09,50,140,44,10,60,150,,11,70,160,12"));
    CHECK(g.fix().inView == 11 && g.fix().snrMax == 44);
    CHECK(feedBody(g, "BDGSV,1,1,03,01,40,100,28,02,30,200,,03,20,300,31"));
    CHECK(g.fix().inView == 14 && g.fix().snrMax == 44);
    CHECK(feedBody(g, "GPGSV,1,1,02,01,10,100,15,02,20,200,"));
    CHECK(g.fix().inView == 5 && g.fix().snrMax == 31); // GP weaker now, BD unchanged
    CHECK(feedBody(g, "GPGSV,1,1,00"));                 // nothing in view
    CHECK(g.fix().inView == 3 && g.fix().snrMax == 31);
    CHECK(!feedBody(g, "GPGSV,0,1,02,01,10,100,15"));  // bad counts
    CHECK(!feedBody(g, "GPGSV,2,3,02,01,10,100,15"));
    CHECK(!feedBody(g, "GPGSV,1,1"));
    gpsFixText(g.fix(), false, 0, text, sizeof text);
    CHECK(!strcmp(text, "fix=0 sats=0 view=3 snr=31 hdop=25.50"));
    // four satellites and a signal id: 21 fields, the 4th satellite's signal still read
    CHECK(feedBody(g, "GLGSV,1,1,04,65,10,100,11,66,20,200,12,67,30,300,13,68,40,310,47,1"));
    CHECK(g.fix().inView == 7 && g.fix().snrMax == 47);

    // Position from the fix and back
    Position pos = positionFrom(f, 1797157820u, 87);
    CHECK(pos.lat == 48768724 && pos.lon == 9192387 && pos.altCm == 36030); // 312.4 m + 47.9 m geoid
    CHECK(pos.speedCkmh == 1852 && pos.courseCdeg == 12345);
    CHECK(pos.accuracyCm == 600); // HDOP 1.2 * 5 m
    CHECK(pos.utc == 1797157815u && pos.time == 1797157820u && pos.battery == 87);
    uint8_t packed[PositionSize];
    positionPack(pos, packed);
    Position back;
    CHECK(positionUnpack(packed, sizeof packed, back));
    CHECK(back.lat == pos.lat && back.lon == pos.lon && back.altCm == pos.altCm && back.speedCkmh == pos.speedCkmh &&
          back.courseCdeg == pos.courseCdeg && back.accuracyCm == pos.accuracyCm && back.utc == pos.utc && back.time == pos.time &&
          back.battery == pos.battery);
    CHECK(!positionUnpack(packed, PositionSize - 1, back));
    Position far = pos;
    far.lat = 91000000;
    positionPack(far, packed);
    CHECK(!positionUnpack(packed, sizeof packed, back));
    Position south = positionFrom(q.fix(), 0, -1);
    CHECK(south.accuracyCm == 2500 && south.altCm == 0); // no GGA: 25 m, altitude 0

    // Sideband telemetry bytes
    uint8_t t[96];
    const size_t n = sidebandTelemetry(pos, t, sizeof t);
    static const uint8_t expected[] = {
        0x83,                                     // map of 3
        0x01, 0xce, 0x6b, 0x1e, 0x73, 0xbc,       // time 1797157820 (SENDLOC)
        0x02, 0x97,                               // location, 7 items
        0xc4, 0x04, 0x02, 0xe8, 0x26, 0xd4,       // lat 48768724
        0xc4, 0x04, 0x00, 0x8c, 0x43, 0xc3,       // lon 9192387
        0xc4, 0x04, 0x00, 0x00, 0x8c, 0xbe,       // alt 36030 (ellipsoid)
        0xc4, 0x04, 0x00, 0x00, 0x07, 0x3c,       // speed 1852
        0xc4, 0x04, 0x00, 0x00, 0x30, 0x39,       // bearing 12345
        0xc4, 0x02, 0x02, 0x58,                   // accuracy 600
        0xce, 0x6b, 0x1e, 0x73, 0xb7,             // last update: the fix 1797157815
        0x04, 0x93, 0x57, 0xc2, 0xc0,             // battery 87 %, not charging, no temperature
    };
    CHECK(n == sizeof expected && !memcmp(t, expected, n));
    if (n != sizeof expected || memcmp(t, expected, n)) {
        for (size_t i = 0; i < n; ++i) printf("%02x ", t[i]);
        printf("\n");
    }
    CHECK(sidebandTelemetry(pos, t, n - 1) == 0);
    // negative values and no battery
    const size_t m = sidebandTelemetry(south, t, sizeof t);
    CHECK(m > 0 && t[0] == 0x82);
    CHECK(t[9] == 0xc4 && t[10] == 4 && t[11] == 0xfd && t[12] == 0xfb && t[13] == 0x34 && t[14] == 0x4d); // -33868723

    uint8_t fields[128];
    const size_t k = lxmfTelemetryFields(t, m, fields, sizeof fields);
    CHECK(k == m + 4 && fields[0] == 0x81 && fields[1] == 0x02 && fields[2] == 0xc4 && fields[3] == m &&
          !memcmp(fields + 4, t, m));
    CHECK(lxmfTelemetryFields(t, m, fields, m + 3) == 0);

    if (failures) {
        printf("gps_test: %d failures\n", failures);
        return 1;
    }
    printf("OK: NMEA RMC/GGA/GSV, position record, Sideband telemetry bytes, telemetry settings (TEL, precision, record), beacon settings and airtime capacity, received telemetry, telemetry request, positions\n");
    return 0;
}
