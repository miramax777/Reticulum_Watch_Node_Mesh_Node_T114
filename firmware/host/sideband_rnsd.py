"""Reticulum shared instance on the Mac for the Sideband test (step 3c): rnsd with the
stock RNode A7BB on the T114 node's radio settings. Sideband, started afterwards,
connects to it as a client of the shared instance.

    .venv-rnode/bin/python firmware/host/sideband_rnsd.py --port /dev/cu.usbmodemXXXX

- Writes firmware/.build/rnsd-a7bb/config and runs .venv-rnode/bin/rnsd on it in the
  foreground (Ctrl+C stops it). ~/.reticulum is not changed.
- Airtime: 1% per hour (airtime_limit_long, the EU duty cycle), no short-term limit.
  With the former airtime_limit_short = 10 (11 Dec 2026) a 2939-byte text from Sideband
  was stored by the node, but its proof did not reach Sideband in time, and Sideband sent
  the whole resource again: A7BB let out about two parts per 15 s, the node asked again
  for the missing ones, and the duplicates used up the hour's airtime. Reproduced with
  host/lora_channel.py: 319 s and 38 s of A7BB airtime for one 3 KB message, 6.6 s and
  8.6 s without the limit.
- RPC key. A client of a shared instance signs its RPC calls (known identities, RSSI/SNR,
  interface statistics) with a key derived from the transport identity of its *own*
  config dir. Sideband uses ~/.reticulum, this rnsd another dir, so every call failed
  with "digest received was wrong". Messages still pass, but Sideband could not take the
  node's identity from rnsd: the node's messages arrived unverified ("source unknown").
  The config therefore gets rpc_key = the key of ~/.reticulum/storage/transport_identity
  (--sideband-rns for another dir). rnstatus and rnpath with
  --config firmware/.build/rnsd-a7bb read the same config and use the same key.
  Checked in the sandbox on 30 Nov 2026 with a Python shared instance, the node code
  behind a PipeInterface and an LXMRouter client: with the key no RPC errors, and a
  message from the node is validated.
- The port is checked first (KISS DETECT, as in lora_peer.py), so rnsd does not start on
  the Reticulim node's console port by mistake.
- It refuses to start (14 Dec 2026) while port 37428 is taken by another shared instance
  (an rnsd stopped with Ctrl+Z, or Sideband started first) or another program has the
  A7BB port open; it lists those processes with their PIDs.
- --trace starts rnsd with -vvv (log level 7, path requests and announces).
- The path table of the previous rnsd run is dropped at start (--keep-paths keeps it), so
  announces of a node without a clock are not taken for old ones (see main()).
- Sideband keeps no keys between its launches as a client of rnsd: after starting it,
  type ANNOUNCE on the node or press "Query Network For Keys" in Sideband.
"""
import argparse
import os
import sys

import RNS

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lora_peer import add_radio_arguments, holders_text, port_holders, probe, radio_lines, radio_summary  # noqa: E402

SHARED_PORT = 37428  # RNS shared instance on macOS: TCP on 127.0.0.1 (shared_instance_port)


def shared_instance_busy():
    """True if something already listens on the shared instance port, or hangs there.

    14 Dec 2026: an rnsd stopped with Ctrl+Z kept the port; every later rnsd, Sideband and
    rnstatus connected to that frozen instance ("could not be connected ... timed out")
    and nothing reached the radio. A connection that is refused means the port is free.
    """
    import socket
    try:
        with socket.create_connection(("127.0.0.1", SHARED_PORT), timeout=3):
            return True
    except ConnectionRefusedError:
        return False
    except OSError:
        return True  # timed out: a listener that does not answer


def reticulum_processes():
    """rnsd, Sideband, NomadNet, MeshChat and lora_peer processes as "PID STAT COMMAND"."""
    import subprocess
    out = subprocess.run(["ps", "-axo", "pid=,stat=,command="], capture_output=True, text=True).stdout
    keys = ("rnsd", "sideband", "nomadnet", "meshchat", "lora_peer")
    own = str(os.getpid())
    return [l.strip()[:160] for l in out.splitlines()
            if any(k in l.lower() for k in keys) and l.split()[0] != own and "ps -axo" not in l]

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CONFIG_DIR = os.path.join(ROOT, "firmware", ".build", "rnsd-a7bb")


