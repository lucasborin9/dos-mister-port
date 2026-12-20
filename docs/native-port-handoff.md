# Handoff: Dawn of Sorrow as a fully native MiSTer port

Written 2026-12-20 to start a new session. Read this first, then `docs/decomp-notes.md` and `docs/phase2-notes.md` as needed.

## The goal (decided 2026-12-20)
Port *Castlevania: Dawn of Sorrow* (USA, `ACVE`) to the MiSTer DE10-Nano as a **fully native port**:
- The game code is decompiled to C and compiled natively for the ARM Cortex-A9 (gibletto-style).
- The DS hardware is replaced by native code, not emulated:
  - graphics drawn directly through the Pinedra GPU (OpenGL ES 1.1-class);
  - sound mixed natively, with no ARM7 emulation;
  - input, saves and files through normal Linux/SDL calls;
  - no cycle counting and no two-CPU scheduler.
- Target: 60 fps, which means 16.7 ms per frame, on HDMI and on 15 kHz CRT.

**Why the change.** The previous approach ran the existing static recompilation (an emulator in disguise) on the MiSTer. It reached about 174 ms per frame in gameplay, starting from 460. Of that, about 54 ms is the recompiled game code and about 120 ms is emulating the DS hardware. Tuning can't close a 10× gap. Also, a MiSTer NDS emulator already exists and is far ahead of anything emulation-based we could build. Don't spend time on emulator or recompiler performance work.

