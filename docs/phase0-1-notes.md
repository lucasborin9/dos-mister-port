# Phase 0–1 notes (2026-12-19)

## Sources (cloned in WSL at `~/dos-mister/src`)
| Repo | Commit | Notes |
|---|---|---|
| Neguchads/cdos-nintendods-recomp | d771d43 (main) | Recomp: banks, title patches, mods, build tools |
| RetroPortingToolKit/ndsrecomp | e4a7f419 (pinned) | Public. `patches/ndsrecomp-local.patch` applies cleanly |
| RetroPortingToolKit/recomp-ui | f3f99a96 (pinned) | Public |
| kimchiman52/3s-mister-arm | main | Framebuffer core, wrapper and audio reference |

To recreate them: `bash scripts/wsl/setup_sources.sh`.

## Portability audit of ndsrecomp/runner (about 134k lines)
- **No host memory-mapping tricks.** No mmap, VirtualAlloc or fastmem. Guest memory goes through flat page tables of 1,048,576 entries (about 4 MB each with 32-bit pointers), which is fine.
- **No x86 SIMD** outside vendored xxhash, which already has NEON and scalar paths.
- **No 64-bit pointer asserts.** The only `reinterpret_cast<uint64_t>` uses are in host profiling and tests (Windows-only).
- **x86-specific code is diagnostic timing only** (rdtsc in `dispatch_timing.h` and `headroom.cpp`), and both fall back to `std::chrono`.
- Upstream fixed the LP64 Linux build at e4a7f419. The ILP32 (armhf) build is untested, so expect `long`/`size_t` width issues in the recompiler output and the runner.
- The 2D (`gpu2d.cpp`) and 3D (`gpu3d.cpp`) renderers already use threads, which can use the A9's second core.
- Linux dependencies: CMake ≥ 3.24, Ninja, clang/gcc, SDL3 ≥ 3.2, Python 3. Vulkan is only needed for the optional GPU post-process (`NDS_ENABLE_COMPUTE_RENDERER`), which we turn off for MiSTer.

## Touch patch
- `patches/dos_no_required_touch_screen_v1.1.ips` is LagoLunatic's "No Required Touch Screen" (romhacking.net #3408). It auto-completes Magic Seals, skips name signing, and lets melee attacks break ice blocks. The recomp lists it in `mods/registry.json` as `no-magic-seals` (manual import).
- The recomp already applies IPS/VCDIFF patches to an in-memory ROM (`tools/vcdiff_ips.py`, `runner/src/dos_mod_registry.cpp`).
- Banks are built with `--validate-live-bytes`, and overlays are CRC-checked. A recompiled block whose guest bytes no longer match falls back to the interpreter. So applying the patch only at runtime is **correct but slower** in the patched functions. Baking it into bank generation keeps them native.

### Where the patch lands (mapped through the ROM header and overlay table)
- ARM9 main: `0x02045E78`, `0x02045E8C`, and the new routine at `0x020C0291`
- Overlay 0: 9 small edits at `0x021F1BF8` and `0x02212AB0`–`0x02213C04`
- ARM7 and the other 40 overlays are untouched.

### Build-time step: `tools/prepare_patched.py` (done, tested)
- Validates the clean ROM with the recomp's own check, applies the IPS in memory, and runs the unchanged upstream `prepare_rom()` on the patched bytes. The ROM on disk is never written.
- Tested 2026-12-19: only `arm9.bin` (87 bytes) and `ov9_00.bin` (18 bytes) differ from a clean extraction, at the expected offsets. Patched ROM SHA-1: `38f43f4626fda61643244a378b8a2f69dd85ecad`.
- **Runtime still to do:** banks validate live bytes, so the runner must also apply the IPS to its in-memory ROM. If it doesn't, the patched banks mismatch and the interpreter runs the clean, touch-requiring code. Find the runner's in-memory mod/patch flag (`dos_mod_registry.cpp`).

## Build pipeline (from `tools/build_linux.sh`)
- First `tools/build.py prepare/banks/promote` generates `generated/banks/dos_arm9_dispatch.c` etc. **This needs the ROM.**
- Then CMake configures `ndsrecomp/runner` with `NDS_SDL_BACKEND=SDL3` and `NDS_TITLE_ROM_SHA1S` (which accepts a list, so a patched SHA-1 could be added).
- The ROM is expected at `../Roms/Castlevania - Dawn of Sorrow (USA).nds`, relative to the recomp folder.

## x86-64 Linux build: done (2026-12-19)
- `scripts/wsl/build_linux_x64.sh` runs: patched prepare, recompiler (8/8 tests pass), banks (ARM9: 3,913 functions, ARM7: 1,268), promote, runner (5/5 tests pass).
- Fixes needed so far:
  - fetch the ndsrecomp submodules (`arm-recomp-core`, `freebios`)
  - Dear ImGui v1.92.9b in `runner/third_party/imgui`
  - `patches/ndsrecomp-mister.patch`: the `JsonVal` recursive `std::pair` doesn't compile with GCC 15 libstdc++
- **Runtime touch patch:** put the IPS in `<mod-data-dir>/profiles/`, then pass `--mod-registry … --mod-data-dir … --campaign dos_no_required_touch_screen_v1-1 --allow-unverified-mods`. The log shows modset `38f43f4626fd`, which equals the build-time patched ROM SHA-1, so the code in memory matches the banks. Saves go to `saves/profiles/<campaign>/dos.sav`.
- Headless boot (dummy SDL): 1,400 frames in 25 s, no errors. The threaded soft 3D renderer and 2 2D scanline workers are active.
- The runtime has a built-in **Virtual Stylus** (hold LT, tap A), a fallback for any touch prompt the patch misses.
- **MiSTer concern:** 258 EEPROM save writes in the first 25 s of a new save. Check whether this continues during play; if so, coalesce flushes before writing to the SD card.
- Interactive test: `bash scripts/wsl/play_x64.sh` (WSLg window).
- First playtest (user, 2026-12-19): the game works, at 35–41 FPS in the WSLg window with the default `pip` layout and the `hd2d=pixellate` CPU fallback at 1080p. This is presentation cost, not emulation cost (headless ran at about 56 fps including startup).
- User request: PiP size and a second-screen toggle as **core OSD options**, plus raw output with no filters. Planned in Phase 6. `screen_layout.h` already has `pip_size_pct` (16–50), `NdsPipCorner`, `NdsPipMainScreen` and opacity.
