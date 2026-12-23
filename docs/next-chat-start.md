# Starting a new chat: where the DoS MiSTer port stands (2026-12-22, evening)

Paste this into the new chat: "Read docs/next-chat-start.md, then docs/native-port-plan.md, and go on from there."

## The project

*Castlevania: Dawn of Sorrow* (USA, ACVE) runs natively on MiSTer FPGA (DE10-Nano). The game's own ARM code runs on
the Cortex-A9 inside NitroSDK-PC's host, as a module (`dos_module.so`), and the screens are drawn by Pinedra's GPU
(OpenGL 1.x class). The original instructions are in `docs/native-port-handoff.md`, and the full plan and history are
in `docs/native-port-plan.md`. The user plays on a **15 kHz CRT**, with HDMI also supported, and the target is 60 fps.

### House rules
- Bring your own ROM: the repo never holds the ROM or anything derived from it, such as extracted binaries or assets,
  generated or recompiled C, savestates, recordings (`*.dosf`), or SDK or compiler binaries. Logs from runs (`dos-*.log`,
  `.inputs`, `.sav`, `.frames`, `.driver`) stay untracked.
- Commit each step's work before starting the next one, and do steps in the plan's order. Push only when the user
  asks, and each request covers only that push.
- Look at anything before deleting or overwriting it.
- For a MiSTer test, give exact PowerShell `scp`/`ssh` commands (MiSTer at <mister-ip>) and how long the run takes.
  Keep reports concise.
- The Metrowerks compiler isn't available; don't fetch it.

## State now

- **Everything is committed.** Up to the commit after the texture versions (2026-12-22). Pushed up to `814f629`; the commits
  after it are local.
- **The user's package**, `dist/dos-native`, holds the texture versions (2026-12-22). Install by copying the folder to
  `/media/fat/dos-native/` and run `sh /media/fat/dos-native/run_dos.sh 1200` (20 minutes). The script also has
  `measure` and `replay dos-<time>` modes, and every run brings back `.log`, `.inputs`, `.sav` and `.frames`.
- **Screen hotkeys** (2026-12-22): L3 second screen on/off, R3 swap, L2/R2 held peek at the other screen. Select,
  L and R are the game's alone.
- **What works:** boot to the end of play tested so far (up to the second boss), sound, saves, the menus and HUD,
  integer scaling, the CRT output, and the controller. 59.9 fps on average over 70,800 frames in the last run
  (`dos-20261221-162328`).
- **Fixed in the last session:**
  - The Wizardry Lab slimes were invisible. Overlay code had its 3D port addresses redirected too early, when the
    instruction cache was invalidated before the overlay was read. It is now done at `FS_StartOverlay`'s flush, for
    ranges that are exactly an overlay in the ROM's table (`dos_is_overlay` in `port/dos_module/dos_boot.c`,
    `dos_dc_flush_range` in `port/dos_module/dos_bios.c`).
  - Five other overlay drawing functions had the same fault (one in ov0 near `0x021c5ed0`, four in ov1 near
    `0x02291c34`, `0x022942c4`, `0x022974f8`, `0x02298118`). What they draw hasn't been seen yet.
  - Earlier in the session: the drawing thread runs at Pinedra's priority (nice -10), only the texture memory a frame
    uses is copied, unchanged textures aren't hashed again, the driver's queues are fixed at 1 and 1, and the screen
    sets the game's pace.

## What to fix next, in order

**How the user wants to work (2026-12-22):** the frame drops are solved; go on with the port, and fix issues as they
show up when playing, not in rounds of small refinements. The user's play reports and run logs are the queue. Items 1–4
below are known differences to fix only when they bother in play.

