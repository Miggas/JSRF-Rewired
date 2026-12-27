#!/bin/bash
# tools/backend_test/run.sh -- the backend interface checked on Linux's software drivers (Mesa's
# llvmpipe and lavapipe, Vulkan's validation layer): the same checks for OpenGL and Vulkan.
# SAMPLES=4 (draws), RECOMP_GL_MSAA=4 (renderer): the same into multisampled targets.
# needs: gcc, g++, xvfb, x11-apps, mesa-vulkan-drivers, vulkan-validationlayers, libSDL2 and SDL2's headers (SDL_INC)
cd "$(dirname "$0")"; R=$(cd ../.. && pwd); T=$PWD; O=${O:-/tmp/backend_test}; mkdir -p "$O/run" "$O/glslang"
INC="-I$R -I$R/render -I$R/third_party/glad/include -I$R/third_party/vulkan -I$R/third_party/volk -I${SDL_INC:-/tmp/sdlm/SDL2-2.30.9/i686-w64-mingw32/include/SDL2}"
export SETUPS=1
GCC="-w -O1 -std=c++17 -fno-rtti -fno-exceptions -DGLSLANG_OSINCLUDE_UNIX -DENABLE_SPIRV -DENABLE_OPT=0 -DVK_NO_PROTOTYPES -I$R/third_party/glslang $INC"
if [ ! -f "$O/libglslang.a" ]; then
	find "$R/third_party/glslang" -name "*.cpp" ! -path "*/Windows/*" | GCC="$GCC" O="$O" xargs -P "$(nproc)" -I{} bash -c 'g++ $GCC -c -o "$O/glslang/$(basename {}).o" {}' || exit 1
	ar rcs "$O/libglslang.a" "$O"/glslang/*.o
fi
g++ $GCC -c -o "$O/vk_glsl.o" $R/render/vk_glsl.cpp || exit 1
for t in ${TESTS:-targets draws show renderer}; do
	x=; [ $t = renderer ] && x="stub_render.c $R/render/setups.c $R/render/kept.c"
	gcc -w -O1 -g -DVK_NO_PROTOTYPES $INC -o "$O/$t" $t.c $x stub.c $R/render/backend.c $R/render/backend_gl.c $R/render/backend_vk.c \
		$R/render/vk_device.c $R/render/vk_record.c $R/render/vk_window.c $R/render/vk_draw.c $R/render/vk_pipeline.c $R/render/vk_shader.c $R/render/vk_post.c $R/render/present_options.c "$O/vk_glsl.o" "$O/libglslang.a" \
		$R/third_party/glad/src/gl.c $R/third_party/volk/volk.c /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 -lstdc++ -lm -lpthread -ldl || exit 1
done
cd "$(mktemp -d "$O/run/XXXX")"             # (an empty shader cache)
fail=0
for t in ${TESTS:-targets draws show renderer}; do for b in gl vk; do
	a="$T/shot.sh"; [ $t = renderer ] && a="$O/renderer.$b.px"; [ $t = draws ] && a=${SAMPLES:-1}; [ $t = show ] && a="$O/show.$b"
	echo "=== $t $b"
	RECOMP_VK_DEBUG=1 VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT timeout 300 xvfb-run -a -s "-screen 0 1280x720x24" "$O/$t" $b "$a" > "$O/$t.$b.txt" 2>&1 || fail=1
	grep -q "VALIDATION" "$O/$t.$b.txt" && fail=1
	grep -E "FAIL|VALIDATION|warning|error|checks|screen:|^(GL|VK|Vulkan):" "$O/$t.$b.txt" | cut -c1-${COLS:-400} | head -${LINES_MAX:-40}
	# once more with what that run wrote down made ahead and with vertices kept on the GPU: the same
	# pictures, and no draw that waits
	[ $t$b = renderervk ] && { AHEAD=1 KEPT=1 RECOMP_VK_DEBUG=1 timeout 600 xvfb-run -a "$O/renderer" vk "$O/renderer.vk2.px" > "$O/renderer.vk2.txt" 2>&1 || fail=1
		grep -E "FAIL|VALIDATION|known|Vulkan:" "$O/renderer.vk2.txt" | cut -c1-400; "$O/renderer" cmp "$O/renderer.vk.px" "$O/renderer.vk2.px" || fail=1; }
done; done
# the renderer's own pictures, one backend's against the other's
[[ "${TESTS:-renderer}" == *renderer* ]] && { echo "=== renderer, gl against vk"; "$O/renderer" cmp "$O/renderer.gl.px" "$O/renderer.vk.px" || fail=1; }
[[ "${TESTS:-show}" == *show* ]] && { echo "=== show, gl against vk"; python3 "$T/show.py" "$O/show.gl" "$O/show.vk" || fail=1; }
exit $fail
