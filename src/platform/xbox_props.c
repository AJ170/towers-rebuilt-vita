/* Xbox props and placed scenery: see xbox_props.h. */
#include "xbox_props.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static float rdf(const uint8_t *p) { float f; uint32_t u = rd32(p); memcpy(&f, &u, 4); return f; }

typedef struct { uint32_t tag, off, hash, end; } Entry;

static int is_prop_tag(uint32_t t) { return t == 200 || t == 1200 || t == 1300; }

/* org / org_size: what the data block offset (+0x11c) counts from - the prop itself in a bundle,
   the whole particle asset for the props a tag-700 asset carries */
static int read_prop_in(XbProps *P, const uint8_t *a, uint32_t size, uint32_t hash, int *cap_parts,
                        const uint8_t *org, size_t org_size)
{
    if (size < 0x120 || memcmp(a, "prxb", 4) != 0 || rd32(a + 4) != 3) return -1;
    uint32_t n = rd32(a + 0xc), base = rd32(a + 0x11c);
    XbProp *pr = &P->props[P->prop_count];
    memset(pr, 0, sizeof *pr);
    pr->hash = hash;
    pr->first_part = P->part_count;
    if (n > 32 || 0x10 + 4 * n > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t o = rd32(a + 0x10 + 4 * i);
        if (o + 0xe4 > size) return -1;
        uint32_t nv = rd32(a + o + 0xb4), ni = rd32(a + o + 0xb8), vo = rd32(a + o + 0xc0);
        uint32_t vb = rd32(a + o + 0xcc), io = rd32(a + o + 0xd4), ib = rd32(a + o + 0xe0);
        if (vb != 32 * nv || ib != 2 * ni || (uint64_t)base + io + ib > org_size || (uint64_t)base + vo + vb > org_size) return -1;
        if (P->part_count == *cap_parts) {
            *cap_parts = *cap_parts ? *cap_parts * 2 : 256;
            P->parts = realloc(P->parts, (size_t)*cap_parts * sizeof *P->parts);
        }
        XbPropPart *pt = &P->parts[P->part_count++];
        pt->vertices = org + base + vo;
        pt->indices = org + base + io;
        pt->nv = nv;
        pt->ni = ni;
        pr->vertices += nv;
        pr->indices += ni;
    }
    pr->part_count = (int)n;
    P->prop_count++;
    return 0;
}

static int read_prop(XbProps *P, const uint8_t *a, uint32_t size, uint32_t hash, int *cap_parts)
{
    return read_prop_in(P, a, size, hash, cap_parts, a, size);
}

int xbprops_find(const XbProps *P, uint32_t hash)
{
    for (int i = 0; i < P->prop_count; i++) if (P->props[i].hash == hash) return i;
    return -1;
}

