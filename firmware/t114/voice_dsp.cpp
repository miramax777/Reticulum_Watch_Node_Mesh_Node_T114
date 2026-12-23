#if defined(__GNUC__) && !defined(__clang__) // GCC only (the Mac's host tests use clang)
#pragma GCC optimize("O2") // per-sample work at 16 kHz (voice_transcode.cpp)
#endif
#include "voice_dsp.h"
#include <math.h>

namespace reticulim {
namespace {
constexpr float Pi = 3.14159265358979f;

// Cubic Hermite between (x0, p0) with slope m0 and (x1, p1) with slope m1: the soft knee
// of the gate and compressor (as in ffmpeg).
float hermite(float x, float x0, float x1, float p0, float p1, float m0, float m1) {
    const float width = x1 - x0;
    const float t = (x - x0) / width;
    m0 *= width;
    m1 *= width;
    const float c2 = -3 * p0 - 2 * m0 + 3 * p1 - m1;
    const float c3 = 2 * p0 + m0 - 2 * p1 + m1;
    return ((c3 * t + c2) * t + m0) * t + p0;
}

// ffmpeg's envelope coefficient for a time in milliseconds
float envelope(float ms, float rate) {
    const float c = 4000.0f / (ms * rate);
    return c < 1 ? c : 1;
}

constexpr float GateThreshold = 0.008f, GateRatio = 3, GateRange = 0.06125f, Knee = 2.828427125f;
constexpr float CompThreshold = 0.05f, CompRatio = 6, CompMakeup = 3.5f;
constexpr float NormPeak = 0.5f, NormMaxGain = 16, NormFrameSeconds = 0.150f;
constexpr int NormFilter = 15; // frames, odd
}

Biquad::Biquad(float b0, float b1, float b2, float a0, float a1, float a2)
    : b0_(b0 / a0), b1_(b1 / a0), b2_(b2 / a0), a1_(a1 / a0), a2_(a2 / a0) {}

Biquad Biquad::highpass(float rate, float hz, float q) {
    const float w = 2 * Pi * hz / rate, c = cosf(w), alpha = sinf(w) / (2 * q);
    return Biquad((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha);
}

Biquad Biquad::lowpass(float rate, float hz, float q) {
    const float w = 2 * Pi * hz / rate, c = cosf(w), alpha = sinf(w) / (2 * q);
    return Biquad((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + alpha, -2 * c, 1 - alpha);
}

// RBJ's peaking equaliser with the bandwidth in octaves
Biquad Biquad::peaking(float rate, float hz, float octaves, float db) {
    const float w = 2 * Pi * hz / rate, c = cosf(w), s = sinf(w);
    const float alpha = s * sinhf(logf(2.0f) / 2 * octaves * w / s);
    const float a = powf(10.0f, db / 40);
    return Biquad(1 + alpha * a, -2 * c, 1 - alpha * a, 1 + alpha / a, -2 * c, 1 - alpha / a);
}

SpeechShaper::SpeechShaper(float rate)
    : high1_(Biquad::highpass(rate, 300, 0.707f)), high2_(Biquad::highpass(rate, 300, 0.707f)),
      low_(Biquad::lowpass(rate, 3000, 0.707f)), presence_(Biquad::peaking(rate, 2500, 1, 7)),
      mud_(Biquad::peaking(rate, 500, 1, -3)), attack_(envelope(5, rate)), release_(envelope(200, rate)) {
    // RMS detection: the envelope follows x*x, so the threshold is squared too (agate)
    const float threshold = GateThreshold * GateThreshold, knee = sqrtf(Knee);
    linKneeStop_ = threshold * knee;
    threshold_ = logf(threshold);
    kneeStart_ = logf(threshold / knee);
    kneeStop_ = logf(linKneeStop_);
}

void SpeechShaper::reset() {
    high1_.reset();
    high2_.reset();
    low_.reset();
    presence_.reset();
    mud_.reset();
    slope_ = 0;
    gain_ = 1;
    tick_ = 0;
}

float SpeechShaper::run(float x) {
    x = mud_.run(presence_.run(low_.run(high2_.run(high1_.run(x)))));
    const float power = x * x;
    slope_ += (power - slope_) * (power > slope_ ? attack_ : release_);
    if (tick_++ % ControlEvery == 0) {
        gain_ = 1;
        if (slope_ > 0 && slope_ < linKneeStop_) { // below the knee's top: expand downwards
            const float s = logf(slope_);
            float g = (s - threshold_) * GateRatio + threshold_;
            if (s > kneeStart_)
                g = hermite(s, kneeStart_, kneeStop_, (kneeStart_ - threshold_) * GateRatio + threshold_, kneeStop_,
                            GateRatio, 1);
            gain_ = expf(g - s);
            if (gain_ < GateRange) gain_ = GateRange;
        }
    }
    return x * gain_;
}

Normaliser::Normaliser(float rate) {
    const unsigned n = static_cast<unsigned>(lrintf(rate * NormFrameSeconds));
    frameLength_ = n + (n % 2);
    reset();
}

void Normaliser::reset() {
    count_ = filled_ = frame_ = position_ = 0;
    lastLength_ = frameLength_;
    peak_[0] = 0;
    minGain_ = maxGain_ = 1;
}

void Normaliser::measure(float x) {
    if (count_ >= MaxFrames) return; // longer than the transcoder takes
    const float a = fabsf(x);
    if (a > peak_[count_]) peak_[count_] = a;
    if (++filled_ == frameLength_) {
        filled_ = 0;
        if (++count_ < MaxFrames) peak_[count_] = 0;
    }
}

void Normaliser::prepare() {
    if (filled_ && count_ < MaxFrames) { // the last, shorter frame
        lastLength_ = filled_;
        ++count_;
        filled_ = 0;
    }
    if (!count_) return;
    // the largest gain of each frame, softly bounded (erf) at NormMaxGain, as dynaudnorm
    float limit[MaxFrames], minimum[MaxFrames];
    for (unsigned k = 0; k < count_; ++k) {
        const float peak = peak_[k] > 1e-12f ? peak_[k] : 1e-12f;
        limit[k] = erff(0.886226925f * (NormPeak / peak) / NormMaxGain) * NormMaxGain;
    }
    const int n = static_cast<int>(count_), half = NormFilter / 2;
    auto at = [n](int i) { return i < 0 ? 0 : i >= n ? n - 1 : i; }; // edge frames repeated
    for (int k = 0; k < n; ++k) {
        float m = limit[at(k - half)];
        for (int j = -half + 1; j <= half; ++j)
            if (limit[at(k + j)] < m) m = limit[at(k + j)];
        minimum[k] = m;
    }
    // Gaussian over the window, sigma as dynaudnorm's: ((size / 2) - 1) / 3 + 1/3
    const float sigma = ((NormFilter / 2.0f) - 1) / 3 + 1.0f / 3;
    float weights[NormFilter], total = 0;
    for (int j = 0; j < NormFilter; ++j) {
        const float x = static_cast<float>(j - half);
        weights[j] = expf(-x * x / (2 * sigma * sigma));
        total += weights[j];
    }
    minGain_ = 1e9f;
    maxGain_ = 0;
    for (int k = 0; k < n; ++k) {
        float g = 0;
        for (int j = 0; j < NormFilter; ++j) g += minimum[at(k + j - half)] * weights[j];
        g /= total;
        if (g > limit[k]) g = limit[k]; // never above the frame's own peak limit
        gain_[k] = g;
        if (g < minGain_) minGain_ = g;
        if (g > maxGain_) maxGain_ = g;
    }
    frame_ = position_ = 0;
}

float Normaliser::gain() {
    if (!count_) return 1;
    const unsigned length = frame_ + 1 == count_ ? lastLength_ : frameLength_;
    const float before = frame_ ? gain_[frame_ - 1] : gain_[0];
    const float t = static_cast<float>(position_ + 1) / static_cast<float>(length);
    const float g = before * (1 - t) + gain_[frame_] * t; // faded across the frame
    if (++position_ >= length && frame_ + 1 < count_) {
        position_ = 0;
        ++frame_;
    }
    return g;
}

Compressor::Compressor(float rate) : attack_(envelope(3, rate)), release_(envelope(80, rate)) {
    const float knee = sqrtf(Knee);
    threshold_ = logf(CompThreshold);
    kneeStart_ = logf(CompThreshold / knee);
    kneeStop_ = logf(CompThreshold * knee);
    adjKneeStart_ = (CompThreshold / knee) * (CompThreshold / knee); // RMS: squared
    compressedKneeStop_ = (kneeStop_ - threshold_) / CompRatio + threshold_;
}

void Compressor::reset() {
    slope_ = 0;
    gain_ = 1;
    tick_ = 0;
}

float Compressor::run(float x) {
    const float power = x * x;
    slope_ += (power - slope_) * (power > slope_ ? attack_ : release_);
    if (tick_++ % ControlEvery == 0) {
        gain_ = 1;
        if (slope_ > adjKneeStart_) {
            const float s = 0.5f * logf(slope_); // the level of the RMS envelope
            float g = (s - threshold_) / CompRatio + threshold_;
            if (s < kneeStop_) g = hermite(s, kneeStart_, kneeStop_, kneeStart_, compressedKneeStop_, 1, 1 / CompRatio);
            gain_ = expf(g - s);
        }
    }
    return x * gain_ * CompMakeup;
}

namespace {
// the half-band's taps at odd distances 1, 3, ... 31 from the centre (0.5); even ones are 0
constexpr float HalfBandTaps[16] = {
    3.172424444e-01f,  -1.029272977e-01f, 5.848798966e-02f,  -3.847399004e-02f,
    2.677024114e-02f,  -1.900631404e-02f, 1.350938489e-02f,  -9.494724193e-03f,
    6.534472701e-03f,  -4.363622707e-03f, 2.798912947e-03f,  -1.702119369e-03f,
    9.628293094e-04f,  -4.903425854e-04f, 2.099090881e-04f,  -6.090486630e-05f};
constexpr float HalfBandCentre = 5.000062627e-01f;
}

void HalfBand::reset() {
    for (float& h : history_) h = 0;
    pos_ = 0;
    odd_ = false;
}

bool HalfBand::run(float x, float& out) {
    history_[pos_] = history_[pos_ + Taps] = x;
    pos_ = pos_ + 1 == Taps ? 0 : pos_ + 1;
    odd_ = !odd_;
    if (odd_) return false;
    const float* w = history_ + pos_; // the last Taps samples, oldest first
    constexpr unsigned centre = Taps / 2;
    float y = HalfBandCentre * w[centre];
    for (unsigned k = 0; k < 16; ++k) y += HalfBandTaps[k] * (w[centre - 1 - 2 * k] + w[centre + 1 + 2 * k]);
    out = y;
    return true;
}

Limiter::Limiter(float rate) {
    unsigned n = static_cast<unsigned>(lrintf(rate * 0.005f));
    delay_ = n < 1 ? 1 : n > MaxDelay ? MaxDelay : n;
    attack_ = 1 - expf(-5.0f / static_cast<float>(delay_)); // most of the way within the look-ahead
    release_ = 1 - expf(-1 / (0.050f * rate));
    reset();
}

void Limiter::reset() {
    for (unsigned i = 0; i < delay_; ++i) {
        samples_[i] = 0;
        needs_[i] = 1;
    }
    head_ = minAt_ = 0;
    gain_ = 1;
    limited_ = 0;
}

float Limiter::run(float x) {
    const float a = fabsf(x);
    const float need = a > Limit ? Limit / a : 1;
    const unsigned slot = head_;
    const float out = samples_[slot], outNeed = needs_[slot];
    const bool expired = minAt_ == slot;
    const float oldMin = expired ? 2.0f : needs_[minAt_];
    samples_[slot] = x;
    needs_[slot] = need;
    head_ = slot + 1 == delay_ ? 0 : slot + 1;
    if (need <= oldMin) {
        minAt_ = slot;
    } else if (expired) {
        minAt_ = 0;
        for (unsigned i = 1; i < delay_; ++i)
            if (needs_[i] < needs_[minAt_]) minAt_ = i;
    }
    float target = needs_[minAt_];
    if (outNeed < target) target = outNeed;
    gain_ += (target - gain_) * (target < gain_ ? attack_ : release_);
    if (gain_ > target && outNeed < 1) gain_ = target; // the peak itself is never let through
    float y = out * gain_;
    if (y > Limit) y = Limit;
    if (y < -Limit) y = -Limit;
    if (outNeed < 1) ++limited_;
    return y;
}
}
