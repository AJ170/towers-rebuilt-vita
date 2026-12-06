/* The game's own particle drawing on the GPU: see pfxdraw_gl.h. */
#include "pfxdraw_gl.h"
#include "fx/pfx.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "light_gl.h"
#include "platform.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* All pictures on one sheet (the fires' many small ones, 32 x 32: one draw instead of one for nearly every particle): each with
   one texel round it as its repeat would give, so it is filtered as alone. Not those with smaller levels or the strips', whose
   texture runs on. */
#define SHEET (-2)                  /* PfxDrawCmd.tex */
#define SHEET_W 512
/* and how much of each there is to see: the corners (in the picture, -1 to 1, down) of the eight-sided outline round it, where it
   is blended over and where it is added. A third to nine tenths of them is empty, and the GPU pays for that too (the Vita: half a
   millisecond for each time they cover the screen, up to 30 times in 00ISUL1). Nothing else changes. */
typedef struct PfxCell { float u, v, w, h; struct { int n; float p[8][2]; } out[2]; } PfxCell;      /* (w = 0: not on it) */

typedef struct PfxDrawCmd { int first, count, tex, dst, op, mask; } PfxDrawCmd;

static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "uniform mat4 u_vp;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_vp * vec4(a_pos, 1.0);\n"
    "  v_col = a_col;\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = texture2D(u_tex, v_uv) * v_col;\n"
    "}\n";

/* ---- collecting ------------------------------------------------------------------------- */

static PfxDrawGL *cur;   /* the sink's context while a frame is collected */

static void cmd_open(PfxDrawGL *g, int tex)
{
    PfxDrawCmd *c = g->ncmd ? &g->cmd[g->ncmd - 1] : NULL;
    if (c && c->tex == tex && c->dst == g->dst && c->op == g->op && c->mask == g->mask &&
        c->first + c->count == g->ni) return;
    if (g->ncmd == g->cap_cmd) {
        int n = g->cap_cmd ? g->cap_cmd * 2 : 64;
        PfxDrawCmd *m = realloc(g->cmd, sizeof *m * (size_t)n);
        if (!m) return;
        g->cmd = m; g->cap_cmd = n;
    }
    c = &g->cmd[g->ncmd++];
    c->first = g->ni; c->count = 0;
    c->tex = tex; c->dst = g->dst; c->op = g->op; c->mask = g->mask;
}

/* a vertex: 24 bytes; the colour in bytes as the Xbox's oD0 saturates */
typedef struct PfxDrawVert { float pos[3]; uint8_t col[4]; float uv[2]; } PfxDrawVert;

static void colour8(const float c[4], uint8_t o[4])
{
    for (int k = 0; k < 4; k++) o[k] = c[k] > 0.0f ? c[k] < 1.0f ? (uint8_t)(c[k] * 255.0f + 0.5f) : 255 : 0;
}

/* room for n vertices and ni indices (16 bits: no more than 65536 vertices a frame); the first one's number or -1 */
static int room(PfxDrawGL *g, int tex, int n, int ni)
{
    if (g->nv + n > 65536) return -1;
    if (g->nv + n > g->cap_v) {
        int c = g->cap_v ? g->cap_v * 2 : 4096;
        PfxDrawVert *m = realloc(g->v, sizeof *m * (size_t)c);
        if (!m) return -1;
        g->v = m; g->cap_v = c;
    }
    if (g->ni + ni > g->cap_i) {
        int c = g->cap_i ? g->cap_i * 2 : 8192;
        uint16_t *m = realloc(g->idx, sizeof *m * (size_t)c);
        if (!m) return -1;
        g->idx = m; g->cap_i = c;
    }
    cmd_open(g, tex);
    int at = g->nv;
    g->nv += n;
    return at;
}
static void tri(PfxDrawGL *g, int a, int b, int c)
{
    g->idx[g->ni] = (uint16_t)a; g->idx[g->ni + 1] = (uint16_t)b; g->idx[g->ni + 2] = (uint16_t)c;
    g->ni += 3;
    if (g->ncmd) g->cmd[g->ncmd - 1].count += 3;
}

/* the picture's sides and the eye's plane, from the view-projection (column-major) */
static void planes(PfxDrawGL *g, const float *m)
{
    for (int i = 0; i < 5; i++) {
        float *q = g->plane[i], l = 0;
        int row = i >> 1;
        for (int k = 0; k < 4; k++) q[k] = m[4 * k + 3] + (i & 1 ? -m[4 * k + row] : m[4 * k + row]);
        for (int k = 0; k < 3; k++) l += q[k] * q[k];
        l = l > 0 ? 1.0f / sqrtf(l) : 0.0f;
        for (int k = 0; k < 4; k++) q[k] *= l;
    }
}
static int out_of_sight(const PfxDrawGL *g, const float p[3], float r)
{
    for (int i = 0; i < 5; i++) if (g->plane[i][0] * p[0] + g->plane[i][1] * p[1] + g->plane[i][2] * p[2] + g->plane[i][3] < -r) return 1;
    return 0;
}

