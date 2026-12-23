#pragma once
#include <stddef.h>
#include <stdint.h>

// Voice messages, step 0 (21 Dec 2026): a file recorded on the watch (Opus, Zepp's
// Recorder) comes over the BLE command line in base64 pieces; the node checks the order,
// the size and the CRC32 and shows every piece on USB, where host/voice_capture.py puts the
// file together for analysis. Step 1b: a VoiceSink keeps the file for the transcoder
// (voice_node.h). Arduino-free; host test: host/console_test.cpp.
//   VOICE BEGIN <size>          -> ACK VOICE BEGIN
//   VOICE <offset> <base64>     -> ACK VOICE <next offset>   (offset = bytes so far)
//   VOICE END <crc32 hex>       -> ACK VOICE END <size> <crc32 hex> | ERR VOICE CRC <crc32 hex>
// Errors: ERR VOICE ORDER <expected offset>, ERR VOICE SIZE, ERR VOICE IDLE, ERR INVALID.
// Binary (22 Dec 2026, watch 0.11.0), over BLE only:
//   VOICE BIN <size>            -> ACK VOICE BIN <window>
//   then the file's bytes raw   -> ACK VOICE <received> after every <window> bytes and at the end
//   VOICE END <crc32 hex>       -> as above
// The watch sends one window and waits for its ACK, so no byte is in flight at a window
// boundary; ERR VOICE LOST / ERR VOICE TIMEOUT end a binary transfer (voiceBinaryAbort).
// Stream (22 Dec 2026, watch 0.11.2, the user's wish: one recording is cheap to send again,
// so no ACKs on the way, only the CRC at the end), over BLE only:
//   VOICE BIN <size> <crc32 hex> [TEST] -> ACK VOICE BIN 0   (window 0: no window ACKs)
//   then all the file's bytes raw       -> after the last one, the node's own answer:
//                                          ACK VOICE END <size> <crc32 hex> | ERR VOICE CRC <crc32 hex>
// TEST: the bytes are only counted and checked (the lab's queue test): no sink, no USB lines.
// A stream that breaks ends with ERR VOICE LOST <received> or ERR VOICE TIMEOUT <received>.
namespace reticulim {
constexpr uint32_t VoiceMax = 2u * 1024 * 1024; // the user's ceiling for one file (21 Dec 2026)
constexpr size_t VoicePieceMax = 360;           // bytes of one piece (480 base64 characters)
constexpr uint32_t VoiceWindow = 4096;          // bytes of VOICE BIN between two ACKs

// Decodes standard base64 (with or without '=' padding); returns the byte count, or -1 for
// a bad character, a bad length or out too small.
long base64Decode(const char* text, size_t length, uint8_t* out, size_t cap);
// Standard base64 with '=' padding and a terminating zero; returns the characters written
// (without the zero), 0 when out is too small.
size_t base64Encode(const uint8_t* data, size_t size, char* out, size_t cap);

// Voice messages, step 1 (21 Dec 2026): LXMF's audio field as Sideband reads it
// (sideband/core.py, LXMF.py): FIELD_AUDIO (0x07) = [audio mode, bin(Codec2 frames back to
// back)]. The user's choice: Codec2 2400 (6 bytes per 20 ms), louder than recorded.
constexpr uint8_t FieldAudio = 0x07;
constexpr uint8_t AudioCodec2_2400 = 0x08, AudioCodec2_1200 = 0x04;
// {FIELD_AUDIO: [mode, bin(data)]} as umsgpack packs it; returns the size, 0 if out is too small.
size_t lxmfAudioFields(uint8_t mode, const uint8_t* data, size_t size, uint8_t* out, size_t cap);

// zlib's CRC32 (as Python's zlib.crc32): crc32Update(0, ...) for the first block.
uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t size);

enum class VoiceStep { Ok, Invalid, Order, Size, Idle, Crc };

