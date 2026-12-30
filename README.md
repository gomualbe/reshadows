# ReShadows: Tenchu, Shadow Assassins on your PC

**English** · [Français](README.fr.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md)

[![Support on Ko-fi](https://img.shields.io/badge/Ko--fi-support%20the%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/gomualbe)
[![Latest release](https://img.shields.io/github/v/release/gomualbe/reshadows?include_prereleases&label=download)](https://github.com/gomualbe/reshadows/releases)

**ReShadows** runs **Tenchu: Shadow Assassins** (PSP, Europe) natively on Steam Deck, Linux, Windows and Mac. It is
a static recompilation: the game's code is translated to C and compiled on your computer, not emulated.
Bring your own copy of the game, open the launcher, and play.

> **Like the project?** It is free and made in my spare time. A coffee on
> [Ko-fi](https://ko-fi.com/gomualbe) keeps it going. Thank you to our [supporters](SUPPORTERS.md)!

> **Status: work in progress.** The first mission has been played from start to end on Steam Deck and
> Windows, and saving works. The other missions have not been checked yet, so expect bugs.

## What you get

- **One window**: a full-screen launcher that starts the game inside itself.
- **Any controller**, with every button remappable, Steam Deck back buttons (L4, L5, R4, R5) included.
- **Button prompts that match your pad**: Xbox, PlayStation, Nintendo, Steam Deck or keyboard.
- **Sharper 3D**: higher internal resolution and widescreen (16:9, 21:9) with the GPU renderer.
- **The launcher works with everything**: pad, keyboard, mouse, trackpad and touch.
- **Five languages**, for the launcher and the game: English, French, German, Spanish, Italian.

You need your own dump of the **European** UMD (**ULES01237**) as an `.iso`, `.cso`, `.zso` or `.chd` file. No other
region works. The packages hold no game data and none of the game's code: the launcher makes it from your copy, once. That
takes under a minute on a fast PC and longer on a Steam Deck, and again after some updates.

## Players

### Steam Deck and Linux

1. Get `ReShadows-v<version>-Linux-x64.AppImage` and make it executable (Properties > Permissions).
2. Open it. On Steam Deck you can add it to Steam as a non-Steam game.
3. Choose **Play** and pick your copy. The first time, the game's files are copied from it.

The AppImage needs glibc 2.38 or later (SteamOS 3.7, Ubuntu 24.04, or newer).

### Windows

1. Get `ReShadows-v<version>-Windows-x64.zip` and unzip it anywhere you can write.
2. Open `reshadows.exe`.
3. Choose **Play** and pick your copy.

### macOS

For Macs with Apple silicon (M1 or later), macOS 11 or later.

1. Get `ReShadows-v<version>-macOS-arm64.zip`, unzip it and move **ReShadows** to Applications.
2. Open it. The app is not notarized by Apple, so macOS stops it the first time: open System Settings > Privacy &
   Security, press **Open Anyway** next to ReShadows, and confirm.
3. Choose **Play** and pick your copy.

On a Mac only the start of mission 1 has been tried so far.

### RecompLauncher

ReShadows can also be installed from [RecompLauncher](https://recomplauncher.com): every package ships
`recomplauncher.json`. It checks your copy, sets the game up and backs up your saves. Play opens the game directly, and
the settings are on the game's page. After an update the setup no longer needs your copy.

### Help

Controls, data folders and troubleshooting are in [packaging/README.txt](packaging/README.txt), also inside every
package.

## Releases

| Version | What's new |
|---------|------------|
| **v0.1.3** | Compressed copies work too: `.chd`, `.cso` and `.zso`, besides `.iso`. |
| v0.1.2 | The launcher has a way to support the project: a Ko-fi card with a QR code. READMEs in five languages. |
| v0.1.1 | RecompLauncher: Play opens the game directly, settings on the game's page, updates without the `.iso`. |
| v0.1.0 | First public release: mission 1 playable from start to end. |

All downloads: https://github.com/gomualbe/reshadows/releases

## Credits

- [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT) by sp00nznet and its
  [contributors](third_party/psprecomp/CONTRIBUTORS.md): the PSP static recompiler and runtime.
- [SDL](https://libsdl.org), [stb_truetype](https://github.com/nothings/stb), [Inter](https://rsms.me/inter/) and
  [FFmpeg](https://ffmpeg.org).

License: [MIT](LICENSE). Third-party licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Tenchu is a
trademark of its owners; this project is not affiliated with or endorsed by them.

## Developers

See [AGENT.md](AGENT.md) for the rules and [docs/superpowers](docs/superpowers) for the specs, plans and open
items.

The game's code is never part of a build: the launcher recompiles it from the player's copy with what is in its
`gamecode` folder ([design](docs/superpowers/specs/2026-12-22-build-on-the-players-pc-design.md)). A development build
uses the `clang` on your PATH for that, unless `gamecode/cc` holds the compiler the packages carry.

**Build on Windows** (Visual Studio 2022 with clang-cl, CMake, Ninja):

```
scripts\vsenv.cmd cmake -S . -B build/win -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
scripts\vsenv.cmd cmake --build build/win
```

**Build on Linux** (clang, CMake, Ninja): `scripts/build-linux.sh`.

**Build on macOS** (Command Line Tools, CMake, Ninja): `cmake -S . -B build/mac -G Ninja && cmake --build build/mac`.

**Music and movies** need an LGPL shared build of FFmpeg 8.1 in `third_party_bin/ffmpeg` (Windows) or
`third_party_bin/ffmpeg-linux`; on macOS `scripts/build-ffmpeg-macos.sh` builds one. Without it the game is silent and skips its movies.

**Compiler for the packages:** [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261202) (ucrt),
unpacked in `third_party_bin/llvm-mingw` (Windows x86_64) or `third_party_bin/llvm-mingw-linux` (Ubuntu x86_64)
or `third_party_bin/llvm-mingw-mac` (macOS universal).

**Package:** `python scripts/package.py` on Windows, `scripts/package-linux.sh` on Linux, `scripts/package-macos.sh` on a
Mac. They write to `dist/`
and refuse a package that contains game data or code of the game.

**Tests:**

```
cmake -S third_party/psprecomp -B build/tk -DPSPRECOMP_REAL_THREADS=ON
cmake --build build/tk
ctest --test-dir build/tk
python -m unittest discover -s tests
```
