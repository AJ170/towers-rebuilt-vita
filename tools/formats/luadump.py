"""Dump the precompiled Lua script snapshot of a .BF? bundle (asset tag 400).

The snapshot is a serialized Lua 4.0 heap made offline by Stormfront's tools: a lua_State,
the globals table, strings, closures and Protos (stock Lua 4.0 layouts, 32-bit, float
numbers) with **compact variable-length bytecode** (1/2/4-byte instructions, 53 opcodes; see
docs/lua-vm.md). ClScriptVM::SetScriptData (PS2 0x1ce9a0) loads it: u32 count, count u32
offsets of pointer slots, then the image; each slot holds an image offset or -1 (NULL).

    python -I tools/formats/luadump.py <bundle.BFA> [out.txt]      # disassembly
    python -I tools/formats/luadump.py --check <bundle> ...         # decode checks only
"""
import struct
import sys

SCRIPT_TAG = 400

# (name, size in bytes, argument kind). Kinds: "" none, U unsigned, S signed (bias),
# AB = A (bits 15..31) and B (bits 6..14), J = signed byte jump.
OPS = [
    ("END", 1, ""), ("RETURN", 2, "U"), ("CALL", 4, "AB"), ("TAILCALL", 4, "AB"),
    ("PUSHNIL", 2, "U"), ("POP", 2, "U"), ("PUSHINT", 4, "S"), ("PUSHSTRING", 4, "K"),
    ("PUSHNUM", 4, "N"), ("PUSHNEGNUM", 4, "N"), ("GETLOCAL", 2, "U"), ("GETGLOBAL", 4, "K"),
    ("GETTABLE", 2, ""), ("GETDOTTED", 4, "K"), ("GETINDEXED", 2, "U"), ("PUSHSELF", 2, "K"),
    ("CREATETABLE*", 2, "U"), ("SETLOCAL", 2, "U"), ("SETGLOBAL", 4, "K"), ("SETTABLE", 4, "AB"),
    ("SETLIST", 4, "AB"), ("SETMAP", 4, "U"), ("ADD", 1, ""), ("ADDI", 4, "S"), ("SUB", 1, ""),
    ("MULT", 1, ""), ("DIV", 1, ""), ("MINUS", 1, ""), ("NOT", 1, ""), ("JMPNE", 4, "J"),
    ("JMPEQ", 4, "J"), ("JMPLT", 4, "J"), ("JMPLE", 4, "J"), ("JMPGT", 4, "J"), ("JMPGE", 4, "J"),
    ("JMPT", 4, "J"), ("JMPF", 4, "J"), ("JMPONT", 4, "J"), ("JMPONF", 4, "J"), ("JMP", 4, "J"),
    ("PUSHNILJMP", 1, ""), ("FORPREP*", 4, "J"), ("FORLOOP*", 4, "J"), ("LFORPREP*", 4, "J"),
    ("LFORLOOP*", 4, "J"), ("CLOSURE*", 4, "AB"), ("LIBCALL", 4, "AB"),
    ("PUSHINT.s", 2, "S2"), ("PUSHSTRING.s", 2, "K"), ("PUSHNUM.s", 2, "N"),
    ("PUSHNEGNUM.s", 2, "N"), ("ADDI.s", 2, "S2"), ("GETLOCALDOTTED", 4, "LK"),
]
assert len(OPS) == 53
T_USERDATA, T_NIL, T_NUMBER, T_STRING, T_TABLE, T_FUNCTION = range(6)


class Image:
    def __init__(self, blob):
        count = struct.unpack_from("<I", blob, 0)[0]
        self.slots = set(struct.unpack_from("<%dI" % count, blob, 4))
        self.img = blob[4 + 4 * count:]
        self.nfix = count

    def u32(self, off):
        return struct.unpack_from("<I", self.img, off)[0]

    def i16(self, off):
        return struct.unpack_from("<h", self.img, off)[0]

    def f32(self, off):
        return struct.unpack_from("<f", self.img, off)[0]

    def ptr(self, off):
        """Pointer stored at image offset `off` -> image offset or None."""
        v = self.u32(off)
        if v == 0xFFFFFFFF:
            return None
        if off not in self.slots:
            raise ValueError("offset %#x is not a pointer slot (value %#x)" % (off, v))
        return v

    # Lua 4.0 objects -----------------------------------------------------------------
    def tstring(self, off):
        n = self.u32(off + 8)
        return self.img[off + 0x14:off + 0x14 + n].decode("latin-1")

    def tobject(self, off):
        tag = self.u32(off)
        if tag == T_NUMBER:
            return tag, self.f32(off + 4)
        if tag == T_NIL:
            return tag, None
        return tag, self.ptr(off + 4)


