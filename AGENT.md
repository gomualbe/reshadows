# Project: ReShadows — Tenchu: Shadow Assassins (PSP, ULES01237) static recompilation

Goal: native Windows / Linux (Steam Deck first) / macOS port of the PSP game by static
recompilation of `PSP_GAME/SYSDIR/BOOT.BIN` (a **plaintext** ELF PRX, module "Tenchu4",
no keys needed) to C, on top of the MIT toolkit psprecomp, vendored in `third_party/psprecomp`.

Project documents: `docs/superpowers/` (specs, plans, notes). Read `notes/plan4-ledger.md` and
`notes/open-items.md` first; update them in the commit that changes them.

## Pipeline
1. `tools/reshadows_tools/iso.py <iso> work/disc` — extract the user's UMD image.
2. `allegrexrecomp relocate BOOT.BIN 0x08804000 work/boot_reloc.elf` — flat, relocated image
   (text+data+bss, 0x469230 bytes). Relocation is required: PSP REL entries are
   segment-relative, unrelocated pointers into segment 1 are wrong.
3. The game's code is not in the build. `src/platform/build.c` makes it at setup, on the player's PC, with `gamecode/`
   beside the program: recompile, compile in parallel, link `<data>/code/game-<id>.dll`. The runtime functions it may
   call are in `gamecode/exports.def`. After changing the recompiler, the hints or a header, press Play (or run
   `--prepare`): the id changes and the library is made again. `scripts\gen.cmd` still writes the C to read, in `build/gen`.
4. `scripts\vsenv.cmd cmake --build build/win` — clang-cl + Ninja.
5. Run: `build\win\reshadows.exe --data G:/SelfRecomps/reshadows/work` (launcher; "Gioca" starts
   the game in the same window). Debug: `--screen game|controls --shot out.bmp [--shot-frames N]`.

## Platform layer (src/platform, C11, SDL3 static via FetchContent)
- app.c: window, Kage-style launcher (user's choice: style A, no moon, modern), pause overlay (R3/Guide/Esc).
- input.c: SDL3 gamepads + keyboard, 3 bindings per PSP control, saved in pref path controls.cfg;
  labels follow the pad family (Xbox / PlayStation / Nintendo / Steam Deck incl. L4 L5 R4 R5).
- game.c: loads the relocated image, runs the game on a "psp-boot" thread; frames via
  psp_display_read, input via psp_ctrl_set. The toolkit's Win32 window is no longer used.
- Playing step by step: `RS_LIVE=<dir>` freezes the game between commands (see `rs_game_live` in game.c).
- Launcher texts are written in Italian in the code and translated in i18n.c; `tests/test_i18n.py` finds missing ones.
- rs_user_dir() (game.c) is the one place that decides where settings, controls, saves and the log go:
  the per-user folder, or `<RECOMPLAUNCHER_DATA>/user/` under RecompLauncher. Never write anywhere else.
- `--prepare ISO --data DIR` is RecompLauncher's setup step: `progress` and `wrong-input` lines on stdout.
- text.c: stb_truetype (public domain/MIT) + Inter (OFL, assets/fonts).

## Packages
`recomplauncher.json`, `packaging/README.txt`, `scripts/package.py` (Windows zip, game-data check) and
`scripts/package-linux.sh` (tar.xz and AppImage of one folder), `scripts/package-macos.sh` (ReShadows.app in a zip). Output in `dist/`. The version is the one in
`CMakeLists.txt`. They carry the C compiler from `third_party_bin/llvm-mingw*`,
and never code of the game: `scripts/package.py --check` refuses it.

## Rules
- License MIT. No GPL code (PPSSPP/JPCSP only as an external oracle, never copied).
- Never commit the ISO, BOOT.BIN, extracted data, generated C (`build/`), `work/`, `original_assets/`.
- Toolkit fixes are made in `third_party/psprecomp`, in small commits with a test.
- Game-specific HLE / platform / launcher code lives in this repo under `src/`.

## Facts
- Imports: 256 firmware functions over 29 libraries (incl. sceMpeg, sceAtrac3plus, sceMp3,
  sceSasCore, sceUtility, sceNet* — net is stubbed).
- 38,909 functions discovered, ~100% of .text. gp in module info is 0.
- `libfont.prx` on the disc is encrypted: implement sceFont as HLE instead of loading it.
