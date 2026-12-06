/* The connections between the ported parts that no single part owns: what the game's code calls
 * directly on the Xbox goes through hooks in the port (each part was compared on its own), and the
 * game has to fill them. level.c calls game_links_install() once; the oracle tests put their own
 * in. (tools/hook_list.py lists every hook that something calls and nothing fills: the way
 * to find what is still missing.)
 *
 * Replaces, besides plain calls: CActor's struck sparks 0x82eb0 and blood 0x83000, the shield set
 * alight 0x83ff0, ClProjectileObj's end of a carried character 0xd5960 and its start (0xd46a0's
 * tail), CAnimObj::attachToBone 0x86030 / detachFromBone 0x860c0 for particles, the script commands
 * AttachPFXToBone 0xb2e70 [410], DetachPFXFromBone 0xb30f0 [411], Start / StopPlayerWeaponPfx
 * 0xb2930 / 0xb29f0 [291, 292].
 *
 * Left empty on purpose (looks, sound colour or the pad's motors only): every `rumble` and the
 * tints. */
#include "game_links.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "../anim/animobj.h"
#include "../anim/animstate.h"
#include "../anim/controller.h"
#include "../anim/figure.h"
#include "../bard/film.h"
#include "../camera/camera.h"
#include "../fx/pfx.h"
#include "../fx/trails.h"
#include "../hud/hud.h"
#include "../player/player.h"
#include "actor.h"
#include "blast.h"
#include "boulders.h"
#include "flocks.h"
#include "brain.h"
#include "collision.h"
#include "gamedata.h"
#include "gamedb.h"
#include "gameobj.h"
#include "levelobjs.h"
#include "pathmap.h"
#include "triggers.h"
#include "triggerobj.h"
#include "linked.h"
#include "look_bindings.h"
#include "pickup.h"
#include "progression.h"
#include "projectile.h"
#include "prop.h"
#include "script/lua.h"
#include "service.h"
#include "sound.h"
#include "inputs.h"

