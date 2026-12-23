#include "ring.h"
#include <string.h>

namespace reticulim {
namespace ring {
uint32_t crc32(uint32_t crc, const void* data, size_t size) {
    static const uint32_t table[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
        0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~crc;
    for (size_t i = 0; i < size; ++i) {
        c ^= p[i];
        c = (c >> 4) ^ table[c & 15];
        c = (c >> 4) ^ table[c & 15];
    }
    return ~c;
}
}

namespace {
using namespace ring;
uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
void put16(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint8_t check(uint32_t length, uint8_t type) {
    return static_cast<uint8_t>(0xa5 ^ (length & 0xff) ^ (length >> 8) ^ type);
}
bool blank(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (p[i] != 0xff) return false;
    return true;
}
// A header that can be a record: plausible length and type, matching check, inside the
// sector. (Whether it is whole is up to the CRC.)
bool plausible(const uint8_t h[16], uint32_t pos, uint16_t& length, uint8_t& type) {
    length = le16(h + 4);
    type = h[6];
    return length >= 1 && length <= MaxPayload && type != 0 && type != 0xff &&
           h[7] == check(length, type) && pos + recordSize(length) <= SectorSize;
}
}

bool Ring::programWord(uint32_t offset, uint32_t value) {
    put32(scratch_, value);
    return flash_.program(offset, scratch_, 4);
}

bool Ring::tailBlank(unsigned sector, uint32_t from, bool& isBlank) {
    isBlank = true;
    for (uint32_t pos = from; pos < SectorSize; pos += ScratchSize) {
        const uint32_t n = SectorSize - pos < ScratchSize ? SectorSize - pos : ScratchSize;
        if (!flash_.read(base(sector) + pos, scratch_, n)) return false;
        if (!blank(scratch_, n)) {
            isBlank = false;
            return true;
        }
    }
    return true;
}

bool Ring::mount() {
    mounted_ = false;
    n_ = flash_.sectors();
    if (n_ < 3 || n_ > MaxSectors) return false;
    used_ = 0;
    active_ = -1;
    lost_ = 0;
    nextSeq_ = 1;
    nextSerial_ = 1;
    for (unsigned i = 0; i < n_; ++i) {
        Sector& s = s_[i];
        s = Sector();
        uint8_t h[16];
        if (!flash_.read(base(i), h, sizeof(h))) return false;
        if (le32(h) == Magic && le32(h + 12) == crc32(0, h, 12)) {
            s.used = true;
            s.erasesKnown = true;
            s.seq = le32(h + 4);
            s.erases = le32(h + 8);
            // oldest first (insertion sort; at most 32)
            unsigned k = used_++;
            while (k && s_[order_[k - 1]].seq > s.seq) {
                order_[k] = order_[k - 1];
                --k;
            }
            order_[k] = i;
        }
    }
    for (unsigned k = 0; k < used_; ++k)
        if (!scan(order_[k], k + 1 == used_)) return false;
    if (used_) {
        active_ = static_cast<int>(order_[used_ - 1]);
        nextSeq_ = s_[active_].seq + 1;
    }
    if (!dedup()) return false;
    mounted_ = true;
    return true;
}

bool Ring::scan(unsigned sector, bool newest) {
    Sector& s = s_[sector];
    uint32_t pos = SectorHeader;
    while (pos + RecordHeader <= SectorSize) {
        uint8_t h[16];
        if (!flash_.read(base(sector) + pos, h, sizeof(h))) return false;
        if (blank(h + 4, 12)) break; // first unwritten header: end of the records
        if (le32(h + 4) == 0) {      // pad
            pos += 8;
            continue;
        }
        uint16_t length;
        uint8_t type;
        if (!plausible(h, pos, length, type)) {
            // Only the newest sector can end in a header cut by a power loss. If its first
            // word is all that was written, turn it into a pad and go on behind it.
            if (newest && blank(h + 8, 8)) {
                bool rest = false;
                if (!tailBlank(sector, pos + 8, rest)) return false;
                if (rest) {
                    if (!programWord(base(sector) + pos + 4, 0)) return false;
                    pos += 8;
                    continue;
                }
            }
            s.sealed = true;
            break;
        }
        uint32_t crc = crc32(0, h + 4, 8);
        for (uint32_t done = 0; done < length;) {
            const uint32_t n = length - done < ScratchSize ? length - done : ScratchSize;
            if (!flash_.read(base(sector) + pos + RecordHeader + done, scratch_, n)) return false;
            crc = crc32(crc, scratch_, n);
            done += n;
        }
        const uint32_t serial = le32(h + 8);
        if (crc != le32(h + 12)) {
            // cut while being written: skipped by its length from now on
            if (le32(h) == Live && !programWord(base(sector) + pos, Damaged)) return false;
        } else {
            if (le32(h) == Live) s.live += recordSize(length);
            if (serial >= nextSerial_) nextSerial_ = serial + 1;
        }
        pos += recordSize(length);
    }
    s.end = pos;
    if (newest && !s.sealed) {
        bool rest = false;
        if (!tailBlank(sector, pos, rest)) return false;
        if (!rest) s.sealed = true; // written bytes behind the records: never append here
    }
    return true;
}

bool Ring::next(Cursor& c, RecordRef& r) {
    while (c.order < used_) {
        const unsigned sector = order_[c.order];
        const Sector& s = s_[sector];
        while (c.offset + RecordHeader <= s.end) {
            const uint32_t pos = c.offset;
            uint8_t h[16];
            if (!flash_.read(base(sector) + pos, h, sizeof(h))) return false;
            if (le32(h + 4) == 0) {
                c.offset += 8;
                continue;
            }
            uint16_t length;
            uint8_t type;
            if (!plausible(h, pos, length, type)) {
                c.offset = s.end; // cannot happen below end
                break;
            }
            c.offset += recordSize(length);
            if (le32(h) != Live) continue;
            r.sector = static_cast<uint8_t>(sector);
            r.type = type;
            r.offset = static_cast<uint16_t>(pos);
            r.size = length;
            r.serial = le32(h + 8);
            return true;
        }
        ++c.order;
        c.offset = SectorHeader;
    }
    return false;
}

// O(n^2) over the live keyed records, only at mount: duplicates exist only after a power
// loss between a copy (or a contact update) and the end of the operation.
bool Ring::dedup() {
    Cursor a;
    RecordRef r;
    while (next(a, r)) {
        const unsigned length = keyLength(r.type);
        if (!length || r.size < length) continue;
        uint8_t key[18], other[18];
        if (!flash_.read(base(r.sector) + r.offset + RecordHeader, key, length)) return false;
        Cursor b = a;
        RecordRef q;
        while (next(b, q)) {
            if (q.type != r.type || q.size < length) continue;
            if (!flash_.read(base(q.sector) + q.offset + RecordHeader, other, length)) return false;
            if (!memcmp(key, other, length)) {
                if (!kill(r, Moved)) return false;
                break;
            }
        }
    }
    return true;
}

bool Ring::append(uint8_t type, const uint8_t* payload, uint32_t size, RecordRef* out) {
    return append(type, payload, size, nullptr, 0, out);
}

bool Ring::append(uint8_t type, const uint8_t* head, uint32_t headSize, const uint8_t* body,
                  uint32_t bodySize, RecordRef* out) {
    if (!mounted_ || (headSize && !head) || (bodySize && !body) || type == 0 || type == 0xff) return false;
    const uint32_t size = headSize + bodySize;
    if (!size || size > MaxPayload || size < headSize) return false;
    if (!ensureRoom(recordSize(size))) return false;
    return writeRecord(type, head, headSize, body, bodySize, out);
}

uint32_t Ring::roomActive() const {
    if (active_ < 0 || s_[active_].sealed) return 0;
    return SectorSize - s_[active_].end;
}

// One free sector is kept for compaction. A compaction copies the oldest sector's live
// records to the head of the log and erases it, so dead records anywhere in the ring are
// reclaimed as the head moves on. None free means a compaction was cut by a power loss
// after its target sector was opened: the next one finishes into the active sector.
bool Ring::replace(uint8_t type, const uint8_t* payload, uint32_t size, RecordRef* out) {
    const unsigned length = keyLength(type);
    if (!length || size < length) return false;
    RecordRef fresh;
    if (!append(type, payload, size, &fresh)) return false;
    if (out) *out = fresh;
    bool ok = true;
    each(type, [&](const RecordRef& r) {
        if (r.sector == fresh.sector && r.offset == fresh.offset) return true;
        uint8_t k[18];
        if (r.size < length || !read(r, 0, k, length)) return ok = false;
        if (!memcmp(k, payload, length) && !kill(r, Moved)) ok = false;
        return ok;
    });
    return ok;
}

bool Ring::ensureRoom(uint32_t need) {
    unsigned rounds = 0;
    for (unsigned guard = 0; guard < 8 * n_; ++guard) {
        if (roomActive() >= need) return true;
        const unsigned free = n_ - used_;
        if (free >= 2 || !used_) {
            if (!openSector()) return false;
            continue;
        }
        if (used_ < 2) return false;
        // Too little dead data to win the room back (or a whole pass did not): the ring
        // is full of live records, so messages have to go. The reserve, a sixth of the
        // space, bounds the wear: copying sectors that are mostly live costs an erase for
        // little room (at 5/6 live about six erases per sector of new records).
        uint32_t reclaimable = roomActive();
        for (unsigned k = 0; k < used_; ++k)
            if (static_cast<int>(order_[k]) != active_) reclaimable += Capacity - s_[order_[k]].live;
        const uint32_t reserve = (n_ - 1) * Capacity / 6;
        const bool dropping = reclaimable < need + reserve || rounds >= used_;
        if (!compact(dropping)) return false;
        ++rounds;
    }
    return false;
}

bool Ring::compact(bool dropping) {
    const unsigned victim = order_[0];
    if (static_cast<int>(victim) == active_) return false;
    unsigned count = 0;
    uint32_t keep = 0;
    Cursor c;
    RecordRef r;
    while (count < MaxPerSector && next(c, r) && r.sector == victim) {
        victim_[count] = r;
        drop_[count] = false;
        keep += recordSize(r.size);
        ++count;
    }
    const bool spare = used_ < n_; // the free sector
    if (!spare && keep > roomActive()) dropping = true;
    unsigned dropped = 0;
    if (dropping) {
        // The ring is full of live records: the victim's messages go (the oldest sector
        // holds the oldest ones), everything else is copied forward. A whole sector then
        // takes new records, rather than one erase per new message.
        for (unsigned k = 0; k < count; ++k) {
            if (!droppable(victim_[k].type)) continue;
            drop_[k] = true;
            keep -= recordSize(victim_[k].size);
            ++dropped;
        }
        // Without the spare sector the rest must fit behind the active sector's records
        // (finishing a compaction cut by a power loss); if a second power loss left that
        // sector sealed or nearly full, even records that are normally kept are lost.
        for (unsigned k = 0; !spare && keep > roomActive() && k < count; ++k) {
            if (drop_[k]) continue;
            drop_[k] = true;
            keep -= recordSize(victim_[k].size);
            ++dropped;
        }
    }
    // Each copy goes behind the active sector's records if it fits, otherwise into the
    // spare sector (once: the victim's live records fit in one sector).
    bool opened = false;
    for (unsigned k = 0; k < count; ++k) {
        if (drop_[k]) continue;
        if (roomActive() < recordSize(victim_[k].size)) {
            if (opened || !openSector()) return false;
            opened = true;
        }
        if (!copyRecord(victim_[k])) return false;
    }
    if (!eraseSector(victim)) return false;
    lost_ += dropped;
    return true;
}

bool Ring::openSector() {
    int pick = -1;
    const unsigned start = active_ >= 0 ? static_cast<unsigned>(active_) + 1 : 0;
    for (unsigned k = 0; k < n_ && pick < 0; ++k)
        if (!s_[(start + k) % n_].used) pick = static_cast<int>((start + k) % n_);
    if (pick < 0) return false;
    uint32_t most = 0;
    for (unsigned i = 0; i < n_; ++i)
        if (s_[i].erasesKnown && s_[i].erases > most) most = s_[i].erases;
    Sector& s = s_[pick];
    const uint32_t erases = (s.erasesKnown ? s.erases : most) + 1;
    if (!flash_.erase(static_cast<unsigned>(pick))) return false;
    s.erases = erases;
    s.erasesKnown = true;
    put32(scratch_, Magic);
    put32(scratch_ + 4, nextSeq_);
    put32(scratch_ + 8, erases);
    put32(scratch_ + 12, crc32(0, scratch_, 12));
    if (!flash_.program(base(static_cast<unsigned>(pick)), scratch_, SectorHeader)) return false;
    s.used = true;
    s.sealed = false;
    s.seq = nextSeq_++;
    s.erases = erases;
    s.end = SectorHeader;
    s.live = 0;
    order_[used_++] = static_cast<unsigned>(pick);
    active_ = pick;
    return true;
}

bool Ring::eraseSector(unsigned sector) {
    if (!flash_.erase(sector)) return false;
    Sector& s = s_[sector];
    s.used = false;
    s.sealed = false;
    s.end = 0;
    s.live = 0;
    unsigned k = 0;
    while (k < used_ && order_[k] != sector) ++k;
    if (k == used_) return true;
    for (; k + 1 < used_; ++k) order_[k] = order_[k + 1];
    --used_;
    return true;
}

bool Ring::writeRecord(uint8_t type, const uint8_t* head, uint32_t headSize, const uint8_t* body,
                       uint32_t bodySize, RecordRef* out) {
    Sector& s = s_[active_];
    const uint32_t size = headSize + bodySize;
    const uint32_t pos = s.end;
    const uint32_t at = base(static_cast<unsigned>(active_)) + pos;
    const uint32_t serial = nextSerial_++;
    put16(scratch_, size);
    scratch_[2] = type;
    scratch_[3] = check(size, type);
    put32(scratch_ + 4, serial);
    uint32_t crc = crc32(0, scratch_, 8);
    if (headSize) crc = crc32(crc, head, headSize);
    if (bodySize) crc = crc32(crc, body, bodySize);
    put32(scratch_ + 8, crc);
    // The space is taken before writing: after a failed write nothing more goes into
    // this sector (sealed), so the next mount meets the record (or its cut header) last.
    s.end = pos + recordSize(size);
    if (!flash_.program(at + 4, scratch_, 12)) {
        s.sealed = true;
        return false;
    }
    for (uint32_t done = 0; done < size;) {
        const uint32_t n = size - done < ScratchSize ? size - done : ScratchSize;
        const uint32_t words = (n + 3) & ~3u;
        for (uint32_t i = 0; i < n;) { // bytes done+i.. from head, then from body
            const uint32_t from = done + i;
            const uint32_t take = from < headSize ? (headSize - from < n - i ? headSize - from : n - i)
                                                  : n - i;
            memcpy(scratch_ + i, from < headSize ? head + from : body + (from - headSize), take);
            i += take;
        }
        memset(scratch_ + n, 0xff, words - n);
        if (!flash_.program(at + RecordHeader + done, scratch_, words)) {
            s.sealed = true;
            return false;
        }
        done += n;
    }
    s.live += recordSize(size);
    if (out) {
        out->sector = static_cast<uint8_t>(active_);
        out->type = type;
        out->offset = static_cast<uint16_t>(pos);
        out->size = static_cast<uint16_t>(size);
        out->serial = serial;
    }
    return true;
}

// Header words from 4 on and the payload, through the scratch buffer; the state word of
// the copy stays unwritten (live).
bool Ring::copyRecord(const RecordRef& r) {
    Sector& s = s_[active_];
    const uint32_t size = recordSize(r.size);
    const uint32_t from = base(r.sector) + r.offset, to = base(static_cast<unsigned>(active_)) + s.end;
    s.end += size;
    for (uint32_t done = 4; done < size;) {
        const uint32_t n = size - done < ScratchSize ? size - done : ScratchSize;
        if (!flash_.read(from + done, scratch_, n) || !flash_.program(to + done, scratch_, n)) {
            s.sealed = true;
            return false;
        }
        done += n;
    }
    s.live += size;
    return true;
}

bool Ring::find(uint8_t type, const uint8_t* key, RecordRef& out) {
    out = RecordRef();
    const unsigned length = keyLength(type);
    if (!mounted_ || !length || !key) return false;
    bool found = false;
    each(type, [&](const RecordRef& r) {
        uint8_t k[18];
        if (r.size < length || !read(r, 0, k, length) || memcmp(k, key, length)) return true;
        out = r;
        found = true;
        return false;
    });
    return found;
}

bool Ring::read(const RecordRef& r, uint32_t offset, void* out, uint32_t size) {
    if (!r || r.sector >= n_ || offset > r.size || size > r.size - offset) return false;
    return flash_.read(base(r.sector) + r.offset + RecordHeader + offset, out, size);
}

bool Ring::kill(const RecordRef& r, uint32_t reason) {
    if (!r || r.sector >= n_ || reason == Live) return false;
    uint8_t state[4];
    if (!flash_.read(base(r.sector) + r.offset, state, 4)) return false;
    if (le32(state) != Live) return true;
    if (!programWord(base(r.sector) + r.offset, reason)) return false;
    Sector& s = s_[r.sector];
    const uint32_t size = recordSize(r.size);
    s.live = s.live > size ? s.live - size : 0;
    return true;
}

RingStats Ring::stats() {
    RingStats st;
    st.sectors = n_;
    st.used = used_;
    st.free = n_ - used_;
    st.lost = lost_;
    bool first = true;
    for (unsigned k = 0; k < used_; ++k) {
        const Sector& s = s_[order_[k]];
        st.liveBytes += s.live;
        if (first || s.erases < st.erasesMin) st.erasesMin = s.erases;
        if (first || s.erases > st.erasesMax) st.erasesMax = s.erases;
        first = false;
    }
    Cursor c;
    RecordRef r;
    while (next(c, r)) ++st.records;
    return st;
}
}
