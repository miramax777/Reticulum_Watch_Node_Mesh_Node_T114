#!/usr/bin/env python3
"""The voice test recording: a phrase in the watch's format, without anyone's voice.

ffmpeg's flite speaks the phrase, libopus encodes it as the watch's Recorder does (16 kHz
mono, SILK wideband, 20 ms packets, about 18 kbit/s), and the Ogg packets are rewritten as
opus_demo's bitstream: [length BE32][final range BE32][packet]. The final range is not
known outside the encoder; the node does not read it (it is 0 here).

    python3 make_voice_fixture.py <out.bin>      # needs ffmpeg with flite and libopus

host/data/voice-flite-zepp.bin was made with it on 21 Dec 2026 (ffmpeg 4.4.2).
"""
import os
import struct
import subprocess
import sys
import tempfile

PHRASE = "Reticulim voice test. One, two, three, four. The quick brown fox jumps over the lazy dog."


def ogg_packets(data):
    """Opus packets of an Ogg stream, without the two header packets."""
    packets, partial, pos = [], b"", 0
    while pos < len(data):
        if data[pos:pos + 4] != b"OggS":
            raise ValueError("not an Ogg page at %d" % pos)
        segments = data[pos + 26]
        table = data[pos + 27:pos + 27 + segments]
        pos += 27 + segments
        for lace in table:
            partial += data[pos:pos + lace]
            pos += lace
            if lace < 255:
                packets.append(partial)
                partial = b""
    return [p for p in packets if not p.startswith((b"OpusHead", b"OpusTags"))]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as tmp:
        ogg = os.path.join(tmp, "phrase.ogg")
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi",
                        "-i", "flite=text='%s':voice=slt" % PHRASE, "-af", "volume=-6dB",
                        "-ar", "16000", "-ac", "1", "-c:a", "libopus", "-application", "voip",
                        "-b:a", "18k", "-frame_duration", "20", "-vbr", "on", ogg], check=True)
        packets = ogg_packets(open(ogg, "rb").read())
    configs = {p[0] >> 3 for p in packets}
    out = b"".join(struct.pack(">II", len(p), 0) + p for p in packets)
    with open(sys.argv[1], "wb") as f:
        f.write(out)
    print("OK: %d packets, %.2f s, %d bytes, TOC configs %s (9 = SILK wideband 20 ms)"
          % (len(packets), len(packets) * 0.02, len(out), sorted(configs)))


if __name__ == "__main__":
    main()
