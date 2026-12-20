#!/usr/bin/env bash
# Record runtime coverage (interpreted entry points, mainly the ARM7 code in WRAM) from the bench savestates.
# promote (build_linux_x64.sh promote) turns these into native banks (e.g. dosprom_arm7_alias_037f7e90).
# The manifests hold code pages from your ROM: they go to the recomp tree ($R/run), never into this repo.
set -uo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC=~/dos-mister/src; R=$SRC/cdos-nintendods-recomp; RUN=~/dos-mister/run-cov
ROM="$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds"
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
mkdir -p $RUN/bios $RUN/mods/profiles $RUN/savestates/$NS
cp -u "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" $RUN/mods/profiles/
for s in "$PORT"/bench-states/*.nss; do
  name=$(basename "$s" .nss)
  cp "$s" $RUN/savestates/$NS/slot01.nss
  ( cd $R/runtime && env DOS_NATIVE=1 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 \
     NDS_FRONTEND_MAX_FRAMES=1200 NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1 \
     timeout 600 ./nds_runner $RUN/bios --interactive --rom "$ROM" --config $R/game.toml \
       --freebios --generated-firmware --boot direct --startup-mode automatic \
       --coverage-manifest $RUN/$name-coverage-a7.json --no-save --fullscreen off --window-scale 1 \
       --screen-layout stacked --runtime-settings-path $RUN/settings.ini \
       --savestate-dir $RUN/savestates --firmware-state-path $RUN/fw.bin \
       --mod-registry $R/mods/registry.json --mod-data-dir $RUN/mods \
       --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods > $RUN/$name.log 2>&1 )
  echo "$name exit $?"; grep -E '^\[coverage\]|dispatch' $RUN/$name.log | head -8
done
ls -la $RUN/*.json
mkdir -p $R/run && cp $RUN/*-coverage-a7.json $R/run/ && echo "copied to $R/run; now run: bash scripts/wsl/build_linux_x64.sh promote native runner"
