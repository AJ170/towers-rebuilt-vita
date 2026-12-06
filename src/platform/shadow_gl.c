/* Character shadows: the game's stencil shadow volumes (see shadow_gl.h). */
#include "shadow_gl.h"
#include "fog_gl.h"
#include "gl_api.h"

#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#ifndef GL_INCR_WRAP
#define GL_INCR_WRAP 0x8507
#define GL_DECR_WRAP 0x8508
#endif

static const char *VS =
    "uniform mat4 u_mvp;\n"
    "attribute vec3 a_pos;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "}\n";

static const char *FS =
    "uniform vec4 u_col;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = u_col;\n"
    "}\n";

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

int shadow_gl_init(ShadowGL *s)
{
    static const char *const attribs[] = { "a_pos", NULL };
    memset(s, 0, sizeof *s);
    s->program = gl_api_program_shared(VS, FS, attribs, "shadow volumes");   /* compiled once for the run (vitaGL / Vita3K) */
    if (!s->program) return -1;
    s->u_mvp = glGetUniformLocation(s->program, "u_mvp");
    s->u_col = glGetUniformLocation(s->program, "u_col");
    glGenBuffers(1, &s->vbo);
    glGenBuffers(1, &s->ibo);
    GLint bits = 0;
    glGetIntegerv(GL_STENCIL_BITS, &bits);
    s->stencil_bits = bits;
    return 0;
}

static int grow(void **p, int *cap, int need, size_t elem)
{
    if (need <= *cap) return 0;
    void *q = realloc(*p, (size_t)need * elem);
    if (!q) return -1;
    *p = q;
    *cap = need;
    return 0;
}

/* room for need elements, growing in larger steps (the buffers hold a whole frame's volumes) */
static int room(void **p, int *cap, int need, size_t elem)
{
    return need <= *cap ? 0 : grow(p, cap, need + need / 2, elem);
}

/* out = p (x, y, z) x M: a row vector by a row-major matrix = a column-major matrix by a point */
static inline void move(float *o, const float *p, const float *M)
{
    float x = p[0], y = p[1], z = p[2];
    for (int j = 0; j < 3; j++) o[j] = x * M[j] + y * M[4 + j] + z * M[8 + j] + M[12 + j];
}

/* 0x2FAC0: does triangle (p0, p1, p2) face away from the light */
static inline int away(const float *p0, const float *p1, const float *p2, const float L[3])
{
    float a[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
    float b[3] = { p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2] };
    float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    return n[0] * (p0[0] - L[0]) + n[1] * (p0[1] - L[1]) + n[2] * (p0[2] - L[2]) >= 0.0f;
}

#ifdef __ARM_NEON
/* four points (x, y, z, 1 each) as x, y, z vectors */
static inline float32x4x3_t points4(const float *a, const float *b, const float *c, const float *d)
{
    float32x4x2_t ab = vtrnq_f32(vld1q_f32(a), vld1q_f32(b)), cd = vtrnq_f32(vld1q_f32(c), vld1q_f32(d));
    float32x4x3_t r;
    r.val[0] = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
    r.val[1] = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
    r.val[2] = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
    return r;
}
#endif

/* the volumes collected so far into the stencil buffer (0x30360): front faces add one, back
   faces take one, where the depth test passes */
static void volumes_draw(ShadowGL *s)
{
    int ni = 0;
    for (int k = 0; k < s->slots; k++) {   /* the index lists moved up against each other */
        if (s->slot[k].ni && s->slot[k].i != ni)
            memmove(s->idx + ni, s->idx + s->slot[k].i, (size_t)s->slot[k].ni * sizeof *s->idx);
        ni += s->slot[k].ni;
    }
    s->slots = s->ntv = s->nlit = 0;
    s->ni = ni;
    s->triangles = ni / 3;
    if (!ni) { s->nv = 0; return; }
    glUseProgram(s->program);
    glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, s->vp);
    glUniform4f(s->u_col, 0, 0, 0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->nv * 3 * sizeof(float)), s->verts, GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->ni * 2), s->idx, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (const void *)0);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    /* colour untouched also where the colour mask is not honoured: blend (0, 1) */
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_ONE);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_EQUAL, 0, 0x80);       /* (not on what is spared: shadow_gl_spare) */
    glStencilMask(0x7f);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INCR_WRAP);
    glDrawElements(GL_TRIANGLES, s->ni, GL_UNSIGNED_SHORT, (const void *)0);
    glFrontFace(GL_CW);
    glStencilOp(GL_KEEP, GL_KEEP, GL_DECR_WRAP);
    glDrawElements(GL_TRIANGLES, s->ni, GL_UNSIGNED_SHORT, (const void *)0);
    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    s->nv = s->ni = 0;
}

