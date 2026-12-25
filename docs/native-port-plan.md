# Native port: build shape and milestones

Written 2026-12-20. Follows `docs/native-port-handoff.md` (next step 1, "settle the build shape").

## How NitroSDK-PC is built (checked in `~/dos-mister/src/nitrosdk-pc`, commit 2b9e51f)
- **Host** (`host/`, one binary for every game): window, input, audio, timing, ROM reader. It also holds a CPU model of
  the DS hardware state: `gpu2d.c` (per-scanline 2D engines), `gpu3d*.c` (geometry engine plus renderers), `dma.c`,
  `divider.c`, `timer.c`, `vram.c`, `lcd.c`.
- **Game module** (a `.so` the host loads): the game's decompiled C **plus the game's own decompiled SDK code**,
  built with `nitrosdk_pc_add_game_module()` (`cmake/NitroSDKPCModule.cmake`). Every hardware register access goes
  through `HW_REG(type, addr)` into the host's model.
- **SDK layer** (`sdk/`, ~8,000 lines): replaces only the parts of the SDK that can't run natively. Where it defines a
  function, its version wins over the game's; any SDK function still missing becomes a stub that stops the game when
  called. It covers OS (startup, IRQ, context, time), MI DMA/memory, FS overlays, CARD, PXI, SVC, FX matrices, the
  GX FIFO, and the whole ARM7 side (`sdk/nitro/arm7`: sound driver, channels, sequencer, RTC, touch, power).
- **No NitroSystem.** There is no G3D (`.nsbmd`), no NNS SND, no G2D. The Pokémon games carry NitroSystem as part of
  their own decompiled source.
- Overlays are native code that stays loaded; each overlay's data is restored on load (`NITROSDK_PC_OVERLAY`
  source property). DoS's 39 overlays fit this model.
- `C_LIBRARY` option provides a C library for games that linked CodeWarrior's MSL prebuilt. DoS will use it.

## Consequences for DoS
1. **Everything in the ROM's ARM9 code gets decompiled, except what `sdk/` replaces.** That includes DoS's
   NitroSystem (G3D for the 7 `.nsbmd` boss models, NNS SND for the `.sdat`). The ARM7 needs nothing: NitroSDK-PC
   already runs the stock sound driver natively.
2. **The 60 fps work belongs in the host, not in the game code.** The game writes registers, VRAM and OAM exactly as
   on the DS. A Pinedra 2D backend can read that same state in place of `gpu2d.c`'s scanline renderer. Game code is
   left alone. The exception is the sprite quads (0x02004280): sending them straight to GL is a change to game code.
3. **SDK version.** DoS uses NitroSDK 2.0 (`0x02007532`); the Pokémon decomps that NitroSDK-PC was built around use
   later versions. Expect small mismatches in the SDK layer's signatures and struct layouts. Check them as each module
   is linked.
4. **Host port to armhf:** SDL3 input (already cross-built in `~/dos-mister/src/armhf-prefix`), `/dev/MrAudio`,
   Pinedra GL in place of the Vulkan/GL renderer, and the existing `port/gl3d` backend. 32-bit pointers match the A9.

## Separating SDK code from game code (handoff step 2)
- `dsd sig` can make signatures from a named ELF (`dsd sig new-elf`) and apply them (`dsd sig apply`). Today it knows
  only `FS_LoadOverlay` and `FS_UnloadOverlay`.
- No named NitroSDK 2.0 binary is available. Candidate sources for names:
  - pret decomps (pokediamond, pokeheartgold): NitroSDK and NitroSystem partly as C and partly as `.s`. The `.s`
    files assemble with GNU `as` into named ELFs that `dsd sig new-elf` could read. Functions whose code didn't
    change between SDK versions would then match.
  - By hand: work outward from the 220 hardware-touching functions and the two named FS functions along the call
    graph, using the SDK's public API as the reference.
- Result wanted: a list of each main-module function as **SDK (replaced by `sdk/`)**, **SDK (decompile)**,
  **NitroSystem (decompile)** or **game**.

## Milestones
| # | Milestone | Done when |
|---|---|---|
| M1 | SDK/NNS/game split of all 5,759 functions | `decomp/config` symbols named by library; count of functions left to decompile |
| M2 | Host builds and runs on the MiSTer with a test module | Test module draws through Pinedra, reads input, plays sound |
| M3 | 2D-on-Pinedra prototype (biggest risk) | One room's BG layers + OBJ drawn by the GPU; ms/frame measured on the MiSTer against ≤3 ms |
| M4 | DoS module boots: main loop, SDK init, file system, first overlays | Reaches the Konami logo; checked against the recomp |
| M5 | Title screen and menus | Frame hashes match the recomp |
| M6 | One room playable (the `room` savestate's scene) | Profiled on the MiSTer: the 16.7 ms check |
| M7 | Rest of the game: overlays, bosses (G3D), modes | Full playthrough |
| R | Release: find the port's own faults without a full play-through, then a package others can install and report from | Steps R1–R5 below |

M2 and M3 don't depend on the decompilation, so they can run alongside M1. M3 is still measured with the recomp,
as the handoff suggests.

## M1: separating library code from game code

### Reference sources (WSL `~/dos-mister/src`, never in the repository)
- `ntrtwl-NitroSDK` (NitroSDK 4.2.30001) and `ntrtwl-NitroSystem` (071126.1): decompiled C, what pokeheartgold
  builds and runs on NitroSDK-PC. `pokediamond/arm9/lib` has NitroSDK, libnns and MSL_C as C too.
- All of it is C for the Metrowerks compiler, which we don't have, so DoS's library functions can't be matched
  byte for byte. They don't need decompiling, though: once a DoS library function is named, ntrtwl's C stands in
  for it. DoS's SDK is 2.0 against ntrtwl's 4.2, so check each module's API differences as it is linked.

### M1a: where the libraries are (2026-12-20, `tools/decomp/libsplit.py`)
Library code never calls game code directly, and the linker puts the game's objects before the libraries. So the
libraries in main are the address suffix whose functions only call each other, or the library code the linker
puts below the game (BIOS calls and crt0, below `main` = NitroMain at 0x02000B24). Among the cuts that satisfy
this, the libraries' one is the suffix that game code (the overlays) calls least: 2.6% of its functions, against
18% for main's game code.

| Block in main | Range | Functions |
|---|---|---|
| Secure-area BIOS calls, crt0 | 0x02000000 – 0x02000B23 | 25 |
| Game | 0x02000B24 – 0x0204FD53 | 1,428 |
| Library, part 1: probably NitroSystem (calls part 2, never called by it) | 0x0204FD54 – 0x0205AB9B | 284 |
| Library, part 2: probably NitroSDK and the C library | 0x0205AB9C – end | 684 |

- The cut at 0x0204FD54 has no backward call into game code. The calls below it all go to the BIOS stubs and crt0.
- Overlays: all 39 call main's game code heavily, and none ends in a block that calls only library code (same test
  inside ov000 and ov001). They are game code.
- ITCM (21 functions) is mixed: it calls library and game code and is called by both. Sort it by hand in M1b.
- **About 4,750 functions are game code to decompile** (5,759 − 993 library functions in main − up to 21 in ITCM),
  against ~5,500 in the handoff's estimate. The ~1,000 library functions are to be named (M1b), not decompiled.

