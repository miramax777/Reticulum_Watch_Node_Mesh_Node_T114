"""Verify the application-only UF2 address range, block ordering and vector table.

The application ends below the ring log at 0xDE000 (t114.ld; queue banks at 0xEB000).
"""
import hashlib
from pathlib import Path
import struct
import sys

path = Path(sys.argv[1])
data = path.read_bytes()
if not data or len(data) % 512:
    sys.exit("Invalid UF2 length")
pages = len(data) // 512
last = 0
for index in range(pages):
    block = data[index*512:(index+1)*512]
    magic, magic2, flags, addr, size, number, count, family = struct.unpack_from("<8I", block)
    if (magic, magic2, flags, family, block[-4:]) != (
            0x0A324655, 0x9E5D5157, 0x2000, 0xADA52840, b"0o\xb1\x0a"):
        sys.exit(f"Invalid UF2 header on block {index}")
    if (number != index or count != pages or size != 256 or addr < 0x26000
            or addr + size > 0xDE000 or (index and addr < last)):
        sys.exit(f"Invalid application range on block {index}")
    if index == 0:
        sp, reset = struct.unpack_from("<II", block, 32)
        if addr != 0x26000 or not (0x20006000 < sp <= 0x20040000 and sp % 8 == 0
                                   and reset & 1 and addr <= reset < 0xDE000):
            sys.exit("Invalid initial vectors")
    last = addr + size
print(f"OK: {pages} UF2 blocks, app range [0x26000, {last:#x}), sha256 {hashlib.sha256(data).hexdigest()}")
