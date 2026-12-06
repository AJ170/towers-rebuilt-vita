"""Reference implementation of the rain splashes (PS2 ClRain + its VU1 splash microcode), for
checking a port: spawns splashes around a camera position on a level's impact-height grid
and writes the droplets of a few moments as small quads (OBJ, world coordinates).

    python -I tools/formats/rainfx.py <bundle> [-o DIR] [--at X,Y,Z] [--seconds 1]

Splashes (ClRain::tick 0x281a70, spawnSplash 0x282b00, drawSplashes 0x280ec0, microcode
at 0x30b440 - read with vudis.py):
  * one new splash every 0.0005 s while fewer than 128 exist; each lives 0.5 s (removed by
    moving the last one into its place).
  * position: camera + ((r1 - 0.5) x 60, (r2 - 0.5) x 60) (60 = spawn radius), height = the
    impact grid there; r = SfRandf: seed 0x58CD5D1B, x = x * 0x19FB4787 + 0x37ED14FF,
    value = (x & 0x7FFFFFFF) / 2^31; a third value x 0.5 = the splash's 'phase'.
  * droplet count by squared distance to the camera: < 200 -> 8, < 900 -> 4, else 1.
  * microcode, per splash (pos, phase, age, count): alpha = 48 - 96 x age (of 128);
    VU random R seeded with pos.x (RINIT) xor pos.y (RXOR); per droplet two RNEXT values
    a, b in [1, 2); offset = (0.7071 (b - a), -0.7071 (a + b), 1) (the 45-degree
    'SpawnRotation') x phase x age; droplet = pos + offset, drawn as a 2 x 2 pixel sprite in
    the rain colour (grey 0.8).
  * VU random: R is 23 bits; RINIT / RXOR take the low 23 bits of a float; RNEXT: R = (R <<
    1 | ((R >> 4) ^ (R >> 22)) & 1) & 0x7FFFFF, value = float with mantissa R and exponent 0
    (1.0 <= value < 2.0) - the commonly documented VU generator, not yet checked against a
    PS2.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import world  # noqa: E402

SPAWN_INTERVAL, MAX_SPLASHES, LIFETIME, RADIUS = 0.0005, 128, 0.5, 60.0
ROT = 0.70710678


def f2bits(f):
    return struct.unpack("<I", struct.pack("<f", f))[0]


class VURandom:
    def __init__(self):
        self.r = 0

    def init(self, f):
        self.r = f2bits(f) & 0x7FFFFF

    def xor(self, f):
        self.r ^= f2bits(f) & 0x7FFFFF

    def next(self):
        r = self.r
        self.r = ((r << 1) | (((r >> 4) ^ (r >> 22)) & 1)) & 0x7FFFFF
        return struct.unpack("<f", struct.pack("<I", 0x3F800000 | self.r))[0]


class Rain:
    def __init__(self, grid):
        self.grid = grid                 # (nx, ny, cells per unit, x0, y0, heights)
        self.seed = 0x58CD5D1B
        self.splashes = []               # [x, y, z, phase, age, count]
        self.t = 0.0

    def randf(self):
        self.seed = (self.seed * 0x19FB4787 + 0x37ED14FF) & 0xFFFFFFFF
        return (self.seed & 0x7FFFFFFF) / 2147483648.0

    def impact(self, x, y):
        nx, ny, sc, x0, y0, h = self.grid
        ix, iy = int((x - x0) * sc), int((y - y0) * sc)
        ix, iy = min(max(ix, 0), nx - 1), min(max(iy, 0), ny - 1)
        return h[iy + ix * ny] / 12.0

    def impact_along(self, p, d):
        """ClWorld::getRainImpactHeightFromOriginDirectionVU 0x205500: walk the grid cells
        from p along direction d (2D DDA); in each cell take the height of the path where it
        leaves the cell; the first cell whose stored height is >= that height is hit and its
        height returned. Leaving the grid returns p.z (no impact). A zero d.x / d.y is
        replaced by 1e-7."""
        nx, ny, sc, x0, y0, h = self.grid
        dx = d[0] if d[0] != 0 else 1e-7
        dy = d[1] if d[1] != 0 else 1e-7
        cell = 1.0 / sc
        fx, fy = (p[0] - x0) * sc, (p[1] - y0) * sc
        ix, iy = int(fx), int(fy)
        x, y, z = p
        for _ in range(4 * (nx + ny)):
            if not (0 <= ix < nx and 0 <= iy < ny):
                break
            # exit of the current cell
            bx = x0 + (ix + (1 if dx > 0 else 0)) * cell
            by = y0 + (iy + (1 if dy > 0 else 0)) * cell
            tx, ty = abs((bx - x) / dx), abs((by - y) / dy)
            t = min(tx, ty)
            zexit = z + d[2] * t
            hc = h[iy + ix * ny] / 12.0
            if zexit <= hc:
                return hc
            x, y, z = x + dx * t, y + dy * t, zexit
            if tx < ty:
                ix += 1 if dx > 0 else -1
            else:
                iy += 1 if dy > 0 else -1
        return p[2]

    def tick(self, dt, cam):
        for s in self.splashes:
            s[4] += dt
        alive = []
        for s in self.splashes:
            if s[4] <= LIFETIME:
                alive.append(s)
        self.splashes = alive
        self.t += dt
        while self.t > SPAWN_INTERVAL:
            self.t -= SPAWN_INTERVAL
            if len(self.splashes) >= MAX_SPLASHES:
                continue
            r1, r2 = self.randf(), self.randf()
            x, y = cam[0] + (r1 - 0.5) * RADIUS, cam[1] + (r2 - 0.5) * RADIUS
            z = self.impact(x, y)
            phase = self.randf() * 0.5
            d2 = (x - cam[0]) ** 2 + (y - cam[1]) ** 2 + (z - cam[2]) ** 2
            self.splashes.append([x, y, z, phase, 0.0, 8 if d2 < 200 else 4 if d2 < 900 else 1])

    def droplets(self):
        """-> [(x, y, z, alpha 0..1)] as the microcode places them."""
        out = []
        vr = VURandom()
        for x, y, z, phase, age, n in self.splashes:
            alpha = max(0.0, 48 - 96 * age) / 128
            vr.init(x)
            vr.xor(y)
            for _ in range(n):
                a, b = vr.next(), vr.next()
                u, v = ROT * (b - a), -ROT * (a + b)
                k = phase * age
                out.append((x + u * k, y + v * k, z + k, alpha))
        return out


class Particles:
    """Falling particles made by ClRain::spawnRainParticle 0x282e60 (rain drops; in snow
    mode the visible snow) - the same arithmetic as spawnSnowflake 0x282640 (whose list is
    updated but never drawn on the PS2). Decoded from the VU0 macro code:
      spawn S = centre + ((r1 - 0.5) R, (r2 - 0.5) R, -0.25)   (createSpawnLocation)
      d = |S - P| (P = camera position);  S.z = P.z + 2 + d x max(r3, U) x tan(fov / 2)
      dir = (0, 0, -1), every 4th spawn (0.1, 0.1, -0.99); + wind x wind strength x (2 - U)
            (rain only; snow uses zero wind); normalised
      speed = V x (1.5 - 0.5 U)   (V = drop velocity: 30 rain, 20 snow; 10 for snowflakes)
      rejected when S.z <= impact height h (if U); lifetime = (S.z - h) / (V |dir.z|) if U,
      else 0.5 s; snow: at most pi seconds.
    U = 1 when the level has an impact grid (always for the shipped weather levels).
    Snow drops are drawn (VU1 microcode 0x30b690) as sprites at
      S + dir x speed x age + side x sin(age x speed),  side = (0, 0, 1) x (3 A)
    (A = the camera's viewing direction, camera +0x464/+0x474/+0x484) of about 0.3 units, and are moved with the camera."""

    def __init__(self, rain, snow, tan_half_fov=0.6, axis=(1.0, 0.0, 0.0)):
        self.rain, self.snow = rain, snow
        self.max = 128 if snow else 1536
        self.interval = 0.0006
        self.V = 20.0 if snow else 30.0
        self.R = 45.0 if snow else 60.0
        self.F = tan_half_fov
        self.tally = 0
        self.items = []                  # [S(3), dir(3), speed, age, life]
        self.t = 0.0
        a = [3 * v for v in axis]
        self.side = (-a[1], a[0], 0.0)   # (0, 0, 1) x a

    def spawn(self, P, centre, wind=(0.0, 0.0, 0.0), strength=0.0):
        rnd = self.rain.randf
        r1, r2 = rnd(), rnd()
        S = [centre[0] + (r1 - 0.5) * self.R, centre[1] + (r2 - 0.5) * self.R, centre[2] - 0.25]
        r3 = rnd()
        d = math.dist(S, P)
        S[2] = P[2] + 2.0 + d * max(r3, 1.0) * self.F
        if self.tally == 3:
            base, self.tally = (0.1, 0.1, -0.99), 0
        else:
            base, self.tally = (0.0, 0.0, -1.0), self.tally + 1
        w = (0.0, 0.0, 0.0) if self.snow else wind
        dv = [base[k] + w[k] * strength for k in range(3)]
        ln = math.sqrt(sum(v * v for v in dv)) or 1.0
        dv = [v / ln for v in dv]
        h = self.rain.impact_along(S, dv)
        if S[2] <= h:
            return
        life = (S[2] - h) / (self.V * abs(dv[2]) or 1e-9)
        if self.snow:
            life = min(life, math.pi)
        self.items.append([S, dv, self.V, 0.0, life])

    def tick(self, dt, P, centre, cam_delta=(0.0, 0.0, 0.0)):
        for it in self.items:
            it[3] += dt
            if self.snow:
                for k in range(3):
                    it[0][k] += cam_delta[k]
        self.items = [it for it in self.items if it[3] <= it[4]]
        self.t += dt
        while self.t > self.interval:
            self.t -= self.interval
            if len(self.items) < self.max:
                self.spawn(P, centre)

    def positions(self):
        out = []
        for S, dv, sp, age, _ in self.items:
            sw = math.sin(age * sp) if self.snow else 0.0
            out.append(tuple(S[k] + dv[k] * sp * age + self.side[k] * sw for k in range(3)))
        return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bundle")
    ap.add_argument("-o", default="out/world")
    ap.add_argument("--at", help="camera position x,y,z (default: the grid centre)")
    ap.add_argument("--seconds", type=float, default=1.0)
    ap.add_argument("--particles", action="store_true",
                    help="falling rain drops / snow instead of splashes (snow levels: snow)")
    a = ap.parse_args()
    _, assets = bfutil.read_bundle(a.bundle)
    w = bytes([x for x in assets if x.tag == 0][0].data)
    r = world.u32(w, 0x54)
    if not r:
        sys.exit("%s has no rain / snow" % os.path.basename(a.bundle))
    nx, ny = world.u32(w, r, 2)
    sc, _top, x0, y0, _ = struct.unpack_from("<5f", w, r + 8)
    heights = struct.unpack_from("<%dh" % (nx * ny), w, world.u32(w, r + 0x1c))
    rain = Rain((nx, ny, sc, x0, y0, heights))
    if a.at:
        cam = tuple(float(v) for v in a.at.split(","))
    else:
        cx, cy = x0 + nx / sc / 2, y0 + ny / sc / 2
        cam = (cx, cy, rain.impact(cx, cy) + 2)
    odir = os.path.join(a.o, os.path.basename(a.bundle).replace(".", "_"))
    os.makedirs(odir, exist_ok=True)
    if a.particles:
        snow = world.u32(w, r + 0x20) == 1
        parts = Particles(rain, snow)
        obj = ["# %s particles around camera %s\n" % ("snow" if snow else "rain", cam)]
        base = 1
        for s in range(1, int(a.seconds * 30) + 1):
            parts.tick(1 / 30.0, cam, cam)
            if s % 15 == 0:
                pos = parts.positions()
                obj.append("o t%.2f\n" % (s / 30.0))
                for x, y, z in pos:
                    q = 0.15
                    obj.append("v %.3f %.3f %.3f\nv %.3f %.3f %.3f\nv %.3f %.3f %.3f\n" % (
                        x - q, y, z, x + q, y, z, x, y, z + 2 * q))
                    obj.append("f %d %d %d\n" % (base, base + 1, base + 2))
                    base += 3
                lives = [it[4] for it in parts.items]
                print("t=%.2f s: %d %s, height above camera %.1f..%.1f, lifetime %.2f..%.2f s" % (
                    s / 30.0, len(pos), "snow drops" if snow else "rain drops",
                    min(p[2] for p in pos) - cam[2], max(p[2] for p in pos) - cam[2], min(lives), max(lives)))
        with open(os.path.join(odir, "snow_particles.obj" if snow else "rain_particles.obj"), "w") as f:
            f.write("".join(obj))
        return
    obj = ["# rain splash droplets around camera %s\n" % (cam,)]
    base = 1
    steps = int(a.seconds * 30)
    for s in range(1, steps + 1):
        rain.tick(1 / 30.0, cam)
        if s % 10 == 0:
            drops = rain.droplets()
            obj.append("o t%.2f\n" % (s / 30.0))
            for x, y, z, al in drops:
                q = 0.08
                obj.append("v %.3f %.3f %.3f\nv %.3f %.3f %.3f\nv %.3f %.3f %.3f\n" % (
                    x - q, y, z, x + q, y, z, x, y, z + 2 * q))
                obj.append("f %d %d %d\n" % (base, base + 1, base + 2))
                base += 3
            print("t=%.2f s: %d splashes, %d droplets, largest droplet travel %.2f (rise %.2f)" % (
                s / 30.0, len(rain.splashes), len(drops),
                max([sp[3] * sp[4] * 2.83 for sp in rain.splashes] + [0]),
                max([sp[3] * sp[4] for sp in rain.splashes] + [0])))
    with open(os.path.join(odir, "rain_splashes.obj"), "w") as f:
        f.write("".join(obj))


if __name__ == "__main__":
    main()
