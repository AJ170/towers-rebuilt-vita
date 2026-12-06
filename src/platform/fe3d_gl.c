/* The front end's 3D heroes: see fe3d_gl.h. */
#include "fe3d_gl.h"

#include "chars_gl.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "platform.h"
#include "props_gl.h"
#include "xbox_props.h"
#include "xbox_chars.h"
#include "xbox_texture.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FE3D_MAX 4
#define FE3D_PROPS 12
#define TICKS 1000.0f          /* a second: the figures are moved on by milliseconds (0xca2e0: dt x 1000 -> 0x26ae0), as in a level */

static struct {
    uint8_t *bundle;
    size_t size;
    XbChars c;
    int loaded, n;
    CharGL g[FE3D_MAX];
    unsigned tex[FE3D_MAX][2];
    int anim[FE3D_MAX], loop[FE3D_MAX], shown[FE3D_MAX];
    float tick[FE3D_MAX];
    /* the animation being blended out (0x259F0 with a blend length: the figure's state 0 while
       the new one, state 1, comes in over `blend_len` ticks) */
    int from_anim[FE3D_MAX], from_loop[FE3D_MAX];
    float from_tick[FE3D_MAX], blend_t[FE3D_MAX], blend_len[FE3D_MAX];
    float pos[FE3D_MAX][3], turn[FE3D_MAX], alpha[FE3D_MAX];
    /* the props (tags 1200 + 1250: held by a hero in a bone; 1300 + 1350: free - never placed on the Xbox, at the camera itself, so not drawn: docs/renderer.md) */
    XbProps props;
    PropsGL pgl;
    int have_props, nprop;
    struct { int prop, figure, bone; unsigned tex; } held[FE3D_PROPS];
} F;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* the k-th asset of a tag (its start and size; NULL if none) */
static const uint8_t *nth_asset(uint32_t want, int k, size_t *size)
{
    const uint8_t *d = F.bundle;
    uint32_t tab = rd32(d + 4), n = rd32(d + tab);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (rd32(e) != want || k-- != 0) continue;
        uint32_t off = rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        *size = end - off;
        return d + off;
    }
    return NULL;
}

/* 0x25450 / 0x282E0: an attachment point's bone in an animation set ("aniz": +8 the skeleton,
   its +0x14 the "skel" extra data, that +0xC the attachment table: per point an offset to
   {u32, u32 bone}); -1 if none */
static int attach_bone(const uint8_t *aniz, size_t size, int point)
{
    if (!aniz || size < 0x20) return -1;
    size_t sk = rd32(aniz + 8);
    if (sk + 0x18 > size) return -1;
    size_t ex = sk + rd32(aniz + sk + 0x14);
    if (ex + 0x10 > size) return -1;
    size_t tb = ex + rd32(aniz + ex + 0xc);
    if (tb + 4 * (size_t)point + 4 > size) return -1;
    uint32_t e = rd32(aniz + tb + 4 * (size_t)point);
    if (!e || tb + e + 8 > size) return -1;
    return (int)rd32(aniz + tb + e + 4);
}

/* the k-th asset of a tag in the bundle's table, uploaded as a texture */
static unsigned nth_texture(uint32_t want, int k)
{
    const uint8_t *d = F.bundle;
    uint32_t tab = rd32(d + 4), n = rd32(d + tab);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (rd32(e) != want || k-- != 0) continue;
        uint32_t off = rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        XbTexture t;
        if (xbtex_parse(d + off, NULL, d + end, &t) != 0) return 0;
        return gfx_gl_texture_xbox(&t, NULL);
    }
    return 0;
}

