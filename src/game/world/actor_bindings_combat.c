/* Script commands: health, damage, death and coming back, attacks and blocks, projectiles and weapons.
 * Moved out of actor_bindings.c unchanged (its comment lists where each command came from). */
#include "object.h"
#include "brain.h"
#include "triggers.h"
#include "target.h"
#include "gamedb.h"
#include "gamedata.h"
#include "progression.h"
#include "actor.h"
#include "machine.h"
#include "collision.h"
#include "../player/player.h"
#include "../camera/camera.h"
#include "../bard/bard.h"
#include "../anim/animstate.h"
#include "../anim/controller.h"
#include "../anim/animobj.h"
#include "projectile.h"
#include "prop.h"
#include "scene.h"
#include "spawner.h"
#include "linked.h"
#include "triggerobj.h"
#include "../fx/pfx.h"
#include "gameobj.h"
#include "service.h"
#include "script/lua.h"
#include "script/ltable.h"
#include "platform.h"
#include <float.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "inputs.h"
#include "actor_bindings_internal.h"


/* _stricmp: ASCII letters compared without case */
static int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y || !x) return x - y;
    }
}

static int b_no_die(vaddr L, int idx)                                        /* 0xae5d0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float n = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "NoDie");   /* +0x110 bit 2: damage stops at a tenth of the health */
    if (o) o->flags100 = (uint8_t)((o->flags100 & ~4u) | (n != 0.0f ? 4u : 0u));
    return 0;
}

static int b_unflag_attacking(vaddr L, int idx)                              /* 0xa9b50 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "UnFlagAttacking");
    if (o) o->flags49c &= ~0x400u;
    return 0;
}

static int b_close_to_death(vaddr L, int idx)                                /* 0xaec80 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    Obj *o = named(L, 1, "SetCloseToDeathTrigger");
    Obj *t = get_obj(arg_str(L, 2));
    if (o) o->last_stand = t;
    return 0;
}

static int b_damage_proxy(vaddr L, int idx)                                  /* 0xaebc0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    float n = lua_tonumber(L, 3);
    Obj *o = named(L, 2, "SetDamageProxy");
    if (!o) return 0;
    o->damage_proxy = n != 0.0f ? get_obj(arg_str(L, 1)) : NULL;
    return 0;
}

static int b_recover(vaddr L, int idx)                                       /* 0xad400 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "Recover");
    if (o) o->flags49c |= 0x80;
    return 0;
}

static int b_kb_flag(vaddr L, int idx)                                       /* 0xad950 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = named(L, 1, "SetKBFlag");
    float n = lua_tonumber(L, 2);
    if (!o) return 0;
    o->flags49c = (o->flags49c & ~0x1000u) | (n != 0.0f ? 0x1000u : 0u);
    o->anim_scale = n != 0.0f ? 0.0f : 1.0f;
    return 0;
}

static int b_set_invincible(vaddr L, int idx)                                /* 0xab110 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    int on = lua_f2i(lua_tonumber(L, 2));
    Obj *o = named(L, 1, "SetInvincible");
    if (o) o->flags100 = (uint8_t)((o->flags100 & ~1u) | (on != 0));
    return 0;
}

static int b_get_invincible(vaddr L, int idx)                                /* 0xab190 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetInvincible");
    return push_bool(L, o && (o->flags100 & 1));
}

static int b_im_a_damage_box(vaddr L, int idx)                               /* 0xaa510 */
{
    (void)idx;
    if (!script_verify_num_args(L, 0)) return 0;
    if (script_current_obj) script_current_obj->flags102 |= 0x10;
    return 0;
}

static int b_get_health(vaddr L, int idx)                                    /* 0xaabf0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetHealth");
    lua_pushnumber(L, o && (o->flags114 & OBJ_IS_GAME) ? (float)o->health : 0.0f);
    return 1;
}

static int b_get_max_health(vaddr L, int idx)                                /* 0xaadc0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetMaxHealth");
    lua_pushnumber(L, o && (o->flags114 & OBJ_IS_GAME) ? (float)max_health_of(o) : 0.0f);
    return 1;
}

/* the x87 product of an int and a float, truncated like _ftol (0x80000000 when out of range) */
static int32_t ftol_d(double v)
{
    if (!(v > -2147483649.0 && v < 2147483648.0)) return INT32_MIN;
    return (int32_t)v;
}

static int b_set_health(vaddr L, int idx)                                    /* 0xaac70 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TNUMBER, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TSTRING, 3)) return 0;
    float n = lua_tonumber(L, 1);
    const char *mode = arg_str(L, 2);
    Obj *o = named(L, 3, "SetHealth");
    if (!o || !(o->flags114 & OBJ_IS_GAME)) return 0;
    if (!ci_cmp(mode, "Increase")) o->health += lua_f2i(n);
    else if (!ci_cmp(mode, "Absolute")) o->health = lua_f2i(n);
    else if (!ci_cmp(mode, "Percent")) o->health = ftol_d((double)max_health_of(o) * (double)n);
    if (max_health_of(o) < o->health) o->health = max_health_of(o);   /* after any mode */
    return 0;
}

