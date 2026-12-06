"""Export the PS2 character models (bundle tag 100 / front-end 1050, "YO22") as glTF 2.0
(skeleton, skinning, texture, animations - same output as chars.py for the Xbox) and OBJ.

    python -I tools/formats/ps2chars.py [-o DIR] [--no-write] <bundle | folder | ps2 | all> ...

PS2 character model (docs/formats.md, "Characters", PS2); the data is used in place
(CYoPS2Graphics::loadObjectGeom 0x106a70 only checks "YO22"):
  +0x08 u16 mesh size (quadwords) | +0x10 u16 mesh start (quadwords) | +0x12 u16 start of a
  second, untextured mesh (V4-16 x, y, z, bone: the shadow-volume mesh) | +0x18 4 x {u16
  count, u16 quadword offset} (shadow-volume tables) | +0x2c float3 modulation colour (0.5 or
  1.0) | +0x40 float3 origin | +0x50 float3 scale (bounding box / 32767).
  ClNoamPs2UcodeInterface::render (0x285e10) sends mesh start..+size as one DMA REF packet to
  VIF1: STCYCL / BASE / OFFSET / ITOP, then per batch UNPACK V4-32 GIF tag (NLOOP vertices,
  REGS ST, RGBAQ, XYZF2) + UNPACK V3-16 (signed) 4 vectors per vertex + MSCNT:
    (qx, qy, qz)        position = origin + q * scale  (q 0..32767)
    (w, 4*b0, 4*b1)     weight of bone b0 (4096 = 1.0); bone b1 = rest (b1 = -1: one bone)
    (s, t, adc)         UV x 4096; adc 0x8000 = no triangle (strip start)
    (nx, ny, nz)        normal (not unit length)
  Bones are skeleton indices (no palette). Triangle strips. One texture for the whole model
  (object record +0x4c; +0x50 = optional second / specular texture).
Checks: positions, UVs, bones and weights equal the Xbox model's.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import anims  # noqa: E402
import bfutil  # noqa: E402
import chars  # noqa: E402
import gltf  # noqa: E402
import ps2geom  # noqa: E402
import textures  # noqa: E402

MODEL_TAGS = (100, 1050)


class PS2Model:
    """Same interface as chars.XboxModel: parts, vertices(part) -> 12 floats (x, y, z, nx,
    ny, nz, u, v, register0, weight0, register1, weight1; register = 3 x bone), and strip(part)
    -> here already a triangle list (pass `lambda t: t` as the strips-to-triangles function)."""

    def __init__(self, b):
        if b[:4] != b"YO22":
            raise ValueError("not a PS2 model (%r)" % bytes(b[:4]))
        qwc, = struct.unpack_from("<H", b, 0x8)
        start, = struct.unpack_from("<H", b, 0x10)
        org = struct.unpack_from("<3f", b, 0x40)
        sc = struct.unpack_from("<3f", b, 0x50)
        words = list(struct.unpack_from("<%dI" % (4 * qwc), b, 16 * start))
        self.verts, self.tris, self.batches = [], [], 0
        strip = []          # one strip over all batches: the GS vertex queue carries over
        for vn, vl, num, _addr, data in ps2geom.vif_unpacks(words):
            if (vn, vl) != (2, 1) or num % 4:
                continue
            raw = struct.pack("<%dI" % len(data), *data)
            hw = struct.unpack_from("<%dh" % (3 * num), raw)
            for k in range(0, 3 * num, 12):
                r = hw[k:k + 12]
                pos = tuple(org[c] + r[c] * sc[c] for c in range(3))
                w = r[3] / 4096.0
                bone0, bone1 = r[4] // 4, r[5] // 4
                f = pos + (r[9], r[10], r[11], r[6] / 4096.0, r[7] / 4096.0,
                           3.0 * bone0, w, 3.0 * max(bone1, 0), (1 - w) if bone1 >= 0 else 0.0)
                self.verts.append(f)
                strip.append((pos, None, None, r[8] & 0x8000 != 0))
            self.batches += 1
        for i, j, l in ps2geom.strip_triangles(strip):
            if strip[i][0] in (strip[j][0], strip[l][0]) or strip[j][0] == strip[l][0]:
                continue
            self.tris.append((i, j, l))
        if not self.verts:
            raise ValueError("no vertices")
        bones = {int(f[8]) // 3 for f in self.verts} | {int(f[10]) // 3 for f in self.verts if f[11] > 0}
        self.parts = [dict(nv=len(self.verts), palette={k: k for k in bones})]

    def vertices(self, part):
        return iter(self.verts)

    def strip(self, part):
        return self.tris


stats = {"animated": 0, "anims": 0, "other": 0}


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    by_hash = {a.hash: a for a in assets if a.hash}
    links = chars.actor_links(assets)
    odir = os.path.join(outdir, os.path.basename(path).replace(".", "_"))
    n = 0
    for a in assets:
        if a.tag not in MODEL_TAGS:
            continue
        if bytes(a.data[:4]) != b"YO22":
            stats["other"] += 1
            continue
        m = PS2Model(bytes(a.data))
        name, animh, texs = links.get(a.hash, ("model_%08x" % a.hash, 0, [0, 0]))
        name = "".join(c if c.isalnum() or c in "_-" else "_" for c in name) or "model"
        th = texs[0]
        png = None
        if th in by_hash and write:
            ta = by_hash[th]
            t = textures.info_at(ta.data, 0)
            if t:
                png = "%s_%08x.png" % (name, th)
                os.makedirs(odir, exist_ok=True)
                bfutil.write_png(os.path.join(odir, png), t["w"], t["h"], textures.decode(ta.data, t))
        aset = None
        if animh in by_hash and by_hash[animh].tag in anims.ANIM_TAGS:
            aset = anims.AnimSet(bytes(by_hash[animh].data))
            used = max(m.parts[0]["palette"])
            if used >= aset.nbones:
                raise ValueError("%s uses bone %d, skeleton has %d" % (name, used, aset.nbones))
            stats["animated"] += 1
            stats["anims"] += len(aset.anims)
        if write:
            os.makedirs(odir, exist_ok=True)
            gltf.write(os.path.join(odir, name), name, m, aset, [png], lambda t: t)
            obj = ["# %s PS2 model %08x\nmtllib %s.mtl\nusemtl %s\n" % (
                os.path.basename(path), a.hash, name, name)]
            for f in m.verts:
                obj.append("v %.5f %.5f %.5f\nvn %.5f %.5f %.5f\nvt %.5f %.5f\n" % (
                    f[0], f[1], f[2], f[3], f[4], f[5], f[6], 1 - f[7]))
            for i, j, l in m.tris:
                obj.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (i + 1, i + 1, i + 1, j + 1, j + 1, j + 1,
                                                          l + 1, l + 1, l + 1))
            with open(os.path.join(odir, name + ".obj"), "w") as f:
                f.write("".join(obj))
            with open(os.path.join(odir, name + ".mtl"), "w") as f:
                f.write("newmtl %s\nKd 1 1 1\n%s" % (name, "map_Kd %s\n" % png if png else ""))
        n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/ps2chars")
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()
    files = [f for f in bfutil.list_bundles(args.inputs) if bfutil.platform_of(f) == "ps2"]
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
    print("== %d bundles, %d models (%d with skeleton + animations, %d animations), %d not YO22, %d errors" % (
        len(files), total, stats["animated"], stats["anims"], stats["other"], err))


if __name__ == "__main__":
    main()
