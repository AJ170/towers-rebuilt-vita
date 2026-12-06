"""Decode the game's textures (PS2 "pb" / Xbox "xb" headers) and export them as PNG.

    python -I tools/formats/textures.py [options] <bundle | folder | ps2 | xbox | all> ...
        -o DIR       output folder (default out/textures)
        --no-write   decode everything but write no files (a check run)
        --all-copies write a texture again even if identical bytes were already written

Textures come from two places in a bundle (docs/formats.md):
  * assets whose data starts with a texture header: tags 300 (level textures), 350/351/352
    (UI / HUD), 1150/1151/1250/1350 (front-end), 1400 (decals);
  * texture headers embedded in the world asset (tag 0): the world's own surfaces, sky dome,
    clouds, water. They are found by scanning the world image for valid headers.

PS2 header ("ClPbi", 0x80 bytes, version 4; PS2 load__5ClPbiFPCc / initialize__5ClPbiFv):
  +0 'pb' u16 4 | +4 u32 data size | +8 u16 width | +10 u16 height | +0xc u32 PixFmt
  +0x1c u8 mip count | +0x1d u8 palette count | +0x20 u32 mip offsets[7] | +0x80 palette
  (PixFmt 4 only: count x 256 x RGBA32 in the GS CSM1 order; we use the first) | +0x58 u32 upload PixFmt |
  then the pixels: linear, except PixFmt 4 with upload PixFmt 0 (most world textures),
  whose 8-bit pixels are pre-arranged in the GS PSMCT32 page layout.
  PixFmt (PixFmt_to_SCE_GS_PSM_table @0x35e400): 0 CT32, 1 CT24, 2 CT16, 3/4/7/10 T8, 5/6/8 T4.
  Alpha is GS style: 0x80 = opaque.
Xbox header (0x80 bytes, version 5):
  +0 'xb' u16 5 | +4 u32 width | +8 u32 height | +0xc u32 engine format | +0x30 u32 data
  offset (from the header; inside the world: from the world's texture data block) | +0x38 u32 the
  D3D8 (NV2A) texture Format word: bits 8-15 = X_D3DFMT, 16-19 mip levels, 20-23 log2 width,
  24-27 log2 height | +0x40 u32 data size | pixels (all mips). Non-DXT formats are
  swizzled (Morton order).
"""
import argparse
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

TEXTURE_TAGS = {300, 350, 351, 352, 1150, 1151, 1250, 1350, 1400}

# ---------------------------------------------------------------- PS2


def _ps2_alpha(a):
    return 255 if a >= 0x80 else (a * 255 + 64) >> 7


_PS2_A = bytes(_ps2_alpha(a) for a in range(256))


def ps2_info(buf, p=0, strict=False):
    """Return a dict for a valid PS2 texture header at buf[p], else None. strict (used when
    scanning): also require power-of-two sizes."""
    if len(buf) < p + 0x80 or buf[p:p + 4] != b"pb\x04\x00":
        return None
    size, w, h, fmt = struct.unpack_from("<IHHI", buf, p + 4)
    nmip, haspal = buf[p + 0x1c], buf[p + 0x1d]
    if not (w and h and w <= 2048 and h <= 2048 and fmt < 12 and 1 <= nmip <= 7):
        return None
    if strict and (w & (w - 1) or h & (h - 1)):
        return None
    mip0 = struct.unpack_from("<I", buf, p + 0x20)[0]
    pal = 0x400 * haspal if fmt == 4 else 0        # haspal = number of 256-colour palettes
    bpp2 = {0: 8, 1: 6, 2: 4, 3: 2, 4: 2, 7: 2, 10: 2, 5: 1, 6: 1, 8: 1}.get(fmt)  # half-bytes
    if bpp2 is None:
        return None
    pix = p + 0x80 + pal + mip0
    need = w * h * bpp2 // 2
    if pix + need > len(buf) or 0x80 + size > len(buf) - p + 0x80:
        return None
    upfmt = struct.unpack_from("<I", buf, p + 0x58)[0]
    return dict(platform="ps2", w=w, h=h, fmt=fmt, upfmt=upfmt, mips=nmip, pal=p + 0x80 if pal else None,
                pix=pix, hdr=p, size=size, npal=haspal if pal else 0, name="ps2fmt%d" % fmt)


