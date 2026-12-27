#!/bin/bash
# tools/os_test/run.sh -- checks os/linux (test.c) as a 32-bit program. needs: gcc -m32
cd "$(dirname "$0")"; O=${O:-/tmp/os_test}; mkdir -p "$O/game"
# (a game folder is one with an XBE: a header and a title id are enough here)
python3 - "$O/game/Default.xbe" <<'PY'
import struct, sys
b = bytearray(0x200); b[:4] = b'XBEH'; struct.pack_into('<I', b, 0x104, 0x10000); struct.pack_into('<I', b, 0x118, 0x10180); struct.pack_into('<I', b, 0x188, 0x5345000A)
open(sys.argv[1], 'wb').write(b)
PY
gcc -m32 -msse2 -O2 -g -w -fno-strict-aliasing -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE '-D__stdcall=__attribute__((stdcall))' '-D__cdecl=' $CHECKS \
	-I../../os/linux/include -o "$O/t" test.c misc_part.c ../../os/linux/threads.c ../../os/linux/files.c ../../os/linux/ini.c ../../os/linux/arena.c ../../os/linux/text.c ../../os/linux/heap.c -lpthread || exit 1
JSRF_GAME_DIR="$O/game" timeout 120 "$O/t"
