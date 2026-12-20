#!/bin/sh
# 3D on the Pinedra GPU, on the MiSTer: replays each recorded scene (*.dosgx) through NitroSDK-PC's geometry
# engine and dos-mister's OpenGL renderer (port/gl3d), drawn by the FPGA.
#   sh /media/fat/dos-gxreplay/run_pinedra.sh
# It loads the Pinedra SDK core itself (the TV shows the core's start, then the frames), runs the scenes, and
# brings MiSTer's menu back at the end.
HERE="$(cd "$(dirname "$0")" && pwd)"
LOG="$HERE/pinedra-$(date +%Y%m%d-%H%M%S).log"
export LD_LIBRARY_PATH="$HERE/lib:${DOS_BENCH_LIB:-/media/fat/dos-bench/lib}"
export NITROSDK_PC_RENDERER=gl DOS_GL_BACKEND=pinedra

mister_cmd() {
  # MiSTer's main program reads the commands; without it the write would block
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

echo "Loading the Pinedra SDK core ..." | tee -a "$LOG"
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

run() {   # run LABEL CAPTURE DUMP-PREFIX [VAR=VALUE ...]
  LABEL="$1"; CAP="$2"; DUMP="$3"; shift 3
  echo "== $LABEL" | tee -a "$LOG"
  env "$@" "$HERE/gxreplay" "$CAP" 60 "$DUMP" > "$HERE/last-run.txt" 2>&1
  cat "$HERE/last-run.txt" >> "$LOG"
  grep -E "\[gl3d\]|gl renderer|upside|render:|geometry|vs melonDS" "$HERE/last-run.txt"
}

for CAP in "$HERE"/*.dosgx; do
  NAME="$(basename "$CAP" .dosgx)"
  run "$NAME timing, scale 1"                 "$CAP" "$HERE/$NAME-t1" DOS_GL_READBACK=0 DOS_GL_SCALE=1 PND_STATS=1 PND_WAKE_KB=16
  run "$NAME timing, scale 2"                 "$CAP" "$HERE/$NAME-t2" DOS_GL_READBACK=0 DOS_GL_SCALE=2 PND_STATS=1 PND_WAKE_KB=16
  run "$NAME timing, scale 1, driver inline"  "$CAP" "$HERE/$NAME-t0" DOS_GL_READBACK=0 DOS_GL_SCALE=1 PND_STATS=1 PND_THREAD=0
  run "$NAME accuracy (frames read back)"     "$CAP" "$HERE/$NAME-pnd" DOS_GL_READBACK=1 DOS_GL_SCALE=1 PND_MSAA=0
done

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
