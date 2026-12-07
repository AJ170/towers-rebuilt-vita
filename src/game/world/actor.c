/* CActor (see actor.h). Written from the PS2 functions and checked against the Xbox. */
#include "actor.h"
#include "player/versus.h"
#include "brain.h"
#include "gamedata.h"
#include "heroes.h"
#include "gamedb.h"
#include "gameobj.h"
#include "machine.h"
#include "progression.h"
#include "pickup.h"
#include "projectile.h"
#include "../player/player.h"
#include "../camera/camera.h"

#include <float.h>
#include <math.h>
#include <string.h>
#include "service.h"
#include "pathmap.h"
#include "scene.h"
#include "blast.h"
#include "../anim/animobj.h"
#include "../anim/animstate.h"
#include "../anim/controller.h"
#include "inputs.h"

ActorHooks actor_hooks;
uint8_t actor_player_invulnerable;
int32_t actor_player_fire_hits;
Obj *actor_closest_attacker;
float actor_closest_timer, actor_closest_dist;

/* the character's bones of a kind (CAnimObj::getBoneIndices 0x86bc0) */
static const uint32_t *bones_of(const Obj *o, int kind, uint32_t *n)
{
    *n = 0;
    if (!o->anim_ctl || !o->anim_ctl->fig || !o->anim_ctl->fig->set) return NULL;
    return anim_set_bone_index(o->anim_ctl->fig->set, kind, n);
}

void actor_end_flames(Obj *o)
{
    if (!o->burning) return;
    uint32_t n;
    if (bones_of(o, 7, &n)) {
        if (n > 8) n = 8;
        for (uint32_t i = 0; i < n; i++)
            if (actor_hooks.flame_stop) actor_hooks.flame_stop(o, o->flames[i]);
    }
    o->burning = 0;
}

void actor_burst_into_flames(Obj *o, float seconds, int particle)
{
    if (o == world.player || o->enemy_id == 0x21 || o->enemy_id == 0x0b || o->enemy_id == 0x5e)
        return;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    if (o->burning) actor_end_flames(o);
    if (o->anim_state) anim_state_input(o->anim_state, INP_IGNITE);
    uint32_t n;
    const uint32_t *b = bones_of(o, 7, &n);
    if (b) {
        if (n > 8) n = 8;
        for (uint32_t i = 0; i < n; i++)
            o->flames[i] = actor_hooks.flame_start ? actor_hooks.flame_start(o, particle, (int)b[i]) : 0;
    }
    o->burning = 1;
    if (0.0f < seconds) timer_create(o, 0x37, seconds, 1);
}

int actor_apply_damage(Obj *o, int amount, int kind)
{
    if (((o->flags100 & 1) && kind != 6) || (o == world.player && actor_player_invulnerable) || versus_spared(o))
        return 1000;
    if (versus_on && amount > 0 && (amount = versus_blow(o, amount)) < 1) return o->health;      /* (the port's Versus: its rules for a blow) */
    /* the difficulty: bad guys (type 3) take the bad-guy multiplier, everyone else the
     * good-guy one; cut toward zero, but a hit of at least 1 stays at least 1 */
    double mult = o->type == 3 ? gcfg_bad_guy_mult() : gcfg_good_guy_mult();
    float scaled = (float)(mult * (double)amount);
    int dmg = (int)scaled;
    if (amount < 1) {
        if (dmg < 1) goto fire;
    } else if (dmg < 1) {
        dmg = 1;
    }
    if (o == world.player && gcfg_impossible()) dmg = gcfg_impossible_blow(o->health, actor_get_max_health(o), dmg);
    if (o == world.player && actor_hooks.player_hurt_shake) actor_hooks.player_hurt_shake();
fire:
    if (kind == 7) {   /* fire: the character catches it */
        float seconds = 15.0f;
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        if (e) seconds = e->fire_duration;
        actor_burst_into_flames(o, seconds, 3);
        if (o == world.player) {
            if (--actor_player_fire_hits < 1) {
                if (o->anim_state) anim_state_input(o->anim_state, INP_TAKEDAMAGE);
                actor_player_fire_hits = 10;
            }
        } else if (o->anim_state) {
            anim_state_input(o->anim_state, INP_TAKEDAMAGE);
        }
    }
    int h = gameobj_apply_damage(o, dmg, kind);
    if (h < 1) {
        if (o->type == 2) {
            if (actor_hooks.death_camera) actor_hooks.death_camera(o);
            return h;
        }
        if (o->type == 3 && o->lock_target == world.player) o->cliff_cam = 1;
    }
    return h;
}

/* Ressurect (Xbox 0x80e50, PS2 0x120640) */
void actor_ressurect(Obj *o)
{
    Brain *b = o->brain;
    if (o->enemy_id != -1) {   /* a new size: 1 +- half the record's variance */
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
        double r = (double)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
        if (e && o->anim_ctl && o->anim_ctl->fig) {
            double v = e->size_variance;
            o->anim_ctl->fig->root_scale = (float)(r * v - v * 0.5 + 1.0);
        }
    }
    o->lock_target = NULL;
    o->struck_by = NULL;
    o->cliff_cam = 0;
    o->kill_counted = 0.0f;
    if (b) {
        if (o->flags49c & 7) brain_pause(b);
        else brain_unpause(b);
    }
    o->flags49c = (o->flags49c & 0xfff8c31fu) | 0x8000u;
    if (b) b->delay_time = -1.0f;
    if (o->anim_state) o->anim_state->inputs &= ~PERSISTENT_ANIMINPUTS;
    if (b) b->ctrl.inputs &= ~PERSISTENT_BRAININPUTS;
    if (o->anim_state) anim_state_input(o->anim_state, INP_RESSURECT);
    if (b) brain_ctrl_input(&b->ctrl, INP_RANGE_2FAR);
    o->flags101 &= 0x7f;
    obj_set_alpha(o, 1.0f);
    o->pathroom_req = obj2pathroom_create(o, 0);
    uint32_t mask;
    if (o->type == 1) mask = player_state.true_world_col ? 0x81800086u : 0x8180008eu;
    else mask = player_state.true_world_col ? 0x0080008cu : 0x0080008eu;
    obj2world_create(o, mask, 0);
    if (b) {
        brain_force_target(b, NULL);
        if (o->motion) motion_facez(o->motion, b->goto_pos, o->turn_speed, o->turn_speed + o->turn_speed, 0);
        ai_brain_request(SVC_DETECT_TARGET, b, 0);
        ai_brain_request(SVC_RANGE, b, 0);
    }
    gameobj_ressurect(o);
    /* what hangs on its bones: objects that come back with it, particles that end */
    struct AnimController *c = o->anim_ctl;
    for (int i = 0; c && i < c->nattach; i++) {
        Obj *a = c->attach[i].obj;
        if (!a) continue;
        if ((a->flags114 & OBJ_IS_GAME) && actor_hooks.attachment_ressurect) actor_hooks.attachment_ressurect(a);
        if ((a->flags114 & OBJ_IS_PARTICLE) && actor_hooks.particle_kill) actor_hooks.particle_kill(a);
    }
    o->blast_launched = 0;
    o->f3b0 = 0;
    if (o->type == 3) {   /* an enemy (back) in the level */
        int h = gcfg_hero();
        if (h >= 1 && h <= 4) gcfg_stats(h)->enemies_spawned++;
    }
    if (b) b->alert_time = 0.0f;
}

void actor_end_shield_flame(Obj *o, int drop)
{
    uint32_t n;
    const uint32_t *b = bones_of(o, 1, &n);
    if (b && n) {
        if (o->shield_flame && actor_hooks.flame_stop) actor_hooks.flame_stop(o, o->shield_particle);
        struct AnimController *c = o->anim_ctl;
        if (drop) {
            for (int i = 0; i < c->nattach;) {
                Obj *a = c->attach[i].obj;
                if ((int)(int16_t)c->attach[i].bone == (int)b[0] && a && (a->flags114 & OBJ_IS_PROJECTILE)) {
                    anim_ctl_detach(c, a);   /* the last one fills the gap: look at i again */
                    msg_defer_simple(MSG_TRIGGER, a, NULL, 0);
                } else {
                    i++;
                }
            }
        }
    }
    o->shield_flame = 0;
}

