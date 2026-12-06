/* The Xbox level geometry: see xbox_world.h. */
#include "xbox_world.h"

#include <float.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static float rdf(const uint8_t *p) { float f; uint32_t u = rd32(p); memcpy(&f, &u, 4); return f; }

#define OK(off, n) ((size_t)(off) + (size_t)(n) <= w->size)

static uint32_t rt_word(const XbWorld *w, int k) { return rd32(w->data + rd32(w->data + 0x40) + 4 * k); }

static const uint8_t *buffer(const XbWorld *w, uint32_t table, int count, int i, uint32_t *bytes)
{
    if (i < 0 || i >= count || !OK(table + 20 * i, 20)) return NULL;
    const uint8_t *e = w->data + table + 20 * i;
    size_t off = (size_t)(w->base - w->data) + rd32(e + 4);
    uint32_t n = rd32(e + 16);
    if (!OK(off, n)) return NULL;
    if (bytes) *bytes = n;
    return w->data + off;
}

const uint8_t *xbworld_vertices(const XbWorld *w, int tex, uint32_t *bytes)
{
    return buffer(w, rt_word(w, 6), w->vertex_buffers, tex, bytes);
}

const uint8_t *xbworld_indices(const XbWorld *w, int tex, uint32_t *bytes)
{
    return buffer(w, rt_word(w, 7), w->index_buffers, tex, bytes);
}

int xbworld_shade_matrix(const XbWorld *w, float t, float m[2][3])
{
    uint32_t at = rd32(w->data + 0x64);
    if (!at || !OK(at, 0x60)) return 0;
    const uint8_t *b = w->data + at;
    float size = rdf(b + 8), v[4];
    if (!(size > 0.0f)) return 0;
    for (int k = 0; k < 4; k++) {            /* {seconds, how far, round what}: a turn, across, along, a turn */
        const uint8_t *s = b + 0xc + 12 * k;
        uint32_t sec = rd32(s);
        v[k] = (sec ? sinf(6.2831853f * fmodf(t, (float)sec) / (float)sec) * rdf(s + 4) : 0.0f) + rdf(s + 8);
    }
    /* x, y / size, turned by v[3], moved by v[1], v[2], turned by v[0]; y down */
    float c = cosf(v[0] + v[3]) / size, s = sinf(v[0] + v[3]) / size, c0 = cosf(v[0]), s0 = sinf(v[0]);
    m[0][0] = c;  m[0][1] = -s; m[0][2] = v[1] * c0 - v[2] * s0;
    m[1][0] = -s; m[1][1] = -c; m[1][2] = -(v[1] * s0 + v[2] * c0);
    return 1;
}

int xbworld_texture(const XbWorld *w, int i, XbTexture *t)
{
    if (i < 0 || i >= w->textures) return -1;
    uint32_t hdr = rt_word(w, 4) + 0x80u * (uint32_t)i;
    if (!OK(hdr, 0x80)) return -1;
    return xbtex_parse(w->data + hdr, w->base, w->data + w->size, t);
}

int xbworld_texture_at(const XbWorld *w, uint32_t hdr, XbTexture *t)
{
    if (!hdr || !OK(hdr, 0x80)) return -1;
    return xbtex_parse(w->data + hdr, NULL, w->data + w->size, t);
}

