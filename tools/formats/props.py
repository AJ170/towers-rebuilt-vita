"""Export the static props (bundle tag 200 / front-end 1200, 1300; Xbox "prxb") as OBJ + MTL
+ PNG, and place them in the level.

    python -I tools/formats/props.py [-o DIR] [--no-write] <bundle | folder | xbox | all> ...

Output per bundle DIR/<bundle>/:
  <prop name or hash>.obj/.mtl/.png  every prop on its own (prop space)
  placed_props.obj/.mtl              every placed prop moved to its place - scenery (object
                                     type 7 "propObj"), weapons lying in the level (type 22,
                                     same layout; the ones at 0, 0, 0 are given out by scripts)
                                     and siege ladders (type 24): load it together with
                                     out/world/<bundle>/world.obj (same coordinates).

Xbox prop ("prxb" v3, PS2 ClStaticPropData::loadFromMemory 0x203f70 for the common part):
  +4 u32 3 | +8 u32 size | +0xc u32 part count | +0x10 u32 part record offsets[count] |
  +0x90 the prop's box (8 corners x float4), +0x110 float radius?, +0x114 float 1,
  +0x118 u32 ?, +0x11c u32 GPU data block offset | part records (0xec bytes):
    +0 12 floats (part bounds / normals), +0x30 8 box corners (float4), +0xb0 float,
    +0xb4 u32 vertex count, +0xb8 u32 index count, +0xc0 u32 vertex offset (in the data
    block), +0xcc u32 vertex bytes, +0xd0 0x10000, +0xd4 u32 index offset (= vertex offset
    + vertex bytes), +0xe0 u32 index bytes
  vertex (32 bytes): float x, y, z | float nx, ny, nz | float u, v ; indices: u16 triangle
  strip per part (stitched with repeated indices), relative to the part's first vertex.
Object records: type 7 "propObj" = {type, name length, char name[32], +0x28 float pos[3],
  +0x34 float rot[3] (radians; only Z is used in the shipped levels), +0x40 prop hash,
  +0x44 second prop hash (shared, e.g. debris), +0x50 texture hash}. Other object types
  (heroes, weapons, breakables) also name props followed by their texture.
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

PROP_TAGS = (200, 1200, 1300)


class XboxProp:
    def __init__(self, b):
        if b[:4] != b"prxb" or struct.unpack_from("<I", b, 4)[0] != 3:
            raise ValueError("not an Xbox prop (%r)" % bytes(b[:4]))
        self.b = b
        n = struct.unpack_from("<I", b, 0xc)[0]
        self.parts = []
        if n == 0:
            return
        base = struct.unpack_from("<I", b, 0x11c)[0]
        for o in struct.unpack_from("<%dI" % n, b, 0x10):
            nv, ni = struct.unpack_from("<II", b, o + 0xb4)
            vo = struct.unpack_from("<I", b, o + 0xc0)[0]
            vbytes = struct.unpack_from("<I", b, o + 0xcc)[0]
            io = struct.unpack_from("<I", b, o + 0xd4)[0]
            ibytes = struct.unpack_from("<I", b, o + 0xe0)[0]
            if vbytes != 32 * nv or ibytes != 2 * ni or base + io + ibytes > len(b):
                raise ValueError("part record at 0x%x inconsistent" % o)
            # +0: 3 x 3 rows + translation: the part's place in the prop - used only when the
            # prop is a destroyed model (each part = one debris piece); intact props are
            # drawn with their vertices as stored
            m = struct.unpack_from("<12f", b, o)
            self.parts.append(dict(nv=nv, ni=ni, vo=base + vo, io=base + io, m=m))

    def vertices(self, part):
        for i in range(part["nv"]):
            yield struct.unpack_from("<8f", self.b, part["vo"] + 32 * i)

    def strip(self, part):
        return list(struct.unpack_from("<%dH" % part["ni"], self.b, part["io"]))


def prop_links(assets, by_hash):
    """prop hash -> (name, texture hash, priority; placed propObj names win), and the list of placed props
    [(prop hash, texture hash, name, pos, rot, scale)] from the object records.
    Object types (CYoGameData::loadObjectInstance, PS2 0x119ab0): 7 scenery and 22 weapon ->
    CreateProp 0x115640: +0x28 pos, +0x34 rot (rad), +0x40 prop, +0x44 second prop (the
    destroyed model of breakables), +0x50 texture; 24 siege ladder -> createSiegeLadder
    0x112850: +0x28 pos, +0x34 rot, +0x40 scale, +0x4c float, +0x50 prop, +0x54 texture."""
    links, placed = {}, []
    props = {a.hash for a in assets if a.tag in PROP_TAGS}
    for a in assets:
        if a.tag != 500 or a.size < 0x48:
            continue
        b = bytes(a.data)
        typ, nl = struct.unpack_from("<II", b, 0)
        name = b[8:8 + min(nl, 32)].split(b"\0")[0].decode("latin-1")
        for o in range(0x28, len(b) - 3, 4):
            ph = struct.unpack_from("<I", b, o)[0]
            if ph not in props:
                continue
            tex = 0
            for q in range(o + 4, min(o + 0x20, len(b) - 3), 4):
                v = struct.unpack_from("<I", b, q)[0]
                if v in by_hash and by_hash[v].tag == 300:
                    tex = v
                    break
            prio = 2 if (typ == 7 and o == 0x40) else 1 if o == 0x40 else 0
            cur = links.get(ph)
            if cur is None or prio > cur[2] or (prio == cur[2] and not cur[1] and tex):
                links[ph] = (name, tex, prio)
        if typ in (7, 22) and len(b) >= 0x54:
            ph = struct.unpack_from("<I", b, 0x40)[0]
            pos = struct.unpack_from("<3f", b, 0x28)
            if ph in props and (typ == 7 or pos != (0.0, 0.0, 0.0)):
                placed.append((ph, struct.unpack_from("<I", b, 0x50)[0], name,
                               pos, struct.unpack_from("<3f", b, 0x34), (1.0, 1.0, 1.0)))
        elif typ == 24 and len(b) >= 0x58:
            ph = struct.unpack_from("<I", b, 0x50)[0]
            if ph in props:
                placed.append((ph, struct.unpack_from("<I", b, 0x54)[0], name,
                               struct.unpack_from("<3f", b, 0x28), struct.unpack_from("<3f", b, 0x34),
                               struct.unpack_from("<3f", b, 0x40)))
    return links, placed


def destroyed_links(assets):
    """Breakable props: [(destroyed model hash, texture hash, name, pos, rot, scale)] from the
    type 7 / 22 records whose +0x44 names a second prop (ClProp +0x584 -> +0x5c4, the model
    whose parts become the debris pieces)."""
    out = []
    props = {a.hash for a in assets if a.tag in PROP_TAGS}
    for a in assets:
        if a.tag != 500 or a.size < 0x54:
            continue
        b = bytes(a.data)
        typ, nl = struct.unpack_from("<II", b, 0)
        if typ not in (7, 22):
            continue
        dh = struct.unpack_from("<I", b, 0x44)[0]
        pos = struct.unpack_from("<3f", b, 0x28)
        if dh in props and (typ == 7 or pos != (0.0, 0.0, 0.0)):
            name = b[8:8 + min(nl, 32)].split(b"\0")[0].decode("latin-1")
            out.append((dh, struct.unpack_from("<I", b, 0x50)[0], name + "_destroyed", pos,
                        struct.unpack_from("<3f", b, 0x34), (1.0, 1.0, 1.0)))
    return out


def stage_links(assets):
    """Damage-stage models: [(model hash, texture, name, pos, rot, scale)] from the type 7 / 22
    records' +0x5c / +0x60 / +0x64 (ClProp +0x578-0x580; ClProp::checkForBreakage 0x226340
    picks stage 0-2 from the health thresholds of the prop's enemy-database record)."""
    out = []
    props = {a.hash for a in assets if a.tag in PROP_TAGS}
    for a in assets:
        if a.tag != 500 or a.size < 0x68:
            continue
        b = bytes(a.data)
        typ, nl = struct.unpack_from("<II", b, 0)
        if typ not in (7, 22):
            continue
        name = b[8:8 + min(nl, 32)].split(bytes([0]))[0].decode("latin-1")
        for k, sh in enumerate(struct.unpack_from("<3I", b, 0x5c)):
            if sh in props:
                out.append((sh, struct.unpack_from("<I", b, 0x50)[0], "%s_stage%d" % (name, k),
                            struct.unpack_from("<3f", b, 0x28), struct.unpack_from("<3f", b, 0x34),
                            (1.0, 1.0, 1.0)))
    return out