/* Die (Xbox 0x838e0, PS2 0x120a80) */
void actor_die(Obj *o)
{
    Brain *b = o->brain;
    if (o == actor_closest_attacker) {   /* timer 100, then clearAttackNotifyData(0) */
        actor_closest_timer = 0.0f;
        actor_closest_dist = 1e8f;
        actor_closest_attacker = NULL;
    }
    services_kill_owned_by(o, 0);
    if (b) brain_set_target(b, NULL, 0.0f, 0, 0.0f);
    struct AnimController *c = o->anim_ctl;
    for (int i = 0; c && i < c->nattach; i++) services_kill_owned_by(c->attach[i].obj, 0);
    if (o->motion) motion_stop_all(o->motion);
    if (b) brain_ctrl_clear_input(&b->ctrl, 0x2e);
    gameobj_die(o);
    if (o->type == 3) {
        gameobj_drop_pickup(o);
    } else if (o == world.player && !versus_on) {   /* (Versus: a round's end, not the mission's) */
        if (actor_hooks.player_death) actor_hooks.player_death(o);
    }
    actor_end_flames(o);
    actor_end_shield_flame(o, 1);
    actor_end_gradual_burn(o);
}

/* ---- StruckBackAngleCalc (Xbox 0x82790), the x87's precision kept where it keeps it ---- */
typedef double D;
float actor_two_pi = 6.2831855f;

static uint32_t rd32u(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* the animation set's recoil axes (0x256b0): two bytes, 0-5 = +x +y +z -x -y -z */
static const uint8_t *recoil_axes(const uint8_t *set)
{
    const uint8_t *p = set + rd32u(set + 8);
    p += rd32u(p + 0x14);
    uint32_t o = rd32u(p + 0x3c);
    return o ? p + o : NULL;
}

static void quat_axis_angle(float q[4], float angle, const float axis[3])   /* 0xf8340 */
{
    D s = sin((D)angle * 0.5);
    q[0] = (float)(s * axis[0]);
    q[1] = (float)(axis[1] * s);
    q[2] = (float)(axis[2] * s);
    q[3] = (float)cos((D)angle * 0.5);
}

static void quat_product(float o[4], const float p[4], const float q[4])     /* 0xf87b0 / 0xf8420 */
{
    float r0 = (q[3] * p[0] + q[1] * p[2] + p[3] * q[0]) - q[2] * p[1];
    float r1 = (q[2] * p[0] + p[3] * q[1] + q[3] * p[1]) - q[0] * p[2];
    float r2 = (p[1] * q[0] + p[3] * q[2] + q[3] * p[2]) - q[1] * p[0];
    float r3 = ((q[3] * p[3] - p[0] * q[0]) - p[1] * q[1]) - q[2] * p[2];
    o[0] = r0; o[1] = r1; o[2] = r2; o[3] = r3;
}

static void quat_slerp(const float a[4], const float b[4], float t, float out[4])   /* 0xf8680 */
{
    float d = a[0] * b[0] + (b[3] * a[3] + a[1] * b[1] + a[2] * b[2]);
    float c[4] = { b[0], b[1], b[2], b[3] };
    if (!(0.0f <= d)) {
        d = -d;
        for (int i = 0; i < 4; i++) c[i] = -b[i];
    }
    D s0, s1;
    if (1.0f - d <= 1e-6f) {
        s0 = 1.0 - (D)t;
        s1 = t;
    } else {
        float th = (float)acos((D)d);
        float inv = (float)(1.0 / sin((D)th));
        s0 = sin((1.0 - (D)t) * th) * inv;
        s1 = sin((D)th * t) * inv;
    }
    out[0] = (float)(s1 * c[0] + s0 * a[0]);
    out[1] = (float)(s1 * c[1] + s0 * a[1]);
    out[2] = (float)(s1 * c[2] + s0 * a[2]);
    out[3] = (float)(s0 * a[3] + s1 * c[3]);
}

static float heading_x87(D p1, D p2)   /* 0x189f0 (its arguments as it takes them) */
{
    if (p2 == 0.0 && p1 == 0.0) return 0.0f;
    D a = p2 < 0.0 ? -p2 : p2, b = p1 < 0.0 ? -p1 : p1, h;
    int lt = a < b;
    if (0.0 < p2) {
        if (p1 <= 0.0) h = lt ? a / b + 6.0 : (1.0 - b / a) + 7.0;
        else h = lt ? (1.0 - a / b) + 1.0 : b / a;
    } else if (p1 <= 0.0) {
        h = lt ? (1.0 - a / b) + 5.0 : b / a + 4.0;
    } else {
        h = lt ? a / b + 2.0 : (1.0 - b / a) + 3.0;
    }
    return (float)((D)6.2831855f * 0.125 * h);
}

void actor_struck_back_update(Obj *o, float dt)
{
    float *q = o->struck_quat;
    float t = dt + o->struck_time;
    float prev[4] = { q[0], q[1], q[2], q[3] };
    o->struck_time = t;
    float k = 0.0f;
    const uint8_t *ax = NULL;
    if (o->flags101 & 0x80) {
        int go = 1;
        if (0.15f < t) {
            if ((D)t < (D)0.4f + (D)0.15f) {
                float f = (float)((((D)0.4f + (D)0.15f) - t) / (D)0.4f);
                k = f * f;
                if (k == 0.0f && !o->parent) go = 0;
            } else if (!o->parent) {
                go = 0;
            }
        } else {
            float f = t / 0.15f;
            k = f * f;
            if (k == 0.0f && !o->parent) go = 0;
        }
        if (go && o->anim_ctl && o->anim_ctl->fig && o->anim_ctl->fig->set)
            ax = recoil_axes(o->anim_ctl->fig->set);
    }
    if (!ax) {   /* 0xf8380: no rotation */
        q[0] = q[1] = 0.0f;
        q[2] = 0.0f;
        q[3] = 1.0f;
        return;
    }
    static const float units[6][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 },
                                       { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } };
    float a[3] = { 1, 0, 0 }, b[3] = { 0, 1, 0 };
    if (ax[0] < 6) memcpy(a, units[ax[0]], sizeof a);
    if (ax[1] < 6) memcpy(b, units[ax[1]], sizeof b);
    float c[3] = { b[2] * a[1] - a[2] * b[1], b[0] * a[2] - a[0] * b[2], a[0] * b[1] - b[0] * a[1] };
    float q1[4], q2[4];
    quat_axis_angle(q1, k * o->struck_twist, c);
    quat_axis_angle(q2, k * o->struck_tilt, a);
    quat_product(q, q2, q1);
    Brain *br = o->brain;
    if ((o->flags49c & 0x20000u) && br && br->target) {
        const Obj *tg = br->target;
        float h = heading_x87((D)(tg->pos.x - o->pos.x), (D)(o->pos.y - tg->pos.y));
        float l = actor_two_pi * 0.24f;
        if (h <= l || 3.1415927f < h) {
            l = h;
            if (3.1415927f < h && h < actor_two_pi * 0.76f) l = actor_two_pi * 0.76f;
        }
        /* the original builds the lean about the second axis and multiplies it into a
         * scratch rotation, never into the result: only the speed limit below takes effect */
        float q3[4];
        quat_axis_angle(q3, l, b);
        (void)q3;
        if (dt != 0.0f) {
            float d0 = q[0] - prev[0], d1 = q[1] - prev[1], d2 = q[2] - prev[2], d3 = q[3] - prev[3];
            float speed = sqrtf(d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3) / dt;
            if (10.0f < speed) {
                float cur[4] = { q[0], q[1], q[2], q[3] };
                quat_slerp(prev, cur, 10.0f / speed, q);
            }
        }
    }
}

/* ---- Update (Xbox 0x843f0, PS2 0x1255e0) ------------------------------------------------ */
uint8_t world_sector_off[256];
uint8_t actor_breathing;
uint32_t actor_ticks;
float actor_clock;

static void track_room(Obj *o)
{
    PathMap *pm = &pathmap;
    int was = o->room;
    const float *p = &o->pos.x;
    PathRoom *r = pathmap_get_room(pm, o->room);
    if (!r) {
        o->room = pathmap_which_room(pm, p);
    } else {
        /* from where the MotionManager saw it last (PS2 +0x130 / Xbox +0x140 is its position:
         * the manager sits inside CActor at +0x120 / +0x130) */
        float from[4] = { o->prev_pos.x, o->prev_pos.y, o->prev_pos.z, 1.0f };
        if (o->motion) memcpy(from, o->motion->pos, sizeof from);
        o->room = room_collide_doors(pm, r, from, p);
        if (!room_point_in(pathmap_get_room(pm, o->room), p) &&
            (o->flags101 & 0x08) && (o->flags101 & 0x10) && (o->flags101 & 0x40))
            o->room = pathmap_which_room(pm, p);
    }
    if (o->room >= 0) room_occupy(pathmap_get_room(pm, o->room), o);
    if (o->room != was) o->flags110 |= 1;
}

