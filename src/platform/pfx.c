/* Particle effects running: C port of tools/formats/pfxsim.py's rules (see pfx.h). */
#include "pfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static float rnd01(PfxInstance *in)
{
    in->rng = in->rng * 1664525u + 1013904223u;
    return (float)(in->rng >> 8) / 16777216.0f;
}
static float rnd(PfxInstance *in, float a, float b) { return a + (b - a) * rnd01(in); }
static void rvec(PfxInstance *in, const XbPfxFunc *f, int lo, int hi, float out[3])
{
    for (int k = 0; k < 3; k++) out[k] = rnd(in, xbpfx_param(f, lo + 4 * k), xbpfx_param(f, hi + 4 * k));
}

int pfx_emitter_supported(const XbPfxEmitter *em)
{
    switch (em->emit.id) {
    case PFX_EMIT_FOUNTAIN: case PFX_EMIT_FOUNTAIN_QUAD: case PFX_EMIT_FOUNTAIN_NOPOS:
    case PFX_EMIT_FOUNTAIN_NOPOSVEL: case PFX_EMIT_ELLIPSOID: break;
    default: return 0;
    }
    return !em->s.props && em->s.rate > 0 && em->s.max_particles > 0;
}

int pfx_start(PfxInstance *in, const XbPfx *p, uint32_t effect_id, const float origin[3], uint32_t seed)
{
    memset(in, 0, sizeof *in);
    const XbPfxEffect *E = xbpfx_find(p, effect_id);
    if (!E) return -1;
    in->pfx = p; in->effect = E;
    in->rng = seed ? seed : 1;
    for (int k = 0; k < 3; k++) in->origin[k] = origin ? origin[k] : 0.0f;
    for (int i = 0; i < E->count && in->emitters < 8; i++) {
        PfxEmitterState *S = &in->em[in->emitters++];
        S->em = &p->emitter[E->first + i];
        S->cap = S->em->s.max_particles > 0 && S->em->s.max_particles < 4096 ? S->em->s.max_particles : 0;
        S->part = S->cap ? calloc((size_t)S->cap, sizeof *S->part) : NULL;
    }
    return 0;
}

void pfx_stop(PfxInstance *in)
{
    for (int i = 0; i < in->emitters; i++) free(in->em[i].part);
    memset(in, 0, sizeof *in);
}

int pfx_count(const PfxInstance *in)
{
    int n = 0;
    for (int i = 0; i < in->emitters; i++) n += in->em[i].count;
    return n;
}

static void spawn(PfxInstance *in, PfxEmitterState *S, float dt)
{
    const XbPfxSettings *s = &S->em->s;
    const XbPfxFunc *e = &S->em->emit;
    if (!s->rate || !S->part) return;
    S->acc += dt;
    int n = (int)(s->rate * S->acc);
    if (n > S->cap - S->count) n = S->cap - S->count;
    if (n <= 0) return;
    S->acc -= (float)n / s->rate;
    for (int i = 0; i < n; i++) {
        float pos[3] = { 0, 0, 0 }, vel[3] = { 0, 0, 0 };
        switch (e->id) {
        case PFX_EMIT_FOUNTAIN: case PFX_EMIT_FOUNTAIN_QUAD:
            rvec(in, e, 0x20, 0x2c, pos);
            rvec(in, e, 8, 0x14, vel);
            break;
        case PFX_EMIT_FOUNTAIN_NOPOS:
            rvec(in, e, 8, 0x14, vel);
            break;
        case PFX_EMIT_ELLIPSOID: {
            float r[3];
            rvec(in, e, 8, 0x14, r);
            float yaw = rnd(in, xbpfx_param(e, 0x20), xbpfx_param(e, 0x28)) * 3.14159265f / 180.0f;
            float pit = rnd(in, xbpfx_param(e, 0x24), xbpfx_param(e, 0x2c)) * 3.14159265f / 180.0f;
            pos[0] = xbpfx_param(e, 0x48) + r[0] * cosf(pit) * cosf(yaw);
            pos[1] = xbpfx_param(e, 0x4c) + r[1] * cosf(pit) * sinf(yaw);
            pos[2] = xbpfx_param(e, 0x50) + r[2] * sinf(pit);
            rvec(in, e, 0x30, 0x3c, vel);
            break;
        }
        case PFX_EMIT_FOUNTAIN_NOPOSVEL: break;
        default: return;
        }
        PfxParticle *P = &S->part[S->count++];
        memcpy(P->p, pos, sizeof pos);
        memcpy(P->v, vel, sizeof vel);
        float t = rnd01(in);
        for (int k = 0; k < 4; k++)
            P->col[k] = (s->colour_start[k] + (s->colour_end[k] - s->colour_start[k]) * t) / 255.0f;
        P->a0 = P->a = P->col[3];
        P->size0 = rnd(in, s->size[0], s->size[1]);
        P->size = 0;
        P->age = 0;
        P->life = rnd(in, s->lifetime[0], s->lifetime[1]);
        if (P->life <= 0) P->life = 0.001f;
        P->frame = s->frame_count ? s->frames[(int)(rnd01(in) * (s->frame_count < 8 ? s->frame_count : 8)) %
                                              (s->frame_count < 8 ? s->frame_count : 8)] : 0;
    }
}

