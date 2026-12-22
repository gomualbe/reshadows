# The game's code is built on the player's PC — design

## Intent
The user's decision (2026-12-22): releases carry none of the game's code, not even translated. The launcher makes it from
the player's own ISO, as FabStyle does. This replaces the first v0.1.0 packages, which were never published.

## Measured
- The generated C (614 files, 126 MB) needs only our runtime: 65 functions, `psp_cpu` and five variables. No C library.
- clang 23 from llvm-mingw, `-O1`: 42 s with 10 jobs, one file at a time. Each file costs 0.3 s, most of it the shared
  3.4 MB header, so 16 files per unit take about a third. `ts_register.c` alone takes 5.5 s and starts first.

## Decided
- **The game is a library**, `<data>/code/game-<id>.dll` (`.so`, `.dylib`), loaded when the game starts. It calls the
  runtime inside the launcher: `gamecode/exports.def` lists what the launcher exports. There is no static variant, so
  what we test is what players run.
- **`<id>`** is a hash, made by CMake, of the recompiler's sources, the hints, the headers, the export list and the build
  steps. A release that changes none of them keeps the player's library; any other makes it again.
- **`gamecode/`** ships beside the program: the recompiler, `hints.toml`, four psprecomp headers, small `string.h` and
  `math.h`, `module.c`, on Windows the launcher's import library, and `cc/`, the part of llvm-mingw that compiles C.
  Same compiler version on both systems. Without `cc/` the `clang` on the PATH is used (developers, macOS).
- **Steps** (`src/platform/build.c`): recompile `BOOT.BIN`, compile units in parallel (one per core, at most one per GB of
  RAM), link, move into place, delete the rest. Everything runs in `<data>/code/tmp` with relative paths, so the player's
  folder may have any name.
- **A stopped or failed build** leaves no library, and Play starts it again. The compiler's message goes to the log.
- **RecompLauncher**: `--prepare` does it all and writes `<data>/prepared-<version>`, the manifest's `done` file.
- Packages can be made without owning the game, and `scripts/package.py --check` also refuses generated C and the library.

## Costs
Bigger packages, and a longer first setup.