int xbprops_load_bundle(XbProps *P, const uint8_t *d, size_t size)
{
    memset(P, 0, sizeof *P);
    if (size < 8 || d[0] != 9) return -1;
    uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    Entry *e = calloc(n + 1, sizeof *e);
    for (uint32_t i = 0; i < n; i++) {
        e[i].tag = rd32(d + tab + 4 + 12 * i);
        e[i].off = rd32(d + tab + 4 + 12 * i + 4);
        e[i].hash = rd32(d + tab + 4 + 12 * i + 8);
        e[i].end = tab;
    }
    for (uint32_t i = 0; i < n; i++)      /* an asset ends where the next one (by offset) starts */
        for (uint32_t j = 0; j < n; j++)
            if (e[j].off > e[i].off && e[j].off < e[i].end) e[i].end = e[j].off;
    int nprops = 0, ntex = 0, cap_parts = 0;
    for (uint32_t i = 0; i < n; i++) { nprops += is_prop_tag(e[i].tag); ntex += e[i].tag == 300; }
    P->props = calloc((size_t)nprops + 1, sizeof *P->props);
    P->textures = calloc((size_t)ntex + 1, sizeof *P->textures);
    P->texture_hash = calloc((size_t)ntex + 1, sizeof *P->texture_hash);
    int ok = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (e[i].off >= size || e[i].end > size || e[i].end < e[i].off) continue;
        const uint8_t *a = d + e[i].off;
        uint32_t asz = e[i].end - e[i].off;
        if (is_prop_tag(e[i].tag)) {
            if (read_prop(P, a, asz, e[i].hash, &cap_parts) != 0) ok = -1;
        } else if (e[i].tag == 300) {
            if (xbtex_parse(a, NULL, a + asz, &P->textures[P->texture_count]) == 0)
                P->texture_hash[P->texture_count++] = e[i].hash;
        }
    }
    /* glow objects: object records of type 27 (Rohan 1's sunGlowObj): +0x28 position,
       +0x34 rotation, +0x40 scale, +0x4c texture count, +0x50 the textures' name hashes */
    for (uint32_t i = 0; i < n; i++) {
        if (e[i].tag != 500 || e[i].end - e[i].off < 0x54) continue;
        const uint8_t *b = d + e[i].off;
        if (rd32(b) != 27 || P->glow_count >= XBPROPS_GLOWS) continue;
        XbGlowObj *g = &P->glows[P->glow_count++];
        memset(g, 0, sizeof *g);
        uint32_t nl = rd32(b + 4);
        memcpy(g->name, b + 8, nl < 31 ? nl : 31);
        for (int k = 0; k < 3; k++) g->pos[k] = rdf(b + 0x28 + 4 * k);
        g->texture_hash = rd32(b + 0x4c) ? rd32(b + 0x50) : 0;
        g->texture = -1;
        for (int t = 0; t < P->texture_count; t++)
            if (P->texture_hash[t] == g->texture_hash) { g->texture = t; break; }
    }
    /* heat haze objects: object records of type 11 (a plain object: +0x28 position) whose name
       says heatHaze; their size comes from the script (HeatHaze's OnInit) */
    for (uint32_t i = 0; i < n; i++) {
        if (e[i].tag != 500 || e[i].end - e[i].off < 0x34) continue;
        const uint8_t *b = d + e[i].off;
        uint32_t nl = rd32(b + 4);
        if (rd32(b) != 11 || nl > 32 || P->haze_count >= XBPROPS_HAZES) continue;
        char nm[33] = { 0 };
        memcpy(nm, b + 8, nl);
        if (!strstr(nm, "eatHaze")) continue;
        XbHazeObj *h = &P->hazes[P->haze_count++];
        memcpy(h->name, nm, 32);
        for (int k = 0; k < 3; k++) h->pos[k] = rdf(b + 0x28 + 4 * k);
    }
    /* placed props: object records (tag 500) of type 7 naming a prop (props.py prop_links) */
    for (uint32_t i = 0; i < n; i++) {
        if (e[i].tag != 500 || e[i].end - e[i].off < 0x54) continue;
        const uint8_t *b = d + e[i].off;
        if (rd32(b) != 7) continue;
        int pi = xbprops_find(P, rd32(b + 0x40));
        if (pi < 0) continue;
        P->placed = realloc(P->placed, (size_t)(P->placed_count + 1) * sizeof *P->placed);
        XbPlaced *pl = &P->placed[P->placed_count++];
        memset(pl, 0, sizeof *pl);
        uint32_t nl = rd32(b + 4);
        memcpy(pl->name, b + 8, nl < 32 ? nl : 32);
        pl->prop = pi;
        pl->prop_hash = rd32(b + 0x40);
        pl->texture_hash = rd32(b + 0x50);
        pl->texture = -1;
        for (int t = 0; t < P->texture_count; t++)
            if (P->texture_hash[t] == pl->texture_hash) { pl->texture = t; break; }
        for (int k = 0; k < 3; k++) { pl->pos[k] = rdf(b + 0x28 + 4 * k); pl->rot[k] = rdf(b + 0x34 + 4 * k); }
    }
    free(e);
    return ok;
}

int xbprops_load_pfx(XbProps *P, const uint8_t *a, size_t size)
{
    memset(P, 0, sizeof *P);
    if (size < 0x20 || memcmp(a, "arxb", 4) != 0) return -1;
    uint32_t n = rd32(a + 0x14), tab = rd32(a + 0x18);
    if (n > 1024 || (size_t)tab + 12u * n > size) return -1;
    int cap_parts = 0;
    P->props = calloc((size_t)n + 1, sizeof *P->props);
    P->textures = calloc((size_t)n + 1, sizeof *P->textures);
    P->texture_hash = calloc((size_t)n + 1, sizeof *P->texture_hash);
    P->prop_texture = calloc((size_t)n + 1, sizeof *P->prop_texture);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t h = rd32(a + tab + 12 * i), po = rd32(a + tab + 12 * i + 4), to = rd32(a + tab + 12 * i + 8);
        if (po >= size || read_prop_in(P, a + po, (uint32_t)(size - po), h, &cap_parts, a, size) != 0) {
            memset(&P->props[P->prop_count], 0, sizeof *P->props);   /* keep the numbering */
            P->props[P->prop_count].hash = h;
            P->props[P->prop_count].first_part = P->part_count;
            P->prop_count++;
        }
        P->prop_texture[i] = -1;
        if (to && to < size && xbtex_parse(a + to, NULL, a + size, &P->textures[P->texture_count]) == 0) {
            P->texture_hash[P->texture_count] = h;
            P->prop_texture[i] = P->texture_count++;
        }
    }
    return 0;
}

void xbprops_free(XbProps *P)
{
    free(P->props); free(P->parts); free(P->placed); free(P->textures); free(P->texture_hash); free(P->prop_texture);
    memset(P, 0, sizeof *P);
}

void xbprops_model_matrix(const XbPlaced *pl, float m[16])
{
    float cx = cosf(pl->rot[0]), sx = sinf(pl->rot[0]), cy = cosf(pl->rot[1]), sy = sinf(pl->rot[1]);
    float cz = cosf(pl->rot[2]), sz = sinf(pl->rot[2]);
    /* R = Rz * Ry * Rx (rows, as props.py _rot), stored column-major */
    float r[3][3] = { { cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx },
                      { sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx },
                      { -sy, cy * sx, cy * cx } };
    for (int c = 0; c < 3; c++) {
        for (int rr = 0; rr < 3; rr++) m[c * 4 + rr] = r[rr][c];
        m[c * 4 + 3] = 0;
    }
    m[12] = pl->pos[0]; m[13] = pl->pos[1]; m[14] = pl->pos[2]; m[15] = 1;
}
