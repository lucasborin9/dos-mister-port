# Phase 2 notes: armhf build and MiSTer benchmark

## Toolchain (2026-12-19)
- Docker container `dos-mister-build` (Debian 11 bullseye): clang-20 from apt.llvm.org, CMake 3.25.1 from backports, armhf glibc 2.31 and libstdc++ 10. This is the same choice as 3s-mister-arm.
  - Bullseye is end-of-life, so all apt sources point at `archive.debian.org`, with `Check-Valid-Until false`.
  - Setup: `scripts/docker/setup_build_container.sh`.
- `cmake/mister-armhf.cmake`: Cortex-A9, NEON, hard-float, lld, and the Debian multiarch layout (`CMAKE_LIBRARY_ARCHITECTURE`). Headers come from `/usr/include` and libraries from `/usr/lib/arm-linux-gnueabihf`.
- SDL3 release-3.4.22 (`scripts/docker/build_sdl3_armhf.sh`): console-only build with dummy and offscreen video, ALSA (dynamic), and Linux/HIDAPI joystick. Installed to `~/dos-mister/src/armhf-prefix`.

## nds_runner for armhf (`scripts/docker/build_runner_armhf.sh`)
- Same options as the x86-64 build, plus `NDS_ENABLE_COMPUTE_RENDERER=OFF`.
- **The only 32-bit/ARM build problem:** `std::bit_cast` is missing from libstdc++ 10. Fixed by `compat/bit_cast_compat.h`, which is force-included and uses `__builtin_bit_cast` only when `__cpp_lib_bit_cast` is not defined.
- Output: a 32-bit ARM EABI5 hard-float executable, about 43 MB stripped. It needs glibc ≤ 2.30, `libSDL3.so.0`, `libstdc++.so.6` and `libgcc_s.so.1`, which ship in `lib/`.
- File-level ELF tags show `VFPv3-D16`, inherited from Debian's crt and libgcc. Our objects are built with `-mcpu=cortex-a9 -mfpu=neon`.

## Correctness check under QEMU
- 300 frames under `qemu-arm` boot fine with the touch patch active (modset `38f43f4626fd`).
- The frame hash after 300 frames is **identical** on armhf and x86-64: `frame_fnv=(9dd5fdf02b44b073,0fd00bc022450383)`, i.e. bit-exact output on 32-bit ARM.

## Benchmark package (`scripts/docker/package_bench.sh` → `dist/dos-bench`)
- `run_bench.sh` runs headless with dummy SDL video and audio, `NDS_FRONTEND_MAX_FRAMES=N` and `NDS_FRONTEND_STATS=1`. The runner prints:
  - `[sdl] soak:` frames, seconds, fps
  - `[sdl] phases:` emu / present / drain seconds, the slowest frame, and the count of frames over 32 ms
- What the numbers mean:
  - **emu** time per frame is game logic plus the DS 2D and 3D engines. It must be under 16.7 ms for 60 fps.
  - **present** is the SDL presentation path, which is replaced on MiSTer by our framebuffer writer, so it doesn't count.
- No savestates yet, so the run covers boot, intro and title only. A gameplay scene needs a savestate or input script (next step).

## MiSTer results (2026-12-19, intro/title only, 600 frames)
- **The full speed target is 16.7 ms per frame.** Emu ms/frame by thread config:

  | Config | Threads | Emu ms/frame |
  |---|---|---|
  | A | default | 215 |
  | B | all on one thread | 212 |
  | C | 1 2D worker, 3D inline | **205** |
  | D | 2D inline, 3D thread | 219 |

  Threading is not the bottleneck.
- **Scheduler profile vs PC, per 1000 rounds:**

  | Part | PC | MiSTer | Ratio |
  |---|---|---|---|
  | ARM9 | 0.55 ms | 18.8 ms | 34× |
  | ARM7 | 0.96 ms | 24 ms | 25× |
  | devices | 0.72 ms | 19–31 ms | 27–44× |

  The slowdown is uniform, about 30×.
