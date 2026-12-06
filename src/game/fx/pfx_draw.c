/* Particle effects: drawing (the game side of ClPfxMachine's drawing), Xbox build.
 *
 * The Xbox builds the strips of trails and lightning on the CPU and hands them to Direct3D
 * (DrawVerticesUP); billboards and quads go through vertex shaders; meshes are props. The port
 * does the CPU part exactly and passes what the Xbox handed to Direct3D to a PfxDrawSink: the
 * blend states, the texture (as the asset's texture number) and the vertices. A renderer
 * implements the sink; the oracle implements one that is compared with the Xbox's pushbuffer.
 *
 * Replaces (Xbox): the trail pass 0x38590, D3DXVec3Normalize 0xff0c2 (with 0xfefe1 / 0xff013
 * / 0xfef93), the float -> int conversion 0xff7bc, D3DXVec3TransformCoord-like 0x2f710.
 */
#include "pfx.h"

#include <math.h>
#include <string.h>

#ifdef __vita__
typedef float x87;    /* (only what is seen: single precision, which its processor works out several at a time) */
#define sqrt sqrtf
#define pfx_rand pfx_rand_single
/* both at once, for angles of some turns, right to 1e-6 or so: the library's take as long as all the rest of a turning square */
static void sin_cos(float a, float *s, float *c)
{
    int q = (int)(a * 0.636619772f + (a < 0 ? -0.5f : 0.5f));
    float r = a - (float)q * 1.5703125f;
    r -= (float)q * 4.83826794e-4f;
    float z = r * r;
    float x = r + r * z * (-1.6666655e-1f + z * (8.3321609e-3f - z * 1.9515296e-4f));
    float y = 1.0f - 0.5f * z + z * z * (4.1666646e-2f + z * (-1.3887316e-3f + z * 2.4433157e-5f));
    switch (q & 3) {
    case 0: *s = x; *c = y; break;
    case 1: *s = y; *c = -x; break;
    case 2: *s = -x; *c = -y; break;
    default: *s = -y; *c = x;
    }
}
#define sin sinf
#define cos cosf
#else
static void sin_cos(float a, float *s, float *c) { *s = (float)sin((double)a); *c = (float)cos((double)a); }
typedef double x87;   /* the Xbox's x87 runs with 53-bit precision */
#endif

#define K_DEG_DRAW 0.0174532942f   /* 0x3a3118 (degrees -> radians, set at start-up by 0x109d60) */

int32_t pfx_stat_trail_draws;   /* 0x2a968c: trail heads drawn + their points */

/* 0xff7bc: x87 -> int, truncating (the CRT's _ftol) */
static int32_t ftol(x87 v) { return (int32_t)v; }

/* D3DXVec3Normalize (0xff0c2): the squared length in SSE single precision; left as it is when
 * it is within 1e-5 of 1, zero when not above 1e-10, else times 1 / sqrt (x87: z with the
 * unrounded reciprocal, x and y with the rounded one) */
static void vec3_normalize(float v[3])
{
    float x2 = v[0] * v[0], y2 = v[1] * v[1], z2 = v[2] * v[2];
    float l = (x2 + y2) + z2;
    x87 d = (x87)l - 1.0;
    if (d >= -9.999999747378752e-06 && d <= 9.999999747378752e-06) return;
    if (!(l > 9.999999439624929e-11f)) { v[0] = v[1] = v[2] = 0.0f; return; }
    float s = (float)sqrt((x87)l);
    x87 inv = 1.0 / (x87)s;
    float invr = (float)inv;
    float z = (float)(inv * (x87)v[2]);
    float y = (float)((x87)invr * (x87)v[1]);
    float x = (float)((x87)invr * (x87)v[0]);
    v[0] = x; v[1] = y; v[2] = z;
}

/* 0x2f710 / 0xff200: (x, y, z, 1) times the matrix (SSE: ((x r0 + y r1) + z r2) + r3, as
 * pfx_funcs.c's mat_point) */
static void transform(const float m[4][4], const float *p, float out[3])
{
    for (int c = 0; c < 3; c++) {
        float a = p[0] * m[0][c], b = p[1] * m[1][c], d = p[2] * m[2][c];
        float s = a + b;
        s = s + d;
        out[c] = s + m[3][c];
    }
}

static void local_matrix(const PfxPattern *p, float m[4][4])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = p->matrix[r][c];
    m[3][0] = p->pos[0];
    m[3][1] = p->pos[1];
    m[3][2] = p->pos[2];
    m[3][3] = 1.0f;
}

/* the frame word a trail head took from its settings (+0x48) */
static uint32_t frame_word(const PfxParticle *e)
{
    return (uint32_t)e->flip_u | (uint32_t)e->flip_v << 8 | (uint32_t)e->frame << 16 | (uint32_t)e->frame_next << 24;
}