def find_script(data):
    size = struct.unpack_from("<I", data, 4)[0]
    n = struct.unpack_from("<I", data, size)[0]
    ents = sorted(struct.unpack_from("<3I", data, size + 4 + 12 * i) for i in range(n))
    offs = sorted(e[1] for e in ents)
    for tag, off, _ in ents:
        if tag == SCRIPT_TAG:
            end = min([o for o in offs if o > off] + [size])
            return data[off:end]
    return None


class Proto:
    # stock Lua 4.0 lobject.h layout
    def __init__(self, im, off):
        self.off = off
        self.knum = im.ptr(off + 0x00)
        self.nknum = im.u32(off + 0x04)
        self.kstr = im.ptr(off + 0x08)
        self.nkstr = im.u32(off + 0x0C)
        self.kproto = im.ptr(off + 0x10)
        self.nkproto = im.u32(off + 0x14)
        self.code = im.ptr(off + 0x18)
        self.ncode = im.u32(off + 0x1C)
        self.numparams = im.i16(off + 0x20)
        self.is_vararg = im.i16(off + 0x22)
        self.maxstack = im.i16(off + 0x24)
        self.line = im.u32(off + 0x3C)
        src = im.ptr(off + 0x40)
        self.source = im.tstring(src) if src is not None else "?"
        self.strs = [im.tstring(im.ptr(self.kstr + 4 * i)) for i in range(self.nkstr)] if self.nkstr else []
        self.nums = [im.f32(self.knum + 4 * i) for i in range(self.nknum)] if self.nknum else []
        self.subs = [im.ptr(self.kproto + 4 * i) for i in range(self.nkproto)] if self.nkproto else []


def decode(im, p):
    """Decode a Proto's code. Returns [(pc, opname, text)], stops at END."""
    out = []
    pc = p.code
    while True:
        b = im.img[pc]
        op = b & 0x3F
        if op >= len(OPS):
            raise ValueError("bad opcode %d at %#x" % (op, pc))
        name, size, kind = OPS[op]
        if size == 1:
            w = b
        elif size == 2:
            w = struct.unpack_from("<H", im.img, pc)[0]
        else:
            w = im.u32(pc)
        nxt = pc + size
        u = w >> 6
        if kind == "":
            arg = ""
        elif kind == "U":
            arg = str(u)
        elif kind == "S":
            arg = str(u - 0x1FFFFFF)
        elif kind == "S2":
            arg = str(u - 0x1FF)
        elif kind == "K":
            arg = "%d ; %r" % (u, p.strs[u] if u < len(p.strs) else "<bad kstr>")
        elif kind == "N":
            arg = "%d ; %s" % (u, p.nums[u] if u < len(p.nums) else "<bad knum>")
        elif kind == "AB":
            arg = "%d %d" % (w >> 15, (w >> 6) & 0x1FF)
        elif kind == "LK":
            b_ = (w >> 6) & 0x1FF
            arg = "%d %d ; %r" % (w >> 15, b_, p.strs[b_] if b_ < len(p.strs) else "<bad kstr>")
        elif kind == "J":
            arg = "-> %04x" % (nxt + u - 0x1FFFFFF - p.code)
        out.append((pc - p.code, name, arg))
        pc = nxt
        if op == 0:
            return out, pc - p.code


def walk_table(im, hoff):
    """Lua 4.0 Hash: node*, htag, size, firstfree, next, mark, marked. Node = 20 bytes."""
    node = im.ptr(hoff)
    size = im.u32(hoff + 8)
    for i in range(size):
        n = node + 20 * i
        kt, kv = im.tobject(n)
        if kt == T_NIL:
            continue
        vt, vv = im.tobject(n + 8)
        yield (kt, kv), (vt, vv)


