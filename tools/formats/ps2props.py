"""Export the PS2 static props (bundle tag 200 / 1200 / 1300, "prps" v3) as OBJ + MTL + PNG,
and place them in the level (like props.py does for the Xbox).

    python -I tools/formats/ps2props.py [-o DIR] [--no-write] <bundle | folder | ps2 | all> ...

PS2 prop (ClStaticPropData::loadFromMemory 0x203f70): 0x100-byte header (+0xc part count),
part records (0x94 bytes each) from +0x100, then from +0x100 + (count x 0x94 rounded up
to 0x80) one DMA chain per part (ending with a RET tag) of VIF UNPACK V3-32 blocks
(ps2geom.py): GIF tag + per vertex (x, y, z) (nx, ny, nz) (s, t, ADC flag) - triangle strips,
no vertex colour (props are lit at run time). Textures and placement come from the object
records as on the Xbox (props.py).
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import props  # noqa: E402
import ps2geom  # noqa: E402
import textures  # noqa: E402

PROP_TAGS = (200, 1200, 1300)


def parts(b):
    if b[:4] != b"prps":
        raise ValueError("not a PS2 prop")
    n = struct.unpack_from("<I", b, 0xc)[0]
    size = struct.unpack_from("<I", b, 8)[0]
    p = 0x100 + ((n * 0x94 + 0x7f) // 0x80) * 0x80
    out = []
    while len(out) < n and p < size:
        start = p
        # walk one chain: find its end (RET / END tag) to know where the next starts
        while True:
            lo = struct.unpack_from("<Q", b, p)[0]
            qwc, tid = lo & 0xffff, (lo >> 28) & 7
            p += 16 + 16 * qwc
            if tid in (6, 7) or tid not in (1, 5):
                break
        # the GS vertex queue carries over between the batches of a part: one strip per part
        out.append([sum(ps2geom.strips(ps2geom.dma_chain(b, start), "prop"), [])])
    return out


def part_matrices(b):
    """Each part record's +0 matrix (12 floats), records of 0x94 bytes from +0x100."""
    n = struct.unpack_from("<I", b, 0xc)[0]
    return [struct.unpack_from("<12f", b, 0x100 + 0x94 * k) for k in range(n)]


