#!/bin/sh
# 2D and 3D on the Pinedra GPU, on the MiSTer: replays the recorded room scene (room.dosg2 with room.dosgx, the
# character walking right then left) through the GL 2D renderer (port/gl2d) with the GL 3D renderer drawn at BG0's
# place in the same frame, as the native port will draw.
#   sh /media/fat/dos-g2replay/run_g2replay.sh
# It loads the Pinedra SDK core itself (the TV shows the core's start, then the frames), runs, and brings MiSTer's
# menu back at the end. About 1 minute.
HERE="$(cd "$(dirname "$0")" && pwd)"
LOG="$HERE/g2replay-$(date +%Y%m%d-%H%M%S).log"
export LD_LIBRARY_PATH="$HERE/lib"
export DOS_GL_BACKEND=pinedra

mister_cmd() {
  # MiSTer's main program reads the commands; without it the write would block
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

echo "Loading the Pinedra SDK core ..." | tee -a "$LOG"
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

run() {   # run LABEL [VAR=VALUE ...]
  LABEL="$1"; shift
  echo "== $LABEL" | tee -a "$LOG"
  env "$@" "$HERE/g2replay" "$HERE/room.dosg2" "$HERE/room.dosgx" > "$HERE/last-run.txt" 2>&1
  cat "$HERE/last-run.txt" >> "$LOG"
  grep -vE "^\[pnd" "$HERE/last-run.txt"
}

run "2D + 3D, scale 1"                                DOS_GL_SCALE=1
run "2D + 3D, scale 2"                                DOS_GL_SCALE=2
run "2D + 3D, scale 1, every layer decoded each frame" DOS_GL_SCALE=1 DOS_G2_ALWAYS_DECODE=1
run "2D only, scale 1 (no 3D capture)"                DOS_GL_SCALE=1 DOS_G2_NO_3D=1

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
