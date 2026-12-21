#!/bin/sh
# Dawn of Sorrow on NitroSDK-PC's host on the MiSTer, drawn by the GPU (M6).
#   sh /media/fat/dos-native/run_dos.sh [seconds, default 180]
#   sh /media/fat/dos-native/run_dos.sh measure  plays by itself to the first street (~2.5 min), then 40 s with the real
#                                                 clock; leave the controller alone
# Needs your own ROM (USA) in this folder as "Castlevania - Dawn of Sorrow (USA).nds". It is read, never changed.
# DOS_GPU=0 draws on the CPU, as M5 did. DOS_SCREENS=stacked|side|top|bottom|pip picks the layout.
HERE="$(cd "$(dirname "$0")" && pwd)"
SECS="${1:-180}"
ROM="$HERE/Castlevania - Dawn of Sorrow (USA).nds"
[ -f "$ROM" ] || { echo "Put your ROM here first: $ROM"; exit 1; }
LOG="$HERE/dos-$(date +%Y%m%d-%H%M%S).log"

mister_cmd() {
  # MiSTer's main program reads the commands; without it the write would block
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

echo "Loading the Pinedra SDK core ..." | tee -a "$LOG"
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

cd "$HERE"
# The host keeps its settings and console file under XDG folders; /root/.local is read-only on the MiSTer
mkdir -p "$HERE/config" "$HERE/state"
run() {
  NAME="$1"; T="$2"; shift 2
  echo "== $NAME, $T s" | tee -a "$LOG"
  env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 \
    NITROSDK_PC_INTERPOLATE=off \
    PND_HUD="${PND_HUD:-1}" PND_WAKE_KB=16 DOS_SCREENS="${DOS_SCREENS:-stacked}" \
    NITROSDK_PC_ROM_PATCH="$HERE/dos_no_required_touch_screen_v1.1.ips" "$@" \
    timeout -s USR1 -k 5 "$T" "$HERE/nitrosdk-pc" "$HERE/dos_module.so" "$ROM" > "$HERE/last-run.txt" 2>&1
  echo "exit code $?" >> "$HERE/last-run.txt"
  cat "$HERE/last-run.txt" >> "$LOG"
  grep -E "^\[dos-speed|exit code|Crashed" "$HERE/last-run.txt" | tail -${LINES_SHOWN:-4}
}

if [ "$SECS" = measure ]; then
  # The same presses as the tests on the PC: a new game (in a console of its own, so that your save stays as it is),
  # the story, the first street. The DS's clock waits for the work, so they land on the same frames every time
  { uname -a; ls -la "$HERE"; } >> "$LOG" 2>&1
  rm -rf "$HERE/measure-state"; mkdir -p "$HERE/measure-state"
  PRESSES="1300:START"
  F=1600; while [ $F -le 3400 ]; do PRESSES="$PRESSES,$F:A"; F=$((F + 200)); done
  F=3700; while [ $F -le 6900 ]; do PRESSES="$PRESSES,$F:A"; F=$((F + 300)); done
  LINES_SHOWN=40 run "to the first street, fixed clock" 200 NITROSDK_PC_FIXED_TIME=12:00 NITROSDK_PC_EXIT_FRAME=7000 \
    XDG_CONFIG_HOME="$HERE/measure-state" XDG_STATE_HOME="$HERE/measure-state" NITROSDK_PC_AUTOPRESS="$PRESSES"
  LINES_SHOWN=10 run "real clock" 40 XDG_CONFIG_HOME="$HERE/measure-state" XDG_STATE_HOME="$HERE/measure-state"
else
  # The DS's clock waits for the work. With the real clock a frame falls due every 16.7 ms whether or not the last one
  # is done, and while frames take longer than that the game's own code hardly gets to run: a black screen
  run "Dawn of Sorrow" "$SECS" NITROSDK_PC_FIXED_TIME="$(date +%H:%M)"
fi

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
