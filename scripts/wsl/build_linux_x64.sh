#!/usr/bin/env bash
# Phase 1: x86-64 Linux build of the recomp with the touch patch baked in.
# Steps: patched prepare -> recompiler -> banks -> analyze (dsd) -> promote -> native -> runner (upstream build_linux.sh).
# Run inside WSL. Usage: bash scripts/wsl/build_linux_x64.sh [step...]
#   steps: prepare recompiler banks analyze promote native runner  (default: all, in order)
set -euo pipefail

PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
R="$SRC/cdos-nintendods-recomp"
FW="$SRC/ndsrecomp"
GEN="$R/generated"
RBUILD="$GEN/build-recompiler"
JOBS="${JOBS:-$(nproc)}"
IPS=("$PORT/patches/dos_no_required_touch_screen_v1.1.ips")

step_prepare() {
  local args=()
  for p in "${IPS[@]}"; do args+=(--ips "$p"); done
  python3 -I "$PORT/tools/prepare_patched.py" --recomp "$R" "${args[@]}"
}

step_recompiler() {
  cmake -S "$FW/recompiler" -B "$RBUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DNDSRECOMP_COMPILER_CACHE=OFF \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
  cmake --build "$RBUILD" --parallel "$JOBS"
  # Upstream Python tools hard-code the Windows name.
  ln -sf nds_recompile "$RBUILD/nds_recompile.exe"
  ctest --test-dir "$RBUILD" --output-on-failure
}

emit_bank() { # config bin outdir bank shards(or -) validate(0/1)
  local cfg="$1" bin="$2" out="$3" bank="$4" shards="$5" validate="$6"
  mkdir -p "$out"; rm -f "$out/${bank}_dispatch.c"
  local cmd=("$RBUILD/nds_recompile" --config "$cfg" --bin "$bin" --out "$out" --bank "$bank")
  [[ "$shards" != "-" ]] && cmd+=(--shards "$shards")
  [[ "$validate" == 1 ]] && cmd+=(--validate-live-bytes)
  "${cmd[@]}" | grep -E '\[finder\] functions=|\[emit\] bank |\[reloc-scan\]' || true
  [[ -s "$out/${bank}_dispatch.c" ]] || { echo "[banks] dispatch not generated: $bank" >&2; exit 1; }
}

step_banks() {
  local in="$GEN/inputs"
  emit_bank "$in/arm9.toml" "$in/arm9.bin" "$GEN/banks" dos_arm9 8 1
  emit_bank "$in/arm7.toml" "$in/arm7.bin" "$GEN/banks" dos_arm7 4 1
  emit_bank "$FW/bios/freebios9.toml" "$FW/third_party/freebios/drastic_bios_arm9.bin" "$GEN/system" freebios_arm9 - 0
  emit_bank "$FW/bios/freebios7.toml" "$FW/third_party/freebios/drastic_bios_arm7.bin" "$GEN/system" freebios_arm7 - 0
}

# ds-decomp analysis: promote builds overlay banks ONLY from these symbols.
# Upstream's `build.py analyze` hard-codes dsd.exe; this uses the Linux build of
# the same pinned version. Without it all 41 overlays run in the interpreter.
DSD_URL="https://github.com/AetiasHax/ds-decomp/releases/download/v0.12.1/dsd-linux-x86_64"
DSD_SHA256="256edde804dd8e5d7bc4c0e4187f85244ee4cd1f42bb427502e01fda6af43ceb"
step_analyze() {
  local d="$R/toolchains/dsd-linux/dsd" a="$R/analysis/dsd"
  local rom="$SRC/Roms/Castlevania - Dawn of Sorrow (USA).nds"
  if [[ ! -x "$d" ]]; then
    mkdir -p "$(dirname "$d")"
    curl -sSL -o "$d.tmp" "$DSD_URL"
    echo "$DSD_SHA256  $d.tmp" | sha256sum -c - && mv "$d.tmp" "$d" && chmod +x "$d"
  fi
  echo "$DSD_SHA256  $d" | sha256sum -c --quiet -
  mkdir -p "$a"
  [[ -f "$a/extracted/config.yaml" ]] || "$d" rom extract --rom "$rom" --output-path "$a/extracted" > "$a/extract.log" 2>&1
  [[ -f "$a/project/arm9/module.yaml" ]] || "$d" init --rom-config "$a/extracted/config.yaml" \
      --output-path "$a/project" --build-path "$a/build" > "$a/init.log" 2>&1 || true
  ls "$a"/project/arm9/overlays/ov*/symbols.txt >/dev/null || { echo "[analyze] no overlay symbols" >&2; exit 1; }
  echo "[analyze] $(ls -d "$a"/project/arm9/overlays/ov* | wc -l) overlays analysed"
}

step_promote() {
  (cd "$R" && python3 tools/build.py promote)
}

# Native replacements (port/native) registered ahead of the recompiled banks.
step_native() {
  python3 -I "$PORT/tools/native/gen_native_bank.py" --recomp "$R"
}

step_runner() {
  (cd "$R" && bash tools/build_linux.sh)
}

steps=("$@")
[[ ${#steps[@]} -eq 0 ]] && steps=(prepare recompiler banks analyze promote native runner)
for s in "${steps[@]}"; do
  echo "=== $s"
  "step_$s"
done
echo "=== done: ${steps[*]}"
