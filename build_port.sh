#!/bin/bash
# port/build_port.sh -- builds the native port: jsrf_rewired.exe (Windows, x86) or, with TARGET=linux,
# jsrf_rewired (Linux, x86 32-bit), from the decompilation's game, MUSASHI and CRI sources (jet2/src), our
# replacements (src), the host (host) and its side of the system (os/win, os/linux).
# usage: port/build_port.sh [zig] [build dir]      (CLEAN=1 rebuilds everything; OPT=-O0 for debugging)
# Zig 0.13.0, as the mod tool downloads it (pip install ziglang==0.13.0): the builds sent were made
# with it (0.17's clang refuses the renderer's GLintptr/intptr_t mix; after another version, CLEAN=1).
# SDL2 2.30.9's MinGW build in SDL_I686 (its headers for Linux too, which links SDL_I386: a 32-bit
# libSDL2-2.0.so.0 that needs nothing but the C library, shipped beside the program, as SteamOS has none:
# the one in PyPI's pysdl2-dll 2.32.10 for manylinux2014_i686 is).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ZIG=${1:-$HERE/../deps/zig/ziglang/zig}
[ -x "$ZIG" ] || ZIG=zig
B=${2:-$HERE/build}
OPT=${OPT:--O2}
TARGET=${TARGET:-windows}
[ "$CLEAN" = 1 ] && rm -rf "$B"
mkdir -p "$B/o"

# Jet2 is kept in jet2/ (the game, MUSASHI, CRI); Microsoft's libraries are neither kept nor built:
# the port's own Direct3D (src/D3D) and Xbox layer (host/) take their place
python3 "$HERE/tools/stubs.py" "$HERE" > /dev/null

# The game's code sees our headers only (port/include: the Xbox SDK's, port/include/vc7: a C++ library
# with Visual C++ 7's layouts). Float maths as SSE with no contraction, so results match the original's;
# no strict aliasing, as the decompiled code reads one type through another.
# -fno-auto-import: a global is addressed directly. Without it MinGW's clang loads an extern global's
# address from a .refptr slot into a spare register, and in the decomp's MS inline asm (naked
# functions above all) that register is not spare: SetRenderState_Simple clobbered esi, the shadow and
# light helpers their fastcall arguments.
COMMON="-target x86-windows-gnu -DJSRF_PORT -fms-extensions -fno-auto-import -w $OPT -msse2 -mfpmath=sse -ffp-contract=off \
 -fno-strict-aliasing -fwrapv -fno-omit-frame-pointer -fno-delete-null-pointer-checks -I$HERE/include -I$HERE/jet2/src"
CXX="-nostdinc++ -I$HERE/include/vc7 -Xclang -fno-wchar -include $HERE/include/port_prelude.h"
CC="-x c -std=gnu89 -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-pointer-types"
# The game's own units (src/JSRF) were built with /Zp4: structures packed to 4 bytes (Jet2's
# config/project.json, flags_game). MUSASHI and CRI keep the default of 8.
GAME="-fpack-struct=4"
# The renderer (C, render/): its own headers, glad and SDL2 (32-bit MinGW build: SDL_I686)
SDL=${SDL_I686:-/tmp/sdlm/SDL2-2.30.9/i686-w64-mingw32}
RCC="-target x86-windows-gnu -fno-auto-import -w $OPT -msse2 -mfpmath=sse -fno-omit-frame-pointer -I$HERE/render -I$HERE/third_party/glad/include -I$HERE/third_party/vulkan -I$HERE/third_party/volk -DVK_NO_PROTOTYPES -DVK_USE_PLATFORM_WIN32_KHR -I$SDL/include/SDL2"
# glslang (GLSL to SPIR-V, for Vulkan) and the renderer's file that calls it: ordinary C++, with zig's
# library; optimised whatever OPT says
GCC="-target x86-windows-gnu -std=c++17 -fno-auto-import -w -O2 -msse2 -fno-omit-frame-pointer -fno-rtti -fno-exceptions -DGLSLANG_OSINCLUDE_WIN32 \
 -DENABLE_SPIRV -DENABLE_OPT=0 -I$HERE/third_party/glslang -I$HERE/render -I$HERE/third_party/vulkan -I$HERE/third_party/volk -DVK_NO_PROTOTYPES"
