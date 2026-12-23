#include "nor.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
using namespace reticulim;

bool fixture(uint8_t* key) {
    for (unsigned i = 0; i < 64; ++i) key[i] = i;
    return true;
}
bool neverGenerate(uint8_t*) { assert(false && "regenerated identity"); return false; }
uint8_t first[16] = {1}, second[16] = {2}, dest[16] = {3};
uint8_t body[] = {0, 0xff, 0x42};

void checkFirst(Store& s) {
    uint8_t key[64];
    fixture(key);
    assert(s.ready() && !memcmp(key, s.privateKey(), sizeof(key)));
    auto m = s.find(first);
    assert(m && !memcmp(m->destination, dest, 16) && m->size == sizeof(body));
    assert(!memcmp(m->body, body, sizeof(body)));
}

void restart(const std::string& mode, const char* path) {
    Nor flash;
    Store s(flash);
    if (mode == "save") {
        assert(s.open(fixture));
        assert(s.put(first, dest, body, sizeof(body)) == Result::Stored);
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(flash.image.data()), flash.image.size());
        out.close();
        assert(out);
    } else {
        assert(mode == "restore");
        std::ifstream in(path, std::ios::binary);
        in.read(reinterpret_cast<char*>(flash.image.data()), flash.image.size());
        assert(in && in.peek() == EOF);
        assert(s.open(neverGenerate));
        checkFirst(s);
        assert(s.next() == s.find(first));
        assert(s.put(first, dest, body, sizeof(body)) == Result::Duplicate);
        assert(flash.writes == 0);
    }
}

void powerCuts(const Nor& baseline) {
    unsigned cut = 0;
    for (;; ++cut) {
        Nor flash = baseline;
        Store s(flash);
        assert(s.open(neverGenerate));
        flash.budget = cut;
        auto result = s.put(second, dest, body, sizeof(body));
        Store after(flash);
        assert(after.open(neverGenerate));
        checkFirst(after);
        assert(after.next() == after.find(first));
        flash.budget = -1;
        if (result == Result::Stored) {
            assert(after.put(second, dest, body, sizeof(body)) == Result::Duplicate);
            break;
        }
        assert(result == Result::Io && !s.ready() && !after.find(second));
        assert(after.put(second, dest, body, sizeof(body)) == Result::Stored);
    }
    printf("OK: %u interrupted updates, plus lost reply after commit\n", cut);
}

void interruptedProvisioning() {
    unsigned cut = 0;
    for (;; ++cut) {
        Nor flash;
        flash.budget = cut;
        Store s(flash);
        bool completed = s.open(fixture);
        flash.budget = -1;
        Store restored(flash);
        assert(restored.open(completed ? neverGenerate : fixture));
        assert(!restored.next());
        if (completed) break;
    }
    printf("OK: %u interrupted first-boot operations\n", cut);
    Nor foreign;
    foreign.image[4] = 0;
    Store blocked(foreign);
    assert(!blocked.open(neverGenerate) && !foreign.writes);
}