void actor_update(Obj *o, float dt)
{
    int on = 1;
    if (!o->script_controlled) on = !world_sector_off[o->coll ? (o->coll->scene_word >> 16) & 0xff : 0];
    o->flags101 = (uint8_t)((o->flags101 & ~0x20) | (on ? 0x20 : 0));
    o->flags49c = (o->flags49c & ~ACTOR_ON_SCREEN) | (o->flags101 & 0x80 ? ACTOR_ON_SCREEN : 0u);
    if (!(o->flags101 & 0x20)) return;
    if (o->flags101 & 0x10) {
        int checked = 1;
        if ((!o->parent || !(o->parent->flags114 & OBJ_IS_ACTOR)) && o->coll && coll_world)
            o->coll->scene_word = scene_tick(coll_world, o->coll, &checked);
        o->flags101 = (uint8_t)((o->flags101 & ~0x40) | (checked ? 0x40 : 0));   /* vtable +0x34 */
    }
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    o->alive_time = dt + o->alive_time;
    actor_struck_back_update(o, dt);
    if (0.0f <= o->fall_timer) {
        float t = o->fall_timer - dt;
        o->fall_timer = t;
        if (t < 0.0f) { o->flags49c |= ACTOR_ON_GROUND; o->fall_timer = -1.0f; }
    }
    if (0.0f <= o->stand_up_timer) {
        float t = o->stand_up_timer - dt;
        o->stand_up_timer = t;
        if (t < 0.0f) { o->flags49c &= ~ACTOR_ON_GROUND; o->stand_up_timer = -1.0f; }
    }
    if ((o->flags101 & 0x80) && !o->script_controlled && actor_breathing && 0 < o->health) {
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        if (e) {
            float t = dt + o->breath_time;
            o->breath_time = t;
            if (e->breath_frequency < t) {
                o->breath_time = 0.0f;
                uint32_t n;
                if (actor_breathing && bones_of(o, 8, &n) && n && actor_hooks.breath)
                    actor_hooks.breath(o, e->breath_particle);
            }
        }
    }
    actor_ticks++;
    o->flags100 |= 0x10;
    track_room(o);
    if (o->motion) motion_update(o->motion);
    if (0 < o->arrow_count && o->anim_state) anim_state_input(o->anim_state, INP_ARROWS);
    if ((o->flags49c & 0x800) && o->anim_state) anim_state_input(o->anim_state, INP_DEEP_WATER);
    Brain *b = o->brain;
    if (!o->is_flocker && !o->script_controlled && !(b && (b->flags >> 16 & 1)) && o->anim_state)
        anim_state_update(o->anim_state, dt);
    if (b) brain_update(b, dt);
    if ((o->flags100 & 0x10) && actor_hooks.update_bounds) actor_hooks.update_bounds(o);
    animobj_update(o, dt);
    if (!o->no_blast && !o->script_controlled) {
        float p[4] = { o->pos.x, o->pos.y, 3.0f + o->pos.z, 1.0f };   /* (w: the position's 0 + 1) */
        float pressure = 0.0f, damage = 0.0f, push[4], hit[4];
        static const int32_t types[] = { 9, 10, -1 };
        int hurt = blast_apply_to_pos(o, p, &pressure, push, &damage, hit, types);
        if (0.0f < damage && blast_due) {
            blast_taken += damage; blast_takes++;
            int dramatic = hurt && o->type != 2 && o != world.player && !(o->flags100 & 4);
            if (!dramatic) actor_struck_by_explosion(o, (int)damage, pressure, push);
            else actor_struck_by_explosion_launch(o, push, hit);
        }
    }
    if (!o->script_controlled) {
        if (actor_hooks.check_pickups) actor_hooks.check_pickups(o);
        if (o->burning) {
            const EnemyRecord *e = enemy_db_record(o->enemy_id);
            if (e && e->fire_interval + o->last_burn < actor_clock) {
                obj_apply_damage(o, e->fire_damage, 0);
                o->last_burn = actor_clock;
            }
        }
    }
    if (o->light != -1 && actor_hooks.move_light) actor_hooks.move_light(o, o->light);
    if (o->parent && (o->parent->flags114 & OBJ_IS_ACTOR) && o->coll && o->parent->coll)
        o->coll->bound = o->parent->coll->bound;
}

/* ---- HandleMessage (Xbox 0x85340, PS2 0x11f350) ----------------------------------------- */

static void combo_one(Obj *t, void *ctx)
{
    const float *a = ctx;   /* pos[4], radius, damage */
    if (!(t->flags114 & OBJ_IS_ACTOR) || !(t->flags101 & 0x10) || !(t->flags101 & 0x40)) return;
    if (!(0 < t->health) || (t->flags49c & ACTOR_ON_GROUND)) return;
    float dx = a[0] - t->pos.x, dy = a[1] - t->pos.y, dz = a[2] - t->pos.z;
    if (!(dx * dx + dy * dy + dz * dz < a[4] * a[4])) return;
    float dir[4] = { t->pos.x - a[0], t->pos.y - a[1], t->pos.z - a[2], 1.0f - a[3] };
    coll_normalize_xbox(dir);
    msg_struck_by_weapon(t, NULL, world.player, a, dir, (int)a[5], 4, -1, 1);
}

void actor_combo_end_damage(const float pos[4], float radius, int damage)
{
    float a[6] = { pos[0], pos[1], pos[2], pos[3], radius, (float)damage };
    world_foreach(1u << 3, combo_one, a);
}

/* the push away from `from` (or the brain's goto point): 0x80c00 / BumpBackByObj 0x80ce0 */
static void bump_dir(const Obj *o, const Obj *from, float d[4])
{
    const float *p = from ? &from->pos.x : o->brain->goto_pos;
    float pw = from ? 1.0f : o->brain->goto_pos[3];
    d[0] = o->pos.x - p[0];
    d[1] = o->pos.y - p[1];
    d[2] = 0.0f;
    d[3] = 1.0f - pw;
}

static void bump(Obj *o, const Obj *from)
{
    float d[4];
    bump_dir(o, from, d);
    coll_normalize_xbox(d);
    for (int k = 0; k < 4; k++) d[k] *= o->bump_speed;
    if (o->motion) motion_bump(o->motion, d, 1.0f);
}

static void bump_back(Obj *o, const Obj *from, float seconds)
{
    float d[4];
    bump_dir(o, from, d);
    float dist = sqrtf(d[0] * d[0] + d[1] * d[1]);
    coll_normalize_xbox(d);
    float r = 15.0f;
    if (from && (from->flags114 & OBJ_IS_ACTOR)) {
        int id = from->enemy_id;
        if (id == 4) r = 30.0f;
        else if (id == 0x1d || id == 0x2b || id == 5) r = 20.0f;
    }
    if (r <= dist) return;
    float f = (r - dist) * 1.25f;
    for (int k = 0; k < 4; k++) d[k] *= f;
    if (o->motion) motion_bump(o->motion, d, seconds);
}

static void footstep(Obj *o, Msg *m, int left)
{
    if (!o->ground_tri) return;
    if (actor_hooks.footstep) actor_hooks.footstep(o, o->ground_tri, m->trig.value, left, m->trig.vec);
    actor_footstep_particles(o, m->trig.vec, left);
}

