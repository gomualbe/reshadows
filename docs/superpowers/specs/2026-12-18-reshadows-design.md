# ReShadows — design

Written on 2026-12-22 from the decisions taken since 2026-12-18; it is the reference for later specs.

## Intent
Play Tenchu: Shadow Assassins (PSP, ULES01237) as a native program. Steam Deck first; Windows, Linux and
macOS all work. The user supplies the disc image; nothing from the game is ever shipped or committed.

## Goals / non-goals
- Goal: static recompilation of `BOOT.BIN` to C on the vendored psprecomp toolkit, firmware as HLE.
- Goal: launcher that starts the game in its own window; any controller, every control remappable
  (Deck back buttons too), on-screen prompts that match the controller in use.
- Goal: behaviour and picture match the original. Original look is the default; GPU scale and wide formats are options.
- Non-goal: other PSP games, online play, a general emulator.

## Constraints
- MIT. No GPL code: PPSSPP/JPCSP are at most a behavioural reference, never copied.
- FFmpeg only as a separate LGPL library loaded at run time. PSP keys are never bundled.
- Never commit the ISO, `BOOT.BIN`, extracted data, generated C, `work/`, `build/`, `original_assets/`, `third_party_bin/`.
- The repository stays private. psprecomp is vendored in `third_party/`, not a submodule.

## Decided
- The recompiler emits C; the runtime owns memory, threads and firmware calls. One guest thread runs at a time.
- Guest time follows the host clock when pacing is on, and is virtual in tests.
- `src/hle/ge.c` is the only display-list interpreter. The software renderer is the reference; OpenGL 3.3 is the default.
- Launcher menu: R3 or Guide. START belongs to the game.

## Phases
| Phase | Content | State |
|---|---|---|
| 1 Foundation | extraction, relocation, recompiler, boot | done |
| 2 Platform | launcher, input, audio, movies, saves, packages | done |
| 3 GPU renderer | OpenGL, internal scale, wide formats | done |
| 4 Correctness | the game plays as the original, mission by mission | in progress |
| 5 Steam Deck | tests and performance on the device | waiting for the user's tests |
| 6 Release | release checks, player docs | not started |
