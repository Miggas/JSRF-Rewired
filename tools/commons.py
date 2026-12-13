#!/usr/bin/env python3
"""port/tools/commons.py -- CRI's commons for our build.

Jet2 defines CRI's commons (the tentative definitions of its objects, which the original's linker
placed behind every object's .bss) in one MASM unit, CRI/data_00269A40.asm, as COMM directives.
Our toolchain has no MASM, so this writes them as C: one zeroed array per common, of its size,
aligned to 16 bytes where it is that large (the ADX work areas hold SSE data).

usage: commons.py <data_00269A40.asm> <output .c>"""
import re, sys

asm, dst = sys.argv[1:3]
rows = re.findall(r'^COMM\s+NEAR\s+_(\w+):BYTE:(\d+)', open(asm).read(), re.M)
with open(dst, 'w') as f:
    f.write("/* port/src/cri_commons.c -- written by port/tools/commons.py from CRI/data_00269A40.asm: CRI's\n"
            "   commons, each a zeroed array of its size. Do not edit. */\n")
    for name, size in sorted(rows):
        n = int(size)
        align = 16 if n >= 16 else 8 if n >= 8 else 4
        f.write(f"__declspec(align({align})) unsigned char {name}[{n}];\n")
print(f"{len(rows)} commons written")
