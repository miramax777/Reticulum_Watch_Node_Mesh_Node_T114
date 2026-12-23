"""Syntax/type check of a Zephyr app source with the host gcc, without an ARM toolchain.

Reuses the exact compile command of an existing Zephyr build (compile_commands.json),
drops ARM-only flags and the cross compiler's builtin headers, and runs `gcc -fsyntax-only`.
Intended for a Linux sandbox that cannot run the macOS ARM toolchain in firmware/.build.

A host-vs-target #error from cmsis_core_m.h is expected and ignored. Only diagnostics in
the checked source count. This is not a replacement for the real ARM build on the Mac.

Usage (from the project root):
  python3 firmware/host/zephyr_syntax_check.py [build_dir] [source]
  defaults: firmware/.build/zephyr-t114-r3  firmware/zephyr/src/main.c
"""
import json
import os
import shlex
import subprocess
import sys

firmware = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
build = sys.argv[1] if len(sys.argv) > 1 else os.path.join(firmware, ".build", "zephyr-t114-r3")
source = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(firmware, "zephyr", "src", "main.c"))

entries = json.load(open(os.path.join(build, "compile_commands.json")))
entry = next(e for e in entries if e["file"].endswith("src/main.c"))
command = entry.get("command") or " ".join(shlex.quote(a) for a in entry["arguments"])
# compile_commands.json holds the Mac's absolute paths; map them onto this checkout.
mac_firmware = entry["file"].split("/zephyr/src/main.c")[0]
command = command.replace(mac_firmware, firmware)

args = shlex.split(command)
out = ["gcc"]
i = 1
while i < len(args):
    a = args[i]
    if a in ("-o", "-MF", "-MT", "-MQ"):
        i += 2
        continue
    if a in ("-c", "-MD", "-MMD"):
        i += 1
        continue
    if a == "-isystem" and "arm-none-eabi" in args[i + 1] and args[i + 1].endswith("/include"):
        i += 2  # cross gcc builtin headers; the host gcc provides its own
        continue
    if a.startswith(("-m", "--specs", "-fmacro-prefix", "--sysroot")) or a.endswith("src/main.c"):
        i += 1
        continue
    out.append(a)
    i += 1

host_include = subprocess.run(["gcc", "-print-file-name=include"], capture_output=True, text=True).stdout.strip()
out += ["-iquote", os.path.join(firmware, "zephyr", "src"), "-isystem", host_include,
        "-fsyntax-only", "-Wall", "-Wextra", "-Wno-unused-parameter", "-D__arm__", source]
result = subprocess.run(out, capture_output=True, text=True)
name = os.path.basename(source)
own = [line for line in result.stderr.splitlines() if name in line and ("error" in line or "warning" in line)]
for line in own:
    print(line)
print(f"{name}: {len(own)} diagnostics" + ("" if own else " (OK)"))
sys.exit(1 if own else 0)
