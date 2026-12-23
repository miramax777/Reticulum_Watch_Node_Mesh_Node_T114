#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include <InternalFileSystem.h>
#include <bluefruit.h>
#include <flash/flash_nrf5x.h>
#include <nrf_sdm.h>
#include <nrf_soc.h>
#include <cxxabi.h>
#include <stdexcept>
#include "address.h"
#include "battery.h"
#include "console.h"
#include "fault_record.h"
#include "gps.h"
#include "inbox.h"
#include "ui_settings.h"
#include "lxmf_data.h"
#include "nus_link.h"
#include "radio.h"
#include "ring_flash.h"
#include "rns_lora.h"
#include "rns_node.h"
#include "screen.h"
#include "store.h"
#include "telemetry.h"
#include "telemetry_settings.h"
#include "beacon.h"
#include "lxmf_service.h"
#include "positions.h"
#include "voice.h"
#include "voice_clip.h"
#include "voice_node.h"
#if !defined(ARDUINO_HT_N5262) || !defined(NRF52840_XXAA)
#error This firmware requires the Heltec HT-n5262 T114 board profile
#endif

extern "C" uint8_t __queue_start[];
extern "C" uint8_t __ring_start[];
namespace {
using namespace reticulim;

// Boot and fault diagnostics, kept from the bench runs of 24 Nov 2026 (firmware/README.md,
// "Main T114 firmware · first run on the board"):
// - The current stage is kept in POWER->GPREGRET2, which survives a reset (GPREGRET
//   belongs to the bootloader). If a boot stops inside a stage, the next boot skips
//   initialisation (safe mode), so USB comes up and the terminal shows where it stopped.
// - HardFault_Handler records the fault (PC, LR, fault status) in RAM and resets.
// - The boot summary is printed whenever a USB terminal attaches, so no boot wait.
// - Heavy initialisation runs in its own task: setup() runs in the Arduino loop task,
//   whose 4 KB stack overflowed during boot (5.6 KB needed) and corrupted the heap.
enum : uint8_t { StageStore = 0xb1, StageFlash = 0xb2, StageRng = 0xb3, StageAddress = 0xb4,
                 StageInbox = 0xb5, StageCommand = 0xb9, StageBle = 0xba, StageBleStart = 0xbb };
constexpr uint8_t FaultMark = 0xf0;
const char* stageName(uint32_t code) {
    switch (code) {
    case StageStore: return "store-open";
    case StageFlash: return "flash-program";
    case StageRng: return "rng";
    case StageAddress: return "address";
    case StageInbox: return "ring-mount";
    case StageCommand: return "command";
    case StageBle: return "ble-begin";
    case StageBleStart: return "ble-start";
    default: return nullptr;
    }
}
const char Banner[] = "RETICULIM T114 / queue + BLE NUS L4 + RNS LoRa + LXMF + ring log + contacts + screen + GPS + events";
bool booting;
bool terminalWasOpen;
char bootHeader[200];
char faultReport[2][120];
char bootReport[160] = "BOOT not finished";

bool softDeviceEnabled() {
    uint8_t sd = 0;
    return sd_softdevice_is_enabled(&sd) == NRF_SUCCESS && sd;
}

// POWER is restricted while the SoftDevice runs; use its API for GPREGRET2 (id 1) then.
void setMarker(uint8_t code) {
    if (softDeviceEnabled()) {
        sd_power_gpregret_clr(1, 0xff);
        if (code) sd_power_gpregret_set(1, code);
    } else {
        NRF_POWER->GPREGRET2 = code;
    }
}

// Silent marker; during boot it is also printed if a terminal is already attached.
void stage(uint8_t code) {
    setMarker(code);
    if (!booting || !Serial) return;
    Serial.print("BOOT stage ");
    Serial.println(stageName(code));
    Serial.flush();
}

// The record sits at a fixed RAM address outside .data/.bss and below the 2 KB main stack
// (0x2003F800), so it survives NVIC_SystemReset unless the bootloader overwrites it (then
// the check fails and nothing is reported). Since 14 Dec 2026 the heap ends below it
// (fault_record.h). text: for an uncaught exception, its task, type and what().
struct FaultRecord {
    uint32_t magic, pc, lr, xpsr, taskPc, cfsr, hfsr, bfar, mmfar, stage;
    char text[64];
    uint32_t check;
};
static_assert(sizeof(FaultRecord) <= FaultRecordSize && sizeof(FaultRecord) % 4 == 0, "fault record size");
FaultRecord* const lastFault = reinterpret_cast<FaultRecord*>(FaultRecordAddress);
constexpr uint32_t FaultMagic = 0xFA17C0DE;     // HardFault
constexpr uint32_t TerminateMagic = 0x7E9A1C0D; // std::terminate: an exception nobody caught
uint32_t faultCheck(const FaultRecord& r) {
    uint32_t x = 0x5a5a5a5a;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&r);
    for (size_t i = 0; i < offsetof(FaultRecord, check); i += 4) {
        uint32_t word;
        memcpy(&word, bytes + i, 4);
        x ^= word;
    }
    return x;
}
}

// Called from HardFault_Handler with the stacked exception frame (r0-r3, r12, lr, pc, xpsr).
// taskPc is the PC saved on the task stack: if the fault happened in an exception handler
// (for example inside a SoftDevice call), it shows which call the task was making.
// Addresses: python3 firmware/host/elf_addr.py firmware/.build/t114/t114.ino.elf <pc> <lr>
extern "C" __attribute__((used, noinline)) void reticulimFault(uint32_t* frame) {
    FaultRecord& r = *lastFault;
    r.magic = FaultMagic;
    r.pc = frame[6];
    r.lr = frame[5];
    r.xpsr = frame[7];
    r.taskPc = reinterpret_cast<uint32_t*>(__get_PSP())[6];
    r.cfsr = SCB->CFSR;
    r.hfsr = SCB->HFSR;
    r.bfar = SCB->BFAR;
    r.mmfar = SCB->MMFAR;
    r.stage = NRF_POWER->GPREGRET2;
    r.text[0] = 0;
    r.check = faultCheck(r);
    NRF_POWER->GPREGRET2 = FaultMark | (r.stage & 0x0f);
    NVIC_SystemReset();
}

// std::terminate (14 Dec 2026): the default handler of libstdc++ prints the demangled type
// name to stderr, which goes nowhere here, then abort() ends in _exit, an endless loop
// (libnosys): the node would hang with no report. Linked with
// -Wl,--wrap=_ZN9__gnu_cxx27__verbose_terminate_handlerEv (build-t114.sh), this one takes
// its place: it records the task, the (mangled) type and what() and resets, as a
// HardFault does, so the next boot shows it in the boot summary (safe mode). It also
// keeps libstdc++'s demangler (about 30 KB) out of the image.
extern "C" __attribute__((used, noinline)) void __wrap__ZN9__gnu_cxx27__verbose_terminate_handlerEv() {
    FaultRecord& r = *lastFault;
    memset(&r, 0, sizeof(r));
    r.magic = TerminateMagic;
    r.lr = reinterpret_cast<uint32_t>(__builtin_return_address(0));
    const char* task = pcTaskGetName(nullptr);
    const std::type_info* type = abi::__cxa_current_exception_type();
    const char* what = "";
    if (type) {
        try {
            throw;
        } catch (const std::exception& e) {
            what = e.what();
        } catch (...) {
        }
    }
    snprintf(r.text, sizeof(r.text), "task=%s type=%s what=%s", task ? task : "?",
             type ? type->name() : "none", what ? what : "");
    uint32_t marker = 0;
    if (softDeviceEnabled()) sd_power_gpregret_get(1, &marker);
    else marker = NRF_POWER->GPREGRET2;
    r.stage = marker & 0xff;
    r.check = faultCheck(r);
    setMarker(FaultMark | (r.stage & 0x0f));
    NVIC_SystemReset();
    for (;;) {}
}

#if defined(__thumb__)
// Replaces the empty endless loop from gcc_startup_nrf52840.S (the BSP's resetting
// handler in utility/debug.cpp is not linked into this sketch). Picks the stack that
// holds the exception frame and passes it on.
extern "C" __attribute__((naked)) void HardFault_Handler(void) {
    __asm volatile(
        "tst lr, #4          \n"
        "ite eq              \n"
        "mrseq r0, msp       \n"
        "mrsne r0, psp       \n"
        "b reticulimFault    \n");
}
#endif

