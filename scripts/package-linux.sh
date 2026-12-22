#!/usr/bin/env bash
# Build and assemble build/appdir, then pack that one folder twice in dist/:
# ReShadows-v<version>-Linux-x64.tar.xz and .AppImage (the latter if appimagetool is present).
# Usage: scripts/package-linux.sh   (needs llvm-mingw for Linux unpacked in third_party_bin/llvm-mingw-linux)
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/build-linux.sh
BIN=build/lin/reshadows
BINDIR="$(dirname "$BIN")"
AD=build/appdir
chmod -R u+w "$AD" 2>/dev/null || true
rm -rf "$AD"; mkdir -p "$AD/usr/bin"
cp "$BIN" "$AD/usr/bin/reshadows"
FF="$(ls -d third_party_bin/ffmpeg-linux/*/ | head -1)"
for l in avutil.so.60 swresample.so.6 avcodec.so.62 avformat.so.62; do
    cp -L "$BINDIR/lib$l" "$AD/usr/bin/" 2>/dev/null || cp -L "$FF"lib/lib$l "$AD/usr/bin/"
done
cp -r assets "$AD/assets"
rm -rf "$BINDIR/gamecode/cc"
cp -r "$BINDIR/gamecode" "$AD/usr/bin/gamecode"
python3 scripts/package.py --compiler third_party_bin/llvm-mingw-linux linux "$AD/usr/bin/gamecode/cc"
ln -s ../../assets "$AD/usr/bin/assets"   # SDL_GetBasePath() = usr/bin/
cp recomplauncher.json packaging/README.txt "$AD/"
cp LICENSE "$AD/LICENSE.txt"
cp THIRD_PARTY_NOTICES.md "$AD/THIRD_PARTY_NOTICES.txt"
cp "$FF/LICENSE.txt" "$AD/FFMPEG-LICENSE.txt"
cp packaging/linux/AppRun "$AD/AppRun"; chmod +x "$AD/AppRun"
cp packaging/linux/reshadows.desktop packaging/linux/reshadows.png "$AD/"
cp packaging/linux/reshadows.png "$AD/.DirIcon"
echo "== dynamic deps"; ldd "$AD/usr/bin/reshadows" | grep -v "$AD" || true
python3 scripts/package.py --check "$AD"
NAME="ReShadows-v$(python3 scripts/package.py --version)-Linux-x64"
mkdir -p dist
tar -C build --transform "s,^appdir,$NAME," --owner=0 --group=0 -cJf "dist/$NAME.tar.xz" appdir
echo "built dist/$NAME.tar.xz"
TOOL=third_party_bin/appimagetool-x86_64.AppImage
if [ -f "$TOOL" ]; then
    chmod +x "$TOOL"
    ARCH=x86_64 "$TOOL" --appimage-extract-and-run "$AD" "dist/$NAME.AppImage"
    echo "built dist/$NAME.AppImage"
else
    echo "For the AppImage put appimagetool-x86_64.AppImage"
    echo "(https://github.com/AppImage/appimagetool/releases, 'continuous') in third_party_bin/ and rerun."
fi
