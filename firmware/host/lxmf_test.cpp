// Host test of the LXMF message parser and the inbox record (step 3c). The interoperability
// with Python LXMF (real messages, signatures, encryption, proofs) is checked by
// test-host.sh --rns (host/rns_lxmf.cpp, host/check_lxmf.py).
#include "../t114/lxmf_message.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace reticulim;
using Bytes = std::vector<uint8_t>;

namespace {
void append(Bytes& b, std::initializer_list<int> v) { for (int x : v) b.push_back(static_cast<uint8_t>(x)); }
void append(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }

// [1795632000.5, b"", content, {}] as umsgpack packs it
Bytes payload4(const std::string& content) {
    Bytes p = {0x94, 0xcb, 0x41, 0xda, 0xc1, 0xca, 0xe0, 0x20, 0x00, 0x00, 0xc4, 0x00};
    assert(content.size() < 256);
    append(p, {0xc4, static_cast<int>(content.size())});
    append(p, content);
    p.push_back(0x80);
    return p;
}

Bytes packed(const Bytes& payload) {
    Bytes m(16, 0x11);
    m.insert(m.end(), 16, 0x22);
    m.insert(m.end(), 64, 0x33);
    m.insert(m.end(), payload.begin(), payload.end());
    return m;
}
}

int main() {
    // msgpackSkip over every family, truncation and depth
    const Bytes samples[] = {
        {0x05}, {0xe0}, {0xc0}, {0xc3}, {0xa2, 'h', 'i'}, {0xd9, 1, 'x'}, {0xc4, 2, 1, 2},
        {0xc5, 0, 1, 9}, {0xcb, 0, 0, 0, 0, 0, 0, 0, 0}, {0xca, 0, 0, 0, 0}, {0xcd, 1, 2},
        {0xd3, 0, 0, 0, 0, 0, 0, 0, 1}, {0xd4, 1, 2}, {0xc7, 1, 5, 9}, {0x92, 0x01, 0xa1, 'a'},
        {0x81, 0x01, 0x02}, {0xdc, 0, 2, 0xc0, 0xc0}, {0xde, 0, 1, 0x01, 0x90},
    };
    for (const Bytes& s : samples) {
        assert(msgpackSkip(s.data(), s.size()) == s.size());
        assert(msgpackSkip(s.data(), s.size() - 1) == 0 || s.size() == 1);
    }
    const Bytes bad = {0xc1};
    assert(msgpackSkip(bad.data(), 1) == 0);
    Bytes deep(12, 0x91);
    deep.push_back(0xc0);
    assert(msgpackSkip(deep.data(), deep.size()) == 0);           // nested too deep
    const Bytes huge = {0xdd, 0xff, 0xff, 0xff, 0xff};             // 4 G elements announced
    assert(msgpackSkip(huge.data(), huge.size()) == 0);
    puts("OK: msgpack skipping (all types, truncation, depth, huge counts)");

    // A plain message: "Привет" (UTF-8), no title, empty fields
    const std::string hello = "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82";
    const Bytes plain = packed(payload4(hello));
    LxmfView v;
    assert(lxmfParse(plain.data(), plain.size(), v));
    assert(v.destination == plain.data() && v.source == plain.data() + 16 && v.signature == plain.data() + 32);
    assert(v.timestamp == 1795632000.5 && v.titleSize == 0 && !v.stamped);
    assert(v.contentSize == hello.size() && !memcmp(v.content, hello.data(), hello.size()));
    assert(v.fieldsSize == 1 && v.fields[0] == 0x80); // 20 Dec 2026: the fields map as received
    uint8_t hashed[600];
    const size_t n = lxmfHashedPart(v, hashed, sizeof(hashed));
    Bytes expect(plain.begin(), plain.begin() + 32);
    const Bytes p4 = payload4(hello);
    expect.insert(expect.end(), p4.begin(), p4.end());
    assert(n == expect.size() && !memcmp(hashed, expect.data(), n));

    // With a stamp as 5th element the hashed part is the 4-element form again.
    Bytes p5 = payload4(hello);
    p5[0] = 0x95;
    append(p5, {0xc4, 32});
    p5.insert(p5.end(), 32, 0x5a);
    const Bytes stamped = packed(p5);
    assert(lxmfParse(stamped.data(), stamped.size(), v) && v.stamped);
    assert(lxmfHashedPart(v, hashed, sizeof(hashed)) == expect.size() && !memcmp(hashed, expect.data(), expect.size()));
    assert(lxmfHashedPart(v, hashed, expect.size() - 1) == 0);

    // Rejected: wrong array size, trailing bytes, truncation, title of the wrong type
    Bytes wrong = plain;
    wrong[96] = 0x93;
    assert(!lxmfParse(wrong.data(), wrong.size(), v));
    Bytes trailing = plain;
    trailing.push_back(0xc0);
    assert(!lxmfParse(trailing.data(), trailing.size(), v));
    assert(!lxmfParse(plain.data(), plain.size() - 1, v));
    assert(!lxmfParse(plain.data(), 96, v));
    Bytes title = plain;
    title[96 + 10] = 0x01; // title as an integer
    assert(!lxmfParse(title.data(), title.size(), v));
    puts("OK: LXMF parsing (fields, stamp, hashed part, malformed messages)");

    // Inbox record: time, flags, content cut on a UTF-8 character boundary
    assert(lxmfParse(plain.data(), plain.size(), v));
    uint8_t record[192];
    size_t size = inboxRecord(v, InboxVerified, record, sizeof(record));
    assert(size == 5 + hello.size());
    assert(record[0] == 0x6b && record[1] == 0x07 && record[2] == 0x2b && record[3] == 0x80); // 1795632000
    assert(record[4] == InboxVerified && !memcmp(record + 5, hello.data(), hello.size()));
    size = inboxRecord(v, 0, record, 5 + 5); // room for 5 bytes: two 2-byte characters
    assert(size == 9 && record[4] == InboxTruncated && !memcmp(record + 5, hello.data(), 4));
    puts("OK: inbox record (time, flags, truncation on a character boundary)");

    // Outgoing payload: the bytes umsgpack gives for [1795632000.5, b"", "Привет".encode(), {}]
    // (94cb41dac1cae0200000c400c40cd09fd180d0b8d0b2d0b5d18280), and it parses back.
    uint8_t out[300];
    const size_t m = lxmfPayload(1795632000.5, reinterpret_cast<const uint8_t*>(hello.data()), hello.size(),
                                 out, sizeof(out));
    assert(m == p4.size() && !memcmp(out, p4.data(), m));
    Bytes again = packed(Bytes(out, out + m));
    assert(lxmfParse(again.data(), again.size(), v) && v.timestamp == 1795632000.5 && v.contentSize == hello.size());
    assert(lxmfPayload(1, out, 300, hashed, 600) == 1 + 9 + 2 + 3 + 300 + 1); // bin 16 above 255 bytes
    assert(hashed[12] == 0xc5 && hashed[13] == 0x01 && hashed[14] == 0x2c);
    assert(lxmfPayload(1, out, 10, out + 100, 10) == 0); // too small
    puts("OK: outgoing LXMF payload (umsgpack bytes, bin 8/16)");
}