static void data_trigger(Obj *o, Msg *m)
{
    const uint8_t *d = m->trig.data;
    if (!d) return;
    int32_t i4;
    float f4, f8, fc, f10, f14;
    memcpy(&i4, d + 4, 4); memcpy(&f4, d + 4, 4); memcpy(&f8, d + 8, 4); memcpy(&fc, d + 0xc, 4);
    memcpy(&f10, d + 0x10, 4); memcpy(&f14, d + 0x14, 4);
    switch (d[0]) {
    case 0:   /* fire (message 0x11); the player only with the ranged lock */
        if (o != world.player || player_state.ranged_lock) msg_handle_now(MSG_PREP_PROJECTILE, o, o);
        break;
    case 1: {   /* message 0x12 with the record's number, at once */
        Msg n;
        memset(&n, 0, sizeof n);
        n.type = 0x12;
        n.sender = n.target = o;
        n.i0c = i4;
        if (o->cls && o->cls->handle_message) o->cls->handle_message(o, 0x12, &n);
        break;
    }
    case 2: {   /* a particle at the point, through the matrix of what hangs on the bone */
        float p[4] = { f8, fc, f10, 1.0f };
        struct AnimController *c = o->anim_ctl;
        for (int i = 0; c && i < c->nattach; i++)
            if ((int)(int16_t)c->attach[i].bone == (int)m->trig.value) {
                const Obj *a = c->attach[i].obj;
                float q[4];
                for (int k = 0; k < 4; k++)
                    q[k] = a->matrix[0][k] * f8 + a->matrix[1][k] * fc + a->matrix[2][k] * f10 + a->matrix[3][k];
                memcpy(p, q, sizeof p);
                break;
            }
        static const float up[4] = { 0, 0, 0, 1 };
        if (actor_hooks.trigger_particle) actor_hooks.trigger_particle(o, i4, p, up);
        break;
    }
    case 3: {
        int frames;
        memcpy(&frames, &f10, 4);
        if (actor_hooks.camera_shake) actor_hooks.camera_shake(o, f4, f8, fc, frames);
        break;
    }
    case 5:
    case 9:   /* a particle at the character (9: at a point turned by its rotation; hook) */
        if (actor_hooks.trigger_particle) {
            float p[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f }, r[4] = { o->rot.x, o->rot.y, o->rot.z, 0.0f };
            if (d[0] == 9) { p[0] = f8; p[1] = fc; p[2] = f10; }
            actor_hooks.trigger_particle(o, i4, p, r);
        }
        break;
    case 6:
    case 7:
        if (world.player) {
            float p[4] = { world.player->pos.x, world.player->pos.y, world.player->pos.z, 1.0f };
            actor_combo_end_damage(p, 7.5f, 50);
        }
        break;
    case 8:   /* the rumble: full, or fading with the distance from the player */
        if (0.0f < fc) {
            float strength = 0.0f;
            if (f10 <= 0.0f) {
                strength = f8;
            } else if (world.player) {
                float dx = o->pos.x - world.player->pos.x, dy = o->pos.y - world.player->pos.y,
                      dz = o->pos.z - world.player->pos.z;
                double dd = sqrt((double)dx * dx + (double)dy * dy + (double)dz * dz);
                if (dd < f10) strength = (float)(dd / f10 * f14 + (1.0 - dd / f10) * f8);
            }
            if (0.0f < strength && actor_hooks.rumble) actor_hooks.rumble(i4 != 0, strength, fc);
        }
        break;
    }
}

void actor_handle_message(Obj *o, int type, Msg *m)
{
    if (o->is_flocker) return;
    Brain *b = o->brain;
    type &= 0xffff;
    if (o->script_controlled) {   /* under script control */
        if (type == MSG_SPAWN) {
            actor_ressurect(o);
        } else if (type == MSG_ANIM_TRIGGER) {
            int k = m->trig.kind;
            if (k == 1) {
                const AnimStateController *c = o->anim_state;
                if (o == world.player && c && c->machine) {
                    const AnimState *st = c->state >= 0 && c->state < MACHINE_MAX ? c->machine->states[c->state] : NULL;
                    int anim = st ? st->anim : 0;
                    if (anim == m->trig.anim || anim == 0x3e9 || anim == 0x3ea ||
                        ((anim == 0x3ec || anim == 0x3eb) && c->parry_anim == m->trig.anim) || c->wait)
                        anim_state_input(o->anim_state, INP_LOOPED);
                }
            } else if ((k == 4 || k == 5) && (o->flags49c & 0x8000)) {
                footstep(o, m, k == 4);
            }
        }
        if (type < 0x27 && b) brain_handle_message(b, type, m);
        return;
    }
    switch (type) {
    case MSG_TRIGGER:
        if (m->i0c == 0x37) {
            if (o->burning) actor_end_flames(o);
        } else if (m->i0c == 0x39 && o->shield_flame) {
            msg_handle_now(MSG_BREAK_SHIELD, o, NULL);
            actor_end_shield_flame(o, 1);
        }
        break;
    case MSG_SPAWN:
        actor_ressurect(o);
        break;
    case MSG_WEAPON_COLLIDE:
        actor_struck(o, m);
        break;
    case MSG_RECOIL:
        if (o->anim_state) anim_state_input(o->anim_state, INP_RECOIL);
        break;
    case MSG_OBJECT_COLLIDE:
        obj_set_position(o, m->coll_pos[0], m->coll_pos[1], m->coll_pos[2]);
        break;
    case MSG_KILLING_BLOW: {
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        uint8_t no_award = e ? e->ignore_killing_blow_msg : 0;
        if (o->cliff_cam && o->kill_counted == 0.0f && !no_award) {
            if (actor_hooks.killed_by_player) actor_hooks.killed_by_player(o);
            o->kill_counted = 1.0f;
        }
        break;
    }
    case MSG_COLLIDED:
        obj_set_position(o, m->coll_pos[0], m->coll_pos[1], m->coll_pos[2]);
        if (m->coll_tri) {
            o->ground_tri = m->coll_tri;
            if (actor_hooks.ground_tint) actor_hooks.ground_tint(o, m->coll_tri, m->coll_pos);
        }
        break;
    case MSG_ANIM_TRIGGER:
        switch (m->trig.kind) {
        case 3: data_trigger(o, m); break;
        case 4: footstep(o, m, 1); break;
        case 5: footstep(o, m, 0); break;
        case 6:
            if (actor_hooks.trigger_sound) actor_hooks.trigger_sound(o, m->trig.sound, m->trig.sound_word, m->trig.volume);
            break;
        case 7:
            if (o->ground_tri && actor_hooks.shuffle) actor_hooks.shuffle(o, o->ground_tri);
            break;
        case 8:
            if (o->ground_tri && actor_hooks.bodyfall) actor_hooks.bodyfall(o, o->ground_tri);
            break;
        case 9:
            if (actor_hooks.bone_particle) actor_hooks.bone_particle(o, m->trig.sound, m->trig.vec, (int)m->trig.value);
            break;
        }
        break;
    case 0x2f:   /* off what it was attached to */
        if (o->flags102 & 1) {
            o->flags102 &= ~1;
            o->parent = NULL;
        }
        break;
    case MSG_SET_BRAIN_MACHINE:   /* a new brain machine: the sender field carries it, +0x0c the state */
        if (b) {
            brain_ctrl_set_machine(&b->ctrl, (BrainMachine *)(void *)m->sender, m->i0c);
            b->ctrl.inputs = 0;
            b->ctrl.evaluated = 0;
        }
        break;
    case 0x32:
        bump(o, m->sender);
        break;
    case MSG_BUMP: {
        float s;
        memcpy(&s, &m->i0c, 4);
        bump_back(o, m->sender, s);
        break;
    }
    case MSG_SINGLE_DAMAGE:
        if (o->anim_state) anim_state_input(o->anim_state, INP_KNOCKBACK);
        break;
    }
    animobj_handle_message(o, type, m);
    if (type < 0x27 && b) brain_handle_message(b, type, m);
}

/* ---- Struck (Xbox 0x849f0, PS2 0x120e60) ------------------------------------------------ */

/* is `to` within `half` of `heading` as seen from `from` (0x82700; the x87 keeps the sums) */
static int facing_within(const Obj *from, const Obj *to, float heading, float half)
{
    D h = heading_x87(-(D)(to->pos.x - from->pos.x), (D)(to->pos.y - from->pos.y));
    D a = h - (D)heading, pi = 3.1415927f;
    if (pi < a) a -= pi + pi;
    if (a < -pi) a += pi + pi;
    if (a < 0.0) a = -a;
    return a < (D)half;
}