## Fixed decisions (all from the user)
- **Bring your own ROM.** The repo never contains the ROM or anything derived from it: extracted binaries or assets, generated or recompiled C, savestates, SDK or compiler binaries. Builds take these from the user's own files and check SHA-1s. `.gitignore` already enforces this; keep it that way.
- **Touch removal is always on:** LagoLunatic's *No Required Touch Screen* v1.1 (romhacking.net #3408), `patches/dos_no_required_touch_screen_v1.1.ips`. In a native port this becomes code or data changes that do the same thing.
- **Pinedra is the whole display path** (confirmed on the user's MiSTer). There is no custom framebuffer core.
- **Output on HDMI and 15 kHz CRT.**
- Private GitHub repo for now (no commits yet). Claude writes the code; the user tests on the DE10-Nano.
- **Working style:**
  - Keep reports concise.
  - Profile only the `room` savestate (boss behaves the same).
  - Estimate a change's gain before building it, and judge it against the 16.7 ms target. The user dislikes "bets".

## Environment
- Windows 11 project folder: `<project>`.
- The Bash tool is devkitPro msys2 bash, which has no python. Run Linux work in WSL (Ubuntu 26.04):
  - Write the script to the scratchpad first, then run `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- bash /mnt/c/.../script.sh`. Inline quoting through wsl.exe loses `$vars`.
- Sources live in WSL at `~/dos-mister/src` (about 3.3 GB). The project folder is mounted at `<project>`.
- armhf builds run in the Docker container `dos-mister-build` (Debian bullseye, clang-20):
  - It stops on its own: run `docker start dos-mister-build` before each use.
  - Mounts: project → `/port`, `~/dos-mister/src` → `/src`.
  - Toolchain file: `cmake/mister-armhf.cmake`.
- MiSTer: `root@<mister-ip>` over SSH. Test files go to `/media/fat/dos-bench/`.
  - The user runs `scp`/`ssh` from PowerShell in the project folder and copies result files back there.
- Disk: C: was full once. Keep large outputs in WSL and clean up after yourself.

## What exists and can be reused
| Item | Where | Use for the native port |
|---|---|---|
| **NitroSDK-PC** | `~/dos-mister/src/nitrosdk-pc` (gitlab.melodicalbuild.com/pokemon/nitrosdk-pc) | **The most relevant piece.** A PC implementation of the NitroSDK/NitroSystem interfaces, so DS decompilations build and run natively. Pokémon BW2 and HGSS play on it. It provides OS, MI, FS, CARD, GX/FX (2D and 3D engines), the ARM7 sound driver/sequencer, and input. The game is built as a module and the ROM is read only as data (BYOR-friendly). Games build as 32-bit code because decomps keep pointers in 32-bit words, which suits the 32-bit A9. Likely plan: build DoS's decompiled C against its SDK layer and port the host to MiSTer ARM. |
| Pinedra GL 3D renderer | `port/gl3d/gpu3d_gl.c`, hook in `patches/nitrosdk-pc-dos.patch` | Already a `Gpu3dRenderer` backend for NitroSDK-PC (`NITROSDK_PC_RENDERER=gl`). It opens Pinedra's `libGL.so.1` directly (`pnd_gl_open`). Measured on the MiSTer: ~3 ms per frame at 1× and 2×, same accuracy as the PC (99.17% coverage vs melonDS). Not implemented: shadow volumes, the translucent polygon-ID rule, edge marking, fog, DS anti-aliasing, wireframe, rear plane. |
| MiSTer presenter / audio / input | `port/mister/mister_present.c/.h`, `mister_3d.c` | Pinedra window, compositing 2D layers under and over the GPU 3D, master brightness, `/dev/MrAudio` sound (resampled 32768 → 48 kHz), MiSTer gamepad, and Select+L / Select+R screen-layout hotkeys. Written against the recomp's gpu2d; adapt it to whatever produces 2D. |
| Decomp workspace | `tools/decomp/setup_decomp.sh`, `decomp/config/` (committable: addresses and names only); `decomp/extracted/`, `decomp/build/` (ignored) | dsd v0.12.1: ROM extract, init, delink, lcf. 42 modules (main, itcm, dtcm, 39 overlays) and **5,759 functions**. NitroSDK 2.0 (`sdk_version` 0x02007532). Disassemble with `dsd dis -c decomp/config/arm9/config.yaml -a decomp/build/asm --main -u`. The Metrowerks compiler isn't available, so aim for behaviour matching, not byte matching. |
| Static recompilation (old route) | `~/dos-mister/src/cdos-nintendods-recomp` (Neguchads), `ndsrecomp`, `recomp-ui` | Reference only: behaviour oracle, savestates, frame hashes. It is also a source of readable per-function C (`generated/`, BYOR, never commit), useful as a decompilation aid. Two functions have native C already (`port/native/dos_native_arm9.c`: the sprite quad 0x02004280 and the sprite loop 0x02004108), verified write-for-write against the original. |
| Other references | `mister-pinedra-porting-references.md` | Pinedra repo/spec, gibletto's CvS2/MvC2 Pinedra ports (packaging, `Pinedra Collection.rbf`), kimchiman52's 3S and Sonic Mania ARM ports, DSVEdit (DoS data structures: rooms, entities, graphics formats). |
| Bench savestates | `bench-states/room.nss`, `boss.nss` (ignored) | Only useful with the recomp runner. A native port will need its own way to reach the same scenes. |
| Pinedra SDK/core files | `~/dos-mister/src/pinedra` (`collection`, `dl`) | The `PinedraSDK.rbf` core and `libGL.so.1` used for MiSTer tests. `mister/bench/run_profile_live.sh` shows how to load the core over `/dev/MiSTer_cmd` and return to the menu. |

What is now obsolete:
- the recomp performance work (`patches/ndsrecomp-mister.patch`, dispatch/ARM7/clipper changes);
- the `mister/bench` and `mister/play` scripts, beyond serving as examples;
- the `tools/pcprof*` profiler.

The profiler (`tools/pcprof.c` + `pcprof_report.py`/`pcprof_categories.py`, an LD_PRELOAD sampler) still works for any ARM binary and is worth keeping.

## Useful numbers
- MiSTer vs PC: the same work runs about 17× slower on the A9 (800 MHz, dual core, no hardware divide, 512 KB L2).
- On the MiSTer, avoid 64-bit division (libgcc `__udivmoddi4`): it was 12% of CPU time once. Avoid large per-frame `memset`/`memcpy` too.
- Pinedra: GPU 3D ~3 ms per frame. The driver thread and our code share the second core.
- The DS ARM9 runs at 67 MHz. The game's real work per frame should be small once it's native C. Confirming that is the first feasibility question.

## Feasibility study (done 2026-12-20, PC only)

**Verdict: GO, with one condition.** Native game code is cheap, about 1–2 ms of the 16.7 ms frame. Full speed depends on the graphics path: the DS 2D engines and the 3D geometry processing must be redone for Pinedra and not kept as CPU models of the DS hardware. Done the way they are today, they alone cost ~35 ms on the MiSTer.

### 1. No public decompilation exists
A web search (2026-12-20) found only Neguchads' static recompilation, plus decomps of other Castlevania games (SotN, Castlevania 64). The decompilation has to be done from scratch.

### 2. How much work the game really does per frame
- Method: retired-instruction counters in the recomp runner (`[dos-insn]` line, printed at exit). The room savestate was run for 300 and for 900 frames with `DOS_NATIVE=0`, and the two totals subtracted.
- **ARM9 (game + SDK): ~223,000 instructions per frame.** For comparison, the DS ARM9 has 1.12 million cycles per frame. **ARM7: ~33,000 per frame.**
- Native estimate on the A9: decompiled C at about 1–1.5 host instructions per original instruction, at about 0.5–0.9 IPC on 800 MHz. That is **~0.3–0.7 ms per frame**; allowing 3× for cache misses and SDK glue gives at most ~2 ms. The recompiled version of this same code costs ~54 ms on the MiSTer today.
- The count is an upper bound: it includes any busy-wait loops.

### 3. Hardware surface: how much of the code touches the DS hardware
- Method: `tools/feasibility/hwsurf.py`, run over a full `dsd dis` disassembly (keep the output in WSL, never in the repo). It counts the functions whose literals or immediates name I/O registers, palette, VRAM or OAM.
- **220 of 5,759 functions (3.8%) touch the hardware directly.** They sit mostly in main at 0x02050000–0x0206FFFF (118), which is very likely the linked NitroSDK/NitroSystem libraries.

  | Module | Functions | Touch hardware |
  |---|---|---|
  | main | 2,421 | 202 |
  | ov000 | 1,553 | 8 |
  | ov001 | 1,156 | 5 |
  | itcm | 21 | 5 |
  | ov023–ov040 (bosses/modes) | 608 | 0 |

- By block: 3D engine 67, 2D engine A 45, 2D engine B 29, system (IRQ/power/memory control) 28, palette 18, divider/sqrt 14, DMA 12, VRAM banks 10, OAM 6, VRAM 6, timers 5, IPC 3, cartridge 3, keypad 1.
- This is a lower bound: pointers computed at run time (DMA or copies into VRAM) aren't seen. Even so, the boundary is narrow, and ov002–ov022 are pure data.
- The ROM's files: 1,352 `.dat` files (game data), one `.sdat` (a NitroSystem sound archive, so the ARM7 runs the stock SDK sound driver, which NitroSDK-PC reimplements in `sdk/nitro/arm7/snd*.c`), 7 `.nsbmd` (NitroSystem 3D models, for bosses) and one `.dmd`.
- The binaries are stripped: no `[SDK+...]` library strings, and dsd's built-in signatures know only `FS_LoadOverlay`/`FS_UnloadOverlay`. **Telling SDK functions from game functions is an open task.** Options: build signatures from labelled builds (pret's Pokémon decomps include decompiled NitroSDK), or identify them by hand from the hardware-touching cluster outward.

