#!/bin/sh
# M2: NitroSDK-PC's host on the MiSTer, running the stand-in test module (tools/nsp_mister/test_module.c).
#   sh /media/fat/dos-nsp/run_nsp_test.sh [seconds, default 60]
# It loads the Pinedra SDK core itself, then runs the host for the given time and brings MiSTer's menu back.
# What to check on the TV and with the controller:
#   top screen:    coloured stripes scrolling left, and a white square that the D-pad moves
#   bottom screen: dark grey, turning another colour while any button is held
#   sound:         a tone while A is held (440 Hz), a higher one while B is held (880 Hz)
# DOS_SCREENS=stacked|side|top|bottom|pip picks the layout, as for the recomp build.
HERE="$(cd "$(dirname "$0")" && pwd)"
SECS="${1:-60}"
LOG="$HERE/nsp-$(date +%Y%m%d-%H%M%S).log"

mister_cmd() {
  # MiSTer's main program reads the commands; without it the write would block
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

echo "Loading the Pinedra SDK core ..." | tee -a "$LOG"
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

echo "== test module, $SECS s" | tee -a "$LOG"
cd "$HERE"
# The host keeps its settings and console file under XDG folders; /root/.local is read-only on the MiSTer
mkdir -p "$HERE/config" "$HERE/state"
env LD_LIBRARY_PATH="$HERE/lib" XDG_CONFIG_HOME="$HERE/config" XDG_STATE_HOME="$HERE/state" DOS_MISTER_PINEDRA=1 PND_HUD="${PND_HUD:-1}" PND_WAKE_KB=16 \
  DOS_SCREENS="${DOS_SCREENS:-stacked}" NITROSDK_PC_EXIT_FRAME=$((SECS * 60)) \
  "$HERE/nitrosdk-pc" "$HERE/test_module.so" "$HERE/test.nds" > "$HERE/last-run.txt" 2>&1
echo "exit code $?" >> "$HERE/last-run.txt"
cat "$HERE/last-run.txt" >> "$LOG"
grep -vE "^\[pnd" "$HERE/last-run.txt" | tail -20

echo "Back to MiSTer's menu ..." | tee -a "$LOG"
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG"
