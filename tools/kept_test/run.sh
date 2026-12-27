#!/bin/bash
# tools/kept_test/run.sh -- checks host/d3d_kept.c, which draws are made from vertices kept on the GPU, by
# drawing for a made-up game that changes its buffers in every way. Needs a gcc that makes 32-bit programs.
cd "$(dirname "$0")"; O=$(mktemp -d)
gcc -m32 -msse2 -w '-D__cdecl=' -O2 -g -fsanitize=undefined -fno-sanitize=pointer-overflow -Ishim -I../../host -I../../render -o "$O/t" test.c ../../host/d3d_kept.c ../../host/d3d_draw.c ../../host/write_watch.c && "$O/t" && "$O/t" 400
