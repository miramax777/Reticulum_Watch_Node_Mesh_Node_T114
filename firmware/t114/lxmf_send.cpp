#include "lxmf_send.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <exception>
#include "lxmf_message.h"
#include "telemetry.h"

namespace reticulim {
namespace {
bool before(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) < 0; }

void hex(char* out, const uint8_t* bytes, size_t size) {
    static const char alphabet[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        out[2 * i] = alphabet[bytes[i] >> 4];
        out[2 * i + 1] = alphabet[bytes[i] & 15];
    }
    out[2 * size] = 0;
}
}

RNS::PacketReceipt lxmfSendPacket(const RNS::Identity& identity, const RNS::Destination& source,
                                  RNS::Destination& out, double timestamp, const uint8_t* content,
                                  size_t contentSize, const uint8_t* fields, size_t fieldsSize,
                                  uint8_t messageHash[16], size_t* bytes, bool* built) {
    if (built) *built = false;
    uint8_t payload[MaxBody + TelemetryMax + 32];
    const size_t n = lxmfPayload(timestamp, content, contentSize, payload, sizeof(payload), fields, fieldsSize);
    if (!n) return {RNS::Type::NONE};
    // LXMessage.pack(): hash over destination | source | payload, signature over the
    // same plus the hash; the packet leaves out the destination hash.
    const RNS::Bytes body(payload, n);
    const RNS::Bytes hashed = out.hash() + source.hash() + body;
    const RNS::Bytes hash = RNS::Identity::full_hash(hashed);
    const RNS::Bytes signature = identity.sign(hashed + hash);
    const RNS::Bytes data = source.hash() + signature + body;
    if (messageHash) memcpy(messageHash, hash.data(), 16);
    if (bytes) *bytes = data.size();
    if (built) *built = true;
    RNS::Packet packet(out, data);
    return packet.receipt_send();
}

LxmfSender::LxmfSender(const RNS::Identity& identity, const RNS::Destination& source, Outbox outbox,
                       Note note, SenderTiming timing, Seen seen)
    : identity_(identity), source_(source), outbox_(outbox), note_(note), timing_(timing), seen_(seen) {}

void LxmfSender::say(const char* format, ...) {
    if (!note_) return;
    char text[192];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    note_(text);
}

uint32_t LxmfSender::backoff(uint8_t tries) const {
    uint32_t wait = timing_.firstRetryMs;
    for (uint8_t i = 1; i < tries && wait < timing_.maxRetryMs; ++i) wait *= 2;
    return wait < timing_.maxRetryMs ? wait : timing_.maxRetryMs;
}

LxmfSender::Slot* LxmfSender::slotFor(const Message& m) {
    Slot* free = nullptr;
    for (Slot& s : slots_) {
        if (s.used && !memcmp(s.id, m.id, sizeof(s.id))) return &s;
        if (!s.used && !free) free = &s;
    }
    if (free) {
        *free = Slot();
        free->used = true;
        memcpy(free->id, m.id, sizeof(free->id));
    }
    return free;
}