def export(path, outdir, write=True):
    _, assets = bfutil.read_bundle(path)
    by_hash = {a.hash: a for a in assets if a.hash}
    links, placed = props.prop_links(assets, by_hash)
    odir = os.path.join(outdir, os.path.basename(path).replace(".", "_"))
    pngs = {}

    def png_for(th):
        if not th or th not in by_hash or not write:
            return None
        if th not in pngs:
            ta = by_hash[th]
            t = textures.info_at(ta.data, 0)
            if not t:
                return None
            pngs[th] = "tex_%08x.png" % th
            os.makedirs(odir, exist_ok=True)
            bfutil.write_png(os.path.join(odir, pngs[th]), t["w"], t["h"], textures.decode(ta.data, t))
        return pngs[th]

    def geometry(batches_by_part, xf=None):
        vs, fs = [], []
        for batches in batches_by_part:
            for verts in batches:
                b0 = len(vs)
                for pos, st, nrm, _adc in verts:
                    if xf:
                        pos, nrm = xf(pos, nrm)
                    vs.append((pos, nrm, st))
                for a, c, d in ps2geom.strip_triangles(verts):
                    pa, pc, pd = verts[a][0], verts[c][0], verts[d][0]
                    if pa == pc or pc == pd or pa == pd:
                        continue
                    fs.append((a + b0, c + b0, d + b0))
        return vs, fs

    def obj_text(vs, fs, base):
        out = []
        for (x, y, z), (nx, ny, nz), (s, t) in vs:
            out.append("v %.5f %.5f %.5f\nvn %.5f %.5f %.5f\nvt %.5f %.5f\n" % (x, y, z, nx, ny, nz, s, 1 - t))
        for a, c, d in fs:
            a, c, d = a + base, c + base, d + base
            out.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (a, a, a, c, c, c, d, d, d))
        return out

    models, names = {}, set()
    for a in assets:
        if a.tag not in PROP_TAGS:
            continue
        m = parts(bytes(a.data))
        models[a.hash] = m
        nm, th, _ = links.get(a.hash, ("prop_%08x" % a.hash, 0, 0))
        nm = props._clean(nm)
        if nm in names:
            nm = "%s_%08x" % (nm, a.hash)
        names.add(nm)
        if write:
            os.makedirs(odir, exist_ok=True)
            vs, fs = geometry(m)
            png = png_for(th)
            with open(os.path.join(odir, nm + ".mtl"), "w") as f:
                f.write("newmtl m\nKd 1 1 1\n" + ("map_Kd %s\n" % png if png else ""))
            with open(os.path.join(odir, nm + ".obj"), "w") as f:
                f.write("".join(["# %s PS2 prop %08x\nmtllib %s.mtl\nusemtl m\n" % (
                    os.path.basename(path), a.hash, nm)] + obj_text(vs, fs, 1)))
    def write_placed(fname, entries, pieces):
        """pieces: first apply each part's matrix (part record +0: 3 x 3 rows + translation,
        as on the Xbox) - the destroyed models' debris pieces at their starting places."""
        obj = ["# %s %s (PS2)\nmtllib %s.mtl\n" % (os.path.basename(path), fname, fname)]
        mats = {}
        base = 1
        for ph, th, nm, pos, rot, sc in entries:
            r = props._rot(*rot)
            pm = part_matrices(bytes(by_hash[ph].data))
            vs, fs = [], []
            for k, batches in enumerate(models[ph]):
                m = pm[k] if pieces else None

                def xf(q, n, r=r, pos=pos, sc=sc, m=m):
                    if m:
                        q = [q[0] * m[i] + q[1] * m[3 + i] + q[2] * m[6 + i] + m[9 + i] for i in range(3)]
                        n = [n[0] * m[i] + n[1] * m[3 + i] + n[2] * m[6 + i] for i in range(3)]
                    return ([sum(r[i][j] * q[j] * sc[j] for j in range(3)) + pos[i] for i in range(3)],
                            [sum(r[i][j] * n[j] / (sc[j] or 1) for j in range(3)) for i in range(3)])
                v2, f2 = geometry([batches], xf)
                fs += [(a + len(vs), b + len(vs), c + len(vs)) for a, b, c in f2]
                vs += v2
            mat = "tex_%08x" % th
            mats[mat] = png_for(th)
            obj.append("o %s\nusemtl %s\n" % (props._clean(nm), mat))
            obj += obj_text(vs, fs, base)
            base += len(vs)
        if write and entries:
            with open(os.path.join(odir, fname + ".mtl"), "w") as f:
                for m, png in sorted(mats.items()):
                    f.write("newmtl %s\nKd 1 1 1\n%s" % (m, "map_Kd %s\n" % png if png else ""))
            with open(os.path.join(odir, fname + ".obj"), "w") as f:
                f.write("".join(obj))

    write_placed("placed_props", placed, False)
    write_placed("placed_props_destroyed",
                 [e for e in props.destroyed_links(assets) if e[0] in models and models[e[0]]], True)
    write_placed("placed_props_damaged",
                 [e for e in props.stage_links(assets) if e[0] in models and models[e[0]]], False)
    nv = sum(len(v) for m in models.values() for bs in m for v in bs)
    return len(models), len(placed), nv


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/ps2world")
    ap.add_argument("--no-write", action="store_true")
    a = ap.parse_args()
    files = [f for f in bfutil.list_bundles(a.inputs) if bfutil.platform_of(f) == "ps2"]
    tp = tpl = err = 0
    for f in files:
        try:
            n, pl, nv = export(f, a.o, not a.no_write)
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        tp, tpl = tp + n, tpl + pl
        print("%s: %d props (%d vertices), %d placed" % (os.path.basename(f), n, nv, pl))
    print("== %d bundles, %d props, %d placed, %d errors" % (len(files), tp, tpl, err))


if __name__ == "__main__":
    main()
