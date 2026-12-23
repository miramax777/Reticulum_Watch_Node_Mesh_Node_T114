// Host test of the ring log (t114/ring.cpp) on the NOR model (host/ring_nor.h):
// 1. basics: sizes, find, read, kill, remount;
// 2. long random runs against a model: content after every operation, messages dropped
//    only when the ring is nearly full of live data, contacts never, wear spread;
// 3. power cuts at (nearly) every step of a run with compactions: after the cut the
//    remounted ring holds what was there before or after the cut operation, nothing else,
//    no duplicates; the operation can be repeated and the ring goes on working.
// The model also asserts the nRF52840 rule of at most two writes per word between erases.
#include "../t114/ring.h"
#include "ring_nor.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <vector>

using namespace reticulim;
using Key = std::array<uint8_t, 16>;
using Bytes = std::vector<uint8_t>;

#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

namespace {
struct Content {
    std::map<Key, Bytes> messages, contacts;
};

Key keyOf(const Bytes& p) {
    Key k;
    memcpy(k.data(), p.data(), k.size());
    return k;
}

bool content(Ring& ring, Content& out) {
    out = Content();
    bool ok = true;
    for (uint8_t type : {ring::Message, ring::Contact}) {
        auto& map = type == ring::Message ? out.messages : out.contacts;
        ring.each(type, [&](const RecordRef& r) {
            Bytes b(r.size);
            if (!ring.read(r, 0, b.data(), r.size)) {
                ok = false;
                return false;
            }
            const Key k = keyOf(b);
            if (map.count(k)) {
                fprintf(stderr, "duplicate record of type %u\n", type);
                ok = false;
                return false;
            }
            map[k] = b;
            return true;
        });
    }
    return ok;
}

enum Kind { Put, Delete, Contact };
struct Op {
    Kind kind;
    Bytes payload; // Put, Contact (key = first 16 bytes)
    Key key;       // Delete
};

// The layer above the ring as the firmware will use it: no duplicate message, delete by
// id, contact update = replace (append the new one, then mark the old one moved).
bool apply(Ring& ring, const Op& op) {
    RecordRef r;
    switch (op.kind) {
    case Put:
        if (ring.find(ring::Message, op.payload.data(), r)) return true;
        return ring.append(ring::Message, op.payload.data(), static_cast<uint32_t>(op.payload.size()));
    case Delete:
        if (!ring.find(ring::Message, op.key.data(), r)) return true;
        return ring.kill(r);
    case Contact:
        return ring.replace(ring::Contact, op.payload.data(), static_cast<uint32_t>(op.payload.size()));
    }
    return false;
}

void model(Content& c, const Op& op) {
    switch (op.kind) {
    case Put:
        if (!c.messages.count(keyOf(op.payload))) c.messages[keyOf(op.payload)] = op.payload;
        break;
    case Delete: c.messages.erase(op.key); break;
    case Contact: c.contacts[keyOf(op.payload)] = op.payload; break;
    }
}

struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed * 2654435761u + 1) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<uint32_t>(s >> 11);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

Bytes payload(Random& rnd, uint32_t size, const Key* key = nullptr) {
    Bytes b(size);
    for (auto& x : b) x = static_cast<uint8_t>(rnd.next());
    if (key) memcpy(b.data(), key->data(), key->size());
    return b;
}

// Puts (mostly short, some long), deletes of existing messages (any of them, or the
// oldest as when they are read in order), updates of 20 contacts.
std::vector<Op> generate(Random& rnd, unsigned count, uint32_t shortMax, unsigned longPercent,
                         bool inOrder = false) {
    std::vector<Op> ops;
    std::vector<Key> live;
    std::vector<Key> contacts(20);
    for (auto& k : contacts) {
        Bytes b = payload(rnd, 16);
        k = keyOf(b);
    }
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t pick = rnd.below(100);
        Op op;
        if (pick < 55 || live.empty()) {
            const bool big = rnd.below(100) < longPercent;
            const uint32_t size = big ? 1000 + rnd.below(ring::MaxPayload - 1000 + 1) : 16 + rnd.below(shortMax - 16 + 1);
            op.kind = Put;
            op.payload = payload(rnd, size);
            live.push_back(keyOf(op.payload));
        } else if (pick < 90) {
            const uint32_t at = inOrder ? 0 : rnd.below(static_cast<uint32_t>(live.size()));
            op.kind = Delete;
            op.key = live[at];
            live.erase(live.begin() + at);
        } else {
            op.kind = Contact;
            op.payload = payload(rnd, 100 + rnd.below(60), &contacts[rnd.below(20)]);
        }
        ops.push_back(op);
    }
    return ops;
}

