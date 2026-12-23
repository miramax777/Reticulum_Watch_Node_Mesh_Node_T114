#include "voice_node.h"
#include <Arduino.h>
#include <malloc.h>
#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fault_record.h"
#include "rns_node.h"
#include "voice_transcode.h"

extern "C" unsigned char __HeapBase[];

namespace reticulim {
namespace {
// The file: the loop task's while Receiving, the RNS task's while Pending and Transcoding.
// The state changes in critical sections; the loop task never frees or refills the file
// while the RNS task has it (a new BEGIN is refused then).
enum FileState : uint8_t { None, Receiving, Pending, Transcoding };
volatile uint8_t fileState = None;
uint8_t* file;
uint32_t fileSize, fileReceived;
// The result: written by the RNS task while Transcoding, read by the loop task only when
// resultReady and nothing is Pending or Transcoding.
uint8_t result[AudioMax];
size_t resultSize;
float resultSeconds;
volatile bool resultReady;
VoiceTranscoder* transcoder; // RNS task
uint32_t startedMs;
uint32_t heapLow;            // the least free heap seen while transcoding

uint32_t heapFree() {
    const uint32_t total = static_cast<uint32_t>(FaultRecordAddress - reinterpret_cast<uintptr_t>(__HeapBase));
    const uint32_t used = static_cast<uint32_t>(mallinfo().uordblks);
    return used < total ? total - used : 0;
}

void note(const char* text) {
    if (Serial) Serial.println(text);
}

void dropFile() {
    free(file);
    file = nullptr;
    fileSize = fileReceived = 0;
}

bool keepBegin(uint32_t size) {
    char text[112];
    if (fileState == Pending || fileState == Transcoding) {
        note("# VOICE NOT KEPT: the previous recording is still being transcoded");
        return false;
    }
    dropFile(); // a transfer broken off before
    fileState = None;
    if (size > VoiceKeepMax) {
        snprintf(text, sizeof(text), "# VOICE NOT KEPT: %lu bytes, more than %lu", static_cast<unsigned long>(size),
                 static_cast<unsigned long>(VoiceKeepMax));
        note(text);
        return false;
    }
    const uint32_t available = heapFree();
    if (available < size + VoiceCodecHeap) {
        snprintf(text, sizeof(text), "# VOICE NOT KEPT: heap free %lu, needs %lu", static_cast<unsigned long>(available),
                 static_cast<unsigned long>(size + VoiceCodecHeap));
        note(text);
        return false;
    }
    file = static_cast<uint8_t*>(malloc(size));
    if (!file) {
        note("# VOICE NOT KEPT: malloc failed");
        return false;
    }
    fileSize = size;
    fileReceived = 0;
    fileState = Receiving;
    return true;
}

void keepData(uint32_t offset, const uint8_t* bytes, size_t size) {
    if (fileState != Receiving || !file || offset != fileReceived || size > fileSize - fileReceived) return;
    memcpy(file + offset, bytes, size);
    fileReceived += static_cast<uint32_t>(size);
}

void keepEnd(bool ok) {
    if (fileState != Receiving) return;
    if (!ok || fileReceived != fileSize) {
        dropFile();
        fileState = None;
        return;
    }
    taskENTER_CRITICAL();
    resultReady = false; // the previous result gives way to this recording
    fileState = Pending;
    taskEXIT_CRITICAL();
    char text[80];
    snprintf(text, sizeof(text), "# VOICE KEPT %lu bytes: transcoding to Codec2 2400",
             static_cast<unsigned long>(fileSize));
    note(text);
}

const VoiceSink sink{keepBegin, keepData, keepEnd};

void finish() {
    const VoiceTranscoder::State state = transcoder->state();
    const VoiceStats st = transcoder->stats();
    const size_t size = transcoder->outSize();
    char text[360];
    if (state == VoiceTranscoder::State::Done) {
        const float seconds = static_cast<float>(st.samples) / static_cast<float>(VoiceTranscoder::Rate);
        snprintf(text, sizeof(text),
                 "# VOICE READY %.2f s, %u frames, %u bytes of Codec2 2400 in %lu ms (Opus %lu, Codec2 %lu, "
                 "filters %lu, Reticulum between %lu); packets %u (no header %u, bad %u, wrong range %u), skipped "
                 "%lu bytes, cut %u; peak in %.1f dBFS, gain %.2f..%.2f, limited %u; heap free min %lu, stack free %lu",
                 seconds, st.frames, static_cast<unsigned>(size), static_cast<unsigned long>(millis() - startedMs),
                 static_cast<unsigned long>(st.usOpus / 1000), static_cast<unsigned long>(st.usCodec2 / 1000),
                 static_cast<unsigned long>((st.usWork - st.usOpus - st.usCodec2) / 1000),
                 static_cast<unsigned long>(millis() - startedMs - st.usWork / 1000),
                 st.packets, st.bare, st.bad, st.rangeBad, static_cast<unsigned long>(st.skipped), st.cut, st.peakIn > 0 ? 20 * log10f(st.peakIn) : -200.0f, st.gainMin, st.gainMax,
                 st.limited, static_cast<unsigned long>(heapLow),
                 static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr) * 4));
        resultSeconds = seconds;
    } else {
        snprintf(text, sizeof(text), "# VOICE FAILED: %s", transcoder->error());
    }
    note(text);
    if (st.gap) { // where the watch's file was not as expected (voice_transcode.h)
        int n = snprintf(text, sizeof(text),
                         "# VOICE FRAMING first gap at %lu: %lu bytes %s, after the packet at %lu (%lu bytes); bytes:",
                         static_cast<unsigned long>(st.gapAt), static_cast<unsigned long>(st.gapLength),
                         st.gapBare ? "taken as a packet without its header" : "skipped",
                         static_cast<unsigned long>(st.gapAfterAt), static_cast<unsigned long>(st.gapAfterLength));
        for (size_t i = 0; i < sizeof(st.gapBytes) && n > 0 && static_cast<size_t>(n) + 4 < sizeof(text); ++i)
            n += snprintf(text + n, sizeof(text) - static_cast<size_t>(n), " %02x", st.gapBytes[i]);
        note(text);
    }
    delete transcoder;
    transcoder = nullptr;
    dropFile();
    taskENTER_CRITICAL();
    resultSize = state == VoiceTranscoder::State::Done ? size : 0;
    resultReady = resultSize > 0;
    fileState = None;
    taskEXIT_CRITICAL();
}
}