/* the strip's half width: (camera axis x segment), normalised, times the size */
static void side(const float d[3], const float ax[3], float size, float out[4])
{
    float n[3];
    n[0] = (float)((x87)d[2] * (x87)ax[1] - (x87)d[1] * (x87)ax[2]);
    n[1] = (float)((x87)d[0] * (x87)ax[2] - (x87)d[2] * (x87)ax[0]);
    n[2] = (float)((x87)d[1] * (x87)ax[0] - (x87)d[0] * (x87)ax[1]);
    vec3_normalize(n);
    out[0] = (float)((x87)n[0] * (x87)size);
    out[1] = (float)((x87)n[1] * (x87)size);
    out[2] = (float)((x87)n[2] * (x87)size);
    out[3] = 0.0f;
}

static void pair(PfxVertex *a, PfxVertex *b, const float *c, const float s[4], uint32_t colour, float u)
{
    for (int k = 0; k < 3; k++) {
        a->pos[k] = (float)((x87)s[k] + (x87)c[k]);
        b->pos[k] = (float)((x87)c[k] - (x87)s[k]);
    }
    a->colour = b->colour = colour;
    a->u = b->u = u;
    a->v = 1.0f;
    b->v = 0.0f;
}

/* the blend of the trail and lightning passes (settings +0x1c bits 4..7: 0 normal, 1 additive,
 * 2 subtractive; the reflected pass always normal) */
static void strip_blend(const PfxPattern *p, int reflected, const PfxDrawSink *s)
{
    uint32_t mode = reflected ? 0 : (pfx_u32(p->settings, 0x1c) >> 4) & 0xf;
    if (mode == 0) s->blend(s->ctx, PFX_BLEND_INV_SRC_ALPHA, PFX_BLENDOP_ADD);
    else if (mode == 1) s->blend(s->ctx, PFX_BLEND_ONE, PFX_BLENDOP_ADD);
    else if (mode == 2) s->blend(s->ctx, PFX_BLEND_INV_SRC_ALPHA, PFX_BLENDOP_REVSUBTRACT);
}

/* ---- lightning ---------------------------------------------------------------------------------- */

/* one de Casteljau step b += (n - b) t, as the Xbox's two code shapes round it: shape A (the
 * first three of each unrolled group of four) keeps x / y differences and the z product
 * unrounded; shape D (the fourth, and the leftovers) keeps the z / w differences unrounded and
 * rounds every product */
static void lerp_a(float *b, const float *n, float t)
{
    x87 dx = (x87)n[0] - (x87)b[0], dy = (x87)n[1] - (x87)b[1];
    float dz = (float)((x87)n[2] - (x87)b[2]), dw = (float)((x87)n[3] - (x87)b[3]);
    float tx = (float)(dx * (x87)t), ty = (float)(dy * (x87)t), tw = (float)((x87)dw * (x87)t);
    x87 tz = (x87)dz * (x87)t;
    b[0] = (float)((x87)tx + (x87)b[0]);
    b[1] = (float)((x87)ty + (x87)b[1]);
    b[2] = (float)(tz + (x87)b[2]);
    b[3] = (float)((x87)tw + (x87)b[3]);
}

static void lerp_d(float *b, const float *n, float t)
{
    x87 dw = (x87)n[3] - (x87)b[3], dz = (x87)n[2] - (x87)b[2];
    float dy = (float)((x87)n[1] - (x87)b[1]), dx = (float)((x87)n[0] - (x87)b[0]);
    float tw = (float)(dw * (x87)t), tz = (float)(dz * (x87)t);
    float ty = (float)((x87)dy * (x87)t), tx = (float)((x87)dx * (x87)t);
    b[3] = (float)((x87)tw + (x87)b[3]);
    b[2] = (float)((x87)tz + (x87)b[2]);
    b[1] = (float)((x87)ty + (x87)b[1]);
    b[0] = (float)((x87)tx + (x87)b[0]);
}

/* the curve through the n control points at t (de Casteljau, in place on a copy) */
static void curve_point(const float pts[][4], int n, float t, float out[4])
{
    float b[32][4];
    memcpy(b, pts, sizeof b[0] * (size_t)n);
    for (int level = n - 1; level > 0; level--) {
        int grouped = level >= 4 ? level / 4 * 4 : 0;
        for (int i = 0; i < level; i++) {
            if (i < grouped && i % 4 != 3) lerp_a(b[i], b[i + 1], t);
            else lerp_d(b[i], b[i + 1], t);
        }
    }
    memcpy(out, b[0], sizeof b[0]);
}