### M1b: naming the library functions (in progress)
- **Only the library functions that game code references need names.** ntrtwl's libraries replace DoS's as a
  whole, so calls inside the libraries take care of themselves. Game code (main's game block, the overlays and
  ITCM's game part) calls or takes the address of **248 library functions**: about 188 SDK, 57 NitroSystem and 2
  BIOS calls.
- ITCM: 0x01FF8000–0x01FFDF94 (15 functions) is game code placed in fast memory (called by game code, calls it);
  0x01FFE0B0 onward (6 functions) is SDK, called only by the SDK.
- No published NitroSDK signatures were found (searched 2026-12-20: Ghidra FID, IDA FLIRT, ds-decomp). The recomp
  framework doesn't name SDK functions either.
- `tools/decomp/libnames.py` (structure against clang builds of the sources) stalled at about 30 of the 248.
- **`tools/decomp/libalign.py` works from link order.** pokediamond links the same NitroSystem, NitroSDK and C
  library objects in the same order (its `arm9.lsf`), with the same compiler. 183 of its 280 library objects are
  kept as disassembly with the original instructions; the rest are matching C, compiled with clang for reference.
  - One ordered alignment of DoS's library functions against pokediamond's. Against disassembly, instructions
    are compared with addresses and names blanked, after putting both disassemblers into one spelling (`ip`/`r12`,
    register ranges, `hs`/`cs`, decimal immediates, and DoS's `ldmia {..,lr}` + `bx lr` returns, an older
    compiler's, folded into `{..,pc}`). Against C: hardware registers, rare constants, size within 2x.
  - Near-identical pairs pass names down their calls; runs of unnamed functions between two anchors are paired in
    order.
  - **DoS lays some C objects out in reverse source order** (GX.c, GX_vramcnt.c, GX_bgcnt.c, GX_g3imm.c, GX_g3x.c,
    checked by registers), others in source order. Both orders are offered.
  - The linker drops functions nothing calls, so DoS's runs are often shorter than pokediamond's.
- `tools/decomp/libnames_manual.txt`: **218 names set by hand**, each with its evidence: registers and bit masks,
  the FS command number a function sends, the matrix a rotation writes, the CP15 cache operation, which BG pointer
  getter or VRAM address a load uses, literal-pool targets, callers and callees, and the file's order. Covers GX,
  GX_state, GX_vramcnt, GX_bgcnt, G2, G3 immediate, G3X, G3 util, GX loads, FX/MTX/VEC, MI DMA and memory, OS
  interrupts, threads, messages, mutexes, cache, arena, alloc, system, FS file/ROM/archive/overlay, the
  soft-float runtime and the NNS frame heap. The aligner takes them as fixed.
- **Reverse layout is common.** Most of DoS's C objects are laid out in reverse source order compared with
  pokediamond's C (GX, FX_vec, OS_interrupt/message/mutex/arena/alloc, FS_rom/overlay, NNS frame heap...), a few
  in source order (OS_system, OS_cache, MI_memory). The automatic C matching got several of these backwards (G3_RotX
  and G3_RotZ swapped, MI_WaitDma named MI_StopDma); the hand pass fixed them.
- **Result (2026-12-20): 690 of 999 library functions named; 223 of the 248 game code references, 204 of them
  consistent** (hand-named, instruction-for-instruction, or callees agreeing). 19 are marked to check: wireless
  (WM), card (CARD), cartridge (CTRDG), a few NNS sound and OS init functions resting on partial callee agreement
  or on order alone. 25 have no name: the NNS sound archive streaming API (pokediamond doesn't use it, so there
  is no reference), a handful of tiny OS/PM/MATH helpers that match too many candidates, and two BIOS stubs.
- **What M1c takes:** only the 204 consistent names go into `decomp/config`. The 19 to check and the 25 unnamed
  are decompiled with the game code like any other function, or named when the NitroSDK-PC link in M4 shows
  which SDK call each one stands for. WM/CARD/CTRDG are among the parts NitroSDK-PC's `sdk/` layer replaces
  anyway.
- Next: M1c.

### M1c: names into the decomp config (done 2026-12-20)
- `tools/decomp/apply_libnames.py` writes libalign's checked names into `decomp/config/arm9` symbols.txt (main,
  ITCM, DTCM). Only names that passed the check are written; the rest keep their `func_` names. Relocations
  refer to addresses, so nothing else changes.
- **573 library functions renamed, 204 of them referenced by game code.** `dsd delink` and `dsd lcf` still pass.
- The 44 game-referenced library functions left as `func_` (19 to check, 25 unnamed) are decompiled with the game
  code, or named when the NitroSDK-PC link (M4) shows which SDK call each one stands for.
- M1 is done: ~4,750 game functions to decompile, 204 library calls resolved to SDK/NitroSystem/C library names.

## M2: the host on the MiSTer (done 2026-12-20)

**What the host does today.** `host/video.c` draws either through SDL's GPU API (Vulkan SPIR-V shaders, which
Pinedra can't run) or through a software path that uploads a 256x384 frame through the same GPU API. Sound goes
through an SDL audio stream (`host/sound.c`), input through SDL gamepads (`host/input.c`). A game module is a
shared library with `nitrosdk_pc_module_init` and `NitroMain`, built with `nitrosdk_pc_add_game_module`; the host
also needs a ROM file (header, FAT, FNT, overlay table).

**MiSTer backend** (environment `DOS_MISTER_PINEDRA=1`, as on the recomp route):
- Video: the software path's frame goes to `dos_mister_present` (`port/mister/mister_present.c`: Pinedra GL,
  HDMI/CRT layouts) in place of the SDL GPU upload; the 3D engine uses the GL renderer (`NITROSDK_PC_RENDERER=gl`,
  already in `patches/nitrosdk-pc-dos.patch`). The GPU 2D path from M3 replaces the software 2D in M6.
- Sound: `pc_sound_advance`'s mixed frames go to `dos_mister_audio_write` in place of the SDL stream.
- Input: SDL gamepads as on the recomp route. The native scripts never set `SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT` as
  `run_play.sh` does, so up to v1.0.0 SDL also opened the real pad, and a button held while the game started stayed down
  for the whole run. Since 2026-12-25 `InputOpen` (`mister_present.c`) sets it. On the MiSTer
  (v1.0.0-3-g449e0a7) the log shows only our pad opened, where the earlier logs show the real one too.
- Build: armhf with the existing toolchain and SDL3 prefix, linked `-no-pie` at 0x20000000 (the memory map's
  fixed addresses, as found in M3).

**Test module:** an original test program (no game data): a BG text layer and a sprite moved with the D-pad, a
PSG tone on A, written straight to the DS registers; a tiny ROM image built alongside it for the host to open.

**Done (2026-12-20).**
- The host's x86-only parts turned out to be fine on ARM Linux: `fiber.c` (ucontext) and `memmap.c` check only
  for Linux, `crash.c` keeps its backtraces and leaves out the x86 divide-by-zero decoder, and `preempt.c` falls
  back to its "off" stub (no stopping game code that never reaches the host; DoS waits for vblank, so not needed).
- `tools/nsp_mister/build_host.sh` compiles the host without CMake: placeholder shader arrays (the SDL GPU path is
  unused), the fonts through `cmake/embed.py`, the network stubbed offline (`port/nsp_mister/net_stub.c`, no armhf
  OpenSSL 3.5), plus `port/nsp_mister/nsp_mister.c` and the presenter. The presenter's own GL 3D layer stays off;
  the host's 3D renders in software until M6.
- Hooks in `host/video.c` (frame → presenter, no SDL window) and `host/sound.c` (mix → `/dev/MrAudio`), under
  `-DDOS_MISTER`, in `patches/nitrosdk-pc-dos.patch`.
- `tools/nsp_mister/test_module.c` talks to the host's table directly (no SDK layer needed): scrolling striped BG,
  a 16x16 square on the D-pad, the bottom backdrop coloured per button, 440/880 Hz PSG tone on A/B.
  `make_test_rom.py` writes its 1 KiB header-only ROM.
