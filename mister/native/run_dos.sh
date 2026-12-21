#!/bin/sh
# M5: Dawn of Sorrow on NitroSDK-PC's host, first run of the real game on the MiSTer.
#   sh /media/fat/dos-native/run_dos.sh [seconds, default 180]
#   sh /media/fat/dos-native/run_dos.sh check    three 30-second runs, for finding why it doesn't start
# Needs your own ROM (USA) in this folder as "Castlevania - Dawn of Sorrow (USA).nds". It is read, never changed.
# DOS_SCREENS=stacked|side|top|bottom|pip picks the layout.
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
    PND_HUD="${PND_HUD:-1}" PND_WAKE_KB=16 DOS_SCREENS="${DOS_SCREENS:-stacked}" \
    NITROSDK_PC_ROM_PATCH="$HERE/dos_no_required_touch_screen_v1.1.ips" "$@" \
    timeout -s USR1 -k 5 "$T" "$HERE/nitrosdk-pc" "$HERE/dos_module.so" "$ROM" > "$HERE/last-run.txt" 2>&1
  echo "exit code $?" >> "$HERE/last-run.txt"
  cat "$HERE/last-run.txt" >> "$LOG"
  grep -E "^\[dos-speed|exit code|Crashed" "$HERE/last-run.txt" | tail -4
}

if [ "$SECS" = check ]; then
  # Three short runs that tell apart the clock, the display and the processor when the game doesn't get going
  { uname -a; ls -la "$HERE"; cat /proc/cpu/alignment; } >> "$LOG" 2>&1
  run "real clock" 30
  run "fixed clock" 30 NITROSDK_PC_FIXED_TIME=12:00
  rm -rf "$HERE/shots"; mkdir -p "$HERE/shots"
  run "no display" 30 DOS_MISTER_PINEDRA=0 NITROSDK_PC_HEADLESS=1 NITROSDK_PC_SCREENSHOTS="$HERE/shots" \
    NITROSDK_PC_SCREENSHOT_EVERY=100 NITROSDK_PC_SCREENSHOT_SIZE=ds
  for f in "$HERE"/shots/*; do echo "shot $(basename "$f") $(gzip -c "$f" | wc -c)"; done >> "$LOG"
else
  # The DS's clock waits for the work. With the real clock a frame falls due every 16.7 ms whether or not the last one
  # is done, and while frames take longer than that the game's own code hardly gets to run: a black screen
  run "Dawn of Sorrow" "$SECS" NITROSDK_PC_FIXED_TIME="$(date +%H:%M)"
fi

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
