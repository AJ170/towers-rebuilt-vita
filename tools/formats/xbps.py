"""Print Xbox pixel shaders (D3DPIXELSHADERDEF = NV2A register-combiner settings) from
Default.xbe in readable form.

    python -I tools/formats/xbps.py <Default.xbe> <table va> <index> [<index> ...]

The game selects pixel shaders by number (0xe1fc0(n) -> table at 0x1bce20 of pointers to
D3DPIXELSHADERDEF, 0xf0 bytes). Each combiner stage computes, per RGB and alpha:
    AB = A*B (or A.B dot), CD = C*D (or dot), SUM = AB + CD (or mux), output scaled.
Final combiner: rgb = A*B + (1-A)*C + D (with E*F product and V1+R0 sum available), alpha = G.
"""
import struct
import sys

REG = ["0", "c0", "c1", "fog", "v0", "v1", "?6", "?7", "t0", "t1", "t2", "t3", "r0", "r1",
       "v1r0", "ef"]
MAP = ["{}", "(1-{})", "(2*{}-1)", "-(2*{}-1)", "({}-.5)", "-({}-.5)", "{}", "-{}"]
OMAP = {0: "", 1: " bias(-.5)", 2: " x2", 3: " x2 bias", 4: " x4", 6: " /2"}
TEXMODE = ["none", "project2d", "project3d", "cubemap", "passthru", "clipplane", "bumpenvmap",
           "bumpenvmap_lum", "brdf", "dot_st", "dot_zw", "dot_rfl_diffuse", "dot_rfl_specular",
           "dot_stq", "dot_rfl_specular_const", "?15", "dpndnt_ar", "dpndnt_gb", "dotproduct"]


def inp(b, alpha):
    r = REG[b & 15]
    ch = ".a" if b & 0x10 else (".b" if alpha else ".rgb")
    if alpha and not b & 0x10:
        ch = ".b"
    return MAP[(b >> 5) & 7].format(r + ch) if r != "0" else MAP[(b >> 5) & 7].format("0")


def stage(inw, outw, alpha):
    a, b, c, d = [(inw >> s) & 0xff for s in (24, 16, 8, 0)]
    cd, ab, sm = outw & 15, (outw >> 4) & 15, (outw >> 8) & 15
    ops = []
    dot_ab, dot_cd, mux = outw & 0x2000, outw & 0x1000, outw & 0x4000
    if ab:
        ops.append("%s = %s %s %s" % (REG[ab], inp(a, alpha), "." if dot_ab else "*", inp(b, alpha)))
    if cd:
        ops.append("%s = %s %s %s" % (REG[cd], inp(c, alpha), "." if dot_cd else "*", inp(d, alpha)))
    if sm:
        ops.append("%s = %s %s %s" % (REG[sm], "%s*%s" % (inp(a, alpha), inp(b, alpha)),
                                      "mux" if mux else "+", "%s*%s" % (inp(c, alpha), inp(d, alpha))))
    sc = OMAP.get((outw >> 15) & 7, " ?map")
    return "; ".join(ops) + (sc if ops else "")


def dump(d, va_of, ptr):
    ps = struct.unpack_from("<60I", d, va_of(ptr))
    al_in, fin_abcd, fin_efg = ps[0:8], ps[8], ps[9]
    c0, c1, al_out, rgb_in = ps[10:18], ps[18:26], ps[26:34], ps[34:42]
    rgb_out, count, texmodes = ps[45:53], ps[53], ps[54]
    n = count & 0xff
    print("  textures:", [TEXMODE[(texmodes >> (5 * i)) & 31] if ((texmodes >> (5 * i)) & 31) < len(TEXMODE) else "?" for i in range(4)],
          "dotmap %x inputtex %x" % (ps[55], ps[56]))
    for i in range(n):
        print("  stage %d rgb  : %s" % (i, stage(rgb_in[i], rgb_out[i], False)))
        print("  stage %d alpha: %s" % (i, stage(al_in[i], al_out[i], True)))
        if c0[i] or c1[i]:
            print("           c0 = %08x  c1 = %08x" % (c0[i], c1[i]))
    a, b, c, dd = [(fin_abcd >> s) & 0xff for s in (24, 16, 8, 0)]
    e, f, g = [(fin_efg >> s) & 0xff for s in (24, 16, 8)]
    print("  final rgb = %s*%s + (1-%s)*%s + %s   (E*F = %s*%s)" % (
        inp(a, False), inp(b, False), inp(a, False), inp(c, False), inp(dd, False), inp(e, False), inp(f, False)))
    print("  final alpha = %s   final consts %08x %08x" % (inp(g, True), ps[43], ps[44]))


def main():
    d = open(sys.argv[1], "rb").read()
    base = struct.unpack_from("<I", d, 0x104)[0]
    n = struct.unpack_from("<I", d, 0x11c)[0]
    sh = struct.unpack_from("<I", d, 0x120)[0] - base
    secs = [struct.unpack_from("<5I", d, sh + 56 * i) for i in range(n)]

    def va_of(a):
        for _fl, va, _vs, ra, rs in secs:
            if va <= a < va + rs:
                return ra + a - va
        raise ValueError("va %x not in file" % a)
    table = int(sys.argv[2], 16)
    for s in sys.argv[3:]:
        i = int(s, 0)
        ptr = struct.unpack_from("<I", d, va_of(table + 4 * i))[0]
        print("pixel shader %d (0x%x) at 0x%x" % (i, i, ptr))
        dump(d, va_of, ptr)


if __name__ == "__main__":
    main()
