#pragma once
#include <stddef.h>
#include <stdint.h>
#include "address.h"
#include "blocklist.h"
#include "contacts.h"
#include "inbox.h"
#include "store.h"

// Text command protocol of the node, shared by the USB console and the BLE link to the
// watch (protocol v0): one ASCII command per line, one reply line per command.
// Free of Arduino dependencies, so it is tested on the host.
namespace reticulim {
constexpr size_t LineMax = 480; // including the terminating zero

// Assembles command lines from a byte stream. LF ends a line, a CR before it is dropped.
// Typing on a terminal (11 Dec 2026): Backspace (BS or DEL) removes the last character,
// a tab counts as a space, and escape sequences (arrow keys: ESC [ ... or ESC O x) are
// skipped. Since 13 Dec 2026 a line may hold UTF-8 (Cyrillic for NAME and SEND); Backspace
// then removes the whole character. Other control bytes, broken UTF-8 and overlong lines
// make the whole line invalid. Commands and hex arguments stay ASCII.
class LineReader {
public:
    // Repeat (14 Dec 2026): a line of only the Up arrow (ESC [ A or ESC O A), then Enter:
    // "run the previous command again" (miniterm echoes locally, so the node cannot put
    // the old line back into the terminal; node.cpp prints it instead). line() is empty.
    enum Event { None, Line, Invalid, Repeat };
    Event feed(uint8_t c);
    char* line() { return line_; }
    void reset() { length_ = 0; discard_ = false; escape_ = 0; up_ = false; }
private:
    char line_[LineMax];
    size_t length_ = 0;
    bool discard_ = false;
    uint8_t escape_ = 0; // 1: after ESC, 2: inside a sequence until its final byte
    bool up_ = false;    // an Up arrow in this line
};

// One reply line without terminator. Longer output is cut, never overflows.
struct Reply {
    char text[LineMax];
    size_t length = 0;
    void clear() { length = 0; text[0] = 0; }
    void put(const char* s);
    void hex(const uint8_t* bytes, size_t size);
};

// Runs one command line (tokenised in place) against the queue:
// INFO, PUT <id> <destination> <body>, NEXT, GET <id>, CANCEL <id>, FORGET <id>.
// Returns true if the command could change the queue (for the caller's fault marker).
bool execute(char* line, Store& queue, const PublicAddress& address, bool online, Reply& reply);

// Inbox commands (step 3c; on the ring log since 30 Nov 2026) for received LXMF messages:
//   INBOX        -> INBOX <count>
//   READ         -> the oldest message, READ <id> -> that one:
//                   MSG <id> <source> <Unix time> <flags, 2 hex> <content as hex> | EMPTY
//                   with the first PartMax bytes of the content; flag 02 (InboxTruncated)
//                   then means more follows (the watch app 0.5.0 parses exactly this line)
//   PART <id> [<offset>] -> PART <id> <offset> <content size> <hex of up to PartMax bytes>
//                   the content from offset, 0 if left out (the next offset is offset +
//                   bytes returned)
//   LIST [<skip>] -> LIST <count> <skip> <id> <id> ... the ids in order of arrival, up to
//                   ListMax of them after skipping <skip>
//   DONE <id>    -> removes it: ACK DONE <id> | ERR UNKNOWN_ID <id>
//   DONE ALL     -> removes every message: ACK DONE ALL <count>
// Not ready: ERR STORAGE. Content is hex because the line protocol is ASCII and messages
// are UTF-8; pieces end on character boundaries.
// Returns false, reply untouched, if the line is not an inbox command.
constexpr uint32_t PartMax = 187;
constexpr unsigned ListMax = 13; // 13 ids of 33 characters fit one reply line
bool executeInbox(const char* line, Inbox& inbox, Reply& reply);

// Contact commands (step 4 of the store, 11 Dec 2026), the most recently seen first:
//   CONTACTS [<skip>] -> CONTACTS <count> <skip> <hash> <hash> ... (up to ListMax)
//   CONTACT <hash>    -> CONTACT <hash> <last Unix time, 0: unknown> <name as hex>
//   DROP <hash>       -> ACK DROPPED <hash>: the node forgets it (until the next exchange)
// Unknown hash: ERR UNKNOWN_ID <hash>; not ready: ERR STORAGE. Returns false, reply
// untouched, if the line is not a contact command.
bool executeContacts(const char* line, Contacts& contacts, Reply& reply);

// Blocklist (13 Dec 2026): messages from a blocked sender are dropped unread.
//   BLOCK <hash>               -> ACK BLOCKED <hash> (also forgets the contact) | ERR FULL
//   UNBLOCK <hash>             -> ACK UNBLOCKED <hash> | ERR UNKNOWN_ID <hash>
//   BLOCKED [<skip>]           -> BLOCKED <count> <skip> <hash> ... (up to ListMax)
// Returns false, reply untouched, if the line is not a blocklist command.
// now: Unix time kept with a new entry (0 without a clock).
bool executeBlocklist(const char* line, Blocklist& blocked, Contacts& contacts, uint32_t now, Reply& reply);
}
