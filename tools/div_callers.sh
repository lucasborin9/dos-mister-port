#!/usr/bin/env bash
# List functions in an armhf binary that call libgcc's 64-bit division helpers,
# with the number of call sites. usage: div_callers.sh <binary> > callers.txt
set -euo pipefail
llvm-objdump-20 -d --no-show-raw-insn "$1" 2>/dev/null | awk '
  /^[0-9a-f]+ <.*>:$/ { fn=$0; sub(/^[0-9a-f]+ </,"",fn); sub(/>:$/,"",fn); next }
  /\tbl\t.*<(__ARMV7PILongThunk_|__ARMV7ABSLongThunk_)?(__aeabi_uldivmod|__aeabi_ldivmod|__udivdi3|__umoddi3|__divdi3|__moddi3|__udivmoddi4)(@plt)?>/ {
    t=$0; sub(/.*</,"",t); sub(/^__ARMV7(PI|ABS)LongThunk_/,"",t); sub(/(@plt)?>.*/,"",t); n[fn"\t"t]++ }
  END { for (k in n) print n[k] "\t" k }' | sort -rn
