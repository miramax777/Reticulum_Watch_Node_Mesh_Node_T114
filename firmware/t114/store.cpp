#include "store.h"
#include <string.h>

namespace reticulim {
namespace {
constexpr uint32_t Format = 0x31515452; // "RTQ1" on little-endian targets
constexpr uint32_t Seal = 0x54494d43;   // "CMIT"
// A single programmed bit in the otherwise erased second bank identifies
// first provisioning even if the first bank is only partially programmed.
constexpr uint32_t Initializing = 0xfffffffe;
uint32_t word(const uint8_t* p) { uint32_t n; memcpy(&n, p, 4); return n; }

uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = UINT32_MAX;
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

size_t used(uint32_t count) { return offsetof(Snapshot, messages) + count * sizeof(Message); }

bool blank(const uint8_t* page, unsigned size = PageSize) {
    for (unsigned i = 0; i < size; ++i)
        if (page[i] != 0xff) return false;
    return true;
}

uint32_t generation(const uint8_t* page) {
    if (word(page + PageSize - 4) != Seal || word(page + 4) != Format) return 0;
    uint32_t count = word(page + 12);
    if (count > Capacity || crc32(page + 4, used(count) - 4) != word(page)) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        auto record = page + used(i);
        if (!record[offsetof(Message, size)] || record[offsetof(Message, size)] > MaxBody ||
            record[offsetof(Message, cancelled)] > 1 || record[offsetof(Message, delivered)] > 1)
            return 0;
    }
    return word(page + 8);
}
}

bool Store::open(Generate generate) {
    active_ = -1;
    memset(&state_, 0, sizeof(state_));
    uint32_t a = generation(flash_.page(0)), b = generation(flash_.page(1));
    if (a || b) {
        if (a == b) return false;
        active_ = a > b ? 0 : 1;
        memcpy(&state_, flash_.page(active_), used(word(flash_.page(active_) + 12)));
        return true;
    }
    if (blank(flash_.page(0)) && blank(flash_.page(1))) {
        memset(image_, 0xff, PageSize);
        memcpy(image_ + PageSize - 4, &Initializing, 4);
        if (!flash_.program(1, image_)) return false;
    }
    if (!blank(flash_.page(1), PageSize - 4) ||
        word(flash_.page(1) + PageSize - 4) != Initializing ||
        word(flash_.page(0) + PageSize - 4) == Seal) return false;
    if (!generate(state_.privateKey)) return false;
    state_.format = Format;
    return commit(0);
}

bool Store::commit(unsigned bank) {
    active_ = -1; // ambiguous I/O result requires reopening the two banks
    if (state_.generation == UINT32_MAX) return false;
    ++state_.generation;
    size_t size = used(state_.count);
    auto data = reinterpret_cast<const uint8_t*>(&state_);
    state_.crc = crc32(data + 4, size - 4);
    memset(image_, 0xff, PageSize);
    memcpy(image_, data, size);
    memcpy(image_ + PageSize - 4, &Seal, 4);
    // The seal is the last word programmed, so an interrupted program leaves no seal.
    // A completed but faulty program is caught by the full-page compare here (no reply
    // is acknowledged) and by the snapshot CRC32 when the banks are reopened.
    if (!flash_.program(bank, image_) || memcmp(flash_.page(bank), image_, PageSize) ||
        generation(flash_.page(bank)) != state_.generation) return false;
    active_ = bank;
    return true;
}

const Message* Store::find(const uint8_t id[16]) const {
    if (ready()) for (unsigned i = 0; i < state_.count; ++i)
        if (!memcmp(state_.messages[i].id, id, 16)) return &state_.messages[i];
    return nullptr;
}

const Message* Store::next() const { return pending(0); }

const Message* Store::pending(unsigned index) const {
    if (ready()) for (unsigned i = 0; i < state_.count; ++i) {
        const Message& m = state_.messages[i];
        if (m.cancelled || m.delivered) continue;
        if (!index--) return &m;
    }
    return nullptr;
}

