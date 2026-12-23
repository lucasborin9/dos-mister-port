# Starting a new chat: where the DoS MiSTer port stands (2026-12-23)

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
  The user runs them from the project folder: no destination on fetches. Keep reports concise.
- The Metrowerks compiler isn't available; don't fetch it.

## State now

- **Everything is committed and pushed** up to the README commit (2026-12-23), except the R5 setup script, which is
  in progress and uncommitted: `mister/native/settings.sh` (reads `settings.txt` for `run_dos.sh` and the coming
  `play.sh`) and `run_dos.sh` changed to source it. The package script doesn't copy `settings.sh` yet, so package
  only with `run_dos.sh` as committed (`git stash` or set the change aside) until R5 is done.
- **The user's package**, `dist/dos-native`, holds everything up to the ice blocks. Install by copying the folder to
  `/media/fat/dos-native/` and run `sh /media/fat/dos-native/run_dos.sh 1200`. `README.md` lists the commands,
  controls and settings.
- **Confirmed by the user on the MiSTer (2026-12-23):** the screen hotkeys, the five borders with the right stick
  (left/right border, up/down full screen or integer; the right stick has to be mapped as Stick 2 in the MiSTer main
  menu's Define joystick buttons), the opening video's sound, and the ice blocks.
- **Done 2026-12-23:**
  - R1 and R2 (the patched functions and the emulated hardware against SDK 2.0 and the DS), R4 (all 410 rooms, the
    menus and the title modes through `DOS_TEST_ROOM`/`DOS_UNLOCK_ALL`), fog on the GPU path.
  - Display: `DOS_SCALE=int|fill|border`, borders from `borders/` drawn over the game, the choice remembered in
    `config/dos-border.txt`.
  - Opening video: its channels 12 dB lower (the game sets them at full volume) and a stream's alarms two periods
    early (`AlarmLead` in the host's `sdk/nitro/arm7/snd.c`): DoS fills the block the channel is starting, so late
    alarms played old samples, a crackle.
  - Ice blocks: with Balore's soul every damaging hitbox of the player's side breaks them (`port/nsp_mister/ice_blocks.c`,
    `DOS_ICE_ANY_ATTACK=0` to turn off).

## What to fix next, in order

**Next: R5's setup script** (plan, R5): `play.sh` (the ROM check, `settings.sh`, logs kept for bug reports, exit
status passed on so 75 means another core was loaded), `launcher.txt` and the Pinedra SDK's `standalone/launcher.sh`
in the package, and `dos_setup.sh` for `/media/fat/Scripts` (find and check the ROM by SHA-1
47530ff87e608f88105a314fdf36dc385f8dec94, add the boot line and the MGL shortcut as the SDK's `setup.sh` does, then a
settings menu writing `settings.txt`; running it again changes the settings; `--off` undoes it).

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
  - Game objects: 672 bytes each from `*0x0208AC20 + 0x9C10`; byte 0xA4 is the side (1 Soma, 2 and 3 his weapon,
    4 and 5 souls' attacks, 7 enemies). An object's hitboxes are entry N of the table at `0x0210AF18` (20 bytes, two
    of 10: type, then x1 y1 x2 y2), N its place among the objects; type bit 0 deals damage. `0x021D5210` (overlay 0)
    breaks the blocks in a rectangle of tiles. Balore's soul is bit 0 of the halfword at `*0x0208AC20 + 0x36C3E`.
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
- `~/dos-mister/src/ice/` (game code extracted from the ROM, and hitbox dumps), `~/dos-mister/{au,au2,ch12,ch12b}.raw`,
  `~/dos-mister/{*.keep,*.keep2,ring.txt,tempsnd.txt}`, `/src/frames/{au,icen,icef}.dosf`
- `~/dos-mister/blink/`, `~/dos-mister/{gf,gfh,gfv,gfo,gpuframe-head,gpuframe-old,gpuframe-new}`
- `~/dos-mister/pmodel/cap*`, which hold the captured texture memory
