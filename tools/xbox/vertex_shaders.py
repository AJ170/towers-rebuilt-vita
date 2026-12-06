"""The game's 67 Xbox vertex shaders (NV2A vertex programs) -> GLSL ES 1.00 vertex shaders.

At start-up 0xE2030 creates them with D3D CreateVertexShader: program i's microcode is at the
pointer table 0x1C2C20[i] (header: type 0x2078, instruction count; then 4 dwords per
instruction, copied to the GPU as they are), its stream declaration at 0x1C2D30 + 32 * i
(D3DVSD tokens). The handles go to the table 0x4B81E8, selected by 0xE2000
(docs/xbox-render-functions.md).

    python -I tools/xbox/vertex_shaders.py <Default.xbe> <out dir> [--expect <file>]

Writes <out dir>/xbox_vs_NN.vert, xbox_vs.h (per program: vertex declaration = the attribute
formats, the inputs and outputs it uses, its constant range) and xbox_vs.txt (a readable
disassembly). With --expect, test vectors from an independent evaluator (evaluate()) for
tests/vs_check.c.

Instruction semantics follow TooTawersRecomp (nv2a_sw3d.inc vp_run, nv2a_d3d11_vp.inc): MAC unit
(MOV MUL ADD MAD DP3 DPH DP4 DST MIN MAX SLT SGE ARL) and ILU unit (MOV RCP RCC RSQ EXP LOG LIT,
input C, writes R1 when paired with a MAC operation), 16 temporaries (reading R12 reads the
position output), 192 constants (hardware numbering: D3D c0 = c96), relative addressing with
a0.x. Outputs: o0 position in window coordinates (x / w, y / w, z / w, w as the program leaves
them: the game's programs end with D3D's screen-space transform), o3 / o4 colours, o5 fog,
o9-o12 texture coordinates.

GLSL interface:
  attribute vec4 a_v0..a_v15;           the registers the program reads (D3DCOLOR inputs: RGBA order)
  uniform vec4 u_c[192];                the constants, hardware numbering (D3D cN -> u_c[N + 96])
  uniform vec3 u_viewport;              2 / surface width, 2 / surface height, 1 / maximum depth
  uniform vec4 u_fog;                   x: 0 off, 1 linear, 2 exp, 3 exp2; y, z: the GPU's fog parameters
  varying vec4 v_col0, v_col1, v_tex0..v_tex3; varying float v_fog     (as the pixel shaders read them)
"""
import math
import os
import struct
import sys

TABLE_VA, DECL_VA, COUNT = 0x1C2C20, 0x1C2D30, 67
MAC = ['NOP', 'MOV', 'MUL', 'ADD', 'MAD', 'DP3', 'DPH', 'DP4', 'DST', 'MIN', 'MAX', 'SLT', 'SGE', 'ARL', '?14', '?15']
ILU = ['NOP', 'MOV', 'RCP', 'RCC', 'RSQ', 'EXP', 'LOG', 'LIT']
OUTS = {0: 'oPos', 3: 'oD0', 4: 'oD1', 5: 'oFog', 6: 'oPts', 7: 'oB0', 8: 'oB1', 9: 'oT0', 10: 'oT1', 11: 'oT2', 12: 'oT3'}
VSDT = {0x12: 'FLOAT1', 0x22: 'FLOAT2', 0x32: 'FLOAT3', 0x42: 'FLOAT4', 0x40: 'D3DCOLOR', 0x25: 'SHORT2',
        0x45: 'SHORT4', 0x11: 'NORMSHORT1', 0x21: 'NORMSHORT2', 0x31: 'NORMSHORT3', 0x41: 'NORMSHORT4',
        0x16: 'NORMPACKED3', 0x15: 'SHORT1', 0x35: 'SHORT3', 0x14: 'PBYTE1', 0x24: 'PBYTE2', 0x34: 'PBYTE3',
        0x44: 'PBYTE4', 0x72: 'FLOAT2H'}
SW = 'xyzw'


