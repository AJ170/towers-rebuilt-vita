/* Script commands: animation, bones and attachments, ladders, and how a character looks.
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


static int b_torso_track_off(vaddr L, int idx)                               /* 0xb0500 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "SetTorsoTrackOff");
    if (o && (o->flags114 & OBJ_IS_ACTOR)) o->flags49c &= ~0x20000u;
    return 0;
}

static int b_set_object_alpha(vaddr L, int idx)                              /* 0xb1e40 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float a = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "SetObjectAlpha");
    if (!o) return 0;
    if (a > 1.0f) a = 1.0f;
    else if (a < 0.0f) a = 0.0f;
    obj_set_alpha(o, a);   /* virtual SetAlpha (CActor's: the figure's alpha - drawing, not ported) */
    return 0;
}

static int b_breath(vaddr L, int idx)                                        /* 0xb2b80 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    actor_breathing = lua_tonumber(L, 1) == 1.0f;
    return 0;
}

static int anim_in(vaddr L, int what, const char *who)
{
    if (!args_snum_checked(L)) return 0;
    int n = lua_f2i(lua_tonumber(L, 2));
    Obj *o = named(L, 1, who);
    if (!o || !o->anim_state || !input_ok(n)) return 0;
    n &= 0xff;
    if (what == 0) anim_state_input(o->anim_state, n);
    else if (what == 1) anim_state_clear_input(o->anim_state, n);
    else anim_state_remember_input(o->anim_state, n);
    return 0;
}

static int b_set_motion_state(vaddr L, int idx) { (void)idx; return anim_in(L, 0, "SetMotionState"); }   /* 0xa5080 */
static int b_clear_anim(vaddr L, int idx) { (void)idx; return anim_in(L, 1, "ClearAnim"); }              /* 0xa5160 */

static int b_display_list(vaddr L, int idx)   /* Set(Anim|Brain)StateDisplayList 0xa1240 / 0xa1cf0: a debug display, empty */
{
    (void)idx;
    script_verify_num_args(L, 2);
    return 0;
}

static int b_set_anim_machine(vaddr L, int idx) { (void)idx; return set_machine(L, 0x30); }    /* 0xa0f30 */

static int b_detach_from_bone(vaddr L, int idx)                              /* 0xa0e50 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    Obj *o = named(L, 1, "DetachFromBone");
    Obj *a = get_obj(arg_str(L, 2));
    if (o && o->anim_ctl) anim_ctl_detach(o->anim_ctl, a);   /* CAnimObj::detachFromBone 0x860c0 */
    else if (o) plat_log(PLAT_LOG_WARN, "DetachFromBone: '%s' is not animated (the original reads through NULL)", o->name);
    return 0;
}

/* AttachToBone (command 96, 0xa0db0): (character, attachment point, object) - nothing when the
 * object's name is unknown; then the character's vtable +0xc4:
 * - CActor (and the warg) 0x826a0: an object that is a CActor itself (+0x124 bit 9) leaves the
 *   scene (0x430a0 -> removeObject 0x42dd0), then CAnimObj::attachToBone 0x85fb0: the object
 *   takes the character's sector (SetSectorIndex 0x97920 with the low byte of its +0x11a, fixed
 *   0), is attached to it (vtable +0x40: CEngineObj::AttachToEngineObj 0x97a10 - +0x110 bit 16,
 *   the parent; a CActor's 0x81c60 also stops its MotionManager, 0xc2700), goes on the bone of
 *   the attachment point (0x277a0: none, not on a bone) and is put 3 above the character (vtable
 *   +0x28, SetPosition). The bone moves it from then on (anim_ctl_handle_attachment, called by
 *   the drawing).
 * - ClProp 0x8ffa0: setBardGravity with the low byte of the object's address - an object is
 *   aligned, so the bit goes off.
 * - other classes (the spawner spawns, ...): not ported, logged. An unknown character's name: the
 *   original calls through NULL; logged. */
static int is_cactor(const Obj *o) { return o->cls == &actor_class || o->cls == &warg_class; }

