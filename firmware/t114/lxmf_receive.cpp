#include "lxmf_receive.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace reticulim {
namespace {
int8_t clampSignal(float value, float scale) {
    if (notANumber(value)) return SignalUnknown;
    const long v = lroundf(value * scale);
    return static_cast<int8_t>(v < -127 ? -127 : v > 127 ? 127 : v);
}
}

LxmfReceived lxmfAccept(const RNS::Bytes& packed, uint8_t via, float rssi, float snr, InboxPut put,
                        Blocked blocked) {
    LxmfReceived r;
    r.link = via != ViaPacket;
    LxmfView view;
    if (!lxmfParse(packed.data(), packed.size(), view)) return r;
    r.parsed = true;
    memcpy(r.source, view.source, sizeof(r.source));
    if (blocked && blocked(view.source)) { // no hash, no signature check, no flash write
        r.blocked = true;
        r.stored = Result::Cancelled;
        return r;
    }

    RNS::Bytes hashed;
    const size_t hashedSize = 2 * LxmfHashSize + view.fourElements;
    if (!lxmfHashedPart(view, hashed.writable(hashedSize), hashedSize)) return r;
    const RNS::Bytes hash = RNS::Identity::full_hash(hashed);
    if (hash.size() != sizeof(r.hash)) return r;
    memcpy(r.hash, hash.data(), sizeof(r.hash));

    uint8_t flags = 0;
    const RNS::Identity source = RNS::Identity::recall(RNS::Bytes(view.source, LxmfHashSize));
    if (source) {
        r.sourceKnown = true;
        r.verified = source.validate(RNS::Bytes(view.signature, LxmfSignatureSize), hashed + hash);
        if (!r.verified) return r; // forged or damaged: no record
        flags |= InboxVerified;
    } else {
        flags |= InboxUnknownSource;
    }
    FieldsInfo fields;
    if (lxmfFieldsInfo(view.fields, view.fieldsSize, fields)) {
        r.hasPosition = fields.telemetry && sidebandPosition(fields.telemetry, fields.telemetrySize, r.position);
        r.telemetryRequest = fields.telemetryRequest;
        r.fieldsOnly = fields.count && !view.contentSize && !view.titleSize;
    }
    r.recordSize = inboxRecord(view, flags, r.record, sizeof(r.record));
    r.timestamp = static_cast<uint32_t>(r.record[0]) << 24 | static_cast<uint32_t>(r.record[1]) << 16 |
                  static_cast<uint32_t>(r.record[2]) << 8 | r.record[3];
    r.contentSize = view.contentSize;
    InboxEntry e;
    e.id = r.hash;
    e.source = view.source;
    e.time = r.timestamp;
    e.flags = static_cast<uint8_t>(flags | (view.titleSize ? InboxTitle : 0));
    e.rssi = clampSignal(rssi, 1.0f);
    e.snr = clampSignal(snr, 4.0f);
    e.via = via;
    e.content = view.content;
    e.size = view.contentSize;
    if (r.fieldsOnly) return r; // nothing to read: no record (stored stays Invalid)
    r.stored = put ? put(e) : Result::Io;
    return r;
}

LxmfReceived lxmfReceive(const RNS::Bytes& data, const RNS::Packet& packet, InboxPut put, Blocked blocked) {
    const bool link = packet.destination_type() == RNS::Type::Destination::LINK;
    // LXMRouter.delivery_packet: an opportunistic packet leaves out the destination hash.
    LxmfReceived r = lxmfAccept(link ? data : packet.destination_hash() + data, link ? ViaLink : ViaPacket,
                                packet.rssi(), packet.snr(), put, blocked);
    if (r.stored == Result::Stored || r.stored == Result::Duplicate || r.fieldsOnly) {
        RNS::Packet proved(packet);
        proved.prove();
        r.proved = true;
    }
    return r;
}

