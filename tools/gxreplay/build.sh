#!/usr/bin/env bash
# Build gxreplay against a NitroSDK-PC checkout (its 3D engine and software
# renderer only).
#   bash tools/gxreplay/build.sh <nitrosdk-pc dir> <out binary> [cc] [extra flags...]
# x64 (WSL):    bash tools/gxreplay/build.sh ~/dos-mister/src/nitrosdk-pc ~/dos-mister/gxreplay-x64
# armhf (container): CC/flags from cmake/mister-armhf.cmake, SDL3 from /src/armhf-prefix
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
N="$1"; OUT="$2"; CC="${3:-clang}"; shift 3 || shift $#
H="$N/host"
"$CC" -std=gnu11 -O2 -g -Wno-unused-parameter -D_GNU_SOURCE "$@" \
  -I"$H" -I"$N/include" \
  "$HERE/gxreplay.c" "$HERE/stubs.c" \
  "$H/gpu3d.c" "$H/gpu3d_render.c" "$H/gpu3d_interp.c" "$H/vram.c" "$H/memmap.c" \
  "$PORT/port/gl3d/gpu3d_gl.c" \
  $(pkg-config --cflags --libs sdl3 2>/dev/null || echo "${SDL3_FLAGS:--lSDL3}") -lm -lpthread -ldl \
  -o "$OUT"
echo "built $OUT"
