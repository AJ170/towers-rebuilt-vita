/* Script commands: a character's brain - targets, following, facing, moving, probing.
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


static int push_name_or_nil(vaddr L, const Obj *o)
{
    if (o) lua_pushstring(L, o->name);
    else lua_pushnil(L);
    return 1;
}

static int b_actor_get_target(vaddr L, int idx)                              /* 0xaaf20 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Brain *b = brain_of(named(L, 1, "ActorGetTarget"), "ActorGetTarget");
    return push_name_or_nil(L, b ? b->target : NULL);
}

static int b_actor_get_leader(vaddr L, int idx)                              /* 0xaaea0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o) return 0;   /* nothing at all for an unknown name */
    return push_name_or_nil(L, o->brain ? o->brain->leader : NULL);
}

static int b_set_target_value(vaddr L, int idx)                              /* 0xad8f0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = named(L, 1, "SetTargetValue");
    if (o) o->target_weight = lua_tonumber(L, 2);
    return 0;
}

static int b_set_use_los(vaddr L, int idx) { (void)idx; return brain_flag(L, 0x400000, 1, "SetUseLOS"); }          /* 0xa8710 */
static int b_untether(vaddr L, int idx) { (void)idx; return brain_flag(L, 0x200000, 0, "UntetherOnArrival"); }      /* 0xa8360 */
static int b_nothing(vaddr L, int idx) { (void)L; (void)idx; return 0; }                              /* 0xd3ba0 */

/* Alarm (command 201, 0xa18e0): (character, radius) -> CBrain::Alert (0x54c50) on its brain
 * (+0x494). Alert, when the body is alive (vtable +0x98 = health > 0): message 5 to the body
 * from itself (deferred); with a target (+0x98), the body sees all round (+0x358 = 3.1415,
 * +0x364 = the x87 cosine of the double 3.14149999618530273) and every object of the body's
 * type (CYoGameData's list, itself too) closer than the radius (the SSE length of the 4-vector
 * difference of +0xf0) whose brain does not ignore (flags bits 17, 18), alive, active (+0x110
 * bits 12, 14) gets brain input 8 and the target as its last seen position (+0xb8) and +0xa0.
 * An unknown name or one without a brain: the original reads through NULL; logged. */
static void brain_alert(Brain *b, float radius)                              /* 0x54c50 */
{
    Obj *body = b->body;
    if (!(body->health > 0)) return;
    msg_defer_simple(MSG_ALERT, body, body, 0);                                      /* 0xc7030 */
    Obj *t = b->target;
    if (!t) return;
    body->periph_angle = 3.14149999618530273f;                               /* 0x40490e56 */
    body->kind2_dot = (float)cos(3.14149999618530273);                       /* FCOS of 0x171930 */
    int type = body->type;
    if (type < 0 || type >= OBJT_COUNT) return;
    for (Obj *o = world.lists[type]; o; o = o->next) {
        /* the difference on the x87 rounded to floats; w: both +0xfc (1) */
        float d[4] = { o->pos.x - body->pos.x, o->pos.y - body->pos.y, o->pos.z - body->pos.z, 0.0f };
        volatile float xx = d[0] * d[0], yy = d[1] * d[1], zz = d[2] * d[2];
        volatile float s = xx + yy;
        s = s + zz;
        float dist = sqrtf(s);
        if (!(dist < radius)) continue;
        Brain *ob = o->brain;
        if (!ob) {
            plat_log(PLAT_LOG_WARN, "Alarm: '%s' has no brain (the original reads through NULL)", o->name);
            continue;
        }
        if (ob->flags & 0x60000u) continue;
        if (!(o->health > 0)) continue;
        if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) continue;
        brain_ctrl_input(&ob->ctrl, INP_SOUND);                                      /* 0x55c70 */
        ob->last_seen[0] = t->pos.x; ob->last_seen[1] = t->pos.y; ob->last_seen[2] = t->pos.z;
        ob->last_seen[3] = 1.0f;                                             /* (+0xfc) */
        ob->attacker = t;
    }
}

static int b_alarm(vaddr L, int idx)                                         /* 0xa18e0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    const char *name = arg_str(L, 1);
    Obj *o = get_obj(name);
    float radius = lua_tonumber(L, 2);
    if (!o || !o->brain) {
        plat_log(PLAT_LOG_WARN, "Alarm: '%s' %s (the original reads through NULL)", name, o ? "has no brain" : "is unknown");
        return 0;
    }
    brain_alert(o->brain, radius);
    return 0;
}

/* ---- numbers ----------------------------------------------------------------------------- */

static int b_get_turn_speed(vaddr L, int idx)                                /* 0xb02a0 */
{
    (void)idx;
    float r = 0.0f;
    if (args_s(L)) {
        Obj *o = named(L, 1, "GetTurnSpeed");
        if (o && (o->flags114 & OBJ_IS_GAME)) r = o->turn_speed;
    }
    lua_pushnumber(L, r);
    return 1;
}

static int b_get_dist2target(vaddr L, int idx)                               /* 0xa1c40 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Brain *b = brain_of(named(L, 1, "GetDist2Target"), "GetDist2Target");
    lua_pushnumber(L, b ? b->target_value : 0.0f);
    return 1;
}

static int b_num_player_engagers(vaddr L, int idx)                           /* 0xad4f0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    int n = lua_f2i(lua_tonumber(L, 1));
    if (world.player) world.player->max_attackers = n;
    else plat_log(PLAT_LOG_WARN, "SetNumPlayerEngagers: no player (the original writes through NULL)");
    return 0;
}

static int b_enforce_bubble(vaddr L, int idx)                                /* 0xadac0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    encounter.enforce_player_bubble = lua_tonumber(L, 1) != 0.0f;
    return 0;
}

static int b_always_find_target(vaddr L, int idx)                            /* 0xada60 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    encounter.always_find_target = lua_tonumber(L, 1) != 0.0f;
    return 0;
}

/* ---- the brain's targeting set ----------------------------------------------------------- */