def VF(t, dw, pos, ln):
    return (t[dw] >> pos) & ((1 << ln) - 1)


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


def decode(t):
    def src(mux, reg, neg, swz):
        return dict(mux=mux, reg=VF(t, 1, 9, 4) if mux == 2 else reg, neg=neg, sw=swz,
                    ci=VF(t, 1, 13, 8), rel=VF(t, 3, 1, 1))
    return dict(
        mac=VF(t, 1, 21, 4), ilu=VF(t, 1, 25, 3), mac_mask=VF(t, 3, 24, 4), out_r=VF(t, 3, 20, 4),
        ilu_mask=VF(t, 3, 16, 4), o_mask=VF(t, 3, 12, 4), orb=VF(t, 3, 11, 1), oaddr=VF(t, 3, 3, 8),
        omux=VF(t, 3, 2, 1), final=VF(t, 3, 0, 1),
        s=[src(VF(t, 2, 26, 2), VF(t, 2, 28, 4), VF(t, 1, 8, 1),
               (VF(t, 1, 6, 2), VF(t, 1, 4, 2), VF(t, 1, 2, 2), VF(t, 1, 0, 2))),
           src(VF(t, 2, 11, 2), VF(t, 2, 13, 4), VF(t, 2, 25, 1),
               (VF(t, 2, 23, 2), VF(t, 2, 21, 2), VF(t, 2, 19, 2), VF(t, 2, 17, 2))),
           src(VF(t, 3, 28, 2), (VF(t, 2, 0, 2) << 2) | VF(t, 3, 30, 2), VF(t, 2, 10, 1),
               (VF(t, 2, 8, 2), VF(t, 2, 6, 2), VF(t, 2, 4, 2), VF(t, 2, 2, 2)))])


def load(xbe):
    x = XBE(xbe)
    progs = []
    ptrs = struct.unpack('<%dI' % COUNT, x.read(TABLE_VA, 4 * COUNT))
    for i, p in enumerate(ptrs):
        typ, n = struct.unpack('<HH', x.read(p, 4))
        words = [struct.unpack('<4I', x.read(p + 4 + 16 * k, 16)) for k in range(n)]
        ins = []
        for w in words:
            ins.append(decode(w))
            if ins[-1]['final']:
                break
        decl = list(struct.unpack('<8I', x.read(DECL_VA + 32 * i, 32)))
        progs.append(dict(va=p, type=typ, ins=ins, decl=decl))
    return progs


def uses(prog):
    inputs, outputs, consts, rel = set(), set(), set(), False
    for I in prog['ins']:
        for s, used in zip(I['s'], used_srcs(I)):
            if not used:
                continue
            if s['mux'] == 2:
                inputs.add(s['reg'])
            if s['mux'] == 3:
                consts.add(s['ci'])
                rel |= bool(s['rel'])
        if I['o_mask'] and I['orb']:
            outputs.add(I['oaddr'])
    return inputs, outputs, consts, rel


def used_srcs(I):
    """Which of A, B, C an instruction actually reads."""
    m, l = MAC[I['mac']], ILU[I['ilu']]
    a = m in ('MOV', 'MUL', 'ADD', 'MAD', 'DP3', 'DPH', 'DP4', 'DST', 'MIN', 'MAX', 'SLT', 'SGE', 'ARL')
    b = m in ('MUL', 'MAD', 'DP3', 'DPH', 'DP4', 'DST', 'MIN', 'MAX', 'SLT', 'SGE')
    c = m in ('ADD', 'MAD') or l != 'NOP'
    return a, b, c


def decl_text(decl):
    out, stream = [], 0
    for tok in decl:
        if tok == 0xFFFFFFFF:
            break
        if tok >> 28 == 2:
            stream = tok & 0xF
        elif tok >> 28 == 4:
            out.append('v%d=%s(stream %d)' % (tok & 0x1F, VSDT.get((tok >> 16) & 0xFF, 'type%02X' % ((tok >> 16) & 0xFF)), stream))
    return ' '.join(out)


