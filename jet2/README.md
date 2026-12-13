# Jet2, as the port builds it

From [jet2decomp](https://github.com/2Jet2Set/jet2decomp), the Jet Set Radio Future decompilation,
at commit `a99f36863a57c0bcd147a6ecded3bb41e7ca2653` (also in `../JET2_COMMIT`). Released under CC0
(`LICENSE`).

Kept here: the game (`src/JSRF`), MUSASHI (`src/MUSASHI`), CRI's ADX (`src/CRI`) and the fold
headers (`src/fold.h`, `src/foldend.h`), with the port's changes applied (each marked `port:`).

Left out:
- `src/XDK`, Microsoft's libraries as decompiled. The port builds 29 of their files (Direct3D and
  one XGraphics file); `tools/jet2.sh fetch` takes them from upstream at the same commit and
  applies the port's changes to them from `xdk.patch`.
- The files the port does not build: the stand-in units of the original's link (`fold_*.cpp`,
  `unwind_*`), the game's own `main` (`JSRF/Jet2.cpp`, which `host/main.cpp` replaces) and MUSASHI's
  two assembly units (`src/MUSASHI/MatrixStack.cpp` replaces them). `JSRF/aliases.asm` and
  `CRI/data_00269A40.asm` are kept: `tools/folded.py` and `tools/commons.py` read them.
- Jet2's documents, tools, tests and build configuration.