- **Microbench, A9 vs PC:**

  | Test | A9 vs PC |
  |---|---|
  | integer math | 5× slower |
  | indirect calls | 4× |
  | atomics | 7× |
  | L1 reads | 25× |
  | L2 reads (256 KB) | 74× (61 ns) |
  | DRAM reads (4 MB) | 173× (232 ns) |
  | `clock_gettime` | 1.29 µs, a real syscall (no vDSO timer on the A9) |

  **The workload is memory-latency bound.**
- **`rusage`:** user 146 s, sys 4.4 s, so syscalls are not the problem. 17.5k involuntary context switches: Main_MiSTer competes for the CPU.
- **pcprof (137k samples), where the time goes:**

  | Area | Share | Main functions |
  |---|---|---|
  | 64-bit software division | **8.8 %** | libgcc `__udivmoddi4`, `__aeabi_uldivmod` and `__aeabi_ldivmod` |
  | tier-3 interpreter and dispatch | about 20 % | `tier3_selected`, `armv4t` interpreter step/decode, `runtime_dispatch_impl`, `lookup_static_cached`, `resolve` |
  | soft 3D | about 7.5 % | `RenderPolygonScanline`, `RenderPixel`, `TextureLookup` |
  | 2D | about 5 % | |
  | startup only (one-off, not per frame) | about 10 % | SHA-1 of the ROM ×N, ROM read via `istreambuf_iterator`, mod diff/audit, `strcoll` |

  Everything else is a long, flat tail of emulation bookkeeping: timers, DMA, provenance, coverage, cycle accounting.
- **Division callers**, which run every scheduler round (about 2,500 per frame):

  | Function | 64-bit division call sites |
  |---|---|
  | `nds_tick_display` | 7 |
  | `next_scheduled_event_time` | 4 |
  | `nds_tick_timers` | 2 |
  | `scheduler_run_round` | 2 |
  | `nds_tick_rtc` | 1 |

  They divide by constants: SCAN=2130, FRAME=560190, LINES=263. clang can't strength-reduce 64-bit division on ARM32, so a multiply-high division by constant (exact for x < 2^48) fixes it.
- **Estimate:** fixing division, promoting the interpreted code to native and removing bookkeeping saves maybe 30–40 % (about 205 → 130 ms, about 7–8 fps). **That is far from 60 fps.** The faithful runtime is about 12× too slow on this CPU, and Path B (Pinedra) only offloads the ~7.5 % that is 3D.

## Gameplay benchmark (savestate-driven)
- `patches/ndsrecomp-mister.patch` adds two env hooks to `runner/src/frontend.cpp`:
  - `NDS_STARTUP_STATE_SLOT=N` loads slot N on the first frame. If the load fails, the runner stops and prints `[dos-mister] startup state load failed`. It raises SIGUSR2 when `PCPROF_OUT` is set.
  - `NDS_SAVE_STATE_AT=frame:slot` saves a state with no window (for tests).
- `tools/pcprof.c` clears its samples on SIGUSR2 and reports rusage as a delta. The profile then covers only the loaded scene, not boot.
- Savestates are build-exact by default. Both `play_x64.sh` and the MiSTer scripts set `NDS_SAVESTATE_BUILD_ID=dosbench`, so PC states load on the ARM build.
- Slot path with the touch patch campaign: `<savestate-dir>/47530ff87e608f88105a314fdf36dc385f8dec94/profiles/dos_no_required_touch_screen_v1-1-v1.0-38f43f46/slotNN.nss`, about 12.7 MB each.
- Portability check: a state saved on x64 at frame 1200, loaded on armhf under qemu and run 60 frames, gives `frame_fnv=(5094e9afec544950,6f5a6073b4794195)` on both builds. Bit-exact. Repeated loads on x64 are deterministic too.
- `mister/bench/run_gameplay.sh` runs every `states/*.nss` twice: once plain for timing, once with the profilers (pcprof plus the scheduler and GPU profiles).
- `package_bench.sh` now also builds `libpcprof.so` and `microbench`, and ships all three scripts plus an empty `states/`.