// Receipt outcome: Transport sets DELIVERED on a valid proof, FAILED after the timeout.
void LxmfSender::check(Slot& s, uint32_t now) {
    if (!s.waiting) return;
    char id[33];
    hex(id, s.id, sizeof(s.id));
    const auto status = s.receipt.status();
    if (status == RNS::Type::PacketReceipt::DELIVERED) {
        const Result r = outbox_.delivered ? outbox_.delivered(s.id) : Result::Io;
        ++delivered_;
        say("delivered id=%s, proof after %lu ms, try %u%s", id, static_cast<unsigned long>(now - s.sentMs),
            s.tries, r == Result::Delivered ? "" : " (queue not updated: flash error)");
        if (seen_) seen_(s.destination);
        s = Slot();
    } else if (status == RNS::Type::PacketReceipt::FAILED) {
        if (s.kind == MessageFields && s.tries >= RequestTries) {
            const Result r = outbox_.expired ? outbox_.expired(s.id) : Result::Invalid;
            say("no proof for id=%s (try %u): a telemetry request, given up%s", id, s.tries,
                r == Result::Cancelled ? ", cancelled in the queue" : "");
            s = Slot();
            return;
        }
        const uint32_t wait = backoff(s.tries);
        s.waiting = false;
        s.receipt = {RNS::Type::NONE};
        s.due = false;
        s.nextMs = now + wait;
        // From the second unproven try on, ask for the path again, as LXMRouter 1.3.1 does
        // for opportunistic messages ("trying to rediscover path"). A relay can lose its
        // route without telling anyone: rnsd drops the path of a local client (Sideband)
        // whose connection was renewed and forwards nothing to it until the client
        // announces again; the path request reaches the client and its answer restores the
        // route (seen 30 Nov: tries 1-2 unproven, try 3 delivered right after an announce).
        // One small packet per try, and tries are at least 30 s apart.
        const bool ask = s.tries >= 2;
        if (ask) RNS::Transport::request_path(RNS::Bytes(s.destination, sizeof(s.destination)));
        say("no proof for id=%s (try %u), %snext try in %lu s", id, s.tries, ask ? "path requested again, " : "",
            static_cast<unsigned long>(wait / 1000));
    }
}

bool LxmfSender::attempt(Slot& s, const Message& m, uint32_t now) {
    char id[33], to[33];
    hex(id, m.id, sizeof(m.id));
    hex(to, m.destination, sizeof(m.destination));
    const RNS::Bytes destination(m.destination, sizeof(m.destination));
    const RNS::Identity recipient = RNS::Identity::recall(destination);
    try {
        RNS::Destination out(recipient, RNS::Type::Destination::OUT, RNS::Type::Destination::SINGLE,
                             "lxmf", "delivery");
        if (out.hash() != destination) {
            s.due = false;
            s.nextMs = now + timing_.maxRetryMs;
            say("to=%s is not the lxmf.delivery of the identity it announced: not sent", to);
            return false;
        }
        if (s.timestamp == 0) s.timestamp = RNS::Utilities::OS::time();
        s.kind = m.kind;
        // A position (SENDLOC) goes as Sideband telemetry in the fields, its text (if any)
        // as the content: Sideband shows the position on its map.
        uint8_t telemetry[64], fields[TelemetryMax + 8];
        const uint8_t* content = m.body;
        size_t contentSize = m.size, fieldsSize = 0;
        if (m.kind == MessageTelemetry) {
            const size_t t = m.size ? m.body[0] : 0;
            fieldsSize = t && 1 + t <= m.size ? lxmfTelemetryFields(m.body + 1, t, fields, sizeof(fields)) : 0;
            if (!fieldsSize) {
                s.due = false;
                s.nextMs = now + timing_.maxRetryMs;
                say("id=%s: the telemetry in the queue record is unreadable, not sent", id);
                return false;
            }
            content = m.body + 1 + t;
            contentSize = m.size - 1 - t;
        } else if (m.kind == MessageFields) {
            // ASKLOC: the fields map as queued (a telemetry request), no text
            if (!m.size || m.size > sizeof(fields)) {
                s.due = false;
                s.nextMs = now + timing_.maxRetryMs;
                say("id=%s: the fields in the queue record are unreadable, not sent", id);
                return false;
            }
            memcpy(fields, m.body, m.size);
            fieldsSize = m.size;
            contentSize = 0;
        } else if (m.kind == MessageLocation) {
            Position p;
            const size_t t = positionUnpack(m.body, m.size, p) ? sidebandTelemetry(p, telemetry, sizeof(telemetry)) : 0;
            fieldsSize = t ? lxmfTelemetryFields(telemetry, t, fields, sizeof(fields)) : 0;
            if (!fieldsSize) {
                s.due = false;
                s.nextMs = now + timing_.maxRetryMs;
                say("id=%s: the position in the queue record is unreadable, not sent", id);
                return false;
            }
            content = m.body + PositionSize;
            contentSize = m.size - PositionSize;
        }
        uint8_t messageHash[16];
        size_t bytes = 0;
        bool built = false;
        RNS::PacketReceipt receipt = lxmfSendPacket(identity_, source_, out, s.timestamp, content, contentSize,
                                                    fieldsSize ? fields : nullptr, fieldsSize, messageHash, &bytes, &built);
        if (!built) return false;
        ++s.tries;
        if (!receipt) {
            const uint32_t wait = backoff(s.tries);
            s.due = false;
            s.nextMs = now + wait;
            say("id=%s not sent (the radio refused it: airtime budget or busy), next try in %lu s", id,
                static_cast<unsigned long>(wait / 1000));
            return true;
        }
        receipt.set_timeout(timing_.receiptTimeoutS);
        memcpy(s.destination, m.destination, sizeof(s.destination));
        s.receipt = receipt;
        s.waiting = true;
        s.sentMs = now;
        ++sent_;
        char message[33];
        hex(message, messageHash, 16);
        say("sent id=%s to=%s try %u, message %s, %u bytes%s", id, to, s.tries, message,
            static_cast<unsigned>(bytes),
            m.kind == MessageFields ? ", a telemetry request" : fieldsSize ? ", with position" : "");
        return true;
    } catch (const std::exception& e) {
        s.due = false;
        s.nextMs = now + backoff(++s.tries);
        say("id=%s not sent: %s", id, e.what());
        return true;
    }
}

