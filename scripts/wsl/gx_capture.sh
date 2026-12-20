#!/usr/bin/env bash
# Record the 3D engine's input and melonDS's output from each bench savestate,
# for the renderer replay benchmark (tools/gxreplay). Output files contain game
# data from your ROM and stay in $OUT (outside the repository).
#   bash scripts/wsl/gx_capture.sh [frames]
set -uo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
R="$SRC/cdos-nintendods-recomp"
RUN="${DOS_RUN:-$HOME/dos-mister/run-gxcap}"
OUT="${DOS_GXCAP_OUT:-$SRC/gxcap}"
ROM="$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds"
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
FRAMES="${1:-120}"

mkdir -p "$RUN/bios" "$RUN/mods/profiles" "$RUN/savestates/$NS" "$OUT"
cp -u "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
for s in "$PORT"/bench-states/*.nss; do
  name="$(basename "$s" .nss)"
  cp "$s" "$RUN/savestates/$NS/slot01.nss"
  ( cd "$R/runtime" && env DOS_GX_CAPTURE="$OUT/$name.dosgx" DOS_GX_CAPTURE_FRAMES="$FRAMES" \
      SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 \
      NDS_FRONTEND_MAX_FRAMES=$((FRAMES + 10)) NDS_GPU2D_WORKERS=1 NDS_3D_THREADED=0 \
      NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1 \
      timeout 300 ./nds_runner "$RUN/bios" --interactive --rom "$ROM" --config "$R/game.toml" \
        --freebios --generated-firmware --boot direct --startup-mode automatic \
        --diagnostics off --no-coverage-manifest --no-save --fullscreen off --window-scale 1 \
        --screen-layout stacked --runtime-settings-path "$RUN/settings.ini" \
        --savestate-dir "$RUN/savestates" --firmware-state-path "$RUN/fw.bin" \
        --mod-registry "$R/mods/registry.json" --mod-data-dir "$RUN/mods" \
        --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods > "$RUN/$name.log" 2>&1 )
  grep -E '^\[dos-gxcap\]|startup state load failed' "$RUN/$name.log"
  ls -la "$OUT/$name.dosgx" 2>/dev/null | awk '{print "  " $5 " bytes  " $NF}'
done
