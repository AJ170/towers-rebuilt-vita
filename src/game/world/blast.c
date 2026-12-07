/* Blasts - see blast.h.
 *
 * Arithmetic as on the Xbox: the distance is the SSE single-precision length ((x*x + y*y) +
 * z*z, sqrtss); the rest is x87, rounded to a float only where the Xbox stores one. The wave's
 * e^x is 2^(x log2 e) by frndint / f2xm1 / fscale (here: the same steps in double).
 *
 * Quirks kept: an immune object gets nothing written, so the manager's sum takes the previous
 * blast's pressure and push again (for the first blast in the list that is whatever was on the
 * Xbox's stack; here 0); the push's w is summed too (it starts at 1).
 */
#include "blast.h"
#include "gamedb.h"

#include <stdlib.h>
#include "../../platform/platform.h"
#include <math.h>
#include <string.h>

BlastManager blast_manager;
BlastHooks blast_hooks;

typedef double D;

static const BlastRecord *record(int type)
{
    return blast_db_record(type);
}

void blast_init(Blast *b)                                                    /* 0x877f0 */
{
    b->active = 0;
    b->elapsed = 0.0f;
    b->pos[0] = b->pos[1] = b->pos[2] = 0.0f;
    b->pos[3] = 1.0f;
    b->type = -1;
    b->owner = NULL;
}

void blast_update(Blast *b, float dt)                                        /* 0x87820 */
{
    if (!b->active) return;
    b->frames++;
    b->elapsed = (float)((D)dt + b->elapsed);
    const BlastRecord *r = record(b->type);
    if (r && b->elapsed > r->terminate_time) b->active = 0;
}

/* the SSE length: lanes (x*x, 0, y*y, z*z), two shuffle-adds, sqrtss */
static float sse_len(const float v[4])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return sqrtf(s);
}

int blast_apply(Blast *b, Obj *obj, const float pos[4], float *pressure, float push[4],
                float *damage)                                               /* 0x87860 */
{
    float d[4];
    for (int i = 0; i < 4; i++) d[i] = (float)((D)pos[i] - b->pos[i]);
    float dist = sse_len(d);
    const BlastRecord *r = record(b->type);
    if (!r) return 0;                               /* (a NULL record crashes the Xbox) */
    if (b->owner && (r->immune & 1) && b->owner == obj) return 0;
    if (obj) {
        uint32_t im = r->immune & 0xFF, mask = 0;
        if (im & 2) mask = 2;
        if (im & 4) mask |= 4;
        if (im & 8) mask |= 0x800000;
        if (im & 0x10) mask |= 8;
        if (mask & (1u << ((uint32_t)obj->type & 31))) return 0;
    }
    b->front = (float)((D)dist / r->speed);
    if (b->elapsed < b->front || (D)r->terminate_time + b->front < (D)b->elapsed) {
        *pressure = 0.0f;
        push[0] = push[1] = push[2] = 0.0f;
        push[3] = 1.0f;
        *damage = 0.0f;
        if (b->type == 8 && obj && (obj->flags114 & OBJ_IS_ACTOR)) obj->flags49c &= ~0x10000u;
        return 1;
    }
    D f = ((D)b->elapsed - b->front) / r->inflect_time;
    D x = f * r->pressure_decay * -1.0 * 1.44269504088896340736;
    D n = nearbyint(x);
    D e = ldexp((exp2(x - n) - 1.0) + 1.0, (int)n);
    *pressure = (float)(e * (1.0 - f) * r->peak_pressure + r->amb_pressure);
    D inv = 1.0 / (D)dist;
    float dir[4];
    for (int i = 0; i < 4; i++) dir[i] = (float)(inv * d[i]);
    float s = (float)((D)r->surface_area * *pressure);
    for (int i = 0; i < 4; i++) push[i] = (float)((D)s * dir[i]);
    *damage = (float)((D)*pressure / r->peak_pressure * r->max_damage);
    float near = dist > r->max_radius ? r->max_radius : dist;
    *damage = (float)((1.0 - (D)near / r->max_radius) * *damage);
    if (*damage > 0.0f && b->type == 8 && obj && (obj->flags114 & OBJ_IS_ACTOR) &&
        !(obj->flags49c & 0x10000u)) {
        obj->flags49c |= 0x10000u;
        if (blast_hooks.electrify) blast_hooks.electrify(obj);
        if (blast_hooks.play_sfx) {
            float at[4] = { obj->pos.x, obj->pos.y, obj->pos.z, 1.0f };
            blast_hooks.play_sfx(0x793, at);
        }
    }
    return 1;
}

