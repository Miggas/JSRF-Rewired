#!/bin/bash
# tools/pads_test/run.sh [zig] -- builds and runs the test (64-bit, with the system's SDL2)
set -e
HERE=$(cd "$(dirname "$0")" && pwd); ZIG=${1:-zig}; O=$(mktemp -d)
"$ZIG" cc -target x86_64-linux-gnu -w -I"${SDL_INCLUDE:-/tmp/sdlm/SDL2-2.30.9/x86_64-w64-mingw32/include/SDL2}" "$HERE/test.c" "$HERE/../../host/pads.c" "${SDL_LIB:-/usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0}" -o "$O/test"
SDL_VIDEODRIVER=dummy "$O/test"
