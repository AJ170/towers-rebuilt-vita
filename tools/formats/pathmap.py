"""Export the enemies' path maps (bundle tag 950) as JSON and a top-down picture.

    python -I tools/formats/pathmap.py [-o DIR] <bundle | folder | ps2 | xbox | all> ...

Layout (PathMapManager::BuildPathRooms 0x14ac40; docs/formats.md, "Path maps"):
  u32 room count, then per room: float cell size (0 = no grid: then only float box[6]),
    u32 columns, u32 rows, float box[6] (min x, y, z, max x, y, z), columns x rows cell
    bytes (row-major, rows along +y, columns along +x from the box minimum), padded to 4.
    A cell byte holds four 2-bit wall weights (CPathRoom::GetWeightFromMap 0x14e690):
    bits 7-6 the +y side, 5-4 +x, 3-2 -y, 1-0 -x; 0 = open, 255 = closed on all sides.
  u32 door count, door = 11 floats {x0, y0, z0, x1, y1, z1, normal x, y, z, 2 more} - a
    vertical rectangle from (x0, y0, z0) to (x1, y1, z1) (also turned into 4 collision
    triangles);
  per room u32 link count, then per room its links {u32 door, u32 neighbour room};
  room x room u32 counts (1 for every pair of different rooms), then per pair that many
    route entries {u32 link (which of the start room's links to take first), u32 door (the
    door through which the target room is finally entered), float distance (walking
    distance between those doors; 0 for neighbours)} - a next-hop table for FindPath.
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402


def parse(b):
    n = struct.unpack_from("<I", b, 0)[0]
    p = 4
    rooms = []
    for _ in range(n):
        cs = struct.unpack_from("<f", b, p)[0]
        if cs == 0:
            rooms.append({"box": list(struct.unpack_from("<6f", b, p + 4))})
            p += 28
            continue
        cols, rows = struct.unpack_from("<II", b, p + 4)
        box = list(struct.unpack_from("<6f", b, p + 12))
        cells = b[p + 36:p + 36 + cols * rows]
        rooms.append({"cell": cs, "cols": cols, "rows": rows, "box": box, "cells": cells})
        p += 36 + cols * rows
        p += (-p) & 3
    nd = struct.unpack_from("<I", b, p)[0]
    p += 4
    doors = [list(struct.unpack_from("<11f", b, p + 44 * i)) for i in range(nd)]
    p += 44 * nd
    nl = list(struct.unpack_from("<%dI" % n, b, p))
    p += 4 * n
    for r in range(n):
        rooms[r]["links"] = [list(struct.unpack_from("<2I", b, p + 8 * k)) for k in range(nl[r])]
        p += 8 * nl[r]
    cnt = [list(struct.unpack_from("<%dI" % n, b, p + 4 * n * i)) for i in range(n)]
    p += 4 * n * n
    routes = {}
    for i in range(n):
        for j in range(n):
            if cnt[i][j]:
                routes["%d-%d" % (i, j)] = [
                    {"link": e[0], "door": e[1], "distance": round(e[2], 2)}
                    for e in (struct.unpack_from("<IIf", b, p + 12 * k) for k in range(cnt[i][j]))]
                p += 12 * cnt[i][j]
    if p != len(b):
        raise ValueError("path map: %d bytes left" % (len(b) - p))
    return rooms, doors, routes


def draw(rooms, doors, path, px_per_unit=2):
    xs = [r["box"][0] for r in rooms] + [r["box"][3] for r in rooms]
    ys = [r["box"][1] for r in rooms] + [r["box"][4] for r in rooms]
    x0, y0 = min(xs) - 4, min(ys) - 4
    W = int((max(xs) + 4 - x0) * px_per_unit)
    H = int((max(ys) + 4 - y0) * px_per_unit)
    img = bytearray(b"\x10\x10\x18\xff" * (W * H))

    def put(x, y, c):
        if 0 <= x < W and 0 <= y < H:
            o = ((H - 1 - y) * W + x) * 4          # +y up
            img[o:o + 4] = bytes(c) + b"\xff"

    def wx(x):
        return int((x - x0) * px_per_unit)

    def wy(y):
        return int((y - y0) * px_per_unit)
    for r in rooms:
        if "cells" not in r:
            continue
        cs, bx, by = r["cell"], r["box"][0], r["box"][1]
        s = int(cs * px_per_unit)
        for cy in range(r["rows"]):
            for cx in range(r["cols"]):
                v = r["cells"][cy * r["cols"] + cx]
                X, Y = wx(bx + cx * cs), wy(by + cy * cs)
                fill = (150, 40, 40) if v == 255 else (40, 80, 50)
                for yy in range(s):
                    for xx in range(s):
                        put(X + xx, Y + yy, fill)
                if v != 255:
                    for sh, side in ((6, "+y"), (4, "+x"), (2, "-y"), (0, "-x")):
                        if (v >> sh) & 3:
                            for t in range(s):
                                put(*{"+y": (X + t, Y + s - 1), "-y": (X + t, Y),
                                      "+x": (X + s - 1, Y + t), "-x": (X, Y + t)}[side], (230, 230, 230))
    for d in doors:
        a, b = (d[0], d[1]), (d[3], d[4])
        steps = int(max(abs(b[0] - a[0]), abs(b[1] - a[1])) * px_per_unit) + 1
        for t in range(steps + 1):
            f = t / steps
            for o in (-1, 0, 1):
                put(wx(a[0] + (b[0] - a[0]) * f) + o, wy(a[1] + (b[1] - a[1]) * f), (250, 210, 40))
    bfutil.write_png(path, W, H, bytes(img))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/pathmap")
    a = ap.parse_args()
    n = 0
    for f in bfutil.list_bundles(a.inputs):
        _, assets = bfutil.read_bundle(f)
        for x in assets:
            if x.tag != 950:
                continue
            rooms, doors, routes = parse(bytes(x.data))
            d = os.path.join(a.o, bfutil.platform_of(f))
            os.makedirs(d, exist_ok=True)
            stem = os.path.join(d, os.path.basename(f).replace(".", "_"))
            js = [{k: (v if k != "cells" else v.hex()) for k, v in r.items()} for r in rooms]
            with open(stem + "_pathmap.json", "w") as fo:
                json.dump({"rooms": js, "doors": doors, "routes": routes}, fo)
            draw(rooms, doors, stem + "_pathmap.png")
            n += 1
            print("%s: %d rooms (%d with a grid), %d doors, %d route entries" % (
                os.path.basename(f), len(rooms), sum(1 for r in rooms if "cells" in r), len(doors),
                sum(len(v) for v in routes.values())))
    print("== %d path maps" % n)


if __name__ == "__main__":
    main()
