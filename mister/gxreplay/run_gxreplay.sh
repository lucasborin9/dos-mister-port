#!/bin/sh
# 3D renderer benchmark on the MiSTer: replays each recorded scene (*.dosgx)
# into NitroSDK-PC's software renderer with the dos-mister sprite fast path,
# drawing the frame whole (strip 192) or in strips of 48, 32 or 16 rows.
# Compare with melonDS's render time in the gameplay log (134 ms/frame).
#   sh /media/fat/dos-gxreplay/run_gxreplay.sh
HERE="$(cd "$(dirname "$0")" && pwd)"
LIB="${DOS_BENCH_LIB:-/media/fat/dos-bench/lib}"
LOG="$HERE/gxreplay-$(date +%Y%m%d-%H%M%S).log"
for CAP in "$HERE"/*.dosgx; do
  NAME="$(basename "$CAP" .dosgx)"
  for STRIP in 192 48 32 16; do
    echo "== $NAME strip=$STRIP" | tee -a "$LOG"
    NITRO_FASTRECT=1 NITRO_STRIP=$STRIP LD_LIBRARY_PATH="$LIB" "$HERE/gxreplay" "$CAP" 60 "$HERE/$NAME-s$STRIP" 2>&1 |
      grep -E "render|geometry|vs melonDS" | tee -a "$LOG"
  done
done
echo "Send back: $LOG"
