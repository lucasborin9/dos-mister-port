#!/usr/bin/env bash
# Build the DoS game module for the MiSTer (armhf): NitroSDK-PC's SDK layer and C library, the module's own start and
# BIOS stand-ins (port/dos_module), and the glue that tools/dos_module/gen_glue.py writes from the decomp's symbols.
# The game's own code is not in it: the module reads it from the ROM at start (docs/native-port-plan.md, M4).
# Runs in the build container (scripts/docker/package_dos_module.sh):
#   bash tools/dos_module/build_module.sh <nitrosdk-pc dir> <SDK headers dir> <work dir> <out .so>
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT="$(cd "$HERE/../.." && pwd)"
N="$1"; SDKINC="$2"; WORK="$3"; OUT="$4"
CC="${CC:-clang-20}"
NM="${NM:-llvm-nm-20}"
TARGET="--target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -marm"
# The game's code passes floats in integer registers (soft-float), so the module does too; it has no float
# arguments to the host's table
ABI="-mfloat-abi=softfp"
mkdir -p "$WORK/obj"
rm -f "$WORK"/obj/*.o

# Layer sources that don't build against these headers yet, or aren't needed: the game's own code keeps these
# functions (math, digest, cartridge), and the online and download-play parts are left out
SKIP='/(dwc|nitrowifi|dsprot)/|/math/math\.c$|/dgt/dgt\.c$|/ctrdg/ctrdg\.c$|/mb/mb\.c$'
LAYER=$(find "$N/sdk" -name '*.c' | grep -Ev "$SKIP" | grep -v '/overlay_sections\.c$' | sort)

# No overlay of the game is code in the module, so the overlay data table is empty
cat > "$WORK/overlays.c" <<EOF
#include "$N/sdk/overlay_sections.h"
const PcOverlaySections pc_overlay_sections[] = {{0}};
const unsigned int pc_overlay_section_count = 0;
EOF

COMMON="$TARGET $ABI -fPIC -O2 -g -std=gnu11 -nostdinc -fno-strict-aliasing -fwrapv -fno-common -fno-stack-protector \
  -fno-builtin -fno-delete-null-pointer-checks -w"
SDKDEF="-DSDK_ARM9 -DSDK_CODE_ARM -DSDK_TS -DSDK_FINALROM -DSDK_CW"
# nitro/fx/fx_const.h is generated in the SDK's own build, from its table
mkdir -p "$WORK/gen/nitro/fx"
python3 "$SDKINC/gen/nitro/fx/gen_fx_const.py" "$SDKINC/gen/nitro/fx/fx_const.csv" "$WORK/gen/nitro/fx/fx_const.h"
INC="-I$N/sdk/include -I$N/libc/include -I$SDKINC/include -I$WORK/gen -I$N/include -I$N/sdk"

fail=0
for f in $LAYER "$N/sdk/overlay_sections.c" "$WORK/overlays.c"; do
  o="$WORK/obj/sdk_$(echo "${f#$N/}" | tr '/' '_' | sed 's/\.c$//').o"
  "$CC" $COMMON $SDKDEF $INC -include "$N/sdk/hw_reg.h" -include "$N/sdk/pc_section.h" -c "$f" -o "$o" || {
    echo "FAILED: $f"; fail=1; }
done
for f in "$N"/libc/src/*.c; do
  "$CC" $COMMON $INC -c "$f" -o "$WORK/obj/libc_$(basename "$f" .c).o" || { echo "FAILED: $f"; fail=1; }
done
for f in "$PORT"/port/dos_module/*.c; do
  "$CC" $COMMON $SDKDEF $INC -I"$PORT/port/dos_module" -include "$N/sdk/hw_reg.h" -c "$f" \
    -o "$WORK/obj/dos_$(basename "$f" .c).o" || { echo "FAILED: $f"; fail=1; }
done
[ $fail = 0 ] || exit 1

# The linker symbols the SDK headers name: DoS keeps DTCM at 0x027C0000 (its autoload list)
printf "    .globl SDK_AUTOLOAD_DTCM_START\n    .set SDK_AUTOLOAD_DTCM_START, 0x027c0000\n" > "$WORK/linker_syms.s"
"$CC" $TARGET $ABI -c "$WORK/linker_syms.s" -o "$WORK/obj/linker_syms.o"

# The module before its glue, and the compiler's runtime
"$CC" $TARGET $ABI -fuse-ld=lld-20 -r -nostdlib "$WORK"/obj/*.o -o "$WORK/partial.o"
RUNTIME=$("$CC" $TARGET -mfloat-abi=hard --gcc-toolchain=/usr -print-libgcc-file-name)

# The patches (game functions to the module's C) and the veneers (the module's calls to game functions)
python3 "$HERE/gen_glue.py" --nm "$NM" --object "$WORK/partial.o" --runtime "$RUNTIME" \
  --symbols "$PORT/decomp/config/arm9/symbols.txt" --symbols "$PORT/decomp/config/arm9/itcm/symbols.txt" \
  --symbols "$PORT/decomp/config/arm9/dtcm/symbols.txt" \
  --extra "$HERE/extra_patches.txt" --keep "$HERE/keep_native.txt" \
  --out-c "$WORK/glue.c" --out-s "$WORK/glue.s" --report "$WORK/glue.txt"
"$CC" $COMMON -I"$PORT/port/dos_module" -I"$N/include" -c "$WORK/glue.c" -o "$WORK/glue_c.o"
"$CC" $TARGET $ABI -c "$WORK/glue.s" -o "$WORK/glue_s.o"

"$CC" $TARGET $ABI -fuse-ld=lld-20 -shared -nostdlib -Wl,--version-script="$N/cmake/module.map" \
  -Wl,--undefined-version -Wl,--no-undefined "$WORK/partial.o" "$WORK/glue_c.o" "$WORK/glue_s.o" "$RUNTIME" -o "$OUT"
echo "built $OUT"
tail -5 "$WORK/glue.txt"
