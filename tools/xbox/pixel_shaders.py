"""The game's 28 Xbox pixel shaders (register-combiner programs) -> GLSL ES 1.00 fragment shaders.

The definitions are XDK D3DPIXELSHADERDEF records (0xF0 bytes) in Default.xbe's data, indexed by
the pointer table at 0x1BCE20 (the game selects one with 0xE1FC0, docs/xbox-render-functions.md).

    python -I tools/xbox/pixel_shaders.py <Default.xbe> <out dir> [--expect <file>]

Writes <out dir>/xbox_ps_NN.frag (one GLSL fragment shader each), <out dir>/xbox_ps.h (their
constant defaults and constant mappings, for the renderer) and <out dir>/xbox_ps.txt (a readable
listing of every program). With --expect, also writes test vectors: fixed inputs and the
expected output of each shader, computed by an independent evaluator (evaluate() below), for
tests/ps_check.c.

Semantics follow the NV2A register combiners as TooTawersRecomp's nv2a_d3d11_ps.inc implements
them for this game: input mappings (unsigned identity / invert / expand / half-bias / signed /
negate), per-stage AB, CD and AB+CD or mux, output scale / bias clamped to [-1, 1], r0.a starts
as t0.a, the final combiner A*B + (1-A)*C + D with E*F and V1+R0. Texture stage modes used by
the game: none, 2D (projective), DOTPRODUCT, DOT_ST (dependent lookup).

GLSL interface (the vertex shaders write the varyings):
  varying vec4 v_col0, v_col1;          diffuse, specular (V0, V1)
  varying vec4 v_tex0..v_tex3;          texture coordinates of stages 0-3
  varying float v_fog;                  fog factor (1 = no fog), FOG register alpha
  uniform sampler2D u_tex0..u_tex3;
  uniform vec4 u_c0[8], u_c1[8], u_fc0, u_fc1;   combiner constants (defaults in xbox_ps.h)
  uniform vec3 u_fog_color;
  uniform vec2 u_alpha_test;            x: 0 off, 1 GEQUAL, 2 GREATER; y: reference (0..1)
"""
import os
import struct
import sys

TABLE_VA, COUNT = 0x1BCE20, 28
REGS = {0: 'ZERO', 1: 'C0', 2: 'C1', 3: 'FOG', 4: 'V0', 5: 'V1', 8: 'T0', 9: 'T1', 10: 'T2', 11: 'T3',
        12: 'R0', 13: 'R1', 14: 'V1R0_SUM', 15: 'EF_PROD'}
MAPS = ['unsigned', 'unsigned_invert', 'expand_normal', 'expand_negate', 'halfbias_normal',
        'halfbias_negate', 'signed', 'signed_negate']
OPS = {0: 'identity', 1: 'bias', 2: 'x2', 3: 'x2_bias', 4: 'x4', 6: 'div2'}
TEXMODES = {0: 'none', 1: '2D', 2: '3D', 3: 'cube', 4: 'passthru', 5: 'clipplane', 6: 'bumpenv',
            7: 'bumpenv_lum', 8: 'brdf', 9: 'dot_st', 10: 'dot_zw', 11: 'dot_rflct_diff',
            12: 'dot_rflct_spec', 13: 'dot_str_3d', 14: 'dot_str_cube', 15: 'dpndnt_ar',
            16: 'dpndnt_gb', 17: 'dotproduct', 18: 'dot_rflct_spec_const'}
# GLSL names of the registers inside the generated shader
# (lower case and prefixed: vitaGL translates GLSL to Cg, where names such as FOG are semantics)
GL = {0: 'zero4', 1: 'rc0', 2: 'rc1', 3: 'rfog', 4: 'rv0', 5: 'rv1', 8: 'rt0', 9: 'rt1', 10: 'rt2',
      11: 'rt3', 12: 'rr0', 13: 'rr1', 14: 'rsum', 15: 'rprod'}


