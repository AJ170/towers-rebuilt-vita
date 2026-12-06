"""Cloth (banners, flags) of a level: read the world's cloth records, rebuild the game's
mass-spring sheet, run its simulation, export OBJ + MTL + PNG.

    python -I tools/formats/cloth.py [-o DIR] [--seconds S] <bundle | folder | xbox | all> ...

Writes DIR/<bundle>/cloth_rest.obj (the sheet as stored), cloth.obj (the pose after S
seconds, default 10, with the game's wind) and cloth.gltf (the whole run as an animation,
10 frames per second, morph targets), same coordinates as world.obj.

Data (world header +0x24 cloth count, +0x60 records of 0x50 bytes; same on PS2 and Xbox):
  {u32 kind, u32 cells x (nx), u32 cells y (ny), u32 texture, float u0, u1, v0, v1,
   float corner0[3], corner_x[3], corner_xy[3], corner_y[3]}
  -> (nx + 1) x (ny + 1) points, point(i, j) = corner0 + (corner_x - corner0) i / nx +
  (corner_y - corner0) j / ny, UV = (u0 + (u1 - u0) i / nx, v0 + (v1 - v0) j / ny).
Simulation (PS2 ClCloth: setClothParameters 0x28abe0, ClSim::tick 0x28bfb0, ClSpring::tick
0x28c6f0, ClCloth::tick 0x28ab30; constants 0x35e540-0x35e5a0, __sinit_ClCloth 0x37ef10):
  pinned points: kind 0 = the 4 corners, kind 1 = the column i = 0, kind 2 = the row j = 0
  springs: structural (neighbours), shear (both diagonals), fold (two apart); rest length =
    the stored distance; stiffness ks = 3, damping kd = 1 for every kind; kind 2 also
    doubles the first column's vertical structural springs; kind 0 marks edge springs with
    a factor 2 (kept as data, its use is not decoded)
  per step (dt = frame time, at most 1/30 s): force = gravity (0, 0, -0.2) + wind x 0.2;
    each spring adds -(ks (L - rest) + kd ((v0 - v1) . u)) u to its first point and the
    opposite to its second (u = unit vector from the second point to the first, L = length);
    every free point: pos += vel dt; vel += force / mass dt (mass 0.3); vel *= 0.98.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import textures  # noqa: E402
import world  # noqa: E402

class Wind:
    """PS2 ClWind (tick 0x289b20, initialize 0x28a590, setBaseDirection 0x289ae0): two
    phases a, b; per tick a += 0.3 dt, b += 0.2 dt gust; strength m = sin b (negative values
    x 0.2); gust = 2 while m > 0.6, else 1; the base direction is turned about the vertical
    by sin(a) x 0.2 x (1 - m) radians, normalised and scaled by m; a, b reset to 0 past 2 pi.
    In the game the base direction is set every frame to minus the camera's viewing
    direction (CYoGameData::Update 0x11a0f0; camera +0x464/+0x474/+0x484 = column 1 of the
    ClCamera::lookAt matrix), i.e. the wind blows towards the camera; default (1, 0, 0). Strong
    gusts (m > 0.6) also start rain / lens drops in rainy levels."""

    def __init__(self, base=(1.0, 0.0, 0.0)):
        self.a = self.b = self.m = 0.0
        self.gust = 1.0
        self.base = base
        self.vec = (0.0, 0.0, 0.0)

    def tick(self, dt):
        self.a += dt * 0.3
        self.b += dt * 0.2 * self.gust
        m = math.sin(self.b)
        if m < 0:
            m *= 0.2
        self.m = m
        self.gust = 2.0 if m > 0.6 else 1.0
        yaw = math.sin(self.a) * 0.2 * (1.0 - m)
        c, s = math.cos(yaw), math.sin(yaw)
        x, y, z = self.base                      # row vector times a Z rotation
        d = (x * c - y * s, x * s + y * c, z)
        ln = math.sqrt(sum(v * v for v in d)) or 1.0
        self.vec = tuple(v / ln * m for v in d)
        if self.a > 2 * math.pi:
            self.a = 0.0
        if self.b > 2 * math.pi:
            self.b = 0.0
        return self.vec


KS, KD, MASS, DAMP = 3.0, 1.0, 0.3, 0.98
GRAVITY = (0.0, 0.0, -0.2)
MAX_DT = 1 / 30.0


def records(w):
    n, off = world.u32(w, 0x24), world.u32(w, 0x60)
    out = []
    for i in range(n if off else 0):
        r = off + 0x50 * i
        kind, nx, ny, tex = struct.unpack_from("<4I", w, r)
        f = struct.unpack_from("<16f", w, r + 0x10)
        out.append(dict(kind=kind, nx=nx, ny=ny, tex=tex, uv=f[0:4], c0=f[4:7], cx=f[7:10],
                        cxy=f[10:13], cy=f[13:16]))
    return out


class Sheet:
    def __init__(self, rec):
        self.rec = rec
        nx, ny = rec["nx"], rec["ny"]
        self.w, self.h = nx + 1, ny + 1
        c0, cx, cy = rec["c0"], rec["cx"], rec["cy"]
        u0, u1, v0, v1 = rec["uv"]
        self.pos, self.uv = [], []
        for j in range(self.h):
            for i in range(self.w):
                self.pos.append([c0[k] + (cx[k] - c0[k]) * i / nx + (cy[k] - c0[k]) * j / ny for k in range(3)])
                self.uv.append((u0 + (u1 - u0) * i / nx, v0 + (v1 - v0) * j / ny))
        self.vel = [[0.0, 0.0, 0.0] for _ in self.pos]
        kind = rec["kind"]
        idx = lambda i, j: i + j * self.w  # noqa: E731
        if kind == 0:
            self.pinned = {idx(0, 0), idx(self.w - 1, 0), idx(0, self.h - 1), idx(self.w - 1, self.h - 1)}
        elif kind == 1:
            self.pinned = {idx(0, j) for j in range(self.h)}
        else:
            self.pinned = {idx(i, 0) for i in range(self.w)}
        self.springs = []

        def add(a, b):
            d = math.dist(self.pos[a], self.pos[b])
            self.springs.append((a, b, d))

        for i in range(self.w):
            for j in range(self.h):
                if i < self.w - 1:
                    add(idx(i, j), idx(i + 1, j))
                if j < self.h - 1:
                    add(idx(i, j), idx(i, j + 1))
                    if kind == 2 and i == 0:
                        add(idx(i, j), idx(i, j + 1))
        for i in range(self.w - 1):
            for j in range(self.h - 1):
                add(idx(i, j), idx(i + 1, j + 1))
                add(idx(i, j + 1), idx(i + 1, j))
        for i in range(self.w):
            for j in range(self.h):
                if i < self.w - 2:
                    add(idx(i, j), idx(i + 2, j))
                if j < self.h - 2:
                    add(idx(i, j), idx(i, j + 2))

    def step(self, dt, wind=(0.0, 0.0, 0.0)):
        dt = min(dt, MAX_DT)
        force = [[GRAVITY[k] + wind[k] * 0.2 for k in range(3)] for _ in self.pos]
        for a, b, rest in self.springs:
            d = [self.pos[a][k] - self.pos[b][k] for k in range(3)]
            ln = math.sqrt(sum(x * x for x in d)) or 1e-9
            u = [x / ln for x in d]
            dv = sum((self.vel[a][k] - self.vel[b][k]) * u[k] for k in range(3))
            f = -(KS * (ln - rest) + KD * dv)
            for k in range(3):
                force[a][k] += f * u[k]
                force[b][k] -= f * u[k]
        for n, p in enumerate(self.pos):
            if n in self.pinned:
                continue
            v = self.vel[n]
            for k in range(3):
                p[k] += v[k] * dt
                v[k] = (v[k] + force[n][k] / MASS * dt) * DAMP

    def triangles(self):
        for j in range(self.h - 1):
            for i in range(self.w - 1):
                a = i + j * self.w
                yield a, a + 1, a + self.w
                yield a + 1, a + self.w + 1, a + self.w


def write_obj(path, sheets, w, X, odir, mtlname):
    obj = ["# cloth (game coordinates, Z up)\nmtllib %s\n" % mtlname]
    mtl = []
    base = 1
    for n, s in enumerate(sheets):
        tex = s.rec["tex"]
        label, t = X.texture_label(tex)
        obj.append("o cloth%d\nusemtl cloth%d\n" % (n, n))
        mtl.append("newmtl cloth%d\nKd 1 1 1\n" % n)
        if label:
            png = label + ".png"
            mtl.append("map_Kd %s\nmap_d %s\n" % (png, png))
            if not os.path.exists(os.path.join(odir, png)):
                bfutil.write_png(os.path.join(odir, png), t["w"], t["h"], textures.decode(w, t))
        for p, (u, v) in zip(s.pos, s.uv):
            obj.append("v %.5f %.5f %.5f\nvt %.5f %.5f\n" % (p[0], p[1], p[2], u, 1 - v))
        for a, b, c in s.triangles():
            obj.append("f %d/%d %d/%d %d/%d\n" % (a + base, a + base, b + base, b + base, c + base, c + base))
        base += len(s.pos)
    with open(path, "w") as f:
        f.write("".join(obj))
    with open(os.path.join(odir, mtlname), "w") as f:
        f.write("".join(mtl))


def export(path, outdir, seconds, write=True, base=(1.0, 0.0, 0.0)):
    _, assets = bfutil.read_bundle(path)
    wa = [a for a in assets if a.tag == 0]
    if not wa:
        return None
    w = bytes(wa[0].data)
    if w[:4] != b"XBWB":
        return None
    X = world.XboxWorld(w)
    recs = records(w)
    if not recs:
        return 0, 0.0, 0.0
    odir = os.path.join(outdir, os.path.basename(path).replace(".", "_"))
    sheets = [Sheet(r) for r in recs]
    if write:
        os.makedirs(odir, exist_ok=True)
        write_obj(os.path.join(odir, "cloth_rest.obj"), sheets, w, X, odir, "cloth.mtl")
    rest = [[p[:] for p in s.pos] for s in sheets]
    wind = Wind(base)
    frames = [[[p[:] for p in s.pos] for s in sheets]]
    steps = int(round(seconds / MAX_DT))
    peak = 0.0
    for n in range(steps):
        wv = wind.tick(MAX_DT)
        peak = max(peak, wind.m)
        for s in sheets:
            s.step(MAX_DT, wv)
        if (n + 1) % 3 == 0:                    # keep 10 frames per second
            frames.append([[p[:] for p in s.pos] for s in sheets])
    moved = 0.0
    for s, r in zip(sheets, rest):
        for p, q in zip(s.pos, r):
            if not all(math.isfinite(x) for x in p):
                raise ValueError("simulation diverged")
            moved = max(moved, math.dist(p, q))
    if write:
        write_obj(os.path.join(odir, "cloth.obj"), sheets, w, X, odir, "cloth.mtl")
        write_gltf(os.path.join(odir, "cloth"), sheets, rest, frames, X)
    return len(sheets), moved, peak


def write_gltf(path, sheets, rest, frames, X):
    """cloth.gltf: each sheet with its rest pose and one morph target per frame (10 per
    second) plus a weights animation that plays them in order ("wind")."""
    import json
    import gltf
    b = gltf._Bin()
    gl = {"asset": {"version": "2.0", "generator": "lotr-vita tools/formats/cloth.py"},
          "extensionsUsed": ["KHR_materials_unlit"], "scene": 0, "scenes": [{"nodes": [0]}],
          "nodes": [{"name": "Z_up_to_Y_up", "rotation": [-0.5 ** 0.5, 0, 0, 0.5 ** 0.5], "children": []}],
          "meshes": [], "materials": [], "textures": [], "images": [],
          "samplers": [{"magFilter": 9729, "minFilter": 9987}], "animations": []}
    nf = len(frames)
    times = b.add("f", [k / 10.0 for k in range(nf)], "SCALAR", 5126, None, True)
    anim = {"name": "wind", "samplers": [], "channels": []}
    for n, s in enumerate(sheets):
        label, _t = X.texture_label(s.rec["tex"])
        mat = {"name": "cloth%d" % n, "doubleSided": True, "alphaMode": "MASK",
               "extensions": {"KHR_materials_unlit": {}},
               "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 1}}
        if label:
            gl["images"].append({"uri": label + ".png"})
            gl["textures"].append({"source": len(gl["images"]) - 1, "sampler": 0})
            mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": len(gl["textures"]) - 1}
        gl["materials"].append(mat)
        targets = []
        for fr in frames:
            d = [tuple(fr[n][v][k] - rest[n][v][k] for k in range(3)) for v in range(len(rest[n]))]
            targets.append({"POSITION": b.add("3f", d, "VEC3", 5126, 34962, True)})
        prim = {"attributes": {"POSITION": b.add("3f", [tuple(p) for p in rest[n]], "VEC3", 5126, 34962, True),
                               "TEXCOORD_0": b.add("2f", s.uv, "VEC2", 5126, 34962)},
                "indices": b.add("H", [i for t in s.triangles() for i in t], "SCALAR", 5123, 34963),
                "material": n, "targets": targets}
        gl["meshes"].append({"name": "cloth%d" % n, "primitives": [prim], "weights": [1.0] + [0.0] * (nf - 1)})
        gl["nodes"].append({"name": "cloth%d" % n, "mesh": n})
        gl["nodes"][0]["children"].append(len(gl["nodes"]) - 1)
        w = [1.0 if j == k else 0.0 for k in range(nf) for j in range(nf)]
        wi = b.add("f", w, "SCALAR", 5126)
        anim["samplers"].append({"input": times, "output": wi, "interpolation": "LINEAR"})
        anim["channels"].append({"sampler": len(anim["samplers"]) - 1,
                                 "target": {"node": len(gl["nodes"]) - 1, "path": "weights"}})
    gl["animations"].append(anim)
    for key in ("textures", "images"):
        if not gl[key]:
            del gl[key]
    gl["buffers"] = [{"uri": os.path.basename(path) + ".bin", "byteLength": len(b.data)}]
    gl["bufferViews"] = b.views
    gl["accessors"] = b.accessors
    with open(path + ".bin", "wb") as f:
        f.write(b.data)
    with open(path + ".gltf", "w") as f:
        json.dump(gl, f, separators=(",", ":"))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/world")
    ap.add_argument("--seconds", type=float, default=10.0)
    ap.add_argument("--wind-dir", default="1,0,0", help="base wind direction x,y,z (game: from the camera)")
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()
    files = [f for f in bfutil.list_bundles(args.inputs) if bfutil.platform_of(f) == "xbox"]
    total = err = 0
    for f in files:
        try:
            r = export(f, args.o, args.seconds, not args.no_write,
                       tuple(float(v) for v in args.wind_dir.split(",")))
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        if r and r[0]:
            total += r[0]
            print("%s: %d cloth sheets, largest movement after %.1f s with wind: %.3f (peak wind %.2f)" % (
                os.path.basename(f), r[0], args.seconds, r[1], r[2]))
    print("== %d bundles, %d cloth sheets, %d errors" % (len(files), total, err))


if __name__ == "__main__":
    main()
