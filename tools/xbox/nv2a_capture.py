"""Summarise one TooTawersRecomp frame capture (RECOMP_CAPTURE=<flip>, RECOMP_CAPTURE_FILE=<prefix>):
the NV2A method stream of one frame -> draws, primitives, vertex layouts, texture formats,
combiner / blend / depth / stencil states, render targets.

    python -I tools/xbox/nv2a_capture.py <prefix>_0.bin

Caveat (docs/renderer.md): in the recomp build used here a capture holds only ~200 of a frame's
~730 draws (effects, particles, HUD); the world and character batches never reach its recorder,
also with RECOMP_GPU_SYNC=1. Whole-frame totals come from RECOMP_METHOD_HIST=1 instead.
"""
import struct, sys, collections

data = open(sys.argv[1], 'rb').read()
# header: magic, state blob (unknown size), nr=3, {va,size}+bytes x3, then (subch, method, param) triples
start = None
pos = 4
while True:
    k = data.find(struct.pack('<III', 3, 0, 0), pos)
    if k < 0: break
    memsize = struct.unpack_from('<I', data, k + 12)[0]
    if 0x1000000 <= memsize <= 0x10000000:
        p = k + 4
        ok = True
        for _ in range(3):
            va, size = struct.unpack_from('<II', data, p)
            p += 8 + size
            if p > len(data): ok = False; break
        if ok and (len(data) - p) % 12 == 0:
            start = p; break
    pos = k + 1
assert start is not None, 'stream not found'
trip = struct.iter_unpack('<III', data[start:])

TEXFMT = {0x00:'L8',0x01:'AL8',0x02:'A1R5G5B5',0x03:'X1R5G5B5',0x04:'A4R4G4B4',0x05:'R5G6B5',0x06:'A8R8G8B8',
          0x07:'X8R8G8B8',0x0B:'P8',0x0C:'DXT1',0x0E:'DXT3',0x0F:'DXT5',0x10:'LIN_A1R5G5B5',0x11:'LIN_R5G6B5',
          0x12:'LIN_A8R8G8B8',0x13:'LIN_L8',0x19:'A8',0x1A:'A8L8',0x1D:'LIN_A4R4G4B4',0x1E:'LIN_X8R8G8B8',
          0x2A:'LIN_D24S8(depth as texture)',0x2E:'LIN_D16',0x3F:'LIN_A8B8G8R8',0x3A:'A8B8G8R8'}
ATTR = ['pos','weight','normal','diffuse','specular','fog','psize','bdiffuse','bspecular','tex0','tex1','tex2','tex3','a13','a14','a15']
ATYPE = {0:'ub_d3d',1:'s16',2:'f32',4:'ub',5:'s16k',6:'cmp'}
PRIM = {1:'points',2:'lines',3:'line_loop',4:'line_strip',5:'triangles',6:'tri_strip',7:'tri_fan',8:'quads',9:'quad_strip',10:'polygon'}
BLEND = {0:'0',1:'1',0x300:'SRC_COLOR',0x301:'1-SRC_COLOR',0x302:'SRC_A',0x303:'1-SRC_A',0x304:'DST_A',0x305:'1-DST_A',
         0x306:'DST_COLOR',0x307:'1-DST_COLOR',0x308:'SRC_A_SAT',0x8001:'CONST_COLOR',0x8002:'1-CONST_COLOR',0x8003:'CONST_A',0x8004:'1-CONST_A'}

