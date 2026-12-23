"""The Sideband setup on the Mac, in one process tree (step 3c, 30 Nov 2026).

    python3 host/check_shared.py .build/host/rns_pipe_node

As on the Mac: a shared instance with transport off (rnsd) owns the radio side, here the
node code (rns_pipe_node) behind a PipeInterface instead of A7BB + LoRa; a client of the
shared instance with its own config dir runs a real LXMRouter, as Sideband does. Needs
the LXMF package (otherwise SKIP). Checked:
1. The client's RPC calls are refused when the keys differ ("digest received was wrong",
   the errors seen in rnsd's log on the Mac), and the node's message then arrives
   unverified: the client cannot fetch the node's identity, which the shared instance
   already knows.
2. With rpc_key in the shared instance's config (what host/sideband_rnsd.py writes) no
   RPC errors, and the node's message is validated (RNS 1.6.1; with 1.6.0 clients do not
   fetch known identities from the shared instance, so only the errors go away).
3. Without an announce from the client the node's path request is forwarded by the shared
   instance to its client, answered, and the queued message goes out.
4. The client delivers DIRECT to the node through the shared instance.
"""
import os
import subprocess
import sys
import tempfile
import time

import RNS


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
        time.sleep(0.1)
    return False


def client(config, identity_file, announce, node_hex, out):
    """The Sideband side: LXMRouter in a client of the shared instance."""
    import LXMF

    def say(line):
        with open(out, "a") as f:
            f.write(line + "\n")

    reticulum = RNS.Reticulum(configdir=config, loglevel=RNS.LOG_CRITICAL)
    if not reticulum.is_connected_to_shared_instance:
        say("FAIL not connected to the shared instance")
        os._exit(1)
    router = LXMF.LXMRouter(storagepath=os.path.join(config, "lxmf"))
    router.register_delivery_callback(
        lambda m: say(f"GOT content={m.content.decode()} validated={m.signature_validated}"))
    source = router.register_delivery_identity(RNS.Identity.from_file(identity_file), display_name="Sideband")
    if announce == "announce":
        router.announce(source.hash)
    node = bytes.fromhex(node_hex)
    while not os.path.exists(out + ".send"):
        time.sleep(0.1)
    if not RNS.Transport.has_path(node):
        RNS.Transport.request_path(node)
        wait(lambda: RNS.Transport.has_path(node), 15)
    destination = RNS.Destination(RNS.Identity.recall(node), RNS.Destination.OUT, RNS.Destination.SINGLE,
                                  "lxmf", "delivery")
    message = LXMF.LXMessage(destination, source, "Привет из Sideband", desired_method=LXMF.LXMessage.DIRECT)
    router.handle_outbound(message)
    wait(lambda: message.state in (LXMF.LXMessage.DELIVERED, LXMF.LXMessage.FAILED), 60)
    say(f"OUTBOUND delivered={message.state == LXMF.LXMessage.DELIVERED}")
    os._exit(0)


