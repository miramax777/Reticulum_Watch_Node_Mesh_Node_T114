"""Announce interoperability between the firmware's microReticulum setup and Python RNS.

Argument: the host program rns_announce (host/rns_announce.cpp).
1. The node's announce (emit) must pass Python's signature check, carry the node's
   lxmf.delivery hash and exactly the app data Python LXMF would read the name from.
2. Announces made by Python (LXMF 1.3.1 style with a ratchet, a legacy plain-text name,
   a NomadNet node) must reach the firmware's announce handler with the right aspect and
   name (receive).
"""
import os
import subprocess
import sys
import tempfile

import RNS
from RNS.vendor import umsgpack


def fail(message):
    # os._exit: RNS threads must not keep a finished check alive (seen once in test-host.sh).
    print(message, file=sys.stderr, flush=True)
    os._exit(1)


program = sys.argv[1]
expected_name = "Reticulim T114"

# 1. Node -> Python
node = RNS.Identity(create_keys=False)
assert node.load_private_key(bytes(range(64)))
delivery = RNS.Destination.hash(node, "lxmf", "delivery")
raw = bytes.fromhex(subprocess.check_output([program, "emit"], text=True).strip().splitlines()[-1])
packet = RNS.Packet(None, raw)
assert packet.unpack(), "announce does not unpack"
assert packet.packet_type == RNS.Packet.ANNOUNCE
assert packet.destination_hash == delivery, packet.destination_hash.hex()
assert RNS.Identity.validate_announce(packet, only_validate_signature=True), "signature rejected"
keysize, namelen, siglen = RNS.Identity.KEYSIZE // 8, RNS.Identity.NAME_HASH_LENGTH // 8, RNS.Identity.SIGLENGTH // 8
assert packet.context_flag != RNS.Packet.FLAG_SET  # no ratchet
assert packet.data[:keysize] == node.get_public_key()
app_data = packet.data[keysize + namelen + 10 + siglen:]
assert app_data == umsgpack.packb([expected_name.encode(), None, [], None]), app_data.hex()
print(f"OK: RNS {RNS.__version__} accepts the node announce ({delivery.hex()}, name {expected_name!r}, {len(raw)} bytes)")

# 2. Python -> node
with tempfile.TemporaryDirectory() as config:
    with open(os.path.join(config, "config"), "w") as f:
        f.write("[reticulum]\n  share_instance = No\n  enable_transport = No\n[logging]\n  loglevel = 2\n[interfaces]\n")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_ERROR)
    anna = RNS.Identity()
    anna_dest = RNS.Destination(anna, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    anna_dest.enable_ratchets(os.path.join(config, "ratchets"))
    old = RNS.Identity()
    old_dest = RNS.Destination(old, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    nomad = RNS.Identity()
    nomad_dest = RNS.Destination(nomad, RNS.Destination.IN, RNS.Destination.SINGLE, "nomadnetwork", "node")
    announces = [
        (anna_dest, umsgpack.packb(["Анна".encode(), None, [0x00], None]), "lxmf.delivery", "Анна"),
        (old_dest, b"Old node", "lxmf.delivery", "Old node"),
        (nomad_dest, b"Node X", "nomadnetwork.node", "-"),
    ]
    lines = []
    for destination, data, _, _ in announces:
        announce = destination.announce(app_data=data, send=False)
        announce.pack()
        lines.append(announce.raw.hex())
    assert RNS.Packet(None, bytes.fromhex(lines[0])).unpack()
    output = subprocess.run([program, "receive"], input="\n".join(lines) + "\n", text=True,
                            capture_output=True, check=True).stdout
    heard = [line.split(" ", 3) for line in output.splitlines() if line.startswith("HEARD ")]
    want = [["HEARD", d.hash.hex(), aspect, name] for d, _, aspect, name in announces]
    if heard != want:
        fail(f"announce handler mismatch:\n  got  {heard}\n  want {want}\n{output}")

    # 3. A path request for the node's lxmf.delivery (as Transport.request_path sends it
    # without transport) is answered with a path response announce that keeps the name.
    request_destination = RNS.Destination(None, RNS.Destination.OUT, RNS.Destination.PLAIN,
                                          "rnstransport", "path", "request")
    request = RNS.Packet(request_destination, delivery + RNS.Identity.get_random_hash(), RNS.Packet.DATA,
                         transport_type=RNS.Transport.BROADCAST, header_type=RNS.Packet.HEADER_1)
    request.pack()
    output = subprocess.run([program, "path"], input=request.raw.hex() + "\n", text=True,
                            capture_output=True, check=True).stdout
    responses = []
    for line in output.splitlines():
        if line.startswith("OUT "):
            p = RNS.Packet(None, bytes.fromhex(line[4:]))
            if p.unpack() and p.packet_type == RNS.Packet.ANNOUNCE and p.destination_hash == delivery:
                responses.append(p)
    if len(responses) != 1 or responses[0].context != RNS.Packet.PATH_RESPONSE:
        fail(f"no path response for the node:\n{output}")
    response = responses[0]
    if not RNS.Identity.validate_announce(response, only_validate_signature=True):
        fail("path response signature rejected")
    app = response.data[keysize + namelen + 10 + siglen:]
    if app != umsgpack.packb([expected_name.encode(), None, [], None]):
        fail(f"path response app data {app.hex()}")
    print("OK: the node answers a path request with a signed path response that keeps its name")
    print("OK: the firmware's announce handler reads Python announces (LXMF 1.3.1 with ratchet, legacy name, NomadNet)")

sys.stdout.flush()
os._exit(0)
