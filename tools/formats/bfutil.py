"""Shared helpers for the format tools: read a .BF? bundle's asset table, list bundles,
write PNG files (no external packages).

Bundle layout (src/game/bundle.c): u32 9, u32 table offset T, assets..., at T: u32 count,
count x {u32 tag, u32 offset from file start, u32 name hash}. An asset's size is the distance
to the next asset offset (or to T).
"""
import os
import struct
import zlib

# the extracted discs: <repo>/disc/ps2/files and <repo>/disc/xbox (or LOTR_DISC=<folder holding ps2/ and xbox/>)
_DISC = os.environ.get("LOTR_DISC") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "disc")
PS2_ROOT = os.path.normpath(os.path.join(_DISC, "ps2", "files"))
XBOX_ROOT = os.path.normpath(os.path.join(_DISC, "xbox"))


class Asset:
    __slots__ = ("index", "tag", "offset", "size", "hash", "data")

    def __init__(self, index, tag, offset, size, h, data):
        self.index, self.tag, self.offset, self.size, self.hash = index, tag, offset, size, h
        self.data = data          # memoryview of the asset bytes

    def __repr__(self):
        return "Asset(#%d tag=%d off=0x%x size=%d hash=%08x)" % (
            self.index, self.tag, self.offset, self.size, self.hash)


def read_bundle(path):
    """Return (file bytes, [Asset]) for a .BF? bundle."""
    d = open(path, "rb").read()
    if len(d) < 12 or struct.unpack_from("<I", d, 0)[0] != 9:
        raise ValueError("%s: not a bundle" % path)
    t = struct.unpack_from("<I", d, 4)[0]
    n = struct.unpack_from("<I", d, t)[0]
    raw = [struct.unpack_from("<3I", d, t + 4 + 12 * i) for i in range(n)]
    ends = sorted(set(r[1] for r in raw) | {t})
    nxt = {ends[i]: ends[i + 1] for i in range(len(ends) - 1)}
    mv = memoryview(d)
    out = []
    for i, (tag, off, h) in enumerate(raw):
        end = nxt.get(off, t)
        out.append(Asset(i, tag, off, end - off, h, mv[off:end]))
    return d, out


def platform_of(path):
    """'ps2' or 'xbox', from the folder the file sits in."""
    p = os.path.abspath(path).lower()
    return "xbox" if os.sep + "xbox" + os.sep in p or "/xbox/" in p else "ps2"


def list_bundles(args):
    """Expand files / folders / the words 'ps2', 'xbox', 'all' into bundle paths."""
    out = []
    for a in args:
        if a in ("ps2", "all"):
            for sub in ("WORLDS", "UI"):
                out += list_bundles([os.path.join(PS2_ROOT, sub)])
        if a in ("xbox", "all"):
            for sub in ("Worlds", "UI"):
                out += list_bundles([os.path.join(XBOX_ROOT, sub)])
        if a in ("ps2", "xbox", "all"):
            continue
        if os.path.isdir(a):
            out += sorted(os.path.join(a, f) for f in os.listdir(a) if f.lower()[-4:-1] == ".bf")
        else:
            out.append(a)
    return out


def write_png(path, width, height, rgba):
    """Write 8-bit RGBA pixels (bytes, row-major, top row first) as PNG."""
    stride = width * 4
    raw = b"".join(b"\x00" + bytes(rgba[y * stride:(y + 1) * stride]) for y in range(height))

    def chunk(kind, body):
        c = kind + body
        return struct.pack(">I", len(body)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)
