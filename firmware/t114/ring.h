#pragma once
#include <stddef.h>
#include <stdint.h>

// Persistent ring log of the node (30 Nov 2026; firmware/README.md, "Ring log"):
// variable-length records in 4 KB sectors, appended without erasing, safe against a power
// loss at any moment. The same format serves the internal flash region now (13 sectors,
// t114.ld) and the external W25Q128 later. Arduino-free; host test: host/ring_test.cpp.
//
// Sector: header (16 bytes): magic "RLG1", sequence (the newest sector has the highest),
// erase count, CRC-32 of these 12 bytes; then records. A sector without a valid header is
// free and is erased before use.
// Record: 16-byte header + payload padded to 4 bytes:
//   0  state (4)   never written by the append; later Deleted, Moved or Damaged. Any
//                  cleared bit means dead, so a state write cut by a power loss is safe.
//   4  length (2), type (1), check (1)   check = 0xA5 ^ length bytes ^ type
//   8  serial (4)  order of first arrival; a copy keeps it
//   12 CRC-32 over bytes 4..11 and the payload
// A header word of zero at 4 is an 8-byte pad: it replaces a header whose first word was
// cut by a power loss (found at mount).
// Power loss:
// - An appended record either has a valid CRC or is skipped by its length and marked
//   Damaged at the next mount.
// - A sector is erased only after its live records were copied forward. Duplicates left
//   by an interrupted copy (or contact update) are resolved at mount: the newer copy wins,
//   the older one is marked Moved.
// - Every flash word is written at most twice between erases (nRF52840 limit): record
//   words once, the state word once, a cut header word once more as a pad.
namespace reticulim {
// The flash region of the ring. Offsets are relative to its start; program() takes a
// word-aligned offset, a size in whole words and a word-aligned source in RAM, and only
// clears bits (NOR).
struct RingFlash {
    virtual unsigned sectors() const = 0;
    virtual bool read(uint32_t offset, void* out, uint32_t size) = 0;
    virtual bool program(uint32_t offset, const void* data, uint32_t size) = 0;
    virtual bool erase(unsigned sector) = 0;
};

namespace ring {
constexpr uint32_t SectorSize = 4096;
constexpr uint32_t SectorHeader = 16;
constexpr uint32_t RecordHeader = 16;
constexpr uint32_t Capacity = SectorSize - SectorHeader;  // record bytes per sector
constexpr uint32_t MaxPayload = Capacity - RecordHeader;  // 4064: one record per sector
constexpr unsigned MaxSectors = 32;
constexpr unsigned MaxPerSector = Capacity / (RecordHeader + 4);
constexpr uint32_t Magic = 0x31474c52; // "RLG1"
constexpr uint32_t Live = 0xffffffffu, Deleted = 0xffffff00u, Moved = 0xffff00ffu,
                   Damaged = 0xff00ffffu;
// Record types. Messages (and their parts) may be dropped when the ring is full of live
// data, oldest first; everything else is always copied forward.
constexpr uint8_t Message = 1, Contact = 2, Part = 3; // Part: reserved for long messages
constexpr uint8_t Config = 4; // settings records, key = first byte (kind; 1 radio, 2 name, 3 ui)
constexpr uint8_t Block = 5;  // blocked senders, key = destination hash
constexpr uint32_t recordSize(uint32_t payload) { return RecordHeader + ((payload + 3) & ~3u); }
inline bool droppable(uint8_t type) { return type == Message || type == Part; }
// Keyed records (first bytes of the payload) exist once: the id of a message, the
// destination hash of a contact, id + part number of a part.
inline unsigned keyLength(uint8_t type) {
    return type == Message || type == Contact || type == Block ? 16 : type == Part ? 18 : type == Config ? 1 : 0;
}
uint32_t crc32(uint32_t crc, const void* data, size_t size); // as zlib crc32()
}

struct RecordRef {
    uint8_t sector = 0xff, type = 0;
    uint16_t offset = 0; // of the record header within the sector
    uint16_t size = 0;   // payload bytes
    uint32_t serial = 0;
    explicit operator bool() const { return sector != 0xff; }
};

struct RingStats {
    unsigned sectors = 0, used = 0, free = 0, records = 0;
    uint32_t liveBytes = 0, lost = 0, erasesMin = 0, erasesMax = 0;
};

// Not thread-safe: the firmware holds one lock around every call.
class Ring {
public:
    explicit Ring(RingFlash& flash) : flash_(flash) {}
    // Scans the region (at least 3 sectors), resolves duplicates, finishes nothing else:
    // an interrupted compaction is completed by the next append that needs room.
    bool mount();
    bool ready() const { return mounted_; }
    // Appends one record (1..MaxPayload bytes). Makes room by compaction first: the oldest
    // sector's live records are copied forward and it is erased. Only if the ring holds
    // too little dead data to win the room back, the messages of that oldest sector are
    // dropped instead of copied (counted in lost); other records are always kept.
    bool append(uint8_t type, const uint8_t* payload, uint32_t size, RecordRef* out = nullptr);
    // The same with the payload in two pieces (fixed fields and a text), so a caller
    // needs no buffer for the whole record.
    bool append(uint8_t type, const uint8_t* head, uint32_t headSize, const uint8_t* body,
                uint32_t bodySize, RecordRef* out = nullptr);
    // Append, then mark every other live record of this type with the same key Moved (a
    // contact update). Use this rather than find + append + kill: an append may move
    // records (compaction), and a RecordRef taken before it is then stale.
    bool replace(uint8_t type, const uint8_t* payload, uint32_t size, RecordRef* out = nullptr);
    // The live record of a keyed type with this key (keyLength bytes). A RecordRef stays
    // valid until the next append or replace.
    bool find(uint8_t type, const uint8_t* key, RecordRef& out);
    bool read(const RecordRef& r, uint32_t offset, void* out, uint32_t size);
    // Marks a live record dead (true if it already was).
    bool kill(const RecordRef& r, uint32_t reason = ring::Deleted);
    // Live records of one type in log order; fn(const RecordRef&) returns false to stop.
    template <class F> void each(uint8_t type, F fn) {
        Cursor c;
        RecordRef r;
        while (next(c, r))
            if (r.type == type && !fn(r)) return;
    }
    RingStats stats();
    uint32_t lost() const { return lost_; }

private:
    struct Sector {
        bool used = false, sealed = false, erasesKnown = false;
        uint32_t seq = 0, erases = 0;
        uint32_t end = 0;  // after the last record (appends go here unless sealed)
        uint32_t live = 0; // bytes of live records
    };
    struct Cursor {
        unsigned order = 0;
        uint32_t offset = ring::SectorHeader;
    };
    static constexpr uint32_t ScratchSize = 256;
    uint32_t base(unsigned sector) const { return sector * ring::SectorSize; }
    bool next(Cursor& c, RecordRef& r);
    bool scan(unsigned sector, bool newest);
    bool tailBlank(unsigned sector, uint32_t from, bool& blank);
    bool dedup();
    uint32_t roomActive() const;
    bool ensureRoom(uint32_t need);
    bool compact(bool dropping);
    bool openSector();
    bool eraseSector(unsigned sector);
    bool writeRecord(uint8_t type, const uint8_t* head, uint32_t headSize, const uint8_t* body,
                     uint32_t bodySize, RecordRef* out);
    bool copyRecord(const RecordRef& r);
    bool programWord(uint32_t offset, uint32_t value);

    RingFlash& flash_;
    Sector s_[ring::MaxSectors];
    unsigned order_[ring::MaxSectors] = {}; // used sectors, oldest first
    unsigned n_ = 0, used_ = 0;
    int active_ = -1;
    bool mounted_ = false;
    uint32_t nextSeq_ = 1, nextSerial_ = 1, lost_ = 0;
    // Static storage, not task stacks (compaction may run in the 4 KB loop task).
    RecordRef victim_[ring::MaxPerSector];
    bool drop_[ring::MaxPerSector] = {};
    alignas(4) uint8_t scratch_[ScratchSize] = {};
};
}