/* ObjectDie (command 60, 0xab200): (object) - a CActor (+0x124 bit 9) counted on the Helm's Deep
 * meter (+0x500, IncHelmsDeepHUD) comes off it (ClHud 0xcc910 / 0xcc890) and dies (vtable
 * +0x90); another object dies when +0x124 bit 4 is set. An unknown name: the original reads
 * through NULL; logged. */
static int b_object_die(vaddr L, int idx)                                    /* 0xab200 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "ObjectDie");
    if (!o) return 0;
    if (o->flags114 & OBJ_IS_ACTOR) {
        if (o->on_hud_meter) {
            int n = damage_hooks.meter_now ? damage_hooks.meter_now() : 0;
            if (damage_hooks.meter_set) damage_hooks.meter_set(n - 1);
            o->on_hud_meter = 0;
        }
        obj_die(o);
    } else if (o->flags114 & OBJ_IS_GAME) {
        obj_die(o);
    }
    return 0;
}

/* MakeReadyForRespawn (command 158, 0xab5b0): (object, on) - +0x3b8 (waiting in a spawner's pool)
 * = on != 0 (a NaN counts as on); nothing for an unknown name */
static int b_make_ready_for_respawn(vaddr L, int idx)                        /* 0xab5b0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o) return 0;
    float on = lua_tonumber(L, 2);
    o->in_pool = on != 0.0f;
    return 0;
}

/* OverrideCharStats (command 234, 0xa9e80): (character, far, engage, health factor, engage cost,
 * lose distance, react delay, flag) - a string and 7 numbers. Only a living object (vtable +0xa0:
 * health > 0). Each of far (+0x318), engage (+0x31c) and react delay (+0x368) is the argument, or
 * the enemy record's (+0xc8 / +0xcc / +0x110) when the argument is below 0 (a NaN counts as not
 * below). Health: the current health (vtable +0x98) times the factor, chopped (__ftol of the
 * x87 product); above GetMaxHealth (vtable +0xa4) it becomes both the maximum and the health,
 * otherwise the health (at least 1). The engage cost (+0x36c) is the argument kept within 0 ..
 * 1; the lose distance (+0x348) is set only above 5, and with it the follow "near" distance
 * (+0x34c) 4.5 less when it is at most 15; +0x49c bit 9 = the flag != 0 (chopped). An unknown
 * name, or a living object without an enemy record: the original reads through NULL; logged. */
static int b_override_char_stats(vaddr L, int idx)                           /* 0xa9e80 */
{
    (void)idx;
    if (!script_verify_num_args(L, 8) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 8; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    const char *name = arg_str(L, 1);
    float far_ = lua_tonumber(L, 2), engage = lua_tonumber(L, 3), factor = lua_tonumber(L, 4);
    float cost = lua_tonumber(L, 5), lose = lua_tonumber(L, 6), delay = lua_tonumber(L, 7);
    int flag = lua_f2i(lua_tonumber(L, 8)) != 0;
    Obj *o = get_obj(name);
    if (!o) {
        plat_log(PLAT_LOG_WARN, "OverrideCharStats: no object '%s' (the original reads through NULL)", name);
        return 0;
    }
    if (!(o->health > 0)) return 0;
    const EnemyRecord *r = enemy_db_record(o->enemy_id);
    if (!r && (far_ < 0.0f || engage < 0.0f || delay < 0.0f)) {
        plat_log(PLAT_LOG_WARN, "OverrideCharStats: '%s' has no enemy record (the original reads through NULL)", name);
        return 0;
    }
    o->range_far = far_ < 0.0f ? r->vision_range : far_;
    o->dist_engage = engage < 0.0f ? r->hearing_range : engage;
    o->react_delay = delay < 0.0f ? r->reaction_speed : delay;
    int hp = ftol_d((double)o->health * (double)factor);
    if (hp > max_health_of(o)) {
        o->max_health = hp;
        o->health = hp;
    } else {
        o->health = hp > 0 ? hp : 1;
    }
    if (cost > 1.0f) o->engage_cost = 1.0f;   /* (a NaN stays) */
    else o->engage_cost = cost < 0.0f ? 0.0f : cost;
    if (lose > 5.0f) {
        if (lose <= 15.0f) o->follow_near = (float)((double)lose - 4.5);
        o->lose_dist = lose;
    }
    o->flags49c = (o->flags49c & ~0x200u) | (flag ? 0x200u : 0u);
    return 0;
}

static int b_set_projectiles(vaddr L, int idx)                               /* 0xaeec0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TNUMBER, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TSTRING, 3)) return 0;
    float n = lua_tonumber(L, 1);
    const char *mode = arg_str(L, 2);
    Obj *o = named(L, 3, "SetProjectiles");
    if (!o || !(o->flags114 & OBJ_IS_GAME)) return 0;
    if (!ci_cmp(mode, "Increase")) o->arrow_count = (int16_t)(o->arrow_count + (int16_t)lua_f2i(n));
    else if (!ci_cmp(mode, "Absolute")) o->arrow_count = (int16_t)lua_f2i(n);
    else if (!ci_cmp(mode, "Percent")) o->arrow_count = (int16_t)ftol_d((double)o->max_arrows * (double)n);
    if (o->max_arrows < o->arrow_count) o->arrow_count = o->max_arrows;   /* after any mode */
    return 0;
}