class VoiceIntake {
public:
    VoiceStep begin(uint32_t size);
    // As begin(), then raw bytes are expected (raw()) until the size is complete.
    VoiceStep beginBinary(uint32_t size);
    // 0.11.2: as beginBinary(), without windows; the transfer ends by itself with the last
    // byte, checked against crc (voiceRaw). test: the lab's queue test, nothing is kept.
    VoiceStep beginStream(uint32_t size, uint32_t crc, bool test = false);
    bool binary() const { return binary_; }
    bool stream() const { return stream_; }
    // The last transfer begun was a TEST stream (stays so after it ended, for its statistics).
    bool test() const { return test_; }
    uint32_t expected() const { return expected_; }
    // Raw bytes of VOICE BIN: takes at most what is still missing (returns how many); the
    // CRC and the count go on as with pieces. binary() turns false when the size is complete.
    size_t raw(const uint8_t* data, size_t size);
    // A broken binary transfer (lost bytes, timeout, a new connection): nothing is open.
    void abort() { open_ = binary_ = false; }
    // A piece at offset (must be the bytes received so far): decoded into out.
    VoiceStep piece(uint32_t offset, const char* base64, uint8_t* out, size_t cap, size_t& decoded);
    // The end: the size must be complete and the CRC equal; the transfer is over either way.
    VoiceStep end(uint32_t crc);
    bool open() const { return open_; }
    uint32_t size() const { return size_; }
    uint32_t received() const { return received_; }
    uint32_t crc() const { return crc_; }

private:
    bool open_ = false, binary_ = false, stream_ = false, test_ = false;
    uint32_t size_ = 0, received_ = 0, crc_ = 0, expected_ = 0;
};

// Where the bytes of a transfer go besides USB (step 1b). begin(size): whether this one is
// kept; data(): every decoded piece, in order; end(ok): the transfer is over (ok: complete
// and the CRC right), also when a new BEGIN breaks off an open one. Any of them may be null.
struct VoiceSink {
    bool (*begin)(uint32_t size);
    void (*data)(uint32_t offset, const uint8_t* bytes, size_t size);
    void (*end)(bool ok);
};

// The command (without "VOICE ") into reply; usb (optional) gets the lines for USB:
// "# VOICE BEGIN <size>", "# VOICE <offset> <base64>", "# VOICE END <size> <crc> ok|bad".
void voiceCommand(VoiceIntake& intake, const char* args, char* reply, size_t replyCap,
                  void (*usb)(const char* line, const char* data), const VoiceSink* sink = nullptr);

// Bytes that arrive while intake.binary(): takes what belongs to the file (returns how many)
// and, at a window boundary or the end, writes "ACK VOICE <received>" into reply (else
// reply is ""). A stream (beginStream) has no window ACKs: after its last byte reply is
// the END answer (as VOICE END gives it) and the transfer is over (!intake.open()).
// USB gets the same "# VOICE <offset> <base64>" lines as with text pieces (pieces of up to
// 330 bytes), so host/voice_capture.py works for all; a TEST stream gets none.
size_t voiceRaw(VoiceIntake& intake, const uint8_t* data, size_t size, char* reply, size_t replyCap,
                void (*usb)(const char* line, const char* data), const VoiceSink* sink = nullptr);
// Voice messages in chats (22 Dec 2026, watch 0.12.0): a stream for a contact,
//   VOICE BIN <size> <crc32 hex> TO <destination hex> <id hex>
// The node keeps the recording, transcodes it and sends it to the destination by itself;
// the id is the watch's (its chat message), in !DLV <id> / !NDLV <id> and VOICESTATE <id>.
// voiceTarget: for that form, head gets "BIN <size> <crc32 hex>" (for voiceCommand) and
// destination, id the 16 bytes each; false for any other text.
bool voiceTarget(const char* args, char* head, size_t headCap, uint8_t destination[16], uint8_t id[16]);

// What became of the last voice messages (VOICESTATE): Waiting (on the node: coming in,
// transcoding, or waiting for the one before), Sending (Reticulum has it), Delivered,
// Failed; Unknown for an id not among the last VoiceFatesMax.
enum class VoiceFate : uint8_t { Unknown, Waiting, Sending, Delivered, Failed };
constexpr unsigned VoiceFatesMax = 8;
class VoiceFates {
public:
    void set(const uint8_t id[16], VoiceFate fate); // the oldest one gives way to a new id
    VoiceFate get(const uint8_t id[16]) const;
    static const char* name(VoiceFate fate); // WAITING, SENDING, DELIVERED, FAILED, UNKNOWN

private:
    struct Entry {
        uint8_t id[16];
        VoiceFate fate;
    };
    Entry entries_[VoiceFatesMax] = {};
    unsigned used_ = 0, next_ = 0;
};

// Ends a binary transfer that broke: reply "ERR VOICE <why> <received>", the sink's end(false).
void voiceBinaryAbort(VoiceIntake& intake, const char* why, char* reply, size_t replyCap,
                      const VoiceSink* sink = nullptr);
}
