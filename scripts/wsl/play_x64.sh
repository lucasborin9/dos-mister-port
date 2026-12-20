#!/usr/bin/env bash
# Play the x86-64 Linux build in a WSLg window, with the touch patch active.
# Run inside WSL: bash "<project>/scripts/wsl/play_x64.sh"
# Extra arguments are passed to nds_runner. Log: ~/dos-mister/run-x64/play.log
set -euo pipefail

PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
R="$SRC/cdos-nintendods-recomp"
RUN="${DOS_RUN:-$HOME/dos-mister/run-x64}"
ROM="$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds"
IPS="$PORT/patches/dos_no_required_touch_screen_v1.1.ips"

mkdir -p "$RUN/mods/profiles" "$RUN/bios" "$RUN/savestates" "$RUN/saves"
cp -u "$IPS" "$RUN/mods/profiles/"

cd "$R/runtime"
export NDS_HOSTPROF=off
# Savestates are normally tied to the exact build. A shared id lets states made
# here (Shift+F1..F12 saves slot N) load in the MiSTer armhf benchmark build.
export NDS_SAVESTATE_BUILD_ID=dosbench
exec ./nds_runner "$RUN/bios" \
  --interactive --rom "$ROM" --config "$R/game.toml" \
  --freebios --generated-firmware --boot direct --startup-mode automatic \
  --diagnostics off --no-coverage-manifest \
  --runtime-settings-path "$RUN/saves/dos-settings.ini" \
  --savestate-dir "$RUN/savestates" --save-path "$RUN/saves/dos.sav" \
  --firmware-state-path "$RUN/firmware_state.bin" \
  --mod-registry "$R/mods/registry.json" --mod-data-dir "$RUN/mods" \
  --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods \
  "$@" 2>&1 | tee "$RUN/play.log"
