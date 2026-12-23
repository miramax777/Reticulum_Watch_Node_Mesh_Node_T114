#pragma once
#include <stddef.h>
#include <stdint.h>
#include "voice_dsp.h"

struct OpusDecoder;
struct CODEC2;

// Voice, step 1b (21 Dec 2026): a recording from the watch to Codec2 2400 for LXMF.
// The watch's Recorder writes opus_demo's bitstream (Zepp FAQ): per packet
// [length BE32][final range BE32][Opus packet], 16 kHz mono, SILK wideband, 20 ms.
// Opus decodes it at 16 kHz; the speech chain E of voice_dsp.h runs there, as ffmpeg ran
// it for the user's listening test (at 8 kHz its lowpass and presence filters sit too close
// to the Nyquist frequency and the 3-3.6 kHz band came out 4.6 dB weaker); a half-band filter
// takes it to 8 kHz, and Codec2 2400 makes 6 bytes of every 160 samples (20 ms).
// The watch sometimes leaves a packet without its 8-byte header (21 Dec 2026: 42 bytes at
// offset 26853 of a 27348-byte recording; the packets around it decode with their stored
// final range): framing goes on at the next header that holds, and a piece without a
// header that starts like the stream's packets (same TOC configuration) is decoded as one.
// Anything else is skipped. Packets with a stored final range are checked against it.
// Two passes over the file: the first only measures (the normaliser needs the peaks of the
// whole recording), the second encodes. The caller keeps the file and the output buffer
// until Done or Failed; step() does a few packets at a time, so the RNS task stays
// responsive (voice_node.h).
// Heap while running: the Opus decoder (opus_decoder_get_size, ~18 KB) and Codec2
// (~31 KB), freed at the end. Arduino-free; host test: host/voice_test.cpp.
namespace reticulim {

struct VoiceStats {
    unsigned packets = 0;   // Opus packets in the file (with and without a header)
    unsigned bare = 0;      // of them without a header (the watch's gaps)
    uint32_t skipped = 0;   // bytes that were no packet
    // The first piece that was not a packet with a good header (22 Dec 2026: 35 bytes were
    // skipped in a recording, without the file to see why): where it starts, how long it is,
    // its first bytes, and the packet before it.
    bool gap = false, gapBare = false;
    uint32_t gapAt = 0, gapLength = 0, gapAfterAt = 0, gapAfterLength = 0;
    uint8_t gapBytes[12] = {};
    unsigned bad = 0;       // packets Opus could not decode (replaced by its concealment)
    unsigned rangeBad = 0;  // decoded, but not to the final range stored with them
    uint32_t samples = 0;   // decoded, at 16 kHz
    unsigned frames = 0;    // Codec2 frames written
    unsigned cut = 0;       // frames that did not fit the output
    float peakIn = 0;       // of the decoded recording, 1.0 = full scale
    float peakOut = 0;      // into Codec2
    float gainMin = 1, gainMax = 1; // the normaliser's
    unsigned limited = 0;   // samples the limiter had to hold down
    // with setClock(): microseconds in Opus, in Codec2 and in step() altogether
    uint32_t usOpus = 0, usCodec2 = 0, usWork = 0;
};

class VoiceTranscoder {
public:
    static constexpr unsigned Rate = 16000;        // decoding and the speech chain
    static constexpr unsigned FrameSamples = 160;  // Codec2 2400: 20 ms at 8 kHz
    static constexpr unsigned FrameBytes = 6;
    static constexpr unsigned MaxPacket = 1275;    // Opus
    enum class State { Idle, Measuring, Encoding, Done, Failed };

    VoiceTranscoder();
    ~VoiceTranscoder();
    VoiceTranscoder(const VoiceTranscoder&) = delete;
    VoiceTranscoder& operator=(const VoiceTranscoder&) = delete;

    // False (and error()) when the file is not the watch's format or memory is short.
    bool start(const uint8_t* file, size_t size, uint8_t* out, size_t cap);
    // Up to `packets` Opus packets of the current pass.
    State step(unsigned packets);
    State state() const { return state_; }
    size_t outSize() const { return outSize_; }
    const VoiceStats& stats() const { return stats_; }
    const char* error() const { return error_; }
    void stop(); // frees the codecs; also done on Done and Failed
    // A microsecond clock (the node: micros()) for the time split in stats().
    using Clock = uint32_t (*)();
    void setClock(Clock clock) { clock_ = clock; }

private:
    struct Piece {
        size_t next;          // where the following piece starts
        const uint8_t* data;  // the packet, or nullptr: skipped
        uint32_t length, range; // range: stored with the packet, 0 if none
        bool bare;
    };
    bool headerAt(size_t p, uint32_t& length) const; // a length of 1..1275 inside the file
    bool goodHeader(size_t p, uint32_t& length) const; // and the stream's TOC after it
    Piece piece(size_t p) const;
    void decode(const Piece& piece);
    void output(float x);   // 16 kHz, from the compressor
    void toCodec2(float x); // 8 kHz, from the limiter
    void writeFrame();
    void fail(const char* why);
    void release();
    void finishMeasure();
    void finishEncode();

    Clock clock_ = nullptr;
    uint32_t now() const { return clock_ ? clock_() : 0; }
    State state_ = State::Idle;
    const char* error_ = "";
    const uint8_t* file_ = nullptr;
    size_t size_ = 0, pos_ = 0;
    uint8_t toc_ = 0; // the first packet's TOC: configuration and stereo flag must match
    uint8_t* out_ = nullptr;
    size_t cap_ = 0, outSize_ = 0;
    OpusDecoder* opus_ = nullptr;
    CODEC2* codec2_ = nullptr;
    int16_t pcm_[1920];          // the longest Opus frame (120 ms) at 16 kHz
    short frame_[FrameSamples];  // into Codec2
    static constexpr unsigned HalfBandDelay = 15; // 8 kHz samples (31 at 16 kHz)
    unsigned fill_ = 0, skip_ = 0;
    bool full_ = false; // the output buffer is full: the rest is cut
    VoiceStats stats_;
    SpeechShaper shaper_;
    Normaliser normaliser_;
    Compressor compressor_;
    HalfBand halfBand_;
    Limiter limiter_; // at 8 kHz
};
}