namespace {
// The record of the last fault into faultReport; returns its magic (0: none).
uint32_t takeLastFault() {
    FaultRecord& r = *lastFault;
    if (r.check != faultCheck(r)) return 0;
    if (r.magic == TerminateMagic) {
        r.text[sizeof(r.text) - 1] = 0;
        snprintf(faultReport[0], sizeof(faultReport[0]),
                 "BOOT last_fault terminate: an exception nobody caught, lr=0x%08lx stage=0x%02lx",
                 (unsigned long) r.lr, (unsigned long) r.stage);
        snprintf(faultReport[1], sizeof(faultReport[1]), "BOOT last_fault %s", r.text);
        r.magic = 0;
        return TerminateMagic;
    }
    if (r.magic != FaultMagic) return 0;
    snprintf(faultReport[0], sizeof(faultReport[0]),
             "BOOT last_fault pc=0x%08lx lr=0x%08lx xpsr=0x%08lx task_pc=0x%08lx",
             (unsigned long) r.pc, (unsigned long) r.lr, (unsigned long) r.xpsr,
             (unsigned long) r.taskPc);
    snprintf(faultReport[1], sizeof(faultReport[1]),
             "BOOT last_fault cfsr=0x%08lx hfsr=0x%08lx bfar=0x%08lx mmfar=0x%08lx stage=0x%02lx",
             (unsigned long) r.cfsr, (unsigned long) r.hfsr, (unsigned long) r.bfar,
             (unsigned long) r.mmfar, (unsigned long) r.stage);
    r.magic = 0;
    return FaultMagic;
}

void printBootSummary() {
    Serial.println(bootHeader);
    for (const char* line : faultReport)
        if (line[0]) Serial.println(line);
    Serial.println(bootReport);
}

// Two 4 KB banks at base: the queue at __queue_start (t114.ld). The ring log next to it
// writes from the RNS task through its own driver (ring_flash.cpp); both hold the
// InternalFS lock while the flash is busy.
class InternalFlash : public Flash {
public:
    explicit InternalFlash(const uint8_t* base) : base_(base) {}
    const uint8_t* page(unsigned bank) const override {
        return base_ + bank * PageSize;
    }
    // The BSP erases the page and programs it in ascending order through sd_flash_*,
    // waiting for the SoC event (the queue is opened after Bluefruit.begin, so the
    // SoftDevice always runs here). Direct NVMC access is not allowed while it runs.
    // The page cache is shared with InternalFS (Bluefruit bonds), so its lock is held
    // for the whole operation. BSP errors are not reported here; Store compares the
    // page and its CRC afterwards.
    bool program(unsigned bank, const uint8_t* image) override {
        if (bank > 1) return false;
        stage(StageFlash);
        const uint32_t address = reinterpret_cast<uintptr_t>(page(bank));
        InternalFS._lockFS();
        const int cached = flash_nrf5x_write(address, image, PageSize);
        flash_nrf5x_flush();
        InternalFS._unlockFS();
        return cached == static_cast<int>(PageSize);
    }
private:
    const uint8_t* base_;
};

// The RNG belongs to the SoftDevice once it is enabled: take bytes from its pool.
// Whether the SoftDevice runs the RNG with bias correction is not yet verified.
bool softDeviceRandom(uint8_t* out, unsigned size) {
    unsigned i = 0;
    for (uint32_t start = millis(); i < size && millis() - start < 1000;) {
        uint8_t available = 0;
        if (sd_rand_application_bytes_available_get(&available) != NRF_SUCCESS) return false;
        if (!available) { delay(1); continue; }
        const uint8_t take = available < size - i ? available : size - i;
        if (sd_rand_application_vector_get(out + i, take) != NRF_SUCCESS) return false;
        i += take;
    }
    return i == size;
}

bool generateKey(uint8_t key[64]) {
    stage(StageRng);
    if (softDeviceEnabled()) return softDeviceRandom(key, 64);
    NRF_RNG->CONFIG = RNG_CONFIG_DERCEN_Enabled;
    NRF_RNG->EVENTS_VALRDY = 0;
    NRF_RNG->TASKS_START = 1;
    unsigned i = 0;
    uint32_t start = millis();
    while (i < 64 && millis() - start < 1000) {
        if (NRF_RNG->EVENTS_VALRDY) {
            key[i++] = NRF_RNG->VALUE;
            NRF_RNG->EVENTS_VALRDY = 0;
        }
    }
    NRF_RNG->TASKS_STOP = 1;
    return i == 64;
}

InternalFlash queueFlash(__queue_start);
Store queue(queueFlash);
// Since step 3c the RNS task reads the queue and marks records delivered (lxmf_send.cpp),
// while commands change it in the loop task: every access holds queueLock.
SemaphoreHandle_t queueLock;

// The signal the node last heard from a destination (its messages and announces), for the
// "signal" telemetry. Written by the RNS task, read by the loop task.
struct SignalNote {
    uint8_t hash[16];
    int8_t rssi, snrQuarter;
    bool used;
};
SignalNote signals[16];
unsigned signalNext; // the slot a new destination takes once all are used

void noteSignal(const uint8_t hash[16], int8_t rssi, int8_t snrQuarter) {
    if (rssi == SignalUnknown && snrQuarter == SignalUnknown) return;
    taskENTER_CRITICAL();
    unsigned slot = 16;
    for (unsigned i = 0; i < 16 && slot == 16; ++i)
        if (signals[i].used && !memcmp(signals[i].hash, hash, 16)) slot = i;
    for (unsigned i = 0; i < 16 && slot == 16; ++i)
        if (!signals[i].used) slot = i;
    if (slot == 16) {
        slot = signalNext;
        signalNext = (signalNext + 1) % 16;
    }
    memcpy(signals[slot].hash, hash, 16);
    signals[slot].rssi = rssi;
    signals[slot].snrQuarter = snrQuarter;
    signals[slot].used = true;
    taskEXIT_CRITICAL();
}

bool lastSignal(const uint8_t hash[16], int8_t& rssi, int8_t& snrQuarter) {
    bool found = false;
    taskENTER_CRITICAL();
    for (const SignalNote& n : signals)
        if (n.used && !memcmp(n.hash, hash, 16)) {
            rssi = n.rssi;
            snrQuarter = n.snrQuarter;
            found = true;
        }
    taskEXIT_CRITICAL();
    return found;
}

// ---- events for the watch (15 Dec 2026) --------------------------------------------------
// Lines that start with '!' and answer no command: !MSG <id> <source> (a message stored),
// !HEARD <hash> (an lxmf.delivery announce), !DLV <id> (a queued message proved),
// !GPS off|search|fix, !LOC <hash> (a position came from that sender, 20 Dec 2026),
// !NDLV <id> (a voice message given up, 22 Dec 2026: watch 0.12.0).
// Sent only on a link whose watch asked for them with EVENTS ON (app
// 0.7.0; older apps would take them for replies), and on USB after EVENTS ON there. The
// RNS task fills the queue, the loop task sends; a full queue drops (the watch syncs the
// inbox at every connect anyway).
struct NodeEvent {
    uint8_t kind;
    uint8_t a[16], b[16];
};
enum : uint8_t { EventMessage = 1, EventHeard, EventDelivered, EventGps, EventPosition, EventUndelivered };
QueueHandle_t eventQueue;
bool bleEvents, usbEvents, commandFromBle;

void pushEvent(uint8_t kind, const uint8_t* a, const uint8_t* b = nullptr) {
    if (!eventQueue) return;
    NodeEvent e = {};
    e.kind = kind;
    if (a) memcpy(e.a, a, 16);
    if (b) memcpy(e.b, b, 16);
    xQueueSend(eventQueue, &e, 0);
}

bool outboxPending(unsigned index, Message& out) {
    if (!queueLock) return false;
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Message* m = queue.pending(index);
    if (m) out = *m;
    xSemaphoreGive(queueLock);
    return m != nullptr;
}

// A telemetry request the sender gave up on (RequestTries, lxmf_send.h): cancelled.
Result outboxExpired(const uint8_t id[16]) {
    if (!queueLock) return Result::Io;
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Result r = queue.cancel(id);
    xSemaphoreGive(queueLock);
    return r;
}

Result outboxDelivered(const uint8_t id[16]) {
    if (!queueLock) return Result::Io;
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Result r = queue.markDelivered(id);
    xSemaphoreGive(queueLock);
    if (r == Result::Delivered) pushEvent(EventDelivered, id);
    return r;
}
// The ring log (30 Nov 2026; ring.h, t114.ld): received LXMF messages with their whole
// text (inbox.h), later contacts. Written by the RNS task (lxmf_receive.cpp), read and
// changed by commands in the loop task: every access holds ringLock.
constexpr unsigned RingSectors = 13; // 52 KB, 0xDE000..0xEB000 (t114.ld checks the size)
InternalRingFlash ringFlash(__ring_start, RingSectors);
Ring ringLog(ringFlash);
Inbox inbox(ringLog);
Contacts contacts(ringLog); // step 4 of the store, 11 Dec 2026
Blocklist blocklist(ringLog); // 13 Dec 2026
SemaphoreHandle_t ringLock;
PublicAddress address;
bool online;

// Contacts for the RNS task (rns_node.cpp): saved after verified exchanges, restored at
// start (apply hands each one to Reticulum, under the ring lock).
Result contactSave(const ContactInfo& c) {
    if (!ringLock) return Result::Io;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const Result r = contacts.touch(c);
    xSemaphoreGive(ringLock);
    return r;
}

unsigned contactRestore(bool (*apply)(const ContactInfo&)) {
    if (!ringLock || !apply) return 0;
    unsigned n = 0;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    contacts.each([&](const ContactInfo& c) {
        n += apply(c);
        return true;
    });
    xSemaphoreGive(ringLock);
    return n;
}

// Counts for the node's screen (loop task).
void screenInfo(ScreenInfo& info) {
    info.watch = bleConnected();
    rnsName(info.name, sizeof(info.name));
    const GpsState g = gpsState(); // loop task, as gpsPoll
    info.gps = g.enabled;
    info.gpsFix = g.current;
    if (!ringLock || !ringLog.ready()) return;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    info.messages = inbox.count();
    info.contacts = contacts.count();
    xSemaphoreGive(ringLock);
}

// RNS task: is this sender blocked (its message is dropped unread)?
bool isBlocked(const uint8_t source[16]) {
    if (!ringLock) return false;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool b = blocklist.contains(source);
    xSemaphoreGive(ringLock);
    return b;
}

Result inboxPut(const InboxEntry& entry) {
    if (!ringLock) return Result::Io;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const Result r = inbox.put(entry);
    xSemaphoreGive(ringLock);
    if (entry.source) noteSignal(entry.source, entry.rssi, entry.snr);
    if (r == Result::Stored) pushEvent(EventMessage, entry.id, entry.source);
    return r;
}

// Last known positions of others (20 Dec 2026, positions.h): the RNS task adds, the loop
// task reads, in short critical sections (copies of a few dozen bytes).
PositionBook positions;

void positionHeard(const uint8_t source[16], const Position& position, bool verified) {
    PositionEntry e;
    memcpy(e.hash, source, 16);
    e.position = position;
    e.received = rnsStatus().clock;
    e.verified = verified;
    taskENTER_CRITICAL();
    positions.add(e);
    taskEXIT_CRITICAL();
    pushEvent(EventPosition, source);
}

// RNS task: an lxmf.delivery announce came in (rns_node.cpp keeps the list).
void heardAnnounce(const uint8_t hash[16]) {
    HeardInfo h;
    if (rnsHeard(0, h) && !memcmp(h.hash, hash, 16)) noteSignal(hash, h.rssi, h.snrQuarter);
    pushEvent(EventHeard, hash);
}
// Protocol v0 (firmware/t114/console.*): the same commands on USB and on the BLE link.
// Both are handled here in the loop task, so the queue sees one caller at a time.
LineReader usbReader, bleReader;
Reply reply;
uint32_t bleSeen;

// RNS <state> ...: Reticulum task status (step 3a). Not part of console.cpp because it
// depends on the firmware; same reply rules (one line).
void rnsReply() {
    static const char* const names[] = {"OFF", "STARTING", "RUNNING", "FAILED"};
    const RnsStatus s = rnsStatus();
    reply.clear();
    reply.put("RNS ");
    reply.put(names[s.state]);
    if (s.state == RnsStatus::Failed) {
        reply.put(" ");
        reply.put(s.error);
        return;
    }
    if (s.state != RnsStatus::Running) return;
    reply.put(s.match ? " match=1 identity=" : " match=0 identity=");
    reply.hex(s.identity, 16);
    reply.put(" delivery=");
    reply.hex(s.delivery, 16);
    char numbers[160];
    snprintf(numbers, sizeof(numbers),
             " heap_used=%lu heap_total=%lu stack_free=%lu loops=%lu announced=%lu heard=%lu received=%lu",
             (unsigned long) s.heapUsed, (unsigned long) s.heapTotal,
             (unsigned long) s.stackFree, (unsigned long) s.loops,
             (unsigned long) s.announced, (unsigned long) s.heard, (unsigned long) s.received);
    reply.put(numbers);
    snprintf(numbers, sizeof(numbers), " sent=%lu delivered=%lu contacts_restored=%lu", (unsigned long) s.sent,
             (unsigned long) s.delivered, (unsigned long) s.restored);
    reply.put(numbers);
    if (s.clock) {
        snprintf(numbers, sizeof(numbers), " time=%lu", (unsigned long) s.clock);
        reply.put(numbers);
    } else {
        reply.put(" time=unset");
    }
}

// TIME <Unix seconds>: the watch's clock for Reticulum (step 3c). Reply TIME OK <seconds>.
void timeReply(const char* digits) {
    reply.clear();
    uint64_t value = 0;
    size_t n = 0;
    for (; digits[n]; ++n) {
        if (digits[n] < '0' || digits[n] > '9' || n >= 10) {
            reply.put("ERR INVALID");
            return;
        }
        value = value * 10 + static_cast<uint64_t>(digits[n] - '0');
    }
    if (!n || value > 0xffffffffULL || !rnsSetTime(static_cast<uint32_t>(value))) {
        reply.put("ERR INVALID");
        return;
    }
    reply.put("TIME OK ");
    reply.put(digits);
}

// "-80.5" from tenths.
void putTenths(const char* label, int value) {
    char text[32];
    snprintf(text, sizeof(text), "%s%s%d.%d", label, value < 0 ? "-" : "", abs(value) / 10,
             abs(value) % 10);
    reply.put(text);
}

// RADIO <state> ...: radio task and LoRa interface counters (step 3b).
void radioReply() {
    static const char* const names[] = {"OFF", "STARTING", "READY", "FAILED"};
    const RadioStatus r = radioStatus();
    const LoraCounters c = loraCounters();
    reply.clear();
    reply.put("RADIO ");
    reply.put(names[r.state]);
    char text[320]; // with every counter at 10 digits still below LineMax (480) in total
    if (r.state == RadioStatus::Failed) {
        snprintf(text, sizeof(text), " code=%d", r.error);
        reply.put(text);
        return;
    }
    if (r.state != RadioStatus::Ready) return;
    snprintf(text, sizeof(text),
             " freq=%lu bw=%lu sf=%u cr=4/%u txp=%d rx=%lu crc=%lu rx_err=%lu rx_drop=%lu"
             " tx=%lu tx_fail=%lu duty_block=%lu air_ms=%lu/%lu in=%lu out=%lu not_sent=%lu"
             " split_drop=%lu stack_free=%lu",
             (unsigned long) r.settings.frequency, (unsigned long) r.settings.bandwidth,
             r.settings.sf, r.settings.cr, r.settings.txPower,
             (unsigned long) r.rxFrames, (unsigned long) r.rxCrc, (unsigned long) r.rxErrors,
             (unsigned long) r.rxDropped, (unsigned long) r.txFrames,
             (unsigned long) r.txFailed, (unsigned long) r.txDutyBlocked,
             (unsigned long) r.airtimeMs, (unsigned long) r.airtimeLimitMs,
             (unsigned long) c.packetsIn, (unsigned long) c.packetsOut,
             (unsigned long) c.notSent, (unsigned long) c.splitDropped,
             (unsigned long) r.stackFree);
    reply.put(text);
    if (r.heard) {
        putTenths(" rssi=", r.rssiTenths);
        putTenths(" snr=", r.snrTenths);
    }
    if (r.lastTxExpectedMs) { // measured/computed time on air of the last frame
        snprintf(text, sizeof(text), " last_tx_ms=%lu/%lu irq=0x%04x pkt=%u rl_toa_us=%ld tx_short=%lu",
                 (unsigned long) r.lastTxMs, (unsigned long) r.lastTxExpectedMs, r.lastTxIrq,
                 r.packetType, (long) r.radiolibToaUs, (unsigned long) r.txShort);
        reply.put(text);
    }
}

// Radio settings on the ring (record ring::Config, kind ConfigRadio); defaults without one.
RadioSettings storedRadio() {
    RadioSettings s;
    if (!ringLock || !ringLog.ready()) return s;
    const uint8_t key = ConfigRadio;
    uint8_t data[RadioRecordSize];
    RecordRef r;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    if (ringLog.find(ring::Config, &key, r) && r.size >= RadioRecordSize && ringLog.read(r, 0, data, sizeof(data)))
        radioSettingsUnpack(data, sizeof(data), s);
    xSemaphoreGive(ringLock);
    return s;
}

bool saveRadio(const RadioSettings& s) {
    if (!ringLock || !ringLog.ready()) return false;
    uint8_t data[RadioRecordSize];
    radioSettingsPack(s, data);
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool ok = ringLog.replace(ring::Config, data, sizeof(data));
    xSemaphoreGive(ringLock);
    return ok;
}

bool hexDecode(const char* s, uint8_t* out, size_t size); // below

// The display name on the ring (record ring::Config, kind ConfigName): name size | UTF-8.
constexpr uint8_t ConfigName = 2;

void loadName() {
    if (!ringLock || !ringLog.ready()) return;
    const uint8_t key = ConfigName;
    uint8_t data[2 + NodeNameMax];
    RecordRef r;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool found = ringLog.find(ring::Config, &key, r) && r.size >= 3 && r.size <= sizeof(data) &&
                       ringLog.read(r, 0, data, r.size);
    xSemaphoreGive(ringLock);
    if (found && data[1] == r.size - 2) rnsSetName(reinterpret_cast<const char*>(data + 2), data[1]);
}

// NAME: the display name in announces; NAME <text>: a new one (UTF-8, Cyrillic too since
// 13 Dec 2026); NAME hex:<UTF-8 as hex>: the same from a client that sends ASCII only (the
// watch). Applied at once (announced as soon as the spacing allows) and saved. Reply:
// NAME <hex> "<text>" (" unsaved" if the flash write failed), ERR INVALID.
void nameReply(const char* args) {
    reply.clear();
    char name[NodeNameMax + 1];
    if (args) {
        uint8_t bytes[NodeNameMax];
        size_t size = 0;
        if (!strncmp(args, "hex:", 4)) {
            const size_t digits = strlen(args + 4);
            size = digits / 2;
            if (digits % 2 || size > NodeNameMax || !hexDecode(args + 4, bytes, size)) size = 0;
        } else {
            size = strlen(args);
            if (size <= NodeNameMax) memcpy(bytes, args, size);
            else size = 0;
        }
        if (!nodeNameValid(bytes, size)) {
            reply.put("ERR INVALID");
            return;
        }
        rnsSetName(reinterpret_cast<const char*>(bytes), size);
        bool saved = false;
        if (ringLock && ringLog.ready()) {
            uint8_t data[2 + NodeNameMax] = {ConfigName, static_cast<uint8_t>(size)};
            memcpy(data + 2, bytes, size);
            xSemaphoreTake(ringLock, portMAX_DELAY);
            saved = ringLog.replace(ring::Config, data, static_cast<uint32_t>(2 + size));
            xSemaphoreGive(ringLock);
        }
        memcpy(name, bytes, size);
        name[size] = 0;
        reply.put("NAME ");
        reply.hex(bytes, size);
        reply.put(" \"");
        reply.put(name);
        reply.put(saved ? "\"" : "\" unsaved");
        return;
    }
    rnsName(name, sizeof(name));
    reply.put("NAME ");
    reply.hex(reinterpret_cast<const uint8_t*>(name), strlen(name));
    reply.put(" \"");
    reply.put(name);
    reply.put("\"");
}

// Light settings (ui_settings.h): LED brightness and silent mode, loop task.
UiSettings uiNow;

void loadUi() {
    if (!ringLock || !ringLog.ready()) return;
    const uint8_t key = ConfigUi;
    uint8_t data[UiRecordSize];
    RecordRef r;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    // 4 bytes: version 1, before gps
    const size_t size = ringLog.find(ring::Config, &key, r) ? (r.size < sizeof(data) ? r.size : sizeof(data)) : 0;
    if (size >= 4 && ringLog.read(r, 0, data, size)) uiSettingsUnpack(data, size, uiNow);
    xSemaphoreGive(ringLock);
}

bool saveUi(const UiSettings& u) {
    if (!ringLock || !ringLog.ready()) return false;
    uint8_t data[UiRecordSize];
    uiSettingsPack(u, data);
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool ok = ringLog.replace(ring::Config, data, sizeof(data));
    xSemaphoreGive(ringLock);
    return ok;
}

// CONFIG: the settings in use; SET key=value ...: new ones, applied at once and saved.
// Radio keys as radio_settings.h, light keys led=0..100 and silent=0|1 (ui_settings.h),
// "defaults" for all. Reply to both: CONFIG freq=... bw=... sf=... cr=... txp=... air=...
// rule=... warn=... led=... silent=... battery=<percent>%/<mV>mV; ERR INVALID <token or
// field>, ERR RADIO <RadioLib code>; " unsaved" at the end if the flash write failed
// (applied anyway, lost at the next boot).
void configReply(const char* args) {
    reply.clear();
    RadioSettings s = radioSettings();
    UiSettings u = uiNow;
    char text[160];
    bool saved = true;
    if (args) {
        const char* bad = nullptr;
        if (!settingsParse(args, s, u, &bad)) {
            const char* end = bad ? strchr(bad, ' ') : nullptr;
            snprintf(text, sizeof(text), "ERR INVALID %.*s", bad ? (end ? (int) (end - bad) : 40) : 0, bad ? bad : "");
            reply.put(text);
            return;
        }
        if (const char* field = radioSettingsError(s)) {
            reply.put("ERR INVALID ");
            reply.put(field);
            return;
        }
        if (s != radioSettings()) {
            int16_t error = 0;
            if (!radioApply(s, &error)) {
                snprintf(text, sizeof(text), "ERR RADIO %d", error);
                reply.put(text);
                return;
            }
            saved = saveRadio(s);
            if (Serial) {
                Serial.print("# RADIO settings applied: ");
                radioSettingsText(s, text, sizeof(text));
                Serial.println(text);
            }
        }
        if (u != uiNow) {
            uiNow = u;
            screenSetSilent(u.silent);
            gpsSetEnabled(u.gps);
            saved = saveUi(u) && saved;
        }
    }
    radioSettingsText(s, text, sizeof(text));
    reply.put("CONFIG ");
    reply.put(text);
    uiSettingsText(uiNow, text, sizeof(text));
    reply.put(" ");
    reply.put(text);
    // The battery (13 Dec 2026): charge estimated from the cell voltage (battery_level.h).
    const Battery b = batteryRead();
    snprintf(text, sizeof(text), " battery=%u%%/%umV", b.percent, b.mv);
    reply.put(text);
    if (!saved) reply.put(" unsaved");
}

// The green LED (13 Dec 2026): blinks only while received messages wait in the inbox
// (until DONE), brightness from uiNow.led through PWM, dark in silent mode. Replaces the
// heartbeat of step 1 ("main loop alive").
constexpr uint32_t LedPeriodMs = 2000, LedOnMs = 120, InboxCheckMs = 1000;
// The LED is lit by a LOW pin (seen on the board 13 Dec: PWM 0 kept it fully on; Meshtastic's
// T114 variant has LED_STATE_ON 0), not HIGH as the Heltec variant's LED_STATE_ON 1 says.
constexpr bool LedActiveLow = true;
constexpr uint8_t LedOffLevel = LedActiveLow ? HIGH : LOW;

// duty 0..255 of light. Dark: the pin goes back to GPIO at the off level and the PWM module
// stops when nothing else uses it (a running PWM keeps the 16 MHz clock on).
void ledOutput(uint8_t duty) {
    if (duty) {
        analogWrite(LED_BUILTIN, LedActiveLow ? 255 - duty : duty);
        return;
    }
    for (int i = 0; i < HWPWM_MODULE_NUM; ++i) {
        if (HwPWMx[i]->checkPin(LED_BUILTIN)) {
            HwPWMx[i]->removePin(LED_BUILTIN);
            if (!HwPWMx[i]->usedChannelCount()) HwPWMx[i]->stop();
        }
    }
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, LedOffLevel);
}

