"""Dump the particle effects (bundle tag 700, "arps" PS2 / "arxb" Xbox, version 13) as JSON,
with the PS2 particle texture atlas and its frames.

    python -I tools/formats/pfx.py [-o DIR] <bundle | folder | ps2 | xbox | all> ...

Layout (ClPfxMachine::initialize 0x22bd80; docs/formats.md, "Particle effects"):
  header: magic, u32 13, u32 size, +0xc effect count, +0x10 texture block ("ptex"),
    +0x14 prop count, +0x18 prop table {u32 hash, u32 prop offset ("prps"/"prxb"), u32
    texture offset}, +0x1c effect table {u32 effect id, u32 offset of 8 emitter slots}.
  emitter: {u32 emit, u32 tick (optional), u32 second function (optional), u32 kill,
    u32 settings}; emit and kill are always set. Each points at a function block {u16
    function id, u16 ?, u32 (function pointer, filled at load), parameters...}; ids
    (ClPfxMachineFuncs::getFunction 0x1a6680): 1000-1010 emit.., 2000-2012 tick..,
    3000-3002 kill...
  settings (ClPfxPatternParams): +0 start colour RGBA, +4 end colour RGBA (a particle gets
    a random mix), +8 / +0xc size min / max, +0x10 / +0x14 lifetime min / max (s), +0x18
    u16 rate (per s), +0x1a u16 max particles, +0x1c render byte (high nibble = blend,
    renderUnsortedBillboardParticles 0x228bd0 with the GS formula ((A - B) x C >> 7) + D:
    0 = normal alpha (Cs - Cd) x As + Cd, 1 = additive Cs x As + Cd, 2 = Cs - Cd (unused);
    low nibble 2 = the emitter draws props), +0x1e flags (bit 0 / 1 random U / V flip,
    bit 3 world space, bit 4 velocity not rotated), +0x28 u8 frame count, +0x29 frame flags
    (bit 0 / 2 random frame, bit 3 cross-fade), +0x30 u32 frame indices.
  PS2 "ptex": u32 magic, u32 atlas texture offset, then frames {float u0, v0, u1, v1}
    (frame k at +8 + 16 k; Rohan 1: 171 frames on a 512 x 256 atlas).
  Xbox "ptex": u32 magic, u32 1, u32 count, u32 data base, then count Xbox texture headers
    of 0x80 bytes (data offsets from the base); header +0x44 = the frame number the
    texture stands for - only the frames effects use are kept (Rohan 1: 70).
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import textures  # noqa: E402

FUNCS = {1000: "emitFountain", 1001: "emitCircle", 1002: "emitEllipsoid", 1003: "emitFountainTrail",
         1004: "emitFountainGeometry", 1005: "emitLightning", 1006: "emitLineSequence",
         1007: "emitFountainQuad", 1008: "emitFountainNoPosVel", 1009: "emitFountainNoPos",
         1010: "emitCircleQuad", 2000: "tickGravity", 2001: "tickScale", 2002: "tickAlpha",
         2003: "tickGeneral", 2004: "tickGravityTrail", 2005: "tickGravityGeometry",
         2006: "tickLightning", 2007: "tickGravityQuad", 2008: "tickGravityNoChange",
         2009: "tickGravityZGrav", 2010: "tickGeneralGravity", 2011: "tickGeneralGravityNoChange",
         2012: "tickGeneralGravityZGrav", 3000: "killAge", 3001: "killAlpha", 3002: "killScale"}

# named parameters (float offsets from the block start) where decoded; the rest are
# dumped as raw floats up to the last offset the function reads
RAMPS = [("alpha_in_end", 8), ("alpha_out_start", 0xc), ("size_in_end", 0x10), ("size_out_start", 0x14)]
NAMED = {
    "emitFountain": [("vel_min", 8, 3), ("vel_max", 0x14, 3), ("pos_min", 0x20, 3), ("pos_max", 0x2c, 3)],
    "emitFountainNoPos": [("vel_min", 8, 3), ("vel_max", 0x14, 3)],
    "emitFountainNoPosVel": [],
    "emitEllipsoid": [("radius_min", 8, 3), ("radius_max", 0x14, 3), ("yaw_min_deg", 0x20, 1),
                      ("pitch_min_deg", 0x24, 1), ("yaw_max_deg", 0x28, 1), ("pitch_max_deg", 0x2c, 1),
                      ("vel_min", 0x30, 3), ("vel_max", 0x3c, 3), ("centre", 0x48, 3)],
    "emitFountainQuad": [("vel_min", 8, 3), ("vel_max", 0x14, 3), ("pos_min", 0x20, 3), ("pos_max", 0x2c, 3),
                         ("rot_min_deg", 0x38, 3), ("rot_max_deg", 0x44, 3),
                         ("spin_min", 0x50, 3), ("spin_max", 0x5c, 3)],
    "tickGravityQuad": [("gravity", 8, 3)],
    "emitFountainGeometry": [("vel_min", 8, 3), ("vel_max", 0x14, 3), ("pos_min", 0x20, 3), ("pos_max", 0x2c, 3),
                             ("rot_min_deg", 0x38, 3), ("rot_max_deg", 0x44, 3),
                             ("spin_min", 0x50, 3), ("spin_max", 0x5c, 3), ("prop_index", 0x68, -1)],
    "tickGravityGeometry": [("gravity", 8, 3)],
    "emitFountainTrail": [("vel_min", 8, 3), ("vel_max", 0x14, 3), ("pos_min", 0x20, 3), ("pos_max", 0x2c, 3),
                          ("trail_length", 0x38, -1)],
    "tickGravityTrail": [("gravity", 8, 3)],
    "emitLightning": [("start_min", 8, 3), ("start_max", 0x14, 3), ("end_min", 0x20, 3), ("end_max", 0x2c, 3),
                      ("jitter_min", 0x38, 3), ("jitter_max", 0x44, 3), ("segments", 0x50, -1),
                      ("vec_a", 0x54, 3), ("vec_b", 0x60, 3), ("c", 0x6c, 1)],
    "tickLightning": [("jitter_min", 8, 3), ("jitter_max", 0x14, 3), ("restrike_interval", 0x20, 1)],
    "tickGravity": [("accel_min", 8, 3), ("accel_max", 0x14, 3), ("drag", 0x20, 1), ("wind", 0x24, 1)],
    "tickGravityNoChange": [],
    "tickGravityZGrav": [("gravity_z", 8, 1)],
    "tickScale": [("size_in_end", 8, 1), ("size_out_start", 0xc, 1)],
    "tickAlpha": [("alpha_in_end", 8, 1), ("alpha_out_start", 0xc, 1)],
    "emitLineSequence": [("line_a", 8, 3), ("line_b", 0x14, 3), ("vel_min", 0x20, 3), ("vel_max", 0x2c, 3),
                         ("step", 0x38, 1)],
    "emitCircle": [("radius", 8, 1), ("angular_speed", 0xc, 1), ("box_min", 0x10, 3), ("box_max", 0x1c, 3)],
    "emitCircleQuad": [("vel_min", 8, 3), ("vel_max", 0x14, 3), ("pos_min", 0x20, 3), ("pos_max", 0x2c, 3),
                       ("rot_min_deg", 0x38, 3), ("rot_max_deg", 0x44, 3),
                       ("spin_min", 0x50, 3), ("spin_max", 0x5c, 3),
                       ("radius_x", 0x78, 1), ("radius_y", 0x7c, 1), ("angular_speed", 0x80, 1)],
    "tickGeneral": [(n, o, 1) for n, o in RAMPS],
    "tickGeneralGravityNoChange": [(n, o, 1) for n, o in RAMPS],
    "tickGeneralGravityZGrav": [(n, o, 1) for n, o in RAMPS] + [("gravity_z", 0x18, 1)],
    "tickGeneralGravity": [(n, o, 1) for n, o in RAMPS] + [("accel_min", 0x18, 3), ("accel_max", 0x24, 3),
                                                          ("drag", 0x30, 1), ("wind", 0x34, 1)],
    "killAge": [("max_age", 8, 1)],
    "killAlpha": [("min_alpha", 8, 1)],
}
RAW_LEN = {}


def f32(b, o, n=1):
    v = struct.unpack_from("<%df" % n, b, o)
    return [round(x, 5) for x in v] if n > 1 else round(v[0], 5)


def func_block(b, off):
    fid = struct.unpack_from("<H", b, off)[0]
    name = FUNCS.get(fid, "func%d" % fid)
    out = {"function": name}
    if name in NAMED:
        for fname, o, n in NAMED[name]:
            out[fname] = struct.unpack_from("<i", b, off + o)[0] if n < 0 else f32(b, off + o, n)
    else:
        ln = RAW_LEN.get(name, 0x20)
        out["raw"] = f32(b, off + 8, (ln - 8) // 4)
    return out


def settings(b, off):
    c0, c1 = b[off:off + 4], b[off + 4:off + 8]
    rate, mx = struct.unpack_from("<HH", b, off + 0x18)
    render, flags = b[off + 0x1c], b[off + 0x1e]
    nfr, frf = b[off + 0x28], b[off + 0x29]
    frames = list(struct.unpack_from("<%dI" % min(nfr, 8), b, off + 0x30)) if nfr else []
    return {"colour_start": list(c0), "colour_end": list(c1),
            "size": f32(b, off + 8, 2), "lifetime": f32(b, off + 0x10, 2),
            "rate": rate, "max_particles": mx,
            "blend": {0: "alpha", 1: "additive", 2: "subtract"}.get(render >> 4, render >> 4),
            "props": (render & 0xf) == 2, "flags": flags,
            "frames": frames, "frame_flags": frf}


def decode(b):
    if b[:4] not in (b"arps", b"arxb"):
        raise ValueError("not a particle file")
    u = lambda o: struct.unpack_from("<I", b, o)[0]  # noqa: E731
    ne, ptex, nprop, ptab, etab = u(0xc), u(0x10), u(0x14), u(0x18), u(0x1c)
    effects = []
    for e in range(ne):
        eid, slots = struct.unpack_from("<II", b, etab + 8 * e)
        ems = []
        for k in range(8):
            em = u(slots + 4 * k)
            if not em:
                continue
            p = struct.unpack_from("<5I", b, em)
            ems.append({"slot": k, "emit": func_block(b, p[0]),
                        "tick": func_block(b, p[1]) if p[1] else None,
                        "extra": func_block(b, p[2]) if p[2] else None,
                        "kill": func_block(b, p[3]),
                        "settings": settings(b, p[4])})
        effects.append({"id": eid, "emitters": ems})
    props = [{"hash": "%08x" % h, "prop": po, "texture": to}
             for h, po, to in (struct.unpack_from("<III", b, ptab + 12 * i) for i in range(nprop))]
    return effects, props, ptex


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/pfx")
    a = ap.parse_args()
    n = ne = nem = 0
    for f in bfutil.list_bundles(a.inputs):
        _, assets = bfutil.read_bundle(f)
        for x in assets:
            if x.tag != 700:
                continue
            b = bytes(x.data)
            effects, props, ptex = decode(b)
            plat = bfutil.platform_of(f)
            d = os.path.join(a.o, plat)
            os.makedirs(d, exist_ok=True)
            stem = os.path.join(d, os.path.basename(f).replace(".", "_"))
            out = {"effects": effects, "props": props}
            if b[:4] == b"arps":            # PS2 atlas + frames
                to = struct.unpack_from("<I", b, ptex + 4)[0]
                t = textures.info_at(b, to)
                if t:
                    bfutil.write_png(stem + "_atlas.png", t["w"], t["h"], textures.decode(b, t))
                    frames = []
                    for k in range(max(0, (to - ptex - 8) // 16)):
                        fr = struct.unpack_from("<4f", b, ptex + 8 + 16 * k)
                        if not all(0 <= v <= 1.0001 for v in fr) or (fr[0] == fr[2] and fr[1] == fr[3]):
                            break
                        frames.append([round(v, 5) for v in fr])
                    out["atlas"] = [t["w"], t["h"]]
                    out["frames"] = frames
            else:                           # Xbox: one texture per used frame
                _, cnt, base = struct.unpack_from("<III", b, ptex + 4)
                fdir = stem + "_frames"
                os.makedirs(fdir, exist_ok=True)
                out["frame_textures"] = {}
                for k in range(cnt):
                    h = ptex + 0x10 + 0x80 * k
                    fid = struct.unpack_from("<I", b, h + 0x44)[0]   # the frame number it stands for
                    t = textures.xbox_info(b, h, base)
                    bfutil.write_png(os.path.join(fdir, "frame_%03d.png" % fid), t["w"], t["h"], textures.decode(b, t))
                    out["frame_textures"][str(fid)] = [t["w"], t["h"]]
            with open(stem + "_pfx.json", "w") as fo:
                json.dump(out, fo, indent=1)
            n += 1
            ne += len(effects)
            nem += sum(len(e["emitters"]) for e in effects)
    print("== %d particle files, %d effects, %d emitters" % (n, ne, nem))


if __name__ == "__main__":
    main()
