#include "inbox.h"
#include <string.h>
#include "lxmf_message.h"

namespace reticulim {
Result Inbox::put(const InboxEntry& e) {
    if (!ring_.ready()) return Result::Io;
    if (!e.id || !e.source || (e.size && !e.content)) return Result::Invalid;
    RecordRef r;
    if (ring_.find(ring::Message, e.id, r)) return Result::Duplicate;
    uint32_t size = static_cast<uint32_t>(e.size > InboxMaxContent ? InboxMaxContent : e.size);
    uint8_t flags = e.flags;
    if (size < e.size) {
        flags |= InboxTruncated;
        while (size && (e.content[size] & 0xc0) == 0x80) --size; // whole UTF-8 characters
    }
    uint8_t head[InboxFields];
    memcpy(head, e.id, 16);
    memcpy(head + 16, e.source, 16);
    for (unsigned i = 0; i < 4; ++i) head[32 + i] = static_cast<uint8_t>(e.time >> (8 * i));
    head[36] = flags;
    head[37] = static_cast<uint8_t>(e.rssi);
    head[38] = static_cast<uint8_t>(e.snr);
    head[39] = e.via;
    return ring_.append(ring::Message, head, InboxFields, e.content, size) ? Result::Stored : Result::Io;
}

bool Inbox::load(const RecordRef& r, InboxMessage& out) {
    uint8_t head[InboxFields];
    if (r.size < InboxFields || !ring_.read(r, 0, head, InboxFields)) return false;
    out.ref = r;
    memcpy(out.id, head, 16);
    memcpy(out.source, head + 16, 16);
    out.time = static_cast<uint32_t>(head[32]) | static_cast<uint32_t>(head[33]) << 8 |
               static_cast<uint32_t>(head[34]) << 16 | static_cast<uint32_t>(head[35]) << 24;
    out.flags = head[36];
    out.rssi = static_cast<int8_t>(head[37]);
    out.snr = static_cast<int8_t>(head[38]);
    out.via = head[39];
    out.size = r.size - InboxFields;
    return true;
}

unsigned Inbox::count() {
    unsigned n = 0;
    ring_.each(ring::Message, [&](const RecordRef& r) {
        n += r.size >= InboxFields;
        return true;
    });
    return n;
}

bool Inbox::oldest(InboxMessage& out) {
    RecordRef first;
    ring_.each(ring::Message, [&](const RecordRef& r) {
        if (r.size >= InboxFields && (!first || r.serial < first.serial)) first = r;
        return true;
    });
    return first && load(first, out);
}

unsigned Inbox::list(unsigned skip, InboxMessage* out, unsigned max) {
    // Selection by serial: one pass over the ring per message (a debug and paging aid;
    // compaction moves records, so the order in the log is not the order of arrival).
    unsigned taken = 0;
    uint32_t after = 0;
    for (unsigned k = 0; k < skip + max; ++k) {
        RecordRef next;
        ring_.each(ring::Message, [&](const RecordRef& r) {
            if (r.size >= InboxFields && r.serial > after && (!next || r.serial < next.serial)) next = r;
            return true;
        });
        if (!next) break;
        after = next.serial;
        if (k >= skip) {
            if (!load(next, out[taken])) break;
            ++taken;
        }
    }
    return taken;
}

bool Inbox::find(const uint8_t id[16], InboxMessage& out) {
    RecordRef r;
    return id && ring_.find(ring::Message, id, r) && load(r, out);
}

bool Inbox::content(const InboxMessage& m, uint32_t offset, uint8_t* out, uint32_t size) {
    return ring_.read(m.ref, InboxFields + offset, out, size);
}

int Inbox::clear() {
    if (!ring_.ready()) return -1;
    int n = 0;
    bool ok = true;
    ring_.each(ring::Message, [&](const RecordRef& r) {
        if (!ring_.kill(r)) ok = false; // killing only writes a state word: refs stay valid
        else ++n;
        return ok;
    });
    return ok ? n : -1;
}

Result Inbox::remove(const uint8_t id[16]) {
    if (!ring_.ready()) return Result::Io;
    RecordRef r;
    if (!id || !ring_.find(ring::Message, id, r)) return Result::Missing;
    return ring_.kill(r) ? Result::Forgotten : Result::Io;
}
}
