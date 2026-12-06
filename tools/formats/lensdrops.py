"""Reference implementation of the game's water drops on the camera lens (PS2 ClLenseWater),
rendered over a picture - for checking a port against.

    python -I tools/formats/lensdrops.py <in.png> <out_prefix> [--rate 60] [--seconds 1.5]
        [--frames 4] [--forward-z 0]

in.png: any 8-bit RGBA PNG written by these tools (e.g. a video frame or texture); it is
treated as the 640 x 448 screen. Writes <out_prefix>_<n>.png at evenly spaced times.

The effect (initialize 0x289440, draw 0x288520, renderAllDrops 0x2888b0, setRate 0x288880,
__sinit 0x37ee90):
  * a 32 x 32 'circle' texture: inside radius 1, rgb = 5 x (0.5 - 0.5 sin(2 pi r + pi/2)),
    alpha 0x80 (1.0); outside transparent.
  * each frame the screen (640 x 448) is copied into a 128 x 128 off-screen picture, its
    alpha cleared, and every live drop is drawn into it as a circle sprite (alpha only
    matters); the off-screen picture is then drawn over the whole screen with alpha
    blending: where a drop is, a blurred (low-resolution) copy of the scene shows.
  * spawning (rate r > 0; setRate(r, lifetime, xy scale) is called by ClWind with r = wind
    strength x 60, lifetime 0.6): one drop every lifetime / r seconds, at most 100 alive;
    random numbers x = x * 0x19FB4787 + 0x37ED14FF (32-bit), seed 0x12345678: three steps
    per drop: x position = (n1 mod 640) x 128/640, y = (n2 mod 448) x 128/448, size =
    (n3 & 15) + 8 pixels (of the 128 x 128 picture).
  * a drop of age a (t = a / lifetime) is a quad: alpha (1 - t^2) x 128, size
    s = int((0.5 + 0.5 t^2) x size0), width s x aspect x k, height s,
    k = 1 + t x (xy scale - 1) x (1 - forward z) (the drip stretch; xy scale 8, forward z
    = the camera's forward vector z clamped >= 0), placed at (x - s/2, y - w/2 + (k - 1) s/2);
    every 1/65 s one drop jitters by -1..1 pixel; it dies after the lifetime.
"""
import argparse
import math
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

OFF = 128
SCREEN_W, SCREEN_H = 640, 448
CIRCLE = 32
MAX_DROPS = 100
ASPECT = 640 / 448     # scAspectRatio 0x381680: the stored constant 1.4285714 (PS2 screen shape)


def read_png(path):
    d = open(path, "rb").read()
    w, h = struct.unpack(">II", d[16:24])
    i, idat = 8, b""
    while i < len(d):
        n = struct.unpack(">I", d[i:i + 4])[0]
        if d[i + 4:i + 8] == b"IDAT":
            idat += d[i + 8:i + 8 + n]
        i += 12 + n
    r = zlib.decompress(idat)
    s = w * 4
    return w, h, b"".join(r[y * (s + 1) + 1:(y + 1) * (s + 1)] for y in range(h))


def circle():
    out = []
    for y in range(CIRCLE):
        for x in range(CIRCLE):
            fy = (y * 2 + 1) / (CIRCLE - 1) - 1
            fx = (x * 2 + 1) / (CIRCLE - 1) - 1
            r = math.hypot(fx, fy)
            out.append(1.0 if r < 1 else 0.0)
    return out