/* ---- the weapon -------------------------------------------------------------------------- */

/* ClGameObj::setWeaponStatsFromID 0x8ca60 */
static void set_weapon_stats(Obj *o, int id)
{
    o->weapon_id = id;
    if (id == -1) return;
    const WeaponRecord *w = weapon_db_record(id);
    if (!w) { plat_log(PLAT_LOG_WARN, "SetWeaponID: no weapon %d (the original reads through NULL)", id); return; }
    o->health = o->max_health = w->hit_points;
    o->weapon_damage = w->damage;
    for (int k = 0; k < 6; k++) o->weapon_rumble[k] = w->rumble[k];
}

static int b_set_weapon_id(vaddr L, int idx)                                 /* 0xa67c0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2)) return 0;
    Obj *o = named(L, 1, "SetWeaponID");
    int id = lua_f2i(lua_tonumber(L, 2));
    if (o && id >= 0) set_weapon_stats(o, id);
    return 0;
}

/* EventManager::EventWeaponCollisionOff 0xc6790: the object's Weapon2World requests (service
 * 0x19) that do not run out by themselves end */
static int b_weapon_collision_off(vaddr L, int idx)                          /* 0xa5c90 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    Service *s = services.services[SVC_WEAPON2WORLD];
    if (!s) return 0;
    for (Request *r = s->head; r; r = r->next)
        if (r->master == o && REQ_DIECOND(r) != 1) { r->b0 |= 0x40; s->count--; }
    return 0;
}

static int b_set_recover_time(vaddr L, int idx)                              /* 0xa5010 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    float t = lua_tonumber(L, 2);
    Brain *b = brain_of(named(L, 1, "SetRecoverTime"), "SetRecoverTime");
    if (b) b->alert_time = t;   /* brain Xbox +0xfc */
    return 0;
}

static int b_stand_up(vaddr L, int idx)                                      /* 0xa4be0 */
{
    (void)idx;
    if (lua_gettop(L) < 1 || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = named(L, 1, "StandUp");
    float t = 0.0f;
    if (lua_gettop(L) >= 2 && script_verify_arg_type(L, LUA_TNUMBER, 2)) t = lua_tonumber(L, 2);
    if (!o) return 0;
    if (t > 0.0f) o->stand_up_timer = t;   /* CActor 0x80660 */
    else o->flags49c &= ~ACTOR_ON_GROUND;
    return 0;
}

static int block_common(vaddr L, int on)
{
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, on ? "Block" : "Unblock");
    if (!o) return 0;
    o->flags49c = on ? o->flags49c | 0x20u : o->flags49c & ~ACTOR_BLOCKING;   /* CActor 0x80610 / 0x80620 */
    if (o == world.player) {   /* ClPlayer::smbBlocking (0x43b1b4); unblocking also clears smBlockTimer */
        player.timing = (uint8_t)on;
        if (!on) player.timed = 0.0f;
    }
    return 0;
}

static int b_block(vaddr L, int idx) { (void)idx; return block_common(L, 1); }     /* 0xa9ba0 */
static int b_unblock(vaddr L, int idx) { (void)idx; return block_common(L, 0); }   /* 0xa9c00 */

static int b_end_damaging(vaddr L, int idx)                                  /* 0xa4d70 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    msg_defer_simple(0x35, get_obj(arg_str(L, 1)), NULL, 0);   /* the damage box stops */
    return 0;
}

static int b_on_shield_broken(vaddr L, int idx)                              /* 0xaeff0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (o && (o->flags114 & OBJ_IS_ACTOR)) actor_end_shield_flame(o, 1);   /* CActor::endShieldFlame 0x816a0 */
    return 0;
}

static int b_set_aragorn_arrow(vaddr L, int idx)                             /* 0xa6730 */
{
    (void)idx;
    /* setAragornArrowName 0xe47d0 is empty on the Xbox */
    if (args_s(L)) (void)arg_str(L, 1);
    return 0;
}

/* BeginDamaging(from, to, a, b, c): message 0x34 to `to` from `from`, +0x14 a, +0x18 b, +0x1c c */
static int b_begin_damaging(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    for (int i = 3; i <= 5; i++) if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    int a = lua_f2i(lua_tonumber(L, 3)), b = lua_f2i(lua_tonumber(L, 4));
    float c = lua_tonumber(L, 5);
    Obj *to = get_obj(arg_str(L, 2)), *from = get_obj(arg_str(L, 1));
    Msg *m = msg_alloc();
    if (!m) return 0;
    m->type = 0x34;
    m->target = to;
    m->sender = from;
    m->w14.i = a;
    m->w18.i = b;
    m->w1c.i = lua_f2i(c);
    msg_defer(m);
    return 0;
}

static int b_bleed(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1))
        (void)get_obj(arg_str(L, 1));
    return 0;
}

static void stop_damage_box(Obj *o, void *ctx)
{
    (void)ctx;
    if (o->flags102 & 0x10) msg_trigger(o, 0x33);
}

static int b_stop_all_damage_boxes(vaddr L, int idx)
{
    (void)L; (void)idx;
    world_foreach(1u << OBJT_TRIGGER, stop_damage_box, NULL);
    return 0;
}