// 21 Dec 2026: the LED stayed lit after the queue was written (the cancelled telemetry
// request). InternalFileSystem's flash cache shows every flush on the LED
// (libraries/InternalFileSytem/src/flash/flash_cache.c: ledOn(LED_BUILTIN) before the erase,
// ledOff after it) with the Heltec variant's LED_STATE_ON 1, the wrong way round on the T114:
// its "off" is LOW, which lights the LED, and ledPoll wrote the pin only on a change. So
// while the LED should be dark its off level is put back every LedRestoreMs (the queue and
// the bonds are written through that cache; the ring is not).
constexpr uint32_t LedRestoreMs = 1000;

void ledPoll() {
    static uint32_t checked, restored;
    static bool unread, started;
    static int lastDuty = -1;
    const uint32_t now = millis();
    if (!started || now - checked >= InboxCheckMs) {
        started = true;
        checked = now;
        if (ringLock && ringLog.ready()) {
            xSemaphoreTake(ringLock, portMAX_DELAY);
            unread = inbox.count() > 0;
            xSemaphoreGive(ringLock);
        }
    }
    const bool on = unread && !uiNow.silent && now % LedPeriodMs < LedOnMs;
    const int duty = on ? ledDuty(uiNow.led) : 0;
    if (duty == lastDuty) {
        if (!duty && now - restored >= LedRestoreMs) {
            restored = now;
            digitalWrite(LED_BUILTIN, LedOffLevel); // a GPIO now: ledOutput(0) took it off the PWM
        }
        return;
    }
    lastDuty = duty;
    ledOutput(static_cast<uint8_t>(duty));
}

// RING ...: the ring log (sectors, records, bytes of live records, messages lost to a
// full ring since boot, erase counts, failed flash operations).
void ringReply() {
    reply.clear();
    if (!ringLock || !ringLog.ready()) {
        reply.put("ERR STORAGE");
        return;
    }
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const RingStats s = ringLog.stats();
    const unsigned messages = inbox.count();
    const unsigned people = contacts.count();
    xSemaphoreGive(ringLock);
    char text[224];
    snprintf(text, sizeof(text),
             "RING sectors=%u used=%u free=%u records=%u messages=%u contacts=%u live_bytes=%lu/%lu lost=%lu"
             " erases=%lu..%lu flash_erases=%lu flash_errors=%lu",
             s.sectors, s.used, s.free, s.records, messages, people, (unsigned long) s.liveBytes,
             (unsigned long) ((s.sectors - 1) * ring::Capacity), (unsigned long) s.lost,
             (unsigned long) s.erasesMin, (unsigned long) s.erasesMax,
             (unsigned long) ringFlash.erases(), (unsigned long) ringFlash.errors());
    reply.put(text);
}