/* the static quad (Xbox 0x18d510): corners and uv, drawn as a quad list -> two triangles */
static const float QC[4][2] = { {-1, 1}, {-1, -1}, {1, -1}, {1, 1} };
static const float QT[4][2] = { {0, 0}, {0, 1}, {1, 1}, {1, 0} };

/* a square on the sheet: its middle, the way to its right side and to its top, cut to its picture's outline */
static void square_cut(PfxDrawGL *g, const PfxCell *s, const float m[3], const float ex[3], const float ey[3], const uint8_t col[4], float fu, float fv)
{
    const int add = g->dst == PFX_BLEND_ONE, n = s->out[add].n;
    if (n < 3) return;
    int at = room(g, SHEET, n, 3 * (n - 2));
    if (at < 0) return;
    const float sx = fu < 0 ? -1.0f : 1.0f, sy = fv < 0 ? 1.0f : -1.0f;         /* (a flip: the other side) */
    const float hw = s->w * 0.5f, hh = s->h * 0.5f, cu = s->u + hw, cv = s->v + hh;
    PfxDrawVert *o = (PfxDrawVert *)g->v + at;
#ifdef __ARM_NEON
    const float32x4_t vm = { m[0], m[1], m[2], 0 }, vx = { ex[0] * sx, ex[1] * sx, ex[2] * sx, 0 }, vy = { ey[0] * sy, ey[1] * sy, ey[2] * sy, 0 };
#endif
    for (int i = 0; i < n; i++, o++) {
        const float x = s->out[add].p[i][0], y = s->out[add].p[i][1];
#ifdef __ARM_NEON
        vst1q_f32(o->pos, vmlaq_n_f32(vmlaq_n_f32(vm, vx, x), vy, y));          /* (the fourth is the colour's place, filled next) */
#else
        for (int k = 0; k < 3; k++) o->pos[k] = m[k] + ex[k] * (sx * x) + ey[k] * (sy * y);
#endif
        memcpy(o->col, col, 4);
        o->uv[0] = cu + hw * x;
        o->uv[1] = cv + hh * y;
    }
    uint16_t *q = g->idx + g->ni;
    for (int i = 2; i < n; i++, q += 3) { q[0] = (uint16_t)at; q[1] = (uint16_t)(at + i - 1); q[2] = (uint16_t)(at + i); }
    g->ni += 3 * (n - 2);
    if (g->ncmd) g->cmd[g->ncmd - 1].count += 3 * (n - 2);
}
static const PfxCell *cell_now(const PfxDrawGL *g)
{
    return g->cell && g->cur_tex >= 0 && g->cur_tex < g->ntex && g->cell[g->cur_tex].w > 0 ? &g->cell[g->cur_tex] : NULL;
}

/* a square of four corners in the list */
static void square(PfxDrawGL *g, const float p[4][3], const uint8_t col[4], float fu, float fv)
{
    const PfxCell *s = cell_now(g);
    if (s) {
        float m[3], ex[3], ey[3];
        for (int k = 0; k < 3; k++) { m[k] = 0.5f * (p[0][k] + p[2][k]); ex[k] = 0.5f * (p[3][k] - p[0][k]); ey[k] = 0.5f * (p[0][k] - p[1][k]); }
        square_cut(g, s, m, ex, ey, col, fu, fv);
        return;
    }
    int at = room(g, g->cur_tex, 4, 6);
    if (at < 0) return;
    PfxDrawVert *o = (PfxDrawVert *)g->v + at;
    for (int c = 0; c < 4; c++) {
        memcpy(o[c].pos, p[c], sizeof o[c].pos);
        memcpy(o[c].col, col, 4);
        o[c].uv[0] = QT[c][0] * fu; o[c].uv[1] = QT[c][1] * fv;
    }
    tri(g, at, at + 1, at + 2);
    tri(g, at, at + 2, at + 3);
}

static void sk_blend(void *ctx, uint32_t dst, uint32_t op)
{
    PfxDrawGL *g = ctx;
    g->dst = (int)dst; g->op = (int)op;
}