int main(int argc, char** argv) {
    if (argc == 3) { restart(argv[1], argv[2]); return 0; }
    interruptedProvisioning();
    Nor flash;
    Store s(flash);
    assert(s.open(fixture));
    assert(s.put(first, dest, body, sizeof(body)) == Result::Stored);
    checkFirst(s);
    powerCuts(flash);

    Nor corrupt = flash;
    corrupt.image[PageSize] ^= 1;   // latest snapshot CRC
    Store recovered(corrupt);
    assert(recovered.open(neverGenerate) && !recovered.next());
    corrupt.image[0] ^= 1;
    assert(!recovered.open(neverGenerate));
    assert(recovered.put(first, dest, body, sizeof(body)) == Result::Io);

    int unchanged = flash.writes;
    assert(s.put(first, dest, body, 1) == Result::Conflict);
    assert(s.put(first, first, body, sizeof(body)) == Result::Conflict);
    assert(s.put(first, dest, body, 0) == Result::Invalid);
    assert(s.put(first, dest, body, MaxBody + 1) == Result::Invalid);
    assert(s.forget(first) == Result::Pending);
    assert(flash.writes == unchanged);
    uint8_t bulk[MaxBody] = {};
    for (unsigned i = 2; i <= Capacity; ++i) {
        uint8_t id[16] = {static_cast<uint8_t>(i)};
        assert(s.put(id, dest, bulk, sizeof(bulk)) == Result::Stored);
    }
    uint8_t more[16] = {100};
    assert(s.put(more, dest, body, sizeof(body)) == Result::Full);
    assert(s.put(first, dest, body, sizeof(body)) == Result::Duplicate);
    assert(s.cancel(first) == Result::Cancelled);
    Store reloaded(flash);
    assert(reloaded.open(neverGenerate));
    assert(reloaded.next() == reloaded.find(second));
    assert(reloaded.put(first, dest, body, sizeof(body)) == Result::Cancelled);
    assert(reloaded.forget(first) == Result::Forgotten);
    assert(reloaded.open(neverGenerate) && !reloaded.find(first));
    assert(reloaded.put(more, dest, body, sizeof(body)) == Result::Stored);
    puts("OK: FIFO, capacity, binary content, conflicts, cancellation, recovery and reclamation");

    // Inbox use: count() and remove() of a record in any state, kept across a reopen.
    assert(reloaded.count() == Capacity);
    assert(reloaded.remove(second) == Result::Forgotten && reloaded.count() == Capacity - 1);
    assert(reloaded.remove(second) == Result::Missing);
    uint8_t third[16] = {3};
    assert(reloaded.next() == reloaded.find(third));
    Store again(flash);
    assert(again.open(neverGenerate) && again.count() == Capacity - 1 && !again.find(second));
    assert(again.next() == again.find(third));
    puts("OK: inbox use (count, remove in one commit)");

    // Sending (step 3c): delivered records leave next()/pending(), stay for GET, can be
    // forgotten, cannot be cancelled; the flag survives a reopen.
    Nor out;
    Store q(out);
    assert(q.open(fixture));
    uint8_t a[16] = {0xa}, b[16] = {0xb}, c[16] = {0xc};
    assert(q.put(a, dest, body, sizeof(body)) == Result::Stored);
    assert(q.put(b, dest, body, sizeof(body)) == Result::Stored);
    assert(q.put(c, dest, body, sizeof(body)) == Result::Stored);
    assert(q.pending(0) == q.find(a) && q.pending(1) == q.find(b) && q.pending(2) == q.find(c) && !q.pending(3));
    assert(q.markDelivered(a) == Result::Delivered && q.find(a)->delivered);
    assert(q.next() == q.find(b) && q.pending(1) == q.find(c) && !q.pending(2));
    int before = out.writes;
    assert(q.markDelivered(a) == Result::Delivered && out.writes == before); // no second write
    assert(q.cancel(a) == Result::Delivered);
    assert(q.put(a, dest, body, sizeof(body)) == Result::Delivered);
    assert(q.cancel(b) == Result::Cancelled && q.markDelivered(b) == Result::Delivered); // arrived anyway
    assert(q.next() == q.find(c));
    uint8_t none[16] = {0xd};
    assert(q.markDelivered(none) == Result::Missing);
    Store q2(out);
    assert(q2.open(neverGenerate) && q2.find(a)->delivered && q2.find(b)->delivered && !q2.find(c)->delivered);
    assert(q2.forget(a) == Result::Forgotten && q2.forget(c) == Result::Pending && q2.count() == 2);
    puts("OK: delivery state (pending order, mark delivered, cancel/put/forget rules, reopen)");

    // A full queue (14 Dec 2026): the oldest finished record makes room, in one commit;
    // Full only when every record is still to be sent.
    Nor fullFlash;
    Store f(fullFlash);
    assert(f.open(fixture));
    for (unsigned i = 0; i < Capacity; ++i) {
        uint8_t id[16] = {0x40, static_cast<uint8_t>(i)};
        assert(f.put(id, dest, body, sizeof(body)) == Result::Stored);
    }
    uint8_t extra[16] = {0x41};
    assert(f.put(extra, dest, body, sizeof(body)) == Result::Full);
    uint8_t r3[16] = {0x40, 3}, r5[16] = {0x40, 5}, r9[16] = {0x40, 9}, r0[16] = {0x40, 0};
    assert(f.cancel(r5) == Result::Cancelled && f.markDelivered(r9) == Result::Delivered);
    assert(f.markDelivered(r3) == Result::Delivered);
    int writes = fullFlash.writes;
    assert(f.put(extra, dest, body, sizeof(body), MessageLocation) == Result::Stored);
    assert(fullFlash.writes == writes + int(PageSize / 64 + PageSize / 4)); // one page program
    assert(f.count() == Capacity && !f.find(r3) && f.find(r5) && f.find(r9)); // oldest finished: 3
    assert(f.find(extra)->kind == MessageLocation && f.pending(13) == f.find(extra) && !f.pending(14)); // appended last
    uint8_t extra2[16] = {0x42}, extra3[16] = {0x43}, extra4[16] = {0x44};
    assert(f.put(extra2, dest, body, sizeof(body)) == Result::Stored && !f.find(r5)); // then 5 (cancelled)
    assert(f.put(extra3, dest, body, sizeof(body)) == Result::Stored && !f.find(r9)); // then 9
    assert(f.put(extra4, dest, body, sizeof(body)) == Result::Full && f.find(r0));   // no finished left
    assert(f.pending(0) == f.find(r0));                           // order of the rest kept
    Store f2(fullFlash);
    assert(f2.open(neverGenerate) && f2.count() == Capacity && f2.find(extra3) && !f2.find(r3));
    puts("OK: full queue reuses the oldest delivered or cancelled record");
}