/* water patches and plants of a leaf (formats session: world.py XboxWorld.water / plants) */
static void add_leaf_lists(XbWorld *w, uint32_t dd, int leaf)
{
    const uint8_t *a = w->data;
    uint32_t nw = rd32(a + dd + 4), ws = rd32(a + dd + 0x14), np = rd32(a + dd + 0xc), ps = rd32(a + dd + 0x1c);
    if (nw && OK(ws, 0x74u * nw)) {
        w->water = realloc(w->water, (size_t)(w->water_count + (int)nw) * sizeof *w->water);
        for (uint32_t i = 0; i < nw; i++) {
            const uint8_t *r = a + ws + 0x74 * i;
            XbWater *P = &w->water[w->water_count++];
            uint32_t col = rd32(r + 24);
            P->kind = (int)(rd32(r) & 0x7fffffff);
            P->speed = (int)rd32(r + 4);
            P->alpha = (float)(rd32(r + 8) & 255) / 256.0f;
            P->uv_scale = rdf(r + 12);
            P->rotation_deg = rdf(r + 16);
            P->texture = rd16(r + 20);
            P->texture2 = rd16(r + 22) == 0xffff ? -1 : rd16(r + 22);
            for (int k = 0; k < 3; k++) {
                float c = (float)((col >> (16 - 8 * k)) & 255) / 128.0f;
                P->rgb[k] = c > 1.0f ? 1.0f : c;
                P->origin[k] = rdf(r + 0x44 + 4 * k);
                P->edge1[k] = rdf(r + 0x54 + 4 * k);
                P->edge2[k] = rdf(r + 0x64 + 4 * k);
            }
            P->leaf = leaf;
            /* the patch's own mesh (strip, 24-byte vertices) in the water vertex block */
            uint32_t nv = rd32(r + 0x1c), vb = rt_word(w, 5), vo = vb + rd32(r + 0x34);
            P->nverts = 0; P->verts = 0;
            P->colour_raw = col;
            P->alpha_byte = (int)(rd32(r + 8) & 255);
            P->alpha2_byte = (int)((rd32(r + 8) >> 8) & 255);
            P->refl_alpha_word = (int)rd16(r + 10);
            if (vb && nv >= 3 && nv <= 4096 && vo >= vb && OK(vo, 24u * nv)) { P->nverts = (int)nv; P->verts = vo; }
        }
    }
    if (np && OK(ps, 0xd0u * np)) {
        w->plant = realloc(w->plant, (size_t)(w->plant_count + (int)np) * sizeof *w->plant);
        for (uint32_t i = 0; i < np; i++) {
            const uint8_t *r = a + ps + 0xd0 * i;
            XbPlant *P = &w->plant[w->plant_count++];
            P->kind = (int)rd32(r + 4);
            P->texture = (int)rd32(r + 8);
            for (int c = 0; c < 4; c++) {
                const uint8_t *q = r + 0x10 + 48 * c;
                for (int k = 0; k < 3; k++) P->pos[c][k] = rdf(q + 4 * k);
                for (int k = 0; k < 2; k++) P->uv[c][k] = rdf(q + 16 + 4 * k);
                for (int k = 0; k < 4; k++) P->rgba[c][k] = rdf(q + 32 + 4 * k);
            }
            P->leaf = leaf;
        }
    }
}

static int add_leaf(XbWorld *w, uint32_t dd, const float *bmin, const float *bmax, int *cap_l, int *cap_b)
{
    if (!OK(dd, 0x38) || memcmp(w->data + dd + 0x30, "XBDD", 4) != 0) return -1;
    uint32_t n = rd32(w->data + dd + 0x34);
    if (!OK(dd + 0x38, 36u * n)) return -1;
    if (w->leaf_count == *cap_l) {
        *cap_l = *cap_l ? *cap_l * 2 : 256;
        w->leaf = realloc(w->leaf, (size_t)*cap_l * sizeof *w->leaf);
    }
    XbLeaf *L = &w->leaf[w->leaf_count];
    memcpy(L->min, bmin, sizeof L->min);
    memcpy(L->max, bmax, sizeof L->max);
    L->first_batch = w->batch_count;
    L->batch_count = (int)n;
    L->header_vertices = rd32(w->data + dd + 0x20);
    L->header_triangles = rd32(w->data + dd + 0x24);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *q = w->data + dd + 0x38 + 36 * i;
        if (w->batch_count == *cap_b) {
            *cap_b = *cap_b ? *cap_b * 2 : 1024;
            w->batch = realloc(w->batch, (size_t)*cap_b * sizeof *w->batch);
        }
        XbBatch *B = &w->batch[w->batch_count++];
        B->texture = (int)(rd32(q) & 0x7fffffff);   /* bit 31: a flag (21ORTH1); same buffers */
        B->blended = (rd32(q) >> 31) != 0;
        B->lightmap = (int32_t)rd32(q + 4);
        if (B->lightmap >= w->textures) B->lightmap = -1;
        B->shade = (int32_t)rd32(q + 12);
        if (B->lightmap >= 0 || B->shade < 0 || B->shade >= w->textures) B->shade = -1;
        B->flags = rd32(q + 16);
        B->first_vertex = rd16(q + 20);
        B->vertex_count = rd16(q + 22);
        B->first_index = rd32(q + 24);
        B->index_count = rd32(q + 28);
        B->leaf = w->leaf_count;
    }
    add_leaf_lists(w, dd, w->leaf_count);
    w->leaf_count++;
    return 0;
}