static void sk_texture(void *ctx, int stage, int tex)
{
    PfxDrawGL *g = ctx;
    if (stage == 0) g->cur_tex = tex;
}

static void sk_render_state(void *ctx, uint32_t rs, uint32_t value)
{
    PfxDrawGL *g = ctx;
    if (rs == PFX_RS_COLOR_MASK) g->mask = (int)value;
    else if (rs == PFX_RS_DST_BLEND) g->dst = (int)value;
    else if (rs == PFX_RS_BLEND_OP) g->op = (int)value;
    /* the source factor stays SRC_ALPHA except in the 256 x 256 pass, which is off */
}

static void sk_pass(void *ctx, int pass)
{
    PfxDrawGL *g = ctx;
    if (pass == PFX_PASS_BEGIN) {   /* the preset (0xe1de0) */
        g->dst = PFX_BLEND_INV_SRC_ALPHA; g->op = PFX_BLENDOP_ADD; g->mask = 0x01010101;
    }
}

static void sk_prims(void *ctx, int prim, const PfxVertex *v, int n)
{
    PfxDrawGL *g = ctx;
    if (prim != PFX_PRIM_TRIANGLE_STRIP || n < 3) return;
    int at = room(g, g->cur_tex, n, 3 * (n - 2));
    if (at < 0) return;
    PfxDrawVert *o = (PfxDrawVert *)g->v + at;
    for (int i = 0; i < n; i++) {
        const PfxVertex *q = &v[i];
        memcpy(o[i].pos, q->pos, sizeof o[i].pos);
        o[i].col[0] = (uint8_t)(q->colour >> 16); o[i].col[1] = (uint8_t)(q->colour >> 8);
        o[i].col[2] = (uint8_t)q->colour; o[i].col[3] = (uint8_t)(q->colour >> 24);
        o[i].uv[0] = q->u; o[i].uv[1] = q->v;
    }
    for (int i = 0; i + 2 < n; i++) tri(g, at + i + (i & 1), at + i + !(i & 1), at + i + 2);
    g->strip_verts += n;
}

static void sk_billboard(void *ctx, const PfxBillboard *b)
{
    PfxDrawGL *g = ctx;
    uint8_t col[4];
    colour8(b->rgba, col);
    if (!col[3] || out_of_sight(g, b->pos, fabsf(b->size) * 1.4143f)) { g->unseen++; return; }       /* (nothing to see) */
    const PfxCell *s = cell_now(g);
    g->billboards++;
    if (s) {
        float ex[3], ey[3];
        for (int k = 0; k < 3; k++) { ex[k] = g->right[k] * b->size; ey[k] = g->up[k] * b->size; }
        square_cut(g, s, b->pos, ex, ey, col, b->flip_u, b->flip_v);
        return;
    }
    float p[4][3];
    for (int k = 0; k < 3; k++) {
        float r = g->right[k] * b->size, u = g->up[k] * b->size;
        p[0][k] = b->pos[k] - r + u; p[1][k] = b->pos[k] - r - u;
        p[2][k] = b->pos[k] + r - u; p[3][k] = b->pos[k] + r + u;
    }
    square(g, (const float (*)[3])p, col, b->flip_u, b->flip_v);
}

static void sk_quad_space(void *ctx, const float pivot[4][4], const float local[4][4])
{
    PfxDrawGL *g = ctx;
    memcpy(g->pivot, pivot, sizeof g->pivot);
    memcpy(g->local, local, sizeof g->local);
}

static float dph(const float v[3], const float r[4]) { return v[0] * r[0] + v[1] * r[1] + v[2] * r[2] + r[3]; }

static void sk_quad(void *ctx, const PfxQuad *q)
{
    PfxDrawGL *g = ctx;
    uint8_t col[4];
    colour8(q->rgba, col);
    if (!col[3]) { g->unseen++; return; }
    /* vertex shader 0x35: R11 = corner x half; R2 = pivot; R3 = rotation; R4 = R3 + pos; R5 = the pattern's matrix (rows as uploaded,
       DPH) - all in all the middle and the ways to the right side and to the top */
    float at[3][3];
    for (int c = 0; c < 3; c++) {
        float r11[3] = { c == 1 ? q->half[0] : 0, c == 2 ? q->half[1] : 0, 0 }, r2[3], r4[3];
        for (int k = 0; k < 3; k++) r2[k] = dph(r11, g->pivot[k]);
        for (int k = 0; k < 3; k++) r4[k] = dph(r2, q->rot[k]) + q->pos[k];
        for (int k = 0; k < 3; k++) at[c][k] = dph(r4, g->local[k]);
    }
    float *mid = at[0], *ex = at[1], *ey = at[2], r = 0;
    for (int k = 0; k < 3; k++) { ex[k] -= mid[k]; ey[k] -= mid[k]; r += ex[k] * ex[k] + ey[k] * ey[k] + 2.0f * fabsf(ex[k] * ey[k]); }
    if (out_of_sight(g, mid, sqrtf(r) * 1.01f)) { g->unseen++; return; }
    const PfxCell *s = cell_now(g);
    if (s) square_cut(g, s, mid, ex, ey, col, q->flip_u, q->flip_v);
    else {
        float p[4][3];
        for (int c = 0; c < 4; c++) for (int k = 0; k < 3; k++) p[c][k] = mid[k] + QC[c][0] * ex[k] + QC[c][1] * ey[k];
        square(g, (const float (*)[3])p, col, q->flip_u, q->flip_v);
    }
    g->quads++;
}

