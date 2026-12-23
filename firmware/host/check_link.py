"""The firmware's LXMF service against Python RNS over a real interface (step 3c).

Argument: host/rns_pipe_node, run by a Python RNS PipeInterface, so Python and the node
code exchange whole Reticulum traffic: announces, path requests, links, resources, proofs.
1. A path request to the node is answered; the path response carries the node's name.
2. A message queued on the node reaches Python's lxmf.delivery and is verified; Python's
   proof marks it delivered on the node.
3. DIRECT as LXMF does it: a link to the node, the message as one link packet, proved.
4. A longer message as an (uncompressed) link resource: stored whole (ring log inbox).
5. A compressed resource and one above 4 KB are refused, the link is closed.
6. With the LXMF package installed: a real LXMRouter delivers DIRECT to the node and
   receives a message from the node.
"""
import os
import sys
import tempfile
import time

import RNS
from RNS.vendor import umsgpack


def fail(message):
    print(message, file=sys.stderr, flush=True)
    os._exit(1)


sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import pack_message, unpack_message, verify  # noqa: E402

program = os.path.abspath(sys.argv[1])


def wait(condition, seconds, what):
    end = time.time() + seconds
    while time.time() < end:
        if condition():
            return
        time.sleep(0.05)
    fail(f"timeout: {what}\n--- node log ---\n" + node_log())


def node_log():
    try:
        with open(log_path) as f:
            return f.read()
    except OSError:
        return ""


def logged(text):
    return text in node_log()


