#pragma once
#include <stddef.h>
#include <stdint.h>

// Voice, step 1b (21 Dec 2026): the speech shaping before Codec2 2400 that the user chose by
// ear, variant E of firmware/.build/voice/compare ("robotic, but the words are clearer";
// clarity first). It follows the ffmpeg chain he listened to:
//   highpass 300 Hz twice, lowpass 3000 Hz (Q 0.707), presence +7 dB at 2.5 kHz and -3 dB at
//   500 Hz (one octave wide), a gate (threshold 0.008, ratio 3, attack 5 ms, release 200 ms,
//   range 0.06125, knee 2.83, RMS), a normaliser over the whole recording (150 ms frames,
//   peaks to 0.5, at most x16, minimum and Gaussian over 15 frames), a compressor
//   (threshold 0.05, ratio 6, attack 3 ms, release 80 ms, knee 2.83, RMS) and a limiter at
//   0.5 (-6 dBFS, 5 ms look-ahead, 50 ms release).
// Makeup x3.5 instead of ffmpeg's x4: with the edges below the recordings came out about
// 1 dB louder than what the user heard, and Codec2's synthesis puts the peaks of loud
// frames ~5 dB above its input (-0.8 dBFS decoded from a -6 dBFS input); x3.5 gives the
// loudness of his E files back (RMS -22.8 / -27.8 dBFS against -22.9 / -28.1).
// The gate and compressor use ffmpeg's envelope (the coefficient 1/(ms * rate / 4000)) and
// gain curves (agate, acompressor); their gain is recomputed every ControlEvery samples.
// The normaliser differs at the edges: ffmpeg's dynaudnorm starts at gain 0.5, here the
// first and last frames are repeated (the first word is not quieter).
// Arduino-free, single-precision float (the nRF52840 has an FPU for float only). Host test:
// host/voice_test.cpp.
namespace reticulim {

class Biquad {
public:
    static Biquad highpass(float rate, float hz, float q);
    static Biquad lowpass(float rate, float hz, float q);
    static Biquad peaking(float rate, float hz, float octaves, float db);
    float run(float x) {
        const float y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }
    void reset() { z1_ = z2_ = 0; }

private:
    Biquad(float b0, float b1, float b2, float a0, float a1, float a2);
    float b0_, b1_, b2_, a1_, a2_;
    float z1_ = 0, z2_ = 0;
};

constexpr unsigned ControlEvery = 4; // samples per gain update in the gate and compressor

// Filters and gate: the same in both passes.
class SpeechShaper {
public:
    explicit SpeechShaper(float rate);
    void reset();
    float run(float x);

private:
    Biquad high1_, high2_, low_, presence_, mud_;
    float attack_, release_, slope_ = 0, gain_ = 1;
    float kneeStart_, kneeStop_, linKneeStop_, threshold_;
    unsigned tick_ = 0;
};

// Gains from the frame peaks of the first pass, faded across each frame in the second.
class Normaliser {
public:
    static constexpr unsigned MaxFrames = 128; // 19.2 s of 150 ms frames
    explicit Normaliser(float rate);
    void reset();
    void measure(float x);   // first pass, every sample
    void prepare();          // between the passes
    float gain();            // second pass, every sample in the same order
    unsigned frames() const { return count_; }
    float minGain() const { return minGain_; }
    float maxGain() const { return maxGain_; }

private:
    unsigned frameLength_, count_ = 0, filled_ = 0, lastLength_ = 0;
    unsigned frame_ = 0, position_ = 0;
    float peak_[MaxFrames], gain_[MaxFrames];
    float minGain_ = 1, maxGain_ = 1;
};

class Compressor {
public:
    explicit Compressor(float rate);
    void reset();
    float run(float x);

private:
    float attack_, release_, slope_ = 0, gain_ = 1;
    float threshold_, kneeStart_, kneeStop_, adjKneeStart_, compressedKneeStop_;
    unsigned tick_ = 0;
};

// 16 kHz -> 8 kHz for Codec2: 63-tap half-band (Kaiser, beta 7), flat to 3.4 kHz,
// -0.2 dB at 3.6, -6 dB at 4, below -75 dB from 4.6 kHz.
class HalfBand {
public:
    void reset();
    // Every second call gives a sample (true and out).
    bool run(float x, float& out);

private:
    static constexpr unsigned Taps = 63;
    float history_[2 * Taps] = {}; // written twice, so a window is always contiguous
    unsigned pos_ = 0;
    bool odd_ = false;
};

// Look-ahead peak limiter: the output is late by delay() samples.
class Limiter {
public:
    static constexpr unsigned MaxDelay = 128;
    static constexpr float Limit = 0.5f;
    explicit Limiter(float rate);
    void reset();
    float run(float x);
    unsigned delay() const { return delay_; }
    unsigned limited() const { return limited_; } // samples that needed the gain below 1

private:
    unsigned delay_, head_ = 0, minAt_ = 0;
    float samples_[MaxDelay], needs_[MaxDelay];
    float gain_ = 1, attack_, release_;
    unsigned limited_ = 0;
};
}
