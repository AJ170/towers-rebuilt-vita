"""Minimal PS2 VU (vector unit) microcode disassembler, for reading the small VU1 programs the
game uploads with VIF MPG commands (rain splashes, drops, cloth, water ...).

    python -I tools/formats/vudis.py <SLUS_205.78> <address of the VIF packet (hex)> [size in qwords]

Finds the MPG command(s) in the packet (VIF code 0x4A: num = instruction count, addr =
start in micro memory) and prints each 64-bit instruction as upper | lower. Covers the
common VU instructions; anything else is printed as raw hex.
"""
import struct
import sys

BC = "xyzw"


def dest(v):
    d = (v >> 21) & 15
    return "".join(c for i, c in enumerate("xyzw") if d & (8 >> i))


def upper(v):
    flags = "".join(f for b, f in ((31, "[I]"), (30, "[E]"), (29, "[M]"), (28, "[D]"), (27, "[T]")) if v >> b & 1)
    ft, fs, fd, op = (v >> 16) & 31, (v >> 11) & 31, (v >> 6) & 31, v & 63
    d = dest(v)
    tbl = {0x00: "ADD", 0x04: "SUB", 0x08: "MADD", 0x0c: "MSUB", 0x10: "MAX", 0x14: "MINI", 0x18: "MUL"}
    if op < 0x1c:
        base = tbl[op & ~3]
        return "%s%s.%s vf%02d, vf%02d, vf%02d%s %s" % (base, BC[op & 3], d, fd, fs, ft, BC[op & 3], flags)
    simple = {0x1c: ("MULq", "q"), 0x1d: ("MAXi", "i"), 0x1e: ("MULi", "i"), 0x1f: ("MINIi", "i"),
              0x20: ("ADDq", "q"), 0x21: ("MADDq", "q"), 0x22: ("ADDi", "i"), 0x23: ("MADDi", "i"),
              0x24: ("SUBq", "q"), 0x25: ("MSUBq", "q"), 0x26: ("SUBi", "i"), 0x27: ("MSUBi", "i")}
    if op in simple:
        n, r = simple[op]
        return "%s.%s vf%02d, vf%02d, %s %s" % (n, d, fd, fs, r, flags)
    three = {0x28: "ADD", 0x29: "MADD", 0x2a: "MUL", 0x2b: "MAX", 0x2c: "SUB", 0x2d: "MSUB",
             0x2e: "OPMSUB", 0x2f: "MINI"}
    if op in three:
        return "%s.%s vf%02d, vf%02d, vf%02d %s" % (three[op], d, fd, fs, ft, flags)
    if op >= 0x3c:
        sp = ((v >> 6) & 31) << 2 | (v & 3)
        acc = {0x00: "ADDA", 0x04: "SUBA", 0x08: "MADDA", 0x0c: "MSUBA", 0x18: "MULA"}
        if sp < 0x10 or 0x18 <= sp < 0x1c:
            return "%s%s.%s ACC, vf%02d, vf%02d%s %s" % (acc[sp & ~3], BC[sp & 3], d, fs, ft, BC[sp & 3], flags)
        names = {0x10: "ITOF0", 0x11: "ITOF4", 0x12: "ITOF12", 0x13: "ITOF15", 0x14: "FTOI0", 0x15: "FTOI4",
                 0x16: "FTOI12", 0x17: "FTOI15", 0x1d: "ABS"}
        if sp in names:
            return "%s.%s vf%02d, vf%02d %s" % (names[sp], d, ft, fs, flags)
        accq = {0x1c: "MULAq", 0x1e: "MULAi", 0x20: "ADDAq", 0x21: "MADDAq", 0x22: "ADDAi", 0x23: "MADDAi",
                0x24: "SUBAq", 0x25: "MSUBAq", 0x26: "SUBAi", 0x27: "MSUBAi"}
        if sp in accq:
            return "%s.%s ACC, vf%02d %s" % (accq[sp], d, fs, flags)
        acc3 = {0x28: "ADDA", 0x29: "MADDA", 0x2a: "MULA", 0x2c: "SUBA", 0x2d: "MSUBA", 0x2e: "OPMULA"}
        if sp in acc3:
            return "%s.%s ACC, vf%02d, vf%02d %s" % (acc3[sp], d, fs, ft, flags)
        if sp == 0x1f:
            return "CLIPw.xyz vf%02d, vf%02d %s" % (fs, ft, flags)
        if sp == 0x2f:
            return "NOP %s" % flags
    return "upper?%08x" % v


