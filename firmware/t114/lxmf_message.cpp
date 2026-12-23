#include "lxmf_message.h"
#include <string.h>

namespace reticulim {
namespace {
uint32_t be16(const uint8_t* p) { return static_cast<uint32_t>(p[0]) << 8 | p[1]; }
uint32_t be32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
           static_cast<uint32_t>(p[2]) << 8 | p[3];
}

size_t skip(const uint8_t* d, size_t n, int depth);

// header bytes, then count objects
size_t items(const uint8_t* d, size_t n, size_t header, uint64_t count, int depth) {
    if (header > n || count > n) return 0; // every object takes at least one byte
    size_t pos = header;
    for (uint64_t i = 0; i < count; ++i) {
        const size_t k = skip(d + pos, n - pos, depth + 1);
        if (!k) return 0;
        pos += k;
    }
    return pos;
}

// header bytes, then length bytes of data
size_t blob(size_t n, size_t header, uint64_t length) {
    return header <= n && length <= n - header ? header + static_cast<size_t>(length) : 0;
}

size_t skip(const uint8_t* d, size_t n, int depth) {
    if (!n || depth > 8) return 0;
    const uint8_t t = d[0];
    if (t <= 0x7f || t >= 0xe0) return 1;                 // fixints
    if (t >= 0xa0 && t <= 0xbf) return blob(n, 1, t & 0x1f); // fixstr
    if (t >= 0x90 && t <= 0x9f) return items(d, n, 1, t & 0x0f, depth);
    if (t >= 0x80 && t <= 0x8f) return items(d, n, 1, 2u * (t & 0x0f), depth);
    switch (t) {
    case 0xc0: case 0xc2: case 0xc3: return 1;           // nil, false, true
    case 0xc4: case 0xd9: return n < 2 ? 0 : blob(n, 2, d[1]);
    case 0xc5: case 0xda: return n < 3 ? 0 : blob(n, 3, be16(d + 1));
    case 0xc6: case 0xdb: return n < 5 ? 0 : blob(n, 5, be32(d + 1));
    case 0xc7: return n < 2 ? 0 : blob(n, 3, d[1]);      // ext 8: length, type, data
    case 0xc8: return n < 3 ? 0 : blob(n, 4, be16(d + 1));
    case 0xc9: return n < 5 ? 0 : blob(n, 6, be32(d + 1));
    case 0xca: return blob(n, 1, 4);
    case 0xcb: return blob(n, 1, 8);
    case 0xcc: case 0xd0: return blob(n, 1, 1);
    case 0xcd: case 0xd1: return blob(n, 1, 2);
    case 0xce: case 0xd2: return blob(n, 1, 4);
    case 0xcf: case 0xd3: return blob(n, 1, 8);
    case 0xd4: return blob(n, 2, 1);                      // fixext 1..16: type, data
    case 0xd5: return blob(n, 2, 2);
    case 0xd6: return blob(n, 2, 4);
    case 0xd7: return blob(n, 2, 8);
    case 0xd8: return blob(n, 2, 16);
    case 0xdc: return n < 3 ? 0 : items(d, n, 3, be16(d + 1), depth);
    case 0xdd: return n < 5 ? 0 : items(d, n, 5, be32(d + 1), depth);
    case 0xde: return n < 3 ? 0 : items(d, n, 3, 2ull * be16(d + 1), depth);
    case 0xdf: return n < 5 ? 0 : items(d, n, 5, 2ull * be32(d + 1), depth);
    default: return 0;                                     // 0xc1: never used
    }
}

// bin or str (nil = empty): the bytes after the header
bool bytesOf(const uint8_t* d, size_t k, const uint8_t** data, size_t* size) {
    const uint8_t t = d[0];
    size_t header;
    if (t == 0xc0) { *data = d; *size = 0; return true; }
    if (t >= 0xa0 && t <= 0xbf) header = 1;
    else if (t == 0xc4 || t == 0xd9) header = 2;
    else if (t == 0xc5 || t == 0xda) header = 3;
    else if (t == 0xc6 || t == 0xdb) header = 5;
    else return false;
    *data = d + header;
    *size = k - header;
    return true;
}

bool numberOf(const uint8_t* d, double* value) {
    const uint8_t t = d[0];
    if (t <= 0x7f) { *value = t; return true; }
    if (t >= 0xe0) { *value = static_cast<int8_t>(t); return true; }
    switch (t) {
    case 0xcb: {
        uint64_t bits = static_cast<uint64_t>(be32(d + 1)) << 32 | be32(d + 5);
        double v;
        memcpy(&v, &bits, sizeof(v));
        *value = v;
        return true;
    }
    case 0xca: {
        uint32_t bits = be32(d + 1);
        float v;
        memcpy(&v, &bits, sizeof(v));
        *value = v;
        return true;
    }
    case 0xcc: *value = d[1]; return true;
    case 0xcd: *value = be16(d + 1); return true;
    case 0xce: *value = be32(d + 1); return true;
    case 0xcf: *value = static_cast<double>(static_cast<uint64_t>(be32(d + 1)) << 32 | be32(d + 5)); return true;
    case 0xd0: *value = static_cast<int8_t>(d[1]); return true;
    case 0xd1: *value = static_cast<int16_t>(be16(d + 1)); return true;
    case 0xd2: *value = static_cast<int32_t>(be32(d + 1)); return true;
    case 0xd3: *value = static_cast<double>(static_cast<int64_t>(static_cast<uint64_t>(be32(d + 1)) << 32 | be32(d + 5))); return true;
    default: return false;
    }
}
}

