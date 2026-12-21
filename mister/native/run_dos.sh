#!/bin/sh
# M5: Dawn of Sorrow on NitroSDK-PC's host, first run of the real game on the MiSTer.
#   sh /media/fat/dos-native/run_dos.sh [seconds, default 180]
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

echo "== Dawn of Sorrow, $SECS s" | tee -a "$LOG"
cd "$HERE"
# The host keeps its settings and console file under XDG folders; /root/.local is read-only on the MiSTer
mkdir -p "$HERE/config" "$HERE/state"
env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 PND_HUD="${PND_HUD:-1}" PND_WAKE_KB=16 \
  DOS_SCREENS="${DOS_SCREENS:-stacked}" NITROSDK_PC_ROM_PATCH="$HERE/dos_no_required_touch_screen_v1.1.ips" \
  timeout -s USR1 -k 5 "$SECS" "$HERE/nitrosdk-pc" "$HERE/dos_module.so" "$ROM" > "$HERE/last-run.txt" 2>&1
echo "exit code $?" >> "$HERE/last-run.txt"
cat "$HERE/last-run.txt" >> "$LOG"
grep -vE "^\[pnd" "$HERE/last-run.txt" | tail -20

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
