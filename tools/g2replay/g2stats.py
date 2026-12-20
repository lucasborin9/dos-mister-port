#!/usr/bin/env python3
"""Summarise a DOS_G2_CAPTURE file (see the recomp's gpu2d.cpp hook): which 2D
features a scene uses, what changes per scanline, OBJ counts and how much video
memory changes per frame. Prints statistics only (no game data).

    python3 -I tools/g2replay/g2stats.py <capture.dosg2>
"""
import struct
import sys
from collections import Counter, defaultdict

REGION = ["BG_A", "BG_B", "OBJ_A", "OBJ_B", "BGEXT_A", "BGEXT_B", "OBJEXT_A", "OBJEXT_B", "PAL", "OAM"]
SIZES = [0x80000, 0x20000, 0x40000, 0x20000, 0x8000, 0x8000, 0x2000, 0x2000, 0x800, 0x800]
CHUNK = 1024
REGS_FMT = "<I4H4H4H2h2h2h2h2i2i12s4sHHBHI"
REGS_SIZE = struct.calcsize(REGS_FMT)
FIELDS = ["dispcnt", "bgcnt", "bgx", "bgy", "affine", "ref", "win", "mosaic", "bldcnt", "bldalpha",
          "evy", "master_bright", "capture"]


def unpack_regs(b):
    v = struct.unpack(REGS_FMT, b)
    return {
        "dispcnt": v[0], "bgcnt": v[1:5], "bgx": v[5:9], "bgy": v[9:13],
        "affine": v[13:21], "ref": v[21:25], "win": v[25], "mosaic": v[26],
        "bldcnt": v[27], "bldalpha": v[28], "evy": v[29], "master_bright": v[30], "capture": v[31],
    }


def read(path):
    with open(path, "rb") as f:
        data = f.read()
    assert data[:8] == b"DOSG2\0\0\0", "not a DOSG2 capture"
    pos = 8
    frames = []
    cur = None
    while pos < len(data):
        tag = data[pos]; pos += 1
        if tag == 1:
            n, powcnt = struct.unpack_from("<IH", data, pos); pos += 6
            cur = {"n": n, "powcnt": powcnt, "chunks": [], "mid": [], "regs": [], "ref": None}
            frames.append(cur)
        elif tag in (2, 5):
            r, off = struct.unpack_from("<BI", data, pos); pos += 5
            cur["chunks" if tag == 2 else "mid"].append((r, off, data[pos:pos + CHUNK])); pos += CHUNK
        elif tag == 3:
            e, line = struct.unpack_from("<BH", data, pos); pos += 3
            cur["regs"].append((e, line, unpack_regs(data[pos:pos + REGS_SIZE]))); pos += REGS_SIZE
        elif tag == 4:
            pos += 2 * 256 * 192 * 4
        else:
            raise ValueError(f"bad tag {tag} at {pos - 1}")
    return frames


def bg_desc(dispcnt, bgcnt, bg, engine):
    mode = dispcnt & 7
    if bg == 0 and engine == 0 and dispcnt & 8:
        return "3D"
    kinds = {0: "TTTT", 1: "TTTA", 2: "TTAA", 3: "TTTE", 4: "TTAE", 5: "TTEE", 6: "3-L-"}
    k = kinds.get(mode, "????")[bg]
    if k == "T":
        size = ["256x256", "512x256", "256x512", "512x512"][bgcnt >> 14]
        return f"text {size} {'8bpp' if bgcnt & 0x80 else '4bpp'}{' extpal' if (bgcnt & 0x80) and (dispcnt >> 30) & 1 else ''}"
    if k == "A":
        return f"affine {128 << (bgcnt >> 14)}"
    if k == "E":
        if not bgcnt & 0x80:
            return f"ext-affine 16bit-map {128 << (bgcnt >> 14)}"
        return f"ext-bitmap {'direct' if bgcnt & 4 else '8bpp'} size{bgcnt >> 14}"
    if k == "L":
        return "large bitmap"
    return k