int fe3d_load(const uint8_t *bundle, size_t size)
{
    fe3d_free();
    if (size < 8 || bundle[0] != 9) return -1;
    F.bundle = malloc(size);
    if (!F.bundle) return -1;
    memcpy(F.bundle, bundle, size);
    F.size = size;
    if (xbchars_load_bundle(&F.c, F.bundle, F.size) != 0) { free(F.bundle); F.bundle = NULL; return -1; }
    F.loaded = 1;
    F.n = F.c.models < FE3D_MAX ? F.c.models : FE3D_MAX;
    for (int k = 0; k < F.n; k++) {
        /* the figure: model k with animation set k, its own textures (1150 / 1151 in order) */
        if (k < F.c.sets) F.c.model_set[k] = k;
        if (char_gl_init(&F.g[k], &F.c, k, F.bundle, F.size) != 0) { F.n = k; break; }
        F.tex[k][0] = nth_texture(1150, k);
        F.tex[k][1] = nth_texture(1151, k);
        if (F.tex[k][0]) F.g[k].tex[0] = F.tex[k][0];
        if (F.tex[k][1]) F.g[k].tex[1] = F.tex[k][1];
        /* the light: ambient 0.5, white from (-100, 0, 50) (0xCA6D0) */
        float d[3] = { -100.0f, 0.0f, 50.0f }, l = sqrtf(d[0] * d[0] + d[2] * d[2]);
        for (int i = 0; i < 3; i++) { d[i] /= l; F.g[k].sun_col[i] = 1.0f; F.g[k].ambient[i] = 0.5f; }
        char_gl_sun(&F.g[k], d);
        static const float fwd[3] = { 0, 1, 0 };        /* (y is ahead; with z their eyes shone white) */
        char_gl_view(&F.g[k], fwd);
        /* idle (0xCAB50): 0x22, the third figure 0xA0 */
        F.anim[k] = k == 2 ? 0xa0 : 0x22;
        F.loop[k] = 1;
        F.tick[k] = 0;
        F.shown[k] = 1;
        F.alpha[k] = 1.0f;
    }
    /* the props: each 1200 belongs to the hero made before it (0xCA540): the first in its attachment
       point 0's bone, a second in point 1's (when point 0's bone is taken); its texture the 1250
       after it */
    if (xbprops_load_bundle(&F.props, F.bundle, F.size) == 0 && F.props.prop_count > 0 &&
        props_gl_init(&F.pgl, &F.props, NULL) == 0) {
        F.have_props = 1;
        float d[3] = { -100.0f, 0.0f, 50.0f }, l = sqrtf(d[0] * d[0] + d[2] * d[2]);
        for (int i = 0; i < 3; i++) { F.pgl.sun_dir[i] = d[i] / l; F.pgl.sun_col[i] = 1.0f; F.pgl.ambient[i] = 0.5f; }
        const uint8_t *d0 = F.bundle;
        uint32_t tab = rd32(d0 + 4), n = rd32(d0 + tab);
        int fig = -1, prop = -1, tex1250 = 0, on_fig = 0;
        for (uint32_t i = 0; i < n && F.nprop < FE3D_PROPS; i++) {
            uint32_t tag = rd32(d0 + tab + 4 + 12 * i);
            if (tag == 1050) { fig++; on_fig = 0; }
            else if (tag == 1200 || tag == 1300) prop++;
            if (tag != 1200) continue;
            int this1200 = tex1250++;   /* the k-th 1200's texture: the k-th 1250 */
            if (fig < 0 || fig >= F.n) continue;
            size_t asz = 0;
            const uint8_t *aniz = nth_asset(1100, fig, &asz);
            int bone = attach_bone(aniz, asz, on_fig ? 1 : 0);
            on_fig++;
            if (bone < 0 || fig >= F.c.sets || bone >= F.c.set[fig].bones) continue;
            F.held[F.nprop].prop = prop;
            F.held[F.nprop].figure = fig;
            F.held[F.nprop].bone = bone;
            F.held[F.nprop].tex = nth_texture(1250, this1200);
            F.nprop++;
        }
    }
    plat_log(PLAT_LOG_INFO, "front end: %d 3D figures (%d models, %d animation sets), %d props held", F.n, F.c.models,
             F.c.sets, F.nprop);
    return F.n > 0 ? 0 : -1;
}

void fe3d_free(void)
{
    for (int k = 0; k < F.n; k++) {
        char_gl_free(&F.g[k]);
        for (int i = 0; i < 2; i++) if (F.tex[k][i]) gfx_gl_texture_free(F.tex[k][i]);
    }
    for (int i = 0; i < F.nprop; i++) if (F.held[i].tex) gfx_gl_texture_free(F.held[i].tex);
    if (F.have_props) { props_gl_free(&F.pgl); xbprops_free(&F.props); }
    if (F.loaded) xbchars_free(&F.c);
    free(F.bundle);
    memset(&F, 0, sizeof F);
}

