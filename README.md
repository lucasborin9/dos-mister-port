# Dawn of Sorrow for MiSTer (native ARM)

A private work-in-progress port of *Castlevania: Dawn of Sorrow* to the MiSTer DE10-Nano's ARM CPU, with the Pinedra GPU for graphics. You need your own USA ROM dump (`ACVE`). No game data is included, and nothing derived from the ROM is ever committed.

**Status (2026-12-20):** the first route ran the existing static recompilation on the MiSTer. It plays, but only at about 174 ms per frame (under 6 fps), and it can't get close to 60 fps. The project is moving to a **fully native port**: decompiled game code plus native replacements for the DS hardware. Start with [docs/native-port-handoff.md](docs/native-port-handoff.md), which includes the feasibility study.

- `docs/`: handoff, feasibility results and phase notes.
- `port/`: our native code: the Pinedra 3D renderer (`gl3d`), the MiSTer presenter, audio and input (`mister`), and native game functions (`native`).
- `patches/`: the touch-removal IPS (always on) and our patches to `ndsrecomp` and NitroSDK-PC.
- `decomp/config/`: the dsd decompilation config (addresses and names only).
- `scripts/`, `tools/`, `mister/`: WSL/Docker build scripts, profiling tools and MiSTer test scripts.

## Credits
- *No Required Touch Screen* patch (`dos_no_required_touch_screen_v1.1.ips`) by LagoLunatic, romhacking.net hack #3408.
- Recomp by Neguchads, recompiler by RetroPortingToolKit (`ndsrecomp`, `recomp-ui`).
- NitroSDK-PC; Pinedra GPU by catallo; ds-decomp (dsd) by AetiasHax.
- MiSTer native approach based on kimchiman52/3s-mister-arm and gibletto's Pinedra ports.
