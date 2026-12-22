"""Assemble a release package, or check one for game data.

Usage: python scripts/package.py [--build build/win] [--out dist]
           Windows: builds, then writes
           dist/ReShadows-v<version>-Windows-x64/ and the .zip of it.
       python scripts/package.py --check DIR_OR_ZIP
           Exits 1 if it holds game data or code of the game. scripts/package-linux.sh runs this on its AppDir.
       python scripts/package.py --compiler LLVM_MINGW windows|linux|macos DIR
           Copies the C compiler that packages carry.
Stdlib only.
"""
import argparse
import hashlib
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
FFMPEG = ["avutil-60.dll", "swresample-6.dll", "avcodec-62.dll", "avformat-62.dll"]
COMPILER = {   # the part of llvm-mingw that compiles C for the same system: (file in its folder, file in cc/)
    "windows": [("bin/clang-23.exe", "bin/clang.exe"), ("bin/ld.lld.exe", "bin/ld.lld.exe"),
                *((f"bin/{n}", f"bin/{n}") for n in ("libLLVM-23.dll", "libclang-cpp.dll", "libc++.dll", "libunwind.dll"))],
    "linux": [("bin/clang-23", "bin/clang"), ("bin/lld", "bin/ld.lld"),
              ("lib/libLLVM.so.23.1", "lib/libLLVM.so.23.1"), ("lib/libclang-cpp.so.23.1", "lib/libclang-cpp.so.23.1")],
    "macos": [("bin/clang-23", "bin/clang"), ("bin/lld", "bin/ld64.lld"),
              ("lib/libLLVM.23.1.dylib", "lib/libLLVM.23.1.dylib"), ("lib/libclang-cpp.23.1.dylib", "lib/libclang-cpp.23.1.dylib")],
}
GENERATED = re.compile(rb"psp_func_08[0-9A-F]{6}")       # a function of the game, in C or in a library
FORBIDDEN_EXT = {".iso", ".cso", ".chd", ".pbp", ".prx", ".bin", ".elf", ".pmf", ".at3", ".sfo", ".pdb"}
FORBIDDEN_PART = {"psp_game", "code", "umd_data.bin", "disc", "work", "savedata", "recompdata"}


def version():
    text = (REPO / "CMakeLists.txt").read_text(encoding="utf-8")
    return re.search(r"project\(ReShadows VERSION ([\d.]+)", text).group(1)


def files_of(target):
    """(relative path, reader) for every file in a folder or zip."""
    if target.is_dir():
        for p in sorted(target.rglob("*")):
            if p.is_file():
                yield p.relative_to(target).as_posix(), p.read_bytes
    else:
        with zipfile.ZipFile(target) as z:
            for name in z.namelist():
                if not name.endswith("/"):
                    yield name, lambda n=name: z.read(n)


def game_hashes():
    """SHA-256 of the local copy of the game's files, when there is one."""
    out = set()
    for root in (REPO / "work" / "disc", REPO / "original_assets"):
        for p in root.rglob("*") if root.is_dir() else ():
            if p.is_file() and p.stat().st_size > 4096:
                h = hashlib.sha256()
                with p.open("rb") as f:
                    while chunk := f.read(1 << 20):
                        h.update(chunk)
                out.add(h.hexdigest())
    return out


def problems(target, hashes):
    found, seen = [], 0
    for rel, read in files_of(target):
        seen += 1
        parts = {x.lower() for x in rel.split("/")}
        if Path(rel).suffix.lower() in FORBIDDEN_EXT or parts & FORBIDDEN_PART:
            found.append(f"{rel}: looks like game data, saves or debug symbols")
            continue
        data = read()
        if hashlib.sha256(data).hexdigest() in hashes:
            found.append(f"{rel}: is a file of the game")
        elif GENERATED.search(data):
            found.append(f"{rel}: holds code of the game")
    return found if seen else [f"{target}: nothing in it"]


def ffmpeg_dir():
    return next(p.parent.parent for p in (REPO / "third_party_bin" / "ffmpeg").glob("*/bin/avcodec-62.dll"))


def compiler(src, system, dst):
    """gamecode/cc: what src/platform/build.c runs on the player's PC. Real files only, no links."""
    for a, b in COMPILER[system]:
        (dst / b).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(src / a, dst / b)
    shutil.copy(src / "LICENSE.TXT", dst / "LICENSE.TXT")
    inc = next((src / "lib" / "clang").iterdir()) / "include"
    to = dst / "lib" / "clang" / inc.parent.name / "include"
    to.mkdir(parents=True)
    for p in [inc / "stdint.h", inc / "stddef.h", *inc.glob("__stddef_*.h")]:
        shutil.copy(p, to / p.name)


def assemble(build, out):
    pkg = out / f"ReShadows-v{version()}-Windows-x64"
    if pkg.exists():
        shutil.rmtree(pkg)
    pkg.mkdir(parents=True)
    for name in ["reshadows.exe", *FFMPEG]:
        shutil.copy2(build / name, pkg)
    shutil.copytree(REPO / "assets", pkg / "assets")
    shutil.copytree(build / "gamecode", pkg / "gamecode", ignore=shutil.ignore_patterns("cc"))
    compiler(REPO / "third_party_bin" / "llvm-mingw", "windows", pkg / "gamecode" / "cc")
    shutil.copy2(REPO / "recomplauncher.json", pkg)
    shutil.copy2(REPO / "packaging" / "README.txt", pkg)
    shutil.copy2(REPO / "LICENSE", pkg / "LICENSE.txt")
    shutil.copy2(REPO / "THIRD_PARTY_NOTICES.md", pkg / "THIRD_PARTY_NOTICES.txt")
    shutil.copy2(ffmpeg_dir() / "LICENSE.txt", pkg / "FFMPEG-LICENSE.txt")
    target = out / f"{pkg.name}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(pkg.rglob("*")):
            if p.is_file():
                z.write(p, p.relative_to(pkg).as_posix())
    return target


def rebuild(build):
    subprocess.run(["cmd", "/c", str(REPO / "scripts" / "vsenv.cmd"), "cmake", "--build", str(build)], cwd=REPO, check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, default=REPO / "build" / "win")
    ap.add_argument("--out", type=Path, default=REPO / "dist")
    ap.add_argument("--check", type=Path)
    ap.add_argument("--version", action="store_true", help="print the version and stop")
    ap.add_argument("--compiler", nargs=3, metavar=("LLVM_MINGW", "SYSTEM", "DIR"))
    args = ap.parse_args()
    if args.compiler:
        compiler(Path(args.compiler[0]), args.compiler[1], Path(args.compiler[2]))
        return 0
    if args.version:
        print(version())
        return 0
    if not args.check:
        rebuild(args.build)
    target = args.check or assemble(args.build, args.out)
    bad = problems(target, game_hashes())
    print("\n".join(bad) if bad else f"clean: {target}")
    if bad and not args.check:
        target.unlink()
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
