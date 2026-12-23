#include "lxmf_service.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdexcept>
#include "lxmf_data.h"
#include "lxmf_receive.h"

namespace reticulim {
namespace {
InboxPut put_;
Note note_;
Seen seen_;
Blocked blocked_;
PositionSink position_;
uint32_t received_;

void say(const char* format, ...) __attribute__((format(printf, 1, 2)));
void say(const char* format, ...) {
    if (!note_) return;
    char text[160];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    note_(text);
}

// A message from a sender whose key the node does not know (no announce heard since boot,
// not a contact) cannot be verified, so it makes no contact either. Asking for the
// sender's path brings its key (the path response is its announce): its next messages are
// verified, and a reply goes out at once. LXMF itself does not do this.
// 12 Dec 2026 a request sent right after the message got no answer (the link's own traffic
// was still on air), so: first request 3 s after the message, then after 20 s and 60 s,
// until the key is known (lxmfServicePoll).
struct Asked {
    uint8_t hash[16];
    uint64_t next = 0; // OS::ltime() ms
    uint8_t tries = 0;
    bool used = false;
};
Asked asked_[4];
constexpr uint32_t AskWaitMs[] = {3000, 20000, 60000};

void hexOf(char out[33], const uint8_t* bytes) {
    static const char alphabet[] = "0123456789abcdef";
    for (unsigned i = 0; i < 16; ++i) {
        out[2 * i] = alphabet[bytes[i] >> 4];
        out[2 * i + 1] = alphabet[bytes[i] & 15];
    }
    out[32] = 0;
}

bool accepted(const LxmfReceived& r) {
    return r.stored == Result::Stored || r.stored == Result::Duplicate || (r.fieldsOnly && !r.blocked);
}

void askForSender(const LxmfReceived& r) {
    if (!r.parsed || r.sourceKnown || !accepted(r)) return;
    Asked* slot = nullptr;
    for (Asked& a : asked_) {
        if (a.used && !memcmp(a.hash, r.source, 16)) return; // already being asked for
        if (!a.used && !slot) slot = &a;
    }
    if (!slot) { // the oldest request makes room
        slot = &asked_[0];
        for (Asked& a : asked_)
            if (a.next < slot->next) slot = &a;
    }
    *slot = Asked();
    memcpy(slot->hash, r.source, 16);
    slot->next = RNS::Utilities::OS::ltime() + AskWaitMs[0];
    slot->used = true;
}

void report(const LxmfReceived& r, const char* via, float rssi, float snr) {
    if (r.stored == Result::Stored) ++received_;
    if (seen_ && r.verified && accepted(r)) seen_(r.source);
    // a forged position (known key, bad signature) never gets here: lxmfAccept stops first
    if (position_ && r.hasPosition && !r.blocked && (r.verified || !r.sourceKnown)) position_(r.source, r.position, r.verified);
    if (note_) {
        // 448: the longest line (187 bytes of text plus all fields) and " (cut)" fit; with
        // 320 long texts were cut on the console and lost the mark (27 Nov).
        char line[448];
        lxmfDescribe(r, via, rssi, snr, line, sizeof(line));
        note_(line);
    }
    askForSender(r);
}

void shortHex(char out[17], const RNS::Bytes& bytes) {
    static const char alphabet[] = "0123456789abcdef";
    size_t i = 0;
    for (; i < 8 && i < bytes.size(); ++i) {
        out[2 * i] = alphabet[bytes.data()[i] >> 4];
        out[2 * i + 1] = alphabet[bytes.data()[i] & 15];
    }
    out[2 * i] = 0;
}

// Single packets to lxmf.delivery and packets on its links.
// A blocked sender on a link: no proof and the link closed, so its sender learns nothing
// from the node beyond the link setup (anonymous in LXMF: the sender is only known once
// the message arrives).
void closeLink(const RNS::Link& link) {
    try {
        RNS::Link l(link);
        if (l) l.teardown();
    } catch (const std::exception&) {
    }
}

void onPacket(const RNS::Bytes& data, const RNS::Packet& packet) {
    const LxmfReceived r = lxmfReceive(data, packet, put_, blocked_);
    report(r, r.link ? "link" : "packet", packet.rssi(), packet.snr());
    if (r.blocked && r.link) closeLink(packet.link());
}

// Link resources: refused by throwing. With ACCEPT_APP microReticulum's Link calls this
// before Resource::accept and skips the accept if it throws (the callback returns void
// on the C++ port). The refusal also closes the link, so the sender gives up at once
// instead of waiting for parts that never get requested.
void onResourceAdvertised(const RNS::ResourceAdvertisement& advertisement) {
    const size_t size = advertisement.get_data_size();
    const char* why = nullptr;
    if (advertisement.is_compressed()) why = "compressed (no bz2 on the node)";
    else if (advertisement.has_metadata()) why = "with metadata";
    else if (size > ResourceMax || advertisement.get_transfer_size() > ResourceMax + 1024 ||
             advertisement.get_segments() > 1) why = "too large";
    if (!why) {
        say("link resource of %u bytes accepted", static_cast<unsigned>(size));
        return;
    }
    say("link resource of %u bytes refused: %s; link closed", static_cast<unsigned>(size), why);
    RNS::Link link = advertisement.get_link();
    if (link) link.teardown();
    throw std::runtime_error("resource refused by the node");
}

void onResourceConcluded(const RNS::Resource& resource) {
    if (resource.status() != RNS::Type::Resource::COMPLETE) {
        say("link resource not completed (status %d)", static_cast<int>(resource.status()));
        return;
    }
    const LxmfReceived r = lxmfAccept(resource.data(), ViaResource, NAN, NAN, put_, blocked_);
    if (r.blocked) resource.withhold_proof(); // patches/microReticulum-withhold-proof.patch
    report(r, "resource", NAN, NAN);
    if (r.blocked) closeLink(resource.get_link());
}

void onLinkClosed(RNS::Link& link) {
    char id[17];
    shortHex(id, link.hash());
    say("link %s closed", id);
}

// LXMRouter.delivery_link_established: messages as packets or resources on the link.
void onLinkEstablished(RNS::Link& link) {
    link.set_packet_callback(onPacket);
    link.set_resource_strategy(RNS::Type::Link::ACCEPT_APP);
    link.set_resource_callback(onResourceAdvertised);
    link.set_resource_concluded_callback(onResourceConcluded);
    link.set_link_closed_callback(onLinkClosed);
    char id[17];
    shortHex(id, link.hash());
    say("link %s established", id);
}
}

void lxmfServe(RNS::Destination& delivery, const char* displayName, InboxPut put, Note note, Seen seen,
               Blocked blocked) {
    put_ = put;
    note_ = note;
    seen_ = seen;
    blocked_ = blocked;
    lxmfSetDisplayName(delivery, displayName);
    delivery.set_packet_callback(onPacket);
    delivery.set_link_established_callback(onLinkEstablished);
}

void lxmfSetDisplayName(RNS::Destination& delivery, const char* displayName) {
    uint8_t data[64];
    const size_t size = lxmfAnnounceData(displayName, data, sizeof(data));
    if (size) delivery.set_default_app_data(RNS::Bytes(data, size));
}

void lxmfServicePoll() {
    const uint64_t now = RNS::Utilities::OS::ltime();
    for (Asked& a : asked_) {
        if (!a.used || now < a.next) continue;
        char hash[33];
        hexOf(hash, a.hash);
        const RNS::Bytes destination(a.hash, sizeof(a.hash));
        if (RNS::Identity::recall(destination)) {
            say("sender %s: key known now (its next messages are verified)", hash);
            a.used = false;
            continue;
        }
        if (a.tries == sizeof(AskWaitMs) / sizeof(AskWaitMs[0])) {
            say("sender %s: no answer to %u path requests", hash, a.tries);
            a.used = false;
            continue;
        }
        try {
            RNS::Transport::request_path(destination);
        } catch (const std::exception&) {
        }
        ++a.tries;
        const unsigned next = a.tries < sizeof(AskWaitMs) / sizeof(AskWaitMs[0]) ? AskWaitMs[a.tries] : 10000;
        a.next = now + next;
        say("sender %s not known yet: path requested (try %u)", hash, a.tries);
    }
}

uint32_t lxmfReceivedCount() { return received_; }

void lxmfOnPosition(PositionSink sink) { position_ = sink; }
}