## Gameplay finding (PC, savestates room.nss / boss.nss)
- PC gameplay costs **28–29 ms/frame** of emulation, against 6.0 ms on the title screen.
- Profile (x64, 600 frames per state, boot excluded):
  - interpreter/tier3 about 35%
  - 3D soft renderer about 15%
  - memory bus/provenance about 10%
  - dispatch/lookup about 9%
  - 2D about 6%
  - **native ARM9 game code only about 1%**
- Dispatch arm9: cache hit 0.88 M against **absent 123 M**, so nearly all gameplay ARM9 code runs in the interpreter.
- Cause: `generated/promoted_summary.json` shows only `dosprom_arm9_main` (3,913 functions) and `manifests_ingested: 0`.
  - `promote_banks.py` builds overlay banks only from ds-decomp symbols in `analysis/dsd/project/arm9/overlays/ovNNN/symbols.txt`, plus runtime coverage seeds.
  - We never ran `tools/build.py analyze`, which hard-codes the Windows `dsd.exe`, so **all 41 overlays were skipped**.
  - Our runs also used `--no-coverage-manifest`.
- Fix: run dsd v0.12.1 analysis on Linux (`dsd-linux-x86_64` exists in the release), then re-run promote and rebuild. Optionally, collect coverage manifests while playing (`saves/*-coverage-*.json`).
- **Earlier conclusions (the game code share, the 20–50 ms native-port estimate) must be redone** once the overlays are recompiled.

## After the fix: dsd analysis plus overlay promotion
- Added `step_analyze` to `scripts/wsl/build_linux_x64.sh` (dsd-linux-x86_64 v0.12.1, sha256 `256edde8…43ceb`). It matches the docs: 6,319 ARM9 symbols and 3,317 overlay functions.
- Promote now builds **22 banks / 43,419 functions**: main, ITCM, ov000, ov001 and ov023–ov040. Before, it was 1 bank / 3,913. Overlays 002–022 still get no bank (dsd finds no functions in them).
- Correctness: state slot 2, 60 frames, gives `frame_fnv=(5094e9afec544950,6f5a6073b4794195)`, **identical** to the build without overlay banks. The recompiled overlays are bit-exact.
- **PC gameplay: 28.9 → 14.1 ms/frame (room) and 28.5 → 13.9 (boss).**
  - Dispatch arm9: hit 3.7 M / absent 7.0 M; before, it was 0.9 M / 123 M.
  - Profile: 3D soft renderer 24%, "other runtime" 19.5%, libs 11%, interpreter 10.6%, 2D 10%, dispatch 7.7%, memory bus 7.4%.
- The armhf binary is now 234 MB stripped (it was 43 MB). It has the same 126,379 overlay symbols as x64. Watch RSS on the MiSTer (about 491 MB RAM).
- Package: states are kept in `bench-states/` (in .gitignore) and copied into `dist/dos-bench/states/`. `run_gameplay.sh` defaults to 300 frames.

## MiSTer gameplay result (overlay banks, 300 frames, files gameplay-20261219-163359.log / pcprof-{room,boss}-*.txt)
- **emu: 460 ms/frame (room), 464 (boss)**, i.e. 2.1 fps. That's 33 times slower than the PC (14 ms).
- Profile (room; boss is the same within 0.5%), as a share and as ms/frame of 460:

  | Area | Share | ms/frame | Notes |
  |---|---|---|---|
  | shared libraries | 19.5% | ~90 | libgcc_s 12.4% (64-bit division), libc 4.5%, pthread 1.6% |
  | 3D soft renderer | 19.3% | ~89 | GPU3D profile: 131 ms/frame submit/render |
  | **recompiled game code (dos_arm9_* + dosprom_arm9_*)** | 18.1% | **~83** | |
  | interpreter | 8.4% | ~38 | |
  | dispatch | 7.5% | ~35 | |
  | other | 7.1% | ~33 | |
  | memory bus | 6.4% | ~30 | |
  | scheduler | 4.6% | ~21 | |
  | 2D | 4.5% | ~21 | |
  | devices | 3.8% | ~17 | |