/* CActor::Attack 0x80410 */
void actor_attack(Obj *a, int kind)
{
    Brain *b = a->brain;
    if (!b) return;
    if (!brain_paused(b) && !b->target) return;
    if (b->target == world.player) player_impending_attack_notify(a);
    switch (kind) {
    case 5: anim_input_of(a, 0x26); break;
    case 4: anim_input_of(a, 0x30); break;
    case 3: anim_input_of(a, 0x0d); anim_input_of(a, 0x39); break;
    case 2: anim_input_of(a, 0x0f); break;
    case 1: case 0: {
        Obj *p = b->target;
        if (a->type == 3 && p && p == world.player) {
            const EnemyRecord *r = enemy_db_record(a->enemy_id);
            if (!r) { plat_log(PLAT_LOG_WARN, "Attack: '%s' has no enemy record %d (the original reads through NULL)", a->name, a->enemy_id); break; }
            int link;
            if (r->id == 4) link = actor_health(p) > 0 && gcfg_stats(gcfg_hero())->damage_kind == 0;
            else link = r->id == 0x5e || r->linkattack_block_time <= player.timed;
            if (link && player_hooks.can_link && player_hooks.can_link(a, p)) {
                a->link_target = p;
                brain_force_target(b, p);
                b->keep_time = 1.0f;
                p->link_target = a; player_state.lock_target1 = a;
                anim_input_of(a, 0x29);
                anim_input_of(p, 0x2a);
                p->lock_target = a; player_state.lock_target3 = a;
                p->struck_by = NULL;
                break;
            }
            if (r->id == 0x5e) brain_ctrl_input(&b->ctrl, INP_BRAIN_CLIMB);
        }
        anim_input_of(a, kind == 1 ? 0x0e : 0x0c);
        break;
    }
    default: break;
    }
    Obj *t = b->target;
    if (t && (t->flags114 & OBJ_IS_ACTOR) && t->brain) brain_swung_at(t->brain, a);
}

static int b_attack(vaddr L, int idx)                                        /* 0xa4ae0 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    int kind = lua_f2i(lua_tonumber(L, 2));
    Obj *a = named(L, 1, "Attack");
    if (brain_of(a, "Attack")) actor_attack(a, kind);
    return 0;
}

static int b_def_attack_on(vaddr L, int idx)                                 /* 0xa5be0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) player_last_attack_type = 3;
    return 0;
}

static int b_set_player_on_attack_trigger(vaddr L, int idx)                  /* 0xa82a0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    player_attack_trigger = get_obj(arg_str(L, 1));
    return 0;
}

static int b_flag_attacking(vaddr L, int idx)                                /* 0xa9a90 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "FlagAttacking");
    if (!o) return 0;
    o->flags49c |= 0x400u;
    Brain *b = brain_of(o, "FlagAttacking");
    Obj *t = b ? b->target : NULL;
    if (!t) return 0;
    msg_defer_simple(MSG_SWUNG_AT, t, o, 0);   /* SwungAt, deferred (MessageManager 0xc7030) */
    if (o == world.player && (t->flags114 & OBJ_IS_ACTOR)) {
        if (!(t->flags49c & ACTOR_ON_GROUND)) encounter.last_player_attackers[0] = t;
        if (player_attack_trigger) msg_trigger(player_attack_trigger, 1);
    }
    return 0;
}

static int b_on_combo_break(vaddr L, int idx)                                /* 0xa7580 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) player_on_combo_break();
    return 0;
}

static int b_kill_projectiles(vaddr L, int idx)                              /* 0xa8470 */
{
    (void)L; (void)idx;
    proj_kill_all();   /* killAllProjectiles 0xd43b0 */
    return 0;
}

/* FireProjectile (command 168, 0xab6b0): (character, launch point, type) - strings 1 / 2, number 3.
 * The type: the character's enemy record's ENEMY_ARROW_TYPE (+0xa0; -1 gives 0), the third
 * argument unless -1, and for a prop launch point (type 7) its own enemy record's (when it has
 * one, -1 included). A CActor (+0x124 bit 9) fires from a launch point with +0x124 bit 5
 * (CActor::fireProjectile 0x83a10, actor.c). Unknown names / no enemy record: the original
 * reads through NULL; logged. */
static int b_fire_projectile(vaddr L, int idx)                                /* 0xab6b0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    const char *an = arg_str(L, 1), *pn = arg_str(L, 2);
    int n = lua_f2i(lua_tonumber(L, 3));
    Obj *a = get_obj(an), *p = get_obj(pn);
    if (!a || !p) {
        plat_log(PLAT_LOG_WARN, "FireProjectile: no object '%s' (the original reads through NULL)", a ? pn : an);
        return 0;
    }
    const EnemyRecord *r = enemy_db_record(a->enemy_id);
    if (!r) {
        plat_log(PLAT_LOG_WARN, "FireProjectile: '%s' has no enemy record (the original reads through NULL)", an);
        return 0;
    }
    int type = r->arrow_type != -1 ? r->arrow_type : 0;
    if (n != -1) type = n;
    if (p->type == OBJT_PROP) {
        const EnemyRecord *pr = enemy_db_record(p->enemy_id);
        if (pr) type = pr->arrow_type;
    }
    if ((a->flags114 & OBJ_IS_ACTOR) && (p->flags114 & OBJ_IS_PROP)) {
        float from[4] = { p->pos.x, p->pos.y, p->pos.z, 1.0f };   /* (+0xfc: 1) */
        actor_fire_projectile(a, from, type);
    }
    return 0;
}

