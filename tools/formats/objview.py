"""Render an OBJ (as written by world.py / chars.py) to a PNG preview, no external packages.

    python -I tools/formats/objview.py <file.obj> <out.png> [--size 1024]
        [--view top|side|front|iso] [--textured]

Flat shading (light from above) times vertex colour, or times the MTL's map_Kd texture
with --textured (PNG files written by our own tools); z-buffered. Only for checking that
geometry and texture coordinates decode correctly.
"""
import argparse
import math
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402


def read_png(path):
    """Minimal reader for the 8-bit RGBA, filter-0 PNGs that bfutil.write_png makes."""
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


def load(path):
    vs, cs, ts, fs = [], [], [], []
    mats, cur = {}, None
    base = os.path.dirname(os.path.abspath(path))
    for line in open(path):
        if line.startswith("v "):
            p = line.split()
            vs.append(tuple(map(float, p[1:4])))
            cs.append(tuple(map(float, p[4:7])) if len(p) >= 7 else (1, 1, 1))
        elif line.startswith("vt "):
            ts.append(tuple(map(float, line.split()[1:3])))
        elif line.startswith("mtllib "):
            name = None
            mp = os.path.join(base, line.split(None, 1)[1].strip())
            if os.path.exists(mp):
                for ml in open(mp):
                    if ml.startswith("newmtl "):
                        name = ml.split(None, 1)[1].strip()
                    elif ml.startswith("map_Kd ") and name:
                        mats[name] = os.path.join(base, ml.split(None, 1)[1].strip())
        elif line.startswith("usemtl "):
            cur = line.split(None, 1)[1].strip()
        elif line.startswith("f "):
            parts = [t.split("/") for t in line.split()[1:4]]
            vi = tuple(int(p[0]) - 1 for p in parts)
            ti = tuple(int(p[1]) - 1 if len(p) > 1 and p[1] else -1 for p in parts)
            fs.append((vi, ti, cur))
    return vs, cs, ts, fs, mats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("obj")
    ap.add_argument("png")
    ap.add_argument("--size", type=int, default=1024)
    ap.add_argument("--view", default="iso", choices=("top", "side", "front", "iso"))
    ap.add_argument("--textured", action="store_true")
    a = ap.parse_args()
    vs, cs, ts, fs, mats = load(a.obj)
    texcache = {}
    if a.view == "top":
        proj = [(x, -y, z) for x, y, z in vs]
    elif a.view == "side":
        proj = [(x, -z, y) for x, y, z in vs]
    elif a.view == "front":
        proj = [(-y, -z, x) for x, y, z in vs]
    else:   # isometric-ish: rotate 45 deg around Z, tilt 35 deg
        c, s = math.cos(math.radians(45)), math.sin(math.radians(45))
        ct, st = math.cos(math.radians(55)), math.sin(math.radians(55))
        proj = []
        for x, y, z in vs:
            x1, y1 = c * x - s * y, s * x + c * y
            proj.append((x1, -(ct * y1 + st * z), -(st * y1) + ct * z))
    xs = [p[0] for p in proj]
    ys = [p[1] for p in proj]
    mnx, mxx, mny, mxy = min(xs), max(xs), min(ys), max(ys)
    sc = (a.size - 8) / max(mxx - mnx, mxy - mny, 1e-6)
    W = int((mxx - mnx) * sc) + 8
    H = int((mxy - mny) * sc) + 8
    zb = [-1e30] * (W * H)
    img = bytearray(b"\x20\x20\x28\xff" * (W * H))
    sx = [(p[0] - mnx) * sc + 4 for p in proj]
    sy = [(p[1] - mny) * sc + 4 for p in proj]
    sz = [p[2] for p in proj]
    for (i, j, k), (ti, tj, tk), mat in fs:
        ax, ay, az = (vs[j][n] - vs[i][n] for n in range(3))
        bx, by, bz = (vs[k][n] - vs[i][n] for n in range(3))
        nx, ny, nz = ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
        ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1
        shade = 0.35 + 0.65 * abs(nz * 0.8 + nx * 0.36 + ny * 0.48) / ln
        tex = None
        if a.textured and mat in mats and ti >= 0:
            if mats[mat] not in texcache:
                texcache[mats[mat]] = read_png(mats[mat]) if os.path.exists(mats[mat]) else None
            tex = texcache[mats[mat]]
        col = [min(255, int(255 * shade * (cs[i][n] + cs[j][n] + cs[k][n]) / 3 * 1.6)) for n in range(3)]
        x0, y0, x1, y1, x2, y2 = sx[i], sy[i], sx[j], sy[j], sx[k], sy[k]
        den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
        if abs(den) < 1e-9:
            continue
        for py in range(max(0, int(min(y0, y1, y2))), min(H, int(max(y0, y1, y2)) + 1)):
            for px in range(max(0, int(min(x0, x1, x2))), min(W, int(max(x0, x1, x2)) + 1)):
                l0 = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) / den
                l1 = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) / den
                l2 = 1 - l0 - l1
                if l0 < 0 or l1 < 0 or l2 < 0:
                    continue
                z = l0 * sz[i] + l1 * sz[j] + l2 * sz[k]
                o = py * W + px
                if z > zb[o]:
                    zb[o] = z
                    if tex:
                        tw, th, tp = tex
                        u = l0 * ts[ti][0] + l1 * ts[tj][0] + l2 * ts[tk][0]
                        v = 1 - (l0 * ts[ti][1] + l1 * ts[tj][1] + l2 * ts[tk][1])
                        q = 4 * ((int(v * th) % th) * tw + int(u * tw) % tw)
                        f = 0.55 + 0.45 * shade
                        img[4 * o:4 * o + 3] = bytes(min(255, int(tp[q + n] * f)) for n in range(3))
                    else:
                        img[4 * o:4 * o + 3] = bytes(col)
    bfutil.write_png(a.png, W, H, img)
    print("%s: %d vertices, %d triangles -> %dx%d" % (a.obj, len(vs), len(fs), W, H))


if __name__ == "__main__":
    main()
