#pragma once
#include <stddef.h>
#include <stdint.h>
#include "voice.h"

// Voice, step 1b (21 Dec 2026): the node keeps the watch's recording (VOICE, voice.h) and
// makes Codec2 2400 of it (voice_transcode.h) for VOICESEND.
//  - Loop task: voiceSink() for voiceCommand(); the file goes to the heap, up to
//    VoiceKeepMax, when the heap has room for it and for the codecs.
//  - RNS task: voiceNodePoll() on every loop turn transcodes for VoiceSliceUs, so
//    Reticulum keeps running in between (the codecs need ~10 KB of its 24 KB stack with the
//    CMSIS FFTs; 21 Dec 2026 with kiss_fft, ~14 KB: 7276 bytes of the stack were left).
//  - The result stays until the next recording is complete (voiceLast()).
// USB: "# VOICE KEPT ...", "# VOICE NOT KEPT ...", "# VOICE READY ...", "# VOICE FAILED ...".
namespace reticulim {
constexpr uint32_t VoiceKeepMax = 48 * 1024;      // about 19 s of the watch's 20 kbit/s
// Opus 18.5 KB, Codec2 12.1 KB with the CMSIS FFTs (31.5 KB with kiss_fft), the transcoder
// 7 KB (measured on the host), and a margin
constexpr uint32_t VoiceCodecHeap = 48 * 1024;
constexpr uint32_t VoiceSliceUs = 40000;          // transcoding per RNS loop turn, then Reticulum again

const VoiceSink* voiceSink(); // loop task

void voiceNodePoll(); // RNS task

// Loop task (watch 0.12.0): the transfer now coming in is kept (the sink took it at its
// begin); false when it was refused (still transcoding, too large, no heap).
bool voiceKeeping();

enum class VoiceLast { None, Busy, Ready };
// Loop task. Ready: data/size point at the Codec2 frames (valid until the next VOICE END).
VoiceLast voiceLast(const uint8_t** data, size_t* size, float* seconds);

// Loop task, USB only (VOICEDUMP): "# VOICE CODEC2 BEGIN <size> <seconds>", then
// "# VOICE CODEC2 <offset> <base64>" lines, "# VOICE CODEC2 END <size> <crc32>", for
// host/voice_capture.py --dump. False when there is nothing ready.
bool voiceDump(void (*line)(const char* text));
}
