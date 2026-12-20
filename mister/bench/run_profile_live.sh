#!/bin/sh
# Where the time goes in the live build (3D on the Pinedra GPU): the room savestate (states/room.nss) is loaded on the
# first frame and run three times with the game on the TV:
#   1) plain timing, the real ms/frame
#   2) timing with the 2D renderer on a worker thread (the second core)
#   3) sampling profiler + scheduler/GPU profiles
#   sh /media/fat/dos-bench/run_profile_live.sh [frames] [state ...]   (default: 300 room)
# Loads the Pinedra SDK core itself and goes back to MiSTer's menu at the end. No input needed.
# Writes profile-live-<time>.log and pcprof-live-<state>-<time>.txt (send all back).
HERE="$(cd "$(dirname "$0")" && pwd)"
FRAMES="${1:-300}"
ROM="$HERE/Castlevania - Dawn of Sorrow (USA).nds"
STAMP="$(date +%Y%m%d-%H%M%S)"
LOG="$HERE/profile-live-$STAMP.log"
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
[ -f "$ROM" ] || { echo "ROM not found: $ROM"; exit 1; }
[ $# -gt 1 ] && { shift; STATES="$*"; } || STATES=room

mister_cmd() {
  ( echo "$1" > /dev/MiSTer_cmd ) & CMD=$!
  sleep 1; kill $CMD 2>/dev/null
}

run_one() { # name state frames mode
  NAME="$1"; STATE="$2"; N="$3"; MODE="$4"
  RUN="$HERE/run-profile"
  rm -rf "$RUN"; mkdir -p "$RUN/bios" "$RUN/mods/profiles" "$RUN/savestates/$NS"
  cp "$HERE/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
  cp "$STATE" "$RUN/savestates/$NS/slot01.nss"
  GPU2D="NDS_GPU2D_THREADED=0"
  case "$MODE" in
    profile) EXTRA="LD_PRELOAD=$HERE/lib/libpcprof.so PCPROF_OUT=$HERE/pcprof-live-$NAME-$STAMP.txt PCPROF_HZ=1000 NDS_PROFILE_SCHED=1009 NDS_PROFILE_GPU=1" ;;
    2d-thread) EXTRA=""; GPU2D="NDS_GPU2D_THREADED=1 NDS_GPU2D_WORKERS=1" ;;
    *) EXTRA="" ;;
  esac
  START=$(date +%s)
  cd "$HERE"
  env LD_LIBRARY_PATH="$HERE/lib" $EXTRA $GPU2D \
    DOS_MISTER_PINEDRA=1 DOS_MISTER_AUDIO=0 PND_HUD=0 PND_WAKE_KB=16 DOS_VSYNC=0 \
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1 SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x1209/0x0d05 \
    NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 NDS_FRONTEND_MAX_FRAMES="$N" \
    NDS_3D_THREADED=0 \
    NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1 \
    "$HERE/nds_runner" "$RUN/bios" \
      --interactive --rom "$ROM" --config "$HERE/game-mister.toml" \
      --freebios --generated-firmware --boot direct --startup-mode automatic \
      --diagnostics off --no-coverage-manifest --no-save \
      --fullscreen off --window-scale 1 --screen-layout stacked \
      --runtime-settings-path "$RUN/settings.ini" --savestate-dir "$RUN/savestates" \
      --firmware-state-path "$RUN/firmware_state.bin" \
      --mod-registry "$HERE/registry.json" --mod-data-dir "$RUN/mods" \
      --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods \
      > "$RUN/log" 2>&1
  RC=$?
  echo "   [$MODE] exit $RC after $(( $(date +%s) - START )) s" | tee -a "$LOG"
  grep -E '^\[(mister3d|dos-mister|gpu2d)\] (3D|startup|threaded)' "$RUN/log" | tee -a "$LOG"
  grep -E '^\[mister\] [0-9]' "$RUN/log" | tail -2 | tee -a "$LOG"
  grep -E '^\[sdl\] (soak|phases)' "$RUN/log" | sed -E 's/ key_presses.*//' | tee -a "$LOG"
  grep -E 'GPU2D profile|GPU3D profile|Scheduler (profile|sub)|Dispatch arm' "$RUN/log" | tee -a "$LOG"
  [ "$RC" -ne 0 ] && grep -v '^\[save\]' "$RUN/log" | tail -5 | tee -a "$LOG"
  # The first frame includes loading the savestate (2-9 s), so the steady figure leaves it out.
  awk '/^\[sdl\] phases:/ { for (i=1;i<=NF;i++) { if ($i ~ /^emu=/) { v=substr($i,5); sub(/s$/,"",v); emu=v }
                                  if ($i ~ /^max_emu_ms=/) { split(substr($i,12),a,"@f"); mx=a[1]; mf=a[2] } } }
       /^\[sdl\] soak:/  { for (i=1;i<=NF;i++) if ($i ~ /^frames=/) fr=substr($i,8) }
       END { if (fr>1) { if (mf != 0) mx = 0; printf("   >> emu ms/frame (steady, frame 0 left out): %.1f\n", (emu*1000-mx)/(fr-(mf==0))) } }' "$RUN/log" | tee -a "$LOG"
}

echo "Loading the Pinedra SDK core ..."
mister_cmd "load_core $HERE/core/PinedraSDK.rbf"
sleep 8
for NAME in $STATES; do
  STATE="$HERE/states/$NAME.nss"
  [ -f "$STATE" ] || { echo "No savestate $STATE"; continue; }
  echo "== state $NAME, $FRAMES frames" | tee -a "$LOG"
  run_one "$NAME" "$STATE" "$FRAMES" timing
  run_one "$NAME" "$STATE" "$FRAMES" 2d-thread
  run_one "$NAME" "$STATE" "$FRAMES" profile
done
rm -rf "$HERE/run-profile"
echo "Back to MiSTer's menu ..."
mister_cmd "load_core /media/fat/menu.rbf"
echo "Send back: $LOG and $HERE/pcprof-live-*-$STAMP.txt"