static int b_target_mode(vaddr L, int idx)                                   /* 0xa21e0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = named(L, 1, "SetTargetMode");
    int mode = lua_f2i(lua_tonumber(L, 2));
    Brain *b = brain_of(o, "SetTargetMode");
    if (!b || mode < 0 || mode > 10) return 0;
    WeightingSet *s = &b->sets[b->set_index];
    /* which bits of the set's mask each mode sets; 1 = also bit 1, 2 = also the brain's bit 20 */
    static const struct { uint64_t bits; int more; } M[11] = {
        { 1u << 0, 1 }, { 1u << 4, 3 }, { 1u << 5, 1 }, { 1u << 0 | 1u << 6, 1 }, { 1u << 8, 1 },
        { 1u << 0, 3 }, { 1u << 9, 0 }, { 1u << 10, 0 }, { 1u << 11, 0 }, { 1u << 12, 0 }, { 1u << 13, 0 },
    };
    s->active = mode == 2;
    s->q8 = M[mode].bits | (M[mode].more & 1 ? 2u : 0u);
    if (M[mode].more & 2) b->flags |= 0x100000;
    return 0;
}

static int b_flip_target_info(vaddr L, int idx)                              /* 0xa2520 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Brain *b = brain_of(named(L, 1, "PushTargetInfo"), "PushTargetInfo");
    if (b) b->set_index = (int8_t)((int8_t)(b->set_index + 1) % 2);
    return 0;
}

static int brain_in(vaddr L, int clear, const char *who)
{
    if (!args_snum_checked(L)) return 0;
    int n = lua_f2i(lua_tonumber(L, 2));
    Brain *b = brain_of(named(L, 1, who), who);
    if (!b || !input_ok(n)) return 0;
    n &= 0xff;
    if (clear) brain_ctrl_clear_input(&b->ctrl, n);
    else brain_ctrl_input(&b->ctrl, n);
    return 0;
}

static int b_pass_brain(vaddr L, int idx) { (void)idx; return brain_in(L, 0, "PassBrain"); }     /* 0xa50f0 */
static int b_clear_brain(vaddr L, int idx) { (void)idx; return brain_in(L, 1, "ClearBrain"); }   /* 0xa51d0 */
static int b_set_brain_machine(vaddr L, int idx) { (void)idx; return set_machine(L, 0x31); }   /* 0xa1840 */

/* ---- brain requests (batch 6) ----------------------------------------------------------- */

static int b_stop_actor(vaddr L, int idx)                                    /* 0xa4910 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Brain *b = brain_of(named(L, 1, "StopActor"), "StopActor");
    if (b) brain_stop(b);   /* EventManager::EventActorStop 0xc5ff0 -> CBrain::Stop 0x53bc0 */
    return 0;
}

/* CBrain::FaceLastDetected 0x53e60: the brain's goto request (and, for a BrainGoto one, its
 * path-finding helper) ends; a FaceLastDetected request towards where the target was last seen
 * takes its place */
static void brain_face_last_detected(Brain *b, int trigger)
{
    Request *g = b->goto_req;
    if (g) {
        Request *a = b->aux_req;
        if (!REQ_DEAD(g) && REQ_TYPE(g) == SVC_BRAIN_GOTO && a && a->master == b->body) a->b0 |= 0x40;
        if (g->u.brain_ai.brain == b && g->master == b->body) g->b0 |= 0x40;
    }
    b->goto_req = face_last_detected_create(b, b->last_seen, 0, trigger);
}

static int b_face_last_detected(vaddr L, int idx)                            /* 0xa4f30 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Brain *b = brain_of(named(L, 1, "FaceLastDetected"), "FaceLastDetected");
    if (b) brain_face_last_detected(b, 0);   /* EventFaceLastDetected 0xc6060 */
    return 0;
}

/* CActor::DetectTargetDeath / TrackTargetDir 0x81100 / 0x810e0: a DeathService / DirService
 * request for its brain, kept at +0x4a8 / +0x4a4 */