def decl_regs(decl):
    regs = []
    for tok in decl:
        if tok == 0xFFFFFFFF:
            break
        if tok >> 28 == 4:
            regs.append((tok & 0x1F, (tok >> 16) & 0xFF))
    return regs


# ---- listing --------------------------------------------------------------------------------

def src_text(s):
    base = {1: 'R%d' % s['reg'], 2: 'v%d' % s['reg'], 3: ('c[a0+%d]' if s['rel'] else 'c%d') % s['ci']}.get(s['mux'], '?')
    sw = ''.join(SW[k] for k in s['sw'])
    return '%s%s%s' % ('-' if s['neg'] else '', base, '' if sw == 'xyzw' else '.' + sw)


def mask_text(m):
    return '' if m == 15 else '.' + ''.join(c for c, b in zip('xyzw', (8, 4, 2, 1)) if m & b)


def listing(i, p):
    inputs, outputs, consts, rel = uses(p)
    L = ['vs %02d: %d instructions; inputs %s; outputs %s; constants %s%s; declaration %s' % (
        i, len(p['ins']), ' '.join('v%d' % r for r in sorted(inputs)),
        ' '.join(OUTS.get(o, 'o%d' % o) for o in sorted(outputs)),
        ('c%d-c%d' % (min(consts), max(consts))) if consts else 'none', ' (relative)' if rel else '',
        decl_text(p['decl']))]
    for k, I in enumerate(p['ins']):
        a, b, c = (src_text(s) for s in I['s'])
        ua, ub, uc = used_srcs(I)
        parts = []
        mac, ilu = MAC[I['mac']], ILU[I['ilu']]
        dst = []
        if mac != 'NOP':
            if mac == 'ARL':
                dst.append('a0.x')
            elif I['mac_mask']:
                dst.append('R%d%s' % (I['out_r'], mask_text(I['mac_mask'])))
            if I['o_mask'] and not I['omux']:
                dst.append('%s%s' % (OUTS.get(I['oaddr'], 'o%d' % I['oaddr']), mask_text(I['o_mask'])))
            parts.append('%s %s, %s' % (mac, ', '.join(dst) or '-', ', '.join(x for x, u in ((a, ua), (b, ub), (c, mac in ('ADD', 'MAD'))) if u)))
        if ilu != 'NOP':
            d2 = []
            if I['ilu_mask']:
                d2.append('R%d%s' % (1 if mac != 'NOP' else I['out_r'], mask_text(I['ilu_mask'])))
            if I['o_mask'] and I['omux']:
                d2.append('%s%s' % (OUTS.get(I['oaddr'], 'o%d' % I['oaddr']), mask_text(I['o_mask'])))
            parts.append('%s %s, %s' % (ilu, ', '.join(d2) or '-', c))
        L.append('  %2d  %s' % (k, ' : '.join(parts) or 'NOP'))
    return '\n'.join(L)


# ---- GLSL -----------------------------------------------------------------------------------

def gl_src(s):
    if s['mux'] == 1:
        base = 'o0' if s['reg'] == 12 else 'r%d' % s['reg']
    elif s['mux'] == 2:
        base = 'a_v%d' % s['reg']
    elif s['mux'] == 3:
        base = ('u_c[int(clamp(a0 + %d.0, 0.0, 191.0))]' % s['ci']) if s['rel'] else 'u_c[%d]' % s['ci']
    else:
        base = 'vec4(0.0, 0.0, 0.0, 1.0)'
    sw = ''.join(SW[k] for k in s['sw'])
    e = base if sw == 'xyzw' else '%s.%s' % (base, sw)
    return '(-%s)' % e if s['neg'] else e


