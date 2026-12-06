"""Reference simulation of one particle effect from pfx.py's JSON (docs/formats.md, section
3d), drawn side-on as a strip of moments.

    python -I tools/formats/pfxsim.py <..._pfx.json> <effect id> [-o out.png] [--seconds S]

Uses the decoded rules: emit (fountain / no-pos / ellipsoid / fountain-quad: rate x time
particles, uniform random in the min..max boxes, ellipsoid in spherical coordinates),
tick (tickGeneral* ramps: fade in until alpha_in_end, out after alpha_out_start, grow until
size_in_end, shrink after size_out_start; gravity / acceleration / drag; tickGravityQuad
gravity), kill (age > lifetime or max_age; killAlpha), settings (colour mix, size, life,
rate, max particles, blend alpha / additive, frames). Frames come from the Xbox
`<bundle>_frames/frame_NNN.png` next to the JSON (or the PS2 atlas). The emitter stands
still at the origin, no wind; trails, lightning and mesh particles are skipped.
"""
import argparse
import json
import math
import os
import random
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402


def read_png(path):
    b = open(path, "rb").read()
    w, h = struct.unpack(">II", b[16:24])
    data, i = b"", 8
    while i < len(b):
        ln = struct.unpack(">I", b[i:i + 4])[0]
        if b[i + 4:i + 8] == b"IDAT":
            data += b[i + 8:i + 8 + ln]
        i += 12 + ln
    raw = zlib.decompress(data)
    s = w * 4
    return w, h, b"".join(raw[y * (s + 1) + 1:(y + 1) * (s + 1)] for y in range(h))


def rnd(a, b):
    return a + (b - a) * random.random()


def rvec(lo, hi):
    return [rnd(lo[i], hi[i]) for i in range(3)]


