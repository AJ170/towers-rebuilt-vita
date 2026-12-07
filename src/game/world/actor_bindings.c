/* Script commands that read or set an actor's / object's fields, its brain's flags and the
 * player's and encounter's switches (batch 1 of the level commands still missing).
 *
 * Replaces (Xbox; binding number in brackets): IsPlayer 0xa6850 [162], IsEnemy 0xabc90 [163],
 * IsEnemyWeapon 0xabd80 [165], SetAllowTriggersWhileInactive 0xaecf0 [418], SetToTriggerOnPlayer
 * 0xabf30 [224], SetToTriggerOnEnemy 0xabfd0 [226], SetToTriggerOnNPC 0xac020 [286],
 * SetToTriggerOnEnemyWeapon / SetToTriggerOnNPCWeapon 0xabf80 [227, 287], SetToTriggerOnFellowship
 * 0xae1e0 [359], SetPropIsTargettable 0xac320 [202], SetTargetableMask 0xa7050 [302] (with
 * ClGameObj::setTargetableMask 0x8c7d0), SetTargetValue 0xad8f0 [303], SetUseLOS 0xa8710 [451],
 * UntetherOnArrival 0xa8360 [407], NoDie 0xae5d0 [394], SetCloseToDeathTrigger 0xaec80 [415],
 * SetDamageProxy 0xaebc0 [412], Recover 0xad400 [273], SetJumpCliffFlag 0xa71d0 [434], SetKBFlag
 * 0xad950 [304], SetNumPlayerEngagers 0xad4f0 [279], SetInvincible 0xab110 [265], GetInvincible
 * 0xab190 [406], GetHealth 0xaabf0 [58], SetHealth 0xaac70 [428], GetMaxHealth 0xaadc0 [187] (with
 * CActor::GetMaxHealth 0x82670 and ClPlayer's health level 0xcca50), GetTurnSpeed 0xb02a0 [480],
 * GetWaterHeight 0xaff10 [475], SetTorsoTrackOff 0xb0500 [489], DistanceBetween 0xb0560 [490],
 * GetDist2Target 0xa1c40 [392], GetPlayer 0xaf610 [440], ActorGetTarget 0xaaf20 [131],
 * ActorGetLeader 0xaaea0 [130], SetProjectiles 0xaeec0 [429], PlayerLargeMass 0xa7760 [340],
 * SetPlayerControl 0xa6b50 [266], SetEncounterEnforcePlayerBubble 0xadac0 [389],
 * SetEncounterAlwaysFindTarget 0xada60 [332], ObjectIgnore 0xaa360 [27], ObjectIgnoreEnemies
 * 0xaa480 [124], ImADamageBox 0xaa510 [463], UnFlagAttacking 0xa9b50 [196], UseGravity 0xa98c0
 * [207] (with 0x7fa50), SetObjectAlpha 0xb1e40 [452], SetTargetMode 0xa21e0 [289],
 * PushTargetInfo / PopTargetInfo 0xa2520 [331, 330], LurtzTargetsStatue 0xa29f0 [453], Breath
 * 0xb2b80 [296], SetWeaponID 0xa67c0 [171] (with ClGameObj::setWeaponStatsFromID 0x8ca60), Print
 * 0xab490 [139], and the empty SetSpecialMoveCost / SetIsuldur / ClearIsuldur 0xd3ba0 [219, 397,
 * 398].
 *
 * Quirks kept (the Xbox, which differs from the PS2 here and there):
 * - SetToTriggerOnEnemyWeapon and SetToTriggerOnNPCWeapon are one function: both add 0x400080.
 * - PushTargetInfo and PopTargetInfo are one function: both flip the brain's weighting set.
 * - SetHealth / SetProjectiles: "Increase", "Absolute" or "Percent" (of the maximum, an x87
 *   product), any case; after any mode, even an unknown one, the value is capped at the maximum.
 * - DistanceBetween measures from the first object to the second; GetMaxHealth adds 200 per
 *   health upgrade for the player.
 * - Most commands do not check the name; the Xbox then reads or writes through NULL. The port
 *   logs it and does nothing (or returns what an empty object would).
 * - SetToTriggerOn* write the mask at +0x324 of whatever object they get; the port only has a
 *   mask on trigger objects (other objects: logged, nothing).
 */
/* This file keeps the general commands (who an object is, flags, numbers, collision switches),
 * the helpers the others share (actor_bindings_internal.h) and the install table. The rest are by
 * topic: actor_bindings_combat.c (health, damage, attacks, projectiles), actor_bindings_brain.c
 * (targets, following, facing, moving), actor_bindings_anim.c (animation, bones, ladders, looks),
 * actor_bindings_bosses.c (the boss fights, broken pieces). The "batch" comments below are the
 * order the commands were ported in; each command's own address stays with it. */
#include "object.h"
#include "player/versus.h"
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

const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

/* the named object; the Xbox reads through NULL when there is none */
Obj *named(vaddr L, int i, const char *who)
{
    const char *name = arg_str(L, i);
    Obj *o = get_obj(name);
    if (!o) plat_log(PLAT_LOG_WARN, "%s: no object '%s' (the original reads through NULL)", who, name);
    return o;
}

Brain *brain_of(Obj *o, const char *who)
{
    if (o && !o->brain) plat_log(PLAT_LOG_WARN, "%s: '%s' has no brain (the original reads through NULL)", who, o->name);
    return o ? o->brain : NULL;
}

int args_sn(vaddr L)   /* (name, number) */
{
    return script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
           script_verify_arg_type(L, LUA_TNUMBER, 2);
}

int args_s(vaddr L)    /* (name) */
{
    return script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1);
}

