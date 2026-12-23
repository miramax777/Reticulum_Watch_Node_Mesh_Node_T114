// Host test of the node's text command protocol (USB console and BLE link, protocol v0).
#include "../t114/console.h"
#include "../t114/heard.h"
#include "../t114/voice.h"
#include "nor.h"
#include "ring_nor.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace reticulim;

namespace {
bool key(uint8_t* k) {
    for (unsigned i = 0; i < 64; ++i) k[i] = static_cast<uint8_t>(i);
    return true;
}

std::vector<std::string> lines(LineReader& reader, const std::string& bytes) {
    std::vector<std::string> out;
    for (unsigned char c : bytes) {
        LineReader::Event e = reader.feed(c);
        if (e == LineReader::Line) out.push_back(reader.line());
        if (e == LineReader::Invalid) out.push_back("<invalid>");
        if (e == LineReader::Repeat) out.push_back("<repeat>");
    }
    return out;
}

struct Node {
    Nor flash;
    Store queue{flash};
    PublicAddress address{};
    Reply reply;
    Node() {
        assert(queue.open(key));
        for (unsigned i = 0; i < 16; ++i) { address.identity[i] = 0x10 + i; address.delivery[i] = 0xa0 + i; }
    }
    std::string run(const std::string& command, bool online = true, bool* writes = nullptr) {
        char line[LineMax];
        snprintf(line, sizeof(line), "%s", command.c_str());
        bool changed = execute(line, queue, address, online, reply);
        if (writes) *writes = changed;
        assert(strlen(reply.text) == reply.length);
        return reply.text;
    }
};

const std::string ID1 = "00000000000000000000000000000001";
const std::string ID2 = "00000000000000000000000000000002";
const std::string DEST = "11111111111111111111111111111111";
}