namespace {
const char* storedName(Result r) {
    switch (r) {
    case Result::Stored: return "stored";
    case Result::Duplicate: return "already stored";
    case Result::Full: return "inbox full";
    case Result::Io: return "flash error";
    default: return "not stored";
    }
}

void append(char* out, size_t cap, size_t& n, const char* format, ...) __attribute__((format(printf, 4, 5)));
void append(char* out, size_t cap, size_t& n, const char* format, ...) {
    if (n >= cap) return;
    va_list args;
    va_start(args, format);
    const int k = vsnprintf(out + n, cap - n, format, args);
    va_end(args);
    if (k > 0) n = n + static_cast<size_t>(k) < cap ? n + static_cast<size_t>(k) : cap - 1;
}

void hex(char* out, const uint8_t* bytes, size_t size) {
    static const char alphabet[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        out[2 * i] = alphabet[bytes[i] >> 4];
        out[2 * i + 1] = alphabet[bytes[i] & 15];
    }
    out[2 * size] = 0;
}

void signal(char* out, size_t cap, size_t& n, const char* label, float value) {
    if (notANumber(value)) return;
    const long t = lroundf(value * 10.0f);
    append(out, cap, n, " %s=%s%ld.%ld", label, t < 0 ? "-" : "", labs(t) / 10, labs(t) % 10);
}
}

void lxmfDescribe(const LxmfReceived& r, const char* via, float rssi, float snr, char* out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    size_t n = 0;
    if (!r.parsed) {
        append(out, cap, n, "via=%s not an LXMF message", via);
        return;
    }
    char source[33], id[33];
    hex(source, r.source, sizeof(r.source));
    hex(id, r.hash, 16);
    // A blocked message is never hashed: no id (UNBLOCK takes the from= address).
    if (r.blocked) append(out, cap, n, "from=%s via=%s", source, via);
    else append(out, cap, n, "from=%s id=%s via=%s", source, id, via);
    signal(out, cap, n, "rssi", rssi);
    signal(out, cap, n, "snr", snr);
    if (r.blocked) {
        append(out, cap, n, " sender BLOCKED: dropped, no proof%s", r.link ? ", link closed" : "");
        return;
    }
    if (r.sourceKnown && !r.verified) {
        append(out, cap, n, " signature INVALID: dropped");
        return;
    }
    const char* kept = !r.fieldsOnly ? storedName(r.stored)
                       : r.telemetryRequest ? "a telemetry request (not answered), no inbox record"
                       : r.hasPosition ? "telemetry only, no inbox record" : "fields only, no inbox record";
    append(out, cap, n, " %s time=%lu %s%s", r.verified ? "verified" : "unverified (sender never announced)",
           static_cast<unsigned long>(r.timestamp), kept, r.proved ? ", proof sent" : "");
    if (r.hasPosition) {
        const Position& p = r.position;
        const unsigned long lat = static_cast<unsigned long>(p.lat < 0 ? -static_cast<int64_t>(p.lat) : p.lat);
        const unsigned long lon = static_cast<unsigned long>(p.lon < 0 ? -static_cast<int64_t>(p.lon) : p.lon);
        append(out, cap, n, " position lat=%s%lu.%06lu lon=%s%lu.%06lu acc=%um", p.lat < 0 ? "-" : "", lat / 1000000,
               lat % 1000000, p.lon < 0 ? "-" : "", lon / 1000000, lon % 1000000, static_cast<unsigned>(p.accuracyCm / 100));
    }
    if (r.recordSize > InboxHeader && n + 8 < cap) {
        append(out, cap, n, " text=\"");
        // the content as text on one console line
        for (size_t i = InboxHeader; i < r.recordSize && n + 2 < cap; ++i) {
            const uint8_t c = r.record[i];
            out[n++] = static_cast<char>(c < 0x20 || c == 0x7f ? ' ' : c == '"' ? '\'' : c);
        }
        out[n] = 0;
        // The inbox keeps the whole text (up to InboxMaxContent); only this line is cut.
        if (r.record[4] & InboxTruncated) append(out, cap, n, "\"... (%u bytes in all)", static_cast<unsigned>(r.contentSize));
        else append(out, cap, n, "\"");
    }
}
}
