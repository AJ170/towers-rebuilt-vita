"""Dump the in-engine cutscenes (bundle tag 750, "brxb" v4, played by ClBard) as readable
timelines (JSON + text).

    python -I tools/formats/cinematics.py [-o DIR] <bundle | folder | ps2 | xbox | all> ...

Layout (ClBrx::verify 0x230aa0, getBrxInfo 0x2309e0, ClBard::ClData::interpret 0x236a60):
  header: 'brxb', u32 4 (3 also accepted), u32 size, u32 offset of the instruction stream,
    ..., +0x18 / +0x19 flags.
  instruction: {u16 size, u16 opcode, payload}; the stream runs until opcode 0x100.
  Control: 0x100 end, 0x101 wait (float milliseconds; the following instructions start
  after it), 0x107 voice stream name (preloaded), 0x108 start the voice stream. All others go
  through scOpcodeFuncs (0x376360 opcodes / 0x3597e8 handlers): 0x200 cameraTranslate,
  0x201 cameraRotate, 0x202 cameraFov, 0x300-0x318 actor..., 0x400-0x403 particle...,
  0x500-0x503 prop..., 0x600-0x605 light..., 0x700-0x703 screen..., 0x800 rumbleOnOff.
  Camera tracks (ClBrxInterpolator set3d / set4d / set1d):
    cameraTranslate {u32 camera, u32 interpolation (5 = B-spline), u32 key count, u32},
      keys of 0x20 bytes {u32 flags, float time ms, float position[3], float delta[3]}
      (delta = the step to the next key);
    cameraRotate {u32, u32 key count}, keys of 0x28 bytes {u32, float time ms, float
      quaternion[4], float derivative[4]};
    cameraFov {u32 key count}, keys {u32, float time ms, float degrees}.
  Times in the instructions are milliseconds; the JSON gives "t" in seconds.
  Other payloads: key tracks and fixed records (docs/formats.md, section 3f). The create
  commands' asset fields are indices into a table held by the object record (type 16
  "cineObj...") that starts the cutscene: u32 count, then {u32 index, u32 asset hash};
  they resolve to models (100), animation sets (150), props (200) and textures (300).
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

OPS = {0x100: "end", 0x101: "wait", 0x107: "voiceStream", 0x108: "playVoice",
       0x200: "cameraTranslate", 0x201: "cameraRotate", 0x202: "cameraFov",
       0x300: "actorCreate", 0x301: "actorRegisterAnimation", 0x302: "actorTranslate",
       0x303: "actorRotate", 0x304: "actorSetTargetPosition", 0x305: "actorSetTargetRotation",
       0x306: "actorDoAnimation", 0x307: "actorMouthAnimation", 0x308: "actorTorsoAnimation",
       0x309: "actorHoldProp", 0x310: "actorHoldParticle", 0x311: "actorHeroCreate",
       0x312: "actorPlaySoundFX", 0x313: "actorInstaDeath", 0x314: "actorShimmer",
       0x315: "actorOnFire", 0x316: "actorDustKickup", 0x317: "actorWeaponTrail",
       0x318: "actorElectrify", 0x400: "particleCreate", 0x401: "particleOnOff",
       0x402: "particleTranslate", 0x403: "particleRotate", 0x500: "propCreate",
       0x501: "propTranslate", 0x502: "propRotate", 0x503: "propGravity", 0x600: "lightCreate",
       0x601: "lightOnOff", 0x602: "lightTranslate", 0x603: "lightColor", 0x604: "lightRange",
       0x605: "lightAttenuation", 0x700: "screenFade", 0x701: "screenMotionBlur",
       0x702: "screenSloMo", 0x703: "screenLetterbox", 0x800: "rumbleOnOff"}


def word(w):
    f = struct.unpack("<f", struct.pack("<I", w))[0]
    if w < 0x10000 or w >= 0xffff0000:
        return struct.unpack("<i", struct.pack("<I", w))[0]
    if 1e-4 < abs(f) < 1e6:
        return round(f, 4)
    return "%08x" % w


def payload(b, p, sz, op):
    name = OPS.get(op, "op%x" % op)
    body = b[p + 4:p + sz]
    if op == 0x101:
        return {"ms": round(struct.unpack_from("<f", body)[0], 3)}
    if op == 0x107:
        return {"stream": body.split(b"\0")[0].decode("latin-1")}
    try:
        if op == 0x200:
            cam, interp, n = struct.unpack_from("<III", body)
            k0 = 16 if sz == n * 0x20 + 0x14 else 12
            keys = [struct.unpack_from("<If6f", body, k0 + 0x20 * i) for i in range(n)]
            return {"camera": cam, "interpolation": interp,
                    "keys": [{"ms": round(k[1], 1), "pos": [round(x, 3) for x in k[2:5]],
                              "delta": [round(x, 3) for x in k[5:8]]} for k in keys]}
        if op == 0x201:
            cam, n = struct.unpack_from("<II", body)
            keys = [struct.unpack_from("<If8f", body, 8 + 0x28 * i) for i in range(n)]
            return {"camera": cam, "keys": [{"ms": round(k[1], 1), "quat": [round(x, 5) for x in k[2:6]]} for k in keys]}
        if op == 0x202:
            n = struct.unpack_from("<I", body)[0]
            keys = [struct.unpack_from("<Iff", body, 4 + 12 * i) for i in range(n)]
            return {"keys": [{"ms": round(k[1], 1), "fov_deg": round(k[2], 3)} for k in keys]}
    except struct.error:
        pass
    words = struct.unpack_from("<%dI" % (len(body) // 4), body)
    fl = struct.unpack_from("<%df" % len(words), body)
    nw = len(words)
    name = OPS.get(op, "")

    def keys(start, n, width):
        out = []
        for i in range(n):
            q = start + width * i
            k = {"ms": round(fl[q + 1], 1)}
            v = [round(x, 4) for x in fl[q + 2:q + width]]
            if width == 8:
                k["value"], k["delta"] = v[:3], v[3:]
            elif width == 10:
                k["quat"], k["deriv"] = v[:4], v[4:]
            else:
                k["value"] = v[0]
            out.append(k)
        return out
    # key tracks: header {object, interpolation, key count} (some without object / interp)
    for ops3, width in ((("actorTranslate", "actorSetTargetPosition", "propTranslate", "particleTranslate",
                          "lightTranslate", "lightColor"), 8),
                        (("actorRotate", "propRotate", "particleRotate"), 10),
                        (("lightRange", "lightAttenuation"), 3)):
        if name in ops3 and nw >= 3 and nw == 3 + width * words[2]:
            return {"object": "%08x" % words[0], "interpolation": words[1], "keys": keys(3, words[2], width)}
    if name == "actorSetTargetRotation" and nw >= 2 and nw == 2 + 10 * words[1]:
        return {"object": "%08x" % words[0], "keys": keys(2, words[1], 10)}
    if name in ("screenFade", "screenSloMo", "screenMotionBlur", "screenLetterbox") and nw >= 2 and nw == 2 + 3 * words[1]:
        return {"interpolation": words[0], "keys": keys(2, words[1], 3)}
    fixed = {
        "actorDoAnimation": ("actor", "animation", "rate", "a", "b"),
        "actorMouthAnimation": ("actor", "animation", "rate", "a"),
        "actorRegisterAnimation": ("actor", "animation_set"),
        "actorPlaySoundFX": ("actor", "sound_id"),
        "actorInstaDeath": ("actor", "a"),
        "actorShimmer": ("actor", "on"), "actorOnFire": ("actor", "on"), "actorElectrify": ("actor", "on"),
        "particleOnOff": ("particle", "on"), "lightOnOff": ("light", "on"), "propGravity": ("prop", "on"),
        "rumbleOnOff": ("motor", "strength", "seconds"),
        "actorHoldParticle": ("actor", "effect_id", "a", "on"),
        "actorWeaponTrail": ("actor", "on", "r", "g", "b", "alpha", "length"),
        "actorHoldProp": ("actor", "asset_a", "asset_b", "a", "b", "c", "on"),
        "particleCreate": ("effect_id", "particle", "x", "y", "z", "rx", "ry", "rz", "a"),
        "propCreate": ("asset_a", "asset_b", "a", "prop", "hash", "x", "y", "z", "rx", "ry", "rz", "b"),
        "actorCreate": ("asset_a", "asset_b", "asset_c", "a", "b", "scale", "actor", "hash",
                        "x", "y", "z", "r0", "r1", "heading", "r3"),
        "actorHeroCreate": ("asset_a", "asset_b", "asset_c", "asset_d", "a", "scale", "hero", "always",
                            "actor", "hash", "x", "y", "z", "r0", "r1", "heading", "r3"),
    }
    if name in fixed and len(fixed[name]) == nw:
        return {k: (("%08x" % words[i]) if k in ("actor", "particle", "light", "prop", "hash")
                    else word(words[i])) for i, k in enumerate(fixed[name])}
    return {"words": [word(w) for w in words]}


def decode(b):
    if b[:4] != b"brxb":
        raise ValueError("not a cutscene")
    p = struct.unpack_from("<I", b, 0xc)[0]
    t = 0.0
    out = []
    while p + 4 <= len(b):
        sz, op = struct.unpack_from("<HH", b, p)
        if sz < 4:
            raise ValueError("bad instruction size at 0x%x" % p)
        item = {"t": round(t, 3), "op": OPS.get(op, "op%x" % op)}
        item.update(payload(b, p, sz, op))
        out.append(item)
        if op == 0x101:
            t += item["ms"] / 1000.0
        if op == 0x100:
            break
        p += sz
    return out, t


ASSET_KIND = {100: "model", 150: "animation_set", 200: "prop", 300: "texture", 750: "cutscene"}


def asset_tables(assets):
    """Cutscene hash -> ({asset index: asset hash}, object name) from the type 16 object
    records that start them (ClBard::start 0x238370 takes the table from ClBardParams +0x14 /
    +0x18): u32 count, then count x {u32 index (count-1 .. 0), u32 asset hash}."""
    cins = {a.hash for a in assets if a.tag == 750}
    out = {}
    for a in assets:
        if a.tag != 500 or a.size < 0x30:
            continue
        b = bytes(a.data)
        w = struct.unpack_from("<%dI" % (len(b) // 4), b)
        if w[0] != 16:
            continue
        ch = [x for x in w if x in cins]
        if not ch:
            continue
        for i in range(len(w) - 3):
            n = w[i]
            if 1 < n < 400 and i + 1 + 2 * n <= len(w) and all(w[i + 1 + 2 * k] == n - 1 - k for k in range(n)):
                out[ch[0]] = ({w[i + 1 + 2 * k]: w[i + 2 + 2 * k] for k in range(n)},
                              b[8:40].split(b"\0")[0].decode("latin-1"))
                break
    return out


def link_assets(ins, table, by_hash):
    """Replace the create commands' asset indices by {hash, kind} through the table."""
    for i in ins:
        for k in ("asset_a", "asset_b", "asset_c", "asset_d"):
            if isinstance(i.get(k), int) and i[k] in table:
                h = table[i[k]]
                tag = by_hash[h].tag if h in by_hash else None
                i[k] = {"index": i[k], "hash": "%08x" % h, "kind": ASSET_KIND.get(tag, tag)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/cinematics")
    a = ap.parse_args()
    n = ni = 0
    unknown = set()
    done = set()
    for f in bfutil.list_bundles(a.inputs):
        plat = bfutil.platform_of(f)
        _, assets = bfutil.read_bundle(f)
        by_hash = {x.hash: x for x in assets if x.hash}
        tables = asset_tables(assets)
        for x in assets:
            if x.tag != 750 or (plat, x.hash) in done:
                continue
            done.add((plat, x.hash))
            ins, dur = decode(bytes(x.data))
            table, cname = tables.get(x.hash, ({}, None))
            link_assets(ins, table, by_hash)
            unknown.update(i["op"] for i in ins if i["op"].startswith("op"))
            d = os.path.join(a.o, plat)
            os.makedirs(d, exist_ok=True)
            stem = os.path.join(d, "%s_%08x" % (os.path.basename(f).replace(".", "_"), x.hash))
            with open(stem + ".json", "w") as fo:
                json.dump({"name": cname, "duration_s": round(dur, 3), "instructions": ins}, fo, indent=1)
            with open(stem + ".txt", "w") as fo:
                for i in ins:
                    rest = {k: v for k, v in i.items() if k not in ("t", "op")}
                    fo.write("%8.3f  %-24s %s\n" % (i["t"], i["op"], json.dumps(rest)[:300]))
            n += 1
            ni += len(ins)
    print("== %d cutscenes, %d instructions, unknown opcodes: %s" % (n, ni, sorted(unknown) or "none"))


if __name__ == "__main__":
    main()
