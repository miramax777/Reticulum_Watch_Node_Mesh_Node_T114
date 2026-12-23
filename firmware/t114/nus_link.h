#pragma once
#include <stddef.h>
#include <stdint.h>

namespace reticulim {
// Nordic UART service protected by LE Secure Connections with MITM (level 4), Numeric
// Comparison confirmed with the USER button (since 11 Dec 2026 through the node's screen:
// a press shows the digits, a 2 s hold confirms; screen.h), bonding, and advertising as
// "RNode Reticulim". Call after Bluefruit.begin(), from a task with enough stack.
bool bleStart();
// Before Bluefruit.begin() (22 Dec 2026, watch 0.11.0): room for an ATT MTU of 247, longer
// connection events and more notification buffers (Bluefruit's BANDWIDTH_MAX).
void bleConfigure();
// Loop task: once the link is encrypted, asks the watch for the larger MTU and link-layer
// packets; reports what was agreed on USB ("# BLE LINK ...").
void blePoll();
// The link as agreed with the watch (BLE command).
struct BleLinkInfo {
    bool connected;
    uint16_t mtu;        // ATT MTU: writes of up to mtu - 3 bytes
    uint16_t interval;   // connection interval in 1.25 ms units
    uint16_t dataLength; // link-layer payload in bytes (27 without the extension)
    uint8_t phy;         // BLE_GAP_PHY_1MBPS 1, 2MBPS 2
};
BleLinkInfo bleLinkInfo();
// RX writes as they arrive (22 Dec 2026: 27912 bytes in 244-byte writes took 25.7 s, about
// 220 ms a write; this shows whether the gaps are the watch's): count, bytes, first and
// last arrival, the longest gap. reset starts a new count. 0.11.2: of which kind the
// watch's writes were (ATT Write Request: one at a time, each answered; Write Command:
// no answer, several per connection event). 0.11.4: the most bytes waiting in the RX ring
// (8192 bytes; more would be lost: ERR VOICE LOST).
struct BleRxStats {
    uint32_t writes, bytes, firstMs, lastMs, gapMaxMs, requests, commands, ringMax;
};
BleRxStats bleRxStats(bool reset = false);
// A short connection interval (15 ms) while a file comes in, the watch's own one again
// after; the watch may refuse either. 0.11.4: no longer asked (the Bip 6 goes back to 40 ms
// at once and the change stalls the link); bleFast(false) after a transfer stays harmless.
void bleFast(bool fast);
// A BLE link is up (the watch is connected).
bool bleConnected();

// Protocol v0 transport. The BLE callback stores what the watch writes to RX (except the
// 4-byte KISS DETECT probe of the test app) in a ring buffer; the loop task reads it.
// Returns the number of bytes copied; *lost reports bytes dropped since the last call.
size_t bleRead(uint8_t* out, size_t capacity, bool* lost);
// Increments on every new connection, so a partial line is never continued.
uint32_t bleSession();
// Sends text over TX in notifications of at most 20 bytes (default ATT MTU, and the
// length limit of the Bluefruit TX characteristic). False if not subscribed or not sent.
bool bleWrite(const char* text, size_t length);
}