class Lens:
    def __init__(self, rate, lifetime=0.6, xy_scale=8.0, forward_z=0.0):
        self.rate, self.life, self.xy, self.fz = rate, lifetime, xy_scale, max(0.0, forward_z)
        self.rng = 0x12345678
        self.jit = 0x12345678
        self.drops = []          # [x, y, size0, age]
        self.t = self.last = self.shake = 0.0

    def _next(self, attr):
        v = (getattr(self, attr) * 0x19FB4787 + 0x37ED14FF) & 0xFFFFFFFF
        setattr(self, attr, v)
        return v - (1 << 32) if v & 0x80000000 else v

    def tick(self, dt):
        self.t += dt
        if self.rate > 0:
            step = self.life / self.rate
            while step <= self.t - self.last:
                n1, n2, n3 = self._next("rng"), self._next("rng"), self._next("rng")
                if len(self.drops) < MAX_DROPS - 1:
                    self.drops.append([int(OFF / SCREEN_W * math.fmod(n1, SCREEN_W)),
                                       int(OFF / SCREEN_H * math.fmod(n2, SCREEN_H)),
                                       (n3 & 15) + 8, 0.0])
                self.last += step
        for d in self.drops:
            d[3] += dt
        self.drops = [d for d in self.drops if d[3] <= self.life]
        self.shake += dt

    def mask(self):
        """Alpha of the off-screen picture (128 x 128, 0..1)."""
        a = [0.0] * (OFF * OFF)
        circ = circle()
        for x0, y0, s0, age in self.drops:
            t = age / self.life
            alpha = 1 - t * t
            s = int((0.5 * t * t + 0.5) * s0)
            k = t * (self.xy - 1) * (1 - self.fz) + 1
            wq = s * ASPECT * k
            ox, oy = -s / 2, -wq / 2 + (k - 1) * s / 2
            if self.shake > 1 / 65.0:
                self.shake = 0.0
                ox += math.fmod(self._next("jit"), 3)
                oy += math.fmod(self._next("jit"), 3)
            px0, py0 = int(x0 + ox), int(y0 + oy)
            # the quad spans s across and wq down (the GS sprite's second corner is
            # (x + s, y + wq)); the circle texture is stretched over it
            for yy in range(max(0, py0), min(OFF, py0 + int(wq))):
                for xx in range(max(0, px0), min(OFF, px0 + s)):
                    cu = int((xx - px0) / max(1, s) * CIRCLE)
                    cv = int((yy - py0) / max(1, wq) * CIRCLE)
                    if circ[min(cv, CIRCLE - 1) * CIRCLE + min(cu, CIRCLE - 1)]:
                        o = yy * OFF + xx
                        a[o] = max(a[o], alpha)
        return a


def composite(img, w, h, a):
    """Screen = mix(screen, blurred 128x128 copy, drop alpha) (as the game draws it)."""
    small = []
    for y in range(OFF):
        for x in range(OFF):
            sx, sy = int(x * w / OFF), int(y * h / OFF)
            o = 4 * (sy * w + sx)
            small.append(img[o:o + 3])
    out = bytearray(img)

    def bil(buf, fx, fy, get):
        x0, y0 = int(fx), int(fy)
        x1, y1 = min(x0 + 1, OFF - 1), min(y0 + 1, OFF - 1)
        tx, ty = fx - x0, fy - y0
        return (get(buf, x0, y0) * (1 - tx) + get(buf, x1, y0) * tx) * (1 - ty) + \
               (get(buf, x0, y1) * (1 - tx) + get(buf, x1, y1) * tx) * ty

    for y in range(h):
        fy = min(max(y * OFF / h - 0.5, 0.0), OFF - 1.0)
        for x in range(w):
            fx = min(max(x * OFF / w - 0.5, 0.0), OFF - 1.0)
            al = bil(a, fx, fy, lambda b, i, j: b[j * OFF + i])      # the game filters bilinearly
            if al > 0.002:
                o = 4 * (y * w + x)
                for k in range(3):
                    c = bil(small, fx, fy, lambda b, i, j: b[j * OFF + i][k])
                    out[o + k] = int(img[o + k] * (1 - al) + c * al)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("image")
    ap.add_argument("out_prefix")
    ap.add_argument("--rate", type=float, default=60.0)
    ap.add_argument("--seconds", type=float, default=1.5)
    ap.add_argument("--frames", type=int, default=4)
    ap.add_argument("--forward-z", type=float, default=0.0)
    a = ap.parse_args()
    w, h, img = read_png(a.image)
    lens = Lens(a.rate, forward_z=a.forward_z)
    steps = int(a.seconds * 30)
    marks = {int(steps * (k + 1) / a.frames) for k in range(a.frames)}
    n = 0
    for s in range(1, steps + 1):
        lens.tick(1 / 30.0)
        if s in marks:
            n += 1
            out = composite(img, w, h, lens.mask())
            bfutil.write_png("%s_%d.png" % (a.out_prefix, n), w, h, out)
            print("t=%.2f s: %d drops -> %s_%d.png" % (s / 30.0, len(lens.drops), a.out_prefix, n))


if __name__ == "__main__":
    main()
