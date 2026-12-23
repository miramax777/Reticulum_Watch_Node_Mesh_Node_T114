"""The node's telemetry with every extra (15 Dec 2026), read back as Sideband reads it.

Argument: the host program gps_test (host/gps_test.cpp); `gps_test emit` prints the bytes
of one telemetry: position rounded to ~100 m with the speed switched off, battery 94 %
charging, temperature 27.25 °C, an information text with the status and the signal, heap
and ring use. Checked with umsgpack always, and with Sideband's own Telemeter
(sideband/sense.py) when SIDEBAND_SRC names Sideband's sbapp directory.
"""
import os
import struct
import subprocess
import sys

from RNS.vendor import umsgpack


def fail(message):
    print(message, file=sys.stderr, flush=True)
    sys.exit(1)


raw = bytes.fromhex(subprocess.run([sys.argv[1], "emit"], capture_output=True, text=True, check=True).stdout.strip())
if umsgpack.packb(umsgpack.unpackb(raw)) != raw:
    fail("telemetry is not packed as umsgpack would")
t = umsgpack.unpackb(raw)
loc = t[0x02]
values = [struct.unpack(f, b)[0] for f, b in zip(("!i", "!i", "!i", "!I", "!i", "!H"), loc[:6])]
expected = {
    0x01: 1797264490,
    0x04: [94, True, None],
    0x07: 27.25,
    0x0F: "В походе · RSSI -36 dBm SNR 12.0 dB",
    0x14: [["Heap", [178336, 59596]]],
    0x15: [["Ring", [49152, 3180]]],
}
if values != [39478000, -328000, 4780, 0, 5830, 11100] or loc[6] != 1797264482:
    fail(f"location {values} {loc[6]}")
for sid, value in expected.items():
    if t.get(sid) != value:
        fail(f"sensor {sid:#x}: {t.get(sid)!r}, expected {value!r}")
if set(t) != {0x01, 0x02, *expected}:
    fail(f"sensors {sorted(t)}")

sideband = os.environ.get("SIDEBAND_SRC")
if sideband and os.path.isfile(os.path.join(sideband, "sideband", "sense.py")):
    sys.path.insert(0, sideband)
    from sideband.sense import Telemeter
    telemeter = Telemeter.from_packed(raw)
    r = telemeter.read_all()
    location = r["location"]
    checks = [
        (location["latitude"], 39.478), (location["longitude"], -0.328), (location["altitude"], 47.8),
        (location["speed"], 0.0), (location["accuracy"], 111.0),
        (r["battery"]["charge_percent"], 94), (r["battery"]["charging"], True),
        (r["temperature"]["c"], 27.25), (r["information"]["contents"], expected[0x0F]),
    ]
    for got, want in checks:
        if got != want:
            fail(f"Sideband read {got!r}, expected {want!r}: {r}")
    for name, label, capacity, used in (("ram", "Heap", 178336, 59596), ("nvm", "Ring", 49152, 3180)):
        rendered = telemeter.sensors[name].render()["values"][0]
        if (rendered["label"], rendered["capacity"], rendered["used"]) != (label, capacity, used):
            fail(f"Sideband {name}: {rendered}")
    print("OK: Sideband's Telemeter reads the extended telemetry (position ~100 m, battery charging, temperature, "
          "status and signal text, heap and ring)")
else:
    print("OK: extended telemetry decodes as expected (SIDEBAND_SRC not set: Sideband's Telemeter not used)")
