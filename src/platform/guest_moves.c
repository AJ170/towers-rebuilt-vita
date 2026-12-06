/* see guest_moves.h. The hero's slots by his script (AragornAnimMachine.OnInitAnimMachine): 34 STAND, 160 STANDCOMBAT, 37-39 IDLE, 0 WALK, 2 RUN,
   1 BACK, 9 / 10 STRAFE, 15 WADE; 55 57 59 ATTACK1B-3B (light) with 56 58 60 their ends, 45 47 ATTACK3 and 4 (heavy), 46 its end, 193 191
   ATTACK3BX and 4X (combos), 35 KBRIPOSTE; 104 RECOIL; 20 21 TAKEHIT, 27 KNOCKEDDOWN / DOWN, 28 GROUNDHIT, 30 STANDUP, 48 STANDATTACK, 24 DIE.
   The bow, the parry, the kick, the stab at one who lies, the devastating attack and what is done by two stay the hero's. */
#include "guest_moves.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static const XbAnim *anim(const XbAnimSet *S, int slot) { return slot >= 0 && slot < S->slots && S->anim[slot] && S->anim[slot]->end ? S->anim[slot] : NULL; }

/* the n-th blow in an animation: from when to when the weapon strikes (its marked ticks of kind 4, by turns the start and the end);
   n -1: from the first one's start to the last one's end */
static int blow(const uint8_t *set, const XbAnimSet *S, int slot, int n, float *from, float *to)
{
    const XbAnim *a = anim(S, slot);
    if (!a) return 0;
    const uint8_t *h = set + rd32(set + rd32(set + 0x10) + 4 * (uint32_t)slot);
    uint32_t m = rd32(h + 0x30);
    const uint8_t *t = h + rd32(h + 0x34), *d = h + rd32(h + 0x38);
    float at[32];
    int k = 0;
    for (uint32_t i = 0; i < m && m < 64 && k < 32; i++) {
        float v = (float)(t[4 * i] | t[4 * i + 1] << 8);
        if (d[24 * i] == 4 && v <= (float)a->end && (!k || v >= at[k - 1])) at[k++] = v;
    }
    if (n < 0 ? k < 2 : k < 2 * n + 2) return 0;
    *from = at[n < 0 ? 0 : 2 * n];
    *to = n < 0 ? at[(k & ~1) - 1] : at[2 * n + 1];
    return *to > *from;
}

/* how far the root goes along the ground */
static void travel(const XbAnim *a, float v[2])
{
    float q[4], t0[3], t1[3];
    xbanim_sample(a, 0, 0, q, t0);
    xbanim_sample(a, 0, (float)a->end, q, t1);
    v[0] = t1[0] - t0[0];
    v[1] = t1[1] - t0[1];
}

/* how high the body is (its joints, on the whole) at a tick, of how high it was built; the root as it is drawn */
static float height(const XbAnimSet *S, const XbAnim *a, float tick, float (*tmp)[16])
{
    float now = 0, stand = 1e-6f;
    xbanim_skin(S, a, tick, tmp);
    for (int b = 0; b < S->bones; b++) {
        const float *j = &S->bind[b][12], *m = tmp[b];
        now += j[0] * m[2] + j[1] * m[6] + j[2] * m[10] + m[14];
        stand += j[2];
    }
    return now / stand;
}

static void once(GuestMove *p, int slot, float g0, float h0, float h1, float rate)
{
    p->kind = MOVE_ONCE; p->slot = (uint8_t)slot; p->g0 = g0; p->h0 = h0; p->h1 = h1; p->rate = rate;
}

float guest_move_tick(const GuestMove *m, const XbAnimSet *his, float t)
{
    float g = t <= m->h1 ? m->g0 + (t - m->h0) * m->rate : m->g0 + (m->h1 - m->h0) * m->rate + (t - m->h1);
    return clampf(g, 0.0f, (float)his->anim[m->slot]->end);
}

typedef struct { int slot, n; } Blow;
static int list(const char **s, Blow *out, int max)
{
    int k = 0;
    while (**s && **s != '|') {
        char *e;
        int v = (int)strtol(*s, &e, 10), n = 0;
        if (e == *s) { (*s)++; continue; }
        if (*e == '.') n = (int)strtol(e + 1, &e, 10);
        if (k < max) { out[k].slot = v; out[k++].n = n; }
        *s = e;
    }
    if (**s) (*s)++;
    return k;
}

