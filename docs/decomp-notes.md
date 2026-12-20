# Decompilation / native replacement notes

## Approach (decided 2026-12-19)
- gibletto-style port: game code becomes C and is compiled natively for the MiSTer ARM. Graphics go to Pinedra GPU (OpenGL) later.
- **Bring your own ROM.** Nothing from the ROM goes into git:
  - `decomp/extracted/` and `decomp/build/` are ignored.
  - Byte validation for native replacements is generated at build time from the user's `generated/inputs/arm9.bin`.
- **Behaviour matching, not byte matching.** The Metrowerks compiler is not available.
  - Each replacement is checked against the recompiled original while the game runs.
  - Byte matching can be added later if a CodeWarrior for NITRO toolchain turns up. The game uses NitroSDK 2.0 (header `sdk_version` 0x02007532).

## Workspace (`tools/decomp/setup_decomp.sh`)
- Checks the ROM SHA-1, then runs `dsd rom extract`, `init`, `delink` and `lcf` (dsd v0.12.1, Linux build, pinned sha256).
- Output: 42 modules (main, itcm, dtcm, 39 overlays) and 5,759 functions. `decomp/config/` holds only addresses and names.
- Disassembly: `dsd dis -c decomp/config/arm9/config.yaml -a decomp/build/asm --main -u`.

## How a native replacement plugs in
- The runner's CMake globs `*_[0-9][0-9].c` and `*_dispatch.c` in `generated/banks-promoted`.
  - Dispatch is first-match-wins in registration order.
  - `registration-order.txt` lists banks that register first.
- `tools/native/gen_native_bank.py` (build step `native`) writes the `dosnative_arm9` bank into that folder: a copy of `port/native/dos_native_arm9.c`, plus a dispatch file with one row per override and validation bytes taken from the user's ARM9 binary.
- Only the function's entry address is overridden. Mid-function resume addresses still map to the recompiled body, and the native entry falls back to it when `R15 != entry`.
- A native function must leave the emulated machine exactly as the original does:
  - the same I/O writes, in the same order
  - the stack words that `push` leaves below sp
  - the final r0–r3/r12 and flags
  - the same cycle charge (`runtime_tick`)
  - the same `bx lr` tail (`native_return_bx`)
- Runtime switches:
  - `DOS_NATIVE=0` turns every replacement off (A/B runs).
  - `DOS_NATIVE_VERIFY=1` runs the originals and checks every I/O write against the native computation. This relies on the `g_dos_bus_write_trace` hook added to `bus_write_u32_slow` in our ndsrecomp patch.
  - `DOS_NATIVE_MEASURE=1` reports per-call cycles. It only works for calls that finish in one scheduler slice.
- `scripts/wsl/native_check.sh [frames] [off|on|verify|measure...]` runs every `bench-states/*.nss` in each mode.

## Finding: the recompiled code is preempted constantly
- The faithful runtime yields to the scheduler every few instructions. In the quad routine, a slice is only 8–88 cycles, so calls almost never finish in one slice and resume mid-function.
- So per-call cycles have to be measured across slices (verify mode records entry → last write).
- A native version that runs to completion changes the interleaving slightly, so frame hashes can differ even when the behaviour is right. That is why the write-stream check is the primary test.

## Replacements
| Address | What it does | Verified | Cycles |
|---|---|---|---|
| 0x02004280 | Submits one textured quad (one sprite part) to the 3D geometry engine: BEGIN_VTXS(quads), 4 × (TEXCOORD, NORMAL, VTX_16), END_VTXS. Called per sprite part by the sprite renderer `func_02003e78`. | room + boss, 600 frames each: 315,392 calls / 5,677,038 I/O writes, 0 mismatches | 246 measured entry → END_VTXS write, + ~12 tail = 258 |

### 0x02004280 enabled (native on)
- First attempt: the room scene crashed. Charging 258 cycles in one `runtime_tick` can cross an event that enters an interrupt, and the native code then overwrote the PC.
- Fix, mirroring generated instruction boundaries:
  - Yield at entry if the scheduler asks.
  - Set `R15 = 0x020043F8` (the `bx lr`) before the tick, and return if `runtime_unwinding()`. The recompiled `bx lr` then finishes after the interrupt.
- Result (x64, 600 frames per state, `native_check.sh 600 off on`):

  | State | Mode | frame_fnv | emu ms/frame |
  |---|---|---|---|
  | boss | off | (a61e92803f88808f,4a5b5b10b5c58127) | 11.02 |
  | boss | on | identical | 10.38 (−6%) |
  | room | off | (a61e92803f88808f,abe8f827f5f82a57) | 10.92 |
  | room | on | identical | 10.61 (−3%) |

- **Bit-exact with native code on.** `native_check.sh` now runs each case under `timeout 300`, so a crash cannot hang it.

## 0x02004108: sprite renderer inner loop (enabled)

One iteration per sprite tile: skip if the column is out of range or the tile
is empty, otherwise set POLYGON_ATTR / TEXIMAGE_PARAM / PLTT_BASE and call the
quad (0x02004280) natively. The back-edge goes through the dispatcher, so the
row at 0x02004108 catches every iteration; the native loop runs whole
iterations and yields only at the loop head.

- Verify (DOS_NATIVE_VERIFY=02004108, both states, 600 frames): ~920k
  iterations, ~11.9M checked writes, 0 mismatches, 0 incomplete.
- Cycles per iteration, deterministic in every uninterrupted sample:
  empty tile 27 (24 when it is the last), drawn tile 398 (395 when last).
  Negative-column and past-width paths never occur in the test scenes; those
  iterations (and any other unmeasured case) run the original code.
- A measurement-only row at 0x02004210 (loop exit) records the last
  iteration's cost; it always runs the original exit block.
- Bank rows must be sorted by address or the runtime rejects the whole bank
  (silently: no `[dos-native] ... dispatched` lines). The generator sorts.

| state | native off | native on | frame hash |
|---|---|---|---|
| boss | 10.58 ms | 9.69 ms | identical |
| room | 10.78 ms | 9.68 ms | identical |

## Runtime: 64-bit division by constants (patch, not decomp)

The A9 has no divide instruction; the scheduler/display/timer/RTC paths divided
64-bit cycle counts by constants through libgcc's `__udivmoddi4` (12% of MiSTer
time). `runner/src/fast_div.h` replaces each with an exact multiply by a
reciprocal on 32-bit hosts (plain `/` on 64-bit), timer prescalers became
shifts. Tested exact on 2M values per divisor under qemu-arm
(`tools/fast_div_test.cpp`); frame hashes unchanged. In
`patches/ndsrecomp-mister.patch` (regenerate with
`scripts/wsl/regen_ndsrecomp_patch.sh`).

armhf build: 60-frame hashes under qemu (`scripts/docker/qemu_state_check.sh`)
match x64 exactly for both states, with both native functions dispatched.
