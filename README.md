<div align="center">

# Jet Set Radio Future: native port (experimental)

**The game built from its decompiled source code, instead of translated from the Xbox program.**

![Status](https://img.shields.io/badge/status-experimental-red)
![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011%20(x86)-0078D6?logo=windows&logoColor=white)
![Bring your own game](https://img.shields.io/badge/game%20files-not%20included-lightgrey)

</div>

> [!CAUTION]
> **This is an experiment, not a way to play the game.** If you want to play Jet Set Radio
> Future on PC, use the recomp on the `main` branch: it has been played from start to finish
> and has the launcher, the settings and the fixes. The native port is a different approach
> at an early stage. It reaches the title screen, the menus and the stages, and you can
> skate, but it has had only a few hours of testing. Expect crashes, freezes, missing or wrong
> graphics, and things that simply don't work yet. There are no releases. Saves made here may
> not be compatible with anything else. Nothing here is supported.

> [!IMPORTANT]
> **You need your own copy of the game.** No game files are in this repository. The port reads
> the game's data (models, textures, sound, music) from your copy of the disc.

> [!NOTE]
> **Made with AI.** The port's code was written by Claude (Anthropic's AI), directed and tested
> by Miggas.

## Contents

1. [What this is](#1-what-this-is)
2. [Expected gains](#2-expected-gains)
3. [What works and what doesn't](#3-what-works-and-what-doesnt)
4. [Building it](#4-building-it)
5. [Running it](#5-running-it)
6. [Settings (jsrf_port.ini)](#6-settings-jsrf_portini)
7. [How it's put together](#7-how-its-put-together)
8. [Credits and licences](#8-credits-and-licences)

---

## 1. What this is

The recomp on `main` takes the Xbox program and translates its machine code into C, one
instruction at a time. That C keeps the Xbox's registers as variables and sends every memory
access through a translation layer. It works, but the code it produces isn't the game's code
as anyone wrote it, and it does a lot more work than the original did.

The native port starts from the other end: the **Jet2 decompilation**, a project that rewrote
the game's code as readable C++, function by function, to match the original program. The port
compiles that source directly for the PC, with Zig/clang, and replaces the Xbox underneath it
(the kernel, files, threads, controllers, sound and display) with PC code. The game's logic
then runs as ordinary compiled code.

## 2. Expected gains

These are **goals, not results**. None of them has been measured yet, and the port does not
outperform the recomp today.

- **Speed.** The recomp's cost is mostly translation: every Xbox instruction becomes several
  operations on emulated registers and translated memory. Compiled from source, the game's
  logic runs at normal native speed and the compiler can optimise across whole functions. The
  original ran on a 733 MHz Pentium III, so the game's own work should be close to free on a
  modern PC. Today most of the remaining cost is in drawing (see the next point), so the gain
  won't show until that changes.
- **Drawing without the middle man.** For now the port still draws the way the recomp does:
  the Xbox's Direct3D library writes commands for the Xbox's GPU, and the renderer reads them
  back and turns them into OpenGL. The plan is to have the game's Direct3D calls go straight
  to the renderer (Vulkan or OpenGL), with no Xbox GPU commands in between. That is
  where the largest gain is expected: less CPU per frame, lower latency, and fewer of the
  graphics workarounds that decoding requires.
- **Readable, changeable code.** Fixes and mods can change the game's own functions in C++,
  instead of patching translated code at Xbox addresses. Widescreen, the camera, higher frame
  rates and bug fixes become ordinary code changes.
- **Easier to debug.** A crash points at a named function and source line, not at a
  translated address.
- **Other platforms later.** For now it's a 32-bit Windows program. Linux (and with it the Steam
  Deck) should follow. A 64-bit build needs the places where the game stores pointers in 32-bit
  data found and widened first.

What it does **not** change: the game itself. It plays, looks and sounds like the Xbox
version, with the recomp's renderer and its higher resolutions on top.

## 3. What works and what doesn't

**Working:**
- Boots to the title screen, menus, stage loading and play.
- 3D graphics with Vulkan (the default) or OpenGL, at up to 8× resolution.
- Controllers (XInput) and the keyboard.
- Sound effects, voices and music, with the sewer stages' echo.
- Window, full screen, scale and volume settings.

**Not working or not tested:**
- Most of the game: only the first stages have been played, briefly.
- Freezes and crashes: some were fixed, more are likely.
- Saves: barely tested.
- Linux and the Steam Deck: not built yet.
- Everything the recomp adds on top of the game (launcher, widescreen, camera options, photo
  mode, mods, the game-specific fixes): none of it is here.
- Vulkan: OpenGL only.

The plan, the decisions behind it and a record of each build's fixes are in
[`PORT_PLAN.md`](PORT_PLAN.md).

## 4. Building it

The port builds on Linux and produces a Windows program, the same way the recomp's Windows
build does.

You need:
- [Zig](https://ziglang.org) (0.13 or newer), which provides the C/C++ compiler and linker.
- Git and internet access the first time: the build fetches the Jet2 decompilation from
  GitHub (see [How it's put together](#7-how-its-put-together)).
- SDL2 2.30's MinGW development package, unpacked; point `SDL_I686` at its `i686-w64-mingw32`
  folder.
- Python 3 and Bash.

```sh
SDL_I686=/path/to/SDL2-2.30.9/i686-w64-mingw32 port/build_port.sh /path/to/zig build
```

The result is `build/jsrf_port.exe` (with its `.pdb` for debugging). `CLEAN=1` rebuilds
everything; `OPT=-O0` builds without optimisation.

## 5. Running it

1. Put `jsrf_port.exe` in a folder together with the game's files: `default.xbe` and the
   `Media` folder from your disc. You can also set `JSRF_GAME_DIR` to the game's folder.
2. Run `jsrf_port.exe`.

The keyboard works as the first controller, with a controller connected or not:

| Key | Controller |
| --- | --- |
| WASD or arrows | Left stick |
| I J K L | Right stick (camera) |
| Space | A |
| Shift | B |
| X | X |
| C | Y |
| Q / E | White / Black (LB / RB) |
| Z / V | Left / right trigger |
| F / G | Left / right stick click |
| Enter | Start |
| Esc or Backspace | Back (pause menu) |

Everything the port does is written to `jsrf_port.log` next to the program. If something goes
wrong, that file is what's needed to find out why.

## 6. Settings (jsrf_port.ini)

Written next to the program with its defaults the first time it runs; options added in later
builds are added to an existing file with their defaults.

| Setting | Values | What it does |
|---|---|---|
| `[video] renderer` | `vulkan`, `opengl` | What draws the game; the picture is the same. Vulkan uses less of the processor. Where it can't be used, OpenGL is. |
| `[video] scale` | `auto`, `1`–`8` | The 3D is drawn at 640×480 times this, and the window opens at that size (shrunk to fit the desktop). `auto` picks the largest that fits your screen. |
| `[video] fullscreen` | `0`, `1` | Start in full screen. F11 or Alt+Enter switch at any time. |
| `[video] render_thread` | `1`, `0` | Vulkan only: its commands are recorded on a thread of their own, which takes work off the game's. `0` does it all on the game's thread. |
| `[video] keep_vertices` | `1`, `0` | Models that don't change stay on the graphics card instead of being copied to it for every draw. `0` copies them all, to compare if one ever shows an old shape. |
| `[sound] volume` | `0.0`–`4.0` | Overall sound level (`0.5` by default). |
| `[game] skip_intro` | `0`, `1` | Skip the logos and the warning screen at start, straight to the title. |
| `[debug] menu` | `0`, `1` | `1` gives the pause menu a Debug page. Its Collision View shows what the stage collides with in place of its models, tiled with each surface's name and colour; its Rails draws a line along every grind rail: amber metal, blue concrete, pink cable; wide with a white middle for the 500-point ones, dashed for those with the half-pipe edge's flag, which some plain railings have too. Its Zones draws the places that set something off (warps, triggers, camera areas), each with its name. Save Spot keeps the player's place and facing in the stage, one for each stage, and Jump Back puts the player there again, also after the game was closed (`[spots]` in the ini). |
| `[debug] info` | `0`, `1` | `1` shows a box with the frame rate, the stage, mission, and the player's place, state and surface. The Debug page's Information row sets it too. |
| `[debug] named_logs` | `0`, `1` | `1` keeps each run's log, named by the renderer and when the game started (`jsrf_port_vk_2026-12-25_12-18-00.log`). |
| `[debug] profile` | `0`, `1` | For work on the port: `1` writes where the game's main thread spends its time to `jsrf_profile_<when>.bin`, from each Resume in the pause menu until the menu is opened again, at most five minutes (read with `tools/profile.py`). Add the line yourself. |

The recomp's renderer and sound switches (`RECOMP_*` environment variables, see
[DEBUG.md](../DEBUG.md)) mostly work here too, and override the file.

## 7. How it's put together

| Folder | What's in it |
|---|---|
| `jet2/` | The Jet2 decompilation (CC0) at the commit in `JET2_COMMIT`: the game, MUSASHI and CRI, with the port's changes made in the files (few, small, marked `// port:`); `jet2/README.md` says what is kept. Microsoft's libraries (`jet2/src/XDK`) are neither in this repository nor built: the port's own Direct3D (`src/D3D`) and Xbox layer (`host/`) take their place. |
| `host/` | The PC side: the entry point, the Xbox kernel and XAPI functions the game calls (memory, files and drive letters, threads, events, controllers), DirectSound and its mixer, settings, the log and crash reports. |
| `src/` | Replacements for parts of the game that can't be used as they are, and the port's own Direct3D (Xbox) in `src/D3D`, which the game calls in place of Microsoft's library. |
| `include/` | The headers the game's code sees in place of the Xbox SDK's, written from what the code uses. |
| `render/` | The renderer (Vulkan and OpenGL), its backend interface and the window, from JSRF-Recomp's xboxrecomp, renamed and trimmed for the port. |
| `third_party/` | glad, stb, SMAA and the NiseJSRF font (`NOTICE`). |

## 8. Credits and licences

- [Jet2](https://github.com/2Jet2Set/jet2decomp), the Jet Set Radio Future decompilation (CC0), which
  this port is built from.
- [sp00nznet's xboxrecomp](https://github.com/sp00nznet/xboxrecomp) (MIT), by way of JSRF-Recomp,
  for the renderer and window in `render/` (`NOTICE`).
- [andeecollard's jsrf-recomp](https://github.com/andeecollard/jsrf-recomp) (MIT) for the
  DirectSound mixer the port plays its sound through (`host/dsound_host.c`; `NOTICE`).
- [SDL2](https://libsdl.org) (zlib) and [Zig](https://ziglang.org) (MIT).
- Everything else is as in the main [README](../README.md#10-credits-and-licences).

*Jet Set Radio Future* is © SEGA. Xbox is a trademark of Microsoft. This project is not
affiliated with either.
