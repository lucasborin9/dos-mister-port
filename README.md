# Dawn of Sorrow for MiSTer FPGA (native ARM)

A work-in-progress port of *Castlevania: Dawn of Sorrow* (USA) to the MiSTer DE10-Nano. The game's own ARM code runs
natively on the MiSTer's Cortex-A9 inside a host that stands in for the DS's hardware and system code (NitroSDK-PC),
and the Pinedra GPU core draws both screens. It plays at 60 fps on HDMI and on a 15 kHz CRT.

You need your own USA ROM dump (game code `ACVE`). No game data is included, and nothing derived from the ROM is
ever committed.

**Status (2026-12-26, 1.0.2):** the whole game is playable; the remaining work is fixing what players find.

## Installing and playing

1. Download `dos-mister-port-<version>.zip` from the
   [releases](https://github.com/lucasborin9/dos-mister-port/releases) and unzip it at the top of the MiSTer's SD
   card (`/media/fat`): it holds `dos-native/` and `Scripts/dos_setup.sh`. To build it yourself instead, see
   "Building" below.
2. Put your ROM in `/media/fat/dos-native/` or `/media/fat/games/NDS/`, under any name.
3. In MiSTer's menu, open **Scripts** and run **dos_setup**. It asks nothing. It:
   - finds your ROM, checks that it's the USA release (by its SHA-1), and copies it into `dos-native` under the name
     the game uses;
   - puts **CV Dawn of Sorrow** in the menu, under *Other*, and starts the launcher that plays it (now and at every
     boot).
4. Start **Other > CV Dawn of Sorrow**. The first time, map the controller for it (A to R3). To use the right stick,
   also map **Stick 2** in the MiSTer main menu's *Define joystick buttons*: the core's own mapping screen doesn't
   ask for sticks. Load another core from the OSD to quit; your save is the `.sav` file next to the ROM.

The display is chosen while playing (see Controls) and remembered. The few other settings are in `settings.txt`
(see Settings). Running **dos_setup** again does no harm; `dos_setup.sh --off` (over ssh) takes the game out of the
menu and the launcher out of the boot.

A game started from the menu leaves no files but your save. To report a problem, record a session: start the game with
`sh /media/fat/dos-native/run_dos.sh log` over ssh, or put `KEEP_LOGS=1` in `settings.txt` to record every session. Each
recorded session leaves its log, its buttons (`.inputs`) and the save as it was at the start (`.sav`) in
`dos-native/logs/` (the last ten). Those three files let the run be replayed on a PC, so they make a complete bug report.

## Controls

The DS buttons are where you mapped them. The extra buttons a DS doesn't have control the screens:

| Button | Does |
| --- | --- |
| L3 | Shows or hides the small screen |
| R3 | Swaps which screen is big |
| L2 or R2 held | Shows the other screen in the big screen's place until you let go |
| Right stick right / left | Next or previous border, then no border (integer 2×) |
| Right stick up / down | Full screen, or back to integer as it was, with its border |

Select, L and R belong to the game only. The last display style you chose is remembered for the next start
(`config/dos-border.txt`; delete it to go back to `settings.txt`, see Settings). `DOS_HOTKEYS=0` gives L2, R2, L3,
R3 and the right stick back to the game.

## What's new compared to the DS

- **Two screens on one:** picture-in-picture or stacked/side layouts, with screen swap and peek on buttons the DS
  doesn't have.
- **Display styles:** integer 2×, full screen, and integer with a border, switched in play with the right stick.
- **No touch screen needed:** the *No Required Touch Screen* patch is always on. With Balore's soul, **every attack
  breaks ice blocks**: the weapon (as with the patch), and also soul attacks, familiars and the slide.
- **Wireless menus** don't freeze: Soul Trade and VS Mode behave like a DS with nobody nearby, and B backs out.

## Fixes and improvements made along the way

- **Speed:** 60 fps in the heavy rooms (the snowy forest and the first boss), by keeping several versions of each
  texture on the GPU instead of re-uploading them when the game switches palettes.
- **Fog** in the Lost Village drawn as on the DS (the Abyss only partly; see below).
- **Library:** cut-off words in the topic list fixed (video memory mirrors as on a DS).
- **Opening video sound:** no longer clipping (12 dB lower) and no longer crackling (the video's sound buffer is now
  filled before it plays).
- **Timers and alarms** fixed where they could fire with the wrong timing.
- **Buttons stuck from the start** (1.0.1): a button held while the game started could stay down for the whole run.
- **Thin lines between tiles** (1.0.1): one-pixel lines showed in the picture, most of all when it fills the screen on HDMI.
- **New rooms:** their textures are prepared faster, which should shorten the hitch at some doors (not yet measured on a
  MiSTer).
- A test mode (`DOS_TEST_ROOM`, `DOS_UNLOCK_ALL`) used to visit all 410 rooms, the menus and every title-screen mode.

## Known issues

- In the Abyss, the far walls' fog is only partly drawn, so their lower part stays too bright.
- The blinking marker on the map is slightly brighter or darker than on a DS.
- Wireless play has nobody to connect to.
- Heavy rooms (the snowy forest, the first boss) can still drop a frame now and then: the game itself uses 13–15 ms
  of the 16.7 ms frame there.
- The Menace fight and Julius mode's last room weren't reached in testing.

## Settings

Lines of `NAME=value` in `/media/fat/dos-native/settings.txt` apply at every start; without the file, the defaults
below apply. For `run_dos.sh` a value can also be set before the command, for example
`DOS_SCALE=border sh /media/fat/dos-native/run_dos.sh 1200`; it wins over the file. `DOS_SCALE` is only the first
start's display: after that, the one chosen with the right stick is used.

| Setting | Values |
| --- | --- |
| `DOS_SCREENS` | `pip` (default: the game's screen big, the other small in a corner), `stacked`, `side`, `top`, `bottom` |
| `DOS_PIP_CORNER` | the small screen's corner: `tr` (default), `tl`, `br`, `bl` |
| `DOS_PIP_MAIN` | which screen starts big: `bottom` or `top` |
| `DOS_PIP_SIZE` | the small screen's width in percent (full screen only) |
| `DOS_SCALE` | `int` (default: 2×, every pixel the same size), `fill` (the whole picture, 2.5×), `border` (2× with the first border) |
| `DOS_BORDER` | a border PNG or a folder of them (default `borders/`) |
| `PND_240P=1` | 240 lines without interlace, for a 15 kHz CRT |
| `KEEP_LOGS=1` | every session started from the menu leaves its files in `logs/` (default: none) |
| `DOS_ICE_ANY_ATTACK=0` | only the weapon breaks ice blocks, as with the patch alone |
| `DOS_GPU=0` | draws on the CPU (slower; for comparing) |

For "full screen" stretched to a 16:9 TV, use the core's OSD: Video → Aspect ratio → Full screen.

**Borders:** every PNG in `borders/` is a border, taken in name order (up to 8). Each is 640 × 480, with a
transparent window at x 64–575, y 48–431 where the game shows. Five come with the package: characters, sky with the
logo, sky, characters on both sides, and a DS Lite.

## Testing over ssh

`run_dos.sh` loads the core itself and plays without the menu, for a set time:

| Command | What it does |
| --- | --- |
| `sh /media/fat/dos-native/run_dos.sh [seconds]` | Plays (default 180 seconds). |
| `run_dos.sh log` | Starts the game as the menu does, with no time limit, and keeps this session's files in `logs/`. |
| `run_dos.sh measure` | Plays by itself from a new game to the first fight (about 3.5 minutes) and measures where the time goes. Leave the controller alone; your save isn't touched. |
| `run_dos.sh replay dos-<time> [from] [to]` | Plays one of your runs again (next to the script or in `logs/`) from its `.inputs` and `.sav`, up to frame `to` (default 15000), and measures from frame `from` on (default 6500). |

These runs write `dos-<time>.log`, `.inputs`, `.sav` and `.frames` (frame times) next to the script.

## Building

In WSL with Docker: `bash scripts/docker/package_dos_native.sh` builds `dist/dos-native` and `dist/Scripts/dos_setup.sh`
(it needs the NitroSDK-PC checkout with `patches/nitrosdk-pc-dos.patch`, the ntrtwl NitroSDK headers and the Pinedra SDK,
see `docs/native-port-plan.md`), and `bash tools/make_release.sh` zips them. To copy a build to the MiSTer:
```
scp -r dist/dos-native root@<mister-ip>:/media/fat/
scp dist/Scripts/dos_setup.sh root@<mister-ip>:/media/fat/Scripts/
```

## Repository

- `docs/`: the plan (`native-port-plan.md`), notes and handoff.
- `port/`: our native code: the Pinedra 2D and 3D renderers (`gl2d`, `gl3d`), the MiSTer presenter, sound and input
  (`mister`), and the host-side hooks (`nsp_mister`).
- `patches/`: the touch-removal IPS (always on) and our patches to NitroSDK-PC and `ndsrecomp`.
- `mister/native/`: the setup script, the start scripts (`play.sh` from the menu, `run_dos.sh` for tests) and the
  borders.
- `decomp/config/`: the dsd decompilation config (addresses and names only).
- `scripts/`, `tools/`: WSL/Docker build scripts, packaging, profiling and test tools.

## Credits

- *No Required Touch Screen* patch (`dos_no_required_touch_screen_v1.1.ips`) by LagoLunatic, romhacking.net hack #3408.
- NitroSDK-PC; Pinedra GPU by catallo; ds-decomp (dsd) by AetiasHax.
- Recomp by Neguchads, recompiler by RetroPortingToolKit (`ndsrecomp`, `recomp-ui`), the first route this project
  took.
- MiSTer native approach based on kimchiman52/3s-mister-arm and gibletto's Pinedra ports.