static void sk_mesh(void *ctx, const PfxMesh *m)
{
    PfxDrawGL *g = ctx;
    g->meshes++;
    if (!g->mesh_draw) return;
    /* the matrix: row vectors with the position as row 3 = the same floats column-major */
    float model[16], c[4];
    memcpy(model, m->matrix, sizeof model);
    for (int k = 0; k < 4; k++) c[k] = m->rgba[k] < 0 ? 0 : m->rgba[k] > 1 ? 1 : m->rgba[k];
    if (g->nmesh == g->cap_mesh) {
        int n = g->cap_mesh ? g->cap_mesh * 2 : 32;
        struct PfxDrawMesh *a = realloc(g->mesh, sizeof *a * (size_t)n);
        if (!a) return;
        g->mesh = a; g->cap_mesh = n;
    }
    struct PfxDrawMesh *o = &g->mesh[g->nmesh++];
    o->prop = m->prop;
    memcpy(o->model, model, sizeof model);
    memcpy(o->rgba, c, sizeof c);
}

/* ---- set-up and drawing ------------------------------------------------------------------ */

/* the square cut by the eight sides that hold every texel that shows (each reaches one texel round itself) */
static void outline(PfxCell *c, int add, const uint8_t *px, int w, int h)
{
    static const int D[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 } };
    int edge[8];
    for (int k = 0; k < 8; k++) edge[k] = -100000;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *t = px + 4 * (y * w + x);
            if (!t[3] || (add && !t[0] && !t[1] && !t[2])) continue;
            for (int k = 0; k < 8; k++) {            /* (in half texels from the middle) */
                int d = D[k][0] * (2 * x + 1 - w) + D[k][1] * (2 * y + 1 - h) + 2 * (abs(D[k][0]) + abs(D[k][1]));
                if (d > edge[k]) edge[k] = d;
            }
        }
    float a[16][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } }, b[16][2];
    int n = edge[0] > -100000 ? 4 : 0;
    for (int k = 0; k < 8 && n; k++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const float *p = a[i], *q = a[(i + 1) % n];
            float dp = (float)edge[k] - ((float)(D[k][0] * w) * p[0] + (float)(D[k][1] * h) * p[1]);
            float dq = (float)edge[k] - ((float)(D[k][0] * w) * q[0] + (float)(D[k][1] * h) * q[1]);
            if (dp >= 0) { b[m][0] = p[0]; b[m++][1] = p[1]; }
            if ((dp > 0 && dq < 0) || (dp < 0 && dq > 0)) {
                float t = dp / (dp - dq);
                b[m][0] = p[0] + (q[0] - p[0]) * t; b[m++][1] = p[1] + (q[1] - p[1]) * t;
            }
        }
        n = m;
        memcpy(a, b, sizeof a);
    }
    c->out[add].n = n < 8 ? n : 8;
    memcpy(c->out[add].p, a, sizeof c->out[add].p);
}

