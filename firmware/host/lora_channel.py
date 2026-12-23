"""A LoRa channel in real time between Python RNS and the node code (11 Dec 2026).

    PipeInterface command:  python3 host/lora_channel.py [options] -- .build/host/rns_pipe_node <log> ...

Python RNS talks HDLC on our stdin/stdout (the "mac" side: A7BB); the node program runs as
our child with HDLC on its stdin/stdout. Every packet takes its LoRa time on air (SF7,
125 kHz, CR 4/5, as t114/radio.h; RNode split above 254 bytes: two frames). Half duplex:
a packet is lost for a station that transmits while it is on air. Both sides listen
before talk (RNode CSMA, the node's wait in radio.cpp), so collisions need two starts at
nearly the same moment.
--st-limit P: the mac side keeps an RNode short-term airtime limit of P percent over 15 s,
as airtime_limit_short in an RNodeInterface config: packets wait in its queue while the
limit is reached (RNode firmware airtime lock).
--log FILE: one line per packet: time, side, bytes, time on air, lost or delivered.
--node-delay S: the node program starts only after S seconds; until then packets for it
are lost, as for a node that is switched off.
"""
import argparse
import math
import queue
import subprocess
import sys
import threading
import time

FLAG, ESC, MASK = 0x7E, 0x7D, 0x20


def hdlc(data):
    out = bytearray([FLAG])
    for b in data:
        if b in (FLAG, ESC):
            out += bytes([ESC, b ^ MASK])
        else:
            out.append(b)
    out.append(FLAG)
    return bytes(out)


class Deframer:
    def __init__(self):
        self.frame, self.inside, self.escape = bytearray(), False, False

    def feed(self, data):
        frames = []
        for b in data:
            if self.inside and b == FLAG:
                self.inside = False
                if self.frame:
                    frames.append(bytes(self.frame))
            elif b == FLAG:
                self.inside, self.frame = True, bytearray()
            elif self.inside:
                if b == ESC:
                    self.escape = True
                    continue
                if self.escape:
                    b ^= MASK
                    self.escape = False
                self.frame.append(b)
        return frames


def frame_airtime(length, sf=7, bw=125000, preamble=24):
    """SX126x time on air in seconds, explicit header, CRC on, CR 4/5 (t114/rnode_frame.cpp)."""
    symbol = (1 << sf) / bw
    payload = 8 + max(math.ceil((8 * length - 4 * sf + 28 + 16) / (4 * sf)) * 5, 0)
    return (preamble + 4.25 + payload) * symbol


def packet_airtime(length):
    frames = [length + 1] if length <= 254 else [255, length - 254 + 1]
    return sum(frame_airtime(n) for n in frames)


class Station:
    # deliver: hands a packet this station sent to the receiving side
    def __init__(self, name, deliver, st_limit=None):
        self.name, self.deliver, self.st_limit = name, deliver, st_limit
        self.queue = queue.Queue()
        self.on_air = []  # (start, end) of own transmissions
        self.other = None


lock = threading.Lock()
log_file = None
t0 = time.time()


def note(text):
    if log_file:
        log_file.write(f"{time.time() - t0:8.3f} {text}\n")
        log_file.flush()


def used(station, now, window=15.0):
    return sum(max(0.0, min(end, now) - max(start, now - window)) for start, end in station.on_air)


def transmitter(station):
    while True:
        packet = station.queue.get()
        air = packet_airtime(len(packet))
        if station.st_limit:
            budget = station.st_limit / 100.0 * 15.0
            waited = time.time()
            while used(station, time.time()) >= budget:
                time.sleep(0.02)
            if time.time() - waited > 0.05:
                note(f"{station.name} airtime lock held {len(packet)} B for {time.time() - waited:.1f} s")
        while True:  # listen before talk: wait while the other one is on air
            with lock:
                now = time.time()
                busy = [end for start, end in station.other.on_air if start <= now < end]
                if not busy:
                    start = now
                    station.on_air.append((start, start + air))
                    station.on_air = [i for i in station.on_air if i[1] > now - 60]
                    break
            time.sleep(max(0.005, max(busy) - now))
        time.sleep(air)
        with lock:
            clash = any(s < start + air and e > start for s, e in station.other.on_air)
        if clash:
            note(f"{station.name} -> LOST {len(packet)} B ({air * 1000:.0f} ms, other side on air)")
        else:
            note(f"{station.name} -> {len(packet)} B ({air * 1000:.0f} ms)")
            station.deliver(packet)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--st-limit", type=float, default=None)
    parser.add_argument("--log")
    parser.add_argument("--node-delay", type=float, default=0.0)
    parser.add_argument("node", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    global log_file
    if args.log:
        log_file = open(args.log, "w")
    command = args.node[1:] if args.node and args.node[0] == "--" else args.node
    node = None
    out = sys.stdout.buffer

    def to_mac(packet):
        out.write(hdlc(packet))
        out.flush()

    def to_node(packet):
        if node is None:
            note(f"node is off, {len(packet)} B lost")
            return
        node.stdin.write(hdlc(packet))
        node.stdin.flush()

    mac = Station("mac", to_node, args.st_limit)  # A7BB: what it sends reaches the node
    tnode = Station("node", to_mac)                # the T114: what it sends reaches the mac
    mac.other, tnode.other = tnode, mac
    for s in (mac, tnode):
        threading.Thread(target=transmitter, args=(s,), daemon=True).start()

    def read_node():
        nonlocal node
        time.sleep(args.node_delay)
        node = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        note("node started")
        d = Deframer()
        while True:
            data = node.stdout.read1(4096) if hasattr(node.stdout, "read1") else node.stdout.read(1)
            if not data:
                break
            for f in d.feed(data):
                tnode.queue.put(f)

    threading.Thread(target=read_node, daemon=True).start()
    d = Deframer()
    while True:
        data = sys.stdin.buffer.read1(4096)
        if not data:
            break
        for f in d.feed(data):
            mac.queue.put(f)
    if node:
        node.terminate()


if __name__ == "__main__":
    main()