void LxmfSender::poll(uint32_t now, bool clockKnown) {
    for (Slot& s : slots_)
        if (s.used) check(s, now);
    // Slots of records that are gone (cancelled, forgotten) are dropped, unless a receipt
    // is still out: a late proof then still marks the record delivered.
    bool pending[Capacity] = {};
    unsigned count = 0;
    Message m;
    for (unsigned i = 0; i < Capacity && outbox_.pending && outbox_.pending(i, m); ++i) {
        ++count;
        for (unsigned k = 0; k < Capacity; ++k)
            if (slots_[k].used && !memcmp(slots_[k].id, m.id, sizeof(m.id))) pending[k] = true;
    }
    for (unsigned k = 0; k < Capacity; ++k)
        if (slots_[k].used && !pending[k] && !slots_[k].waiting) slots_[k] = Slot();
    if (!count) return;
    if (!clockKnown) {
        if (!waitingForTime_) say("%u message(s) wait for the clock (TIME from the watch)", count);
        waitingForTime_ = true;
        return;
    }
    waitingForTime_ = false;
    for (unsigned i = 0; i < Capacity && outbox_.pending(i, m); ++i) {
        Slot* s = slotFor(m);
        if (!s || s->waiting) continue;
        if (!s->due && before(now, s->nextMs)) continue;
        const RNS::Bytes destination(m.destination, sizeof(m.destination));
        if (!RNS::Identity::recall(destination)) {
            // Doubling waits: a recipient that never answers (a typo, a gone node) costs
            // one small packet per 30 min at most.
            uint32_t wait = timing_.pathRequestMs;
            for (uint8_t k = 1; k < s->pathTries && wait < timing_.maxPathRequestMs; ++k) wait *= 2;
            if (wait > timing_.maxPathRequestMs) wait = timing_.maxPathRequestMs;
            if (!s->pathAsked || !before(now, s->pathMs + wait)) {
                RNS::Transport::request_path(destination);
                s->pathAsked = true;
                s->pathMs = now;
                if (s->pathTries < 255) ++s->pathTries;
                uint32_t next = timing_.pathRequestMs;
                for (uint8_t k = 1; k < s->pathTries && next < timing_.maxPathRequestMs; ++k) next *= 2;
                if (next > timing_.maxPathRequestMs) next = timing_.maxPathRequestMs;
                char to[33];
                hex(to, m.destination, sizeof(m.destination));
                say("no identity for to=%s yet (its announce not heard): path requested, again in %lu s", to,
                    static_cast<unsigned long>(next / 1000));
            }
            continue;
        }
        if (attempt(*s, m, now)) return;
    }
}

BeaconSender::BeaconSender(const RNS::Identity& identity, const RNS::Destination& source, Note note,
                           BeaconTiming timing, Seen seen)
    : identity_(identity), source_(source), note_(note), timing_(timing), seen_(seen) {}

