"""The reference side of tests/pfx_check.c: prints pfx.py's JSON (tools/formats/pfx.py on the
formats branch) in pfx_check's line format, so the C reader can be compared with it.

    python -I tools/xbox/pfx_lines.py <..._pfx.json> [<frames folder>]

Reads only the JSON (and the frame PNG sizes from the frames folder pfx.py wrote next to it).
"""
import json
import os
import struct
import sys

PARAMS = {
    "emitFountain": ["vel_min", "vel_max", "pos_min", "pos_max"],
    "emitFountainQuad": ["vel_min", "vel_max", "pos_min", "pos_max"],
    "emitFountainNoPos": ["vel_min", "vel_max"],
    "emitEllipsoid": ["radius_min", "radius_max", "yaw_min_deg", "pitch_min_deg", "yaw_max_deg", "pitch_max_deg",
                      "vel_min", "vel_max", "centre"],
    "tickGeneral": ["alpha_in_end", "alpha_out_start", "size_in_end", "size_out_start"],
    "tickGeneralGravityNoChange": ["alpha_in_end", "alpha_out_start", "size_in_end", "size_out_start"],
    "tickGeneralGravityZGrav": ["alpha_in_end", "alpha_out_start", "size_in_end", "size_out_start", "gravity_z"],
    "tickGeneralGravity": ["alpha_in_end", "alpha_out_start", "size_in_end", "size_out_start", "accel_min",
                           "accel_max", "drag", "wind"],
    "tickGravityQuad": ["gravity"],
    "killAge": ["max_age"],
    "killAlpha": ["min_alpha"],
}


def fn(block):
    if not block:
        return " -"
    name = block["function"]
    out = " " + name
    for key in PARAMS.get(name, []):
        v = block[key]
        for x in (v if isinstance(v, list) else [v]):
            out += " %.5f" % x
    return out


def main():
    j = json.load(open(sys.argv[1]))
    frames = j.get("frame_textures", {})
    line = "file effects %d emitters %d frames" % (len(j["effects"]), sum(len(e["emitters"]) for e in j["effects"]))
    for fid, wh in frames.items():
        line += " %s:%dx%d" % (fid, wh[0], wh[1])
    print(line)
    for e in j["effects"]:
        for em in e["emitters"]:
            s = em["settings"]
            out = "%d %d" % (e["id"], em["slot"]) + fn(em["emit"]) + fn(em["tick"]) + fn(em["extra"]) + fn(em["kill"])
            blend = {"alpha": 0, "additive": 1, "subtract": 2}.get(s["blend"], s["blend"])
            out += " | %s | %.5f %.5f %.5f %.5f | %d %d %d %d %d |" % (
                " ".join(str(c) for c in s["colour_start"] + s["colour_end"]), s["size"][0], s["size"][1],
                s["lifetime"][0], s["lifetime"][1], s["rate"], s["max_particles"], blend, 1 if s["props"] else 0,
                s["flags"])
            out += "".join(" %d" % f for f in s["frames"])
            out += " | %d" % s["frame_flags"]
            print(out)


if __name__ == "__main__":
    main()