/* 0x38d00: each lightning head's bolt - a curve through the head and its points, cut into N
 * steps (head +0x7c), each step's point moved by a random amount in the box bolt_a..bolt_b,
 * drawn as a strip like a trail (2N + 4 vertices) */
void pfx_draw_lightning(const PfxPattern *p, const PfxCamera *cam, int reflected, const PfxDrawSink *s)
{
    static PfxVertex v[4 + 2 * 32];   /* 0x2a96c0 */
    if (!p->count) return;
    strip_blend(p, reflected, s);
    const float ax[3] = { cam->m430[0][1], cam->m430[1][1], cam->m430[2][1] };
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    if (!p->list) return;
    uint32_t f = frame_word(p->list);
    s->texture(s->ctx, 0, (int32_t)f < pfx_texture_count() ? (int)f : 0);
    for (const PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        if (e->trail_count > 0x1f || !e->trail_next) continue;
        int32_t steps;
        memcpy(&steps, &e->bolt_c, 4);
        if (2 * steps + 4 > 0x42) continue;
        float fsteps = (float)steps;
        float ustep = fsteps > 0.0f ? (float)(1.0 / (x87)fsteps) : 0.0f;
        uint32_t r = (uint32_t)ftol((x87)e->rgb[0] * 255.0);
        uint32_t g = (uint32_t)ftol((x87)e->rgb[1] * 255.0);
        uint32_t b = (uint32_t)ftol((x87)e->rgb[2] * 255.0);
        uint32_t a = (uint32_t)ftol((x87)e->alpha * (reflected ? 0.75 : 1.0) * 255.0);
        uint32_t colour = (a & 0xff) << 24 | (r & 0xff) << 16 | (g & 0xff) << 8 | (b & 0xff);
        /* the control points: the head, then up to trail_count points */
        float pts[33][4];
        if (local) {
            float o[4];
            for (int k = 0; k < 4; k++) {
                float a0 = e->pos[0] * lm[0][k], a1 = e->pos[1] * lm[1][k], a2 = e->pos[2] * lm[2][k];
                float sum = a0 + a1;
                sum = sum + a2;
                o[k] = sum + lm[3][k];
            }
            memcpy(pts[0], o, sizeof o);
        } else memcpy(pts[0], e->pos, sizeof pts[0]);
        int n = 1;
        const PfxParticle *pt = e->trail_next;
        for (int c = 1; c < e->trail_count + 1 && pt; c++, pt = pt->trail_next) {
            if (local) {
                for (int k = 0; k < 4; k++) {
                    float a0 = pt->pos[0] * lm[0][k], a1 = pt->pos[1] * lm[1][k], a2 = pt->pos[2] * lm[2][k];
                    float sum = a0 + a1;
                    sum = sum + a2;
                    pts[n][k] = sum + lm[3][k];
                }
            } else memcpy(pts[n], pt->pos, sizeof pts[n]);
            n++;
        }
        const float p0[3] = { pts[0][0], pts[0][1], pts[0][2] };
        float box[3] = { (float)((x87)e->bolt_b[0] - (x87)e->bolt_a[0]), (float)((x87)e->bolt_b[1] - (x87)e->bolt_a[1]),
                         (float)((x87)e->bolt_b[2] - (x87)e->bolt_a[2]) };
        /* the head pair: its side from the jittered curve point at 1 / N */
        float t = (float)(1.0 / (x87)fsteps), bp[4];
        curve_point((const float (*)[4])pts, n, t, bp);
        float rz = (float)(pfx_rand() * (x87)box[2]);
        float ry = (float)(pfx_rand() * (x87)box[1]);
        x87 sx = pfx_rand() * (x87)box[0] + (x87)bp[0];
        float jx = (float)(sx + (x87)e->bolt_a[0]);
        x87 jy = ((x87)bp[1] + (x87)ry) + (x87)e->bolt_a[1];
        x87 jz = (x87)(float)((x87)bp[2] + (x87)rz) + (x87)e->bolt_a[2];
        float d[3] = { (float)((x87)p0[0] - (x87)jx), (float)((x87)p0[1] - jy), (float)((x87)p0[2] - jz) };
        float sv[4];
        side(d, ax, e->size, sv);
        pair(&v[0], &v[1], p0, sv, colour, 0.0f);
        v[2] = v[0];
        v[3] = v[1];
        int count = 4;
        if (steps + 1 > 1) {
            count = 2 * steps + 4;
            float u = ustep, prev[3] = { p0[0], p0[1], p0[2] };
            int w = 4;
            for (int j = 1; j < steps + 1; j++) {
                t = (float)((x87)j / (x87)fsteps);
                curve_point((const float (*)[4])pts, n, t, bp);
                float qz = (float)(pfx_rand() * (x87)box[2]);
                float qy = (float)(pfx_rand() * (x87)box[1]);
                x87 qx = pfx_rand() * (x87)box[0] + (x87)bp[0];
                float J[3];
                J[0] = (float)(qx + (x87)e->bolt_a[0]);
                J[1] = (float)(((x87)bp[1] + (x87)qy) + (x87)e->bolt_a[1]);
                J[2] = (float)((x87)(float)((x87)bp[2] + (x87)qz) + (x87)e->bolt_a[2]);
                float dd[3] = { (float)((x87)prev[0] - (x87)J[0]), (float)((x87)prev[1] - (x87)J[1]),
                                (float)((x87)prev[2] - (x87)J[2]) };
                side(dd, ax, e->size, sv);
                pair(&v[w], &v[w + 1], J, sv, colour, u);
                w += 2;
                u = (float)((x87)ustep + (x87)u);
                for (int k = 0; k < 3; k++) prev[k] = J[k];
                pfx_stat_trail_draws++;
            }
        }
        if (count) s->prims(s->ctx, PFX_PRIM_TRIANGLE_STRIP, v, count);
    }
}