- The hottest game functions are `dosprom_arm9_main_func_02004280` (4.0%) and `afunc_02004108` (2.7%). They are probably SDK memory copy/fill routines, so they are candidates for native replacements.
- **Conclusion:** even with every emulation layer and renderer cost removed, the recompiled game code alone (~83 ms) is 5 times the 16.7 ms budget.
  - The original DS runs this logic on a 67 MHz ARM9, so the recompiled C is roughly 50–60 times less efficient than the original machine code.
  - The causes: each instruction is emulated, flags are computed, registers live in a struct in memory, and loads/stores go through bus calls and cycle accounting.
  - The bottleneck is the quality of the recompiled code, not the A9.
- Levers to evaluate: ndsrecomp's "performance" execution model (currently gated to MKDS/MPH), native replacements for hot SDK routines, a constant-divisor fix for the 64-bit division, and in the long run, decompiled C.

## MiSTer run 2026-12-19 18:30: division fix + native 0x02004280/0x02004108

300 frames per state, emu ms/frame:

| state | before (overlay banks) | division fix only (DOS_NATIVE=0) | + native quad & sprite loop |
|---|---|---|---|
| boss | 464 | 445.4 | 388.3 |
| room | 460 | 438.9 | 380.2 |

- The two native functions save ~57 ms/frame on the A9 (13%), against ~1 ms
  (10%) on the PC: recompiled code is relatively more expensive on the A9, so
  native replacements pay off more there.
- The division fix saved only ~20 ms: libgcc is still 11% of samples,
  `__udivmoddi4` 9.1% + `__aeabi_ldivmod` 1.0%. `tools/div_callers.sh` +
  profile ranking: the caller is `melonDS::SoftRenderer::RenderPolygonScanline`
  (59 signed 64-bit division call sites: perspective-correct interpolation),
  not the scheduler. The 3D software renderer is therefore ~23% + ~9% = ~1/3
  of the frame (~125 ms). 32-bit division helpers are only ~0.7%.
- Profile (room, native on): 3D 23.4%, libs 18.9% (division above, libc
  copies ~3-5%), game ARM9 code 13.5% (was 18.1%), interpreter 9.2%,
  dispatch 7.3%, other runtime 7.2%, bus 6.4%, 2D 5.4%, scheduler 4.5%,
  devices 3.4%.
- Possible cheap fix: exact 64/32 division through VFP double plus a
  one-step correction (operands fit in 53 bits) in the rasterizer.

## 3D renderer replay benchmark (NitroSDK-PC software renderer)

- `DOS_GX_CAPTURE=<file>` in the runtime (gpu3d.cpp, in the patch) records every
  3D register/FIFO write, the starting render state, changed texture/palette
  chunks and melonDS's rendered frames. `scripts/wsl/gx_capture.sh` records the
  bench states (120 frames, ~40 MB each; game data, kept out of the repo).
- `tools/gxreplay` replays a capture into NitroSDK-PC's geometry engine and
  software renderer (host/gpu3d*.c, vram.c, memmap.c + stubs), times each frame
  and compares it with melonDS. Same results on x64 and armhf (qemu).
- vs melonDS: 88-89% identical pixels, 99.17% identical coverage; differences
  are colour rounding/translucency on blended sprites, geometry matches.
- PC: 7.6 ms/frame render, 0.75 ms geometry intake (melonDS's PC profile
  counter is not comparable). MiSTer reference: melonDS 134 ms/frame.