OS=win
GLSLANG_NOT=Unix
if [ "$TARGET" = linux ]; then
	# Zig's clang itself, with Zig's headers for glibc: its "cc" would have the program position-independent,
	# which takes ebx, and the game's assembly uses that. The game sees os/linux/include's windows.h.
	# -malign-double, -mms-bitfields, -fshort-wchar: structures and text as on Windows (tools/layouts.py);
	# the renderer and os/linux talk to the system's libraries and keep Linux's own.
	OS=linux
	GLSLANG_NOT=Windows
	LIB=$(dirname "$(readlink -f "$(command -v "$ZIG")")")/lib
	SYS="--target=i686-linux-gnu -nostdinc -gline-tables-only -fno-pic -fno-stack-protector -D_FILE_OFFSET_BITS=64"
	for d in include libc/include/x86-linux-gnu libc/include/generic-glibc libc/include/x86-linux-any libc/include/any-linux-any; do SYS="$SYS -isystem $LIB/$d"; done
	COMMON="$SYS -malign-double -mms-bitfields -fshort-wchar -I$HERE/os/linux/include ${COMMON#-target x86-windows-gnu}"
	COMMON=${COMMON/-fno-auto-import /}
	RCC="$SYS -std=gnu17 -DPORT_LINUX -I$HERE/os/linux/include ${RCC#-target x86-windows-gnu -fno-auto-import}"
	RCC=${RCC/-DVK_USE_PLATFORM_WIN32_KHR /}
	GCC="-target x86-linux-gnu.2.31 ${GCC#-target x86-windows-gnu}"
	GCC=${GCC/-fno-auto-import /}; GCC=${GCC/-DGLSLANG_OSINCLUDE_WIN32/-DGLSLANG_OSINCLUDE_UNIX}
fi
export ZIG COMMON CXX CC RCC GCC B HERE TARGET