- PC check (x64 WSL, headless): steady 60 fps (worst frame ~17.0 ms), screenshot correct.
- MiSTer package: `scripts/docker/package_nsp_mister.sh` → `dist/dos-nsp` (9.1 MB), run with
  `mister/nsp/run_nsp_test.sh`.
- **MiSTer result** (log `nsp-20261220-191235.log`): picture, D-pad, per-button colours and the PSG tone all
  correct on the TV. 59–60 fps steady; the presenter takes ~7 ms a frame (the 256x384 software frame swizzled and
  uploaded), which the GPU 2D path from M3 (0.39 ms) replaces at M6. A few single late frames (33–54 ms, one of
  563 ms while buttons were pressed) to watch for once real work runs; not chased on a test pattern.
- The first run failed to load the module: the A9 has no divide instruction, so the module must link the
  compiler's runtime (`__aeabi_uldivmod`), as `nitrosdk_pc_add_game_module` does; its divide-by-zero handlers are
  defined in the module so libgcc's `raise` isn't pulled in. The game module build for armhf needs the same.
- The host's settings and console file go under `XDG_CONFIG_HOME`/`XDG_STATE_HOME`, pointed into the package
  folder by the run script (`/root/.local` is read-only on the MiSTer).

## M4: the DoS module boots (boot reached 2026-12-20, under qemu)

**Approach: run the game's own ARM code natively first, replace it with C function by function.** The MiSTer's
A9 runs ARMv5TE code as is, and NitroSDK-PC already maps the DS's memory at the DS's own addresses (0x02000000 main
RAM, 0x01FF8000 ITCM, DTCM where the game puts it). So the DoS module does not need all ~4,750 game functions in C
before anything runs:
- **Loader** (in the module): reads the ARM9 binary from *your* ROM at start (uncompressed in DoS: ROM 0x4000,
  0xC6B98 bytes, to 0x02000000), copies the autoloads (ITCM, DTCM; list at 0x020C6B80), clears BSS
  (0x020C0740–0x0219E3E0), runs the static initializers and calls the game's `NitroMain`. Nothing from the ROM is in
  the module or the repository; the ROM is read at run time as before.