/* 0x38590: each trail head with its points as one strip - the head, then a pair of vertices
 * per point, u along the trail in steps of 1 / count */
void pfx_draw_trails(const PfxPattern *p, const PfxCamera *cam, int reflected, const PfxDrawSink *s)
{
    static PfxVertex v[4 + 2 * 32];   /* 0x2a96c0 */
    if (!p->count) return;
    strip_blend(p, reflected, s);
    const float ax[3] = { cam->m430[0][1], cam->m430[1][1], cam->m430[2][1] };
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    if (!p->list) return;
    /* one texture for the pattern: the first head's frame */
    uint32_t f = frame_word(p->list);
    s->texture(s->ctx, 0, (int32_t)f < pfx_texture_count() ? (int)f : 0);
    for (const PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        if (e->trail_count > 0x1f || !e->trail_next) continue;
        float p0[3], q[3];
        if (local) {
            transform(lm, e->pos, p0);
            transform(lm, e->trail_next->pos, q);
        } else {
            for (int k = 0; k < 3; k++) { p0[k] = e->pos[k]; q[k] = e->trail_next->pos[k]; }
        }
        float step = (float)(1.0 / (x87)e->trail_count);
        uint32_t r = (uint32_t)ftol((x87)e->rgb[0] * 255.0);
        uint32_t g = (uint32_t)ftol((x87)e->rgb[1] * 255.0);
        uint32_t b = (uint32_t)ftol((x87)e->rgb[2] * 255.0);
        uint32_t a = (uint32_t)ftol((x87)e->alpha * (reflected ? 0.75 : 1.0) * 255.0);
        uint32_t colour = (a & 0xff) << 24 | (r & 0xff) << 16 | (g & 0xff) << 8 | (b & 0xff);
        float d[3] = { (float)((x87)p0[0] - (x87)q[0]), (float)((x87)p0[1] - (x87)q[1]), (float)((x87)p0[2] - (x87)q[2]) };
        float sv[4];
        side(d, ax, e->size, sv);
        pair(&v[0], &v[1], p0, sv, colour, 0.0f);
        v[2] = v[0];
        v[3] = v[1];
        int n = 4;
        float u = step, prev[3] = { p0[0], p0[1], p0[2] };
        for (const PfxParticle *pt = e->trail_next; pt; pt = pt->trail_next) {
            float pp[3];
            if (local) transform(lm, pt->pos, pp);
            else { pp[0] = pt->pos[0]; pp[1] = pt->pos[1]; pp[2] = pt->pos[2]; }
            float dd[3] = { (float)((x87)prev[0] - (x87)pp[0]), (float)((x87)prev[1] - (x87)pp[1]),
                            (float)((x87)prev[2] - (x87)pp[2]) };
            side(dd, ax, e->size, sv);   /* the head's size along the whole trail */
            if (n + 2 <= (int)(sizeof v / sizeof v[0])) pair(&v[n], &v[n + 1], pp, sv, colour, u);
            n += 2;
            u = (float)((x87)step + (x87)u);
            for (int k = 0; k < 3; k++) prev[k] = pp[k];
            pfx_stat_trail_draws++;
        }
        pfx_stat_trail_draws++;
        if (n) s->prims(s->ctx, PFX_PRIM_TRIANGLE_STRIP, v, n);
    }
}

/* ---- billboards ---------------------------------------------------------------------------------- */

PfxRecord pfx_records[PFX_RECORDS];
int32_t pfx_record_count;