int push_bool(vaddr L, int b) { lua_pushnumber(L, b ? 1.0f : 0.0f); return 1; }

/* ---- who is it --------------------------------------------------------------------------- */

static int b_is_player(vaddr L, int idx)                                     /* 0xa6850 */
{
    (void)idx;
    int r = 0;
    if (args_s(L)) r = get_obj(arg_str(L, 1)) == world.player;
    return push_bool(L, r);
}

static int b_is_enemy(vaddr L, int idx)                                      /* 0xabc90 */
{
    (void)idx;
    int r = 0;
    if (args_s(L)) {
        Obj *o = named(L, 1, "IsEnemy");
        r = o && o->type == OBJT_ACTOR3;
    }
    return push_bool(L, r);
}

static int b_is_enemy_weapon(vaddr L, int idx)                               /* 0xabd80 */
{
    (void)idx;
    int r = 0;
    if (args_s(L)) {
        Obj *o = get_obj(arg_str(L, 1));
        r = o && (o->type == OBJT_PROP2 || o->type == OBJT_PROJECTILE) && o->parent &&
            o->parent->type == OBJT_ACTOR3;
    }
    return push_bool(L, r);
}

static int b_get_player(vaddr L, int idx)                                    /* 0xaf610 */
{
    (void)idx;
    if (!script_verify_num_args(L, 0)) return 0;
    if (!world.player) { plat_log(PLAT_LOG_WARN, "GetPlayer: no player (the original reads through NULL)"); lua_pushnil(L); return 1; }
    lua_pushstring(L, world.player->name);
    return 1;
}

/* ---- the trigger mask (+0x324) ----------------------------------------------------------- */

static int trigger_on(vaddr L, uint32_t bits, const char *who)
{
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, who);
    if (!o) return 0;
    if (o->cls != &trigger_obj_class) {
        plat_log(PLAT_LOG_WARN, "%s: '%s' is not a trigger (the original sets bits of its +0x324)", who, o->name);
        return 0;
    }
    ((TriggerObj *)o)->mask |= bits;
    return 0;
}

static int b_trig_player(vaddr L, int idx) { (void)idx; return trigger_on(L, 2, "SetToTriggerOnPlayer"); }          /* 0xabf30 */
static int b_trig_enemy(vaddr L, int idx) { (void)idx; return trigger_on(L, 8, "SetToTriggerOnEnemy"); }            /* 0xabfd0 */
static int b_trig_npc(vaddr L, int idx) { (void)idx; return trigger_on(L, 0x800000, "SetToTriggerOnNPC"); }         /* 0xac020 */
static int b_trig_weapon(vaddr L, int idx) { (void)idx; return trigger_on(L, 0x400080, "SetToTriggerOn...Weapon"); } /* 0xabf80 */
static int b_trig_fellowship(vaddr L, int idx) { (void)idx; return trigger_on(L, 4, "SetToTriggerOnFellowship"); }  /* 0xae1e0 */

/* ---- flags ------------------------------------------------------------------------------- */

static int b_allow_triggers_inactive(vaddr L, int idx)                       /* 0xaecf0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float n = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "SetAllowTriggersWhileInactive");
    if (o) o->flags102 = (uint8_t)((o->flags102 & ~8u) | (n != 0.0f ? 8u : 0u));
    return 0;
}

static int b_set_prop_targettable(vaddr L, int idx)                          /* 0xac320 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    int on = lua_f2i(lua_tonumber(L, 2));
    if (o && (o->flags114 & OBJ_IS_PROP)) o->targetable = (uint8_t)((o->targetable & ~1u) | (on != 0));
    return 0;
}

/* ClGameObj::setTargetableMask 0x8c7d0: who may target it (+0x3a4) */
void set_targetable_mask(Obj *o, int player, int fellowship, int enemies, int npcs)
{
    uint32_t m = player ? 0x800006u : 0u;
    m = fellowship ? m | 8u : m & ~8u;
    m = enemies ? m | 4u : m & ~4u;
    m = npcs ? m | 2u : m & ~2u;
    o->targeted_by = m;
}

static int b_set_targetable_mask(vaddr L, int idx)                           /* 0xa7050 */
{
    (void)idx;
    if (!script_verify_num_args(L, 6) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 6; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = named(L, 1, "SetTargetableMask");
    /* the fourth flag (argument 5) is not used */
    if (o) set_targetable_mask(o, lua_tonumber(L, 2) != 0.0f, lua_tonumber(L, 3) != 0.0f,
                               lua_tonumber(L, 4) != 0.0f, lua_tonumber(L, 6) != 0.0f);
    return 0;
}

int brain_flag(vaddr L, uint32_t bit, int on_when_zero, const char *who)
{
    if (!args_sn(L)) return 0;
    float n = lua_tonumber(L, 2);
    Brain *b = brain_of(named(L, 1, who), who);
    if (b) {
        int on = on_when_zero ? n == 0.0f : n != 0.0f;
        b->flags = on ? b->flags | bit : b->flags & ~bit;
    }
    return 0;
}
static int b_object_ignore(vaddr L, int idx) { (void)idx; return brain_flag(L, 0x20000, 0, "ObjectIgnore"); }       /* 0xaa360 */
static int b_ignore_enemies(vaddr L, int idx) { (void)idx; return brain_flag(L, 0x40000, 0, "ObjectIgnoreEnemies"); } /* 0xaa480 */

static int b_jump_cliff(vaddr L, int idx)                                    /* 0xa71d0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = named(L, 1, "SetJumpCliffFlag");
    float n = lua_tonumber(L, 2);
    if (o) o->flags49c = (o->flags49c & ~0x1000u) | (n != 0.0f ? 0x1000u : 0u);
    return 0;
}

static int b_use_gravity(vaddr L, int idx)                                   /* 0xa98c0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float n = lua_tonumber(L, 2);
    Obj *o = get_obj(arg_str(L, 1));
    if (o && (o->flags114 & OBJ_IS_COLL))   /* 0x7fa50: +0x110 bit 9 */
        o->flags101 = (uint8_t)((o->flags101 & ~2u) | (n != 0.0f ? 2u : 0u));
    return 0;
}

