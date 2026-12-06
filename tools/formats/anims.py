"""Read the character animation sets (bundle tag 150 / front-end 1100, "aniz" v2, same
layout on PS2 and Xbox) and pose models with them.

    python -I tools/formats/anims.py <bundle> [--list] [--check]

  --list   print every animation set: bone count, animations (index, length, key counts)
  --check  parse every animation of every set in the given bundles (used for the full run)

Layout (PS2 ClAnimBin accessors 0x1bc160-0x1bc450, samplers SampleQuaternionStream
0x1a0d70 / SampleTranslationStream 0x19f2b0, ClNoamFigurePs2::ComputeSkeletalHierarchy
0x19e1b0):
  +0 'aniz' | +4 u16 2 | +6 u16 animation slot count | +8 u32 skeleton offset |
  +0x10 u32 offset of the animation table (u32 offset per slot, 0 = no animation)
  skeleton ("hier"): +8 u32 bone count, +0xc bone records, +0x10 parent list, +0x14 "skel"
    data (bone names hashes / extra info); offsets from the skeleton start.
    bone record (0x80 bytes): float[16] inverse bind matrix, float[16] bind matrix
    (row-major, row vectors: translation in the last row).
    parent list: one byte per bone = parent bone + 1 (0 = root).
  animation ("anim" v3): +8 u32 end time (ticks), +0x10 u16 ticks per second (300),
    +0x20 u32 offset of the per-bone header table (u32 offsets from the animation start,
    0 = bone not animated).
    bone header: u8 rotation key count, u8 translation key count, u16 0, then the rotation
    keys (8 bytes: u16 time | sign of all four << 15, i16 x, y, z / 32768; w = sqrt(1-x2-y2-z2)),
    then the translation keys (8 bytes: u16 time, i16 x, y, z / 128).
    Count 0 = identity / zero; count 1 = constant; else linear (translation) / normalised
    lerp (rotation) between the surrounding keys, holding the last key.
  The keys are offsets from the bind pose: per bone (row-vector maths)
    S = (T(t) R(q)) as local delta;  skin = InvBind * delta * Bind * skin(parent)
  where skin(root's parent) = identity; a bind-pose vertex v moves to v * skin.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

ANIM_TAGS = (150, 1100)


def mat_mul(a, b):
    """4x4 row-major product a * b (lists of 16 floats)."""
    return [sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def quat_mat(x, y, z, w):
    """The game's rotation matrix (Xbox 0x2ca60 / 0xf8080, row-major, used as v' = v * M):
    row 0 = (1 - 2(yy + zz), 2(xy - zw), 2(xz + yw)), the transpose of the usual
    row-vector form; the usual one turns every bone the wrong way."""
    return [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0,
            2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0,
            2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0,
            0, 0, 0, 1]


class AnimSet:
    def __init__(self, b):
        if b[:4] != b"aniz" or struct.unpack_from("<H", b, 4)[0] != 2:
            raise ValueError("not an aniz v2 animation set")
        self.b = b
        u = self.u
        self.nslots = struct.unpack_from("<H", b, 6)[0]
        s = u(8)
        if b[s:s + 4] != b"hier":
            raise ValueError("no skeleton")
        self.nbones = u(s + 8)
        bl, pl = s + u(s + 0xc), s + u(s + 0x10)
        self.inv_bind = [list(struct.unpack_from("<16f", b, bl + 0x80 * i)) for i in range(self.nbones)]
        self.bind = [list(struct.unpack_from("<16f", b, bl + 0x80 * i + 0x40)) for i in range(self.nbones)]
        self.parent = [b[pl + i] - 1 for i in range(self.nbones)]
        for i, p in enumerate(self.parent):
            if p >= i:
                raise ValueError("bone %d parent %d not before it" % (i, p))
        t = u(0x10)
        self.anims = {}
        for k in range(self.nslots):
            o = u(t + 4 * k)
            if o:
                self.anims[k] = Anim(b, o, self.nbones)

    def u(self, o):
        return struct.unpack_from("<I", self.b, o)[0]

    def skin_matrices(self, anim, tick):
        """Per-bone skinning matrices at a time (ticks) of an animation (or bind pose: None)."""
        out = []
        for i in range(self.nbones):
            if anim is None:
                delta = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
            else:
                q, t = anim.sample(i, tick)
                delta = quat_mat(*q)
                delta[12:15] = t
            m = mat_mul(mat_mul(self.inv_bind[i], delta), self.bind[i])
            if self.parent[i] >= 0:
                m = mat_mul(m, out[self.parent[i]])
            out.append(m)
        return out


class Anim:
    def __init__(self, b, o, nbones):
        if b[o:o + 4] != b"anim":
            raise ValueError("animation at 0x%x has no 'anim' tag" % o)
        self.end = struct.unpack_from("<I", b, o + 8)[0]
        self.rate = struct.unpack_from("<H", b, o + 0x10)[0]
        tab = o + struct.unpack_from("<I", b, o + 0x20)[0]
        self.rot, self.trans = [], []
        for i in range(nbones):
            h = struct.unpack_from("<I", b, tab + 4 * i)[0]
            if not h:
                self.rot.append([])
                self.trans.append([])
                continue
            h += o
            nq, nt = b[h], b[h + 1]
            rk = []
            for k in range(nq):
                tm, x, y, z = struct.unpack_from("<Hhhh", b, h + 4 + 8 * k)
                x, y, z = x / 32768, y / 32768, z / 32768
                w = math.sqrt(max(0.0, 1 - x * x - y * y - z * z))
                if tm & 0x8000:     # the whole quaternion turned round: the same rotation (the game's decode, keys.c)
                    x, y, z, w = -x, -y, -z, -w
                rk.append((tm & 0x7fff, (x, y, z, w)))
            tk = []
            for k in range(nt):
                tm, x, y, z = struct.unpack_from("<Hhhh", b, h + 4 + 8 * nq + 8 * k)
                tk.append((tm, (x / 128, y / 128, z / 128)))
            self.rot.append(rk)
            self.trans.append(tk)

    @staticmethod
    def _find(keys, tick):
        if len(keys) == 1 or tick <= keys[0][0]:
            return keys[0][1], keys[0][1], 0.0
        for k in range(1, len(keys)):
            if tick <= keys[k][0]:
                t0, t1 = keys[k - 1][0], keys[k][0]
                return keys[k - 1][1], keys[k][1], (tick - t0) / ((t1 - t0) or 1)
        return keys[-1][1], keys[-1][1], 0.0

    def sample(self, bone, tick):
        rk, tk = self.rot[bone], self.trans[bone]
        if rk:
            a, b, f = self._find(rk, tick)
            if sum(a[n] * b[n] for n in range(4)) < 0:
                b = tuple(-v for v in b)
            q = [a[n] + f * (b[n] - a[n]) for n in range(4)]
            ln = math.sqrt(sum(v * v for v in q)) or 1
            q = tuple(v / ln for v in q)
        else:
            q = (0.0, 0.0, 0.0, 1.0)
        if tk:
            a, b, f = self._find(tk, tick)
            t = [a[n] + f * (b[n] - a[n]) for n in range(3)]
        else:
            t = [0.0, 0.0, 0.0]
        return q, t


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    files = bfutil.list_bundles(args.inputs)
    sets = anims = err = 0
    for f in files:
        try:
            _, assets = bfutil.read_bundle(f)
            for a in assets:
                if a.tag not in ANIM_TAGS:
                    continue
                s = AnimSet(bytes(a.data))
                sets += 1
                anims += len(s.anims)
                if args.list:
                    print("%s %08x: %d bones, %d animations" % (os.path.basename(f), a.hash, s.nbones, len(s.anims)))
                    for k, an in sorted(s.anims.items()):
                        print("   #%d %.2f s, %d rot / %d trans keys" % (
                            k, an.end / (an.rate or 300), sum(map(len, an.rot)), sum(map(len, an.trans))))
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
    print("== %d bundles, %d animation sets, %d animations, %d errors" % (len(files), sets, anims, err))


if __name__ == "__main__":
    main()
