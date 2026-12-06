"""The Xbox game's drawing functions: every game function that calls the D3D / XGRPH library,
with its module, what it calls in the library (render states with their constant values), who
calls it, and the names / roles from tools/xbox/render_names.csv. Writes the generated part of
docs/xbox-render-functions.md (between its BEGIN / END GENERATED markers).

    python -I tools/xbox/render_functions.py <Default.xbe> <recomp_funcs.txt> \\
        tools/ghidra/ps2_xbox_map.csv tools/xbox/render_names.csv docs/xbox-render-functions.md

<recomp_funcs.txt>: TooTawersRecomp's 8,980 function starts (ghidra/graph/recomp_funcs.txt): it
covers code Ghidra left outside functions. Reads the XBE only; no Ghidra needed.
"""
import bisect
import collections
import csv
import re
import struct
import sys

LIB_LO, LIB_HI = 0x114ac0, 0x128b4c          # D3D + XGRPH sections
TEXT_LO, TEXT_HI = 0x12000, 0x114ac0

D3D = {0x114af0: 'reg', 0x117ad0: 'SetTexture', 0x116a40: 'VSConst1', 0x116aa0: 'VSConst4',
       0x116c30: 'VSConstN', 0x114f20: 'Cull', 0x1181a0: 'DrawUP', 0x116c70: 'SetStream',
       0x117c80: 'SetIndices', 0x1184e0: 'DrawIndexed', 0x118440: 'Draw', 0x117020: 'SetVS',
       0x119260: 'SetPS', 0x119220: 'SetPSprog', 0x119460: 'PSConst', 0x118a90: 'SetRenderTarget',
       0x115f60: 'ZEnable', 0x115ff0: 'StencilEnable', 0x114ed0: 'FogColor', 0x1191b0: 'VCacheInv',
       0x116900: 'CreateVS', 0x11acd0: 'Callback', 0x11ad50: 'Present', 0x118300: 'DrawIndexedUP'}

REG = {0x0300: 'ALPHA_TEST', 0x0304: 'BLEND', 0x033C: 'ALPHA_FUNC', 0x0340: 'ALPHA_REF',
       0x0344: 'SRC', 0x0348: 'DST', 0x034C: 'BLEND_COLOR', 0x0350: 'BLEND_EQ', 0x0354: 'DEPTH_FUNC',
       0x0358: 'COLOR_MASK', 0x035C: 'DEPTH_WRITE', 0x0360: 'STENCIL_MASK', 0x0364: 'STENCIL_FUNC',
       0x0368: 'STENCIL_REF', 0x036C: 'STENCIL_FUNC_MASK', 0x0370: 'STENCIL_FAIL',
       0x0374: 'STENCIL_ZFAIL', 0x0378: 'STENCIL_ZPASS'}

# module = the named neighbours a function lies between (both compilers keep a source file's
# functions together); first matching range wins
MODULES = [
    (0x01ccc0, 0x021b00, 'misc (camera effects)'), (0x021b00, 0x02426d, 'lens water (ClLenseWater)'),
    (0x02426d, 0x026a30, 'weapon trails (ClWeaponTrail)'), (0x026a30, 0x036a0a, 'characters + shadows (ClNoam*)'),
    (0x036a0a, 0x03b820, 'particles (ClPfxMachine / patterns)'), (0x03b820, 0x03ebe0, 'particles (ClPfxSystem), sky?, glow'),
    (0x03ebe0, 0x043a21, 'fader, world loading'), (0x043a21, 0x04a470, 'world (ClWorld / ClWorldDrawData)'),
    (0x04a470, 0x04c30e, 'world water (ClWorldWater)'), (0x04c30e, 0x053090, 'rain / snow, props, shadows'),
    (0x0c0000, 0x0e01e0, 'menus, debug drawing'), (0x0e01e0, 0x0e2070, 'display + render state (ClDisplay / ClGfx)'),
    (0x0e2070, 0x0e8b70, 'debug overlays, fonts, HUD helpers'), (0x0e8b70, 0x0e9e30, 'movies (ClFMV)'),
    (0x0e9e30, 0x114ac0, 'textures / resources')]


def module_of(va):
    for lo, hi, name in MODULES:
        if lo <= va < hi:
            return name
    return 'other'


