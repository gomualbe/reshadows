#!/usr/bin/env bash
# Linux counterpart of gen.cmd: build allegrexrecomp and regenerate C from
# original_assets/PSP_GAME_SYSDIR_BOOT.BIN into build/gen (or the dir given as $1).
# Usage: scripts/gen.sh [OUT_DIR] [extra emit args]
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="${1:-build/gen}"; [ $# -gt 0 ] && shift
CC=clang cmake -S third_party/psprecomp -B build/tool-lin -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build/tool-lin --target allegrexrecomp
mkdir -p "$OUT"
build/tool-lin/tools/allegrexrecomp/allegrexrecomp emit original_assets/PSP_GAME_SYSDIR_BOOT.BIN "$OUT" ts \
    --base 0x08804000 --hints config/hints.toml "$@"
