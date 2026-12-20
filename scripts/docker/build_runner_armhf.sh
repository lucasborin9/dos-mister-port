#!/usr/bin/env bash
# Cross-build nds_runner for MiSTer (armhf) inside the build container.
# Needs: generated banks from scripts/wsl/build_linux_x64.sh (prepare..promote),
#        SDL3 from scripts/docker/build_sdl3_armhf.sh.
# Run inside WSL: bash scripts/docker/build_runner_armhf.sh [--clean]
set -euo pipefail

NAME="${DOS_BUILD_CONTAINER:-dos-mister-build}"
CLEAN=0; [[ "${1:-}" == "--clean" ]] && CLEAN=1
SHA1=47530ff87e608f88105a314fdf36dc385f8dec94

docker exec "$NAME" bash -lc "
set -euo pipefail
R=/src/cdos-nintendods-recomp
B=/src/build-armhf/runner
[ $CLEAN = 1 ] && rm -rf \$B
cmake -S /src/ndsrecomp/runner -B \$B -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/port/cmake/mister-armhf.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS_RELEASE='-O2 -DNDEBUG' -DCMAKE_CXX_FLAGS_RELEASE='-O2 -DNDEBUG' \
  -DNDSRECOMP_COMPILER_CACHE=OFF \
  -DNDS_SDL_BACKEND=SDL3 -DSDL3_DIR=/src/armhf-prefix/lib/cmake/SDL3 \
  -DNDS_GENERATED_DIR=\$R/generated/system \
  -DNDS_RECOMP_UI_ROOT=/src/recomp-ui \
  -DNDS_BOOTSTRAP_FIRMWARE=ON -DNDS_LEAN_DIAGNOSTICS=ON \
  -DNDS_GX_COMMAND_CACHE=ON -DNDS_CAPTURE_VIEW_REUSE=ON -DNDS_3D_GEOMETRY=NATIVE \
  -DNDS_ENABLE_COMPUTE_RENDERER=OFF \
  -DDOS_MISTER_PORT_DIR=/port \
  -DNDS_TITLE_BANK_DIRS=\"\$R/generated/banks;\$R/generated/banks-promoted\" \
  -DNDS_TITLE_ROM_SHA1S=\"$SHA1;$SHA1\"
cmake --build \$B --target nds_runner --parallel \$(nproc) -- -k 0 2>&1 | tee \$B/build.log | grep -E 'error:|FAILED|warning: .*(truncat|-Wshorten|pointer-to-int|int-to-pointer)' | head -80 || true
file \$B/nds_runner 2>/dev/null || echo 'nds_runner not built'
"
