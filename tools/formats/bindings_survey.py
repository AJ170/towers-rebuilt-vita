"""Which script bindings (LIBCALL targets) the shipped scripts use, and what they cost to port.

LIBCALL A B calls binding number N, where N is the number in stack slot A (pushed by a
PUSHINT before the arguments). A stack-depth simulation of every Lua function finds N for
each call site. Joined with the 500-entry binding table of SLUS_205.78 (index = entry),
the function sizes and what each binding calls in the engine (Ghidra export).

    python -I tools/formats/bindings_survey.py SLUS_205.78 ghidra/graph/ps2.tsv \
        tools/formats/out/slus_functions.tsv out/bindings.tsv disc/ps2/files/WORLDS/*.BFA
"""
import collections
import csv
import io
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0].rsplit("\\", 1)[0])
import luadump as L  # noqa: E402

# stack effect per opcode (simple ones); None = special handling
EFFECT = {
    "PUSHNIL": None, "POP": None, "PUSHINT": 1, "PUSHSTRING": 1, "PUSHNUM": 1,
    "PUSHNEGNUM": 1, "GETLOCAL": 1, "GETGLOBAL": 1, "GETTABLE": -1, "GETDOTTED": 0,
    "GETINDEXED": 0, "PUSHSELF": 1, "SETLOCAL": -1, "SETGLOBAL": -1, "SETTABLE": None,
    "SETLIST": None, "SETMAP": None, "ADD": -1, "ADDI": 0, "SUB": -1, "MULT": -1, "DIV": -1,
    "MINUS": 0, "NOT": 0, "JMPNE": -2, "JMPEQ": -2, "JMPLT": -2, "JMPLE": -2, "JMPGT": -2,
    "JMPGE": -2, "JMPT": -1, "JMPF": -1, "JMP": 0, "PUSHNILJMP": 1, "PUSHINT.s": 1,
    "PUSHSTRING.s": 1, "PUSHNUM.s": 1, "PUSHNEGNUM.s": 1, "ADDI.s": 0, "GETLOCALDOTTED": 1,
}


def binding_table(slus):
    d = open(slus, "rb").read()
    i = d.find(b"@GenerateGibs\0")
    o = i
    while True:  # walk back to the first entry
        fn = struct.unpack_from("<I", d, o - 40 + 36)[0]
        name = d[o - 40:o - 4].split(b"\0", 1)[0]
        if not (0x100000 <= fn < 0x381700) or not name.startswith(b"@"):
            break
        o -= 40
    out = []
    while True:
        fn = struct.unpack_from("<I", d, o + 36)[0]
        name = d[o:o + 36].split(b"\0", 1)[0]
        if not (0x100000 <= fn < 0x381700) or not name.startswith(b"@"):
            break
        out.append((name.decode()[1:], fn))
        o += 40
    return out


def call_sites(im, p):
    """Yield binding numbers of the LIBCALLs of Proto p (None if not a constant)."""
    code, _ = L.decode(im, p)
    by_pc = {pc: (name, arg) for pc, name, arg in code}
    order = [pc for pc, _, _ in code]
    nxt = {order[i]: order[i + 1] for i in range(len(order) - 1)}
    found = []
    start = (0, tuple([None] * p.numparams))
    seen = set()
    work = [start]
    while work:
        pc, stack = work.pop()
        while pc in by_pc:
            key = (pc, stack)
            if key in seen:
                break
            seen.add(key)
            name, arg = by_pc[pc]
            st = list(stack)
            a = arg.split(";")[0].split()
            target = None
            if name in ("END", "RETURN", "TAILCALL"):
                break
            if name == "LIBCALL" or name == "CALL":
                A, B = int(a[0]), int(a[1])
                if name == "LIBCALL":
                    found.append(st[A] if A < len(st) else None)
                st = st[:A] + ([None] * B if B != 0xFF else [])
            elif name == "PUSHNIL":
                st += [None] * max(1, int(a[0]))
            elif name == "POP":
                st = st[:len(st) - int(a[0])]
            elif name in ("PUSHINT", "PUSHINT.s"):
                st.append(int(a[0]))
            elif name == "SETTABLE" or name == "SETLIST":
                st = st[:len(st) - int(a[1])]
            elif name == "SETMAP":
                st = st[:len(st) - 2 * int(a[0])]
            elif name in ("JMPONT", "JMPONF"):
                target = int(arg.split()[1], 16)
                work.append((target, tuple(st)))   # taken: value kept
                st = st[:-1]                       # fall through: popped
                target = None
            elif name in EFFECT and EFFECT[name] is not None:
                e = EFFECT[name]
                if e > 0:
                    st += [None] * e
                elif e < 0:
                    st = st[:len(st) + e]
                if name.startswith("JMP") and "->" in arg:
                    target = int(arg.split()[1], 16)
            else:
                break  # disabled opcodes: stop this path
            if name == "JMP":
                pc = target
                stack = tuple(st)
                continue
            if target is not None:
                work.append((target, tuple(st)))
            if name == "PUSHNILJMP":
                pc = nxt.get(nxt.get(pc))
            else:
                pc = nxt.get(pc)
            stack = tuple(st)
    return found