def _unswizzle_csm1(pal):
    """GS CSM1 order -> linear: inside each group of 32 entries, swap entries 8-15/16-23."""
    out = list(pal)
    for base in range(0, 256, 32):
        out[base + 8:base + 16], out[base + 16:base + 24] = pal[base + 16:base + 24], pal[base + 8:base + 16]
    return out


_t8_cache = {}


_BLOCK = [[0, 1, 4, 5, 16, 17, 20, 21], [2, 3, 6, 7, 18, 19, 22, 23],
          [8, 9, 12, 13, 24, 25, 28, 29], [10, 11, 14, 15, 26, 27, 30, 31]]
_COLW32 = [0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15]
_COLW8 = [[0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13,
           2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15,
           8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5,
           10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7],
          [8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5,
           10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7,
           0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13,
           2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15]]
_COLB8 = ([0] * 8 + [2] * 8) * 2 + ([1] * 8 + [3] * 8) * 2


def _gs_addr32(x, y, pages_per_row):
    """Word address of PSMCT32 pixel (x, y) (page 64x32, 2048 words)."""
    page = (y >> 5) * pages_per_row + (x >> 6)
    px, py = x & 63, y & 31
    return (page * 2048 + _BLOCK[py >> 3][px >> 3] * 64 + ((py & 7) >> 1) * 16
            + _COLW32[(py & 1) * 8 + (px & 7)])


def _gs_addr8(x, y, pages_per_row):
    """Byte address of PSMT8 pixel (x, y) (page 128x64, 2048 words)."""
    page = (y >> 6) * pages_per_row + (x >> 7)
    px, py = x & 127, y & 63
    by, bx = py & 15, px & 15
    col = by >> 2
    i = (by & 3) * 16 + bx
    word = page * 2048 + _BLOCK[py >> 4][px >> 4] * 64 + col * 16 + _COLW8[col & 1][i]
    return word * 4 + _COLB8[i]


