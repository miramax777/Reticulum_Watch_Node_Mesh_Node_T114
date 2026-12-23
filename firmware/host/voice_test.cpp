// Voice, step 1b (21 Dec 2026): the speech chain (voice_dsp.h) and the transcoder
// (voice_transcode.h) on the host, with the same Opus and Codec2 sources as the firmware
// (build-codecs.sh host).
//   voice_test                      the checks (test-host.sh)
//   voice_test <in.bin> <out.c2>    transcode a watch recording, print the numbers
#include <codec2.h>
#include <math.h>
#include <opus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <chrono>
#include <vector>
#include "../t114/voice_dsp.h"
#include "../t114/voice_transcode.h"

using namespace reticulim;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

constexpr float Pi = 3.14159265f;

// steady-state gain of a filter for a sine, in dB
template <typename F> float sineGain(F filter, float rate, float hz) {
    float in = 0, out = 0;
    for (int i = 0; i < static_cast<int>(rate); ++i) {
        const float x = 0.1f * sinf(2 * Pi * hz * static_cast<float>(i) / rate);
        const float y = filter(x);
        if (i > static_cast<int>(rate) / 2) {
            in += x * x;
            out += y * y;
        }
    }
    return 10 * log10f(out / in);
}

std::vector<uint8_t> readFile(const char* path) {
    std::vector<uint8_t> data;
    FILE* f = fopen(path, "rb");
    if (!f) return data;
    uint8_t buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) data.insert(data.end(), buffer, buffer + n);
    fclose(f);
    return data;
}

struct Result {
    VoiceTranscoder::State state;
    std::vector<uint8_t> out;
    VoiceStats stats;
    unsigned steps = 0;
    const char* error = "";
};

