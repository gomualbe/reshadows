"""Assemble a release package, or check one for game data.

Usage: python scripts/package.py [--build build/win] [--out dist]
           Windows: regenerates the game's C, builds, then writes
           dist/ReShadows-v<version>-Windows-x64/ and the .zip of it.
       python scripts/package.py --check DIR_OR_ZIP
           Exits 1 if it holds game data. scripts/package-linux.sh runs this on its AppDir.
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
FORBIDDEN_EXT = {".iso", ".cso", ".chd", ".pbp", ".prx", ".bin", ".elf", ".pmf", ".at3", ".sfo", ".pdb"}
FORBIDDEN_PART = {"psp_game", "umd_data.bin", "disc", "work", "savedata", "recompdata"}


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
        elif hashlib.sha256(read()).hexdigest() in hashes:
            found.append(f"{rel}: is a file of the game")
    return found if seen else [f"{target}: nothing in it"]


def ffmpeg_dir():
    return next(p.parent.parent for p in (REPO / "third_party_bin" / "ffmpeg").glob("*/bin/avcodec-62.dll"))


def assemble(build, out):
    pkg = out / f"ReShadows-v{version()}-Windows-x64"
    if pkg.exists():
        shutil.rmtree(pkg)
    pkg.mkdir(parents=True)
    for name in ["reshadows.exe", *FFMPEG]:
        shutil.copy2(build / name, pkg)
    shutil.copytree(REPO / "assets", pkg / "assets")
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
    """C left over from an older recompiler builds and runs, but plays wrongly: always make it again."""
    subprocess.run(["cmd", "/c", str(REPO / "scripts" / "gen.cmd")], cwd=REPO, check=True)
    subprocess.run(["cmd", "/c", str(REPO / "scripts" / "vsenv.cmd"), "cmake", "--build", str(build)], cwd=REPO, check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, default=REPO / "build" / "win")
    ap.add_argument("--out", type=Path, default=REPO / "dist")
    ap.add_argument("--check", type=Path)
    ap.add_argument("--version", action="store_true", help="print the version and stop")
    args = ap.parse_args()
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