static int brain_request_cmd(vaddr L, int type)
{
    if (!args_s(L) || !lua_tostring(L, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !(o->flags114 & OBJ_IS_ACTOR) || !o->brain) return 0;
    Request *r = ai_brain_request(type, o->brain, 0);
    if (type == SVC_DEATH) o->death_req = r;
    else o->dir_req = r;
    return 0;
}

static int b_detect_target_death(vaddr L, int idx) { (void)idx; return brain_request_cmd(L, SVC_DEATH); }   /* 0xa2b20 */
static int b_track_target_dir(vaddr L, int idx) { (void)idx; return brain_request_cmd(L, SVC_DIR); }        /* 0xa2ab0 */

/* ---- batch 8 (2026-11-27): headings and the brain's targeting.
 * Replaces (Xbox script functions [command]): LockHeadingToTarget 0xa5850 [44],
 * MakeActorFaceSomething 0xa8200 [385], BrainFaceTarget 0xa1bc0 [314], BrainWalkIn 0xa1950
 * [310], BrainWalkOut 0xa19e0 [311], AddTargetWeightingActor 0xa1d60 [256],
 * ClearTargetWeightingActor 0xa1ff0 [259], ResetArbitTargetList 0xa2180 [288], BeginDamaging
 * 0xa4c70 [193]; and what they call: EventManager::EventLockHeadingToTarget 0xc6990 /
 * EventLockHeadingToObject 0xc6ae0 with their "facing within" test 0xc6900, CBrain::
 * FaceObjPlusOffset 0x548d0, CBrainTargetingInfo::SetArbitraryWeightingForTarget 0x538b0 /
 * ResetArbitraryWeighting 0x54290 / ResetArbitraryWeightings 0x53930, ClSpecificTargetWeighting
 * 0x55fc0 / 0x560b0, MessageManager::BeginDamaging 0xc7250, MotionManager 0xc2910 (lock to a
 * target, the player's). PS2: wEventLockHeadingToTarget 0x1e7970, wBrainFaceTarget 0x1d2f90, ...
 *
 * Quirks kept: LockHeadingToTarget's angle is degrees (x the run-time pi / 180); only the player
 * takes the third argument (how to lock: 1 its linked-attack target, 2 its brain's, 3 +0x4bc, 4
 * the plain way, else none). An actor whose brain has no target holds its heading - the player
 * takes the camera's heading plus the stick's; with a target it turns to it only when the target
 * is already within the angle of its facing, and the brain's goto point becomes the target's
 * place. MakeActorFaceSomething does the same without a brain (the player's lock is cleared
 * first). FaceObjPlusOffset unlocks the heading and puts the goto point on the target - or, with
 * an offset, 120 away round the body at the heading to the target plus the offset.
 * ClearTargetWeightingActor's shift copies from the top down, so every entry from the removed
 * one on becomes the old last one (then the last is cleared). BrainWalkIn / Out give animation
 * input 0x1f (Out also 0x17) even without a target.
 * Deviations: unknown names / no brain (the original reads through NULL) do nothing (logged). */

#define PI_F 3.1415927410125732

/* 0xc6900: is the heading from `a` to the point within `tol` of a's facing? */
static int facing_within(const Obj *a, float tx, float ty, float tol)
{
    float dx = tx - a->pos.x, dy = ty - a->pos.y;
    double d = player_heading_x87(-(double)dx, dy) - (double)a->rot.z;
    if (d > PI_F) d -= PI_F + PI_F;
    if (d < -PI_F) d += PI_F + PI_F;
    if (d < 0.0) d = -d;
    return d < (double)tol;
}

static float heading_to(const Obj *a, float tx, float ty)   /* 0x189f0 (a.x - t.x, t.y - a.y) */
{
    float dx = a->pos.x - tx, dy = ty - a->pos.y;
    return (float)player_heading_x87(dx, dy);
}

static void lock_heading_to_target(Obj *a, float tol, int how)   /* 0xc6990 */
{
    if (a == world.player && how != 4) { lock_to_target(a, how); return; }
    Obj *t = a->brain ? a->brain->target : NULL;
    if (!t) {
        if (a == world.player) {
            float cam = player_state.use_last_camera_heading ? player_state.last_camera_heading
                                                              : (player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f);
            motion_lock_heading_to(a->motion, (float)((double)cam + (double)player_state.stick_angle));
            return;
        }
        motion_lock_heading(a->motion);
        return;
    }
    float tp[4] = { t->pos.x, t->pos.y, t->pos.z, 1.0f }   /* (+0xfc: 1 for every object) */;
    if (!facing_within(a, tp[0], tp[1], tol)) return;
    motion_lock_heading_to(a->motion, heading_to(a, tp[0], tp[1]));
    memcpy(a->brain->goto_pos, tp, sizeof tp);
}

static int b_lock_heading_to_target(vaddr L, int idx)
{
    (void)idx;
    if (lua_gettop(L) < 2 || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    float deg = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "LockHeadingToTarget");
    int how = 0;
    if (o && o == world.player && lua_gettop(L) > 2 && script_verify_arg_type(L, LUA_TNUMBER, 3))
        how = lua_f2i(lua_tonumber(L, 3));
    if (!o || !o->brain) return 0;
    lock_heading_to_target(o, deg * 0.017453292f, how);
    return 0;
}

static int b_make_actor_face_something(vaddr L, int idx)   /* EventLockHeadingToObject 0xc6ae0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    Obj *a = named(L, 1, "MakeActorFaceSomething"), *t = named(L, 2, "MakeActorFaceSomething");
    float tol = lua_tonumber(L, 3);
    if (!a || !t) return 0;
    if (a == world.player) lock_to_target(a, 0);
    if (facing_within(a, t->pos.x, t->pos.y, tol)) motion_lock_heading_to(a->motion, heading_to(a, t->pos.x, t->pos.y));
    return 0;
}

static int brain_face_common(vaddr L, int walk, const char *who)
{
    if (!args_snum_checked(L)) return 0;
    float offset = lua_tonumber(L, 2);
    Obj *o = named(L, 1, who);
    if (!o || !o->brain) { if (o) plat_log(PLAT_LOG_WARN, "%s: '%s' has no brain", who, o->name); return 0; }
    Obj *t = o->brain->target;
    if (walk && o->anim_state) {
        anim_state_input(o->anim_state, INP_WALK);
        if (walk == 2) anim_state_input(o->anim_state, INP_BACK);
    }
    if (t) brain_face_plus(o->brain, t, offset);
    return 0;
}

static int b_brain_face_target(vaddr L, int idx) { (void)idx; return brain_face_common(L, 0, "BrainFaceTarget"); }
static int b_brain_walk_in(vaddr L, int idx) { (void)idx; return brain_face_common(L, 1, "BrainWalkIn"); }
static int b_brain_walk_out(vaddr L, int idx) { (void)idx; return brain_face_common(L, 2, "BrainWalkOut"); }

static WeightingSet *weighting_set(vaddr L, int i, const char *who)
{
    Obj *o = named(L, i, who);
    if (!o || !o->brain) return NULL;
    return &o->brain->sets[o->brain->set_index];
}

static void weighting_reset(TargetWeighting *w) { w->kind = 0; w->valid = w->invalid = 1.0f; }   /* 0x560b0 */

static int b_add_target_weighting_actor(vaddr L, int idx)   /* 0x538b0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4)) return 0;
    WeightingSet *s = weighting_set(L, 1, "AddTargetWeightingActor");
    Obj *t = get_obj(arg_str(L, 2));
    float valid = lua_tonumber(L, 3), invalid = lua_tonumber(L, 4);
    if (!s || s->b0 == 4) return 0;
    TargetWeighting *w = &s->w[(int8_t)s->b0];
    w->kind = 1;
    w->obj = t;
    w->valid = valid;
    w->invalid = invalid;
    s->b0++;
    return 0;
}

static int b_clear_target_weighting_actor(vaddr L, int idx)   /* 0x54290 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    WeightingSet *s = weighting_set(L, 1, "ClearTargetWeightingActor");
    Obj *t = get_obj(arg_str(L, 2));
    if (!s) return 0;
    int k = 0, n = (int8_t)s->b0;
    while (k < n && !(s->w[k].kind == 1 && s->w[k].obj == t)) k++;
    if (k >= n || s->b0 == 0) return 0;
    s->b0--;
    n = (int8_t)s->b0;
    for (int j = n - 1; j >= k; j--) s->w[j] = s->w[j + 1];   /* (from the top down: see the quirk) */
    weighting_reset(&s->w[n]);
    return 0;
}

