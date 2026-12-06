/* A full level scene for the tests: see full_scene.h. */
#include "full_scene.h"
#include "gl_api.h"
#include "light_gl.h"
#include "weather.h"

#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* the characters to show first, when the bundle has them (else the first with a skeleton) */
static const char *const PREFER[] = { "aragornHero", "RohanArcher", "UrukHaiMelee", "urukHaiCaptain", NULL };

static int prefer_rank(const char *name)
{
    for (int i = 0; PREFER[i]; i++) if (name && strncmp(name, PREFER[i], strlen(PREFER[i])) == 0) return i;
    return 99;
}

int full_scene_load(FullScene *f, const uint8_t *bundle, size_t size, const XbWorld *w, const float at[3],
                    const float dir[2], int light_slot)
{
    memset(f, 0, sizeof *f);
    f->light_slot = light_slot;
    f->keep_count = -1;
    if (xbchars_load_bundle(&f->chars, bundle, size) != 0) return -1;
    f->chars_live = 1;
    /* pick: the preferred ones in order, then any other with a skeleton */
    int pick[FULL_CHARS], n = 0;
    for (int rank = 0; PREFER[rank] && n < FULL_CHARS; rank++)
        for (int m = 0; m < f->chars.models; m++)
            if (f->chars.model_set[m] >= 0 && prefer_rank(f->chars.model_name[m]) == rank) { pick[n++] = m; break; }
    for (int m = 0; m < f->chars.models && n < FULL_CHARS; m++) {
        if (f->chars.model_set[m] < 0) continue;
        int dup = 0;
        for (int k = 0; k < n; k++) dup |= pick[k] == m;
        if (!dup) pick[n++] = m;
    }
    /* a row across `dir`, 12 units ahead, 4 apart (the characters are about 7 units tall: a
       unit of the levels is about 25 cm); feet on the ground */
    float side[2] = { -dir[1], dir[0] };
    for (int k = 0; k < n; k++) {
        if (char_gl_init(&f->cg[f->nch], &f->chars, pick[k], bundle, size) != 0) continue;
        char_gl_level_light(&f->cg[f->nch], w);
        float off = (k - (n - 1) / 2.0f) * 4.0f;
        float *p = f->pos[f->nch];
        p[0] = at[0] + dir[0] * 12.0f + side[0] * off;
        p[1] = at[1] + dir[1] * 12.0f + side[1] * off;
        p[2] = w && w->rain.nx ? (float)weather_impact(&w->rain, p[0], p[1]) : at[2];
        /* an idle stance: among the animations that keep the body up (the bones' average height
           never below 0.8 of the bind pose's, and its height never below 0.6 of the bind pose's -
           not a fall, a death or lying in the air) and whose bones' centre moves under 1.5 units
           (not a walk or a climb), the longest - idle loops are long; bone positions = bind x
           skin, row 3 */
        const XbAnimSet *S = &f->chars.set[f->chars.model_set[pick[k]]];
        f->anim[f->nch] = NULL;
        static float skin[256][16];
        int nb = S->bones < 256 ? S->bones : 256;
        float stand = 0, bz0 = 1e30f, bz1 = -1e30f;   /* the bind pose's average and extent in z */
        for (int b = 0; b < nb; b++) {
            stand += S->bind[b][14];
            if (S->bind[b][14] < bz0) bz0 = S->bind[b][14];
            if (S->bind[b][14] > bz1) bz1 = S->bind[b][14];
        }
        stand /= nb > 0 ? nb : 1;
        float best = 1e30f, least = 1e30f;
        const XbAnim *calm = NULL;      /* the upright one that moves least, should none qualify */
        for (int a = 0; a < S->slots; a++) {
            const XbAnim *A = S->anim[a];
            if (!A || !A->end || nb <= 0) continue;
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f }, tall = 1e30f;
            for (int s2 = 0; s2 <= 8; s2++) {
                xbanim_skin(S, A, (float)A->end * s2 / 8.0f, skin);
                float c[3] = { 0, 0, 0 }, z0 = 1e30f, z1 = -1e30f;
                for (int b = 0; b < nb; b++) {
                    float p[3];
                    for (int j = 0; j < 3; j++)   /* (bind x skin) row 3, column j */
                        p[j] = S->bind[b][12] * skin[b][j] + S->bind[b][13] * skin[b][4 + j] +
                               S->bind[b][14] * skin[b][8 + j] + S->bind[b][15] * skin[b][12 + j];
                    for (int j = 0; j < 3; j++) c[j] += p[j];
                    if (p[2] < z0) z0 = p[2];
                    if (p[2] > z1) z1 = p[2];
                }
                if (z1 - z0 < tall) tall = z1 - z0;
                for (int j = 0; j < 3; j++) {
                    c[j] /= nb;
                    if (c[j] < lo[j]) lo[j] = c[j];
                    if (c[j] > hi[j]) hi[j] = c[j];
                }
            }
            if (getenv("FULL_DEBUG"))
                printf("%s slot %d: centre z %.2f..%.2f (stand %.2f), height min %.2f (bind %.2f), moves %.2f\n",
                       f->chars.model_name[pick[k]], a, lo[2], hi[2], stand, tall, bz1 - bz0,
                       (hi[0] - lo[0]) + (hi[1] - lo[1]) + (hi[2] - lo[2]));
            if (lo[2] < 0.8f * stand || tall < 0.6f * (bz1 - bz0)) continue;   /* down, or lying */
            float range = (hi[0] - lo[0]) + (hi[1] - lo[1]) + (hi[2] - lo[2]);
            /* idle loops are long and move a little: the longest of those that move under 1.5 */
            float secs = (float)A->end / (float)(A->rate ? A->rate : 300);
            if (range < 1.5f && -secs < best) { best = -secs; f->anim[f->nch] = A; }
            if (range < least) { least = range; calm = A; }
        }
        (void)calm;   /* none qualifies: NULL = the bind pose, standing (a least-moving fallback
                         picked thrown-through-the-air poses) */
        f->nch++;
    }
    f->have_sh = f->nch && shadow_gl_init(&f->sh) == 0;
    /* the torch: effect 6 beside the row, 5 units up, with a warm point light (range 15) */
    f->torch_pos[0] = at[0] + dir[0] * 10.0f + side[0] * 9.5f;
    f->torch_pos[1] = at[1] + dir[1] * 10.0f + side[1] * 9.5f;
    f->torch_pos[2] = (w && w->rain.nx ? (float)weather_impact(&w->rain, f->torch_pos[0], f->torch_pos[1]) : at[2]) + 5.0f;
    if (pfxdraw_gl_load(&f->pd, bundle, size) == 0) {
        f->have_pd = 1;
        f->torch = pfxdraw_effect_start(6, f->torch_pos);
        if (light_slot >= 0 && light_slot < LIGHT_GL_MAX) {
            PointLightGL *L = &light_gl_list[light_slot];
            memcpy(L->pos, f->torch_pos, sizeof L->pos);
            L->col[0] = 0.9f; L->col[1] = 0.5f; L->col[2] = 0.15f;
            L->range = 15.0f;
            f->keep_count = light_gl_count;
            if (light_gl_count <= light_slot) light_gl_count = light_slot + 1;
        }
    }
    return f->nch ? 0 : -1;
}

