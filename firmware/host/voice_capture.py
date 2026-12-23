"""Voice messages, step 0 (21 Dec 2026): the file the watch recorded, taken from the node's USB.

The watch sends its recording to the node as VOICE BEGIN / VOICE <offset> <base64> / VOICE
END <crc32> (firmware/t114/voice.h); the node shows every piece on USB as
    # VOICE BEGIN <size>
    # VOICE <offset> <base64>
    # VOICE END <size> <crc32> ok|bad
This script reads those lines from the node's port (the console must be closed: Ctrl+] in
t114-console.sh), puts the file together, checks the size and the CRC32 and tells what is
inside. Files go to firmware/.build/voice/.

The watch's own format (21 Dec 2026, Zepp's FAQ "Watch recorded opus audio file format
conversion"; also seen by others on Zepp OS 4): packets back to back, each [length, 4 bytes
big-endian][4 more bytes][Opus packet] - opus_demo's bitstream, where the 4 more bytes are the
encoder's final range; 16 kHz mono. ffmpeg does not open it; this script wraps the packets
unchanged into a standard Ogg Opus file (.ogg next to the .bin) and, with ffmpeg, also
makes a .wav and the same speech through Codec2 2400, 1200 and 700C (as Sideband would get
it), to listen to on the Mac.

Step 1b (21 Dec 2026): the node keeps the recording and transcodes it to Codec2 2400 itself
("# VOICE KEPT", then "# VOICE READY ..." or "# VOICE FAILED ..."). When it is ready, this
script asks for it (VOICEDUMP) and saves the node's Codec2 next to the .bin as
<name>-node.c2, so the agent can compare it with the host's transcoding of the same file.
--dump asks for the node's last result at once (it stays on the node until the next
recording) and saves it next to the newest .bin in firmware/.build/voice.

    .venv-rnode/bin/python firmware/host/voice_capture.py            # the only usbmodem port
    .venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem1101
    .venv-rnode/bin/python firmware/host/voice_capture.py --port /dev/cu.usbmodem1101 --dump
    python3 firmware/host/voice_capture.py --analyse <file>           # a file already saved

Ctrl+C ends it. Needs pyserial for the port (in .venv-rnode), nothing for --analyse.
"""
import argparse
import base64
import datetime
import glob
import os
import shutil
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", ".build", "voice"))

# Opus TOC (RFC 6716 3.1): config -> mode, bandwidth, frame ms
_BANDS = {"SILK": ["NB", "MB", "WB"], "Hybrid": ["SWB", "FB"], "CELT": ["NB", "WB", "SWB", "FB"]}


