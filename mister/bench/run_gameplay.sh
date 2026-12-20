#!/bin/sh
# Gameplay benchmark on the MiSTer: every savestate in states/*.nss is loaded
# on the first frame, then run headless three times:
#   1) plain timing with the native replacements off (DOS_NATIVE=0)
#   2) plain timing with them on (the default), the real ms/frame
#   3) sampling profiler + scheduler/GPU profiles, where the time goes
#   sh /media/fat/dos-bench/run_gameplay.sh [frames]
# Writes gameplay-<time>.log and pcprof-<state>-<time>.txt (send all back).
HERE="$(cd "$(dirname "$0")" && pwd)"
FRAMES="${1:-300}"
ROM="$HERE/Castlevania - Dawn of Sorrow (USA).nds"
STAMP="$(date +%Y%m%d-%H%M%S)"
LOG="$HERE/gameplay-$STAMP.log"
# Where the runner looks for slot01 with the touch patch campaign active:
# <savestate-dir>/<clean ROM SHA-1>/profiles/<campaign namespace>/
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
[ -f "$ROM" ] || { echo "ROM not found: $ROM"; exit 1; }
ls "$HERE"/states/*.nss >/dev/null 2>&1 || { echo "No savestates in $HERE/states/"; exit 1; }

run_one() { # name state frames mode
  NAME="$1"; STATE="$2"; N="$3"; MODE="$4"
  RUN="$HERE/run-gameplay"
  rm -rf "$RUN"; mkdir -p "$RUN/bios" "$RUN/mods/profiles" "$RUN/savestates/$NS"
  cp "$HERE/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
  cp "$STATE" "$RUN/savestates/$NS/slot01.nss"
  if [ "$MODE" = profile ]; then
    EXTRA="LD_PRELOAD=$HERE/lib/libpcprof.so PCPROF_OUT=$HERE/pcprof-$NAME-$STAMP.txt PCPROF_HZ=1000 NDS_PROFILE_SCHED=1009 NDS_PROFILE_GPU=1"
  elif [ "$MODE" = native-off ]; then
    EXTRA="DOS_NATIVE=0"
  else
    EXTRA=""
  fi
  START=$(date +%s)
  cd "$HERE"
  env LD_LIBRARY_PATH="$HERE/lib" $EXTRA \
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 NDS_FRONTEND_MAX_FRAMES="$N" \
    NDS_GPU2D_WORKERS=1 NDS_3D_THREADED=0 \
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
  grep -E '^\[(savestate|dos-mister|dos-native)\]' "$RUN/log" | tee -a "$LOG"
  grep -E '^\[sdl\] (soak|phases)' "$RUN/log" | sed -E 's/ key_presses.*//' | tee -a "$LOG"
  grep -E 'GPU2D profile|GPU3D profile|Scheduler (profile|sub)' "$RUN/log" | tee -a "$LOG"
  [ "$RC" -ne 0 ] && grep -v '^\[save\]' "$RUN/log" | tail -5 | tee -a "$LOG"
  awk '/^\[sdl\] phases:/ { for (i=1;i<=NF;i++) if ($i ~ /^emu=/) { v=substr($i,5); sub(/s$/,"",v); emu=v } }
       /^\[sdl\] soak:/  { for (i=1;i<=NF;i++) if ($i ~ /^frames=/) fr=substr($i,8) }
       END { if (fr>0) printf("   >> emu ms/frame: %.1f\n", emu*1000/fr) }' "$RUN/log" | tee -a "$LOG"
}

for STATE in "$HERE"/states/*.nss; do
  NAME="$(basename "$STATE" .nss)"
  echo "== state $NAME, $FRAMES frames" | tee -a "$LOG"
  run_one "$NAME" "$STATE" "$FRAMES" native-off
  run_one "$NAME" "$STATE" "$FRAMES" timing
  run_one "$NAME" "$STATE" "$FRAMES" profile
done
echo "Send back: $LOG and $HERE/pcprof-*-$STAMP.txt"