static void sheet_make(PfxDrawGL *g, const XbTexture *const *of)
{
    int x = 0, y = 0, row = 0;
    PfxCell *c = g->cell = calloc((size_t)g->ntex, sizeof *c);
    if (!c) return;
    for (int i = 0; i < g->ntex; i++) {             /* where each goes (texels) */
        const XbTexture *t = of[i];
        if (!t || t->mips > 1 || t->w > 128 || t->h > 128) continue;
        if (x + t->w + 2 > SHEET_W) { x = 0; y += row; row = 0; }
        if (y + t->h + 2 > 1024) break;
        c[i].u = (float)(x + 1); c[i].v = (float)(y + 1); c[i].w = (float)t->w; c[i].h = (float)t->h;
        x += t->w + 2;
        if (t->h + 2 > row) row = t->h + 2;
    }
    int h = 64;
    while (h < y + row) h *= 2;
    uint8_t *px = calloc((size_t)SHEET_W * (size_t)h, 4), *one = malloc(128 * 128 * 4);
    if (y + row && px && one) {
        for (int i = 0; i < g->ntex; i++) {
            if (!(c[i].w > 0)) continue;
            int w = of[i]->w, hh = of[i]->h;
            if (xbtex_decode_rgba(of[i], 0, one) != 0) { c[i].w = 0; continue; }
            outline(&c[i], 0, one, w, hh);
            outline(&c[i], 1, one, w, hh);
            for (int b = -1; b <= hh; b++)
                for (int a = -1; a <= w; a++)
                    memcpy(px + 4 * ((size_t)((int)c[i].v + b) * SHEET_W + (size_t)((int)c[i].u + a)), one + 4 * ((b + hh) % hh * w + (a + w) % w), 4);
            c[i].u /= SHEET_W; c[i].w /= SHEET_W; c[i].v /= (float)h; c[i].h /= (float)h;
        }
        glGenTextures(1, &g->sheet);
        glBindTexture(GL_TEXTURE_2D, g->sheet);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SHEET_W, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    if (!g->sheet) { free(g->cell); g->cell = NULL; }
    free(px);
    free(one);
}

int pfxdraw_gl_init(PfxDrawGL *g, const XbTexture *frame_tex, const uint32_t *frame_id, int frame_count)
{
    PfxDrawGL keep = *g;
    memset(g, 0, sizeof *g);
    g->asset = keep.asset;
    g->mesh_props = keep.mesh_props; g->mesh_gl = keep.mesh_gl;
    g->mesh_draw = keep.mesh_draw; g->mesh_free = keep.mesh_free;
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", NULL };
    g->program = gl_api_program_shared(VS, FS, attribs, "particles (game)");   /* compiled once for the run (vitaGL / Vita3K) */
    if (!g->program) return -1;
    g->u_vp = glGetUniformLocation(g->program, "u_vp");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    glGenBuffers(1, &g->vbo);
    glGenBuffers(1, &g->ibo);
    /* 16 x 16, not 1 x 1: vitaGL's pool is damaged by textures with a side under 16 (gfx_gl.c) */
    static uint8_t white[16 * 16 * 4];
    memset(white, 255, sizeof white);
    glGenTextures(1, &g->white);
    glBindTexture(GL_TEXTURE_2D, g->white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    /* the game's texture block: texture i stands for frame pfx_texture_frame(i) */
    g->ntex = pfx_texture_count();
    const XbTexture **of = g->ntex > 0 ? calloc((size_t)g->ntex, sizeof *of) : NULL;
    if (of) g->tex = calloc((size_t)g->ntex, sizeof *g->tex);
    for (int i = 0; g->tex && i < g->ntex; i++) {
        uint32_t f = pfx_texture_frame(i);
        for (int j = 0; frame_id && j < frame_count; j++) {
            if (frame_id[j] != f) continue;
            g->tex[i] = gfx_gl_texture_xbox(&frame_tex[j], NULL);
            if (g->tex[i]) {
                of[i] = &frame_tex[j];
                glBindTexture(GL_TEXTURE_2D, g->tex[i]);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   /* flips: uv x -1 */
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            }
            break;
        }
    }
    if (g->tex) sheet_make(g, of);
    free(of);
    glBindTexture(GL_TEXTURE_2D, 0);
    return 0;
}

void pfxdraw_gl_frame(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float vp[16],
                      const float eye[3], const float right[3], const float up[3], const float fwd[3])
{
    pfxdraw_gl_collect(g, sys, n, vp, eye, right, up, fwd);
    pfxdraw_gl_draw(g);
}

void pfxdraw_gl_collect(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float vp[16],
                        const float eye[3], const float right[3], const float up[3], const float fwd[3])
{
    g->billboards = g->quads = g->strip_verts = g->meshes = g->draws = g->unseen = 0;
    g->ncmd = 0; g->nv = g->ni = 0; g->nmesh = 0;
    if (!g->program) return;
    for (int k = 0; k < 3; k++) { g->right[k] = right[k]; g->up[k] = up[k]; }
    /* the camera the drawing reads: +0x670 the view (row vectors: x right, y up, z forward,
       as Direct3D), +0x430 (the strips' width axis = its column 1) taken as the same */
    PfxCamera cam;
    memset(&cam, 0, sizeof cam);
    for (int i = 0; i < 3; i++) {
        cam.view[i][0] = right[i]; cam.view[i][1] = up[i]; cam.view[i][2] = fwd[i];
    }
    cam.view[3][0] = -(eye[0] * right[0] + eye[1] * right[1] + eye[2] * right[2]);
    cam.view[3][1] = -(eye[0] * up[0] + eye[1] * up[1] + eye[2] * up[2]);
    cam.view[3][2] = -(eye[0] * fwd[0] + eye[1] * fwd[1] + eye[2] * fwd[2]);
    cam.view[3][3] = 1.0f;
    memcpy(cam.m430, cam.view, sizeof cam.m430);
    memcpy(g->vp, vp, sizeof g->vp);
    planes(g, vp);
    PfxDrawSink sink = { sk_blend, sk_texture, sk_prims, sk_billboard, sk_quad_space, sk_quad,
                         sk_render_state, sk_pass, sk_mesh, g };
    uint64_t t0 = plat_ticks_us();
    cur = g;
    g->dst = PFX_BLEND_INV_SRC_ALPHA; g->op = PFX_BLENDOP_ADD; g->mask = 0x01010101; g->cur_tex = 0;
    pfx_draw_lowres = 0;
    pfx_draw_begin();
    for (int i = 0; i < n; i++) if (sys[i]) pfx_draw_system(sys[i], &sink);
    pfx_draw_end(&cam, g->reflected, &sink);
    cur = NULL;
    g->us_collect += (double)(plat_ticks_us() - t0);
}

void pfxdraw_gl_draw(PfxDrawGL *g)
{
    const float *vp = g->vp;
    uint64_t t1 = plat_ticks_us();
    for (int i = 0; i < g->nmesh; i++) g->mesh_draw(g, g->mesh[i].prop, g->mesh[i].model, g->mesh[i].rgba);
    if (!g->ni) return;
    /* one upload, then the collected draws in order */
    glUseProgram(g->program);
    glUniformMatrix4fv(g->u_vp, 1, GL_FALSE, vp);
    glUniform1i(g->u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(PfxDrawVert) * (size_t)g->nv), g->v, GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(sizeof(uint16_t) * (size_t)g->ni), g->idx, GL_STREAM_DRAW);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (const void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 24, (const void *)12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 24, (const void *)16);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    for (int i = 0; i < g->ncmd; i++) {
        const PfxDrawCmd *c = &g->cmd[i];
        if (!c->count) continue;
        unsigned t = c->tex == SHEET ? g->sheet : c->tex >= 0 && c->tex < g->ntex && g->tex[c->tex] ? g->tex[c->tex] : g->white;
        glBindTexture(GL_TEXTURE_2D, t);
        glBlendFunc(GL_SRC_ALPHA, c->dst == PFX_BLEND_ONE ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(c->op == PFX_BLENDOP_REVSUBTRACT ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
        glColorMask((c->mask >> 16) & 1, (c->mask >> 8) & 1, c->mask & 1, (c->mask >> 24) & 1);
        glDrawElements(GL_TRIANGLES, c->count, GL_UNSIGNED_SHORT, (const void *)(sizeof(uint16_t) * (size_t)c->first));
        g->draws++;
    }
    glBlendEquation(GL_FUNC_ADD);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
    g->us_gl += (double)(plat_ticks_us() - t1);
}

void pfxdraw_gl_mirrored(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float mirrored_vp[16], float h,
                         const float eye[3], const float right[3], const float up[3], const float fwd[3])
{
    /* the camera mirrored too: what it mirrors then faces the viewer. (A copy of g with lists of its own: g keeps
       its counts, and its lists may be growing) */
    static PfxDrawCmd *cmd; static int cap_cmd;
    static struct PfxDrawVert *v; static int cap_v;
    static uint16_t *idx; static int cap_i;
    const float e[3] = { eye[0], eye[1], 2.0f * h - eye[2] }, r[3] = { right[0], right[1], -right[2] },
                u[3] = { up[0], up[1], -up[2] }, f[3] = { fwd[0], fwd[1], -fwd[2] };
    PfxDrawGL m = *g;
    m.cmd = cmd; m.cap_cmd = cap_cmd;
    m.v = v; m.cap_v = cap_v;
    m.idx = idx; m.cap_i = cap_i;
    m.mesh = NULL; m.cap_mesh = 0;
    m.reflected = 1;
    pfxdraw_gl_collect(&m, sys, n, mirrored_vp, e, r, u, f);
    m.nmesh = 0;
    pfxdraw_gl_draw(&m);
    cmd = m.cmd; cap_cmd = m.cap_cmd;
    v = m.v; cap_v = m.cap_v;
    idx = m.idx; cap_i = m.cap_i;
    free(m.mesh);
}

void pfxdraw_gl_free(PfxDrawGL *g)
{
    for (int i = 0; g->tex && i < g->ntex; i++) if (g->tex[i]) glDeleteTextures(1, &g->tex[i]);
    free(g->tex);
    free(g->mesh);
    if (g->white) glDeleteTextures(1, &g->white);
    if (g->sheet) glDeleteTextures(1, &g->sheet);
    free(g->cell);
    if (g->vbo) glDeleteBuffers(1, &g->vbo);
    if (g->ibo) glDeleteBuffers(1, &g->ibo);
    /* (the program is shared for the run: gl_api_free_shared) */
    free(g->cmd);
    free(g->v);
    free(g->idx);
    free(g->asset);
    if (g->mesh_free) g->mesh_free(g);
    memset(g, 0, sizeof *g);
}

/* ---- the effects' lights -> light_gl_list[16..31] ------------------------------------------ */

#define FX_LIGHT_FIRST 16
static unsigned char fx_used[LIGHT_GL_MAX - FX_LIGHT_FIRST];
/* what a flickering light (kinds 3 and 6: torches, fires) goes between (0x22eb0) */
static struct { int flickers; float rgb[3], radius, period, t, from[4], to[4]; } fx_flame[LIGHT_GL_MAX - FX_LIGHT_FIRST];

static PointLightGL *fx_light(int32_t h)
{
    return h >= 0 && h < LIGHT_GL_MAX - FX_LIGHT_FIRST && fx_used[h] ? &light_gl_list[FX_LIGHT_FIRST + h] : NULL;
}

static int32_t fx_get(const PfxLightProps *p)
{
    for (int i = 0; i < LIGHT_GL_MAX - FX_LIGHT_FIRST; i++) {
        if (fx_used[i]) continue;
        fx_used[i] = 1;
        PointLightGL *L = &light_gl_list[FX_LIGHT_FIRST + i];
        for (int k = 0; k < 3; k++) { L->pos[k] = p->pos[k]; L->col[k] = p->rgb[k]; }
        L->range = p->radius;
        fx_flame[i].flickers = p->kind == 3 || p->kind == 6;
        fx_flame[i].radius = p->radius;
        fx_flame[i].period = p->value2;
        fx_flame[i].t = 0;
        for (int k = 0; k < 4; k++) fx_flame[i].from[k] = fx_flame[i].to[k] = k < 3 ? p->rgb[k] : p->radius;
        for (int k = 0; k < 3; k++) fx_flame[i].rgb[k] = p->rgb[k];
        if (light_gl_count < LIGHT_GL_MAX) {
            for (int k = light_gl_count; k < FX_LIGHT_FIRST; k++) light_gl_list[k].range = 0;
            light_gl_count = LIGHT_GL_MAX;
        }
        return i;
    }
    return -1;
}
static void fx_free(int32_t h) { PointLightGL *L = fx_light(h); if (L) { L->range = 0; fx_used[h] = 0; } }
static void fx_pos(int32_t h, const float p[4]) { PointLightGL *L = fx_light(h); if (L) for (int k = 0; k < 3; k++) L->pos[k] = p[k]; }
static void fx_radius(int32_t h, float r) { PointLightGL *L = fx_light(h); if (L) L->range = fx_flame[h].radius = r; }
static void fx_colour(int32_t h, float r, float g, float b) { PointLightGL *L = fx_light(h); if (L) { L->col[0] = fx_flame[h].rgb[0] = r; L->col[1] = fx_flame[h].rgb[1] = g; L->col[2] = fx_flame[h].rgb[2] = b; } }

static float fx_random(void)        /* (its own: the game's numbers stay as they are) */
{
    static unsigned s = 12345;
    s = s * 1103515245u + 12345u;
    return (float)(s >> 16 & 0x7fff) / 32768.0f;
}
void pfxdraw_gl_lights_step(float dt)
{
    for (int i = 0; i < LIGHT_GL_MAX - FX_LIGHT_FIRST; i++) {
        if (!fx_used[i] || !fx_flame[i].flickers || fx_flame[i].period <= 0.0f) continue;
        if ((fx_flame[i].t += dt) > fx_flame[i].period) {       /* the next: a tenth more or less of each colour, a fifth of the range */
            fx_flame[i].t = 0;
            for (int k = 0; k < 4; k++) fx_flame[i].from[k] = fx_flame[i].to[k];
            for (int k = 0; k < 3; k++) {
                float c = (fx_random() * 0.2f - 0.1f + 1.0f) * fx_flame[i].rgb[k];
                fx_flame[i].to[k] = c > 1.0f ? 1.0f : c < 0.0f ? 0.0f : c;
            }
            fx_flame[i].to[3] = (fx_random() * 0.4f - 0.2f + 1.0f) * fx_flame[i].radius;
        }
        float w = fx_flame[i].t / fx_flame[i].period, v[4];
        for (int k = 0; k < 4; k++) v[k] = fx_flame[i].from[k] + w * (fx_flame[i].to[k] - fx_flame[i].from[k]);
        PointLightGL *L = &light_gl_list[FX_LIGHT_FIRST + i];
        for (int k = 0; k < 3; k++) L->col[k] = v[k];
        L->range = v[3];
    }
}

void pfxdraw_gl_hook_lights(void)
{
    for (int i = 0; i < LIGHT_GL_MAX - FX_LIGHT_FIRST; i++) { fx_used[i] = 0; light_gl_list[FX_LIGHT_FIRST + i].range = 0; }
    pfx_hook_light_get = fx_get;
    pfx_hook_light_free = fx_free;
    pfx_hook_light_pos = fx_pos;
    pfx_hook_light_radius = fx_radius;
    pfx_hook_light_colour = fx_colour;
}

/* ---- a few running effects (viewers, tests) ---------------------------------------------- */

static PfxSystem fx_sys[PFXDRAW_EFFECTS];
static PfxPattern fx_pat[PFXDRAW_EFFECTS][PFX_SLOTS];
static unsigned char fx_on[PFXDRAW_EFFECTS];

int pfxdraw_effect_start(uint32_t id, const float pos[3]) { return pfxdraw_effect_start_rot(id, pos, 0.0f); }

int pfxdraw_effect_start_rot(uint32_t id, const float pos[3], float rx)
{
    float c = cosf(rx), sn = sinf(rx);
    for (int i = 0; i < PFXDRAW_EFFECTS; i++) {
        if (fx_on[i]) continue;
        PfxSystem *s = &fx_sys[i];
        pfx_system_construct(s);
        for (int k = 0; k < PFX_SLOTS; k++) { pfx_pattern_construct(&fx_pat[i][k]); s->pattern[k] = &fx_pat[i][k]; }
        if (!pfx_init_system(s, id)) return -1;
        float p4[4] = { pos[0], pos[1], pos[2], 1 }, m[4][4] = { {1, 0, 0, 0}, {0, c, sn, 0}, {0, -sn, c, 0}, {0, 0, 0, 1} };
        pfx_system_start_at(s, p4, m);
        fx_on[i] = 1;
        return i;
    }
    return -1;
}

void pfxdraw_effects_tick(float dt)
{
    for (int i = 0; i < PFXDRAW_EFFECTS; i++) if (fx_on[i]) pfx_system_tick(&fx_sys[i], dt);
}

void pfxdraw_effects_draw(PfxDrawGL *g, const float vp[16], const float eye[3], const float right[3],
                          const float up[3], const float fwd[3])
{
    PfxSystem *list[PFXDRAW_EFFECTS];
    int n = 0;
    for (int i = 0; i < PFXDRAW_EFFECTS; i++) if (fx_on[i]) list[n++] = &fx_sys[i];
    pfxdraw_gl_frame(g, list, n, vp, eye, right, up, fwd);
}

int pfxdraw_effects_alive(void)
{
    int n = 0;
    for (int i = 0; i < PFXDRAW_EFFECTS; i++)
        for (int k = 0; fx_on[i] && k < PFX_SLOTS; k++) if (fx_sys[i].pattern[k]) n += fx_sys[i].pattern[k]->count;
    return n;
}

int pfxdraw_effect_dead(int h)
{
    return h < 0 || h >= PFXDRAW_EFFECTS || !fx_on[h] || pfx_system_is_dead(&fx_sys[h]);
}

void pfxdraw_effect_stop(int h)
{
    if (h >= 0 && h < PFXDRAW_EFFECTS && fx_on[h]) { pfx_system_release(&fx_sys[h]); fx_on[h] = 0; }
}

int pfxdraw_effects_lights(void)
{
    int n = 0;
    for (int i = 0; i < LIGHT_GL_MAX - FX_LIGHT_FIRST; i++) n += fx_used[i];
    return n;
}

void pfxdraw_effects_stop(void)
{
    for (int i = 0; i < PFXDRAW_EFFECTS; i++) if (fx_on[i]) { pfx_system_release(&fx_sys[i]); fx_on[i] = 0; }
}