with tempfile.TemporaryDirectory() as config:
    log_path = os.path.join(config, "node.log")
    node = RNS.Identity(create_keys=False)
    assert node.load_private_key(bytes(range(64)))
    node_hash = RNS.Destination.hash(node, "lxmf", "delivery")
    mac = RNS.Identity()
    mac_hash = RNS.Destination.hash(mac, "lxmf", "delivery")
    router_identity = RNS.Identity()
    router_hash = RNS.Destination.hash(router_identity, "lxmf", "delivery")
    # 21 Dec 2026: the node sends its test voice clip to the LXMRouter over a link (DIRECT)
    os.environ["RETICULIM_VOICE_TO"] = router_hash.hex()
    lost = bytes(range(0x40, 0x50))  # nobody announces it: the node waits for a path, then gives up
    os.environ["RETICULIM_VOICE_LOST"] = lost.hex()
    with open(os.path.join(config, "config"), "w") as f:
        f.write(f"""[reticulum]
  share_instance = No
  enable_transport = No
[logging]
  loglevel = 2
[interfaces]
  [[Node]]
    type = PipeInterface
    interface_enabled = True
    command = {program} {log_path} {mac_hash.hex()} Hello_from_the_node {router_hash.hex()} Hi_LXMRouter
    respawn_delay = 60
""")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_ERROR)
    wait(lambda: logged("READY "), 10, "node start")

    received = []
    mac_in = RNS.Destination(mac, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")

    def on_packet(data, packet):
        packet.prove()
        received.append(unpack_message(mac_in.hash + data))

    mac_in.set_packet_callback(on_packet)

    # 1. path request -> path response with the name
    RNS.Transport.request_path(node_hash)
    wait(lambda: RNS.Identity.recall(node_hash) is not None, 10, "path response from the node")
    app = RNS.Identity.recall_app_data(node_hash)
    if app != umsgpack.packb([b"Reticulim T114", None, [], None]):
        fail(f"path response app data {app!r}")
    print("OK: path request answered, the path response carries 'Reticulim T114'")

    # 2. node -> Python, after Python's announce
    # send=False then send(): RNS 1.6.1 queues announce(send=True) for background stamp
    # generation, which can take long; the returned packet goes out at once.
    mac_in.announce(app_data=umsgpack.packb([b"Mac", None, [], None]), send=False).send()
    wait(lambda: received, 15, "message from the node")
    m = received[0]
    if m["content"] != b"Hello_from_the_node" or verify(m) is not True or m["source"] != node_hash:
        fail(f"node message {m}")
    wait(lambda: logged("NOTE OUT delivered id=e2"), 10, "node marks its message delivered")
    print("OK: queued message from the node verified by Python, delivered on Python's proof")

    # 3. DIRECT: link packet
    node_out = RNS.Destination(node, RNS.Destination.OUT, RNS.Destination.SINGLE, "lxmf", "delivery")
    link = RNS.Link(node_out)
    wait(lambda: link.status == RNS.Link.ACTIVE, 10, "link to the node")
    packed, message_hash = pack_message(node_hash, mac_in, "Привет по link")
    receipt = RNS.Packet(link, packed).send()
    wait(lambda: receipt.status == RNS.PacketReceipt.DELIVERED, 10, "proof of the link packet")
    wait(lambda: logged(f"id={message_hash[:16].hex()} via=link"), 5, "node log of the link message")
    if not logged(f"id={message_hash[:16].hex()} via=link verified"):
        fail("link message not verified:\n" + node_log())
    print("OK: DIRECT message as a link packet: verified, stored, link proof accepted by RNS")

    # 4. resource (uncompressed), longer than a link packet
    long_text = "x" * 600
    packed, message_hash = pack_message(node_hash, mac_in, long_text)
    done = []
    RNS.Resource(packed, link, callback=lambda r: done.append(r.status), auto_compress=False)
    wait(lambda: done, 30, "resource transfer")
    if done[0] != RNS.Resource.COMPLETE:
        fail(f"resource status {done[0]}\n" + node_log())
    wait(lambda: logged(f"id={message_hash[:16].hex()} via=resource verified"), 5, "node log of the resource")
    if not logged("(600 bytes in all)") or not logged("stored_size=600"):
        fail("long resource message not stored whole:\n" + node_log())
    print("OK: DIRECT message as an uncompressed link resource (600 bytes): verified, stored whole")

    # 5. refused resources: compressed, too large
    packed, _ = pack_message(node_hash, mac_in, "y" * 900)
    failed = []
    RNS.Resource(packed, link, callback=lambda r: failed.append(r.status), auto_compress=True)
    wait(lambda: logged("refused: compressed"), 10, "compressed resource refused")
    wait(lambda: link.status == RNS.Link.CLOSED, 10, "link closed after the refusal")
    link2 = RNS.Link(node_out)
    wait(lambda: link2.status == RNS.Link.ACTIVE, 10, "second link")
    packed, _ = pack_message(node_hash, mac_in, os.urandom(3000).hex())
    RNS.Resource(packed, link2, callback=lambda r: None, auto_compress=False)
    wait(lambda: logged("refused: too large"), 10, "large resource refused")
    wait(lambda: link2.status == RNS.Link.CLOSED, 10, "link closed after the second refusal")
    print("OK: compressed and >4 KB resources refused, links closed")

    # 6. real LXMF, if installed
    try:
        import LXMF
    except ImportError:
        print("SKIP: LXMF package not installed, no LXMRouter test")
    else:
        router = LXMF.LXMRouter(storagepath=os.path.join(config, "lxmf"))
        got = []
        router.register_delivery_callback(lambda message: got.append(message))
        source = router.register_delivery_identity(router_identity, display_name="LXMF test")
        router.announce(source.hash)
        # 90 s: LXMRouter.announce() uses announce(send=True), and RNS 1.6.1 first computes
        # the announce stamp in the background; that took over 20 s once (30 Nov).
        wait(lambda: got, 90, "LXMRouter receives the node's message")
        if got[0].content != b"Hi_LXMRouter" or not got[0].signature_validated:
            fail(f"LXMRouter message {got[0].content!r} validated={got[0].signature_validated}")
        message = LXMF.LXMessage(node_out, source, "Привет от LXMRouter", desired_method=LXMF.LXMessage.DIRECT)
        router.handle_outbound(message)
        wait(lambda: message.state == LXMF.LXMessage.DELIVERED, 60, "LXMRouter DIRECT delivery to the node")
        wait(lambda: logged(f"id={message.hash[:16].hex()} via=link verified"), 5, "node log of the LXMRouter message")
        print(f"OK: LXMF {LXMF.__version__} LXMRouter: DIRECT to the node delivered, the node's message received and validated")
        # the voice clip: an LXMF audio message (FIELD_AUDIO = [Codec2 2400, frames]) over a
        # link, as a resource (1050 bytes > the link MDU); LXMRouter validates it
        wait(lambda: any(LXMF.FIELD_AUDIO in m.fields for m in got), 120, "the node's voice message over a link")
        voice = next(m for m in got if LXMF.FIELD_AUDIO in m.fields)
        clip = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "t114", "voice_clip.h")).read()
        size = int(clip.split("VoiceTestClipSize = ")[1].split(";")[0])
        mode, audio = voice.fields[LXMF.FIELD_AUDIO]
        if not voice.signature_validated or mode != LXMF.AM_CODEC2_2400 or len(audio) != size or voice.content != b"":
            fail(f"voice message: validated={voice.signature_validated} mode={mode} {len(audio)} bytes")
        wait(lambda: logged("VOICE DONE a0a1a2a3a4a5a6a7a8a9aaabacadaeaf delivered"), 30, "the node marks the voice delivered")
        if not logged("as a resource"):
            fail("the voice did not go as a resource:\n" + node_log())
        print(f"OK: the node's voice clip ({size} bytes of Codec2 2400) to LXMRouter over a link as a resource: "
              "validated, FIELD_AUDIO as Sideband reads it, delivered on the resource's proof")
        # 21 Dec 2026: no link is opened without a path; with no path for pathWaitMs it is given up
        wait(lambda: logged("VOICE DONE b0b1b2b3b4b5b6b7b8b9babbbcbdbebf given up"), 30,
             "the voice to a destination without a path given up")
        if not logged(f"no path to={lost.hex()} for 8 s, given up") or logged(f"opening a link to={lost.hex()}"):
            fail("the voice without a path:\n" + node_log())
        print("OK: a voice to a destination without a path: no link opened, path requested, given up after the wait")
        # 20 Dec 2026: a position as Sideband sends it (telemetry only, no text): proved, no
        # inbox record, the position read; then a telemetry request (commands only)
        import struct
        from RNS.vendor import umsgpack
        location = [struct.pack("!i", 39478123), struct.pack("!i", -328456), struct.pack("!i", 4780),
                    struct.pack("!I", 412), struct.pack("!i", 27050), struct.pack("!H", 850), 1797264482]
        telemetry = umsgpack.packb({0x01: 1797264490, 0x02: location, 0x04: [64, False, None]})
        inbox_lines = node_log().count("INBOX ")
        message = LXMF.LXMessage(node_out, source, "", desired_method=LXMF.LXMessage.DIRECT,
                                 fields={LXMF.FIELD_TELEMETRY: telemetry})
        router.handle_outbound(message)
        wait(lambda: message.state == LXMF.LXMessage.DELIVERED, 60, "telemetry-only message delivered")
        wait(lambda: logged("telemetry only, no inbox record"), 5, "node log of the telemetry-only message")
        wait(lambda: logged(f"LOC 0 1 {source.hash.hex()} 39478123 -328456 4780 850 412 27050 1797264482 1797264490 0 64 1"),
             5, "the position in the node's book")
        if node_log().count("INBOX ") != inbox_lines:
            fail("a telemetry-only message went into the inbox")
        message = LXMF.LXMessage(node_out, source, "", desired_method=LXMF.LXMessage.DIRECT,
                                 fields={LXMF.FIELD_COMMANDS: [{0x01: [int(time.time()) - 86400, False]}]})
        router.handle_outbound(message)
        wait(lambda: message.state == LXMF.LXMessage.DELIVERED, 60, "telemetry request delivered")
        wait(lambda: logged("a telemetry request (not answered), no inbox record"), 5, "node log of the request")
        if node_log().count("INBOX ") != inbox_lines:
            fail("a telemetry request went into the inbox")
        print("OK: a Sideband-style position without text (DIRECT): proved, no inbox record, the position read "
              "(lat, lon, altitude, accuracy, speed, course, times, battery); a telemetry request: proved, no record")

    print(f"OK: link service against RNS {RNS.__version__} over a pipe interface")
    sys.stdout.flush()
    os._exit(0)