def glsl(i, p):
    inputs, outputs, consts, rel = uses(p)
    L = ['// Xbox vertex shader %d of The Two Towers (generated by tools/xbox/vertex_shaders.py)' % i,
         '// declaration: %s' % decl_text(p['decl'])]
    L += ['attribute vec4 a_v%d;' % r for r in sorted(inputs)]
    L += ['uniform vec4 u_c[192];', 'uniform vec3 u_viewport;', 'uniform vec4 u_fog;']
    L += ['varying vec4 %s;' % v for v in ('v_col0', 'v_col1', 'v_tex0', 'v_tex1', 'v_tex2', 'v_tex3')]
    L += ['varying float v_fog;', 'void main()', '{']
    L += ['  vec4 r%d = vec4(0.0);' % r for r in range(16) if r != 12]
    L += ['  vec4 o0 = vec4(0.0, 0.0, 0.0, 1.0);', '  vec4 o3 = vec4(1.0);']
    L += ['  vec4 o%d = vec4(0.0, 0.0, 0.0, 1.0);' % o for o in (4, 5, 9, 10, 11, 12)]
    L += ['  float a0 = 0.0;', '  vec4 m = vec4(0.0);', '  vec4 l = vec4(0.0);', '  vec4 sa = vec4(0.0);',
          '  vec4 sb = vec4(0.0);', '  vec4 sc = vec4(0.0);', '  float t = 0.0;']
    for k, I in enumerate(p['ins']):
        mac, ilu = MAC[I['mac']], ILU[I['ilu']]
        ua, ub, uc = used_srcs(I)
        L.append('  // %d: %s' % (k, listing_line(I)))
        # sources first, then results, then writes: every read sees the values from before
        for name, s, u in (('sa', I['s'][0], ua), ('sb', I['s'][1], ub), ('sc', I['s'][2], uc)):
            if u:
                L.append('  %s = %s;' % (name, gl_src(s)))
        op = {'MOV': 'sa', 'MUL': 'sa * sb', 'ADD': 'sa + sc', 'MAD': 'sa * sb + sc',
              'DP3': 'vec4(dot(sa.xyz, sb.xyz))', 'DPH': 'vec4(dot(sa.xyz, sb.xyz) + sb.w)', 'DP4': 'vec4(dot(sa, sb))',
              'DST': 'vec4(1.0, sa.y * sb.y, sa.z, sb.w)', 'MIN': 'min(sa, sb)', 'MAX': 'max(sa, sb)',
              'SLT': 'vec4(lessThan(sa, sb))', 'SGE': 'vec4(greaterThanEqual(sa, sb))'}.get(mac)
        if op:
            L.append('  m = %s;' % op)
        if mac == 'ARL':
            L.append('  a0 = floor(sa.x + 0.001);')
        if ilu == 'MOV':
            L.append('  l = sc;')
        elif ilu == 'RCP':
            L.append('  l = vec4(1.0 / sc.x);')
        elif ilu == 'RCC':
            L.append('  t = 1.0 / sc.x;')
            L.append('  l = vec4(sign(t) * clamp(abs(t), 5.42101e-20, 1.884467e+19));')
        elif ilu == 'RSQ':
            L.append('  l = vec4(1.0 / sqrt(abs(sc.x)));')
        elif ilu == 'EXP':
            L.append('  t = floor(sc.x);')
            L.append('  l = vec4(exp2(t), sc.x - t, exp2(sc.x), 1.0);')
        elif ilu == 'LOG':
            L.append('  t = abs(sc.x);')
            L.append('  l = (t == 0.0) ? vec4(-3.4e38, 1.0, -3.4e38, 1.0) : '
                     'vec4(floor(log2(t)), t / exp2(floor(log2(t))), log2(t), 1.0);')
        elif ilu == 'LIT':
            L.append('  l = vec4(1.0, max(sc.x, 0.0), (sc.x > 0.0) ? pow(max(sc.y, 0.0), clamp(sc.w, -127.9961, 127.9961)) : 0.0, 1.0);')
        mk = mask_text(I['mac_mask'])
        if op and I['mac_mask'] and I['out_r'] != 12:
            L.append('  r%d%s = m%s;' % (I['out_r'], mk, mk))
        if ilu != 'NOP' and I['ilu_mask']:
            d = 1 if mac != 'NOP' else I['out_r']
            if d != 12:
                mk2 = mask_text(I['ilu_mask'])
                L.append('  r%d%s = l%s;' % (d, mk2, mk2))
        if I['o_mask'] and I['orb'] and I['oaddr'] in (0, 3, 4, 5, 9, 10, 11, 12):
            mk3 = mask_text(I['o_mask'])
            has = ilu != 'NOP' if I['omux'] else op is not None
            L.append('  o%d%s = %s%s;' % (I['oaddr'], mk3, ('l' if I['omux'] else 'm') if has else 'vec4(0.0)', mk3))
    L += ['  // window coordinates -> clip space (as TooTawersRecomp; GL depth range -w..w)',
          '  float w = (o0.w == 0.0) ? 1e-30 : o0.w;',
          '  vec4 P = vec4(o0.xyz * w, w);',
          '  gl_Position = vec4(P.x * u_viewport.x - P.w, P.w - P.y * u_viewport.y, P.z * u_viewport.z * 2.0 - P.w, P.w);',
          '  v_col0 = clamp(o3, 0.0, 1.0);', '  v_col1 = clamp(o4, 0.0, 1.0);',
          '  v_tex0 = o9;', '  v_tex1 = o10;', '  v_tex2 = o11;', '  v_tex3 = o12;',
          '  // fog factor from the fog coordinate (the GPU computes it per pixel; here per vertex)',
          '  t = (u_fog.x > 2.5) ? exp2(-o5.x * o5.x * u_fog.z * u_fog.z * 32.0) + u_fog.y - 1.5 :',
          '      (u_fog.x > 1.5) ? exp2(o5.x * u_fog.z * 16.0) + u_fog.y - 1.5 : u_fog.y + o5.x * u_fog.z - 1.0;',
          '  v_fog = (u_fog.x > 0.5) ? clamp(t, 0.0, 1.0) : 1.0;', '}', '']
    return '\n'.join(L)