const VoiceSink* voiceSink() { return &sink; }

void voiceNodePoll() {
    if (fileState == Pending) {
        startedMs = millis();
        heapLow = heapFree();
        if (heapLow < VoiceCodecHeap) {
            char text[80];
            snprintf(text, sizeof(text), "# VOICE FAILED: heap free %lu, the codecs need %lu",
                     static_cast<unsigned long>(heapLow), static_cast<unsigned long>(VoiceCodecHeap));
            note(text);
            dropFile();
            fileState = None;
            return;
        }
        transcoder = new (std::nothrow) VoiceTranscoder();
        if (!transcoder) {
            note("# VOICE FAILED: no memory for the transcoder");
            dropFile();
            fileState = None;
            return;
        }
        fileState = Transcoding;
        transcoder->setClock([]() -> uint32_t { return micros(); });
        if (!transcoder->start(file, fileSize, result, sizeof(result))) return finish();
        const uint32_t now = heapFree();
        if (now < heapLow) heapLow = now;
        return;
    }
    if (fileState != Transcoding || !transcoder) return;
    const uint32_t began = micros();
    VoiceTranscoder::State s;
    do { // one Opus packet (20 ms of audio) at a time, until the slice is used
        s = transcoder->step(1);
    } while ((s == VoiceTranscoder::State::Measuring || s == VoiceTranscoder::State::Encoding) &&
             micros() - began < VoiceSliceUs);
    const uint32_t now = heapFree();
    if (now < heapLow) heapLow = now;
    if (s != VoiceTranscoder::State::Measuring && s != VoiceTranscoder::State::Encoding) finish();
}

bool voiceKeeping() { return fileState == Receiving; }

VoiceLast voiceLast(const uint8_t** data, size_t* size, float* seconds) {
    taskENTER_CRITICAL();
    const bool busy = fileState == Pending || fileState == Transcoding;
    const bool ready = resultReady;
    const size_t n = resultSize;
    taskEXIT_CRITICAL();
    if (busy) return VoiceLast::Busy;
    if (!ready) return VoiceLast::None;
    if (data) *data = result;
    if (size) *size = n;
    if (seconds) *seconds = resultSeconds;
    return VoiceLast::Ready;
}

bool voiceDump(void (*line)(const char* text)) {
    const uint8_t* data = nullptr;
    size_t size = 0;
    float seconds = 0;
    if (voiceLast(&data, &size, &seconds) != VoiceLast::Ready) return false;
    char text[360];
    snprintf(text, sizeof(text), "# VOICE CODEC2 BEGIN %u %.2f", static_cast<unsigned>(size), seconds);
    line(text);
    constexpr size_t Piece = 240; // 320 base64 characters a line
    for (size_t off = 0; off < size; off += Piece) {
        const size_t n = size - off < Piece ? size - off : Piece;
        const int head = snprintf(text, sizeof(text), "# VOICE CODEC2 %u ", static_cast<unsigned>(off));
        base64Encode(data + off, n, text + head, sizeof(text) - static_cast<size_t>(head));
        line(text);
    }
    snprintf(text, sizeof(text), "# VOICE CODEC2 END %u %08lx", static_cast<unsigned>(size),
             static_cast<unsigned long>(crc32Update(0, data, size)));
    line(text);
    return true;
}
}
