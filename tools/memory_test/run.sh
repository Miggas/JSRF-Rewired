#!/bin/sh
# Checks host/memory.c against plain byte loops, every size and overlap up to 300 bytes, and times it.
# Needs gcc with 32-bit libraries (-m32); M=-m64 without.
cd "$(dirname "$0")" && O=$(mktemp -d) &&
sed 's/^NO_CALLS \(void \*\|int \)mem\(move\|cpy\|set\|cmp\)(/\1port_mem\2(/; s/return memmove(/return port_memmove(/' ../../host/memory.c > "$O/port.c" &&
gcc ${M:--m32} -O2 -msse2 -fno-builtin -fno-tree-loop-distribute-patterns -w "$O/port.c" test.c -o "$O/test" && "$O/test"
