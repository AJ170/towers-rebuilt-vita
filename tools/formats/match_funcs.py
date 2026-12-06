"""PS2 <-> Xbox function matching: anchors + call-graph propagation.

Inputs: the Ghidra exports (tools/ghidra/ExportGraph.java) of both programs, the PS2 symbol
classification (classify_funcs.py) and the binding pairs (match_bindings.py).

Evidence, in the order it is applied:
  binding   the Lua registration table (exact, from match_bindings.py)
  string    a string referenced by exactly one function on each side (same text)
  calls     matched parents whose ordered call lists line up: same number of distinct
            callees -> callees paired by position (each pairing counted as one vote)
  vtable    a PS2 class vtable (named) and an Xbox .rdata pointer array that agree on 2+
            matched slots -> all slots paired (PS2 slot k+2 = Xbox slot k)
  callers   an unmatched function whose matched callers all point to the same counterpart
A pair is accepted when it has no conflicting candidate; pairs proposed only once by
"calls" are kept but marked weak. Library code on the PS2 side (lib_*, ps2_render) is never
matched.

    python -I tools/formats/match_funcs.py ghidra/graph/ps2.tsv ghidra/graph/xbox.tsv \
        tools/formats/out/slus_functions.tsv tools/ghidra/ps2_xbox_map.csv         SLUS_205.78 disc/xbox/Default.xbe tools/formats/out/slus_syms.tsv
(the map file is read for binding anchors and rewritten with all matches)
"""
import collections
import csv
import sys

SKIP_CATS = {"lib_c", "lib_mw", "lib_sony", "ps2_render"}
TEXT_LO, TEXT_HI = 0x12000, 0x114ac0          # Xbox game .text
RDATA_LO, RDATA_HI = 0x16ffa0, 0x18b6e0       # Xbox .rdata (vtables)
XBE_BASE = 0x10000


def size_ok(ps, xs):
    """x86 (Xbox) vs MIPS (PS2) code size: loose sanity band."""
    return ps <= 32 or 0.3 <= xs / ps <= 1.6


def load_graph(path):
    g = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        p = line.rstrip("\n").split("\t")
        if len(p) < 5:
            p += [""] * (5 - len(p))
        a = int(p[0], 16)
        calls = [int(c, 16) for c in p[3].split(",") if c]
        strs = [s for s in p[4].split("\x1f") if s]
        g[a] = {"name": p[1], "size": int(p[2]), "calls": calls, "strs": strs}
    return g


