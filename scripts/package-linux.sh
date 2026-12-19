#!/usr/bin/env bash
# Build and assemble build/appdir (and build/ReShadows-x86_64.AppImage if appimagetool is present).
# Usage: scripts/package-linux.sh [GEN_DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/build-linux.sh "$@"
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
ln -s ../../assets "$AD/usr/bin/assets"   # SDL_GetBasePath() = usr/bin/
cp LICENSE THIRD_PARTY_NOTICES.md "$AD/"
cp "$FF/LICENSE.txt" "$AD/FFMPEG-LICENSE.txt"
cp packaging/linux/AppRun "$AD/AppRun"; chmod +x "$AD/AppRun"
cp packaging/linux/reshadows.desktop packaging/linux/reshadows.png "$AD/"
cp packaging/linux/reshadows.png "$AD/.DirIcon"
echo "== dynamic deps"; ldd "$AD/usr/bin/reshadows" | grep -v "$AD" || true
TOOL=third_party_bin/appimagetool-x86_64.AppImage
if [ -f "$TOOL" ]; then
    chmod +x "$TOOL"
    ARCH=x86_64 "$TOOL" --appimage-extract-and-run "$AD" build/ReShadows-x86_64.AppImage
    echo "built build/ReShadows-x86_64.AppImage"
else
    echo "AppDir ready in $AD. For the AppImage put appimagetool-x86_64.AppImage"
    echo "(https://github.com/AppImage/appimagetool/releases, 'continuous') in third_party_bin/ and rerun."
fi
