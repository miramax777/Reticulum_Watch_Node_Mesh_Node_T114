"""Syntax/type check of the T114 Arduino sketch sources with the host g++, without an ARM toolchain.

Reuses the compile flags of an existing arduino-cli build (compile_commands.json), drops
ARM-only flags, maps the Mac paths onto this checkout and runs `g++ -fsyntax-only`.
All library folders of the Heltec BSP are added to the include path, so newly included
BSP libraries (InternalFileSystem, Bluefruit52Lib, ...) resolve even if the old build
did not use them. Only diagnostics in the checked sources count.
On a 64-bit host the BSP headers themselves report errors (pointer-to-uint32_t casts in
nrfx, `#error "Not supported."` in nrf_gpio.h). They are expected and ignored; g++ keeps
parsing, so types and calls in the checked sources are still verified (SYNTAX_VERBOSE=1
shows all of them). This is not a replacement for the real ARM build on the Mac.

Usage (from the project root):
  python3 firmware/host/arduino_syntax_check.py [build_dir] [source ...]
  defaults: firmware/.build/t114  firmware/t114/*.cpp
"""
import glob
import json
import os
import shlex
import subprocess
import sys

firmware = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
build = sys.argv[1] if len(sys.argv) > 1 else os.path.join(firmware, ".build", "t114")
sources = [os.path.abspath(s) for s in sys.argv[2:]] or sorted(glob.glob(os.path.join(firmware, "t114", "*.cpp")))
sketch_dir = os.path.dirname(sources[0])

entries = json.load(open(os.path.join(build, "compile_commands.json")))
entry = next(e for e in entries if "/sketch/" in e["file"] and e["file"].endswith(".cpp"))
command = entry.get("command") or " ".join(shlex.quote(a) for a in entry["arguments"])
# compile_commands.json holds the Mac's absolute paths. The BSP is reached there through
# a sketchbook symlink to .build/heltec-sdk, which does not resolve in this checkout.
mac_firmware = entry["directory"]
bsp_link = mac_firmware + "/.build/sketchbook/hardware/heltec/nrf52"
# tools/CMSIS inside the BSP is also a Mac symlink, into the Arduino data folder.
cmsis = os.path.join(firmware, ".build", "arduino-data", "packages", "Heltec_nRF52", "tools", "CMSIS", "5.7.0")
command = command.replace(bsp_link + "/tools/CMSIS", cmsis)
command = command.replace(bsp_link, os.path.join(firmware, ".build", "heltec-sdk"))
command = command.replace(mac_firmware, firmware)

args = shlex.split(command)
flags = []
i = 1
while i < len(args):
    a = args[i]
    if a in ("-o", "-MF", "-MT", "-MQ", "-u", "--param"):
        i += 2
        continue
    if a in ("-c", "-MD", "-MMD", "-nostdlib", "-g") or a.endswith((".cpp", ".c", ".ino")):
        i += 1
        continue
    if a.startswith(("-m", "--specs", "-fmacro-prefix", "--sysroot")):
        i += 1
        continue
    flags.append(a)
    i += 1

bsp_libraries = os.path.join(firmware, ".build", "heltec-sdk", "libraries")
for src in sorted(glob.glob(os.path.join(bsp_libraries, "*", "src"))):
    flags += ["-I", src]
flags += ["-iquote", sketch_dir, "-fsyntax-only", "-Wall", "-Wextra",
          "-Wno-unused-parameter", "-D__arm__", "-x", "c++"]
# EXTRA_FLAGS="-D__thumb__" also checks Thumb-only code (inline asm text is not assembled).
flags += shlex.split(os.environ.get("EXTRA_FLAGS", ""))

failed = 0
for source in sources:
    result = subprocess.run(["g++", *flags, source], capture_output=True, text=True)
    name = os.path.basename(source)
    if os.environ.get("SYNTAX_VERBOSE"):  # also show diagnostics from BSP headers
        print("\n".join(l for l in result.stderr.splitlines() if "error" in l or "warning" in l))
    own = [line for line in result.stderr.splitlines()
           if os.path.basename(line.split(":", 1)[0]) == name and ("error" in line or "warning" in line)]
    fatal = [line for line in result.stderr.splitlines() if "fatal error" in line]
    for line in own + [f for f in fatal if f not in own]:
        print(line)
    count = len(own) + len([f for f in fatal if f not in own])
    print(f"{name}: {count} diagnostics" + ("" if count else " (OK)"))
    failed |= bool(count)
sys.exit(1 if failed else 0)