reg = {}
draws = []
cur = None
prog_words = 0
prog_loads = 0
const_words = 0
clears = 0
surfaces = collections.Counter()
for subch, method, param in trip:
    if subch == 0xFFFFFFFF: break
    if subch != 0:
        continue
    if method == 0x17FC:
        if param:
            fmt = []
            for a in range(16):
                f = reg.get(0x1760 + a * 4, 2)
                size = (f >> 4) & 15
                if size:
                    fmt.append('%s:%s%d' % (ATTR[a], ATYPE.get(f & 15, '?%d' % (f & 15)), size))
            stride = max([(reg.get(0x1760 + a * 4, 2) >> 8) for a in range(16)] + [0])
            texs = []
            for st in range(4):
                if reg.get(0x1B0C + st * 0x40, 0) >> 30 & 1:
                    tf = reg.get(0x1B04 + st * 0x40, 0)
                    texs.append('%s %dx%d%s' % (TEXFMT.get((tf >> 8) & 0xFF, 'fmt%02X' % ((tf >> 8) & 0xFF)),
                                                1 << ((tf >> 20) & 15), 1 << ((tf >> 24) & 15),
                                                ' mips%d' % ((tf >> 16) & 15) if (tf >> 16) & 15 > 1 else ''))
            cur = dict(prim=PRIM.get(param, param), layout=' '.join(fmt), stride=stride, tex=texs,
                       vp=(reg.get(0x1E94, 0) & 3) == 2, stages=reg.get(0x1E60, 0) & 0xFF,
                       shprog=reg.get(0x1E70, 0),
                       blend=('%s,%s' % (BLEND.get(reg.get(0x344, 1), hex(reg.get(0x344, 1))), BLEND.get(reg.get(0x348, 0), hex(reg.get(0x348, 0))))) if reg.get(0x304) else 'off',
                       atest=bool(reg.get(0x300)), ztest=bool(reg.get(0x30C)), zwrite=bool(reg.get(0x35C, 1)),
                       stencil=bool(reg.get(0x32C)), cull=bool(reg.get(0x308)), fog=bool(reg.get(0x2A4)),
                       cmask=reg.get(0x358, 0x01010101), target=reg.get(0x210, 0), sfmt=reg.get(0x208, 0),
                       idx=0, kind='')
        elif cur:
            draws.append(cur); cur = None
        continue
    if method == 0x1800 and cur: cur['idx'] += 2; cur['kind'] = 'idx16'; continue
    if method == 0x1808 and cur: cur['idx'] += 1; cur['kind'] = 'idx32'; continue
    if method == 0x1810 and cur: cur['idx'] += (param >> 24) + 1; cur['kind'] = 'arrays'; continue
    if method == 0x1818 and cur: cur['idx'] += 1; cur['kind'] = 'inline(words)'; continue
    if 0x0B00 <= method < 0x0B80: prog_words += 1; continue
    if 0x0B80 <= method < 0x0C00: const_words += 1; continue
    if method == 0x1E9C: prog_loads += 1
    if method == 0x1D94: clears += 1
    if method == 0x210: surfaces[param] += 1
    reg[method] = param

n = len(draws)
print('draws', n, ' clears', clears, ' vertex-program words uploaded', prog_words, '(loads %d)' % prog_loads,
      ' constant words', const_words)
print('draws per render target (colour offset):', dict(collections.Counter('%08X' % d['target'] for d in draws)))
def top(key, k=12):
    c = collections.Counter(key(d) for d in draws)
    for v, m in c.most_common(k):
        print('  %5d  %s' % (m, v))
print('primitive / index kind:'); top(lambda d: '%s %s' % (d['prim'], d['kind']))
print('vertex program vs fixed function:'); top(lambda d: 'vertex program' if d['vp'] else 'fixed function')
print('vertex layouts (stride):'); top(lambda d: '%s  (stride %d)' % (d['layout'], d['stride']), 15)
print('textures bound:'); top(lambda d: ' | '.join(d['tex']) or 'none', 15)
print('texture formats (any stage):')
c = collections.Counter(t.split()[0] for d in draws for t in d['tex'])
for v, m in c.most_common(): print('  %5d  %s' % (m, v))
print('combiner stages / shader stage program:'); top(lambda d: 'stages %d prog %05X' % (d['stages'], d['shprog']))
print('blend / alpha test / depth / stencil / cull / fog / colour mask:')
top(lambda d: 'blend %s atest %d z %d/%d stencil %d cull %d fog %d cmask %08X' % (d['blend'], d['atest'], d['ztest'], d['zwrite'], d['stencil'], d['cull'], d['fog'], d['cmask']), 15)
tot = sum(d['idx'] for d in draws)
print('indices/vertices issued in the frame: %d (avg %.0f per draw)' % (tot, tot / max(n, 1)))
# sequence: runs of consecutive draws with the same target / vp / stencil
print('draw sequence (runs):')
run = None
for i, d in enumerate(draws):
    key = (d['target'], d['vp'], d['stencil'], d['blend'] != 'off', len(d['tex']), d['cmask'] == 0)
    if run and run[0] == key: run[2] += 1
    else:
        if run: print('  draws %4d-%4d  target %08X  %s  stencil %d  blend %d  tex %d  colour-off %d' % (run[1], run[1] + run[2] - 1, run[0][0], 'vp' if run[0][1] else 'ff', run[0][2], run[0][3], run[0][4], run[0][5]))
        run = [key, i, 1]
if run: print('  draws %4d-%4d  target %08X  %s  stencil %d  blend %d  tex %d  colour-off %d' % (run[1], run[1] + run[2] - 1, run[0][0], 'vp' if run[0][1] else 'ff', run[0][2], run[0][3], run[0][4], run[0][5]))
