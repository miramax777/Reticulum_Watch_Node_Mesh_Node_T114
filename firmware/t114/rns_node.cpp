#include <Arduino.h>
#include <Crypto.h>
#include <malloc.h>
#include <math.h>
#include <microReticulum.h>
#include <microStore/Adapters/NoopFileSystem.h>
#include <exception>
#include <string.h>
#include "fault_record.h"
#include "lxmf_contacts.h"
#include "lxmf_data.h"
#include "lxmf_receive.h"
#include "lxmf_send.h"
#include "lxmf_link_send.h"
#include "voice.h"
#include "voice_node.h"
#include "lxmf_service.h"
#include "radio.h"
#include "rns_lora.h"
#include "rns_node.h"

extern "C" unsigned char __HeapBase[];

namespace reticulim {
namespace {
// Reticulum work happens only in this task: microReticulum is not thread-safe, and the
// 4 KB Arduino loop task is far too small (step 1). Headroom is reported by RNS status.
constexpr uint32_t RnsStackWords = 6144;    // 24 KB; 3a peak about 6.2 KB
constexpr uint32_t PublishEvery = 64;       // loops between status snapshots
constexpr uint32_t FirstAnnounceMs = 30000; // a boot loop shorter than this never transmits

uint8_t pendingKey[64];
PublicAddress expected;
InboxPut inboxPut;
Outbox outbox;
ContactBook contactBook;
Blocked blockedSender;
LxmfSender* sender;           // RNS task only
BeaconSender* beaconSender;   // RNS task only
constexpr uint32_t SendPollMs = 1000;
// A beacon pulse from the loop task (rnsBeaconPulse), taken by the RNS task; guarded by a
// critical section.
uint8_t pulseTelemetry[BeaconTelemetryMax];
size_t pulseSize;
uint8_t pulseTo[BeaconRecipientsMax][16];
unsigned pulseCount;
volatile bool pulsePending;
// An audio message from the loop task (rnsSendAudio): its fields map, packed there; taken
// by the RNS task. The loop task writes it only while neither audioPending nor linkBusy is
// set (both claimed in a critical section), so the RNS task reads it without one.
uint8_t audioFields[AudioMax + 16];
size_t audioFieldsSize;
uint8_t audioId[16], audioTo[16];
volatile bool audioPending;
volatile bool linkBusy;        // the RNS task's link sender has a message
AudioDone audioDone;

void noteLink(const char* text) {
    if (!Serial) return;
    Serial.print("# LXMF LINK ");
    Serial.println(text);
}

void linkDone(const uint8_t id[16], bool delivered) {
    linkBusy = false;
    if (audioDone) audioDone(id, delivered);
}

void noteOut(const char* text) {
    if (!Serial) return;
    Serial.print("# LXMF OUT ");
    Serial.println(text);
}
RnsStatus shared;
TaskHandle_t task;
volatile bool announceWanted; // set by rnsAnnounce() (loop task), taken by the RNS task
uint32_t heardCount;          // RNS task only
HeardList heardList;          // RNS task writes, others read; guarded by a critical section
HeardSink heardSink;
// TIME from the watch: set by rnsSetTime() (loop task) under a critical section, taken by
// the RNS task. timeKnown and the announce flags belong to the RNS task.
uint32_t pendingTime;         // Unix seconds, 0: nothing pending
uint32_t pendingTimeAt;       // millis() when it was given
bool timeKnown;
bool announcedWithoutTime;    // an announce went out with seconds-since-boot timestamps
bool announceAfterTime;       // repeat it once the clock is set
// Display name: nodeName belongs to the RNS task once it runs; rnsSetName() hands a new
// one over in pendingName (critical section), rnsName() reads sharedName.
char nodeName[NodeNameMax + 1] = "Reticulim T114";
char pendingName[NodeNameMax + 1];
char sharedName[NodeNameMax + 1] = "Reticulim T114";
volatile bool namePending;
bool announceAfterName;

// Sets OS::time() to the given Unix time. microReticulum's Arduino clock is millis() plus
// an offset; only the offset changes. Small corrections (2 s or less) are skipped, so the
// clock does not jitter with every reconnect of the watch.
void applyTime(uint32_t given, uint32_t givenAt) {
    using RNS::Utilities::OS;
    const uint64_t now = OS::ltime();
    const uint64_t uptime = now - OS::getTimeOffset();
    const uint64_t wanted = static_cast<uint64_t>(given) * 1000 + (millis() - givenAt);
    const int64_t drift = static_cast<int64_t>(wanted - now);
    const bool first = !timeKnown;
    if (!first && drift >= -2000 && drift <= 2000) return;
    OS::setTimeOffset(wanted - uptime);
    timeKnown = true;
    if (first) {
        taskENTER_CRITICAL();
        heardList.datedBefore(static_cast<uint32_t>(OS::time()), millis());
        taskEXIT_CRITICAL();
    }
    if (first && announcedWithoutTime) announceAfterTime = true;
    if (!Serial) return;
    char text[96];
    if (first)
        snprintf(text, sizeof(text), "# RNS TIME set unix=%lu (uptime %lu s)", (unsigned long) given,
                 (unsigned long) (uptime / 1000));
    else
        snprintf(text, sizeof(text), "# RNS TIME corrected by %ld ms, unix=%lu", (long) drift,
                 (unsigned long) given);
    Serial.println(text);
}

void publish(const RnsStatus& next) {
    taskENTER_CRITICAL();
    shared = next;
    taskEXIT_CRITICAL();
}

void measure(RnsStatus& s) {
    s.stackFree = uxTaskGetStackHighWaterMark(nullptr) * 4;
    s.heapUsed = mallinfo().uordblks;
    s.heapTotal = static_cast<uint32_t>(FaultRecordAddress - reinterpret_cast<uintptr_t>(__HeapBase)); // fault_record.h
    s.heard = heardCount;
    s.received = lxmfReceivedCount();
    s.sent = sender ? sender->sent() : 0;
    s.delivered = sender ? sender->delivered() : 0;
    if (beaconSender) {
        s.beaconPulses = beaconSender->pulses();
        s.beaconSent = beaconSender->sent();
        s.beaconProved = beaconSender->proved();
        s.beaconLastSent = static_cast<uint8_t>(beaconSender->lastSent());
        s.beaconLastProved = static_cast<uint8_t>(beaconSender->lastProved());
        s.beaconRunning = beaconSender->running();
    }
    s.clock = timeKnown ? static_cast<uint32_t>(RNS::Utilities::OS::time()) : 0;
}

const char* levelName(RNS::LogLevel level) {
    switch (level) {
    case RNS::LOG_CRITICAL: return "CRITICAL";
    case RNS::LOG_ERROR: return "ERROR";
    case RNS::LOG_WARNING: return "WARNING";
    case RNS::LOG_NOTICE: return "NOTICE";
    case RNS::LOG_INFO: return "INFO";
    case RNS::LOG_VERBOSE: return "VERBOSE";
    default: return "DEBUG";
    }
}

// microReticulum log lines go to the USB console as '#' notes, never to the BLE link.
void onLog(const char* msg, RNS::LogLevel level) {
    if (!Serial || !msg || !*msg) return;
    Serial.print("# RNS ");
    Serial.print(levelName(level));
    Serial.write(' ');
    Serial.println(msg);
}

void hexNote(const char* label, const uint8_t* bytes, size_t size) {
    static const char alphabet[] = "0123456789abcdef";
    Serial.print(label);
    for (size_t i = 0; i < size; ++i) {
        Serial.write(alphabet[bytes[i] >> 4]);
        Serial.write(alphabet[bytes[i] & 15]);
    }
}

// " rssi=-80.5" style; nothing for NaN (no signal report).
void signalNote(const char* label, float value) {
    if (notANumber(value)) return; // not isnan(): -Ofast folds it (lxmf_receive.h)
    const long t = lroundf(value * 10.0f);
    char text[24];
    snprintf(text, sizeof(text), "%s%s%ld.%ld", label, t < 0 ? "-" : "", labs(t) / 10, labs(t) % 10);
    Serial.print(text);
}

// Announces from other destinations: kind, hops, signal and, for lxmf.delivery, the
// display name. Runs in the RNS task (Transport::inbound), after Transport validated the
// signature and remembered the identity.
class AnnounceReport : public RNS::AnnounceHandler {
public:
    AnnounceReport() : RNS::AnnounceHandler(nullptr) {} // every aspect