def main():
    frames = read(sys.argv[1])
    print(f"frames: {len(frames)}, frames with mid-frame palette/OAM changes: {sum(1 for f in frames if f['mid'])}")
    # Track register state per engine through the capture
    state = [None, None]
    layer_use = [Counter(), Counter()]
    disp = [Counter(), Counter()]
    eff = [Counter(), Counter()]
    midframe_fields = [Counter(), Counter()]
    midframe_frames = [0, 0]
    lines_changed = [Counter(), Counter()]
    obj_counts = [[], []]
    obj_kinds = [Counter(), Counter()]
    vram_kb = defaultdict(list)
    midpal = 0
    oam = bytearray(0x800)
    first = True
    for fr in frames:
        regs_by_line = defaultdict(dict)
        for e, line, r in fr["regs"]:
            regs_by_line[line][e] = r
        # Changes at line 0 are the frame's state; later ones are mid-frame
        changed_mid = [set(), set()]
        nlines = [0, 0]
        # Registers are recorded only when they change: the state at line 0 is
        # whatever was last recorded, updated by this frame's line-0 records
        for e, r in regs_by_line.get(0, {}).items():
            state[e] = r
        for e in (0, 1):
            if state[e] is None:
                continue
            s = state[e]
            d = s["dispcnt"]
            disp[e][f"mode{d & 7} dispmode{(d >> 16) & 3} obj{'on' if d & 0x1000 else 'off'} "
                    f"win{(d >> 13) & 7:03b} 1Dobj{(d >> 4) & 1}"] += 1
            for bg in range(4):
                if d & (0x100 << bg):
                    layer_use[e][f"BG{bg} {bg_desc(d, s['bgcnt'][bg], bg, e)} prio{s['bgcnt'][bg] & 3}"] += 1
            eff[e][f"bld effect{(s['bldcnt'] >> 6) & 3} 1st{s['bldcnt'] & 0x3f:06b} 2nd{(s['bldcnt'] >> 8) & 0x3f:06b}"
                   f" eva{s['bldalpha'] & 31}/evb{(s['bldalpha'] >> 8) & 31}"
                   f" mb{(s['master_bright'] >> 14) & 3}/{s['master_bright'] & 31}"] += 1
        for line in sorted(regs_by_line):
            if line == 0:
                continue
            for e, r in regs_by_line[line].items():
                if state[e] is not None:
                    changed_mid[e] |= {k for k in FIELDS if r[k] != state[e][k]}
                    nlines[e] += 1
                state[e] = r
        for e in (0, 1):
            if changed_mid[e]:
                midframe_frames[e] += 1
                for k in changed_mid[e]:
                    midframe_fields[e][k] += 1
                lines_changed[e][nlines[e]] += 1
        # Video memory changes (the first frame carries everything)
        per = Counter()
        for r, off, b in fr["chunks"]:
            if r == 9:
                oam[off:off + CHUNK] = b
            if not first:
                per[REGION[r]] += 1
        if not first:
            for name in REGION:
                vram_kb[name].append(per[name])
        first = False
        # Active OBJs per engine
        for e in (0, 1):
            n = 0
            for i in range(128):
                a0, a1, a2 = struct.unpack_from("<HHH", oam, e * 0x400 + i * 8)
                if (a0 >> 8) & 3 == 2:  # disabled
                    continue
                n += 1
                aff = (a0 >> 8) & 1
                mode = ["normal", "semi", "window", "bitmap"][(a0 >> 10) & 3]
                shape = (a0 >> 14) & 3
                size = (a1 >> 14) & 3
                dims = [[(8, 8), (16, 16), (32, 32), (64, 64)], [(16, 8), (32, 8), (32, 16), (64, 32)],
                        [(8, 16), (8, 32), (16, 32), (32, 64)], [(0, 0)] * 4][shape][size]
                obj_kinds[e][f"{mode} {'affine' if aff else 'plain'} {'8bpp' if a0 & 0x2000 else '4bpp'} {dims[0]}x{dims[1]}"] += 1
            obj_counts[e].append(n)

    for e in (0, 1):
        print(f"\n=== engine {'AB'[e]}")
        print("display (frames):"); [print(f"  {v:4d}  {k}") for k, v in disp[e].most_common()]
        print("layers enabled (frames):"); [print(f"  {v:4d}  {k}") for k, v in layer_use[e].most_common()]
        print("effects (frames):"); [print(f"  {v:4d}  {k}") for k, v in eff[e].most_common(8)]
        print(f"frames with mid-frame register changes: {midframe_frames[e]}")
        print("  fields:", dict(midframe_fields[e]))
        print("  lines with a change per frame:", dict(sorted(lines_changed[e].items())))
        c = obj_counts[e]
        print(f"active OBJs per frame: min {min(c)} avg {sum(c) / len(c):.1f} max {max(c)}")
        print("OBJ kinds (OBJ-frames):"); [print(f"  {v:5d}  {k}") for k, v in obj_kinds[e].most_common(12)]
    print("\n=== video memory changed per frame (1 KiB chunks; frames after the first)")
    for name in REGION:
        v = vram_kb[name]
        if v:
            print(f"  {name:9s} avg {sum(v) / len(v):6.1f} KiB  max {max(v):4d}  frames with change {sum(1 for x in v if x)}/{len(v)}")


if __name__ == "__main__":
    main()
