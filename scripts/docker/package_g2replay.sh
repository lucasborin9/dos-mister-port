#!/usr/bin/env bash
# Build g2replay for armhf in the build container and package it for the MiSTer into dist/dos-g2replay, with the
# walking room captures from scripts/wsl/g2_capture.sh (DOS_INPUT_SCRIPT="0=FEF,120=FDF", 240 frames).
# Run in WSL. The captures hold game data from your ROM: dist/ is not part of the repository.
#   bash scripts/docker/package_g2replay.sh [capture dir, default ~/dos-mister/src/gxcap-walk]
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
CAP="${1:-$SRC/gxcap-walk}"
NAME=dos-mister-build
OUT="$PORT/dist/dos-g2replay"
docker start "$NAME" >/dev/null
# Linked at a fixed address above the DS's (NitroSDK-PC maps the DS's memory at its own addresses, 0x01FF8000 up):
# loaded low as a PIE, the program's ~30 MB of static arrays would cover ITCM
ARMCC="--target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fuse-ld=lld-20 -no-pie -Wl,--image-base=0x20000000"
docker exec -e PKG_CONFIG_LIBDIR=/nonexistent -e SDL3_FLAGS="-L/src/armhf-prefix/lib -lSDL3" "$NAME" \
  bash /port/tools/g2replay/build.sh /src/nitrosdk-pc /src/g2replay-armhf clang-20 $ARMCC -I/src/armhf-prefix/include
rm -rf "$OUT"; mkdir -p "$OUT/lib" "$OUT/core"
cp "$SRC/g2replay-armhf" "$OUT/g2replay"
docker exec "$NAME" llvm-strip-20 /port/dist/dos-g2replay/g2replay
cp "$CAP/room.dosg2" "$CAP/room.dosgx" "$OUT/"
sed 's/\r$//' "$PORT/mister/g2replay/run_g2replay.sh" > "$OUT/run_g2replay.sh"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, as its ports ship them: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"
cp "$PND/lib/libGL.so.1" "$PND/lib/segv_report.so" "$OUT/lib/"
cp "$PND/core/Pinedra SDK.rbf" "$OUT/core/PinedraSDK.rbf"
cp -L "$SRC/armhf-prefix/lib/libSDL3.so.0" "$OUT/lib/"
chmod +x "$OUT/g2replay" "$OUT/run_g2replay.sh"
du -sh "$OUT"; ls -la "$OUT"
