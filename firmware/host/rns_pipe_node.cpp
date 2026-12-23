// The node's Reticulum/LXMF code (lxmf_service.cpp, lxmf_send.cpp) as a process that a
// Python RNS PipeInterface runs: HDLC frames (FLAG 0x7E, ESC 0x7D ^ 0x20, as
// RNS/Interfaces/PipeInterface.py) on stdin and stdout. Driven by host/check_link.py, so
// real Python RNS (and LXMF if installed) talk to the firmware code over packets, links
// and resources, as over LoRa.
//   rns_pipe_node <log file> [<destination hex> <text>]...
// The node is the public fixture bytes(range(64)); every <destination> <text> pair is
// queued at start and sent once the recipient's identity is known (the clock counts as
// set). Everything except HDLC goes to the log file: NOTE IN ..., NOTE OUT ..., RNS logs,
// CONTACT ... (contacts, as rns_node.cpp keeps them).
// RETICULIM_RING=<file>: the ring log (inbox, contacts) lives in that file across runs,
// as the flash across reboots (host/check_contacts.py).
#include "../t114/address.h"
#include "../t114/blocklist.h"
#include "../t114/contacts.h"
#include "../t114/lxmf_contacts.h"
#include "../t114/lxmf_send.h"
#include "../t114/lxmf_service.h"
#include "../t114/positions.h"
#include "../t114/lxmf_link_send.h"
#include "../t114/voice.h"
#include "../t114/voice_clip.h"
#include "../t114/rns_node.h"
#include "nor.h"
#include "ring_nor.h"
#include <microStore/Adapters/NoopFileSystem.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <unistd.h>

using namespace reticulim;

namespace {
FILE* logFile;
int pipeOut = -1;

void logLine(const char* prefix, const char* text) {
    fprintf(logFile, "%s%s\n", prefix, text);
    fflush(logFile);
}

class PipeLink : public RNS::InterfaceImpl {
public:
    PipeLink() : RNS::InterfaceImpl("Pipe") {
        _IN = true;
        _OUT = true;
        _bitrate = 5468; // the LoRa interface's, so timeouts scale the same
        _HW_MTU = 508;
        _online = true;
    }
    void inject(const RNS::Bytes& raw) { handle_incoming(raw); }

protected:
    bool send_outgoing(const RNS::Bytes& data) override {
        std::string frame(1, '\x7e');
        for (size_t i = 0; i < data.size(); ++i) {
            const uint8_t b = data.data()[i];
            if (b == 0x7e || b == 0x7d) {
                frame += '\x7d';
                frame += static_cast<char>(b ^ 0x20);
            } else {
                frame += static_cast<char>(b);
            }
        }
        frame += '\x7e';
        if (write(pipeOut, frame.data(), frame.size()) != static_cast<ssize_t>(frame.size())) return false;
        handle_outgoing(data);
        return true;
    }
};

Nor queueFlash;
Store queue(queueFlash);
RingNor ringFlash(13); // the inbox on the ring log, as on the T114
Ring ringLog(ringFlash);
Inbox inbox(ringLog);
Contacts contacts(ringLog);
Blocklist blocklist(ringLog);
bool isBlocked(const uint8_t source[16]) { return blocklist.contains(source); }

bool key(uint8_t k[64]) {
    for (unsigned i = 0; i < 64; ++i) k[i] = static_cast<uint8_t>(0x30 + i);
    return true;
}
Result put(const InboxEntry& entry) {
    const Result r = inbox.put(entry);
    InboxMessage m;
    char text[48];
    snprintf(text, sizeof(text), "%u stored_size=%d", inbox.count(),
             inbox.find(entry.id, m) ? static_cast<int>(m.size) : -1);
    logLine("INBOX ", text);
    return r;
}
bool pending(unsigned index, Message& out) {
    const Message* m = queue.pending(index);
    if (!m) return false;
    out = *m;
    return true;
}
Result delivered(const uint8_t id[16]) { return queue.markDelivered(id); }
void noteIn(const char* text) { logLine("NOTE IN ", text); }

const char* resultWord(Result r) {
    return r == Result::Stored ? "saved" : r == Result::Duplicate ? "unchanged" : "not saved";
}

// As rns_node.cpp: after a verified exchange the contact goes to the ring.
void seen(const uint8_t destination[16]) {
    ContactInfo c;
    if (!contactFromKnown(destination, static_cast<uint32_t>(RNS::Utilities::OS::time()), c)) return;
    const Result r = contacts.touch(c);
    char text[112];
    snprintf(text, sizeof(text), "%s %s name=%s", RNS::Bytes(destination, 16).toHex().c_str(), resultWord(r), c.name);
    logLine("CONTACT ", text);
}
void noteOut(const char* text) { logLine("NOTE OUT ", text); }
// 20 Dec 2026: as node.cpp's positionHeard, the line LOC <index> would give
PositionBook positions;
void positionHeard(const uint8_t source[16], const Position& position, bool verified) {
    PositionEntry e;
    memcpy(e.hash, source, 16);
    e.position = position;
    e.verified = verified;
    positions.add(e);
    char text[200];
    positionText(0, positions.count(), e, text, sizeof(text));
    logLine("", text);
}
void onLog(const char* msg, RNS::LogLevel) { logLine("RNS ", msg); }
// 21 Dec 2026: the link sender (voice step 1), as rns_node.cpp
void noteLink(const char* text) { logLine("NOTE LINK ", text); }
unsigned voiceDone = 0; // finished voice sends (the second goes where no path is)
void linkDone(const uint8_t id[16], bool delivered) {
    ++voiceDone;
    logLine("VOICE DONE ", (RNS::Bytes(id, 16).toHex() + (delivered ? " delivered" : " given up")).c_str());
}

uint32_t nowMs() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}
}

