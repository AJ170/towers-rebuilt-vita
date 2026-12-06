"""PS2 geometry packets (VIF / DMA, data for the VU1 renderer): parser for the world draw
data (and the same packet style elsewhere).

A world leaf's draw data (PS2 "PSWB" world, node +0x48): {u32 n, ..., +0x10 offset of n
x 12-byte entries {u32 texture, u32 ?, u32 offset of a DMA chain}}. The chain (DMA source
chain tags: id 1 CNT = qwc quadwords of data follow, 5 CALL = a shared set-up chain (GS
state), 6 RET / 7 END = end) carries VIF commands; the geometry is in UNPACK V3-32
blocks: first vector = a GIF tag (NLOOP = vertex count, REGS = ST, RGBAQ, XYZF2), then
per vertex three vectors:
    (x, y, z)  (s, t, flags)  (r, g, b)
flags 0x8000 = GS ADC: the vertex does not draw a triangle (the first two of each strip);
otherwise it closes a triangle with the two vertices before it (triangle strips).
Colours are on the GS scale (128 = 1.0).
"""
import struct

VIF_SIZES = {0x20: 1, 0x30: 4, 0x31: 4}            # STMASK, STROW, STCOL: extra words


def _f(w):
    return struct.unpack("<f", struct.pack("<I", w))[0]


def vif_unpacks(words):
    """Yield (vn, vl, num, addr, [words]) for every UNPACK in a VIF word stream."""
    i = 0
    n = len(words)
    cl = wl = 1
    while i < n:
        code = words[i]
        cmd = (code >> 24) & 0x7f
        num = (code >> 16) & 0xff
        imm = code & 0xffff
        i += 1
        if cmd >= 0x60:                               # UNPACK
            vn, vl = (cmd >> 2) & 3, cmd & 3
            num = num or 256
            bits = (32 >> vl) * (vn + 1)              # bits per vector
            # with cl >= wl every vector is written; (cl < wl filling is not used here)
            nwords = (num * bits + 31) // 32
            yield vn, vl, num, imm & 0x3ff, words[i:i + nwords]
            i += nwords
        elif cmd == 0x01:                             # STCYCL
            cl, wl = imm & 0xff, (imm >> 8) & 0xff
        elif cmd in VIF_SIZES:
            i += VIF_SIZES[cmd]
        elif cmd == 0x4a:                             # MPG
            i += 2 * (num or 256)
        elif cmd in (0x50, 0x51):                     # DIRECT / DIRECTHL: imm quadwords
            i += 4 * (imm or 65536)
        # NOP, OFFSET, BASE, ITOP, STMOD, MSKPATH3, MARK, FLUSH*, MSCAL*, MSCNT: no data


def dma_chain(buf, off, limit=1 << 20):
    """Walk a DMA source chain at buf[off]; return the VIF words of its CNT packets (the
    tag's own two VIF code slots included). CALLs are skipped (shared GS set-up)."""
    words = []
    p = off
    for _ in range(limit):
        lo, hi = struct.unpack_from("<QQ", buf, p)
        qwc = lo & 0xffff
        tid = (lo >> 28) & 7
        vif = [hi & 0xffffffff, hi >> 32]
        if tid == 1:                                  # CNT
            words += vif
            words += list(struct.unpack_from("<%dI" % (4 * qwc), buf, p + 16))
            p += 16 + 16 * qwc
        elif tid == 5:                                # CALL: data after the tag, then go on
            words += vif
            words += list(struct.unpack_from("<%dI" % (4 * qwc), buf, p + 16))
            p += 16 + 16 * qwc
        elif tid in (6, 7):                           # RET / END
            words += vif
            words += list(struct.unpack_from("<%dI" % (4 * qwc), buf, p + 16))
            break
        else:
            raise ValueError("DMA tag id %d at 0x%x" % (tid, p))
    return words


def strips(words, layout="world"):
    """-> list of batches, each a list of vertices (pos, st, extra, adc) from the UNPACK
    V3-32 GIF blocks of a VIF stream. layout "world": (x, y, z) (s, t, flags) (r, g, b),
    extra = colour; "prop": (x, y, z) (nx, ny, nz) (s, t, flags), extra = normal."""
    out = []
    for vn, vl, num, addr, data in vif_unpacks(words):
        if vn != 2 or vl != 0 or num < 4:
            continue
        nloop = data[0] & 0x7fff
        nreg = (data[1] >> 28) or 16
        if nreg != 3 or 1 + 3 * nloop > num:
            continue
        verts = []
        for k in range(nloop):
            q = 3 + 9 * k
            v = [_f(x) for x in data[q:q + 9]]
            if layout == "world":
                pos, st, extra, fl = v[0:3], (v[3], v[4]), v[6:9], data[q + 5]
            else:
                pos, extra, st, fl = v[0:3], v[3:6], (v[6], v[7]), data[q + 8]
            verts.append((tuple(pos), st, tuple(extra), fl & 0x8000 != 0))
        out.append(verts)
    return out


def strip_triangles(verts):
    """Triangles of a GS strip: every non-ADC vertex closes (i-2, i-1, i); the winding
    alternates from the last restart (ADC vertex). The GS keeps its vertex queue across GIF
    tags, so a strip may continue into the next batch (characters): pass the vertices of
    all those batches as one list."""
    tris = []
    k = 0
    for i in range(len(verts)):
        if verts[i][3]:
            k = 0
            continue
        if i >= 2:
            a, b, c = i - 2, i - 1, i
            tris.append((a, b, c) if k % 2 == 0 else (b, a, c))
        k += 1
    return tris
