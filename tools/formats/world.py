"""Export a level's world geometry (bundle tag 0, Xbox "XBWB") as Wavefront OBJ + MTL and glTF.

    python -I tools/formats/world.py [-o DIR] [--no-write] <bundle | folder | xbox | all> ...

Writes DIR/<bundle>/world.obj + world.mtl (light maps baked into the vertex colours),
world.gltf + world.bin (vertex colours, both UV sets, light maps as a second texture) and
the world's textures as PNG. Open world.obj in Blender (File > Import > Wavefront) or any
OBJ viewer; OBJ coordinates are the game's (Z up), the glTF is turned to Y up.

Lighting rule (light-mapped batches have white vertex colours; the light maps hold the
same kind of values as the vertex colours elsewhere):
  colour = texture(uv) x (light map(uv2) if the batch names one, else vertex colour)
Plain multiply is assumed (vertex colours use the full 0-255 range and clip at white);
whether the Xbox renderer doubles it (MODULATE2X) is not confirmed yet.

Xbox world layout (docs/formats.md, "World"):
  header: +0 'XBWB' u32 12 | +0x10 sector count | +0x18 texture count | +0x30 sector table
    (offsets) | +0x40 GPU resource table | +0x84 vertex count | +0x88 triangle count
  sector: char name[16] | bbox min/max (2 x float4) | ... | +0x40 root node
  node (0x50 bytes): bbox min/max | +0x20 child offsets[8] | +0x44 child count |
    +0x48 draw data (leaves) | +0x4c collision node
  draw data: +0x20 vertex count, +0x24 triangle count, +0x28 batch count, +0x30 'XBDD',
    +0x34 n, then n x {i32 texture (bit 31 = a flag), i32 light-map texture or -1, i32 texture, i32 -1,
    u32 flags (render state, not the primitive: all batches are triangle strips stitched
    with repeated indices; Xbox batch loop 0x47840: bit 0 = wrap U, bit 1 = wrap V, else
    clamp; bit 2 = no back-face culling (NV2A 0x308 off) - values 0, 3, 4, 7), u16 first vertex, u16 vertex
    count, u32 first index, u32 index count, u32 0}  (first vertex / index: inside that
    texture's buffers; the indices count from the start of the texture's vertex buffer,
    i.e. D3D DrawIndexedPrimitive with MinIndex = first vertex)
  GPU resource table: {texture count, 0, n VB, n IB, texture headers, end, vertex buffer
    headers, index buffer headers, data block base, ...}; vertex / index buffer header
    = D3D8 resource {u32 common, u32 data offset (from the data block base), u32 lock,
    u32 ?, u32 size in bytes}. Buffer t belongs to texture t.
  vertex (32 bytes): float x, y, z | u32 colour (BGRA) | float u, v | float u2, v2 (light map)
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import textures  # noqa: E402


def u32(b, o, n=1):
    v = struct.unpack_from("<%dI" % n, b, o)
    return v if n > 1 else v[0]


class XboxWorld:
    def __init__(self, w):
        if w[:4] != b"XBWB":
            raise ValueError("not an Xbox world (magic %r)" % bytes(w[:4]))
        self.w = w
        self.version = u32(w, 4)
        self.nsect = u32(w, 0x10)
        self.ntex = u32(w, 0x18)
        self.nverts_hdr, self.ntris_hdr = u32(w, 0x84), u32(w, 0x88)
        rt = u32(w, 0x40)
        (self.rt_ntex, _, self.nvb, self.nib, self.tex_hdrs, _, vbh, ibh, self.base,
         _) = u32(w, rt, 10)
        self.vb = [struct.unpack_from("<5I", w, vbh + 20 * i) for i in range(self.nvb)]
        self.ib = [struct.unpack_from("<5I", w, ibh + 20 * i) for i in range(self.nib)]
        st = u32(w, 0x30)
        self.sectors = [u32(w, st + 4 * i) for i in range(self.nsect)]

    def sector_name(self, s):
        return bytes(self.w[s:s + 16]).split(b"\0")[0].decode("latin-1")

    def leaves(self, s):
        out = []
        stack = [u32(self.w, s + 0x40)]
        while stack:
            n = stack.pop()
            if not n:
                continue
            kids = u32(self.w, n + 0x20, 8)
            cnt = u32(self.w, n + 0x44)
            dd = u32(self.w, n + 0x48)
            if dd:
                out.append(dd)
            stack.extend(reversed(kids[:min(cnt, 8)]))
        return out

    def batches(self, dd):
        w = self.w
        if w[dd + 0x30:dd + 0x34] != b"XBDD":
            raise ValueError("draw data at 0x%x has no XBDD tag" % dd)
        for i in range(u32(w, dd + 0x34)):
            q = dd + 0x38 + 36 * i
            tex, lm, _, _ = struct.unpack_from("<4i", w, q)
            tex &= 0x7fffffff       # bit 31: a flag (21ORTH1); same texture and buffers
            prim, v0, nv, i0, ni, _ = struct.unpack_from("<IHHIII", w, q + 16)
            yield tex, lm, prim, v0, nv, i0, ni

    def vertex(self, tex, i):
        q = self.base + self.vb[tex][1] + 32 * i
        x, y, z, col, s, t, s2, t2 = struct.unpack_from("<3fI4f", self.w, q)
        return (x, y, z), col, (s, t), (s2, t2)

    def index(self, tex, i):
        return struct.unpack_from("<H", self.w, self.base + self.ib[tex][1] + 2 * i)[0]

    def water(self, dd):
        """Water patches of a leaf (list 1: count at +4, records at +0x14; 0x74 bytes each =
        {u32 kind, u32 speed index, u32 alpha bytes, float uv scale, float rotation (deg),
        u16 texture, u16 second texture or 0xffff, u32 colour, u32 ?, float bbox[4] (x0 y0 x1 y1),
        u32 1, u32 ?, 3 x 0, float origin[3] @+0x44, 0, edge1[3] @+0x54, 0, edge2[3] @+0x64, 0}).
        Yields (texture, rgb, alpha, uv scale, rotation degrees, origin, edge1, edge2, kind,
        speed index)."""
        w = self.w
        n, start = u32(w, dd + 4), u32(w, dd + 0x14)
        for i in range(n):
            r = start + 0x74 * i
            v = struct.unpack_from("<29I", w, r)
            f = struct.unpack_from("<29f", w, r)
            col = v[6]
            rgb = tuple(min(1.0, ((col >> sh) & 255) / 128) for sh in (16, 8, 0))
            yield (v[5] & 0xffff, rgb, (v[2] & 255) / 256, f[3], f[4],
                   f[0x11:0x14], f[0x15:0x18], f[0x19:0x1c], v[0] & 0x7fffffff, v[1])

    def plants(self, dd):
        """Plant quads of a leaf (list 3: count at +0xc, records at +0x1c; 0xd0 bytes each =
        {u32 0, u32 kind, u32 texture, u32 0, 4 x {float pos[4], float uv[4], float rgba[4]}}).
        Yields (texture, kind, [(pos, uv, rgba) x 4]) with the corners in strip order."""
        w = self.w
        n, start = u32(w, dd + 0xc), u32(w, dd + 0x1c)
        for i in range(n):
            r = start + 0xd0 * i
            kind, tex = u32(w, r + 4), u32(w, r + 8)
            corners = []
            for k in range(4):
                f = struct.unpack_from("<12f", w, r + 0x10 + 48 * k)
                corners.append((f[0:3], f[4:6], f[8:12]))
            yield tex, kind, corners

    def sky(self):
        """Sky box textures (header +0x4c: 6 texture header offsets, 12 when +0xcc > 0; the
        second six are the reflection set). Returns [(texture header offset or 0)]."""
        t = u32(self.w, 0x4c)
        if not t:
            return []
        n = 12 if struct.unpack_from("<i", self.w, 0xcc)[0] > 0 else 6
        return list(u32(self.w, t, n))

    def clouds(self):
        """Cloud layers (header +0x58: u32 count, then 0x20-byte layers {float tile u, tile v,
        height, ?, size, wind speed, wind direction (deg), u32 texture header offset})."""
        c = u32(self.w, 0x58)
        if not c:
            return []
        out = []
        for i in range(u32(self.w, c)):
            f = struct.unpack_from("<7f", self.w, c + 4 + 0x20 * i)
            out.append(dict(tile_u=f[0], tile_v=f[1], height=f[2], size=f[4], speed=f[5],
                            direction=f[6], texture=u32(self.w, c + 4 + 0x20 * i + 0x1c)))
        return out

    def texture_label(self, tex):
        """Same name textures.py gives the PNG of world texture number tex."""
        if tex >= self.ntex:            # 16ROHAN2: buffers without a texture
            return None, None
        hdr = self.tex_hdrs + 0x80 * tex
        t = textures.xbox_info(self.w, hdr, self.base)
        return "world_%06x_%s_%dx%d" % (hdr, t["name"], t["w"], t["h"]), t


# Sky box (PS2 ClSkyDome::endDraw 0x245720 / initialize 0x246010): one template square at
# y = +10000 spanning x, z in [-10000, 10000] (u = (10000 - x) / 20000, v = (z + 10000) /
# 20000), placed per face by v * Scale * Translate * Rotate (row vectors; the tables at
# 0x35e160 / 0x35e1b0 / 0x35e110), centred on the camera. Face i uses sky texture i.
SKY_SCALE = [(1, 1, 1), (1, 1, 1), (1, 1, 0.5), (1, 1, 0.5), (1, 1, 0.5), (1, 1, 0.5)]
SKY_TRANS = [(0, -5000, 0), (0, -5000, 0), (0, 0, 0), (0, 0, 0), (0, 0, 0), (0, 0, 0)]
SKY_ROT = [(math.pi / 2, 0, math.pi), (-math.pi / 2, 0, 0), (0, 0, math.pi / 2), (0, 0, -math.pi / 2),
           (0, 0, math.pi), (0, 0, 0)]


def sky_faces():
    """-> 6 lists of 4 corners ((x, y, z), (u, v)) in strip order (game coordinates, Z up)."""
    out = []
    for i in range(6):
        a, b, c = SKY_ROT[i]
        sa, ca, sb, cb, sc, cc = math.sin(a), math.cos(a), math.sin(b), math.cos(b), math.sin(c), math.cos(c)
        r = [[cb * cc, cb * sc, -sb],
             [sb * cc * sa - ca * sc, ca * cc + sc * sa * sb, cb * sa],
             [sa * sc + sb * ca * cc, sc * ca * sb - cc * sa, ca * cb]]
        face = []
        for x, z in ((-10000, -10000), (10000, -10000), (-10000, 10000), (10000, 10000)):
            p = [x * SKY_SCALE[i][0] + SKY_TRANS[i][0], 10000 * SKY_SCALE[i][1] + SKY_TRANS[i][1],
                 z * SKY_SCALE[i][2] + SKY_TRANS[i][2]]
            q = tuple(sum(p[k] * r[k][j] for k in range(3)) for j in range(3))
            face.append((q, ((10000 - x) / 20000, (z + 10000) / 20000)))
        out.append(face)
    return out


def triangles(prim, idx):
    # Both primitive kinds are triangle strips joined by repeated indices: the sum of
    # (index count - 2) over all batches equals the header's triangle count exactly.
    if True:  # every batch is a strip
        for k in range(len(idx) - 2):
            a, b, c = idx[k], idx[k + 1], idx[k + 2]
            if a == b or b == c or a == c:
                continue                    # degenerate joint between strips
            yield (a, b, c) if k % 2 == 0 else (b, a, c)


def _sample(img, u, v):
    """Bilinear sample (clamped) of a decoded RGBA image (w, h, bytes) at D3D UV -> (r, g, b) 0-1."""
    w, h, px = img
    x = min(max(u * w - 0.5, 0.0), w - 1.0)
    y = min(max(v * h - 0.5, 0.0), h - 1.0)
    x0, y0 = int(x), int(y)
    x1, y1 = min(x0 + 1, w - 1), min(y0 + 1, h - 1)
    fx, fy = x - x0, y - y0
    out = []
    for c in range(3):
        p00, p10 = px[4 * (y0 * w + x0) + c], px[4 * (y0 * w + x1) + c]
        p01, p11 = px[4 * (y1 * w + x0) + c], px[4 * (y1 * w + x1) + c]
        out.append(((p00 * (1 - fx) + p10 * fx) * (1 - fy) + (p01 * (1 - fx) + p11 * fx) * fy) / 255)
    return out


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    wa = [a for a in assets if a.tag == 0]
    if not wa:
        return None
    w = bytes(wa[0].data)
    world = XboxWorld(w)
    name = os.path.basename(path).replace(".", "_")
    odir = os.path.join(outdir, name)
    obj, mtl = [], []
    obj.append("# %s world: %d sectors (light maps baked into the vertex colours)\nmtllib world.mtl\n" % (
        os.path.basename(path), world.nsect))
    used = {}
    lmimg = {}
    groups = {}                     # (tex, lm, flags) -> [positions, colours, uv0, uv1, triangles]
    nv_total = ntri = raw_tris = hdr_tris = lit = nwater = nplants = 0
    water_vars = {}                 # (kind, speed index, rotation) -> n; group key lm = -100 - n
    vbase = 1
    for s in world.sectors:
        obj.append("o %s\n" % world.sector_name(s))
        for dd in world.leaves(s):
            hdr_tris += u32(w, dd + 0x24)
            for tex, lm, prim, v0, nv, i0, ni in world.batches(dd):
                if tex not in used:
                    used[tex] = world.texture_label(tex)
                if lm >= world.ntex:
                    lm = -1
                if lm >= 0 and lm not in lmimg:
                    used[lm] = world.texture_label(lm)
                    t = used[lm][1]
                    lmimg[lm] = (t["w"], t["h"], textures.decode(w, t))
                g = groups.setdefault((tex, lm, prim), [[], [], [], [], []])
                gb = len(g[0])
                obj.append("usemtl tex%03d\n" % tex)
                for k in range(nv):
                    (x, y, z), col, (s_, t_), (s2, t2) = world.vertex(tex, v0 + k)
                    vc = (((col >> 16) & 255) / 255, ((col >> 8) & 255) / 255, (col & 255) / 255)
                    rgb = vc
                    if lm >= 0:     # light-mapped: the light map takes the vertex colour's place
                        lc = _sample(lmimg[lm], s2, t2)
                        rgb = [vc[c] * lc[c] for c in range(3)]
                    obj.append("v %.5f %.5f %.5f %.3f %.3f %.3f\nvt %.5f %.5f\n" % (
                        x, y, z, rgb[0], rgb[1], rgb[2], s_, 1 - t_))
                    g[0].append((x, y, z))
                    g[1].append(vc + (((col >> 24) & 255) / 255,))
                    g[2].append((s_, t_))
                    g[3].append((s2, t2))
                idx = [world.index(tex, i0 + k) - v0 for k in range(ni)]
                raw_tris += max(0, ni - 2)
                for a, b, c in triangles(prim, idx):
                    if min(a, b, c) < 0 or max(a, b, c) >= nv:
                        raise ValueError("index %d out of batch (%d vertices)" % (max(a, b, c), nv))
                    g[4].append((a + gb, b + gb, c + gb))
                    a, b, c = a + vbase, b + vbase, c + vbase
                    obj.append("f %d/%d %d/%d %d/%d\n" % (a, a, b, b, c, c))
                    ntri += 1
                if lm >= 0:
                    lit += nv
                vbase += nv
                nv_total += nv
            # water patches (parallelogram origin, +e1, +e2) and plant quads of this leaf
            quads = []
            for tex, rgb, alpha, scale, rot, o, e1, e2, kind, speed in world.water(dd):
                l1 = math.sqrt(sum(v * v for v in e1)) * scale
                l2 = math.sqrt(sum(v * v for v in e2)) * scale
                pts = [o, [o[k] + e1[k] for k in range(3)], [o[k] + e2[k] for k in range(3)],
                       [o[k] + e1[k] + e2[k] for k in range(3)]]
                uvs = [(0, 0), (l1, 0), (0, l2), (l1, l2)]
                if kind == 2:       # procedural water: world-space mapping, x / 64, y / 64
                    uvs = [(p[0] / 64.0, p[1] / 64.0) for p in pts]
                # one material per (kind, speed, rotation): they scroll differently
                var = (kind, speed, round(rot, 3))
                if var not in water_vars:
                    water_vars[var] = len(water_vars)
                quads.append((tex, -100 - water_vars[var], [(pts[k], uvs[k], rgb + (alpha,)) for k in range(4)]))
                nwater += 1
            for tex, _kind, corners in world.plants(dd):
                quads.append((tex, -3, [(p, uv, tuple(c)) for p, uv, c in corners]))
                nplants += 1
            for tex, kind, corners in quads:
                if tex not in used:
                    used[tex] = world.texture_label(tex)
                g = groups.setdefault((tex, kind, -1), [[], [], [], [], []])     # -1: wrap, two-sided
                gb = len(g[0])
                obj.append("usemtl tex%03d\n" % tex)
                for p, uv, c in corners:
                    obj.append("v %.5f %.5f %.5f %.3f %.3f %.3f\nvt %.5f %.5f\n" % (
                        p[0], p[1], p[2], c[0], c[1], c[2], uv[0], 1 - uv[1]))
                    g[0].append(tuple(p))
                    g[1].append(tuple(c))
                    g[2].append(tuple(uv))
                    g[3].append((0.0, 0.0))
                g[4] += [(gb, gb + 1, gb + 2), (gb + 2, gb + 1, gb + 3)]
                obj.append("f %d/%d %d/%d %d/%d\nf %d/%d %d/%d %d/%d\n" % (
                    vbase, vbase, vbase + 1, vbase + 1, vbase + 2, vbase + 2,
                    vbase + 2, vbase + 2, vbase + 1, vbase + 1, vbase + 3, vbase + 3))
                vbase += 4
    if (nwater, nplants) != tuple(u32(w, 0x90, 3)[0::2]):
        raise ValueError("water / plants %d / %d != header %s" % (nwater, nplants, u32(w, 0x90, 3)))
    if raw_tris != hdr_tris:
        raise ValueError("strip triangles %d != draw data headers %d" % (raw_tris, hdr_tris))
    if nv_total != world.nverts_hdr:
        raise ValueError("vertex count %d != header %d" % (nv_total, world.nverts_hdr))
    if write:
        os.makedirs(odir, exist_ok=True)
        for tex in sorted(used):
            label, t = used[tex]
            if label is None:
                mtl.append("newmtl tex%03d\nKd 0.7 0.7 0.7\n" % tex)
                continue
            png = label + ".png"
            mtl.append("newmtl tex%03d\nKd 1 1 1\nmap_Kd %s\n" % (tex, png))
            if t["fmt"] in (0x0c, 0x0e, 0x0f, 0x06, 0x02, 0x10, 0x12, 0x19, 0x04):
                mtl.append("map_d %s\n" % png)
            if not os.path.exists(os.path.join(odir, png)):
                bfutil.write_png(os.path.join(odir, png), t["w"], t["h"], textures.decode(w, t))
        with open(os.path.join(odir, "world.mtl"), "w") as f:
            f.write("".join(mtl))
        with open(os.path.join(odir, "world.obj"), "w") as f:
            f.write("".join(obj))
        gltf_world(os.path.join(odir, "world"), name, groups, used, water_vars)
    world.name = name
    nsky, nclouds = export_sky(world, odir, write)
    rain = export_rain(world, odir, write)
    return world.nsect, nv_total, ntri, len(used), len(lmimg), lit, nwater, nplants, nsky, nclouds, rain


# Rain / snow (world header +0x54; PS2 ClWorld::hasRain 0x205a40, getRainImpactHeight
# 0x205930, ClRain::initialize 0x283620, setters 0x2835a0-0x283610, __sinit_ClRain 0x37ed70).
RAIN_SETTINGS = {
    "rain": {"drops_per_second": 1666.7, "max_drops": 1536, "drop_speed": 30.0,
             "spawn_radius": 60.0, "drop_alpha_top": 0.15, "drop_alpha_bottom": 0.275,
             "direction": [0.1, 0.1, -0.99], "colour": [0.8, 0.8, 0.8], "max_splashes": 128},
    "snow": {"spawn_interval": 0.0006, "max_flakes": 128, "fall_speed": 20.0, "spawn_radius": 45.0,
             "colour": [0.8, 0.8, 0.8]},
}


def export_rain(world, odir, write):
    """rain.json + rain_heights.png + rain_impact.obj: the effect type and settings and the
    impact-height grid (where falling drops stop: ground or roofs). Block at header +0x54:
    {u32 nx, u32 ny, float cells per unit, float top, float x0, float y0, float 0,
    u32 heights offset (nx x ny i16, height x 12, index iy + ix x ny), u32 type (0 rain,
    1 snow), u32 snow texture, u32 snowflake texture}. Returns 'rain', 'snow' or ''."""
    import json
    w = world.w
    r = u32(w, 0x54)
    if not r:
        return ""
    nx, ny = u32(w, r, 2)
    sc, top, x0, y0, _ = struct.unpack_from("<5f", w, r + 8)
    hp, kind, t_snow, t_flake = u32(w, r + 0x1c, 4)
    heights = struct.unpack_from("<%dh" % (nx * ny), w, hp)
    name = "snow" if kind == 1 else "rain"
    if not write:
        return name
    os.makedirs(odir, exist_ok=True)
    info = {"effect": name, "grid": {"nx": nx, "ny": ny, "cell_size": 1.0 / sc, "x0": x0, "y0": y0,
                                     "top": top, "index": "iy + ix * ny", "height_scale": 1 / 12.0},
            "settings": RAIN_SETTINGS[name],
            "lua_bindings": ["SetRainDropAlphaFactor", "SetRainDropVelocityFactor",
                             "SetRainSpawnRateFactor", "SetRainSpawnRadiusFactor", "SetSnowSpawnCenter"]}
    if kind == 1:
        for key, t in (("snow_texture", t_snow), ("snowflake_texture", t_flake)):
            label, ti = world.texture_label(t)
            if label:
                info[key] = label + ".png"
                if not os.path.exists(os.path.join(odir, label + ".png")):
                    bfutil.write_png(os.path.join(odir, label + ".png"), ti["w"], ti["h"], textures.decode(w, ti))
    with open(os.path.join(odir, "rain.json"), "w") as f:
        json.dump(info, f, indent=1)
    lo, hi = min(heights), max(heights)
    img = bytearray()
    for iy in range(ny - 1, -1, -1):              # image top = +y
        for ix in range(nx):
            v = int(255 * (heights[iy + ix * ny] - lo) / ((hi - lo) or 1))
            img += bytes((v, v, v, 255))
    bfutil.write_png(os.path.join(odir, "rain_heights.png"), nx, ny, img)
    obj = ["# %s impact heights (grid %d x %d, cell %.2f)\n" % (name, nx, ny, 1 / sc)]
    for ix in range(nx):
        for iy in range(ny):
            obj.append("v %.2f %.2f %.3f\n" % (x0 + (ix + 0.5) / sc, y0 + (iy + 0.5) / sc,
                                                heights[iy + ix * ny] / 12.0))
    for ix in range(nx - 1):
        for iy in range(ny - 1):
            a = ix * ny + iy + 1
            obj.append("f %d %d %d\nf %d %d %d\n" % (a, a + ny, a + 1, a + 1, a + ny, a + ny + 1))
    with open(os.path.join(odir, "rain_impact.obj"), "w") as f:
        f.write("".join(obj))
    return name


def export_sky(world, odir, write):
    """sky.obj + sky.mtl + PNGs: the 6-face sky box (game coordinates, centred on 0 here;
    the game centres it on the camera). Returns the number of textured faces."""
    hdrs = world.sky()
    layers = world.clouds()
    if not hdrs and not layers:
        return 0, 0
    surfaces = []           # (name, texture header, verts [(pos, d3d uv, rgba)], triangles, blend)
    for i, face in enumerate(sky_faces() if hdrs else []):
        # (u, v) is the PS2 mapping; the Xbox images are stored upside down compared with the
        # PS2 ones, so their D3D v is 1 - v
        verts = [(p, (u, 1 - v), (1, 1, 1, 1)) for p, (u, v) in face]
        surfaces.append(("sky_face%d" % i, hdrs[i], verts, [(0, 1, 2), (2, 1, 3)], False))
    far = mission_far(world.name)
    scrolls = {}
    for k, ly in enumerate(layers):
        verts, tris = cloud_mesh(ly, far)
        surfaces.append(("cloud_layer%d" % k, ly["texture"], verts, tris, True))
        scrolls["cloud_layer%d" % k] = cloud_scroll(ly["speed"], ly["direction"])
    obj = ["# sky: box 20000 x 20000 x 10000 and cloud layers, drawn around the camera (camera\n"
           "# at 0, 0, 0 here; cloud edges fade out, see sky.gltf)\nmtllib sky.mtl\n"]
    mtl = []
    pngs = {}
    base = 1
    nfaces = 0
    for name, h, verts, tris, blend in surfaces:
        t = textures.xbox_info(world.w, h) if h else None
        if t and h not in pngs:
            pngs[h] = "%s_%06x_%s_%dx%d.png" % (name.split("_")[0], h, t["name"], t["w"], t["h"])
            if write:
                os.makedirs(odir, exist_ok=True)
                bfutil.write_png(os.path.join(odir, pngs[h]), t["w"], t["h"], textures.decode(world.w, t))
        if t and name.startswith("sky_"):
            nfaces += 1
        obj.append("o %s\nusemtl %s\n" % (name, name))
        mtl.append("newmtl %s\nKd 1 1 1\n%s" % (name, ("map_Kd %s\nmap_d %s\n" % (pngs[h], pngs[h]) if blend
                                                       else "map_Kd %s\n" % pngs[h]) if t else ""))
        for p, (u, v), _c in verts:
            obj.append("v %.2f %.2f %.2f\nvt %.5f %.5f\n" % (p[0], p[1], p[2], u, 1 - v))
        for a, b, c in tris:
            obj.append("f %d/%d %d/%d %d/%d\n" % (a + base, a + base, b + base, b + base, c + base, c + base))
        base += len(verts)
    if write:
        with open(os.path.join(odir, "sky.obj"), "w") as f:
            f.write("".join(obj))
        with open(os.path.join(odir, "sky.mtl"), "w") as f:
            f.write("".join(mtl))
        sky_gltf(os.path.join(odir, "sky"), surfaces, pngs, scrolls)
    return nfaces, len(layers)


# Per-mission clip planes (PS2 scaMissionClipPlaneMap 0x36c160: 15 x {mission, near, far},
# default 2 / 300). The cloud domes scale with the far plane. Mission numbers -> level files
# from saMissionFileMap 0x36c0e0 (16ROHAN2 is mission 6 and 16ROHAN1 mission 7; mission 14
# is 20YARD1 again; 98NLC has no mission number).
MISSION_ORDER = ["00isul1", "01weat1", "02gate2", "04balin1", "13amon1", "14fang2", "16rohan2",
                 "16rohan1", "16rohan3", "17top1", "18hole1", "20yard1", "21orth1", "21orth2"]
MISSION_FAR = {0: 800.0, 8: 400.0}


def mission_far(name):
    stem = name.lower().split("_")[0].split(".")[0]
    return MISSION_FAR.get(MISSION_ORDER.index(stem), 300.0) if stem in MISSION_ORDER else 300.0


def cloud_mesh(ly, far, n=16):
    """One cloud layer as the game draws it (PS2 ClCloud::initialize 0x284280 / draw 0x283ab0 /
    renderLayer 0x283df0): an (n+1) x (n+1) grid over [-far, far]^2 with height
    far - distance from the centre (alpha 0 where that is <= 0), scaled by (size / far + 1)
    sideways and (size + 50) / far upwards, lifted by the layer height; UV = grid position x
    tiling (the game scrolls it with the wind). Camera at the origin."""
    sxy = ly["size"] / far + 1.0
    sz = (ly["size"] + 50.0) / far
    verts = []
    for j in range(n + 1):
        for i in range(n + 1):
            x, y = -far + 2 * far * i / n, -far + 2 * far * j / n
            h = far - math.sqrt(x * x + y * y)
            verts.append(((x * sxy, y * sxy, h * sz + ly["height"]),
                          (i / n * ly["tile_u"], j / n * ly["tile_v"]),
                          (1, 1, 1, 1.0 if h > 0 else 0.0)))
    tris = []
    for j in range(n):
        for i in range(n):
            a = j * (n + 1) + i
            tris += [(a, a + 1, a + n + 1), (a + 1, a + n + 2, a + n + 1)]
    return verts, tris


def sky_gltf(path, surfaces, pngs, scrolls=None):
    """sky.gltf: the sky box and cloud layers (unlit; clouds alpha-blended with the vertex
    alpha fade), Z-up turned to Y-up."""
    import json
    import gltf
    b = gltf._Bin()
    gl = {"asset": {"version": "2.0", "generator": "lotr-vita tools/formats/world.py"},
          "extensionsUsed": ["KHR_materials_unlit"], "scene": 0, "scenes": [{"nodes": [0]}],
          "nodes": [{"name": "Z_up_to_Y_up", "rotation": [-0.5 ** 0.5, 0, 0, 0.5 ** 0.5], "children": [1]},
                    {"name": "sky", "mesh": 0}],
          "meshes": [{"name": "sky", "primitives": []}], "materials": [], "textures": [], "images": [],
          "samplers": [{"magFilter": 9729, "minFilter": 9729, "wrapS": 33071, "wrapT": 33071},
                       {"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]}
    tex = {}
    for name, h, verts, tris, blend in surfaces:
        mat = {"name": name, "doubleSided": True, "extensions": {"KHR_materials_unlit": {}},
               "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 1}}
        if h in pngs:
            key = (h, blend)
            if key not in tex:
                gl["images"].append({"uri": pngs[h]})
                gl["textures"].append({"source": len(gl["images"]) - 1, "sampler": 1 if blend else 0})
                tex[key] = len(gl["textures"]) - 1
            mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": tex[key]}
        if blend:
            mat["alphaMode"] = "BLEND"
        if scrolls and name in scrolls:
            mat["extras"] = {"uvScroll": scrolls[name]}
        gl["materials"].append(mat)
        gl["meshes"][0]["primitives"].append({
            "attributes": {"POSITION": b.add("3f", [v[0] for v in verts], "VEC3", 5126, 34962, True),
                           "TEXCOORD_0": b.add("2f", [v[1] for v in verts], "VEC2", 5126, 34962),
                           "COLOR_0": b.add("4f", [v[2] for v in verts], "VEC4", 5126, 34962)},
            "indices": b.add("H", [i for t in tris for i in t], "SCALAR", 5123, 34963),
            "material": len(gl["materials"]) - 1})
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


# Water and cloud animation (PS2 ClWorldWater 0x2661e0 / 0x264710, ClCloud::renderLayer
# 0x283df0). Game time T advances by the frame time, at most 0.1 s per frame.
WATER_SPEEDS = [0.0, 0.2, 0.4, 0.8, 1.6, 0.067, 0.033]     # sWaterSpeeds 0x377e30


def _sin_deg(d):
    """The game's sine of an angle in degrees, exact at 0 / 90 / 180 / 270."""
    return {0.0: 0.0, 90.0: 1.0, 180.0: 0.0, 270.0: -1.0}.get(d % 360.0, math.sin(math.radians(d)))


