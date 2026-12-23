#pragma once
#include "heard.h"
#include <stddef.h>
#include <stdint.h>
#include "address.h"
#include "blocklist.h"
#include "contacts.h"
#include "inbox.h"
#include "store.h"

// Reticulum (microReticulum) on the node: the stack runs in its own FreeRTOS task with the
// node identity and an lxmf.delivery destination (step 3a), on a LoRa interface (radio.h,
// rns_lora.h). Step 3b: the node announces lxmf.delivery 30 s after start and on request,
// and reports announces it hears on the USB console ("# RNS ANNOUNCE heard ...").
namespace reticulim {
// LXMF display name in the node's announces: the default; NAME changes it (12 Dec 2026).
constexpr char NodeDisplayName[] = "Reticulim T114";
// Sets the display name (valid per nodeNameValid, lxmf_data.h). Before rnsStart it is the
// name to start with; later the RNS task takes it over for announces and path responses
// and announces it (as soon as the announce spacing allows). Any task.
bool rnsSetName(const char* utf8, size_t length);
// The display name in use (zero-terminated UTF-8).
void rnsName(char* out, size_t cap);
struct RnsStatus {
    enum State : uint8_t { Off, Starting, Running, Failed };
    State state = Off;
    bool match = false;            // identity and lxmf.delivery equal deriveAddress()
    uint8_t identity[16] = {};
    uint8_t delivery[16] = {};
    uint32_t loops = 0;            // Reticulum::loop() calls
    uint32_t stackFree = 0;        // bytes never used by the RNS task so far
    uint32_t heapUsed = 0;         // system heap in use (newlib mallinfo), all tasks
    uint32_t heapTotal = 0;
    uint32_t announced = 0;        // own announces that went on air
    uint32_t heard = 0;            // announces received from other destinations
    uint32_t received = 0;         // LXMF messages stored in the inbox since boot
    uint32_t sent = 0;             // LXMF transmissions (tries) since boot
    uint32_t delivered = 0;        // proofs received for them
    uint32_t restored = 0;         // contacts handed to Reticulum at start
    uint32_t lastAnnounceMs = 0;   // millis() of the last own announce attempt, 0: none
    uint32_t clock = 0;            // Unix time at the snapshot, 0: not set yet (no TIME)
    // GPS beacon (16 Dec 2026): pulses started, messages sent and proved since boot; of
    // the last pulse: sent and proved so far, and whether it is still going.
    uint32_t beaconPulses = 0, beaconSent = 0, beaconProved = 0;
    uint8_t beaconLastSent = 0, beaconLastProved = 0;
    bool beaconRunning = false;
    char error[64] = "";
};

// Reticulum's clock. The node has no RTC: microReticulum counts from boot until the watch
// gives the time (command TIME <Unix seconds>, sent by the app after INFO). Announce and
// LXMF timestamps need it: without it a receiver that remembers an announce from before a
// node reboot drops the new ones as older (Python Transport.announce_prefilter).
constexpr uint32_t TimeMin = 1700000000; // 2023-11-14: anything earlier is not a real clock
constexpr uint32_t TimeMax = 4102444800; // 2100-01-01
// Hands the time to the RNS task (loop task). False if out of range.
bool rnsSetTime(uint32_t unixSeconds);

enum class AnnounceRequest : uint8_t { Queued, TooSoon, NotRunning, NoRadio };
constexpr uint32_t AnnounceSpacingMs = 60000; // at most one requested announce a minute

// Asks the RNS task to announce lxmf.delivery now (command ANNOUNCE, loop task). On
// TooSoon, *waitSeconds tells when the next one is allowed.
AnnounceRequest rnsAnnounce(uint32_t* waitSeconds);

// Starts the RNS task with the node's 64-byte private key (X25519, then Ed25519 seed, as
// in the queue store) and the addresses derived from it. Call once, after
// Bluefruit.begin(): the RNG of the attermann Crypto fork needs the SoftDevice.
// LXMF messages for lxmf.delivery (step 3c) go to inbox (lxmf_receive.cpp); queued
// records from outbox go out as LXMF messages (lxmf_send.cpp). Contacts (11 Dec 2026):
// restored into Reticulum at start, saved after every verified exchange.
// blocked: senders whose messages are dropped (blocklist.h).
bool rnsStart(const uint8_t privateKey[64], const PublicAddress& expected, InboxPut inbox, Outbox outbox,
              ContactBook contacts, Blocked blocked);

// Heard lxmf.delivery announces (15 Dec 2026, heard.h): newest first, any task.
unsigned rnsHeardCount();
bool rnsHeard(unsigned index, HeardInfo& out);
// Called in the RNS task for each lxmf.delivery announce heard (the watch's feed event).
using HeardSink = void (*)(const uint8_t hash[16]);
void rnsSetHeardSink(HeardSink sink);

// Snapshot for other tasks (console and BLE commands run in the loop task).
RnsStatus rnsStatus();

// GPS beacon (16 Dec 2026, beacon.h, lxmf_send.h BeaconSender): hands one pulse to the RNS
// task (loop task): the telemetry, made once, and its recipients (at most 8). A pulse
// still going is replaced. False if the RNS task does not run or the data is too big.
bool rnsBeaconPulse(const uint8_t* telemetry, size_t size, const uint8_t (*to)[16], unsigned count);

// Voice, step 1 (21 Dec 2026, lxmf_link_send.h): an LXMF audio message (FIELD_AUDIO, Codec2
// frames) to an lxmf.delivery destination, sent over a link by the RNS task (loop task
// hands it over). Busy: one at a time (one waiting and one going). The outcome is noted on
// USB ("# LXMF LINK ...") and given to the done sink.
constexpr size_t AudioMax = 3600; // bytes of Codec2: 12 s at 2400 bit/s (the user allows 10 s)
enum class AudioRequest { Taken, Busy, Invalid, NotRunning };
AudioRequest rnsSendAudio(const uint8_t id[16], const uint8_t destination[16], uint8_t mode, const uint8_t* data,
                          size_t size);
using AudioDone = void (*)(const uint8_t id[16], bool delivered);
void rnsSetAudioDone(AudioDone done);
}
