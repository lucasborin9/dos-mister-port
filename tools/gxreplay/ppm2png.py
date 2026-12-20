#!/usr/bin/env python3
"""PPM (P6) -> PNG, plus an optional side-by-side with a difference map.
usage: ppm2png.py out.png a.ppm [b.ppm]   (with b: a | b | diff, scaled 2x)"""
import struct, sys, zlib

def read_ppm(path):
    data = open(path, "rb").read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]

def write_png(path, w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(png)

out = sys.argv[1]
w, h, a = read_ppm(sys.argv[2])
if len(sys.argv) < 4:
    write_png(out, w, h, a); sys.exit(0)
_, _, b = read_ppm(sys.argv[3])
diff = bytearray(len(a))
for i in range(0, len(a), 3):
    d = max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2]))
    diff[i] = min(255, d * 4); diff[i + 1] = 0; diff[i + 2] = 0
S = 2
W, H = w * 3 * S + 2 * 4, h * S
img = bytearray(W * H * 3)
for y in range(H):
    for x in range(W):
        panel, px = divmod(x, w * S + 4)
        if px >= w * S:
            img[(y * W + x) * 3:(y * W + x) * 3 + 3] = b"\x40\x40\x40"; continue
        src = (a, b, diff)[panel]
        i = ((y // S) * w + px // S) * 3
        img[(y * W + x) * 3:(y * W + x) * 3 + 3] = src[i:i + 3]
write_png(out, W, H, bytes(img))
