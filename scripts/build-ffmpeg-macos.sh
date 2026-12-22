#!/usr/bin/env bash
# Build the LGPL shared FFmpeg that the Mac package carries, into third_party_bin/ffmpeg-mac.
# Usage: scripts/build-ffmpeg-macos.sh FFMPEG_SOURCE_DIR   (ffmpeg-8.1.tar.xz from https://ffmpeg.org/releases/, unpacked)
set -euo pipefail
OUT="$(cd "$(dirname "$0")/.." && pwd)/third_party_bin/ffmpeg-mac/ffmpeg-8.1-lgpl-shared"
cd "$1"
# FFmpeg stores its options in the libraries: the prefix must not be a path of this Mac.
./configure --prefix=/ --enable-shared --disable-static --disable-autodetect --disable-programs --disable-doc \
    --disable-avdevice --disable-avfilter --disable-swscale --disable-encoders --disable-muxers --disable-network \
    --install-name-dir=@loader_path --extra-cflags=-mmacosx-version-min=11.0 --extra-ldflags=-mmacosx-version-min=11.0
make -j"$(sysctl -n hw.ncpu)"
make install DESTDIR="$OUT"
cp COPYING.LGPLv2.1 "$OUT/LICENSE.txt"