def listing_line(I):
    return '%s/%s' % (MAC[I['mac']], ILU[I['ilu']])


# ---- independent evaluator -------------------------------------------------------------------

def evaluate(p, v, c, viewport, fog):
    """Run program p for one vertex: v = 16 input vec4s, c = 192 constants. Returns the GLSL
    outputs: position (clip), col0, col1, tex0-3, fog factor. Written separately from glsl()."""
    R = [[0.0] * 4 for _ in range(16)]
    o = [[0.0, 0.0, 0.0, 1.0] for _ in range(13)]
    o[3] = [1.0, 1.0, 1.0, 1.0]
    a0 = 0

    def fetch(s):
        if s['mux'] == 1:
            base = o[0] if s['reg'] == 12 else R[s['reg']]
        elif s['mux'] == 2:
            base = v[s['reg']]
        elif s['mux'] == 3:
            ci = s['ci'] + (a0 if s['rel'] else 0)
            base = c[max(0, min(191, ci))]
        else:
            base = [0.0, 0.0, 0.0, 1.0]
        x = [base[k] for k in s['sw']]
        return [-y for y in x] if s['neg'] else x

    def write(dst, val, mask):
        for k, b in enumerate((8, 4, 2, 1)):
            if mask & b:
                dst[k] = val[k]

    for I in p['ins']:
        A, B, C = (fetch(s) for s in I['s'])
        mac, ilu = MAC[I['mac']], ILU[I['ilu']]
        m, l = [0.0] * 4, [0.0] * 4
        dot3 = A[0] * B[0] + A[1] * B[1] + A[2] * B[2]
        if mac == 'MOV': m = A
        elif mac == 'MUL': m = [A[k] * B[k] for k in range(4)]
        elif mac == 'ADD': m = [A[k] + C[k] for k in range(4)]
        elif mac == 'MAD': m = [A[k] * B[k] + C[k] for k in range(4)]
        elif mac == 'DP3': m = [dot3] * 4
        elif mac == 'DPH': m = [dot3 + B[3]] * 4
        elif mac == 'DP4': m = [dot3 + A[3] * B[3]] * 4
        elif mac == 'DST': m = [1.0, A[1] * B[1], A[2], B[3]]
        elif mac == 'MIN': m = [min(A[k], B[k]) for k in range(4)]
        elif mac == 'MAX': m = [max(A[k], B[k]) for k in range(4)]
        elif mac == 'SLT': m = [1.0 if A[k] < B[k] else 0.0 for k in range(4)]
        elif mac == 'SGE': m = [1.0 if A[k] >= B[k] else 0.0 for k in range(4)]
        x = C[0]
        if ilu == 'MOV': l = C
        elif ilu == 'RCP': l = [1.0 / x if x else math.copysign(math.inf, x)] * 4
        elif ilu == 'RCC':
            r = 1.0 / x if x else math.inf
            l = [math.copysign(min(max(abs(r), 5.42101e-20), 1.884467e+19), r)] * 4
        elif ilu == 'RSQ': l = [1.0 / math.sqrt(abs(x)) if x else math.inf] * 4
        elif ilu == 'EXP':
            f = math.floor(x)
            l = [2.0 ** f, x - f, 2.0 ** x, 1.0]
        elif ilu == 'LOG':
            ax = abs(x)
            if ax == 0:
                l = [-3.4e38, 1.0, -3.4e38, 1.0]
            else:
                e = math.floor(math.log2(ax))
                l = [e, ax / 2.0 ** e, math.log2(ax), 1.0]
        elif ilu == 'LIT':
            pw = max(-127.9961, min(127.9961, C[3]))
            l = [1.0, max(C[0], 0.0), (max(C[1], 0.0) ** pw) if C[0] > 0 else 0.0, 1.0]
        if mac == 'ARL':
            a0 = int(math.floor(A[0] + 0.001))
        elif mac != 'NOP' and I['mac_mask'] and I['out_r'] != 12:
            write(R[I['out_r']], m, I['mac_mask'])
        if ilu != 'NOP' and I['ilu_mask']:
            d = 1 if mac != 'NOP' else I['out_r']
            if d != 12:
                write(R[d], l, I['ilu_mask'])
        if I['o_mask'] and I['orb'] and I['oaddr'] < 13:
            write(o[I['oaddr']], l if I['omux'] else m, I['o_mask'])
    w = o[0][3] or 1e-30
    P = [o[0][0] * w, o[0][1] * w, o[0][2] * w, w]
    pos = [P[0] * viewport[0] - P[3], P[3] - P[1] * viewport[1], P[2] * viewport[2] * 2.0 - P[3], P[3]]
    sat = lambda q: [max(0.0, min(1.0, y)) for y in q]
    d = o[5][0]
    if fog[0] > 2.5: t = 2.0 ** (-d * d * fog[2] * fog[2] * 32.0) + fog[1] - 1.5
    elif fog[0] > 1.5: t = 2.0 ** (d * fog[2] * 16.0) + fog[1] - 1.5
    else: t = fog[1] + d * fog[2] - 1.0
    f = max(0.0, min(1.0, t)) if fog[0] > 0.5 else 1.0
    return [pos, sat(o[3]), sat(o[4]), o[9], o[10], o[11], o[12], [f, f, f, f]]