void guest_moves_plan(GuestMove plan[GUEST_SLOTS], const XbAnimSet *H, const uint8_t *hset, const XbAnimSet *S, const uint8_t *sset, const char *blows, float shrunk)
{
    memset(plan, 0, GUEST_SLOTS * sizeof *plan);
    float (*tmp)[16] = malloc((size_t)S->bones * sizeof *tmp);
    if (!tmp) return;

    /* standing */
    static const uint8_t stand[5][3] = { { 34, 33, 34 }, { 160, 34, 33 }, { 37, 33, 34 }, { 38, 33, 34 }, { 39, 33, 34 } };
    for (int i = 0; i < 5; i++)
        for (int k = 1; k < 3 && !plan[stand[i][0]].kind; k++)
            if (anim(S, stand[i][k])) { plan[stand[i][0]].kind = MOVE_STAND; plan[stand[i][0]].slot = stand[i][k]; }

    /* walking: his own that goes the same way, if his legs need not run for it or crawl */
    static const uint8_t gait[6][3] = { { 0, 0, 0 }, { 15, 0, 0 }, { 2, 2, 0 }, { 1, 1, 1 }, { 9, 9, 9 }, { 10, 10, 10 } };
    for (int i = 0; i < 6; i++)
        for (int k = 1; k < 3; k++) {
            const XbAnim *h = anim(H, gait[i][0]), *a = anim(S, gait[i][k]);
            GuestMove *p = &plan[gait[i][0]];
            if (!h || !a || p->kind) continue;
            float vh[2], va[2];
            travel(h, vh);
            travel(a, va);
            float lh = sqrtf(vh[0] * vh[0] + vh[1] * vh[1]), la = sqrtf(va[0] * va[0] + va[1] * va[1]) * shrunk;
            if (lh < 1.0f || la < 1.0f || vh[0] * va[0] + vh[1] * va[1] < 0.7f * lh * la / shrunk) continue;
            float pace = lh / (float)h->end / (la / (float)a->end);
            if (pace > 1.9f || pace < 0.45f) continue;
            p->kind = MOVE_GAIT;
            p->slot = gait[i][k];
            p->gait = lh / la;
        }

    /* hit, and what he hit was hard: as long as the hero's */
    static const uint8_t same[3][2] = { { 20, 20 }, { 21, 21 }, { 104, 104 } };
    for (int i = 0; i < 3; i++) {
        const XbAnim *h = anim(H, same[i][0]), *a = anim(S, same[i][1]);
        float f, t;
        int falls = 0;                              /* (Frodo's takes him to the ground) */
        for (int k = 1; a && k < 8; k++) falls |= height(S, a, (float)a->end * (float)k / 8.0f, tmp) < 0.65f;
        if (h && a && !falls && (i < 2 || !blow(sset, S, same[i][1], 0, &f, &t)) && a->end < 1700)
            once(&plan[same[i][0]], same[i][1], 0, 0, (float)h->end, clampf((float)a->end / (float)h->end, 0.7f, 1.7f));
    }

    /* felled and up again: only both, and if he does lie between them */
    const XbAnim *f = anim(S, 27), *u = anim(S, 30), *hf = anim(H, 27), *hu = anim(H, 30), *hg = anim(H, 28), *hr = anim(H, 48);
    if (f && u && hf && hu && height(S, f, (float)f->end, tmp) < 0.5f && height(S, u, 0, tmp) < 0.5f && height(S, u, (float)u->end, tmp) > 0.7f) {
        float low = (float)f->end;                  /* he lies from then on */
        while (low > 200.0f && height(S, f, low - 50.0f, tmp) < 0.45f) low -= 50.0f;
        low = low + 150.0f < (float)f->end ? low + 150.0f : (float)f->end;
        once(&plan[27], 27, 0, 0, (float)hf->end, low / (float)hf->end);
        if (hg) once(&plan[28], 27, low, 0, (float)hg->end, 0);
        once(&plan[30], 30, 0, 0, (float)hu->end, clampf((float)u->end / (float)hu->end, 0.7f, 2.5f));
        if (hr) once(&plan[48], 30, 0, 0, (float)hr->end, clampf((float)u->end / (float)hr->end, 0.7f, 2.5f));
    }

    if (blows) {
        Blow l[3][8];
        int n[3];
        for (int i = 0; i < 3; i++) n[i] = list(&blows, l[i], 8);
        /* {the hero's, light or heavy, which of them, the slot that ends it} */
        static const uint8_t hit[8][4] = { { 55, 0, 0, 56 }, { 57, 0, 1, 58 }, { 59, 0, 2, 60 }, { 45, 1, 0, 46 }, { 47, 1, 1, 0 }, { 193, 0, 3, 194 }, { 191, 1, 2, 0 }, { 35, 1, 3, 0 } };
        for (int i = 0; i < 8; i++) {
            int k = hit[i][1];
            if (!n[k]) continue;
            Blow b = l[k][hit[i][2] % n[k]];
            const XbAnim *h = anim(H, hit[i][0]);
            float h0, h1, g0, g1;
            if (!h || !blow(hset, H, hit[i][0], 0, &h0, &h1) || !blow(sset, S, b.slot, b.n, &g0, &g1)) continue;
            /* the middle of his blow on the middle of the hero's */
            float rate = clampf((g1 - g0) / (h1 - h0), 0.8f, 1.7f), hm = (h0 + h1) * 0.5f, gm = (g0 + g1) * 0.5f;
            once(&plan[hit[i][0]], b.slot, gm, hm, h1, rate);
            const XbAnim *e = hit[i][3] ? anim(H, hit[i][3]) : NULL;
            if (!e) continue;
            float left = guest_move_tick(&plan[hit[i][0]], S, (float)h->end), own0, own1;
            const XbAnim *o = anim(S, b.slot + 1);      /* (Gandalf has his own ends: the slot after) */
            if ((float)S->anim[b.slot]->end - left < 250.0f && o && o->end < 700 && !blow(sset, S, b.slot + 1, 0, &own0, &own1))
                once(&plan[hit[i][3]], b.slot + 1, 0, 0, (float)e->end, (float)o->end / (float)e->end);
            else once(&plan[hit[i][3]], b.slot, left, 0, (float)e->end, 1.0f);
        }
        const XbAnim *a = n[2] ? anim(S, l[2][0].slot) : NULL, *h = anim(H, 24);
        if (a && h && height(S, a, (float)a->end, tmp) < 0.5f) once(&plan[24], l[2][0].slot, 0, 0, (float)h->end, 1.0f);
    }
    free(tmp);
}