- **SDK layer in place of the game's SDK**: the entry of each library function that NitroSDK-PC's SDK layer
  provides (the names from M1) is patched to jump into the layer's C version. Functions the layer calls but doesn't
  define (gen_stubs' list) become jumps to the game's own copy at its known address instead of stubs.
- **Decompiled C**: each decompiled game function goes into the module and the original's entry is patched to jump
  to it; its calls to functions still in ARM code go to their fixed addresses. The module grows into the full C
  port; when the last function is in C the loader no longer needs the ARM code.
- **ABI**: the game's code is compiled with soft-float conventions, so the module builds `-mfloat-abi=softfp`
  (VFP instructions, float arguments in integer registers). The host's table has no float arguments.
- **Host changes**: main RAM, ITCM and the overlay area mapped executable (`PROT_EXEC` in `memmap.c`); code the
  game loads (overlays) needs the A9's instruction cache cleared (`IC_InvalidateRange` → `__clear_cache`).
- **Hardware access from ARM code**: plain loads and stores to the I/O page, which the host maps as memory and syncs
  at the next SDK call. Registers that need an action per access (3D FIFO, timers, divider, KEYINPUT, IF) are only
  right through the SDK layer; game code that touches them directly gets replaced by C early, or trapped if needed.
- **Testing on the PC**: the armhf host under qemu-arm (user mode) in the build container, headless with
  screenshots; frames compared with the recomp.
- **SDK headers**: the SDK layer compiles against the official-layout headers in `~/dos-mister/src/ntrtwl-NitroSDK`
  (36 of 41 files compile as is; the rest need small header fixes). DoS's SDK 2.0 struct layouts are checked where the
  game's code and the layer share a structure (threads, files, alarms).
- Downside: this only runs on ARM; an x86 PC build comes once the game is all C.

### Status (2026-12-20)
Under qemu the module runs the game from the ROM past the logos into the intro (frame 1,200 shows the intro scene on
the top screen, no stop). 106 library entries patched to the layer or to stand-ins, 7 veneers, 3 stubs never called.
What it took, in order of the stops:
- BIOS calls, cache and CP15 operations (privileged on Linux) → C stand-ins (`port/dos_module/dos_bios.c`).
- SDK 2.0 layouts: the layer builds with SDK 2.0 `version.h` and CodeWarrior's 4-byte u64 alignment, so threads
  and the IRQ thread queue match the game's; the layer's FinishHandler and thread start got SDK 2.0 branches.
- Card: CARD_Init/ReadRom/IdentifyBackup and the two SDK 2.0 backup requests (read; program+verify, 6 arguments
  each) go to the layer, which reads and writes the host's backup file.
- GBA slot: empty. CTRDG_Init a no-op, header read and cartridge test answer "none".
- **M1 names that were wrong** and stopped the run: PXI_InitFifo / PXI_IsCallbackReady / PXI_SetFifoRecvCallback
  (two were named as FS functions), the context functions, the CARD lock functions, PXI_SendWordByFifo (unnamed),
  and OS_SetIrqFunction / OS_GetIrqFunction (swapped; the layer's PXI handler never reached the IRQ table). Names
  placed by position only stay suspect; each one the layer relies on is checked against the instructions when used.
- Native spin loops are fine as long as what they wait for arrives at an SDK call (the layer delivers interrupts
  where IRQs get re-enabled and in OS_Halt). There is no preemption.

Next: run to the title screen and through to a room (M5), with frames compared against the recomp; then on the MiSTer.

## M5: title screen and menus (in progress)

Status 2026-12-20, under qemu, with scripted presses:
- Sound: DoS's SDK 2.0 sound commands have no PREPARE_SEQ / START_PREPARED_SEQ (the ROM's ARM7 switch has 32
  cases), so every id from 2 up is two lower than the layer's. The layer's ARM7 adds 2 when built for SDK 2.0. Before
  that, SHARED_WORK never arrived and the game stalled in the sound allocator after the intro movie.
- Crash at frame ~1,280 (jump to 0): 0x02056b50, a three-instruction NitroSystem wrapper, was named WM_StartParent
  by shape alone, so its calls went to the layer's wireless code, which later called game data as a callback.
  Renamed back to func_02056b50; no other SDK name sits in the game or NitroSystem ranges.
- Input: the game's own code reads KEYINPUT at 0x04000130, which the host only answered through the SDK. The host now
  also writes it into the mapped register each poll. Start skips the intro; the title menu shows "Start game.", and
  A on it opens the next screen, which asks for input on the touch screen.

- Touch: the host applies an IPS patch to its ROM reads (NITROSDK_PC_ROM_PATCH), so the no-touch-screen patch is on
  without a patched ROM on disk.
- Registers whose accesses act at once (3D FIFO and ports, GXSTAT, VRAM banks, divider and square root, timers): the
  game's ARM code stores to them directly, which the host can't see. The module moves their addresses in the code's
  literal pools (main, ITCM, and each overlay as it loads) to an alias that always faults; the host replaces each
  faulting instruction, once, by a branch to a stub that carries the access out (port/nsp_mister/gx_ports.c). About
  9,000 port accesses a frame in the first street, each a call through the stub: **to be measured on the A9**.
- The host maps a scratch page below OAM: DoS writes OAM entry -1 when it frees sprites it never took.
- Test runs use NITROSDK_PC_FIXED_TIME, so scripted presses land on the same game frame every run.

Reached: title, new game, story, the first street with characters, the menus and the first soul, 7,000 frames under
qemu without a stop. By eye only: frames have not been compared with the recomp yet.

First MiSTer runs (2026-12-20/21, `run_dos.sh check`):
- Real clock: black for 3 minutes. The host takes ~21 ms of CPU a frame, more than the 16.7 ms after which the next one
  is due, so it draws frame after frame and the game's own code hardly runs (9 s behind after 21 s). With no display
  it gets as far as the logo, about 3 times later than it should.
- Fixed clock (NITROSDK_PC_FIXED_TIME; now run_dos.sh's default): the DS's time waits for the work, and the game shows.
  27-29 fps on the logos (37-40 ms CPU a frame), 14-16 fps by the title (64-73 ms). All drawing is still on the CPU.
  The first street has not been measured on the MiSTer.

Next: the drawing onto the GPU (M6, below); frames against the recomp after it.

## M6: whole frames drawn by the GPU (in progress)

`port/nsp_mister/gpu_frame.c` draws both screens after a frame's last line, in place of the host's software engines:
- `frame_state.c` keeps the 2D registers of each line and cuts the frame into bands of equal registers.
- `port/gl2d/gpu2d_gl.c` reads VRAM where the host maps it (each engine's own addresses, so nothing is copied together).
  BG layers are pages of 128 x 128 (the size Pinedra uploads fastest); a tile is decoded again only when its map entry,
  its 1 KiB of characters or its palette row changed, found by comparing with a copy. Windows are scissor boxes.
- The 3D engine's polygons go in at BG0's place, at the screen's place and scale in the layout.
- What the GPU path lacks (affine/extended BGs, bitmap OBJs, OBJ window, mosaic, fades of some layers, display capture)
  sends that engine's screen back to the software engines, 3D included, and says so in the log (`[gpu] frame N: ...`).

**What the game uses** up to the first street and in the title's film (DOS_FRAME_STATS, 7,000 + 5,000 frames under
qemu): text layers, OBJs, the 3D layer, windows 0 and 1 (BG2 cut to a rectangle, in every frame of play), the VRAM display
(the film), master brightness. No affine, extended or bitmap layers, no mosaic, no capture; registers changed inside
a frame once, at start-up. Later parts of the game may use more.

**Check on the PC** (`tools/gpuframe`: frames recorded under qemu with DOS_FRAME_DUMP, drawn by the same code with the
PC's OpenGL, compared with the software picture): 380 frames, 99.6% / 99.0% of the pixels within 16/255. All of the rest
is frame 1, where the display comes on halfway; in every other frame at the DS's size at most 0.01% of the pixels are
further off (up to 3.4% at 2.5x, along slanted edges). Most of the smaller differences are blends, which the DS cuts to
5 bits. The software fallback gives the same 23 screenshots as the software host. It found three faults of the M3 3D
renderer, now fixed: a new texture was bound before the polygons waiting to be drawn with the old one; polygons slightly
nearer than the near plane vanished (the story's fades); translucent polygons with one ID blended over each other.

Still to do: measure on the MiSTer (`run_dos.sh measure`); frames against the recomp.

**First MiSTer run** (2026-12-21, `dos-20261221-094238.log`, stacked layout, 640x480):
- Logos and title: 60 frames/s, 9.7–11 ms CPU a frame on all threads, 2D 0.47 ms, 3D 0.15–0.5 ms. Film: 2D 2.0 ms,
  15.5 ms CPU, 51–60 frames/s. The first street wasn't reached.
- It froze at frame 1574, our thread asleep in the swap for a wake-up from the driver's thread, with no message from
  the driver, which reports a core that stops answering. The likely cause is a lost wake-up in SDK 0.5.83's driver
  (`thread.c`) that only `PND_WAKE_KB` turns on: when the swap's record fills a 4 KB batch exactly, `publish_batch`
  marks it published without waking the sleeping driver thread, and the `publish` after it finds nothing to do.
  Reproduced with the driver's source and its emulated device (`tools/pnd_wake/wake_test.c`): 4096-byte frames hang at
  the 3rd frame every time, and never without the setting. DoS's frames are 3–270 KB of calls and do hit the edge
  (frame 2019 of the test route); the freeze at frame 1574 itself wasn't reproduced. All our scripts now leave
  `PND_WAKE_KB` out.
- A second start while the first hung shared the GPU and `/dev/MrAudio` (one program at a time) with it: the likely
  cause of the loud crackling. `run_dos.sh` now refuses a second start, keeps its log in /tmp until a part ends, and
  gives `measure` a ROM link of its own, so that your save isn't used.
- The host ends a run by itself when no frame came for 10 s, with every thread's state in the log.
- Sound: 60 ms in reserve, refilled with silence when it runs dry, and up to ±0.5% of speed to hold it there. The speed
  line counts the gaps. On the PC with the emulated device: no gap in the 72 s of title and film.

**Second MiSTer run** (2026-12-21, `measure` and 25,000 frames played, through the first boss):
- No freeze, no software fallback. Logos and title 60 frames/s (~10 ms CPU a frame), the story ~59, the first street
  50–53 (21 ms), play 37–53 (21–31 ms: 2D ~0.5, 3D 2.5–6, the rest the host and the game).
- Faults found by playing, reproduced on the PC with the same presses, and fixed there:
  - No music or sound effects: the host's sound processor didn't know command 0 (prepare and start a sequence).
  - "Save failed": the backup wrapper gave `CARDi_RequestStreamCommand` its source and destination swapped.
  - HP/MP display, item box, dialog borders and damage numbers blank: the game's ARM code starts DMAs with plain
    stores, which the host sees only at its next register access. By then the SDK's own dummy transfer, which follows
    each one on channel 0, had taken its place: sprite sheets put in 1D order that way came out blank. The four
    functions that start a channel are now patched to do the transfer before returning (`dos_dma_set_params`).
  - Checked over 9,300 frames to the first soul, and with the START menu opened and closed: the software and the GPU
    pictures agree (44 frames, at least 99.998% of the pixels within 16/255 at the DS's size).
- Whole-number scaling is the default now: the game's screen at 2x, the other at half size in the corner
  (`DOS_SCALE=fill` for 2.5x). `run_dos.sh` keeps the buttons pressed and the save at the start next to the log, so a
  run can be played again on the PC (`NITROSDK_PC_AUTOPRESS=@file`, the clock time from the log).

**Speed, first round** (2026-12-21). `run_dos.sh measure` now plays to the first fight with `tools/pcprof.c` loaded and
brings back a profile; `tools/nsp_prof.py` reads it. Under qemu, 89% of the samples of the street and fight are in the
host, not the game's code. Changed, with the same results bit for bit:
- The DS clock (`lcd.c`): several 64-bit divisions at every register access, now none for small steps. The time since the
  vblank's work shared a cache with the time itself, and each reading threw the other out.
- The mixer: one 64-bit division per channel and output sample, now one in double.
- The divider and square root: worked out again at each half of a result's reading, now only for new operands.
- Geometry: matrices and vertices in NEON, identity rows copied, no clipping for polygons inside every plane.
- A store to a 3D port goes straight to the command intake; a DMA to the FIFO reads its list directly.

Checked over 9,300 frames, old build against new: the sound (106 s) and the recorded frames, polygon lists and memory
included, are the same to the byte. CPU time from the first street on: 57.7 s before, 47.6 s after, under qemu, which
says little about the Cortex-A9's own times. To be measured on the MiSTer.

**Third MiSTer run** (2026-12-21): sound, saving, the interface and the 2x picture are right. Speed, from `measure`:
56 frames/s in the first street (20 ms CPU a frame), 49–51 in the first fight (22–23 ms); in play 40–50 (25–29 ms). One
core was full and the other about 85% idle. The profile: mixer 14%, 3D commands and geometry ~30%, GPU calls and textures
~18%, system calls ~10%.
- It crashed at frame 18,710, in a function of the SDK layer (`MIi_CpuSend32`) that the game gave the 3D FIFO's address
  by its alias. The host now takes the alias back for the layer's register functions, and carries out what other module
  code does at it. Checked by making the same call on purpose: the old build stops there with the same report, the new
  one goes on. The run's recorded inputs, played again on the PC, take another course and don't reach that call.

**Speed, second round** (2026-12-21):
- The GPU's calls run on a thread of their own on the second core (`nsp_mister.c`). After a frame's last line, the game's
  thread copies what the drawing needs (`dos_gpu_frame_take`: registers, 2D memory, OAM, palettes) and goes on; the
  polygon lists rotate through three. Textures stay in place, and the host waits for the drawing before it maps one of
  their banks elsewhere; a bank that moves again and again, as in the castle's first rooms, is copied with the rest. `DOS_GPU_THREAD=0` turns it off. `DOS_GPU_SUM=<file>` (with the fake display) writes a sum of
  each frame's textures, vertices and draws: the same over 9,300 frames with and without the thread.
- VRAM: DoS moves one bank away and back every frame, and the host mapped all of VRAM anew each time (11 mappings a
  frame). Now only the bank that moved.
- The mixer works a channel at a time over a block. The clock is read less often while pacing. The DS's 64-bit divisions
  go through a double (60 million random divisions checked).
- Checked over 4,000 frames against the build before: same sound to the byte, same memory, polygons and pictures.

**Fourth MiSTer run** (2026-12-21): 42,000 frames of play without a crash. `measure` holds 59-60 frames/s; in play the
heavy rooms run at 41-50, the rest at 54-60. In those rooms the drawing was the limit: its 3D part took 12-17 ms on the
second core, where the same kind of room took 4-5 ms on the first.

**Speed, third round** (2026-12-21):
- MiSTer's main program fills the second core with a polling loop. It yields to Pinedra's own threads, which run at nice
  -10, but shared the core evenly with our drawing thread at the normal priority. That thread now runs at -10 too.
- Of the texture banks and palettes, only the parts that the frame's polygons use are copied (the copy took 2 ms a frame).
- `run_dos.sh replay dos-<time>` plays a run of the user's again on the MiSTer and profiles it from frame 6,500 on, as
  `measure` never reaches the heavy rooms. Samples now carry their core.
- Checked over 7,000 frames of two recorded runs: the same textures, vertices and draws as before, and the same sound.
  The gain is to be measured on the MiSTer. Next: the game's thread itself, ~14-16 ms in the heavy rooms by estimate.

**Fifth MiSTer run** (2026-12-21): 59-60 frames/s through the whole playthrough, 53-59 in the heaviest rooms of the
replay, but uneven: some frames come late, and it can feel uneven at 60 too. The averages don't show which frames.

**Even frames** (2026-12-21), each a likely cause, none measured on the MiSTer yet:
- `DOS_FRAME_LOG` writes every frame's times (`run_dos.sh` brings them back as `dos-*.frames`; the replay adds the
  driver's own log, `.driver`). `tools/frame_times.py` lists the late frames and whose time made them late.
- Textures were summed again every frame (17% of all samples). Texels in a bank that the game hasn't taken away since are
  now known to be the same; the rest is summed eight words at a time.
- Pinedra's driver makes its frame queues short or deep by itself, a jolt at each change. Fixed at 1 and 1.
- The game's clock had its own pace, 59.83 Hz, next to the screen's. It may now go up to 0.4% faster, so that the screen
  alone sets the pace, and time lost to a slow stretch is no longer made up for.
- The DS clock's steps up to 8 ms take no 64-bit division.
- Checked over 6,500 and 7,000 frames of two recorded runs: the same textures, vertices and draws, and the same sound.

**Sixth MiSTer run** (2026-12-21): 59.9 frames/s over 20,000 frames of play, 152 of them late; the user finds the speed
all right but for drops in the first boss. In the replay's heavy rooms the drawing is what makes frames late (15-25 ms).
Reported: an enemy that blinks can't be seen: the Wizardry Lab's slimes. The GPU's and the software picture were the
same, both without them. The slimes draw themselves by the 3D ports, from an overlay, and no overlay's port addresses had
been moved to the alias: that was done when the game invalidates the instruction cache, which FS_ClearOverlayImage does
before the overlay is read. It is now done at FS_StartOverlay's flush, for ranges that are exactly an overlay of the ROM's
table (`dos_is_overlay`). Six drawing functions were affected, one in overlay 0 and five in overlay 1, all plain word
stores; so far only the slimes are seen to draw. Checked by replaying both recorded runs. Found on the way:
- Fog is not drawn by the GPU, and some castle rooms use it (DISP3DCNT 0x0399): the walls there come out too bright.
- Translucent 3D over the 2D background comes out somewhat stronger than in software (trails, the tornado enemy).
- Texture memory doesn't change between a frame's first line and its end (three runs, every frame), so taking it at the
  end is right. DoS always asks for the manual order of translucent polygons.

**Drops in the snowy forest and at the first boss** (2026-12-22, run `dos-20261221-162328`, replayed under qemu: the
replay takes the same course as on the MiSTer):
- Frames 44,000–57,000 are the snowy forest, 48,000–49,700 the first boss (Flying Armor, on the bridge). There the game's
  thread takes 13–15 ms a frame and the drawing alternates between ~2 ms and 8–27 ms frame by frame.
- The frame log now also says what each frame's drawing did (2D and 3D times, polygons, 3D draws, texture uploads and
  their texels, cache flushes, stencil, 2D tiles and sprites). In that stretch the 3D renderer uploaded 55,000–100,000
  texels a frame, against 5,800 before it. Set against the MiSTer's times for the same frames: drawing 2.7 ms in frames
  without uploads, 11.4 ms with 100,000–200,000 texels, 15.7 ms with more; every frame whose drawing passed 16 ms
  uploaded textures.
- The cause: the forest's backdrop and the boss room are a grid of 128 x 128 four-colour textures whose palettes the game
  switches back and forth every frame. Their texels stay the same, so the cache, which held one version per texture,
  decoded and uploaded all of them each time (13 textures a frame at the boss). Of the 38,000 uploads again to frame
  49,000, 98.6% went back to contents that texture had before.
- Now each texture keeps its last four contents uploaded (`VERSIONS` in `port/gl3d/gpu3d_gl.c`; eight would save another
  0.05 uploads a frame). Pinedra's texture heap is ~150 MB, so the extra versions don't matter. The replay again, to
  frame 58,000: the same polygons and 3D draws in every frame; uploads 76,199 → 12,517 over the run, 58,476 → 3,432 in
  frames 44,000–57,000 (texels 1.25 → 0.21 billion over the run).
- Checked: recorded frames 44,000–50,000 (three in a row every 50), street and demo, at 1x and big: the same pictures as
  before (same figures, worst frames the same to the byte). On the PC the forest stretch draws in 2.3 ms a frame
  instead of 6.1. Package under qemu and the emulated Pinedra driver to frame 2,600: clean.
- `run_dos.sh replay dos-<time> [from] [to]` profiles any stretch of a run, not just 6,500–15,000.
- Still to see on the MiSTer: the game's thread at 13–15 ms in those rooms leaves little room, and Pinedra's paletted
  textures (its driver applies a draw's palette) would make palette switches cheap in general.
- **Seventh MiSTer run** (2026-12-22): solved. The replay (`dos-20261222-214300`, frames 43,000–50,000 profiled) has
  5–9 late frames per 1,000 there, against 171–189; the user's play (`dos-20261222-215819`, 43,500 frames) runs at 59.9
  fps, one late frame every ~4 s, no software fallback. From here on, faults are fixed as they show up in play.

**Screen hotkeys off the DS's buttons** (2026-12-22, the user's request): Select+L and Select+R clashed with the game
(Select opens the map). Now L3 shows or hides the second screen, R3 swaps the screens, and L2 or R2 held shows the
other screen in the main one's place until let go (not in the stacked and side layouts). The game is given none of
these four buttons while the hotkeys are on: the host takes L2 for fast forward and R2/R3 for the touch screen.
`port/mister/mister_present.c`; `DOS_HOTKEYS=0` gives the buttons back to the game.

## R: release (planned 2026-12-23)

The faults found so far were all the port differing from a DS, never the game's code: a VRAM mirror missing (Library
list), SDK 4.2's sizes where DoS has 2.0's (WM_ReadStatus), DoS's functions under wrong names (wireless). Each kind can
be searched for across the whole game instead of waiting for play to reach it. The community then plays and reports;
a report's `.log`, `.inputs` and `.sav` replay here frame for frame. No decompilation: it doesn't find these faults.

| Step | What | Done when |
|---|---|---|
| R1 | Every game function the module patches to the SDK layer (`glue.txt`, 120) checked against SDK 2.0: arguments, struct sizes and layouts, return values, side effects | each one marked same / fixed / harmless, in a table here |
| R2 | The host's DS hardware model checked where DoS can reach it: VRAM mirrors and 8-bit writes, palette and OAM, DMA modes, timers, divider and square root, IRQs, the 3D FIFO | each area marked as on the DS / fixed / not used by DoS |
| R3 | (optional, only if players report many wrong pictures) the old recomp runner (melonDS hardware model) as a reference: scripted presses and screen capture, the same save and presses on both, screens compared room by room | |
| R4 | Scripted runs through every menu, mode and overlay from the user's saves, reporting crashes, hangs and software fallbacks | all 41 overlays loaded at least once without a fault (done 2026-12-23 for 39; 22 and 38 need a late save) |
| R5 | The package: install guide (own ROM, patch, controller mapping), version in the log and on screen, save safety, one-step bug report (the run's files), known issues page | a first tagged release |

R1, R2, R5 first; R4 once the drive scripts exist; R3 only if reports call for it.

### R1: the patched functions against SDK 2.0 (2026-12-23)

The game's own ARM code for each one (`decomp/extracted/arm9/arm9.bin`, disassembled) read next to the layer's C.

| Functions | Result |
|---|---|
| BIOS: CpuSet, CpuFastSet, Sqrt, GetCRC16, BitUnPack, LZ77 8-bit, RL 8-bit, Div, Mod, waits, Halt, SoftReset, IsDebugger | same as the DS BIOS for what DoS passes (CpuFastSet rounds to 8 words; BitUnPack's zero flag and offset; Div's r0/r1 pair) |
| MI copies and fills (Clear/Copy 16 and 32, Send32, the Fast pair, Copy32B/36B/48B/64B, Zero36B, CpuFill8, CpuCopy8, SwapWord, WaitDma) | same arguments; sizes not a whole number of units take one more, as the game's loops do; WaitDma gives DMA0 the same dummy transfer |
| DMA starts (the four ITCM MIi_DmaSetParams variants) | done at once (M6); every transfer DoS starts is immediate or a display/vblank start |
| OS contexts (Init/Save/Load) | same layout in 2.0 and 4.2 (registers, sp_svc, then the divider's CPContext at 0x48). The layer's switch doesn't save the divider: harmless, as interrupts and switches come only at OS calls, never between the game's divider write and its read |
| OS interrupts, IRQ mask, lock IDs, proc mode, spin wait, halt, terminate, protection unit, caches | same results (lock IDs 0x40–0x7F most significant bit first, error 0xFFFFFFFD) |
| **OS_InitAlarm, OS_CreateAlarm** | **fixed**: DoS's alarms (OS_SetAlarm and the timer 1 handler, unnamed) are its own code on its own tick (timer 0, its own OS_InitTick), but OS_InitAlarm went to the layer's alarm queue, which nothing used, and the game's setup (timer 1 reserved, its queue emptied) never ran. Both stay the game's now (`keep_native.txt`). OS_Sleep, called once in the game, depends on them |
| PXI, CARD (ROM reads, backup, identify), CTRDG | in use since M4 (files, saves); same arguments |
| WM (22) | the layer's radio ignores the game's system buffer, and its answers only fill fields at the same offsets in both versions; ReadStatus copies SDK 2.0's 0x7B8 bytes (M7) |
| MTX identities, rotations and copies | same matrix layouts |
| Stubs OS_UnlockCard, OS_UnlockCartridge, OSi_IsThreadInitialized | only behind the layer's weak fallbacks, which DoS never calls |

### R2: the hardware model where DoS reaches it (2026-12-23)

| Area | Result |
|---|---|
| VRAM mirrors | **fixed** (the Library list, M7): every bank also at its mirrors in its engine's window |
| Palettes and OAM | they repeat every 2 KiB on the DS; the host maps by 4 KiB pages, so the other half of each page is memory of its own. Not written in the 58,000-frame replay of the user's run; the frame code now says so in the log once if it ever is |
| Main RAM | mirrored four times to 0x02FFFFFF, DTCM over its mirror only, as on the DS |
| 8-bit writes | the host takes them everywhere. Where the DS ignores them (palettes and OAM at least), code that relied on that would show wrong colours or sprites here; not looked for in DoS's own code. The SDK's byte fill and copy move halfwords on the DS, so the layer's byte versions end the same |
| DMA | immediate, vblank, hblank, display start, main memory display and 3D FIFO starts modelled; card and cartridge starts would log a warning, never seen |
| Timers | prescalers, cascade, reload on overflow, interrupts. **Fixed**: a reload written equal to the counter's value then was taken for no write; the module's register stub now tells the host it was a write (1 in 65,536 alarms would have run with the last reload) |
| Divider, square root | 32/32, 64/32, 64/64; division by zero (±1 against the sign, the numerator as remainder, the flag) and the smallest number by −1 as on the DS |
| Interrupts | raised as the display, timers and DMA reach them; taken where the SDK takes them (OS calls), handlers then update the hardware, as M4–M6 relied on |

### R4: scripted runs through the game (2026-12-23)

A test mode in the host does the driving (`port/nsp_mister/test_room.c`):
- `DOS_TEST_ROOM=<sector>:<room>[:<x>:<y>[:<slot>[:<mode>]]]` starts the game in any room from a save, as DSVEdit's
  room test does.
- `DOS_UNLOCK_ALL=1` puts Boss Rush, Sound Mode and Julius Mode on the title menu.

Each run's GPU frames were compared with the software renderer's (gpuframe).

| Run | Result |
|---|---|
| Every room of the castle: 17 sectors, 410 rooms, 600 frames each from the user's save, run twice | no crash, hang or software fallback. All rooms ≥ 99.58% of pixels within 16 of software except the six fog rooms below |
| The one room that came out wrong: Wizardry Lab room 26 | **fixed**: polygons asking for the depth test "equal" were drawn with less-or-equal, showing two blocks the DS hides. Now GL_EQUAL; that room went to 99.94%, no other room changed |
| Pause menu: Equip, Use Item, Ability, Config, Enemy, Library, Magic Seal, the map, and Suspend (saves, back to the title) | all draw right; 99.98% within 16 |
| Title modes: Sound Config, Sound Mode (tracks play and change), Boss Rush (from the title and as game mode 2), Julius Mode on a new file (Julius in the Lost Village), Enemy Set and Wireless (M7) | all start and run; ≥ 99.98% within 16 |
| Overlays | 39 of 41 loaded without a fault. Not reached: 38 (the Menace fight) and 22 (Julius Mode's last room). Jumped to with an early save, Menace's room stops in its opening scene because the story flags don't match; both need a late-game save |

Six rooms come out wrong, all from fog, which the GPU path doesn't draw: the Lost Village rooms 5, 6, 13 and 18 and the
Abyss rooms 17 and 18. Their far background is clear and bright where the DS hazes and darkens it (85–95% of pixels
within 16).

**Fog, drawn since (2026-12-23):** the GPU renderer works out the fog's density at each vertex and darkens the
polygon by it (`port/gl3d/gpu3d_gl.c`, FogOn). The Lost Village rooms went to 98.6–99.4%; no other room changed. The
Abyss rooms only to 86–89%: there a translucent layer that doesn't write depth lies over the fogged far wall, and the DS
fogs both by the far wall's depth, after the polygons, which a vertex can't know.

### R5: the setup script (2026-12-23)

- `dos_setup.sh` (MiSTer's Scripts menu, from `dist/Scripts/`) follows the Pinedra SDK's standalone `setup.sh`: it
  finds the ROM in `dos-native` or `games/NDS` by size and SHA-1 and copies it in under the game's name, adds the
  launcher's boot line to `linux/user-startup.sh` and the shortcut `_Other/CV Dawn of Sorrow.mgl` (setname
  "CV Dawn of Sorrow", the core `dos-native/core/PinedraSDK`), starts the launcher. It asks nothing (the user's
  choice): the display is chosen in play and remembered, the rest is `settings.txt` by hand. `--off` undoes it.
- The right stick's up/down goes from the whole scale to fill and back to the whole scale as it was, its border too
  (`sLastInt`, kept in `dos-border.txt` as `fill <border or int>`).
- The SDK's `launcher.sh` starts `play.sh` (by `launcher.txt`) when MiSTer loads the core under that name. `play.sh`
  plays with no time limit, the HUD off, and passes the exit status on (75: another core was loaded); its log, inputs
  and starting save go to `logs/`, the last ten kept. `settings.sh` reads `settings.txt` for it and `run_dos.sh`.
- Tested in the build container against a stand-in `/media/fat` (first run, runs again, `--off`, no ROM) and
  `play.sh` on the emulated driver. Not yet on the MiSTer: the launcher's start from the menu.

### Known issues (for the release notes)

- **Fog is only partly drawn in the Abyss** (rooms 17 and 18): the far wall's lower part is brighter than on a DS.
- **The blinking marker on the map** is slightly brighter or darker than on a DS.
- **Wireless works as a DS with nobody nearby:** Soul Trade and VS Mode open and back out, but there's no one to
  connect to.
- **The touch screen isn't used:** the game runs with the "no required touch screen" patch, so the actions that need
  touch on a DS are done with buttons.
- **Heavy rooms can drop a frame now and then:** the game itself takes 13–15 ms of the 16.7 ms frame in the snowy
  forest and at the first boss.
- **Not reached by the tests:** the Menace fight and Julius Mode's last room. Reports from there are welcome.

## M7: the rest of the game (started 2026-12-22)

The user plays and reports; between reports, the parts of the game a play-through doesn't reach early are checked under
qemu with scripted presses (frames recorded, contact sheets).

**Overlays seen so far.** The log names each overlay as it loads (`dos: overlay N loaded`). The user's runs up to the
second boss loaded 0–6, 14, 23, 27, 28 and 30; Enemy Set mode loads 21.

**2D features the GPU path lacks.** Probably not needed: the SDK's mode calls (`GX_SetGraphicsMode`,
`GXS_SetGraphicsMode`, four calls, all in main) ask for text BGs only, plus the VRAM display of the intro film. Words
that look like affine register addresses in overlays 8, 10, 11, 17, 20 and 21 turned out to be packed game data, not
register accesses. A screen that needs a missing feature still falls back to software and says so in the log.

**Title screen modes** (2026-12-22, under qemu with the user's save):
- Enemy Set: the editor and Play work.
- Wireless (Soul Trade, VS Mode) hung for good once B was pressed. With no wireless on the MiSTer they should behave as
  a DS with nobody nearby: "Checking wireless connection…", and B back to the menu. Three faults:
  - Of DoS's WM functions only 16 went to the SDK layer's radio model (`wm_nitro.c`, nobody in range). Start Scan,
    Start Connect, Start MP, Measure Channel and WM_Finish were unnamed and ran as DoS's own code, whose commands go
    to an ARM7 wireless firmware that NitroSDK-PC doesn't have. Each request passes its SDK command id to
    `WMi_SendCommand` (0x020695F4), which names it. M1 also had START_PARENT's function as WM_EndParent and
    WM_SetPortCallback as WM_SetIndCallback (`tools/decomp/libnames_manual.txt`). All 22 now go to the layer; SDK 2.0's
    two-argument WM_StartConnect goes through `dos_wm_start_connect`.
  - The game's shutdown loop ends with WM_Finish; DoS's own copy refused (its own WM_Init never ran), and the game
    switched the radio on and off again forever.
  - WM_ReadStatus copied SDK 4.2's WMStatus (up to 2 KiB) into SDK 2.0's 0x7B8-byte buffer on the shutdown function's
    stack, over its saved return address: a jump to 0 as it returned. `dos_wm_read_status` copies 0x7B8 bytes.
- Now both modes search, B goes back to the save screen and the menus, and the game then starts from the title.

**Library list with leftover words** (user's report, 2026-12-22). Bits of the Equip page's labels (HA, BO, ACCES…)
stood at the right of the Library's topic list. Each list row is a 160-pixel text strip of five sprites; pixels past
x=128 go 256 pixels left, to sprite tile columns 0–3 (the canvas context's offset, 0xFF00). The game's clear and text
code (0x02009084 and the like) keeps x in 16 bits, so that offset becomes +65,280 pixels: 0x06440000, which on a DS
mirrors sprite VRAM at 0x06400000. NitroSDK-PC mapped each VRAM bank once, so those writes went to memory of their own
and the old labels stayed. `host/vram.c` now maps every bank at each mirror within its 2D engine's window (engine A
backgrounds every 512 KiB, its sprites every 256 KiB, engine B's every 128 KiB). Found by write-protecting sprite VRAM
for a few frames and logging the faulting instruction.

**Opening video too loud and crackling** (user's report, 2026-12-23). The video plays through a NitroSystem stream on
channels 12 and 13: PCM16, a 1,024-sample ring of four 256-sample blocks, an SND alarm every block (0x1000 ticks,
7.82 ms). The game sets the channels at volume 127, no data shift: full scale, about 6 times the music. NitroSDK-PC's
ARM7 now plays channels the ARM9 sets up itself 12 dB lower (data shift 2 where the game asks for none). The crackle:
on each alarm DoS fills the block the channel is just starting (the DS's alarm and copy take microseconds), but alarms
went off on the driver's 5.2 ms tick and the game took them later still, so each block began with samples four blocks
old (on the PC the median jump at a block's start was 7 times a mid-block one). A periodic alarm now goes off two
periods early (`AlarmLead`): the block it fills was last played three blocks before. Block starts are now as smooth as
mid-block (2 big jumps in 3,051 against 655). Confirmed on the MiSTer.

**Ice blocks broken by every attack** (user's request, 2026-12-23). The touch patch makes the weapon's attack object
run, each frame, the routine that breaks the blocks in a rectangle of tiles (0x021D5210) over its hitboxes, when Balore's
soul is held (bit 0 at game + 0x36C3E) or the byte at 0x020F740E is set. `port/nsp_mister/ice_blocks.c` does the same
once a frame for every damaging hitbox (type bit 0, table at 0x0210AF18) of an object of the player's side (byte 0xA4
1 to 6; objects 672 bytes from game + 0x9C10): soul attacks, familiars and the slide. With the condition forced in a
replay, a non-weapon attack broke an ice wall; without Balore the 58,000-frame replay is the same. Confirmed on the
MiSTer.

## M3: 2D on Pinedra (2026-12-20)

**What the room scene asks of the 2D engines** (`tools/g2replay/g2stats.py` on a 240-frame capture, Soma walking
right then left, `DOS_INPUT_SCRIPT="0=FEF,120=FDF"`):
- Engine A (game screen): mode 0. BG0 is the 3D layer, BG1 a 256×256 4bpp text layer (HUD, prio 0), BG2 a 512×256
  4bpp text layer (prio 2), 121 OBJs (plain, 4bpp, 8×8 to 64×32, 2D mapping). Blend effect 1 with no first targets:
  only the semi-transparent OBJs blend (EVA 6, EVB 16).
- Engine B (status screen): two 256×256 4bpp text layers, 126 OBJs.
- In 240 frames: no change to any 2D register, BG VRAM, OBJ VRAM or palette; OAM changes in 27 frames. No windows,
  affine or bitmap BGs, mosaic, or mid-frame register changes. **The street, the buildings and the characters are
  all drawn by the 3D engine.** The 2D engines only show static HUD and status layers, which the CPU model redraws
  60 times a second (~25 ms a frame).

**The GPU path** (`port/gl2d/gpu2d_gl.c`): BG text layers are cached RGBA textures, decoded again only when their
VRAM, palette or registers change. OBJs come from a sprite atlas cache. Layers are drawn back to front by priority.
The 3D is drawn into the same framebuffer at BG0's place: `gpu3d_gl.c` composite mode clears only depth and doesn't
swap. Alpha blending and master brightness are done; the rest is listed at the top of the file.

**Replay benchmark** (`tools/g2replay`): replays the 2D capture and the 3D capture of the same run
(`scripts/wsl/g2_capture.sh`) together, as the native port will draw.
- PC (Mesa llvmpipe): engine B 99.75% of pixels within 8/255 per channel of the recomp's CPU 2D (the rest is 5-bit
  vs 6-bit colour expansion); engine A 91.3% (includes the known 3D differences). Frames match visually.
- PC timing on this thread: 2D 0.56 ms a frame on average, 3D issue 0.87 ms, geometry intake 0.40 ms.
- MiSTer: `scripts/docker/package_g2replay.sh` → `dist/dos-g2replay`, `run_g2replay.sh`. The MiSTer build is
  linked at 0x20000000 (`-no-pie -Wl,--image-base`): loaded low as a PIE, its ~30 MB of static arrays covered the
  DS's ITCM address (0x01FF8000) that NitroSDK-PC maps. The native port's host needs the same.

**MiSTer result** (core 0.5.83, 240 frames, ms per frame on our thread, `g2replay-20261220-090940.log`):

| Run | 2D | 3D render issue | 3D geometry intake | swap | whole frame avg (max) |
|---|---|---|---|---|---|
| 2D + 3D, scale 1 | **0.39** | 2.69 | 8.62 | 0.42 | **12.11** (117, first frame) |
| 2D + 3D, scale 2 | 0.38 | 2.84 | 8.58 | 0.23 | 12.03 (67) |
| 2D + 3D, every layer decoded each frame | 9.48 | 2.85 | 8.69 | 0.28 | 21.30 (64) |
| 2D only, scale 1 | 0.44 | — | — | 5.39 | 5.82 (98) |

- **The 2D risk is retired for this scene: 0.39 ms against ~25 ms (CPU model) + ~4 ms (compositing) before.** Scale 2
  costs nothing more.
- Drawing the whole frame (2D + 3D, with the geometry engine) takes 12.1 ms, under the 16.7 ms frame, leaving ~4.6 ms
  for game code (est. 0.5–2 ms) and sound (est. 1–3 ms). Tight; the margin comes from the geometry intake.
- The largest piece is now NitroSDK-PC's geometry engine model (8.6 ms). Target ≤3 ms by sending the sprite quads
  (0x02004280, ~530 per frame) straight to GL.
- Decoding a whole layer costs ~2.4 ms (decode + upload; 4 layers 9.5 ms). A room that streams new tiles into its
  maps while scrolling needs a per-tile update (`glTexSubImage2D` of only the changed 8×8 tiles), not a full decode.
  This scene never needs it.
- 2D alone: the swap waits ~5.4 ms, the driver and GPU's time for the frame on core 2. It overlaps our thread's work
  (with 3D, the swap is 0.4 ms).
- The first frame's spike (decoding every layer and sprite, ~15 ms) happens again at each room or screen change.

### Thin lines between tiles (2026-12-25, GitHub issue 1)

- **Seen:** one-pixel vertical lines at `fill` (2.5x) on HDMI, 16 DS pixels apart; a very few at 2x.
- **Causes:** the game draws mirrored tiles a quarter of a texel back; the quads' corners come out ~0.02 off the whole DS
  pixel; and Pinedra takes two samples a pixel but the texture at its middle, so a side inside a window pixel mixed two
  tiles, one of them read past its end. The DS's one sample a pixel hides the first two.
- **Fix:** quads that show their texture texel for pixel go on whole window pixels, their texture a tenth of a texel inside
  (`FitAxis`, `FitQuad` in `gpu3d_gl.c`; `Side`, `Sides` in `gpu2d_gl.c`). Turned quads and those in
  perspective are left alone.
- **The first version (2b1a2d5) left scaled quads alone too, and so opened a gap a pixel high** beside a scaled piece of the
  same sprite; OoE showed it. Their sides now go by the same rule. DoS's rooms at 2.5x, a stricter count: 232 -> 82 pixels in
  horizontal lines, vertical the same.
- **Checked:** the 410 recorded rooms with Mesa at 2.5x: pixels in such lines 109,808 -> 561 (3D models); no room further
  from the software picture at 1x, 2x or 2.5x, 110 rooms closer at 2x. Pinedra's bit-exact model, five rooms: up to 1,167
  wrong pixels a room -> 0. **Mesa doesn't show the two-sample fault:** a first version passed there and was worse on the model.
- On the MiSTer the first version held 59.2 to 60 fps over 11,100 frames of play, the 3D drawing 1.4 ms a frame on average, 2.7 at most
  (0.9 and 1.4 in the log before, of other rooms). The version with the scaled quads is not tested there yet.
- The user sees no more lines (2026-12-25).

### Purple pixels blinking in the snowy forest's trees (user's report, 2026-12-25): the game's own

- Some 50 pixels in the trees of sector 0's rooms 1, 14 and 16 change between dark blue and purple every two frames. The software
  picture has them too, and so did v1.0.1: neither the GPU path nor the fix for thin lines makes them.
- The game swaps the forest's palettes with a second set, a shade brighter, every two frames. Both sets are in the ROM (overlay 14, from
  0x022DB4A8). In the second one, colour 9 of the second row is 0x4405 (5, 0, 17); its twin is 0x4585 (5, 12, 17), and its
  neighbours differ by one step only, so it looks like a slip in the game's data.
- A real DS should blink as well, softened by its slow screen: not checked on one. Left as it is.