def main():
    slus, graph, funcs, out_path = sys.argv[1:5]
    bundles = sys.argv[5:]
    table = binding_table(slus)
    size = {}
    for r in csv.DictReader(open(funcs), delimiter="\t"):
        size[int(r["addr"], 16)] = (int(r["size"]), r["demangled"])
    calls = {}
    for line in open(graph, encoding="utf-8", errors="replace"):
        p = line.rstrip("\n").split("\t")
        calls[int(p[0], 16)] = [int(c, 16) for c in p[3].split(",") if c]
    static = collections.Counter()
    levels = collections.defaultdict(set)
    unknown = 0
    for path in bundles:
        data = open(path, "rb").read()
        blob = L.find_script(data)
        if blob is None:
            continue
        im = L.Image(blob)
        protos = set()
        # every Proto reachable from Lua closures in the globals (and table fields)
        def visit(off):
            if off in protos:
                return
            protos.add(off)
            for s in L.Proto(im, off).subs:
                visit(s)
        for (kt, kv), (vt, vv) in L.walk_table(im, im.ptr(0x38)):
            vals = [(vt, vv)]
            if vt == L.T_TABLE:
                vals = [v for _, v in L.walk_table(im, vv)]
            for t, v in vals:
                if t == L.T_FUNCTION and v in im.slots and im.u32(v) < len(im.img):
                    visit(im.ptr(v))
        lvl = path.replace("\\", "/").split("/")[-1].split(".")[0]
        for off in protos:
            for n in call_sites(im, L.Proto(im, off)):
                if n is None:
                    unknown += 1
                else:
                    static[n] += 1
                    levels[n].add(lvl)
    rows = []
    for n, cnt in static.most_common():
        name, fn = table[n] if n < len(table) else ("?", 0)
        sz, dem = size.get(fn, (0, "?"))
        callee_names = sorted({size.get(c, (0, "?"))[1].split("(")[0] for c in calls.get(fn, [])})
        callee_names = [c for c in callee_names if not c.startswith(("lua_", "Verify"))]
        rows.append((n, name, cnt, len(levels[n]), fn, sz, ", ".join(callee_names)[:200]))
    with open(out_path, "w", newline="") as o:
        w = csv.writer(o, delimiter="\t", lineterminator="\n")
        w.writerow(["index", "name", "call_sites", "levels", "ps2_fn", "bytes", "calls"])
        for r in rows:
            w.writerow([r[0], r[1], r[2], r[3], "%06x" % r[4], r[5], r[6]])
    total = sum(r[5] for r in rows)
    print("binding table: %d entries; used by the scripts: %d bindings (%d bytes of MIPS), "
          "%d call sites, %d sites with a non-constant index" % (len(table), len(rows), total,
                                                                 sum(static.values()), unknown))
    for r in rows[:40]:
        print("  %3d %-28s %5d sites %2d levels %5d bytes  %s" % (r[0], r[1][:28], r[2], r[3],
                                                               r[5], r[6][:90]))


if __name__ == "__main__":
    main()