def toc_info(toc):
    config = toc >> 3
    if config < 12:
        mode, band, ms = "SILK", _BANDS["SILK"][config // 4], [10, 20, 40, 60][config % 4]
    elif config < 16:
        mode, band, ms = "Hybrid", _BANDS["Hybrid"][(config - 12) // 2], [10, 20][config % 2]
    else:
        mode, band, ms = "CELT", _BANDS["CELT"][(config - 16) // 4], [2.5, 5, 10, 20][config % 4]
    return mode, band, ms, bool(toc & 4), toc & 3


def ogg_packets(data):
    """Pages and packets of an Ogg stream: (packets, pages) or None if it is not Ogg."""
    pos, packets, pages, current = 0, [], [], b""
    while pos + 27 <= len(data):
        if data[pos:pos + 4] != b"OggS":
            return None
        version, kind, granule, serial, seq, crc, count = struct.unpack_from("<BBqIIIB", data, pos + 4)
        lacing = data[pos + 27:pos + 27 + count]
        body = pos + 27 + count
        pages.append({"granule": granule, "serial": serial, "seq": seq, "kind": kind, "segments": count})
        for size in lacing:
            current += data[body:body + size]
            body += size
            if size < 255:
                packets.append(current)
                current = b""
        pos = body
    return (packets, pages) if pages and pos == len(data) else None


def zepp_packets(data, notes=None):
    """[(final_range, packet)] of the watch's format (opus_demo), or None.

    The watch sometimes leaves a packet without its 8-byte header (21 Dec 2026: 42 bytes at
    offset 26853 of voice-20261221-192751.bin). As the node does (voice_transcode.cpp): the
    framing goes on at the next header that holds; a piece that starts like the stream's
    packets (same TOC configuration) is taken as a packet (final range 0), anything else is
    skipped. What happened goes to notes.
    """
    notes = [] if notes is None else notes

    def header(p):
        if p + 8 >= len(data):
            return None
        (length,) = struct.unpack_from(">I", data, p)
        return length if 1 <= length <= 1275 and p + 8 + length <= len(data) else None

    toc = None  # of the first header with two more of the same configuration after it
    for p in range(len(data)):
        length = header(p)
        if length is None:
            continue
        q, chained = p + 8 + length, 0
        while chained < 2 and q < len(data):
            n = header(q)
            if n is None or data[q + 8] >> 2 != data[p + 8] >> 2:
                break
            q, chained = q + 8 + n, chained + 1
        if chained == 2 or q == len(data):
            toc = data[p + 8]
            break
    if toc is None:
        return None

    def good(p):
        length = header(p)
        return length if length is not None and data[p + 8] >> 2 == toc >> 2 else None

    pos, packets = 0, []
    while pos < len(data):
        length = good(pos)
        if length is not None:
            packets.append((struct.unpack_from(">I", data, pos + 4)[0], data[pos + 8:pos + 8 + length]))
            pos += 8 + length
            continue
        k = pos + 1
        while k + 8 < len(data) and good(k) is None:
            k += 1
        if k + 8 >= len(data):
            notes.append(f"the last {len(data) - pos} bytes (from offset {pos}) are no packet: skipped")
            break
        n = k - pos
        if n <= 1275 and data[pos] >> 2 == toc >> 2:
            packets.append((0, data[pos:k]))
            notes.append(f"a packet without its header at offset {pos} ({n} bytes): taken as a packet")
        elif 8 < n <= 1283 and data[pos + 8] >> 2 == toc >> 2:
            packets.append((0, data[pos + 8:k]))
            notes.append(f"a broken header at offset {pos}: its 8 bytes skipped")
        else:
            notes.append(f"{n} bytes at offset {pos} are no packet: skipped")
        pos = k
    return packets or None


def packet_samples(packet):
    """Samples at 48 kHz in one Opus packet (RFC 6716 3.1-3.2)."""
    mode, band, ms, stereo, code = toc_info(packet[0])
    frames = 1 if code == 0 else 2 if code in (1, 2) else (packet[1] & 0x3f if len(packet) > 1 else 0)
    return int(frames * ms * 48)


_OGG_TABLE = []
for _i in range(256):
    _r = _i << 24
    for _ in range(8):
        _r = (_r << 1) ^ 0x04C11DB7 if _r & 0x80000000 else _r << 1
    _OGG_TABLE.append(_r & 0xFFFFFFFF)


def _ogg_crc(page):
    crc = 0
    for b in page:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _OGG_TABLE[((crc >> 24) & 0xFF) ^ b]
    return crc


def ogg_opus(packets, rate=16000, serial=0x52544C4D):
    """Opus packets -> a standard Ogg Opus file (RFC 7845), 50 packets a page, not re-encoded."""
    pages, seq = [], 0

    def page(chunk, granule, kind):
        nonlocal seq
        lacing = b""
        for p in chunk:
            lacing += b"\xff" * (len(p) // 255) + bytes([len(p) % 255])
        header = struct.pack("<4sBBqIIIB", b"OggS", 0, kind, granule, serial, seq, 0, len(lacing)) + lacing
        body = b"".join(chunk)
        raw = bytearray(header + body)
        struct.pack_into("<I", raw, 22, _ogg_crc(raw))
        pages.append(bytes(raw))
        seq += 1

    head = b"OpusHead" + struct.pack("<BBHIhB", 1, 1, 0, rate, 0, 0)
    vendor = b"Reticulim voice_capture"
    tags = b"OpusTags" + struct.pack("<I", len(vendor)) + vendor + struct.pack("<I", 0)
    page([head], 0, 0x02)
    page([tags], 0, 0)
    granule = 0
    for i in range(0, len(packets), 50):
        chunk = packets[i:i + 50]
        granule += sum(packet_samples(p) for p in chunk)
        page(chunk, granule, 0x04 if i + 50 >= len(packets) else 0)
    return b"".join(pages)


def analyse(data, out=print):
    out(f"size {len(data)} bytes, crc32 {zlib.crc32(data) & 0xffffffff:08x}")
    out("first bytes: " + data[:32].hex(" "))
    ogg = ogg_packets(data)
    if ogg:
        packets, pages = ogg
        out(f"Ogg: {len(pages)} pages, {len(packets)} packets")
        if packets and packets[0][:8] == b"OpusHead":
            version, channels, preskip, rate, gain, mapping = struct.unpack_from("<BBHIhB", packets[0], 8)
            out(f"OpusHead: version {version}, channels {channels}, pre-skip {preskip}, input rate {rate} Hz, "
                f"gain {gain}, mapping {mapping}")
            if len(packets) > 1 and packets[1][:8] == b"OpusTags":
                (n,) = struct.unpack_from("<I", packets[1], 8)
                out("OpusTags: vendor " + packets[1][12:12 + n].decode("utf-8", "replace"))
            audio = packets[2:]
            if audio:
                modes = {}
                for p in audio:
                    if p:
                        mode, band, ms, stereo, code = toc_info(p[0])
                        key = f"{mode} {band} {ms} ms{' stereo' if stereo else ''} code {code}"
                        modes[key] = modes.get(key, 0) + 1
                granule = max(pg["granule"] for pg in pages)
                seconds = max(0.0, (granule - preskip) / 48000)
                total = sum(len(p) for p in audio)
                out(f"audio packets {len(audio)}, {total} bytes, sizes {min(map(len, audio))}..{max(map(len, audio))}")
                out("frames: " + ", ".join(f"{k} x{v}" for k, v in sorted(modes.items())))
                if seconds:
                    out(f"duration {seconds:.2f} s, {total * 8 / seconds / 1000:.1f} kbit/s of Opus data")
            return "ogg-opus"
        out("Ogg, but not Opus: first packet " + packets[0][:16].hex(" "))
        return "ogg"
    notes = []
    zepp = zepp_packets(data, notes)
    if zepp:
        packets = [p for _, p in zepp]
        for note in notes:
            out("framing: " + note)
        modes = {}
        for p in packets:
            mode, band, ms, stereo, code = toc_info(p[0])
            key = f"{mode} {band} {ms} ms{' stereo' if stereo else ''} code {code}"
            modes[key] = modes.get(key, 0) + 1
        seconds = sum(packet_samples(p) for p in packets) / 48000
        total = sum(len(p) for p in packets)
        out(f"Zepp recording (opus_demo framing: length, final range, packet): {len(packets)} packets, "
            f"{total} bytes of Opus, sizes {min(map(len, packets))}..{max(map(len, packets))}")
        out("frames: " + ", ".join(f"{k} x{v}" for k, v in sorted(modes.items())))
        if seconds:
            out(f"duration {seconds:.2f} s, {total * 8 / seconds / 1000:.1f} kbit/s of Opus data "
                f"({len(data) * 8 / seconds / 1000:.1f} kbit/s with the framing)")
        return "zepp-opus"
    for magic, name in ((b"ID3", "MP3 (ID3)"), (b"RIFF", "WAV/RIFF"), (b"#!AMR", "AMR"), (b"fLaC", "FLAC")):
        if data.startswith(magic):
            out("container: " + name)
            return name
    if b"OpusHead" in data:
        out(f"'OpusHead' at offset {data.index(b'OpusHead')}: an Ogg stream after a header?")
    # raw Opus packets with a length before each: try a few framings
    for name, size, fmt in (("1-byte length", 1, ">B"), ("2-byte big-endian length", 2, ">H"),
                            ("2-byte little-endian length", 2, "<H"), ("4-byte big-endian length", 4, ">I"),
                            ("4-byte little-endian length", 4, "<I")):
        pos, n, tocs = 0, 0, {}
        while pos + size <= len(data):
            (length,) = struct.unpack_from(fmt, data, pos)
            if not 1 <= length <= 1500 or pos + size + length > len(data):
                break
            toc = data[pos + size]
            tocs[toc] = tocs.get(toc, 0) + 1
            pos += size + length
            n += 1
        if n > 3 and pos == len(data):
            toc = max(tocs, key=tocs.get)
            mode, band, ms, stereo, code = toc_info(toc)
            out(f"looks like raw Opus packets, each after a {name}: {n} packets; most common TOC {toc:#04x} = "
                f"{mode} {band} {ms} ms code {code} -> about {n * ms / 1000:.2f} s if one frame each")
            return "raw-opus:" + name
    # fixed-size frames: the first byte repeats every N bytes
    for period in range(8, 400):
        if len(data) >= period * 8 and len({data[i] for i in range(0, len(data) - period, period)}) == 1:
            mode, band, ms, stereo, code = toc_info(data[0])
            out(f"a byte {data[0]:#04x} repeats every {period} bytes: fixed-size frames? As an Opus TOC: "
                f"{mode} {band} {ms} ms; {len(data) // period} frames -> about {len(data) // period * ms / 1000:.2f} s")
            return f"fixed:{period}"
    out("format not recognised: send the file to the agent")
    return "unknown"


class Collector:
    """Puts the file together from the node's lines; feed() returns (data, ok, note) at the end."""

    def __init__(self):
        self.size = None
        self.data = bytearray()

    def feed(self, line):
        if line.startswith("# VOICE BEGIN "):
            self.size = int(line.split()[3])
            self.data = bytearray()
            return None
        if line.startswith("# VOICE END "):
            parts = line.split()
            if self.size is None:
                return None
            size, crc, verdict = int(parts[3]), int(parts[4], 16), parts[5]
            data = bytes(self.data)
            self.size = None
            ok = len(data) == size and (zlib.crc32(data) & 0xffffffff) == crc and verdict == "ok"
            note = f"node: {size} bytes crc {crc:08x} {verdict}; here: {len(data)} bytes crc {zlib.crc32(data) & 0xffffffff:08x}"
            return data, ok, note
        if line.startswith("# VOICE ") and self.size is not None:
            parts = line.split(" ", 3)
            if len(parts) < 4 or not parts[2].isdigit():  # the node's notes (KEPT, NOT KEPT, ...)
                return None
            offset, piece = int(parts[2]), base64.b64decode(parts[3] + "=" * (-len(parts[3]) % 4))
            if offset != len(self.data):
                print(f"piece at {offset}, expected {len(self.data)}: a line was lost on USB", file=sys.stderr)
                self.size = None
                return None
            self.data += piece
            if len(self.data) % 3300 < len(piece):
                print(f"  {len(self.data)} / {self.size} bytes", flush=True)
        return None


class CodecCollector:
    """The node's Codec2 (VOICEDUMP): feed() returns (data, ok, note) at the end."""

    def __init__(self):
        self.size = None
        self.data = bytearray()

    def feed(self, line):
        if line.startswith("# VOICE CODEC2 BEGIN "):
            self.size = int(line.split()[4])
            self.data = bytearray()
            return None
        if line.startswith("# VOICE CODEC2 END ") and self.size is not None:
            parts = line.split()
            size, crc = int(parts[4]), int(parts[5], 16)
            data, self.size = bytes(self.data), None
            here = zlib.crc32(data) & 0xffffffff
            ok = len(data) == size and here == crc
            return data, ok, f"node: {size} bytes crc {crc:08x}; here: {len(data)} bytes crc {here:08x}"
        if line.startswith("# VOICE CODEC2 ") and self.size is not None:
            parts = line.split(" ", 4)
            if len(parts) == 5 and parts[3].isdigit():
                if int(parts[3]) != len(self.data):
                    print("a Codec2 line was lost on USB", file=sys.stderr)
                    self.size = None
                    return None
                self.data += base64.b64decode(parts[4])
        return None


def save(data, ok):
    os.makedirs(OUT, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    path = os.path.join(OUT, f"voice-{stamp}{'' if ok else '-damaged'}.bin")
    with open(path, "wb") as f:
        f.write(data)
    return path


def listenable(path, data):
    """For the watch's format: the .ogg (always) and, with ffmpeg, .wav and Codec2 versions."""
    zepp = zepp_packets(data)
    if not zepp:
        return
    base = os.path.splitext(path)[0]
    with open(base + ".ogg", "wb") as f:
        f.write(ogg_opus([p for _, p in zepp]))
    print("Ogg Opus to listen to: " + base + ".ogg")
    if not shutil.which("ffmpeg"):
        print("(ffmpeg not installed: no .wav and no Codec2 versions; the agent makes them from the .bin)")
        return
    run = lambda *a: subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *a]).returncode == 0
    if run("-i", base + ".ogg", "-ar", "16000", "-ac", "1", base + ".wav"):
        print("WAV: " + base + ".wav")
    # Homebrew's ffmpeg comes without Codec2 (seen 21 Dec 2026): ask first, so ffmpeg prints no errors
    encoders = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
    if "libcodec2" not in encoders:
        print("(this ffmpeg has no Codec2: the agent makes the Codec2 versions from the .bin)")
        return
    for mode in ("2400", "1200", "700C"):
        c2 = f"{base}-c2-{mode.lower()}.c2"
        if run("-i", base + ".wav", "-ar", "8000", "-ac", "1", "-c:a", "libcodec2", "-mode", mode, c2) and \
                run("-i", c2, "-ar", "16000", f"{base}-c2-{mode.lower()}.wav"):
            print(f"through Codec2 {mode}: {base}-c2-{mode.lower()}.wav ({os.path.getsize(c2)} bytes of Codec2)")
        else:
            print(f"(Codec2 {mode}: this ffmpeg has no libcodec2)")
            break


def pick_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if len(ports) != 1:
        sys.exit(f"ports {ports}: give the node's one with --port")
    return ports[0]


# The node ends a line at \n only (console.cpp; miniterm sends CR LF). The \n in front
# closes whatever is already in its line buffer (21 Dec 2026: a "VOICEDUMP\r" without \n
# from the first version of this script waited there).
DUMP = b"\nVOICEDUMP\r\n"


def save_codec(data, ok, last):
    base = os.path.splitext(last)[0] if last else os.path.join(OUT, "voice-unknown")
    path = base + ("-node.c2" if ok else "-node-damaged.c2")
    with open(path, "wb") as f:
        f.write(data)
    print(("OK" if ok else "DAMAGED") + f": the node's Codec2 2400 saved {path} "
          f"({len(data) // 6} frames, {len(data) // 6 * 0.02:.2f} s)", flush=True)


def dump(port):
    """--dump: the node's last result now, saved next to the newest recording."""
    import serial  # pyserial, in .venv-rnode
    import time
    recordings = sorted(glob.glob(os.path.join(OUT, "voice-*.bin")), key=os.path.getmtime)
    last = recordings[-1] if recordings else None
    codec = CodecCollector()
    with serial.Serial(port, 115200, timeout=1) as s:
        s.write(DUMP)
        buffer, until = b"", time.time() + 15
        while time.time() < until:
            buffer += s.read(4096)
            while b"\n" in buffer:
                raw, buffer = buffer.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                if line.startswith("ERR VOICE"):
                    print(line + (": nothing transcoded on the node yet" if "NONE" in line else ": still transcoding"))
                    return
                got = codec.feed(line)
                if got:
                    data, ok, note = got
                    print(note)
                    save_codec(data, ok, last)
                    return
    print("no answer from the node in 15 s")


def capture(port):
    import serial  # pyserial, in .venv-rnode
    collector, codec = Collector(), CodecCollector()
    last = None  # the .bin of the last recording: the node's Codec2 is saved next to it
    print(f"listening on {port}; record and send on the watch (Ctrl+C ends)", flush=True)
    with serial.Serial(port, 115200, timeout=1) as s:
        buffer = b""
        while True:
            chunk = s.read(4096)
            if not chunk:
                continue
            buffer += chunk
            while b"\n" in buffer:
                raw, buffer = buffer.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                if line.startswith(("# VOICE BEGIN", "# VOICE KEPT", "# VOICE NOT KEPT", "# VOICE FAILED", "ERR VOICE",
                                    "# VOICE BLE", "# VOICE FRAMING", "# BLE LINK",
                                    "# BLE REPLY ACK VOICE END", "# BLE REPLY ERR VOICE")):  # 0.11.2: a stream's answer
                    print(line, flush=True)
                if line.startswith("# VOICE READY"):
                    print(line, flush=True)
                    s.write(DUMP)  # the node's Codec2 of it, as base64 lines
                got = codec.feed(line)
                if got:
                    data, ok, note = got
                    print(note)
                    save_codec(data, ok, last)
                    print("waiting for the next one", flush=True)
                done = collector.feed(line)
                if done:
                    data, ok, note = done
                    print(note)
                    path = save(data, ok)
                    last = path
                    print(("OK" if ok else "DAMAGED") + ": saved " + path, flush=True)
                    analyse(data)
                    listenable(path, data)
                    print("the node transcodes it now (a few seconds)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port")
    parser.add_argument("--analyse", metavar="FILE")
    parser.add_argument("--dump", action="store_true", help="save the node's last Codec2 result and end")
    args = parser.parse_args()
    if args.analyse:
        with open(args.analyse, "rb") as f:
            data = f.read()
        analyse(data)
        listenable(args.analyse, data)
        return
    try:
        if args.dump:
            dump(args.port or pick_port())
            return
        capture(args.port or pick_port())
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