def dump(path, out, check_only=False):
    data = open(path, "rb").read()
    blob = find_script(data)
    if blob is None:
        print("%s: no script asset" % path)
        return None
    im = Image(blob)
    gt = im.ptr(0x38)  # lua_State->gt (globals), as used by GETGLOBAL
    stats = {"globals": 0, "functions": 0, "protos": 0, "insns": 0, "bytes": 0,
             "ops": [0] * len(OPS), "cfuncs": 0, "tables": 0}
    seen = set()

    def emit(s):
        if not check_only:
            out.write(s + "\n")

    def do_proto(off, name, depth):
        if off in seen:
            return
        seen.add(off)
        p = Proto(im, off)
        code, nbytes = decode(im, p)
        stats["protos"] += 1
        stats["insns"] += len(code)
        stats["bytes"] += nbytes
        for _, n_, _ in code:
            stats["ops"][[o[0] for o in OPS].index(n_)] += 1
        emit("%sfunction %s  ; %s:%d params %d%s stack %d, %d insns / %d bytes (ncode %d)"
             % ("  " * depth, name, p.source, p.line, p.numparams,
                " ..." if p.is_vararg else "", p.maxstack, len(code), nbytes, p.ncode))
        for pc, n_, a in code:
            emit("%s  %04x  %-14s %s" % ("  " * depth, pc, n_, a))
        for i, s in enumerate(p.subs):
            do_proto(s, "%s/%d" % (name, i), depth + 1)

    def do_value(name, vt, vv, depth=0):
        if vt == T_FUNCTION:
            # a Lua closure's f.l is a pointer slot of the image; a C closure's f.c is a
            # native address (filled in at run time)
            # Lua closure: f.l -> a Proto inside the image. ~60 closures per snapshot hold
            # native addresses of Stormfront's offline tool (C functions it registered);
            # they are meaningless at run time (scripts reach C code through LIBCALL).
            f = im.u32(vv)
            isc = vv not in im.slots or f == 0xFFFFFFFF or f >= len(im.img)
            if isc:
                stats["cfuncs"] += 1
                stats.setdefault("cnames", []).append(name)
                emit("%s%s = <C function>" % ("  " * depth, name))
            else:
                stats["functions"] += 1
                do_proto(im.ptr(vv), name, depth)
        elif vt == T_TABLE and depth < 4:
            stats["tables"] += 1
            emit("%s%s = {" % ("  " * depth, name))
            for (kt, kv), (t2, v2) in walk_table(im, vv):
                k = im.tstring(kv) if kt == T_STRING else ("%g" % kv if kt == T_NUMBER else "?")
                do_value(name + "." + k, t2, v2, depth + 1)
            emit("%s}" % ("  " * depth))
        elif vt == T_NUMBER:
            emit("%s%s = %g" % ("  " * depth, name, vv))
        elif vt == T_STRING:
            emit("%s%s = %r" % ("  " * depth, name, im.tstring(vv)))

    emit("-- %s: script snapshot %d bytes, %d pointer slots" % (path, len(blob), im.nfix))
    for (kt, kv), (vt, vv) in walk_table(im, gt):
        stats["globals"] += 1
        name = im.tstring(kv) if kt == T_STRING else repr(kv)
        do_value(name, vt, vv)
    return stats


def main():
    args = sys.argv[1:]
    check = args and args[0] == "--check"
    if check:
        tot = None
        for p in args[1:]:
            s = dump(p, None, True)
            if s is None:
                continue
            print("%-40s globals %4d functions %4d protos %4d insns %6d bytes %7d"
                  % (p, s["globals"], s["functions"], s["protos"], s["insns"], s["bytes"]))
            if tot is None:
                tot = s
            else:
                for k in s:
                    if k == "ops":
                        tot[k] = [a + b for a, b in zip(tot[k], s[k])]
                    else:
                        tot[k] += s[k]
        if tot:
            print("opcode use (all files):")
            print("  " + ", ".join("%s %d" % (OPS[i][0], n) for i, n in enumerate(tot["ops"]) if n))
            unused = [OPS[i][0] for i, n in enumerate(tot["ops"]) if not n]
            print("  unused:", ", ".join(unused))
        return
    out = open(args[1], "w", newline="\n") if len(args) > 1 else sys.stdout
    s = dump(args[0], out)
    if s:
        print("globals %(globals)d, Lua functions %(functions)d, C functions %(cfuncs)d, "
              "protos %(protos)d, instructions %(insns)d" % s, file=sys.stderr)


if __name__ == "__main__":
    main()
