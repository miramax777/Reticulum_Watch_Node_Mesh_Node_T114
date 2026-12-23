#include "lxmf_link_send.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <exception>
#include "lxmf_message.h"

namespace reticulim {
namespace {
bool before(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) < 0; }

// the same object (the handles have only operator <)
template <typename T> bool same(const T& a, const T& b) { return a && b && !(a < b) && !(b < a); }

void hex(char* out, const uint8_t* bytes, size_t size) {
    static const char alphabet[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        out[2 * i] = alphabet[bytes[i] >> 4];
        out[2 * i + 1] = alphabet[bytes[i] & 15];
    }
    out[2 * size] = 0;
}
}

bool lxmfPack(const RNS::Identity& identity, const RNS::Destination& source, const RNS::Bytes& destination,
              double timestamp, const uint8_t* content, size_t contentSize, const uint8_t* fields, size_t fieldsSize,
              RNS::Bytes& packed, uint8_t messageHash[16]) {
    RNS::Bytes payload;
    const size_t cap = contentSize + (fields ? fieldsSize : 1) + 32;
    const size_t n = lxmfPayload(timestamp, content, contentSize, payload.writable(cap), cap, fields, fieldsSize);
    if (!n) return false;
    payload.resize(n);
    // LXMessage.pack(): hash over destination | source | payload, signature over the same
    // plus the hash; for link delivery the destination hash stays in front.
    const RNS::Bytes hashed = destination + source.hash() + payload;
    const RNS::Bytes hash = RNS::Identity::full_hash(hashed);
    const RNS::Bytes signature = identity.sign(hashed + hash);
    packed = destination + source.hash() + signature + payload;
    if (messageHash) memcpy(messageHash, hash.data(), 16);
    return true;
}

LxmfLinkSender* LxmfLinkSender::active_ = nullptr;

LxmfLinkSender::LxmfLinkSender(const RNS::Identity& identity, const RNS::Destination& source, Note note, Done done,
                               LinkTiming timing)
    : identity_(identity), source_(source), note_(note), done_(done), timing_(timing) {
    active_ = this;
}

LxmfLinkSender::~LxmfLinkSender() {
    if (active_ == this) active_ = nullptr;
}

void LxmfLinkSender::say(const char* format, ...) {
    if (!note_) return;
    char text[192];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    note_(text);
}

bool LxmfLinkSender::start(const uint8_t id[16], const uint8_t destination[16], const uint8_t* content,
                           size_t contentSize, const uint8_t* fields, size_t fieldsSize) {
    if (state_ != Idle) return false;
    memcpy(id_, id, 16);
    memcpy(destination_, destination, 16);
    content_ = contentSize ? RNS::Bytes(content, contentSize) : RNS::Bytes();
    fields_ = fieldsSize ? RNS::Bytes(fields, fieldsSize) : RNS::Bytes();
    timestamp_ = 0;
    tries_ = 0;
    pathAsked_ = false;
    waitStarted_ = false;
    state_ = WaitPath;
    deadline_ = 0;
    return true;
}

// The callbacks come inside Reticulum's loop: they only set flags; poll() acts on them.
void LxmfLinkSender::onEstablished(RNS::Link& link) {
    if (active_ && same(link, active_->link_)) active_->upFlag_ = true;
}

void LxmfLinkSender::onClosed(RNS::Link& link) {
    if (active_ && same(link, active_->link_)) active_->closedFlag_ = true;
}

void LxmfLinkSender::onConcluded(const RNS::Resource& resource) {
    if (!active_ || !same(resource, active_->resource_)) return;
    active_->completeFlag_ = resource.status() == RNS::Type::Resource::COMPLETE;
    active_->concludedFlag_ = true;
}

void LxmfLinkSender::established() {
    if (state_ != Linking) return;
    char id[33];
    hex(id, id_, 16);
    try {
        if (timestamp_ == 0) timestamp_ = RNS::Utilities::OS::time(); // the same message on every try
        RNS::Bytes packed;
        uint8_t hash[16];
        if (!lxmfPack(identity_, source_, RNS::Bytes(destination_, 16), timestamp_, content_.data(), content_.size(),
                      fields_.size() ? fields_.data() : nullptr, fields_.size(), packed, hash)) {
            say("id=%s: the message does not pack, given up", id);
            return finish(false);
        }
        char message[33];
        hex(message, hash, 16);
        const size_t mdu = link_.get_mdu();
        viaResource_ = packed.size() > mdu;
        if (viaResource_) {
            // uncompressed: the node has no bz2, and LXMF sends uncompressed to a peer whose
            // announce does not list compression
            RNS::Resource resource(packed, link_);
            resource.auto_compress(false).set_concluded_callback(onConcluded);
            resource.start(); // encrypts, splits and advertises
            resource_ = resource;
        } else {
            RNS::Packet packet(link_, packed);
            receipt_ = packet.receipt_send();
        }
        sentMs_ = now_;
        state_ = Sending;
        deadline_ = now_ + timing_.deliveryTimeoutMs;
        say("link up: id=%s try %u, message %s, %u bytes as a %s", id, tries_, message,
            static_cast<unsigned>(packed.size()), viaResource_ ? "resource" : "link packet");
    } catch (const std::exception& e) {
        attemptFailed(now_, e.what());
    }
}

