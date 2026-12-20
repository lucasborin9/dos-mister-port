#!/usr/bin/env bash
# Behaviour check for native replacements (port/native): runs gameplay
# savestates with the replacements off and on, compares the frame hashes, and
# reports emu ms/frame. Identical hashes = behaviour matches the recompiled code.
#   bash scripts/wsl/native_check.sh [frames] [mode...]
#   modes: off on verify-quad verify-loop   (default: off on)
#   DOS_STATES="room" runs only the named savestates from bench-states/
set -uo pipefail

PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
R="$SRC/cdos-nintendods-recomp"
RUN="${DOS_RUN:-$HOME/dos-mister/run-native}"
ROM="$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds"
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
FRAMES="${1:-600}"; shift || true
MODES=("$@"); [[ ${#MODES[@]} -eq 0 ]] && MODES=(off on)

mkdir -p "$RUN/bios" "$RUN/mods/profiles" "$RUN/savestates/$NS"
cp -u "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
STATE_FILES=()
if [[ -n "${DOS_STATES:-}" ]]; then for n in $DOS_STATES; do STATE_FILES+=("$PORT/bench-states/$n.nss"); done
else STATE_FILES=("$PORT"/bench-states/*.nss); fi
for s in "${STATE_FILES[@]}"; do
  name="$(basename "$s" .nss)"
  cp "$s" "$RUN/savestates/$NS/slot01.nss"
  for mode in "${MODES[@]}"; do
    case "$mode" in
      off) envs=(DOS_NATIVE=0) ;; on) envs=(DOS_NATIVE=1) ;; verify-quad) envs=(DOS_NATIVE_VERIFY=02004280) ;; verify-loop) envs=(DOS_NATIVE_VERIFY=02004108) ;;
    esac
    log="$RUN/$name-$mode.log"
    ( cd "$R/runtime" && env "${envs[@]}" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
      NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 NDS_FRONTEND_MAX_FRAMES="$FRAMES" \
      NDS_GPU2D_WORKERS=1 NDS_3D_THREADED=0 \
      NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1 \
      timeout 300 ./nds_runner "$RUN/bios" --interactive --rom "$ROM" --config "$R/game.toml" \
        --freebios --generated-firmware --boot direct --startup-mode automatic \
        --diagnostics off --no-coverage-manifest --no-save --fullscreen off --window-scale 1 \
        --screen-layout stacked --runtime-settings-path "$RUN/settings.ini" \
        --savestate-dir "$RUN/savestates" --firmware-state-path "$RUN/fw.bin" \
        --mod-registry "$R/mods/registry.json" --mod-data-dir "$RUN/mods" \
        --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods > "$log" 2>&1 )
    hash="$(grep -o 'frame_fnv=([0-9a-f,]*)' "$log")"
    ms="$(awk '/^\[sdl\] phases:/ { for (i=1;i<=NF;i++) if ($i ~ /^emu=/) { v=substr($i,5); sub(/s$/,"",v); e=v } }
               /^\[sdl\] soak:/  { for (i=1;i<=NF;i++) if ($i ~ /^frames=/) f=substr($i,8) }
               END { if (f>0) printf("%.2f", e*1000/f) }' "$log")"
    printf '%-5s %-8s %s  emu %s ms/frame\n' "$name" "$mode" "$hash" "$ms"
    grep -E '^\[dos-native\]|startup state load failed' "$log"
  done
done