/* D3DXVec3TransformCoord (0xff13d): SSE ((x r0 + r3) + y r1) + z r2, then / w unless w is
 * within 1e-5 of 1 (x87, the unrounded reciprocal) */
static void transform_coord(const float m[4][4], const float *p, float out[3])
{
    float o[4];
    for (int c = 0; c < 4; c++) {
        float s = p[0] * m[0][c] + m[3][c];
        s = s + p[1] * m[1][c];
        o[c] = s + p[2] * m[2][c];
    }
    x87 d = (x87)o[3] - 1.0;
    if (!(d >= -9.999999747378752e-06 && d <= 9.999999747378752e-06)) {
        x87 inv = 1.0 / (x87)o[3];
        o[0] = (float)(inv * (x87)o[0]);
        o[1] = (float)(inv * (x87)o[1]);
        o[2] = (float)(inv * (x87)o[2]);
    }
    out[0] = o[0]; out[1] = o[1]; out[2] = o[2];
}

/* a particle's position for the billboard passes: through the pattern's matrix when emitter-local
 * (all four components), else as it is */
static void bb_pos(const PfxParticle *e, int local, const float lm[4][4], float out[4])
{
    if (!local) { memcpy(out, e->pos, sizeof e->pos); return; }
    for (int k = 0; k < 4; k++) {
        float a0 = e->pos[0] * lm[0][k], a1 = e->pos[1] * lm[1][k], a2 = e->pos[2] * lm[2][k];
        float sum = a0 + a1;
        sum = sum + a2;
        out[k] = sum + lm[3][k];
    }
}

void pfx_draw_collect(const PfxPattern *p, const PfxCamera *cam)
{
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    int blend = (pfx_u32(p->settings, 0x28) >> 11) & 1;   /* frames blend into the next */
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (const PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float pos[4];
        bb_pos(e, local, lm, pos);
        int n = pfx_record_count++;
        if (pfx_record_count == PFX_RECORDS || n >= PFX_RECORDS) return;   /* (the Xbox writes on past 0x1000) */
        PfxRecord *r = &pfx_records[n];
        r->rgba[0] = e->rgb[0]; r->rgba[1] = e->rgb[1]; r->rgba[2] = e->rgb[2]; r->rgba[3] = e->alpha;
        memcpy(r->pos, pos, sizeof pos);
        r->size = e->size;
        r->frame = e->frame;
        r->flip_u = e->flip_u ? 1.0f : -1.0f;
        r->zero_u = 0.0f;
        r->flip_v = e->flip_v ? 1.0f : -1.0f;
        r->zero_v = 0.0f;
        /* the depth key: view z x 12, at most 65535, truncated to 16 bits */
        float v[3];
        transform_coord(cam->view, pos, v);
        float d = (float)((x87)v[2] * 12.0);
        if (d > 65535.0f) d = 65535.0f;
        int32_t k = (d != d || d < -2147483648.0f || d >= 2147483648.0f) ? INT32_MIN : (int32_t)d;
        r->key = (uint16_t)k;
        if (blend) {
            x87 b = (x87)e->blend * 0.003921568859368563;
            r->rgba[3] = (float)((1.0 - b) * (x87)e->alpha);
            if (pfx_record_count == PFX_RECORDS) return;
            PfxRecord *r2 = &pfx_records[pfx_record_count++];
            *r2 = *r;
            r2->rgba[3] = (float)(b * (x87)e->alpha);
            r2->frame = e->frame_next;
        }
    }
}

/* two stable counting passes on the key's low and high bytes (through a second buffer) */
void pfx_draw_sort(void)
{
    static PfxRecord tmp[PFX_RECORDS];
    int n = pfx_record_count < PFX_RECORDS ? pfx_record_count : PFX_RECORDS;
    if (pfx_record_count == 0) return;
    for (int pass = 0; pass < 2; pass++) {
        PfxRecord *src = pass ? tmp : pfx_records, *dst = pass ? pfx_records : tmp;
        uint16_t pos[257] = { 0 };
        for (int i = 0; i < n; i++) pos[((src[i].key >> (8 * pass)) & 0xff) + 1]++;
        for (int b = 1; b < 256; b++) pos[b + 1] = (uint16_t)(pos[b + 1] + pos[b]);
        for (int i = 0; i < n; i++) dst[pos[(src[i].key >> (8 * pass)) & 0xff]++] = src[i];
    }
}

static void bb_emit(const PfxDrawSink *s, const float pos[4], float size, const float rgba[4], float fu, float fv)
{
    PfxBillboard b;
    memcpy(b.pos, pos, sizeof b.pos);
    b.size = size;
    memcpy(b.rgba, rgba, sizeof b.rgba);
    b.flip_u = fu;
    b.flip_v = fv;
    s->billboard(s->ctx, &b);
}

