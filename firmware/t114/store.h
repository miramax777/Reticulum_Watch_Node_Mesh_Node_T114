#pragma once
#include <stddef.h>
#include <stdint.h>

namespace reticulim {
constexpr unsigned PageSize = 4096, Capacity = 16, MaxBody = 192;
struct Message {
    uint8_t id[16], destination[16];
    // delivered (step 3c): the recipient proved an LXMF message with this body. It was a
    // reserved zero byte before, so older snapshots read as "not delivered".
    // kind (13 Dec 2026, the reserved byte before, so older records read as text):
    // MessageText: body is the UTF-8 text; MessageLocation: body is a Position
    // (telemetry.h, PositionSize bytes) followed by an optional text, sent with the
    // position as Sideband telemetry (SENDLOC).
    uint8_t size, cancelled, delivered, kind, body[MaxBody];
};
// MessageTelemetry (15 Dec 2026): body = length byte, Sideband telemetry made at SENDLOC
// time (telemetry.h), then the text: sent as it is in FIELD_TELEMETRY.
// MessageFields (20 Dec 2026): body = an LXMF fields map as it is (ASKLOC: a telemetry
// request, telemetry.h), no text.
enum MessageKind : uint8_t { MessageText = 0, MessageLocation = 1, MessageTelemetry = 2, MessageFields = 3 };
struct Snapshot {
    uint32_t crc, format, generation, count;
    uint8_t privateKey[64];
    Message messages[Capacity];
};
static_assert(sizeof(Message) == 228 && offsetof(Snapshot, messages) == 80,
              "flash format v1 layout");
static_assert(sizeof(Snapshot) < PageSize - 4, "snapshot overlaps commit word");

struct Flash {
    virtual const uint8_t* page(unsigned bank) const = 0;
    // Erase the whole page, then program all of it in ascending address order.
    // This matches the SoftDevice-safe path of the Heltec BSP (page cache flush),
    // so the commit word at the end of the page is always programmed last.
    virtual bool program(unsigned bank, const uint8_t* image) = 0;
};
using Generate = bool (*)(uint8_t key[64]);

enum class Result { Stored, Duplicate, Conflict, Full, Invalid, Cancelled,
                    Forgotten, Pending, Missing, Io, Delivered };
const char* describe(Result result);

// Received messages: inbox.h (the ring log since 30 Nov 2026; before that a second Store).

// The outgoing queue as the RNS task sees it (step 3c, lxmf_send.cpp): node.cpp serves it
// from the queue Store under its lock.
struct Outbox {
    bool (*pending)(unsigned index, Message& out); // copy of the index-th record to send
    Result (*delivered)(const uint8_t id[16]);
    // 21 Dec 2026 (optional): a record the sender gave up on (a telemetry request without an
    // answer after RequestTries): the queue cancels it.
    Result (*expired)(const uint8_t id[16]); // Outbox{pending, delivered} leaves it null
};

class Store {
public:
    explicit Store(Flash& flash) : flash_(flash) {}
    bool open(Generate generate);
    bool ready() const { return active_ >= 0; }
    const uint8_t* privateKey() const { return ready() ? state_.privateKey : nullptr; }
    const Message* find(const uint8_t id[16]) const;
    // Oldest record still to be sent: neither cancelled nor delivered.
    const Message* next() const;
    // index-th such record (0 = next()), for the sender (step 3c).
    const Message* pending(unsigned index) const;
    // The recipient proved delivery: Delivered (also if it already was), Missing, Io.
    // A cancelled record is marked too: the message did arrive.
    Result markDelivered(const uint8_t id[16]);
    // A full queue drops its oldest delivered or cancelled record for the new one (GET on
    // that id then answers ERR UNKNOWN_ID); Full only with Capacity records still to send.
    Result put(const uint8_t id[16], const uint8_t dest[16], const uint8_t* body, size_t size,
               uint8_t kind = MessageText);
    Result cancel(const uint8_t id[16]);
    Result forget(const uint8_t id[16]);
    // Inbox use (step 3c): drop a record whatever its state, in one commit.
    Result remove(const uint8_t id[16]);
    unsigned count() const { return ready() ? state_.count : 0; }
private:
    bool commit(unsigned bank);
    Flash& flash_;
    Snapshot state_{};
    uint8_t image_[PageSize]; // page being programmed; static storage, not the task stack
    int active_ = -1;
};
}