int shadow_gl_reserve(ShadowGL *s, const XbModel *m, const float vp[16])
{
    memcpy(s->vp, vp, sizeof s->vp);
    int nv = m->shadow_nv, nt = m->shadow_nt, ne = m->shadow_ne;
    if (!nv || s->nv + 2 * nv > 65535) return -1;               /* (16-bit indices: over 80 characters) */
    if (room((void **)&s->slot, &s->cap_slot, s->slots + 1, sizeof *s->slot) ||
        room((void **)&s->tv, &s->cap_v, s->ntv + nv, 4 * sizeof(float)) ||
        room((void **)&s->lit, &s->cap_t, s->nlit + nt, 1) ||
        room((void **)&s->verts, &s->cap_verts, s->nv + 2 * nv, 3 * sizeof(float)) ||
        room((void **)&s->idx, &s->cap_idx, s->ni + 3 * nt + 6 * ne, sizeof *s->idx)) return -1;
    struct ShadowSlot *S = &s->slot[s->slots];
    S->v = s->nv; S->tv = s->ntv; S->lit = s->nlit; S->i = s->ni; S->ni = 0;
    s->nv += 2 * nv;
    s->ntv += nv;
    s->nlit += nt;
    s->ni += 3 * nt + 6 * ne;
    return s->slots++;
}

void shadow_gl_volume(ShadowGL *s, const XbModel *m, const float (*skin)[16], int bones,
                      const float model[16], const float L[3], const float vp[16])
{
    s->triangles = 0;
    int k = skin ? shadow_gl_reserve(s, m, vp) : -1;
    if (k < 0) return;
    shadow_gl_build(s, k, m, skin, bones, model, L);
    s->triangles = s->slot[k].ni / 3;
}

void shadow_gl_build(ShadowGL *s, int slot, const XbModel *m, const float (*skin)[16], int bones,
                     const float model[16], const float light[3])
{
    /* the light stands `light` from the character in the world (0x2def0): into its own space, turned as it is turned */
    float L[3];
    for (int k = 0; k < 3; k++) {
        const float *c = model + 4 * k;
        float n = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        L[k] = n > 0 ? (light[0] * c[0] + light[1] * c[1] + light[2] * c[2]) / n : light[k];
    }
    struct ShadowSlot *S = &s->slot[slot];
    int nv = m->shadow_nv, nt = m->shadow_nt, ne = m->shadow_ne;
    float *tv = s->tv + 4 * (size_t)S->tv;
    unsigned char *lit = s->lit + S->lit;
    /* 0x2FA10: the vertices moved by their bones (row vectors), and 0x2FD30: pushed away from the
       light onto z = -1; both into the world by the character's matrix: the moved ones first, then
       the pushed ones */
    float *moved = s->verts + 3 * (size_t)S->v, *pushed = moved + 3 * (size_t)nv;
    for (int i = 0; i < nv; i++) {
        const uint8_t *v = m->shadow_verts + 16 * i;
        float q[3] = { rdf(v), rdf(v + 4), rdf(v + 8) }, *o = tv + 4 * i, x[3];
        int b = (int)rd32(v + 12);
        if (b < bones) move(o, q, skin[b]); else memcpy(o, q, sizeof q);
        o[3] = 1.0f;
        float d = o[2] - L[2], f = d != 0 ? (-1.0f - o[2]) / d : 0.0f;
        for (int k = 0; k < 3; k++) x[k] = o[k] + (o[k] - L[k]) * f;
        move(moved + 3 * i, o, model);
        move(pushed + 3 * i, x, model);
    }
    /* which triangles face away from the light */
    int t = 0;
#ifdef __ARM_NEON
    const float32x4_t lx = vdupq_n_f32(L[0]), ly = vdupq_n_f32(L[1]), lz = vdupq_n_f32(L[2]), zero = vdupq_n_f32(0.0f);
    for (; t + 4 <= nt; t += 4) {   /* (four at a time, the sums of away()) */
        const uint8_t *q = m->shadow_tris + 6 * t;
        #define P(k) (tv + 4 * rd16(q + 2 * (k)))
        float32x4x3_t p0 = points4(P(0), P(3), P(6), P(9)), p1 = points4(P(1), P(4), P(7), P(10)), p2 = points4(P(2), P(5), P(8), P(11));
        #undef P
        float32x4_t ax = vsubq_f32(p1.val[0], p0.val[0]), ay = vsubq_f32(p1.val[1], p0.val[1]), az = vsubq_f32(p1.val[2], p0.val[2]);
        float32x4_t bx = vsubq_f32(p2.val[0], p1.val[0]), by = vsubq_f32(p2.val[1], p1.val[1]), bz = vsubq_f32(p2.val[2], p1.val[2]);
        float32x4_t nx = vmlsq_f32(vmulq_f32(ay, bz), az, by), ny = vmlsq_f32(vmulq_f32(az, bx), ax, bz), nz = vmlsq_f32(vmulq_f32(ax, by), ay, bx);
        float32x4_t d = vmulq_f32(nx, vsubq_f32(p0.val[0], lx));
        d = vmlaq_f32(d, ny, vsubq_f32(p0.val[1], ly));
        d = vmlaq_f32(d, nz, vsubq_f32(p0.val[2], lz));
        uint32x4_t r = vshrq_n_u32(vcgeq_f32(d, zero), 31);
        lit[t] = (unsigned char)vgetq_lane_u32(r, 0);
        lit[t + 1] = (unsigned char)vgetq_lane_u32(r, 1);
        lit[t + 2] = (unsigned char)vgetq_lane_u32(r, 2);
        lit[t + 3] = (unsigned char)vgetq_lane_u32(r, 3);
    }
#endif
    for (; t < nt; t++) {
        const uint8_t *q = m->shadow_tris + 6 * t;
        lit[t] = (unsigned char)away(tv + 4 * rd16(q), tv + 4 * rd16(q + 2), tv + 4 * rd16(q + 4), L);
    }
    /* caps (0x2FE40: the triangles facing away pushed out, the others as they are) and silhouette
       quads (0x2FCA0 / 0x2FED0) */
    unsigned N = (unsigned)S->v, F = N + (unsigned)nv;        /* the first moved / pushed vertex */
    uint16_t *o = s->idx + S->i, *o0 = o;
    for (t = 0; t < nt; t++, o += 3) {
        const uint8_t *q = m->shadow_tris + 6 * t;
        unsigned base = lit[t] ? F : N;
        o[0] = (uint16_t)(base + rd16(q)); o[1] = (uint16_t)(base + rd16(q + 2)); o[2] = (uint16_t)(base + rd16(q + 4));
    }
    for (int e = 0; e < ne; e++) {
        const uint8_t *q = m->shadow_edges + 8 * e;
        int l0 = lit[rd16(q)], l1 = lit[rd16(q + 2)];
        if (l0 == l1) continue;
        unsigned A = l0 ? rd16(q + 4) : rd16(q + 6), B = l0 ? rd16(q + 6) : rd16(q + 4);
        o[0] = (uint16_t)(N + A); o[1] = (uint16_t)(N + B); o[2] = (uint16_t)(F + B);
        o[3] = (uint16_t)(N + A); o[4] = (uint16_t)(F + B); o[5] = (uint16_t)(F + A);
        o += 6;
    }
    S->ni = (int)(o - o0);
}

