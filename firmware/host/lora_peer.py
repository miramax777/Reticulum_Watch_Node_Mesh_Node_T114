"""LoRa peer on the Mac for step 3b: Python RNS on the stock RNode A7BB (not reflashed;
RNS only sets its radio parameters at run time, as for any RNodeInterface).

    .venv-rnode/bin/python firmware/host/lora_peer.py --port /dev/cu.usbmodemXXXX

- Uses the T114 node's radio settings (868.3 MHz, BW 125 kHz, SF7, CR 4/5, 14 dBm) and
  the RNode airtime limit of 1% per hour (EU 868.0-868.6 MHz duty cycle). No short-term
  limit since 11 Dec 2026: the former 10% per 15 s held a 3 KB resource for minutes in
  the RNode's queue (host/lora_channel.py: 6.6 s without, 319 s and 38 s of airtime with).
- Prints every announce heard over LoRa: destination, aspect, hops, RSSI/SNR and, for
  lxmf.delivery, the display name. The T114 node announces 30 s after start and on the
  console command ANNOUNCE.
- Has its own lxmf.delivery destination ("Mac A7BB") and announces it a few seconds after
  start and whenever Enter is pressed, so the node can print "# RNS ANNOUNCE heard".
- Step 3c: "m <text>" + Enter sends <text> to the node as an LXMF message (opportunistic,
  one encrypted packet; packing in lxmf_tools.py, same bytes as LXMF 1.3.1) and reports
  the node's delivery proof. Needs --node and the node's announce (identity) first.
  Messages from the node (SEND on its console, PUT from the watch) are printed as
  "MESSAGE from ... verified ..." and proved, as LXMRouter does; the node then marks them
  delivered. The node needs this peer's announce first (sent at start and on Enter).
  Type q and Enter (or Ctrl+C) to quit.

A fresh, temporary RNS config directory is used on every run: no shared instance, no
transport, nothing from ~/.reticulum. Only the Mac's identity is kept, in
firmware/.build/lora-peer/identity, so the node sees the same destination every time.
A fresh path table also matters: the node has no clock, its announces carry seconds since
boot, and a remembered path with a "newer" announce from before a node reboot would make
RNS drop the node's new announces (Transport.announce_prefilter).
"""
import argparse
import glob
import os
import shutil
import sys
import tempfile
import threading
import time

import RNS
from RNS.vendor import umsgpack

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import opportunistic_packet, pack_message, unpack_message, verify  # noqa: E402

FREQUENCY = 868300000
# One encrypted packet holds a short LXMF message only; longer
# messages need a link (DIRECT), which the node does not take yet.
OPPORTUNISTIC_MAX = 280  # bytes of text; LXMF 1.3.1 ENCRYPTED_PACKET_MAX_CONTENT is 287 incl. title and fields
BANDWIDTH = 125000
SPREADING = 7
CODING = 5
ASPECTS = ("lxmf.delivery", "lxmf.propagation", "nomadnetwork.node")


def display_name(app_data):
    """LXMF.display_name_from_app_data (LXMF 1.3.1) without needing LXMF installed."""
    if not app_data:
        return None
    if 0x90 <= app_data[0] <= 0x9F or app_data[0] == 0xDC:
        try:
            data = umsgpack.unpackb(app_data)
        except Exception:
            return None
        if isinstance(data, list) and data and isinstance(data[0], bytes):
            try:
                return data[0].decode("utf-8").replace("\x00", "").strip()
            except UnicodeDecodeError:
                return None
        return None
    try:
        return app_data.decode("utf-8")
    except UnicodeDecodeError:
        return None


