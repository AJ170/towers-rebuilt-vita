"""Export a PS2 level's world geometry (bundle tag 0, "PSWB") as OBJ + MTL + PNG.

    python -I tools/formats/ps2world.py [-o DIR] [--no-write] <bundle | folder | ps2 | all> ...

Writes DIR/<bundle>/world.obj, world.mtl and the textures used. Same coordinates as the Xbox
export (world.py). Data (docs/formats.md, "World", PS2):
  header as on the Xbox (sectors +0x30, nodes, leaves); +0x38 texture containers (16 bytes
  each: {u32 ?, u32 texture header offset (pbi), 2 more slots}).
  leaf draw data: {u32 n, ..., +0x10 offset of n x {u32 flags (0 / 8 / 9 / 0xc),
  u32 texture index, u32 DMA chain offset}}; the chain's geometry is decoded by ps2geom.py
  (VIF UNPACK V3-32 blocks: GIF tag + (x, y, z) (s, t, ADC flag) (r, g, b) per vertex,
  triangle strips; colours 128 = 1.0).
Checks: vertex total = header +0x84; non-degenerate triangles = header +0x88 (within a few);
the vertices are the same as the Xbox world's (positions, texture numbers; Xbox v = -t;
Xbox colour = 2 x PS2 colour).
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import ps2geom  # noqa: E402
import textures  # noqa: E402

u32 = lambda b, o, n=1: (struct.unpack_from("<%dI" % n, b, o) if n > 1 else struct.unpack_from("<I", b, o)[0])  # noqa: E731


def leaves(w, sector):
    out, stack = [], [u32(w, sector + 0x40)]
    while stack:
        n = stack.pop()
        if not n:
            continue
        kids = u32(w, n + 0x20, 8)
        stack.extend(reversed(kids[:min(u32(w, n + 0x44), 8)]))
        if u32(w, n + 0x48):
            out.append(u32(w, n + 0x48))
    return out


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    wa = [a for a in assets if a.tag == 0]
    if not wa:
        return None
    w = bytes(wa[0].data)
    if w[:4] != b"PSWB":
        raise ValueError("not a PS2 world")
    nsect, ntex = u32(w, 0x10), u32(w, 0x18)
    tc = u32(w, 0x38)
    name = os.path.basename(path).replace(".", "_")
    odir = os.path.join(outdir, name)
    obj = ["# %s PS2 world\nmtllib world.mtl\n" % os.path.basename(path)]
    used = set()
    base = 1
    nv = ntri = 0
    for si in range(nsect):
        sec = u32(w, u32(w, 0x30) + 4 * si)
        obj.append("o %s\n" % w[sec:sec + 16].split(b"\0")[0].decode("latin-1"))
        for dd in leaves(w, sec):
            tab = u32(w, dd + 0x10)
            for e in range(u32(w, dd)):
                flags, tex, chain = u32(w, tab + 12 * e, 3)
                used.add(tex)
                for verts in ps2geom.strips(ps2geom.dma_chain(w, chain)):
                    obj.append("usemtl tex%03d\n" % tex)
                    for (x, y, z), (s, t), (r, g, b), _adc in verts:
                        obj.append("v %.5f %.5f %.5f %.3f %.3f %.3f\nvt %.5f %.5f\n" % (
                            x, y, z, min(r / 128, 1), min(g / 128, 1), min(b / 128, 1), s, 1 - t))
                    for a, bb, c in ps2geom.strip_triangles(verts):
                        pa, pb, pc = verts[a][0], verts[bb][0], verts[c][0]
                        if pa == pb or pb == pc or pa == pc:
                            continue                  # degenerate strip joint
                        obj.append("f %d/%d %d/%d %d/%d\n" % (a + base, a + base, bb + base, bb + base,
                                                          c + base, c + base))
                        ntri += 1
                    base += len(verts)
                    nv += len(verts)
    if nv != u32(w, 0x84):
        raise ValueError("vertices %d != header %d" % (nv, u32(w, 0x84)))
    if write:
        os.makedirs(odir, exist_ok=True)
        mtl = []
        for tex in sorted(used):
            mtl.append("newmtl tex%03d\nKd 1 1 1\n" % tex)
            hdr = u32(w, tc + 16 * tex + 4) if tex < ntex else 0
            t = textures.ps2_info(w, hdr) if hdr else None
            if t:
                png = "ps2world_%06x_%s_%dx%d.png" % (hdr, t["name"], t["w"], t["h"])
                mtl.append("map_Kd %s\n" % png)
                if t["fmt"] in (0, 2, 4):
                    mtl.append("map_d %s\n" % png)
                if not os.path.exists(os.path.join(odir, png)):
                    bfutil.write_png(os.path.join(odir, png), t["w"], t["h"], textures.decode(w, t))
        with open(os.path.join(odir, "world.mtl"), "w") as f:
            f.write("".join(mtl))
        with open(os.path.join(odir, "world.obj"), "w") as f:
            f.write("".join(obj))
    return nsect, nv, ntri, len(used)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/ps2world")
    ap.add_argument("--no-write", action="store_true")
    a = ap.parse_args()
    files = [f for f in bfutil.list_bundles(a.inputs) if bfutil.platform_of(f) == "ps2"]
    ok = err = 0
    for f in files:
        try:
            r = export(f, a.o, not a.no_write)
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        if r:
            ok += 1
            print("%s: %d sectors, %d vertices, %d triangles, %d textures" % ((os.path.basename(f),) + r))
    print("== %d worlds exported, %d errors" % (ok, err))


if __name__ == "__main__":
    main()