The drops at the first boss and in the snowy forest are fixed (textures keep their last four contents; plan, M6, "Drops
in the snowy forest"). Confirmed on the MiSTer: replay `dos-20261222-214300` has 5–9 late frames per 1,000 at
43,000–50,000 (171–189 before), and play run `dos-20261222-215819` runs at 59.9 fps with no software fallback.

1. **Fog is drawn by the GPU path since 2026-12-23** (per vertex; plan, R4). Only the Abyss rooms 17 and 18 stay too
   bright: a translucent layer over the fogged far wall would need a fog pass after the polygons.
2. **Translucent 3D over the 2D background comes out a little too strong** (Soma's trails): the GPU path blends each
   translucent polygon onto the 2D picture, where the DS blends them within the 3D layer first (keeping the larger
   alpha) and that once over the 2D. The fix would be the 3D drawn to a texture of its own first. Barely visible: the
   user decided 2026-12-23 to leave it, off the known issues, unless a player reports it.
3. **The blinking map marker on the top screen** differs slightly in brightness.
4. **The other five overlay drawing functions** (listed under "State now"): find what draws through them, and check it
   looks right.
5. **M7, the rest of the game** (plan, "M7"): the wireless modes now back out cleanly and Enemy Set works; the
   missing 2D features look unneeded (the game asks only for text BGs). Left: what play reports, the remaining
   unnamed M1 functions as they come up, and M5's check against the recomp if ever needed. Decompiling only if really
   needed: the target is the MiSTer, not a PC build.

## How to work here

- **WSL Ubuntu with the docker container `dos-mister-build`.** `/src` is `~/dos-mister/src` (the NitroSDK-PC checkout,
  Pinedra SDK, recordings in `frames/`), and `/port` is this repo. WSL shuts down when idle, so begin each script with
  `docker start dos-mister-build >/dev/null`. From the msys Bash tool, run script files with
  `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- timeout N bash /mnt/c/.../script.sh`; inline `bash -c` loses `$` variables.
  The msys side has no Python, and WSL's Python has no numpy.
- **Test scripts:** `tools/wsl/` (see its README). Its `m4host.sh` and `m4b2.sh` build, and `pk6.sh` refreshes
  `patches/nitrosdk-pc-dos.patch` and the package.
- **The checks to run before each commit,** in parallel:
  - replay a recorded run and compare draws and sound
  - `smoke2.sh` on the package
  - `emur.sh` on the emulated Pinedra driver, which should exit cleanly
  - `gf.sh`, the GPU frames against software
- **Pinedra-only faults:** the PC checks draw with Mesa. `tools/wsl/pinedra_model.sh` renders recorded frames through
  Pinedra's own bit-exact model instead, at about 45 s a frame.
- **Game internals found:**
  - The enemy table is at `0x02078CAC`, 36 bytes per enemy: create, then update. Live entities are 0x2A0 bytes each
    from about `0x020D2730`, with the update function at +0, the draw function at +4, and the screen position at
    +0x20/+0x24.
  - The slime is enemy 15.
  - Overlay code runs in place at its DS addresses, so RAM dumps disassemble with
    `arm-linux-gnueabihf-objdump -b binary --adjust-vma=0x02000000`.
- **MiSTer facts:**
  - Binaries link `-no-pie --image-base=0x20000000`.
  - Never set `PND_WAKE_KB`.
  - MiSTer's main program polls on core 1.
  - The user's MiSTer.ini is fine for the CRT (vga_scaler=0, direct_video=0, vsync_adjust=0).

## Leftovers that can be deleted (game data, never commit)

In the container:
- `/src/frames/{ba3,ba4,sl1,look,hud,hud2,hb,hf}.dosf`
- `/src/{fo,fn}.dosf`, `/src/{in.txt,rec.sums,console.bin}`
- `/src/dos_module_t.so`, `/src/dos_module.keep`
- `/src/nsp-armhf.{old,r2,r3}`
- `/tmp/{r-*,ab-*,em-*}`

In WSL:
- `~/dos-mister/blink/`, `~/dos-mister/{gf,gfh,gfv,gfo,gpuframe-head,gpuframe-old,gpuframe-new}`
- `~/dos-mister/pmodel/cap*`, which hold the captured texture memory
