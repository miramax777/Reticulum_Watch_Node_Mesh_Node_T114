"""LXMF sending of the firmware against Python RNS (and Python LXMF if installed).

Argument: the host program rns_send (host/rns_send.cpp), driven line by line. The node is
the public fixture bytes(range(64)); Python plays the recipient ("Mac"):
1. without the clock nothing is sent;
2. with it the queued message goes out as one encrypted packet: Python decrypts it as the
   recipient, checks the node's signature, the text and the timestamp (and LXMF's own
   unpack_from_bytes when installed);
3. without a proof the sender retries: the new packet carries the same message (same hash);
   after the second unproven try it requests the recipient's path again, then tries again;
4. Python's proof of the third packet marks the queue record delivered;
5. a recipient without a known identity gets a path request instead of a message;
6. a position record (SENDLOC) goes out with Sideband telemetry in FIELD_TELEMETRY: the
   values are checked by hand, and by Sideband's own Telemeter when SIDEBAND_SRC names
   Sideband's sbapp directory.
"""
import os
import struct
import subprocess
import sys
import tempfile
import time

import RNS
from RNS.vendor import umsgpack


def fail(message):
    # os._exit: RNS threads must not keep a finished check alive.
    print(message, file=sys.stderr, flush=True)
    os._exit(1)


sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import unpack_message, verify  # noqa: E402

program = sys.argv[1]
log = []


class Harness:
    def __init__(self):
        self.p = subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.read()

    def read(self):
        lines = []
        while True:
            line = self.p.stdout.readline()
            if not line:
                fail("harness ended:\n" + "\n".join(log))
            line = line.rstrip("\n")
            log.append(line)
            if line == "READY":
                return lines
            lines.append(line)

    def cmd(self, text):
        log.append("> " + text[:120])
        self.p.stdin.write(text + "\n")
        self.p.stdin.flush()
        return self.read()


def outs(lines):
    return [bytes.fromhex(l[4:]) for l in lines if l.startswith("OUT ")]


def notes(lines):
    return [l[5:] for l in lines if l.startswith("NOTE ")]


def check(cond, what):
    if not cond:
        fail(f"send check failed: {what}\n" + "\n".join(log))


