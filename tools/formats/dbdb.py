"""Dump the game's "DBDB" gameplay databases (bundle tags 910 enemies, 920 weapons, 930
linked animations, 940 blasts, 960 pickups, 970 projectiles, 980 upgrades) as JSON with
field names.

    python -I tools/formats/dbdb.py [-o DIR] <bundle | folder | ps2 | xbox | all> ...

Format (docs/formats.md, section 1): 'DBDB', u32 1, ..., +0xc u32 record count, +0x10 u32
offset of the records; record = u32 n, then n x {u32 field-name hash, u32 value}. The
loaders (ClEnemyDB::load 0x22c440, ClBlastDB::load 0x29f960, ...) look fields up by the
hash h = h + c + (h << (c & 7)) of their names; the names are recovered here by hashing
every string in the two executables. Each field's type is decided over all its records:
"string" (all values are offsets of text inside the asset), "int" (all small integers or
-1) or "float".

Writes DIR/<tag>_<name>.json once per distinct database content, listing the bundles that
carry it, and prints a summary.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

TAGS = {910: "enemies", 920: "weapons", 930: "linked_anims", 940: "blasts", 960: "pickups",
        970: "projectiles", 980: "upgrades"}


def name_hash(s):
    h = 0
    for c in s:
        h = (h + c + (h << (c & 7))) & 0xffffffff
    return h


_names = None


def field_names():
    global _names
    if _names is None:
        _names = {}
        for exe in (os.path.join(bfutil.PS2_ROOT, "SLUS_205.78"), os.path.join(bfutil.XBOX_ROOT, "Default.xbe")):
            if os.path.exists(exe):
                for m in re.finditer(rb"[\x20-\x7e]{2,64}", open(exe, "rb").read()):
                    _names.setdefault(name_hash(m.group()), m.group().decode("latin-1"))
    return _names


def records(b):
    if b[:4] != b"DBDB":
        raise ValueError("not a DBDB database")
    cnt, p = struct.unpack_from("<II", b, 0xc)
    out = []
    for _ in range(cnt):
        n = struct.unpack_from("<I", b, p)[0]
        out.append([struct.unpack_from("<II", b, p + 4 + 8 * k) for k in range(n)])
        p += 4 + 8 * n
    return out, p


def text_at(b, off, end):
    if not 0 < off < len(b) or off < end:
        return None
    s = b[off:].split(b"\0")[0]
    if not s or len(s) > 128 or not all(32 <= c < 127 for c in s):
        return None
    return s.decode("latin-1")


def decode(b):
    recs, end = records(b)
    names = field_names()
    values = {}
    for r in recs:
        for h, v in r:
            values.setdefault(h, []).append(v)
    types = {}
    for h, vs in values.items():
        if all(text_at(b, v, end) is not None for v in vs):
            types[h] = "string"
        elif all(v < 0x100000 or v >= 0xffff0000 for v in vs):
            types[h] = "int"
        else:
            types[h] = "float"
    out = []
    for r in recs:
        row = {}
        for h, v in r:
            key = names.get(h, "0x%08x" % h)
            t = types[h]
            if t == "string":
                row[key] = text_at(b, v, end)
            elif t == "int":
                row[key] = struct.unpack("<i", struct.pack("<I", v))[0]
            else:
                f = struct.unpack("<f", struct.pack("<I", v))[0]
                row[key] = round(f, 6)
        out.append(row)
    return out, {names.get(h, "0x%08x" % h): types[h] for h in values}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/dbdb")
    a = ap.parse_args()
    seen = {}
    unnamed = {}
    for f in bfutil.list_bundles(a.inputs):
        _, assets = bfutil.read_bundle(f)
        for x in assets:
            if x.tag not in TAGS:
                continue
            b = bytes(x.data)
            key = (x.tag, hashlib.sha1(b).hexdigest()[:12])
            if key in seen:
                seen[key]["bundles"].append(os.path.basename(f))
                continue
            rows, types = decode(b)
            seen[key] = {"tag": x.tag, "kind": TAGS[x.tag], "records": len(rows), "fields": types,
                         "bundles": [os.path.basename(f)], "rows": rows}
            unnamed.setdefault(x.tag, set()).update(k for k in types if k.startswith("0x"))
    os.makedirs(a.o, exist_ok=True)
    per_tag = {}
    for (tag, h), d in sorted(seen.items()):
        per_tag.setdefault(tag, []).append(d)
        with open(os.path.join(a.o, "%d_%s_%s.json" % (tag, TAGS[tag], h)), "w") as fo:
            json.dump(d, fo, indent=1)
    for tag in sorted(per_tag):
        ds = per_tag[tag]
        print("%d %-12s %d version(s), %d records, %d fields (%d unnamed)" % (
            tag, TAGS[tag], len(ds), max(d["records"] for d in ds),
            max(len(d["fields"]) for d in ds), len(unnamed.get(tag, ()))))


if __name__ == "__main__":
    main()