/* SetProjectileVelocity (command 169, 0xabbc0): (character, x, y, z) - a CActor's launch velocity
 * (+0x394 = x, y, z, 1: 0x813c0) */
static int b_set_projectile_velocity(vaddr L, int idx)                       /* 0xabbc0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4)) return 0;
    const char *name = arg_str(L, 1);
    float x = lua_tonumber(L, 2), y = lua_tonumber(L, 3), z = lua_tonumber(L, 4);
    Obj *o = get_obj(name);
    if (!o) {
        plat_log(PLAT_LOG_WARN, "SetProjectileVelocity: no object '%s' (the original reads through NULL)", name);
        return 0;
    }
    if (o->flags114 & OBJ_IS_ACTOR) {
        o->proj_vel[0] = x; o->proj_vel[1] = y; o->proj_vel[2] = z; o->proj_vel[3] = 1.0f;
    }
    return 0;
}

/* PlayerBowCharged (command 323, 0xa7300): (object, on) - only for the player: the next shots are
 * charged (0x43b1d0 = on != 0; a NaN counts as on) */
static int b_player_bow_charged(vaddr L, int idx)                            /* 0xa7300 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    if (get_obj(arg_str(L, 1)) != world.player) return 0;
    float on = lua_tonumber(L, 2);
    player.bow_charged = 1;
    if (on == 0.0f) player.bow_charged = 0;
    return 0;
}

/* FireProjectileFromObject (command 255, 0xab7c0): (object, width, height, aim x, y, z, flight
 * time, gravity, type, a name (read, not used), across, up, a name (looked up, not used)) - 13
 * arguments, strings 1 / 10 / 13, numbers the rest. Only an object with +0x124 bit 1 fires, from
 * its position (+0xf0, w 1) at (x, y, z, 1): with `across` and `up` both at most 1 one shot
 * (fireProjectileAtWithBlast 0xd45d0, its unused 7th argument across != 0, the +0x5b0 flag
 * up == 0), else the volley (0xd4790). An unknown object's name: the original reads through
 * NULL; logged. */
static int b_fire_projectile_from_object(vaddr L, int idx)                   /* 0xab7c0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 13)) return 0;
    static const int str[13] = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1 };
    for (int i = 0; i < 13; i++)
        if (!script_verify_arg_type(L, str[i] ? LUA_TSTRING : LUA_TNUMBER, i + 1)) return 0;
    const char *name = arg_str(L, 1);
    float width = lua_tonumber(L, 2), height = lua_tonumber(L, 3);
    float aim[4] = { lua_tonumber(L, 4), lua_tonumber(L, 5), lua_tonumber(L, 6), 1.0f };
    float time = lua_tonumber(L, 7), g = lua_tonumber(L, 8), type_f = lua_tonumber(L, 9);
    (void)arg_str(L, 10);
    float across = lua_tonumber(L, 11), up = lua_tonumber(L, 12);
    const char *other = arg_str(L, 13);
    Obj *o = get_obj(name);
    if (!o) {
        plat_log(PLAT_LOG_WARN, "FireProjectileFromObject: no object '%s' (the original reads through NULL)", name);
        return 0;
    }
    if (!(o->flags114 & OBJ_IS_SCRIPT)) return 0;
    int type = lua_f2i(type_f);
    (void)get_obj(other);
    float from[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };   /* (+0xfc: 1) */
    if (!(across > 1.0f) && !(up > 1.0f))   /* (FCOMP: a NaN counts as not above) */
        proj_fire_with_blast(o, from, aim, time, g, type, up == 0.0f);
    else
        proj_fire_volley(o, from, aim, time, g, width, height, across, up, type);
    return 0;
}

static int b_frc_attack_on(vaddr L, int idx)                                 /* 0xa5b80 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) {
        player_last_attack_type = 2;
        player_on_enter_frc_attack();   /* 0x989c0 */
    }
    return 0;
}

static int b_spd_attack_on(vaddr L, int idx)                                 /* 0xa5b20 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) {
        player_last_attack_type = 1;
        player_on_enter_spd_attack();   /* 0x9a140 */
    }
    return 0;
}

static int b_on_exit_fierce_attack(vaddr L, int idx)                         /* 0xa75d0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) player_on_exit_fierce_attack();   /* 0x99fe0 */
    return 0;
}

static int b_on_exit_speed_attack(vaddr L, int idx)                          /* 0xa74e0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) player_on_exit_speed_attack();   /* 0x99ef0 */
    return 0;
}

/* the player's: ClSceneRegistration's 0xe47d0, an empty function - nothing happens */
static int b_on_exit_block(vaddr L, int idx)                                 /* 0xa48c0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    (void)get_obj(arg_str(L, 1));
    return 0;
}

/* a character (+0x124 bit 4): an animated one (bit 9) gets anim input 1 (CAnimStateController::
 * Input 0x53090 on +0x3d8), then ApplyDamage (vtable +0xa8) 10000 of kind 6 */
