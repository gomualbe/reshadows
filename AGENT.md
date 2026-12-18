# Project: ReShadows — Tenchu: Shadow Assassins (PSP, ULES01237) static recompilation

Goal: native Windows / Linux (Steam Deck first) / macOS port of the PSP game by static
recompilation of `PSP_GAME/SYSDIR/BOOT.BIN` (a **plaintext** ELF PRX, module "Tenchu4",
no keys needed) to C, on top of the MIT toolkit psprecomp (submodule, our fork
`gomualbe/psprecomp`, branch `reshadows`).

## Pipeline
1. `tools/reshadows_tools/iso.py <iso> work/disc` — extract the user's UMD image.
2. `allegrexrecomp relocate BOOT.BIN 0x08804000 work/boot_reloc.elf` — flat, relocated image
   (text+data+bss, 0x469230 bytes). Relocation is required: PSP REL entries are
   segment-relative, unrelocated pointers into segment 1 are wrong.
3. `scripts\gen.cmd --base 0x08804000` — builds the tool and emits `build/gen/ts_*.c`.
4. `scripts\vsenv.cmd cmake --build build/win` — clang-cl + Ninja.
5. Run: `cd work/disc && ..\..\build\win\reshadows.exe ..\boot_reloc.elf .`

## Rules
- License MIT. No GPL code (PPSSPP/JPCSP only as an external oracle, never copied).
- Never commit the ISO, BOOT.BIN, extracted data, generated C (`build/`), `work/`, `original_assets/`.
- Toolkit fixes go to the fork branch `reshadows` (small, upstreamable commits).
- Game-specific HLE / platform / launcher code lives in this repo under `src/`.

## Facts
- Imports: 256 firmware functions over 29 libraries (incl. sceMpeg, sceAtrac3plus, sceMp3,
  sceSasCore, sceUtility, sceNet* — net is stubbed).
- 38,909 functions discovered, ~100% of .text. gp in module info is 0.
- `libfont.prx` on the disc is encrypted: implement sceFont as HLE instead of loading it.