static int has_ramps(int id)
{
    return id == PFX_TICK_GENERAL || id == PFX_TICK_GENERAL_GRAVITY || id == PFX_TICK_GENERAL_GRAVITY_NOCHANGE ||
           id == PFX_TICK_GENERAL_GRAVITY_ZGRAV;
}

static void tick(PfxInstance *in, PfxEmitterState *S, float dt)
{
    const XbPfxFunc *blk[2] = { &S->em->tick, &S->em->extra };
    int ramps = has_ramps(blk[0]->id) || has_ramps(blk[1]->id);
    for (int i = 0; i < S->count; i++) {
        PfxParticle *P = &S->part[i];
        P->age += dt;
        float f = P->age / P->life;
        for (int b = 0; b < 2; b++) {
            const XbPfxFunc *t = blk[b];
            if (has_ramps(t->id)) {
                float ai = xbpfx_param(t, 8), ao = xbpfx_param(t, 0xc), si = xbpfx_param(t, 0x10), so = xbpfx_param(t, 0x14);
                P->a = P->a0 * (ai > 0 && f < ai ? f / ai : 1.0f);
                if (f > ao) P->a = (1 - (ao < 1 ? (f - ao) / (1 - ao) : 1)) * P->a0;
                P->size = P->size0 * (si > 0 && f < si ? f / si : 1.0f);
                if (f > so) P->size = (1 - (so < 1 ? (f - so) / (1 - so) : 1)) * P->size0;
            }
            if (t->id == PFX_TICK_GENERAL_GRAVITY) {
                float acc[3];
                rvec(in, t, 0x18, 0x24, acc);
                float drag = xbpfx_param(t, 0x30);
                for (int k = 0; k < 3; k++) P->v[k] += P->v[k] * drag * dt + acc[k] * dt;
            } else if (t->id == PFX_TICK_GENERAL_GRAVITY_ZGRAV) {
                P->v[2] += xbpfx_param(t, 0x18) * dt;
            } else if (t->id == PFX_TICK_GRAVITY_QUAD) {
                for (int k = 0; k < 3; k++) P->v[k] += xbpfx_param(t, 8 + 4 * k) * dt;
            }
        }
        if (!ramps) P->size = P->size0;
        for (int k = 0; k < 3; k++) P->p[k] += P->v[k] * dt;
    }
    /* kill */
    const XbPfxFunc *k = &S->em->kill;
    int n = 0;
    for (int i = 0; i < S->count; i++) {
        const PfxParticle *P = &S->part[i];
        int dead = P->age > P->life;
        if (k->id == PFX_KILL_AGE) dead = dead || P->age > xbpfx_param(k, 8);
        else if (k->id == PFX_KILL_ALPHA) dead = dead || P->a < xbpfx_param(k, 8);
        if (!dead) S->part[n++] = *P;
    }
    S->count = n;
}

void pfx_tick(PfxInstance *in, float dt)
{
    for (int i = 0; i < in->emitters; i++) {
        PfxEmitterState *S = &in->em[i];
        if (!pfx_emitter_supported(S->em)) continue;
        spawn(in, S, dt);
        tick(in, S, dt);
    }
}
