#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ring.h"
#include "store.h"

// Contacts of the node on the ring log (step 4 of the store, 11 Dec 2026): the lxmf.delivery
// destinations the node had a verified exchange with. A sender whose message signature was
// checked, or a recipient that proved one of our messages. Each keeps its public key and
// announce data, so after a reboot the node can send to it and check its signature without
// waiting for its announce (rns_node.cpp hands them to Reticulum at start).
// Arduino- and Reticulum-free; host test: host/console_test.cpp (with the commands).
//
// Record (ring::Contact): destination (16) | public key (64) | last exchange, Unix time
// (4, LE; 0: no clock then) | name size (1) | name (UTF-8) | app data size (1) | app data
// (the announce's, as Reticulum keeps it; left out if longer than ContactAppMax).
namespace reticulim {
constexpr unsigned ContactMax = 64;          // the least recently seen one makes room
constexpr size_t ContactNameMax = 48;
constexpr size_t ContactAppMax = 128;
constexpr uint32_t ContactRefreshS = 86400;  // rewrite an unchanged contact at most daily

struct ContactInfo {
    uint8_t hash[16] = {};
    uint8_t key[64] = {};
    uint32_t last = 0;
    uint8_t nameSize = 0;
    char name[ContactNameMax + 1] = {}; // zero-terminated copy
    uint8_t appSize = 0;
    uint8_t app[ContactAppMax] = {};
};

// The contacts as the RNS task sees them (node.cpp serves them under its ring lock).
struct ContactBook {
    Result (*save)(const ContactInfo& contact);             // after a verified exchange
    unsigned (*restore)(bool (*apply)(const ContactInfo&)); // at start: each saved contact
};

class Contacts {
public:
    explicit Contacts(Ring& ring) : ring_(ring) {}
    bool ready() const { return ring_.ready(); }
    // Stored (written: new, changed, or seen again after ContactRefreshS), Duplicate
    // (unchanged, nothing written), Invalid, Io. A new contact beyond ContactMax replaces
    // the least recently seen one. A contact seen without a clock keeps its last time.
    Result touch(const ContactInfo& contact);
    unsigned count();
    bool find(const uint8_t hash[16], ContactInfo& out);
    // The n-th contact, the most recently seen first.
    bool at(unsigned n, ContactInfo& out);
    // Hashes of up to max contacts, the most recently seen first, after skipping skip.
    unsigned list(unsigned skip, uint8_t (*hashes)[16], unsigned max);
    Result drop(const uint8_t hash[16]); // Forgotten, Missing, Io
    // Every contact in log order; fn(const ContactInfo&) returns false to stop.
    template <class F> void each(F fn) {
        ContactInfo c;
        ring_.each(ring::Contact, [&](const RecordRef& r) { return !load(r, c) || fn(c); });
    }

private:
    struct Entry {
        RecordRef ref;
        uint8_t hash[16];
        uint32_t last;
    };
    static constexpr unsigned IndexMax = ContactMax + 16; // more only after power cuts
    bool load(const RecordRef& r, ContactInfo& out);
    bool header(const RecordRef& r, uint8_t hash[16], uint32_t& last);
    unsigned sort(); // index_ newest first, returns its size
    Ring& ring_;
    Entry index_[IndexMax];
    // Static storage, not the caller's stack (touch() runs in the RNS task, at() in the
    // 4 KB loop task).
    ContactInfo old_;
    uint8_t record_[16 + 64 + 4 + 1 + ContactNameMax + 1 + ContactAppMax] = {};
};
}