def main():
    xbe, funcs_txt, map_csv, names_csv, doc = sys.argv[1:6]
    d = open(xbe, 'rb').read()
    base = struct.unpack_from('<I', d, 0x104)[0]
    ns = struct.unpack_from('<I', d, 0x11C)[0]
    sh = struct.unpack_from('<I', d, 0x120)[0] - base
    secs = [struct.unpack_from('<5I', d, sh + i * 56)[1:5] for i in range(ns)]
    tv, tvs, tra, trs = [s for s in secs if s[0] == TEXT_LO][0]
    starts = sorted(int(l, 16) for l in open(funcs_txt).read().split() if l)
    starts = [s for s in starts if TEXT_LO <= s < TEXT_HI]
    ps2 = {int(r['xbox_va'], 16): r['ps2_name'] for r in csv.DictReader(open(map_csv))}
    names = {int(r['xbox_va'], 16): r for r in csv.DictReader(open(names_csv, encoding='utf-8'))}

    def func_of(va):
        return starts[bisect.bisect_right(starts, va) - 1]

    lib = collections.defaultdict(collections.Counter)
    regs = collections.defaultdict(collections.Counter)
    callers = collections.defaultdict(set)
    for o in range(tra, tra + trs - 5):
        if d[o] != 0xE8:
            continue
        va = tv + o - tra
        t = (va + 5 + struct.unpack_from('<i', d, o + 1)[0]) & 0xffffffff
        f = func_of(va)
        if TEXT_LO <= t < TEXT_HI:
            callers[t].add(f)
        if not (LIB_LO <= t < LIB_HI):
            continue
        if t == 0x114af0:              # one register: ecx = method header, edx = value
            win = d[o - 24:o]
            ecx = edx = None
            for k in range(len(win) - 5, -1, -1):
                if ecx is None and win[k] == 0xB9:
                    ecx = struct.unpack_from('<I', win, k + 1)[0]
                if edx is None and win[k] == 0xBA:
                    edx = struct.unpack_from('<I', win, k + 1)[0]
            if ecx is not None and not ecx & 3 and (ecx >> 18) & 0x7ff == 1:
                r = REG.get(ecx & 0x1ffc, '%04X' % (ecx & 0x1ffc))
                regs[f][r + ('=%X' % edx if edx is not None and (edx < 0x10000 or edx in (0x1010101, 0x10101, 0x1000000)) else '')] += 1
            else:
                regs[f]['reg?'] += 1
        else:
            lib[f][D3D.get(t, '%X' % t)] += 1
    funcs = sorted(set(lib) | set(regs))

    def fmt(c):
        return ' '.join('%s%s' % (k, ' x%d' % v if v > 1 else '') for k, v in sorted(c.items()))

    def callers_txt(f):
        out = []
        for c in sorted(callers.get(f, ()))[:4]:
            n = names.get(c, {}).get('name') or ps2.get(c, '')
            out.append('0x%05X%s' % (c, ' ' + n.split('__')[0] if n else ''))
        more = len(callers.get(f, ())) - 4
        return ', '.join(out) + (' +%d' % more if more > 0 else '')

    lines = ['<!-- BEGIN GENERATED by tools/xbox/render_functions.py: do not edit by hand -->', '',
             '### Named functions (tools/xbox/render_names.csv)', '',
             '| Xbox | Name | Role | Evidence | Confidence |', '|---|---|---|---|---|']
    for f in sorted(names):
        n = names[f]
        lines.append('| 0x%05X | %s | %s | %s | %s |' % (f, n['name'], n['role'], n['evidence'], n['confidence']))
    lines += ['', '### Every drawing function', '',
              '%d game functions call the D3D / XGRPH library (function starts from TooTawersRecomp).' % len(funcs), '']
    by_mod = collections.Counter(module_of(f) for f in funcs)
    lines += ['| Module | Functions |', '|---|---|']
    lines += ['| %s | %d |' % (m, n) for m, n in sorted(by_mod.items(), key=lambda kv: -kv[1])]
    lines += ['', '| Xbox | Module | Name / role (confidence) | Library calls | Render states set | Called by |',
              '|---|---|---|---|---|---|']
    for f in funcs:
        n = names.get(f)
        nm = '**%s** (%s)' % (n['name'], n['confidence']) if n else (ps2[f].split('__')[0] if f in ps2 else '')
        lines.append('| 0x%05X | %s | %s | %s | %s | %s |' % (f, module_of(f), nm, fmt(lib[f]), fmt(regs[f]),
                                                       callers_txt(f)))
    lines += ['', '<!-- END GENERATED -->']
    text = open(doc, encoding='utf-8').read()
    a = text.index('<!-- BEGIN GENERATED')
    b = text.index('<!-- END GENERATED -->') + len('<!-- END GENERATED -->')
    open(doc, 'w', encoding='utf-8', newline='\n').write(text[:a] + '\n'.join(lines) + text[b:])
    print('%d functions, %d named' % (len(funcs), sum(1 for f in funcs if f in names)))


if __name__ == '__main__':
    main()
