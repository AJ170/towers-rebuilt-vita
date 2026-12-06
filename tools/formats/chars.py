"""Export the character models (bundle tag 100 / front-end 1050, Xbox " XBG   7") as glTF 2.0
(skeleton, skinning, texture and every animation of the character's animation set) and as
OBJ + MTL (bind pose); textures as PNG.

    python -I tools/formats/chars.py [-o DIR] [--no-write] <bundle | folder | xbox | all> ...

Output: DIR/<bundle>/<object name or model hash>.gltf/.bin/.obj/.mtl (one set per model; the
name is the first object record that uses it, e.g. frodoObj, aragornHeroObj, RW1). Open the
.gltf in Blender (File > Import > glTF 2.0) to play the animations ("anim<slot>").

Xbox character model (docs/formats.md, "Characters"):
  +0 " XBG   7" | +8 u32 size | +0xc u32 vertex data offset | +0x2c u32 part count |
  +0x30 parts, each {u32 vertex count, u32 0, u32 (runtime), u32 0, 0, 0, u32 index count,
    u32 index offset (from this field), u32 palette size n, n x {u8 bone, u8 slot}}
    (0x24 + 2n bytes, next part 4-byte aligned)
  vertices (all parts, in order; 48 bytes): float x, y, z | float nx, ny, nz | float u, v |
    float register0, weight0, register1, weight1  (register = 3 x palette slot: the bone
    matrix's vertex shader constant)
  indices: per part one u16 triangle strip (stitched with repeated indices), relative to
    the part's first vertex
  then (at the front of the file) a shadow-volume mesh: {u32 nv, u32 ?, u32 ntri,
    u32 tri offset, u32 nedge, u32 edge offset}, nv x {float3, u32 bone}, ...
Object records (tag 500) of actors: +0x44 model hash, +0x48 animation set hash (tag 150),
+0x4c / +0x50 texture hashes (tag 300) for part 0 / 1.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import anims  # noqa: E402
import bfutil  # noqa: E402
import gltf  # noqa: E402
import textures  # noqa: E402
import world  # noqa: E402

MODEL_TAGS = (100, 1050)


class XboxModel:
    def __init__(self, b):
        if b[:8] != b" XBG   7":
            raise ValueError("not an Xbox model (%r)" % bytes(b[:8]))
        self.b = b
        vo = struct.unpack_from("<I", b, 0xc)[0]
        nparts = struct.unpack_from("<I", b, 0x2c)[0]
        if not 1 <= nparts <= 16:
            raise ValueError("part count %d" % nparts)
        self.parts = []
        p = 0x30
        for _ in range(nparts):
            nv = struct.unpack_from("<I", b, p)[0]
            ni, irel, nb = struct.unpack_from("<III", b, p + 0x18)
            pal = list(b[p + 0x24:p + 0x24 + 2 * nb])
            palette = {pal[2 * k + 1]: pal[2 * k] for k in range(nb)}    # slot -> bone
            self.parts.append(dict(nv=nv, vo=vo, ni=ni, io=p + 0x1c + irel, palette=palette))
            if vo + 48 * nv > len(b) or p + 0x1c + irel + 2 * ni > len(b):
                raise ValueError("part outside the model")
            vo += 48 * nv
            p = (p + 0x24 + 2 * nb + 3) & ~3

    def vertices(self, part):
        for i in range(part["nv"]):
            f = struct.unpack_from("<12f", self.b, part["vo"] + 48 * i)
            yield f

    def strip(self, part):
        return list(struct.unpack_from("<%dH" % part["ni"], self.b, part["io"]))


def actor_links(assets):
    """model hash -> (object name, anim hash, [texture hashes]) from the object records."""
    links = {}
    for a in assets:
        if a.tag != 500 or a.size < 0x58:
            continue
        b = bytes(a.data)
        mh = struct.unpack_from("<I", b, 0x44)[0]
        if mh in links:
            continue
        nl = struct.unpack_from("<I", b, 4)[0]
        name = b[8:8 + min(nl, 64)].split(b"\0")[0].decode("latin-1")
        anim, t0, t1 = struct.unpack_from("<III", b, 0x48)
        links[mh] = (name, anim, [t0, t1])
    return links


stats = {"animated": 0, "anims": 0}


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    by_hash = {a.hash: a for a in assets if a.hash}
    links = actor_links(assets)
    odir = os.path.join(outdir, os.path.basename(path).replace(".", "_"))
    n = 0
    for a in assets:
        if a.tag not in MODEL_TAGS:
            continue
        m = XboxModel(bytes(a.data))
        name, animh, texs = links.get(a.hash, ("model_%08x" % a.hash, 0, [0, 0]))
        name = "".join(c if c.isalnum() or c in "_-" else "_" for c in name) or "model"
        obj = ["# %s model %08x, %d parts\nmtllib %s.mtl\n" % (os.path.basename(path), a.hash, len(m.parts), name)]
        mtl = []
        pngs = []
        base = 1
        for k, part in enumerate(m.parts):
            th = texs[k] if k < len(texs) and texs[k] in by_hash else texs[0]
            obj.append("g part%d\nusemtl %s_p%d\n" % (k, name, k))
            mtl.append("newmtl %s_p%d\nKd 1 1 1\n" % (name, k))
            if th in by_hash and write:
                ta = by_hash[th]
                t = textures.info_at(ta.data, 0)
                png = "%s_%08x.png" % (name, th)
                pngs.append(png)
                mtl.append("map_Kd %s\n" % png)
                os.makedirs(odir, exist_ok=True)
                bfutil.write_png(os.path.join(odir, png), t["w"], t["h"], textures.decode(ta.data, t))
            if len(pngs) <= k:
                pngs.append(None)
            for f in m.vertices(part):
                obj.append("v %.5f %.5f %.5f\nvn %.5f %.5f %.5f\nvt %.5f %.5f\n" % (
                    f[0], f[1], f[2], f[3], f[4], f[5], f[6], 1 - f[7]))
            for i, j, l in world.triangles(3, m.strip(part)):
                if max(i, j, l) >= part["nv"]:
                    raise ValueError("index outside part")
                i, j, l = i + base, j + base, l + base
                obj.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i, i, i, j, j, j, l, l, l))
            base += part["nv"]
        aset = None
        if animh in by_hash and by_hash[animh].tag in anims.ANIM_TAGS:
            aset = anims.AnimSet(bytes(by_hash[animh].data))
            used = max([b for part in m.parts for b in part["palette"].values()] + [0])
            if used >= aset.nbones:
                raise ValueError("%s uses bone %d, skeleton has %d" % (name, used, aset.nbones))
            for an in list(aset.anims.values())[:2]:
                err = gltf.verify(aset, an, an.end * 0.5)
                if err > 1e-3:
                    raise ValueError("%s: glTF pose differs from the animation (%.4f)" % (name, err))
            stats["animated"] += 1
            stats["anims"] += len(aset.anims)
        if write:
            os.makedirs(odir, exist_ok=True)
            gltf.write(os.path.join(odir, name), name, m, aset, pngs,
                       lambda st: world.triangles(3, st))
            with open(os.path.join(odir, name + ".obj"), "w") as f:
                f.write("".join(obj))
            with open(os.path.join(odir, name + ".mtl"), "w") as f:
                f.write("".join(mtl))
        n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/chars")
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()
    files = [f for f in bfutil.list_bundles(args.inputs) if bfutil.platform_of(f) == "xbox"]
    total = err = 0
    for f in files:
        try:
            n = export(f, args.o, not args.no_write)
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        total += n
        print("%s: %d models" % (os.path.basename(f), n))
    print("== %d bundles, %d models (%d with skeleton + animations, %d animations), %d errors" % (
        len(files), total, stats["animated"], stats["anims"], err))


if __name__ == "__main__":
    main()
