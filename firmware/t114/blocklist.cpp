#include "blocklist.h"
#include <string.h>

namespace reticulim {
Result Blocklist::add(const uint8_t hash[16], uint32_t now) {
    if (!ring_.ready()) return Result::Io;
    if (!hash) return Result::Invalid;
    if (contains(hash)) return Result::Duplicate;
    if (count() >= BlockMax) return Result::Full;
    uint8_t record[20];
    memcpy(record, hash, 16);
    for (unsigned i = 0; i < 4; ++i) record[16 + i] = static_cast<uint8_t>(now >> (8 * i));
    return ring_.replace(ring::Block, record, sizeof(record)) ? Result::Stored : Result::Io;
}

Result Blocklist::remove(const uint8_t hash[16]) {
    if (!ring_.ready()) return Result::Io;
    RecordRef r;
    if (!hash || !ring_.find(ring::Block, hash, r)) return Result::Missing;
    return ring_.kill(r) ? Result::Forgotten : Result::Io;
}

bool Blocklist::contains(const uint8_t hash[16]) {
    RecordRef r;
    return hash && ring_.ready() && ring_.find(ring::Block, hash, r);
}

unsigned Blocklist::count() {
    unsigned n = 0;
    ring_.each(ring::Block, [&](const RecordRef&) {
        ++n;
        return true;
    });
    return n;
}

unsigned Blocklist::list(unsigned skip, uint8_t (*hashes)[16], unsigned max) {
    unsigned seen = 0, k = 0;
    ring_.each(ring::Block, [&](const RecordRef& r) {
        if (seen++ < skip) return true;
        if (k >= max) return false;
        if (r.size >= 16 && ring_.read(r, 0, hashes[k], 16)) ++k;
        return true;
    });
    return k;
}
}
