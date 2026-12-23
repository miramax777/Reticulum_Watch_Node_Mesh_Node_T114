"""Positions others send (20 Dec 2026), checked against Sideband's own code.

Argument: the host program gps_test (host/gps_test.cpp).
- `gps_test request <timebase>`: the fields of ASKLOC must be exactly what umsgpack packs for
  Sideband's request {FIELD_COMMANDS: [{TELEMETRY_REQUEST: [timebase, False]}]} (LXMF hashes
  the payload re-packed with umsgpack), and Sideband's handle_commands must read it.
- `gps_test parse <hex>`: telemetry packed by Sideband's own sensors (Location, Battery,
  Information) as Telemeter.packed() does must give the same position.
Sideband's sources: SIDEBAND_SRC names its sbapp directory (sideband/sense.py); without it
only the umsgpack part runs.
"""
import os
import subprocess
import sys

from RNS.vendor import umsgpack

FIELD_TELEMETRY, FIELD_COMMANDS, TELEMETRY_REQUEST = 0x02, 0x09, 0x01


def fail(message):
    print(message, file=sys.stderr, flush=True)
    sys.exit(1)


program = sys.argv[1]
for timebase in (0, 5, 200, 70000, 1797178090):
    raw = bytes.fromhex(subprocess.run([program, "request", str(timebase)], capture_output=True, text=True,
                                       check=True).stdout.strip())
    want = umsgpack.packb({FIELD_COMMANDS: [{TELEMETRY_REQUEST: [timebase, False]}]})
    if raw != want:
        fail(f"request {timebase}: {raw.hex()} != umsgpack {want.hex()}")
    commands = umsgpack.unpackb(raw)[FIELD_COMMANDS]
    # as Sideband's handle_commands reads it (sideband/core.py)
    for command in commands:
        if TELEMETRY_REQUEST not in command or type(command[TELEMETRY_REQUEST]) != list:
            fail(f"request {timebase}: {commands!r}")
        if int(command[TELEMETRY_REQUEST][0]) != timebase or command[TELEMETRY_REQUEST][1] is not False:
            fail(f"request {timebase}: {commands!r}")
print("OK: ASKLOC fields are what umsgpack packs for Sideband's telemetry request (timebase, not a collector request)")


def parse(raw):
    return subprocess.run([program, "parse", raw.hex()], capture_output=True, text=True, check=True).stdout.split()


sideband = os.environ.get("SIDEBAND_SRC")
if not (sideband and os.path.isfile(os.path.join(sideband, "sideband", "sense.py"))):
    print("SKIP: SIDEBAND_SRC not set, telemetry not packed by Sideband's own sensors")
    sys.exit(0)
sys.path.insert(0, sideband)
from sideband.sense import Battery, Information, Location, Sensor  # noqa: E402

cases = [
    # latitude, longitude, altitude, speed (km/h), bearing, accuracy, last_update, battery
    (39.478123, -0.328456, 47.8, 4.12, 270.5, 8.5, 1797264482, 64),
    (-33.868723, 151.209295, -12.34, 0.0, 0.0, 3.0, 1797264000, None),
    (90.0, -180.0, 8848.86, 120.5, 359.99, 655.35, 1797260000, 100),
]
for lat, lon, alt, speed, bearing, accuracy, updated, percent in cases:
    location = Location()
    location.data = {"latitude": lat, "longitude": lon, "altitude": alt, "speed": speed, "bearing": bearing,
                     "accuracy": accuracy, "last_update": updated}
    packed = {Sensor.SID_TIME: 1797264490, Sensor.SID_LOCATION: location.pack()}
    if percent is not None:
        battery = Battery()
        battery.data = {"charge_percent": percent, "charging": True, "temperature": None}
        packed[Sensor.SID_BATTERY] = battery.pack()
    info = Information()
    info.data = {"contents": "на месте"}
    packed[Sensor.SID_INFORMATION] = info.pack()
    raw = umsgpack.packb(packed)
    got = parse(raw)
    want = [str(int(round(lat, 6) * 1e6)), str(int(round(lon, 6) * 1e6)), str(int(round(alt, 2) * 1e2)),
            str(int(round(speed, 2) * 1e2)), str(int(round(bearing, 2) * 1e2)), str(int(round(accuracy, 2) * 1e2)),
            str(updated), "1797264490", str(percent if percent is not None else -1)]
    if got != want:
        fail(f"Sideband telemetry {packed!r}: node read {got}, expected {want}")
# no fix: Sideband packs the location as None
location = Location()
location.data = None
raw = umsgpack.packb({Sensor.SID_TIME: 1797264490, Sensor.SID_LOCATION: location.pack()})
if parse(raw) != ["none"]:
    fail(f"no location: {parse(raw)}")
print("OK: the node reads positions as Sideband's own Location, Battery and Information sensors pack them "
      "(north/south, east/west, negative altitude, extremes, no battery, no fix)")
