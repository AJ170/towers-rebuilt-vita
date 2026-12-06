/* The damage services - see service.h.
 *
 * Replaces (PS2 / Xbox handler): ClDamageService 0x252920 / 0xb8a10 (+ CreateRequest 0x252a20),
 * ClRadiusDamageService 0x252580 / 0xb8ae0 (+ CreateRequest 0x252750,
 * RemoveRequestWithSenderAndMaster 0x2526e0), ClHelmsDeepDamageService 0x252240 / 0xb8c50
 * (+ CreateRequest 0x2523b0, enable / disableDamageDetection 0x252200 / 0x2521c0),
 * ClGradualBurnService 0x252060 / 0xb89a0 (+ CreateRequest 0x2520a0). The port follows the Xbox
 * (x87 sums, the damage truncated from the unrounded sum).
 *
 * - Damage (0x1d): damage over time on the master (from the request's other object, which must
 *   stay active and collidable, +0x101 bits 4 and 6, or the request dies): rate x dt piles up;
 *   each whole point or more is dealt (ClGameObj::TakeDamage, vtable +0xa8 Xbox / +0xac PS2,
 *   with the damage kind) and the pile emptied; the rate falls by `decay` a second (an int).
 * - RadiusDamage (0x24): the master's distance from the target, squared, against `radius`
 *   (inside - or, with `outside`, beyond): every scApplyDamageInterval (1 s) the target takes
 *   amount x the time piled up; leaving the zone empties the pile.
 * - HelmsDeepDamage (0x26, 17TOP1's wall): while enabled and the game runs normally (no frozen /
 *   slowed clock, no bard song), a full HUD meter for `delay` seconds triggers the request's
 *   number on one object (every frame from then on); a meter at 3/4 or more triggers it on
 *   another every frame.
 * - GradualBurn (0x27): CActor::updateGradualBurn on its actor every frame (actor code: a hook).
 * Quirks kept: Damage's rate goes negative and keeps falling (nothing clamps it); HelmsDeep's
 * full-meter trigger repeats every frame once the delay is past.
 */
#include "service.h"

#include <string.h>

Service damage_services[0x28];
DamageHooks damage_hooks;

#define RADIUS_DAMAGE_INTERVAL 1.0f   /* scApplyDamageInterval (Xbox 0x1b12d0) */

typedef double D;

static void dmg_head(Request *r, int type)
{
    r->b0 &= 0xBF;
    r->b1 &= 0xF1;
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | type);
    r->lifetime = 0.0f;
    r->param = 0;
}

static void mark_dead(Request *r) { r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40); }

static void take_damage(Obj *o, int amount, int kind)
{
    if (damage_hooks.take_damage) damage_hooks.take_damage(o, amount, kind);
}

/* the live requests of `s` for this master / other pair are ended (die condition 1 spared) */
static void end_pair(Service *s, Obj *master, Obj *other)
{
    for (Request *q = s->head; q; q = q->next)
        if (q->master == master && q->u.damage.other == other && REQ_DIECOND(q) != 1) mark_dead(q);
}

/* ---- Damage ---------------------------------------------------------------------------- */

/* (the port's) a damage box's damage (kind 7) to the hero and his companions times this; level.c sets it per level */
float damage_hero_box_scale = 1.0f;

Request *damage_create(Obj *other, Obj *master, int32_t rate, int32_t kind, int32_t decay) /* 0x252a20 */
{
    Service *s = &damage_services[SVC_DAMAGE];
    Request *r = service_new_request(s);
    end_pair(s, master, other);
    if (!r) return NULL;
    dmg_head(r, SVC_DAMAGE);
    r->u.damage.rate = rate;
    r->u.damage.kind = kind;
    r->u.damage.decay = decay;
    r->u.damage.pile = 0.0f;
    r->u.damage.scale = kind == 7 && master && (master->type == OBJT_ACTOR1 || master->type == OBJT_ACTOR2) ? damage_hero_box_scale : 1.0f;
    r->u.damage.other = other;
    r->master = master;
    return r;
}

void damage_handle(Service *s, Request *r)                                   /* 0xb8a10 */
{
    (void)s;
    float dt = services.dt;
    Obj *o = r->u.damage.other;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) mark_dead(r);
    if (request_is_dead(r, dt)) return;
    D pile = (D)r->u.damage.rate * dt * r->u.damage.scale + r->u.damage.pile;
    r->u.damage.pile = (float)pile;
    if (1.0 <= pile) {
        take_damage(r->master, (int)pile, r->u.damage.kind);
        r->u.damage.pile = 0.0f;
    }
    r->u.damage.rate = (int32_t)((D)r->u.damage.rate - (D)r->u.damage.decay * dt);
}

/* ---- RadiusDamage ------------------------------------------------------------------------ */

Request *radius_damage_create(Obj *master, Obj *target, int32_t radius, int32_t amount, int32_t kind,
                              int outside)                                   /* 0x252750 */
{
    Service *s = &damage_services[SVC_RADIUS_DAMAGE];
    Request *r = service_new_request(s);
    end_pair(s, master, target);
    if (!r) return NULL;
    dmg_head(r, SVC_RADIUS_DAMAGE);
    r->u.radius_damage.amount = amount;
    r->u.radius_damage.kind = kind;
    r->u.radius_damage.pile = 0.0f;
    r->u.radius_damage.target = target;
    r->master = master;
    r->u.radius_damage.radius = radius;
    r->u.radius_damage.outside = (uint8_t)outside;
    return r;
}

