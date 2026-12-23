#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <stdint.h>
#include "lxmf_contacts.h"
#include "store.h"

// Outgoing LXMF messages (step 3c): the queue records (PUT from the watch, SEND on the
// console) go out as OPPORTUNISTIC messages, one encrypted packet each, to recipients the
// node knows from their announce; the recipient's proof marks the record delivered.
// Shared by the firmware (rns_node.cpp) and the host test (host/rns_send.cpp); no Arduino.
namespace reticulim {
// Outbox (store.h) gives the queue records.
struct SenderTiming {
    int16_t receiptTimeoutS = 30;   // proof wait per attempt (Reticulum clock)
    uint32_t firstRetryMs = 30000;  // after a missing proof; doubled per attempt
    uint32_t maxRetryMs = 900000;   // 15 min: one try then costs ~0.04% of airtime
    // First wait between path requests for an unknown recipient, doubled up to 30 min. 30 s
    // since 11 Dec 2026 (was 2 min): a request that went unanswered (seen with Sideband
    // behind rnsd) cost two minutes; one request is 51 bytes, 0.12 s on air, so even an
    // hour without an answer costs 7 of them (0.02% of the hour).
    uint32_t pathRequestMs = 30000;
    uint32_t maxPathRequestMs = 1800000;
};

// One LXMF message (LXMessage.pack()) as one opportunistic packet to out, an OUT
// lxmf.delivery destination whose identity is known. Returns the receipt (none if the
// radio refused the packet: airtime budget or busy). *built is false when the payload did
// not fit (nothing sent). messageHash and bytes are for the log. Throws on RNS errors.
RNS::PacketReceipt lxmfSendPacket(const RNS::Identity& identity, const RNS::Destination& source,
                                  RNS::Destination& out, double timestamp, const uint8_t* content,
                                  size_t contentSize, const uint8_t* fields, size_t fieldsSize,
                                  uint8_t messageHash[16], size_t* bytes, bool* built);

class LxmfSender {
public:
    using Note = void (*)(const char* text); // one console line per event
    // seen (optional) gets every recipient that proved a message.
    LxmfSender(const RNS::Identity& identity, const RNS::Destination& source, Outbox outbox,
               Note note, SenderTiming timing = SenderTiming(), Seen seen = nullptr);
    // At most one transmission per call. clockKnown: OS::time() is real Unix time (TIME
    // from the watch); without it nothing is sent, LXMF timestamps would be wrong.
    void poll(uint32_t nowMs, bool clockKnown);
    uint32_t sent() const { return sent_; }
    uint32_t delivered() const { return delivered_; }

private:
    struct Slot {
        bool used = false;
        uint8_t id[16] = {};
        uint8_t destination[16] = {}; // for the path request after unproven tries
        double timestamp = 0;  // fixed at the first attempt: every retry has the same hash
        uint8_t tries = 0;
        uint8_t kind = 0;      // MessageKind of the record (21 Dec 2026: requests give up)
        uint32_t nextMs = 0;   // no attempt before this
        bool due = true;
        uint32_t pathMs = 0;
        bool pathAsked = false;
        uint8_t pathTries = 0;
        bool waiting = false;  // a receipt is out
        RNS::PacketReceipt receipt{RNS::Type::NONE};
        uint32_t sentMs = 0;
    };
    Slot* slotFor(const Message& m);
    void check(Slot& slot, uint32_t now);
    bool attempt(Slot& slot, const Message& m, uint32_t now);
    void say(const char* format, ...);
    uint32_t backoff(uint8_t tries) const;

    RNS::Identity identity_;
    RNS::Destination source_;
    Outbox outbox_;
    Note note_;
    SenderTiming timing_;
    Seen seen_;
    Slot slots_[Capacity];
    bool waitingForTime_ = false;
    uint32_t sent_ = 0;
    uint32_t delivered_ = 0;
};

// The GPS beacon's messages (16 Dec 2026, beacon.h): one pulse = the same telemetry for a
// list of recipients, sent one by one in RAM (never through the flash queue), without
// text and without repeats. The next recipient gets its message after the previous one's
// proof (plus gapMs) or after receiptTimeoutS: the node does not transmit while a proof may
// be on its way. A new pulse replaces one still running (the newest position wins).
struct BeaconTiming {
    int16_t receiptTimeoutS = 10;
    uint32_t gapMs = 1000;
};
constexpr unsigned BeaconRecipientsMax = 8;    // beacon.h BeaconMax
// 21 Dec 2026 (the user's choice): a telemetry request (ASKLOC, MessageFields) is tried this
// often; an answer half an hour later is of no use, and the record is cancelled.
constexpr uint8_t RequestTries = 3;
constexpr size_t BeaconTelemetryMax = 176;     // telemetry.h TelemetryMax

class BeaconSender {
public:
    using Note = LxmfSender::Note;
    BeaconSender(const RNS::Identity& identity, const RNS::Destination& source, Note note,
                 BeaconTiming timing = BeaconTiming(), Seen seen = nullptr);
    void start(const uint8_t* telemetry, size_t size, const uint8_t (*to)[16], unsigned count);
    // At most one transmission per call; clockKnown as in LxmfSender::poll.
    void poll(uint32_t nowMs, bool clockKnown);
    bool running() const { return waiting_ || next_ < count_; }
    uint32_t pulses() const { return pulses_; }
    uint32_t sent() const { return sent_; }
    uint32_t proved() const { return proved_; }
    // Of the last pulse: sent and proved so far.
    unsigned lastSent() const { return lastSent_; }
    unsigned lastProved() const { return lastProved_; }

private:
    void say(const char* format, ...);
    RNS::Identity identity_;
    RNS::Destination source_;
    Note note_;
    BeaconTiming timing_;
    Seen seen_;
    uint8_t telemetry_[BeaconTelemetryMax];
    size_t size_ = 0;
    uint8_t to_[BeaconRecipientsMax][16];
    unsigned count_ = 0, next_ = 0;
    bool waiting_ = false;
    uint8_t current_[16] = {};
    RNS::PacketReceipt receipt_{RNS::Type::NONE};
    uint32_t sentMs_ = 0, nextMs_ = 0;
    bool nextSet_ = false;
    double timestamp_ = 0;
    uint32_t pulses_ = 0, sent_ = 0, proved_ = 0;
    unsigned lastSent_ = 0, lastProved_ = 0;
};
}
