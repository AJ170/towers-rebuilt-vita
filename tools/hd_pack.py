"""Sharper textures from the GameCube high-resolution pack ("GLOS69", The128ReBits' HD Texture Remaster, downloaded by the user).

    python tools/hd_pack.py index <GLOS69>                      each pack picture's 16 x 16 signature -> <GLOS69>/../index.npz
    python tools/hd_pack.py x4 <GLOS69> <esrgan folder> <folder> [level ...|all]
        the pictures tools/hd_textures.py pack reads (<folder>/x4/<key>.png, 4 x the texture with its border): the pack's where a texture
        has one, Real-ESRGAN's (<esrgan folder>/x4) where not. Then: python tools/hd_textures.py pack <folder> all <out>

The pack's names hash the GameCube's data: the textures are paired by look, as TooTawersRecomp does it (xboxrecomp nv2a_ultra.inc
ultra_pick, its tools/ultra_textures pairs.txt and recipe.txt for the pairs checked by eye; the texture's hash as its texc_hook makes it).
The pack and everything made from it are game data: never in git.
"""
import glob
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT + "/tools")
import hd_textures as H  # noqa: E402

S = 16
NAME = re.compile(r"tex1_(\d+)x(\d+)_(m_)?([0-9a-f]{16})_(\d+)(.*)\.(dds|png)$")
ERR_K = 4.0 / (256.0 * 3.5 * 3.5)
RECOMP = ROOT + "/recomp/TwoTowers-Recompiled-source.zip"