static const float zero4[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* ---- particles on bones --------------------------------------------------------------------- */

static PfxObj *pfx_of(int32_t id)
{
    PfxElem *e = id ? pfx_get_element(id) : NULL;
    return e ? e->obj : NULL;
}

/* 0x86030 on a particle object: its parent, its place on it, the controller's list; point: a bone
 * list of the set (the vtable's +0xc4) instead of a bone */
static int put_on_bone(Obj *a, PfxObj *p, int bone, int point, const float local[4][4])
{
    static const float ident[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    if (!a || !a->anim_ctl || !p) return 0;
    memcpy(p->local, local ? local : ident, sizeof p->local);
    p->parent = a;
    p->obj.parent = a;
    p->obj.flags102 |= 1;
    if (!(point ? anim_ctl_attach_to_point(a->anim_ctl, &p->obj, bone) : anim_ctl_attach(a->anim_ctl, &p->obj, bone, 0))) return 0;
    p->obj.pos.x = a->pos.x;
    p->obj.pos.y = a->pos.y;
    p->obj.pos.z = a->pos.z + 3.0f;
    return 1;
}

static int effect_on_bone(Obj *a, int effect, int bone, int point)
{
    const float at[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f };
    int32_t id = pfx_generate(effect, at, zero4, -1.0f);
    PfxObj *p = pfx_of(id);
    if (p) put_on_bone(a, p, bone, point, NULL);
    return id;
}

static void off_bone(PfxObj *p)                                              /* 0x860c0 */
{
    Obj *a = p->parent;
    if (a && (a->flags114 & OBJ_IS_ANIM) && a->anim_ctl) anim_ctl_detach(a->anim_ctl, &p->obj);
}

static int parent_sector(const Obj *a) { return a->coll ? a->coll->material : a->sector_index & 0xff; }

/* ---- a character struck (the sword's and the arrows' blows) ---------------------------------- */

static int in_linked(const Obj *o) { return o && o->anim_ctl && o->anim_ctl->linked; }

/* MessageManager::ProjectileLanded (0xc7160): message 0x13, deferred, to the shooter from itself, the
 * point at +0x14 / +0x18 / +0x1c - the script's OnLandProjectile (the Amon Hen scouts' oil fires) */
static void shot_landed(Obj *shooter, const float pos[3])
{
    Msg *m = shooter ? msg_alloc() : NULL;
    if (!m) return;
    m->type = 0x13;
    m->target = m->sender = shooter;
    m->w14.f = pos[0];
    m->w18.f = pos[1];
    m->w1c.f = pos[2];
    msg_defer(m);
}

static void hit_spark(Obj *o, const float away[4], const float pos[4], Obj *attacker, Obj *weapon, int kind, int damage)
{                                                                            /* 0x82eb0 */
    (void)weapon; (void)damage;
    if ((kind == 6 && !(o->flags49c & ACTOR_ON_GROUND)) || in_linked(o) || in_linked(attacker)) return;
    const float at[4] = { o->pos.x, o->pos.y, pos[2], 1.0f };
    const float rot[4] = { 0.0f, 0.0f, (float)player_heading_x87(-(double)away[0], (double)away[1]), 1.0f };
    pfx_generate(0x15f, at, rot, -1.0f);
    float pitch = sf_randf() * 0.1f - 0.05f;
    sound_play_sfx(o->type == 3 ? 0xdd : 0xe1, 0.75f, pitch, pos, -1.0f, 0, 0);
}

static void hit_blood(Obj *o, const float away[4], const float pos[4], Obj *attacker, Obj *weapon, int kind, int damage, int arrow)
{                                                                            /* 0x83000 */
    if (o == world.player || damage <= 0 || (kind == 6 && !(o->flags49c & ACTOR_ON_GROUND)) || in_linked(o) || in_linked(attacker)) return;
    if (!arrow) {   /* on the blade that struck, some way along it */
        int32_t id = pfx_generate(0x169, pos, zero4, -1.0f);
        struct AnimController *c = attacker ? attacker->anim_ctl : NULL;
        PfxObj *p = pfx_of(id);
        if (!c || !p) return;
        int bone = -1;
        for (int i = 0; i < c->nattach; i++) if (c->attach[i].obj == weapon) bone = c->attach[i].bone;
        if (bone < 0) return;
        float along = 2.0f;
        const WeaponRecord *w = weapon && weapon->weapon_id != -1 ? weapon_db_record(weapon->weapon_id) : NULL;
        if (w) along = (sf_randf() + 0.5f) * w->max_extents * (2.0f / 3.0f);
        float m[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, along, 0, 1 } };
        put_on_bone(attacker, p, bone, 0, m);
        return;
    }
    if (o->flags49c & ACTOR_ON_GROUND) return;
    float dz = pos[2] - o->pos.z, most = o->coll_zmax > o->coll_zmin ? (o->coll_zmax - o->coll_zmin) * 0.7f : 4.2f;
    if (most < dz) dz = most;
    const float at[4] = { o->pos.x, o->pos.y, o->pos.z + dz, 1.0f };
    const float rot[4] = { 0.0f, 0.0f, (float)player_heading_x87(-(double)away[0], (double)away[1]), 1.0f };
    pfx_generate(0x16f, at, rot, -1.0f);
}

/* ---- projectiles ---------------------------------------------------------------------------- */

static int hero_is(void) { return gcfg_hero(); }
static int brain_busy(Obj *body) { return body && body->no_targeting; }
static void stuck_on(Obj *o, const float tip[4]) { memcpy(o->struck_pos, tip, 16); }
static void pin(Obj *o, const float dir[4], const float pos[4])
{
    memcpy(o->struck_dir, dir, 16);
    memcpy(o->struck_pos, pos, 16);
    o->struck_i40 = (o->struck_i40 & ~0xff) | 1;
}
static void knockback(Obj *o, Obj *from, float a, float b)
{
    const float at[4] = { from->pos.x, from->pos.y, from->pos.z, 1.0f };
    actor_set_struck_back_rot(o, at, a, b);
}

/* a burning (or other) shot in the shield: the particle on the shield's bone (kind 1), message 0x39
 * after `seconds` - it comes off then */
static void shield_alight(Obj *o, float seconds, int particle)               /* 0x83ff0 */
{
    if (o->shield_flame) actor_end_shield_flame(o, 0);
    o->shield_particle = effect_on_bone(o, particle, 1, 1);
    o->shield_flame = 1;
    if (0.0f < seconds) timer_create(o, 0x39, seconds, 1);
}

/* a character shot in by a spawner: nothing touches it on the way; let go where it lands */
static void carried(Obj *o, int on)
{
    static const struct { uint8_t lo, hi; uint32_t mask; } F[] = { { 0x40, 0, 1 }, { 0, 1, 2 }, { 0, 4, 0 }, { 0, 8, 0 } };
    for (unsigned i = 0; i < sizeof F / sizeof *F; i++) {   /* weapon, movement, world, path rooms */
        o->flags100 = (uint8_t)(on ? o->flags100 | F[i].lo : o->flags100 & ~F[i].lo);
        o->flags101 = (uint8_t)(on ? o->flags101 | F[i].hi : o->flags101 & ~F[i].hi);
        if (F[i].mask && o->coll) o->coll->coll_mask = on ? o->coll->coll_mask | F[i].mask : o->coll->coll_mask & ~F[i].mask;
    }
    anim_input(o, on ? 6 : 0x2b);
}
static void carry_start(Obj *o) { carried(o, 0); }
static void carry_end(Obj *o) { carried(o, 1); }

/* what it hits with: the animation boxes as last drawn (0xd9d80: reach = twice the target's width) */
static int shot_in_body(ProjectileObj *p, Obj *o, float pos[4], float dir[4], int mode)
{
    float r = o->coll ? o->coll->radius_xy : 3.0f;
    return proj_body_hit(p, o, pos, dir, mode, r + r);
}
static void shot_off(Obj *parent, ProjectileObj *p) { if (parent->anim_ctl) anim_ctl_detach(parent->anim_ctl, &p->obj); }
/* the hero's shots draw a line behind them (0xdb48f) */
static void shot_trail(ProjectileObj *p, uint32_t colour, float twist)
{
    weapon_trail_shot(&p->obj, colour, 0.119999997f, -0.100000001f, 0.100000001f, twist);
}
static void swing_trail(Obj *w, uint32_t colour, float seconds) { weapon_trail_update(w, colour, seconds, -1.0f); }

/* whom the player faces (its brain's target, an actor), for the tutorial: the enemy type (ClPlayer 0x98860) and
   the state's animation number (0x98890) */
static const Obj *faced(void)
{
    const Obj *p = world.player, *t = p && p->brain ? p->brain->target : NULL;
    return t && (t->flags114 & OBJ_IS_ACTOR) ? t : NULL;
}
static int faced_kind(void) { const Obj *t = faced(); return t ? t->enemy_id : -1; }
static int faced_state(void)
{
    const Obj *t = faced();
    const AnimStateController *c = t ? t->anim_state : NULL;
    if (!c || !c->machine || c->state < 0 || c->state >= MACHINE_MAX || !c->machine->states[c->state]) return -1;
    return c->machine->states[c->state]->anim;
}

static void shot_particle(int id, const float pos[4], const float dir[4]) { pfx_generate(id, pos, dir, -1.0f); }
static int32_t shot_particle_gen(int id, const float pos[4], const float dir[4], float time) { return pfx_generate(id, pos, dir, time); }
static void shot_particle_follow(ProjectileObj *p)
{
    PfxObj *e = pfx_of(p->particle);
    if (!e || e->parent) return;
    e->obj.pos = p->obj.pos;
    e->obj.rot = p->obj.rot;
}
static void shot_particle_stop(int32_t id) { PfxObj *p = pfx_of(id); if (p) pfx_obj_hard_kill(p); }
static void sound_pitch(int id, float volume, float pitch, const float pos[4]) { sound_play_sfx(id, volume, pitch, pos, -1.0f, 0, 0); }
static void shake_now(void) { cam_shake_force_trigger(); }

/* an animation's shake (CActor's HandleMessage 0x85340, data 3): x, y, z, as many frames as it says, round the character */
static void anim_shake(Obj *o, float x, float y, float z, int frames)
{
    CamShake *s = &cam_shake;
    s->next_master = 1.0f;
    s->next_amp[0] = x; s->next_amp[1] = y; s->next_amp[2] = z;
    s->next_frames = s->next_max_frames = frames;
    s->next_frequency = 1;
    s->next_point[0] = o->pos.x; s->next_point[1] = o->pos.y; s->next_point[2] = o->pos.z;
    cam_shake_force_trigger();
}

/* a shot's own (0xd6260; SetCameraShakeParams before it was fired) */
static void shot_shake(ProjectileObj *p)
{
    CamShake *s = &cam_shake;
    if (!p->shake_b[3]) return;
    s->next_master = p->shake[0];
    for (int k = 0; k < 3; k++) { s->next_amp[k] = p->shake[1 + k]; s->next_point[k] = 0.0f; }
    s->next_frames = p->shake_b[0];
    s->next_max_frames = p->shake_b[1];
    s->next_frequency = p->shake_b[2];
    cam_shake_force_trigger();
}

/* a rolling boulder: SingleDamage to whom it runs into (0xc72a0), then it breaks */
static void boulder_crush(Obj *prop, Obj *actor, int amount)
{
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = 0x36;
    m.target = actor;
    m.sender = prop;
    m.w14.i = amount;
    msg_defer(&m);
}
static void boulder_break(Obj *prop, int state, int how) { if (prop && is_prop(prop)) prop_set_damage_state((Prop *)prop, state, how); }

/* a shot about to reach the warg it was aimed at, while it blocks or is stunned (0xdb150): it braces, turned to it or not */
static void warn_warg(ProjectileObj *p)
{
    Obj *o = p->target_actor;
    if (!o || !(o->flags114 & OBJ_IS_ACTOR) || (o->enemy_id != 0x5e && o->enemy_id != 0x0b) || !o->anim_state) return;
    if (!(o->flags49c & ACTOR_BLOCKING) && !(o->enemy_id == 0x5e && o->brain && o->brain->ctrl.state == 10)) return;
    anim_state_input(o->anim_state, INP_FIREDUPON);
    const float pi = 3.14159274f;
    float h = octant_heading(p->pos[0] - o->pos.x, p->pos[1] - o->pos.y) - o->rot.z;
    if (h > pi) h -= 2 * pi;
    if (h < -pi) h += 2 * pi;
    if (!(fabsf(h) < pi * 0.5f)) anim_state_input(o->anim_state, INP_BACK);
}

/* ClTriggerManager::update (0x93870): the path room a trigger that is in the way stands in has it as an occupant */
static void trigger_occupy(TriggerObj *t)
{
    float at[4] = { t->obj.pos.x, t->obj.pos.y, t->obj.pos.z, 1.0f };
    int r = pathmap_which_room(&pathmap, at);
    if (r >= 0) room_occupy(pathmap_get_room(&pathmap, r), &t->obj);
}

static void flock_anim(Obj *a, int anim, float speed)                         /* 0x86580 */
{
    if (a && a->anim_ctl && a->anim_ctl->fig) animobj_set_next_anim(a, anim, 3, 0, 0, speed, 1, 0);
}

/* ---- the hero's health and arrows, as progression.c and the pick-ups use them ------------------ */

static int hero_hp(void) { return world.player ? actor_health(world.player) : 0; }
static int hero_max_hp(void) { return world.player ? actor_get_max_health(world.player) : 0; }
static void hero_set_hp(int hp) { if (world.player) world.player->health = hp; }
static void hero_add_hp(int n) { if (world.player) world.player->health += n; }
_Static_assert(offsetof(Obj, max_arrows) == offsetof(Obj, arrow_count) + 2, "the arrows and their most are read as a pair");
static int16_t *hero_arrows(void) { return world.player ? &world.player->arrow_count : NULL; }

/* ---- characters ------------------------------------------------------------------------------ */

static void take_damage(Obj *o, int amount, int kind) { if (o) obj_apply_damage(o, amount, kind); }
static void sfx_at(Obj *o, int sound, float volume, float pitch)
{
    const float at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    sound_play_sfx(sound, volume, pitch, at, -1.0f, 0, 0);
}
static int flame_start(Obj *o, int particle, int bone) { return effect_on_bone(o, particle, bone, 0); }
static void flame_stop(Obj *o, int id)
{
    PfxObj *p = pfx_of(id);
    if (!p) return;
    if (o->anim_ctl) anim_ctl_detach(o->anim_ctl, &p->obj);
    pfx_destroy(id, 1);
}
static void breath(Obj *o, int particle) { effect_on_bone(o, particle, 8, 1); }
static void bone_particle(Obj *o, int particle, const float pos[4], int bone) { (void)pos; effect_on_bone(o, particle, bone, 0); }
static void at_particle(Obj *o, int particle, const float pos[4], const float dir[4]) { (void)o; pfx_generate(particle, pos, dir, -1.0f); }
/* what hangs on it comes back with it: weapons and shields whole again */
static void attachment_ressurect(Obj *a)
{
    if (is_prop(a)) prop_ressurect(a);
    else gameobj_ressurect(a);
}
static void particle_kill(Obj *a) { if (a->type == 9) pfx_obj_hard_kill((PfxObj *)a); }

/* CAnimObj: the animation player's side of an object under script control (0x86af0 and others) */
static int get_orientation(Obj *o, float out[4])
{
    if (!o->anim_ctl) return 0;
    animobj_get_model_orientation(o, out);
    return 1;
}
static void set_orientation(Obj *o, const float v[4]) { if (o->anim_ctl) animobj_set_model_orientation(o, v); }
static void set_ctl_facing(Obj *o, float heading) { if (o->anim_ctl) o->anim_ctl->facing = heading; }
static const struct AnimState *newest(const Obj *o, const struct AnimFigure **f)
{
    *f = o && o->anim_ctl ? o->anim_ctl->fig : NULL;
    return *f ? &(*f)->st[(*f)->states > 1] : NULL;
}
static int total_time(Obj *o)
{
    const struct AnimFigure *f;
    const struct AnimState *s = newest(o, &f);
    return s ? anim_set_end_time(s->anim & 0x8000 && f->alt_set ? f->alt_set : f->set, s->anim & 0x7fff) : 0;
}
static int time_left(Obj *o)
{
    const struct AnimFigure *f;
    const struct AnimState *s = newest(o, &f);
    return s ? total_time(o) - s->time : 0;
}

/* CActor's movement request (+0x160): how long and which way it is thrown */
static int current_motion(Obj *o, float *scale, float vel[4])
{
    Request *r = o->motion ? o->motion->move : NULL;
    if (!r || REQ_DEAD(r) || r->master != o) return 0;
    if (REQ_TYPE(r) == SVC_COMP_MOTION) memcpy(vel, r->u.comp_motion.vel, 16);
    else if (REQ_TYPE(r) == SVC_THROW) memcpy(vel, r->u.throw_motion.vel, 16);
    else return 0;
    *scale = r->lifetime;
    return 1;
}

static void sparks_sfx(int32_t id, float volume, float pitch, const float pos[4], float falloff) { sound_play_sfx(id, volume, pitch, pos, falloff, 0, 0); }
static uint32_t pickup_particle(int id, const float pos[4], const float dir[4]) { return (uint32_t)pfx_generate(id, pos, dir, -1.0f); }
static void pickup_particle_end(uint32_t id) { pfx_destroy((int32_t)id, 0); }
static void sfx_flat(int id) { sound_play_2d(id, 1.0f, 0.0f, 0.0f, 0.0f, 0); }
static void sfx_forced(int id, float volume) { sound_force_2d(id, volume, 0.0f, 0.0f, 0.0f, 0, 1); }
/* SetBlast's trigger (0xb1236 / 0xb123c): moved with its corners (0x96530), then its element made again (0x96180) */
static void trigger_move(Obj *o, const float at[4])
{
    trigger_move_to((TriggerObj *)o, at[0], at[1], at[2]);
    trigger_reset((TriggerObj *)o);
}

/* ---- the hero's weapon effects ---------------------------------------------------------------- */

static int hero_pfx(int effect, const float pos[4], const float dir[4]) { return pfx_generate(effect, pos, dir, -1.0f); }
static void *hero_pfx_attach(int id, int bone)
{
    PfxObj *p = pfx_of(id);
    return p && put_on_bone(world.player, p, bone, 0, NULL) ? p : NULL;
}
static int hero_bone(int kind)                                               /* 0x26290: the first bone of the list */
{
    const struct AnimController *c = world.player ? world.player->anim_ctl : NULL;
    uint32_t n = 0;
    const uint32_t *b = c && c->fig && c->fig->set ? anim_set_bone_index(c->fig->set, kind, &n) : NULL;
    return b && n ? (int)b[0] : -1;
}
static int hero_pfx_alive(int id) { return pfx_of(id) != NULL; }

/* ---- the script commands ---------------------------------------------------------------------- */

static Obj *arg_obj(vaddr L, int i) { return get_obj((const char *)(vm_base + lua_tostring(L, i))); }

static int b_attach_pfx_to_bone(vaddr L, int idx)                            /* 0xb2e70 */
{
    (void)idx;
    int n = lua_gettop(L);
    if (n < 3 || !script_verify_arg_type(L, LUA_TSTRING, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 2) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    Obj *a = arg_obj(L, 1);
    int point = lua_f2i(lua_tonumber(L, 2)), effect = lua_f2i(lua_tonumber(L, 3));
    if (!a || !(a->flags114 & OBJ_IS_ANIM)) return 0;
    if (n == 3) {
        effect_on_bone(a, effect, point == -1 ? 0 : point, point != -1);
        return 0;
    }
    if (!script_verify_arg_type(L, LUA_TSTRING, 4)) return 0;
    Obj *o = arg_obj(L, 4);   /* one of the level's own particle objects */
    if (!o || !(o->flags114 & OBJ_IS_PARTICLE)) return 0;
    put_on_bone(a, (PfxObj *)o, point == -1 ? 0 : point, point != -1, NULL);
    return 0;
}

static int b_detach_pfx_from_bone(vaddr L, int idx)                          /* 0xb30f0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    Obj *a = arg_obj(L, 1);
    uint32_t effect = (uint32_t)lua_f2i(lua_tonumber(L, 2));
    if (!a || !(a->flags114 & OBJ_IS_ANIM) || !a->anim_ctl) return 0;
    for (int i = 0; i < a->anim_ctl->nattach; i++) {
        Obj *o = a->anim_ctl->attach[i].obj;
        if (!o || !(o->flags114 & OBJ_IS_PARTICLE) || ((PfxObj *)o)->effect != effect) continue;
        pfx_destroy_obj((PfxObj *)o, lua_tonumber(L, 3) == 1.0f);
        break;
    }
    return 0;
}

static int b_start_player_weapon_pfx(vaddr L, int idx)                       /* 0xb2930 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 4; i++) if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    if (world.player && arg_obj(L, 1) == world.player)
        player_start_weapon_pfx(lua_f2i(lua_tonumber(L, 2)), lua_f2i(lua_tonumber(L, 3)), lua_f2i(lua_tonumber(L, 4)));
    return 0;
}

static int b_stop_player_weapon_pfx(vaddr L, int idx)                        /* 0xb29f0 */
{
    (void)idx;
    int n = lua_gettop(L), soft = 1;
    if (n < 2 || !script_verify_arg_type(L, LUA_TSTRING, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    if (!world.player || arg_obj(L, 1) != world.player) return 0;
    if (n > 2 && script_verify_arg_type(L, LUA_TNUMBER, 3) && lua_tonumber(L, 3) != 1.0f) soft = 0;
    player_stop_weapon_pfx(lua_f2i(lua_tonumber(L, 2)), soft);
    return 0;
}

/* (effect (+0x304) is what DetachPFXFromBone looks for; the manager's objects carry it too) */
void game_links_install(void)
{
    lua_lib[410] = b_attach_pfx_to_bone;      /* AttachPFXToBone */
    lua_lib[411] = b_detach_pfx_from_bone;    /* DetachPFXFromBone */
    lua_lib[291] = b_start_player_weapon_pfx; /* StartPlayerWeaponPfx */
    lua_lib[292] = b_stop_player_weapon_pfx;  /* StopPlayerWeaponPfx */

    pfx_hook_obj_detach = off_bone;
    pfx_hook_obj_sector = parent_sector;

    w2w_hooks.trail = swing_trail;
    w2w_hooks.hit_spark = hit_spark;
    w2w_hooks.hit_blood = hit_blood;

    proj_hooks.hit_spark = hit_spark;
    proj_hooks.landed = shot_landed;
    proj_hooks.hit_blood = hit_blood;
    proj_hooks.has_ability = player_have_ability;
    proj_hooks.hero = hero_is;
    proj_hooks.hit_kind = player_arrow_damage_type;
    proj_hooks.bone_hit = shot_in_body;
    proj_hooks.bone_hits = proj_forced_hits;
    proj_hooks.detach = shot_off;
    proj_hooks.trail = shot_trail;
    proj_hooks.kill = obj_die;
    proj_hooks.pin = pin;
    proj_hooks.knockback = knockback;
    proj_hooks.stun = shield_alight;
    proj_hooks.brain_busy = brain_busy;
    proj_hooks.block_point = stuck_on;
    proj_hooks.carry = carry_start;
    proj_hooks.release = carry_end;
    proj_hooks.particle = shot_particle;
    proj_hooks.particle_gen = shot_particle_gen;
    proj_hooks.particle_follow = shot_particle_follow;
    proj_hooks.particle_stop = shot_particle_stop;
    proj_hooks.destroy_particle = pfx_destroy;
    proj_hooks.sound = sound_play_at;
    proj_hooks.sound_pitch = sound_pitch;
    proj_hooks.sound2d = sfx_flat;
    proj_hooks.shake_heavy = shake_now;
    proj_hooks.shake = shot_shake;
    proj_hooks.warn_target = warn_warg;
    trigger_hooks.occupy = trigger_occupy;
    actor_hooks.camera_shake = anim_shake;
    boulder_hooks.crush = boulder_crush;
    boulder_hooks.set_damage_state = boulder_break;
    flock_hooks.set_next_anim = flock_anim;

    prog_hooks.hp = hero_hp;
    prog_hooks.max_hp = hero_max_hp;
    prog_hooks.set_hp = hero_set_hp;
    prog_hooks.add_hp = hero_add_hp;
    prog_hooks.arrows = hero_arrows;

    damage_hooks.take_damage = take_damage;
    damage_hooks.update_gradual_burn = actor_update_gradual_burn;

    actor_hooks.killed_by_player = player_killed_by_player;
    actor_hooks.attachment_ressurect = attachment_ressurect;
    actor_hooks.particle_kill = particle_kill;
    actor_hooks.sfx = sfx_at;
    actor_hooks.flame_start = flame_start;
    actor_hooks.flame_stop = flame_stop;
    actor_hooks.breath = breath;
    actor_hooks.bone_particle = bone_particle;
    actor_hooks.trigger_particle = at_particle;

    blast_hooks.electrify = actor_electrify;

    anim_hooks.get_model_orientation = get_orientation;
    anim_hooks.set_model_orientation = set_orientation;
    anim_hooks.set_facing = set_ctl_facing;
    anim_hooks.time_left = time_left;
    anim_hooks.total_time = total_time;

    coll_hooks.current_motion = current_motion;
    hud_hooks.max_health = actor_get_max_health;
    hud_hooks.target_kind = faced_kind;
    hud_hooks.target_anim = faced_state;
    hud_hooks.sfx = sfx_flat;
    film_hooks.sfx = sfx_forced;
    fx_hooks.play_sfx = sparks_sfx;
    fx_hooks.heat_haze = look_add_haze;
    fx_hooks.light_glow = look_add_glow;
    gameobj_hooks.particle = shot_particle;
    item_hooks.trigger_move = trigger_move;

    pickup_hooks.particle_create = pickup_particle;
    pickup_hooks.particle_destroy = pickup_particle_end;
    pickup_hooks.play_sfx = sfx_flat;

    player_hooks.can_link = linked_can_start;
    anim_ctl_play_linked = linked_play;
    player_hooks.pfx_start = hero_pfx;
    player_hooks.pfx_attach = hero_pfx_attach;
    player_hooks.pfx_stop = pfx_destroy;
    player_hooks.pfx_alive = hero_pfx_alive;
    player_hooks.bone_of_kind = hero_bone;
}