### MiSTer result (2026-12-19)

| scene | NitroSDK-PC render | its geometry intake | melonDS render (gameplay log) |
|---|---|---|---|
| boss | 113.3 ms (max 142) | 25.2 ms | 139 ms |
| room | 107.3 ms (max 131) | 24.7 ms | 134 ms |

About 20% faster than melonDS at rendering, ~135 ms total with geometry. Neither
general-purpose software rasterizer gets near the 16.7 ms budget on the A9 for
Dawn of Sorrow, which draws its sprites as ~1000 textured 3D quads per frame.
Options: the 3D on Pinedra's GPU, or a dedicated fast path for the screen-aligned
sprite quads (no perspective, no per-pixel division), estimated well under
20 ms from fill-rate arithmetic (unmeasured).

### Sprite fast path in NitroSDK-PC's software renderer (patches/nitrosdk-pc-dos.patch)

Against nitrosdk-pc 2b9e51f24e2e22457ee33532cca836de3b938764 (host/gpu3d_render.c):
screen-aligned flat quads skip the per-pixel edge functions and perspective
divisions; modulate + paletted textures use a per-frame cached shaded palette;
1:1 sprites (s step exactly +-1, in range, one texture slot, plain depth test)
use an integer loop with the opaque write inlined. NITRO_FASTRECT=0 disables it.

| scene | stock render (PC) | fast path (PC) | accuracy vs melonDS |
|---|---|---|---|
| boss | 7.9 ms | 3.2 ms | unchanged (88.30% identical, 99.17% coverage) |
| room | 7.7 ms | 2.3 ms | unchanged (89.21% identical, 99.17% coverage) |

Per frame: ~530 rects + ~40-70 other polygons, ~137k pixels tested (2.8x the
screen), ~16% hidden by depth, ~17% transparent texels, ~94k drawn.

### MiSTer: strips and corrected geometry timing (2026-12-19 20:18)

| scene | strip 192 | 48 | 32 | 16 | geometry intake |
|---|---|---|---|---|---|
| boss | 42.3 ms | 42.3 | 42.2 | 43.0 | ~9.0 ms |
| room | 36.8 ms | 36.9 | 37.1 | 37.7 | ~8.8 ms |

