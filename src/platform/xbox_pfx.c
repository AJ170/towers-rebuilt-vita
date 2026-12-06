/* Particle effects of an Xbox bundle: C reader of tools/formats/pfx.py (see xbox_pfx.h). */
#include "xbox_pfx.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

const char *xbpfx_func_name(int id)
{
    static const char *const E[] = { "emitFountain", "emitCircle", "emitEllipsoid", "emitFountainTrail",
        "emitFountainGeometry", "emitLightning", "emitLineSequence", "emitFountainQuad", "emitFountainNoPosVel",
        "emitFountainNoPos", "emitCircleQuad" };
    static const char *const T[] = { "tickGravity", "tickScale", "tickAlpha", "tickGeneral", "tickGravityTrail",
        "tickGravityGeometry", "tickLightning", "tickGravityQuad", "tickGravityNoChange", "tickGravityZGrav",
        "tickGeneralGravity", "tickGeneralGravityNoChange", "tickGeneralGravityZGrav" };
    static const char *const K[] = { "killAge", "killAlpha", "killScale" };
    if (id >= 1000 && id <= 1010) return E[id - 1000];
    if (id >= 2000 && id <= 2012) return T[id - 2000];
    if (id >= 3000 && id <= 3002) return K[id - 3000];
    return "?";
}

float xbpfx_param(const XbPfxFunc *f, int off)
{
    return f && f->block && f->block + off + 4 <= f->end ? rdf(f->block + off) : 0.0f;
}

#define OK(off, n) ((size_t)(off) + (size_t)(n) <= size)

static int func(const uint8_t *a, size_t size, uint32_t off, XbPfxFunc *f)
{
    memset(f, 0, sizeof *f);
    if (!off) return 0;
    if (!OK(off, 8)) return -1;
    f->id = rd16(a + off);
    f->block = a + off;
    f->end = a + size;
    return 0;
}

int xbpfx_load(XbPfx *p, const uint8_t *a, size_t size)
{
    memset(p, 0, sizeof *p);
    if (size < 0x20 || memcmp(a, "arxb", 4) != 0 || rd32(a + 4) != 13) return -1;
    p->data = a; p->size = size;
    uint32_t ne = rd32(a + 0xc), ptex = rd32(a + 0x10), etab = rd32(a + 0x1c);
    p->prop_count = (int)rd32(a + 0x14);
    if (ne > 100000 || !OK(etab, 8u * ne)) return -1;
    p->effect = calloc(ne + 1, sizeof *p->effect);
    p->emitter = calloc(8u * ne + 1, sizeof *p->emitter);
    for (uint32_t e = 0; e < ne; e++) {
        XbPfxEffect *E = &p->effect[p->effect_count++];
        E->id = rd32(a + etab + 8 * e);
        uint32_t slots = rd32(a + etab + 8 * e + 4);
        E->first = p->emitter_count;
        if (!OK(slots, 32)) return -1;
        for (int k = 0; k < 8; k++) {
            uint32_t em = rd32(a + slots + 4 * k);
            if (!em) continue;
            if (!OK(em, 20)) return -1;
            XbPfxEmitter *M = &p->emitter[p->emitter_count++];
            M->slot = k;
            if (func(a, size, rd32(a + em), &M->emit) || func(a, size, rd32(a + em + 4), &M->tick) ||
                func(a, size, rd32(a + em + 8), &M->extra) || func(a, size, rd32(a + em + 12), &M->kill)) return -1;
            uint32_t so = rd32(a + em + 16);
            if (!OK(so, 0x50)) return -1;
            const uint8_t *s = a + so;
            XbPfxSettings *S = &M->s;
            memcpy(S->colour_start, s, 4);
            memcpy(S->colour_end, s + 4, 4);
            S->size[0] = rdf(s + 8); S->size[1] = rdf(s + 0xc);
            S->lifetime[0] = rdf(s + 0x10); S->lifetime[1] = rdf(s + 0x14);
            S->rate = rd16(s + 0x18); S->max_particles = rd16(s + 0x1a);
            S->blend = s[0x1c] >> 4; S->props = (s[0x1c] & 0xf) == 2;
            S->flags = s[0x1e];
            S->frame_count = s[0x28]; S->frame_flags = s[0x29];
            for (int f = 0; f < 8 && f < S->frame_count; f++) S->frames[f] = rd32(s + 0x30 + 4 * f);
        }
        E->count = p->emitter_count - E->first;
    }
    /* frame textures: 'ptex', u32 1, u32 count, u32 data base, count x 0x80-byte headers */
    if (ptex && OK(ptex, 0x10) && !memcmp(a + ptex, "ptex", 4)) {
        uint32_t cnt = rd32(a + ptex + 8), base = rd32(a + ptex + 12);
        if (cnt < 4096 && OK(ptex + 0x10, 0x80u * cnt) && base < size) {
            p->frame_tex = calloc(cnt + 1, sizeof *p->frame_tex);
            p->frame_id = calloc(cnt + 1, sizeof *p->frame_id);
            for (uint32_t k = 0; k < cnt; k++) {
                const uint8_t *h = a + ptex + 0x10 + 0x80 * k;
                if (xbtex_parse(h, a + base, a + size, &p->frame_tex[p->frame_count]) != 0) continue;
                p->frame_id[p->frame_count++] = rd32(h + 0x44);
            }
        }
    }
    return 0;
}

int xbpfx_load_bundle(XbPfx *p, const uint8_t *d, size_t size)
{
    memset(p, 0, sizeof *p);
    if (size < 8 || d[0] != 9) return -1;
    uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + i * 12;
        if (rd32(e) != 700) continue;
        uint32_t off = rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + j * 12 + 4);
            if (o > off && o < end) end = o;
        }
        if (off < size && end <= size && end > off) return xbpfx_load(p, d + off, end - off);
    }
    return -1;
}

void xbpfx_free(XbPfx *p)
{
    free(p->effect); free(p->emitter); free(p->frame_tex); free(p->frame_id);
    memset(p, 0, sizeof *p);
}

const XbPfxEffect *xbpfx_find(const XbPfx *p, uint32_t id)
{
    for (int i = 0; i < p->effect_count; i++) if (p->effect[i].id == id) return &p->effect[i];
    return NULL;
}

const XbTexture *xbpfx_frame(const XbPfx *p, uint32_t id)
{
    for (int i = 0; i < p->frame_count; i++) if (p->frame_id[i] == id) return &p->frame_tex[i];
    return NULL;
}