int main(int argc, char** argv) {
    if (argc < 2 || argc % 2) {
        fprintf(stderr, "usage: rns_pipe_node <log> [<destination hex> <text>]...\n");
        return 64;
    }
    logFile = fopen(argv[1], "w");
    if (!logFile) return 65;
    // HDLC goes to the pipe that was stdout; stdout itself now goes to the log, so stray
    // prints from libraries cannot corrupt the frame stream.
    fflush(stdout);
    pipeOut = dup(1);
    dup2(fileno(logFile), 1);
    RNS::set_log_callback(onLog);
    RNS::loglevel(RNS::LOG_WARNING);
    static microStore::Adapters::NoopFileSystem filesystem;
    RNS::Utilities::OS::register_filesystem(filesystem);
    if (const char* file = getenv("RETICULIM_RING"))
        if (!ringFlash.attach(file)) return 68;
    if (!ringLog.mount() || !queue.open(key)) return 66;
    // RETICULIM_BLOCK=<hash>[,<hash>...]: blocked senders (as BLOCK on the console).
    if (const char* list = getenv("RETICULIM_BLOCK")) {
        for (const char* p = list; strlen(p) >= 32; p += 33) {
            uint8_t h[16];
            for (unsigned k = 0; k < 16; ++k) h[k] = static_cast<uint8_t>(std::stoi(std::string(p + 2 * k, 2), nullptr, 16));
            blocklist.add(h, 0);
            if (!p[32]) break;
        }
    }
    for (int i = 2; i + 1 < argc; i += 2) {
        uint8_t id[16] = {static_cast<uint8_t>(0xe0 + i)}, dest[16];
        const std::string hex = argv[i];
        if (hex.size() != 32) return 67;
        for (unsigned k = 0; k < 16; ++k) dest[k] = static_cast<uint8_t>(std::stoi(hex.substr(2 * k, 2), nullptr, 16));
        queue.put(id, dest, reinterpret_cast<const uint8_t*>(argv[i + 1]), strlen(argv[i + 1]));
    }
    try {
        RNS::Interface pipe(new PipeLink());
        pipe.mode(RNS::Type::Interface::MODE_FULL);
        RNS::Transport::register_interface(pipe);
        pipe.start();
        RNS::Reticulum reticulum;
        reticulum.start();
        uint8_t fixture[64], k[64];
        for (unsigned i = 0; i < 64; ++i) fixture[i] = static_cast<uint8_t>(i);
        reticulumPrivateKey(fixture, k);
        RNS::Identity node(false);
        if (!node.load_private_key(RNS::Bytes(k, sizeof(k)))) return 2;
        RNS::Destination delivery(node, RNS::Type::Destination::IN,
                                  RNS::Type::Destination::SINGLE, "lxmf", "delivery");
        // As rns_node.cpp: saved contacts go to Reticulum before anything is sent.
        unsigned restored = 0;
        contacts.each([&](const ContactInfo& c) {
            restored += contactRemember(c);
            return true;
        });
        char text[32];
        snprintf(text, sizeof(text), "restored %u", restored);
        logLine("CONTACTS ", text);
        lxmfServe(delivery, NodeDisplayName, put, noteIn, seen, isBlocked);
        lxmfOnPosition(positionHeard);
        SenderTiming timing;
        timing.receiptTimeoutS = 5;
        timing.firstRetryMs = 3000;
        timing.pathRequestMs = 5000;
        LxmfSender sender(node, delivery, Outbox{pending, delivered}, noteOut, timing, seen);
        // RETICULIM_VOICE_TO=<hash>: the test clip as an audio message over a link (VOICETEST)
        LinkTiming linkTiming;
        linkTiming.pathRequestMs = 5000;
        linkTiming.linkTimeoutMs = 15000;
        linkTiming.retryMs = 3000;
        LxmfLinkSender linkSender(node, delivery, noteLink, linkDone, linkTiming);
        if (const char* to = getenv("RETICULIM_VOICE_TO")) {
            uint8_t dest[16], id[16];
            for (unsigned k = 0; k < 16; ++k) {
                dest[k] = static_cast<uint8_t>(std::stoi(std::string(to + 2 * k, 2), nullptr, 16));
                id[k] = static_cast<uint8_t>(0xa0 + k);
            }
            static uint8_t fields[VoiceTestClipSize + 16];
            const size_t n = lxmfAudioFields(AudioCodec2_2400, VoiceTestClip, VoiceTestClipSize, fields, sizeof(fields));
            linkSender.start(id, dest, nullptr, 0, fields, n);
        }
        const char* lostTo = getenv("RETICULIM_VOICE_LOST"); // after the first: a destination nobody announced
        bool lostStarted = false;
        logLine("READY ", delivery.hash().toHex().c_str());

        RNS::Bytes frame;
        bool inFrame = false, escape = false;
        uint32_t polled = 0;
        for (;;) {
            pollfd p{0, POLLIN, 0};
            if (poll(&p, 1, 5) > 0) {
                uint8_t buffer[1024];
                const ssize_t n = read(0, buffer, sizeof(buffer));
                if (n <= 0) break; // the Python side closed the pipe
                for (ssize_t i = 0; i < n; ++i) {
                    uint8_t b = buffer[i];
                    if (inFrame && b == 0x7e) {
                        inFrame = false;
                        if (frame.size()) static_cast<PipeLink*>(pipe.get())->inject(frame);
                    } else if (b == 0x7e) {
                        inFrame = true;
                        frame = RNS::Bytes();
                    } else if (inFrame) {
                        if (b == 0x7d) {
                            escape = true;
                            continue;
                        }
                        if (escape) {
                            b ^= 0x20;
                            escape = false;
                        }
                        frame.append(b);
                    }
                }
            }
            reticulum.loop();
            if (nowMs() - polled >= 200) {
                polled = nowMs();
                sender.poll(polled, true);
                linkSender.poll(polled, true);
                if (lostTo && !lostStarted && voiceDone == 1) {
                    lostStarted = true;
                    linkSender.timing().pathWaitMs = 8000;
                    uint8_t dest[16], id[16];
                    for (unsigned k = 0; k < 16; ++k) {
                        dest[k] = static_cast<uint8_t>(std::stoi(std::string(lostTo + 2 * k, 2), nullptr, 16));
                        id[k] = static_cast<uint8_t>(0xb0 + k);
                    }
                    static const uint8_t fields[] = {0x81, 0x07, 0x92, 0x08, 0xc4, 0x00};
                    linkSender.start(id, dest, nullptr, 0, fields, sizeof(fields));
                }
                lxmfServicePoll();
            }
        }
    } catch (const std::exception& e) {
        logLine("EXCEPTION ", e.what());
        return 3;
    }
    return 0;
}