class XBE:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        base = struct.unpack_from('<I', self.d, 0x104)[0]
        ns = struct.unpack_from('<I', self.d, 0x11C)[0]
        sh = struct.unpack_from('<I', self.d, 0x120)[0] - base
        self.secs = [struct.unpack_from('<5I', self.d, sh + i * 56)[1:5] for i in range(ns)]

    def read(self, va, n):
        for v, vs, ra, rs in self.secs:
            if v <= va and va + n <= v + rs:
                return self.d[ra + va - v:ra + va - v + n]
        raise ValueError('VA %x not in the file' % va)


def decode(raw):
    w = struct.unpack('<60I', raw)
    return {
        'alpha_in': w[0:8], 'fin_abcd': w[8], 'fin_efg': w[9], 'c0': w[10:18], 'c1': w[18:26],
        'alpha_out': w[26:34], 'rgb_in': w[34:42], 'compare': w[42], 'fc0': w[43], 'fc1': w[44],
        'rgb_out': w[45:53], 'count': w[53] & 0xFF, 'count_flags': w[53] >> 8, 'texmodes': w[54],
        'dotmap': w[55], 'inputtex': w[56], 'c0map': w[57], 'c1map': w[58], 'fconsts': w[59]}


def inputs(dw):
    """A, B, C, D (or E, F, G, -) of an input dword: (register, alpha?, mapping)."""
    return [((dw >> s) & 15, (dw >> s >> 4) & 1, (dw >> s >> 5) & 7) for s in (24, 16, 8, 0)]


def texmode(p, k):
    return (p['texmodes'] >> (5 * k)) & 31