void BeaconSender::say(const char* format, ...) {
    if (!note_) return;
    char text[160];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    note_(text);
}

void BeaconSender::start(const uint8_t* telemetry, size_t size, const uint8_t (*to)[16], unsigned count) {
    if (!telemetry || !size || size > sizeof(telemetry_) || !to) return;
    if (running()) say("beacon: pulse %lu replaced by a newer one (%u of %u sent)", static_cast<unsigned long>(pulses_),
                       lastSent_, count_);
    memcpy(telemetry_, telemetry, size);
    size_ = size;
    count_ = count < BeaconRecipientsMax ? count : BeaconRecipientsMax;
    memcpy(to_, to, 16 * count_);
    next_ = 0;
    // a proof still awaited for the old pulse is no longer waited for
    waiting_ = false;
    receipt_ = {RNS::Type::NONE};
    nextSet_ = false;
    timestamp_ = 0;
    lastSent_ = lastProved_ = 0;
    ++pulses_;
}

void BeaconSender::poll(uint32_t now, bool clockKnown) {
    char to[33];
    if (waiting_) {
        const auto status = receipt_.status();
        hex(to, current_, 16);
        if (status == RNS::Type::PacketReceipt::DELIVERED) {
            ++proved_;
            ++lastProved_;
            say("beacon proved by %s after %lu ms", to, static_cast<unsigned long>(now - sentMs_));
            if (seen_) seen_(current_);
        } else if (status == RNS::Type::PacketReceipt::FAILED) {
            say("beacon: no proof from %s (not repeated)", to);
        } else {
            return; // the proof may still come: nothing else goes on air meanwhile
        }
        waiting_ = false;
        receipt_ = {RNS::Type::NONE};
        nextMs_ = now + timing_.gapMs;
        nextSet_ = true;
    }
    if (next_ >= count_ || !clockKnown) return;
    if (nextSet_ && before(now, nextMs_)) return;
    const uint8_t* dest = to_[next_++];
    hex(to, dest, 16);
    const RNS::Bytes destination(dest, 16);
    const RNS::Identity recipient = RNS::Identity::recall(destination);
    if (!recipient) {
        RNS::Transport::request_path(destination);
        say("beacon: no identity for %s yet, path requested, skipped this time", to);
        return;
    }
    try {
        RNS::Destination out(recipient, RNS::Type::Destination::OUT, RNS::Type::Destination::SINGLE, "lxmf",
                             "delivery");
        if (out.hash() != destination) {
            say("beacon: %s is not the lxmf.delivery of the identity it announced, skipped", to);
            return;
        }
        if (timestamp_ == 0) timestamp_ = RNS::Utilities::OS::time();
        uint8_t fields[BeaconTelemetryMax + 8];
        const size_t fieldsSize = lxmfTelemetryFields(telemetry_, size_, fields, sizeof(fields));
        uint8_t messageHash[16];
        size_t bytes = 0;
        bool built = false;
        RNS::PacketReceipt receipt = fieldsSize ? lxmfSendPacket(identity_, source_, out, timestamp_, nullptr, 0, fields,
                                                                 fieldsSize, messageHash, &bytes, &built)
                                                : RNS::PacketReceipt{RNS::Type::NONE};
        if (!built) {
            say("beacon: the telemetry does not fit a message, pulse dropped");
            next_ = count_;
            return;
        }
        nextMs_ = now + timing_.gapMs;
        nextSet_ = true;
        if (!receipt) {
            say("beacon to %s not sent (the radio refused it: airtime budget or busy)", to);
            return;
        }
        receipt.set_timeout(timing_.receiptTimeoutS);
        receipt_ = receipt;
        memcpy(current_, dest, 16);
        waiting_ = true;
        sentMs_ = now;
        ++sent_;
        ++lastSent_;
        say("beacon sent to %s (%u of %u), %u bytes", to, next_, count_, static_cast<unsigned>(bytes));
    } catch (const std::exception& e) {
        say("beacon to %s not sent: %s", to, e.what());
    }
}
}
