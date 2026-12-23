// 21 Dec 2026: -O2 here and in voice_dsp.cpp (the firmware is -Os): the per-sample work at
// 16 kHz; 10.24 s took 13.7 s on the node with -Os everywhere.
#if defined(__GNUC__) && !defined(__clang__) // GCC only (the Mac's host tests use clang)
#pragma GCC optimize("O2")
#endif
#include "voice_transcode.h"
#include <codec2.h>
#include <math.h>
#include <opus.h>
#include <string.h>

namespace reticulim {
namespace {
uint32_t be32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
           static_cast<uint32_t>(p[2]) << 8 | p[3];
}
}

VoiceTranscoder::VoiceTranscoder()
    : shaper_(static_cast<float>(Rate)), normaliser_(static_cast<float>(Rate)),
      compressor_(static_cast<float>(Rate)), limiter_(static_cast<float>(Rate / 2)) {}

VoiceTranscoder::~VoiceTranscoder() { release(); }

void VoiceTranscoder::release() {
    if (opus_) opus_decoder_destroy(opus_);
    if (codec2_) codec2_destroy(codec2_);
    opus_ = nullptr;
    codec2_ = nullptr;
}

void VoiceTranscoder::stop() {
    release();
    if (state_ == State::Measuring || state_ == State::Encoding) state_ = State::Idle;
}

void VoiceTranscoder::fail(const char* why) {
    release();
    error_ = why;
    state_ = State::Failed;
}

bool VoiceTranscoder::headerAt(size_t p, uint32_t& length) const {
    if (p + 8 > size_) return false;
    length = be32(file_ + p);
    return length >= 1 && length <= MaxPacket && length <= size_ - p - 8;
}

bool VoiceTranscoder::goodHeader(size_t p, uint32_t& length) const {
    return headerAt(p, length) && (file_[p + 8] >> 2) == (toc_ >> 2);
}

VoiceTranscoder::Piece VoiceTranscoder::piece(size_t p) const {
    Piece r{size_, nullptr, 0, 0, false};
    uint32_t length = 0;
    if (goodHeader(p, length)) {
        r.next = p + 8 + length;
        r.data = file_ + p + 8;
        r.length = length;
        r.range = be32(file_ + p + 4);
        return r;
    }
    size_t k = p + 1; // the next header that holds
    while (k + 8 < size_ && !goodHeader(k, length)) ++k;
    if (k + 8 >= size_) return r; // none: the rest is skipped
    r.next = k;
    const size_t n = k - p;
    if (n <= MaxPacket && (file_[p] >> 2) == (toc_ >> 2)) { // a packet without its header
        r.data = file_ + p;
        r.length = static_cast<uint32_t>(n);
        r.bare = true;
    } else if (n > 8 && n - 8 <= MaxPacket && (file_[p + 8] >> 2) == (toc_ >> 2)) { // a broken header
        r.data = file_ + p + 8;
        r.length = static_cast<uint32_t>(n - 8);
        r.bare = true;
    }
    return r;
}

bool VoiceTranscoder::start(const uint8_t* file, size_t size, uint8_t* out, size_t cap) {
    release();
    stats_ = VoiceStats();
    error_ = "";
    outSize_ = 0;
    if (!file || !out || cap < FrameBytes || size < 9) {
        fail("nothing to transcode");
        return false;
    }
    if (!memcmp(file, "OggS", 4)) {
        fail("an Ogg file, not the watch's recording");
        return false;
    }
    file_ = file;
    size_ = size;
    // the stream's TOC: of the first header with two more after it of the same TOC
    // configuration (or the end of the file); a single header can be chance inside a packet
    bool found = false;
    for (size_t p = 0; p + 8 < size && !found; ++p) {
        uint32_t length = 0;
        if (!headerAt(p, length)) continue;
        toc_ = file[p + 8];
        size_t q = p + 8 + length;
        unsigned chained = 0;
        while (chained < 2 && q < size && goodHeader(q, length)) {
            q += 8 + length;
            ++chained;
        }
        found = chained == 2 || q == size;
    }
    if (!found) {
        fail("no packet header of the watch's format");
        return false;
    }
    // the framing of the whole file first
    size_t last = 0;
    uint32_t lastLength = 0;
    for (size_t p = 0; p < size;) {
        const Piece c = piece(p);
        if ((!c.data || c.bare) && !stats_.gap) {
            stats_.gap = true;
            stats_.gapBare = c.data != nullptr;
            stats_.gapAt = static_cast<uint32_t>(p);
            stats_.gapLength = static_cast<uint32_t>(c.next - p);
            stats_.gapAfterAt = static_cast<uint32_t>(last);
            stats_.gapAfterLength = lastLength;
            for (size_t i = 0; i < sizeof(stats_.gapBytes) && p + i < size; ++i) stats_.gapBytes[i] = file[p + i];
        }
        if (c.data && !c.bare) {
            last = p;
            lastLength = c.length;
        }
        if (c.data) {
            ++stats_.packets;
            if (c.bare) ++stats_.bare;
            stats_.skipped += static_cast<uint32_t>(c.next - p - c.length - (c.bare ? 0 : 8));
        } else {
            stats_.skipped += static_cast<uint32_t>(c.next - p);
        }
        p = c.next;
    }
    if (!stats_.packets) {
        fail("no Opus packets in the file");
        return false;
    }
    int error = 0;
    opus_ = opus_decoder_create(static_cast<opus_int32>(Rate), 1, &error);
    if (!opus_ || error != OPUS_OK) {
        opus_ = nullptr;
        fail("no memory for the Opus decoder");
        return false;
    }
    codec2_ = codec2_create(CODEC2_MODE_2400);
    if (!codec2_) {
        fail("no memory for Codec2");
        return false;
    }
    if (codec2_samples_per_frame(codec2_) != static_cast<int>(FrameSamples) ||
        codec2_bytes_per_frame(codec2_) != static_cast<int>(FrameBytes)) {
        fail("Codec2 2400 has another frame size");
        return false;
    }
    pos_ = 0;
    out_ = out;
    cap_ = cap;
    fill_ = skip_ = 0;
    full_ = false;
    shaper_.reset();
    normaliser_.reset();
    compressor_.reset();
    limiter_.reset();
    state_ = State::Measuring;
    return true;
}

