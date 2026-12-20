#!/usr/bin/env bash
# Package the 3D renderer replay benchmark for the MiSTer into dist/dos-gxreplay.
# Needs: tools/gxreplay built for armhf (/src/gxcap/gxreplay-armhf) and captures
# from scripts/wsl/gx_capture.sh. The captures hold game data from your ROM:
# dist/ is not part of the repository.
set -euo pipefail
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
OUT="$PORT/dist/dos-gxreplay"
rm -rf "$OUT"; mkdir -p "$OUT"
cp "$SRC/gxcap/gxreplay-armhf" "$OUT/gxreplay"
docker exec dos-mister-build llvm-strip-20 "/port/dist/dos-gxreplay/gxreplay" 2>/dev/null || true
cp "$SRC"/gxcap/*.dosgx "$OUT/"
sed 's/\r$//' "$PORT/mister/gxreplay/run_gxreplay.sh" > "$OUT/run_gxreplay.sh"
sed 's/\r$//' "$PORT/mister/gxreplay/run_pinedra.sh" > "$OUT/run_pinedra.sh"
# Pinedra's driver (LGPL) and core (GPL) from the SDK release, as its ports ship them: never in the repository
PND="${PINEDRA_SDK:-$SRC/pinedra/sdk/pinedra-sdk-0.5.83}"
mkdir -p "$OUT/lib" "$OUT/core"
cp "$PND/lib/libGL.so.1" "$PND/lib/segv_report.so" "$OUT/lib/"
cp "$PND/core/Pinedra SDK.rbf" "$OUT/core/PinedraSDK.rbf"
chmod +x "$OUT/gxreplay" "$OUT/run_gxreplay.sh" "$OUT/run_pinedra.sh"
du -sh "$OUT"; ls -la "$OUT"