static int b_reset_arbit_target_list(vaddr L, int idx)   /* 0x53930 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    WeightingSet *s = weighting_set(L, 1, "ResetArbitTargetList");
    if (!s) return 0;
    s->active = 0;
    s->b0 = 0;
    for (int k = 0; k < 4; k++) weighting_reset(&s->w[k]);
    return 0;
}

static int b_dir_service_off(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1)) return 0;
    Obj *o = named(L, 1, "DirServiceOff");
    if (!o) return 0;
    if (!o->dir_req) { plat_log(PLAT_LOG_WARN, "DirServiceOff: '%s' has no DirService request", o->name); return 0; }
    o->dir_req->b1 |= 0x10;   /* the request's flags bit 12 */
    return 0;
}

static int b_follow_leader(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    Obj *o = named(L, 1, "FollowLeader");
    Obj *leader = get_obj(arg_str(L, 2));
    if (leader) msg_defer_simple(MSG_FOLLOW_LEADER, o, leader, 0);
    if (o && o->brain) o->brain->leader = NULL;
    else plat_log(PLAT_LOG_WARN, "FollowLeader: no brain");
    return 0;
}

static int b_set_target(vaddr L, int idx)                                    /* 0xa4960 */
{
    (void)idx;
    if (!args_ss(L)) return 0;
    Obj *a = named(L, 1, "SetTarget"), *t = get_obj(arg_str(L, 2));
    if (!t) return 0;
    Brain *b = brain_of(a, "SetTarget");
    if (b) brain_set_target(b, t, 100.0f, 3, 10.0f);   /* CBrain::SetTarget 0x54410 */
    return 0;
}

static int b_face_obj_plus_offset(vaddr L, int idx)                          /* 0xa55b0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    float off = (float)((double)lua_tonumber(L, 3) * RT_DEG2RAD);
    Obj *a = named(L, 1, "ActorFaceObjPlusOffset"), *t = get_obj(arg_str(L, 2));
    if (!t) return 0;
    Brain *b = brain_of(a, "ActorFaceObjPlusOffset");
    if (b) brain_face_plus(b, t, off);
    return 0;
}

/* EventManager::EventProbe 0xc6620 -> CBrain 0x54110 -> Brain2World's CreateRequest 0xbacc0 */
static void probe(Obj *o, float v[4], uint32_t flags, Obj *other, float scale)
{
    v[2] = 0.0f;
    if (flags & 0x20) {   /* 0xc62f0: the larger of |x|, |y| */
        float ax = v[0] < 0.0f ? -v[0] : v[0], ay = v[1] < 0.0f ? -v[1] : v[1];
        if (ay < ax) { v[0] = 0.0f < v[0] ? 1.0f : -1.0f; v[1] = 0.0f; }
        else { v[1] = 0.0f < v[1] ? 1.0f : -1.0f; v[0] = 0.0f; }
        v[2] = 0.0f; v[3] = 1.0f;
    } else coll_normalize_xbox(v);
    for (int k = 0; k < 4; k++) v[k] *= scale;
    Brain *b = brain_of(o, "Probe");
    if (b) brain2world_create(b->body, v, flags, other);
}

static int b_probe(vaddr L, int idx)                                         /* 0xaa1b0 */
{
    (void)idx;
    static const char types[8] = { 0, LUA_TSTRING, LUA_TNUMBER, LUA_TNUMBER, LUA_TNUMBER, LUA_TNUMBER, LUA_TSTRING, LUA_TNUMBER };
    if (!script_verify_num_args(L, 7)) return 0;
    for (int i = 1; i <= 7; i++) if (!script_verify_arg_type(L, types[i], i)) return 0;
    Obj *o = named(L, 1, "Probe");
    float v[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    uint32_t bits = (uint32_t)lua_f2i(lua_tonumber(L, 5)) & 0xffu;
    Obj *other = get_obj(arg_str(L, 6));
    float scale = lua_tonumber(L, 7);
    uint32_t flags = (bits & 0x7fu) | (bits & 0x80u ? 0x100u : 0u);
    if (o) probe(o, v, flags, other, scale);
    return 0;
}

static int brain_probe(vaddr L, uint32_t bits, const char *who)              /* 0xa2590 - 0xa2910 */
{
    if (!args_snum_checked(L)) return 0;
    float scale = lua_tonumber(L, 2);
    Obj *o = named(L, 1, who);
    Brain *b = brain_of(o, who);
    Obj *t = b ? b->target : NULL;
    if (!t) return 0;
    float v[4] = { t->pos.x - o->pos.x, t->pos.y - o->pos.y, t->pos.z - o->pos.z, 0.0f };   /* 0x1bc10 (both w 1) */
    uint32_t f;
    memcpy(&f, &scale, 4);
    probe(o, v, (f & 0xfffffe00u) | bits, t, scale);
    return 0;
}
static int b_brain_probe_forward(vaddr L, int idx) { (void)idx; return brain_probe(L, 0x01, "BrainProbeForward"); }
static int b_brain_probe_back(vaddr L, int idx) { (void)idx; return brain_probe(L, 0x02, "BrainProbeBack"); }
static int b_brain_probe_left(vaddr L, int idx) { (void)idx; return brain_probe(L, 0x44, "BrainProbeLeft"); }
static int b_brain_probe_right(vaddr L, int idx) { (void)idx; return brain_probe(L, 0x48, "BrainProbeRight"); }
static int b_brain_probe_all(vaddr L, int idx) { (void)idx; return brain_probe(L, 0x4f, "BrainProbeAll"); }

static int b_dir_service_on(vaddr L, int idx)                                /* 0xa0fd0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1)) return 0;
    Obj *o = named(L, 1, "DirServiceOn");
    if (!o) return 0;
    if (!o->dir_req) { plat_log(PLAT_LOG_WARN, "DirServiceOn: '%s' has no DirService request", o->name); return 0; }
    o->dir_req->b1 &= (uint8_t)~0x10u;   /* the request's flags bit 12 */
    return 0;
}

