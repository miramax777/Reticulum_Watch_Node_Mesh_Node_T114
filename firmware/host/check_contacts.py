"""Contacts of the node across a restart (step 4 of the store, 11 Dec 2026).

    python3 host/check_contacts.py .build/host/rns_pipe_node

The node code (rns_pipe_node) keeps its ring log in a file (RETICULIM_RING), as the T114
keeps it in flash across a reboot. Two runs, each with a fresh Python RNS:
A. Python ("Mac Test") announces; the node's queued message reaches it and is proved:
   the node saves the contact with its name. A message from Python, checked by the node,
   leaves the contact unchanged (nothing written).
B. A new node process and a new Python, which does not announce: the node restores the
   contact, sends its queued message at once (no path request) and checks the signature
   of a message from Python (verified, not "sender never announced"). A message from a
   stranger (never announced, no contact) stays unverified and makes the node ask for the
   stranger's path, so its key comes in. A blocked sender gets complete silence: its
   message is dropped (not stored, no path request) without a proof, as a packet, as a
   link packet (the link is closed) and as a resource (no resource proof).
"""
import os
import subprocess
import sys
import tempfile
import time

import RNS
from RNS.vendor import umsgpack

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import opportunistic_packet, pack_message, unpack_message  # noqa: E402


def fail(message):
    print(message, file=sys.stderr, flush=True)
    os._exit(1)