/* ---- health ------------------------------------------------------------------------------ */

/* CActor::GetMaxHealth 0x82670: the player gets 200 more per health upgrade (abilities 0x15 ..
 * 0x1a, the highest owned counts: 0xcca50) */
int max_health_of(const Obj *o)
{
    if (o != world.player) return o->max_health;
    int level = 0;
    for (int ab = 0x1a, n = 6; ab >= 0x15; ab--, n--)
        if (gcfg_has_ability(ab, gcfg_hero())) { level = n; break; }
    return level * 200 + o->max_health;
}

int actor_get_max_health(const Obj *o) { return versus_hero(o) ? versus_health_most() : max_health_of(o); }   /* (Versus: the same for both) */

static int b_get_water_height(vaddr L, int idx)                              /* 0xaff10 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetWaterHeight");
    lua_pushnumber(L, o && (o->flags114 & OBJ_IS_ACTOR) ? o->water_height : FLT_MAX);
    return 1;
}

static int b_distance_between(vaddr L, int idx)                              /* 0xb0560 */
{
    (void)idx;
    float r = -1.0f;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TSTRING, 2)) {
        Obj *a = named(L, 1, "DistanceBetween"), *b = named(L, 2, "DistanceBetween");
        if (a && b) {
            float d[3] = { b->pos.x - a->pos.x, b->pos.y - a->pos.y, b->pos.z - a->pos.z };
            r = cam_len3(d);   /* ClVector::length: single precision */
        } else r = 0.0f;
    }
    lua_pushnumber(L, r);
    return 1;
}

/* ---- the player's and encounter's switches ----------------------------------------------- */

static int b_player_large_mass(vaddr L, int idx)                             /* 0xa7760 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    if (get_obj(arg_str(L, 1)) == world.player) player_state.immovable = lua_f2i(lua_tonumber(L, 2)) != 0;
    return 0;
}

static int b_set_player_control(vaddr L, int idx)                            /* 0xa6b50 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    player_set_paused(lua_tonumber(L, 1) != 0.0f);
    return 0;
}

/* ---- collision switches (batch 2) --------------------------------------------------------
 * The object is its own CCollObj on the Xbox: the switches set bits of +0x110 and of the
 * collision mask +0x2a4 (the port's CollObj part, when the object has one). */

void coll_flag(Obj *o, int bit110, uint32_t mask_bit, int on)
{
    uint8_t *f = bit110 < 8 ? &o->flags100 : &o->flags101;
    uint8_t b = (uint8_t)(1u << (bit110 & 7));
    *f = (uint8_t)((*f & ~b) | (on ? b : 0));
    if (mask_bit && o->coll) o->coll->coll_mask = on ? o->coll->coll_mask | mask_bit : o->coll->coll_mask & ~mask_bit;
}

/* CCollObj::SetWeaponCollidable 0xdd520 (bit 6, mask 1), SetArrowCollidable 0xdd570 (bit 7, mask
 * 4), SetMovementCollidable 0xdd5c0 (bit 8, mask 2), SetRunWorldCollision 0xdd610 (bit 10),
 * SetRunPathroomCollision 0xdd630 (bit 11) */
static int coll_switch(vaddr L, int bit110, uint32_t mask_bit, int on, const char *who)
{
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, who);
    if (o) coll_flag(o, bit110, mask_bit, on);
    return 0;
}

static int b_weapon_coll_on(vaddr L, int idx) { (void)idx; return coll_switch(L, 6, 1, 1, "ObjectWeaponCollisionOn"); }       /* 0xa5d80 */
static int b_weapon_coll_off(vaddr L, int idx) { (void)idx; return coll_switch(L, 6, 1, 0, "ObjectWeaponCollisionOff"); }     /* 0xa5e20 */
static int b_arrow_coll_on(vaddr L, int idx) { (void)idx; return coll_switch(L, 7, 4, 1, "ObjectArrowCollisionOn"); }         /* 0xa6050 */
static int b_arrow_coll_off(vaddr L, int idx) { (void)idx; return coll_switch(L, 7, 4, 0, "ObjectArrowCollisionOff"); }       /* 0xa60a0 */
static int b_move_coll_on(vaddr L, int idx) { (void)idx; return coll_switch(L, 8, 2, 1, "ObjectMovementCollisionOn"); }       /* 0xa5dd0 */
static int b_move_coll_off(vaddr L, int idx) { (void)idx; return coll_switch(L, 8, 2, 0, "ObjectMovementCollisionOff"); }     /* 0xa5e70 */
static int b_world_coll_on(vaddr L, int idx) { (void)idx; return coll_switch(L, 10, 0, 1, "ObjectWorldCollisionOn"); }        /* 0xa5f10 */
static int b_world_coll_off(vaddr L, int idx) { (void)idx; return coll_switch(L, 10, 0, 0, "ObjectWorldCollisionOff"); }      /* 0xa5f60 */
static int b_pathroom_coll_on(vaddr L, int idx) { (void)idx; return coll_switch(L, 11, 0, 1, "ObjectPathroomCollisionOn"); }  /* 0xa5fb0 */
static int b_pathroom_coll_off(vaddr L, int idx) { (void)idx; return coll_switch(L, 11, 0, 0, "ObjectPathroomCollisionOff"); }/* 0xa6000 */

