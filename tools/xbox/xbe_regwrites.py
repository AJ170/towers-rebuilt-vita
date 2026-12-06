"""List the NV2A registers the Xbox game code writes through the D3D library's one-register helper
(0x00114af0: ecx = method header, edx = value), with the immediate values found at each call.

    python -I tools/xbox/xbe_regwrites.py <Default.xbe> [helper VA, default 114af0]

Used for docs/renderer.md (render states the game uses). Reads the XBE only."""
import struct, sys, collections
d=open(sys.argv[1],'rb').read()
base=struct.unpack_from('<I',d,0x104)[0]; ns=struct.unpack_from('<I',d,0x11C)[0]; sh=struct.unpack_from('<I',d,0x120)[0]-base
secs=[]
for i in range(ns):
    fl,va,vs,ra,rs=struct.unpack_from('<5I',d,sh+i*56); secs.append((va,vs,ra,rs))
def va2off(va):
    for v,vs,ra,rs in secs:
        if v<=va<v+rs: return ra+va-v
text=[s for s in secs if s[0]==0x12000][0]
def calls_to(target):
    v0,vs,ra,rs=text; out=[]
    for o in range(ra, ra+rs-5):
        if d[o]==0xE8:
            va=v0+o-ra; t=(va+5+struct.unpack_from('<i',d,o+1)[0])&0xffffffff
            if t==target: out.append((va,o))
    return out
NAMES={0x0300:'ALPHA_TEST_ENABLE',0x0304:'BLEND_ENABLE',0x0308:'CULL_FACE_ENABLE',0x030C:'DEPTH_TEST_ENABLE',0x0310:'DITHER_ENABLE',0x0314:'LIGHTING_ENABLE',0x0318:'POINT_PARAMS_ENABLE',0x031C:'POINT_SMOOTH_ENABLE',0x0320:'LINE_SMOOTH_ENABLE',0x0324:'POLY_SMOOTH_ENABLE',0x0328:'SKIN_MODE',0x032C:'STENCIL_TEST_ENABLE',0x0330:'POLY_OFFSET_POINT_ENABLE',0x0334:'POLY_OFFSET_LINE_ENABLE',0x0338:'POLY_OFFSET_FILL_ENABLE',0x033C:'ALPHA_FUNC',0x0340:'ALPHA_REF',0x0344:'BLEND_FUNC_SFACTOR',0x0348:'BLEND_FUNC_DFACTOR',0x034C:'BLEND_COLOR',0x0350:'BLEND_EQUATION',0x0354:'DEPTH_FUNC',0x0358:'COLOR_MASK',0x035C:'DEPTH_MASK',0x0360:'STENCIL_MASK',0x0364:'STENCIL_FUNC',0x0368:'STENCIL_FUNC_REF',0x036C:'STENCIL_FUNC_MASK',0x0370:'STENCIL_OP_FAIL',0x0374:'STENCIL_OP_ZFAIL',0x0378:'STENCIL_OP_ZPASS',0x037C:'SHADE_MODE',0x0380:'LINE_WIDTH',0x0384:'POLYGON_OFFSET_SCALE',0x0388:'POLYGON_OFFSET_BIAS',0x038C:'FRONT_POLYGON_MODE',0x0390:'BACK_POLYGON_MODE',0x039C:'CULL_FACE',0x03A0:'FRONT_FACE',0x03A4:'NORMALIZE_ENABLE',0x029C:'FOG_MODE',0x02A0:'FOG_GEN_MODE',0x02A4:'FOG_ENABLE',0x02A8:'FOG_COLOR',0x0288:'COMBINER_SPECULAR_FOG_CW0',0x028C:'COMBINER_SPECULAR_FOG_CW1',0x1E60:'COMBINER_CONTROL',0x1E94:'TRANSFORM_EXECUTION_MODE',0x1D94:'CLEAR_SURFACE',0x1D90:'COLOR_CLEAR_VALUE',0x1D8C:'ZSTENCIL_CLEAR_VALUE',0x09F8:'SWATH_WIDTH',0x0A60:'COMBINER_FACTOR0',0x0A80:'COMBINER_FACTOR1',0x17F8:'?17F8',0x03B0:'?03B0',0x1E68:'SHADOW_ZSLOPE_THRESHOLD',0x1D80:'?1D80',0x1E78:'SHADER_OTHER_STAGE_INPUT',0x1E70:'SHADER_STAGE_PROGRAM'}
def name(m):
    if 0x1B00<=m<0x1C00: return 'TEXTURE[%d]+%02X'%((m-0x1B00)//0x40,(m-0x1B00)%0x40)
    if 0x0260<=m<0x0280: return 'COMBINER_ALPHA_ICW[%d]'%((m-0x260)//4)
    if 0x0AC0<=m<0x0AE0: return 'COMBINER_COLOR_ICW[%d]'%((m-0xAC0)//4)
    if 0x0AA0<=m<0x0AC0: return 'COMBINER_ALPHA_OCW[%d]'%((m-0xAA0)//4)
    if 0x1E40<=m<0x1E60: return 'COMBINER_COLOR_OCW[%d]'%((m-0x1E40)//4)
    return NAMES.get(m,'?%04X'%m)
if __name__=='__main__':
    tgt=int(sys.argv[2],16) if len(sys.argv)>2 else 0x114af0
    cs=calls_to(tgt); print(len(cs),'calls')
    tally=collections.Counter(); unk=0; vals=collections.defaultdict(collections.Counter)
    for va,o in cs:
        win=d[o-24:o]; ecx=edx=None
        for k in range(len(win)-5,-1,-1):
            if ecx is None and win[k]==0xB9: ecx=struct.unpack_from('<I',win,k+1)[0]
            if edx is None and win[k]==0xBA: edx=struct.unpack_from('<I',win,k+1)[0]
        if ecx is None or ecx&3 or (ecx>>18)&0x7ff!=1: unk+=1; continue
        m=ecx&0x1ffc; tally[m]+=1
        vals[m]['%x'%edx if edx is not None else 'var']+=1
    print('unresolved',unk)
    for m,n in sorted(tally.items()): print('%04X %-28s %3d  values: %s'%(m,name(m),n,' '.join('%s(%d)'%kv for kv in vals[m].most_common(6))))