def text(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def wait(condition, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if condition():
            return True
        time.sleep(0.05)
    return False


def phase(program, base, which):
    config = os.path.join(base, "rns-" + which)
    os.makedirs(config)
    log = os.path.join(base, f"node-{which}.log")
    os.environ["RETICULIM_RING"] = os.path.join(base, "ring.bin")
    spammer = RNS.Identity.from_file(os.path.join(base, "spammer.id"))
    spammer_hash = RNS.Destination.hash(spammer, "lxmf", "delivery")
    os.environ["RETICULIM_BLOCK"] = spammer_hash.hex()
    mac = RNS.Identity.from_file(os.path.join(base, "mac.id"))
    mac_hash = RNS.Destination.hash(mac, "lxmf", "delivery")
    node = RNS.Identity(create_keys=False)
    node.load_private_key(bytes(range(64)))
    node_hash = RNS.Destination.hash(node, "lxmf", "delivery")
    words = "First_message" if which == "A" else "Second_message"
    with open(os.path.join(config, "config"), "w") as f:
        f.write(f"""[reticulum]
  share_instance = No
  enable_transport = No
[logging]
  loglevel = 1
[interfaces]
  [[Node]]
    type = PipeInterface
    interface_enabled = True
    command = {program} {log} {mac_hash.hex()} {words}
    respawn_delay = 60
""")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_CRITICAL)
    if not wait(lambda: "READY" in text(log), 10):
        fail(f"{which}: node did not start\n" + text(log))
    got = []
    mac_in = RNS.Destination(mac, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")

    def on_packet(data, packet):
        packet.prove()
        got.append(unpack_message(mac_in.hash + data))

    mac_in.set_packet_callback(on_packet)
    # As LXMRouter: path responses carry the display name too.
    app_data = umsgpack.packb([b"Mac Test", None, [], None])
    mac_in.set_default_app_data(app_data)
    if which == "A":
        mac_in.announce(app_data=app_data, send=False).send()
    if not wait(lambda: got, 20):
        fail(f"{which}: the node's message did not arrive\n" + text(log))
    if got[0]["content"] != words.encode():
        fail(f"{which}: wrong message {got[0]}")
    if not wait(lambda: "NOTE OUT delivered" in text(log), 10):
        fail(f"{which}: no delivery on the node\n" + text(log))
    # A message from Python to the node (it needs the node's identity: path request).
    RNS.Transport.request_path(node_hash)
    if not wait(lambda: RNS.Identity.recall(node_hash) is not None, 10):
        fail(f"{which}: no path response from the node\n" + text(log))
    out = RNS.Destination(node, RNS.Destination.OUT, RNS.Destination.SINGLE, "lxmf", "delivery")
    packed, message_hash = pack_message(node_hash, mac_in, f"Hello_{which}")
    packet = opportunistic_packet(out, packed)
    packet.send()
    if not wait(lambda: f"id={message_hash[:16].hex()}" in text(log), 10):
        fail(f"{which}: the node did not get Python's message\n" + text(log))
    if which == "B":
        stranger = RNS.Identity()
        stranger_in = RNS.Destination(stranger, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
        packed, _ = pack_message(node_hash, stranger_in, "Hello_from_a_stranger")
        opportunistic_packet(out, packed).send()
        asked = f"sender {stranger_in.hash.hex()} not known yet: path requested (try 1)"
        if not wait(lambda: asked in text(log), 10):
            fail(f"{which}: no path request for the unknown sender\n" + text(log))
        known = f"sender {stranger_in.hash.hex()}: key known now"
        # 90 s: RNS 1.6.1 answers the path request only after it has made the stranger's
        # first announce stamp in the background (once took over 20 s, see check_link.py).
        if not wait(lambda: known in text(log), 90):
            fail(f"{which}: the unknown sender's key did not come in\n" + text(log))
        spam_in = RNS.Destination(spammer, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
        packed, _ = pack_message(node_hash, spam_in, "Buy_now")
        receipt = opportunistic_packet(out, packed).send()
        if not wait(lambda: "sender BLOCKED: dropped, no proof" in text(log), 10):
            fail(f"{which}: the blocked sender's message was not dropped\n" + text(log))
        time.sleep(4)
        if receipt.status == RNS.PacketReceipt.DELIVERED:
            fail(f"{which}: the blocked sender got a proof for its packet")
        # over a link: one packet, then a resource
        link = RNS.Link(out)
        if not wait(lambda: link.status == RNS.Link.ACTIVE, 10):
            fail(f"{which}: no link for the blocked test")
        packed, _ = pack_message(node_hash, spam_in, "Buy_now_over_a_link")
        link_receipt = RNS.Packet(link, packed).send()
        if not wait(lambda: link.status == RNS.Link.CLOSED, 10):
            fail(f"{which}: the node did not close the blocked sender's link\n" + text(log))
        if link_receipt and link_receipt.status == RNS.PacketReceipt.DELIVERED:
            fail(f"{which}: the blocked sender got a link proof")
        link2 = RNS.Link(out)
        if not wait(lambda: link2.status == RNS.Link.ACTIVE, 10):
            fail(f"{which}: no second link for the blocked test")
        packed, _ = pack_message(node_hash, spam_in, "z" * 700)
        done = []
        RNS.Resource(packed, link2, callback=lambda r: done.append(r.status), auto_compress=False)
        if not wait(lambda: link2.status == RNS.Link.CLOSED, 20):
            fail(f"{which}: the node did not close the link of the blocked resource\n" + text(log))
        time.sleep(1)
        if done and done[0] == RNS.Resource.COMPLETE:
            fail(f"{which}: the blocked sender's resource was proved")
        if text(log).count("sender BLOCKED: dropped, no proof, link closed") != 2:
            fail(f"{which}: expected two blocked link messages\n" + text(log))
        if "Buy_now" in text(log) or "zzzz" in text(log) or f"sender {spam_in.hash.hex()} not known" in text(log):
            fail(f"{which}: a blocked message was stored or caused a path request\n" + text(log))
    return text(log), mac_hash.hex(), message_hash[:16].hex()


def main():
    if len(sys.argv) > 3 and sys.argv[1] == "--phase":
        log, mac, message = phase(os.path.abspath(sys.argv[3]), sys.argv[2], sys.argv[4])
        print(f"MAC {mac}\nMSG {message}\n" + log)
        sys.stdout.flush()
        os._exit(0)
    program = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory() as base:
        RNS.Identity().to_file(os.path.join(base, "mac.id"))
        RNS.Identity().to_file(os.path.join(base, "spammer.id"))
        runs = {}
        for which in ("A", "B"):
            run = subprocess.run([sys.executable, os.path.abspath(__file__), "--phase", base, program, which],
                                 capture_output=True, text=True, timeout=240)
            if run.returncode:
                fail(f"phase {which} failed:\n{run.stdout}\n{run.stderr}")
            runs[which] = run.stdout
    a, b = runs["A"], runs["B"]
    mac = a.split("\n", 1)[0].split()[1]
    msg_a, msg_b = a.split("\n")[1].split()[1], b.split("\n")[1].split()[1]
    if f"CONTACT {mac} saved name=Mac Test" not in a or "CONTACTS restored 0" not in a:
        fail("A: the proved recipient was not saved as a contact\n" + a)
    if f"CONTACT {mac} unchanged" not in a or f"id={msg_a} via=packet verified" not in a:
        fail("A: the checked message did not leave the contact unchanged\n" + a)
    print("OK: contact saved after the recipient's proof (with its name); a checked message from it writes nothing")
    if "CONTACTS restored 1" not in b:
        fail("B: the contact was not restored at start\n" + b)
    if "no identity for" in b or "try 1" not in b:
        fail("B: the node waited for the recipient's identity\n" + b)
    if f"id={msg_b} via=packet verified" not in b:
        fail("B: the message from the restored contact was not verified\n" + b)
    if "Hello_from_a_stranger" not in b or "unverified" not in b:
        fail("B: the stranger's message was not stored unverified\n" + b)
    print("OK: after a restart the contact is restored: the queued message goes out at once (no path request), "
          "and the contact's message is verified without its announce; an unknown sender gets a path request and its key comes in; "
          "a blocked sender gets no proof and no answer (packet, link packet, resource)")
    sys.stdout.flush()
    os._exit(0)


if __name__ == "__main__":
    main()