def load_vtables(slus, xbe, syms_tsv):
    """PS2 vtables from the symbol table (2 header words, then methods) and the Xbox .rdata
    as a list of words with an index pointer -> positions."""
    import struct
    s = open(slus, "rb").read()
    vt = []
    for r in csv.reader(open(syms_tsv), delimiter="	"):
        if r[0] != "addr" and r[5].startswith("__vt__"):
            a, n = int(r[0], 16), int(r[1])
            slots = [struct.unpack_from("<I", s, a - 0x100000 + 0x80 + 4 * i)[0]
                     for i in range(n // 4)]
            vt.append((r[5], slots[2:]))
    x = open(xbe, "rb").read()
    # .rdata file offset: from the section table (raw 0x16c000 for va 0x16ffa0)
    raw, va = 0x16c000, RDATA_LO
    n = (RDATA_HI - RDATA_LO) // 4
    words = [struct.unpack_from("<I", x, raw + 4 * i)[0] for i in range(n)]
    pos = collections.defaultdict(list)
    for i, w in enumerate(words):
        if TEXT_LO <= w < TEXT_HI:
            pos[w].append(i)
    return vt, words, pos


def vtable_pass(vtables, words, pos, match, rev, accept):
    added = 0
    for name, slots in vtables:
        bases = collections.Counter()
        for k, f in enumerate(slots):
            if f in match:
                for q in pos.get(match[f], []):
                    if q - k >= 0:
                        bases[q - k] += 1
        if not bases:
            continue
        (b, n), *rest = bases.most_common(2) + [(None, 0)]
        if rest[0][0] is not None and rest[0][1] == n:
            continue
        if n < 2:
            # one matched slot: only if that Xbox pointer occurs once in .rdata and a run of
            # code pointers of the right length starts at the implied base
            k1 = next(k for k, f in enumerate(slots) if f in match)
            if len(pos.get(match[slots[k1]], [])) != 1:
                continue
            run = 0
            while b + run < len(words) and (TEXT_LO <= words[b + run] < TEXT_HI):
                run += 1
            if run != len(slots):
                continue
        # every matched slot must agree with this base
        if any(f in match and words[b + k] != match[f] for k, f in enumerate(slots)
               if b + k < len(words)):
            continue
        for k, f in enumerate(slots):
            if b + k >= len(words) or not f:
                continue
            w = words[b + k]
            if TEXT_LO <= w < TEXT_HI and f not in match and w not in rev:
                if accept(f, w, "vtable %s slot %d" % (name, k)):
                    added += 1
    return added


def dedup(seq):
    seen, out = set(), []
    for x in seq:
        if x not in seen:
            seen.add(x)
            out.append(x)
    return out


def main():
    gp_path, gx_path, cls_path, map_path = sys.argv[1:5]  # + slus, xbe, syms (vtables)
    gp, gx = load_graph(gp_path), load_graph(gx_path)
    cat, pname = {}, {}
    for r in csv.DictReader(open(cls_path), delimiter="\t"):
        cat[int(r["addr"], 16)] = r["category"]
        pname[int(r["addr"], 16)] = r["symbol"]
    portable = {a for a in gp if cat.get(a) not in SKIP_CATS}

    match, rev, evid = {}, {}, {}

    def accept(p, x, why):
        if p in match or x in rev or p not in portable or x not in gx:
            return False
        match[p], rev[x], evid[p] = x, p, why
        return True

    # 0. pairs verified by the oracle (tools/ghidra/verified_pairs.csv) always win
    import os
    vp = os.path.join(os.path.dirname(map_path), "verified_pairs.csv")
    if os.path.exists(vp):
        for r in csv.DictReader(open(vp)):
            accept(int(r["ps2_addr"], 16), int(r["xbox_va"], 16), r["evidence"])
    n_ver = len(match)

    # 1. bindings
    for r in csv.DictReader(open(map_path)):
        if r["evidence"].startswith("binding"):
            accept(int(r["ps2_addr"], 16), int(r["xbox_va"], 16), r["evidence"])
    n_bind = len(match) - n_ver

    # 2. unique strings
    def owners(g):
        d = collections.defaultdict(set)
        for a, f in g.items():
            for s in f["strs"]:
                d[s].add(a)
        return d
    sp, sx = owners(gp), owners(gx)
    for s in sp.keys() & sx.keys():
        if len(sp[s]) == 1 and len(sx[s]) == 1 and len(s) >= 6:
            accept(next(iter(sp[s])), next(iter(sx[s])), "string " + s[:40])
    n_str = len(match) - n_bind - n_ver

    # 3./4. propagate until nothing changes
    callers_p, callers_x = collections.defaultdict(set), collections.defaultdict(set)
    for a, f in gp.items():
        for c in f["calls"]:
            callers_p[c].add(a)
    for a, f in gx.items():
        for c in f["calls"]:
            callers_x[c].add(a)
    vtables, xwords, xpos = load_vtables(sys.argv[5], sys.argv[6], sys.argv[7])
    weak = set()
    rounds = 0
    while True:
        rounds += 1
        votes = collections.defaultdict(collections.Counter)
        for p, x in list(match.items()):
            cp = [c for c in dedup(gp[p]["calls"]) if c in portable]
            cx = [c for c in dedup(gx[x]["calls"]) if TEXT_LO <= c < TEXT_HI]
            # split both lists at callees already matched to each other (in order) and
            # pair the unmatched callees between two anchors by position when the gaps
            # have the same length
            anchors, j = [], 0
            for i, a in enumerate(cp):
                if a in match and match[a] in cx[j:]:
                    k = cx.index(match[a], j)
                    anchors.append((i, k))
                    j = k + 1
            prev = (-1, -1)
            for (i, k) in anchors + [(len(cp), len(cx))]:
                gp_ = [a for a in cp[prev[0] + 1:i] if a not in match]
                gx_ = [b for b in cx[prev[1] + 1:k] if b not in rev]
                if gp_ and len(gp_) == len(gx_):
                    for a, b in zip(gp_, gx_):
                        votes[a][b] += 1
                prev = (i, k)
        for p in portable:
            if p in match:
                continue
            cands = {match[c] for c in callers_p[p] if c in match}
            if not cands:
                continue
            xs = None
            for xc in cands:
                callees = {b for b in gx[xc]["calls"] if b not in rev}
                xs = callees if xs is None else xs & callees
            if xs and len(xs) == 1 and len(cands) >= 2:
                votes[p][next(iter(xs))] += 2
        added = 0
        claimed = collections.Counter()
        best = {}
        for p, c in votes.items():
            (b, n), *rest = c.most_common(2) + [(None, 0)]
            if rest[0][0] is not None and rest[0][1] == n:
                continue  # tie
            best[p] = (b, n)
            claimed[b] += 1
        for p, (b, n) in best.items():
            if claimed[b] > 1:
                continue  # two PS2 functions want the same Xbox one
            if not size_ok(gp[p]["size"], gx[b]["size"]):
                continue
            if accept(p, b, "calls (%d vote%s)" % (n, "s" if n > 1 else "")):
                added += 1
                if n == 1:
                    weak.add(p)
        added += vtable_pass(vtables, xwords, xpos, match, rev, accept)
        if not added:
            break

    with open(map_path, "w", newline="") as o:
        w = csv.writer(o, lineterminator="\n")
        w.writerow(["ps2_addr", "ps2_name", "xbox_va", "evidence"])
        for p in sorted(match):
            w.writerow(["%08x" % p, pname.get(p, gp[p]["name"]), "%08x" % match[p], evid[p]])
    by_cat = collections.Counter(cat.get(p) for p in match)
    tot_cat = collections.Counter(cat.get(p) for p in portable)
    print("rounds %d; matched %d of %d portable PS2 functions (verified %d, bindings %d, "
          "strings %d, call graph %d of which weak %d)"
          % (rounds, len(match), len(portable), n_ver, n_bind, n_str,
             len(match) - n_ver - n_bind - n_str, len(weak)))
    for c in sorted(tot_cat, key=lambda c: -tot_cat[c]):
        print("  %-12s %5d / %5d" % (c, by_cat[c], tot_cat[c]))


if __name__ == "__main__":
    main()
