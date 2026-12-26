#!/bin/bash
# tools/record_test/run.sh -- checks render/vk_record.c, the Vulkan backend's command thread: millions of
# random commands against a stand-in for Vulkan, with a quick reader, a slow one (the ring fills) and
# none, and under the thread sanitizer. Needs gcc, SDL2 and its headers (SDL_INC, as backend_test's).
cd "$(dirname "$0")"; R=../..; O=$(mktemp -d)
INC="-I$R/render -I$R/third_party/vulkan -I$R/third_party/volk -I${SDL_INC:-/tmp/sdlm/SDL2-2.30.9/i686-w64-mingw32/include/SDL2}"
SRC="test.c $R/render/vk_record.c $R/third_party/volk/volk.c /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 -lm -lpthread -ldl"
gcc -w -O2 -DVK_NO_PROTOTYPES $INC -o "$O/t" $SRC && gcc -w -O1 -g -fsanitize=thread -DOWN_ATOMICS -DVK_NO_PROTOTYPES $INC -o "$O/ts" $SRC || exit 1
bad=0
"$O/t" 20000000 || bad=1
"$O/t" 3000000 slow || bad=1
RECOMP_VK_THREAD=0 "$O/t" 20000000 || bad=1
setarch -R "$O/ts" 2000000 2>&1 | tail -40; [ "${PIPESTATUS[0]}" = 0 ] || bad=1
setarch -R "$O/ts" 500000 slow 2>&1 | tail -40; [ "${PIPESTATUS[0]}" = 0 ] || bad=1
exit $bad
