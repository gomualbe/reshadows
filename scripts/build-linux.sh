#!/usr/bin/env bash
# Build ReShadows on Linux (tested on Ubuntu 24.04 under WSL2, clang 18).
# Usage: scripts/build-linux.sh [GEN_DIR]
#   GEN_DIR: directory holding the recompiled ts_*.c (default: build/gen).
# Music and movies need FFmpeg 8.1 shared libraries next to the binary;
# without them the game runs with silent music and skips its movies.
set -euo pipefail
cd "$(dirname "$0")/.."
GEN_DIR="${1:-$PWD/build/gen}"
CC=clang CXX=clang++ cmake -S . -B build/lin -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DPSPRECOMP_REAL_THREADS=ON -DRS_GEN_DIR="$GEN_DIR" -DRS_FFMPEG_DIR=
cmake --build build/lin --target reshadows
cmake -S third_party/psprecomp -B build/tk-lin -G Ninja -DCMAKE_C_COMPILER=clang \
    -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_REAL_THREADS=ON
cmake --build build/tk-lin
ctest --test-dir build/tk-lin --output-on-failure
