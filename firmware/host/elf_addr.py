"""Map code addresses (e.g. a HardFault pc/lr) to functions of an ARM ELF, without binutils.

Reads the ELF32 little-endian symbol table, finds the FUNC symbol that contains each
address (Thumb bit ignored) and demangles C++ names with c++filt when available.
Addresses below 0x26000 lie in the MBR/SoftDevice, above the image end in no function.

Usage (from the project root):
  python3 firmware/host/elf_addr.py firmware/.build/t114/t114.ino.elf 0x3a3d8 0x41e27 ...
"""
import shutil
import struct
import subprocess
import sys


def functions(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        sys.exit("expected a 32-bit little-endian ELF")
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x2E)
    sections = [struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for sh in sections:
        if sh[1] != 2:  # SHT_SYMTAB
            continue
        strtab = sections[sh[6]]
        for off in range(sh[4], sh[4] + sh[5], 16):
            name, value, size, info, _, _ = struct.unpack_from("<IIIBBH", data, off)
            if info & 0xF != 2 or not size:  # STT_FUNC with a size
                continue
            start = strtab[4] + name
            label = data[start:data.index(b"\0", start)].decode()
            out.append((value & ~1, size, label))
    return sorted(out)


def demangle(names):
    tool = shutil.which("c++filt")
    if not tool or not names:
        return names
    result = subprocess.run([tool], input="\n".join(names), capture_output=True, text=True)
    lines = result.stdout.splitlines()
    return lines if len(lines) == len(names) else names


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    table = functions(sys.argv[1])
    hits = []
    for arg in sys.argv[2:]:
        address = int(arg, 16) & ~1
        found = next((f for f in table if f[0] <= address < f[0] + f[1]), None)
        hits.append((address, found))
    names = demangle([f[2] for _, f in hits if f])
    names = iter(names)
    for address, found in hits:
        if found:
            print(f"0x{address:08x}  {next(names)} +0x{address - found[0]:x} (size 0x{found[1]:x})")
        elif address < 0x26000:
            print(f"0x{address:08x}  MBR/SoftDevice (no symbols)")
        else:
            print(f"0x{address:08x}  no function")


if __name__ == "__main__":
    main()