size_t msgpackSkip(const uint8_t* data, size_t size) { return data ? skip(data, size, 0) : 0; }

size_t lxmfPayload(double timestamp, const uint8_t* content, size_t size, uint8_t* out, size_t cap,
                   const uint8_t* fields, size_t fieldsSize) {
    const size_t header = size < 256 ? 2 : 3;
    if (!fields) fieldsSize = 1;
    const size_t total = 1 + 9 + 2 + header + size + fieldsSize;
    if (!out || size > 0xffff || cap < total || (size && !content) || !fieldsSize) return 0;
    size_t i = 0;
    out[i++] = 0x94;
    out[i++] = 0xcb; // float64, big-endian
    uint64_t bits;
    memcpy(&bits, &timestamp, sizeof(bits));
    for (int shift = 56; shift >= 0; shift -= 8) out[i++] = static_cast<uint8_t>(bits >> shift);
    out[i++] = 0xc4; // title: empty bin
    out[i++] = 0x00;
    if (header == 2) {
        out[i++] = 0xc4;
    } else {
        out[i++] = 0xc5;
        out[i++] = static_cast<uint8_t>(size >> 8);
    }
    out[i++] = static_cast<uint8_t>(size);
    if (size) memcpy(out + i, content, size);
    i += size;
    if (fields) {
        memcpy(out + i, fields, fieldsSize);
        i += fieldsSize;
    } else {
        out[i++] = 0x80; // fields: {}
    }
    return i;
}

bool lxmfParse(const uint8_t* packed, size_t size, LxmfView& out) {
    out = LxmfView();
    if (!packed || size < LxmfHeaderSize + 1) return false;
    const uint8_t* p = packed + LxmfHeaderSize;
    const size_t n = size - LxmfHeaderSize;
    if (p[0] != 0x94 && p[0] != 0x95) return false;
    size_t pos = 1;
    const uint8_t* element[5];
    size_t length[5];
    const unsigned count = p[0] & 0x0f;
    for (unsigned i = 0; i < count; ++i) {
        const size_t k = msgpackSkip(p + pos, n - pos);
        if (!k) return false;
        element[i] = p + pos;
        length[i] = k;
        pos += k;
        if (i == 3) out.fourElements = pos;
    }
    if (pos != n) return false; // trailing bytes: Python's unpackb would refuse them too
    if (!numberOf(element[0], &out.timestamp)) return false;
    if (!bytesOf(element[1], length[1], &out.title, &out.titleSize)) return false;
    if (!bytesOf(element[2], length[2], &out.content, &out.contentSize)) return false;
    out.fields = element[3];
    out.fieldsSize = length[3];
    out.destination = packed;
    out.source = packed + LxmfHashSize;
    out.signature = packed + 2 * LxmfHashSize;
    out.payload = p;
    out.payloadSize = n;
    out.stamped = count == 5;
    return true;
}

size_t lxmfHashedPart(const LxmfView& view, uint8_t* out, size_t cap) {
    if (!view.payload || !out) return 0;
    const size_t size = 2 * LxmfHashSize + view.fourElements;
    if (cap < size) return 0;
    memcpy(out, view.destination, LxmfHashSize);
    memcpy(out + LxmfHashSize, view.source, LxmfHashSize);
    out[2 * LxmfHashSize] = 0x94;
    memcpy(out + 2 * LxmfHashSize + 1, view.payload + 1, view.fourElements - 1);
    return size;
}

size_t inboxRecord(const LxmfView& view, uint8_t flags, uint8_t* out, size_t cap) {
    if (!out || cap < InboxHeader) return 0;
    double t = view.timestamp;
    const uint32_t seconds = t <= 0 ? 0 : t >= 4294967295.0 ? 0xffffffffu : static_cast<uint32_t>(t);
    out[0] = seconds >> 24;
    out[1] = seconds >> 16;
    out[2] = seconds >> 8;
    out[3] = seconds;
    size_t room = cap - InboxHeader;
    size_t take = view.contentSize;
    if (view.titleSize) flags |= InboxTitle;
    if (take > room) {
        flags |= InboxTruncated;
        take = room;
        while (take && (view.content[take] & 0xc0) == 0x80) --take; // keep whole UTF-8 characters
    }
    out[4] = flags;
    if (take) memcpy(out + InboxHeader, view.content, take);
    return InboxHeader + take;
}
}