VoiceTranscoder::State VoiceTranscoder::step(unsigned packets) {
    const uint32_t began = now();
    for (unsigned i = 0; i < packets && (state_ == State::Measuring || state_ == State::Encoding); ++i) {
        const Piece c = piece(pos_);
        pos_ = c.next;
        if (c.data) decode(c);
        if (state_ == State::Encoding && full_) {
            finishEncode();
        } else if (pos_ >= size_) {
            if (state_ == State::Measuring) finishMeasure();
            else finishEncode();
        }
    }
    stats_.usWork += now() - began;
    return state_;
}

void VoiceTranscoder::decode(const Piece& c) {
    const int max = static_cast<int>(sizeof(pcm_) / sizeof(pcm_[0]));
    const int frame20ms = static_cast<int>(Rate / 50);
    const uint32_t began = now();
    int n = opus_decode(opus_, c.data, static_cast<opus_int32>(c.length), pcm_, max, 0);
    stats_.usOpus += now() - began;
    if (n < 0) { // a damaged packet: Opus's concealment keeps the timing
        if (state_ == State::Measuring) ++stats_.bad;
        n = opus_decode(opus_, nullptr, 0, pcm_, frame20ms, 0);
        if (n < 0) {
            memset(pcm_, 0, static_cast<size_t>(frame20ms) * sizeof(pcm_[0]));
            n = frame20ms;
        }
    } else if (state_ == State::Measuring && c.range) {
        opus_uint32 range = 0;
        opus_decoder_ctl(opus_, OPUS_GET_FINAL_RANGE(&range));
        if (range != c.range) ++stats_.rangeBad;
    }
    for (int k = 0; k < n; ++k) {
        const float x = static_cast<float>(pcm_[k]) * (1.0f / 32768);
        if (state_ == State::Measuring) {
            const float a = fabsf(x);
            if (a > stats_.peakIn) stats_.peakIn = a;
            ++stats_.samples;
            normaliser_.measure(shaper_.run(x));
        } else {
            output(compressor_.run(shaper_.run(x) * normaliser_.gain()));
        }
    }
}

void VoiceTranscoder::output(float x) {
    float y;
    if (halfBand_.run(x, y)) toCodec2(limiter_.run(y));
}

void VoiceTranscoder::toCodec2(float x) {
    if (full_) return;
    if (skip_) { // the half-band's delay and the limiter's look-ahead: silence they started with
        --skip_;
        return;
    }
    const float a = fabsf(x);
    if (a > stats_.peakOut) stats_.peakOut = a;
    if (x > 1) x = 1;
    if (x < -1) x = -1;
    frame_[fill_++] = static_cast<short>(lrintf(x * 32767));
    if (fill_ == FrameSamples) writeFrame();
}

void VoiceTranscoder::writeFrame() {
    fill_ = 0;
    if (outSize_ + FrameBytes > cap_) {
        full_ = true;
        return;
    }
    const uint32_t began = now();
    codec2_encode(codec2_, out_ + outSize_, frame_);
    stats_.usCodec2 += now() - began;
    outSize_ += FrameBytes;
    ++stats_.frames;
}

void VoiceTranscoder::finishMeasure() {
    normaliser_.prepare();
    stats_.gainMin = normaliser_.minGain();
    stats_.gainMax = normaliser_.maxGain();
    opus_decoder_ctl(opus_, OPUS_RESET_STATE);
    shaper_.reset();
    compressor_.reset();
    limiter_.reset();
    halfBand_.reset();
    skip_ = limiter_.delay() + HalfBandDelay;
    pos_ = 0;
    fill_ = 0;
    state_ = State::Encoding;
}

void VoiceTranscoder::finishEncode() {
    // as many frames as the recording is long: the rest comes out of the limiter's look-ahead
    // and the half-band's window, then the last frame is filled with silence
    const unsigned all = (stats_.samples / 2 + FrameSamples - 1) / FrameSamples;
    for (unsigned i = 0; i < 4 * (FrameSamples + limiter_.delay() + HalfBandDelay) && !full_ && stats_.frames < all; ++i)
        output(0);
    if (fill_ && !full_ && stats_.frames < all) {
        while (fill_ < FrameSamples) frame_[fill_++] = 0;
        writeFrame();
    }
    stats_.cut = all > stats_.frames ? all - stats_.frames : 0;
    stats_.limited = limiter_.limited();
    release();
    state_ = State::Done;
}
}
