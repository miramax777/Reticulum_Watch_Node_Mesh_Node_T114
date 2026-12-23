#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace reticulim {
namespace {
int sextet(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool number(const char* s, uint32_t& out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    const unsigned long v = strtoul(s, &end, 10);
    if (*end || v > 0xffffffffUL || (s[0] == '0' && s[1])) return false;
    out = static_cast<uint32_t>(v);
    return true;
}
}

long base64Decode(const char* text, size_t length, uint8_t* out, size_t cap) {
    if (!text) return -1;
    while (length && text[length - 1] == '=') --length; // padding
    if (length % 4 == 1) return -1;
    const size_t bytes = length / 4 * 3 + (length % 4 ? length % 4 - 1 : 0);
    if (bytes > cap) return -1;
    size_t n = 0;
    uint32_t acc = 0;
    unsigned bits = 0;
    for (size_t i = 0; i < length; ++i) {
        const int v = sextet(text[i]);
        if (v < 0) return -1;
        acc = acc << 6 | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[n++] = static_cast<uint8_t>(acc >> bits);
        }
    }
    return static_cast<long>(n);
}

size_t base64Encode(const uint8_t* data, size_t size, char* out, size_t cap) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t length = (size + 2) / 3 * 4;
    if (!out || cap < length + 1 || (size && !data)) return 0;
    size_t n = 0;
    for (size_t i = 0; i < size; i += 3) {
        const uint32_t v = static_cast<uint32_t>(data[i]) << 16 | (i + 1 < size ? data[i + 1] << 8 : 0) |
                           (i + 2 < size ? data[i + 2] : 0);
        out[n++] = alphabet[v >> 18 & 63];
        out[n++] = alphabet[v >> 12 & 63];
        out[n++] = i + 1 < size ? alphabet[v >> 6 & 63] : '=';
        out[n++] = i + 2 < size ? alphabet[v & 63] : '=';
    }
    out[n] = 0;
    return n;
}

size_t lxmfAudioFields(uint8_t mode, const uint8_t* data, size_t size, uint8_t* out, size_t cap) {
    const size_t header = size < 256 ? 2 : size < 65536 ? 3 : 5;
    const size_t mod = mode < 128 ? 1 : 2;
    const size_t total = 3 + mod + header + size;
    if (!out || cap < total || (size && !data)) return 0;
    size_t i = 0;
    out[i++] = 0x81;      // {
    out[i++] = FieldAudio;
    out[i++] = 0x92;      // [mode, bin]
    if (mode >= 128) out[i++] = 0xcc;
    out[i++] = mode;
    if (size < 256) {
        out[i++] = 0xc4;
        out[i++] = static_cast<uint8_t>(size);
    } else if (size < 65536) {
        out[i++] = 0xc5;
        out[i++] = static_cast<uint8_t>(size >> 8);
        out[i++] = static_cast<uint8_t>(size);
    } else {
        out[i++] = 0xc6;
        for (int k = 3; k >= 0; --k) out[i++] = static_cast<uint8_t>(size >> (8 * k));
    }
    if (size) memcpy(out + i, data, size);
    return i + size;
}

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t size) {
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) crc = crc & 1 ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
    }
    return ~crc;
}

VoiceStep VoiceIntake::begin(uint32_t size) {
    if (!size || size > VoiceMax) return VoiceStep::Size;
    open_ = true;
    binary_ = stream_ = test_ = false;
    size_ = size;
    received_ = 0;
    crc_ = 0;
    return VoiceStep::Ok;
}

VoiceStep VoiceIntake::beginBinary(uint32_t size) {
    const VoiceStep s = begin(size);
    binary_ = s == VoiceStep::Ok;
    return s;
}

VoiceStep VoiceIntake::beginStream(uint32_t size, uint32_t crc, bool test) {
    const VoiceStep s = beginBinary(size);
    stream_ = s == VoiceStep::Ok;
    test_ = stream_ && test;
    expected_ = crc;
    return s;
}

size_t VoiceIntake::raw(const uint8_t* data, size_t size) {
    if (!open_ || !binary_ || !data) return 0;
    const uint32_t left = size_ - received_;
    const size_t n = size < left ? size : left;
    crc_ = crc32Update(crc_, data, n);
    received_ += static_cast<uint32_t>(n);
    if (received_ == size_) binary_ = false;
    return n;
}

