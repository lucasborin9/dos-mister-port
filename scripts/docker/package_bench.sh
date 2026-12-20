#!/usr/bin/env bash
# Package the Phase 2 MiSTer benchmark into dist/dos-bench (no ROM included).
# Run inside WSL after build_runner_armhf.sh: bash scripts/docker/package_bench.sh
set -euo pipefail

NAME="${DOS_BUILD_CONTAINER:-dos-mister-build}"
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
OUT="$PORT/dist/dos-bench"

rm -rf "$OUT"; mkdir -p "$OUT/lib"
cp "$SRC/build-armhf/runner/nds_runner" "$OUT/"
# Lean MiSTer variant: raw pixels, no filters/overlays, windowed software path.
sed -E \
  -e 's/^fullscreen = .*/fullscreen = "off"/' \
  -e 's/^render_driver = .*/render_driver = "auto"/' \
  -e 's/^hd_filter = .*/hd_filter = "nearest"/' \
  -e 's/^color_mode = .*/color_mode = "native"/' \
  -e 's/^dev_hud = .*/dev_hud = false/' \
  -e 's/^enhanced_intro = .*/enhanced_intro = false/' \
  "$SRC/cdos-nintendods-recomp/game.toml" > "$OUT/game-mister.toml"
grep -E '^(fullscreen|render_driver|hd_filter|color_mode|dev_hud|enhanced_intro) ' "$OUT/game-mister.toml"
cp "$SRC/cdos-nintendods-recomp/mods/registry.json" "$OUT/"
cp "$PORT/patches/dos_no_required_touch_screen_v1.1.ips" "$OUT/"
cp "$PORT/mister/bench/run_gameplay.sh" "$PORT/mister/bench/run_profile_live.sh" "$PORT/mister/play/run_play.sh" "$OUT/"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, for run_play.sh: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"
mkdir -p "$OUT/core"
cp "$PND/lib/libGL.so.1" "$PND/lib/segv_report.so" "$OUT/lib/"
cp "$PND/core/Pinedra SDK.rbf" "$OUT/core/PinedraSDK.rbf"
mkdir -p "$OUT/states"
# Gameplay savestates live outside dist/ (it is rebuilt from scratch each time).
cp "$PORT"/bench-states/*.nss "$OUT/states/" 2>/dev/null || echo "[package] note: no bench-states/*.nss to include"
cp -L "$SRC/armhf-prefix/lib/libSDL3.so.0" "$OUT/lib/"
docker exec "$NAME" bash -lc "cp -L /usr/arm-linux-gnueabihf/lib/libstdc++.so.6 /usr/arm-linux-gnueabihf/lib/libgcc_s.so.1 /port/dist/dos-bench/lib/"
# Measurement tool: the LD_PRELOAD sampling profiler (run_gameplay.sh's profile runs).
ARMCC="--target=arm-linux-gnueabihf --gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fuse-ld=lld-20 -O2"
docker exec "$NAME" bash -lc "clang-20 $ARMCC -shared -fPIC -o /port/dist/dos-bench/lib/libpcprof.so /port/tools/pcprof.c"
docker exec "$NAME" bash -lc "llvm-strip-20 /port/dist/dos-bench/nds_runner /port/dist/dos-bench/lib/*.so* 2>/dev/null || true"
chmod +x "$OUT/nds_runner" "$OUT"/*.sh
# MiSTer's sh needs Unix line endings.
sed -i 's/\r$//' "$OUT"/*.sh
du -sh "$OUT"; ls -la "$OUT" "$OUT/lib"