/* ---- ClBlastManager ---------------------------------------------------------------------- */

void blast_manager_init(void)                                                /* 0x87d80 */
{
    memset(&blast_manager, 0, sizeof blast_manager);
    for (int i = 0; i < BLAST_POOL; i++) blast_manager.free_[blast_manager.nfree++] = i;
}

void blast_create(int type, const float pos[4], Obj *owner)                  /* 0x87ca0 */
{
    BlastManager *m = &blast_manager;
    if (m->nactive >= BLAST_POOL || m->nfree == 0) return;
    int i = m->free_[0];
    memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
    m->active[m->nactive++] = i;
    m->num_blasts++;
    Blast *b = &m->pool[i];
    blast_init(b);
    b->type = type;
    memcpy(b->pos, pos, sizeof b->pos);
    b->active = 1;
    b->owner = owner;
    int sound = 0x9aa;
    if (type == 1) sound = (blast_hooks.rand ? blast_hooks.rand() : 0) % 3 + 0x9aa;
    else if (type == 2) sound = (blast_hooks.rand ? blast_hooks.rand() : 0) % 3 + 0x9ad;
    if (blast_hooks.play_sfx) blast_hooks.play_sfx(sound, pos);
}

int blast_apply_to_pos(Obj *obj, const float pos[4], float *pressure, float push[4],
                       float *damage, float hit_pos[4], const int32_t *types)   /* 0x87b80 */
{
    BlastManager *m = &blast_manager;
    *pressure = 0.0f;
    push[0] = push[1] = push[2] = 0.0f;
    push[3] = 1.0f;
    *damage = 0.0f;
    int hit = 0;
    float p = 0.0f, v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };     /* (Xbox: stack left-overs) */
    for (int k = 0; k < m->nactive; k++) {
        Blast *b = &m->pool[m->active[k]];
        float dmg = 0.0f;
        blast_apply(b, obj, pos, &p, v, &dmg);
        if (types)
            for (const int32_t *t = types; *t != -1; t++)
                if (b->type == *t && dmg > 0.0f) {
                    memcpy(hit_pos, b->pos, sizeof b->pos);
                    hit = 1;
                    break;
                }
        *damage = dmg + *damage;
        *pressure = p + *pressure;
        for (int i = 0; i < 4; i++) push[i] = v[i] + push[i];
    }
    return hit;
}

int rate_fix, blast_due = 1, blast_takes;
float blast_taken;
void blast_manager_update(float dt)                                          /* 0x87e00 */
{
    BlastManager *m = &blast_manager;
    /* (the port's: blast_due, blast.h) */
    static float since, log_t;
    static int log_on = -1;
    if (log_on < 0) log_on = getenv("LOTR_BLAST_LOG") != NULL;
    log_t += dt;
    if (log_on && log_t >= 10.0f) {      /* (tests) */
        plat_log(PLAT_LOG_INFO, "BLAST damage taken in %.1f s: %.0f in %d takes", (double)log_t, (double)blast_taken, blast_takes);
        log_t = 0.0f; blast_taken = 0.0f; blast_takes = 0;
    }
    blast_due = 1;
    if (rate_fix) {
        since += dt;
        if (since < 1.0f / 30.0f - 0.0015f) blast_due = 0;
        else { since -= 1.0f / 30.0f; if (since > 1.0f / 30.0f) since = 0.0f; }
    }
    for (int k = 0; k < m->nactive;) {
        int i = m->active[k];
        blast_update(&m->pool[i], dt);
        if (!m->pool[i].active) {
            memmove(m->active + k, m->active + k + 1, (size_t)(m->nactive - k - 1) * sizeof *m->active);
            m->nactive--;
            m->free_[m->nfree++] = i;
            m->num_blasts--;
        } else {
            k++;
        }
    }
}