/* CBrain::Chase 0x53d50 */
static void brain_chase(Brain *b, Obj *target, int walk, float stop)
{
    Request *g = b->goto_req;
    if (g) {
        Request *a = b->aux_req;
        if (!REQ_DEAD(g) && REQ_TYPE(g) == SVC_BRAIN_GOTO && a && a->master == b->body) a->b0 |= 0x40;
        if (g->u.brain_ai.brain == b && g->master == b->body) g->b0 |= 0x40;
    }
    b->goto_req = brain_goto_obj_create(stop, b, target, walk, 1, 0, 0, 0, 0);
}

/* EventManager::EventActorChase 0xc63c0 (leader NULL: the brain's target) */
static void actor_chase(Obj *o, Obj *leader, float stop)
{
    Brain *b = o->brain;
    if (stop == 0.0f) stop = b->body->dist_hold;
    brain_chase(b, leader ? leader : b->target, 0, stop);
}

static int chase_common(vaddr L, int kind, const char *who)
{
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, who);
    Brain *b = brain_of(o, who);
    if (!b) return 0;
    if (kind == 0) actor_chase(o, NULL, 0.0f);
    else if (kind == 1) actor_chase(o, NULL, 1.0f);
    else if (b->leader) actor_chase(o, b->leader, 4.0f);
    return 0;
}
static int b_chase(vaddr L, int idx) { (void)idx; return chase_common(L, 0, "Chase"); }                /* 0xa49e0 */
static int b_stalk(vaddr L, int idx) { (void)idx; return chase_common(L, 1, "Stalk"); }                /* 0xa4a30 */
static int b_chase_leader(vaddr L, int idx) { (void)idx; return chase_common(L, 2, "ChaseLeader"); }   /* 0xa4a80 */

static float quarter_snap(float h)                                           /* 0x7fa90 */
{
    const double pi = RT_PI;
    double a = h < 0.0f ? -(double)h : (double)h;
    if (pi * 0.25 <= a) {
        if (pi * 0.25 < h && h < pi * 0.75) return (float)(pi * 0.5);
        if (pi * 0.75 < a) return RT_PI;
        if (h < pi * -0.25 && pi * -0.75 < h) return (float)(pi * -0.5);
    }
    return 0.0f;
}

/* CActor::RunInHeading 0x802c0 */
static void actor_run_in_heading(Obj *o, float h, int snap)
{
    if (h < -RT_PI) h = (float)((double)RT_TWO_PI + h);
    if (RT_PI < h) h = (float)((double)h - RT_TWO_PI);
    if (snap) h = quarter_snap(h);
    player_orbit(o, 100.0f, h, o->brain->goto_pos);
    double f = o->rot.z;
    if (f < -(double)RT_PI) f += RT_TWO_PI;
    if ((double)RT_PI < f) f -= RT_TWO_PI;
    double d = (double)h - f;
    if (d < -(double)RT_PI) d += RT_TWO_PI;
    if ((double)RT_PI < d) d -= RT_TWO_PI;
    if (d < 0.0) d = -d;
    anim_input_of(o, d < (double)RT_PI * (double)0.166666672f ? 0x19 : 9);
}

static int b_run_in_heading(vaddr L, int idx)                                /* 0xa53b0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3)) return 0;
    Obj *o = named(L, 1, "ActorRunInHeading");
    float deg = lua_tonumber(L, 2), snap = lua_tonumber(L, 3);
    if (!brain_of(o, "ActorRunInHeading")) return 0;
    actor_run_in_heading(o, (float)((double)RT_DEG2RAD * deg), snap != 0.0f);   /* EventActorRunInHeading 0xc6200 */
    return 0;
}

static int strafe(vaddr L, int second, const char *who)                      /* 0xa1a80 / 0xa1b20 */
{
    if (!args_snum_checked(L)) return 0;
    float off = lua_tonumber(L, 2);
    Obj *o = named(L, 1, who);
    Brain *b = brain_of(o, who);
    if (!b) return 0;
    Obj *t = b->target;
    anim_input_of(o, 0x24);   /* EventSetMotionState 0xc63a0 */
    anim_input_of(o, second);
    if (t) brain_face_plus(b, t, off);
    return 0;
}
static int b_strafe_left(vaddr L, int idx) { (void)idx; return strafe(L, 0x15, "BrainStrafeLeft"); }
static int b_strafe_right(vaddr L, int idx) { (void)idx; return strafe(L, 0x16, "BrainStrafeRight"); }

static int b_los(vaddr L, int idx)                                           /* 0xa82e0 (Obj2ObjLOS) */
{
    (void)idx;
    if (!args_ss(L)) return 0;
    Obj *o = named(L, 1, "LOS"), *t = get_obj(arg_str(L, 2));
    if (o && o->brain && !(o->brain->flags & 0x400000u)) los_create(o->brain->body, t);   /* CBrain 0x53dc0 -> 0xb8f00 */
    return 0;
}

