#!/usr/bin/env bash
# Headless x86-64 benchmark, same harness as the MiSTer one, for relative comparisons.
# Usage: bash scripts/wsl/bench_x64.sh <frames> [extra nds_runner args...]
# Env: any NDS_* / SDL_* variables are passed through. Prints soak/phases lines and save-write count.
set -uo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
R="$SRC/cdos-nintendods-recomp"
FRAMES="${1:-600}"; shift || true
RUN="$(mktemp -d)"
mkdir -p "$RUN/bios" "$RUN/savestates" "$RUN/saves" "$RUN/mods/profiles"
cp "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" "$RUN/mods/profiles/"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-dummy}" SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-dummy}"
export NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 NDS_FRONTEND_MAX_FRAMES="$FRAMES"
cd "$R/runtime"
./nds_runner "$RUN/bios" --interactive --rom "$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds" --config "$R/game.toml" \
  --freebios --generated-firmware --boot direct --startup-mode automatic --diagnostics off --no-coverage-manifest \
  --runtime-settings-path "$RUN/saves/s.ini" --savestate-dir "$RUN/savestates" --save-path "$RUN/saves/dos.sav" \
  --firmware-state-path "$RUN/fw.bin" --mod-registry "$R/mods/registry.json" --mod-data-dir "$RUN/mods" \
  --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods "$@" > "$RUN/log" 2>&1
echo "args: $* | exit $?"
grep -E '^\[execution\]|^\[sdl\] (soak|phases)' "$RUN/log" | sed -E 's/ key_presses.*//'
echo "save writes: $(grep -c '\[save\] wrote' "$RUN/log")"
awk '/^\[sdl\] phases/ { match($0, /emu=([0-9.]+)s/, a); print "emu ms/frame: " a[1]*1000/'"$FRAMES"' }' "$RUN/log"
cp "$RUN/log" /tmp/last_bench.log; grep -iE "refus|invalid|error|unsupported" "$RUN/log" | head -5; rm -rf "$RUN"