    void received_announce(const RNS::Bytes& destination, const RNS::Identity& identity,
                           const RNS::Bytes& appData) override {
        report(destination, identity, appData, nullptr);
    }
    void received_announce(const RNS::Bytes& destination, const RNS::Identity& identity,
                           const RNS::Bytes& appData, const RNS::Packet& packet) override {
        report(destination, identity, appData, &packet);
    }

private:
    static const char* kind(const RNS::Bytes& destination, const RNS::Identity& identity) {
        static const char* const names[] = {"lxmf.delivery", "lxmf.propagation", "nomadnetwork.node"};
        if (!identity) return "unknown";
        for (const char* name : names)
            if (destination == RNS::Destination::hash_from_name_and_identity(name, identity)) return name;
        return "other";
    }

    void report(const RNS::Bytes& destination, const RNS::Identity& identity,
                const RNS::Bytes& appData, const RNS::Packet* packet) {
        ++heardCount;
        remember(destination, identity, appData, packet);
        if (!Serial) return;
        const char* aspect = kind(destination, identity);
        hexNote("# RNS ANNOUNCE heard dest=", destination.data(), destination.size());
        Serial.print(" aspect=");
        Serial.print(aspect);
        if (packet) {
            Serial.print(" hops=");
            Serial.print(packet->hops());
            signalNote(" rssi=", packet->rssi());
            signalNote(" snr=", packet->snr());
        }
        char name[33];
        if (!strcmp(aspect, "lxmf.delivery") && appData &&
            lxmfDisplayName(appData.data(), appData.size(), name, sizeof(name))) {
            Serial.print(" name=\"");
            Serial.print(name);
            Serial.print('"');
        }
        Serial.println();
    }