int fe3d_count(void) { return F.n; }

void fe3d_anim(int slot, int anim, int loop, int blend)
{
    if (slot < 0 || slot >= F.n) return;
    /* blend: the length in the animation's ticks (0: start at once). Blending again mid-blend
       starts from the incoming one (Estimate: the Xbox's figure keeps two states only) */
    F.blend_len[slot] = 0;
    if (blend > 0 && F.anim[slot] >= 0) {
        F.from_anim[slot] = F.anim[slot];
        F.from_loop[slot] = F.loop[slot];
        F.from_tick[slot] = F.tick[slot];
        F.blend_len[slot] = (float)blend;
        F.blend_t[slot] = 0;
    }
    F.anim[slot] = anim;
    F.loop[slot] = loop;
    F.tick[slot] = 0;
}

void fe3d_place(int slot, const float pos[3], float turn)
{
    if (slot < 0 || slot >= F.n) return;
    for (int i = 0; i < 3; i++) F.pos[slot][i] = pos[i];
    F.turn[slot] = turn;
}

void fe3d_alpha(int slot, float a) { if (slot >= 0 && slot < F.n) F.alpha[slot] = a; }

/* 0x75430's projection: a world point to the 640 x 480 screen with the front end's camera
   (45 degrees, 4:3); 0 if it is behind the camera */
int fe3d_project(const float w[3], float *sx, float *sy)
{
    if (w[1] <= 0.01f) return 0;
    float fy = 1.0f / tanf(0.7853982f * 0.5f), fx = fy / (4.0f / 3.0f);
    *sx = (w[0] * fx / w[1] + 1.0f) * 320.0f;
    *sy = 240.0f - (w[2] * fy / w[1]) * 240.0f;
    return 1;
}

int fe3d_where(int slot, float pos[3], float *alpha)
{
    if (slot < 0 || slot >= F.n) return 0;
    for (int i = 0; i < 3; i++) pos[i] = F.pos[slot][i];
    *alpha = F.alpha[slot];
    return 1;
}

int fe3d_anim_done(int slot)
{
    if (slot < 0 || slot >= F.n || slot >= F.c.sets) return 1;
    const XbAnimSet *set = &F.c.set[slot];
    const XbAnim *a = F.anim[slot] >= 0 && F.anim[slot] < set->slots ? set->anim[F.anim[slot]] : NULL;
    return !a || (!F.loop[slot] && F.tick[slot] >= (float)a->end);
}

/* 0xCAEF0: a 640 x 480 screen point at a depth ahead, in the world (x right, y ahead, z up). Across it is
   x / aspect x near (2) instead of x aspect: 1.5 for 1.33, so the shop's hero stands right of the point asked for, as in
   pictures of the original. */
void fe3d_screen_point(float sx, float sy, float depth, float out[3])
{
    float t = tanf(0.7853982f * 0.5f);
    out[0] = (sx - 320.0f) / 320.0f / (4.0f / 3.0f) * 2.0f * depth * t;
    out[1] = depth;
    out[2] = (240.0f - sy) / 240.0f * depth * t;
}

void fe3d_show(int slot, int on)
{
    if (slot >= 0 && slot < F.n) F.shown[slot] = on != 0;
}

/* column-major 4 x 4 */
static void mul(float *o, const float *a, const float *b)
{
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + rr] * b[c * 4 + k];
            r[c * 4 + rr] = s;
        }
    memcpy(o, r, sizeof r);
}

void fe3d_view_proj(float VP[16])
{
    /* 45 degrees, 4:3, near 2, far 300; the camera's axis change (the renderer object +0x5F0,
       0x4F110): the game's world (z up, y ahead) to the view (y up, z ahead), z flipped for GL */
    float fy = 1.0f / tanf(0.7853982f * 0.5f), n = 2.0f, f = 300.0f;
    float P[16] = { fy / (4.0f / 3.0f), 0, 0, 0,  0, fy, 0, 0,  0, 0, (f + n) / (n - f), -1,  0, 0, 2 * f * n / (n - f), 0 };
    float S[16] = { 1, 0, 0, 0,  0, 0, -1, 0,  0, 1, 0, 0,  0, 0, 0, 1 };
    mul(VP, P, S);
}