def main():
    xbe, outdir = sys.argv[1], sys.argv[2]
    progs = load(xbe)
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, 'xbox_vs.txt'), 'w', newline='\n') as f:
        f.write('The Two Towers (Xbox): the 67 vertex shaders (tools/xbox/vertex_shaders.py)\n'
                'Registers: v = inputs, R = temporaries (R12 = position output), c = constants in hardware\n'
                'numbering (D3D cN = c[N + 96]); MAC op : ILU op on one line run in parallel.\n\n')
        for i, p in enumerate(progs):
            f.write('%s\n  (microcode at 0x%06X)\n\n' % (listing(i, p), p['va']))
    for i, p in enumerate(progs):
        with open(os.path.join(outdir, 'xbox_vs_%02d.vert' % i), 'w', newline='\n') as f:
            f.write(glsl(i, p))
    with open(os.path.join(outdir, 'xbox_vs.h'), 'w', newline='\n') as f:
        f.write('/* The Two Towers (Xbox) vertex shaders: inputs and formats. Generated by\n'
                '   tools/xbox/vertex_shaders.py from Default.xbe (tables 0x1C2C20 / 0x1C2D30);\n'
                '   the shader code is in xbox_vs_NN.vert. */\n'
                '#ifndef LOTR_XBOX_VS_H\n#define LOTR_XBOX_VS_H\n\n#include <stdint.h>\n\n'
                '#define XBOX_VS_COUNT %d\n\n'
                '/* D3DVSDT vertex formats */\n'
                'enum { XVS_FLOAT1 = 0x12, XVS_FLOAT2 = 0x22, XVS_FLOAT3 = 0x32, XVS_FLOAT4 = 0x42,\n'
                '       XVS_D3DCOLOR = 0x40, XVS_SHORT2 = 0x25, XVS_SHORT4 = 0x45, XVS_NORMPACKED3 = 0x16 };\n\n'
                'typedef struct {\n'
                '    uint8_t ninputs;\n'
                '    struct { uint8_t reg, format; } input[8];   /* stream 0, in this order */\n'
                '    uint16_t inputs_read, outputs;              /* bit per register v0-v15 / output o0-o12 */\n'
                '    uint8_t const_lo, const_hi, relative;       /* constants read (hardware numbering) */\n'
                '    uint8_t instructions;\n'
                '} XboxVertexShader;\n\n'
                'static const XboxVertexShader xbox_vs[XBOX_VS_COUNT] = {\n' % COUNT)
        for i, p in enumerate(progs):
            inputs, outputs, consts, rel = uses(p)
            regs = decl_regs(p['decl'])
            f.write('    { /* %2d */ %d, {%s}, 0x%04X, 0x%04X, %d, %d, %d, %d },\n' % (
                i, len(regs), ', '.join('{%d, 0x%02X}' % r for r in regs) or '{0, 0}',
                sum(1 << r for r in inputs), sum(1 << o for o in outputs),
                min(consts) if consts else 0, max(consts) if consts else 0, int(rel), len(p['ins'])))
        f.write('};\n\n#endif\n')
    if '--expect' in sys.argv:
        import random
        path = sys.argv[sys.argv.index('--expect') + 1]
        rnd = random.Random(2002)
        sets = []
        for s in range(2):
            v = [[round(rnd.uniform(-1, 1), 4) for _ in range(4)] for _ in range(16)]
            c = [[round(rnd.uniform(-1, 1), 4) for _ in range(4)] for _ in range(192)]
            # the viewport constants of the screen-space transform: sensible values keep w away from 0
            sets.append((v, c))
        viewport = (2.0 / 640, 2.0 / 480, 1.0 / 65535.0)
        fog = (1.0, 0.25, 0.5, 0.0)
        with open(path, 'w', newline='\n') as f:
            f.write('viewport %.9g %.9g %.9g fog %.9g %.9g %.9g %.9g\n' % (viewport + fog))
            for s, (v, c) in enumerate(sets):
                f.write('set %d v %s\n' % (s, ' '.join('%.4f' % x for q in v for x in q)))
                f.write('set %d c %s\n' % (s, ' '.join('%.4f' % x for q in c for x in q)))
            for i, p in enumerate(progs):
                for s, (v, c) in enumerate(sets):
                    out = evaluate(p, v, c, viewport, fog)
                    f.write('vs %d %d %s\n' % (i, s, ' '.join('%.9g' % x for q in out for x in q)))
    print('%d vertex shaders written to %s' % (COUNT, outdir))


if __name__ == '__main__':
    main()