void basics() {
    RingNor nor(13);
    std::unique_ptr<Ring> ring(new Ring(nor));
    CHECK(ring->mount());
    Content c;
    CHECK(content(*ring, c) && c.messages.empty() && c.contacts.empty());
    Random rnd(1);
    std::vector<Bytes> stored;
    for (uint32_t size : {16u, 17u, 18u, 19u, 20u, 100u, 4063u, ring::MaxPayload}) {
        stored.push_back(payload(rnd, size));
        RecordRef r;
        CHECK(ring->append(ring::Message, stored.back().data(), size, &r));
        CHECK(r && r.size == size && r.type == ring::Message);
    }
    Bytes big = payload(rnd, ring::MaxPayload + 1);
    CHECK(!ring->append(ring::Message, big.data(), ring::MaxPayload + 1));
    CHECK(!ring->append(ring::Message, big.data(), 0));
    CHECK(!ring->append(0, big.data(), 10) && !ring->append(0xff, big.data(), 10));
    CHECK(ring->append(9, big.data(), 1)); // an unkeyed type of one byte
    for (int pass = 0; pass < 2; ++pass) {
        CHECK(content(*ring, c) && c.messages.size() == stored.size());
        for (const Bytes& b : stored) CHECK(c.messages[keyOf(b)] == b);
        RecordRef r;
        CHECK(ring->find(ring::Message, stored[5].data(), r));
        uint8_t part[10];
        CHECK(ring->read(r, 90, part, 10) && !memcmp(part, stored[5].data() + 90, 10));
        CHECK(!ring->read(r, 91, part, 10) && !ring->read(r, 101, part, 0));
        ring.reset(new Ring(nor));
        CHECK(ring->mount());
    }
    RecordRef r;
    CHECK(ring->find(ring::Message, stored[2].data(), r));
    CHECK(ring->kill(r));
    const std::vector<uint8_t> writes = nor.writes;
    CHECK(ring->kill(r)); // already dead: no write
    CHECK(nor.writes == writes);
    CHECK(!ring->find(ring::Message, stored[2].data(), r));
    ring.reset(new Ring(nor));
    CHECK(ring->mount() && !ring->find(ring::Message, stored[2].data(), r));
    CHECK(ring->find(ring::Message, stored[3].data(), r));
    const RingStats st = ring->stats();
    CHECK(st.sectors == 13 && st.records == stored.size() && st.lost == 0);
    printf("OK: ring basics (sizes 16..%u, limits, find, read, kill, remount)\n", ring::MaxPayload);
}

void randomRun(unsigned sectors, unsigned count, uint64_t seed, uint32_t shortMax, unsigned longPercent,
               bool inOrder = false) {
    RingNor nor(sectors);
    std::unique_ptr<Ring> ring(new Ring(nor));
    CHECK(ring->mount());
    Random rnd(seed);
    const std::vector<Op> ops = generate(rnd, count, shortMax, longPercent, inOrder);
    Content expect;
    uint64_t written = 0;
    uint64_t lost = 0, drops = 0;
    double fullest = 1.0; // least live share of the usable space seen when a message was dropped
    for (size_t i = 0; i < ops.size(); ++i) {
        const RingStats before = ring->stats();
        const uint32_t lostBefore = ring->lost();
        CHECK(apply(*ring, ops[i]));
        if (ops[i].kind != Delete && !(ops[i].kind == Put && expect.messages.count(keyOf(ops[i].payload))))
            written += ring::recordSize(static_cast<uint32_t>(ops[i].payload.size()));
        model(expect, ops[i]);
        Content got;
        CHECK(content(*ring, got));
        const uint32_t dropped = ring->lost() - lostBefore;
        unsigned missing = 0;
        for (const auto& kv : expect.messages) missing += !got.messages.count(kv.first);
        CHECK(missing == dropped);
        for (const auto& kv : got.messages) CHECK(expect.messages.count(kv.first) && expect.messages[kv.first] == kv.second);
        CHECK(got.contacts == expect.contacts);
        if (dropped) {
            expect.messages = got.messages;
            lost += dropped;
            ++drops;
            const uint32_t need = ring::recordSize(static_cast<uint32_t>(ops[i].payload.size()));
            const double share = double(before.liveBytes + need) / double((sectors - 1) * ring::Capacity);
            if (share < fullest) fullest = share;
        }
        if (i % 997 == 996) {
            ring.reset(new Ring(nor));
            CHECK(ring->mount());
            CHECK(content(*ring, got) && got.messages == expect.messages && got.contacts == expect.contacts);
        }
    }
    uint32_t lo = ~0u, hi = 0;
    for (uint32_t e : nor.erases) {
        lo = e < lo ? e : lo;
        hi = e > hi ? e : hi;
    }
    CHECK(hi - lo <= 2); // the head moves round the ring: even wear
    // Messages go only when live data fills most of the ring (plus the new record).
    CHECK(!drops || fullest > (sectors >= 8 ? 0.75 : 0.45));
    uint64_t erased = 0;
    for (uint32_t e : nor.erases) erased += e;
    // erased sectors per sector's worth of new records (1 = no copying at all)
    const double amplification = double(erased) * ring::Capacity / double(written ? written : 1);
    printf("OK: ring random run: %u sectors, %u ops (short <= %u B, %u%% long, %s deletes), %llu lost in %llu "
           "drops (live share then >= %.2f), erases %u..%u, %.1f erases per sector written\n",
           sectors, count, shortMax, longPercent, inOrder ? "in-order" : "random", (unsigned long long) lost,
           (unsigned long long) drops, drops ? fullest : 0.0, lo, hi, amplification);
}