static void attach_to_bone(Obj *a, Obj *o, int point)
{
    if (is_cactor(a)) {
        if ((o->flags114 & OBJ_IS_ACTOR) && o->coll && coll_world) scene_unregister(coll_world, o->coll);
        int sector = a->coll ? a->coll->material : (a->sector_index & 0xff);
        o->sector_index = (uint16_t)sector;
        if (o->coll) {
            o->coll->material = (uint8_t)sector;
            o->coll->scene_word = (o->coll->scene_word & 0xffffu) | (uint32_t)sector << 16;
            o->coll->fixed_sector = 0;
        }
        o->flags102 |= 1;
        o->parent = a;
        if (is_cactor(o) && o->motion) motion_stop_all(o->motion);
        if (a->anim_ctl) anim_ctl_attach_to_point(a->anim_ctl, o, point);
        else plat_log(PLAT_LOG_WARN, "AttachToBone: '%s' has no controller (the original reads through NULL)", a->name);
        obj_set_position(o, a->pos.x, a->pos.y, a->pos.z + 3.0f);
    } else if (is_prop(a)) {
        Prop *p = (Prop *)a;
        p->flags &= ~(uint32_t)PROPF_BARD_GRAVITY;
    } else {
        plat_log(PLAT_LOG_WARN, "AttachToBone: '%s' (type 0x%x) is not a character or a prop: not ported", a->name, a->type);
    }
}

static int b_attach_to_bone(vaddr L, int idx)                                /* 0xa0db0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TSTRING, 3)) return 0;
    const char *an = arg_str(L, 1);
    int point = lua_f2i(lua_tonumber(L, 2));
    const char *on = arg_str(L, 3);
    Obj *a = get_obj(an), *o = get_obj(on);
    if (!o) return 0;
    if (!a) {
        plat_log(PLAT_LOG_WARN, "AttachToBone: no object '%s' (the original calls through NULL)", an);
        return 0;
    }
    attach_to_bone(a, o, point);
    return 0;
}

static int b_toggle_shadow(vaddr L, int idx)                                 /* 0xb2290 */
{
    (void)idx;
    if (!args_sn(L)) return 0;
    float n = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "ToggleShadow");
    if (o && (o->flags114 & OBJ_IS_ANIM)) animobj_set_shadows(o, n != 0.0f);   /* CAnimObj::SetShadows 0x86660 */
    return 0;
}

/* ---- batch 7 (2026-11-27): ToggleShimmer 0xb2090 [249], DirServiceOff 0xa1010 [492], Bleed
 * 0xac3b0 [203], FollowLeader 0xa5460 [122], StopAllDamageBoxes 0xb1620 [498].
 * Quirks kept: Bleed only checks its argument (CActor::Bleed 0xe47d0 is empty on the Xbox);
 * DirServiceOff checks the count only; FollowLeader always clears the brain's leader, and only
 * a known leader gets the message (0x25, from the leader); StopAllDamageBoxes triggers 0x33 on
 * every trigger object (list 5) with +0x110 bit 20. Deviations (the original writes through
 * NULL): ToggleShimmer with an unknown name, DirServiceOff without a DirService request and
 * FollowLeader on an object without a brain do nothing (logged). */

static int b_toggle_shimmer(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    float on = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "ToggleShimmer");
    if (o) o->flags102 = (uint8_t)((o->flags102 & ~0x04) | (on != 0.0f ? 0x04 : 0));
    return 0;
}

static int b_torso_track_on(vaddr L, int idx)                                /* 0xb04a0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "SetTorsoTrackOn");
    if (o && (o->flags114 & OBJ_IS_ACTOR)) o->flags49c |= 0x20000u;
    return 0;
}

/* ClWorldWater::addDroplet 0x4a470 (x, y, size): the water's ripples - drawing (w2w_hooks) */
static int b_water_droplet(vaddr L, int idx)                                 /* 0xb1cd0 */
{
    (void)idx;
    if (!args_nnn(L)) return 0;
    float x = lua_tonumber(L, 1), y = lua_tonumber(L, 2), size = lua_tonumber(L, 3);
    if (w2w_hooks.droplet) w2w_hooks.droplet(x, y, size);   /* (the same hook as Weapon2World's) */
    return 0;
}

