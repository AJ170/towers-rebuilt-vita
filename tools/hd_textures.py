"""Sharper textures: the small ones of the levels, the characters and the props enlarged with Real-ESRGAN, for the data folder's hd/*.htp.

    python tools/hd_textures.py prepare <folder> <level ...>|all     the small pictures with a border -> <folder>/in (what is there stays)
    realesrgan-ncnn-vulkan.exe -i <folder>/in -o <folder>/x4 -n realesrgan-x4plus -s 4
    python tools/hd_textures.py pack <folder> <level ...>|all <out>  one file a level: <out>/<level>.htp

With the user's GameCube HD pack, tools/hd_pack.py writes <folder>/x4 from the pack instead (Real-ESRGAN's where it has none).

The way is an earlier port's: the colours follow the original, what is see-through is
enlarged by itself. Only the larger sizes are stored (DXT1): from the original's size down the disc's own go on being used, so nothing changes
in the distance. A side of up to 64 becomes four times, up to 128 (characters and props: 256) twice as long.

Plants and other cut-outs (A1R5G5B5) and the pictures on the screen (A8R8G8B8, DXT5) have an outline of their own: it is enlarged like a
picture and held to the original's, so that nothing gets thicker or thinner. These are stored whole, with the smaller sizes: the cut-outs as DXT5
(on the Vita the disc's are unpacked to four bytes a pixel, so twice the size takes no more memory), the screen's as they are.

.htp: "HTP1", u32 count, then per texture u32 key, offset, bytes, factor + 256 x kind; kind 0: the sizes from the largest to twice the original
(DXT1), 1: all sizes as DXT5, 2: one size, B G R A. The key: FNV-1a of the original's whole pixel data. Game data: never in git.
"""
import glob
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT + "/tools/formats")
import textures  # noqa: E402

PAD = 16
FOLLOW = 0.7            # how closely (in the original's pixels) the colours follow the original


def key(raw):
    h = 0x811C9DC5
    for c in raw:
        h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h


def levels(names):
    all_ = sorted(os.path.basename(p)[:-4].lower() for p in glob.glob(ROOT + "/disc/xbox/Worlds/*.bfa"))
    return all_ if names == ["all"] else [n.lower() for n in names]


BIG = os.environ.get("HD_BIG") == "1"     # (a try: the levels' 128-wide textures four times as large too)


def factor(tag, w, h):
    s = max(w, h)
    return 4 if s <= (128 if BIG and tag == 0 else 64) else 2 if s <= (128 if tag == 0 else 256) else 1


def kind(tag, name, w, h):
    """how a texture is enlarged (see above); None: not at all"""
    if min(w, h) < 16 or max(w, h) > 256:
        return None
    if tag in (0, 300) and name == "DXT1" and factor(tag, w, h) > 1:
        return 0
    if tag in (0, 300) and name == "A1R5G5B5":
        return 1
    if tag == 350 and name in ("A8R8G8B8", "DXT5"):
        return 2
    return None


