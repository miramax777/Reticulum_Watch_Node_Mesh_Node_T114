#!/usr/bin/env python3
"""Codec2's quantiser tables as C sources, without building its generate_codebook tool.

Codec2 (1.2.0) makes codebook*.c at build time from the text files in src/codebook with a
small C program (src/generate_codebook.c), run through CMake. The firmware builds Codec2
without CMake (firmware/build-codecs.sh), so this script writes the same files: the same
text, checked byte for byte against generate_codebook's output on 21 Dec 2026.

    python3 codec2_codebooks.py <codec2>/src/codebook <output dir>

Text format (as generate_codebook reads it): numbers separated by anything that is not a
digit, '-' or '.'; the first two are k (dimension) and m (entries), then k*m values.
"""
import os
import re
import struct
import sys

# The tables and their files, as in Codec2 1.2.0's src/CMakeLists.txt.
TABLES = [
    ("codebook.c", "lsp_cb", ["lsp%d.txt" % i for i in range(1, 11)]),
    ("codebookd.c", "lsp_cbd", ["dlsp%d.txt" % i for i in range(1, 11)]),
    ("codebookjmv.c", "lsp_cbjmv", ["lspjmv1.txt", "lspjmv2.txt", "lspjmv3.txt"]),
    ("codebookge.c", "ge_cb", ["gecb.txt"]),
    ("codebooknewamp1.c", "newamp1vq_cb", ["train_120_1.txt", "train_120_2.txt"]),
    ("codebooknewamp1_energy.c", "newamp1_energy_cb", ["newamp1_energy_q.txt"]),
    ("codebooknewamp2.c", "newamp2vq_cb", ["codes_450.txt"]),
    ("codebooknewamp2_energy.c", "newamp2_energy_cb", ["newamp2_energy_q.txt"]),
]

HEADER = (
    "/* THIS IS A GENERATED FILE. Edit generate_codebook.c and its input */\n\n"
    "/*\n"
    " * This intermediary file and the files that used to create it are under \n"
    " * The LGPL. See the file COPYING.\n"
    " */\n\n"
    "#include \"defines.h\"\n\n"
)

NUMBER = re.compile(r"[-.0-9]")
FLOAT = re.compile(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?")


def numbers(text):
    """The numbers in the order generate_codebook's get_float() finds them."""
    pos = 0
    while True:
        start = NUMBER.search(text, pos)
        if not start:
            return
        match = FLOAT.match(text, start.start())
        if not match:  # strtod would not move: generate_codebook would loop forever
            raise ValueError("not a number at offset %d" % start.start())
        yield float(match.group(0))
        pos = match.end()


def as_float(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def load(path):
    with open(path) as f:
        values = numbers(f.read())
        k = int(as_float(next(values)))
        m = int(as_float(next(values)))
        table = [as_float(next(values)) for _ in range(k * m)]
    return k, m, table


def log2_rounded(m):
    # generate_codebook: (int)roundf(log(m) / log(2)); m is a power of two or close to it
    import math
    return int(math.floor(math.log(m) / math.log(2) + 0.5))


def render(name, files, directory):
    out = [HEADER]
    books = [load(os.path.join(directory, f)) for f in files]
    for index, (f, (k, m, table)) in enumerate(zip(files, books)):
        out.append("  /* %s */\n" % os.path.join(directory, f))
        out.append("#ifdef __EMBEDDED__\n")
        out.append("static const float codes%d[] = {\n" % index)
        out.append("#else\n")
        out.append("static float codes%d[] = {\n" % index)
        out.append("#endif\n")
        for i, value in enumerate(table):
            out.append("  %g" % value)
            if i < len(table) - 1:
                out.append(",")
            if (i + 1) % k == 0:
                out.append("\n")
        out.append("};\n")
    out.append("\nconst struct lsp_codebook %s[] = {\n" % name)
    for index, (f, (k, m, _)) in enumerate(zip(files, books)):
        out.append("  /* %s */\n" % os.path.join(directory, f))
        out.append("  {\n    %d,\n    %d,\n    %d,\n    codes%d\n  }" % (k, log2_rounded(m), m, index))
        out.append(",\n")
    out.append("  { 0, 0, 0, 0 }\n};\n")
    return "".join(out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    directory, target = sys.argv[1], sys.argv[2]
    os.makedirs(target, exist_ok=True)
    for filename, name, files in TABLES:
        with open(os.path.join(target, filename), "w") as f:
            f.write(render(name, files, directory))
    print("OK: %d Codec2 codebook sources in %s" % (len(TABLES), target))


if __name__ == "__main__":
    main()