/* AnimGetVelocity (command 134, 0xab070): (object) -> its position (+0xf0) minus its last position
 * (+0x140), x, y, z. An unknown name: the original reads through NULL; logged. */
static int b_anim_get_velocity(vaddr L, int idx)                             /* 0xab070 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "AnimGetVelocity");
    if (!o) return 0;
    lua_pushnumber(L, o->pos.x - o->prev_pos.x);
    lua_pushnumber(L, o->pos.y - o->prev_pos.y);
    lua_pushnumber(L, o->pos.z - o->prev_pos.z);
    return 3;
}

/* SetInstancedCharactersEnabled (command 441, 0xa8650): (on) - only the count is checked;
 * 0x43ab70 = on != 0 (0x8db70: the instanced crowd characters drawn or not; the port keeps the
 * switch; crowds.c ticks the crowds, level_view.c draws them) */
uint8_t instanced_characters_enabled = 1;
static int b_set_instanced_characters_enabled(vaddr L, int idx)              /* 0xa8650 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1)) return 0;
    instanced_characters_enabled = lua_tonumber(L, 1) != 0.0f;
    return 0;
}

/* the root movement's scale +0x444 (the Xbox writes through NULL for an unknown name) */
static int b_set_anim_translation_multiplier(vaddr L, int idx)               /* 0xa1050 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    float m = lua_tonumber(L, 2);
    Obj *o = named(L, 1, "SetAnimTranslationMultiplier");
    if (o) o->anim_scale = m;
    return 0;
}

/* (effect, x, y, z, rx, ry, rz): ClParticleManager::generateParticle 0x8e470 at the point with the
 * rotation in degrees (x 0x43b9e8 = pi x 1/180 as floats, set at start-up by 0x110750), time -1;
 * returns the element id as an unsigned number (0: not started, or wrong arguments) */
static int b_play_pfx(vaddr L, int idx)                                      /* 0xb2be0 */
{
    (void)idx;
    static const float deg = (float)((double)3.14159274f * (double)0.00555555569f);
    int32_t id = 0;
    int ok = script_verify_num_args(L, 7);
    for (int k = 1; ok && k <= 7; k++) ok = script_verify_arg_type(L, LUA_TNUMBER, k);
    if (ok) {
        int32_t effect = (int32_t)lua_tonumber(L, 1);
        float pos[3] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4) };
        float rot[3] = { deg * lua_tonumber(L, 5), deg * lua_tonumber(L, 6), deg * lua_tonumber(L, 7) };
        id = pfx_generate(effect, pos, rot, -1.0f);
    }
    float f = (float)id;
    if (id < 0) f += 4294967296.0f;
    lua_pushnumber(L, f);
    return 1;
}

/* (element, how): ClParticleManager::destroyParticle 0x8e1b0 - how == 1 ends it softly */
static int b_kill_pfx(vaddr L, int idx)                                      /* 0xb28b0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2))
        return 0;
    int32_t id = (int32_t)(int64_t)lua_tonumber(L, 1);
    pfx_destroy(id, lua_tonumber(L, 2) == 1.0f);
    return 0;
}

static int b_get_ladder_end_point(vaddr L, int idx)                          /* 0xac670 */
{
    (void)idx;
    float e[3] = { 0, 0, 0 };
    if (args_s(L)) {
        Obj *o = named(L, 1, "GetLadderEndPoint");
        if (o && o->spawner) memcpy(e, o->spawner->end, 12);
    }
    for (int i = 0; i < 3; i++) lua_pushnumber(L, e[i]);
    return 3;
}

/* (climber, lean x, lean y, heading - all in degrees -, x, y, z, seconds): brain input 0x2f and
 * its flags bits 17 and 18, the brain stopped; every collision off and no blast; no shadow; the
 * model leaned, turned to the heading and held there (0xc28b0); up to the point in that time
 * (EventMoveTo 0xc5ec0 -> 0xc2b10: trigger 10 at the top) */
static void ladder_collisions(Obj *o, int on)
{
    coll_flag(o, 5, 0, on);     /* EventObjectCollisionOn / Off 0xc67a0 / 0xc67b0 */
    coll_flag(o, 10, 0, on);
    coll_flag(o, 11, 0, on);
    coll_flag(o, 6, 1, on);
    coll_flag(o, 7, 4, on);
    coll_flag(o, 8, 2, on);
    o->no_blast = (uint8_t)!on;
    animobj_set_shadows(o, on);
}