def wanted2(level):
    """the same for the plants, cut-outs and the screen's pictures: (kind, factor, RGBA of each size, raw)"""
    out = {}
    for lab, a, buf, t in textures.find_textures(ROOT + "/disc/xbox/Worlds/%s.bfa" % level):
        k = kind(a.tag, t["name"], t["w"], t["h"])
        if not k:
            continue
        raw = bytes(buf[t["pix"]:t["pix"] + t["size"]])
        if hash(raw) in out:
            continue
        sizes, at, w, h = [], t["pix"], t["w"], t["h"]
        for m in range(t["mips"] if k == 1 else 1):
            u = dict(t, w=w, h=h, pix=at, mips=1)
            sizes.append(np.frombuffer(bytes(textures.decode(buf, u)), np.uint8).reshape(h, w, 4).copy())
            at += w * h * 2
            w, h = max(w // 2, 1), max(h // 2, 1)
        out[hash(raw)] = (k, 2 if k == 2 or max(t["w"], t["h"]) > 64 else 4, sizes, raw)
    return out.values()


def wanted(level):
    """key -> (tag, decoded RGBA of the full size, raw mips) of a level's textures that are enlarged"""
    out = {}
    for lab, a, buf, t in textures.find_textures(ROOT + "/disc/xbox/Worlds/%s.bfa" % level):
        if kind(a.tag, t["name"], t["w"], t["h"]) != 0:
            continue
        raw = bytes(buf[t["pix"]:t["pix"] + t["size"]])
        k = hash(raw)
        if k not in out:
            out[k] = (a.tag, t["w"], t["h"], np.frombuffer(bytes(textures.decode(buf, t)), np.uint8).reshape(t["h"], t["w"], 4).copy(), raw)
    return out.values()


def holes(rgba):
    """(as xbtex_has_holes: a few dark pixels of solid pictures are stored as see-through too)"""
    return (rgba[..., 3] < 128).mean() > 1 / 12


def spread(rgba):
    rgb, a = rgba[..., :3].astype(np.float32), (rgba[..., 3:] > 127).astype(np.float32)
    if a.all() or not a.any():
        return rgba[..., :3]
    c, w = rgb * a, a
    for _ in range(max(rgba.shape)):
        if (w > 0).all():
            break
        s = sum(np.roll(np.roll(c, i, 0), j, 1) for i in (-1, 0, 1) for j in (-1, 0, 1))
        n = sum(np.roll(np.roll(w, i, 0), j, 1) for i in (-1, 0, 1) for j in (-1, 0, 1))
        new = (w == 0) & (n > 0)
        c = np.where(new, s / np.maximum(n, 1), c)
        w = np.where(new, 1, w)
    return np.where(a > 0, rgb, c).clip(0, 255).astype(np.uint8)


def base(rgba):
    return spread(rgba) if holes(rgba) else rgba[..., :3]


def wraps(rgb):
    f = rgb.astype(np.float32)
    inside = np.abs(np.diff(f, axis=0)).mean() + np.abs(np.diff(f, axis=1)).mean()
    return np.abs(f[0] - f[-1]).mean() + np.abs(f[:, 0] - f[:, -1]).mean() < 1.6 * inside + 6


def blur(a, sigma):
    r = int(sigma * 3 + 1)
    k = np.exp(-np.arange(-r, r + 1) ** 2 / (2 * sigma ** 2))
    k /= k.sum()
    for axis in (0, 1):
        a = sum(w * np.roll(a, i - r, axis) for i, w in enumerate(k))
    return a


def colours(k, rgba):
    """a cut-out's colour goes on past its edge (in some pictures it is black there); the screen's pictures have shadows: as they are"""
    return spread(rgba) if k == 1 else rgba[..., :3]


def modes(rgba):
    """up-down and left-right: whether the picture goes on at its other side"""
    f = rgba.astype(np.float32) * np.array([1, 1, 1, 0], np.float32) * (rgba[..., 3:] / 255.0) + rgba[..., 3:] * np.array([0, 0, 0, 1], np.float32)
    return ["wrap" if np.abs(f.take(0, i) - f.take(-1, i)).mean() < 1.6 * np.abs(np.diff(f, axis=i)).mean() + 3 else "edge" for i in (0, 1)]


def border(a, n, m):
    r = [(0, 0)] * (a.ndim - 1)
    return np.pad(np.pad(a, [(n, n)] + r, m[0]), [(0, 0), (n, n)] + r[1:], m[1])


def prepare2(folder, lv):
    n = 0
    for k, f, sizes, raw in wanted2(lv):
        p = "%s/in/%08x" % (folder, key(raw))
        c = p + ("_c.png" if k == 2 else ".png")
        if not os.path.exists(c):
            m = modes(sizes[0])
            Image.fromarray(border(colours(k, sizes[0]), PAD, m)).save(c)
            Image.fromarray(border(np.repeat(sizes[0][..., 3:], 3, 2), PAD, m)).save(p + "_a.png")
            n += 1
    return n


def held(small, big, k, m):
    """the enlarged picture, its large shapes moved back to the original's"""
    h, w = small.shape[:2]
    x = big.convert("RGB").crop((PAD * 4, PAD * 4, (PAD + w) * 4, (PAD + h) * 4)).resize((w * k, h * k), Image.LANCZOS)
    diff = border(small.astype(np.float32) - np.asarray(x.resize((w, h), Image.BOX), np.float32), 4, m)
    diff = blur(diff, FOLLOW)
    up = np.stack([np.asarray(Image.fromarray(diff[..., c].astype(np.float32)).resize(((w + 8) * k, (h + 8) * k), Image.BICUBIC)) for c in range(3)], -1)
    return np.clip(np.asarray(x, np.float32) + up[4 * k:-4 * k, 4 * k:-4 * k] + 0.5, 0, 255).astype(np.uint8)


def bigger(a, k, m, how=Image.BILINEAR):
    """a one-channel picture k times as large, as the graphics chip shows it close by"""
    v = Image.fromarray(border(a.astype(np.float32), 2, m))
    return np.asarray(v.resize((v.width * k, v.height * k), how))[2 * k:-2 * k, 2 * k:-2 * k]


def outline(soft, share, weight, m):
    """the cut-out's outline from a soft one. Some are drawn solid wherever they are not wholly see-through, some are faded in by it: so it
    covers as much as the original close by (share), and its average is the original's (weight)"""
    lo, hi = 0.0, 255.0
    for _ in range(11):
        t = (lo + hi) / 2
        lo, hi = (t, hi) if (bigger((soft > t) * 255.0, 2, m) > 2.55).mean() > share else (lo, t)
    t0, lo, hi = hi, hi, 400.0
    edge = lambda t1: np.where(soft > t0, np.clip(255 * (soft - t0) / max(t1 - t0, 1e-3), 24, 255), 0)
    for _ in range(11):
        t = (lo + hi) / 2
        lo, hi = (t, hi) if edge(t).mean() > weight else (lo, t)
    return (edge(hi) + 0.5).astype(np.uint8)


def enlarge2(folder, k, f, sizes, raw):
    """the sizes larger than the original's"""
    p, m = "%s/x4/%08x" % (folder, key(raw)), modes(sizes[0])
    rgb = held(colours(k, sizes[0]), Image.open(p + ("_c.png" if k == 2 else ".png")), f, m)
    a = held(np.repeat(sizes[0][..., 3:], 3, 2), Image.open(p + "_a.png"), f, m).astype(np.float32).mean(2)
    if k == 2:                  # (small and always there: half as sharp as the enlarger would have it)
        plain = np.dstack([bigger(sizes[0][..., c], f, m, Image.BICUBIC) for c in range(4)])
        return [np.clip((np.dstack([rgb, a]) + plain) / 2 + 0.5, 0, 255).astype(np.uint8)]
    share, weight = (bigger(sizes[0][..., 3], 8, m) > 2.55).mean(), sizes[0][..., 3].mean()
    soft = border(a, 8, m)
    soft = blur(soft[..., None], 0.5 * f)[8:-8, 8:-8, 0]
    out = []
    while rgb.shape[1] > sizes[0].shape[1]:
        out.append(np.dstack([rgb, outline(soft, share, weight, m)]))
        half = lambda v: (v[0::2, 0::2] + v[1::2, 0::2] + v[0::2, 1::2] + v[1::2, 1::2]) / 4
        rgb, soft = (half(rgb.astype(np.float32)) + 0.5).astype(np.uint8), half(soft)
    return out


def dxt5(rgba):
    h, w = rgba.shape[:2]
    if w < 4 or h < 4:
        rgba = np.pad(rgba, ((0, max(4 - h, 0)), (0, max(4 - w, 0)), (0, 0)), "edge")
        h, w = rgba.shape[:2]
    a = rgba[..., 3].reshape(h // 4, 4, w // 4, 4).transpose(0, 2, 1, 3).reshape(-1, 16).astype(np.int32)
    hi, lo = a.max(1), a.min(1)
    s = np.rint((hi[:, None] - a) * 7 / np.maximum(hi - lo, 1)[:, None]).astype(np.uint64)         # 0: the largest ... 7: the smallest
    i = np.where(s == 0, 0, np.where(s == 7, 1, s + 1)).astype(np.uint64)
    bits = (i << (3 * np.arange(16, dtype=np.uint64))).sum(1, dtype=np.uint64)
    out = np.zeros(len(a), np.dtype([("a0", "u1"), ("a1", "u1"), ("i", "u1", 6), ("c", "V8")]))
    out["a0"], out["a1"] = hi, lo
    out["i"] = np.stack([(bits >> np.uint64(8 * k)) & np.uint64(255) for k in range(6)], 1)
    out["c"] = np.frombuffer(dxt1(np.dstack([rgba[..., :3], np.full((h, w), 255, np.uint8)])), "V8")
    return out.tobytes()


def stored2(folder, k, f, sizes, raw):
    big = enlarge2(folder, k, f, sizes, raw)
    if k == 2:
        return big[0][..., [2, 1, 0, 3]].tobytes()
    return b"".join(dxt5(m) for m in big + sizes)


def prepare(folder, names):
    os.makedirs(folder + "/in", exist_ok=True)
    n = 0
    for lv in levels(names):
        for tag, w, h, rgba, raw in wanted(lv):
            p = "%s/in/%08x.png" % (folder, key(raw))
            if os.path.exists(p):
                continue
            rgb = base(rgba)
            Image.fromarray(np.pad(rgb, ((PAD, PAD), (PAD, PAD), (0, 0)), "wrap" if wraps(rgb) else "edge")).save(p)
            n += 1
        n += prepare2(folder, lv)
    print(n, "new pictures")


def enlarge(rgba, big, k):
    h, w = rgba.shape[:2]
    size = (w * k, h * k)
    x = big.convert("RGB").crop((PAD * 4, PAD * 4, (PAD + w) * 4, (PAD + h) * 4)).resize(size, Image.LANCZOS)
    diff = blur(base(rgba).astype(np.float32) - np.asarray(x.resize((w, h), Image.BOX), np.float32), FOLLOW)
    pad = np.pad(diff, ((4, 4), (4, 4), (0, 0)), "wrap")
    up = np.stack([np.asarray(Image.fromarray(pad[..., c].astype(np.float32)).resize(((w + 8) * k, (h + 8) * k), Image.BICUBIC)) for c in range(3)], -1)[4 * k:-4 * k, 4 * k:-4 * k]
    rgb = np.clip(np.asarray(x, np.float32) + up + 0.5, 0, 255).astype(np.uint8)
    a = np.full((h * k, w * k), 255, np.uint8)
    if holes(rgba):
        m = np.pad(rgba[..., 3].astype(np.float32), 4, "wrap")
        a = np.asarray(Image.fromarray(m).resize(((w + 8) * k, (h + 8) * k), Image.BICUBIC))[4 * k:-4 * k, 4 * k:-4 * k]
        a = np.where(a > 127, 255, 0).astype(np.uint8)
    return np.dstack([rgb, a])


def to565(c):
    c = np.clip(c, 0, 255)
    return np.stack([np.rint(c[:, 0] * 31 / 255), np.rint(c[:, 1] * 63 / 255), np.rint(c[:, 2] * 31 / 255)], -1).astype(np.int32)


def from565(q):
    return np.stack([(q[:, 0] << 3) | (q[:, 0] >> 2), (q[:, 1] << 2) | (q[:, 1] >> 4), (q[:, 2] << 3) | (q[:, 2] >> 2)], -1).astype(np.float32)


def fit(rgb, on, weights):
    """the two colours and the codes of each block: its long axis, then least squares. on: the pixels that count"""
    n = np.maximum(on.sum(1), 1)[:, None]
    mean = (rgb * on[..., None]).sum(1) / n
    x = (rgb - mean[:, None]) * on[..., None]
    _, vec = np.linalg.eigh(np.einsum("nij,nik->njk", x, x))
    axis = vec[:, :, 2]
    t = np.einsum("nij,nj->ni", x, axis)
    best = None
    lo, hi = np.where(on > 0, rgb.transpose(2, 0, 1), 255).min(2).T, np.where(on > 0, rgb.transpose(2, 0, 1), 0).max(2).T
    for e0, e1 in ((mean + axis * t.max(1)[:, None], mean + axis * t.min(1)[:, None]), (hi, lo)):
        for _ in range(5):
            q0, q1 = to565(e0), to565(e1)
            c0, c1 = from565(q0), from565(q1)
            pal = c0[:, None] * weights[None, :, None] + c1[:, None] * (1 - weights)[None, :, None]
            d = ((rgb[:, :, None] - pal[:, None]) ** 2).sum(-1)
            idx = d.argmin(-1)
            err = (np.take_along_axis(d, idx[..., None], -1)[..., 0] * on).sum(-1)
            if best is None:
                best = [q0.copy(), q1.copy(), idx.copy(), err.copy()]
            else:
                m = err < best[3]
                for k, v in enumerate((q0, q1, idx, err)):
                    best[k][m] = v[m]
            w = weights[idx] * on
            v = (1 - weights[idx]) * on
            aa, bb, ab = (w * w).sum(1), (v * v).sum(1), (w * v).sum(1)
            ax, bx = (w[..., None] * rgb).sum(1), (v[..., None] * rgb).sum(1)
            det = aa * bb - ab * ab
            ok = np.abs(det) > 1e-4
            det = np.where(ok, det, 1)
            e0 = np.where(ok[:, None], (ax * bb[:, None] - bx * ab[:, None]) / det[:, None], mean)
            e1 = np.where(ok[:, None], (bx * aa[:, None] - ax * ab[:, None]) / det[:, None], mean)
    q0, q1, idx, _ = best
    v0, v1 = [(q[:, 0] << 11) | (q[:, 1] << 5) | q[:, 2] for q in (q0, q1)]
    return v0, v1, idx


def dxt1(rgba):
    h, w = rgba.shape[:2]
    b = rgba.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    rgb, on = b[..., :3].astype(np.float32), (b[..., 3] > 127).astype(np.float32)
    v0, v1, idx = fit(rgb, on, np.array([1, 0, 2 / 3, 1 / 3], np.float32))
    swap = v0 < v1
    v0, v1 = np.where(swap, v1, v0), np.where(swap, v0, v1)
    idx = np.where(swap[:, None], np.array([1, 0, 3, 2])[idx], idx)
    idx = np.where((v0 == v1)[:, None], 0, idx)
    cut = on.min(1) == 0
    if cut.any():               # the blocks with holes: three colours (the first not larger) and nothing
        a0, a1, ci = fit(rgb[cut], on[cut], np.array([1, 0, 0.5], np.float32))
        s = a0 > a1
        a0, a1 = np.where(s, a1, a0), np.where(s, a0, a1)
        ci = np.where(s[:, None], np.array([1, 0, 2])[ci], ci)
        v0[cut], v1[cut], idx[cut] = a0, a1, np.where(on[cut] > 0, ci, 3)
    out = np.zeros(len(b), np.dtype([("c0", "<u2"), ("c1", "<u2"), ("i", "<u4")]))
    out["c0"], out["c1"] = v0, v1
    out["i"] = (idx.astype(np.uint32) << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
    return out.tobytes()


def pack(folder, names, out):
    os.makedirs(out, exist_ok=True)
    made = {}
    for lv in levels(names):
        head = []
        for tag, w, h, rgba, raw in wanted(lv):
            k, f = key(raw), factor(tag, w, h)
            if (k, f) not in made:
                p = "%s/x4/%08x.png" % (folder, k)
                if not os.path.exists(p):
                    continue
                m = enlarge(rgba, Image.open(p), f)
                d = b""
                while m.shape[1] > w:
                    d += dxt1(m)
                    a = m[..., 3:].astype(np.float32) / 255
                    half = lambda v: (v[0::2, 0::2] + v[1::2, 0::2] + v[0::2, 1::2] + v[1::2, 1::2]) / 4
                    rgb = np.where(half(a) > 0, half(m[..., :3] * a) / np.maximum(half(a), 1e-6), half(m[..., :3].astype(np.float32)))
                    m = np.dstack([np.clip(rgb + 0.5, 0, 255), np.where(half(a) >= 0.5, 255, 0)]).astype(np.uint8)
                made[k, f] = d
            head.append((k, f, made[k, f]))
        for kd, f, sizes, raw in wanted2(lv):
            k = key(raw)
            if not os.path.exists("%s/x4/%08x_a.png" % (folder, k)):
                continue
            if (k, f + 256 * kd) not in made:
                made[k, f + 256 * kd] = stored2(folder, kd, f, sizes, raw)
            head.append((k, f + 256 * kd, made[k, f + 256 * kd]))
        o = 8 + 16 * len(head)
        with open("%s/%s.htp" % (out, lv), "wb") as fo:
            fo.write(b"HTP1" + struct.pack("<I", len(head)))
            for k, f, d in sorted(head):
                fo.write(struct.pack("<4I", k, o, len(d), f))
                o += len(d)
            for k, f, d in sorted(head):
                fo.write(d)
        print(lv, len(head), "textures,", o // 1024, "KB")


if __name__ == "__main__":
    if sys.argv[1] == "prepare":
        prepare(sys.argv[2], sys.argv[3:])
    else:
        pack(sys.argv[2], sys.argv[3:-1], sys.argv[-1])