Result Store::markDelivered(const uint8_t id[16]) {
    if (!ready()) return Result::Io;
    const Message* m = find(id);
    if (!m) return Result::Missing;
    if (m->delivered) return Result::Delivered;
    state_.messages[m - state_.messages].delivered = 1;
    return commit(1 - active_) ? Result::Delivered : Result::Io;
}

Result Store::put(const uint8_t id[16], const uint8_t dest[16], const uint8_t* body, size_t size, uint8_t kind) {
    if (!ready()) return Result::Io;
    if (!size || size > MaxBody || kind > MessageFields) return Result::Invalid;
    if (const Message* prior = find(id)) {
        if (memcmp(prior->destination, dest, 16) || prior->size != size || prior->kind != kind ||
            memcmp(prior->body, body, size)) return Result::Conflict;
        if (prior->delivered) return Result::Delivered;
        return prior->cancelled ? Result::Cancelled : Result::Duplicate;
    }
    if (state_.count == Capacity) {
        // Full (14 Dec 2026): the oldest finished record (delivered or cancelled) makes room,
        // in the same commit as the new one. Before, finished records stayed until FORGET,
        // and SEND/SENDLOC on the console, which never forget, filled the queue for good.
        // Full now means 16 records still to be sent.
        unsigned i = 0;
        while (i < state_.count && !state_.messages[i].delivered && !state_.messages[i].cancelled) ++i;
        if (i == state_.count) return Result::Full;
        --state_.count;
        memmove(&state_.messages[i], &state_.messages[i + 1], (state_.count - i) * sizeof(Message));
    }
    Message& m = state_.messages[state_.count++];
    m = {};
    memcpy(m.id, id, 16);
    memcpy(m.destination, dest, 16);
    memcpy(m.body, body, size);
    m.size = size;
    m.kind = kind;
    return commit(1 - active_) ? Result::Stored : Result::Io;
}

Result Store::cancel(const uint8_t id[16]) {
    if (!ready()) return Result::Io;
    const Message* m = find(id);
    if (!m) return Result::Missing;
    if (m->delivered) return Result::Delivered; // too late: it has arrived
    if (m->cancelled) return Result::Cancelled;
    state_.messages[m - state_.messages].cancelled = 1;
    return commit(1 - active_) ? Result::Cancelled : Result::Io;
}

Result Store::forget(const uint8_t id[16]) {
    if (!ready()) return Result::Io;
    const Message* m = find(id);
    if (!m) return Result::Missing;
    if (!m->cancelled && !m->delivered) return Result::Pending;
    unsigned i = m - state_.messages;
    --state_.count;
    memmove(&state_.messages[i], m + 1, (state_.count - i) * sizeof(Message));
    state_.messages[state_.count] = {};
    return commit(1 - active_) ? Result::Forgotten : Result::Io;
}

Result Store::remove(const uint8_t id[16]) {
    if (!ready()) return Result::Io;
    const Message* m = find(id);
    if (!m) return Result::Missing;
    unsigned i = m - state_.messages;
    --state_.count;
    memmove(&state_.messages[i], m + 1, (state_.count - i) * sizeof(Message));
    state_.messages[state_.count] = {};
    return commit(1 - active_) ? Result::Forgotten : Result::Io;
}

const char* describe(Result r) {
    switch (r) {
    case Result::Stored: return "ACK STORED";
    case Result::Duplicate: return "ACK ALREADY_STORED";
    case Result::Cancelled: return "ACK CANCELLED";
    case Result::Forgotten: return "ACK FORGOTTEN";
    case Result::Conflict: return "ERR ID_CONFLICT";
    case Result::Full: return "ERR FULL";
    case Result::Invalid: return "ERR INVALID";
    case Result::Pending: return "ERR STILL_QUEUED";
    case Result::Missing: return "ERR UNKNOWN_ID";
    case Result::Delivered: return "ACK DELIVERED";
    default: return "ERR STORAGE";
    }
}
}
