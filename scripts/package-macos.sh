#!/usr/bin/env bash
# Build ReShadows.app for Apple silicon and pack it as dist/ReShadows-v<version>-macOS-arm64.zip.
# Usage: scripts/package-macos.sh
# Needs Xcode's Command Line Tools, CMake, Ninja, llvm-mingw for macOS unpacked in third_party_bin/llvm-mingw-mac, and
# FFmpeg in third_party_bin/ffmpeg-mac (scripts/build-ffmpeg-macos.sh).
# The app is signed ad hoc, not notarized: players allow it once in System Settings (packaging/README.txt).
set -euo pipefail
cd "$(dirname "$0")/.."
FF="$(ls -d third_party_bin/ffmpeg-mac/*/ | head -1)"
cmake -S . -B build/mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DRS_FFMPEG_DIR="$PWD/${FF%/}"
cmake --build build/mac --target reshadows
VERSION="$(python3 scripts/package.py --version)"
NAME="ReShadows-v$VERSION-macOS-arm64"
PKG="build/macpkg/$NAME"
APP="$PKG/ReShadows.app/Contents"
RES="$APP/Resources"                    # SDL_GetBasePath() in an app
rm -rf build/macpkg; mkdir -p "$APP/MacOS" "$RES"
cp build/mac/reshadows "$APP/MacOS/"
sed "s/@VERSION@/$VERSION/" packaging/macos/Info.plist > "$APP/Info.plist"
cp -R assets "$RES/assets"
cp -R build/mac/gamecode "$RES/gamecode"
rm -rf "$RES/gamecode/cc"
python3 scripts/package.py --compiler third_party_bin/llvm-mingw-mac macos "$RES/gamecode/cc"
for l in avutil.60 swresample.6 avcodec.62 avformat.62; do cp -L "${FF}lib/lib$l.dylib" "$RES/"; done
ICONS=build/macpkg/reshadows.iconset; mkdir "$ICONS"
for s in 16 32 128 256 512; do
    sips -z $s $s assets/icon.png --out "$ICONS/icon_${s}x$s.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) assets/icon.png --out "$ICONS/icon_${s}x$s@2x.png" >/dev/null
done
iconutil -c icns "$ICONS" -o "$RES/reshadows.icns"
# The compiler is a universal build: keep this Mac's half. Every program inside is signed before the app.
for f in "$RES"/gamecode/cc/bin/* "$RES"/gamecode/cc/lib/*.dylib; do lipo "$f" -thin arm64 -output "$f.arm64"; mv "$f.arm64" "$f"; chmod 755 "$f"; done
xattr -cr "$PKG"
codesign --force --timestamp=none -s - "$RES"/*.dylib "$RES"/gamecode/allegrexrecomp "$RES"/gamecode/cc/lib/*.dylib "$RES"/gamecode/cc/bin/*
codesign --force --timestamp=none -s - "$PKG/ReShadows.app"
codesign --verify --deep --strict "$PKG/ReShadows.app"
cp packaging/README.txt recomplauncher.json "$PKG/"
cp LICENSE "$PKG/LICENSE.txt"
cp THIRD_PARTY_NOTICES.md "$PKG/THIRD_PARTY_NOTICES.txt"
cp "${FF}LICENSE.txt" "$PKG/FFMPEG-LICENSE.txt"
python3 scripts/package.py --check "$PKG"
mkdir -p dist
rm -f "dist/$NAME.zip"
ditto -c -k --norsrc --keepParent "$PKG" "dist/$NAME.zip"
echo "built dist/$NAME.zip"