### 4. MiSTer frame budget (figures measured earlier on the MiSTer unless marked "est.")

| Part | Today | Target for 60 fps | How |
|---|---|---|---|
| Game + SDK code | ~54 ms recompiled | **~0.5–2 ms (est.)** | Decompiled C |
| Sound (ARM7) | emulated | ~1–3 ms (est.) | NitroSDK-PC's native sequencer and mixer, possibly on core 2 |
| 3D geometry processing (NitroSDK-PC's model) | ~9 ms | ≤3 ms | Send the sprite quads (0x02004280, ~530 per frame) straight to GL; slim down the matrix/vertex path |
| 3D drawing (Pinedra) | ~3 ms | ~3 ms | Done (`port/gl3d/gpu3d_gl.c`); the driver thread runs on core 2 |
| 2D engines A+B (per-scanline CPU model) | **~25 ms** | ≤3 ms | **Biggest risk.** Draw the BG tile layers and the HUD on Pinedra as tiled textures, or cache layers and redraw only changed tiles |
| Presenting/compositing | ~4 ms | ≤2 ms | Compose on the GPU |
| **Total** | ~174 ms | **~10–15 ms** | |

- Keeping NitroSDK-PC's CPU models of the 2D/3D hardware as they are would give about 0.5–2 + 9 + 25 + 4 + 2 ≈ **40 ms (~25 fps)**. That would be playable and better than any emulator, but not 60 fps.
- Moving the 2D to the second core doesn't help. It was measured: 177.6 ms vs 172.4 ms steady, because core 2 is busy with Pinedra's driver thread. The 2D work has to get cheaper, not move.

### 5. Size of the job
- About 5,500 functions to decompile (the 5,759 minus any SDK functions that NitroSDK-PC replaces).
- The aim is behaviour matching, checked against the recomp (frame hashes, write streams), because there is no Metrowerks compiler.
- A native graphics backend for the DS 2D engines on Pinedra.
- An armhf port of the NitroSDK-PC host: SDL3 input, `/dev/MrAudio` sound, Pinedra GL, files from the user's ROM.

## Suggested next steps
1. **Settle the build shape:** the DoS decomp as a NitroSDK-PC module, with the host built for armhf. Check NitroSDK-PC's coverage against what DoS needs, in particular NitroSystem G3D (`.nsbmd`) and SND (`.sdat`). The host has `sdk/nitro/arm7/snd_seq.c`; the NitroSystem side needs checking.
2. **Separate SDK from game code** (see 3. above). This decides how many functions really need decompiling.
3. **Prototype the 2D-on-Pinedra path early,** since it's the biggest risk. Use the recomp: replace its gpu2d output with GPU-drawn tile layers for one room, and measure on the MiSTer before committing to the full decompilation.
4. **Plan the decompilation order** so it's testable early: engine and main loop first, then the title screen, then one room. The recomp is the behaviour oracle throughout.

## House rules carried over
- Never publish or commit ROM-derived material, including generated recomp C used as a reference.
- Before deleting or overwriting anything, look at it first. Commit or push only when the user asks.
- Give the user exact PowerShell `scp`/`ssh` commands with the MiSTer's IP, and state how long a run takes.