/* back to front (the last record first); the texture changes with the record's frame */
void pfx_draw_sorted(const PfxDrawSink *s)
{
    int n = pfx_record_count < PFX_RECORDS ? pfx_record_count : PFX_RECORDS;
    if (pfx_record_count < 1) return;
    int ntex = pfx_texture_count();
    PfxRecord *r = &pfx_records[n - 1];
    if (r->frame >= ntex) r->frame = 0;
    s->texture(s->ctx, 0, r->frame);
    int cur = r->frame;
    for (int i = n - 1; i >= 0; i--) {
        r = &pfx_records[i];
        if (r->frame != cur) {
            if (r->frame >= ntex) r->frame = 0;
            s->texture(s->ctx, 0, r->frame);
            cur = r->frame;
        }
        bb_emit(s, r->pos, r->size, r->rgba, r->flip_u, r->flip_v);
    }
    pfx_stat_trail_draws += pfx_record_count;
}

void pfx_draw_additive(const PfxPattern *p, int reflected, const PfxDrawSink *s)
{
    if (!p->count) return;
    strip_blend(p, reflected, s);
    int blend = (pfx_u32(p->settings, 0x28) >> 11) & 1;
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    const PfxParticle *e = p->list;
    if (!e) return;
    int ntex = pfx_texture_count();
    int cur = e->frame < ntex ? e->frame : 0;
    s->texture(s->ctx, 0, cur);
    for (; e; e = e->next) {
        PFX_AHEAD(e);
        float pos[4], rgba[4] = { e->rgb[0], e->rgb[1], e->rgb[2], e->alpha };
        bb_pos(e, local, lm, pos);
        x87 b = (x87)e->blend * 0.003921568859368563;
        if (blend) rgba[3] = (float)((1.0 - b) * (x87)rgba[3]);
        if (reflected) rgba[3] = (float)((x87)rgba[3] * 0.75);
        float fu = e->flip_u ? 1.0f : -1.0f, fv = e->flip_v ? 1.0f : -1.0f;
        if (e->frame != cur && e->frame < ntex) {
            s->texture(s->ctx, 0, e->frame);
            cur = e->frame;
        }
        bb_emit(s, pos, e->size, rgba, fu, fv);
        if (blend) {
            rgba[3] = (float)(b * (x87)e->alpha);
            if (reflected) rgba[3] = (float)((x87)rgba[3] * 0.75);
            if (e->frame_next != cur && e->frame_next < ntex) {
                s->texture(s->ctx, 0, e->frame_next);
                cur = e->frame_next;
            }
            bb_emit(s, pos, e->size, rgba, fu, fv);
            pfx_stat_trail_draws++;
        }
        pfx_stat_trail_draws++;
    }
}

/* ---- quads ---------------------------------------------------------------------------------------- */


/* 0x37860: each quad of the pattern (sized from the block's +0x68 / +0x6c, pivot +0x70 / +0x74),
 * turned by its angles (+0x50, degrees) - a rotation matrix per quad as the Xbox builds it */