static int b_kill_this_obj(vaddr L, int idx)                                 /* 0xaed80 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "KillThisObj");
    if (!o || !(o->flags114 & OBJ_IS_GAME)) return 0;
    if ((o->flags114 & OBJ_IS_ACTOR) && o->anim_state) anim_state_input(o->anim_state, INP_DIE);
    obj_apply_damage(o, 10000, 6);
    return 0;
}

/* (name [, time]): CActor::Fall 0x80630 - a time of 0 or less (0x18ac58 = 0) sets +0x49c bit 6,
 * any other is the fall timer +0x528 (actor_update counts it down, then bit 6) */
static int b_fall(vaddr L, int idx)                                          /* 0xa4b50 */
{
    (void)idx;
    float t = 0.0f;
    if (lua_gettop(L) < 1 || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = named(L, 1, "Fall");
    if (lua_gettop(L) > 1 && script_verify_arg_type(L, LUA_TNUMBER, 2)) t = lua_tonumber(L, 2);
    if (!o) return 0;   /* (the Xbox goes on with NULL) */
    if (t <= 0.0f) o->flags49c |= ACTOR_ON_GROUND;
    else o->fall_timer = t;
    return 0;
}

/* (name, name): message 0x32 (deferred) to the first from the second; an unknown second is NULL,
 * a second that is not a string sends it from no one */
static int b_knock_back(vaddr L, int idx)                                    /* 0xa4e60 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    Obj *from = NULL;
    if (script_verify_arg_type(L, LUA_TSTRING, 2)) from = get_obj(arg_str(L, 2));
    msg_defer_simple(0x32, o, from, 0);
    return 0;
}

/* ---- batch 11: CauseDamage 0xa9c70 [177], Sparks 0xac410 [236], GetNumSpawnedDead 0xa6620
 * [427], PlayPFX 0xb2be0 [191], KillPFX 0xb28b0 [192] ------------------------------------- */

/* (name, amount): ApplyDamage (vtable +0xa8) of the amount cut to an int (_ftol), kind 0; an
 * animated object (+0x124 bit 9) that is the player also drains the kill meter (0x98ef0) */
static int b_cause_damage(vaddr L, int idx)                                  /* 0xa9c70 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    Obj *o = named(L, 1, "CauseDamage");
    int amount = (int)lua_tonumber(L, 2);
    if (!o) return 0;   /* (the Xbox reads through NULL) */
    obj_apply_damage(o, amount, 0);
    if ((o->flags114 & OBJ_IS_ACTOR) && o == world.player) player_damage_kill_meter(amount);
    return 0;
}

/* (name, other [, particle, sound 1, sound 2, sound 3 [, third]]): CActor::Sparks 0x80690 on the
 * first (an animated object, +0x124 bit 9) with the second as the other; the numbers cut to
 * ints, -1 when left out; the third looked up first, as on the Xbox */
static int b_sparks(vaddr L, int idx)                                        /* 0xac410 */
{
    (void)idx;
    int n = lua_gettop(L);
    int v[4] = { -1, -1, -1, -1 };
    Obj *third = NULL;
    if (n < 2 || !script_verify_arg_type(L, LUA_TSTRING, 1) || !script_verify_arg_type(L, LUA_TSTRING, 2))
        return 0;
    for (int k = 0; k < 4; k++)
        if (n > 2 + k && script_verify_arg_type(L, LUA_TNUMBER, 3 + k)) v[k] = (int)lua_tonumber(L, 3 + k);
    if (n > 6 && script_verify_arg_type(L, LUA_TSTRING, 7)) third = get_obj(arg_str(L, 7));
    Obj *o = get_obj(arg_str(L, 1)), *other = get_obj(arg_str(L, 2));
    if (other && o && (o->flags114 & OBJ_IS_ACTOR)) actor_sparks(o, other, v[0], v[1], v[2], v[3], third);
    return 0;
}

/* every enemy that is on and alive: anim input 1 and 10,000 of damage of kind 6 (which nothing stops) */
static int b_kill_all_enemies(vaddr L, int idx)                              /* 0xb1490 */
{
    (void)L; (void)idx;
    for (Obj *o = world.lists[OBJT_ACTOR3], *next; o; o = next) {
        next = o->next;
        if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) continue;
        if (o->anim_state) anim_state_input(o->anim_state, INP_DIE);
        obj_apply_damage(o, 10000, 6);
    }
    return 0;
}

static int b_deactivate_all_enemies(vaddr L, int idx)                        /* 0xb1560 */
{
    (void)L; (void)idx;
    for (Obj *o = world.lists[OBJT_ACTOR3], *next; o; o = next) {
        next = o->next;
        if ((o->flags101 & 0x10) && (o->flags101 & 0x40)) obj_set_active(o, 0);
    }
    return 0;
}