class Report:
    """Announce handler for every aspect (RNS calls it with the announce packet hash)."""

    def __init__(self, reticulum, node):
        self.aspect_filter = None
        self.reticulum = reticulum
        self.node = node

    def received_announce(self, destination_hash, announced_identity, app_data, announce_packet_hash):
        aspect = "other"
        for name in ASPECTS:
            app, *rest = name.split(".")
            if announced_identity and RNS.Destination.hash(announced_identity, app, *rest) == destination_hash:
                aspect = name
        parts = [time.strftime("[%H:%M:%S]"), "ANNOUNCE", destination_hash.hex(), aspect,
                 f"hops={RNS.Transport.hops_to(destination_hash)}"]
        rssi = self.reticulum.get_packet_rssi(announce_packet_hash)
        snr = self.reticulum.get_packet_snr(announce_packet_hash)
        if rssi is not None:
            parts.append(f"rssi={rssi}")
        if snr is not None:
            parts.append(f"snr={snr}")
        if aspect == "lxmf.delivery":
            parts.append(f"name={display_name(app_data)!r}")
        if self.node and destination_hash == self.node:
            parts.append("<== T114 node")
        print(" ".join(parts), flush=True)


def read_for(link, seconds):
    data = b""
    end = time.time() + seconds
    while time.time() < end:
        data += link.read(256)
    return data


def probe(port):
    """What answers on the port: "rnode", "reticulim" (our T114 node) or None.

    Both T114 boards show up as 'HT-n5262', so the port list does not tell them apart.
    An RNode answers the KISS DETECT frame (C0 08 73 C0 -> C0 08 46 C0); the Reticulim
    node does not on USB, but prints its boot summary when a terminal attaches and answers
    INFO. An RNode ignores the INFO line (bytes outside KISS frames).
    """
    import serial
    with serial.Serial(port, 115200, timeout=0.1) as link:
        link.write(bytes([0xC0, 0x08, 0x73, 0xC0]))
        data = read_for(link, 1.5)
        if bytes([0xC0, 0x08, 0x46]) in data:
            return "rnode"
        link.write(b"\nINFO\n")
        data += read_for(link, 1.5)
    if b"IDENTITY " in data or b"RETICULIM T114" in data:
        return "reticulim"
    return None


def port_holders(port):
    """Other processes that have the serial port open, as "PID STAT COMMAND" lines (14 Dec 2026).

    macOS lets several programs open one serial port at once; each then gets only part of
    the bytes. A program stopped with Ctrl+Z (STAT T) keeps the port and answers nothing.
    Uses lsof; without it the check is skipped.
    """
    import subprocess
    try:
        pids = subprocess.run(["lsof", "-t", port], capture_output=True, text=True, timeout=10).stdout.split()
    except (OSError, subprocess.SubprocessError):
        return []
    pids = [p for p in pids if p.isdigit() and int(p) != os.getpid()]
    if not pids:
        return []
    out = subprocess.run(["ps", "-o", "pid=,stat=,command=", "-p", ",".join(pids)],
                         capture_output=True, text=True, timeout=10).stdout
    return [line.strip()[:160] for line in out.splitlines() if line.strip()]


def holders_text(lines, what):
    stopped = any(len(l.split()) > 1 and l.split()[1].startswith("T") for l in lines)
    text = f"{what}:\n  " + "\n  ".join(lines)
    if stopped:
        text += ("\nSTAT T = stopped with Ctrl+Z: such a program keeps the port and answers nothing. "
                 "Ctrl+C ends a program, Ctrl+Z only pauses it.")
    pids = " ".join(l.split()[0] for l in lines)
    return text + f"\nEnd them (kill -9 {pids}) and start again."


def add_radio_arguments(parser):
    """The A7BB's radio settings; they must equal the node's (CONFIG on its console)."""
    parser.add_argument("--frequency", type=float, default=FREQUENCY / 1e6, help="MHz, default 868.3")
    parser.add_argument("--bandwidth", type=float, default=BANDWIDTH / 1e3, help="kHz, default 125")
    parser.add_argument("--sf", type=int, default=SPREADING, help="spreading factor, default 7")
    parser.add_argument("--cr", type=int, default=CODING, help="coding rate 5..8 (4/5..4/8), default 5")
    parser.add_argument("--txpower", type=int, default=14, help="dBm, default 14 (EU868 25 mW)")
    parser.add_argument("--airtime", type=float, default=1.0,
                        help="airtime limit, %% per hour (airtime_limit_long), default 1.0")