def water_scroll(kind, speed_index, rot_deg):
    """UV offset per second of a water patch: (-sin r, -cos r) x speed; the game adds
    T x that to the UVs, keeping the fractional part. Kind 2 is the 'procedural' water
    (animated through its palette on the PS2, no scrolling)."""
    if kind == 2:
        return [0.0, 0.0]
    sp = WATER_SPEEDS[speed_index] if speed_index < len(WATER_SPEEDS) else 0.0
    return [-_sin_deg(rot_deg) * sp, -_sin_deg(rot_deg + 90.0) * sp]


def cloud_scroll(speed, direction_deg):
    """UV offset per second of a cloud layer: offset -= (sin d, cos d) x speed x dt, kept in
    (-1, 1); applied after the layer's tiling."""
    return [-_sin_deg(direction_deg) * speed, -_sin_deg(direction_deg + 90.0) * speed]


def gltf_world(path, name, groups, used, water_vars=None):
    """glTF 2.0 of the world: one primitive per (texture, light map); attributes POSITION,
    COLOR_0 (the game's vertex colour, RGBA), TEXCOORD_0, TEXCOORD_1 (light-map UV); unlit
    materials (KHR_materials_unlit) with the texture as baseColorTexture and the light map
    as occlusionTexture on texCoord 1 (also given as extras.lightmap = texture index).
    A root node turns the game's Z-up into Y-up."""
    import json
    import gltf
    b = gltf._Bin()
    gl = {"asset": {"version": "2.0", "generator": "lotr-vita tools/formats/world.py"},
          "extensionsUsed": ["KHR_materials_unlit"],
          "scene": 0, "scenes": [{"nodes": [0]}],
          "nodes": [{"name": "Z_up_to_Y_up", "rotation": [-0.5 ** 0.5, 0, 0, 0.5 ** 0.5], "children": [1]},
                    {"name": name, "mesh": 0}],
          "meshes": [{"name": name, "primitives": []}], "materials": [], "textures": [], "images": [],
          "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497},
                       {"magFilter": 9729, "minFilter": 9729, "wrapS": 33071, "wrapT": 33071},
                       {"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 33071},
                       {"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 33071},
                       {"magFilter": 9729, "minFilter": 9987, "wrapS": 33071, "wrapT": 10497}]}
    texidx = {}

    def sampler_for(flags):         # batch flags bit 0 / 1 = wrap U / V, else clamp
        if flags < 0 or flags & 3 == 3:
            return 0
        return {0: 2, 1: 3, 2: 4}[flags & 3]

    def tex_for(t, sampler):
        label = used[t][0]
        if label is None:
            return None
        if (t, sampler) not in texidx:
            gl["images"].append({"uri": label + ".png"})
            gl["textures"].append({"source": len(gl["images"]) - 1, "sampler": sampler})
            texidx[(t, sampler)] = len(gl["textures"]) - 1
        return texidx[(t, sampler)]

    var_of = {n: v for v, n in (water_vars or {}).items()}
    for (tex, lm, flags), (pos, col, uv0, uv1, tris) in sorted(groups.items()):
        if not tris:
            continue
        suffix = "_lm%03d" % lm if lm >= 0 else {-3: "_plant"}.get(lm, "")
        extras = {}
        if lm <= -100:
            kind, speed, rot = var_of[-100 - lm]
            suffix = "_water%d" % (-100 - lm)
            extras = {"water": {"kind": kind, "speed_index": speed, "rotation_deg": rot},
                      "uvScroll": water_scroll(kind, speed, rot)}
        if flags >= 0:
            suffix += "_f%d" % flags
        mat = {"name": "tex%03d" % tex + suffix,
               "doubleSided": flags < 0 or bool(flags & 4),
               "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 1},
               "extensions": {"KHR_materials_unlit": {}}}
        if extras:
            mat["extras"] = extras
        ti = tex_for(tex, sampler_for(flags))
        if ti is not None:
            mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": ti}
            fmt = used[tex][1]["fmt"]
            if fmt in (0x0e, 0x0f, 0x06, 0x12, 0x19, 0x04) or min(c[3] for c in col) < 0.99:
                mat["alphaMode"] = "BLEND"          # real alpha (or faded vertices): shadows, decals
            elif fmt in (0x0c, 0x02, 0x10):
                mat["alphaMode"] = "MASK"           # 1-bit alpha (DXT1, A1R5G5B5): cut-outs
        if lm >= 0:
            li = tex_for(lm, 1)
            mat["occlusionTexture"] = {"index": li, "texCoord": 1}
            mat.setdefault("extras", {})["lightmap"] = li
        gl["materials"].append(mat)
        big = len(pos) > 65535
        gl["meshes"][0]["primitives"].append({
            "attributes": {"POSITION": b.add("3f", pos, "VEC3", 5126, 34962, True),
                           "COLOR_0": b.add("4f", col, "VEC4", 5126, 34962),
                           "TEXCOORD_0": b.add("2f", uv0, "VEC2", 5126, 34962),
                           "TEXCOORD_1": b.add("2f", uv1, "VEC2", 5126, 34962)},
            "indices": b.add("I" if big else "H", [i for t in tris for i in t], "SCALAR",
                             5125 if big else 5123, 34963),
            "material": len(gl["materials"]) - 1})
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
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()
    files = [f for f in bfutil.list_bundles(args.inputs) if bfutil.platform_of(f) == "xbox"]
    ok = err = 0
    for f in files:
        try:
            r = export(f, args.o, not args.no_write)
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        if r:
            ok += 1
            print("%s: %d sectors, %d vertices, %d triangles, %d textures, %d light maps on %d vertices, %d water patches, %d plants, %d sky faces, %d cloud layers, weather: %s" % (
                (os.path.basename(f),) + r))
    print("== %d worlds exported, %d errors" % (ok, err))


if __name__ == "__main__":
    main()