/* EventManager::EventObjectCollisionOn / Off 0xc67a0 / 0xc67b0: +0x110 bit 5 (unknown names
 * are skipped) */
static int obj_coll(vaddr L, int on)
{
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (o) coll_flag(o, 5, 0, on);
    return 0;
}
static int b_obj_coll_on(vaddr L, int idx) { (void)idx; return obj_coll(L, 1); }    /* 0xa5ce0 */
static int b_obj_coll_off(vaddr L, int idx) { (void)idx; return obj_coll(L, 0); }   /* 0xa5d30 */

/* ---- animation / brain inputs and small actor switches (batch 3) -------------------------
 * The EventManager passes these on: Input / ClearInput / RememberInput of the object's
 * CAnimStateController (+0x3d8; EventSetMotionState 0xc63a0, EventClearInputToAnim 0xc6420),
 * Input / ClearInput of its brain's controller (+0x494 -> +0x20; EventPassInputToBrain 0xc6150,
 * EventClearInputToBrain 0xc6170), the brain's +0xfc (EventSetRecoverTime 0xc60b0) and CActor's
 * small switches: StandUp 0x80660 (> 0 s: +0x52c = s; else +0x49c bit 6 off), Block / Unblock
 * 0x80610 / 0x80620 (+0x49c bit 5). The Xbox reads through NULL for unknown names (the port logs
 * it), and for objects without the part (the port: nothing). */

int args_snum_checked(vaddr L)   /* (name, number) with both types checked */
{
    return script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
           script_verify_arg_type(L, LUA_TNUMBER, 2);
}

/* the Xbox builds the input's bit with _allshl: only the count's low byte counts, and 64 or
 * more gives no bit (the port's controllers take the number & 63) */
int input_ok(int n) { return (n & 0xff) < 64; }

static int b_remember_input(vaddr L, int idx)                                /* 0xa9e10 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    int n = lua_f2i(lua_tonumber(L, 2));
    Obj *o = get_obj(arg_str(L, 1));
    if (o && o->anim_state && input_ok(n)) anim_state_remember_input(o->anim_state, n & 0xff);
    return 0;
}

/* ---- machines and bones (batch 4) ------------------------------------------------------- */

/* MessageManager::SetAnimMachine / SetBrainMachine 0xc71f0 / 0xc7220: message 0x30 / 0x31 to the
 * character, the machine as its sender, +0x0c the state (CAnimObj / CActor::HandleMessage take
 * them) */
int set_machine(vaddr L, int type)
{
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    int state = lua_f2i(lua_tonumber(L, 3));
    Obj *actor = get_obj(arg_str(L, 1)), *machine = get_obj(arg_str(L, 2));
    Msg *m = msg_alloc();
    if (!m) return 0;
    m->type = (uint8_t)type;
    m->target = actor;
    m->sender = machine;
    m->i0c = state;
    msg_defer(m);
    return 0;
}

/* ---- odds and ends (batch 5) ------------------------------------------------------------ */

/* ClProjectileManager::setShakeParams 0xd3fa0 (on = 1): the next shot's camera shake */
static int b_camera_shake_params(vaddr L, int idx)                           /* 0xa6bb0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 7)) return 0;
    for (int i = 1; i <= 7; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    for (int k = 0; k < 4; k++) proj_shake_params.v[k] = lua_tonumber(L, 1 + k);
    for (int k = 0; k < 3; k++) proj_shake_params.b[k] = (uint8_t)lua_f2i(lua_tonumber(L, 5 + k));
    proj_shake_params.b[3] = 1;
    return 0;
}

/* (cos, sin, 0) of the heading + pi x 0.5 (x87: the cosine of the unrounded angle, the sine of
 * the angle rounded to a float) */
static int b_get_facing_vector(vaddr L, int idx)                             /* 0xac9b0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetFacingVector");
    double a = (double)3.14159274f * 0.5 + (double)(o ? o->rot.z : 0.0f);
    lua_pushnumber(L, (float)cos(a));
    lua_pushnumber(L, (float)sin((double)(float)a));
    lua_pushnumber(L, 0.0f);
    return 3;
}

/* the heading (+0xe8) in degrees: x 180 / pi as floats (0x43b97c); the Xbox reads through NULL
 * for an unknown name (the port: 0) */
static int b_obj_get_facing(vaddr L, int idx)                                /* 0xab010 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "ObjGetFacing");
    lua_pushnumber(L, o ? o->rot.z * 57.2957764f : 0.0f);
    return 1;
}

/* ---- Print ------------------------------------------------------------------------------- */

static int b_print(vaddr L, int idx)                                         /* 0xab490 */
{
    (void)idx;
    char line[256];
    size_t n = 0;
    line[0] = 0;
    for (int i = 1; i <= lua_gettop(L) && n < sizeof line - 1; i++) {
        int t = lua_type(L, i);
        if (t == LUA_TSTRING) n += (size_t)snprintf(line + n, sizeof line - n, "%s", arg_str(L, i));
        else if (t == LUA_TNUMBER) n += (size_t)snprintf(line + n, sizeof line - n, "%g", (double)lua_tonumber(L, i));
        else if (t == LUA_TTABLE) n += (size_t)snprintf(line + n, sizeof line - n, "(table)");
        if (n >= sizeof line) n = sizeof line - 1;
    }
    plat_log(PLAT_LOG_INFO, "script: %s", line);
    return 0;
}

/* MotionManager 0xc2910 (the player's heading locked to a target) */
void lock_to_target(Obj *a, int how)
{
    MotionManager *mm = a->motion;
    Request *r = mm ? mm->heading : NULL;
    if (!r || mm->master != world.player || REQ_TYPE(r) != SVC_FACEZ) return;
    facez_lock_to_target(r, how);
}