VoiceStep VoiceIntake::piece(uint32_t offset, const char* base64, uint8_t* out, size_t cap, size_t& decoded) {
    decoded = 0;
    if (!open_) return VoiceStep::Idle;
    if (offset != received_) return VoiceStep::Order;
    const long n = base64 ? base64Decode(base64, strlen(base64), out, cap) : -1;
    if (n <= 0) return VoiceStep::Invalid;
    if (static_cast<uint32_t>(n) > size_ - received_) return VoiceStep::Size;
    crc_ = crc32Update(crc_, out, static_cast<size_t>(n));
    received_ += static_cast<uint32_t>(n);
    decoded = static_cast<size_t>(n);
    return VoiceStep::Ok;
}

VoiceStep VoiceIntake::end(uint32_t crc) {
    if (!open_) return VoiceStep::Idle;
    open_ = binary_ = false;
    if (received_ != size_) return VoiceStep::Size;
    return crc == crc_ ? VoiceStep::Ok : VoiceStep::Crc;
}

namespace {
// 8 hex digits (a CRC32) into out
bool hex32(const char* s, uint32_t& out) {
    if (!s || strlen(s) != 8) return false;
    uint32_t v = 0;
    for (int i = 0; i < 8; ++i) {
        const char c = s[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v << 4 | static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

// A TEST stream (the lab's queue test) keeps nothing and shows nothing on USB.
const VoiceSink* sinkOf(const VoiceIntake& intake, const VoiceSink* sink) { return intake.test() ? nullptr : sink; }
using Usb = void (*)(const char* line, const char* data);
Usb usbOf(const VoiceIntake& intake, Usb usb) { return intake.test() ? nullptr : usb; }

// The end of a transfer (VOICE END, or the last byte of a stream): the answer into reply.
void finish(VoiceIntake& intake, uint32_t crc, char* reply, size_t cap, Usb usb, const VoiceSink* sink) {
    usb = usbOf(intake, usb);
    sink = sinkOf(intake, sink);
    const VoiceStep s = intake.end(crc);
    if (s == VoiceStep::Idle) {
        snprintf(reply, cap, "ERR VOICE IDLE");
        return;
    }
    char line[64];
    snprintf(line, sizeof(line), "# VOICE END %lu %08lx %s", static_cast<unsigned long>(intake.received()),
             static_cast<unsigned long>(intake.crc()), s == VoiceStep::Ok ? "ok" : "bad");
    if (usb) usb(line, nullptr);
    if (sink && sink->end) sink->end(s == VoiceStep::Ok);
    if (s == VoiceStep::Size) snprintf(reply, cap, "ERR VOICE SIZE");
    else if (s == VoiceStep::Crc) snprintf(reply, cap, "ERR VOICE CRC %08lx", static_cast<unsigned long>(intake.crc()));
    else snprintf(reply, cap, "ACK VOICE END %lu %08lx", static_cast<unsigned long>(intake.size()),
                  static_cast<unsigned long>(intake.crc()));
}
}

void voiceCommand(VoiceIntake& intake, const char* args, char* reply, size_t cap,
                  void (*usb)(const char* line, const char* data), const VoiceSink* sink) {
    if (!reply || !cap) return;
    char line[64];
    uint32_t value = 0;
    const bool binary = !strncmp(args, "BIN ", 4);
    if (!strncmp(args, "BEGIN ", 6) || binary) {
        // BEGIN <size>; BIN <size> (windows); BIN <size> <crc32> [TEST] (0.11.2: a stream)
        char words[3][12] = {};
        int count = 0;
        const char* p = args + (binary ? 4 : 6);
        bool bad = false;
        while (*p && !bad) {
            const char* space = strchr(p, ' ');
            const size_t k = space ? static_cast<size_t>(space - p) : strlen(p);
            if (!k || k >= sizeof(words[0]) || count == (binary ? 3 : 1)) bad = true;
            else {
                memcpy(words[count], p, k);
                words[count++][k] = 0;
            }
            p += k + (space ? 1 : 0);
            if (space && !*p) bad = true; // a trailing space
        }
        uint32_t crc = 0;
        const bool stream = count >= 2;
        const bool test = count == 3;
        if (bad || !count || !number(words[0], value) || (stream && !hex32(words[1], crc)) ||
            (test && strcmp(words[2], "TEST"))) {
            snprintf(reply, cap, "ERR INVALID");
            return;
        }
        const bool broken = intake.open(); // a new BEGIN breaks off the transfer before
        const VoiceSink* before = sinkOf(intake, sink);
        const VoiceStep s = stream ? intake.beginStream(value, crc, test)
                            : binary ? intake.beginBinary(value) : intake.begin(value);
        if (s != VoiceStep::Ok) {
            snprintf(reply, cap, "ERR VOICE SIZE");
            return;
        }
        if (broken && before && before->end) before->end(false);
        snprintf(line, sizeof(line), "# VOICE BEGIN %lu", static_cast<unsigned long>(value));
        if (usbOf(intake, usb)) usb(line, nullptr);
        if (sinkOf(intake, sink) && sink->begin) sink->begin(value);
        if (stream) snprintf(reply, cap, "ACK VOICE BIN 0");
        else if (binary) snprintf(reply, cap, "ACK VOICE BIN %lu", static_cast<unsigned long>(VoiceWindow));
        else snprintf(reply, cap, "ACK VOICE BEGIN");
        return;
    }
    if (!strncmp(args, "END ", 4)) {
        uint32_t crc = 0;
        if (!hex32(args + 4, crc)) {
            snprintf(reply, cap, "ERR INVALID");
            return;
        }
        finish(intake, crc, reply, cap, usb, sink);
        return;
    }
    // <offset> <base64>
    const char* space = strchr(args, ' ');
    char offsetText[12];
    const size_t k = space ? static_cast<size_t>(space - args) : 0;
    if (!space || !k || k >= sizeof(offsetText)) {
        snprintf(reply, cap, "ERR INVALID");
        return;
    }
    memcpy(offsetText, args, k);
    offsetText[k] = 0;
    if (!number(offsetText, value)) {
        snprintf(reply, cap, "ERR INVALID");
        return;
    }
    static uint8_t bytes[VoicePieceMax]; // the loop task's stack is 4 KB; commands are not reentrant
    size_t decoded = 0;
    const VoiceStep s = intake.piece(value, space + 1, bytes, sizeof(bytes), decoded);
    if (s == VoiceStep::Idle) snprintf(reply, cap, "ERR VOICE IDLE");
    else if (s == VoiceStep::Order) snprintf(reply, cap, "ERR VOICE ORDER %lu", static_cast<unsigned long>(intake.received()));
    else if (s == VoiceStep::Size) snprintf(reply, cap, "ERR VOICE SIZE");
    else if (s != VoiceStep::Ok) snprintf(reply, cap, "ERR INVALID");
    else {
        snprintf(line, sizeof(line), "# VOICE %lu", static_cast<unsigned long>(value));
        if (usb) usb(line, space + 1);
        if (sink && sink->data) sink->data(value, bytes, decoded);
        snprintf(reply, cap, "ACK VOICE %lu", static_cast<unsigned long>(intake.received()));
    }
}

namespace {
// USB lines of a binary transfer: the bytes gathered into pieces as the text ones
uint8_t usbPiece[330];
size_t usbFill;
uint32_t usbOffset;

void usbFlush(void (*usb)(const char* line, const char* data)) {
    if (!usbFill) return;
    if (usb) {
        char line[32];
        static char text[(sizeof(usbPiece) + 2) / 3 * 4 + 1];
        snprintf(line, sizeof(line), "# VOICE %lu", static_cast<unsigned long>(usbOffset));
        base64Encode(usbPiece, usbFill, text, sizeof(text));
        usb(line, text);
    }
    usbOffset += static_cast<uint32_t>(usbFill);
    usbFill = 0;
}
}

size_t voiceRaw(VoiceIntake& intake, const uint8_t* data, size_t size, char* reply, size_t cap,
                void (*usb)(const char* line, const char* data), const VoiceSink* sink) {
    if (reply && cap) reply[0] = 0;
    if (!intake.binary() || !data || !size) return 0;
    const Usb lines = usbOf(intake, usb);
    const VoiceSink* keep = sinkOf(intake, sink);
    const uint32_t before = intake.received();
    if (!before) {
        usbFill = 0;
        usbOffset = 0;
    }
    // up to the next window boundary, so an ACK goes out for every window (a stream has none)
    const uint32_t toWindow = intake.stream() ? intake.size() - before : VoiceWindow - before % VoiceWindow;
    const size_t n = intake.raw(data, size < toWindow ? size : toWindow);
    if (keep && keep->data) keep->data(before, data, n);
    for (size_t done = 0; lines && done < n;) {
        const size_t k = n - done < sizeof(usbPiece) - usbFill ? n - done : sizeof(usbPiece) - usbFill;
        memcpy(usbPiece + usbFill, data + done, k);
        usbFill += k;
        done += k;
        if (usbFill == sizeof(usbPiece)) usbFlush(lines);
    }
    const uint32_t after = intake.received();
    if (intake.stream()) {
        if (after == intake.size()) {
            usbFlush(lines);
            char text[64];
            finish(intake, intake.expected(), text, sizeof(text), usb, sink);
            if (reply && cap) snprintf(reply, cap, "%s", text);
        }
        return n;
    }
    if (after % VoiceWindow == 0 || after == intake.size()) {
        usbFlush(lines);
        if (reply && cap) snprintf(reply, cap, "ACK VOICE %lu", static_cast<unsigned long>(after));
    }
    return n;
}

namespace {
bool hex16(const char* s, size_t length, uint8_t out[16]) {
    if (length != 32) return false;
    for (size_t i = 0; i < 16; ++i) {
        uint8_t b = 0;
        for (size_t k = 0; k < 2; ++k) {
            const char c = s[2 * i + k];
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            b = static_cast<uint8_t>(b << 4 | d);
        }
        out[i] = b;
    }
    return true;
}
}

bool voiceTarget(const char* args, char* head, size_t headCap, uint8_t destination[16], uint8_t id[16]) {
    if (!args || !head || !headCap || strncmp(args, "BIN ", 4)) return false;
    const char* to = strstr(args, " TO ");
    if (!to) return false;
    const size_t headLength = static_cast<size_t>(to - args);
    const char* dest = to + 4;
    const char* space = strchr(dest, ' ');
    if (headLength >= headCap || !space || !hex16(dest, static_cast<size_t>(space - dest), destination) ||
        !hex16(space + 1, strlen(space + 1), id))
        return false;
    memcpy(head, args, headLength);
    head[headLength] = 0;
    // the head is a stream with its CRC: "BIN <size> <crc>" (no TEST, no window form);
    // voiceCommand checks the numbers
    const char* space2 = strchr(head + 4, ' ');
    return space2 && space2 > head + 4 && !strchr(space2 + 1, ' ') && strlen(space2 + 1) == 8;
}

void VoiceFates::set(const uint8_t id[16], VoiceFate fate) {
    for (unsigned i = 0; i < used_; ++i) {
        if (!memcmp(entries_[i].id, id, 16)) {
            entries_[i].fate = fate;
            return;
        }
    }
    Entry& e = entries_[next_];
    memcpy(e.id, id, 16);
    e.fate = fate;
    next_ = (next_ + 1) % VoiceFatesMax;
    if (used_ < VoiceFatesMax) ++used_;
}

VoiceFate VoiceFates::get(const uint8_t id[16]) const {
    for (unsigned i = 0; i < used_; ++i)
        if (!memcmp(entries_[i].id, id, 16)) return entries_[i].fate;
    return VoiceFate::Unknown;
}

const char* VoiceFates::name(VoiceFate fate) {
    switch (fate) {
    case VoiceFate::Waiting: return "WAITING";
    case VoiceFate::Sending: return "SENDING";
    case VoiceFate::Delivered: return "DELIVERED";
    case VoiceFate::Failed: return "FAILED";
    default: return "UNKNOWN";
    }
}

void voiceBinaryAbort(VoiceIntake& intake, const char* why, char* reply, size_t cap, const VoiceSink* sink) {
    const bool was = intake.open();
    sink = sinkOf(intake, sink);
    intake.abort();
    usbFill = 0;
    if (was && sink && sink->end) sink->end(false);
    if (reply && cap) snprintf(reply, cap, "ERR VOICE %s %lu", why, static_cast<unsigned long>(intake.received()));
}
}