    // The watch's announce feed (15 Dec 2026): lxmf.delivery only.
    static void remember(const RNS::Bytes& destination, const RNS::Identity& identity,
                         const RNS::Bytes& appData, const RNS::Packet* packet) {
        if (destination.size() != 16 || !identity ||
            destination != RNS::Destination::hash_from_name_and_identity("lxmf.delivery", identity))
            return;
        HeardInfo h;
        memcpy(h.hash, destination.data(), 16);
        if (appData) lxmfDisplayName(appData.data(), appData.size(), h.name, sizeof(h.name));
        h.time = timeKnown ? static_cast<uint32_t>(RNS::Utilities::OS::time()) : 0;
        h.ms = millis();
        if (packet) {
            h.hops = packet->hops();
            const float rssi = packet->rssi(), snr = packet->snr();
            if (rssi > -128 && rssi < 0) h.rssi = static_cast<int8_t>(rssi);
            if (snr > -32 && snr < 31) h.snrQuarter = static_cast<int8_t>(snr * 4);
        }
        taskENTER_CRITICAL();
        heardList.add(h);
        taskEXIT_CRITICAL();
        if (heardSink) heardSink(h.hash);
    }
};

void noteIn(const char* text) {
    if (!Serial) return;
    Serial.print("# LXMF IN ");
    Serial.println(text);
}

// A verified exchange (message checked, or our message proved): keep the contact.
void contactSeen(const uint8_t destination[16]) {
    if (!contactBook.save) return;
    ContactInfo c;
    const uint32_t now = timeKnown ? static_cast<uint32_t>(RNS::Utilities::OS::time()) : 0;
    if (!contactFromKnown(destination, now, c)) return;
    const Result r = contactBook.save(c);
    if (!Serial) return;
    hexNote(r == Result::Stored      ? "# CONTACT saved "
            : r == Result::Duplicate ? "# CONTACT known (unchanged) "
                                     : "# CONTACT not saved (flash) ",
            destination, 16);
    Serial.print(" name=\"");
    Serial.print(c.name);
    Serial.println('"');
}

void announce(RNS::Destination& delivery, RnsStatus& s, const char* why) {
    uint8_t data[64];
    const size_t size = lxmfAnnounceData(nodeName, data, sizeof(data));
    const uint32_t before = loraCounters().packetsOut;
    delivery.announce(RNS::Bytes(data, size));
    const bool sent = loraCounters().packetsOut != before;
    s.lastAnnounceMs = millis() | 1; // 0 means "never"
    if (sent) ++s.announced;
    if (sent && !timeKnown) announcedWithoutTime = true;
    measure(s);
    publish(s);
    if (!Serial) return;
    Serial.print(sent ? "# RNS ANNOUNCE sent (" : "# RNS ANNOUNCE not sent (");
    Serial.print(why);
    hexNote(") delivery=", s.delivery, 16);
    Serial.print(" name=\"");
    Serial.print(nodeName);
    Serial.println('"');
}

void fail(RnsStatus& s, const char* what) {
    s.state = RnsStatus::Failed;
    snprintf(s.error, sizeof(s.error), "%s", what ? what : "unknown");
    measure(s);
    publish(s);
    if (Serial) {
        Serial.print("# RNS FAILED ");
        Serial.println(s.error);
    }
}

void run(void*) {
    RnsStatus s;
    s.state = RnsStatus::Starting;
    publish(s);
    RNS::set_log_callback(onLog);
    RNS::loglevel(RNS::LOG_INFO);
    // Transport::start needs a registered filesystem (cache directory, transport identity)
    // and aborts half-way without one. Nothing is stored yet: the no-op filesystem gives
    // an ephemeral transport identity per boot, fine for an endpoint (transport mode off).
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    // The radio task sets up the SX1262 in parallel; the interface goes online with it.
    radioStart();
    try {
        // As in microReticulum's lora_announce example: interface first, then Reticulum.
        RNS::Interface lora(new LoraInterface());
        lora.mode(RNS::Type::Interface::MODE_FULL);
        RNS::Transport::register_interface(lora);
        lora.start();

        RNS::Reticulum reticulum;
        reticulum.start();

        // microReticulum hands the X25519 bytes to Curve25519::eval as they are; Python
        // RNS (cryptography) clamps the scalar per RFC 7748. The clamped copy makes the
        // identity equal deriveAddress() and Python RNS (test-host.sh --rns checks this).
        uint8_t key[64];
        reticulumPrivateKey(pendingKey, key);
        clean(pendingKey, sizeof(pendingKey));
        RNS::Identity identity(false);
        const bool loaded = identity.load_private_key(RNS::Bytes(key, sizeof(key)));
        clean(key, sizeof(key));
        if (!loaded) return fail(s, "load_private_key failed");

        RNS::Destination delivery(identity, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        if (identity.hash().size() != 16 || delivery.hash().size() != 16)
            return fail(s, "unexpected hash size");
        memcpy(s.identity, identity.hash().data(), 16);
        memcpy(s.delivery, delivery.hash().data(), 16);
        s.match = !memcmp(s.identity, expected.identity, 16) &&
                  !memcmp(s.delivery, expected.delivery, 16);
        RNS::Transport::register_announce_handler(RNS::HAnnounceHandler(new AnnounceReport()));
        // Packets, links and link resources for lxmf.delivery; also sets the default
        // app data, so path responses keep the display name (lxmf_service.cpp).
        // Saved contacts first: the sender then knows their keys at once.
        const unsigned restored = contactBook.restore ? contactBook.restore(contactRemember) : 0;
        s.restored = restored;
        if (Serial) {
            Serial.print("# CONTACT restored ");
            Serial.println(restored);
        }
        lxmfServe(delivery, nodeName, inboxPut, noteIn, contactSeen, blockedSender);
        LxmfSender lxmfSender(identity, delivery, outbox, noteOut, SenderTiming(), contactSeen);
        sender = &lxmfSender;
        BeaconSender beacon(identity, delivery, noteOut, BeaconTiming(), contactSeen);
        beaconSender = &beacon;
        LxmfLinkSender linkSender(identity, delivery, noteLink, linkDone);
        uint32_t polled = millis();
        s.state = RnsStatus::Running;
        measure(s);
        publish(s);
        if (Serial) {
            hexNote("# RNS RUNNING identity=", s.identity, 16);
            hexNote(" delivery=", s.delivery, 16);
            Serial.println(s.match ? " match=1" : " match=0 (differs from INFO)");
        }

        const uint32_t started = millis();
        bool firstAnnounce = true;
        for (;;) {
            reticulum.loop();
            taskENTER_CRITICAL();
            const uint32_t given = pendingTime, givenAt = pendingTimeAt;
            pendingTime = 0;
            taskEXIT_CRITICAL();
            if (given) {
                applyTime(given, givenAt);
                measure(s);
                publish(s);
            }
            if (namePending) {
                taskENTER_CRITICAL();
                memcpy(nodeName, pendingName, sizeof(nodeName));
                namePending = false;
                taskEXIT_CRITICAL();
                lxmfSetDisplayName(delivery, nodeName);
                announceAfterName = true;
                if (Serial) {
                    Serial.print("# RNS NAME \"");
                    Serial.print(nodeName);
                    Serial.println("\" (announced as soon as allowed)");
                }
            }
            const bool spaced = !s.lastAnnounceMs || millis() - s.lastAnnounceMs >= AnnounceSpacingMs;
            if (announceWanted) {
                announceWanted = false;
                firstAnnounce = false;
                announceAfterTime = false;
                announce(delivery, s, "on request");
            } else if (firstAnnounce && radioReady() && millis() - started >= FirstAnnounceMs) {
                firstAnnounce = false;
                announceAfterTime = false;
                announce(delivery, s, "after start");
            } else if (announceAfterTime && radioReady() && spaced) {
                announceAfterTime = false;
                announce(delivery, s, "after time set");
            } else if (announceAfterName && radioReady() && spaced) {
                announceAfterName = false;
                announce(delivery, s, "new name");
            }
            if (pulsePending) {
                static uint8_t telemetry[BeaconTelemetryMax];
                static uint8_t to[BeaconRecipientsMax][16];
                taskENTER_CRITICAL();
                const size_t size = pulseSize;
                const unsigned count = pulseCount;
                memcpy(telemetry, pulseTelemetry, size);
                memcpy(to, pulseTo, 16 * count);
                pulsePending = false;
                taskEXIT_CRITICAL();
                beacon.start(telemetry, size, to, count);
                measure(s);
                publish(s);
            }
            voiceNodePoll(); // a few Opus packets of a recording from the watch, if one is waiting
            if (audioPending && !linkSender.busy()) {
                const bool started = linkSender.start(audioId, audioTo, nullptr, 0, audioFields, audioFieldsSize);
                audioPending = false;
                if (!started) linkBusy = false;
            }
            if (millis() - polled >= SendPollMs) {
                polled = millis();
                if (radioReady()) {
                    lxmfSender.poll(polled, timeKnown);
                    beacon.poll(polled, timeKnown);
                    linkSender.poll(polled, timeKnown);
                    lxmfServicePoll();
                }
            }
            if (++s.loops % PublishEvery == 0) {
                measure(s);
                publish(s);
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    } catch (const std::exception& e) {
        sender = nullptr; // it lived in the try block
        beaconSender = nullptr;
        fail(s, e.what());
    } catch (...) {
        sender = nullptr;
        beaconSender = nullptr;
        fail(s, "unknown exception");
    }
}

// The task never returns: after a failure it stays parked, so its status stays readable.
void task_main(void* arg) {
    run(arg);
    for (;;) vTaskDelay(portMAX_DELAY);
}
}

bool rnsStart(const uint8_t privateKey[64], const PublicAddress& addresses, InboxPut inbox, Outbox queued,
              ContactBook contacts, Blocked blocked) {
    if (task || !privateKey) return false;
    memcpy(pendingKey, privateKey, sizeof(pendingKey));
    expected = addresses;
    inboxPut = inbox;
    outbox = queued;
    contactBook = contacts;
    blockedSender = blocked;
    if (xTaskCreate(task_main, "rns", RnsStackWords, nullptr, TASK_PRIO_LOW, &task) != pdPASS) {
        clean(pendingKey, sizeof(pendingKey));
        task = nullptr;
        RnsStatus s;
        fail(s, "task not created");
        return false;
    }
    return true;
}

RnsStatus rnsStatus() {
    taskENTER_CRITICAL();
    RnsStatus copy = shared;
    taskEXIT_CRITICAL();
    return copy;
}

bool rnsSetName(const char* utf8, size_t length) {
    if (!nodeNameValid(reinterpret_cast<const uint8_t*>(utf8), length)) return false;
    taskENTER_CRITICAL();
    if (!task) {
        memcpy(nodeName, utf8, length);
        nodeName[length] = 0;
    } else {
        memcpy(pendingName, utf8, length);
        pendingName[length] = 0;
        namePending = true;
    }
    memcpy(sharedName, utf8, length);
    sharedName[length] = 0;
    taskEXIT_CRITICAL();
    return true;
}

void rnsName(char* out, size_t cap) {
    if (!out || !cap) return;
    taskENTER_CRITICAL();
    size_t i = 0;
    for (; i + 1 < cap && sharedName[i]; ++i) out[i] = sharedName[i];
    out[i] = 0;
    taskEXIT_CRITICAL();
}

unsigned rnsHeardCount() {
    taskENTER_CRITICAL();
    const unsigned n = heardList.count();
    taskEXIT_CRITICAL();
    return n;
}

bool rnsHeard(unsigned index, HeardInfo& out) {
    taskENTER_CRITICAL();
    const bool ok = heardList.at(index, out);
    taskEXIT_CRITICAL();
    return ok;
}

bool rnsBeaconPulse(const uint8_t* telemetry, size_t size, const uint8_t (*to)[16], unsigned count) {
    if (!task || !telemetry || !size || size > sizeof(pulseTelemetry) || !to || !count || count > BeaconRecipientsMax)
        return false;
    if (rnsStatus().state != RnsStatus::Running) return false;
    taskENTER_CRITICAL();
    memcpy(pulseTelemetry, telemetry, size);
    pulseSize = size;
    memcpy(pulseTo, to, 16 * count);
    pulseCount = count;
    pulsePending = true;
    taskEXIT_CRITICAL();
    return true;
}

AudioRequest rnsSendAudio(const uint8_t id[16], const uint8_t destination[16], uint8_t mode, const uint8_t* data,
                          size_t size) {
    if (!id || !destination || !data || !size || size > AudioMax) return AudioRequest::Invalid;
    if (!task || rnsStatus().state != RnsStatus::Running) return AudioRequest::NotRunning;
    taskENTER_CRITICAL();
    const bool busy = audioPending || linkBusy;
    if (!busy) linkBusy = true; // claimed: the buffer is the loop task's until audioPending
    taskEXIT_CRITICAL();
    if (busy) return AudioRequest::Busy;
    const size_t n = lxmfAudioFields(mode, data, size, audioFields, sizeof(audioFields));
    if (!n) {
        linkBusy = false;
        return AudioRequest::Invalid;
    }
    audioFieldsSize = n;
    memcpy(audioId, id, 16);
    memcpy(audioTo, destination, 16);
    audioPending = true;
    return AudioRequest::Taken;
}

void rnsSetAudioDone(AudioDone done) {
    audioDone = done;
}

void rnsSetHeardSink(HeardSink sink) {
    heardSink = sink;
}

bool rnsSetTime(uint32_t unixSeconds) {
    if (unixSeconds < TimeMin || unixSeconds >= TimeMax) return false;
    taskENTER_CRITICAL();
    pendingTime = unixSeconds;
    pendingTimeAt = millis();
    taskEXIT_CRITICAL();
    return true;
}

AnnounceRequest rnsAnnounce(uint32_t* waitSeconds) {
    const RnsStatus s = rnsStatus();
    if (s.state != RnsStatus::Running) return AnnounceRequest::NotRunning;
    if (!radioReady()) return AnnounceRequest::NoRadio;
    const uint32_t since = millis() - s.lastAnnounceMs;
    if (s.lastAnnounceMs && since < AnnounceSpacingMs) {
        if (waitSeconds) *waitSeconds = (AnnounceSpacingMs - since + 999) / 1000;
        return AnnounceRequest::TooSoon;
    }
    announceWanted = true;
    return AnnounceRequest::Queued;
}
}