void full_scene_draw(FullScene *f, const float vp[16], const float eye[3], const float fwd[3],
                     const float right[3], const float up[3], float t, float dt)
{
    f->shadow_tris = 0;
    /* shadows need a stencil buffer where we draw (the screen's, or the lens drops' target) */
    GLint sbits = 0;
    glGetIntegerv(GL_STENCIL_BITS, &sbits);
    int sh = f->have_sh && sbits > 0;
    if (sh) shadow_gl_begin(&f->sh);
    char_gl_fog = 1;
    for (int k = 0; k < f->nch; k++) {
        const XbAnim *A = f->anim[k];
        float tick = A && A->end ? fmodf(t * (A->rate ? A->rate : 300), (float)A->end) : 0;
        float model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, f->pos[k][0], f->pos[k][1], f->pos[k][2], 1 };
        char_gl_view(&f->cg[k], fwd);
        char_gl_draw(&f->cg[k], A, tick, vp, model);
        if (sh && f->cg[k].set) {
            shadow_gl_volume(&f->sh, f->cg[k].model, (const float (*)[16])f->cg[k].skin, f->cg[k].set->bones,
                             model, f->cg[k].light_pos, vp);
            f->shadow_tris += f->sh.triangles;
        }
    }
    char_gl_fog = 0;
    if (sh) shadow_gl_darken(&f->sh, f->cg[0].shadow_keep);
    if (f->have_pd) {
        pfxdraw_effects_tick(dt);
        pfxdraw_effects_draw(&f->pd, vp, eye, right, up, fwd);
        f->particles = pfxdraw_effects_alive();
    }
}

void full_scene_free(FullScene *f)
{
    if (f->have_pd) { pfxdraw_effects_stop(); pfxdraw_gl_free(&f->pd); }
    if (f->keep_count >= 0 && f->light_slot >= 0 && f->light_slot < LIGHT_GL_MAX) {
        light_gl_list[f->light_slot].range = 0;
        light_gl_count = f->keep_count;
    }
    if (f->have_sh) shadow_gl_free(&f->sh);
    for (int k = 0; k < f->nch; k++) char_gl_free(&f->cg[k]);
    if (f->chars_live) xbchars_free(&f->chars);
    memset(f, 0, sizeof *f);
}