/* off the ladder: upright, the brain's two flags off, everything above back on, the heading free */
static void ladder_leave(Obj *o)
{
    static const float upright[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    animobj_set_model_orientation(o, upright);
    if (o->brain) o->brain->flags &= ~0x60000u;
    ladder_collisions(o, 1);
    motion_unlock_heading(o->motion);   /* 0xbf8f0 */
}

static int b_climb_ladder(vaddr L, int idx)                                  /* 0xadc30 */
{
    (void)idx;
    if (!args_types(L, "snnnnnnn")) return 0;
    Obj *o = named(L, 1, "ClimbLadder");
    Brain *b = brain_of(o, "ClimbLadder");
    if (!b) return 0;
    double v[7];
    for (int i = 0; i < 7; i++) v[i] = (double)lua_tonumber(L, i + 2);
    const double deg = RT_DEG2RAD;   /* 0x43b98c */
    brain_ctrl_input(&b->ctrl, INP_BRAIN_CLIMB);
    b->flags |= 0x20000u;
    b->flags |= 0x40000u;
    brain_stop(b);
    ladder_collisions(o, 0);
    const float lean[4] = { (float)(v[0] * deg), (float)(v[1] * deg), 0.0f, 1.0f };
    animobj_set_model_orientation(o, lean);
    float h = (float)(v[2] * deg);
    brain_set_heading(o, h);
    motion_lock_heading_to(o->motion, h);
    actor_move_to_point(o, (float)v[3], (float)v[4], (float)v[5], (float)v[6], 0, 10);
    return 0;
}

/* (name, animation, part, length, sync, speed, loop): EventPlayAnimation 0xc6220 -> SetNextAnim */
static int b_play_animation(vaddr L, int idx)                                /* 0xa10c0 */
{
    (void)idx;
    if (!args_types(L, "snnnnnn")) return 0;
    Obj *o = named(L, 1, "PlayAnimation");
    if (!o || !o->anim_ctl) return 0;
    int loop = lua_tonumber(L, 7) != 0.0f;
    animobj_set_next_anim(o, lua_f2i(lua_tonumber(L, 2)), lua_f2i(lua_tonumber(L, 3)), lua_f2i(lua_tonumber(L, 4)),
                          lua_tonumber(L, 5) != 0.0f, lua_tonumber(L, 6), loop, 0);
    if (o->anim_state) o->anim_state->script_anim = loop ? -1 : lua_f2i(lua_tonumber(L, 2));   /* (animobj.c from_this_state) */
    return 0;
}

/* (attacker, victim, -, -): the linked attack of the two, the attacker turned for it first; 1 when it
 * starts. Without a pair of records for them: an error, 0 */
static int b_play_linked_animation(vaddr L, int idx)                         /* 0xa1290 */
{
    (void)idx;
    float ok = 0.0f;
    if (args_types(L, "ssnn")) {
        Obj *a = named(L, 1, "PlayLinkedAnimation"), *b = named(L, 2, "PlayLinkedAnimation");
        const LinkedAnimRecord *r = a && b ? linked_record(a->enemy_id, b->enemy_id, a->enemy_id, 0) : NULL;
        if (!r || !linked_record(b->enemy_id, a->enemy_id, a->enemy_id, 0)) {
            plat_log(PLAT_LOG_WARN, "Invalid anim(s) for PlayLinkedAnim object!");
        } else {
            double h = player_heading_x87((double)a->pos.x - b->pos.x, (double)b->pos.y - a->pos.y);
            obj_set_rotation(a, a->rot.x, a->rot.y, (float)((double)RT_DEG2RAD * r->ideal_facing + h));
            if (a->brain) {
                brain_force_target(a->brain, b);
                WeightingSet *s = &a->brain->sets[a->brain->set_index];
                if (s->b0 != 4) {
                    TargetWeighting *w = &s->w[(int8_t)s->b0];
                    w->kind = 1; w->obj = b; w->valid = 1000.0f; w->invalid = 0.1f;
                    s->b0++;
                }
            }
            if (b->brain) brain_force_target(b->brain, a);
            ok = linked_start(a, b) ? 1.0f : 0.0f;
        }
    }
    lua_pushnumber(L, ok);
    return 1;
}

static int b_dismount_ladder(vaddr L, int idx)                               /* 0xadfc0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "DismountLadder");
    if (o) ladder_leave(o);
    return 0;
}

/* (climber, ladder): the climb stops (0xc26d0), thrown back from the ladder (message 0x33, 2),
 * off it, dead */
static int b_fall_off_ladder(vaddr L, int idx)                               /* 0xade70 */
{
    (void)idx;
    if (!args_types(L, "ss")) return 0;
    Obj *o = named(L, 1, "FallOffLadder"), *from = get_obj(arg_str(L, 2));
    if (!o) return 0;
    MotionManager *mm = o->motion;
    if (mm && mm->move) {
        if (mm->move->master != mm->master) mm->move = NULL;
        else if (!REQ_DEAD(mm->move) && (mm->move->b0 & 0x80)) mm->move->b1 |= 1;
    }
    const float two = 2.0f;
    int32_t bits;
    memcpy(&bits, &two, 4);
    msg_defer_simple(MSG_BUMP, o, from, bits);
    ladder_leave(o);
    obj_apply_damage(o, 10000, 6);
    return 0;
}

static int b_set_anim_orientation(vaddr L, int idx)                          /* 0xa9350 */
{
    (void)idx;
    if (!args_types(L, "snnn")) return 0;
    const double deg = RT_DEG2RAD;   /* 0x43b98c */
    float v[4] = { 0, 0, 0, 1.0f };
    for (int i = 0; i < 3; i++) v[i] = (float)((double)lua_tonumber(L, i + 2) * deg);
    Obj *o = named(L, 1, "SetAnimOrientation");
    if (o && o->anim_ctl) animobj_set_model_orientation(o, v);
    return 0;
}

void actor_bindings_install_anim(void)
{
    lua_lib[488] = b_torso_track_on;          /* SetTorsoTrackOn */
    lua_lib[249] = b_toggle_shimmer;          /* ToggleShimmer */
    lua_lib[489] = b_torso_track_off;         /* SetTorsoTrackOff */
    lua_lib[452] = b_set_object_alpha;        /* SetObjectAlpha */
    lua_lib[296] = b_breath;                  /* Breath */
    lua_lib[38] = b_set_motion_state;         /* SetMotionState */
    lua_lib[39] = b_clear_anim;               /* ClearAnim */
    lua_lib[403] = b_display_list;            /* SetBrainStateDisplayList */
    lua_lib[404] = b_display_list;            /* SetAnimStateDisplayList */
    lua_lib[152] = b_set_anim_machine;        /* SetAnimMachine */
    lua_lib[97] = b_detach_from_bone;         /* DetachFromBone */
    lua_lib[96] = b_attach_to_bone;           /* AttachToBone */
    lua_lib[333] = b_toggle_shadow;           /* ToggleShadow */
    lua_lib[319] = b_water_droplet;           /* WaterDroplet */
    lua_lib[134] = b_anim_get_velocity;        /* AnimGetVelocity */
    lua_lib[441] = b_set_instanced_characters_enabled;   /* SetInstancedCharactersEnabled */
    lua_lib[190] = b_set_anim_translation_multiplier;   /* SetAnimTranslationMultiplier */
    lua_lib[191] = b_play_pfx;                /* PlayPFX */
    lua_lib[192] = b_kill_pfx;                /* KillPFX */
    lua_lib[211] = b_get_ladder_end_point;   /* GetLadderEndPoint */
    lua_lib[337] = b_climb_ladder;   /* ClimbLadder */
    lua_lib[20] = b_play_animation;   /* PlayAnimation */
    lua_lib[280] = b_play_linked_animation;   /* PlayLinkedAnimation */
    lua_lib[339] = b_dismount_ladder;          /* DismountLadder */
    lua_lib[338] = b_fall_off_ladder;          /* FallOffLadder */
    lua_lib[277] = b_set_anim_orientation;     /* SetAnimOrientation */
}
