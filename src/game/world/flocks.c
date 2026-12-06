/* Flocks - see flocks.h.
 *
 * Arithmetic as on the Xbox: x87 sums and products in double, rounded to a float where the Xbox
 * stores one; SfRandf's value is exact in the x87 (an int x 2^-31), so it is kept as a double
 * here; lengths through 0x1cc10 are SSE single precision, the others x87 square roots of x87
 * sums; the normalise is D3DXVec3Normalize (coll_normalize_xbox); the float -> int conversions
 * truncate.
 */
#include "flocks.h"
#include "collision.h"
#include "machine.h"
#include "service.h"

#include <math.h>
#include <string.h>

FlockManager flock_manager;
FlockHooks flock_hooks;
float flock_two_pi = 6.28318548f;

typedef double D;

/* the Xbox's constants */
#define K_MS     0.001f          /* 0x1702f8: ms -> s */
#define K_M      FLOCK_K_M       /* 0x1712f8: the wall margin, the steering cap, the neighbourhood */
#define K_A      FLOCK_K_A       /* 0x17429c */
#define K_HI     FLOCK_K_HI      /* 0x174690 */
#define K_LO     FLOCK_K_LO      /* 0x174694 */
#define K_S      FLOCK_K_S       /* 0x1705a4: too close (fly), the top speed */
#define K_F      FLOCK_K_F       /* 0x18ac68 */
#define K_C      FLOCK_K_C       /* 0x1706a4: centre pull (with the flock) */
#define K_CS     FLOCK_K_CS      /* 0x174698: centre pull (alone) */
#define K_R1     FLOCK_K_R1      /* 0x1706c4 */
#define K_R2     FLOCK_K_R2      /* 0x1706a8 */
#define K_P3     FLOCK_K_P3      /* 0x1742a0 */
#define K_TIM    FLOCK_K_TIM     /* 0x172554: the animation timer */
#define K_SW     FLOCK_K_SW      /* 0x170448: swimmers' wall margin */
#define K_SH     FLOCK_K_SH      /* 0x17469c */
#define K_SL     FLOCK_K_SL      /* 0x170a68: swimmers' low walls, the player distance */
#define K_PL     FLOCK_K_PL      /* 0x171938 */
#include "flocks_k.h"

static D rnd(void)              /* SfRandf (Xbox 0xf8980): exact in the x87 */
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

static int16_t ftol16(D v) { return (int16_t)(int32_t)v; }

static float sse_len(const float v[4])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return sqrtf(s);
}


/* 0x89e00: the steering capped at K_M; 1 = it was over */
static int cap(float s[4])
{
    D l = sse_len(s);
    if (!(l > (D)K_M)) return 0;
    D k = (D)K_M / l;
    for (int i = 0; i < 4; i++) s[i] = (float)(k * s[i]);
    return 1;
}

static void scale_to(float s[4], float l, float to)
{
    D k = (D)to / l;
    for (int i = 0; i < 4; i++) s[i] = (float)(k * s[i]);
}

/* one axis of the wall push: ((margin - gap) x f1) x f2, one product at a time */
static float wall(float p, float lo, float hi, float margin, D f1, D lo2, D hi2, int z_swim)
{
    if ((D)lo + margin <= (D)p) {
        if ((D)hi - margin < (D)p) {
            D v = (D)margin - ((D)hi - p);
            return z_swim ? (float)-(v * 0.5f) : (float)(v * f1 * hi2);
        }
        return 0.0f;
    }
    D v = (D)margin - ((D)p - lo);
    return z_swim ? (float)(v * 0.5f) : (float)(v * f1 * lo2);
}

void flocker_set_state(Flocker *f, int state)                              /* 0x89ad0 */
{
    if (state == f->state) return;
    f->state = state;
    float speed = (float)(rnd() * K_R1 + K_R2);
    int anim = state == 2 ? 2 : state == 1 ? 0 : 0x21;
    if (flock_hooks.set_next_anim) flock_hooks.set_next_anim(f->actor, anim, speed);
}

