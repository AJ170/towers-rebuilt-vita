"""Reference implementation of the Xbox ripple water (water kind 2), as decoded in
docs/formats.md ("Xbox procedural water"): 128 x 128 maps, red = velocity, blue = height
(0.5 = still), three passes per frame, 8-bit results like the GPU's render targets.

    python -I tools/formats/ripple.py [-o DIR] [--frames N] [--size N]

Writes DIR/ripple_<frame>.png (the normal map the water is drawn with) for a few frames
after one drop in the middle, and prints the wave's strength over time. Plain Python
(slow for 128 x 128: use --size 64 for a quick look).
"""
import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

TAP = 0.85                 # diagonal tap distance in texels (0x18d74c)
K_REST = 43 / 255          # 0x2b: pull back to 0.5
K_V = 26 / 255             # 0x1a: velocity / height coupling
DAMP = 125 / 255           # 0x7d (x 2 = 0.98)


def q(x):
    """Store into an 8-bit render target."""
    return min(255, max(0, int(x * 255 + 0.5))) / 255


def cl(x):
    """Register-combiner range (-1 .. 1)."""
    return min(1.0, max(-1.0, x))


class Ripple:
    def __init__(self, n=128):
        self.n = n
        self.h = [[128 / 255] * n for _ in range(n)]
        self.v = [[128 / 255] * n for _ in range(n)]

    def sample(self, m, x, y):
        """Bilinear sample with wrap (texture address mode wrap)."""
        n = self.n
        x0, y0 = math.floor(x), math.floor(y)
        fx, fy = x - x0, y - y0
        a = m[y0 % n][x0 % n]
        b = m[y0 % n][(x0 + 1) % n]
        c = m[(y0 + 1) % n][x0 % n]
        d = m[(y0 + 1) % n][(x0 + 1) % n]
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

    def drop(self, cx, cy, strength=0.26):
        """0x4a570: the 16 x 16 drop texture (two cones) drawn as a quad of 16 / strength
        texels, added (blend ONE, ONE) to the velocity (red), wrapping at the edges."""
        size = 16 / strength
        r = int(size / 2) + 1
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                tx, ty = dx / size * 16 + 8, dy / size * 16 + 8   # drop texture texel
                d2 = (tx - 8) ** 2 + (ty - 8) ** 2
                add = 0
                if d2 <= 64:
                    add += int((1 - d2 / 64) * 25.6)
                if d2 <= 16:
                    add += int((1 - d2 / 16) * 25.6)
                if add:
                    y, x = (cy + dy) % self.n, (cx + dx) % self.n
                    self.v[y][x] = q(self.v[y][x] + add / 255)

    def step(self):
        n, h, v = self.n, self.h, self.v
        nh = [[0.0] * n for _ in range(n)]
        nv = [[0.0] * n for _ in range(n)]
        for y in range(n):
            for x in range(n):
                h0 = h[y][x]
                d = [self.sample(h, x + sx * TAP, y + sy * TAP) for sx, sy in
                     ((-1, -1), (-1, 1), (1, -1), (1, 1))]
                # pass 1 (pixel shader 0xa) -> scratch, 8-bit
                s = q(cl(0.5 + 0.5 * cl((d[0] - h0) + (d[1] - h0) + (d[2] - h0) + K_REST * (0.5 - h0))))
                # pass 2 (pixel shader 0xb)
                lap = cl((d[3] - h0) + (2 * s - 1))
                vv = q(cl(v[y][x] + K_V * lap))
                nv[y][x] = vv
                nh[y][x] = q(cl(DAMP * (2 * cl(h0 + K_V * (2 * vv - 1)) - 1) + DAMP))
        self.h, self.v = nh, nv

    def normal_map(self):
        """Pass 3 (pixel shader 0xc): red = 0.5 + (h_left - h_right), green = 0.5 +
        (h_down - h_up), blue = 1."""
        n, h = self.n, self.h
        px = bytearray()
        for y in range(n):
            for x in range(n):
                r = q(cl(0.5 + h[y][(x - 1) % n] - h[y][(x + 1) % n]))
                g = q(cl(0.5 + h[(y - 1) % n][x] - h[(y + 1) % n][x]))
                px += bytes((int(r * 255), int(g * 255), 255, 255))
        return bytes(px)

    def spread(self):
        """Wave strength: standard deviation of the height."""
        vals = [c for row in self.h for c in row]
        m = sum(vals) / len(vals)
        return math.sqrt(sum((c - m) ** 2 for c in vals) / len(vals)) * 255


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-o", default="out/ripple")
    ap.add_argument("--frames", type=int, default=120)
    ap.add_argument("--size", type=int, default=64)
    a = ap.parse_args()
    os.makedirs(a.o, exist_ok=True)
    w = Ripple(a.size)
    for _ in range(150):           # settle to the still level first
        w.step()
    w.drop(a.size // 2, a.size // 2)
    for f in range(a.frames + 1):
        if f in (0, 5, 10, 20, 40, 80, 120) or f == a.frames:
            bfutil.write_png(os.path.join(a.o, "ripple_%03d.png" % f), a.size, a.size, w.normal_map())
            print("frame %3d  wave strength %.2f (of 255)" % (f, w.spread()))
        w.step()


if __name__ == "__main__":
    main()