/* CBrain::FaceObjPlusOffset 0x548d0 */
void brain_face_plus(Brain *b, Obj *t, float offset)
{
    Obj *body = b->body;
    motion_unlock_heading(body->motion);
    if (offset == 0.0f) {
        b->goto_pos[0] = t->pos.x; b->goto_pos[1] = t->pos.y; b->goto_pos[2] = t->pos.z; b->goto_pos[3] = 1.0f;
        return;
    }
    float dx = body->pos.x - t->pos.x, dy = t->pos.y - body->pos.y;
    float h = (float)(player_heading_x87(dx, dy) + (double)offset);
    player_orbit(body, 120.0f, h, b->goto_pos);
}

/* ---- batch 9 (2026-11-28): the commands real play calls most.
 * Replaces (Xbox script functions [command]): SetTarget 0xa4960 [28], ActorFaceObjPlusOffset
 * 0xa55b0 [127], Attack 0xa4ae0 [30], Probe 0xaa1b0 [135], BrainProbeForward / Back / Left /
 * Right / All 0xa2590 / 0xa2670 / 0xa2750 / 0xa2830 / 0xa2910 [305 - 309], PauseTimerTrigger
 * 0xa78b0 [357], DefAttackOn 0xa5be0 [375], SetNumWargCylinders 0xaff90 [477], SetTorsoTrackOn
 * 0xb04a0 [488], DirServiceOn 0xa0fd0 [491], Chase / Stalk / ChaseLeader 0xa49e0 / 0xa4a30 /
 * 0xa4a80 [29, 387, 126], ActorRunInHeading 0xa53b0 [137], BrainStrafeLeft / Right 0xa1a80 /
 * 0xa1b20 [312, 313], GetDist 0xb0010 [478], UnpauseTimerTrigger 0xa7900 [358],
 * SetPlayerOnAttackTrigger 0xa82a0 [386], FlagAttacking 0xa9a90 [195], LOS 0xa82e0 [402],
 * OnComboBreak 0xa7580 [348]; and what they call: EventManager::EventSetTarget
 * 0xc6010 -> CBrain::SetTarget 0x54410 (with FinalizeTarget 0x53a30), EventActorAttack 0xc60d0
 * -> CActor::Attack 0x80410, EventProbe 0xc6620 (the axis picker 0xc62f0) -> CBrain 0x54110 ->
 * Brain2WorldCollisionService::CreateRequest 0xbacc0, EventPauseTimerTrigger 0xc68b0,
 * EventActorChase 0xc63c0 -> CBrain::Chase 0x53d50 (BrainGotoService 0xb71b0),
 * EventActorRunInHeading 0xc6200 -> CActor::RunInHeading 0x802c0 (the quarter snap 0x7fa90).
 * PS2: wEventSetTarget 0x1ea100, wFaceObj 0x1e8410, wEventActorAttack 0x1e9f00, wProbe 0x1e7f70,
 * wPauseTimerTrigger 0x1dd3c0, wDefAttackOn 0x1e7550, ...
 *
 * Quirks kept:
 * - ActorFaceObjPlusOffset: the first object's brain faces the second (the brain is read from
 *   the first name, only the second is checked); the offset is degrees x the run-time pi / 180.
 *   BrainStrafeLeft / Right pass their offset as it is (radians).
 * - SetTarget: target value 100, kind 3, fitness 10 (as CBrain message 0x1a, kind 3).
 * - Attack's kind: 5 anim input 0x26, 4 0x30, 3 0x0d and 0x39, 2 0x0f, 1 0x0e, 0 0x0c; for an
 *   enemy (type 3) whose brain targets the player, kinds 0 / 1 first try a linked attack: enemy
 *   record id 4 when the player is alive and its stats' +0x80 is 0, id 0x5e always, others when
 *   the record's link-attack block time <= the player's blocking time (0x43b1b0). On a link
 *   both sides point at each other (+0x4b8; the player's +0x4bc too, +0x4c0 cleared), the
 *   attacker's brain holds the player (keep time 1) and the inputs are 0x29 (attacker) / 0x2a
 *   (player); id 0x5e failing gives its brain input 0x2f. Any kind else: nothing but the end:
 *   a target with flags114 bit 9 and a brain is "swung at".
 * - Probe: the step's z is always 0; flags bit 5 = the step along the larger of x / y (unit,
 *   w 1), else the step normalised (D3DX); then x, y, z, w all x the scale. Argument 5's bits
 *   0 - 6 are the request's, bit 7 becomes 0x100; the Xbox's bits 9 - 31 are left-over stack
 *   (the port: 0). BrainProbe*: the step is target - body (w 0), the flags the scale's float
 *   bits & 0xfffffe00 | 1 / 2 / 0x44 / 0x48 / 0x4f, the target left out of the tests.
 * - Chase: the brain's own target, stop distance 0 = the body's +0x344 (PS2 +0x348); Stalk:
 *   stop 1; ChaseLeader: the brain's leader, stop 4, nothing without one. All end the brain's
 *   goto request (and a BrainGoto's path-finding helper) first, then walk (path finding on).
 * - ActorRunInHeading: degrees x pi / 180, wrapped once into -pi .. pi, optionally snapped to
 *   a quarter (0, +-pi / 2, pi); the brain's goto point 100 away that way; anim input 0x19 when
 *   within pi / 6 of its heading (the x87 compares unrounded), else 9.
 * - SetNumWargCylinders: wargs only (flags114 bit 9, enemy id 0x5e / 0x0b); the count is
 *   unsigned, at most 3 (a negative one: 3).
 * - DefAttackOn: only for the player: gLastAttackType = 3.
 * - GetDist returns 0 (and still one result) when the arguments are wrong.
 * - FlagAttacking: +0x49c bit 10; with a brain target, a deferred SwungAt (0x1c) to it; the
 *   player's attack on a character (flags114 bit 9) puts it first in the encounter's attacker
 *   list unless it is hit away (+0x49c bit 6) and triggers SetPlayerOnAttackTrigger's object (1).
 * - LOS: not for a brain with flags bit 22 (SetUseLOS); the request's master is the brain's body.
 * - OnComboBreak: only for the player (ClPlayer::comboBreak 0x98af0).
 * Deviations: unknown names / no brain / no anim controller (the original reads through NULL)
 * do nothing (logged). */


