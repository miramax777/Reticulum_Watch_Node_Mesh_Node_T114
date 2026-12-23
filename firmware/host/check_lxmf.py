"""LXMF reception of the firmware against Python RNS (and Python LXMF if installed).

Argument: the host program rns_lxmf (host/rns_lxmf.cpp). The node is the public fixture
bytes(range(64)). Python makes the sender's announce and opportunistic LXMF packets
(host/lxmf_tools.py) and checks what the firmware code does with them:
1. a message from an announced sender: verified, stored, proved (the proof is checked);
2. the same packet again: duplicate, proved again;
3. a message with a forged signature: dropped, no proof;
4. a message from a sender that never announced: stored as unverified, proved;
5. a stamped message (5-element payload): verified with the 4-element hash;
6. a long message: stored whole in the inbox (ring log), only the console preview is cut.
If the LXMF package is importable, lxmf_tools.pack_message() must give the same bytes as
LXMF.LXMessage.pack() (Ed25519 signatures are deterministic).
"""
import os
import struct
import subprocess
import sys
import tempfile

import RNS


def fail(message):
    # os._exit: RNS threads must not keep a finished check alive (seen once in test-host.sh).
    print(message, file=sys.stderr, flush=True)
    os._exit(1)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import opportunistic_packet, pack_message  # noqa: E402

program = sys.argv[1]
VERIFIED, TRUNCATED, TITLE, UNKNOWN = 0x01, 0x02, 0x04, 0x08