stats = {"destroyed": 0, "stages": 0}


def _clean(s):
    return "".join(c if c.isalnum() or c in "_-" else "_" for c in s) or "prop"


def _rot(rx, ry, rz):
    """Rotation matrix (column vectors) Rz * Ry * Rx."""
    cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
    return [[cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx],
            [sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx],
            [-sy, cy * sx, cy * cx]]


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    by_hash = {a.hash: a for a in assets if a.hash}
    links, placed = prop_links(assets, by_hash)
    odir = os.path.join(outdir, os.path.basename(path).replace(".", "_"))
    pngs = {}

    def png_for(th):
        if not th or th not in by_hash or not write:
            return None
        if th not in pngs:
            ta = by_hash[th]
            t = textures.info_at(ta.data, 0)
            pngs[th] = "tex_%08x.png" % th
            os.makedirs(odir, exist_ok=True)
            bfutil.write_png(os.path.join(odir, pngs[th]), t["w"], t["h"], textures.decode(ta.data, t))
        return pngs[th]

    models = {}
    names = set()
    for a in assets:
        if a.tag not in PROP_TAGS:
            continue
        p = XboxProp(bytes(a.data))
        models[a.hash] = p
        nm, th, _ = links.get(a.hash, ("prop_%08x" % a.hash, 0, 0))
        nm = _clean(nm)
        if nm in names:
            nm = "%s_%08x" % (nm, a.hash)
        names.add(nm)
        obj = ["# %s prop %08x\nmtllib %s.mtl\nusemtl m\n" % (os.path.basename(path), a.hash, nm)]
        base = 1
        for part in p.parts:
            for f in p.vertices(part):
                obj.append("v %.5f %.5f %.5f\nvn %.5f %.5f %.5f\nvt %.5f %.5f\n" % (
                    f[0], f[1], f[2], f[3], f[4], f[5], f[6], 1 - f[7]))
            for i, j, k in world.triangles(3, p.strip(part)):
                if max(i, j, k) >= part["nv"]:
                    raise ValueError("prop %08x: index outside part" % a.hash)
                i, j, k = i + base, j + base, k + base
                obj.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i, i, i, j, j, j, k, k, k))
            base += part["nv"]
        if write:
            os.makedirs(odir, exist_ok=True)
            png = png_for(th)
            with open(os.path.join(odir, nm + ".mtl"), "w") as f:
                f.write("newmtl m\nKd 1 1 1\n" + ("map_Kd %s\n" % png if png else ""))
            with open(os.path.join(odir, nm + ".obj"), "w") as f:
                f.write("".join(obj))
    # placed props (intact) and the destroyed models of breakables
    def write_placed(fname, entries, pieces):
        """pieces: apply each part's matrix first (destroyed models: the debris pieces start
        at their part matrices, ClProp::Init 0x227440 / getSubObjectMatrix)."""
        obj = ["# %s %s\nmtllib %s.mtl\n" % (os.path.basename(path), fname, fname)]
        mats = {}
        base = 1
        for ph, th, nm, pos, rot, sc in entries:
            p = models[ph]
            r = _rot(*rot)
            mat = "tex_%08x" % th
            mats[mat] = png_for(th)
            obj.append("o %s\nusemtl %s\n" % (_clean(nm), mat))
            for part in p.parts:
                m = part["m"]
                for f in p.vertices(part):
                    q, nq = f[0:3], f[3:6]
                    if pieces:      # row vectors: v * R + t
                        q = [q[0] * m[i] + q[1] * m[3 + i] + q[2] * m[6 + i] + m[9 + i] for i in range(3)]
                        nq = [nq[0] * m[i] + nq[1] * m[3 + i] + nq[2] * m[6 + i] for i in range(3)]
                    v = [sum(r[i][k] * q[k] * sc[k] for k in range(3)) + pos[i] for i in range(3)]
                    n = [sum(r[i][k] * nq[k] / (sc[k] or 1) for k in range(3)) for i in range(3)]
                    obj.append("v %.5f %.5f %.5f\nvn %.5f %.5f %.5f\nvt %.5f %.5f\n" % (
                        v[0], v[1], v[2], n[0], n[1], n[2], f[6], 1 - f[7]))
                for i, j, k in world.triangles(3, p.strip(part)):
                    i, j, k = i + base, j + base, k + base
                    obj.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i, i, i, j, j, j, k, k, k))
                base += part["nv"]
        if write and entries:
            with open(os.path.join(odir, fname + ".mtl"), "w") as f:
                for m, png in sorted(mats.items()):
                    f.write("newmtl %s\nKd 1 1 1\n%s" % (m, "map_Kd %s\n" % png if png else ""))
            with open(os.path.join(odir, fname + ".obj"), "w") as f:
                f.write("".join(obj))

    write_placed("placed_props", placed, False)
    destroyed = [e for e in destroyed_links(assets) if e[0] in models and models[e[0]].parts]
    write_placed("placed_props_destroyed", destroyed, True)
    stats["destroyed"] += len(destroyed)
    stages = [e for e in stage_links(assets) if e[0] in models and models[e[0]].parts]
    write_placed("placed_props_damaged", stages, False)
    stats["stages"] += len(stages)
    return len(models), len(placed), sum(1 for h in models if links.get(h, ("", 0, 0))[1])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/world")
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()
    files = [f for f in bfutil.list_bundles(args.inputs) if bfutil.platform_of(f) == "xbox"]
    tp = tpl = ttx = err = 0
    for f in files:
        try:
            n, pl, tx = export(f, args.o, not args.no_write)
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        tp, tpl, ttx = tp + n, tpl + pl, ttx + tx
        print("%s: %d props (%d with a texture), %d placed" % (os.path.basename(f), n, tx, pl))
    print("== %d bundles, %d props (%d with a texture), %d placed, %d errors" % (len(files), tp, ttx, tpl, err))


if __name__ == "__main__":
    main()
