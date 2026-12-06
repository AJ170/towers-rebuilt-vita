"""Disassemble the Xbox (NV2A) vertex shader programs in Default.xbe.

    python -I tools/formats/xbvs.py <Default.xbe> [<index> ...]      (default: all 67)

The game creates 67 vertex shaders at start-up (0xe2030: declaration table 0x1c2d30, 0x20
bytes each, function pointers at 0x1c2c20) and selects them with 0xe2000(n). A program =
u32 header {u16 0x2078, u16 instruction count}, then 16-byte NV2A instructions
(4 dwords, the first always 0). Field layout (the same one the xemu emulator uses):
  dword 1: ILU op 25:3, MAC op 21:4, constant 13:8, input v 9:4, A neg 8, A swizzle 0:8
  dword 2: A temp 28:4, A mux 26:2, B neg 25, B swizzle 17:8, B temp 13:4, B mux 11:2,
           C neg 10, C swizzle 2:8, C temp high 0:2
  dword 3: C temp low 30:2, C mux 28:2, MAC temp mask 24:4, temp 20:4, ILU temp mask 16:4,
           output mask 12:4, output is a register 11, output address 3:8, output from ILU 2,
           a0.x relative 1, last instruction 0
  mux: 1 = temp r, 2 = input v, 3 = constant c (hardware index; D3D numbering = index - 96,
  so SetVertexShaderConstant(96 + k) is c[k] here printed as "c<hw-96>").
  Outputs: 0 oPos, 3 oD0, 4 oD1, 5 oFog, 6 oPts, 7 oB0, 8 oB1, 9-12 oT0-oT3. r12 = oPos.
Inputs v0..v15 follow the declaration (stream registers).
"""
import struct
import sys

MAC = ["nop", "mov", "mul", "add", "mad", "dp3", "dph", "dp4", "dst", "min", "max", "slt",
       "sge", "arl", "?14", "?15"]
ILU = ["nop", "mov", "rcp", "rcc", "rsq", "exp", "log", "lit"]
MACARGS = {"mov": "A", "mul": "AB", "add": "AC", "mad": "ABC", "dp3": "AB", "dph": "AB",
           "dp4": "AB", "dst": "AB", "min": "AB", "max": "AB", "slt": "AB", "sge": "AB", "arl": "A"}
OUT = {0: "oPos", 3: "oD0", 4: "oD1", 5: "oFog", 6: "oPts", 7: "oB0", 8: "oB1",
       9: "oT0", 10: "oT1", 11: "oT2", 12: "oT3"}
SW = "xyzw"


def bits(w, pos, n):
    return (w >> pos) & ((1 << n) - 1)


def mask(m):
    return "".join(c for c, b in zip("xyzw", (8, 4, 2, 1)) if m & b)


def swz(s):
    t = "".join(SW[(s >> sh) & 3] for sh in (6, 4, 2, 0))
    if t == "xyzw":
        return ""
    if t == t[0] * 4:
        return "." + t[0]
    return "." + t


def param(mux, neg, sw, r, v, c, a0):
    if mux == 1:
        s = "r%d" % r
    elif mux == 2:
        s = "v%d" % v
    elif mux == 3:
        s = ("c[a0.x+%d]" if a0 else "c%d") % (c - 96)
    else:
        s = "?mux0"
    return ("-" if neg else "") + s + swz(sw)


def decode(ins):
    _, w1, w2, w3 = ins
    ilu, mac = MAC and ILU[bits(w1, 25, 3)], MAC[bits(w1, 21, 4)]
    c, v = bits(w1, 13, 8), bits(w1, 9, 4)
    a0 = bits(w3, 1, 1)
    A = param(bits(w2, 26, 2), bits(w1, 8, 1), bits(w1, 0, 8), bits(w2, 28, 4), v, c, a0)
    B = param(bits(w2, 11, 2), bits(w2, 25, 1), bits(w2, 17, 8), bits(w2, 13, 4), v, c, a0)
    C = param(bits(w3, 28, 2), bits(w2, 10, 1), bits(w2, 2, 8),
              (bits(w2, 0, 2) << 2) | bits(w3, 30, 2), v, c, a0)
    macmask, r, ilumask = bits(w3, 24, 4), bits(w3, 20, 4), bits(w3, 16, 4)
    omask, orb, oaddr, omux = bits(w3, 12, 4), bits(w3, 11, 1), bits(w3, 3, 8), bits(w3, 2, 1)
    out = []
    oname = OUT.get(oaddr, "o?%d" % oaddr) if orb else "c%d" % (oaddr - 96)
    if mac != "nop":
        dsts = []
        if macmask:
            dsts.append(("r%d" % r if r != 12 else "oPos") + "." + mask(macmask))
        if omask and not omux:
            dsts.append(oname + "." + mask(omask))
        if mac == "arl":
            dsts = ["a0.x"]
        args = [{"A": A, "B": B, "C": C}[k] for k in MACARGS[mac]]
        out.append("%-4s %s, %s" % (mac, " & ".join(dsts) or "(none)", ", ".join(args)))
    if ilu != "nop":
        dsts = []
        if ilumask:
            dsts.append("r1." + mask(ilumask) if mac != "nop" else ("r%d" % r) + "." + mask(ilumask))
        if omask and omux:
            dsts.append(oname + "." + mask(omask))
        out.append("%-4s %s, %s" % (ilu, " & ".join(dsts) or "(none)", C))
    return out or ["nop"], bits(w3, 0, 1)


def program(d, off):
    hdr = struct.unpack_from("<I", d, off)[0]
    typ, n = hdr & 0xffff, hdr >> 16
    lines = []
    for i in range(n):
        ins = struct.unpack_from("<4I", d, off + 4 + 16 * i)
        ops, final = decode(ins)
        lines += ["%3d  %s" % (i, o) for o in ops]
        if final:
            break
    return typ, n, lines


class Xbe:
    def __init__(self, path):
        self.d = open(path, "rb").read()
        base = struct.unpack_from("<I", self.d, 0x104)[0]
        n = struct.unpack_from("<I", self.d, 0x11c)[0]
        sh = struct.unpack_from("<I", self.d, 0x120)[0] - base
        self.secs = [struct.unpack_from("<5I", self.d, sh + 56 * i) for i in range(n)]

    def off(self, a):
        for _fl, va, _vs, ra, rs in self.secs:
            if va <= a < va + rs:
                return ra + a - va
        raise ValueError("va %x not in the file" % a)

    def u32(self, a):
        return struct.unpack_from("<I", self.d, self.off(a))[0]


def decl(x, i):
    """Vertex declaration tokens (D3DVSD) of shader i: stream / register / type."""
    out = []
    a = 0x1c2d30 + 0x20 * i
    for k in range(8):
        t = x.u32(a + 4 * k)
        if t == 0xffffffff:
            break
        out.append("%08x" % t)
    return " ".join(out)


def main():
    x = Xbe(sys.argv[1])
    idx = [int(s, 0) for s in sys.argv[2:]] or range(0x43)
    for i in idx:
        fp = x.u32(0x1c2c20 + 4 * i)
        typ, n, lines = program(x.d, x.off(fp))
        print("vertex shader %d (0x%x) at 0x%x: type %04x, %d instructions; declaration %s" % (
            i, i, fp, typ, n, decl(x, i)))
        print("\n".join(lines))
        print()


if __name__ == "__main__":
    main()