/* the brain (+0x494) turned to its leader's (+0xb4) heading +0xe8: CBrain::SetHeading 0x53e00 on
 * that brain; nothing without a leader (the Xbox reads through NULL for an unknown name) */
static int b_face_same_as_leader(vaddr L, int idx)                           /* 0xaa150 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "FaceSameAsLeader");
    Brain *b = o ? o->brain : NULL;
    if (b && b->leader) brain_set_heading(o, b->leader->rot.z);
    return 0;
}

/* AvoidLeader (command 125, 0xa5540): (character, direction) -> EventManager::EventAvoidLeader
 * (0xc64b0): the brain stops (CBrain::Stop 0x53bc0); with a leader (+0xb4) the go-to point (+0x10)
 * becomes the position + 60 x a vector from d = position - the leader's (x87 differences; d.y
 * kept unrounded): 1 or 0x10 (d.x, d.y, d.z, d.w) - away; 4 (-d.y, d.x, 0, 1) and 8 (d.y, -d.x,
 * 0, 1) - to the sides; each x, y, z (float)(v x 60) + the position, w the unrounded v.w x 60 +
 * the position's w (61 to the sides). Then anim input 0x1f (CAnimStateController::Input 0x53090
 * on +0x3d8). Another direction: the Xbox reads uninitialised stack words - logged, the go-to
 * point and the input left alone. An unknown name / no brain: the original reads through NULL. */
static int b_avoid_leader(vaddr L, int idx)                                  /* 0xa5540 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    Obj *o = named(L, 1, "AvoidLeader");
    int dir = lua_f2i(lua_tonumber(L, 2));
    if (!o) return 0;
    Brain *b = o->brain;
    if (!b) { plat_log(PLAT_LOG_WARN, "AvoidLeader: '%s' has no brain (the original reads through NULL)", o->name); return 0; }
    brain_stop(b);
    Obj *l = b->leader;
    if (!l) return 0;
    float dx = o->pos.x - l->pos.x, dz = o->pos.z - l->pos.z, dw = 1.0f - 1.0f;   /* (+0xfc: 1 - 1) */
    double dy = (double)o->pos.y - (double)l->pos.y;
    float v[3];
    double w;
    switch (dir) {
    case 1: case 0x10: v[0] = dx; v[1] = (float)dy; v[2] = dz; w = dw; break;
    case 4: v[0] = (float)-dy; v[1] = dx; v[2] = 0.0f; w = 1.0; break;
    case 8: v[0] = (float)dy; v[1] = -dx; v[2] = 0.0f; w = 1.0; break;
    default:
        plat_log(PLAT_LOG_WARN, "AvoidLeader: direction %d (the original uses stack garbage)", dir);
        return 0;
    }
    float s[3];
    for (int k = 0; k < 3; k++) s[k] = (float)((double)v[k] * 60.0);
    b->goto_pos[0] = (float)((double)s[0] + o->pos.x);
    b->goto_pos[1] = (float)((double)s[1] + o->pos.y);
    b->goto_pos[2] = (float)((double)s[2] + o->pos.z);
    b->goto_pos[3] = (float)(w * 60.0 + 1.0);
    if (o->anim_state) anim_state_input(o->anim_state, INP_WALK);
    return 0;
}

/* FaceStep (command 229, 0xa94d0): (object, degrees) - turned by that much: the new heading
 * (turn z + degrees x the run-time pi / 180, a float sum) to a CActor's brain (CBrain::SetHeading
 * 0x53e00), else SetRotation (vtable +0x2c) with turn x, turn y and it. An unknown name: the
 * original reads through NULL; logged. */
static int b_face_step(vaddr L, int idx)                                     /* 0xa94d0 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float deg = lua_tonumber(L, 2);
    float step = (float)((double)RT_DEG2RAD * (double)deg);
    Obj *o = named(L, 1, "FaceStep");
    if (!o) return 0;
    float h = o->rot.z + step;
    if (o->flags114 & OBJ_IS_ACTOR) brain_set_heading(o, h);
    else obj_set_rotation(o, o->rot.x, o->rot.y, h);
    return 0;
}

/* the player to the object's place: SetPosition (vtable +0x28), the place into the
 * MotionManager's record (+0x64, 0x92330), SetFacing (+0xd4, 0x86af0) to its turn */
static int b_teleport_player_to(vaddr L, int idx)                            /* 0xaf840 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *to = named(L, 1, "TeleportPlayerTo"), *p = world.player;
    if (!to || !p) return 0;
    obj_set_position(p, to->pos.x, to->pos.y, to->pos.z);
    if (p->motion) {
        p->motion->pos[0] = to->pos.x; p->motion->pos[1] = to->pos.y;
        p->motion->pos[2] = to->pos.z; p->motion->pos[3] = 1.0f;
    }
    p->prev_pos = to->pos;   /* (the same words: service.h) */
    anim_set_facing(p, to->rot.z);
    return 0;
}

/* (name, x, y, z, walk, trigger, stop distance, strafe, snap): EventGotoPoint 0xc6440 ->
 * CBrain::Goto 0x53cc0, with a path */