void LxmfLinkSender::attemptFailed(uint32_t now, const char* why, bool noLink) {
    char id[33];
    hex(id, id_, 16);
    resource_ = {RNS::Type::NONE};
    receipt_ = {RNS::Type::NONE};
    if (link_) {
        RNS::Link link = link_;
        link_ = {RNS::Type::NONE};
        try { link.teardown(); } catch (const std::exception&) {}
    }
    if (tries_ >= timing_.tries) {
        say("id=%s: %s (try %u), given up", id, why, tries_);
        return finish(false);
    }
    say("id=%s: %s (try %u), next try in %lu s", id, why, tries_, static_cast<unsigned long>(timing_.retryMs / 1000));
    state_ = Pause;
    deadline_ = now + timing_.retryMs;
    // a fresh path (its announce, or the answer to this request) brings the next try forward
    const RNS::Bytes destination(destination_, 16);
    try {
        if (noLink) RNS::Transport::remove_path(destination);
        pathAtFail_ = RNS::Transport::has_path(destination);
        RNS::Transport::request_path(destination);
    } catch (const std::exception&) {
    }
}

void LxmfLinkSender::finish(bool delivered) {
    char id[33];
    hex(id, id_, 16);
    if (delivered) {
        ++deliveredCount_;
        say("delivered id=%s over the link after %lu ms, try %u", id, static_cast<unsigned long>(now_ - sentMs_), tries_);
    }
    if (link_) {
        RNS::Link link = link_;
        link_ = {RNS::Type::NONE};
        try { link.teardown(); } catch (const std::exception&) {}
    }
    resource_ = {RNS::Type::NONE};
    receipt_ = {RNS::Type::NONE};
    state_ = Idle;
    uint8_t done[16];
    memcpy(done, id_, 16);
    if (done_) done_(done, delivered);
}

void LxmfLinkSender::poll(uint32_t now, bool clockKnown) {
    now_ = now;
    if (state_ == Idle) return;
    char to[33];
    hex(to, destination_, 16);
    try {
        if (state_ == Pause) {
            const bool pathNow = RNS::Transport::has_path(RNS::Bytes(destination_, 16));
            if (before(now, deadline_) && !(pathNow && !pathAtFail_)) return; // a new path: at once
            state_ = WaitPath;
            pathAsked_ = false;
            waitStarted_ = false;
        }
        if (state_ == WaitPath) {
            if (!clockKnown) return; // LXMF timestamps need the real time
            const RNS::Bytes destination(destination_, 16);
            const RNS::Identity recipient = RNS::Identity::recall(destination);
            if (!recipient || !RNS::Transport::has_path(destination)) {
                if (!waitStarted_) {
                    waitStarted_ = true;
                    waitSince_ = now;
                } else if (!before(now, waitSince_ + timing_.pathWaitMs)) {
                    char id[33];
                    hex(id, id_, 16);
                    say("id=%s: no path to=%s for %lu s, given up", id, to,
                        static_cast<unsigned long>(timing_.pathWaitMs / 1000));
                    return finish(false);
                }
                if (!pathAsked_ || !before(now, pathAskedMs_ + timing_.pathRequestMs)) {
                    RNS::Transport::request_path(destination);
                    pathAsked_ = true;
                    pathAskedMs_ = now;
                    say("no %s for to=%s yet: path requested, again in %lu s", recipient ? "path" : "identity", to,
                        static_cast<unsigned long>(timing_.pathRequestMs / 1000));
                }
                return;
            }
            out_ = RNS::Destination(recipient, RNS::Type::Destination::OUT, RNS::Type::Destination::SINGLE, "lxmf",
                                    "delivery");
            if (out_.hash() != destination) {
                say("to=%s is not the lxmf.delivery of the identity it announced: given up", to);
                return finish(false);
            }
            ++tries_;
            upFlag_ = closedFlag_ = concludedFlag_ = completeFlag_ = false;
            state_ = Linking;
            deadline_ = now + timing_.linkTimeoutMs;
            say("opening a link to=%s (try %u)", to, tries_);
            link_ = RNS::Link(out_, onEstablished, onClosed);
            return;
        }
        if (state_ == Linking) {
            if (upFlag_ || (link_ && link_.status() == RNS::Type::Link::ACTIVE)) return established();
            if (closedFlag_) return attemptFailed(now, "the link closed before it came up", true);
            if (!before(now, deadline_)) attemptFailed(now, "no link", true);
            return;
        }
        if (state_ == Sending) {
            if (concludedFlag_ && viaResource_) {
                if (completeFlag_) return finish(true);
                return attemptFailed(now, "the resource failed");
            }
            if (!viaResource_ && receipt_) {
                const auto status = receipt_.status();
                if (status == RNS::Type::PacketReceipt::DELIVERED) return finish(true);
                if (status == RNS::Type::PacketReceipt::FAILED) return attemptFailed(now, "no proof");
            }
            if (viaResource_ && resource_) {
                const auto status = resource_.status();
                if (status == RNS::Type::Resource::COMPLETE) return finish(true);
                if (status == RNS::Type::Resource::FAILED) return attemptFailed(now, "the resource failed");
            }
            if (closedFlag_) return attemptFailed(now, "the link closed");
            if (!before(now, deadline_)) attemptFailed(now, "no delivery in time");
        }
    } catch (const std::exception& e) {
        attemptFailed(now, e.what());
    }
}
}