static int is_warg(const Obj *o)                                            /* 0x86be0 */
{
    return o && (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}

static int warg_stunned(const Obj *o)                                       /* 0x86ca0 */
{
    return o->enemy_id == 0x5e && o->brain && o->brain->ctrl.state == 10;
}

/* may the animation recoil its back (0x29b80): not in the front end, a character on screen-
 * class flags +0x114 bit 9 not under script control, a real animation whose header allows it */
static int anim_recoils(const Obj *o, int anim)
{
    if (gcfg_in_front_end() || !(o->flags114 & OBJ_IS_ACTOR) || o->script_controlled || (anim & 0x8000)) return 0;
    return anim_set_recoil(o->anim_ctl->fig->set, anim);
}

static int figure_recoils(const Obj *o)                                     /* 0x29be0 */
{
    const struct AnimFigure *f = o->anim_ctl ? o->anim_ctl->fig : NULL;
    if (!f || !f->set) return 0;
    if (f->states < 2) return f->states == 0 ? 1 : anim_recoils(o, f->st[0].anim);
    return anim_recoils(o, f->st[0].anim) && anim_recoils(o, f->st[1].anim);
}


/* ---- fireProjectile (Xbox 0x83a10) --------------------------------------------------------- */
static float dist2_xy(const float a[4], const float b[4]);   /* (below: 0x7f9e0) */

/* D3DXVec3TransformCoord (0x257b0 -> 0xff13d): SSE ((x r0 + r3) + y r1) + z r2, then / w unless 1 */
static void fp_transform_coord(float out[4], const float v[4], const float m[4][4])
{
    float r[4];
    for (int k = 0; k < 4; k++) {
        volatile float a = v[0] * m[0][k];
        a = a + m[3][k];
        volatile float b = v[1] * m[1][k];
        a = a + b;
        volatile float c = v[2] * m[2][k];
        r[k] = a + c;
    }
    if (r[3] != 1.0f) {
        D inv = 1.0 / (D)r[3];
        for (int k = 0; k < 3; k++) r[k] = (float)((D)r[k] * inv);
    }
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2]; out[3] = 1.0f;
}

/* is `to` within `half` of `heading` as seen from the point `from` (0x82700, as facing_within) */
static int point_facing_within(const float from[4], const float to[4], float heading, float half)
{
    D h = heading_x87(-((D)to[0] - from[0]), (D)(float)((D)to[1] - from[1]));
    D a = h - (D)heading, pi = 3.1415927f;
    if (pi < a) a -= pi + pi;
    if (a < -pi) a += pi + pi;
    if (a < 0.0) a = -a;
    return a < (D)half;
}

ActorFireTrace actor_fire_trace;

