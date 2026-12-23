"""Compare the compiled target algorithms to the installed Python implementation.

Arguments: one or more host programs that print "<identity> <lxmf.delivery>" for the
public fixture bytes(range(64)): address_vector (firmware code with Arduino Crypto) and,
if built, rns_vector (microReticulum with the firmware's key preparation).
"""
import subprocess
import sys

import RNS

node = RNS.Identity(create_keys=False)
assert node.load_private_key(bytes(range(64)))
destination = RNS.Destination.hash(node, "lxmf", "delivery")
expected = f"{node.hash.hex()} {destination.hex()}"
for program in sys.argv[1:]:
    actual = subprocess.check_output([program], text=True).strip().splitlines()[-1]
    if actual != expected:
        sys.exit(f"RNS mismatch for {program}: {actual} != {expected}")
    print(f"OK: RNS {RNS.__version__} identity and lxmf.delivery match {program.rsplit('/', 1)[-1]} ({expected})")