// ANNOUNCE: lxmf.delivery announce on LoRa, at most once a minute.
void announceReply() {
    uint32_t wait = 0;
    reply.clear();
    switch (rnsAnnounce(&wait)) {
    case AnnounceRequest::Queued: reply.put("ANNOUNCE QUEUED"); break;
    case AnnounceRequest::NotRunning: reply.put("ERR RNS"); break;
    case AnnounceRequest::NoRadio: reply.put("ERR RADIO"); break;
    case AnnounceRequest::TooSoon: {
        char text[32];
        snprintf(text, sizeof(text), "ERR WAIT %lu", (unsigned long) wait);
        reply.put(text);
        break;
    }
    }
}

bool hexDecode(const char* s, uint8_t* out, size_t size) {
    for (size_t i = 0; i < 2 * size; ++i) {
        const char c = s[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return false;
        out[i / 2] = static_cast<uint8_t>(i % 2 ? (out[i / 2] << 4) | v : v);
    }
    return true;
}

// SEND <destination> <text>: queues an ASCII text for an lxmf.delivery destination under
// a fresh random id (console tests; the watch uses PUT with its own id). Reply as PUT:
// ACK STORED <id>. The RNS task sends it once the recipient's identity is known.
void sendReply(const char* args) {
    reply.clear();
    const char* text = strchr(args, ' ');
    uint8_t destination[16], id[16];
    if (!text || text - args != 32 || !hexDecode(args, destination, sizeof(destination)) ||
        !text[1] || strlen(text + 1) > MaxBody) {
        reply.put("ERR INVALID");
        return;
    }
    if (!online || !queueLock || !softDeviceRandom(id, sizeof(id))) {
        reply.put("ERR STORAGE");
        return;
    }
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Result r = queue.put(id, destination, reinterpret_cast<const uint8_t*>(text + 1), strlen(text + 1));
    xSemaphoreGive(queueLock);
    reply.put(describe(r));
    reply.put(" ");
    reply.hex(id, sizeof(id));
}

// GPS: the module and its fix (gps.h). Replies: GPS off | GPS on nodata (no NMEA from the
// module) | GPS on fix=0 sats=.. hdop=.. [last=<s>s] nmea=<good>/<bad> | GPS on fix=1
// lat=.. lon=.. alt=..m sats=.. hdop=.. speed=..km/h course=.. age=..s nmea=..;
// " pins=swapped" if the module answered on the swapped pins.
void gpsReply() {
    reply.clear();
    const GpsState g = gpsState();
    if (!g.enabled) {
        reply.put("GPS off");
        return;
    }
    if (!g.data) {
        reply.put("GPS on nodata");
        return;
    }
    char text[200];
    gpsFixText(g.fix, g.current, g.ageS, text, sizeof(text));
    reply.put("GPS on ");
    reply.put(text);
    if (!g.current && g.everFixed) {
        snprintf(text, sizeof(text), " last=%lus", (unsigned long) g.ageS);
        reply.put(text);
    }
    snprintf(text, sizeof(text), " nmea=%lu/%lu%s", (unsigned long) g.sentences, (unsigned long) g.errors,
             g.swapped ? " pins=swapped" : "");
    reply.put(text);
}

// ---- telemetry settings (15 Dec 2026) -----------------------------------------------------
TelemetrySettings telNow; // loop task

void loadTelemetry() {
    if (!ringLock || !ringLog.ready()) return;
    const uint8_t key = ConfigTelemetry;
    uint8_t data[TelemetryRecordMax];
    RecordRef r;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const size_t size = ringLog.find(ring::Config, &key, r) ? (r.size < sizeof(data) ? r.size : sizeof(data)) : 0;
    if (size >= 4 && ringLog.read(r, 0, data, size)) telemetrySettingsUnpack(data, size, telNow);
    xSemaphoreGive(ringLock);
}

bool saveTelemetry(const TelemetrySettings& t) {
    if (!ringLock || !ringLog.ready()) return false;
    uint8_t data[TelemetryRecordMax];
    const size_t n = telemetrySettingsPack(t, data);
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool ok = ringLog.replace(ring::Config, data, n);
    xSemaphoreGive(ringLock);
    return ok;
}

// TEL: what SENDLOC puts into the telemetry (telemetry_settings.h). TEL key=value ...:
// change it, saved at once. Reply: TEL prec=.. alt=.. spd=.. crs=.. bat=.. temp=.. sig=..
// status=.. node=.. text=<hex> [unsaved]; ERR INVALID <token>.
void telemetryReply(const char* args) {
    reply.clear();
    bool saved = true;
    if (args) {
        TelemetrySettings t = telNow;
        const char* bad = nullptr;
        if (!telemetrySettingsParse(args, t, &bad)) {
            char text[64];
            const char* end = bad ? strchr(bad, ' ') : nullptr;
            snprintf(text, sizeof(text), "ERR INVALID %.*s", bad ? (end ? (int) (end - bad) : 40) : 0, bad ? bad : "");
            reply.put(text);
            return;
        }
        if (t != telNow) {
            telNow = t;
            saved = saveTelemetry(t);
        }
    }
    char text[160];
    telemetrySettingsText(telNow, text, sizeof(text));
    reply.put("TEL ");
    reply.put(text);
    if (!saved) reply.put(" unsaved");
}

bool usbPowered() {
    uint32_t status = 0;
    if (softDeviceEnabled()) sd_power_usbregstatus_get(&status);
    else status = NRF_POWER->USBREGSTATUS;
    return status & POWER_USBREGSTATUS_VBUSDETECT_Msk;
}

// The nRF52 die temperature, through the SoftDevice (0.25 degree steps).
bool dieTemperature(double& celsius) {
    int32_t quarter = 0;
    if (!softDeviceEnabled() || sd_temp_get(&quarter) != NRF_SUCCESS) return false;
    celsius = quarter / 4.0;
    return true;
}

// The telemetry of SENDLOC and of the beacon (15/16 Dec 2026): the position of the current
// fix and the extras, all by the TEL settings. destination: whose signal goes into the
// status text (nullptr: none, the beacon's one telemetry is for several recipients).
size_t makeTelemetry(const GpsState& g, const uint8_t* destination, uint8_t* out, size_t cap) {
    const RnsStatus rs = rnsStatus();
    const Battery b = batteryRead();
    Position p = positionFrom(g.fix, rs.clock ? rs.clock : g.fix.utc, static_cast<int8_t>(b.percent));
    telemetryApply(telNow, p);
    TelemetryExtras x;
    x.charging = telNow.battery && usbPowered();
    x.hasTemperature = telNow.temperature && dieTemperature(x.temperatureC);
    char info[72] = "";
    if (telNow.status && telNow.text[0]) snprintf(info, sizeof(info), "%s", telNow.text);
    int8_t rssi = SignalUnknown, snr = SignalUnknown;
    if (destination && telNow.signal && lastSignal(destination, rssi, snr)) {
        char sig[40];
        const int q = snr == SignalUnknown ? 0 : snr;
        snprintf(sig, sizeof(sig), "RSSI %d dBm SNR %s%d.%d dB", rssi, q < 0 ? "-" : "", abs(q) / 4, abs(q) % 4 * 25 / 10);
        const size_t used = strlen(info);
        snprintf(info + used, sizeof(info) - used, "%s%s", used ? " \xc2\xb7 " : "", sig);
    }
    x.info = info;
    if (telNow.node) {
        x.hasRam = true;
        x.ramCapacity = rs.heapTotal;
        x.ramUsed = rs.heapUsed;
        if (ringLock && ringLog.ready()) {
            xSemaphoreTake(ringLock, portMAX_DELAY);
            const RingStats st = ringLog.stats();
            xSemaphoreGive(ringLock);
            x.hasNvm = true;
            x.nvmCapacity = (st.sectors - 1) * ring::Capacity;
            x.nvmUsed = st.liveBytes;
        }
    }
    return sidebandTelemetry(p, x, out, cap);
}

// SENDLOC <destination> [text | hex:<UTF-8 as hex>]: queues the current position (a fix
// not older than 30 s) for an lxmf.delivery destination, as Sideband telemetry with the
// text as the message; Sideband shows it on its map. Since 15 Dec 2026 the telemetry is
// made here, by the TEL settings (precision, extras), and queued as it is
// (MessageTelemetry). hex: (16 Dec 2026) lets the watch send a non-ASCII text such as
// "📍 Position" (in the watch's UI language) over its ASCII command line. Reply as SEND: ACK STORED <id>; ERR GPS_OFF,
// ERR NOFIX, ERR INVALID, ERR TOOLONG, ERR STORAGE.
void sendLocationReply(const char* args) {
    reply.clear();
    uint8_t destination[16], id[16];
    const size_t length = strlen(args);
    const char* text = length > 32 ? args + 33 : "";
    size_t textSize = strlen(text);
    if (length < 32 || (length > 32 && args[32] != ' ') || !hexDecode(args, destination, sizeof(destination))) {
        reply.put("ERR INVALID");
        return;
    }
    // static: the loop task's stack is 4 KB (Arduino LOOP_STACK_SZ); commands are not reentrant
    static uint8_t decoded[MaxBody];
    if (!strncmp(text, "hex:", 4)) {
        const size_t n = strlen(text + 4);
        if (n % 2 || n / 2 > sizeof(decoded) || !hexDecode(text + 4, decoded, n / 2)) {
            reply.put("ERR INVALID");
            return;
        }
        text = reinterpret_cast<const char*>(decoded);
        textSize = n / 2;
    }
    const GpsState g = gpsState();
    if (!g.enabled) {
        reply.put("ERR GPS_OFF");
        return;
    }
    if (!g.current) {
        reply.put("ERR NOFIX");
        return;
    }
    if (!online || !queueLock || !softDeviceRandom(id, sizeof(id))) {
        reply.put("ERR STORAGE");
        return;
    }
    static uint8_t telemetry[TelemetryMax];
    const size_t t = makeTelemetry(g, destination, telemetry, sizeof(telemetry));
    if (!t || t > 255 || 1 + t + textSize > MaxBody) {
        reply.put("ERR TOOLONG");
        return;
    }
    static uint8_t body[MaxBody];
    body[0] = static_cast<uint8_t>(t);
    memcpy(body + 1, telemetry, t);
    memcpy(body + 1 + t, text, textSize);
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Result r = queue.put(id, destination, body, 1 + t + textSize, MessageTelemetry);
    xSemaphoreGive(queueLock);
    reply.put(describe(r));
    reply.put(" ");
    reply.hex(id, sizeof(id));
}

// ---- GPS beacon (16 Dec 2026, beacon.h) ----------------------------------------------------
BeaconSettings beaconNow;           // loop task
uint32_t beaconNextMs;              // millis() of the next pulse
bool beaconScheduled;
bool beaconHasLast;                 // a pulse went out: its position, for "still"
int32_t beaconLastLat, beaconLastLon;
unsigned beaconStillSkipped;        // pulses skipped in a row while not moving
uint32_t beaconSkippedNoFix;        // pulses skipped without a current fix (since boot)
unsigned beaconRotate;              // over the airtime: where the next pulse starts
size_t beaconLastTelemetry;         // size of the last real telemetry, for estimates

void loadBeacon() {
    if (!ringLock || !ringLog.ready()) return;
    const uint8_t key = ConfigBeacon;
    uint8_t data[BeaconRecordMax];
    RecordRef r;
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const size_t size = ringLog.find(ring::Config, &key, r) && r.size <= sizeof(data) ? r.size : 0;
    if (size >= 6 && ringLog.read(r, 0, data, size)) beaconSettingsUnpack(data, size, beaconNow);
    xSemaphoreGive(ringLock);
}

bool saveBeacon(const BeaconSettings& b) {
    if (!ringLock || !ringLog.ready()) return false;
    uint8_t data[BeaconRecordMax];
    const size_t n = beaconSettingsPack(b, data);
    xSemaphoreTake(ringLock, portMAX_DELAY);
    const bool ok = ringLog.replace(ring::Config, data, n);
    xSemaphoreGive(ringLock);
    return ok;
}

// Telemetry size for the airtime estimate: the real one with a fix, else a typical one
// with the current TEL extras at a zero position.
// Without a fix: the last real size, else the zero position's plus what a real time and fix
// time add (5-byte integers instead of 1-byte zeros; seen 16 Dec: 401 instead of 469 ms).
// With the clock already set the time is real, only the fix time is zero (19 Dec: tel=57
// instead of 53).
size_t beaconTelemetrySize() {
    static uint8_t telemetry[TelemetryMax]; // loop task only (4 KB stack)
    const GpsState g = gpsState();
    if (g.current) {
        const size_t t = makeTelemetry(g, nullptr, telemetry, sizeof(telemetry));
        if (t) return beaconLastTelemetry = t;
    }
    if (beaconLastTelemetry) return beaconLastTelemetry;
    GpsState zero = g;
    zero.fix = GpsFix();
    const size_t t = makeTelemetry(zero, nullptr, telemetry, sizeof(telemetry));
    return t ? t + (rnsStatus().clock ? 4 : 8) : 120;
}

// One pulse for these recipients (all of them, or only a new one): false without a fix.
bool beaconPulse(const uint8_t (*to)[16], unsigned count, const char* why) {
    const GpsState g = gpsState();
    if (!g.enabled || !g.current || !count) return false;
    static uint8_t telemetry[TelemetryMax]; // loop task only (4 KB stack)
    const size_t t = makeTelemetry(g, nullptr, telemetry, sizeof(telemetry));
    if (t) beaconLastTelemetry = t;
    if (!t || !rnsBeaconPulse(telemetry, t, to, count)) return false;
    beaconHasLast = true;
    beaconLastLat = g.fix.lat;
    beaconLastLon = g.fix.lon;
    beaconStillSkipped = 0;
    if (Serial) {
        char text[96];
        snprintf(text, sizeof(text), "# BEACON pulse (%s): %u recipient(s), telemetry %u bytes", why, count,
                 static_cast<unsigned>(t));
        Serial.println(text);
    }
    return true;
}

// Loop task: the pulse when it is due. Without a fix the pulse is skipped (the beacon
// does not switch the GPS on); with "still" it is skipped while the node moved less than
// BeaconStillMeters, at most BeaconStillEvery - 1 times in a row.
void beaconPoll() {
    if (!beaconNow.count) {
        beaconScheduled = false;
        return;
    }
    const uint32_t now = millis();
    if (!beaconScheduled) {
        beaconScheduled = true;
        beaconNextMs = now + 1000UL * beaconNow.interval;
        return;
    }
    if (static_cast<int32_t>(now - beaconNextMs) < 0) return;
    beaconNextMs += 1000UL * beaconNow.interval;
    if (static_cast<int32_t>(now - beaconNextMs) >= 0) beaconNextMs = now + 1000UL * beaconNow.interval; // after a long stall
    // the airtime first: it says more than a missing fix (19 Dec 2026)
    const unsigned max = beaconCapacity(radioSettings(), beaconNow.interval, beaconTelemetrySize());
    if (!max) {
        if (Serial) Serial.println("# BEACON pulse skipped: the airtime allows no recipient at this interval");
        return;
    }
    const GpsState g = gpsState();
    if (!g.enabled || !g.current) {
        ++beaconSkippedNoFix;
        if (Serial) Serial.println(g.enabled ? "# BEACON pulse skipped: no current fix" : "# BEACON pulse skipped: GPS off");
        return;
    }
    if (beaconNow.still && beaconHasLast && beaconStillSkipped + 1 < BeaconStillEvery &&
        beaconDistanceM(beaconLastLat, beaconLastLon, g.fix.lat, g.fix.lon) < BeaconStillMeters) {
        ++beaconStillSkipped;
        if (Serial) Serial.println("# BEACON pulse skipped: not moving");
        return;
    }
    // More recipients than the airtime allows (the radio settings changed after they were
    // added): this pulse serves as many as fit, the next ones the others, in turn.
    if (beaconNow.count > max) {
        static uint8_t to[BeaconMax][16];
        unsigned pick[BeaconMax];
        const unsigned n = beaconRotation(beaconNow.count, max, &beaconRotate, pick);
        for (unsigned i = 0; i < n; ++i) memcpy(to[i], beaconNow.to[pick[i]], 16);
        if (Serial) {
            char text[80];
            snprintf(text, sizeof(text), "# BEACON over the airtime: %u of %u this pulse, the others next time", n,
                     beaconNow.count);
            Serial.println(text);
        }
        beaconPulse(to, n, "interval, in turn");
        return;
    }
    beaconPulse(beaconNow.to, beaconNow.count, "interval");
}

// BEACON: the state. BEACON ADD <hash> (the new recipient gets the position at once, then
// with every pulse), BEACON DEL <hash>, BEACON OFF (all removed), BEACON SET interval=<s>
// still=<0|1>, BEACON NOW (a pulse now). Reply: BEACON n=<count> interval=<s> still=<0|1>
// max=<recipients the airtime allows> caps=<the same for each of BeaconIntervals>
// msg_ms=<airtime of one message> tel=<telemetry bytes> share=<% of the airtime limit the
// beacon takes; over 50: more recipients than max, served in turn> next=<s|-> gps=off|search|fix
// pulses=<n> sent=<n> proved=<n> last=<sent>/<proved> [<hash> ...] [unsaved]; errors:
// ERR INVALID [token], ERR FULL, ERR AIRTIME <max>, ERR GPS_OFF, ERR NOFIX.
void beaconReply(const char* args) {
    reply.clear();
    static BeaconSettings b; // static: the loop task's stack is 4 KB
    b = beaconNow;
    const RadioSettings radio = radioSettings();
    const size_t t = beaconTelemetrySize();
    bool saved = true, changed = false;
    static char text[200];
    if (args && !strncmp(args, "ADD ", 4)) {
        uint8_t hash[16];
        if (strlen(args + 4) != 32 || !hexDecode(args + 4, hash, sizeof(hash))) {
            reply.put("ERR INVALID");
            return;
        }
        if (b.find(hash) < 0) {
            if (b.count >= BeaconMax) {
                reply.put("ERR FULL");
                return;
            }
            const unsigned max = beaconCapacity(radio, b.interval, t);
            if (b.count + 1u > max) {
                snprintf(text, sizeof(text), "ERR AIRTIME %u", max);
                reply.put(text);
                return;
            }
            b.add(hash);
            changed = true;
        }
        uint8_t one[1][16];
        memcpy(one[0], hash, 16);
        beaconPulse(one, 1, "new recipient");
    } else if (args && !strncmp(args, "DEL ", 4)) {
        uint8_t hash[16];
        if (strlen(args + 4) != 32 || !hexDecode(args + 4, hash, sizeof(hash))) {
            reply.put("ERR INVALID");
            return;
        }
        changed = b.remove(hash);
    } else if (args && !strcmp(args, "OFF")) {
        changed = b.count != 0;
        b.count = 0;
        memset(b.to, 0, sizeof(b.to));
    } else if (args && !strncmp(args, "SET ", 4)) {
        const char* bad = nullptr;
        if (!beaconSettingsParse(args + 4, b, &bad)) {
            const char* end = bad ? strchr(bad, ' ') : nullptr;
            snprintf(text, sizeof(text), "ERR INVALID %.*s", bad ? (end ? (int) (end - bad) : 40) : 0, bad ? bad : "");
            reply.put(text);
            return;
        }
        const unsigned max = beaconCapacity(radio, b.interval, t);
        if (b.count > max) {
            snprintf(text, sizeof(text), "ERR AIRTIME %u", max);
            reply.put(text);
            return;
        }
        changed = b.interval != beaconNow.interval || b.still != beaconNow.still;
        if (b.interval != beaconNow.interval) beaconScheduled = false; // the new interval counts from now
    } else if (args && !strcmp(args, "NOW")) {
        const GpsState g = gpsState();
        if (!g.enabled || !g.current || !b.count) {
            reply.put(!g.enabled ? "ERR GPS_OFF" : !g.current ? "ERR NOFIX" : "ERR INVALID");
            return;
        }
        beaconPulse(b.to, b.count, "now");
    } else if (args) {
        reply.put("ERR INVALID");
        return;
    }
    if (changed) {
        saved = saveBeacon(b);
        beaconNow = b;
        if (!b.count) beaconScheduled = false;
    }
    const GpsState g = gpsState();
    const RnsStatus rs = rnsStatus();
    char next[16] = "-";
    if (beaconNow.count && beaconScheduled) {
        const int32_t left = static_cast<int32_t>(beaconNextMs - millis());
        snprintf(next, sizeof(next), "%ld", static_cast<long>(left > 0 ? (left + 999) / 1000 : 0));
    } else if (beaconNow.count) {
        snprintf(next, sizeof(next), "%u", beaconNow.interval);
    }
    char settings[40], caps[40] = "";
    beaconSettingsText(beaconNow, settings, sizeof(settings));
    for (uint16_t interval : BeaconIntervals) {
        const size_t used = strlen(caps);
        snprintf(caps + used, sizeof(caps) - used, "%s%u", used ? "," : "", beaconCapacity(radio, interval, t));
    }
    snprintf(text, sizeof(text), "BEACON n=%u %s max=%u caps=%s msg_ms=%lu tel=%u share=%u next=%s gps=%s pulses=%lu sent=%lu proved=%lu last=%u/%u",
             beaconNow.count, settings, beaconCapacity(radio, beaconNow.interval, t), caps,
             static_cast<unsigned long>(beaconMessageMs(radio, t)), static_cast<unsigned>(t),
             beaconSharePercent(radio, beaconNow.interval, beaconNow.count, t), next,
             !g.enabled ? "off" : g.current ? "fix" : "search", static_cast<unsigned long>(rs.beaconPulses),
             static_cast<unsigned long>(rs.beaconSent), static_cast<unsigned long>(rs.beaconProved),
             rs.beaconLastSent, rs.beaconLastProved);
    reply.put(text);
    for (unsigned i = 0; i < beaconNow.count; ++i) {
        reply.put(" ");
        reply.hex(beaconNow.to[i], 16);
    }
    if (!saved) reply.put(" unsaved");
}

// HEARD: HEARD <count>; HEARD <index>: one announce of the feed (heard.h), newest first.
void heardReply(const char* args) {
    reply.clear();
    const unsigned count = rnsHeardCount();
    char text[200];
    if (!args) {
        snprintf(text, sizeof(text), "HEARD %u", count);
        reply.put(text);
        return;
    }
    char* end = nullptr;
    const unsigned long index = strtoul(args, &end, 10);
    HeardInfo h;
    if (!*args || *end || !rnsHeard(static_cast<unsigned>(index), h)) {
        reply.put("ERR INVALID");
        return;
    }
    heardText(static_cast<unsigned>(index), count, h, text, sizeof(text));
    reply.put(text);
}

// LOC: LOC <count>; LOC <index> or LOC <hash>: a last known position (positions.h), newest
// first; ERR INVALID past the end or for a sender with none (20 Dec 2026).
void positionReply(const char* args) {
    reply.clear();
    char text[200];
    PositionEntry e;
    unsigned count = 0, index = 0;
    bool found = false;
    uint8_t hash[16];
    const bool byHash = args && strlen(args) == 32 && hexDecode(args, hash, sizeof(hash));
    char* end = nullptr;
    const unsigned long wanted = args && !byHash ? strtoul(args, &end, 10) : 0;
    taskENTER_CRITICAL();
    count = positions.count();
    if (byHash) {
        const int i = positions.find(hash);
        if (i >= 0) found = positions.at(index = static_cast<unsigned>(i), e);
    } else if (args && *args && !*end) {
        found = positions.at(index = static_cast<unsigned>(wanted), e);
    }
    taskEXIT_CRITICAL();
    if (!args) {
        snprintf(text, sizeof(text), "LOC %u", count);
        reply.put(text);
        return;
    }
    if (!found) {
        reply.put("ERR INVALID");
        return;
    }
    positionText(index, count, e, text, sizeof(text));
    reply.put(text);
}

// ASKLOC <destination>: queues a telemetry request (telemetry.h) as Sideband sends it; the
// peer answers with its position if it allows requests from this node, and the answer
// comes as !LOC. Reply as SEND: ACK STORED <id>; ERR INVALID, ERR STORAGE (20 Dec 2026).
void askLocationReply(const char* args) {
    reply.clear();
    uint8_t destination[16], id[16];
    if (strlen(args) != 32 || !hexDecode(args, destination, sizeof(destination))) {
        reply.put("ERR INVALID");
        return;
    }
    if (!online || !queueLock || !softDeviceRandom(id, sizeof(id))) {
        reply.put("ERR STORAGE");
        return;
    }
    const uint32_t clock = rnsStatus().clock;
    uint8_t body[TelemetryRequestMax];
    // the history Sideband asks for by default (telemetry_request_max_history: a day); a
    // peer that is no collector sends its latest whatever the timebase
    const size_t size = lxmfTelemetryRequestFields(clock > 86400 ? clock - 86400 : 0, body, sizeof(body));
    xSemaphoreTake(queueLock, portMAX_DELAY);
    const Result r = size ? queue.put(id, destination, body, size, MessageFields) : Result::Invalid;
    xSemaphoreGive(queueLock);
    reply.put(describe(r));
    reply.put(" ");
    reply.hex(id, sizeof(id));
}

// VOICE ... (21 Dec 2026, voice.h): a file from the watch in base64 pieces, shown on USB
// for host/voice_capture.py. Step 1b: the node also keeps it and transcodes it to Codec2
// (voice_node.h); VOICESEND sends the result.
VoiceIntake voiceIntake;

void voiceUsb(const char* line, const char* data) {
    if (!Serial) return;
    Serial.print(line);
    if (data) {
        Serial.print(' ');
        Serial.print(data);
    }
    Serial.println();
}

// VOICE BIN (22 Dec 2026, watch 0.11.0): the file's bytes come raw after the line, so only
// over BLE (pollBle sends them to voiceRaw); a short connection interval meanwhile.
uint32_t voiceBinaryMs; // the last raw byte (or the BIN line)
constexpr uint32_t VoiceBinaryTimeoutMs = 3000; // 0.11.2: 5 s before; the watch writes every ~0.2 s
// Bytes lost during VOICE BIN (the RX ring was full): the rest of the watch's window (or
// stream) is dropped until the link is quiet, then ERR VOICE LOST is the answer. Parsed as
// text, those bytes would be random commands and replies the watch takes for its own.
bool voiceDiscard;
char voiceLost[48]; // its answer, "ERR VOICE LOST <received>", sent once the link is quiet
constexpr uint32_t VoiceQuietMs = 1000; // 0.11.2: 300 before; a stream has no pauses of its own

// A binary transfer is over (its answer went or goes now): the normal connection interval,
// and on USB how the watch's writes came (0.11.2: also of which kind: a Write Request waits
// for its response, a Write Command does not).
void voiceDone() {
    bleFast(false);
    const BleRxStats rx = bleRxStats(true);
    if (!Serial || rx.writes < 2) return;
    const uint32_t span = rx.lastMs - rx.firstMs;
    char text[256];
    snprintf(text, sizeof(text),
             "# VOICE BLE %s%lu bytes in %lu writes over %lu ms: %lu bytes a write, one every %lu ms "
             "(longest gap %lu ms), %lu bytes/s, interval %u x1.25 ms, write requests %lu, commands %lu, "
             "ring max %lu",
             voiceIntake.test() ? "TEST " : "", static_cast<unsigned long>(rx.bytes),
             static_cast<unsigned long>(rx.writes), static_cast<unsigned long>(span),
             static_cast<unsigned long>(rx.bytes / rx.writes), static_cast<unsigned long>(span / (rx.writes - 1)),
             static_cast<unsigned long>(rx.gapMaxMs),
             static_cast<unsigned long>(span ? static_cast<uint64_t>(rx.bytes) * 1000 / span : 0),
             bleLinkInfo().interval, static_cast<unsigned long>(rx.requests), static_cast<unsigned long>(rx.commands),
             static_cast<unsigned long>(rx.ringMax));
    Serial.println(text);
}

// Voice messages in chats (22 Dec 2026, watch 0.12.0; voice.h voiceTarget): a recording
// for a contact that the node keeps, transcodes and then sends by itself, under the watch's
// id. receiving: its bytes are coming in; armed: complete, it goes once transcoded and once
// the link sender is free (the voice message before may still be on its way). Loop task
// only; the fates (VOICESTATE) are also written by the RNS task (audioFinished).
struct VoiceTo {
    bool receiving, armed;
    uint8_t destination[16], id[16];
} voiceTo;
VoiceFates voiceFates;

void setFate(const uint8_t id[16], VoiceFate fate) {
    taskENTER_CRITICAL();
    voiceFates.set(id, fate);
    taskEXIT_CRITICAL();
}

void noteVoiceTo(const char* what, const uint8_t id[16]) {
    if (!Serial) return;
    char text[96], hexId[33];
    for (unsigned i = 0; i < 16; ++i) snprintf(hexId + 2 * i, 3, "%02x", id[i]);
    snprintf(text, sizeof(text), "# VOICE TO id=%s: %s", hexId, what);
    Serial.println(text);
}

// Given up (transcoding failed, Reticulum gave up, the node cannot send): !NDLV <id>.
void voiceUndelivered(const uint8_t id[16]) {
    setFate(id, VoiceFate::Failed);
    pushEvent(EventUndelivered, id);
}

// The transfer of a voice message ended: complete (the stream's ACK) or broken off (the
// watch has the error answer, or the link went: VOICESTATE tells it FAILED later).
void voiceToEnded(bool complete) {
    if (!voiceTo.receiving) return;
    voiceTo.receiving = false;
    if (complete) {
        voiceTo.armed = true;
        noteVoiceTo("complete, transcoding, then it goes", voiceTo.id);
    } else {
        setFate(voiceTo.id, VoiceFate::Failed);
        noteVoiceTo("transfer broken off", voiceTo.id);
    }
}

// Loop task: the armed voice message to Reticulum once its Codec2 is ready.
void voiceDeliveryPoll() {
    if (!voiceTo.armed) return;
    const uint8_t* data = nullptr;
    size_t size = 0;
    const VoiceLast last = voiceLast(&data, &size, nullptr);
    if (last == VoiceLast::Busy) return;
    if (last != VoiceLast::Ready) { // the transcoding failed ("# VOICE FAILED")
        voiceTo.armed = false;
        noteVoiceTo("not transcoded, given up", voiceTo.id);
        return voiceUndelivered(voiceTo.id);
    }
    const AudioRequest r = rnsSendAudio(voiceTo.id, voiceTo.destination, AudioCodec2_2400, data, size);
    if (r == AudioRequest::Busy) return; // the voice message before is still on its way
    voiceTo.armed = false;
    if (r != AudioRequest::Taken) {
        noteVoiceTo("Reticulum did not take it, given up", voiceTo.id);
        return voiceUndelivered(voiceTo.id);
    }
    setFate(voiceTo.id, VoiceFate::Sending);
    noteVoiceTo("on its way", voiceTo.id);
}

void voiceReply(const char* args) {
    reply.clear();
    if (!strncmp(args, "BIN ", 4) && !commandFromBle) {
        reply.put("ERR INVALID"); // the raw bytes could only come over BLE
        return;
    }
    char head[48];
    uint8_t destination[16], id[16];
    const bool to = voiceTarget(args, head, sizeof(head), destination, id);
    const bool starting = !strncmp(args, "BIN ", 4) || !strncmp(args, "BEGIN ", 6);
    // the lab's Bluetooth test keeps nothing (voice.h TEST): it may always come
    const size_t length = strlen(args);
    const bool test = length > 5 && !strcmp(args + length - 5, " TEST");
    // a voice message waiting for its turn keeps its recording: no other replaces it; one for
    // a contact waits while the one before is still being transcoded (0.12.0)
    if (starting && !test && (voiceTo.armed || (to && voiceLast(nullptr, nullptr, nullptr) == VoiceLast::Busy))) {
        reply.put("ERR VOICE BUSY");
        return;
    }
    if (starting) voiceToEnded(false); // one still coming in is broken off by the new one
    char text[80];
    voiceCommand(voiceIntake, to ? head : args, text, sizeof(text), voiceUsb, voiceSink());
    if (to && voiceIntake.binary()) {
        if (!voiceKeeping()) { // the node cannot keep it (heap, size): no point in its bytes
            voiceBinaryAbort(voiceIntake, "MEMORY", text, sizeof(text), voiceSink());
            reply.put("ERR VOICE MEMORY");
            return;
        }
        voiceTo.receiving = true;
        memcpy(voiceTo.destination, destination, 16);
        memcpy(voiceTo.id, id, 16);
        setFate(id, VoiceFate::Waiting);
    }
    reply.put(text);
    if (voiceIntake.binary()) {
        voiceBinaryMs = millis();
        // 0.11.4: no 15 ms interval any more: the Bip 6 takes it and goes back to 40 ms at
        // once, and the change stalled the first writes (22 Dec: 269 instead of ~185 ms)
        bleRxStats(true); // the file's writes from here
    } else if (!strncmp(args, "END ", 4)) {
        voiceDone();
    }
}

// BLE (22 Dec 2026): the link as agreed with the watch: ATT MTU (writes up to mtu - 3
// bytes), connection interval, link-layer payload, PHY.
void bleReply() {
    reply.clear();
    const BleLinkInfo b = bleLinkInfo();
    char text[112];
    snprintf(text, sizeof(text), "BLE connected=%u mtu=%u interval_ms=%u.%02u data_length=%u phy=%u",
             b.connected ? 1u : 0u, b.mtu, b.interval * 125 / 100, b.interval * 125 % 100, b.dataLength, b.phy);
    reply.put(text);
}

// VOICETEST <destination> (21 Dec 2026, voice step 1): the test clip (voice_clip.h, Codec2
// 2400) as an LXMF audio message over a link, as Sideband sends voice. ACK VOICETEST <id>;
// ERR BUSY (one at a time), ERR INVALID, ERR STORAGE (no RNS). The outcome: "# LXMF LINK
// delivered id=..." or "... given up", and !DLV <id> for the watch.
void voiceTestReply(const char* args) {
    reply.clear();
    uint8_t destination[16], id[16];
    if (strlen(args) != 32 || !hexDecode(args, destination, sizeof(destination))) {
        reply.put("ERR INVALID");
        return;
    }
    if (!softDeviceRandom(id, sizeof(id))) {
        reply.put("ERR STORAGE");
        return;
    }
    const AudioRequest r = rnsSendAudio(id, destination, AudioCodec2_2400, VoiceTestClip, VoiceTestClipSize);
    if (r == AudioRequest::Busy) reply.put("ERR BUSY");
    else if (r == AudioRequest::NotRunning) reply.put("ERR STORAGE");
    else if (r != AudioRequest::Taken) reply.put("ERR INVALID");
    else {
        reply.put("ACK VOICETEST ");
        reply.hex(id, sizeof(id));
    }
}

// VOICESEND <destination> (step 1b): the last recording from the watch, transcoded to
// Codec2 2400, as an LXMF audio message over a link, like VOICETEST. ACK VOICESEND <id>;
// ERR VOICE NONE (nothing transcoded yet, or it failed), ERR VOICE BUSY (still
// transcoding), ERR BUSY (a voice message is on its way), ERR INVALID, ERR STORAGE.
void voiceSendReply(const char* args) {
    reply.clear();
    uint8_t destination[16], id[16];
    if (strlen(args) != 32 || !hexDecode(args, destination, sizeof(destination))) {
        reply.put("ERR INVALID");
        return;
    }
    const uint8_t* data = nullptr;
    size_t size = 0;
    const VoiceLast last = voiceLast(&data, &size, nullptr);
    if (last == VoiceLast::Busy) {
        reply.put("ERR VOICE BUSY");
        return;
    }
    if (last != VoiceLast::Ready) {
        reply.put("ERR VOICE NONE");
        return;
    }
    if (!softDeviceRandom(id, sizeof(id))) {
        reply.put("ERR STORAGE");
        return;
    }
    const AudioRequest r = rnsSendAudio(id, destination, AudioCodec2_2400, data, size);
    if (r == AudioRequest::Busy) reply.put("ERR BUSY");
    else if (r == AudioRequest::NotRunning) reply.put("ERR STORAGE");
    else if (r != AudioRequest::Taken) reply.put("ERR INVALID");
    else {
        reply.put("ACK VOICESEND ");
        reply.hex(id, sizeof(id));
    }
}

// RNS task: an audio message went (or was given up).
void audioFinished(const uint8_t id[16], bool delivered) {
    setFate(id, delivered ? VoiceFate::Delivered : VoiceFate::Failed);
    pushEvent(delivered ? EventDelivered : EventUndelivered, id); // 0.12.0: !NDLV too
}

// VOICESTATE <id> (22 Dec 2026, watch 0.12.0): what became of that voice message, for a
// watch that was away when its !DLV / !NDLV came: VOICESTATE <id> WAITING | SENDING |
// DELIVERED | FAILED | UNKNOWN (not among the last VoiceFatesMax, or the node restarted).
void voiceStateReply(const char* args) {
    reply.clear();
    uint8_t id[16];
    if (strlen(args) != 32 || !hexDecode(args, id, sizeof(id))) {
        reply.put("ERR INVALID");
        return;
    }
    taskENTER_CRITICAL();
    const VoiceFate fate = voiceFates.get(id);
    taskEXIT_CRITICAL();
    reply.put("VOICESTATE ");
    reply.hex(id, sizeof(id));
    reply.put(" ");
    reply.put(VoiceFates::name(fate));
}

// A piece of a VOICE transfer: its line is already on USB as "# VOICE"; the echo of the
// command and the reply would only double the console.
bool voicePiece(const char* line) {
    return !strncmp(line, "VOICE ", 6) && strncmp(line + 6, "BEGIN ", 6) && strncmp(line + 6, "END ", 4);
}

// The fault marker is silent here: a fault inside a command shows up as safe mode.
void run(char* line) {
    // Trailing spaces are dropped (14 Dec 2026: "GPS " answered ERR INVALID).
    for (size_t n = strlen(line); n && line[n - 1] == ' '; --n) line[n - 1] = 0;
    if (!strcmp(line, "RNS")) {
        rnsReply();
        return;
    }
    if (!strcmp(line, "RADIO")) {
        radioReply();
        return;
    }
    if (!strcmp(line, "ANNOUNCE")) {
        announceReply();
        return;
    }
    if (!strcmp(line, "RING")) {
        ringReply();
        return;
    }
    if (!strcmp(line, "CONFIG")) {
        configReply(nullptr);
        return;
    }
    if (!strcmp(line, "NAME")) {
        nameReply(nullptr);
        return;
    }
    if (!strncmp(line, "NAME ", 5)) {
        setMarker(StageCommand);
        nameReply(line + 5);
        setMarker(0);
        return;
    }
    if (!strncmp(line, "SET ", 4)) {
        setMarker(StageCommand);
        configReply(line + 4);
        setMarker(0);
        return;
    }
    if (!strncmp(line, "TIME ", 5)) {
        timeReply(line + 5);
        return;
    }
    if (!strcmp(line, "GPS")) {
        gpsReply();
        return;
    }
    if (!strcmp(line, "HEARD") || !strncmp(line, "HEARD ", 6)) {
        heardReply(line[5] ? line + 6 : nullptr);
        return;
    }
    if (!strcmp(line, "LOC") || !strncmp(line, "LOC ", 4)) {
        positionReply(line[3] ? line + 4 : nullptr);
        return;
    }
    if (!strncmp(line, "VOICE ", 6)) {
        voiceReply(line + 6);
        return;
    }
    if (!strcmp(line, "BLE")) {
        bleReply();
        return;
    }
    // BLETEST <anything> (22 Dec 2026): the watch's write-size probe; the length of the line
    // that arrived, so a write of n bytes shows whether it came whole.
    if (!strncmp(line, "BLETEST", 7) && (!line[7] || line[7] == ' ')) {
        reply.clear();
        char text[32];
        snprintf(text, sizeof(text), "ACK BLETEST %u", static_cast<unsigned>(strlen(line)));
        reply.put(text);
        return;
    }
    if (!strcmp(line, "TEL") || !strncmp(line, "TEL ", 4)) {
        setMarker(StageCommand);
        telemetryReply(line[3] ? line + 4 : nullptr);
        setMarker(0);
        return;
    }
    if (!strcmp(line, "BEACON") || !strncmp(line, "BEACON ", 7)) {
        setMarker(StageCommand);
        beaconReply(line[6] ? line + 7 : nullptr);
        setMarker(0);
        return;
    }
    if (!strcmp(line, "EVENTS ON") || !strcmp(line, "EVENTS OFF")) {
        const bool on = line[8] == 'N';
        (commandFromBle ? bleEvents : usbEvents) = on;
        reply.clear();
        reply.put(on ? "EVENTS ON" : "EVENTS OFF");
        return;
    }
    if (ringLock) { // INBOX, READ, PART, DONE (console.cpp); DONE writes flash
        setMarker(StageCommand);
        xSemaphoreTake(ringLock, portMAX_DELAY);
        const bool handled = executeInbox(line, inbox, reply) || executeContacts(line, contacts, reply) ||
                             executeBlocklist(line, blocklist, contacts, rnsStatus().clock, reply);
        xSemaphoreGive(ringLock);
        setMarker(0);
        if (handled) return;
    }
    setMarker(StageCommand);
    if (!strncmp(line, "SENDLOC", 7) && (!line[7] || line[7] == ' ')) {
        sendLocationReply(line[7] ? line + 8 : "");
    } else if (!strncmp(line, "ASKLOC ", 7)) {
        askLocationReply(line + 7);
    } else if (!strncmp(line, "VOICETEST ", 10)) {
        voiceTestReply(line + 10);
    } else if (!strncmp(line, "VOICESTATE ", 11)) {
        voiceStateReply(line + 11);
    } else if (!strncmp(line, "VOICESEND ", 10)) {
        voiceSendReply(line + 10);
    } else if (!strncmp(line, "SEND ", 5)) {
        sendReply(line + 5);
    } else if (queueLock) {
        xSemaphoreTake(queueLock, portMAX_DELAY);
        execute(line, queue, address, online, reply);
        xSemaphoreGive(queueLock);
    } else {
        execute(line, queue, address, online, reply); // safe mode: no RNS task, no lock
    }
    setMarker(0);
}

// SHOW [<id>]: the whole text of a message (the oldest without an id) as UTF-8, on the USB
// console only: for checking long messages by eye. The protocol (also on BLE) has PART.
void showText(const char* args) {
    uint8_t id[16];
    const bool byId = *args;
    if (byId && (strlen(args) != 32 || !hexDecode(args, id, sizeof(id)))) {
        Serial.println("ERR INVALID");
        return;
    }
    if (!ringLock || !ringLog.ready()) {
        Serial.println("ERR STORAGE");
        return;
    }
    xSemaphoreTake(ringLock, portMAX_DELAY);
    InboxMessage m;
    const bool found = byId ? inbox.find(id, m) : inbox.oldest(m);
    if (!found) {
        xSemaphoreGive(ringLock);
        Serial.println(byId ? "ERR UNKNOWN_ID" : "EMPTY");
        return;
    }
    char head[160];
    char idHex[33], sourceHex[33];
    for (unsigned i = 0; i < 16; ++i) {
        snprintf(idHex + 2 * i, 3, "%02x", m.id[i]);
        snprintf(sourceHex + 2 * i, 3, "%02x", m.source[i]);
    }
    snprintf(head, sizeof(head), "SHOW %s from=%s time=%lu flags=%02x size=%lu", idHex, sourceHex,
             (unsigned long) m.time, m.flags, (unsigned long) m.size);
    Serial.println(head);
    uint8_t chunk[128];
    bool ok = true;
    for (uint32_t done = 0; ok && done < m.size;) {
        const uint32_t n = m.size - done < sizeof(chunk) ? m.size - done : sizeof(chunk);
        ok = inbox.content(m, done, chunk, n);
        if (ok) Serial.write(chunk, n);
        done += n;
    }
    xSemaphoreGive(ringLock);
    Serial.println();
    Serial.println(ok ? "SHOW END" : "ERR STORAGE");
}

// FAULT HARD | FAULT THROW (USB console only, 14 Dec 2026): a deliberate HardFault or an
// exception nobody catches, to check the fault record and the boot report on the board.
// The node resets into safe mode; Reset boots normally again.
void faultTest(bool hard) {
    Serial.println(hard ? "FAULT HARD: an undefined instruction, the HardFault handler resets"
                        : "FAULT THROW: an exception nobody catches, the terminate handler resets");
    Serial.flush();
    delay(100);
    if (hard) __builtin_trap();
    throw std::runtime_error("FAULT THROW test");
}

// Loop task: send the queued events (see pushEvent) to whoever asked for them.
void pollEvents() {
    NodeEvent e;
    while (eventQueue && xQueueReceive(eventQueue, &e, 0) == pdTRUE) {
        if (!bleEvents && !usbEvents) continue;
        char line[80], a[33], b[33];
        for (unsigned i = 0; i < 16; ++i) {
            snprintf(a + 2 * i, 3, "%02x", e.a[i]);
            snprintf(b + 2 * i, 3, "%02x", e.b[i]);
        }
        static const char* const gps[] = {"off", "search", "fix"};
        if (e.kind == EventMessage) snprintf(line, sizeof(line), "!MSG %s %s", a, b);
        else if (e.kind == EventHeard) snprintf(line, sizeof(line), "!HEARD %s", a);
        else if (e.kind == EventDelivered) snprintf(line, sizeof(line), "!DLV %s", a);
        else if (e.kind == EventGps && e.a[0] < 3) snprintf(line, sizeof(line), "!GPS %s", gps[e.a[0]]);
        else if (e.kind == EventPosition) snprintf(line, sizeof(line), "!LOC %s", a);
        else if (e.kind == EventUndelivered) snprintf(line, sizeof(line), "!NDLV %s", a);
        else continue;
        if (bleEvents && bleConnected()) {
            const bool sent = bleWrite(line, strlen(line)) && bleWrite("\n", 1);
            if (Serial) {
                Serial.print(sent ? "# BLE EVENT " : "# BLE EVENT not sent: ");
                Serial.println(line);
            }
        }
        if (usbEvents && Serial) Serial.println(line);
    }
}

// Loop task: !GPS when the module is switched, finds or loses its fix.
// A fix lost for a moment (seen 15 Dec right after the first fix: fix, search, fix within
// a second) is no "search": that state is reported only after 3 s without a fix.
void gpsEvents() {
    static int last = -1;
    static uint32_t checked, lostMs;
    static bool lost;
    if (millis() - checked < 500) return;
    checked = millis();
    const GpsState g = gpsState();
    int state = !g.enabled ? 0 : g.current ? 2 : 1;
    if (state == 1 && last == 2) {
        if (!lost) {
            lost = true;
            lostMs = millis();
        }
        if (millis() - lostMs < 3000) return;
    }
    lost = false;
    if (state == last) return;
    last = state;
    uint8_t a[16] = {static_cast<uint8_t>(state)};
    pushEvent(EventGps, a);
}

void pollUsb() {
    while (Serial.available()) {
        const int c = Serial.read();
        if (c < 0) break;
        const LineReader::Event event = usbReader.feed(static_cast<uint8_t>(c));
        // The previous command (14 Dec 2026): Up arrow + Enter runs it again, shown as "> ...".
        static char previous[LineMax];
        if (event == LineReader::Repeat) {
            if (!previous[0]) continue;
            Serial.print("> ");
            Serial.println(previous);
            strcpy(usbReader.line(), previous);
        }
        if (event == LineReader::Line || event == LineReader::Repeat) {
            char* line = usbReader.line();
            if (!line[0]) continue; // Enter alone: nothing to answer
            strcpy(previous, line); // before run(): commands tokenise the line in place
            if (!strcmp(line, "FAULT HARD") || !strcmp(line, "FAULT THROW")) {
                faultTest(line[6] == 'H');
                continue;
            }
            if (!strncmp(line, "SHOW", 4) && (!line[4] || line[4] == ' ')) {
                showText(line[4] ? line + 5 : "");
                continue;
            }
            // VOICEDUMP (USB only, step 1b): the last transcoded recording as base64 lines,
            // for host/voice_capture.py --dump
            if (!strcmp(line, "VOICEDUMP")) {
                if (!voiceDump([](const char* text) { Serial.println(text); }))
                    Serial.println(voiceLast(nullptr, nullptr, nullptr) == VoiceLast::Busy ? "ERR VOICE BUSY"
                                                                                           : "ERR VOICE NONE");
                continue;
            }
            run(line);
            Serial.println(reply.text);
        } else if (event == LineReader::Invalid) {
            Serial.println("ERR INVALID");
        }
    }
}

void replyBle(const char* text, size_t length, bool quiet = false) {
    const bool sent = bleWrite(text, length) && bleWrite("\n", 1);
    if (!Serial || (quiet && sent)) return;
    Serial.print(sent ? "# BLE REPLY " : "# BLE REPLY not sent: ");
    Serial.println(text);
}

void pollBle() {
    uint8_t bytes[64];
    bool lost = false;
    for (;;) {
        const size_t count = bleRead(bytes, sizeof(bytes), &lost);
        char text[48];
        if (bleSession() != bleSeen) { // a new connection never continues an old line
            bleSeen = bleSession();
            bleReader.reset();
            bleEvents = false; // a watch asks again with EVENTS ON
            if (voiceIntake.binary()) {
                voiceBinaryAbort(voiceIntake, "LINK", text, sizeof(text), voiceSink());
                voiceDone();
            }
            voiceToEnded(false);
            voiceDiscard = false;
        }
        if (lost) {
            bleReader.reset();
            if (voiceIntake.binary()) { // the count is off now: drop the rest of the window
                voiceBinaryAbort(voiceIntake, "LOST", voiceLost, sizeof(voiceLost), voiceSink());
                voiceToEnded(false);
                voiceDiscard = true;
                voiceBinaryMs = millis();
            } else if (!voiceDiscard) {
                replyBle("ERR INVALID", 11);
            }
        }
        if (voiceDiscard) {
            if (count) {
                voiceBinaryMs = millis();
                continue;
            }
            if (millis() - voiceBinaryMs < VoiceQuietMs) return;
            voiceDiscard = false;
            voiceDone();
            // the watch waits for its window's ACK or the stream's answer: this is it
            replyBle(voiceLost, strlen(voiceLost));
            return;
        }
        if (!count && voiceIntake.binary() && millis() - voiceBinaryMs > VoiceBinaryTimeoutMs) {
            voiceBinaryAbort(voiceIntake, "TIMEOUT", text, sizeof(text), voiceSink());
            voiceToEnded(false);
            voiceDone();
            replyBle(text, strlen(text));
        }
        if (!count) return;
        for (size_t i = 0; i < count;) {
            if (voiceIntake.binary()) { // VOICE BIN: the bytes are the file's, not text
                voiceBinaryMs = millis();
                i += voiceRaw(voiceIntake, bytes + i, count - i, text, sizeof(text), voiceUsb, voiceSink());
                if (!text[0]) continue;
                // a window ACK goes quietly; a stream's answer (its end) shows on USB
                const bool over = !voiceIntake.open();
                replyBle(text, strlen(text), !over);
                if (over) {
                    voiceDone();
                    voiceToEnded(!strncmp(text, "ACK VOICE END ", 14)); // a voice message: its turn now
                }
                continue;
            }
            const LineReader::Event event = bleReader.feed(bytes[i++]);
            // Repeat is a console convenience; on BLE it stays an empty line, as before.
            if (event == LineReader::Line || event == LineReader::Repeat) {
                const bool quiet = voicePiece(bleReader.line());
                if (Serial && !quiet) {
                    Serial.print("# BLE COMMAND ");
                    Serial.println(bleReader.line());
                }
                commandFromBle = true;
                run(bleReader.line());
                commandFromBle = false;
                replyBle(reply.text, reply.length, quiet && !strncmp(reply.text, "ACK ", 4)); // errors show
            } else if (event == LineReader::Invalid) {
                replyBle("ERR INVALID", 11);
            }
        }
    }
}

constexpr uint32_t InitStackWords = 2048; // 8 KB; boot needs about 5.6 KB
constexpr uint32_t LoopStackWords = 256 * 4;
SemaphoreHandle_t initDone;
uint32_t bootReset;
UBaseType_t initStackFree;

void initialise() {
    booting = true;
    // The queue is written only with the SoftDevice enabled; Bluefruit.begin() also
    // mounts InternalFS for bonds. The heartbeat in nodePoll owns the LED.
    stage(StageBle);
    Bluefruit.autoConnLed(false);
    bleConfigure(); // MTU 247 and longer connection events (22 Dec 2026)
    const bool ble = Bluefruit.begin();
    bool opened = false;
    if (ble) {
        stage(StageStore);
        opened = queue.open(generateKey);
    }
    if (opened) {
        stage(StageAddress);
        online = deriveAddress(queue.privateKey(), address);
    }
    bool ringMounted = false;
    if (ble && ringLock) {
        // Writes only with the SoftDevice running (ring_flash.cpp). After the firmware with
        // the inbox Store, nothing in the region has a ring header: all sectors are free,
        // the old inbox banks (0xE9000) included, and are erased when first used.
        stage(StageInbox);
        xSemaphoreTake(ringLock, portMAX_DELAY);
        ringMounted = ringLog.mount();
        xSemaphoreGive(ringLock);
    }
    // Radio settings and display name from the ring before the RNS task starts.
    if (ringMounted) {
        radioSetInitial(storedRadio());
        loadName();
        loadUi();
        loadTelemetry();
        loadBeacon();
    }
    bool radio = false;
    if (ble) {
        stage(StageBleStart);
        radio = bleStart();
    }
    screenBegin(screenInfo); // button and screen power pins; the screen stays off
    screenSetSilent(uiNow.silent);
    gpsSetEnabled(uiNow.gps); // read in the loop task from here on (nodePoll)
    // Reticulum starts in its own task and reports through "RNS"; a failure there does
    // not stop the queue or the BLE link.
    rnsSetHeardSink(heardAnnounce);
    lxmfOnPosition(positionHeard);
    rnsSetAudioDone(audioFinished);
    const bool rns = online && rnsStart(queue.privateKey(), address, inboxPut,
                                        Outbox{outboxPending, outboxDelivered, outboxExpired},
                                        ContactBook{contactSave, contactRestore}, isBlocked);
    booting = false;
    setMarker(0);
    initStackFree = uxTaskGetStackHighWaterMark(nullptr);
    snprintf(bootReport, sizeof(bootReport),
             "BOOT ready ble=%u store=%u address=%u ring=%u advertising=%u rns_task=%u init_stack=%lu/%lu",
             ble, opened, online, ringMounted, radio, rns,
             (unsigned long) ((InitStackWords - initStackFree) * 4),
             (unsigned long) (InitStackWords * 4));
}

void initTask(void*) {
    initialise();
    xSemaphoreGive(initDone);
    vTaskDelete(nullptr);
}
}