int main() {
    // Line assembly: LF or CRLF end a line; split delivery (20-byte BLE writes) does not matter.
    LineReader reader;
    assert((lines(reader, "INFO\nNEXT\r\n") == std::vector<std::string>{"INFO", "NEXT"}));
    assert((lines(reader, "IN") == std::vector<std::string>{}));
    assert((lines(reader, "FO\n") == std::vector<std::string>{"INFO"}));
    assert((lines(reader, "BAD\x01LINE\nINFO\n") == std::vector<std::string>{"<invalid>", "INFO"}));
    // UTF-8 (13 Dec 2026): Cyrillic is kept, broken sequences make the line invalid, and
    // Backspace removes a whole character.
    assert((lines(reader, "\xd0\x9f\n") == std::vector<std::string>{"\xd0\x9f"}));
    assert((lines(reader, "NAME \xd0\x9d\xd0\xbe\xd0\xb4\xd0\xb0\n") == std::vector<std::string>{"NAME \xd0\x9d\xd0\xbe\xd0\xb4\xd0\xb0"}));
    assert((lines(reader, "\xd0\n\xd0\x9f" "A\x9f\n\xc0\xaf\n\xc2\x85\n\xed\xa0\x80\nINFO\n") ==
            std::vector<std::string>{"<invalid>", "<invalid>", "<invalid>", "<invalid>", "<invalid>", "INFO"}));
    assert((lines(reader, "A\xd0\x9f\x7f\x7f\n") == std::vector<std::string>{""}));
    assert((lines(reader, "\xf0\x9f\x98\x80" "X\x7f\x7fZ\n") == std::vector<std::string>{"Z"}));
    assert((lines(reader, std::string(LineMax, 'A') + "\nNEXT\n") == std::vector<std::string>{"<invalid>", "NEXT"}));
    assert((lines(reader, std::string(LineMax - 2, 'A') + "\n").at(0).size() == LineMax - 2));
    // Typing on a terminal: Backspace (DEL from macOS Terminal, BS), arrow keys, tab.
    assert((lines(reader, "PARX\x7fT\n") == std::vector<std::string>{"PART"}));
    assert((lines(reader, "RE\x08\x08READ\n") == std::vector<std::string>{"READ"}));
    assert((lines(reader, "\x7f\x7fINFO\n") == std::vector<std::string>{"INFO"}));
    assert((lines(reader, "IN\x1b[DFO\x1b[C\x1bOA\x1b[1;5C\n") == std::vector<std::string>{"INFO"}));
    assert((lines(reader, "PART\tX\n") == std::vector<std::string>{"PART X"}));
    assert((lines(reader, "A\x1b\nINFO\n") == std::vector<std::string>{"A", "INFO"}));
    // Up arrow alone, then Enter: repeat (CR LF from miniterm too); with text: the text
    assert((lines(reader, "\x1b[A\r\n\x1bOA\n\x1b[A\x1b[A\r\n") ==
            std::vector<std::string>{"<repeat>", "<repeat>", "<repeat>"}));
    assert((lines(reader, "\x1b[AGPS\r\n\x1b[B\n\r\n") == std::vector<std::string>{"GPS", "", ""}));
    assert((lines(reader, "\x1b[A\x80\n\n") == std::vector<std::string>{"<invalid>", ""})); // reset after a line
    assert((lines(reader, "BAD\x01\x7fLINE\nINFO\n") == std::vector<std::string>{"<invalid>", "INFO"}));

    Node node;
    bool writes = true;
    assert(node.run("INFO", true, &writes) ==
           "IDENTITY 101112131415161718191a1b1c1d1e1f DELIVERY a0a1a2a3a4a5a6a7a8a9aaabacadaeaf");
    assert(!writes);
    assert(node.run("INFO", false) == "ERR STORAGE");
    assert(node.run("NEXT") == "EMPTY");
    assert(node.run("PUT " + ID1 + " " + DEST + " d09f", true, &writes) == "ACK STORED " + ID1);
    assert(writes);
    assert(node.run("PUT " + ID1 + " " + DEST + " d09f") == "ACK ALREADY_STORED " + ID1);
    assert(node.run("PUT " + ID1 + " " + DEST + " d0a0") == "ERR ID_CONFLICT " + ID1);
    assert(node.run("NEXT") == "QUEUED " + ID1 + " " + DEST + " d09f");
    assert(node.run("GET " + ID2) == "ERR UNKNOWN_ID");
    assert(node.run("FORGET " + ID1) == "ERR STILL_QUEUED " + ID1);
    assert(node.run("CANCEL " + ID1) == "ACK CANCELLED " + ID1);
    assert(node.run("GET " + ID1) == "CANCELLED " + ID1 + " " + DEST + " d09f");
    assert(node.run("FORGET " + ID1) == "ACK FORGOTTEN " + ID1);
    assert(node.run("PUT " + ID2 + " " + DEST + " zz") == "ERR INVALID " + ID2);
    assert(node.run("PUT " + ID2 + " " + DEST) == "ERR INVALID " + ID2);
    assert(node.run("HELLO") == "ERR INVALID");
    assert(node.run("") == "ERR INVALID");

    // The longest record reply (192-byte body) fits one reply line.
    const std::string body(2 * MaxBody, 'f');
    assert(node.run("PUT " + ID2 + " " + DEST + " " + body) == "ACK STORED " + ID2);
    const std::string record = node.run("NEXT");
    assert(record == "QUEUED " + ID2 + " " + DEST + " " + body);
    assert(record.size() < LineMax);
    puts("OK: console protocol (line assembly, all commands, longest reply)");

    // Inbox commands on the ring log
    RingNor ringFlash(13);
    Ring ring(ringFlash);
    Inbox inbox(ring);
    Reply r;
    assert(!executeInbox("NEXT", inbox, r));        // not an inbox command
    assert(executeInbox("INBOX", inbox, r) && std::string(r.text) == "ERR STORAGE");
    assert(ring.mount());
    assert(executeInbox("INBOX", inbox, r) && std::string(r.text) == "INBOX 0");
    assert(executeInbox("READ", inbox, r) && std::string(r.text) == "EMPTY");
    uint8_t msgId[16], source[16];
    for (unsigned i = 0; i < 16; ++i) { msgId[i] = 0xc0 + i; source[i] = 0x50 + i; }
    const std::string hello = "Привет"; // 12 bytes
    InboxEntry e;
    e.id = msgId;
    e.source = source;
    e.time = 1795632000;
    e.flags = 0x01; // verified
    e.content = reinterpret_cast<const uint8_t*>(hello.data());
    e.size = hello.size();
    assert(inbox.put(e) == Result::Stored && inbox.put(e) == Result::Duplicate);
    const std::string MID = "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf", SRC = "505152535455565758595a5b5c5d5e5f";
    const std::string MSG = "MSG " + MID + " " + SRC + " 1795632000 01 d09fd180d0b8d0b2d0b5d182";
    assert(executeInbox("INBOX", inbox, r) && std::string(r.text) == "INBOX 1");
    assert(executeInbox("READ", inbox, r) && std::string(r.text) == MSG);
    assert(executeInbox(("READ " + MID).c_str(), inbox, r) && std::string(r.text) == MSG);
    assert(executeInbox(("READ " + SRC).c_str(), inbox, r) && std::string(r.text) == "ERR UNKNOWN_ID " + SRC);
    assert(executeInbox("READ zz", inbox, r) && std::string(r.text) == "ERR INVALID");
    assert(executeInbox(("PART " + MID + " 0").c_str(), inbox, r) &&
           std::string(r.text) == "PART " + MID + " 0 12 d09fd180d0b8d0b2d0b5d182");
    assert(executeInbox(("PART " + MID + " 6").c_str(), inbox, r) &&
           std::string(r.text) == "PART " + MID + " 6 12 d0b2d0b5d182");
    assert(executeInbox(("PART " + MID + " 12").c_str(), inbox, r) && std::string(r.text) == "PART " + MID + " 12 12 ");
    assert(executeInbox(("PART " + MID + " 13").c_str(), inbox, r) && std::string(r.text) == "ERR INVALID");
    assert(executeInbox(("PART " + MID).c_str(), inbox, r) &&
           std::string(r.text) == "PART " + MID + " 0 12 d09fd180d0b8d0b2d0b5d182");
    assert(executeInbox("LIST", inbox, r) && std::string(r.text) == "LIST 1 0 " + MID);
    assert(executeInbox("LIST 1", inbox, r) && std::string(r.text) == "LIST 1 1");
    assert(executeInbox("LIST x", inbox, r) && std::string(r.text) == "ERR INVALID");
    assert(executeInbox(("PART " + MID + " x").c_str(), inbox, r) && std::string(r.text) == "ERR INVALID");
    assert(executeInbox(("PART " + SRC + " 0").c_str(), inbox, r) && std::string(r.text) == "ERR UNKNOWN_ID " + SRC);
    assert(executeInbox(("DONE " + MID).c_str(), inbox, r) && std::string(r.text) == "ACK DONE " + MID);
    assert(executeInbox(("DONE " + MID).c_str(), inbox, r) && std::string(r.text) == "ERR UNKNOWN_ID " + MID);
    assert(inbox.put(e) == Result::Stored && executeInbox("DONE ALL", inbox, r) && std::string(r.text) == "ACK DONE ALL 1");
    assert(executeInbox("DONE ALL", inbox, r) && std::string(r.text) == "ACK DONE ALL 0");
    assert(executeInbox("INBOX", inbox, r) && std::string(r.text) == "INBOX 0");

    // A long Cyrillic text: MSG holds the first piece (whole characters, flag 02), PART
    // gives the rest; the pieces put together are the text. It survives a remount.
    std::string text;
    while (text.size() < 3900) text += "Съешь же ещё этих мягких французских булок. ";
    e.content = reinterpret_cast<const uint8_t*>(text.data());
    e.size = text.size();
    msgId[0] = 0xd0;
    assert(inbox.put(e) == Result::Stored);
    Ring again(ringFlash);
    Inbox reopened(again);
    assert(again.mount());
    assert(executeInbox("READ", reopened, r));
    const std::string msg(r.text);
    const std::string head = "MSG d0c1c2c3c4c5c6c7c8c9cacbcccdcecf " + SRC + " 1795632000 03 ";
    assert(msg.compare(0, head.size(), head) == 0 && r.length < LineMax - 1);
    auto unhex = [](const std::string& h) {
        std::string out;
        for (size_t i = 0; i + 1 < h.size(); i += 2) out += static_cast<char>(std::stoi(h.substr(i, 2), nullptr, 16));
        return out;
    };
    std::string joined = unhex(msg.substr(head.size()));
    assert(joined.size() <= PartMax && (static_cast<uint8_t>(text[joined.size()]) & 0xc0) != 0x80);
    const std::string ID = "d0c1c2c3c4c5c6c7c8c9cacbcccdcecf";
    unsigned parts = 1;
    while (joined.size() < text.size()) {
        assert(executeInbox(("PART " + ID + " " + std::to_string(joined.size())).c_str(), reopened, r));
        const std::string line(r.text);
        const std::string prefix = "PART " + ID + " " + std::to_string(joined.size()) + " " + std::to_string(text.size()) + " ";
        assert(line.compare(0, prefix.size(), prefix) == 0 && r.length < LineMax - 1);
        const std::string piece = unhex(line.substr(prefix.size()));
        assert(!piece.empty() && piece.size() <= PartMax);
        joined += piece;
        assert(joined.size() == text.size() || (static_cast<uint8_t>(text[joined.size()]) & 0xc0) != 0x80);
        ++parts;
    }
    assert(joined == text);
    // The longest MSG reply (10-digit time, PartMax bytes of ASCII) fits one line.
    const std::string ascii(500, 'z');
    e.content = reinterpret_cast<const uint8_t*>(ascii.data());
    e.size = ascii.size();
    e.time = 4000000000u;
    msgId[0] = 0xc0;
    assert(reopened.put(e) == Result::Stored);
    assert(executeInbox("READ c0c1c2c3c4c5c6c7c8c9cacbcccdcecf", reopened, r) && r.length < LineMax - 1 &&
           r.length == 4 + 32 + 1 + 32 + 15 + 2 * PartMax);
    // LIST pages in order of arrival; a full page fits one line.
    for (unsigned i = 0; i < 20; ++i) {
        msgId[0] = static_cast<uint8_t>(0x10 + i);
        e.size = 1;
        assert(reopened.put(e) == Result::Stored);
    }
    assert(executeInbox("LIST", reopened, r) && r.length < LineMax - 1);
    const std::string first(r.text);
    assert(first.compare(0, 9 + 3 * 33, "LIST 22 0 d0c1c2c3c4c5c6c7c8c9cacbcccdcecf c0c1c2c3c4c5c6c7c8c9cacbcccdcecf"
                                        " 10c1c2c3c4c5c6c7c8c9cacbcccdcecf") == 0);
    assert(first.size() == 9 + 13 * 33);
    assert(executeInbox("LIST 13", reopened, r));
    const std::string second(r.text);
    assert(second.size() == 10 + 9 * 33 && second.compare(0, 11, "LIST 22 13 ") == 0);
    assert(second.compare(second.size() - 32, 32, "23c1c2c3c4c5c6c7c8c9cacbcccdcecf") == 0);
    printf("OK: inbox commands on the ring log (INBOX, READ, READ <id>, PART, DONE; %zu-byte text in %u pieces, "
           "after a remount)\n", text.size(), parts);

    // Contacts on the same ring: new, unchanged, changed, refresh, LRU beyond ContactMax,
    // DROP, commands, remount.
    {
        RingNor cf(13);
        Ring cring(cf);
        Contacts contacts(cring);
        Reply cr;
        assert(!executeContacts("INBOX", contacts, cr));
        assert(executeContacts("CONTACTS", contacts, cr) && std::string(cr.text) == "ERR STORAGE");
        assert(cring.mount());
        assert(executeContacts("CONTACTS", contacts, cr) && std::string(cr.text) == "CONTACTS 0 0");
        auto make = [](uint8_t tag, uint32_t last, const char* name) {
            ContactInfo c;
            memset(c.hash, tag, 16);
            memset(c.key, tag ^ 0x5a, 64);
            c.last = last;
            c.nameSize = static_cast<uint8_t>(strlen(name));
            memcpy(c.name, name, c.nameSize);
            c.appSize = 3;
            c.app[0] = 0x91; c.app[1] = 0xc4; c.app[2] = 0x00;
            return c;
        };
        const uint32_t t = 1797000000;
        ContactInfo a = make(0xa1, t, "Sideband");
        assert(contacts.touch(a) == Result::Stored);
        const RingStats before = cring.stats();
        assert(contacts.touch(a) == Result::Duplicate);                  // same: nothing written
        a.last = t + 3600;
        assert(contacts.touch(a) == Result::Duplicate);                  // an hour later: still not
        assert(cring.stats().records == before.records && cring.stats().liveBytes == before.liveBytes);
        a.last = t + ContactRefreshS;
        assert(contacts.touch(a) == Result::Stored);                     // a day later: refreshed
        a.last = 0;
        assert(contacts.touch(a) == Result::Duplicate);                  // no clock: keeps the time
        ContactInfo got;
        assert(contacts.find(a.hash, got) && got.last == t + ContactRefreshS && std::string(got.name) == "Sideband");
        ContactInfo renamed = make(0xa1, t + ContactRefreshS + 10, "Anonymous Peer");
        assert(contacts.touch(renamed) == Result::Stored && contacts.count() == 1);
        assert(contacts.find(a.hash, got) && std::string(got.name) == "Anonymous Peer" && got.appSize == 3);
        // 64 more: the least recently seen goes first
        for (unsigned i = 0; i < ContactMax; ++i) assert(contacts.touch(make(static_cast<uint8_t>(i), t + i, "x")) == Result::Stored);
        assert(contacts.count() == ContactMax);
        uint8_t h0[16];
        memset(h0, 0, 16);
        assert(!contacts.find(h0, got));                                 // t + 0 was the oldest
        assert(contacts.find(a.hash, got));                              // the renamed one is newest
        assert(contacts.at(0, got) && !memcmp(got.hash, a.hash, 16));
        assert(contacts.at(1, got) && got.hash[0] == ContactMax - 1);
        // commands
        const std::string A(32, 'a');
        const std::string AH = "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1";
        assert(executeContacts("CONTACTS", contacts, cr));
        std::string list(cr.text);
        assert(list.compare(0, 14 + 32, "CONTACTS 64 0 " + AH) == 0 && list.size() == 13 + 13 * 33);
        assert(executeContacts("CONTACTS 60", contacts, cr) && std::string(cr.text).size() == 14 + 4 * 33);
        assert(executeContacts(("CONTACT " + AH).c_str(), contacts, cr));
        assert(std::string(cr.text) == "CONTACT " + AH + " " + std::to_string(t + ContactRefreshS + 10) +
                                       " 416e6f6e796d6f75732050656572"); // "Anonymous Peer"
        assert(executeContacts(("DROP " + AH).c_str(), contacts, cr) && std::string(cr.text) == "ACK DROPPED " + AH);
        assert(executeContacts(("DROP " + AH).c_str(), contacts, cr) && std::string(cr.text) == "ERR UNKNOWN_ID " + AH);
        assert(executeContacts(("CONTACT " + AH).c_str(), contacts, cr) && std::string(cr.text) == "ERR UNKNOWN_ID " + AH);
        assert(executeContacts("CONTACT zz", contacts, cr) && std::string(cr.text) == "ERR INVALID");
        assert(contacts.count() == ContactMax - 1);
        Ring again(cf);
        Contacts reopened(again);
        assert(again.mount() && reopened.count() == ContactMax - 1);
        unsigned seen = 0;
        reopened.each([&](const ContactInfo& c) { seen += c.nameSize == 1; return true; });
        assert(seen == ContactMax - 1);
        // Blocklist on the same ring: BLOCK drops the contact, UNBLOCK, BLOCKED, limits.
        Blocklist blocked(again);
        const std::string B1(32, 'b');
        uint8_t b1[16];
        memset(b1, 0xbb, 16);
        assert(executeBlocklist("BLOCKED", blocked, reopened, t, cr) && std::string(cr.text) == "BLOCKED 0 0");
        ContactInfo victim = make(0xbb, t, "spam");
        assert(reopened.touch(victim) == Result::Stored);
        assert(executeBlocklist(("BLOCK " + B1).c_str(), blocked, reopened, t, cr) && std::string(cr.text) == "ACK BLOCKED " + B1);
        assert(blocked.contains(b1) && !reopened.find(b1, got));
        assert(executeBlocklist(("BLOCK " + B1).c_str(), blocked, reopened, t, cr) &&
               std::string(cr.text) == "ACK BLOCKED " + B1 && blocked.count() == 1); // already: once
        assert(executeBlocklist("BLOCKED", blocked, reopened, t, cr) && std::string(cr.text) == "BLOCKED 1 0 " + B1);
        assert(executeBlocklist(("UNBLOCK " + B1).c_str(), blocked, reopened, t, cr) && std::string(cr.text) == "ACK UNBLOCKED " + B1);
        assert(executeBlocklist(("UNBLOCK " + B1).c_str(), blocked, reopened, t, cr) && std::string(cr.text) == "ERR UNKNOWN_ID " + B1);
        assert(!blocked.contains(b1) && !executeBlocklist("CONTACTS", blocked, reopened, t, cr));
        assert(executeBlocklist("BLOCK zz", blocked, reopened, t, cr) && std::string(cr.text) == "ERR INVALID");
        for (unsigned i = 0; i < BlockMax; ++i) {
            uint8_t h[16];
            memset(h, 0, 16);
            h[0] = static_cast<uint8_t>(i);
            h[1] = 0x77;
            assert(blocked.add(h, t) == Result::Stored);
        }
        assert(blocked.add(b1, t) == Result::Full && blocked.count() == BlockMax);
        Ring third(cf);
        Blocklist reblocked(third);
        assert(third.mount() && reblocked.count() == BlockMax);
        assert(executeBlocklist("BLOCKED 60", reblocked, reopened, t, cr) && std::string(cr.text).size() == 13 + 4 * 33);
        puts("OK: contacts on the ring log (unchanged not rewritten, daily refresh, rename, LRU at 64, "
             "CONTACTS, CONTACT, DROP, remount; BLOCK, UNBLOCK, BLOCKED)");
    }
    {
        // Heard announces (15 Dec 2026): newest first, one entry per destination, a known
        // name kept when a later announce has none, the oldest out at HeardMax.
        HeardList list;
        HeardInfo a;
        a.hash[0] = 0xbb;
        strcpy(a.name, "Anonymous Peer");
        a.time = 100;
        a.hops = 1;
        a.rssi = -37;
        a.snrQuarter = 50;
        list.add(a);
        HeardInfo b;
        b.hash[0] = 0xa8;
        b.time = 110;
        list.add(b);
        HeardInfo again = a;
        again.name[0] = 0;
        again.time = 120;
        list.add(again);
        HeardInfo h;
        assert(list.count() == 2 && list.at(0, h) && h.hash[0] == 0xbb && h.time == 120 && h.count == 2 &&
               !strcmp(h.name, "Anonymous Peer"));
        assert(list.at(1, h) && h.hash[0] == 0xa8 && h.count == 1 && !list.at(2, h));
        char text[200];
        list.at(0, h);
        heardText(0, 2, h, text, sizeof text);
        assert(std::string(text) == "HEARD 0 2 bb000000000000000000000000000000 120 1 -37 50 416e6f6e796d6f75732050656572");
        list.at(1, h);
        heardText(1, 2, h, text, sizeof text);
        assert(std::string(text) == "HEARD 1 2 a8000000000000000000000000000000 110 0 -128 -128 ");
        for (unsigned i = 0; i < HeardMax + 3; ++i) {
            HeardInfo x;
            x.hash[0] = 1;
            x.hash[1] = static_cast<uint8_t>(i);
            list.add(x);
        }
        assert(list.count() == HeardMax && list.at(0, h) && h.hash[1] == HeardMax + 2);
        assert(list.at(HeardMax - 1, h) && h.hash[0] == 1 && h.hash[1] == 3); // a, b and 0..2 dropped out
        {
            // heard before the clock was set: dated once it is (19 Dec 2026)
            HeardList d;
            HeardInfo a;
            a.hash[0] = 1;
            a.ms = 5000;
            d.add(a);
            HeardInfo b;
            b.hash[0] = 2;
            b.time = 1797700000;
            b.ms = 9000;
            d.add(b);
            assert(d.datedBefore(1797704957, 125000) == 1);
            HeardInfo out;
            assert(d.at(1, out) && out.time == 1797704957 - 120); // dated by its millis
            assert(d.at(0, out) && out.time == 1797700000); // a dated one stays
        }
        puts("OK: heard announces (newest first, refresh keeps the name, oldest out at 24, HEARD line, dated after TIME)");
    }

    // 21 Dec 2026: voice step 0, a file from the watch in base64 pieces (voice.h)
    {
        uint8_t out[16];
        assert(base64Decode("", 0, out, sizeof out) == 0);
        assert(base64Decode("TWFu", 4, out, sizeof out) == 3 && !memcmp(out, "Man", 3));
        assert(base64Decode("TWE=", 4, out, sizeof out) == 2 && !memcmp(out, "Ma", 2));
        assert(base64Decode("TQ==", 4, out, sizeof out) == 1 && out[0] == 'M');
        assert(base64Decode("TQ", 2, out, sizeof out) == 1);       // no padding
        assert(base64Decode("T", 1, out, sizeof out) == -1);       // a lone character
        assert(base64Decode("TW#u", 4, out, sizeof out) == -1);    // not base64
        assert(base64Decode("TWFuTWFu", 8, out, 5) == -1);         // out too small
        assert(base64Decode("+/+/", 4, out, sizeof out) == 3 && out[0] == 0xfb && out[1] == 0xff && out[2] == 0xbf);
        char text[16];
        assert(base64Encode(reinterpret_cast<const uint8_t*>("Man"), 3, text, sizeof text) == 4 && !strcmp(text, "TWFu"));
        assert(base64Encode(reinterpret_cast<const uint8_t*>("Ma"), 2, text, sizeof text) == 4 && !strcmp(text, "TWE="));
        assert(base64Encode(reinterpret_cast<const uint8_t*>("M"), 1, text, sizeof text) == 4 && !strcmp(text, "TQ=="));
        assert(base64Encode(nullptr, 0, text, sizeof text) == 0 && !text[0]);
        assert(base64Encode(reinterpret_cast<const uint8_t*>("Man"), 3, text, 4) == 0); // no room for the zero
        {
            uint8_t all[256], back[256];
            char wide[400];
            for (unsigned i = 0; i < 256; ++i) all[i] = static_cast<uint8_t>(i);
            for (size_t n = 0; n <= 256; n += 37) {
                const size_t k = base64Encode(all, n, wide, sizeof wide);
                assert(k == (n + 2) / 3 * 4 && base64Decode(wide, k, back, sizeof back) == static_cast<long>(n) &&
                       !memcmp(all, back, n));
            }
        }
        // zlib.crc32(b"123456789") == 0xcbf43926, also in two blocks
        const uint8_t digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
        assert(crc32Update(0, digits, 9) == 0xcbf43926u);
        assert(crc32Update(crc32Update(0, digits, 4), digits + 4, 5) == 0xcbf43926u);
        assert(crc32Update(0, digits, 0) == 0);

        VoiceIntake v;
        std::vector<std::string> usbLines;
        static std::vector<std::string>* sink;
        sink = &usbLines;
        auto usb = [](const char* line, const char* data) {
            sink->push_back(std::string(line) + (data ? std::string(" ") + data : std::string()));
        };
        char r[80];
        auto run = [&](const char* args) {
            voiceCommand(v, args, r, sizeof r, usb);
            return std::string(r);
        };
        assert(run("TWFu") == "ERR INVALID");         // no offset
        assert(run("0 TWFu") == "ERR VOICE IDLE");    // no BEGIN
        assert(run("END cbf43926") == "ERR VOICE IDLE");
        assert(run("BEGIN 0") == "ERR VOICE SIZE");
        assert(run("BEGIN 2097153") == "ERR VOICE SIZE"); // over 2 MB
        assert(run("BEGIN x") == "ERR INVALID");
        assert(run("BEGIN 9") == "ACK VOICE BEGIN");
        assert(run("0 MTIz") == "ACK VOICE 3");      // "123"
        assert(run("0 MTIz") == "ERR VOICE ORDER 3"); // the same again
        assert(run("3 NDU2Nzg5") == "ACK VOICE 9");  // "456789"
        assert(run("9 MA==") == "ERR VOICE SIZE");   // past the announced size
        assert(run("9 !!!!") == "ERR INVALID");
        assert(run("END cbf4392") == "ERR INVALID");
        assert(run("END cbf43926") == "ACK VOICE END 9 cbf43926");
        assert(!v.open());
        assert(usbLines.size() == 4 && usbLines[0] == "# VOICE BEGIN 9" && usbLines[1] == "# VOICE 0 MTIz" &&
               usbLines[2] == "# VOICE 3 NDU2Nzg5" && usbLines[3] == "# VOICE END 9 cbf43926 ok");
        // a wrong CRC, a short file
        assert(run("BEGIN 9") == "ACK VOICE BEGIN" && run("0 MTIz") == "ACK VOICE 3" && run("3 NDU2Nzg5") == "ACK VOICE 9");
        assert(run("END 00000000") == "ERR VOICE CRC cbf43926" && usbLines.back() == "# VOICE END 9 cbf43926 bad");
        assert(run("BEGIN 9") == "ACK VOICE BEGIN" && run("0 MTIz") == "ACK VOICE 3");
        assert(run("END cbf43926") == "ERR VOICE SIZE" && !v.open());
        // a BEGIN during a transfer starts over; the longest piece the watch sends (330 bytes)
        assert(run("BEGIN 400") == "ACK VOICE BEGIN");
        std::string b64;
        static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 440; ++i) b64 += alphabet[i % 64];
        assert(run(("0 " + b64).c_str()) == "ACK VOICE 330");
        // step 1b: the sink sees the transfer (begin, pieces in order, end), and a BEGIN that
        // breaks off an open transfer ends it as failed
        {
            static std::vector<std::string> events;
            static std::string kept;
            events.clear();
            const VoiceSink keep{
                [](uint32_t size) { events.push_back("begin " + std::to_string(size)); kept.clear(); return true; },
                [](uint32_t offset, const uint8_t* bytes, size_t size) {
                    events.push_back("data " + std::to_string(offset) + " " + std::to_string(size));
                    kept.append(reinterpret_cast<const char*>(bytes), size);
                },
                [](bool ok) { events.push_back(ok ? "end ok" : "end bad"); }};
            auto runKept = [&](const char* args) {
                voiceCommand(v, args, r, sizeof r, nullptr, &keep);
                return std::string(r);
            };
            assert(runKept("BEGIN 9") == "ACK VOICE BEGIN"); // breaks off the 400-byte transfer
            assert(runKept("0 MTIz") == "ACK VOICE 3" && runKept("0 MTIz") == "ERR VOICE ORDER 3");
            assert(runKept("3 NDU2Nzg5") == "ACK VOICE 9" && runKept("END cbf43926") == "ACK VOICE END 9 cbf43926");
            assert(kept == "123456789");
            assert(events.size() == 5 && events[0] == "end bad" && events[1] == "begin 9" && events[2] == "data 0 3" &&
                   events[3] == "data 3 6" && events[4] == "end ok");
            assert(runKept("BEGIN 9") == "ACK VOICE BEGIN" && runKept("END cbf43926") == "ERR VOICE SIZE" &&
                   events.back() == "end bad");
            assert(runKept("END cbf43926") == "ERR VOICE IDLE" && events.size() == 7); // nothing open: no end

            // 22 Dec 2026: VOICE BIN, the bytes raw, an ACK after every window and at the end
            std::vector<uint8_t> file(VoiceWindow * 2 + 100);
            for (size_t i = 0; i < file.size(); ++i) file[i] = static_cast<uint8_t>(i * 7 + 3);
            const uint32_t size = static_cast<uint32_t>(file.size());
            char crcText[16];
            snprintf(crcText, sizeof crcText, "%08x", crc32Update(0, file.data(), file.size()));
            usbLines.clear();
            sink = &usbLines;
            events.clear();
            voiceCommand(v, ("BIN " + std::to_string(size)).c_str(), r, sizeof r, usb, &keep);
            assert(std::string(r) == "ACK VOICE BIN " + std::to_string(VoiceWindow) && v.binary());
            std::vector<std::string> acks;
            for (size_t at = 0; at < file.size();) { // as BLE delivers it: 64 bytes at a time
                const size_t n = std::min<size_t>(64, file.size() - at);
                size_t used = 0;
                while (used < n) {
                    const size_t k = voiceRaw(v, file.data() + at + used, n - used, r, sizeof r, usb, &keep);
                    assert(k > 0);
                    used += k;
                    if (r[0]) acks.push_back(r);
                }
                at += n;
            }
            assert(acks.size() == 3 && acks[0] == "ACK VOICE 4096" && acks[1] == "ACK VOICE 8192" &&
                   acks[2] == "ACK VOICE " + std::to_string(size));
            assert(!v.binary() && v.open());
            assert(voiceRaw(v, file.data(), 10, r, sizeof r, usb, &keep) == 0 && !r[0]); // nothing more taken
            voiceCommand(v, ("END " + std::string(crcText)).c_str(), r, sizeof r, usb, &keep);
            assert(std::string(r) == "ACK VOICE END " + std::to_string(size) + " " + crcText);
            assert(kept == std::string(file.begin(), file.end()));
            assert(events.front() == "begin " + std::to_string(size) && events.back() == "end ok");
            // USB: the same lines as text pieces, 330 bytes each, which voice_capture.py joins
            std::string joined;
            uint32_t expect = 0;
            for (size_t i = 1; i + 1 < usbLines.size(); ++i) {
                const std::string& l = usbLines[i];
                const size_t sp = l.find(' ', 8);
                assert(l.compare(0, 8, "# VOICE ") == 0 && std::stoul(l.substr(8, sp - 8)) == expect);
                uint8_t piece[400];
                const long n = base64Decode(l.c_str() + sp + 1, l.size() - sp - 1, piece, sizeof piece);
                assert(n > 0 && n <= 330);
                joined.append(reinterpret_cast<char*>(piece), static_cast<size_t>(n));
                expect += static_cast<uint32_t>(n);
            }
            assert(usbLines.front() == "# VOICE BEGIN " + std::to_string(size) && joined == kept);
            // a broken binary transfer: aborted, the sink told, the next BEGIN works again
            voiceCommand(v, "BIN 100", r, sizeof r, nullptr, &keep);
            assert(voiceRaw(v, file.data(), 40, r, sizeof r, nullptr, &keep) == 40 && !r[0] && v.binary());
            voiceBinaryAbort(v, "TIMEOUT", r, sizeof r, &keep);
            assert(std::string(r) == "ERR VOICE TIMEOUT 40" && !v.binary() && !v.open() && events.back() == "end bad");
            voiceCommand(v, "BEGIN 9", r, sizeof r, nullptr, &keep);
            assert(std::string(r) == "ACK VOICE BEGIN" && !v.binary());
            voiceCommand(v, "BIN 0", r, sizeof r, nullptr, &keep);
            assert(std::string(r) == "ERR VOICE SIZE");

            // 0.11.2: a stream, BIN <size> <crc>: no window ACKs, the node's own answer after
            // the last byte, the same USB lines and sink calls as the other ways
            auto feed = [&](const uint8_t* data, size_t n, std::vector<std::string>& answers, void (*lines)(const char*, const char*)) {
                for (size_t at = 0; at < n;) {
                    const size_t k = voiceRaw(v, data + at, std::min<size_t>(64, n - at), r, sizeof r, lines, &keep);
                    if (!k) break;
                    at += k;
                    if (r[0]) answers.push_back(r);
                }
            };
            usbLines.clear();
            events.clear();
            kept.clear();
            voiceCommand(v, ("BIN " + std::to_string(size) + " " + crcText).c_str(), r, sizeof r, usb, &keep);
            assert(std::string(r) == "ACK VOICE BIN 0" && v.binary() && v.stream() && !v.test());
            std::vector<std::string> answers;
            feed(file.data(), file.size(), answers, usb);
            assert(answers.size() == 1 && answers[0] == "ACK VOICE END " + std::to_string(size) + " " + crcText);
            assert(!v.open() && !v.binary() && kept == std::string(file.begin(), file.end()));
            // (the BEGIN 9 above was still open: the stream broke it off)
            assert(events.size() > 2 && events[0] == "end bad" && events[1] == "begin " + std::to_string(size) &&
                   events.back() == "end ok");
            assert(usbLines.front() == "# VOICE BEGIN " + std::to_string(size) &&
                   usbLines.back() == "# VOICE END " + std::to_string(size) + " " + crcText + " ok");
            // a wrong CRC: the answer says so, the sink hears "bad"
            answers.clear();
            voiceCommand(v, "BIN 9 00000000", r, sizeof r, nullptr, &keep);
            assert(std::string(r) == "ACK VOICE BIN 0");
            feed(reinterpret_cast<const uint8_t*>("123456789"), 9, answers, nullptr);
            assert(answers.size() == 1 && answers[0] == "ERR VOICE CRC cbf43926" && events.back() == "end bad");
            // TEST (the lab's queue test): checked, but nothing kept and nothing on USB
            usbLines.clear();
            const size_t eventsBefore = events.size();
            answers.clear();
            voiceCommand(v, "BIN 9 CBF43926 TEST", r, sizeof r, usb, &keep);
            assert(std::string(r) == "ACK VOICE BIN 0" && v.test() && v.stream());
            feed(reinterpret_cast<const uint8_t*>("123456789"), 9, answers, usb);
            assert(answers.size() == 1 && answers[0] == "ACK VOICE END 9 cbf43926" && v.test() && !v.open());
            assert(usbLines.empty() && events.size() == eventsBefore);
            // a TEST stream breaking off a kept transfer ends that one for its sink; a TEST
            // stream broken off by a kept one tells the sink nothing
            voiceCommand(v, "BIN 9 cbf43926", r, sizeof r, nullptr, &keep);
            assert(events.back() == "begin 9");
            voiceCommand(v, "BIN 9 cbf43926 TEST", r, sizeof r, nullptr, &keep);
            assert(events.back() == "end bad" && events.size() == eventsBefore + 2);
            voiceCommand(v, "BIN 9 cbf43926", r, sizeof r, nullptr, &keep);
            assert(events.back() == "begin 9" && events.size() == eventsBefore + 3 && !v.test());
            // a stream that stops halfway: the abort tells how much came
            answers.clear();
            feed(reinterpret_cast<const uint8_t*>("1234"), 4, answers, nullptr);
            assert(answers.empty() && v.binary());
            voiceBinaryAbort(v, "LOST", r, sizeof r, &keep);
            assert(std::string(r) == "ERR VOICE LOST 4" && !v.open() && events.back() == "end bad");
            // what a BIN line may look like
            for (const char* wrong : {"BIN 9 cbf4392", "BIN 9 cbf43926 FOO", "BIN 9 cbf43926 TEST x", "BIN 9  cbf43926",
                                      "BIN 9 0xf43926", "BIN 9 cbf43926 ", "BIN 9 -bf43926", "BIN 09 cbf43926",
                                      "BEGIN 9 cbf43926", "BIN 9 cbf43926TEST"}) {
                voiceCommand(v, wrong, r, sizeof r, nullptr, &keep);
                assert(std::string(r) == "ERR INVALID");
            }
            assert(!v.open());

            // 0.12.0: a voice message for a contact, "BIN <size> <crc> TO <destination> <id>"
            char head[48];
            uint8_t dest[16], vid[16];
            const std::string d = "00112233445566778899aabbccddeeff", i = "0123456789abcdef0123456789abcdef";
            assert(voiceTarget(("BIN 26435 764d5410 TO " + d + " " + i).c_str(), head, sizeof head, dest, vid));
            assert(std::string(head) == "BIN 26435 764d5410" && dest[0] == 0x00 && dest[15] == 0xff &&
                   vid[0] == 0x01 && vid[15] == 0xef);
            for (const std::string& wrong : std::vector<std::string>{"BIN 26435 764d5410", "BIN 26435 764d5410 TEST",
                                            "BIN 26435 TO " + d + " " + i, "BIN 26435 764d5410 TO " + d,
                                            "BIN 26435 764d5410 TO " + d + " " + i + "0", "BIN 26435 764d5410 TO " + d + "  " + i,
                                            "BIN 26435 764d5410 TEST TO " + d + " " + i, "BEGIN 9 TO " + d + " " + i,
                                            "BIN 26435 764d5410 TO 00112233445566778899AABBCCDDEEFF " + i})
                assert(!voiceTarget(wrong.c_str(), head, sizeof head, dest, vid));
            assert(!voiceTarget(("BIN 26435 764d5410 TO " + d + " " + i).c_str(), head, 10, dest, vid)); // head too small
            // what became of the last voice messages (VOICESTATE)
            VoiceFates fates;
            uint8_t ids[10][16] = {};
            for (int k = 0; k < 10; ++k) ids[k][0] = static_cast<uint8_t>(k + 1);
            assert(fates.get(ids[0]) == VoiceFate::Unknown);
            fates.set(ids[0], VoiceFate::Waiting);
            fates.set(ids[0], VoiceFate::Sending);
            assert(fates.get(ids[0]) == VoiceFate::Sending);
            for (int k = 1; k < 9; ++k) fates.set(ids[k], VoiceFate::Delivered); // 9 ids in 8 places
            assert(fates.get(ids[0]) == VoiceFate::Unknown && fates.get(ids[8]) == VoiceFate::Delivered &&
                   fates.get(ids[1]) == VoiceFate::Delivered);
            fates.set(ids[1], VoiceFate::Failed);
            assert(fates.get(ids[1]) == VoiceFate::Failed && fates.get(ids[9]) == VoiceFate::Unknown);
            assert(std::string(VoiceFates::name(VoiceFate::Failed)) == "FAILED" &&
                   std::string(VoiceFates::name(VoiceFate::Unknown)) == "UNKNOWN" &&
                   std::string(VoiceFates::name(VoiceFate::Waiting)) == "WAITING");
            sink = &usbLines;
        }
        // FIELD_AUDIO as umsgpack packs {7: [8, bin]}: bin 8 below 256 bytes, bin 16 above
        uint8_t audio[300], fields[320];
        for (unsigned i = 0; i < sizeof audio; ++i) audio[i] = static_cast<uint8_t>(i);
        assert(lxmfAudioFields(AudioCodec2_2400, audio, 6, fields, sizeof fields) == 12);
        static const uint8_t small[] = {0x81, 0x07, 0x92, 0x08, 0xc4, 0x06, 0, 1, 2, 3, 4, 5};
        assert(!memcmp(fields, small, 12));
        assert(lxmfAudioFields(AudioCodec2_2400, audio, 300, fields, sizeof fields) == 307);
        static const uint8_t big[] = {0x81, 0x07, 0x92, 0x08, 0xc5, 0x01, 0x2c};
        assert(!memcmp(fields, big, 7) && fields[7] == 0 && fields[306] == static_cast<uint8_t>(299));
        assert(lxmfAudioFields(AudioCodec2_2400, audio, 300, fields, 306) == 0);
        puts("OK: voice intake (base64 with and without padding, CRC32 as zlib, order, size up to 2 MB, end, USB lines, "
             "the sink that keeps the file, VOICE BIN with window ACKs, as a stream and as TEST, abort; TO <dest> <id>, voice fates); the LXMF audio field");
    }
}