def scenario(program, base, fixed_key, announce):
    """One run: shared instance in this process, node behind its pipe, client process."""
    shared, side = os.path.join(base, "shared"), os.path.join(base, "sideband")
    os.makedirs(os.path.join(side, "storage"))
    log, out = os.path.join(base, "node.log"), os.path.join(base, "client.out")
    client_identity = RNS.Identity()
    identity_file = os.path.join(base, "client.id")
    client_identity.to_file(identity_file)
    client_hash = RNS.Destination.hash(client_identity, "lxmf", "delivery")
    node = RNS.Identity(create_keys=False)
    node.load_private_key(bytes(range(64)))
    node_hash = RNS.Destination.hash(node, "lxmf", "delivery")
    transport = RNS.Identity()  # Sideband's ~/.reticulum/storage/transport_identity
    transport.to_file(os.path.join(side, "storage", "transport_identity"))
    rpc = f"  rpc_key = {RNS.Identity.full_hash(transport.get_private_key()).hex()}\n" if fixed_key else ""
    name = f"rtchk{os.getpid()}"
    with open(os.path.join(side, "config"), "w") as f:
        f.write(f"[reticulum]\n  share_instance = Yes\n  instance_name = {name}\n[logging]\n  loglevel = 0\n[interfaces]\n")
    os.makedirs(shared)
    with open(os.path.join(shared, "config"), "w") as f:
        f.write(f"""[reticulum]
{rpc}  share_instance = Yes
  instance_name = {name}
  enable_transport = No
[logging]
  loglevel = 1
[interfaces]
  [[Node]]
    type = PipeInterface
    interface_enabled = True
    command = {program} {log} {client_hash.hex()} Hello_Sideband
    respawn_delay = 60
""")
    # The RPC errors are logged by the shared instance: collect its log lines.
    logged = []
    RNS.Reticulum(configdir=shared, loglevel=RNS.LOG_ERROR, logdest=logged.append)
    if not wait(lambda: "READY" in text(log), 10):
        fail("node did not start\n" + text(log))
    # The shared instance learns the node's identity before the client starts, as rnsd
    # does from the node's announce 30 s after boot or after TIME.
    RNS.Transport.request_path(node_hash)
    if not wait(lambda: RNS.Identity.recall(node_hash) is not None, 10):
        fail("shared instance got no path response from the node\n" + text(log))
    process = subprocess.Popen([sys.executable, os.path.abspath(__file__), "--client", side, identity_file,
                                announce, node_hash.hex(), out],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    # 90 s: the client's announce (and path response) carry a stamp that RNS 1.6.1 computes
    # in the background first; check_link.py once waited over 20 s for it.
    if not wait(lambda: "GOT" in text(out), 90):
        process.kill()
        fail(f"client got no message from the node\n{text(out)}\n--- node ---\n{text(log)}")
    open(out + ".send", "w").close()
    if not wait(lambda: "OUTBOUND" in text(out), 90):
        process.kill()
        fail(f"client: DIRECT to the node did not finish\n{text(out)}\n--- node ---\n{text(log)}")
    process.wait(10)
    return text(out), text(log), sum("digest received was wrong" in line for line in logged)


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--client":
        client(*sys.argv[2:7])
    program = os.path.abspath(sys.argv[1])
    try:
        import LXMF  # noqa: F401
    except ImportError:
        print("SKIP: LXMF package not installed, no shared instance test with an LXMRouter client")
        sys.stdout.flush()
        os._exit(0)
    # RNS is a process-wide singleton: each scenario runs in its own child process.
    if len(sys.argv) > 2:
        fixed, announce = sys.argv[2] == "fixed", sys.argv[3]
        with tempfile.TemporaryDirectory() as base:
            out, log, errors = scenario(program, base, fixed, announce)
        print(f"RESULT errors={errors}")
        print(out)
        print("NODE\n" + log)
        sys.stdout.flush()
        os._exit(0)
    results = {}
    for fixed, announce in (("default", "announce"), ("fixed", "announce"), ("fixed", "silent")):
        run = subprocess.run([sys.executable, os.path.abspath(__file__), program, fixed, announce],
                             capture_output=True, text=True, timeout=240)
        if run.returncode:
            fail(f"scenario {fixed}/{announce} failed:\n{run.stdout}\n{run.stderr}")
        results[(fixed, announce)] = run.stdout
    default = results[("default", "announce")]
    if "errors=0" in default or "validated=False" not in default:
        fail("different RPC keys: expected refused RPC calls and an unverified message\n" + default)
    print("OK: different RPC keys (as Sideband with ~/.reticulum and rnsd with its own dir): RPC refused, "
          "the node's message delivered but unverified")
    fixed = results[("fixed", "announce")]
    # Clients fetch the shared instance's known identities over RPC since RNS 1.6.1
    # (Reticulum.get_known_destinations); 1.6.0 has no such call.
    sync = tuple(int(x) for x in RNS.__version__.split(".")[:3]) >= (1, 6, 1)
    if "errors=0" not in fixed or (sync and "validated=True" not in fixed):
        fail("rpc_key set: expected no RPC errors and a validated message\n" + fixed)
    if sync:
        print("OK: rpc_key of the client in the shared instance's config: no RPC errors, the node's message validated")
    else:
        print(f"OK: rpc_key of the client in the shared instance's config: no RPC errors (RNS {RNS.__version__} "
              "clients take no known identities from the shared instance, the message stays unverified)")
    silent = results[("fixed", "silent")]
    if "GOT content=Hello_Sideband" not in silent or "path requested" not in silent:
        fail("no announce from the client: expected path request, answer and delivery\n" + silent)
    print("OK: without the client's announce the node's path request is answered through the shared instance")
    for run in results.values():
        if "OUTBOUND delivered=True" not in run or "via=link verified" not in run:
            fail("client DIRECT to the node not delivered\n" + run)
    print("OK: the client delivers DIRECT to the node through the shared instance (link, verified)")
    sys.stdout.flush()
    os._exit(0)


if __name__ == "__main__":
    main()