int actor_fire_projectile(Obj *a, const float start[4], int type)
{
    actor_fire_trace.path = 0;
    if (a == world.player) type = player_projectile_type();   /* 0x9bd60 */
    if (a->arrow_count < 1) return 0;                                  /* no arrows */
    Brain *br = a->brain;
    float facing = a->rot.z;
    if (br && br->body && br->body->no_targeting) facing = (float)((D)3.1415927f + facing);   /* (+0x355) */
    /* the launch velocity +0x394 turned by the rotation (0, 0, facing) (0x278f0 on an identity
     * matrix: the sines and cosines rounded to floats) */
    float cz = (float)cos((D)facing), sz = (float)sin((D)facing);
    float m[4][4] = { { cz, sz, -0.0f, 0 }, { -sz, cz, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    float vel[4];
    fp_transform_coord(vel, a->proj_vel, (const float (*)[4])m);
    D speed = 75.0;                                             /* 0x1707f0 */
    uint8_t charged = 0;
    if (a->type == OBJT_ACTOR1 || a->type == OBJT_ACTOR2) {
        speed = 125.0;                                          /* 0x1707ec */
        if (a == world.player && heroes_variant() == 3) speed = 90.0;   /* Gimli (0x1707a8); Frodo on his moves */
        if (a->type == OBJT_ACTOR1) {
            charged = player.bow_charged;
            if (charged) speed *= 1.5;                          /* 0x170590 */
        }
    }
    if (type == 8) speed = 65.0;                                /* 0x1742ac */
    else if (type == 10) speed = 50.0;                          /* 0x170a8c */
    else if (type == 0x18) speed = 88.0;                        /* 0x1742b0 */
    for (int i = 0; i < 4; i++) vel[i] = (float)((D)vel[i] * speed);
    memcpy(actor_fire_trace.vel, vel, sizeof vel);
    if (!br) return 0;
    Obj *t = br->target;
    int ok;
    if (!t) {
        actor_fire_trace.path = 1;
        ok = proj_fire(a, start, vel, type);                    /* 0xd4460 */
    } else {
        float diff[4] = { t->pos.x - a->pos.x, t->pos.y - a->pos.y, t->pos.z - a->pos.z, 0.0f };   /* 0x1bc10 */
        float dist;
        {   /* 0x1cc10 */
            volatile float xx = diff[0] * diff[0], yy = diff[1] * diff[1], zz = diff[2] * diff[2];
            volatile float s = xx + yy;
            s = s + zz;
            dist = sqrtf(s);
        }
        int close = dist < 3.0f;
        float tpos[4] = { t->pos.x, t->pos.y, t->pos.z, 1.0f };
        int in_view = point_facing_within(start, tpos, a->rot.z, (float)((D)3.1415927f * (D)0.333333343f));
        if (!((br->body && br->body->no_targeting) || in_view) || close) {
            actor_fire_trace.path = 1;
            ok = proj_fire(a, start, vel, type);
        } else {
            float aim[4];
            static const float up3[4] = { 0.0f, 0.0f, 3.0f, 1.0f };
            for (int i = 0; i < 4; i++) aim[i] = tpos[i] + up3[i];   /* 0x1d710 */
            const BoundingInfo *bi = t->coll ? &t->coll->bound : NULL;
            float zmin = bi ? bi->box_min[2] : t->pos.z, zmax = bi ? bi->box_max[2] : t->pos.z;
            int bounds_z = 0;
            if (type == 10) {   /* a throw: along the line, 12 short of the target, at least 15 */
                coll_normalize_xbox(diff);
                float d = (float)((D)dist - 12.0);
                if (d < 15.0f) d = 15.0f;
                for (int i = 0; i < 4; i++) diff[i] = d * diff[i];   /* 0x1d740 */
                float apos[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f };
                for (int i = 0; i < 4; i++) aim[i] = diff[i] + apos[i];   /* 0x1cb90 */
            } else if (t->flags114 & OBJ_IS_ACTOR) {   /* a character: its first bone (0x26640 / 0x26650) */
                float bp[4];
                if (player_hooks.bone_point && player_hooks.bone_point(t, 0, bp)) {
                    aim[0] = bp[0]; aim[1] = bp[1]; aim[2] = bp[2]; aim[3] = 1.0f;
                    if (dist2_xy(aim, tpos) > 10.0f)   /* (0x7f9e0; 0x1705a4) too far off: over its position */
                        for (int i = 0; i < 4; i++) aim[i] = up3[i] + tpos[i];
                } else {
                    bounds_z = 1;
                }
            } else if (t->flags114 & OBJ_IS_PROP) {   /* a prop: half way up its box */
                aim[2] = (float)(((D)zmin + zmax) * 0.5);
            } else {
                bounds_z = 1;
            }
            if (bounds_z) aim[2] = (float)((D)zmax - 1.0);       /* 1 below the top of its box */
            if (is_warg(t) && t->enemy_id == 0x5e && ((t->flags49c & ACTOR_BLOCKING) || warg_stunned(t))) {
                /* 0x86c10 / 0x86ca0: a blocking or stunned warg - its rider, (0, 2.5, 8) turned to
                 * its heading (0x2b680, 0x2b550 = D3DXVec3TransformNormal) */
                for (int i = 0; i < 4; i++) aim[i] = tpos[i];
                float c = (float)cos((D)t->rot.z), s = (float)sin((D)t->rot.z);
                float r0[3] = { c, s, 0.0f }, r1[3] = { -s, c, 0.0f }, r2[3] = { 0.0f, 0.0f, 1.0f };
                float off[3];
                for (int k = 0; k < 3; k++) {
                    volatile float x = 0.0f * r0[k], y = 2.5f * r1[k], z = 8.0f * r2[k];
                    volatile float sxy = x + y;
                    off[k] = sxy + z;
                }
                for (int k = 0; k < 3; k++) aim[k] = off[k] + aim[k];
            }
            actor_fire_trace.path = 2;
            memcpy(actor_fire_trace.aim, aim, sizeof aim);
            ok = proj_fire_from_actor(a, start, aim, vel, type, charged, t);   /* 0xd4500 */
            if (br->target) msg_defer_simple(0x1d, br->target, a, 0);       /* 0xc7030 */
        }
    }
    if (ok && !(a == world.player && player.always_devastating)) a->arrow_count--;   /* (0x43b215: none used up) */
    return ok;
}

/* SetStruckBackBoneRot (0x809f0): the back's tilt and twist toward the blow */
void actor_set_struck_back_rot(Obj *o, const float from[4], float tilt, float twist)
{
    if (!figure_recoils(o)) return;
    float d[4] = { from[0] - o->pos.x, from[1] - o->pos.y, 0.0f, from[3] - 1.0f };
    coll_normalize_xbox(d);
    D s = -sin((D)o->rot.z), c = cos((D)o->rot.z);
    /* (0, 0, 1) crossed with the facing (c, -s... as the original builds it) */
    const D ux = 0.0, uy = 0.0, uz = 1.0;
    o->struck_tilt = (float)((float)(uz * c - uy * 0.0) * d[0] + (float)(ux * 0.0 - s * uz) * d[1] +
                             (float)(s * uy - c * ux) * d[2]) * tilt;
    o->struck_time = 0.0f;
    o->struck_twist = ((float)s * d[0] + (float)c * d[1] + d[2] * 0.0f) * twist;
}

static void struck_rumble(int kind, float seconds)
{
    if (actor_hooks.rumble) actor_hooks.rumble(kind, 1.0f, seconds);
}

static int from_projectile(const Obj *w) { return w && (w->flags114 & OBJ_IS_PROJECTILE); }

void actor_struck(Obj *o, Msg *m)
{
    Obj *attacker = m->attacker, *weapon = m->sender;
    Obj *player = world.player;
    memcpy(o->struck_dir, m->dir, 16);
    memcpy(o->struck_pos, m->pos, 16);
    o->struck_i40 = m->i40;
    if (o->alive_time < 0.1f && attacker == o->lock_target && o->lock_target == player && player) return;
    if (attacker == player && player && player_is_in_kd_attack()) {
        if (!facing_within(player, o, player->rot.z, 3.1415927f * 0.5f)) return;
        float dx = player->pos.x - o->pos.x, dy = player->pos.y - o->pos.y, dz = player->pos.z - o->pos.z;
        if (36.0f < dx * dx + dy * dy + dz * dz) return;
    }
    if (o->anim_ctl && o->anim_ctl->linked) return;
    if (attacker && attacker->anim_ctl && attacker->anim_ctl->linked) return;
    int kind = m->w18.i;
    o->struck_kind = kind;
    o->struck_b44 = m->b44;
    o->lock_target = attacker;
    o->struck_by = weapon;
    o->alive_time = 0.0f;
    float from[4];
    if (attacker) { from[0] = attacker->pos.x; from[1] = attacker->pos.y; from[2] = attacker->pos.z; from[3] = 1.0f; }
    else memcpy(from, o->struck_pos, 16);
    actor_set_struck_back_rot(o, from, 3.1415927f * 0.25f, 3.1415927f * 0.15f);
    if ((kind == 7 || kind == 0x0c) && !(o->flags100 & 4)) {   /* fire, or the burning oil */
        float secs = 20.0f;
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        if (e) secs = e->fire_duration;
        if (o->anim_state) anim_state_input(o->anim_state, INP_KNOCKDOWN);
        actor_burst_into_flames(o, secs, kind == 7 ? 3 : 0x145);
    }
    AnimStateController *asc = o->anim_state;
    if (asc) {
        asc->time_arg = (float)m->w14.i;
        asc->obj_arg = attacker;
    }
    if (is_warg(attacker) && (o->flags49c & ACTOR_BLOCKING) && asc) asc->time_arg = 0.0f;
    int heavy = (o->flags49c & ACTOR_BLOCKING) || (is_warg(o) && warg_stunned(o));
    if (!heavy || kind == 4 || kind == 3 || kind == 0x0d || kind == 10 ||
        (o->enemy_id == 4 && (kind == 9 || kind == 8))) {
        if (o->lock_target == player && player) {
            if (!from_projectile(weapon)) struck_rumble(1, 0.05f);
            int ability;
            if (kind == 6 && (o->flags49c & ACTOR_ON_GROUND)) ability = 4;
            else if (!from_projectile(weapon)) ability = player_is_in_kd_attack() ? 0x0b : kind == 1 ? 10 : -1;
            else ability = ((const ProjectileObj *)weapon)->charged ? 0x11 : 0x10;
            player_enemy_hit(o, ability);
        }
        if (attacker && attacker->brain && attacker->brain->target == o)
            brain_ctrl_input(&attacker->brain->ctrl, INP_TARGET_STRUCK);
    } else {
        const struct AnimFigure *f = asc && asc->ctl ? asc->ctl->fig : NULL;
        if (o->enemy_id != 0x25 || attacker != player || !player || (player->flags49c & ACTOR_BLOCKING) ||
            (f && f->st[0].anim != 0x2b && f->st[1].anim != 0x2b)) {
            if (asc) anim_state_input(asc, INP_BLOCKREACT);
        }
        if (o == player) {
            if (!attacker || attacker->enemy_id != 0x61) actor_sparks(o, NULL, 0x5a, 0xab, 0xac, 0xad, NULL);
            struck_rumble(0, 0.075f);
            player_used_ability(5, NULL);
        }
        if (o->lock_target == player && player && !from_projectile(weapon)) struck_rumble(1, 0.12f);
    }
    if (!attacker || facing_within(o, attacker, o->rot.z, 3.1415927f * 0.5f))
        if (asc) anim_state_input(asc, INP_FACING_ATTACKER);
    int in = -1;
    switch (kind) {
    case 2: in = 2; break;
    case 0x0d: if (asc) anim_state_input(asc, INP_KNOCKBACK); in = 4; break;
    case 1: in = 3; break;
    case 4: if (asc) anim_state_input(asc, INP_DEVHIT); in = 2; break;
    case 6: {   /* the killing blow */
        if (asc) asc->time_arg = (float)(actor_health(o) + 1000);
        if (o->flags49c & ACTOR_ON_GROUND) {
            if (asc) anim_state_input(asc, INP_TAKEKILLMOVE);
            obj_apply_damage(o, actor_health(o) + 1000, 6);
            if (attacker == player && player) player_on_landed_kill_attack();
            sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
            D r = (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
            if (actor_hooks.sfx) actor_hooks.sfx(o, 2999, 0.75f, (float)(r * (D)0.1f - (D)0.05f));
        }
        goto tail;
    }
    case 0x0b: {   /* burnt: fire particles on the bones of kind 7 (0x825c0), a sound */
        if (asc) anim_state_input(asc, INP_KNOCKBACK);
        uint32_t n;
        const uint32_t *b = bones_of(o, 7, &n);
        if (b) {
            if (n > 8) n = 8;
            for (uint32_t i = 0; i < n; i++)
                if (actor_hooks.flame_start) actor_hooks.flame_start(o, 0x12a, (int)b[i]);
        }
        if (actor_hooks.sfx) actor_hooks.sfx(o, 0x792, 1.0f, 0.0f);
        goto tail;
    }
    case 5: if (asc) anim_state_input(asc, INP_FIREDUPON); in = 5; break;
    case 3: if (asc) anim_state_input(asc, INP_DEVHIT); in = 5; break;
    case 8: in = 2; break;
    case 9: if (!(o->flags100 & 4) && asc) anim_state_input(asc, INP_SLAM); in = 2; break;
    case 10: {   /* knocked back */
        const EnemyRecord *e = enemy_db_record(o->enemy_id);
        if (!e) return;
        int n = e->opponent_type;   /* +0x164 */
        if (o != player && o->type != 2 && n < 2) {
            if (o->motion) motion_stop_all(o->motion);
            if (asc) anim_state_input(asc, INP_THROWN);
            static const float zero[4] = { 0, 0, 0, 1 };
            float vel[4] = { 0, 0, 0, 1 };
            if (memcmp(o->struck_dir, zero, 16) != 0) {
                for (int k = 0; k < 4; k++) vel[k] = o->struck_dir[k] * 15.0f;
                vel[2] = 5.0f;
            } else if (!o->lock_target) {
                vel[2] = 5.0f;
            } else {
                float d[4] = { o->pos.x - o->lock_target->pos.x, o->pos.y - o->lock_target->pos.y,
                               o->pos.z - o->lock_target->pos.z, 0.0f };
                coll_normalize_xbox(d);
                vel[0] = d[0]; vel[1] = d[1]; vel[2] = 0.5f; vel[3] = d[3];
            }
            static const float accel[4] = { 0, 0, -2.0f, 1 }, spin[4] = { 0, 0, 0, 1 };
            if (o->motion) motion_throw(o->motion, vel, accel, spin, spin, 1.0f);
            goto tail;
        }
        if (n != 2) { if (asc) anim_state_input(asc, INP_KNOCKBACK); in = 4; }
        else in = 5;
        break;
    }
    case 0x0f:
        if (o->flags49c & ACTOR_BLOCKING) goto tail;
        in = 3;
        break;
    default: in = 5; break;
    }
    if (asc && in >= 0) anim_state_input(asc, in);
tail:
    if (asc) anim_state_update(asc, 0.0f);
    animobj_update(o, 0.0f);
    if (o == player && player && o->lock_target) {   /* the hero's hit tallies */
        const EnemyRecord *e = enemy_db_record(o->lock_target->enemy_id);
        if (e) {
            PlayerStats *s = gcfg_stats(gcfg_hero());
            int16_t *by_enemy = (int16_t *)(s->rest + (0x204 - 0xb4));
            by_enemy[e->id]++;
            if (from_projectile(weapon)) {
                int16_t *by_proj = (int16_t *)(s->rest + (0x2e0 - 0xb4));
                by_proj[((const ProjectileObj *)weapon)->type]++;
            }
        }
    }
}

/* StruckByExplosion, the plain one (Xbox 0x832f0): the push (flattened, scaled by the
 * pressure up to 6), the hurt input (the player's only once a second since the last blast),
 * input 0x13 when the push comes from behind, the blast's damage as the rule argument */
void actor_struck_by_explosion(Obj *o, int damage, float pressure, const float push[4])
{
    if (o->flags100 & 1) return;
    float v[4] = { push[0], push[1], 0.0f, push[3] };
    coll_normalize_xbox(v);
    if (0.0f < pressure) {
        if (6.0f < pressure) pressure = 6.0f;
        for (int k = 0; k < 4; k++) v[k] *= pressure;   /* (the original keeps it unused) */
    }
    AnimStateController *asc = o->anim_state;
    if (o == world.player && world.player) {
        if (1.0f < player.time_since_blast) {
            if (asc) { anim_state_input(asc, INP_DEVHIT); anim_state_input(asc, INP_TAKEDAMAGE); }
            player.time_since_blast = 0.0f;
        }
    } else if (asc) {
        anim_state_input(asc, INP_TAKEDAMAGE);
    }
    Obj at = *o;   /* the point the push leads to, as seen from the character */
    at.pos.x = o->pos.x + push[0];
    at.pos.y = o->pos.y + push[1];
    at.pos.z = o->pos.z + push[2];
    if (!facing_within(o, &at, o->rot.z, 3.1415927f * 0.5f) && asc) anim_state_input(asc, INP_FACING_ATTACKER);
    if (asc) {
        asc->obj_arg = NULL;
        asc->time_arg = (float)damage;
    }
    o->lock_target = NULL;
    o->struck_by = NULL;
}

static D sf_randf_x87(void)   /* SfRandf (0xf8980) as the x87 returns it, unrounded */
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

/* 0x7f9e0: b - a on the x87 (rounded to floats), then x^2 + y^2 in SSE single precision */
static float dist2_xy(const float a[4], const float b[4])
{
    float dx = b[0] - a[0], dy = b[1] - a[1];
    float xx = dx * dx, yy = dy * dy;
    return xx + yy;
}

/* 0x808d0 (registers: ecx out, edx accel, esi target, edi from; the time on the stack): the
 * starting velocity that reaches `target` in `t` seconds under `accel`,
 * (target - from) / t - accel * t / 2, with the x87's roundings. Below 1e-5 seconds x, y, z
 * are 0 and w is left as it was. */
static void launch_velocity(float out[4], const float accel[4], const float target[4],
                            const float from[4], float t)
{
    D at = t < 0.0f ? -(D)t : (D)t;
    if (!(1e-05 <= at)) { out[0] = out[1] = out[2] = 0.0f; return; }
    D dx = (D)target[0] - from[0], dy = (D)target[1] - from[1];
    float dz = (float)((D)target[2] - from[2]), dw = (float)((D)target[3] - from[3]);
    D ax = (D)t * accel[0], ay = (D)t * accel[1];
    float az = (float)((D)t * accel[2]), aw = (float)((D)t * accel[3]);
    float hx = (float)(ax * 0.5f), hy = (float)(ay * 0.5f);
    float hz = (float)((D)az * 0.5f), hw = (float)((D)aw * 0.5f);
    D inv = 1.0 / (D)t;
    float finv = (float)inv;
    float qx = (float)(inv * dx), qy = (float)((D)finv * dy);
    D qz = (D)finv * dz;
    float qw = (float)((D)dw * finv);
    out[0] = (float)((D)qx - hx);
    out[1] = (float)((D)qy - hy);
    out[2] = (float)(qz - hz);
    out[3] = (float)((D)qw - hw);
}

/* StruckByExplosion toward the camera (Xbox 0x834b0; the args the Update passes: damage,
 * pressure, push, the hurting blast's centre, 0 - only push and the centre are read) */
void actor_struck_by_explosion_launch(Obj *o, const float push[4], const float hit[4])
{
    if ((o->flags100 & 1) || o->blast_launched || (o->flags49c & ACTOR_ON_GROUND) || !player_camera) return;
    float pos[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };   /* (+0xfc is 1 in a character) */
    float cam[4];
    memcpy(cam, player_camera->pos, sizeof cam);
    float d_cam_hit = dist2_xy(cam, hit);
    float d_cam_pos = dist2_xy(cam, pos);
    float d_hit_pos = dist2_xy(hit, pos);
    float accel[4] = { 0, 0, 0, 1 }, spin[4] = { 0, 0, 0, 1 }, spin_accel[4] = { 0, 0, 0, 1 };
    float vel[4] = { 0, 0, 0, 0 };   /* (stack garbage on the Xbox where 0x808d0 leaves w) */
    float speed = blast_throw_params.b;   /* 0x438398 */
    int input = 0x2f;
    if (speed < 0.0f) return;
    int toward = d_hit_pos < 400.0f && 0.0f < speed && d_cam_pos < d_cam_hit && d_hit_pos < 225.0f;
    if (toward) {
        float a[4], b[4];
        for (int k = 0; k < 4; k++) { a[k] = cam[k] - hit[k]; b[k] = pos[k] - hit[k]; }
        cam_normalize3_d3dx(a);
        cam_normalize3_d3dx(b);
        float pa = a[0] * b[0], pb = a[1] * b[1];
        float dot = pa + pb;   /* (0x1c550: x and y in SSE) */
        D ang = atan2(sqrt((1.0 + dot) * (1.0 - dot)), (D)dot);   /* acos (0xff834) */
        toward = ang < (D)3.1415927f * 0.25f;
    }
    if (toward) {
        /* (w is an unset stack word on the Xbox: it only reaches the velocity's w, which
         * nothing reads but the throw's own path point w) */
        float off[4] = { 0, 0, 0, 0 };
        D r = sf_randf_x87();
        if (r < 0.30000001192092896) off[0] = 6.0f;
        else if (r < 0.6000000238418579) off[1] = 6.0f;
        else off[2] = 3.0f;
        r = sf_randf_x87();
        accel[2] = (float)(r + r);
        memcpy(spin, blast_throw_params.dir, sizeof spin);
        float dir0 = blast_throw_params.dir[0];
        r = sf_randf_x87();
        spin[0] = (float)((r * 8.0f + dir0) - 4.0f);
        float t = (float)((D)speed * 0.25f);
        float target[4];
        for (int k = 0; k < 4; k++) target[k] = cam[k] + off[k];   /* (0x1cb90) */
        launch_velocity(vel, accel, target, pos, t);
        cam_normalize3_d3dx(vel);
        for (int k = 0; k < 4; k++) vel[k] = vel[k] * blast_throw_params.a;   /* 0x438394 */
        r = sf_randf_x87();
        float s = (float)(1.0 - r * 0.1f);
        for (int k = 0; k < 4; k++) vel[k] = vel[k] * s;
        input = 0x2b;
    } else {
        for (int k = 0; k < 4; k++) vel[k] = push[k] * 1.5f;
        accel[2] = -2.0f;
    }
    if (o->motion) {
        motion_stop_all(o->motion);                                     /* 0xc2700 */
        motion_throw(o->motion, vel, accel, spin, spin_accel, speed);   /* 0xc29e0 */
    }
    Obj at = *o;   /* the point the push leads to (0x1cb90), as seen from the character */
    at.pos.x = o->pos.x + push[0];
    at.pos.y = o->pos.y + push[1];
    at.pos.z = o->pos.z + push[2];
    AnimStateController *asc = o->anim_state;
    if (!facing_within(o, &at, o->rot.z, (float)((D)3.1415927f * 0.5f)) && asc) anim_state_input(asc, INP_FACING_ATTACKER);
    o->lock_target = NULL;
    o->struck_by = NULL;
    o->blast_launched = 1;
    if (asc) anim_state_input(asc, input);
    msg_defer_simple(MSG_KILLING_BLOW, o, NULL, 0);                                 /* 0xc7030 */
    if (asc) {
        asc->time_arg = 2000.0f;   /* +0x3f0 / +0x3f4: the rule arguments */
        asc->obj_arg = NULL;
    }
}

/* ---- Init (Xbox 0x82d70, PS2 0x126370) -------------------------------------------------- */
void actor_init(Obj *o)
{
    animobj_init(o);
    o->flags101 |= 2;
    if (actor_hooks.initial_tint) actor_hooks.initial_tint(o);   /* setInitialModulationColor */
    /* the controller's bounding-sphere radius (0x263f0): half the posed box's diagonal, 3
     * before the figure has been drawn */
    float rad = 3.0f;
    const struct AnimFigure *f = o->anim_ctl ? o->anim_ctl->fig : NULL;
    if (f && f->bbox_min[0] != FLT_MAX) {
        float dx = f->bbox_min[0] - f->bbox_max[0], dy = f->bbox_min[1] - f->bbox_max[1],
              dz = f->bbox_min[2] - f->bbox_max[2];
        rad = (float)((D)sqrtf(dx * dx + dy * dy + dz * dz) * 0.5);
    }
    o->pivot_height = rad;   /* +0x2ac (the collision radius) */
    if (o->coll) o->coll->radius = rad;
    if (o->motion) {
        motion_stop_all(o->motion);
        o->motion->move = NULL;
        o->motion->heading = NULL;
        motion_update(o->motion);
    }
    o->f498 = 0;
    o->ground_tri = NULL;
    o->struck_i40 = -1;
    o->lock_target = NULL;
    o->struck_by = NULL;
    o->cliff_cam = 0;
    o->kill_counted = 0.0f;
    if (o->coll && coll_world) o->coll->scene_word = scene_register(coll_world, o->coll);
    o->fall_timer = o->stand_up_timer = -1.0f;
    o->link_target = NULL;
    o->burning = 0;
    o->shield_flame = 0;
    o->breath_time = 0.0f;
    o->last_burn = 0.0f;
    o->light = -1;
    o->on_hud_meter = 0;
    o->alive_time = 0.0f;
    o->flags49c = (o->flags49c & 0xfff8ffffu) | 0x8000u;
    for (int k = 0; k < 2; k++) {
        o->bounds_pt[k][0] = o->bounds_pt[k][1] = o->bounds_pt[k][2] = 0.0f;
        o->bounds_pt[k][3] = 1.0f;
    }
    if (o->brain) o->brain->alert_time = 0.0f;
}

/* ---- SetActive (CActor 0x815f0, the warg's 0x87700) and the warg's Update (0x87760) ---- */
void actor_set_active(Obj *o, int on)
{
    int was = (o->flags101 & 0x10) != 0;
    animobj_set_active(o, on);
    if ((on != 0) != was && o->coll && coll_world) {   /* in or out of the collision scene */
        if (!on) scene_unregister(coll_world, o->coll);
        else o->coll->scene_word = scene_register(coll_world, o->coll);
    }
    if (on) return;
    o->flags49c &= ~0x4000u;
    if (o->motion) {   /* back where its MotionManager last saw it (vtable +0x58 / +0x60) */
        float p[4], r[4];
        memcpy(p, o->motion->pos, sizeof p);
        memcpy(r, o->motion->rot, sizeof r);
        obj_set_position(o, p[0], p[1], p[2]);
        obj_set_rotation(o, r[0], r[1], r[2]);
    }
}

static void warg_sync_attached(Obj *o)
{
    struct AnimController *c = o->anim_ctl;
    int live = (o->flags101 & 0x10) && (o->flags101 & 0x40);
    for (int i = 0; c && i < c->nattach; i++)
        if (c->attach[i].obj) obj_set_active(c->attach[i].obj, live);
}

void warg_set_active(Obj *o, int on)
{
    actor_set_active(o, on);
    warg_sync_attached(o);
}

void warg_update(Obj *o, float dt)
{
    warg_sync_attached(o);
    actor_update(o, dt);
}

/* ---- the water under a character (Xbox 0x81b60), from its foot triggers ---------------- */
void actor_water_check(Obj *o, const float foot[4])
{
    const struct CollTri *t = o->ground_tri;
    uint16_t mat = 0;
    if (t) memcpy(&mat, (const uint8_t *)t + 0x4c, 2);
    if (!t || (mat & 0xf000) != 0x6000) {   /* not standing in water */
        o->water_z = FLT_MAX;
        o->flags49c &= ~0x800u;
        return;
    }
    o->water_z = o->water_height;
    if (FLT_MAX <= o->water_height) o->water_z = foot[2];
    if (2.0f < o->water_z - foot[2]) o->flags49c |= 0x800u;   /* deep: anim input 0x3a in Update */
    else o->flags49c &= ~0x800u;
}

/* ---- Sparks (Xbox 0x80690): sparks toward where the last blow landed -------------------- */
static float dist2(const Obj *a, const float p[4])
{
    float dx = a->pos.x - p[0], dy = a->pos.y - p[1], dz = a->pos.z - p[2];
    return dx * dx + dy * dy + dz * dz;
}

void actor_sparks(Obj *o, Obj *other, int particle, int s1, int s2, int s3, Obj *third)
{
    float dx = o->struck_pos[0] - o->pos.x, dy = o->struck_pos[1] - o->pos.y;
    float len = sqrtf(dx * dx + dy * dy + 0.0f);
    if (5.0f < len) {   /* at most 5 away */
        float k = 5.0f / len;
        dx *= k;
        dy *= k;
    }
    float at[4] = { o->pos.x + dx, o->pos.y + dy, o->struck_pos[2], 1.0f };
    Obj *who = other;
    /* the hero: the second weapon's when the first lies nearer the blow */
    if (o == world.player && world.player && third && dist2(other, o->struck_pos) < dist2(third, o->struck_pos))
        who = third;
    const int32_t snd[3] = { s1, s2, s3 };
    sparks_create(o, who, at, particle, snd);
}

/* ---- the footstep's dust / splash (Xbox 0x81120) ---------------------------------------- */
void actor_footstep_particles(Obj *o, const float vec[4], int left)
{
    if (!o->ground_tri) return;
    float at[4] = { vec[0], vec[1], vec[2], vec[3] };
    uint16_t mat;
    memcpy(&mat, (const uint8_t *)o->ground_tri + 0x4c, 2);
    int id = -1;
    switch (mat >> 12) {   /* the ground's material: one effect for each foot */
    case 1: id = left ? -1 : 0xab; break;   /* (the first foot: none) */
    case 2: id = left ? -1 : 0x75; break;
    case 3: id = left ? 0xac : 0xad; break;
    case 6: at[2] = o->water_z; id = left ? 0xae : 0xaf; break;   /* on the water's surface */
    case 8: id = left ? -1 : 0xaa; break;
    case 10: case 11: id = left ? -1 : 0xa9; break;
    case 13: id = left ? 0x16b : 0x16c; break;
    }
    if (id < 0 || !player_camera) return;
    const float *c = player_camera->pos;
    float dx = o->pos.x - c[0], dy = o->pos.y - c[1], dz = o->pos.z - c[2];
    if (!(sqrtf(dx * dx + dy * dy + dz * dz) < 50.0f)) return;   /* only near the camera */
    static const float up[4] = { 0, 0, 0, 1 };
    if (actor_hooks.trigger_particle) actor_hooks.trigger_particle(o, id, at, up);
}

/* CActor's class (Xbox vtable 0x1741c0; Init and Update are called by the level code) */
const ObjClass actor_class = { "CActor", actor_init, actor_update, actor_handle_message, animobj_set_position,
                               actor_die, actor_apply_damage, actor_set_active };
/* the warg's (Xbox vtable 0x1743c8): CActor's but Update and SetActive */
const ObjClass warg_class = { "ClActorWarg", actor_init, warg_update, actor_handle_message, animobj_set_position,
                              actor_die, actor_apply_damage, warg_set_active };