with tempfile.TemporaryDirectory() as config:
    with open(os.path.join(config, "config"), "w") as f:
        f.write("[reticulum]\n  share_instance = No\n  enable_transport = No\n[logging]\n  loglevel = 2\n[interfaces]\n")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_ERROR)

    node = RNS.Identity(create_keys=False)
    assert node.load_private_key(bytes(range(64)))
    node_out = RNS.Destination(node, RNS.Destination.OUT, RNS.Destination.SINGLE, "lxmf", "delivery")

    mac = RNS.Identity()
    mac_in = RNS.Destination(mac, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    stranger = RNS.Identity()
    stranger_in = RNS.Destination(stranger, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")

    announce = mac_in.announce(app_data=b"Mac", send=False)
    announce.pack()

    t = 1795632000.25
    cases = []

    def add(name, source, content, **kw):
        packed, message_hash = pack_message(node_out.hash, source, content, timestamp=t, **kw)
        packet = opportunistic_packet(node_out, packed)
        packet.pack()
        cases.append((name, packet, message_hash, source))
        return packed

    hello = add("verified", mac_in, "Привет с Mac")
    # A sender retrying sends the same message in a new packet (new ephemeral key, other
    # packet hash); the very same packet would be dropped by Transport's duplicate filter.
    again = opportunistic_packet(node_out, hello)
    again.pack()
    cases.append(("duplicate", again, cases[0][2], mac_in))
    forged_packed, forged_hash = pack_message(node_out.hash, mac_in, "forged", timestamp=t)
    forged_packed = forged_packed[:32] + bytes(64) + forged_packed[96:]
    forged = opportunistic_packet(node_out, forged_packed)
    forged.pack()
    cases.append(("forged", forged, forged_hash, mac_in))
    add("unknown", stranger_in, "from a stranger")
    add("stamped", mac_in, "stamped", stamp=bytes(range(32)))
    add("long", mac_in, "x" * 250, title="t")

    lines = ["IN " + announce.raw.hex()] + ["IN " + p.raw.hex() for _, p, _, _ in cases]
    output = subprocess.run([program], input="\n".join(lines) + "\n", text=True,
                            capture_output=True, check=True).stdout.splitlines()

    # Group the output: the proof goes out inside the packet callback, so the OUT lines a
    # delivery caused come right before its LXMF line.
    results, pending = [], []
    for line in output:
        if line.startswith("OUT "):
            pending.append(bytes.fromhex(line[4:]))
        elif line.startswith("LXMF "):
            fields = dict(item.split("=", 1) for item in line.split()[2:])
            results.append({"hash": line.split()[1], **fields, "out": pending})
            pending = []
    names = [c[0] for c in cases]
    if len(results) != len(cases):
        fail(f"expected {len(cases)} LXMF deliveries, got {len(results)}:\n" + "\n".join(output))

    # A proof goes to the truncated hash of the proved packet and carries the node's
    # signature of the packet hash: 64 bytes (implicit proof) or hash + signature.
    def proof_ok(result, packet):
        for raw in result["out"]:
            proof = RNS.Packet(None, raw)
            if not proof.unpack() or proof.packet_type != RNS.Packet.PROOF:
                continue
            if proof.destination_hash != packet.packet_hash[:16]:
                continue
            signature = proof.data[-64:]
            if len(proof.data) == 96 and proof.data[:32] != packet.packet_hash:
                continue
            if len(proof.data) in (64, 96) and node.validate(signature, packet.packet_hash):
                return True
        return False

    def check(name, cond, detail=""):
        if not cond:
            fail(f"LXMF case {name!r} failed {detail}\n" + "\n".join(output))

    expected_record = lambda flags, content: struct.pack(">IB", int(t), flags).hex() + content.hex()
    for (name, packet, message_hash, source), r in zip(cases, results):
        check(name, r["parsed"] == "1", "(not parsed)")
        check(name, r["src"] == source.hash.hex(), "(source)")
        if name != "forged":
            check(name, r["hash"] == message_hash.hex(), "(message hash)")
    by = dict(zip(names, results))
    v = by["verified"]
    check("verified", v["known"] == "1" and v["verified"] == "1" and v["stored"] == "stored" and v["proved"] == "1")
    check("verified", v["record"] == expected_record(VERIFIED, "Привет с Mac".encode()), "(record)")
    check("verified", proof_ok(v, cases[0][1]), "(proof)")
    d = by["duplicate"]
    check("duplicate", d["stored"] == "duplicate" and d["proved"] == "1" and proof_ok(d, cases[1][1]))
    f = by["forged"]
    check("forged", f["known"] == "1" and f["verified"] == "0" and f["proved"] == "0" and not f["out"])
    u = by["unknown"]
    check("unknown", u["known"] == "0" and u["stored"] == "stored" and u["proved"] == "1")
    check("unknown", u["record"] == expected_record(UNKNOWN, b"from a stranger"), "(record)")
    s = by["stamped"]
    check("stamped", s["verified"] == "1" and s["stored"] == "stored")
    long_ = by["long"]
    check("long", long_["verified"] == "1" and long_["record"] == expected_record(VERIFIED | TRUNCATED | TITLE, b"x" * 187))
    check("long", long_["stored_size"] == "250" and long_["stored_flags"] == f"{VERIFIED | TITLE:02x}", "(stored whole)")
    check("verified", v["stored_size"] == str(len("Привет с Mac".encode())), "(stored size)")
    check("inbox", output[-1] == "INBOX 4", f"(last line {output[-1]!r})")
    print("OK: LXMF reception (verified, duplicate, forged, unknown source, stamped, long kept whole; proofs validated by RNS "
          f"{RNS.__version__})")

    try:
        import LXMF
    except ImportError:
        print("SKIP: LXMF package not installed, lxmf_tools.pack_message() not compared with LXMessage.pack()")
    else:
        message = LXMF.LXMessage(node_out, mac_in, "Привет с Mac", desired_method=LXMF.LXMessage.OPPORTUNISTIC)
        message.timestamp = t
        message.pack()
        assert message.packed == hello, "lxmf_tools.pack_message() differs from LXMessage.pack()"
        print(f"OK: lxmf_tools.pack_message() gives the bytes of LXMF {LXMF.__version__} LXMessage.pack()")

sys.stdout.flush()
os._exit(0)