def _unswizzle8_table(w, h):
    """PSMT8 pixels pre-arranged so that the game uploads them as a (w/2 x h/2) PSMCT32
    image: emulate the GS memory - write the 32-bit image, read it back as 8-bit.
    table[linear 8-bit index] = byte index in the stored data."""
    if (w, h) in _t8_cache:
        return _t8_cache[(w, h)]
    ppr = max(1, w // 128)
    w32, h32 = w // 2, h // 2
    word_to_lin = {}
    for y in range(h32):
        for x in range(w32):
            word_to_lin[_gs_addr32(x, y, ppr)] = y * w32 + x
    tab = []
    for y in range(h):
        for x in range(w):
            a = _gs_addr8(x, y, ppr)
            tab.append(word_to_lin.get(a >> 2, 0) * 4 + (a & 3))
    _t8_cache[(w, h)] = tab
    return tab


def ps2_decode(buf, t):
    w, h, fmt, p = t["w"], t["h"], t["fmt"], t["pix"]
    n = w * h
    if fmt == 0:
        src = buf[p:p + 4 * n]
        out = bytearray(src)
        out[3::4] = bytes(src[3::4]).translate(_PS2_A)
        return bytes(out)
    if fmt == 1:
        src = buf[p:p + 3 * n]
        out = bytearray(b"\xff" * (4 * n))
        out[0::4], out[1::4], out[2::4] = src[0::3], src[1::3], src[2::3]
        return bytes(out)
    if fmt == 2:
        px = struct.unpack_from("<%dH" % n, buf, p)
        out = bytearray(4 * n)
        for i, v in enumerate(px):
            r, g, b = v & 31, (v >> 5) & 31, (v >> 10) & 31
            out[4 * i:4 * i + 4] = bytes(((r << 3) | (r >> 2), (g << 3) | (g >> 2),
                                          (b << 3) | (b >> 2), 255 if v & 0x8000 else 0))
        return bytes(out)
    if fmt in (3, 4, 7, 10) and t["pal"] is None:
        # 8-bit without its own palette (PixFmt 3, e.g. 04BALIN1 / 21ORTH2 world): the game
        # supplies a palette at draw time; export the indices as grey levels.
        src = bytes(buf[p:p + n])
        out = bytearray(4 * n)
        out[0::4] = out[1::4] = out[2::4] = src
        out[3::4] = b"\xff" * n
        return bytes(out)
    if fmt in (3, 4, 7, 10):
        pal = [bytes(buf[t["pal"] + 4 * i:t["pal"] + 4 * i + 3]) + bytes((_PS2_A[buf[t["pal"] + 4 * i + 3]],))
               for i in range(256)]
        pal = _unswizzle_csm1(pal)
        idx = bytes(buf[p:p + n])
        if t["upfmt"] == 0 and w >= 16 and h >= 4:          # stored as 32-bit GS blocks
            idx = bytes(idx[j] for j in _unswizzle8_table(w, h))
        return b"".join(pal[i] for i in idx)
    raise ValueError("PS2 PixFmt %d not supported" % fmt)


# ---------------------------------------------------------------- Xbox

XFMT = {0x00: "L8", 0x01: "AL8", 0x02: "A1R5G5B5", 0x03: "X1R5G5B5", 0x04: "A4R4G4B4",
        0x05: "R5G6B5", 0x06: "A8R8G8B8", 0x07: "X8R8G8B8", 0x0b: "P8", 0x0c: "DXT1",
        0x0e: "DXT3", 0x0f: "DXT5", 0x10: "LIN_A1R5G5B5", 0x11: "LIN_R5G6B5",
        0x12: "LIN_A8R8G8B8", 0x13: "LIN_L8", 0x19: "A8", 0x1a: "A8L8", 0x1e: "LIN_X8R8G8B8"}
_BPP = {0x00: 1, 0x01: 1, 0x02: 2, 0x03: 2, 0x04: 2, 0x05: 2, 0x06: 4, 0x07: 4, 0x10: 2,
        0x11: 2, 0x12: 4, 0x13: 1, 0x19: 1, 0x1a: 2, 0x1e: 4}


def xbox_info(buf, p=0, base=None):
    """base: where the +0x30 data offset counts from (default: the header itself)."""
    if len(buf) < p + 0x80 or buf[p:p + 4] != b"xb\x05\x00":
        return None
    w, h, efmt = struct.unpack_from("<III", buf, p + 4)
    word = struct.unpack_from("<I", buf, p + 0x38)[0]
    size = struct.unpack_from("<I", buf, p + 0x40)[0]
    xf = (word >> 8) & 0xff
    if not (w and h and w <= 4096 and h <= 4096) or xf not in XFMT:
        return None
    if xf not in (0x10, 0x11, 0x12, 0x13, 0x1e):          # swizzled/compressed: log2 sizes
        if (1 << ((word >> 20) & 15)) != w or (1 << ((word >> 24) & 15)) != h:
            return None
    pix = (p if base is None else base) + struct.unpack_from("<I", buf, p + 0x30)[0]
    if pix + size > len(buf):
        return None
    return dict(platform="xbox", w=w, h=h, fmt=xf, efmt=efmt, mips=(word >> 16) & 15, pal=None,
                pix=pix, hdr=p, size=size, name=XFMT[xf])


_swz_cache = {}


def _swizzle_table(w, h):
    """Index table: linear pixel i -> swizzled pixel index (NV2A Morton order)."""
    key = (w, h)
    if key in _swz_cache:
        return _swz_cache[key]
    xm = ym = 0
    bit = mbit = 1
    while bit < w or bit < h:
        if bit < w:
            xm |= mbit
            mbit <<= 1
        if bit < h:
            ym |= mbit
            mbit <<= 1
        bit <<= 1

    def spread(v, mask):
        r, b = 0, 1
        m = mask
        while m:
            low = m & -m
            if v & b:
                r |= low
            b <<= 1
            m &= m - 1
        return r

    xs = [spread(x, xm) for x in range(w)]
    ys = [spread(y, ym) for y in range(h)]
    tab = [ys[y] | xs[x] for y in range(h) for x in range(w)]
    _swz_cache[key] = tab
    return tab


def _c565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def _dxt_colors(c0, c1, four):
    a, b = _c565(c0), _c565(c1)
    if four:
        return [a + (255,), b + (255,),
                tuple((2 * a[i] + b[i]) // 3 for i in range(3)) + (255,),
                tuple((a[i] + 2 * b[i]) // 3 for i in range(3)) + (255,)]
    return [a + (255,), b + (255,), tuple((a[i] + b[i]) // 2 for i in range(3)) + (255,), (0, 0, 0, 0)]


def _dxt_decode(buf, p, w, h, kind):
    out = bytearray(4 * w * h)
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    bs = 8 if kind == 0x0c else 16
    cache = {}
    for by in range(bh):
        for bx in range(bw):
            q = p + (by * bw + bx) * bs
            alpha = None
            if kind == 0x0f:
                a0, a1 = buf[q], buf[q + 1]
                bits = int.from_bytes(buf[q + 2:q + 8], "little")
                if a0 > a1:
                    ap = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                else:
                    ap = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
                alpha = [ap[(bits >> (3 * i)) & 7] for i in range(16)]
                q += 8
            elif kind == 0x0e:
                bits = int.from_bytes(buf[q:q + 8], "little")
                alpha = [((bits >> (4 * i)) & 15) * 17 for i in range(16)]
                q += 8
            c0, c1, idx = struct.unpack_from("<HHI", buf, q)
            key = (c0, c1, kind == 0x0c and c0 <= c1)
            pal = cache.get(key)
            if pal is None:
                pal = cache[key] = _dxt_colors(c0, c1, not key[2])
            for i in range(16):
                y, x = by * 4 + (i >> 2), bx * 4 + (i & 3)
                if x >= w or y >= h:
                    continue
                c = pal[(idx >> (2 * i)) & 3]
                o = 4 * (y * w + x)
                out[o:o + 3] = bytes(c[:3])
                out[o + 3] = c[3] if alpha is None else alpha[i]
    return bytes(out)


def xbox_decode(buf, t):
    w, h, xf, p = t["w"], t["h"], t["fmt"], t["pix"]
    if xf in (0x0c, 0x0e, 0x0f):
        return _dxt_decode(buf, p, w, h, xf)
    bpp = _BPP.get(xf)
    if bpp is None:
        raise ValueError("Xbox format %s not supported" % t["name"])
    n = w * h
    src = bytes(buf[p:p + bpp * n])
    if xf not in (0x10, 0x11, 0x12, 0x13, 0x1e):
        tab = _swizzle_table(w, h)
        if bpp == 1:
            src = bytes(src[j] for j in tab)
        else:
            src = b"".join(src[bpp * j:bpp * j + bpp] for j in tab)
    out = bytearray(4 * n)
    if bpp == 4:                                   # B G R A in memory
        out[0::4], out[1::4], out[2::4], out[3::4] = src[2::4], src[1::4], src[0::4], src[3::4]
        if xf in (0x07, 0x1e):
            out[3::4] = b"\xff" * n
    elif xf in (0x19,):                            # A8: white with alpha
        out[0::4] = out[1::4] = out[2::4] = b"\xff" * n
        out[3::4] = src
    elif xf in (0x00, 0x13):                       # L8
        out[0::4] = out[1::4] = out[2::4] = src
        out[3::4] = b"\xff" * n
    elif xf == 0x01:                               # AL8: same value in all channels
        out[0::4] = out[1::4] = out[2::4] = out[3::4] = src
    elif xf == 0x1a:                               # A8L8
        out[0::4] = out[1::4] = out[2::4] = src[0::2]
        out[3::4] = src[1::2]
    else:                                          # 16-bit formats
        for i, v in enumerate(struct.unpack("<%dH" % n, src)):
            if xf in (0x05, 0x11):
                r, g, b, a = _c565(v) + (255,)
            elif xf == 0x04:
                r, g, b, a = ((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17, (v >> 12) * 17
            else:                                  # 1555
                r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
                r, g, b = (r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2)
                a = 255 if (v & 0x8000 or xf in (0x03,)) else 0
            out[4 * i:4 * i + 4] = bytes((r, g, b, a))
    return bytes(out)


# ---------------------------------------------------------------- bundle level


def info_at(buf, p=0):
    return ps2_info(buf, p) or xbox_info(buf, p)


def decode(buf, t):
    return ps2_decode(buf, t) if t["platform"] == "ps2" else xbox_decode(buf, t)


def find_textures(path):
    """Yield (label, asset, buffer, info) for every texture in a bundle."""
    _, assets = bfutil.read_bundle(path)
    for a in assets:
        buf = a.data
        if a.tag in TEXTURE_TAGS:
            t = info_at(buf, 0)
            if t is None:
                raise ValueError("%s asset #%d tag %d: no texture header" % (path, a.index, a.tag))
            yield "%d_%08x" % (a.tag, a.hash), a, buf, t
        elif a.tag == 0:
            # Scan the world image for embedded texture headers (4-byte aligned; Xbox ones sit at 8 mod 16).
            raw = bytes(buf)
            # Xbox: the world's texture table (header +0x40) = {count, 0, n, n, first header,
            # ?, end of headers, ?, pixel data base, ...}; table headers' +0x30 offsets count
            # from that base, all other headers' from themselves.
            xb_lo = xb_hi = xb_base = None
            if raw[:4] == b"XBWB":
                tab = struct.unpack_from("<I", raw, 0x40)[0]
                if tab and tab + 0x24 <= len(raw):
                    xb_lo, xb_hi, xb_base = (struct.unpack_from("<I", raw, tab + 0x10)[0],
                                             struct.unpack_from("<I", raw, tab + 0x18)[0],
                                             struct.unpack_from("<I", raw, tab + 0x20)[0])
            for magic in (b"pb\x04\x00", b"xb\x05\x00"):
                p = raw.find(magic)
                while p >= 0:
                    if p % 4:
                        t = None
                    elif magic[0] == 0x70:
                        t = ps2_info(raw, p, strict=True)
                    else:
                        t = xbox_info(raw, p, xb_base if xb_lo is not None and xb_lo <= p < xb_hi else None)
                    if t:
                        yield "world_%06x" % p, a, raw, t
                        p = raw.find(magic, p + 4)
                    else:
                        p = raw.find(magic, p + 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/textures")
    ap.add_argument("--no-write", action="store_true")
    ap.add_argument("--all-copies", action="store_true")
    args = ap.parse_args()
    seen = set()
    stats = {}
    errors = 0
    files = bfutil.list_bundles(args.inputs)
    for path in files:
        plat = bfutil.platform_of(path)
        base = os.path.basename(path)
        n = 0
        try:
            for label, a, buf, t in find_textures(path):
                key = (t["platform"], t["name"], t["w"], t["h"])
                stats[key] = stats.get(key, 0) + 1
                n += 1
                ident = (t["platform"], zlib.crc32(bytes(buf[t["hdr"]:t["hdr"] + 0x80])),
                         zlib.crc32(bytes(buf[t["pix"]:t["pix"] + t["size"]])))
                if ident in seen and not args.all_copies:
                    continue
                seen.add(ident)
                rgba = decode(buf, t)
                assert len(rgba) == 4 * t["w"] * t["h"]
                if not args.no_write:
                    name = "%s_%s_%dx%d.png" % (label, t["name"], t["w"], t["h"])
                    bfutil.write_png(os.path.join(args.o, plat, base.replace(".", "_"), name),
                                     t["w"], t["h"], rgba)
        except Exception as e:  # report and go on with the next bundle
            errors += 1
            print("ERROR %s: %s" % (path, e))
        print("%s %d textures" % (base, n))
    total = sum(stats.values())
    print("== %d bundles, %d textures (%d distinct decoded), %d errors" % (len(files), total, len(seen), errors))
    for k in sorted(stats):
        print("  %-5s %-14s %4dx%-4d %6d" % (k + (stats[k],)))


if __name__ == "__main__":
    main()