void fe3d_draw(int w, int h, int y, float dt)
{
    if (!F.n) return;
    /* the 4:3 middle of the screen */
    int vw = h * 4 / 3, vx = (w - vw) / 2;
    glViewport(vx, y, vw, h);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    /* 45 degrees, 4:3, near 2, far 300; the view: x right, y up, z ahead (z flipped for GL) */
    float fy = 1.0f / tanf(0.7853982f * 0.5f), n = 2.0f, f = 300.0f;
    float P[16] = { fy / (4.0f / 3.0f), 0, 0, 0,  0, fy, 0, 0,  0, 0, (f + n) / (n - f), -1,  0, 0, 2 * f * n / (n - f), 0 };
    /* the camera's axis change (the renderer object +0x5F0, 0x4F110): the game's world (z up, y
       ahead) to the view (y up, z ahead); then z flipped for GL: view (wx, wz, -wy) */
    float S[16] = { 1, 0, 0, 0,  0, 0, -1, 0,  0, 1, 0, 0,  0, 0, 0, 1 };
    float VP[16];
    mul(VP, P, S);
    for (int k = 0; k < F.n; k++) {
        if (!F.shown[k]) continue;
        const XbAnimSet *set = k < F.c.sets ? &F.c.set[k] : NULL;
        const XbAnim *a = set && F.anim[k] >= 0 && F.anim[k] < set->slots ? set->anim[F.anim[k]] : NULL;
        if (a && a->rate) {
            F.tick[k] += dt * TICKS;
            if (F.tick[k] > (float)a->end) F.tick[k] = F.loop[k] ? fmodf(F.tick[k], (float)a->end) : (float)a->end;
        }
        /* the one being blended out keeps playing; the blend moves on by the frame's ticks */
        const XbAnim *fa = NULL;
        float w = 1.0f;
        if (F.blend_len[k] > 0 && set && F.from_anim[k] >= 0 && F.from_anim[k] < set->slots && a && a->rate) {
            fa = set->anim[F.from_anim[k]];
            if (fa && fa->rate) {
                F.from_tick[k] += dt * TICKS;
                if (F.from_tick[k] > (float)fa->end)
                    F.from_tick[k] = F.from_loop[k] ? fmodf(F.from_tick[k], (float)fa->end) : (float)fa->end;
            }
            F.blend_t[k] += dt * TICKS;
            if (F.blend_t[k] >= F.blend_len[k]) { F.blend_len[k] = 0; fa = NULL; }
            else w = F.blend_t[k] / F.blend_len[k];
        }
        /* the figure's place: turned about z, then moved (0xCAA10 / the carousel's rotation) */
        float c = cosf(F.turn[k]), s = sinf(F.turn[k]);   /* turn 0: facing the camera (the shop's) */
        float M[16] = { c, s, 0, 0,  -s, c, 0, 0,  0, 0, 1, 0,  F.pos[k][0], F.pos[k][1], F.pos[k][2], 1 };
        char_gl_alpha = F.alpha[k];
        if (fa) char_gl_draw_blend(&F.g[k], fa, F.from_tick[k], a, F.tick[k], w, VP, M);
        else char_gl_draw(&F.g[k], a, F.tick[k], VP, M);
        char_gl_alpha = 1.0f;
        /* the props it holds: at the bone's place, Bind x skin (row vectors), then the figure's */
        for (int i = 0; i < F.nprop; i++) {
            if (F.held[i].figure != k || !F.g[k].skin) continue;
            int b = F.held[i].bone;
            float W[16], PM[16];
            mul(W, F.g[k].skin[b], F.c.set[k].bind[b]);   /* column-major view of Bind * skin */
            mul(PM, M, W);
            const float white[4] = { 1, 1, 1, F.alpha[k] };
            props_gl_draw_tex(&F.pgl, F.held[i].prop, F.held[i].tex, PM, white, VP);
        }
    }
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, w, h);
}