int xbworld_load(XbWorld *w, const uint8_t *asset, size_t size)
{
    memset(w, 0, sizeof *w);
    w->data = asset;
    w->size = size;
    if (size < 0x100 || memcmp(asset, "XBWB", 4) != 0) return -1;
    w->sectors = (int)rd32(asset + 0x10);
    w->textures = (int)rd32(asset + 0x18);
    w->header_vertices = rd32(asset + 0x84);
    w->header_triangles = rd32(asset + 0x88);
    uint32_t rt = rd32(asset + 0x40);
    if (!rt || !OK(rt, 40)) return -1;
    w->vertex_buffers = (int)rt_word(w, 2);
    w->index_buffers = (int)rt_word(w, 3);
    if (!OK(rt_word(w, 8), 0)) return -1;
    w->base = asset + rt_word(w, 8);
    uint32_t st = rd32(asset + 0x30);
    int cap_l = 0, cap_b = 0;
    for (int k = 0; k < 3; k++) { w->min[k] = FLT_MAX; w->max[k] = -FLT_MAX; }
    /* each sector's node tree, depth first, children in order (as world.py) */
    uint32_t stack[4096];
    for (int s = 0; s < w->sectors; s++) {
        int first_leaf = w->leaf_count;
        if (!OK(st + 4 * s, 4)) return -1;
        uint32_t sec = rd32(asset + st + 4 * s);
        if (!OK(sec, 0x44)) return -1;
        int sp = 0;
        stack[sp++] = rd32(asset + sec + 0x40);
        while (sp > 0) {
            uint32_t n = stack[--sp];
            if (!n) continue;
            if (!OK(n, 0x50)) return -1;
            const uint8_t *node = asset + n;
            uint32_t cnt = rd32(node + 0x44), dd = rd32(node + 0x48);
            if (dd) {
                float bmin[3] = { rdf(node), rdf(node + 4), rdf(node + 8) };
                float bmax[3] = { rdf(node + 0x10), rdf(node + 0x14), rdf(node + 0x18) };
                if (add_leaf(w, dd, bmin, bmax, &cap_l, &cap_b) != 0) return -1;
            }
            if (cnt > 8) cnt = 8;
            for (int c = (int)cnt - 1; c >= 0; c--)
                if (sp < 4096) stack[sp++] = rd32(node + 0x20 + 4 * c);
        }
        for (int l = first_leaf; l < w->leaf_count; l++) w->leaf[l].sector = s;
    }
    /* header counts, sky box (+0x4c: 6 texture headers, 12 when +0xcc > 0), clouds (+0x58) */
    w->header_water = rd32(asset + 0x90);
    w->header_plants = rd32(asset + 0x98);
    uint32_t sky = rd32(asset + 0x4c);
    if (sky) {
        w->sky_count = (int32_t)rd32(asset + 0xcc) > 0 ? 12 : 6;
        if (!OK(sky, 4u * w->sky_count)) w->sky_count = 0;
        for (int i = 0; i < w->sky_count; i++) w->sky[i] = rd32(asset + sky + 4 * i);
    }
    uint32_t cl = rd32(asset + 0x58);
    if (cl && OK(cl, 4)) {
        uint32_t n = rd32(asset + cl);
        for (uint32_t i = 0; i < n && i < 8 && OK(cl + 4 + 0x20 * i, 0x20); i++) {
            const uint8_t *q = asset + cl + 4 + 0x20 * i;
            XbCloud *C = &w->cloud[w->cloud_count++];
            C->tile_u = rdf(q); C->tile_v = rdf(q + 4); C->height = rdf(q + 8);
            C->size = rdf(q + 16); C->speed = rdf(q + 20); C->direction_deg = rdf(q + 24);
            C->texture = rd32(q + 28);
        }
    }
    /* the CameraStart marker in the marker list (+0x3c): a 16-byte name, two corners, rows */
    uint32_t mk = rd32(asset + 0x3c);
    if (mk && mk < size) {
        size_t lim = size - mk < 0x10000 ? size - mk : 0x10000;
        for (size_t o = 0; o + 0x60 <= lim; o += 4) {
            const uint8_t *q = asset + mk + o;
            if (memcmp(q, "CameraStart", 12) != 0) continue;
            for (int k = 0; k < 3; k++) w->start_pos[k] = (rdf(q + 0x10 + 4 * k) + rdf(q + 0x20 + 4 * k)) * 0.5f;
            w->start_yaw = atan2f(rdf(q + 0x34), rdf(q + 0x30));
            w->has_start = 1;
            break;
        }
    }
    /* fog block (+0x50) */
    uint32_t fb = rd32(asset + 0x50);
    if (fb && OK(fb, 16)) {
        uint32_t m = rd32(asset + fb);
        w->fog.present = 1;
        w->fog.func = (int)(m & 0xffff);
        w->fog.flag = (int)(m >> 17 & 1);
        w->fog.density = rdf(asset + fb + 4);
        w->fog.start = rdf(asset + fb + 8);
        memcpy(w->fog.rgb, asset + fb + 12, 3);
    }
    /* rain / snow block (+0x54) */
    uint32_t rb = rd32(asset + 0x54);
    if (rb && OK(rb, 0x2c)) {
        XbRain *R = &w->rain;
        R->nx = (int)rd32(asset + rb); R->ny = (int)rd32(asset + rb + 4);
        R->cells_per_unit = rdf(asset + rb + 8); R->top = rdf(asset + rb + 12);
        R->x0 = rdf(asset + rb + 16); R->y0 = rdf(asset + rb + 20);
        uint32_t hp = rd32(asset + rb + 0x1c);
        R->type = (int)rd32(asset + rb + 0x20);
        R->snow_texture = rd32(asset + rb + 0x24);
        R->flake_texture = rd32(asset + rb + 0x28);
        if (R->nx > 0 && R->ny > 0 && R->nx <= 4096 && R->ny <= 4096 && R->cells_per_unit > 0 &&
            OK(hp, 2u * (uint32_t)R->nx * (uint32_t)R->ny)) {
            R->heights = asset + hp;
            R->present = 1;
        }
    }
    /* bounds of what is drawn */
    for (int i = 0; i < w->batch_count; i++) {
        uint32_t vb;
        const uint8_t *v = xbworld_vertices(w, w->batch[i].texture, &vb);
        if (!v) continue;
        for (int k = 0; k < w->batch[i].vertex_count; k++) {
            uint32_t at = 32u * (w->batch[i].first_vertex + (uint32_t)k);
            if (at + 12 > vb) break;
            for (int c = 0; c < 3; c++) {
                float f = rdf(v + at + 4 * c);
                if (f < w->min[c]) w->min[c] = f;
                if (f > w->max[c]) w->max[c] = f;
            }
        }
    }
    return 0;
}

int xbworld_load_bundle(XbWorld *w, const uint8_t *data, size_t size)
{
    memset(w, 0, sizeof *w);
    if (size < 8 || data[0] != 9) return -1;
    uint32_t tab = rd32(data + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = rd32(data + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = data + tab + 4 + i * 12;
        if (rd32(e) != 0) continue;
        uint32_t off = rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(data + tab + 4 + j * 12 + 4);
            if (o > off && o < end) end = o;
        }
        if (off < size && end <= size && end > off && end - off >= 4 && !memcmp(data + off, "XBWB", 4))
            return xbworld_load(w, data + off, end - off);
    }
    return -1;
}

void xbworld_free(XbWorld *w)
{
    free(w->batch);
    free(w->leaf);
    free(w->water);
    free(w->plant);
    memset(w, 0, sizeof *w);
}