static int wipe;                   /* shadow_gl_wipe_above */

void shadow_gl_spare(int on)
{
    if (!on) { glDisable(GL_STENCIL_TEST); return; }
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0x80);
    glStencilFunc(GL_ALWAYS, 0x80, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
}

void shadow_gl_begin(ShadowGL *s)
{
    s->nv = s->ni = s->slots = s->ntv = s->nlit = 0;
    glClearStencil(0);
    glStencilMask(0xff);
    glClear(GL_STENCIL_BUFFER_BIT);
}

void shadow_gl_darken(ShadowGL *s, float keep)
{
    static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const float quad[18] = { -1, -1, 0, 1, -1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1, 1, 0 };
    volumes_draw(s);
    glUseProgram(s->program);
    glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, ident);
    /* the fog in front of a shadowed place keeps its light (0x30000, fog on: the fog's share is taken out, the rest
       darkened, the share put back; here in one pass). The picture's alpha says how much the fog leaves (fog_gl.h) */
    int fog = fog_gl.on && fog_gl_enabled && fog_gl.density > 0;
    float f = fog ? 1.0f - keep : 0.0f;
    glUniform4f(s->u_col, fog_gl.col[0] * f, fog_gl.col[1] * f, fog_gl.col[2] * f, keep);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (const void *)0);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_NOTEQUAL, 0, 0x7f);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glEnable(GL_BLEND);
    glBlendFunc(fog ? GL_ONE_MINUS_DST_ALPHA : GL_ZERO, GL_SRC_ALPHA);      /* colour x keep */
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void shadow_gl_wipe_above(ShadowGL *s, const float vp[16], const float c[3], float h)
{
    static const float none[3] = { 0, 0, 0 };
    wipe = 1;
    glDepthFunc(GL_GREATER);
    shadow_gl_ground(s, vp, c, h, none);
    glDepthFunc(GL_LESS);
    wipe = 0;
}

void shadow_gl_ground(ShadowGL *s, const float vp[16], const float c[3], float h, const float rgb[3])
{
    float q[18] = { c[0] - h, c[1] - h, c[2], c[0] + h, c[1] - h, c[2], c[0] - h, c[1] + h, c[2],
                    c[0] - h, c[1] + h, c[2], c[0] + h, c[1] - h, c[2], c[0] + h, c[1] + h, c[2] };
    glUseProgram(s->program);
    glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, vp);
    glUniform4f(s->u_col, rgb[0], rgb[1], rgb[2], wipe ? 0.0f : 1.0f);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (const void *)0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void shadow_gl_free(ShadowGL *s)
{
    if (s->vbo) glDeleteBuffers(1, &s->vbo);
    if (s->ibo) glDeleteBuffers(1, &s->ibo);
    /* (the program is shared for the run: gl_api_free_shared) */
    free(s->tv); free(s->lit); free(s->verts); free(s->idx); free(s->slot);
    memset(s, 0, sizeof *s);
}