static int b_goto_point2(vaddr L, int idx)                                   /* 0xae660 */
{
    (void)idx;
    if (!args_types(L, "snnnnnnnn")) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    Brain *b = brain_of(o, "GotoPoint2");
    if (!b) return 0;
    const float at[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    int walk = lua_f2i(lua_tonumber(L, 5)), trigger = lua_f2i(lua_tonumber(L, 6));
    float stop = lua_tonumber(L, 7);
    int strafe = lua_tonumber(L, 8) != 0.0f, snap = lua_tonumber(L, 9) != 0.0f;
    Request *g = b->goto_req;
    if (g) {
        Request *a = b->aux_req;
        if (!REQ_DEAD(g) && REQ_TYPE(g) == SVC_BRAIN_GOTO && a && a->master == b->body) a->b0 |= 0x40;
        if (g->u.brain_ai.brain == b && g->master == b->body) g->b0 |= 0x40;
    }
    b->goto_req = brain_goto_point_create(stop, b, at, walk, 1, 4, trigger, strafe, snap);
    return 0;
}

/* (name, speed, acceleration) of a character's turning (its heading request) */
static int b_set_turn_speed(vaddr L, int idx)                                /* 0xb0310 */
{
    (void)idx;
    if (!args_types(L, "snn")) return 0;
    Obj *o = named(L, 1, "SetTurnSpeed");
    Request *r = o && (o->flags114 & OBJ_IS_SCRIPT) && o->motion ? o->motion->heading : NULL;
    if (r && REQ_TYPE(r) == SVC_FACEZ) {
        r->u.facez.max_speed = lua_tonumber(L, 2);
        r->u.facez.accel = lua_tonumber(L, 3);
    }
    return 0;
}

/* CBrain 0x53de0: no leader any more, nor the body's +0x498 */
static int b_stop_following_leader(vaddr L, int idx)                         /* 0xa54f0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "StopFollowingLeader");
    Brain *b = brain_of(o, "StopFollowingLeader");
    if (!b) return 0;
    b->leader = NULL;
    if (b->body) b->body->f498 = 0;
    return 0;
}

static int b_pause_everyone(vaddr L, int idx)                                /* 0xa6990: 0xc6b90 */
{
    (void)idx;
    if (script_verify_num_args(L, 1)) bard_pause_everyone();
    return 0;
}
static int b_unpause_everyone(vaddr L, int idx)                              /* 0xa69b0: 0xc6c50 */
{
    (void)idx;
    if (script_verify_num_args(L, 1)) bard_unpause_everyone();
    return 0;
}

static int b_set_target_lock(vaddr L, int idx)                               /* 0xb0670: +0x49c bit 18 */
{
    (void)idx;
    if (!args_types(L, "sn")) return 0;
    int on = lua_f2i(lua_tonumber(L, 2)) != 0;
    Obj *o = named(L, 1, "SetTargetLock");
    if (o && (o->flags114 & OBJ_IS_ACTOR)) o->flags49c = on ? o->flags49c | 0x40000u : o->flags49c & ~0x40000u;
    return 0;
}

/* (character, object type, weight when it matches, weight otherwise) */
static int b_add_target_weighting_mask(vaddr L, int idx)                     /* 0xa1f10: 0x53870 */
{
    (void)idx;
    if (!args_types(L, "snnn")) return 0;
    WeightingSet *s = weighting_set(L, 1, "AddTargetWeightingMask");
    int bit = lua_f2i(lua_tonumber(L, 2)) & 31;
    float valid = lua_tonumber(L, 3), invalid = lua_tonumber(L, 4);
    if (!s || s->b0 == 4) return 0;
    TargetWeighting *w = &s->w[(int8_t)s->b0];
    w->kind = 2;
    w->types = 1u << bit;
    w->valid = valid;
    w->invalid = invalid;
    s->b0++;
    return 0;
}

/* the same with a set (a number, read as a string): kind 3, which nothing reads (its weight is always 1) */
static int b_add_target_weighting_set(vaddr L, int idx)                      /* 0xa1e40: 0x538f0 */
{
    (void)idx;
    if (!args_types(L, "snnn")) return 0;
    WeightingSet *s = weighting_set(L, 1, "AddTargetWeightingSet");
    float valid = lua_tonumber(L, 3), invalid = lua_tonumber(L, 4);
    if (!s || s->b0 == 4) return 0;
    TargetWeighting *w = &s->w[(int8_t)s->b0];
    w->kind = 3;
    w->valid = valid;
    w->invalid = invalid;
    s->b0++;
    return 0;
}

/* where those attacking the character stand (its brain's centroid); another object's own place */
static int b_get_attacker_pos(vaddr L, int idx)                              /* 0xae4f0 */
{
    (void)idx;
    float p[3] = { 0, 0, 0 };
    if (args_s(L)) {
        Obj *o = named(L, 1, "GetAttackerPos");
        if (o) {
            p[0] = o->pos.x; p[1] = o->pos.y; p[2] = o->pos.z;
            if ((o->flags114 & OBJ_IS_ACTOR) && o->brain) memcpy(p, o->brain->centroid, 12);
        }
    }
    for (int i = 0; i < 3; i++) lua_pushnumber(L, p[i]);
    return 3;
}

/* (object, x, y, z, seconds, easing, trigger) */
static int b_move_to_point(vaddr L, int idx)                                 /* 0xa4540 */
{
    (void)idx;
    if (!args_types(L, "snnnnnn")) return 0;
    Obj *o = named(L, 1, "MoveToPoint");
    if (o) actor_move_to_point(o, lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), lua_tonumber(L, 5),
                               lua_f2i(lua_tonumber(L, 6)), lua_f2i(lua_tonumber(L, 7)));
    return 0;
}

/* (object, target object, seconds, easing, trigger); easing 3 only stops (0xc2ac0) */
static int b_move_to(vaddr L, int idx)                                       /* 0xa4440 */
{
    (void)idx;
    if (!args_types(L, "ssnnn")) return 0;
    float seconds = lua_tonumber(L, 3);
    int easing = lua_f2i(lua_tonumber(L, 4)), trigger = lua_f2i(lua_tonumber(L, 5));
    Obj *t = get_obj(arg_str(L, 2)), *o = named(L, 1, "MoveTo");
    MotionManager *mm = o ? o->motion : NULL;
    if (!t || !mm) return 0;
    if (mm->move) {
        if (mm->move->master == mm->master) mm->move->b0 |= 0x40;
        mm->move = NULL;
    }
    if (easing != 3) mm->move = move_to_obj_create(t, mm->master, seconds, easing, 4, trigger);
    return 0;
}