void pfx_draw_quads(const PfxPattern *p, int reflected, const PfxDrawSink *s)
{
    if (!p->count) return;
    strip_blend(p, reflected, s);
    const uint8_t *b = p->emit;
    float pivot[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    pivot[0][3] = -pfx_f32(b, 0x70);
    pivot[1][3] = -pfx_f32(b, 0x74);
    float lm[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    if (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) {
        float m[4][4];
        local_matrix(p, m);
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) lm[r][c] = m[c][r];   /* 0xff344: transposed */
    }
    s->quad_space(s->ctx, (const float (*)[4])pivot, (const float (*)[4])lm);
    int blend = (pfx_u32(p->settings, 0x28) >> 11) & 1;
    const PfxParticle *e = p->list;
    if (!e) return;
    int ntex = pfx_texture_count();
    int cur = e->frame < ntex ? e->frame : 0;
    s->texture(s->ctx, 0, cur);
    float sx = pfx_f32(b, 0x6c), sy = pfx_f32(b, 0x68);
    for (; e; e = e->next) {
        PFX_AHEAD(e);
        if (!(e->size > 0.0f) && e->size == e->size) continue;
        PfxQuad q;
        memcpy(q.pos, e->pos, sizeof q.pos);
        q.half[0] = (float)((x87)sx * (x87)e->size * 0.5);
        q.half[1] = (float)((x87)sy * (x87)e->size * 0.5);
        q.rgba[0] = e->rgb[0]; q.rgba[1] = e->rgb[1]; q.rgba[2] = e->rgb[2]; q.rgba[3] = e->alpha;
        x87 bl = (x87)e->blend * 0.003921568859368563;
        if (blend) q.rgba[3] = (float)((1.0 - bl) * (x87)q.rgba[3]);
        if (reflected) q.rgba[3] = (float)((x87)q.rgba[3] * 0.75);
        q.flip_u = e->flip_u ? 1.0f : -1.0f;
        q.flip_v = e->flip_v ? 1.0f : -1.0f;
        float a = (float)((x87)e->rot[0] * (x87)K_DEG_DRAW);
        float bb = (float)((x87)e->rot[1] * (x87)K_DEG_DRAW);
        float c = (float)((x87)e->rot[2] * (x87)K_DEG_DRAW);
        float sa, ca, sb, cb, sc, cc;
        sin_cos(a, &sa, &ca);
        sin_cos(bb, &sb, &cb);
        sin_cos(c, &sc, &cc);
        x87 ccsb = (x87)cc * (x87)sb, scsb = (x87)sc * (x87)sb;
        float scsb_r = (float)scsb;
        memset(q.rot, 0, sizeof q.rot);
        q.rot[0][0] = (float)((x87)cc * (x87)cb);
        q.rot[1][0] = (float)((x87)sc * (x87)cb);
        q.rot[2][0] = -sb;
        q.rot[0][1] = (float)((x87)sa * ccsb - (x87)sc * (x87)ca);
        q.rot[1][1] = (float)(scsb * (x87)sa + (x87)cc * (x87)ca);
        q.rot[2][1] = (float)((x87)cb * (x87)sa);
        q.rot[0][2] = (float)(ccsb * (x87)ca + (x87)sc * (x87)sa);
        q.rot[1][2] = (float)((x87)scsb_r * (x87)ca - (x87)cc * (x87)sa);
        q.rot[2][2] = (float)((x87)cb * (x87)ca);
        q.rot[3][3] = 1.0f;
        if (e->frame != cur && e->frame < ntex) {
            s->texture(s->ctx, 0, e->frame);
            cur = e->frame;
        }
        s->quad(s->ctx, &q);
        if (blend) {
            q.rgba[3] = (float)(bl * (x87)e->alpha);
            if (reflected) q.rgba[3] = (float)((x87)q.rgba[3] * 0.75);
            if (e->frame_next != cur && e->frame_next < ntex) {
                s->texture(s->ctx, 0, e->frame_next);
                cur = e->frame_next;
            }
            s->quad(s->ctx, &q);
            pfx_stat_trail_draws++;
        }
        pfx_stat_trail_draws++;
    }
}

/* ---- the frame ------------------------------------------------------------------------------------ */

const PfxPattern *pfx_queue[PFX_QUEUE];
int32_t pfx_queue_count;
int pfx_draw_lowres = 1;

void pfx_draw_begin(void)
{
    if (!pfx_machine_valid()) return;
    pfx_queue_count = 0;
    pfx_record_count = 0;
}

/* M x S / M x R (0x2b770, 0x24030, 0x2b590, 0x2b680: D3DX-style scale and rotations, the
 * product through 0xff246) */
static void m_mul_into(float m[4][4], const float r[4][4])
{
    float o[4][4];
    pfx_mat_mul((const float (*)[4])m, r, o);   /* 0xff246 */
    memcpy(m, o, sizeof o);
}

static void m_scale(float m[4][4], float x, float y, float z)
{
    float s[4][4] = { { x, 0, 0, 0 }, { 0, y, 0, 0 }, { 0, 0, z, 0 }, { 0, 0, 0, 1 } };
    m_mul_into(m, (const float (*)[4])s);
}

static void m_rot(float m[4][4], int axis, float a)
{
    float s = (float)sin((x87)a), c = (float)cos((x87)a);
    float r[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    if (axis == 0) { r[1][1] = c; r[1][2] = s; r[2][1] = -s; r[2][2] = c; }
    else if (axis == 1) { r[0][0] = c; r[0][2] = -s; r[2][0] = s; r[2][2] = c; }
    else { r[0][0] = c; r[0][1] = s; r[1][0] = -s; r[1][1] = c; }
    m_mul_into(m, (const float (*)[4])r);
}

void pfx_draw_mesh_matrix(const PfxPattern *p, const PfxParticle *e, float out[4][4])
{
    float m[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    m_scale(m, e->size, e->size, e->size);
    for (int k = 0; k < 3; k++) m_rot(m, k, (float)((x87)K_DEG_DRAW * (x87)e->mesh_rot[k]));
    m[3][0] = e->pos[0];
    m[3][1] = e->pos[1];
    m[3][2] = e->pos[2];
    if (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) {
        float lm[4][4];
        local_matrix(p, lm);
        m_mul_into(m, (const float (*)[4])lm);
    }
    memcpy(out, m, sizeof m);
}

/* drawPattern (0x36e00): meshes go to the prop drawing at once (the model from the first
 * particle's prop number; the Xbox also skips them while its display list is nearly full),
 * everything else is queued for pfx_draw_end */
void pfx_draw_pattern(const PfxPattern *p, const PfxDrawSink *s)
{
    if (pfx_queue_count >= PFX_QUEUE) return;
    if ((pfx_u32(p->settings, 0x1c) & 0xf) != 2) {
        pfx_queue[pfx_queue_count++] = p;
        return;
    }
    if (!p->list) return;
    PfxMesh m;
    m.prop = p->list->prop;
    m.flag_6c = p->emit[0x6c] != 0;
    m.flag_6d = p->emit[0x6d] != 0;
    for (const PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        pfx_draw_mesh_matrix(p, e, m.matrix);
        m.rgba[0] = e->rgb[0]; m.rgba[1] = e->rgb[1]; m.rgba[2] = e->rgb[2]; m.rgba[3] = e->alpha;
        s->mesh(s->ctx, &m);
    }
}

void pfx_draw_system(const PfxSystem *sys, const PfxDrawSink *s)
{
    for (int k = 0; k < PFX_SLOTS; k++)
        if (sys->pattern[k] && sys->pattern[k]->emit) pfx_draw_pattern(sys->pattern[k], s);
}

static void rs(const PfxDrawSink *s, uint32_t r, uint32_t v) { s->render_state(s->ctx, r, v); }

void pfx_draw_end(const PfxCamera *cam, int reflected, const PfxDrawSink *s)
{
    if (!pfx_machine_valid()) return;
    s->pass(s->ctx, PFX_PASS_BEGIN);
    s->pass(s->ctx, PFX_PASS_QUADS);
    for (int i = 0; i < pfx_queue_count; i++)
        if ((pfx_u32(pfx_queue[i]->settings, 0x1c) & 0xf) == 4) pfx_draw_quads(pfx_queue[i], reflected, s);
    s->pass(s->ctx, PFX_PASS_BILLBOARDS);
    for (int i = 0; i < pfx_queue_count; i++)
        if (!(pfx_u32(pfx_queue[i]->settings, 0x1c) & 0xff)) pfx_draw_collect(pfx_queue[i], cam);
    pfx_draw_sort();
    if (pfx_draw_lowres && pfx_record_count > 0) {
        /* the normal billboards at a quarter of the size: alpha first, then colour */
        s->pass(s->ctx, PFX_PASS_OFFSCREEN);
        rs(s, PFX_RS_BLEND_OP, PFX_BLENDOP_ADD);
        rs(s, PFX_RS_DST_BLEND, PFX_BLEND_INV_SRC_ALPHA);
        rs(s, PFX_RS_SRC_BLEND, 0);
        rs(s, PFX_RS_COLOR_MASK, 0x1000000);
        pfx_draw_sorted(s);
        rs(s, PFX_RS_DST_BLEND, PFX_BLEND_INV_SRC_ALPHA);
        rs(s, PFX_RS_SRC_BLEND, 0x302);
        rs(s, PFX_RS_COLOR_MASK, 0x10101);
        pfx_draw_sorted(s);
        s->pass(s->ctx, PFX_PASS_COMPOSITE);
    } else {
        s->pass(s->ctx, PFX_PASS_SORTED);
        rs(s, PFX_RS_DST_BLEND, PFX_BLEND_INV_SRC_ALPHA);
        rs(s, PFX_RS_BLEND_OP, PFX_BLENDOP_ADD);
        pfx_draw_sorted(s);
    }
    s->pass(s->ctx, PFX_PASS_ADDITIVE);
    for (int i = 0; i < pfx_queue_count; i++) {
        uint32_t st = pfx_u32(pfx_queue[i]->settings, 0x1c);
        if (((st >> 4) & 0xf) && !(st & 0xf)) pfx_draw_additive(pfx_queue[i], reflected, s);
    }
    s->pass(s->ctx, PFX_PASS_STRIPS);
    for (int i = 0; i < pfx_queue_count; i++)
        if ((pfx_u32(pfx_queue[i]->settings, 0x1c) & 0xf) == 3) pfx_draw_lightning(pfx_queue[i], cam, reflected, s);
    s->pass(s->ctx, PFX_PASS_STRIPS);
    for (int i = 0; i < pfx_queue_count; i++)
        if ((pfx_u32(pfx_queue[i]->settings, 0x1c) & 0xf) == 1) pfx_draw_trails(pfx_queue[i], cam, reflected, s);
    /* the debug counters start again (the alive count stays) */
    pfx_spawned = 0;
    pfx_stat_trail_draws = 0;
}
