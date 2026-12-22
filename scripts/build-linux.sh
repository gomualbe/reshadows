#!/usr/bin/env bash
# Build ReShadows on Linux (tested on Ubuntu 24.04 under WSL2, clang 18).
# Usage: scripts/build-linux.sh
# The game's code is not part of the build: the launcher makes it from the player's ISO (src/platform/build.c).
# Music and movies use FFmpeg 8.1 shared libraries from third_party_bin/ffmpeg-linux
# (BtbN linux64-lgpl-shared-8.1), copied next to the binary; without them the game runs with silent music and skips its movies.
set -euo pipefail
cd "$(dirname "$0")/.."
CC=clang CXX=clang++ cmake -S . -B build/lin -G Ninja -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_REAL_THREADS=ON
cmake --build build/lin --target reshadows
cmake -S third_party/psprecomp -B build/tk-lin -G Ninja -DCMAKE_C_COMPILER=clang \
    -DCMAKE_BUILD_TYPE=Release -DPSPRECOMP_REAL_THREADS=ON
cmake --build build/tk-lin
ctest --test-dir build/tk-lin --output-on-failure