def lower(v):
    op = v >> 25
    it, is_, id_ = (v >> 16) & 31, (v >> 11) & 31, (v >> 6) & 31
    d = dest(v)
    imm11 = v & 0x7ff
    if imm11 & 0x400:
        imm11 -= 0x800
    if op == 0x40:
        fn = v & 63
        ari = {0x30: "IADD", 0x31: "ISUB", 0x34: "IAND", 0x35: "IOR"}
        if fn in ari:
            return "%s vi%02d, vi%02d, vi%02d" % (ari[fn], id_, is_, it)
        if fn == 0x32:
            imm5 = (v >> 6) & 31
            imm5 = imm5 - 32 if imm5 & 16 else imm5
            return "IADDI vi%02d, vi%02d, %d" % (it, is_, imm5)
        if fn >= 0x3c:
            sp = ((v >> 6) & 31) << 2 | (v & 3)
            names = {0x30: "MOVE.%s vf%02d, vf%02d", 0x31: "MR32.%s vf%02d, vf%02d",
                     0x34: "LQI.%s vf%02d, (vi%02d++)", 0x35: "SQI.%s vf%02d, (vi%02d++)",
                     0x36: "LQD.%s vf%02d, (--vi%02d)", 0x37: "SQD.%s vf%02d, (--vi%02d)"}
            if sp in (0x30, 0x31):
                return names[sp] % (d, it, is_)
            if sp in (0x34, 0x36):
                return names[sp] % (d, it, is_)
            if sp in (0x35, 0x37):
                return names[sp] % (d, is_, it)
            fsf, ftf = BC[(v >> 21) & 3], BC[(v >> 23) & 3]
            if sp == 0x38:
                return "DIV Q, vf%02d%s, vf%02d%s" % (is_, fsf, it, ftf)
            if sp == 0x39:
                return "SQRT Q, vf%02d%s" % (it, ftf)
            if sp == 0x3a:
                return "RSQRT Q, vf%02d%s, vf%02d%s" % (is_, fsf, it, ftf)
            if sp == 0x3b:
                return "WAITQ"
            if sp == 0x3c:
                return "MTIR vi%02d, vf%02d%s" % (it, is_, fsf)
            if sp == 0x3d:
                return "MFIR.%s vf%02d, vi%02d" % (d, it, is_)
            if sp == 0x3e:
                return "ILWR.%s vi%02d, (vi%02d)" % (d, it, is_)
            if sp == 0x3f:
                return "ISWR.%s vi%02d, (vi%02d)" % (d, it, is_)
            if sp == 0x40:
                return "RNEXT.%s vf%02d, R" % (d, it)
            if sp == 0x41:
                return "RGET.%s vf%02d, R" % (d, it)
            if sp == 0x42:
                return "RINIT R, vf%02d%s" % (is_, fsf)
            if sp == 0x43:
                return "RXOR R, vf%02d%s" % (is_, fsf)
            if sp == 0x64:
                return "MFP.%s vf%02d, P" % (d, it)
            if sp == 0x68:
                return "XTOP vi%02d" % it
            if sp == 0x69:
                return "XITOP vi%02d" % it
            if sp == 0x6c:
                return "XGKICK vi%02d" % is_
            if sp == 0x2f or sp == 0x3f:
                return "NOP"
            if sp == 0x7f or v == 0x8000033c:
                return "NOP"
            if 0x70 <= sp <= 0x7f:
                return "EFU%02x vf%02d" % (sp, is_)
        return "lower?%08x" % v
    if op in (0x00, 0x01):
        return "%s.%s vf%02d, %d(vi%02d)" % ("LQ" if op == 0 else "SQ", d, it if op == 0 else is_,
                                             imm11 * 16, is_ if op == 0 else it)
    if op in (0x04, 0x05):
        return "%s.%s vi%02d, %d(vi%02d)" % ("ILW" if op == 4 else "ISW", d, it, imm11 * 16, is_)
    if op in (0x08, 0x09):
        imm15 = ((v >> 21) & 15) << 11 | (v & 0x7ff)
        return "%s vi%02d, vi%02d, %d" % ("IADDIU" if op == 8 else "ISUBIU", it, is_, imm15)
    flags = {0x10: "FCEQ", 0x11: "FCSET", 0x12: "FCAND", 0x13: "FCOR", 0x14: "FSEQ", 0x15: "FSSET",
             0x16: "FSAND", 0x17: "FSOR", 0x18: "FMEQ", 0x1a: "FMAND", 0x1b: "FMOR", 0x1c: "FCGET"}
    if op in flags:
        return "%s vi%02d, 0x%x" % (flags[op], it, v & 0xffffff)
    br = {0x20: "B", 0x21: "BAL", 0x28: "IBEQ", 0x29: "IBNE", 0x2c: "IBLTZ", 0x2d: "IBGTZ",
          0x2e: "IBLEZ", 0x2f: "IBGEZ"}
    if op in br:
        return "%s vi%02d, vi%02d, %+d" % (br[op], it, is_, imm11)
    if op in (0x24, 0x25):
        return "%s vi%02d" % ("JR" if op == 0x24 else "JALR", is_)
    return "lower?%08x" % v


def disasm(words, start=0):
    out = []
    for k in range(0, len(words) - 1, 2):
        lo, up = words[k], words[k + 1]
        if up >> 31 & 1:                       # I bit: lower word is a float loaded into I
            low = "LOI %r" % struct.unpack("<f", struct.pack("<I", lo))[0]
        else:
            low = lower(lo)
        out.append("%04x: %-40s | %s" % (start + k // 2, upper(up), low))
    return out


def main():
    d = open(sys.argv[1], "rb").read()
    addr = int(sys.argv[2], 16)
    qw = int(sys.argv[3]) if len(sys.argv) > 3 else 64
    o = addr - 0x100000 + 0x80                 # SLUS_205.78 main segment
    words = list(struct.unpack_from("<%dI" % (qw * 4), d, o))
    i = 0
    while i < len(words):
        w = words[i]
        if (w >> 24) & 0x7f == 0x4a:           # MPG
            num = (w >> 16) & 0xff or 256
            at = w & 0xffff
            print("MPG %d instructions at %04x (word %d)" % (num, at, i))
            print("\n".join(disasm(words[i + 1:i + 1 + 2 * num], at)))
            i += 1 + 2 * num
        else:
            i += 1


if __name__ == "__main__":
    main()