with tempfile.TemporaryDirectory() as config:
    with open(os.path.join(config, "config"), "w") as f:
        f.write("[reticulum]\n  share_instance = No\n  enable_transport = No\n[logging]\n  loglevel = 2\n[interfaces]\n")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_ERROR)

    node = RNS.Identity(create_keys=False)
    assert node.load_private_key(bytes(range(64)))
    node_hash = RNS.Destination.hash(node, "lxmf", "delivery")
    # Python must know the node's identity to check its signature (as after its announce).
    RNS.Identity.remember(RNS.Identity.get_random_hash(), node_hash, node.get_public_key(), None)

    mac = RNS.Identity()
    mac_in = RNS.Destination(mac, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    announce = mac_in.announce(app_data=b"Mac", send=False)
    announce.pack()

    h = Harness()
    h.cmd("IN " + announce.raw.hex())
    text = "Привет с ноды"
    msg_id = "a1" * 16
    check(h.cmd(f"PUT {msg_id} {mac_in.hash.hex()} {text.encode().hex()}") == ["PUT ACK STORED"], "PUT")

    # 1. no clock: nothing goes out
    lines = h.cmd("POLL 0 0")
    check(not outs(lines) and any("wait for the clock" in n for n in notes(lines)), "waits for the clock")

    def lxmf_packets(lines):
        found = []
        for raw in outs(lines):
            p = RNS.Packet(None, raw)
            if p.unpack() and p.packet_type == RNS.Packet.DATA and p.destination_hash == mac_in.hash:
                found.append(p)
        return found

    def open_message(p):
        plain = mac_in.decrypt(p.data)
        check(plain is not None, "recipient decrypts the packet")
        return mac_in.hash + plain

    # 2. first attempt
    before = time.time()
    lines = h.cmd("POLL 1000 1")
    first = lxmf_packets(lines)
    check(len(first) == 1 and any(n.startswith(f"sent id={msg_id}") for n in notes(lines)), "first attempt sent")
    packed = open_message(first[0])
    m = unpack_message(packed)
    check(m["source"] == node_hash and m["destination"] == mac_in.hash, "addresses")
    check(verify(m) is True, "node signature valid")
    check(m["content"] == text.encode() and m["title"] == b"" and m["fields"] == {}, "content")
    check(abs(m["timestamp"] - before) < 5, f"timestamp {m['timestamp']} vs {before}")
    check(any(m["hash"][:16].hex() in n for n in notes(lines)), "note shows the message hash")

    # 3. no proof: after the receipt timeout (1 s) the sender retries with the same message
    h.cmd("WAIT 2500")
    lines = h.cmd("POLL 5000 1")
    check(any("no proof" in n for n in notes(lines)) and not lxmf_packets(lines), "missing proof noticed")
    lines = h.cmd("POLL 5500 1")
    check(not lxmf_packets(lines), "waits for the retry time")
    lines = h.cmd("POLL 6100 1")
    second = lxmf_packets(lines)
    check(len(second) == 1, "retry sent")
    m2 = unpack_message(open_message(second[0]))
    check(m2["hash"] == m["hash"] and second[0].packet_hash != first[0].packet_hash, "retry: same message, new packet")

    # 3b. the second try unproven too: the path is requested again (as LXMRouter does),
    # then the third try goes out after the doubled wait
    def path_requests(lines, destination):
        found = []
        for raw in outs(lines):
            p = RNS.Packet(None, raw)
            if p.unpack() and p.destination_hash == RNS.Transport.path_request_destination.hash and \
                    p.data[:16] == destination:
                found.append(p)
        return found

    h.cmd("WAIT 2500")
    lines = h.cmd("POLL 8000 1")
    check(any("no proof" in n and "path requested again" in n for n in notes(lines)) and
          path_requests(lines, mac_in.hash) and not lxmf_packets(lines), "path request after the second unproven try")
    lines = h.cmd("POLL 10100 1")
    third = lxmf_packets(lines)
    check(len(third) == 1 and unpack_message(open_message(third[0]))["hash"] == m["hash"], "third try, same message")

    # 4. proof from the recipient marks the record delivered
    proof = RNS.Packet(third[0].generate_proof_destination(), mac.sign(third[0].packet_hash), RNS.Packet.PROOF)
    proof.pack()
    h.cmd("IN " + proof.raw.hex())
    lines = h.cmd("POLL 10200 1")
    check(any(n.startswith(f"delivered id={msg_id}") and "try 3" in n for n in notes(lines)), "delivered on proof")
    check(h.cmd(f"GET {msg_id}") == ["STATE delivered"], "record marked delivered")
    lines = h.cmd("POLL 13000 1")
    check(not lxmf_packets(lines), "nothing more for a delivered record")

    # 5. unknown recipient: a path request, no message
    stranger = RNS.Destination.hash(RNS.Identity(), "lxmf", "delivery")
    check(h.cmd(f"PUT {'b2' * 16} {stranger.hex()} 6869") == ["PUT ACK STORED"], "PUT 2")
    lines = h.cmd("POLL 14000 1")
    check(any("path requested" in n for n in notes(lines)) and outs(lines), "path request")
    check(h.cmd(f"GET {'b2' * 16}") == ["STATE queued"], "still queued")

    # 6. a position (SENDLOC): Position record (telemetry.h, little-endian) + text; it goes
    # out as Sideband telemetry in FIELD_TELEMETRY, the text as the content
    def position(lat, lon, alt_cm, speed, course, accuracy, fix_utc, now, battery):
        return struct.pack("<iiiIiHIIb", lat, lon, alt_cm, speed, course, accuracy, fix_utc, now, battery)

    fix_utc = int(time.time()) - 3
    located = []
    for n, (pos_text, battery) in enumerate((("Я здесь", 87), ("", -1))):
        loc_id = f"c{n}" * 16
        body = position(48768724, -9192387, 36030, 1852, 12345, 600, fix_utc, fix_utc + 2, battery) + pos_text.encode()
        check(h.cmd(f"PUTLOC {loc_id} {mac_in.hash.hex()} {body.hex()}") == ["PUT ACK STORED"], "PUTLOC")
        lines = h.cmd(f"POLL {20000 + 1000 * n} 1")
        sent = lxmf_packets(lines)
        check(len(sent) == 1 and any("with position" in n for n in notes(lines)), "position message sent")
        packed_loc = open_message(sent[0])
        lm = unpack_message(packed_loc)
        check(verify(lm) is True, "position message: node signature valid")
        check(lm["content"] == pos_text.encode() and set(lm["fields"]) == {0x02}, "position message: text and fields")
        raw = lm["fields"][0x02]
        check(isinstance(raw, bytes) and umsgpack.packb(umsgpack.unpackb(raw)) == raw, "telemetry is canonical msgpack")
        t = umsgpack.unpackb(raw)
        loc = t[0x02]
        values = [struct.unpack(f, b)[0] for f, b in zip(("!i", "!i", "!i", "!I", "!i", "!H"), loc[:6])]
        check(t[0x01] == fix_utc + 2 and values == [48768724, -9192387, 36030, 1852, 12345, 600] and loc[6] == fix_utc,
              f"telemetry values {t}")
        check((0x04 in t) == (battery >= 0) and (battery < 0 or t[0x04] == [87, False, None]), "battery")
        located.append((packed_loc, lm, raw, sent[0], loc_id))
    # the recipient proves the first one: delivered as any message
    proof = RNS.Packet(located[0][3].generate_proof_destination(), mac.sign(located[0][3].packet_hash), RNS.Packet.PROOF)
    proof.pack()
    h.cmd("IN " + proof.raw.hex())
    lines = h.cmd("POLL 23000 1")
    check(h.cmd(f"GET {located[0][4]}") == ["STATE delivered"], "position message delivered")
    # an unreadable position (latitude 91 degrees) is not sent
    bad = position(91000000, 0, 0, 0, 0, 0, fix_utc, fix_utc, -1)
    check(h.cmd(f"PUTLOC {'d0' * 16} {mac_in.hash.hex()} {bad.hex()}") == ["PUT ACK STORED"], "PUTLOC bad")
    lines = h.cmd("POLL 24000 1")
    check(any("unreadable" in n for n in notes(lines)), "unreadable position noticed")

    # 7. a telemetry record (kind 2, 15 Dec 2026): telemetry made at SENDLOC time goes into
    # FIELD_TELEMETRY byte for byte, the rest of the record is the text
    blob = umsgpack.packb({0x01: fix_utc, 0x02: [struct.pack("!i", 39478000), struct.pack("!i", -328000),
                                                  struct.pack("!i", 0), struct.pack("!I", 0), struct.pack("!i", 0),
                                                  struct.pack("!H", 11100), fix_utc], 0x0F: "статус"})
    tel_id = "e0" * 16
    body = bytes([len(blob)]) + blob + "тут".encode()
    check(h.cmd(f"PUTTEL {tel_id} {mac_in.hash.hex()} {body.hex()}") == ["PUT ACK STORED"], "PUTTEL")
    lines = h.cmd("POLL 25000 1")
    sent = lxmf_packets(lines)
    check(len(sent) == 1 and any("with position" in n for n in notes(lines)), "telemetry message sent")
    tm = unpack_message(open_message(sent[0]))
    check(verify(tm) is True and tm["content"] == "тут".encode() and tm["fields"] == {0x02: blob},
          "telemetry message: text and the telemetry as queued")
    bad = bytes([200]) + b"x"
    check(h.cmd(f"PUTTEL {'e1' * 16} {mac_in.hash.hex()} {bad.hex()}") == ["PUT ACK STORED"], "PUTTEL bad")
    lines = h.cmd("POLL 26000 1")
    check(any("telemetry in the queue record is unreadable" in n for n in notes(lines)), "bad telemetry record noticed")

    # 8. a fields record (kind 3, 20 Dec 2026, ASKLOC): the fields map as queued, no text
    request = umsgpack.packb({0x09: [{0x01: [1797178090, False]}]})
    check(h.cmd(f"PUTFIELDS {'e2' * 16} {mac_in.hash.hex()} {request.hex()}") == ["PUT ACK STORED"], "PUTFIELDS")
    lines = h.cmd("POLL 27000 1")
    sent = lxmf_packets(lines)
    check(len(sent) == 1 and any("a telemetry request" in n for n in notes(lines)), "telemetry request sent")
    rm = unpack_message(open_message(sent[0]))
    check(verify(rm) is True and rm["content"] == b"" and rm["fields"] == {0x09: [{0x01: [1797178090, False]}]},
          "telemetry request: no text, the request as queued")
    # 8b. no answer: the request is tried RequestTries (3) times, then given up and cancelled
    request_id = "e2" * 16
    tries = 1
    for t in (30000, 34000, 40000, 48000):
        h.cmd("WAIT 2500")
        lines = h.cmd(f"POLL {t} 1")
        for later in (t + 1100, t + 2100, t + 4100):
            lines += h.cmd(f"POLL {later} 1")
        tries += sum(1 for n in notes(lines) if n.startswith(f"sent id={request_id}"))
        if any(f"id={request_id}" in n and "given up" in n for n in notes(lines)):
            break
    check(tries == 3 and any("given up, cancelled in the queue" in n for n in notes(lines)),
          f"telemetry request given up after 3 tries (sent {tries})")
    check(h.cmd(f"GET {request_id}") == ["STATE cancelled"], "the request is cancelled in the queue")

    # 8. the GPS beacon (16 Dec 2026): one telemetry for several recipients, one message
    # after the other: the next only after the previous one's proof (or its timeout) and a
    # 1 s gap; no text, no repeats; a recipient without a known identity gets a path request
    bob = RNS.Identity()
    bob_in = RNS.Destination(bob, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    bob_announce = bob_in.announce(app_data=b"Bob", send=False)
    bob_announce.pack()
    h.cmd("IN " + bob_announce.raw.hex())
    nobody = RNS.Destination.hash(RNS.Identity(), "lxmf", "delivery")
    beacon_blob = umsgpack.packb({0x01: fix_utc, 0x02: [struct.pack("!i", 39478000), struct.pack("!i", -328000),
                                                         struct.pack("!i", 3600), struct.pack("!I", 0), struct.pack("!i", 0),
                                                         struct.pack("!H", 11100), fix_utc]})

    def packets_to(lines, dest):
        found = []
        for raw in outs(lines):
            p = RNS.Packet(None, raw)
            if p.unpack() and p.packet_type == RNS.Packet.DATA and p.destination_hash == dest.hash:
                found.append(p)
        return found

    def open_for(dest, p):
        plain = dest.decrypt(p.data)
        check(plain is not None, "beacon recipient decrypts")
        return unpack_message(dest.hash + plain)

    recipients = ",".join(x.hex() for x in (mac_in.hash, bob_in.hash, nobody))
    check(h.cmd(f"BEACON {beacon_blob.hex()} {recipients}") == ["BEACON started 3"], "beacon pulse started")
    lines = h.cmd("BPOLL 40000 1")
    to_mac = packets_to(lines, mac_in)
    check(len(to_mac) == 1 and not packets_to(lines, bob_in) and any("beacon sent to" in n for n in notes(lines)),
          "beacon: the first recipient only")
    bm = open_for(mac_in, to_mac[0])
    check(verify(bm) is True and bm["content"] == b"" and bm["fields"] == {0x02: beacon_blob},
          "beacon message: no text, the telemetry as given")
    lines = h.cmd("BPOLL 41500 1")
    check(not outs(lines), "beacon: nothing while the proof may come")
    proof = RNS.Packet(to_mac[0].generate_proof_destination(), mac.sign(to_mac[0].packet_hash), RNS.Packet.PROOF)
    proof.pack()
    h.cmd("IN " + proof.raw.hex())
    lines = h.cmd("BPOLL 42000 1")
    check(any("beacon proved by" in n for n in notes(lines)) and not outs(lines), "beacon: proof, then the gap")
    lines = h.cmd("BPOLL 43100 1")
    to_bob = packets_to(lines, bob_in)
    check(len(to_bob) == 1, "beacon: the second recipient after the gap")
    bb = open_for(bob_in, to_bob[0])
    check(bb["fields"] == {0x02: beacon_blob} and bb["timestamp"] == bm["timestamp"], "beacon: same telemetry and time")
    h.cmd("WAIT 2500")
    lines = h.cmd("BPOLL 46000 1")
    check(any("no proof from" in n and "not repeated" in n for n in notes(lines)) and not packets_to(lines, bob_in),
          "beacon: a missing proof is not repeated")
    lines = h.cmd("BPOLL 47100 1")
    check(path_requests(lines, nobody) and any("no identity" in n for n in notes(lines)), "beacon: unknown recipient")
    lines = h.cmd("BPOLL 48200 1")
    check(not outs(lines), "beacon: pulse done, nothing more")
    # a newer pulse replaces one still going
    check(h.cmd(f"BEACON {beacon_blob.hex()} {mac_in.hash.hex()},{bob_in.hash.hex()}") == ["BEACON started 2"], "pulse 2")
    lines = h.cmd("BPOLL 50000 1")
    check(len(packets_to(lines, mac_in)) == 1, "pulse 2: first sent")
    newer = beacon_blob[:-1] + bytes([beacon_blob[-1] ^ 1])
    lines = h.cmd(f"BEACON {newer.hex()} {bob_in.hash.hex()}")
    check(any("replaced by a newer one" in n for n in notes(lines)), "pulse 3 replaces pulse 2")
    lines = h.cmd("BPOLL 50500 1")
    sent = packets_to(lines, bob_in)
    check(len(sent) == 1 and open_for(bob_in, sent[0])["fields"] == {0x02: newer}, "pulse 3 goes out at once")
    print("OK: GPS beacon (one telemetry for several recipients, paced by proofs, no text, no repeats, "
          "path request for an unknown recipient, a newer pulse replaces the old one)")

    sideband = os.environ.get("SIDEBAND_SRC")  # Sideband's sbapp directory (sideband/sense.py)
    if sideband and os.path.isfile(os.path.join(sideband, "sideband", "sense.py")):
        sys.path.insert(0, sideband)
        from sideband.sense import Telemeter
        for packed_loc, lm, raw, _, _ in located:
            values = Telemeter.from_packed(raw).read_all()
            check(values["location"]["latitude"] == 48.768724 and values["location"]["longitude"] == -9.192387 and
                  values["location"]["altitude"] == 360.3 and values["location"]["speed"] == 18.52 and
                  values["location"]["bearing"] == 123.45 and values["location"]["accuracy"] == 6.0 and
                  values["time"]["utc"] == fix_utc + 2, f"Sideband reads {values}")
        print("OK: Sideband's Telemeter.from_packed() reads the node's position (lat, lon, altitude, speed, "
              "bearing, accuracy, time, battery)")
    else:
        print("SKIP: SIDEBAND_SRC not set, the position not read by Sideband's own Telemeter")

    try:
        import LXMF
    except ImportError:
        print("SKIP: LXMF package not installed, the node's message not unpacked by LXMF itself")
    else:
        lx = LXMF.LXMessage.unpack_from_bytes(packed)
        check(lx.signature_validated and lx.content == text.encode() and lx.hash == m["hash"], "LXMF unpack_from_bytes")
        for packed_loc, lm, raw, _, _ in located:
            lx = LXMF.LXMessage.unpack_from_bytes(packed_loc)
            check(lx.signature_validated and lx.fields == {LXMF.FIELD_TELEMETRY: raw} and lx.hash == lm["hash"],
                  "LXMF unpack_from_bytes of the position message")
        print(f"OK: LXMF {LXMF.__version__} unpack_from_bytes() accepts the node's messages, also with the position "
              "(signature validated)")

    h.p.stdin.close()
    h.p.wait(timeout=10)
    print(f"OK: LXMF sending (clock wait, encrypted message checked by RNS {RNS.__version__}, retry with the same "
          "message, path requested again after two unproven tries, delivery on proof, path request for an "
          "unknown recipient, position as Sideband telemetry)")

sys.stdout.flush()
os._exit(0)