void nodeBegin() {
    Serial.begin(115200);
    pinMode(LED_BUILTIN, OUTPUT); // nodePoll: blinks while messages wait (ledPoll)
    digitalWrite(LED_BUILTIN, LedOffLevel);
    const uint32_t previous = NRF_POWER->GPREGRET2 & 0xff;
    const uint32_t reset = NRF_POWER->RESETREAS;
    NRF_POWER->RESETREAS = reset; // write-one-to-clear: report only this boot's cause
    NRF_POWER->GPREGRET2 = 0;     // a safe-mode boot is followed by a normal retry
    const bool faulted = (previous & 0xf0) == FaultMark;
    const char* stopped = stageName(faulted ? (0xb0 | (previous & 0x0f)) : previous);
    if (faulted && !stopped) stopped = "outside-a-stage";
    // HardFault or an uncaught exception (the record tells; without one: HardFault)
    const char* cause = takeLastFault() == TerminateMagic ? "uncaught exception" : "HardFault";
    snprintf(bootHeader, sizeof(bootHeader), "%s / reset=0x%08lx previous_stage=%s%s%s%s",
             Banner, (unsigned long) reset, stopped ? stopped : "none",
             faulted ? " (" : "", faulted ? cause : "", faulted ? ")" : "");
    if (stopped) {
        snprintf(bootReport, sizeof(bootReport),
                 "BOOT SAFE MODE: previous boot stopped at %s%s%s. Init skipped, commands "
                 "answer ERR STORAGE. Press Reset to retry.",
                 stopped, faulted ? " by " : "", faulted ? cause : "");
    } else if (NRF_FICR->CODEPAGESIZE != reticulim::PageSize) {
        snprintf(bootReport, sizeof(bootReport), "BOOT unexpected flash page size");
    } else {
        bootReset = reset;
        ringLock = xSemaphoreCreateMutex();
        queueLock = xSemaphoreCreateMutex();
        eventQueue = xQueueCreate(16, sizeof(NodeEvent));
        initDone = xSemaphoreCreateBinary();
        TaskHandle_t task = nullptr;
        if (!initDone || !ringLock || !queueLock || xTaskCreate(initTask, "init", InitStackWords, nullptr, TASK_PRIO_LOW,
                                     &task) != pdPASS) {
            snprintf(bootReport, sizeof(bootReport), "BOOT init task could not be created");
        } else {
            xSemaphoreTake(initDone, portMAX_DELAY);
        }
    }
    // nodePoll prints the summary, also for a terminal that attached during boot.
    terminalWasOpen = false;
}

void nodePoll() {
    // Print the boot summary whenever a terminal attaches, even long after boot, but only
    // once it has been attached for AttachDelayMs: pyserial (miniterm) raises DTR and then
    // flushes its input buffer (serialposix.py open()), which drops anything sent right
    // after DTR. That is how the summary went missing in the 3a bench run.
    constexpr uint32_t AttachDelayMs = 300;
    static uint32_t attachedAt;
    static bool summaryDue;
    const bool open = bool(Serial);
    if (open && !terminalWasOpen) {
        attachedAt = millis();
        summaryDue = true;
        usbReader.reset(); // a new terminal never continues the previous one's line
    }
    terminalWasOpen = open;
    if (!open) {
        summaryDue = false;
    } else if (summaryDue && millis() - attachedAt >= AttachDelayMs) {
        summaryDue = false;
        printBootSummary();
    }
    ledPoll();
    gpsPoll();
    gpsEvents();
    beaconPoll();
    pollUsb();
    pollBle();
    voiceDeliveryPoll(); // 0.12.0: a voice message for a contact, once transcoded
    blePoll();
    pollEvents();
    screenPoll();
    delay(1);
}
