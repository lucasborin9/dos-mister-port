#!/usr/bin/env bash
# Run the armhf nds_runner under qemu-arm from each bench savestate and print
# the frame hash, for comparison with the x64 build at the same frame count:
#   bash scripts/docker/qemu_state_check.sh [frames] [DOS_NATIVE value]
#   bash scripts/wsl/native_check.sh <frames> on      (x64 reference)
# Run inside WSL; uses the dos-mister-build container.
set -euo pipefail
FRAMES="${1:-60}"
NATIVE="${2:-1}"
docker start dos-mister-build >/dev/null
docker exec -e FRAMES="$FRAMES" -e NATIVE="$NATIVE" dos-mister-build bash -lc '
set -uo pipefail
R=/src/cdos-nintendods-recomp
BIN=/src/build-armhf/runner/nds_runner
RUN=/tmp/qemu-run
NS="47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46"
ROM="/src/Roms/Castlevania - Dawn of Sorrow (USA).nds"
mkdir -p $RUN/bios $RUN/mods/profiles $RUN/savestates/$NS
cp /port/patches/dos_no_required_touch_screen_v1.1.ips $RUN/mods/profiles/
for s in /port/bench-states/*.nss; do
  name=$(basename $s .nss)
  cp $s $RUN/savestates/$NS/slot01.nss
  log=$RUN/$name.log
  ( cd $R/runtime && env DOS_NATIVE=$NATIVE SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
      NDS_HOSTPROF=off NDS_FRONTEND_STATS=1 NDS_FRONTEND_MAX_FRAMES=$FRAMES \
      NDS_GPU2D_WORKERS=1 NDS_3D_THREADED=0 \
      NDS_SAVESTATE_BUILD_ID=dosbench NDS_STARTUP_STATE_SLOT=1 \
      QEMU_LD_PREFIX=/usr/arm-linux-gnueabihf LD_LIBRARY_PATH=/src/armhf-prefix/lib:/usr/arm-linux-gnueabihf/lib:/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf \
      timeout 1200 qemu-arm $BIN $RUN/bios --interactive --rom "$ROM" --config $R/game.toml \
        --freebios --generated-firmware --boot direct --startup-mode automatic \
        --diagnostics off --no-coverage-manifest --no-save --fullscreen off --window-scale 1 \
        --screen-layout stacked --runtime-settings-path $RUN/settings.ini \
        --savestate-dir $RUN/savestates --firmware-state-path $RUN/fw.bin \
        --mod-registry $R/mods/registry.json --mod-data-dir $RUN/mods \
        --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods > $log 2>&1 )
  echo "$name armhf/qemu DOS_NATIVE=$NATIVE $(grep -o "frame_fnv=([0-9a-f,]*)" $log || echo "no hash (exit $?)")"
  grep -E "^\[dos-native\] .*dispatched|startup state load failed" $log || true
done
'
