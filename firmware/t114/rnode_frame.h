#pragma once
#include <stddef.h>
#include <stdint.h>

// LoRa framing of RNode_Firmware (56775c51, RNode_Firmware.ino transmit() and
// receive_callback(), Framing.h, Config.h), so the node talks to stock RNodes such as A7BB.
// Arduino-free; host test: host/radio_test.cpp.
//
// Every LoRa frame starts with one header byte. Its upper nibble is random and doubles as
// the sequence number; bit 0 (FLAG_SPLIT) marks a Reticulum packet longer than 254 bytes,
// sent as two frames with the same header: 1 + 254 bytes, then 1 + the rest. A packet
// can have up to 508 bytes (the RNode MTU, two frames).
//
// Note: the LoRaInterface example of microReticulum 0.5.1 uses bit 3 as the split flag and
// bits 0-2 as the sequence. That differs from RNode for split packets, so it is not used.
namespace reticulim {
namespace rnode {
constexpr size_t FrameMax = 255;   // SINGLE_MTU: one LoRa payload
constexpr size_t PacketMax = 508;  // MTU: two frames minus their two header bytes
constexpr size_t FrameData = FrameMax - 1;
constexpr uint8_t FlagSplit = 0x01;

struct Frame {
    uint8_t data[FrameMax];
    size_t length = 0;
};

// Splits one packet into frames. random: any byte, only its upper nibble is used.
// Returns the number of frames (1 or 2), or 0 for an empty or too long packet.
size_t split(const uint8_t* packet, size_t length, uint8_t random, Frame frames[2]);

// Reassembly as receive_callback() does it, without its promiscuous mode.
class Reassembler {
public:
    // Feed one received frame. Returns true when packet()/size() hold a complete packet,
    // valid until the next feed() or reset().
    bool feed(const uint8_t* frame, size_t length);
    const uint8_t* packet() const { return buffer_; }
    size_t size() const { return length_; }
    void reset();
    uint32_t dropped() const { return dropped_; } // unfinished or broken split packets
private:
    uint8_t buffer_[PacketMax];
    size_t length_ = 0;
    int sequence_ = -1; // -1: no split packet in progress (SEQ_UNSET)
    uint32_t dropped_ = 0;
};
}

// Time on air of one LoRa frame in microseconds: explicit header, CRC on, low data rate
// optimisation when a symbol is longer than 16 ms (as the SX126x and RadioLib set it).
// SX1261/2 datasheet 6.1.4, the same integer form as RadioLib SX126x::calculateTimeOnAir.
// cr is 5..8 for 4/5..4/8. Returns 0 for parameters out of range.
uint32_t loraAirtimeUs(size_t length, uint8_t sf, uint32_t bandwidthHz, uint8_t cr, uint16_t preamble);

// Transmit airtime over a sliding window (default: 1% of an hour, the EU868 868.0-868.6 MHz
// duty cycle). The window is kept in Bins bins; times in milliseconds of a wrapping
// uint32_t clock (Arduino millis()).
class AirtimeBudget {
public:
    static constexpr unsigned Bins = 60;
    explicit AirtimeBudget(uint32_t windowMs = 3600000UL, uint32_t limitMs = 36000UL);
    bool allows(uint32_t nowMs, uint32_t durationMs);
    void add(uint32_t nowMs, uint32_t durationMs);
    uint32_t used(uint32_t nowMs);
    uint32_t limit() const { return limit_; }
    void setLimit(uint32_t limitMs) { limit_ = limitMs; } // the use so far stays counted
private:
    void advance(uint32_t nowMs);
    uint32_t binMs_;
    uint32_t limit_;
    uint32_t bins_[Bins] = {};
    uint32_t binStart_ = 0;
    unsigned current_ = 0;
    bool started_ = false;
};
}