void flocker_tick(Flocker *f, FlockGroup *g, float ms, int swim, int solo)
{
    float dts = ms * K_MS;
    float p[4]; memcpy(p, f->pos, sizeof p);
    float old_vz = f->vel[2];
    float s[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    /* the walls */
    float m = swim ? (solo ? K_S : K_SW) : K_M;
    D f1 = swim ? (D)(solo ? K_F : K_C) : (D)K_A;
    D lo2 = swim ? (D)K_SL : (D)K_LO, hi2 = swim ? (D)K_SH : (D)K_HI;
    s[0] = wall(p[0], g->min[0], g->max[0], m, f1, lo2, hi2, 0);
    s[1] = wall(p[1], g->min[1], g->max[1], m, f1, lo2, hi2, 0);
    s[2] = swim ? wall(p[2], g->min[2], g->max[2], 2.0f, 0, 0, 0, 1) : wall(p[2], g->min[2], g->max[2], m, f1, lo2, hi2, 0);
    /* crowding */
    float dist[FLOCKERS];
    float sep = swim ? 2.0f : K_S;
    D sk1 = swim ? (D)0.5f : (D)K_F, sk2 = swim ? (D)K_SL : (D)K_LO;
    for (int k = 0; k < g->count; k++) {
        Flocker *o = g->list[k];
        if (o == f) continue;
        float d[4];
        for (int i = 0; i < 4; i++) d[i] = o->pos[i] - p[i];
        float l = sse_len(d);
        dist[k] = l;
        if (!(l < sep)) continue;
        coll_normalize_xbox(d);
        D w = -(((D)sep - l) * sk1 * sk2);
        s[0] = (float)((D)d[0] * w + s[0]);
        for (int i = 1; i < 4; i++) s[i] = (float)((D)(float)((D)d[i] * w) + s[i]);
    }
    if (swim && world.player) {   /* and the player */
        float d[4] = { world.player->pos.x - p[0], world.player->pos.y - p[1], world.player->pos.z - p[2], 1.0f - p[3] };
        float l = sse_len(d);
        if (l < K_SL) {
            coll_normalize_xbox(d);
            D w = -(((D)K_SL - l) * K_PL * K_SL);
            for (int i = 0; i < 4; i++) s[i] = (float)((D)(float)((D)d[i] * w) + s[i]);
        }
    }
    float l = sse_len(s);
    if (l > K_M) {
        scale_to(s, l, K_M);
        goto integrate;
    }
    {   /* the centre: the sums stay in the x87 */
        int n = 0;
        D c[4] = { 0.0, 0.0, 0.0, 1.0 };
        float r = swim ? 6.0f : K_M;
        for (int k = 0; k < g->count; k++) {
            Flocker *o = g->list[k];
            if (o == f || !(dist[k] < r)) continue;
            n++;
            for (int i = 0; i < 4; i++) c[i] = c[i] + o->pos[i];
        }
        if (n) {
            float inv = (float)(1.0 / (D)n);
            D kc = solo ? K_CS : K_C;
            float dx = (float)(c[0] * inv - p[0]);
            D dy = (D)(float)c[1] * inv - p[1];
            D dz = (D)(float)((D)(float)c[2] * inv) - p[2];
            float dw = (float)((D)(float)((D)(float)c[3] * inv) - p[3]);
            float cx = (float)((D)dx * kc), cy = (float)(dy * kc);
            s[0] = (float)((D)cx + s[0]);
            s[1] = (float)((D)cy + s[1]);
            s[2] = (float)(dz * kc + s[2]);
            s[3] = (float)((D)dw * kc + s[3]);
            if (cap(s)) goto integrate;
        }
    }
    if (solo) {
        if (swim) s[2] = s[2] * K_C;
        goto integrate;
    }
    {   /* the neighbours' velocity */
        int n = 0;
        float a[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float r = swim ? K_S : K_M, wmin = swim ? K_SW : K_S;
        for (int k = 0; k < g->count; k++) {
            Flocker *o = g->list[k];
            if (o == f || !(dist[k] < r)) continue;
            float w = dist[k] < wmin ? wmin : dist[k];
            n++;
            a[0] = (float)((D)w * o->vel[0] + a[0]);
            a[1] = (float)((D)w * o->vel[1] + a[1]);
            a[2] = (float)((D)(float)((D)w * o->vel[2]) + a[2]);
            a[3] = (float)((D)(float)((D)w * o->vel[3]) + a[3]);
        }
        if (n) {
            D inv = 1.0 / (D)n;
            a[0] = (float)((D)a[0] * inv - f->vel[0]);
            for (int i = 1; i < 4; i++) a[i] = (float)((D)(float)((D)a[i] * inv) - f->vel[i]);
            if (sse_len(a) > (swim ? 1.0f : 3.0f)) {
                coll_normalize_xbox(a);
                for (int i = 0; i < 4; i++) s[i] = a[i] + s[i];
            }
            if (cap(s)) goto integrate;
        }
    }
    {   /* wander */
        float rz, ry;
        if (swim) {
            rz = (float)(rnd() * K_F - K_A);
            ry = (float)(rnd() * 0.5f - 0.25f);
            s[0] = (float)((rnd() * 0.5f - 0.25f) + s[0]);
        } else {
            rz = (float)(rnd() * 4.0f - 2.0f);
            ry = (float)(rnd() * 4.0f - 2.0f);
            s[0] = (float)((rnd() * 4.0f - 2.0f) + s[0]);
        }
        s[1] = s[1] + ry;
        s[2] = s[2] + rz;
        s[3] = s[3] + 1.0f;
        l = sse_len(s);
        if (l > K_M) scale_to(s, l, K_M);
        if (swim) s[2] = s[2] * K_F;
    }
integrate:;
    {
        D k = rnd() * K_R1 + K_R2;
        D sx = (D)s[0] * dts, sy = (D)s[1] * dts;
        float sz = (float)((D)s[2] * dts), sw = (float)((D)s[3] * dts);
        float ax = (float)(sx * k);
        D ay = sy * k;
        float az = (float)((D)sz * k), aw = (float)((D)sw * k);
        f->vel[0] = (float)((D)ax + f->vel[0]);
        f->vel[1] = (float)(ay + f->vel[1]);
        f->vel[2] = (float)((D)az + f->vel[2]);
        f->vel[3] = (float)((D)aw + f->vel[3]);
        D sp = sse_len(f->vel);
        if (sp > (D)K_S) {
            D q = (D)K_S / sp;
            for (int i = 0; i < 4; i++) f->vel[i] = (float)(q * f->vel[i]);
        }
    }
    {   /* the animation: a dive, a climb, or now and then */
        float vz = f->vel[2];
        if (vz < 0.0f && old_vz > 0.0f) {
            flocker_set_state(f, 0);
            f->anim_timer = ftol16((rnd() + 1.0f) * K_TIM);
        } else if (vz > 0.0f && old_vz < 0.0f) {
            flocker_set_state(f, rnd() < 0.5f ? 1 : 2);
            f->anim_timer = ftol16((rnd() + 1.0f) * K_TIM);
        } else {
            f->anim_timer = ftol16((D)f->anim_timer - ms);
            if ((D)f->anim_timer < 0.0) {
                f->anim_timer = ftol16((rnd() + 1.0f) * K_TIM);
                D r = rnd();
                if (r < K_C) flocker_set_state(f, 0);
                else if (r < K_R1) flocker_set_state(f, 1);
                else if (r < K_P3) flocker_set_state(f, 2);
            }
        }
    }
    {   /* heading, then the move */
        float n[4]; memcpy(n, f->vel, sizeof n);
        coll_normalize_xbox(n);
        volatile float d0 = n[0] * 0.0f, d1 = n[1] * 1.0f;
        float dot = d0 + d1;
        D h = acos((D)dot);
        if (n[0] > 0.0f) h = (D)flock_two_pi - h;
        D mx = (D)dts * f->vel[0], my = (D)dts * f->vel[1];
        float mz = (float)((D)dts * f->vel[2]), mw = (float)((D)dts * f->vel[3]);
        f->pos[0] = (float)(mx + f->pos[0]);
        f->pos[1] = (float)(my + f->pos[1]);
        f->pos[2] = (float)((D)mz + f->pos[2]);
        f->pos[3] = (float)((D)mw + f->pos[3]);
        if (swim) {   /* swimmers stay between the box's floor and top */
            if (g->max[2] < f->pos[2]) f->pos[2] = g->max[2];
            if (f->pos[2] < g->min[2]) f->pos[2] = g->min[2];
        }
        f->heading = (float)h;
    }
}

/* ---- ClFlockerObj ----------------------------------------------------------------------- */

void flocker_init(Flocker *f, Obj *actor, const float a[4], const float b[4])  /* 0x899b0 */
{
    f->state = 0;
    f->actor = actor;
    f->anim_timer = ftol16(rnd() * 1000.0f + 1000.0f);
    f->solo_timer = -1;
    f->vel[0] = f->vel[1] = f->vel[2] = 0.0f;
    f->vel[3] = 1.0f;
    for (int i = 0; i < 3; i++) {
        D r = rnd();
        f->pos[i] = (float)(r * a[i] + (1.0 - r) * b[i]);
    }
    f->pos[3] = 1.0f;   /* (the Xbox leaves a stack value there) */
    f->heading = 0.0f;
    if (actor) {
        obj_set_position(actor, f->pos[0], f->pos[1], f->pos[2]);
        anim_set_facing(actor, 0.0f);
        actor->prev_pos = actor->pos;
        if (flock_hooks.set_shadows) flock_hooks.set_shadows(actor, 0);
    }
}

void flocker_place(Flocker *f)                                             /* 0x89b60 */
{
    Obj *a = f->actor;
    if (!a) return;
    obj_set_position(a, f->pos[0], f->pos[1], f->pos[2]);
    float flat = (float)sqrt((D)f->vel[0] * f->vel[0] + (D)f->vel[1] * f->vel[1]);
    float b = f->vel[2], h;
    {   /* the octant heading of (vz, flat) in the x87 (0x189f0) */
        D fa = fabs((D)flat), fb = fabs((D)b), r;
        if (flat == 0.0f && b == 0.0f) r = 0.0;
        else {
            int lt = fa < fb;
            if (0.0f < flat) {
                if (b <= 0.0f) r = lt ? fa / fb + 6.0 : (1.0 - fb / fa) + 7.0;
                else           r = lt ? (1.0 - fa / fb) + 1.0 : fb / fa;
            } else if (b <= 0.0f) {
                r = lt ? (1.0 - fa / fb) + 5.0 : fb / fa + 4.0;
            } else {
                r = lt ? fa / fb + 2.0 : (1.0 - fb / fa) + 3.0;
            }
            r = (D)3.14159274f * (D)0.25f * r;
        }
        h = (float)-r;
    }
    obj_set_rotation(a, h, 0.0f, 0.0f);
    anim_set_facing(a, f->heading);
}

/* ---- ClFlockManager --------------------------------------------------------------------- */

void flock_manager_init(void)                                              /* 0x89bf0 */
{
    FlockManager *m = &flock_manager;
    for (int g = 0; g < FLOCK_GROUPS; g++) { m->group[g].kind = 0; m->group[g].count = 0; }
    m->nfree = 0;
    for (int i = 0; i < FLOCKERS; i++) m->free_[m->nfree++] = i;
}

void flock_manager_reset(void)                                             /* 0x89c60 */
{
    FlockManager *m = &flock_manager;
    for (int g = 0; g < FLOCK_GROUPS; g++) {
        FlockGroup *gr = &m->group[g];
        if (!gr->kind) continue;
        for (int k = 0; k < gr->count; k++) {   /* back to the pool's head, one by one */
            memmove(m->free_ + 1, m->free_, (size_t)m->nfree * sizeof *m->free_);
            m->free_[0] = (int)(gr->list[k] - m->flocker);
            m->nfree++;
        }
        gr->count = 0;
        gr->kind = 0;
    }
}

int flock_request(int kind, const float min[4], const float max[4])        /* 0x89cb0 */
{
    for (int g = 0; g < FLOCK_GROUPS; g++) {
        FlockGroup *gr = &flock_manager.group[g];
        if (gr->kind) continue;
        if (kind == 0) gr->kind = 1;
        else if (kind == 1) gr->kind = 2;
        else return 0;
        memcpy(gr->min, min, sizeof gr->min);
        memcpy(gr->max, max, sizeof gr->max);
        gr->f32 = 0;
        return g + 1;
    }
    return 0;
}

void flock_add_actor(int group, Obj *actor)                                /* 0x89d50 */
{
    FlockManager *m = &flock_manager;
    if (m->nfree < 1 || group < 1 || group > FLOCK_GROUPS) return;
    Flocker *f = &m->flocker[m->free_[0]];
    memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
    FlockGroup *gr = &m->group[group - 1];
    flocker_init(f, actor, gr->min, gr->max);
    if (gr->count < FLOCKERS) gr->list[gr->count++] = f;
}

void flock_manager_update(int ms)                                          /* 0x8c340 */
{
    for (int g = 0; g < FLOCK_GROUPS; g++) {
        FlockGroup *gr = &flock_manager.group[g];
        if (!gr->kind) continue;
        int swim = gr->kind == 2;
        if (gr->kind != 1 && gr->kind != 2) continue;   /* (the Xbox would call stale pointers) */
        float prob = (float)((D)(swim ? 0.02f : 0.01f) / (D)gr->count);
        float fms = (float)ms;
        for (int k = 0; k < gr->count; k++) {
            Flocker *f = gr->list[k];
            if (f->solo_timer > 0) {
                flocker_tick(f, gr, fms, swim, 1);
                f->solo_timer = (int16_t)(f->solo_timer - (int16_t)ms);
            } else {
                flocker_tick(f, gr, fms, swim, 0);
                if (rnd() < (D)prob)
                    f->solo_timer = ftol16(rnd() * (swim ? 4000.0f : 2000.0f) + (swim ? 2000.0f : 1000.0f));
            }
            flocker_place(f);
        }
    }
}
