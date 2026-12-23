"""A long DIRECT message to the node code over a simulated LoRa channel (11 Dec 2026).

    python3 host/check_air.py .build/host/rns_pipe_node

Python RNS (as Sideband behind rnsd on A7BB) sends a 2939-byte text as a link resource
(7 parts) through host/lora_channel.py: real time on air at SF7/125 kHz, half duplex,
RNode splitting. Checked: the transfer completes (the node's proof is accepted), the node
stores the whole text, and the sender's side needs little more airtime than the data
itself (no long queueing or duplicate parts). With an RNode short-term limit of 10% per
15 s the same transfer took 319 s and 38 s of airtime (more than 1% of an hour); that
case is too slow for this check and is described in host/sideband_rnsd.py.
"""
import os
import sys
import tempfile
import time

import RNS

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lxmf_tools import pack_message  # noqa: E402

here = os.path.dirname(os.path.abspath(__file__))
program = os.path.abspath(sys.argv[1])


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


with tempfile.TemporaryDirectory() as config:
    log, channel = os.path.join(config, "node.log"), os.path.join(config, "channel.log")
    node = RNS.Identity(create_keys=False)
    node.load_private_key(bytes(range(64)))
    node_hash = RNS.Destination.hash(node, "lxmf", "delivery")
    with open(os.path.join(config, "config"), "w") as f:
        f.write(f"""[reticulum]
  share_instance = No
  enable_transport = No
[logging]
  loglevel = 1
[interfaces]
  [[Air]]
    type = PipeInterface
    interface_enabled = True
    command = {sys.executable} {here}/lora_channel.py --log {channel} -- {program} {log}
    respawn_delay = 60
""")
    RNS.Reticulum(configdir=config, loglevel=RNS.LOG_CRITICAL)
    if not wait(lambda: "READY" in text(log), 15):
        fail("node did not start\n" + text(log))
    mac = RNS.Identity()
    mac_in = RNS.Destination(mac, RNS.Destination.IN, RNS.Destination.SINGLE, "lxmf", "delivery")
    mac_in.announce(app_data=b"Mac", send=False).send()
    RNS.Transport.request_path(node_hash)
    if not wait(lambda: RNS.Identity.recall(node_hash) is not None, 30):
        fail("no path response from the node over the channel\n" + text(channel))
    out = RNS.Destination(node, RNS.Destination.OUT, RNS.Destination.SINGLE, "lxmf", "delivery")
    link = RNS.Link(out)
    if not wait(lambda: link.status == RNS.Link.ACTIVE, 30):
        fail("no link over the channel\n" + text(channel))
    message = " ".join(f"{i:03d}-Проверка" for i in range(1, 141))
    packed, message_hash = pack_message(node_hash, mac_in, message)
    done = []
    start = time.time()
    mark = len(text(channel).splitlines())
    resource = RNS.Resource(packed, link, callback=lambda r: done.append(r.status), auto_compress=False)
    if not wait(lambda: done, 120):
        fail("resource did not finish\n" + text(log) + "\n--- channel ---\n" + text(channel))
    took = time.time() - start
    if done[0] != RNS.Resource.COMPLETE:
        fail(f"resource status {done[0]}\n" + text(log) + "\n--- channel ---\n" + text(channel))
    if not wait(lambda: "stored_size=2939" in text(log), 5):
        fail("node did not store the whole text\n" + text(log))
    air = 0.0
    for line in text(channel).splitlines()[mark:]:
        parts = line.split()
        if len(parts) > 2 and parts[1] == "mac" and parts[2] == "->":
            air += float(line.split("(")[1].split(" ms")[0]) / 1000
    if took > 30 or air > 10:
        fail(f"transfer took {took:.1f} s and {air:.1f} s of sender airtime\n" + text(channel))
    print(f"OK: 2939-byte text as a {resource.total_parts}-part resource over a simulated LoRa channel "
          f"(SF7/125 kHz, half duplex): proved in {took:.1f} s, {air:.1f} s of sender airtime, stored whole")
    sys.stdout.flush()
    os._exit(0)
