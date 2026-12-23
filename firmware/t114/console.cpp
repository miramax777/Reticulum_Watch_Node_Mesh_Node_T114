#include "console.h"
#include <stdio.h>
#include <string.h>
#include "lxmf_message.h"

namespace reticulim {
namespace {
// Well-formed UTF-8: no overlong forms, surrogates, code points beyond U+10FFFF or C1
// control characters.
bool utf8Valid(const char* text, size_t length) {
    const uint8_t* s = reinterpret_cast<const uint8_t*>(text);
    for (size_t i = 0; i < length;) {
        const uint8_t c = s[i];
        size_t extra;
        uint32_t code;
        if (c < 0x80) { ++i; continue; }
        if ((c & 0xe0) == 0xc0) { extra = 1; code = c & 0x1f; }
        else if ((c & 0xf0) == 0xe0) { extra = 2; code = c & 0x0f; }
        else if ((c & 0xf8) == 0xf0) { extra = 3; code = c & 0x07; }
        else return false;
        for (size_t k = 1; k <= extra; ++k) {
            if (i + k >= length || (s[i + k] & 0xc0) != 0x80) return false;
            code = code << 6 | (s[i + k] & 0x3f);
        }
        if ((extra == 1 && code < 0x80) || (extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) ||
            (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff || code < 0xa0)
            return false;
        i += extra + 1;
    }
    return true;
}

int nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool decode(const char* s, uint8_t* out, size_t size) {
    if (!s || strlen(s) != 2 * size) return false;
    for (size_t i = 0; i < size; ++i) {
        int hi = nibble(s[2*i]), lo = nibble(s[2*i+1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void record(Reply& reply, const Message& m) {
    reply.put(m.delivered ? "DELIVERED " : m.cancelled ? "CANCELLED " : "QUEUED ");
    reply.hex(m.id, 16);
    reply.put(" ");
    reply.hex(m.destination, 16);
    reply.put(" ");
    reply.hex(m.body, m.size);
}
}

LineReader::Event LineReader::feed(uint8_t c) {
    if (escape_ == 1 && c != '\n') { // ESC [ and ESC O start a sequence; ESC x is two bytes
        escape_ = (c == '[' || c == 'O') ? 2 : 0;
        return None;
    }
    if (escape_ == 2 && c != '\n') {
        if (c >= 0x40 && c <= 0x7e) {
            escape_ = 0;
            if (c == 'A') up_ = true;
        }
        return None;
    }
    if (c == 0x1b) {
        escape_ = 1;
        return None;
    }
    if (c == 0x08 || c == 0x7f) {
        if (!discard_) { // a whole UTF-8 character: its continuation bytes, then the lead byte
            while (length_ && (static_cast<uint8_t>(line_[length_ - 1]) & 0xc0) == 0x80) --length_;
            if (length_) --length_;
        }
        return None;
    }
    if (c == '\t') c = ' ';
    if (c == '\n') {
        escape_ = 0;
        if (!discard_) {
            if (length_ && line_[length_ - 1] == '\r') --length_;
            line_[length_] = 0;
            if (!utf8Valid(line_, length_)) discard_ = true;
        }
        const bool invalid = discard_;
        const bool repeat = !invalid && up_ && length_ == 0;
        length_ = 0;
        discard_ = false;
        up_ = false;
        return invalid ? Invalid : repeat ? Repeat : Line;
    }
    if (length_ == LineMax - 1 || (c < ' ' && c != '\r') || c == 0x7f) discard_ = true;
    else if (!discard_) line_[length_++] = static_cast<char>(c);
    return None;
}

void Reply::put(const char* s) {
    while (*s && length < LineMax - 1) text[length++] = *s++;
    text[length] = 0;
}

void Reply::hex(const uint8_t* bytes, size_t size) {
    const char alphabet[] = "0123456789abcdef";
    for (size_t i = 0; i < size && length + 2 < LineMax; ++i) {
        text[length++] = alphabet[bytes[i] >> 4];
        text[length++] = alphabet[bytes[i] & 15];
    }
    text[length] = 0;
}

bool execute(char* line, Store& queue, const PublicAddress& address, bool online, Reply& reply) {
    reply.clear();
    char* args[5] = {};
    char* context = nullptr;
    unsigned n = 0;
    for (char* s = strtok_r(line, " ", &context); s && n < 5; s = strtok_r(nullptr, " ", &context))
        args[n++] = s;
    if (!online || !queue.ready()) { reply.put("ERR STORAGE"); return false; }
    if (n == 1 && !strcmp(args[0], "INFO")) {
        reply.put("IDENTITY ");
        reply.hex(address.identity, 16);
        reply.put(" DELIVERY ");
        reply.hex(address.delivery, 16);
        return false;
    }

    uint8_t id[16], dest[16], body[MaxBody];
    const bool hasId = n >= 2 && decode(args[1], id, sizeof(id));
    if (n == 1 && !strcmp(args[0], "NEXT")) {
        const Message* m = queue.next();
        if (m) record(reply, *m);
        else reply.put("EMPTY");
        return false;
    }
    if (n == 2 && hasId && !strcmp(args[0], "GET")) {
        const Message* m = queue.find(id);
        if (m) record(reply, *m);
        else reply.put("ERR UNKNOWN_ID");
        return false;
    }

    Result result = Result::Invalid;
    bool writes = false;
    if (n == 4 && hasId && !strcmp(args[0], "PUT") && decode(args[2], dest, 16)) {
        const size_t size = strlen(args[3]) / 2;
        if (size && size <= MaxBody && decode(args[3], body, size)) {
            writes = true;
            result = queue.put(id, dest, body, size);
        }
    } else if (n == 2 && hasId && !strcmp(args[0], "CANCEL")) {
        writes = true;
        result = queue.cancel(id);
    } else if (n == 2 && hasId && !strcmp(args[0], "FORGET")) {
        writes = true;
        result = queue.forget(id);
    }
    reply.put(describe(result));
    if (hasId) {
        reply.put(" ");
        reply.hex(id, 16);
    }
    return writes;
}

namespace {
// Up to PartMax content bytes from offset, ending on a character boundary unless the
// content ends there. Returns the byte count, or -1 on a flash error.
int piece(Inbox& inbox, const InboxMessage& m, uint32_t offset, uint8_t out[PartMax + 1]) {
    if (offset >= m.size) return 0;
    uint32_t take = m.size - offset < PartMax + 1 ? m.size - offset : PartMax + 1;
    if (!inbox.content(m, offset, out, take)) return -1;
    if (take == PartMax + 1) { // more follows: cut before a continuation byte
        take = PartMax;
        while (take && (out[take] & 0xc0) == 0x80) --take;
        if (!take) take = PartMax; // not UTF-8 after all: plain cut
    }
    return static_cast<int>(take);
}

void messageReply(Inbox& inbox, Reply& reply, const InboxMessage& m) {
    uint8_t bytes[PartMax + 1];
    const int n = piece(inbox, m, 0, bytes);
    if (n < 0) {
        reply.put("ERR STORAGE");
        return;
    }
    reply.put("MSG ");
    reply.hex(m.id, 16);
    reply.put(" ");
    reply.hex(m.source, 16); // the sender's lxmf.delivery hash
    char head[24];
    const uint8_t flags = static_cast<uint8_t>(m.flags | (static_cast<uint32_t>(n) < m.size ? InboxTruncated : 0));
    snprintf(head, sizeof(head), " %lu %02x ", static_cast<unsigned long>(m.time), flags);
    reply.put(head);
    reply.hex(bytes, static_cast<size_t>(n));
}

bool number(const char* s, uint32_t& out) {
    if (!s || !*s || strlen(s) > 10) return false;
    uint64_t v = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10 + static_cast<uint64_t>(*s - '0');
    }
    if (v > 0xffffffffULL) return false;
    out = static_cast<uint32_t>(v);
    return true;
}
}

bool executeInbox(const char* line, Inbox& inbox, Reply& reply) {
    char copy[LineMax];
    snprintf(copy, sizeof(copy), "%s", line ? line : "");
    char* args[4] = {};
    char* context = nullptr;
    unsigned n = 0;
    for (char* s = strtok_r(copy, " ", &context); s && n < 4; s = strtok_r(nullptr, " ", &context))
        args[n++] = s;
    if (!n || (strcmp(args[0], "INBOX") && strcmp(args[0], "READ") && strcmp(args[0], "DONE") &&
               strcmp(args[0], "PART") && strcmp(args[0], "LIST")))
        return false;
    reply.clear();
    if (!inbox.ready()) {
        reply.put("ERR STORAGE");
        return true;
    }
    uint8_t id[16];
    const bool hasId = n >= 2 && decode(args[1], id, sizeof(id));
    uint32_t offset = 0;
    InboxMessage m;
    if (n == 1 && !strcmp(args[0], "INBOX")) {
        char text[24];
        snprintf(text, sizeof(text), "INBOX %u", inbox.count());
        reply.put(text);
    } else if (n == 1 && !strcmp(args[0], "READ")) {
        if (inbox.oldest(m)) messageReply(inbox, reply, m);
        else reply.put("EMPTY");
    } else if (n == 2 && hasId && !strcmp(args[0], "READ")) {
        if (inbox.find(id, m)) messageReply(inbox, reply, m);
        else { reply.put("ERR UNKNOWN_ID "); reply.hex(id, 16); }
    } else if (n <= 2 && !strcmp(args[0], "LIST") && (n == 1 || number(args[1], offset))) {
        InboxMessage found[ListMax];
        const unsigned total = inbox.count();
        const unsigned k = inbox.list(offset, found, ListMax);
        char text[32];
        snprintf(text, sizeof(text), "LIST %u %lu", total, static_cast<unsigned long>(offset));
        reply.put(text);
        for (unsigned i = 0; i < k; ++i) {
            reply.put(" ");
            reply.hex(found[i].id, 16);
        }
    } else if ((n == 2 || n == 3) && hasId && !strcmp(args[0], "PART") && (n == 2 || number(args[2], offset))) {
        uint8_t bytes[PartMax + 1];
        if (!inbox.find(id, m)) {
            reply.put("ERR UNKNOWN_ID ");
            reply.hex(id, 16);
        } else if (offset > m.size) {
            reply.put("ERR INVALID");
        } else {
            const int k = piece(inbox, m, offset, bytes);
            if (k < 0) {
                reply.put("ERR STORAGE");
            } else {
                reply.put("PART ");
                reply.hex(id, 16);
                char text[32];
                snprintf(text, sizeof(text), " %lu %lu ", static_cast<unsigned long>(offset),
                         static_cast<unsigned long>(m.size));
                reply.put(text);
                reply.hex(bytes, static_cast<size_t>(k));
            }
        }
    } else if (n == 2 && !strcmp(args[0], "DONE") && !strcmp(args[1], "ALL")) {
        const int k = inbox.clear();
        char text[32];
        if (k < 0) snprintf(text, sizeof(text), "ERR STORAGE");
        else snprintf(text, sizeof(text), "ACK DONE ALL %d", k);
        reply.put(text);
    } else if (n == 2 && hasId && !strcmp(args[0], "DONE")) {
        const Result r = inbox.remove(id);
        if (r == Result::Forgotten) reply.put("ACK DONE ");
        else if (r == Result::Missing) reply.put("ERR UNKNOWN_ID ");
        else reply.put("ERR STORAGE ");
        reply.hex(id, 16);
    } else {
        reply.put("ERR INVALID");
    }
    return true;
}

bool executeContacts(const char* line, Contacts& contacts, Reply& reply) {
    char copy[LineMax];
    snprintf(copy, sizeof(copy), "%s", line ? line : "");
    char* args[3] = {};
    char* context = nullptr;
    unsigned n = 0;
    for (char* s = strtok_r(copy, " ", &context); s && n < 3; s = strtok_r(nullptr, " ", &context))
        args[n++] = s;
    if (!n || (strcmp(args[0], "CONTACTS") && strcmp(args[0], "CONTACT") && strcmp(args[0], "DROP")))
        return false;
    reply.clear();
    if (!contacts.ready()) {
        reply.put("ERR STORAGE");
        return true;
    }
    uint8_t hash[16];
    const bool hasHash = n == 2 && decode(args[1], hash, sizeof(hash));
    uint32_t skip = 0;
    if (!strcmp(args[0], "CONTACTS") && n <= 2 && (n == 1 || number(args[1], skip))) {
        uint8_t hashes[ListMax][16];
        const unsigned total = contacts.count();
        const unsigned k = contacts.list(skip, hashes, ListMax);
        char text[32];
        snprintf(text, sizeof(text), "CONTACTS %u %lu", total, static_cast<unsigned long>(skip));
        reply.put(text);
        for (unsigned i = 0; i < k; ++i) {
            reply.put(" ");
            reply.hex(hashes[i], 16);
        }
    } else if (!strcmp(args[0], "CONTACT") && hasHash) {
        static ContactInfo c; // 270 bytes: not on the 4 KB loop task stack
        if (!contacts.find(hash, c)) {
            reply.put("ERR UNKNOWN_ID ");
            reply.hex(hash, 16);
        } else {
            reply.put("CONTACT ");
            reply.hex(c.hash, 16);
            char text[16];
            snprintf(text, sizeof(text), " %lu ", static_cast<unsigned long>(c.last));
            reply.put(text);
            reply.hex(reinterpret_cast<const uint8_t*>(c.name), c.nameSize);
        }
    } else if (!strcmp(args[0], "DROP") && hasHash) {
        const Result r = contacts.drop(hash);
        reply.put(r == Result::Forgotten ? "ACK DROPPED " : r == Result::Missing ? "ERR UNKNOWN_ID " : "ERR STORAGE ");
        reply.hex(hash, 16);
    } else {
        reply.put("ERR INVALID");
    }
    return true;
}

bool executeBlocklist(const char* line, Blocklist& blocked, Contacts& contacts, uint32_t now, Reply& reply) {
    char copy[LineMax];
    snprintf(copy, sizeof(copy), "%s", line ? line : "");
    char* args[4] = {};
    char* context = nullptr;
    unsigned n = 0;
    for (char* s = strtok_r(copy, " ", &context); s && n < 4; s = strtok_r(nullptr, " ", &context))
        args[n++] = s;
    if (!n || (strcmp(args[0], "BLOCK") && strcmp(args[0], "UNBLOCK") && strcmp(args[0], "BLOCKED")))
        return false;
    reply.clear();
    if (!blocked.ready()) {
        reply.put("ERR STORAGE");
        return true;
    }
    uint8_t hash[16];
    const bool hasHash = n >= 2 && decode(args[1], hash, sizeof(hash));
    uint32_t number_ = 0;
    if (!strcmp(args[0], "BLOCKED") && n <= 2 && (n == 1 || number(args[1], number_))) {
        uint8_t hashes[ListMax][16];
        const unsigned total = blocked.count();
        const unsigned k = blocked.list(number_, hashes, ListMax);
        char text[32];
        snprintf(text, sizeof(text), "BLOCKED %u %lu", total, static_cast<unsigned long>(number_));
        reply.put(text);
        for (unsigned i = 0; i < k; ++i) {
            reply.put(" ");
            reply.hex(hashes[i], 16);
        }
    } else if (!strcmp(args[0], "BLOCK") && hasHash && n == 2) {
        const Result r = blocked.add(hash, now);
        if (r == Result::Stored || r == Result::Duplicate) {
            contacts.drop(hash); // a blocked sender is no contact
            reply.put("ACK BLOCKED ");
        } else {
            reply.put(r == Result::Full ? "ERR FULL " : "ERR STORAGE ");
        }
        reply.hex(hash, 16);
    } else if (!strcmp(args[0], "UNBLOCK") && hasHash && n == 2) {
        const Result r = blocked.remove(hash);
        reply.put(r == Result::Forgotten ? "ACK UNBLOCKED " : r == Result::Missing ? "ERR UNKNOWN_ID " : "ERR STORAGE ");
        reply.hex(hash, 16);
    } else {
        reply.put("ERR INVALID");
    }
    return true;
}
}