def rpc_key(rns_dir):
    """The key RNS 1.6 derives for its RPC: full_hash of the stored transport identity."""
    path = os.path.join(rns_dir, "storage", "transport_identity")
    if not os.path.isfile(path):
        return None
    identity = RNS.Identity.from_file(path)
    if identity is None:
        return None
    return RNS.Identity.full_hash(identity.get_private_key()).hex()


def config_text(port, args, key, sideband_rns):
    rpc = f"  rpc_key = {key}\n" if key else ""
    return f"""# Written by firmware/host/sideband_rnsd.py; changes here are overwritten on its next run.
# Shared instance for the Sideband test: A7BB (stock RNode, not reflashed) on the node's
# radio settings. rpc_key is the key of {sideband_rns}, the config Sideband uses.

[reticulum]
  enable_transport = No
  share_instance = Yes
  panic_on_interface_error = No
{rpc}
[logging]
  loglevel = 4

[interfaces]
  [[A7BB]]
    type = RNodeInterface
    interface_enabled = True
    port = {port}
{radio_lines(args)}"""


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--port", required=True, help="serial port of the A7BB RNode, for example /dev/cu.usbmodem11401")
    add_radio_arguments(parser)
    parser.add_argument("--sideband-rns", default=os.path.expanduser("~/.reticulum"),
                        help="Reticulum config dir that Sideband uses (default ~/.reticulum)")
    parser.add_argument("--no-probe", action="store_true", help="skip the RNode check of the port")
    parser.add_argument("--trace", action="store_true", help="rnsd -vvv: path requests and announces in the log")
    parser.add_argument("--keep-paths", action="store_true",
                        help="keep the path table of the previous rnsd run (dropped by default)")
    args = parser.parse_args()
    if shared_instance_busy():
        running = reticulum_processes()
        what = (f"A Reticulum shared instance already holds port {SHARED_PORT} (rnsd or Sideband started "
                "earlier; the order is rnsd first, then Sideband)")
        sys.exit(holders_text(running, what + ". Running now") if running else what + ".")
    holders = port_holders(args.port)
    if holders:
        sys.exit(holders_text(holders, f"{args.port} is already open in another program"))

    if not args.no_probe:
        found = probe(args.port)
        if found == "reticulim":
            sys.exit(f"{args.port} is the Reticulim T114 node (it answered INFO), not A7BB. "
                     "Give the other usbmodem port.")
        if found != "rnode":
            sys.exit(f"No RNode answered on {args.port}. Is it A7BB, and is no other program "
                     "(lora_peer.py, another rnsd, NomadNet, MeshChat) using the port?")
        print(f"A7BB RNode found on {args.port}")

    key = rpc_key(args.sideband_rns)
    if key:
        print(f"RPC key taken from {args.sideband_rns}/storage/transport_identity")
    else:
        print(f"Note: no transport identity in {args.sideband_rns}/storage: start Sideband once, "
              "close it and run this again, or Sideband's RPC calls will be refused")
    if tuple(int(x) for x in RNS.__version__.split(".")[:3]) < (1, 6, 1):
        print(f"Note: RNS {RNS.__version__} here. Sideband's RNS 1.6.1 takes known identities from the "
              "shared instance only from 1.6.1 on; until Sideband hears the node's announce itself "
              "(ANNOUNCE on the node), the node's messages show as unverified there")

    os.makedirs(CONFIG_DIR, exist_ok=True)
    with open(os.path.join(CONFIG_DIR, "config"), "w") as f:
        f.write(config_text(args.port, args, key, args.sideband_rns))
    print(radio_summary(args) + " (must equal CONFIG on the node)")
    # A path table from an earlier run is dropped (7 Dec 2026): rnsd keeps paths for 7 days
    # and ignores announces of a known destination that are not newer than the remembered
    # one, and a node without TIME from the watch announces with seconds since boot.
    table = os.path.join(CONFIG_DIR, "storage", "destination_table")
    if not args.keep_paths and os.path.exists(table):
        os.remove(table)
        print("Path table of the previous rnsd run removed (--keep-paths keeps it)")

    rnsd = os.path.join(os.path.dirname(sys.executable), "rnsd")
    argv = [rnsd, "--config", CONFIG_DIR, "-vvv" if args.trace else "-v"]
    print("Starting " + " ".join(os.path.relpath(a, ROOT) if a.startswith(ROOT) else a for a in argv), flush=True)
    os.execv(rnsd, argv)


if __name__ == "__main__":
    main()
