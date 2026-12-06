"""Match the Lua script bindings of the PS2 and Xbox executables by name.

Both exes hold the same registration table: 40-byte entries {char name[36], u32 function}
with names like "@GenerateGibs". Pairing entries by name gives exact PS2 <-> Xbox function
pairs (the PS2 side is also checked against the symbol table).

    python -I tools/formats/match_bindings.py SLUS_205.78 disc/xbox/Default.xbe \
        tools/formats/out/slus_syms.tsv tools/ghidra/ps2_xbox_map.csv
"""
import csv
import struct
import sys

ENTRY = 40


def table(data, anchor, lo, hi):
    """Walk the table around the entry whose name is `anchor`; keep entries whose function
    pointer is in [lo, hi) and whose name is printable."""
    i = data.find(anchor + b"\0")
    assert i > 0, "anchor not found"
    start = i

    def entry(o):
        if o < 0 or o + ENTRY > len(data):
            return None
        fn = struct.unpack_from("<I", data, o + 36)[0]
        raw = data[o:o + 36]
        name = raw.split(b"\0", 1)[0]
        if not (lo <= fn < hi) or not name or not all(32 < c < 127 for c in name):
            return None
        return fn, name.decode()

    o = start
    while entry(o - ENTRY):
        o -= ENTRY
    out = []
    while True:
        e = entry(o)
        if not e:
            break
        out.append((o, e[0], e[1]))
        o += ENTRY
    return out


def main():
    ps2, xbe, syms_path, out_path = sys.argv[1:5]
    p = open(ps2, "rb").read()
    x = open(xbe, "rb").read()
    tp = table(p, b"@GenerateGibs", 0x100000, 0x381700)
    tx = table(x, b"@GenerateGibs", 0x12000, 0x114ac0)
    syms = {}
    for row in csv.reader(open(syms_path), delimiter="\t"):
        if row[2] == "func":
            syms[int(row[0], 16)] = row[5]
    print("PS2 table: %d entries, Xbox table: %d entries" % (len(tp), len(tx)))
    xb = {n: f for _, f, n in tx}
    pairs, missing, bad_sym = [], [], 0
    for _, f, n in tp:
        sym = syms.get(f, "")
        if not sym.startswith("w"):
            bad_sym += 1
        if n in xb:
            pairs.append((f, sym, xb[n], n))
        else:
            missing.append(n)
    only_x = sorted(set(xb) - {n for _, _, n in tp})
    print("matched %d; PS2-only %d; Xbox-only %d; PS2 pointers not on a w* symbol: %d"
          % (len(pairs), len(missing), len(only_x), bad_sym))
    if missing:
        print("  PS2 only:", ", ".join(missing))
    if only_x:
        print("  Xbox only:", ", ".join(only_x))
    with open(out_path, "w", newline="") as o:
        w = csv.writer(o, lineterminator="\n")
        w.writerow(["ps2_addr", "ps2_name", "xbox_va", "evidence"])
        for f, sym, xv, n in sorted(pairs):
            w.writerow(["%08x" % f, sym, "%08x" % xv, "binding " + n])
    print("wrote", out_path)


if __name__ == "__main__":
    main()
