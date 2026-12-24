#!/bin/bash
# tools/backend_test/run.sh -- the backend interface checked on Linux's software drivers (Mesa's
# llvmpipe and lavapipe, Vulkan's validation layer): the same checks for OpenGL and Vulkan.
# needs: gcc, xvfb, x11-apps, mesa-vulkan-drivers, vulkan-validationlayers, libSDL2 and SDL2's headers (SDL_INC)
cd "$(dirname "$0")"; R=../..; O=${O:-/tmp/backend_test}; mkdir -p "$O"
INC="-I$R/render -I$R/third_party/glad/include -I$R/third_party/vulkan -I$R/third_party/volk -I${SDL_INC:-/tmp/sdlm/SDL2-2.30.9/i686-w64-mingw32/include/SDL2}"
gcc -w -O1 -g -DVK_NO_PROTOTYPES $INC -o "$O/targets" targets.c stub.c $R/render/backend.c $R/render/backend_gl.c $R/render/backend_vk.c \
	$R/render/vk_device.c $R/render/vk_window.c $R/third_party/glad/src/gl.c $R/third_party/volk/volk.c \
	/usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 -lm -lpthread -ldl || exit 1
fail=0
for b in "gl" "vk"; do
	echo "=== $b"
	RECOMP_VK_DEBUG=1 VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT timeout 120 xvfb-run -a -s "-screen 0 1280x720x24" "$O/targets" $b "$PWD/shot.sh" > "$O/$b.txt" 2>&1 || fail=1
	grep -q "VALIDATION" "$O/$b.txt" && fail=1
	grep -E "FAIL|VALIDATION|warning|error|checks|screen:|^(GL|VK|Vulkan):" "$O/$b.txt" | head -${LINES_MAX:-40}
done
exit $fail