int args_ss(vaddr L)
{
    return script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
           script_verify_arg_type(L, LUA_TSTRING, 2);
}

void anim_input_of(Obj *o, int input)   /* CAnimStateController::Input on +0x3d8 */
{
    if (o->anim_state) anim_state_input(o->anim_state, input);
    else plat_log(PLAT_LOG_WARN, "'%s' has no animation controller (input %d)", o->name, input);
}

static int b_pause_timer_trigger(vaddr L, int idx)                           /* 0xa78b0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    countdown_pause(get_obj(arg_str(L, 1)), 1);   /* EventPauseTimerTrigger 0xc68b0: the first request */
    return 0;
}

static int b_get_dist(vaddr L, int idx)                                      /* 0xb0010 */
{
    (void)idx;
    float d = 0.0f;
    if (args_ss(L)) {
        Obj *a = named(L, 1, "GetDist"), *b = named(L, 2, "GetDist");
        if (a && b) {
            float v[3] = { b->pos.x - a->pos.x, b->pos.y - a->pos.y, b->pos.z - a->pos.z };   /* 0x61fb0 */
            d = cam_len3(v);
        }
    }
    lua_pushnumber(L, d);
    return 1;
}

static int b_unpause_timer_trigger(vaddr L, int idx)                         /* 0xa7900 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    countdown_pause(get_obj(arg_str(L, 1)), 0);   /* EventUnpauseTimerTrigger 0xc68c0 */
    return 0;
}

/* ---- batch 10: the commands real play still called (the play-through's counts) -------------
 * WaterDroplet 0xb1cd0 [319], FaceSameAsLeader 0xaa150, KillProjectiles 0xa8470, FrcAttackOn
 * 0xa5b80, SpdAttackOn 0xa5b20, OnExitFierceAttack 0xa75d0, OnExitSpeedAttack 0xa74e0,
 * SetAnimTranslationMultiplier 0xa1050, KillThisObj 0xaed80, Fall 0xa4b50 (EventFall 0xc6110 ->
 * CActor::Fall 0x80630), OnExitBlock 0xa48c0, GetNumSpawnedAlive 0xa65b0 (ClSpawner 0x93420),
 * KnockBack 0xa4e60 (EventKnockBack 0xc5fd0: MessageManager 0xc7030 message 0x32). The player
 * tests compare the name with the player actor 0x43b15c (as DefAttackOn). */

int args_nnn(vaddr L)
{
    return script_verify_num_args(L, 3) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
           script_verify_arg_type(L, LUA_TNUMBER, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3);
}

/* RandomPositionFromBox (command 248, 0xaa8f0): (centre x, y, z, turn x, y, z in degrees, size
 * x, y, z) -> three numbers: the centre plus a random local point - x and y anywhere across the
 * size (centred), z from 0 up to the size (SfRandf three times: z first, then y, then x; each
 * (size x 0.5 - size x -0.5) x r + size x -0.5 on the x87). The Xbox builds identity x R(turn)
 * (ClMatrix::rotate 0x25800), then multiplies the local point's and the centre's translations
 * after it (0xa8b70, 0x2b840) and answers the translation row: with row vectors that row is
 * the two translations added and never turned, so the turn changes nothing (kept: it is the
 * original's). */
static double rp_randf(void)   /* SfRandf (0xf8980) as the x87 returns it */
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

static int b_random_position_from_box(vaddr L, int idx)                      /* 0xaa8f0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 9)) return 0;
    for (int i = 1; i <= 9; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    float centre[3] = { lua_tonumber(L, 1), lua_tonumber(L, 2), lua_tonumber(L, 3) };
    float sx_ = lua_tonumber(L, 7), sy_ = lua_tonumber(L, 8), sz_ = lua_tonumber(L, 9);
    float local[3];
    local[2] = (float)(rp_randf() * (double)sz_);
    {
        float t = (float)((double)sy_ * -0.5);
        double rr = rp_randf();
        local[1] = (float)((((double)sy_ * 0.5) - t) * rr + t);
    }
    {
        float t = (float)((double)sx_ * -0.5);
        double rr = rp_randf();
        local[0] = (float)((((double)sx_ * 0.5) - t) * rr + t);
    }
    lua_pushnumber(L, local[0] + centre[0]);
    lua_pushnumber(L, local[1] + centre[1]);
    lua_pushnumber(L, local[2] + centre[2]);
    return 3;
}

/* Normalize (command 439, 0xaf500): (x, y, z) -> the same direction with length 1 (D3DXVec3Normalize
 * 0xff0c2); all three 0: as they are. Weathertop's FleeManager (where the wraiths run to) uses it. */
static int b_normalize(vaddr L, int idx)                                     /* 0xaf500 */
{
    (void)idx;
    if (!args_nnn(L)) return 0;
    float v[4] = { lua_tonumber(L, 1), lua_tonumber(L, 2), lua_tonumber(L, 3), 1.0f };
    if (v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f) coll_normalize_xbox(v);
    lua_pushnumber(L, v[0]);
    lua_pushnumber(L, v[1]);
    lua_pushnumber(L, v[2]);
    return 3;
}