def radio_lines(args):
    """RNodeInterface settings from add_radio_arguments (no short-term limit, see the docstring)."""
    return (f"    frequency = {round(args.frequency * 1e6)}\n"
            f"    bandwidth = {round(args.bandwidth * 1e3)}\n"
            f"    txpower = {args.txpower}\n"
            f"    spreadingfactor = {args.sf}\n"
            f"    codingrate = {args.cr}\n"
            f"    airtime_limit_long = {args.airtime}\n")


def radio_summary(args):
    return (f"LoRa {args.frequency:.3f} MHz, BW {args.bandwidth:g} kHz, SF{args.sf}, CR 4/{args.cr}, "
            f"{args.txpower} dBm, airtime {args.airtime:g} %/h")


def config_text(port, args):
    return f"""[reticulum]
  enable_transport = No
  share_instance = No
  panic_on_interface_error = No

[logging]
  loglevel = 3

[interfaces]
  [[A7BB]]
    type = RNodeInterface
    interface_enabled = True
    port = {port}
{radio_lines(args)}"""


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--port", help="serial port of the A7BB RNode, for example /dev/cu.usbmodem1101")
    parser.add_argument("--name", default="Mac A7BB", help="display name in this peer's announces")
    parser.add_argument("--node", help="lxmf.delivery hash of the T114 (DELIVERY in INFO), to mark its announces")
    add_radio_arguments(parser)
    parser.add_argument("--no-probe", action="store_true", help="skip the RNode check of the port")
    parser.add_argument("--pipe", help=argparse.SUPPRESS)  # test hook: PipeInterface command instead of the RNode
    args = parser.parse_args()
    sys.stdout.reconfigure(line_buffering=True) # os._exit() at the end skips buffer flushes
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    hint = ("USB serial ports now: " + (", ".join(ports) or "none") +
            "\nBoth T114 boards are called 'HT-n5262'. Run ls /dev/cu.usbmodem* before and after"
            "\nplugging in the A7BB: the new port is the A7BB.")
    if not args.port:
        sys.exit("--port is required. " + hint)
    holders = port_holders(args.port)
    if holders:
        sys.exit(holders_text(holders, f"{args.port} is already open in another program"))
    if not args.no_probe:
        try:
            found = probe(args.port)
        except Exception as e:
            sys.exit(f"Cannot open {args.port}: {e}\n(Close other programs that use it, such as the node console.)\n" + hint)
        if found == "reticulim":
            sys.exit(f"{args.port} is the Reticulim T114 node (it answered INFO), not the A7BB RNode.\n" + hint)
        if found != "rnode":
            sys.exit(f"No RNode answered on {args.port} (KISS DETECT). " + hint +
                     "\nIf it is the A7BB after all, try again with --no-probe.")
        print(f"{args.port}: RNode answered DETECT")
    node = bytes.fromhex(args.node) if args.node else None

    state = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".build", "lora-peer")
    os.makedirs(state, exist_ok=True)
    config = tempfile.mkdtemp(prefix="reticulim-lora-peer-")
    with open(os.path.join(config, "config"), "w") as f:
        text = config_text(args.port, args)
        if args.pipe:  # host test: the node code as a process (host/rns_pipe_node.cpp)
            text = text.split("[interfaces]")[0] + "[interfaces]\n  [[Pipe]]\n    type = PipeInterface\n" \
                   f"    interface_enabled = True\n    command = {args.pipe}\n"
        f.write(text)

    try:
        reticulum = RNS.Reticulum(configdir=config)
        identity_path = os.path.join(state, "identity")
        identity = RNS.Identity.from_file(identity_path) if os.path.exists(identity_path) else None
        if identity is None:
            identity = RNS.Identity()
            identity.to_file(identity_path)
        destination = RNS.Destination(identity, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
        app_data = umsgpack.packb([args.name.encode("utf-8"), None, [], None])
        RNS.Transport.register_announce_handler(Report(reticulum, node))

        # Incoming LXMF messages (one packet, as the node sends them): as LXMRouter, prove
        # the packet, then unpack and check the sender's signature (its announce gives the key).
        def on_packet(data, packet):
            packet.prove()
            try:
                message = unpack_message(destination.hash + data)
            except Exception as e:
                print(f"{time.strftime('[%H:%M:%S]')} packet of {len(data)} bytes, not LXMF ({e})", flush=True)
                return
            check = verify(message)
            status = {True: "verified", False: "INVALID SIGNATURE", None: "unverified (sender not announced)"}[check]
            sender = message["source"].hex()
            mark = " <== T114 node" if node and message["source"] == node else ""
            sent = time.strftime("%H:%M:%S", time.localtime(message["timestamp"]))
            try:
                text = message["content"].decode("utf-8")
            except UnicodeDecodeError:
                text = message["content"].hex()
            print(f"{time.strftime('[%H:%M:%S]')} MESSAGE from {sender} {status}, written {sent}, "
                  f"id {message['hash'][:16].hex()}: {text!r}{mark}", flush=True)
            if check is None:
                # The sender answers a path request with an announce (its key): later
                # messages can then be verified.
                RNS.Transport.request_path(message["source"])
                print("  (path requested from the sender: its answer gives the key for later messages)", flush=True)

        destination.set_packet_callback(on_packet)
        print(f"Mac peer: lxmf.delivery {destination.hash.hex()} name {args.name!r}, A7BB on {args.port}")
        print(radio_summary(args))

        deadline = time.time() + 20
        while time.time() < deadline and not any(i.online for i in RNS.Transport.interfaces):
            time.sleep(0.5)
        if not any(i.online for i in RNS.Transport.interfaces):
            print("The A7BB interface did not come online. Check the port and that no other program uses it.")
        elif node and RNS.Identity.recall(node) is None:
            # Every run starts with an empty path table: ask the node for its announce (path
            # response, firmware 3c+) so its messages are verified and m <text> works at once.
            RNS.Transport.request_path(node)
            print("(asked the node for its announce: path request)")
        last = 0.0

        def announce(why):
            nonlocal last
            if time.time() - last < 10:
                print(f"(announce skipped: the last one was {time.time() - last:.0f} s ago, wait 10 s)")
                return
            last = time.time()
            # send=False then send(): RNS 1.6.1 would first make a stamp in the background
            destination.announce(app_data=app_data, send=False).send()
            print(f"{time.strftime('[%H:%M:%S]')} sent own announce ({why})", flush=True)

        def send_message(text):
            if not node:
                print("(start the script with --node <DELIVERY of the node> to send messages)")
                return
            node_identity = RNS.Identity.recall(node)
            if node_identity is None:
                RNS.Transport.request_path(node)
                print("(the node's identity is not known yet: type ANNOUNCE in the node console, then try again)")
                return
            data = text.encode("utf-8")
            if not data or len(data) > OPPORTUNISTIC_MAX:
                print(f"(message must have 1..{OPPORTUNISTIC_MAX} bytes, this one has {len(data)})")
                return
            node_destination = RNS.Destination(node_identity, RNS.Destination.OUT, RNS.Destination.SINGLE,
                                               "lxmf", "delivery")
            packed, message_hash = pack_message(node_destination.hash, destination, data)
            packet = opportunistic_packet(node_destination, packed)
            sent_at = time.time()
            receipt = packet.send()
            if not receipt:
                print("(the packet could not be sent)")
                return
            label = f"message {message_hash[:16].hex()}"

            def delivered(r):
                print(f"{time.strftime('[%H:%M:%S]')} {label} DELIVERED: proof from the node after "
                      f"{time.time() - sent_at:.1f} s", flush=True)

            def lost(r):
                print(f"{time.strftime('[%H:%M:%S]')} {label}: no proof within 60 s", flush=True)

            receipt.set_timeout(60)
            receipt.set_delivery_callback(delivered)
            receipt.set_timeout_callback(lost)
            print(f"{time.strftime('[%H:%M:%S]')} sent {label} ({len(data)} bytes, {len(packet.raw)}-byte packet)",
                  flush=True)

        links = {}

        def send_direct(text):
            """LXMF DIRECT as LXMRouter does it: a link to the node, the message as one link
            packet, or as an uncompressed resource if it does not fit (the node has no bz2
            and announces no compression support)."""
            if not node:
                print("(start the script with --node <DELIVERY of the node> to send messages)")
                return
            node_identity = RNS.Identity.recall(node)
            if node_identity is None:
                RNS.Transport.request_path(node)
                print("(the node's identity is not known yet: wait for its announce or path response, then try again)")
                return
            data = text.encode("utf-8")
            if not data or len(data) > 3900:
                print(f"(message must have 1..3900 bytes, this one has {len(data)})")
                return
            node_destination = RNS.Destination(node_identity, RNS.Destination.OUT, RNS.Destination.SINGLE,
                                               "lxmf", "delivery")
            link = links.get("node")
            if not link or link.status != RNS.Link.ACTIVE:
                print(f"{time.strftime('[%H:%M:%S]')} opening a link to the node ...", flush=True)
                link = RNS.Link(node_destination)
                links["node"] = link
                deadline = time.time() + 60
                while time.time() < deadline and link.status not in (RNS.Link.ACTIVE, RNS.Link.CLOSED):
                    time.sleep(0.1)
                if link.status != RNS.Link.ACTIVE:
                    print(f"{time.strftime('[%H:%M:%S]')} the link could not be established", flush=True)
                    return
                print(f"{time.strftime('[%H:%M:%S]')} link {link.link_id.hex()[:16]} established "
                      f"(rtt {link.rtt:.2f} s)", flush=True)
            packed, message_hash = pack_message(node_destination.hash, destination, data)
            label = f"message {message_hash[:16].hex()}"
            sent_at = time.time()
            if len(packed) <= link.mdu:
                receipt = RNS.Packet(link, packed).send()
                if not receipt:
                    print("(the link packet could not be sent)")
                    return
                receipt.set_timeout(60)
                receipt.set_delivery_callback(lambda r: print(
                    f"{time.strftime('[%H:%M:%S]')} {label} DELIVERED over the link after {time.time() - sent_at:.1f} s",
                    flush=True))
                receipt.set_timeout_callback(lambda r: print(
                    f"{time.strftime('[%H:%M:%S]')} {label}: no link proof within 60 s", flush=True))
                print(f"{time.strftime('[%H:%M:%S]')} sent {label} as a link packet ({len(data)} bytes)", flush=True)
            else:
                def concluded(resource):
                    state = "DELIVERED as a resource" if resource.status == RNS.Resource.COMPLETE else \
                        f"resource failed (status {resource.status})"
                    print(f"{time.strftime('[%H:%M:%S]')} {label} {state} after {time.time() - sent_at:.1f} s",
                          flush=True)
                RNS.Resource(packed, link, callback=concluded, auto_compress=False)
                print(f"{time.strftime('[%H:%M:%S]')} sending {label} as a link resource ({len(data)} bytes)",
                      flush=True)

        threading.Timer(3, announce, args=("after start",)).start()
        print("Enter: announce again   m <text>: message in one packet   l <text>: message over a link   q: quit")
        for line in sys.stdin:
            command = line.rstrip("\r\n")
            if command.strip().lower() == "q":
                break
            if command.startswith("m "):
                send_message(command[2:])
            elif command.startswith("l "):
                send_direct(command[2:])
            else:
                announce("Enter")
        link = links.get("node")
        if link and link.status == RNS.Link.ACTIVE:
            link.teardown()
    except KeyboardInterrupt:
        pass
    finally:
        try:
            RNS.Reticulum.exit_handler()
        finally:
            shutil.rmtree(config, ignore_errors=True)
            os._exit(0)


if __name__ == "__main__":
    main()