def sig(a):
    """the 16 x 16 average (R G B A), as ultra_sig"""
    h, w = a.shape[:2]
    out = np.zeros((S, S, 4))
    a = a.astype(np.float64)
    for y in range(S):
        y0 = y * h // S
        y1 = max(y0 + 1, (y + 1) * h // S)
        for x in range(S):
            x0 = x * w // S
            x1 = max(x0 + 1, (x + 1) * w // S)
            out[y, x] = a[y0:y1, x0:x1].reshape(-1, 4).mean(0)
    return out


def err(s, g):
    d = np.abs(s - g)
    return (d[..., :3].sum() + 0.5 * d[..., 3].sum()) * ERR_K


def index(pack):
    names, shapes, sigs = [], [], []
    for n in sorted(os.listdir(pack)):
        m = NAME.match(n)
        if not m or m.group(6):
            continue
        im = Image.open(os.path.join(pack, n)).convert("RGBA")
        s = max(1, min(im.width, im.height) // 64)
        if s > 1:
            im = im.resize((im.width // s, im.height // s), Image.BOX)
        names.append(n)
        shapes.append((int(m.group(1)), int(m.group(2))))
        sigs.append(sig(np.asarray(im)))
    np.savez(os.path.join(os.path.dirname(pack.rstrip("/")), "index.npz"), names=np.array(names), shapes=np.array(shapes), sigs=np.array(sigs))
    print(len(names), "pictures")


def tex_hash(rgba):
    """texc_hook: FNV-1a over the ARGB words, then the size"""
    h, w = rgba.shape[:2]
    a = rgba.astype(np.uint32)
    words = ((a[..., 3] << 24) | (a[..., 0] << 16) | (a[..., 1] << 8) | a[..., 2]).ravel()
    v = 2166136261
    for x in words.tolist():
        v = ((v ^ x) * 16777619) & 0xFFFFFFFF
    return v ^ ((w << 16) | h)


def given():
    """the recomp's pairs checked by eye: hash -> pack picture's name, or None (kept as it is)"""
    import zipfile
    z = zipfile.ZipFile(RECOMP)
    rd = lambda p: z.read([n for n in z.namelist() if n.endswith("tools/ultra_textures/" + p)][0]).decode()
    out = {}
    for line in rd("recipe.txt").splitlines():
        f = line.split()
        if len(f) >= 3 and f[0] == "alpha":
            out[int(f[1], 16)] = f[2]
    for line in rd("pairs.txt").splitlines():
        f = line.split("#")[0].split()
        if len(f) >= 2 and (f[1] == "-" or f[1].startswith("GLOS69/")):
            out[int(f[0], 16)] = None if f[1] == "-" else f[1][7:]
    return out


class Pack:
    def __init__(self, pack):
        d = np.load(os.path.join(os.path.dirname(pack.rstrip("/")), "index.npz"))
        self.dir, self.names, self.shapes, self.sigs = pack, list(d["names"]), d["shapes"], d["sigs"]
        self.by_name = {n: i for i, n in enumerate(self.names)}
        self.given = given()

    def pick(self, rgba):
        """ultra_pick: the nearest of the same shape, when near enough and clearly nearer than any other"""
        h, w = rgba.shape[:2]
        if w < 4 or h < 4 or w * h < 64:
            return None
        s = sig(rgba[..., [0, 1, 2, 3]])
        std = s[..., :3].std()
        same = [i for i, (gw, gh) in enumerate(self.shapes) if gw * h == gh * w]
        if not same:
            return None
        es = sorted((err(s, self.sigs[i]), i) for i in same)[:8]
        e, best = es[0]
        sec = next((q for q, i in es[1:] if err(self.sigs[best], self.sigs[i]) > 4.0), 1e9)
        if std < 6.0:
            ok = e < 3.0
        else:
            ok = e < 6.0 or (e < 10.0 and sec >= 2 * e) or (e < 12.0 and sec >= 3 * e)
        return best if ok else None

    def find(self, rgba):
        """(pack picture's index or None, how: 'eye' / 'look' / 'kept' / 'none' / 'alpha')"""
        hs = tex_hash(rgba)
        if hs in self.given:
            n = self.given[hs]
            return (None, "kept") if n is None or n not in self.by_name else (self.by_name[n], "eye")
        i = self.pick(rgba)
        if i is None:
            return None, "none"
        g, p = sig(rgba), self.sigs[i]
        if (((g[..., 3] < 100) & (p[..., 3] > g[..., 3] + 80)) | ((g[..., 3] > 200) & (p[..., 3] < g[..., 3] - 80))).any():
            return None, "alpha"           # (its transparency is not the texture's)
        return i, "look"

    def picture(self, i):
        return Image.open(os.path.join(self.dir, self.names[i])).convert("RGBA")


def four(pic, rgba, alpha_from_game):
    """the pack picture as Real-ESRGAN's output would be: 4 x (the texture with PAD round it); RGBA"""
    h, w = rgba.shape[:2]
    m = H.modes(rgba)
    big = np.asarray(pic.resize((w * 4, h * 4), Image.LANCZOS)).copy()
    if alpha_from_game:
        g = np.asarray(Image.fromarray(H.border(rgba[..., 3].astype(np.float32), 4, m)).resize(((w + 8) * 4, (h + 8) * 4), Image.BICUBIC))[16:-16, 16:-16]
        big[..., 3] = np.minimum(big[..., 3], np.clip(g + 0.5, 0, 255).astype(np.uint8))
    return H.border(big, H.PAD * 4, m)


def x4(pack, esr, folder, names):
    P = Pack(pack)
    os.makedirs(folder + "/x4", exist_ok=True)
    count, done = {}, set()
    for lv in H.levels(names):
        items = [(0, rgba, raw) for tag, w, h, rgba, raw in H.wanted(lv)] + [(k, sizes[0], raw) for k, f, sizes, raw in H.wanted2(lv)]
        for k, rgba, raw in items:
            key = "%08x" % H.key(raw)
            if key in done:
                continue
            done.add(key)
            i, how = P.find(rgba)
            count[how] = count.get(how, 0) + 1
            src = "%s/x4/%s" % (esr, key)
            dst = "%s/x4/%s" % (folder, key)
            names_ = [".png"] if k == 0 else (["_c.png", "_a.png"] if k == 2 else [".png", "_a.png"])
            if i is None:
                for s in names_:
                    if os.path.exists(src + s):
                        Image.open(src + s).save(dst + s)
                continue
            big = four(P.picture(i), rgba, k != 0)
            if k == 0:
                rgb = big[..., :3] if not H.holes(rgba) else H.spread(big)
                Image.fromarray(np.ascontiguousarray(rgb)).save(dst + ".png")
            else:
                Image.fromarray(np.ascontiguousarray(big[..., :3] if k == 2 else H.spread(big))).save(dst + names_[0])
                if os.path.exists(src + "_a.png"):
                    Image.open(src + "_a.png").save(dst + "_a.png")
            with open(folder + "/pairs.txt", "a") as f:
                f.write("%s %s %s %s\n" % (lv, key, how, P.names[i]))
        print(lv, count, flush=True)


if __name__ == "__main__":
    if sys.argv[1] == "index":
        index(sys.argv[2])
    else:
        x4(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5:] or ["all"])
