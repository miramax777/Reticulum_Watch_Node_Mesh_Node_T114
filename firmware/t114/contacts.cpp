#include "contacts.h"
#include <string.h>

namespace reticulim {
namespace {
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

bool same(const ContactInfo& a, const ContactInfo& b) {
    return !memcmp(a.key, b.key, sizeof(a.key)) && a.nameSize == b.nameSize &&
           !memcmp(a.name, b.name, a.nameSize) && a.appSize == b.appSize && !memcmp(a.app, b.app, a.appSize);
}
}

bool Contacts::header(const RecordRef& r, uint8_t hash[16], uint32_t& last) {
    uint8_t head[84];
    if (r.size < 16 + 64 + 4 + 2 || !ring_.read(r, 0, head, sizeof(head))) return false;
    memcpy(hash, head, 16);
    last = le32(head + 80);
    return true;
}

bool Contacts::load(const RecordRef& r, ContactInfo& out) {
    if (r.size < 16 + 64 + 4 + 2 || r.size > sizeof(record_) || !ring_.read(r, 0, record_, r.size)) return false;
    size_t at = 0;
    memcpy(out.hash, record_, 16);
    memcpy(out.key, record_ + 16, 64);
    out.last = le32(record_ + 80);
    at = 84;
    out.nameSize = record_[at++];
    if (out.nameSize > ContactNameMax || at + out.nameSize + 1 > r.size) return false;
    memcpy(out.name, record_ + at, out.nameSize);
    out.name[out.nameSize] = 0;
    at += out.nameSize;
    out.appSize = record_[at++];
    if (out.appSize > ContactAppMax || at + out.appSize != r.size) return false;
    memcpy(out.app, record_ + at, out.appSize);
    return true;
}

Result Contacts::touch(const ContactInfo& c) {
    if (!ring_.ready()) return Result::Io;
    if (c.nameSize > ContactNameMax || c.appSize > ContactAppMax) return Result::Invalid;
    uint32_t last = c.last;
    RecordRef existing;
    if (ring_.find(ring::Contact, c.hash, existing) && load(existing, old_)) {
        if (!last || last < old_.last) last = old_.last; // a clockless exchange keeps the time
        if (same(c, old_) && last < old_.last + ContactRefreshS) return Result::Duplicate;
    } else if (count() >= ContactMax) {
        // Room for the new one: the least recently seen goes.
        RecordRef oldest;
        uint32_t oldestLast = 0;
        ring_.each(ring::Contact, [&](const RecordRef& r) {
            uint8_t h[16];
            uint32_t l;
            if (header(r, h, l) && (!oldest || l < oldestLast)) {
                oldest = r;
                oldestLast = l;
            }
            return true;
        });
        if (oldest && !ring_.kill(oldest)) return Result::Io;
    }
    size_t at = 0;
    memcpy(record_, c.hash, 16);
    memcpy(record_ + 16, c.key, 64);
    for (unsigned i = 0; i < 4; ++i) record_[80 + i] = static_cast<uint8_t>(last >> (8 * i));
    at = 84;
    record_[at++] = c.nameSize;
    memcpy(record_ + at, c.name, c.nameSize);
    at += c.nameSize;
    record_[at++] = c.appSize;
    memcpy(record_ + at, c.app, c.appSize);
    at += c.appSize;
    return ring_.replace(ring::Contact, record_, static_cast<uint32_t>(at)) ? Result::Stored : Result::Io;
}

unsigned Contacts::count() {
    unsigned n = 0;
    ring_.each(ring::Contact, [&](const RecordRef&) {
        ++n;
        return true;
    });
    return n;
}

bool Contacts::find(const uint8_t hash[16], ContactInfo& out) {
    RecordRef r;
    return hash && ring_.find(ring::Contact, hash, r) && load(r, out);
}

unsigned Contacts::sort() {
    unsigned n = 0;
    ring_.each(ring::Contact, [&](const RecordRef& r) {
        Entry e;
        e.ref = r;
        if (!header(r, e.hash, e.last)) return true;
        // insertion: newest first, the later record first among equal times
        unsigned k = n < IndexMax ? n++ : IndexMax;
        if (k == IndexMax && (index_[k - 1].last > e.last ||
                              (index_[k - 1].last == e.last && index_[k - 1].ref.serial > r.serial)))
            return true;
        if (k == IndexMax) --k;
        while (k && (index_[k - 1].last < e.last ||
                     (index_[k - 1].last == e.last && index_[k - 1].ref.serial < r.serial))) {
            index_[k] = index_[k - 1];
            --k;
        }
        index_[k] = e;
        return true;
    });
    return n;
}

bool Contacts::at(unsigned n, ContactInfo& out) {
    return n < sort() && load(index_[n].ref, out);
}

unsigned Contacts::list(unsigned skip, uint8_t (*hashes)[16], unsigned max) {
    const unsigned n = sort();
    unsigned k = 0;
    for (unsigned i = skip; i < n && k < max; ++i) memcpy(hashes[k++], index_[i].hash, 16);
    return k;
}

Result Contacts::drop(const uint8_t hash[16]) {
    if (!ring_.ready()) return Result::Io;
    RecordRef r;
    if (!hash || !ring_.find(ring::Contact, hash, r)) return Result::Missing;
    return ring_.kill(r) ? Result::Forgotten : Result::Io;
}
}