bool within(const Content& got, const Content& before, const Content& after) {
    auto check = [](const std::map<Key, Bytes>& g, const std::map<Key, Bytes>& b, const std::map<Key, Bytes>& a) {
        for (const auto& kv : g) {
            const auto x = b.find(kv.first), y = a.find(kv.first);
            if (!((x != b.end() && x->second == kv.second) || (y != a.end() && y->second == kv.second))) return false;
        }
        for (const auto& kv : b) {
            const auto y = a.find(kv.first);
            if (y != a.end() && y->second == kv.second) {
                const auto z = g.find(kv.first);
                if (z == g.end() || z->second != kv.second) return false;
            }
        }
        return true;
    };
    return check(got.messages, before.messages, after.messages) && check(got.contacts, before.contacts, after.contacts);
}

void powerCuts(unsigned sectors, unsigned count, uint64_t seed, uint32_t shortMax, unsigned longPercent,
               unsigned stride) {
    struct Point {
        std::vector<uint8_t> image, writes;
        Content before, after;
        uint64_t start = 0, end = 0;
        std::vector<uint64_t> erases;
    };
    Random rnd(seed);
    const std::vector<Op> ops = generate(rnd, count, shortMax, longPercent);
    RingNor ref(sectors);
    std::vector<Point> points;
    for (const Op& op : ops) {
        Point p;
        p.image = ref.image;
        p.writes = ref.writes;
        Ring ring(ref);
        CHECK(ring.mount());
        CHECK(content(ring, p.before));
        const size_t e0 = ref.eraseSteps.size();
        p.start = ref.steps;
        CHECK(apply(ring, op));
        p.end = ref.steps;
        p.erases.assign(ref.eraseSteps.begin() + static_cast<long>(e0), ref.eraseSteps.end());
        Ring after(ref);
        CHECK(after.mount());
        CHECK(content(after, p.after));
        points.push_back(p);
    }
    uint64_t cuts = 0, compactionCuts = 0;
    Random fresh(seed + 99);
    for (size_t i = 0; i < ops.size(); ++i) {
        const Point& p = points[i];
        std::vector<uint64_t> at;
        for (uint64_t k = p.start + (i % stride); k < p.end; k += stride) at.push_back(k);
        if (p.end > p.start) {
            at.push_back(p.start);
            at.push_back(p.end - 1);
        }
        for (uint64_t e : p.erases)
            for (uint64_t k : {e, e + 1, e + 2})
                if (k < p.end) at.push_back(k);
        for (uint64_t k : at) {
            RingNor nor(sectors);
            nor.image = p.image;
            nor.writes = p.writes;
            nor.seed = static_cast<uint32_t>(k * 7 + 3);
            {
                Ring ring(nor);
                CHECK(ring.mount());
                nor.steps = p.start;
                nor.budget = static_cast<long>(k - p.start);
                CHECK(!apply(ring, ops[i]) && nor.off);
            }
            nor.power();
            Ring ring(nor);
            CHECK(ring.mount());
            Content got;
            CHECK(content(ring, got));
            if (!within(got, p.before, p.after)) {
                fprintf(stderr, "op %zu cut at step %llu of [%llu, %llu)\n", i, (unsigned long long) k,
                        (unsigned long long) p.start, (unsigned long long) p.end);
                CHECK(!"content after the cut is neither before nor after");
            }
            // The operation again, a new message, and a remount.
            CHECK(apply(ring, ops[i]));
            Op more{Put, payload(fresh, 16 + fresh.below(200)), Key()};
            CHECK(apply(ring, more));
            Ring again(nor);
            CHECK(again.mount());
            Content last;
            CHECK(content(again, last) && last.messages.count(keyOf(more.payload)));
            ++cuts;
            compactionCuts += !p.erases.empty();
        }
    }
    printf("OK: ring power cuts: %u sectors, %u ops, %llu cuts (%llu in operations with erases), "
           "state before or after the cut operation every time\n",
           sectors, count, (unsigned long long) cuts, (unsigned long long) compactionCuts);
}
}

int main() {
    basics();
    randomRun(13, 30000, 1, 400, 2);  // the T114 region: 52 KB
    randomRun(13, 30000, 6, 400, 2, true); // messages read (deleted) in order
    randomRun(4, 20000, 2, 300, 0);   // small ring, constant compaction
    randomRun(4, 4000, 3, 600, 25);   // long messages up to 4064 bytes
    powerCuts(4, 400, 4, 300, 3, 5);
    powerCuts(5, 300, 5, 1200, 10, 11);
    return 0;
}
