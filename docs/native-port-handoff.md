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

## Suggested first steps (not yet started)
1. **Feasibility study (PC only):**
   - Check whether a public DoS decompilation already exists. Don't assume either way.
   - Measure how much game work a gameplay frame really does, to estimate native cost on the A9.
   - List which SDK/NitroSystem calls DoS uses (GX 2D/3D, G2, sound SND/NNS, FS, CARD, OS, MI), compare them with what NitroSDK-PC covers, and note the gaps.
   - Output: a go/no-go estimate in numbers for the user.
2. Decide the build shape: DoS decomp as a NitroSDK-PC module, with the NitroSDK-PC host built for armhf (SDL3 + Pinedra GL + `/dev/MrAudio`).
3. Plan the decompilation order. The game is unplayable until enough is native, so pick a path that is testable early, for example SDK and engine first, then the title screen, then one room.

## House rules carried over
- Never publish or commit ROM-derived material, including generated recomp C used as a reference.
- Before deleting or overwriting anything, look at it first. Commit or push only when the user asks.
- Give the user exact PowerShell `scp`/`ssh` commands with the MiSTer's IP, and state how long a run takes.
