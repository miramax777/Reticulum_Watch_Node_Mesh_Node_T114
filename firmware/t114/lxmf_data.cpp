#include "lxmf_data.h"
#include <string.h>

namespace reticulim {
namespace {
// Length of the UTF-8 sequence starting with lead, or 0 for a byte that cannot start one.
size_t sequenceLength(uint8_t lead) {
    if (lead < 0x80) return 1;
    if (lead >= 0xc2 && lead <= 0xdf) return 2;
    if (lead >= 0xe0 && lead <= 0xef) return 3;
    if (lead >= 0xf0 && lead <= 0xf4) return 4;
    return 0;
}

bool validUtf8(const uint8_t* s, size_t n) {
    for (size_t i = 0; i < n;) {
        const size_t len = sequenceLength(s[i]);
        if (!len || i + len > n) return false;
        for (size_t k = 1; k < len; ++k)
            if ((s[i + k] & 0xc0) != 0x80) return false;
        // overlong 3- and 4-byte forms, surrogates, above U+10FFFF
        if (len == 3 && s[i] == 0xe0 && s[i + 1] < 0xa0) return false;
        if (len == 3 && s[i] == 0xed && s[i + 1] >= 0xa0) return false;
        if (len == 4 && s[i] == 0xf0 && s[i + 1] < 0x90) return false;
        if (len == 4 && s[i] == 0xf4 && s[i + 1] >= 0x90) return false;
        i += len;
    }
    return true;
}
}

size_t lxmfAnnounceData(const char* name, uint8_t* out, size_t cap) {
    const size_t n = name ? strlen(name) : 0;
    if (n > 255 || !out || cap < n + 6) return 0;
    size_t i = 0;
    out[i++] = 0x94; // fixarray, 4 elements
    out[i++] = 0xc4; // bin 8
    out[i++] = static_cast<uint8_t>(n);
    memcpy(out + i, name, n);
    i += n;
    out[i++] = 0xc0; // stamp cost: nil
    out[i++] = 0x90; // supported functionality: []
    out[i++] = 0xc0; // stamp cost (transitional field): nil
    return i;
}

size_t announceAppDataSize(const uint8_t* data, size_t length) {
    constexpr size_t Ext = 18; // RNS.Identity.EXTPAYLOADLENGTH
    if (!data || length < Ext) return data ? length : 0;
    const uint8_t* ext = data + length - Ext;
    const uint8_t anchor = ext[Ext - 1];
    const bool known = ext[0] == 0xc1 && !(anchor & 0x80) && (anchor & 0x7f) <= 100;
    return known ? length - Ext : length;
}

bool lxmfDisplayName(const uint8_t* data, size_t length, char* out, size_t cap) {
    if (!out || !cap) return false;
    out[0] = 0;
    length = announceAppDataSize(data, length);
    if (!data || !length) return false;
    const uint8_t* name = data;
    size_t n = length;
    const uint8_t first = data[0];
    if ((first >= 0x90 && first <= 0x9f) || first == 0xdc) {
        size_t pos = 1;
        if (first == 0xdc) {
            if (length < 3 || (data[1] == 0 && data[2] == 0)) return false;
            pos = 3;
        } else if (first == 0x90) {
            return false;
        }
        if (pos >= length) return false;
        const uint8_t type = data[pos];
        size_t size = 0, header = 0;
        if (type == 0xc4 || type == 0xd9) { // bin 8, str 8
            if (pos + 1 >= length) return false;
            size = data[pos + 1];
            header = 2;
        } else if (type == 0xc5 || type == 0xda) { // bin 16, str 16
            if (pos + 2 >= length) return false;
            size = static_cast<size_t>(data[pos + 1]) << 8 | data[pos + 2];
            header = 3;
        } else if (type >= 0xa0 && type <= 0xbf) { // fixstr
            size = type & 0x1f;
            header = 1;
        } else {
            return false; // nil or not a name
        }
        if (pos + header + size > length) return false;
        name = data + pos + header;
        n = size;
    }
    if (!validUtf8(name, n)) return false;
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        const uint8_t c = name[i];
        const size_t len = sequenceLength(c);
        if (o + len > cap - 1) break; // keep whole characters only
        if (len == 1) {
            if (c == 0) { ++i; continue; }
            out[o++] = (c < 0x20 || c == 0x7f) ? ' ' : c == '"' ? '\'' : static_cast<char>(c);
        } else {
            memcpy(out + o, name + i, len);
            o += len;
        }
        i += len;
    }
    while (o && out[o - 1] == ' ') --o;
    out[o] = 0;
    size_t start = 0;
    while (out[start] == ' ') ++start;
    if (start) memmove(out, out + start, o - start + 1);
    return out[0] != 0;
}

bool nodeNameValid(const uint8_t* name, size_t length) {
    if (!name || !length || length > NodeNameMax || name[0] == ' ' || name[length - 1] == ' ') return false;
    for (size_t i = 0; i < length;) {
        const uint8_t c = name[i];
        size_t extra = 0;
        uint32_t code = c;
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7f) return false;
        } else if ((c & 0xe0) == 0xc0) {
            extra = 1;
            code = c & 0x1f;
        } else if ((c & 0xf0) == 0xe0) {
            extra = 2;
            code = c & 0x0f;
        } else if ((c & 0xf8) == 0xf0) {
            extra = 3;
            code = c & 0x07;
        } else {
            return false;
        }
        for (size_t k = 1; k <= extra; ++k) {
            if (i + k >= length || (name[i + k] & 0xc0) != 0x80) return false;
            code = code << 6 | (name[i + k] & 0x3f);
        }
        // overlong forms, surrogates, beyond U+10FFFF, C1 controls
        if ((extra == 1 && code < 0x80) || (extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) ||
            (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff || (code >= 0x80 && code < 0xa0))
            return false;
        i += extra + 1;
    }
    return true;
}
}
