#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <stdint.h>

// LXMF messages too big for one packet (voice, step 1, 21 Dec 2026): DIRECT delivery as
// Sideband and LXMRouter do it. The node opens a link to the recipient's lxmf.delivery,
// sends the packed message over it (one link packet if it fits the link MDU, else an
// uncompressed Resource), waits for the proof or the resource's completion, and closes
// the link. One message at a time. As LXMRouter, it links only once a path is known (its
// announce or a path response; it asks for the path itself): on the board the first link
// request without one went nowhere (21 Dec 2026, Sideband behind rnsd), and a path that
// comes during the pause after a failed try starts the next try at once. RNS task only.
// Shared by the
// firmware (rns_node.cpp) and the host test (host/rns_pipe_node.cpp); no Arduino.
namespace reticulim {
struct LinkTiming {
    uint32_t linkTimeoutMs = 30000;     // link request to ACTIVE (LoRa: a few seconds)
    uint32_t deliveryTimeoutMs = 120000; // packet proof or resource completion
    uint32_t pathRequestMs = 30000;     // between path requests while the identity is unknown
    uint32_t retryMs = 60000;           // after a failed try
    uint8_t tries = 4;                  // then it is given up
    uint32_t pathWaitMs = 600000;       // no path to the recipient for this long: given up
};

// The packed LXMF message (destination | source | signature | payload, as LXMessage.pack()
// for link delivery) into packed; messageHash gets its hash. false if it did not fit.
bool lxmfPack(const RNS::Identity& identity, const RNS::Destination& source, const RNS::Bytes& destination,
              double timestamp, const uint8_t* content, size_t contentSize, const uint8_t* fields, size_t fieldsSize,
              RNS::Bytes& packed, uint8_t messageHash[16]);

class LxmfLinkSender {
public:
    using Note = void (*)(const char* text);
    // delivered: true on the proof; false when it was given up (why in the notes)
    using Done = void (*)(const uint8_t id[16], bool delivered);
    LxmfLinkSender(const RNS::Identity& identity, const RNS::Destination& source, Note note, Done done,
                   LinkTiming timing = LinkTiming());
    ~LxmfLinkSender();
    // Takes one message (content and the packed fields map are copied); false while busy.
    bool start(const uint8_t id[16], const uint8_t destination[16], const uint8_t* content, size_t contentSize,
               const uint8_t* fields, size_t fieldsSize);
    // Timeouts and the next step; clockKnown: OS::time() is real Unix time.
    void poll(uint32_t nowMs, bool clockKnown);
    bool busy() const { return state_ != Idle; }
    uint32_t delivered() const { return deliveredCount_; }
    LinkTiming& timing() { return timing_; } // read on every poll: may change between messages

private:
    enum State { Idle, WaitPath, Linking, Sending, Pause };
    void say(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void established();
    // noLink: the link never came up; the path is dropped and asked for again (a route
    // through rnsd to Sideband can be stale: rnsd forgets a client that reconnected)
    void attemptFailed(uint32_t now, const char* why, bool noLink = false);
    void finish(bool delivered);
    static void onEstablished(RNS::Link& link);
    static void onClosed(RNS::Link& link);
    static void onConcluded(const RNS::Resource& resource);
    static LxmfLinkSender* active_;

    RNS::Identity identity_;
    RNS::Destination source_;
    Note note_;
    Done done_;
    LinkTiming timing_;
    State state_ = Idle;
    uint8_t id_[16] = {}, destination_[16] = {};
    RNS::Bytes content_, fields_;
    double timestamp_ = 0;
    uint8_t tries_ = 0;
    uint32_t deadline_ = 0, pathAskedMs_ = 0, now_ = 0, waitSince_ = 0;
    bool waitStarted_ = false; // waitSince_ is set on the first poll in WaitPath
    bool pathAsked_ = false;
    bool pathAtFail_ = false; // a path was known when the last try failed
    RNS::Destination out_{RNS::Type::NONE};
    RNS::Link link_{RNS::Type::NONE};
    RNS::Resource resource_{RNS::Type::NONE};
    RNS::PacketReceipt receipt_{RNS::Type::NONE};
    bool viaResource_ = false;
    // set by the callbacks (inside Reticulum's loop), handled by poll()
    volatile bool upFlag_ = false, closedFlag_ = false, concludedFlag_ = false, completeFlag_ = false;
    uint32_t sentMs_ = 0;
    uint32_t deliveredCount_ = 0;
};
}