static int b_brain_unpause_object(vaddr L, int idx)                          /* 0xa57a0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (o && o->brain) brain_unpause(o->brain);
    return 0;
}

void actor_bindings_install_brain(void)
{
    lua_lib[402] = b_los;                     /* LOS */
    lua_lib[28] = b_set_target;               /* SetTarget */
    lua_lib[127] = b_face_obj_plus_offset;    /* ActorFaceObjPlusOffset */
    lua_lib[135] = b_probe;                   /* Probe */
    lua_lib[305] = b_brain_probe_forward;     /* BrainProbeForward */
    lua_lib[306] = b_brain_probe_back;        /* BrainProbeBack */
    lua_lib[307] = b_brain_probe_left;        /* BrainProbeLeft */
    lua_lib[308] = b_brain_probe_right;       /* BrainProbeRight */
    lua_lib[309] = b_brain_probe_all;         /* BrainProbeAll */
    lua_lib[491] = b_dir_service_on;          /* DirServiceOn */
    lua_lib[29] = b_chase;                    /* Chase */
    lua_lib[387] = b_stalk;                   /* Stalk */
    lua_lib[126] = b_chase_leader;            /* ChaseLeader */
    lua_lib[137] = b_run_in_heading;          /* ActorRunInHeading */
    lua_lib[312] = b_strafe_left;             /* BrainStrafeLeft */
    lua_lib[313] = b_strafe_right;            /* BrainStrafeRight */
    lua_lib[492] = b_dir_service_off;         /* DirServiceOff */
    lua_lib[122] = b_follow_leader;           /* FollowLeader */
    lua_lib[44] = b_lock_heading_to_target;   /* LockHeadingToTarget */
    lua_lib[385] = b_make_actor_face_something; /* MakeActorFaceSomething */
    lua_lib[314] = b_brain_face_target;       /* BrainFaceTarget */
    lua_lib[310] = b_brain_walk_in;           /* BrainWalkIn */
    lua_lib[311] = b_brain_walk_out;          /* BrainWalkOut */
    lua_lib[256] = b_add_target_weighting_actor;    /* AddTargetWeightingActor */
    lua_lib[259] = b_clear_target_weighting_actor;  /* ClearTargetWeightingActor */
    lua_lib[288] = b_reset_arbit_target_list; /* ResetArbitTargetList */
    lua_lib[131] = b_actor_get_target;        /* ActorGetTarget */
    lua_lib[130] = b_actor_get_leader;        /* ActorGetLeader */
    lua_lib[303] = b_set_target_value;        /* SetTargetValue */
    lua_lib[451] = b_set_use_los;             /* SetUseLOS */
    lua_lib[407] = b_untether;                /* UntetherOnArrival */
    lua_lib[219] = b_nothing;                 /* SetSpecialMoveCost */
    lua_lib[397] = b_nothing;                 /* SetIsuldur */
    lua_lib[398] = b_nothing;                 /* ClearIsuldur */
    lua_lib[480] = b_get_turn_speed;          /* GetTurnSpeed */
    lua_lib[392] = b_get_dist2target;         /* GetDist2Target */
    lua_lib[279] = b_num_player_engagers;     /* SetNumPlayerEngagers */
    lua_lib[389] = b_enforce_bubble;          /* SetEncounterEnforcePlayerBubble */
    lua_lib[332] = b_always_find_target;      /* SetEncounterAlwaysFindTarget */
    lua_lib[289] = b_target_mode;             /* SetTargetMode */
    lua_lib[330] = b_flip_target_info;        /* PopTargetInfo */
    lua_lib[331] = b_flip_target_info;        /* PushTargetInfo */
    lua_lib[40] = b_pass_brain;               /* PassBrain */
    lua_lib[41] = b_clear_brain;              /* ClearBrain */
    lua_lib[155] = b_set_brain_machine;       /* SetBrainMachine */
    lua_lib[129] = b_face_same_as_leader;     /* FaceSameAsLeader */
    lua_lib[201] = b_alarm;                   /* Alarm */
    lua_lib[125] = b_avoid_leader;            /* AvoidLeader */
    lua_lib[229] = b_face_step;       /* FaceStep */
    lua_lib[446] = b_teleport_player_to;      /* TeleportPlayerTo */
    lua_lib[401] = b_goto_point2;     /* GotoPoint2 */
    lua_lib[481] = b_set_turn_speed;   /* SetTurnSpeed */
    lua_lib[123] = b_stop_following_leader;   /* StopFollowingLeader */
    lua_lib[204] = b_pause_everyone;           /* PauseEveryone */
    lua_lib[205] = b_unpause_everyone;         /* UnpauseEveryone */
    lua_lib[496] = b_set_target_lock;          /* SetTargetLock */
    lua_lib[257] = b_add_target_weighting_mask;/* AddTargetWeightingMask */
    lua_lib[258] = b_add_target_weighting_set; /* AddTargetWeightingSet */
    lua_lib[391] = b_get_attacker_pos;         /* GetAttackerPos */
    lua_lib[209] = b_move_to_point;            /* MoveToPoint */
    lua_lib[8] = b_move_to;                    /* MoveTo */
    lua_lib[25] = b_brain_unpause_object;      /* BrainUnpauseObject */
    lua_lib[184] = b_nothing;                  /* SpendDevastatingPoints */
    lua_lib[109] = b_nothing;                  /* SetMusicTrack */
    lua_lib[15] = b_nothing;                   /* ShakeCamera */
    lua_lib[47] = b_nothing;                   /* PlayerSpinOneEighty */
    lua_lib[16] = b_stop_actor;               /* StopActor */
    lua_lib[34] = b_face_last_detected;       /* FaceLastDetected */
    lua_lib[499] = b_detect_target_death;     /* DetectTargetDeath */
    lua_lib[462] = b_track_target_dir;        /* TrackTargetDir */
}