static int b_burst_into_flames(vaddr L, int idx)                             /* 0xa6dd0 */
{
    (void)idx;
    if (!args_types(L, "sn")) return 0;
    Obj *o = named(L, 1, "BurstIntoFlames");
    if (o) actor_burst_into_flames(o, lua_tonumber(L, 2), 3);
    return 0;
}

/* ---- batch 13: the hero's attacks, the bosses and the rest of what play needs ---------------- */

/* the player's attack states (by name, and only the player): what each leaves or starts */
static int player_state_call(vaddr L, void (*fn)(void))
{
    if (args_s(L) && get_obj(arg_str(L, 1)) == world.player) fn();
    return 0;
}
static void stab_now(void) { if (world.player && world.player->motion) motion_stab(world.player->motion); }   /* 0xc28e0 */
static void dev_attack_on(void) { player_last_attack_type = 0; player_on_enter_dev_attack(); }
static void kd_attack_on(void) { player_last_attack_type = 4; player_on_enter_kd_attack(); }
static int b_player_stab(vaddr L, int idx) { (void)idx; return player_state_call(L, stab_now); }                       /* 0xa5910 */
static int b_dev_attack_on(vaddr L, int idx) { (void)idx; return player_state_call(L, dev_attack_on); }                /* 0xa5ac0 */
static int b_kd_attack_on(vaddr L, int idx) { (void)idx; return player_state_call(L, kd_attack_on); }                  /* 0xa5c30 */
static int b_on_enter_block_react(vaddr L, int idx) { (void)idx; return player_state_call(L, player_start_link_combo_countdown); } /* 0xa4870 */
static int b_on_exit_ranged_attack(vaddr L, int idx) { (void)idx; return player_state_call(L, player_on_exit_bow_attack); } /* 0xa7530 */
static int b_on_exit_kb_attack(vaddr L, int idx) { (void)idx; return player_state_call(L, player_on_exit_kb_attack); } /* 0xa7620 */
static int b_on_exit_kd_attack(vaddr L, int idx) { (void)idx; return player_state_call(L, player_on_exit_kd_attack); } /* 0xa7670 */
static int b_on_exit_dev_attack(vaddr L, int idx) { (void)idx; return player_state_call(L, player_on_exit_dev_attack); } /* 0xa76c0 */
static int b_on_exit_kill_attack(vaddr L, int idx) { (void)idx; return player_state_call(L, player_on_exit_kill_attack); } /* 0xa7710 */

/* (character, ability 0..39): ClPlayer::usedAbility, for the player */
static int b_used_ability(vaddr L, int idx)                                  /* 0xae0b0 */
{
    (void)idx;
    if (!args_types(L, "sn")) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    int n = lua_f2i(lua_tonumber(L, 2));
    if (o && o == world.player && n >= 0 && n < 0x28) player_used_ability(n, NULL);
    return 0;
}

static int b_killed_by_player(vaddr L, int idx)                              /* 0xb0610 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "KilledByPlayer");
    if (o && (o->flags114 & OBJ_IS_ACTOR)) player_killed_by_player(o);
    return 0;
}

/* five enemies at most whose hit boxes the hero's blade is tested against however far they are
 * (Weapon2World reads the list) */
static int force_obb(vaddr L, int on)
{
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !(o->flags114 & OBJ_IS_COLL)) return 0;
    for (int i = 0; i < 5; i++)
        if (player_force_obb[i] == o) {
            if (on) return 0;
            player_force_obb[i] = NULL;
        }
    for (int i = 0; on && i < 5; i++)
        if (!player_force_obb[i]) { player_force_obb[i] = o; break; }
    return 0;
}
static int b_force_obb_on(vaddr L, int idx) { (void)idx; return force_obb(L, 1); }     /* 0xafe10 */
static int b_force_obb_off(vaddr L, int idx) { (void)idx; return force_obb(L, 0); }    /* 0xafea0 */

/* (from, character, x, y, z): projectile type 9 from the first's place, 75 ahead, carrying the
 * character (the spawners that shoot their orcs in) */
