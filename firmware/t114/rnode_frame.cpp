#include "rnode_frame.h"
#include <string.h>

namespace reticulim {
namespace rnode {
size_t split(const uint8_t* packet, size_t length, uint8_t random, Frame frames[2]) {
    if (!packet || !length || length > PacketMax) return 0;
    uint8_t header = random & 0xF0;
    if (length <= FrameData) { // "size > SINGLE_MTU - HEADER_L" decides the split
        frames[0].data[0] = header;
        memcpy(frames[0].data + 1, packet, length);
        frames[0].length = length + 1;
        return 1;
    }
    header |= FlagSplit;
    frames[0].data[0] = header;
    memcpy(frames[0].data + 1, packet, FrameData);
    frames[0].length = FrameMax;
    frames[1].data[0] = header;
    memcpy(frames[1].data + 1, packet + FrameData, length - FrameData);
    frames[1].length = 1 + length - FrameData;
    return 2;
}

void Reassembler::reset() {
    length_ = 0;
    sequence_ = -1;
}

bool Reassembler::feed(const uint8_t* frame, size_t length) {
    if (!frame || length < 1 || length > FrameMax) return false;
    const uint8_t header = frame[0];
    const int sequence = header >> 4;
    const bool isSplit = header & FlagSplit;
    const uint8_t* data = frame + 1;
    const size_t size = length - 1;
    if (isSplit) {
        if (sequence_ >= 0 && sequence_ == sequence) { // second part
            sequence_ = -1;
            if (length_ + size > PacketMax) {
                ++dropped_;
                length_ = 0;
                return false;
            }
            memcpy(buffer_ + length_, data, size);
            length_ += size;
            return length_ > 0;
        }
        if (sequence_ >= 0) ++dropped_; // first part of another packet: old one is lost
        sequence_ = sequence;
        memcpy(buffer_, data, size);
        length_ = size;
        return false;
    }
    if (sequence_ >= 0) { // an unfinished split packet is discarded
        ++dropped_;
        sequence_ = -1;
    }
    memcpy(buffer_, data, size);
    length_ = size;
    return length_ > 0;
}
}

uint32_t loraAirtimeUs(size_t length, uint8_t sf, uint32_t bandwidthHz, uint8_t cr, uint16_t preamble) {
    if (!bandwidthHz || sf < 5 || sf > 12 || cr < 5 || cr > 8 || length > 255) return 0;
    const uint64_t symbolNs = (static_cast<uint64_t>(1000000000) << sf) / bandwidthHz;
    const bool ldro = symbolNs > 16000000;          // > 16 ms per symbol
    const bool shortSf = sf == 5 || sf == 6;
    const int coefficient1x4 = shortSf ? 25 : 17;   // 6.25 or 4.25 symbols, times 4
    const int coefficient2 = shortSf ? 0 : 8;
    const int divisor = 4 * (ldro ? sf - 2 : sf);
    int bits = 8 * static_cast<int>(length) + 16 /* CRC */ - 4 * sf + coefficient2 + 20 /* header */;
    if (bits < 0) bits = 0;
    const uint64_t coded = static_cast<uint64_t>((bits + divisor - 1) / divisor);
    const uint64_t symbolsX4 = (static_cast<uint64_t>(preamble) + 8) * 4 + coefficient1x4 + coded * cr * 4;
    return static_cast<uint32_t>(symbolNs * symbolsX4 / 4 / 1000);
}

AirtimeBudget::AirtimeBudget(uint32_t windowMs, uint32_t limitMs)
    : binMs_(windowMs / Bins ? windowMs / Bins : 1), limit_(limitMs) {}

void AirtimeBudget::advance(uint32_t nowMs) {
    if (!started_) {
        started_ = true;
        binStart_ = nowMs;
        return;
    }
    const uint32_t elapsed = nowMs - binStart_;
    if (elapsed < binMs_) return;
    const uint32_t steps = elapsed / binMs_;
    if (steps >= Bins) {
        memset(bins_, 0, sizeof(bins_));
        current_ = 0;
        binStart_ = nowMs;
        return;
    }
    for (uint32_t i = 0; i < steps; ++i) {
        current_ = (current_ + 1) % Bins;
        bins_[current_] = 0;
    }
    binStart_ += steps * binMs_;
}

uint32_t AirtimeBudget::used(uint32_t nowMs) {
    advance(nowMs);
    uint32_t sum = 0;
    for (uint32_t bin : bins_) sum += bin;
    return sum;
}

bool AirtimeBudget::allows(uint32_t nowMs, uint32_t durationMs) {
    return used(nowMs) + durationMs <= limit_;
}

void AirtimeBudget::add(uint32_t nowMs, uint32_t durationMs) {
    advance(nowMs);
    bins_[current_] += durationMs;
}
}