Strip rendering changes nothing on the A9: the frame buffer's cache footprint
is not what limits the renderer. Geometry intake is really ~9 ms (the earlier
25 ms was the replay's own per-write clock reads). Software 3D after the fast
path: ~37-42 ms render + ~9 ms geometry, against a 16.7 ms frame. Decision as
agreed: above ~20 ms after this round, move the 3D to Pinedra.

## Pinedra 3D renderer (port/gl3d/gpu3d_gl.c)

A fixed-function OpenGL 1.x renderer behind NitroSDK-PC's `Gpu3dRenderer` interface, selected with
`NITROSDK_PC_RENDERER=gl` (hook in `patches/nitrosdk-pc-dos.patch`). On the MiSTer it opens Pinedra's
`libGL.so.1` at run time (`pnd_gl_open`, window vertices, no SDL); on a PC it draws through an SDL3 GL window.
Textures of all seven DS formats are decoded to RGBA and cached by TEXIMAGE_PARAM + palette base while an FNV
hash of their bytes stays the same. Polygons become triangle fans; runs with the same texture and state are one
`glDrawElements`. Left out: shadow volumes, translucent polygon-ID rule, edge marking, fog, DS anti-aliasing,
wireframe, rear plane (none used in the measured scenes).

PC (Mesa llvmpipe), 120 frames:

| Scene | coverage vs melonDS | identical | draws/frame | polygons/frame | texture uploads/frame |
|---|---|---|---|---|---|
| boss | 99.17% | 87.76% | 114 | 605 | 0.27 |
| room | 99.17% | 88.11% | 100 | 576 | 0.82 |

(Software renderer: 99.17% / 88.30% and 89.21%.) Pinedra's `glReadPixels` sees the frame before while depth is
in use, so its accuracy run draws each frame, swaps, draws it again and reads. MiSTer script:
`mister/gxreplay/run_pinedra.sh` (loads the core via /dev/MiSTer_cmd, timing at scale 1 and 2, with the driver
thread and inline, then an accuracy run with PND_MSAA=0).

### MiSTer result (core 1.6.3 at 125 MHz, driver 0.5.83, 120 frames)

| Scene | our thread ms/frame, scale 1 | scale 2 | driver inline (PND_THREAD=0) | accuracy run vs melonDS |
|---|---|---|---|---|
| boss | 2.97 (max 30) | 3.05 | 4.04 | 87.76% identical, 99.17% coverage |
| room | 3.20 (max 26) | 3.28 | 4.32 | 88.11% identical, 99.17% coverage |

Accuracy is exactly the PC's (same numbers), read-back came the right way up. Draws at 2x cost nothing extra.
The swap never held the thread back (frames ~12.5 ms apart with the geometry replay), so the driver thread and
GPU keep up within that. Compared with melonDS's software 3D on the MiSTer (~134 ms) and NitroSDK-PC's with the
fast path (~37-42 ms). Geometry intake stays on the CPU (~9 ms). Decision: Pinedra is the display path.

## Live MiSTer profile, Pinedra GPU 3D (2026-12-19, before the ARM7/copy round)
boss 261.6 / 252.2 ms/frame, room 240.8 / 256.1 ms/frame. Room: game ARM9 native 17.8%, interpreter 15%
(mostly ARM7: 28M interpreted ARM7 insns vs 11M ARM9 per 1200 PC frames), libs 11.7% (libc copies 7.9%:
native_3d Clip zeroing/copies, 512 KiB texture gather), dispatch 10.5%, memory bus 9.8%, 2D 9%, scheduler 7%,
devices 5.5%. Fix round: ARM7 alias bank @0x037F7E90 (1073 funcs, from scripts/wsl/record_coverage.sh),
Clip scratch, in-place texture compare, coverage gated (DOS_COVERAGE=1). PC: boss 13.1->10.2, room 12.1->10.3 ms.

## Live MiSTer profile after the ARM7/copy round (2026-12-20)
room 180.2 / 196.8 ms/frame (was 240.8 / 256.1), boss 203.2 / 194.3 (was 261.6 / 252.2): ~25% faster.
Room: game ARM9 native 25.7%, other runtime 13.1%, 2D 12.1%, dispatch 11.1% (runtime_dispatch_impl 7.0%),
libs 8.6% (libc 4.8%, libGL 1.9%, libgcc div 1.7%), memory bus 8.0%, scheduler 7.1%, devices 7.0%,
game ARM7 native 5.0%, interpreter 0.01% (was 15%). From now on profile the room only (boss behaves the same).

## Dispatch / 2D round (2026-12-20)
PC room: ~17.5k ARM9 + 6.2k ARM7 dispatches per frame, ~75% via link slots; MiSTer ~0.6 us self time each,
spread thinly (scopes, guard init, timers). MiSTer build (DOS_MISTER_PRESENT) now compiles out the sampled
dispatch timers (NDS_DISPATCH_TIMING_COMPILED_OUT) and skips live_overlay_note_cached_hit for serial 0.
Frame hashes identical (qemu armhf vs x64, room+boss, 60 frames). 2D: 7.4 s/300 frames (~25 ms/frame) on
the emu core; largest piece is dos_compose_split_line (~3% of total). Frame flip drains the 2D pool, so 2D
on a worker is safe with the split buffers; run_profile_live.sh now adds a timing run with
NDS_GPU2D_THREADED=1 NDS_GPU2D_WORKERS=1 to measure it against the Pinedra driver thread on core 2.