uint32_t hostMicros() {
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

Result transcode(const std::vector<uint8_t>& file, size_t cap, unsigned perStep = 4) {
    Result r;
    VoiceTranscoder* t = new VoiceTranscoder(); // as on the node: on the heap
    t->setClock(hostMicros);
    r.out.resize(cap);
    if (t->start(file.data(), file.size(), r.out.data(), cap)) {
        while (t->step(perStep) == VoiceTranscoder::State::Measuring || t->state() == VoiceTranscoder::State::Encoding)
            ++r.steps;
    }
    r.state = t->state();
    r.out.resize(t->outSize());
    r.stats = t->stats();
    r.error = t->error();
    delete t;
    return r;
}

// Codec2 back to samples (what Sideband plays), its RMS and peak in dBFS
void listen(const std::vector<uint8_t>& c2, float& rmsDb, float& peakDb) {
    CODEC2* d = codec2_create(CODEC2_MODE_2400);
    double sum = 0;
    int peak = 1;
    size_t n = 0;
    short pcm[160];
    for (size_t i = 0; i + 6 <= c2.size(); i += 6) {
        codec2_decode(d, pcm, c2.data() + i);
        for (short s : pcm) {
            sum += static_cast<double>(s) * s;
            if (abs(s) > peak) peak = abs(s);
            ++n;
        }
    }
    codec2_destroy(d);
    rmsDb = n ? static_cast<float>(10 * log10(sum / n / (32768.0 * 32768.0))) : -200;
    peakDb = 20 * log10f(static_cast<float>(peak) / 32768);
}

void filters() {
    const float rate = 8000;
    SpeechShaper probe(rate);
    (void)probe;
    Biquad hp = Biquad::highpass(rate, 300, 0.707f);
    check(sineGain([&](float x) { return hp.run(x); }, rate, 3000) > -0.5f, "highpass passes 3 kHz");
    Biquad hp2 = Biquad::highpass(rate, 300, 0.707f);
    check(fabsf(sineGain([&](float x) { return hp2.run(x); }, rate, 300) + 3.0f) < 0.3f, "highpass -3 dB at 300 Hz");
    Biquad lp = Biquad::lowpass(rate, 3000, 0.707f);
    check(sineGain([&](float x) { return lp.run(x); }, rate, 3800) < -10, "lowpass cuts 3.8 kHz");
    Biquad eq = Biquad::peaking(rate, 2500, 1, 7);
    check(fabsf(sineGain([&](float x) { return eq.run(x); }, rate, 2500) - 7) < 0.2f, "presence +7 dB at 2.5 kHz");
    Biquad eq2 = Biquad::peaking(rate, 2500, 1, 7);
    check(fabsf(sineGain([&](float x) { return eq2.run(x); }, rate, 400)) < 0.5f, "presence leaves 400 Hz");
    Biquad mud = Biquad::peaking(rate, 500, 1, -3);
    check(fabsf(sineGain([&](float x) { return mud.run(x); }, rate, 500) + 3) < 0.2f, "-3 dB at 500 Hz");
    // the whole shaper: speech band through (presence lifts it), rumble out
    SpeechShaper s1(rate), s2(rate);
    check(sineGain([&](float x) { return s1.run(x); }, rate, 2500) > 5, "shaper lifts 2.5 kHz");
    check(sineGain([&](float x) { return s2.run(x); }, rate, 80) < -30, "shaper removes 80 Hz hum");
    // gate: a whisper of noise at -80 dBFS is pushed down to the range (-24 dB)
    SpeechShaper gate(rate);
    float in = 0, out = 0;
    unsigned seed = 1;
    for (int i = 0; i < 16000; ++i) {
        seed = seed * 1103515245u + 12345u;
        const float x = 1e-4f * (static_cast<float>(seed >> 16 & 0x7fff) / 16384.0f - 1);
        const float y = gate.run(x);
        if (i > 8000) {
            in += x * x;
            out += y * y;
        }
    }
    check(10 * log10f(out / in) < -20, "gate holds faint noise down");
    printf("OK: speech filters (highpass 300 x2, lowpass 3000, +7 dB 2.5 kHz, -3 dB 500 Hz) and gate\n");
}

void dynamics() {
    const float rate = 8000;
    // normaliser: a quiet passage is raised, a loud one lowered, both towards the 0.5 peak
    for (float level : {0.05f, 0.9f}) {
        Normaliser n(rate);
        const int samples = 4 * 8000;
        for (int i = 0; i < samples; ++i) n.measure(level * sinf(2 * Pi * 440 * static_cast<float>(i) / rate));
        n.prepare();
        float g = 0;
        for (int i = 0; i < samples; ++i) g = n.gain();
        // 0.5 / level, softly bounded at 16 as dynaudnorm does: x10 becomes x9.06
        const float expected = erff(0.886226925f * (0.5f / level) / 16) * 16;
        check(fabsf(g - expected) / expected < 0.02f, level < 0.1f ? "normaliser raises a quiet tone (x9.06)"
                                                                   : "normaliser lowers a loud tone to 0.5");
    }
    Normaliser cap(rate);
    for (int i = 0; i < 16000; ++i) cap.measure(0.001f * sinf(static_cast<float>(i)));
    cap.prepare();
    check(cap.maxGain() <= 16.0f && cap.maxGain() > 15, "normaliser stops at x16");
    // compressor: above the threshold the level grows by 1/6
    Compressor c(rate);
    float lo = 0, hi = 0;
    for (int i = 0; i < 16000; ++i) {
        const float a = i < 8000 ? 0.2f : 0.4f; // +6 dB at the input
        const float y = c.run(a * sinf(2 * Pi * 440 * static_cast<float>(i) / rate));
        if (i > 6000 && i < 8000) lo = fmaxf(lo, fabsf(y));
        if (i > 14000) hi = fmaxf(hi, fabsf(y));
    }
    const float rise = 20 * log10f(hi / lo);
    check(rise > 0.5f && rise < 2.0f, "compressor: +6 dB in, about +1 dB out");
    // limiter: nothing above 0.5 leaves, quiet parts are untouched
    Limiter l(rate);
    float peak = 0, quiet = 0;
    for (int i = 0; i < 16000; ++i) {
        const float a = i < 8000 ? 0.95f : 0.2f;
        const float y = l.run(a * sinf(2 * Pi * 300 * static_cast<float>(i) / rate));
        if (i < 8000 + static_cast<int>(l.delay())) peak = fmaxf(peak, fabsf(y));
        else if (i > 12000) quiet = fmaxf(quiet, fabsf(y));
    }
    check(peak <= Limiter::Limit + 1e-6f, "limiter holds 0.95 at 0.5");
    check(fabsf(quiet - 0.2f) < 0.01f, "limiter leaves 0.2 alone after the release");
    printf("OK: normaliser (0.5 peak, x16 at most), compressor (ratio 6), limiter (0.5, %u samples ahead)\n", l.delay());
}

void recording(const char* fixture) {
    const std::vector<uint8_t> file = readFile(fixture);
    check(!file.empty(), "fixture readable");
    if (file.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    const Result r = transcode(file, 3600);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(r.state == VoiceTranscoder::State::Done, "fixture transcoded");
    check(r.stats.packets == 320 && r.stats.bad == 0, "320 packets, none damaged");
    check(r.stats.samples == 320 * 320, "6.4 s at 16 kHz");
    check(r.stats.frames == 320 && r.out.size() == 320 * 6 && r.stats.cut == 0, "320 Codec2 frames, 1920 bytes");
    check(r.stats.peakOut <= Limiter::Limit + 1e-3f && r.stats.peakOut > 0.3f, "into Codec2: peak up to 0.5");
    float rms, peak;
    listen(r.out, rms, peak);
    check(rms > -26 && rms < -12, "decoded: speech loud enough, not overdriven");
    // the same file again: the same bytes (no state left over)
    const Result again = transcode(file, 3600, 1);
    check(again.out == r.out, "transcoding is repeatable, whatever the step size");
    // a short output buffer: the end is cut, nothing written past it
    const Result shortOut = transcode(file, 600);
    check(shortOut.state == VoiceTranscoder::State::Done && shortOut.out.size() == 600 && shortOut.stats.cut == 220 &&
              !memcmp(shortOut.out.data(), r.out.data(), 600),
          "a full buffer cuts the rest (100 frames kept, 220 cut)");
    printf("OK: fixture %u packets -> %zu bytes of Codec2 2400 in %.0f ms on the host: in %.1f dBFS peak, gain %.2f..%.2f, "
           "out %.1f dBFS, decoded rms %.1f peak %.1f dBFS, limited %u samples\n",
           r.stats.packets, r.out.size(), ms, 20 * log10f(r.stats.peakIn), r.stats.gainMin, r.stats.gainMax,
           20 * log10f(r.stats.peakOut), rms, peak, r.stats.limited);

    // where the packets are (the fixture's framing is intact)
    std::vector<size_t> at;
    for (size_t p = 0; p + 8 <= file.size(); p += 8 + (file[p] << 24 | file[p + 1] << 16 | file[p + 2] << 8 | file[p + 3]))
        at.push_back(p);
    check(at.size() == 320, "fixture framing");

    // files that are no recording are refused before any decoding
    std::vector<uint8_t> ogg(file);
    memcpy(ogg.data(), "OggS", 4);
    check(transcode(ogg, 3600).state == VoiceTranscoder::State::Failed, "Ogg refused");
    std::vector<uint8_t> noise(4000);
    for (size_t i = 0; i < noise.size(); ++i) noise[i] = static_cast<uint8_t>(0xa5 ^ (i * 37));
    const Result n = transcode(noise, 3600);
    check(n.state == VoiceTranscoder::State::Failed && strstr(n.error, "header"), "bytes without any header refused");

    // 21 Dec 2026, the watch's own gap: a packet in the middle without its 8-byte header.
    // Framing goes on at the next header, the bare packet is decoded: the same Codec2 bytes.
    std::vector<uint8_t> gap(file);
    gap.erase(gap.begin() + static_cast<long>(at[100]), gap.begin() + static_cast<long>(at[100]) + 8);
    const Result g = transcode(gap, 3600);
    check(g.state == VoiceTranscoder::State::Done && g.stats.packets == 320 && g.stats.bare == 1 && !g.stats.skipped &&
              g.out == r.out,
          "a packet without its header is still decoded: the same 1920 bytes");
    check(g.stats.gap && g.stats.gapBare && g.stats.gapAt == at[100] && g.stats.gapAfterAt == at[99] &&
              g.stats.gapLength == at[101] - at[100] - 8 && g.stats.gapBytes[0] == 0x48 && !r.stats.gap,
          "the gap is reported: where, how long, after which packet");
    // a broken header (length 0): its 8 bytes skipped, the packet after it decoded
    std::vector<uint8_t> zero(file);
    zero[0] = zero[1] = zero[2] = zero[3] = 0;
    const Result z = transcode(zero, 3600);
    check(z.state == VoiceTranscoder::State::Done && z.stats.packets == 320 && z.stats.bare == 1 && z.stats.skipped == 8 &&
              z.out == r.out,
          "a broken first header: 8 bytes skipped, the packet decoded");
    // a file cut inside its last packet: that packet is dropped, the rest kept
    std::vector<uint8_t> cut(file.begin(), file.end() - 5);
    const Result c = transcode(cut, 3600);
    check(c.state == VoiceTranscoder::State::Done && c.stats.packets == 319 && c.stats.frames == 319 &&
              c.stats.skipped == cut.size() - at[319],
          "a cut last packet is skipped, 319 frames");

    // the final range stored with each packet (opus_demo) is checked: put the real ones in
    std::vector<uint8_t> ranged(file);
    {
        int e = 0;
        OpusDecoder* d = opus_decoder_create(16000, 1, &e);
        int16_t pcm[1920];
        for (size_t p : at) {
            const uint32_t len = ranged[p] << 24 | ranged[p + 1] << 16 | ranged[p + 2] << 8 | ranged[p + 3];
            const int samples = opus_decode(d, ranged.data() + p + 8, static_cast<opus_int32>(len), pcm, 1920, 0);
            check(samples == 320, "fixture packet decodes");
            opus_uint32 range = 0;
            opus_decoder_ctl(d, OPUS_GET_FINAL_RANGE(&range));
            for (int k = 0; k < 4; ++k) ranged[p + 4 + k] = static_cast<uint8_t>(range >> (24 - 8 * k));
        }
        opus_decoder_destroy(d);
    }
    const Result rg = transcode(ranged, 3600);
    check(rg.state == VoiceTranscoder::State::Done && rg.stats.rangeBad == 0 && rg.out == r.out, "stored final ranges all match");
    // a damaged packet (bytes overwritten): concealed or decoded wrongly, but never unnoticed
    std::vector<uint8_t> damaged(ranged);
    for (size_t i = at[50] + 8 + 2; i < at[50] + 8 + 20; ++i) damaged[i] = static_cast<uint8_t>(0xff - i);
    const Result d = transcode(damaged, 3600);
    check(d.state == VoiceTranscoder::State::Done && d.stats.frames == 320 && d.stats.bad + d.stats.rangeBad >= 1,
          "a damaged packet keeps 320 frames and is reported");
    printf("OK: Ogg and headerless noise refused; a packet without its header decoded (same bytes), a broken header and a "
           "cut end skipped; final ranges checked (damaged packet: %u bad, %u wrong range)\n",
           d.stats.bad, d.stats.rangeBad);
}

int tool(const char* in, const char* out) {
    const std::vector<uint8_t> file = readFile(in);
    if (file.empty()) {
        fprintf(stderr, "cannot read %s\n", in);
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const Result r = transcode(file, 3600);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (r.state != VoiceTranscoder::State::Done) {
        fprintf(stderr, "failed: %s\n", r.error);
        return 1;
    }
    FILE* f = fopen(out, "wb");
    if (!f || fwrite(r.out.data(), 1, r.out.size(), f) != r.out.size()) return 2;
    fclose(f);
    float rms, peak;
    listen(r.out, rms, peak);
    printf("%u packets (%u without a header, %u bytes skipped, %u bad, %u wrong final range), %.2f s -> %zu bytes "
           "(%u frames, %u cut) in %.0f ms (Opus %u, Codec2 %u, filters %u); in peak %.1f dBFS, gain %.2f..%.2f, limited %u; "
           "decoded rms %.1f peak %.1f dBFS\n",
           r.stats.packets, r.stats.bare, static_cast<unsigned>(r.stats.skipped), r.stats.bad, r.stats.rangeBad, r.stats.samples / 16000.0, r.out.size(), r.stats.frames, r.stats.cut, ms, r.stats.usOpus / 1000,
           r.stats.usCodec2 / 1000, (r.stats.usWork - r.stats.usOpus - r.stats.usCodec2) / 1000,
           20 * log10f(r.stats.peakIn), r.stats.gainMin, r.stats.gainMax, r.stats.limited, rms, peak);
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc == 3) return tool(argv[1], argv[2]);
    filters();
    dynamics();
    recording(argc == 2 ? argv[1] : "host/data/voice-flite-zepp.bin");
    if (failures) return 1;
    printf("OK: voice transcoding, all checks\n");
    return 0;
}