void radius_damage_end(Obj *master, Obj *target)                             /* 0x2526e0 */
{
    end_pair(&damage_services[SVC_RADIUS_DAMAGE], master, target);
}

void radius_damage_handle(Service *s, Request *r)                            /* 0xb8ae0 */
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) return;
    Obj *t = r->u.radius_damage.target, *m = r->master;
    D dx = (D)m->pos.x - t->pos.x, dy = (D)m->pos.y - t->pos.y, dz = (D)m->pos.z - t->pos.z;
    D d2 = dx * dx + dy * dy + dz * dz;   /* (0x1bc50, left at x87 precision) */
    D rad = r->u.radius_damage.radius;
    int in_zone = r->u.radius_damage.outside ? rad < d2 : d2 <= rad;
    if (!in_zone) {
        r->u.radius_damage.pile = 0.0f;
        return;
    }
    D pile = (D)dt + r->u.radius_damage.pile;
    r->u.radius_damage.pile = (float)pile;
    if (pile < RADIUS_DAMAGE_INTERVAL) return;
    take_damage(t, (int)((D)r->u.radius_damage.amount * pile), r->u.radius_damage.kind);
    r->u.radius_damage.pile = 0.0f;
}

/* ---- HelmsDeepDamage --------------------------------------------------------------------- */

Request *helms_deep_damage_create(Obj *master, float f18, uint32_t u1c, Obj *o20, Obj *full_target,
                                  float delay, Obj *high_target)             /* 0x2523b0 */
{
    Service *s = &damage_services[SVC_HELMS_DEEP_DAMAGE];
    for (Request *q = s->head; q; q = q->next)
        if (q->master == master && REQ_DIECOND(q) != 1) mark_dead(q);
    Request *r = service_new_request(s);
    if (!r) return NULL;
    dmg_head(r, SVC_HELMS_DEEP_DAMAGE);
    r->param = 1;
    r->master = master;
    r->u.helms_deep.enabled = 1;
    r->u.helms_deep.f18 = f18;
    r->u.helms_deep.u1c = u1c;
    r->u.helms_deep.o20 = o20;
    r->u.helms_deep.full_target = full_target;
    r->u.helms_deep.delay = delay;
    r->u.helms_deep.full_time = 0.0f;
    r->u.helms_deep.full = 0;
    r->u.helms_deep.high_target = high_target;
    return r;
}

/* enable / disableDamageDetection: the service's first request of this type (0x252200 /
 * 0x2521c0) */
void helms_deep_damage_detection(int on)
{
    for (Request *q = damage_services[SVC_HELMS_DEEP_DAMAGE].head; q; q = q->next)
        if (REQ_TYPE(q) == SVC_HELMS_DEEP_DAMAGE) {
            q->u.helms_deep.enabled = (uint8_t)(on != 0);
            return;
        }
}

void helms_deep_damage_handle(Service *s, Request *r)                        /* 0xb8c50 */
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt) || !r->u.helms_deep.enabled) return;
    if (damage_hooks.clock_paused && damage_hooks.clock_paused()) return;
    if (damage_hooks.bard_playing && damage_hooks.bard_playing()) return;
    int cur = damage_hooks.meter_now ? damage_hooks.meter_now() : 0;
    int max = damage_hooks.meter_max ? damage_hooks.meter_max() : 1;
    if (cur < max) {
        r->u.helms_deep.full = 0;
        r->u.helms_deep.full_time = 0.0f;
    } else if (!r->u.helms_deep.full) {
        r->u.helms_deep.full = 1;
        r->u.helms_deep.full_time = 0.0f;
    } else {
        D t = (D)dt + r->u.helms_deep.full_time;
        r->u.helms_deep.full_time = (float)t;
        if (r->u.helms_deep.delay <= t) msg_trigger(r->u.helms_deep.full_target, r->param);
    }
    cur = damage_hooks.meter_now ? damage_hooks.meter_now() : 0;
    max = damage_hooks.meter_max ? damage_hooks.meter_max() : 1;
    if ((D)0.75f <= (D)cur / (D)max) msg_trigger(r->u.helms_deep.high_target, r->param);
}

/* ---- GradualBurn ------------------------------------------------------------------------- */

Request *gradual_burn_create(Obj *master, Obj *actor)                        /* 0x2520a0 */
{
    Request *r = service_new_request(&damage_services[SVC_GRADUAL_BURN]);
    if (!r) return NULL;
    dmg_head(r, SVC_GRADUAL_BURN);
    r->param = 1;
    r->master = master;
    r->u.gradual_burn.actor = actor;
    return r;
}

void gradual_burn_handle(Service *s, Request *r)                             /* 0xb89a0 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    if (damage_hooks.update_gradual_burn) damage_hooks.update_gradual_burn(r->u.gradual_burn.actor);
}

void damage_services_register(void)
{
    static const struct { int slot; void (*h)(Service *, Request *); const char *name; } S[] = {
        { SVC_DAMAGE, damage_handle, "ClDamageService" },
        { SVC_RADIUS_DAMAGE, radius_damage_handle, "ClRadiusDamageService" },
        { SVC_HELMS_DEEP_DAMAGE, helms_deep_damage_handle, "ClHelmsDeepDamageService" },
        { SVC_GRADUAL_BURN, gradual_burn_handle, "ClGradualBurnService" },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        damage_services[S[i].slot] = (Service){ .handle = S[i].h, .name = S[i].name };
        services.services[S[i].slot] = &damage_services[S[i].slot];
    }
}