class Emitter:
    def __init__(self, em):
        self.em, self.s = em, em["settings"]
        self.acc = 0.0
        self.parts = []

    def spawn(self, dt):
        s, e = self.s, self.em["emit"]
        if not s["rate"]:
            return
        self.acc += dt
        n = int(s["rate"] * self.acc)
        n = min(n, s["max_particles"] - len(self.parts))
        if n <= 0:
            return
        self.acc -= n / s["rate"]
        fn = e["function"]
        for _ in range(n):
            pos, vel = [0.0, 0.0, 0.0], [0.0, 0.0, 0.0]
            if fn in ("emitFountain", "emitFountainQuad"):
                pos, vel = rvec(e["pos_min"], e["pos_max"]), rvec(e["vel_min"], e["vel_max"])
            elif fn == "emitFountainNoPos":
                vel = rvec(e["vel_min"], e["vel_max"])
            elif fn == "emitEllipsoid":
                r = rvec(e["radius_min"], e["radius_max"])
                yaw = math.radians(rnd(e["yaw_min_deg"], e["yaw_max_deg"]))
                pit = math.radians(rnd(e["pitch_min_deg"], e["pitch_max_deg"]))
                pos = [e["centre"][0] + r[0] * math.cos(pit) * math.cos(yaw),
                       e["centre"][1] + r[1] * math.cos(pit) * math.sin(yaw),
                       e["centre"][2] + r[2] * math.sin(pit)]
                vel = rvec(e["vel_min"], e["vel_max"])
            elif fn != "emitFountainNoPosVel":
                return
            t = random.random()
            c0, c1 = s["colour_start"], s["colour_end"]
            col = [(c0[i] + (c1[i] - c0[i]) * t) / 255 for i in range(4)]
            fr = s["frames"][random.randrange(len(s["frames"]))] if s["frames"] else 0
            self.parts.append({"p": pos, "v": vel, "col": col, "a0": col[3], "a": col[3],
                               "size0": rnd(*s["size"]), "size": 0.0, "age": 0.0,
                               "life": rnd(*s["lifetime"]), "frame": fr,
                               "accel": None})

    def tick(self, dt):
        t = self.em.get("tick") or {}
        x = self.em.get("extra") or {}
        k = self.em["kill"]
        for p in self.parts:
            p["age"] += dt
            f = p["age"] / p["life"]
            for blk in (t, x):
                if "alpha_in_end" in blk:
                    ai, ao, si, so = blk["alpha_in_end"], blk["alpha_out_start"], blk["size_in_end"], blk["size_out_start"]
                    p["a"] = p["a0"] * (f / ai if ai and f < ai else 1.0)
                    if f > ao:
                        p["a"] = (1 - ((f - ao) / (1 - ao) if ao < 1 else 1)) * p["a0"]
                    p["size"] = p["size0"] * (f / si if si and f < si else 1.0)
                    if f > so:
                        p["size"] = (1 - ((f - so) / (1 - so) if so < 1 else 1)) * p["size0"]
                fn = blk.get("function", "")
                if fn == "tickGeneralGravity":
                    acc = rvec(blk["accel_min"], blk["accel_max"])
                    for i in range(3):
                        p["v"][i] += p["v"][i] * blk["drag"] * dt + acc[i] * dt
                elif fn == "tickGeneralGravityZGrav":
                    p["v"][2] += blk["gravity_z"] * dt
                elif fn == "tickGravityQuad":
                    for i in range(3):
                        p["v"][i] += blk["gravity"][i] * dt
            if not any("alpha_in_end" in b for b in (t, x)):
                p["size"] = p["size0"]
            for i in range(3):
                p["p"][i] += p["v"][i] * dt
        keep = []
        for p in self.parts:
            dead = p["age"] > p["life"]
            if k["function"] == "killAge":
                dead = dead or p["age"] > k["max_age"]
            elif k["function"] == "killAlpha":
                dead = dead or p["a"] < k["min_alpha"]
            if not dead:
                keep.append(p)
        self.parts = keep


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("json")
    ap.add_argument("effect", type=int)
    ap.add_argument("-o", default="out/pfx/sim.png")
    ap.add_argument("--seconds", type=float, default=2.0)
    a = ap.parse_args()
    random.seed(1)
    d = json.load(open(a.json))
    eff = [e for e in d["effects"] if e["id"] == a.effect][0]
    fdir = a.json.replace("_pfx.json", "_frames")
    frames = {}
    for em in eff["emitters"]:
        for f in em["settings"]["frames"]:
            p = os.path.join(fdir, "frame_%03d.png" % f)
            if f not in frames and os.path.exists(p):
                frames[f] = read_png(p)
    ems = [Emitter(em) for em in eff["emitters"]]
    shots, dt, t = [], 1 / 30, 0.0
    want = [a.seconds * k / 5 for k in range(1, 6)]
    while t < a.seconds + 1e-9:
        for e in ems:
            e.spawn(dt)
            e.tick(dt)
        t += dt
        if want and t >= want[0]:
            want.pop(0)
            shots.append([(e.s["blend"], dict(p)) for e in ems for p in e.parts])
    # draw: side view (x right, z up), 6 units across, 160 px per shot
    W, H, scale = 160, 200, 160 / 8.0
    img = [[[0.08, 0.08, 0.12] for _ in range(W * len(shots))] for _ in range(H)]
    for si, parts in enumerate(shots):
        for blend, p in parts:
            cx = si * W + W / 2 + p["p"][0] * scale
            cy = H - 20 - p["p"][2] * scale
            r = max(1, int(p["size"] * scale / 2))
            tex = frames.get(p["frame"])
            for yy in range(-r, r):
                for xx in range(-r, r):
                    x, y = int(cx + xx), int(cy + yy)
                    if not (si * W <= x < (si + 1) * W and 0 <= y < H):
                        continue
                    if tex:
                        tw, th, px = tex
                        o = ((yy + r) * th // (2 * r) * tw + (xx + r) * tw // (2 * r)) * 4
                        tc = [px[o] / 255, px[o + 1] / 255, px[o + 2] / 255, px[o + 3] / 255]
                    else:
                        tc = [1, 1, 1, 1 if xx * xx + yy * yy < r * r else 0]
                    al = tc[3] * p["a"]
                    c = [tc[i] * p["col"][i] for i in range(3)]
                    dst = img[y][x]
                    for i in range(3):
                        dst[i] = min(1.0, dst[i] + c[i] * al) if blend == "additive" else dst[i] + (c[i] - dst[i]) * al
    px = bytearray()
    for row in img:
        for c in row:
            px += bytes((int(c[0] * 255), int(c[1] * 255), int(c[2] * 255), 255))
    bfutil.write_png(a.o, W * len(shots), H, bytes(px))
    print("effect %d: %d emitters, particles at the shots: %s" % (
        a.effect, len(ems), [len(s) for s in shots]))


if __name__ == "__main__":
    main()