def color(c):
    """D3DCOLOR (ARGB) -> (r, g, b, a) floats."""
    return (((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0, ((c >> 24) & 255) / 255.0)


# ---- readable listing ----------------------------------------------------------------------

def fmt_in(r, a, m, alpha_port):
    ch = ('a' if a else 'b') if alpha_port else ('a' if a else 'rgb')
    s = '%s.%s' % (REGS.get(r, 'R?%d' % r), ch)
    return s if m == 0 else '%s(%s)' % (MAPS[m], s)


def listing(i, p):
    out = ['ps %02d: %d combiner stage(s), flags %03X, texture modes %s' % (
        i, p['count'], p['count_flags'], ' '.join(TEXMODES.get(texmode(p, k), '?') for k in range(4)))]
    for k in range(p['count']):
        for port, ins, outw in (('rgb', p['rgb_in'][k], p['rgb_out'][k]), ('a  ', p['alpha_in'][k], p['alpha_out'][k])):
            a, b, c, d = (fmt_in(*x, alpha_port=port == 'a  ') for x in inputs(ins))
            ab = ('dot(%s, %s)' if (outw >> 13) & 1 else '%s * %s') % (a, b)
            cd = ('dot(%s, %s)' if (outw >> 12) & 1 else '%s * %s') % (c, d)
            dst = [REGS.get((outw >> s) & 15) for s in (4, 0, 8)]
            mux = 'mux' if (outw >> 14) & 1 else 'sum'
            out.append('  %d %s: %s = %s | %s = %s | %s = %s  [%s]' % (
                k, port, dst[0] if dst[0] != 'ZERO' else '-', ab, dst[1] if dst[1] != 'ZERO' else '-', cd,
                dst[2] if dst[2] != 'ZERO' else '-', mux, OPS.get((outw >> 15) & 7, '?')))
    if p['fin_abcd'] or p['fin_efg']:
        a, b, c, d = (fmt_in(*x, alpha_port=False) for x in inputs(p['fin_abcd']))
        e, f, g, _ = inputs(p['fin_efg'])
        out.append('  final: rgb = %s * %s + (1 - %s) * %s + %s; E*F = %s * %s; alpha = %s; settings %02X' % (
            a, b, a, c, d, fmt_in(*e, alpha_port=False), fmt_in(*f, alpha_port=False),
            fmt_in(*g, alpha_port=True), p['fin_efg'] & 0xFF))
    else:
        out.append('  final: none (output = R0)')
    out.append('  constants c0 %s  c1 %s  fc0 %08X fc1 %08X  c0map %08X c1map %08X' % (
        ' '.join('%08X' % c for c in p['c0'][:max(p['count'], 1)]),
        ' '.join('%08X' % c for c in p['c1'][:max(p['count'], 1)]), p['fc0'], p['fc1'], p['c0map'], p['c1map']))
    return '\n'.join(out)


# ---- GLSL ----------------------------------------------------------------------------------

def gl_map(m, x):
    return ['max(%s, 0.0)', '(1.0 - clamp(%s, 0.0, 1.0))', '(2.0 * max(%s, 0.0) - 1.0)',
            '(-2.0 * max(%s, 0.0) + 1.0)', '(max(%s, 0.0) - 0.5)', '(-max(%s, 0.0) + 0.5)',
            '(%s)', '(-(%s))'][m] % x


def gl_rgb(r, a, m):
    if r == 0:
        return gl_map(m, '0.0') if a else gl_map(m, 'vec3(0.0)')
    return ('vec3(%s)' % gl_map(m, '%s.a' % GL[r])) if a else gl_map(m, '%s.rgb' % GL[r])


def gl_alpha(r, a, m):
    if r == 0:
        return gl_map(m, '0.0')
    return gl_map(m, '%s.%s' % (GL[r], 'a' if a else 'b'))


def gl_op(op, x):
    return {1: 'clamp(%s - 0.5, -1.0, 1.0)', 2: 'clamp(%s * 2.0, -1.0, 1.0)',
            3: 'clamp((%s - 0.5) * 2.0, -1.0, 1.0)', 4: 'clamp(%s * 4.0, -1.0, 1.0)',
            6: 'clamp(%s * 0.5, -1.0, 1.0)'}.get(op, 'clamp(%s, -1.0, 1.0)') % x


def dotmap(p, k, reg):
    m = (p['dotmap'] >> (4 * (k - 1))) & 7 if k >= 1 else 0
    return ('%s.rgb' % reg) if m == 0 else '(%s.rgb * 2.0 - 1.0)' % reg


def glsl(i, p):
    # Written in the plain GLSL ES 1.00 that vitaGL's GLSL-to-Cg translator takes (as in
    # an earlier port): no #version / precision line, no preprocessor, one declaration per line,
    # texture2D only. A desktop GL test prepends "#version 100" and a precision line.
    L = ['// Xbox pixel shader %d of The Two Towers (generated by tools/xbox/pixel_shaders.py)' % i]
    L += ['varying vec4 %s;' % v for v in ('v_col0', 'v_col1', 'v_tex0', 'v_tex1', 'v_tex2', 'v_tex3')]
    L += ['varying float v_fog;']
    L += ['uniform sampler2D u_tex%d;' % k for k in range(4)]
    L += ['uniform vec4 u_c0[8];', 'uniform vec4 u_c1[8];', 'uniform vec4 u_fc0;', 'uniform vec4 u_fc1;',
          'uniform vec3 u_fog_color;',
          'uniform vec2 u_alpha_test;   // x: 0 off, 1 GEQUAL, 2 GREATER; y: reference (0..1)',
          'void main()', '{']
    L += ['  vec4 %s = vec4(0.0);' % r for r in ('zero4', 'rt0', 'rt1', 'rt2', 'rt3', 'rr0', 'rr1', 'rsum', 'rprod')]
    L += ['  vec4 rc0 = vec4(0.0);', '  vec4 rc1 = vec4(0.0);', '  vec4 rv0 = v_col0;', '  vec4 rv1 = v_col1;',
          '  vec4 rfog = vec4(u_fog_color, v_fog);', '  float dp1 = 0.0;']
    modes = [texmode(p, k) for k in range(4)]
    for k, m in enumerate(modes):
        if m == 0:
            continue
        if m == 1:
            L.append('  rt%d = texture2D(u_tex%d, v_tex%d.xy / v_tex%d.w);' % (k, k, k, k))
        elif m == 17:            # DOTPRODUCT: dot of this stage's coordinates with an earlier texel
            src = 'rt%d' % (((p['inputtex'] >> 16) & 1) if k == 2 else 0)
            L.append('  dp1 = dot(v_tex%d.xyz, %s);' % (k, dotmap(p, k, src)))
        elif m == 9:             # DOT_ST: 2D lookup at (previous dot, this stage's dot)
            src = 'rt%d' % (((p['inputtex'] >> 16) & 1) if k == 2 else ((p['inputtex'] >> 20) & 3) if k == 3 else 0)
            L.append('  rt%d = texture2D(u_tex%d, vec2(dp1, dot(v_tex%d.xyz, %s)));' % (k, k, k, dotmap(p, k, src)))
        else:
            raise ValueError('ps %d: texture mode %d not translated' % (i, m))
    L.append('  rr0.a = rt0.a;')
    unique0, unique1 = p['count_flags'] & 0x010, p['count_flags'] & 0x100
    mux_msb = p['count_flags'] & 0x001
    for k in range(p['count']):
        ri, ro, ai, ao = p['rgb_in'][k], p['rgb_out'][k], p['alpha_in'][k], p['alpha_out'][k]
        L.append('  { // stage %d' % k)
        L.append('    rc0 = u_c0[%d];' % (k if unique0 else 0))
        L.append('    rc1 = u_c1[%d];' % (k if unique1 else 0))
        A, B, C, D = (gl_rgb(*x) for x in inputs(ri))
        for n, v in zip('ABCD', (A, B, C, D)):
            L.append('    vec3 i%s = %s;' % (n, v))
        L.append('    vec3 ab = %s;' % ('vec3(dot(iA, iB))' if (ro >> 13) & 1 else 'iA * iB'))
        L.append('    vec3 cd = %s;' % ('vec3(dot(iC, iD))' if (ro >> 12) & 1 else 'iC * iD'))
        a0, a1, a2, a3 = (gl_alpha(*x) for x in inputs(ai))
        for n, v in enumerate((a0, a1, a2, a3)):
            L.append('    float a%d = %s;' % (n, v))
        L.append('    float aab = a0 * a1;')
        L.append('    float acd = a2 * a3;')
        if (ro >> 14) & 1 or (ao >> 14) & 1:
            L.append('    bool sel = %s;' % ('rr0.a >= 0.5' if mux_msb else 'mod(floor(rr0.a * 255.0 + 0.5), 2.0) == 1.0'))
        L.append('    vec3 sm = %s;' % ('sel ? cd : ab' if (ro >> 14) & 1 else 'ab + cd'))
        L.append('    float asum = %s;' % ('sel ? acd : aab' if (ao >> 14) & 1 else 'aab + acd'))
        op, aop = (ro >> 15) & 7, (ao >> 15) & 7
        # results are computed before any register is written (all reads see the old values)
        for n, v in (('rab', 'ab'), ('rcd', 'cd'), ('rsm', 'sm')):
            L.append('    vec3 %s = %s;' % (n, gl_op(op, v)))
        for n, v in (('ra0', 'aab'), ('ra1', 'acd'), ('ra2', 'asum')):
            L.append('    float %s = %s;' % (n, gl_op(aop, v)))
        for reg, val, blue in (((ro >> 4) & 15, 'rab', (ro >> 19) & 1), (ro & 15, 'rcd', (ro >> 18) & 1),
                               ((ro >> 8) & 15, 'rsm', 0)):
            if reg:
                L.append('    %s.rgb = %s;' % (GL[reg], val))
                if blue:
                    L.append('    %s.a = %s.b;' % (GL[reg], val))
        for reg, val in (((ao >> 4) & 15, 'ra0'), (ao & 15, 'ra1'), ((ao >> 8) & 15, 'ra2')):
            if reg:
                L.append('    %s.a = %s;' % (GL[reg], val))
        L.append('  }')
    L.append('  vec4 o;')
    if p['fin_abcd'] or p['fin_efg']:
        st = p['fin_efg'] & 0xFF
        L.append('  rc0 = u_fc0;')
        L.append('  rc1 = u_fc1;')
        e, f, g, _ = inputs(p['fin_efg'])
        L.append('  rprod.rgb = %s * %s;' % (gl_rgb(*e), gl_rgb(*f)))
        L.append('  rsum.rgb = %s + %s;' % ('(1.0 - rv1.rgb)' if st & 0x40 else 'rv1.rgb',
                                            '(1.0 - rr0.rgb)' if st & 0x20 else 'rr0.rgb'))
        if st & 0x80:
            L.append('  rsum.rgb = min(rsum.rgb, 1.0);')
        A, B, C, D = (gl_rgb(*x) for x in inputs(p['fin_abcd']))
        L.append('  vec3 fa = clamp(%s, 0.0, 1.0);' % A)
        L.append('  o.rgb = clamp(fa * %s + (1.0 - fa) * %s + %s, 0.0, 1.0);' % (B, C, D))
        L.append('  o.a = clamp(%s, 0.0, 1.0);' % gl_alpha(*g))
    else:
        L.append('  o = clamp(rr0, 0.0, 1.0);')
    L += ['  if (u_alpha_test.x > 0.5 && (o.a < u_alpha_test.y || (u_alpha_test.x > 1.5 && o.a == u_alpha_test.y)))',
          '    discard;', '  gl_FragColor = o;', '}', '']
    return '\n'.join(L)


# ---- independent evaluator (for the test vectors) --------------------------------------------

def evaluate(p, inp):
    """Run program p on one pixel. inp: dict of 4-tuples V0 V1 T0..T3 (texels already sampled),
    FOG; constants from the definition. Returns (r, g, b, a). Written separately from glsl():
    register file + per-component arithmetic."""
    clamp = lambda x, lo, hi: max(lo, min(hi, x))
    R = {r: [0.0, 0.0, 0.0, 0.0] for r in range(16)}
    for name, r in (('V0', 4), ('V1', 5), ('T0', 8), ('T1', 9), ('T2', 10), ('T3', 11), ('FOG', 3)):
        R[r] = list(inp[name])
    for k in range(4):
        if texmode(p, k) == 0:
            R[8 + k] = [0.0] * 4
    R[12][3] = R[8][3]

    def mp(m, x):
        return [max(x, 0.0), 1.0 - clamp(x, 0.0, 1.0), 2.0 * max(x, 0.0) - 1.0, -2.0 * max(x, 0.0) + 1.0,
                max(x, 0.0) - 0.5, -max(x, 0.0) + 0.5, x, -x][m]

    def rgb(r, a, m):
        return [mp(m, R[r][3])] * 3 if a else [mp(m, R[r][c]) for c in range(3)]

    def alp(r, a, m):
        return mp(m, R[r][3] if a else R[r][2])

    def op(o, x):
        y = {1: x - 0.5, 2: x * 2.0, 3: (x - 0.5) * 2.0, 4: x * 4.0, 6: x * 0.5}.get(o, x)
        return clamp(y, -1.0, 1.0)

    c0, c1 = inp.get('c0', p['c0']), inp.get('c1', p['c1'])
    for k in range(p['count']):
        R[1] = list(color(c0[k if p['count_flags'] & 0x010 else 0]))
        R[2] = list(color(c1[k if p['count_flags'] & 0x100 else 0]))
        ro, ao = p['rgb_out'][k], p['alpha_out'][k]
        A, B, C, D = (rgb(*x) for x in inputs(p['rgb_in'][k]))
        dot = lambda u, v: sum(u[c] * v[c] for c in range(3))
        ab = [dot(A, B)] * 3 if (ro >> 13) & 1 else [A[c] * B[c] for c in range(3)]
        cd = [dot(C, D)] * 3 if (ro >> 12) & 1 else [C[c] * D[c] for c in range(3)]
        a = [alp(*x) for x in inputs(p['alpha_in'][k])]
        aab, acd = a[0] * a[1], a[2] * a[3]
        sel = (R[12][3] >= 0.5) if p['count_flags'] & 1 else (int(R[12][3] * 255.0 + 0.5) & 1) == 1
        sm = (cd if sel else ab) if (ro >> 14) & 1 else [ab[c] + cd[c] for c in range(3)]
        asm = (acd if sel else aab) if (ao >> 14) & 1 else aab + acd
        o, oa = (ro >> 15) & 7, (ao >> 15) & 7
        rab, rcd, rsm = ([op(o, v[c]) for c in range(3)] for v in (ab, cd, sm))
        ra = [op(oa, aab), op(oa, acd), op(oa, asm)]
        for reg, val, blue in (((ro >> 4) & 15, rab, (ro >> 19) & 1), (ro & 15, rcd, (ro >> 18) & 1), ((ro >> 8) & 15, rsm, 0)):
            if reg:
                R[reg][0:3] = val
                if blue:
                    R[reg][3] = val[2]
        for reg, val in (((ao >> 4) & 15, ra[0]), (ao & 15, ra[1]), ((ao >> 8) & 15, ra[2])):
            if reg:
                R[reg][3] = val
    if not (p['fin_abcd'] or p['fin_efg']):
        return tuple(clamp(x, 0.0, 1.0) for x in R[12])
    R[1], R[2] = list(color(inp.get('fc0', p['fc0']))), list(color(inp.get('fc1', p['fc1'])))
    st = p['fin_efg'] & 0xFF
    e, f, g, _ = inputs(p['fin_efg'])
    E, F = rgb(*e), rgb(*f)
    R[15][0:3] = [E[c] * F[c] for c in range(3)]
    v1 = [1.0 - x for x in R[5][0:3]] if st & 0x40 else R[5][0:3]
    r0 = [1.0 - x for x in R[12][0:3]] if st & 0x20 else R[12][0:3]
    R[14][0:3] = [min(v1[c] + r0[c], 1.0) if st & 0x80 else v1[c] + r0[c] for c in range(3)]
    A, B, C, D = (rgb(*x) for x in inputs(p['fin_abcd']))
    out = [clamp(clamp(A[c], 0.0, 1.0) * B[c] + (1.0 - clamp(A[c], 0.0, 1.0)) * C[c] + D[c], 0.0, 1.0) for c in range(3)]
    return tuple(out + [clamp(alp(*g), 0.0, 1.0)])


def main():
    xbe, outdir = sys.argv[1], sys.argv[2]
    x = XBE(xbe)
    os.makedirs(outdir, exist_ok=True)
    ptrs = struct.unpack('<%dI' % COUNT, x.read(TABLE_VA, 4 * COUNT))
    progs = [decode(x.read(pv, 0xF0)) for pv in ptrs]
    with open(os.path.join(outdir, 'xbox_ps.txt'), 'w', newline='\n') as f:
        f.write('The Two Towers (Xbox): the 28 pixel shaders (tools/xbox/pixel_shaders.py)\n\n')
        for i, p in enumerate(progs):
            f.write('%s  (definition at 0x%06X)\n\n' % (listing(i, p), ptrs[i]))
    for i, p in enumerate(progs):
        with open(os.path.join(outdir, 'xbox_ps_%02d.frag' % i), 'w', newline='\n') as f:
            f.write(glsl(i, p))
    with open(os.path.join(outdir, 'xbox_ps.h'), 'w', newline='\n') as f:
        f.write('/* The Two Towers (Xbox) pixel shaders: constant defaults and mappings.\n'
                '   Generated by tools/xbox/pixel_shaders.py from the definitions in Default.xbe\n'
                '   (table 0x1BCE20); the shader code is in xbox_ps_NN.frag. */\n'
                '#ifndef LOTR_XBOX_PS_H\n#define LOTR_XBOX_PS_H\n\n#include <stdint.h>\n\n'
                '#define XBOX_PS_COUNT %d\n\n' % COUNT)
        f.write('typedef struct {\n'
                '    uint32_t c0[8], c1[8];      /* D3DCOLOR (ARGB) per combiner stage -> u_c0 / u_c1 */\n'
                '    uint32_t fc0, fc1;          /* final combiner constants -> u_fc0 / u_fc1 */\n'
                '    uint32_t c0_map, c1_map;    /* SetPixelShaderConstant register per stage (nibbles, F = none) */\n'
                '    uint32_t final_consts;      /* the same for fc0 / fc1 */\n'
                '    uint8_t stages, tex_modes[4];\n'
                '} XboxPixelShader;\n\n'
                'static const XboxPixelShader xbox_ps[XBOX_PS_COUNT] = {\n')
        for i, p in enumerate(progs):
            f.write('    { /* %2d */ {%s},\n             {%s},\n             0x%08X, 0x%08X, 0x%08X, 0x%08X, 0x%08X, %d, {%s} },\n' % (
                i, ', '.join('0x%08X' % c for c in p['c0']), ', '.join('0x%08X' % c for c in p['c1']),
                p['fc0'], p['fc1'], p['c0map'], p['c1map'], p['fconsts'], p['count'],
                ', '.join(str(texmode(p, k)) for k in range(4))))
        f.write('};\n\n#endif\n')
    if '--expect' in sys.argv:
        path = sys.argv[sys.argv.index('--expect') + 1]
        # a few input sets with values in [0, 1] (texels as sampled, colours, fog)
        sets = [
            dict(V0=(0.8, 0.6, 0.4, 0.9), V1=(0.1, 0.2, 0.3, 0.5), T0=(0.5, 0.7, 0.9, 0.6), T1=(0.3, 0.2, 0.8, 0.4),
                 T2=(0.9, 0.1, 0.5, 0.7), T3=(0.25, 0.5, 0.75, 1.0), FOG=(0.2, 0.3, 0.4, 0.8)),
            dict(V0=(0.2, 0.9, 0.5, 0.3), V1=(0.6, 0.6, 0.6, 0.2), T0=(0.1, 0.3, 0.2, 0.4), T1=(0.9, 0.8, 0.1, 0.9),
                 T2=(0.4, 0.4, 0.4, 0.4), T3=(0.7, 0.2, 0.1, 0.3), FOG=(0.5, 0.5, 0.5, 0.3))]
        # test constants (D3DCOLOR ARGB), the same for every shader: the definitions' own are 0,
        # the game sets them at run time
        tc0 = [0x99000000 | (0x33 + 0x0C * k) << 16 | 0x80 << 8 | (0xB3 - 0x0C * k) for k in range(8)]
        tc1 = [0x4D000000 | (0xCC - 0x10 * k) << 16 | (0x20 + 0x10 * k) << 8 | 0x66 for k in range(8)]
        tfc0, tfc1 = 0xB3402080, 0x66C08040
        for inp in sets:
            inp.update(c0=tc0, c1=tc1, fc0=tfc0, fc1=tfc1)
        with open(path, 'w', newline='\n') as f:
            f.write('const %s %s %08X %08X\n' % (' '.join('%08X' % c for c in tc0),
                                                ' '.join('%08X' % c for c in tc1), tfc0, tfc1))
            f.write('# shader set  V0 V1 T0 T1 T2 T3 FOG (rgba each) -> expected rgba\n')
            for i, p in enumerate(progs):
                dep = any(texmode(p, k) in (9, 17) for k in range(4))
                for s, inp in enumerate(sets):
                    if dep:     # dependent lookups: the texel comes from coordinates, not fixed
                        continue
                    exp = evaluate(p, inp)
                    vals = [v for n in ('V0', 'V1', 'T0', 'T1', 'T2', 'T3', 'FOG') for v in inp[n]]
                    f.write('%d %d %s %s\n' % (i, s, ' '.join('%.4f' % v for v in vals), ' '.join('%.4f' % v for v in exp)))
    print('%d pixel shaders written to %s' % (COUNT, outdir))


if __name__ == '__main__':
    main()
