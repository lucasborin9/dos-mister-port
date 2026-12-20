#!/bin/sh
# Dawn of Sorrow on the TV, through the Pinedra GPU: 3D on the GPU, sound, saving.
#   sh /media/fat/dos-bench/run_play.sh [room|boss]
# With no argument the game boots normally and saves to saves/dos.sav (written once the game has been quiet
# for 2 s, not on every write); room or boss starts from that test savestate and saves nothing.
# Loads the Pinedra SDK core itself. To stop: Ctrl+C in this ssh session, or load another core from MiSTer's OSD.
# Layout and the rest are environment variables (see port/mister/mister_present.c), e.g.
#   DOS_SCREENS=stacked sh /media/fat/dos-bench/run_play.sh
HERE="$(cd "$(dirname "$0")" && pwd)"
ROM="$HERE/Castlevania - Dawn of Sorrow (USA).nds"
LOG="$HERE/play-$(date +%Y%m%d-%H%M%S).log"
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
[ -f "$ROM" ] || { echo "ROM not found: $ROM"; exit 1; }

mister_cmd() {
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

RUN="$HERE/run-play"
rm -rf "$RUN"; mkdir -p "$RUN/bios" "$RUN/mods/profiles" "$RUN/savestates/$NS"
cp "$HERE/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
STATE_ARGS=""
mkdir -p "$HERE/saves"
SAVE_ARGS="--save-path $HERE/saves/dos.sav"
if [ -n "$1" ]; then
  [ -f "$HERE/states/$1.nss" ] || { echo "No savestate $HERE/states/$1.nss"; exit 1; }
  cp "$HERE/states/$1.nss" "$RUN/savestates/$NS/slot01.nss"
  STATE_ARGS="NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1"
  SAVE_ARGS="--no-save"
fi

echo "Loading the Pinedra SDK core ..."
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8

echo "Starting the game (log: $LOG). Ctrl+C to stop."
cd "$HERE"
env LD_LIBRARY_PATH="$HERE/lib" $STATE_ARGS \
  DOS_MISTER_PINEDRA=1 PND_HUD="${PND_HUD:-1}" PND_WAKE_KB=16 \
  SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1 SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x1209/0x0d05 \
  NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 \
  NDS_GPU2D_THREADED=0 NDS_3D_THREADED=0 \
  "$HERE/nds_runner" "$RUN/bios" \
    --interactive --rom "$ROM" --config "$HERE/game-mister.toml" \
    --freebios --generated-firmware --boot direct --startup-mode automatic \
    --diagnostics off --no-coverage-manifest $SAVE_ARGS \
    --fullscreen off --window-scale 1 --screen-layout stacked \
    --runtime-settings-path "$RUN/settings.ini" --savestate-dir "$RUN/savestates" \
    --firmware-state-path "$RUN/firmware_state.bin" \
    --mod-registry "$HERE/registry.json" --mod-data-dir "$RUN/mods" \
    --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods \
  > "$LOG" 2>&1 &
PID=$!
# Ctrl+C stops the game (a background job of a script does not get it itself)
trap 'kill $PID 2>/dev/null' INT TERM
# MiSTer's grep (BusyBox) has no --line-buffered: show the newest status line every few seconds instead
LAST=""
while kill -0 $PID 2>/dev/null; do
  sleep 3
  NOW="$(grep -E '^\[mister\]' "$LOG" | tail -1)"
  [ -n "$NOW" ] && [ "$NOW" != "$LAST" ] && echo "$NOW" && LAST="$NOW"
done
wait $PID 2>/dev/null
echo "Game ended. Last lines of the log:"
grep -v -E '^\[(save|mister)\]' "$LOG" | tail -8

echo "Back to MiSTer's menu ..."
mister_cmd "load_core /media/fat/menu.rbf"
echo "Log: $LOG"