/* the number of its spawned characters with health above 0 (0 when the arguments are wrong) */
static int b_get_num_spawned_alive(vaddr L, int idx)                         /* 0xa65b0 */
{
    (void)idx;
    int n = 0;
    if (args_s(L)) {
        Obj *o = named(L, 1, "GetNumSpawnedAlive");
        if (o && o->spawner) n = spawner_num_alive(o);
    }
    lua_pushnumber(L, (float)n);
    return 1;
}

/* the spawner's waiting pool's count (+0x3d0: the spawned that died went back to it); 0 when the
 * arguments are wrong */
static int b_get_num_spawned_dead(vaddr L, int idx)                          /* 0xa6620 */
{
    (void)idx;
    int n = 0;
    if (args_s(L)) {
        Obj *o = named(L, 1, "GetNumSpawnedDead");
        if (o && o->spawner) n = o->spawner->waiting.count;
    }
    lua_pushnumber(L, (float)n);
    return 1;
}

/* ---- batch 12: what the levels' own progress needs ----------------------------------------- */

int args_types(vaddr L, const char *t)   /* 's' string, 'n' number; exactly that many */
{
    int n = (int)strlen(t);
    if (!script_verify_num_args(L, n)) return 0;
    for (int i = 0; i < n; i++)
        if (!script_verify_arg_type(L, t[i] == 's' ? LUA_TSTRING : LUA_TNUMBER, i + 1)) return 0;
    return 1;
}

/* (name, seconds, number): EventWait 0xc66e0 -> a timer (0xc2de0) that sends the number */
static int b_object_wait(vaddr L, int idx)                                   /* 0xa60f0 */
{
    (void)idx;
    if (!args_types(L, "snn")) return 0;
    float t = lua_tonumber(L, 2);
    int n = lua_f2i(lua_tonumber(L, 3));
    timer_create(get_obj(arg_str(L, 1)), n, t, 1);
    return 0;
}

/* the name of what the object rides on / hangs on (+0x11c); nothing without one */
static int b_get_owner(vaddr L, int idx)                                     /* 0xaeb60 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !o->parent) return 0;
    lua_pushstring(L, o->parent->name);
    return 1;
}

/* MotionManager::MoveTo (0xc2b10): the request under way ends, a new one to the point */
void actor_move_to_point(Obj *o, float x, float y, float z, float seconds, int easing, int trigger)
{
    MotionManager *mm = o->motion;
    if (!mm) return;
    if (mm->move && mm->move->master == mm->master) mm->move->b0 |= 0x40;
    mm->move = move_to_point_create(x, y, z, mm->master, seconds, easing, 4, trigger);
}

/* (box, on): a trigger box (+0x124 bit 6) switches the living characters (types 2, 3, 0x17) inside
 * it on or off (0x97260), except those waiting in a spawner's pool (+0x110 bit 21) */
static int b_area_activate(vaddr L, int idx)                                 /* 0xb0410 */
{
    (void)idx;
    if (!args_types(L, "sn")) return 0;
    int on = lua_tonumber(L, 2) != 0.0f;
    Obj *t = named(L, 1, "AreaActivate");
    if (!t || !(t->flags114 & OBJ_IS_TRIGGER)) return 0;
    float n[6][4], p[6][4];
    if (!trigger_box_planes((const TriggerObj *)t, n, p)) return 0;
    static const int types[3] = { 2, 3, 0x17 };
    for (int k = 0; k < 3; k++)
        for (Obj *o = world.lists[types[k]], *next; o; o = next) {
            next = o->next;
            if (!(o->flags114 & OBJ_IS_ACTOR) || o->health <= 0 || (o->flags102 & 0x20)) continue;
            if (trigger_box_holds(o, n, p)) obj_set_active(o, on);
        }
    return 0;
}

/* a weapon (types 0x16, 0x11) the player carries */
static int b_is_player_weapon(vaddr L, int idx)                              /* 0xabd00 */
{
    (void)idx;
    int yes = 0;
    if (args_s(L)) {
        Obj *o = named(L, 1, "IsPlayerWeapon");
        yes = o && (o->type == 0x16 || o->type == 0x11) && o->parent && o->parent == world.player;
    }
    return push_bool(L, yes);
}

static int b_spawned_all_dead(vaddr L, int idx)                              /* 0xab630 */
{
    (void)idx;
    int yes = 0;
    if (args_s(L)) {
        Obj *o = get_obj(arg_str(L, 1));
        yes = o && (o->flags114 & OBJ_IS_SPAWNER) && o->spawner && spawner_all_dead(o);
    }
    return push_bool(L, yes);
}

static int b_get_atlas_type(vaddr L, int idx)                                /* 0xaae40 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetAtlasType");
    lua_pushnumber(L, o ? (float)o->type : 0.0f);
    return 1;
}

/* three points: how far the way from the first to the second goes the way to the third (the two
 * directions' dot product; 1 when the first and the third are within 6) */
static int b_get_projection(vaddr L, int idx)                                /* 0xae280 */
{
    (void)idx;
    float r = 0.0f;
    if (args_types(L, "nnnnnnnnn")) {
        float v[9];
        for (int i = 0; i < 9; i++) v[i] = lua_tonumber(L, i + 1);
        float a[4] = { v[3] - v[0], v[4] - v[1], v[5] - v[2], 0.0f }, b[4] = { v[6] - v[0], v[7] - v[1], v[8] - v[2], 0.0f };
        if (sqrt((double)b[0] * b[0] + (double)b[1] * b[1] + (double)b[2] * b[2]) > 6.0) {
            coll_normalize_xbox(a);
            coll_normalize_xbox(b);
            r = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        } else r = 1.0f;
    }
    lua_pushnumber(L, r);
    return 1;
}