{
	cd "$HERE/jet2"
	find src/JSRF src/MUSASHI src/CRI \( -name "*.c" -o -name "*.cpp" \) | sed "s|^|$HERE/jet2/|"
	find "$HERE/src" "$HERE/host" "$HERE/os/$OS" \( -name "*.c" -o -name "*.cpp" \) $([ $OS = linux ] && echo ! -name folded.c)
	# the renderer (OpenGL, Vulkan) and the window, glad, volk and glslang
	ls "$HERE"/render/*.c
	echo "$HERE/third_party/glad/src/gl.c"
	echo "$HERE/third_party/volk/volk.c"
	echo "$HERE/render/vk_glsl.cpp"
	find "$HERE/third_party/glslang" -name "*.cpp" ! -path "*/$GLSLANG_NOT/*"
} | sort > "$B/sources.txt"

# objects built with other flags than these are stale (the file times can't tell)
echo "$COMMON $CXX $CC $GAME $RCC $GCC" > "$B/flags.new"
if ! cmp -s "$B/flags.new" "$B/flags.txt"; then rm -f "$B"/o/*.o; mv "$B/flags.new" "$B/flags.txt"; else rm -f "$B/flags.new"; fi

CLANG_C=cc CLANG_CXX=c++
[ "$TARGET" = linux ] && CLANG_C=clang CLANG_CXX=clang
export CLANG_C CLANG_CXX
FAIL=0
xargs -P "$(nproc)" -I{} bash -c '
	f={}; n=$(echo "${f#'"$HERE"'/}" | tr / _).o
	o="$B/o/$n"
	# up to date when the object is newer than its source and every header it read (the .d file)
	if [ -f "$o" ] && [ -f "$o.d" ] && [ "$o" -nt "$f" ]; then
		stale=0
		for h in $(sed "s/\\\\$//; s/^[^:]*://" "$o.d"); do [ "$h" -nt "$o" ] && { stale=1; break; }; done
		[ $stale = 0 ] && exit 0
	fi
	case "$f" in
	*/render/*.cpp|*/third_party/glslang/*) cmd="$ZIG c++ $GCC";;
	*/render/*|*/third_party/*|*/host/*.c|*/os/*.c) cmd="$ZIG $CLANG_C $RCC";;
	*/jet2/src/JSRF/*) cmd="$ZIG $CLANG_CXX $COMMON $CXX $GAME";;
	*.c) cmd="$ZIG $CLANG_CXX $COMMON $CC";;
	*) cmd="$ZIG $CLANG_CXX $COMMON $CXX";;
	esac
	$cmd -MMD -MF "$o.d" -c -o "$o" "$f" 2> "$o.err" || { echo "FAILED: $f"; cat "$o.err" | grep error: | head -5; exit 1; }
	rm -f "$o.err"' < "$B/sources.txt" || FAIL=1
[ $FAIL = 0 ] || { echo "compile failed"; exit 1; }
sed "s|^$HERE/||; s|/|_|g; s|^|$B/o/|; s|$|.o|" "$B/sources.txt" > "$B/objects.txt"
echo "compiled: $(wc -l < "$B/objects.txt") objects"

if [ "$TARGET" = linux ]; then
	# the names folded onto one body (src/folded.c): here a jump each to it, where both take their arguments
	# off the stack or both don't (the @ of __stdcall); os/linux/folded.cpp has the others
	python3 - "$HERE/src/folded.c" > "$B/folded.s" <<'PY'
import re, sys
for a, b in re.findall(r'alternatename:_([^=]+)=_([^"]+)"', open(sys.argv[1]).read()):
    (a, _, na), (b, _, nb) = a.partition('@'), b.partition('@')
    if na == nb:
        print(f'.globl {a}\n{a}: jmp {b}')
PY
	echo '.section .note.GNU-stack,"",@progbits' >> "$B/folded.s"
	"$ZIG" clang --target=i686-linux-gnu -c -o "$B/folded.o" "$B/folded.s"
	# _IO_stdin_used (os/linux/misc.c) has to be seen by glibc: without it, it takes the program for one from
	# before 1999 and gives it the stdio of then. The linker shows the libraries what one of them mentions:
	# this one does, and is of no other use (by its name the program asks for librt, a part of glibc, instead)
	echo '.globl _IO_stdin_used; .data; .long _IO_stdin_used; .section .note.GNU-stack,"",@progbits' | tr ';' '\n' > "$B/mentions.s"
	"$ZIG" cc -target x86-linux-gnu.2.31 -shared -nostdlib -Wl,-soname,librt.so.1 -o "$B/libmentions.so" "$B/mentions.s"
	# $ORIGIN: the library is found in the program's folder (Steam's own, where it sets a path to one, is taken
	# before it, and does as well)
	# glibc 2.31: what Steam's runtime and any system since 2020 have
	"$ZIG" c++ -target x86-linux-gnu.2.31 -no-pie -Wl,-rpath,'$ORIGIN' $OPT -g -o "$B/jsrf_rewired" $(cat "$B/objects.txt") "$B/folded.o" \
		"${SDL_I386:-/tmp/sdl32own/libSDL2-2.0.so.0}" "$B/libmentions.so" -lm -lpthread -ldl 2> "$B/link.txt" || { echo "link failed:"; head -60 "$B/link.txt"; exit 1; }
	if readelf -r "$B/jsrf_rewired" 2> /dev/null | grep -q R_386_COPY; then
		echo "a library's variable is copied into the program (os/linux/include/stdio.h):"; readelf -r "$B/jsrf_rewired" | grep R_386_COPY; exit 1
	fi
	echo "built $B/jsrf_rewired"
	exit 0
fi

# The icon
"$ZIG" rc -- "$HERE/art/jsrf_rewired.rc" "$B/icon.res" || { echo "the icon failed"; exit 1; }
# Large-address-aware: the Xbox's RAM is mapped at 0x80000000 and the GPU's registers at 0xFD000000
"$ZIG" c++ -target x86-windows-gnu $OPT -o "$B/jsrf_rewired.exe" $(cat "$B/objects.txt") "$B/icon.res" \
	"$SDL/lib/libSDL2.a" -lopengl32 -limm32 -lsetupapi -lversion -lole32 -loleaut32 -lshell32 -luuid -ladvapi32 \
	-lkernel32 -luser32 -lgdi32 -lwinmm -ldwmapi 2> "$B/link.txt" || { echo "link failed:"; head -60 "$B/link.txt"; exit 1; }
# lld quietly binds a __stdcall reference (_f@8) to a cdecl definition (_f): the stack would be
# unbalanced after every call, so it is an error here
if grep -q "Resolving _.*@[0-9]* by linking to" "$B/link.txt"; then
	echo "calling-convention mismatch:"; grep "Resolving" "$B/link.txt"; exit 1
fi
# set IMAGE_FILE_LARGE_ADDRESS_AWARE (0x20) in the PE header (zig's linker has no switch for it),
# and make it a Windows program (subsystem 2, no console window): it still starts at main, and its
# output goes to jsrf_rewired.log
python3 - "$B/jsrf_rewired.exe" <<'PY'
import struct, sys
f = open(sys.argv[1], 'r+b'); d = f.read(0x400)
pe = struct.unpack_from('<I', d, 0x3c)[0]; c = struct.unpack_from('<H', d, pe + 22)[0] | 0x20
f.seek(pe + 22); f.write(struct.pack('<H', c))
f.seek(pe + 24 + 68); f.write(struct.pack('<H', 2)); f.close()
PY
echo "built $B/jsrf_rewired.exe"