static int b_fire_projectile_with_actor(vaddr L, int idx)                    /* 0xaba90 */
{
    (void)idx;
    if (!args_types(L, "ssnnn")) return 0;
    Obj *o = named(L, 1, "FireProjectileWithActor"), *a = get_obj(arg_str(L, 2));
    if (!o) return 0;
    const float start[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    const float aim[4] = { lua_tonumber(L, 3), lua_tonumber(L, 4), lua_tonumber(L, 5), 1.0f };
    static const float vel[4] = { 0.0f, 75.0f, 0.0f, 1.0f };
    proj_fire_with_actor(o, start, aim, vel, 9, a);
    return 0;
}

static int b_ressurect(vaddr L, int idx)                                     /* 0xafd20 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "Ressurect");
    if (!o) return 0;
    msg_defer_simple(MSG_SPAWN, o, NULL, 0);
    o->in_pool = 0;
    return 0;
}

void actor_bindings_install_combat(void)
{
    lua_lib[386] = b_set_player_on_attack_trigger; /* SetPlayerOnAttackTrigger */
    lua_lib[195] = b_flag_attacking;          /* FlagAttacking */
    lua_lib[348] = b_on_combo_break;          /* OnComboBreak */
    lua_lib[30] = b_attack;                   /* Attack */
    lua_lib[375] = b_def_attack_on;           /* DefAttackOn */
    lua_lib[203] = b_bleed;                   /* Bleed */
    lua_lib[498] = b_stop_all_damage_boxes;   /* StopAllDamageBoxes */
    lua_lib[193] = b_begin_damaging;          /* BeginDamaging */
    lua_lib[394] = b_no_die;                  /* NoDie */
    lua_lib[196] = b_unflag_attacking;        /* UnFlagAttacking */
    lua_lib[415] = b_close_to_death;          /* SetCloseToDeathTrigger */
    lua_lib[412] = b_damage_proxy;            /* SetDamageProxy */
    lua_lib[273] = b_recover;                 /* Recover */
    lua_lib[304] = b_kb_flag;                 /* SetKBFlag */
    lua_lib[265] = b_set_invincible;          /* SetInvincible */
    lua_lib[406] = b_get_invincible;          /* GetInvincible */
    lua_lib[463] = b_im_a_damage_box;         /* ImADamageBox */
    lua_lib[58] = b_get_health;               /* GetHealth */
    lua_lib[187] = b_get_max_health;          /* GetMaxHealth */
    lua_lib[428] = b_set_health;              /* SetHealth */
    lua_lib[429] = b_set_projectiles;         /* SetProjectiles */
    lua_lib[171] = b_set_weapon_id;           /* SetWeaponID */
    lua_lib[50] = b_weapon_collision_off;     /* WeaponCollisionOff */
    lua_lib[37] = b_set_recover_time;         /* SetRecoverTime */
    lua_lib[175] = b_stand_up;                /* StandUp */
    lua_lib[31] = b_block;                    /* Block */
    lua_lib[32] = b_unblock;                  /* Unblock */
    lua_lib[194] = b_end_damaging;            /* EndDamaging */
    lua_lib[436] = b_on_shield_broken;        /* OnShieldBroken */
    lua_lib[160] = b_set_aragorn_arrow;       /* SetAragornArrow */
    lua_lib[414] = b_kill_projectiles;        /* KillProjectiles */
    lua_lib[255] = b_fire_projectile_from_object;   /* FireProjectileFromObject */
    lua_lib[168] = b_fire_projectile;         /* FireProjectile */
    lua_lib[169] = b_set_projectile_velocity; /* SetProjectileVelocity */
    lua_lib[323] = b_player_bow_charged;      /* PlayerBowCharged */
    lua_lib[234] = b_override_char_stats;     /* OverrideCharStats */
    lua_lib[60] = b_object_die;               /* ObjectDie */
    lua_lib[158] = b_make_ready_for_respawn;  /* MakeReadyForRespawn */
    lua_lib[374] = b_frc_attack_on;           /* FrcAttackOn */
    lua_lib[373] = b_spd_attack_on;           /* SpdAttackOn */
    lua_lib[349] = b_on_exit_fierce_attack;   /* OnExitFierceAttack */
    lua_lib[346] = b_on_exit_speed_attack;    /* OnExitSpeedAttack */
    lua_lib[354] = b_on_exit_block;           /* OnExitBlock */
    lua_lib[419] = b_kill_this_obj;           /* KillThisObj */
    lua_lib[174] = b_fall;                    /* Fall */
    lua_lib[178] = b_knock_back;              /* KnockBack */
    lua_lib[177] = b_cause_damage;            /* CauseDamage */
    lua_lib[236] = b_sparks;                  /* Sparks */
    lua_lib[483] = b_kill_all_enemies;   /* KillAllEnemies */
    lua_lib[497] = b_deactivate_all_enemies;   /* DeactivateAllEnemies */
    lua_lib[281] = b_burst_into_flames;   /* BurstIntoFlames */
    lua_lib[271] = b_on_exit_block;   /* OnExitBlockReact (the same empty function) */
    lua_lib[318] = b_player_stab;              /* PlayerStab */
    lua_lib[372] = b_dev_attack_on;            /* DevAttackOn */
    lua_lib[377] = b_kd_attack_on;             /* KDAttackOn */
    lua_lib[270] = b_on_enter_block_react;     /* OnEnterBlockReact */
    lua_lib[352] = b_on_exit_block;            /* OnExitLinkedAttack */
    lua_lib[347] = b_on_exit_ranged_attack;    /* OnExitRangedAttack */
    lua_lib[350] = b_on_exit_kb_attack;        /* OnExitKBAttack */
    lua_lib[351] = b_on_exit_kd_attack;        /* OnExitKDAttack */
    lua_lib[353] = b_on_exit_dev_attack;       /* OnExitDevAttack */
    lua_lib[355] = b_on_exit_kill_attack;      /* OnExitKillAttack */
    lua_lib[341] = b_used_ability;             /* UsedAbility */
    lua_lib[495] = b_killed_by_player;         /* KilledByPlayer */
    lua_lib[469] = b_force_obb_on;             /* ForcePlayerWeaponObbTestOn */
    lua_lib[470] = b_force_obb_off;            /* ForcePlayerWeaponObbTestOff */
    lua_lib[298] = b_fire_projectile_with_actor;/* FireProjectileWithActor */
    lua_lib[460] = b_ressurect;                /* Ressurect */
}