static int b_set_mass(vaddr L, int idx)                                      /* 0xafc00 */
{
    (void)idx;
    if (!args_types(L, "sn")) return 0;
    Obj *o = named(L, 1, "SetMass");
    if (o && (o->flags114 & OBJ_IS_COLL) && o->coll) o->coll->mass = lua_tonumber(L, 2);
    return 0;
}


void actor_bindings_install(void)
{
    actor_bindings_install_combat();
    actor_bindings_install_brain();
    actor_bindings_install_anim();
    actor_bindings_install_bosses();
    /* batch 9: real play's most called */
    lua_lib[358] = b_unpause_timer_trigger;   /* UnpauseTimerTrigger */
    lua_lib[357] = b_pause_timer_trigger;     /* PauseTimerTrigger */
    lua_lib[478] = b_get_dist;                /* GetDist */
    lua_lib[162] = b_is_player;               /* IsPlayer */
    lua_lib[163] = b_is_enemy;                /* IsEnemy */
    lua_lib[165] = b_is_enemy_weapon;         /* IsEnemyWeapon */
    lua_lib[440] = b_get_player;              /* GetPlayer */
    lua_lib[224] = b_trig_player;             /* SetToTriggerOnPlayer */
    lua_lib[226] = b_trig_enemy;              /* SetToTriggerOnEnemy */
    lua_lib[286] = b_trig_npc;                /* SetToTriggerOnNPC */
    lua_lib[227] = b_trig_weapon;             /* SetToTriggerOnEnemyWeapon */
    lua_lib[287] = b_trig_weapon;             /* SetToTriggerOnNPCWeapon */
    lua_lib[359] = b_trig_fellowship;         /* SetToTriggerOnFellowship */
    lua_lib[418] = b_allow_triggers_inactive; /* SetAllowTriggersWhileInactive */
    lua_lib[202] = b_set_prop_targettable;    /* SetPropIsTargettable */
    lua_lib[302] = b_set_targetable_mask;     /* SetTargetableMask */
    lua_lib[27] = b_object_ignore;            /* ObjectIgnore */
    lua_lib[124] = b_ignore_enemies;          /* ObjectIgnoreEnemies */
    lua_lib[434] = b_jump_cliff;              /* SetJumpCliffFlag */
    lua_lib[207] = b_use_gravity;             /* UseGravity */
    lua_lib[475] = b_get_water_height;        /* GetWaterHeight */
    lua_lib[490] = b_distance_between;        /* DistanceBetween */
    lua_lib[340] = b_player_large_mass;       /* PlayerLargeMass */
    lua_lib[266] = b_set_player_control;      /* SetPlayerControl */
    lua_lib[139] = b_print;                   /* Print */
    /* batch 2: collision switches */
    lua_lib[220] = b_weapon_coll_on;          /* ObjectWeaponCollisionOn */
    lua_lib[222] = b_weapon_coll_off;         /* ObjectWeaponCollisionOff */
    lua_lib[320] = b_arrow_coll_on;           /* ObjectArrowCollisionOn */
    lua_lib[321] = b_arrow_coll_off;          /* ObjectArrowCollisionOff */
    lua_lib[221] = b_move_coll_on;            /* ObjectMovementCollisionOn */
    lua_lib[223] = b_move_coll_off;           /* ObjectMovementCollisionOff */
    lua_lib[244] = b_world_coll_on;           /* ObjectWorldCollisionOn */
    lua_lib[245] = b_world_coll_off;          /* ObjectWorldCollisionOff */
    lua_lib[473] = b_pathroom_coll_on;        /* ObjectPathroomCollisionOn */
    lua_lib[474] = b_pathroom_coll_off;       /* ObjectPathroomCollisionOff */
    lua_lib[51] = b_obj_coll_on;              /* ObjectCollisionOn */
    lua_lib[52] = b_obj_coll_off;             /* ObjectCollisionOff */
    /* batch 3: inputs and small actor switches */
    lua_lib[408] = b_remember_input;          /* RememberInput */
    /* batch 4: machines and bones */
    /* batch 5 */
    lua_lib[268] = b_camera_shake_params;     /* SetCameraShakeParams */
    lua_lib[217] = b_get_facing_vector;       /* GetFacingVector */
    lua_lib[133] = b_obj_get_facing;          /* ObjGetFacing */
    /* batch 10 */
    lua_lib[248] = b_random_position_from_box;   /* RandomPositionFromBox */
    lua_lib[439] = b_normalize;                /* Normalize */
    lua_lib[214] = b_get_num_spawned_alive;   /* GetNumSpawnedAlive */
    /* batch 11 */
    lua_lib[427] = b_get_num_spawned_dead;    /* GetNumSpawnedDead */
    /* batch 12: what the levels' own progress needs */
    lua_lib[435] = b_object_wait;     /* ObjectWait */
    lua_lib[413] = b_get_owner;         /* GetOwner */
    lua_lib[484] = b_area_activate; /* AreaActivate */
    /* batch 13: the hero's attacks, the bosses and the rest of what play needs */
    lua_lib[164] = b_is_player_weapon;         /* IsPlayerWeapon */
    lua_lib[225] = b_trig_weapon;              /* SetToTriggerOnPlayerWeapon */
    lua_lib[159] = b_spawned_all_dead;         /* SpawnedAllDead */
    lua_lib[59] = b_get_atlas_type;            /* GetAtlasType */
    lua_lib[390] = b_get_projection;           /* GetProjection */
    lua_lib[455] = b_set_mass;                 /* SetMass */
    /* batch 6: brain requests */
}
