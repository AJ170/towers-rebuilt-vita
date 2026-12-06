/* Script commands: the boss fights (Lurtz, the warg, the troll) and broken pieces (gibs).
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

/* Lurtz's blow at a statue (0x43b96c): the one he would hit, the fight's arena (0x43b94c..) */
static struct { float min[2], max[2], size[2], cells, z; } arena;


static int b_lurtz_targets_statue(vaddr L, int idx)                          /* 0xa29f0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !lua_tostring(L, 1) || !lua_tostring(L, 2)) return 0;
    Obj *a = get_obj(arg_str(L, 1)), *statue = get_obj(arg_str(L, 2));
    if (!a || !statue) return 0;
    int on = lua_f2i(lua_tonumber(L, 3));
    Brain *b = a->brain;
    if (!b || !(b->sets[b->set_index].q8 & 0x2000)) return 0;
    if (on == 0) {
        brain_ctrl_clear_input(&b->ctrl, 0x2e);
        encounter.lurtz_statue = NULL;
    } else {
        brain_ctrl_input(&b->ctrl, INP_BRAIN_PERSISTENT1);
        encounter.lurtz_statue = statue;
    }
    return 0;
}

static int b_prop_obb(vaddr L, int idx)                                      /* 0xa5ec0 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "PropOBBCollision");
    if (o && o->coll) o->coll->coll_type = 3;   /* CCollObj::setCollisionType 0xdd4f0: an oriented box */
    else if (o) plat_log(PLAT_LOG_WARN, "PropOBBCollision: '%s' has no collision part", o->name);
    return 0;
}

static int is_warg_actor(const Obj *o)                                       /* SfIsWarg 0x86be0 */
{
    return o && (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}

static int b_set_num_warg_cylinders(vaddr L, int idx)                        /* 0xaff90 */
{
    (void)idx;
    if (!args_snum_checked(L)) return 0;
    uint32_t n = (uint32_t)lua_f2i(lua_tonumber(L, 2));
    Obj *o = get_obj(arg_str(L, 1));
    if (!is_warg_actor(o)) return 0;
    if (!o->coll) { plat_log(PLAT_LOG_WARN, "SetNumWargCylinders: '%s' has no collision part", o->name); return 0; }
    o->coll->parts = (int32_t)(n > 3 ? 3 : n);
    return 0;
}

/* (warg, four names): the place of the one farthest from the warg (its own without any) */
static int b_get_warg_retreat_point(vaddr L, int idx)                        /* 0xaf6c0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    Vec3 best = { 0, 0, 0 };
    if (o) {
        float far = 0.0f;
        best = o->pos;
        for (int i = 2; i <= 5; i++) {
            vaddr n = lua_tostring(L, i);
            Obj *q = n ? get_obj((const char *)(vm_base + n)) : NULL;
            if (!q) continue;
            double dx = (double)q->pos.x - o->pos.x, dy = (double)q->pos.y - o->pos.y, dz = (double)q->pos.z - o->pos.z;
            double d = dx * dx + dy * dy + dz * dz;
            if ((double)far < d) { far = (float)d; best = q->pos; }
        }
    }
    lua_pushnumber(L, best.x);
    lua_pushnumber(L, best.y);
    lua_pushnumber(L, best.z);
    return 3;
}

/* the damaged model / texture a prop shows (-1: none yet) */
static int broken_stage(vaddr L, int tex)
{
    if (!args_s(L)) return 0;
    Obj *o = named(L, 1, "GetCurrentBroken...");
    lua_pushnumber(L, o && is_prop(o) ? (float)(tex ? ((Prop *)o)->tex_stage : ((Prop *)o)->mesh_stage) : 0.0f);
    return 1;
}
static int b_get_broken_mesh(vaddr L, int idx) { (void)idx; return broken_stage(L, 0); }       /* 0xaee00 */
static int b_get_broken_texture(vaddr L, int idx) { (void)idx; return broken_stage(L, 1); }    /* 0xaee60 */

/* empty on the Xbox (0xd3ba0, 0xe47d0): SpendDevastatingPoints, SetMusicTrack, ShakeCamera, PlayerSpinOneEighty */

/* ---- the bosses ---- */

static double heading_from(const float from[3], const float to[3])           /* 0x826d0 (x87, unrounded) */
{
    float dx = to[0] - from[0], dy = to[1] - from[1];
    return player_heading_x87(-dx, dy);
}

/* (troll, column, on): the chain troll (a brain of detector kind 0x1000) goes for a column 10 to
 * 18 away: anim input 7, put 18 from it and facing it at its next FaceZ (forced_position /
 * forced_facing); 1 when it does. 0: off again, turning at 3 */
static int b_set_troll_chain_targets_columns(vaddr L, int idx)               /* 0xa2b90 */
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !lua_tostring(L, 1) || !lua_tostring(L, 2)) return 0;
    Obj *o = get_obj(arg_str(L, 1)), *col = get_obj(arg_str(L, 2));
    if (!o || !col) return 0;
    int on = lua_f2i(lua_tonumber(L, 3));
    Brain *b = o->brain;
    if (!b || !(b->sets[b->set_index].q8 & 0x1000)) return 0;
    if (!on) {
        if (o->anim_state) anim_state_input(o->anim_state, INP_ANIM_PERSISTENT);
        encounter.troll_boss_column = NULL;
        o->turn_speed = 3.0f;
        lua_pushnumber(L, 0.0f);
        return 1;
    }
    float d[4] = { col->pos.x - o->pos.x, col->pos.y - o->pos.y, col->pos.z - o->pos.z, 0.0f };
    double dist = sqrt((double)d[0] * d[0] + (double)d[1] * d[1] + (double)d[2] * d[2]);
    if (dist < 10.0 || dist > 18.0) { lua_pushnumber(L, 0.0f); return 1; }
    if (o->anim_state) anim_state_input(o->anim_state, INP_ANIM_PERSISTENT);
    encounter.troll_boss_column = col;
    lua_pushnumber(L, 1.0f);
    float h = (float)player_heading_x87(-(double)d[0], (double)d[1]);
    coll_normalize_xbox(d);
    o->turn_speed = 500.0f;
    brain_force_target(b, col);
    brain_face_plus(b, col, 0.0f);
    forced_position[0] = col->pos.x - d[0] * 18.0f;
    forced_position[1] = col->pos.y - d[1] * 18.0f;
    forced_position[2] = col->pos.z - d[2] * 18.0f;
    forced_position[3] = 1.0f;
    forced_facing = h;
    anim_set_facing(o, h);
    lock_to_target(o, 2);   /* (0xc2910: only the player's) */
    return 1;
}

/* (Lurtz, statue, -, -, distance, -) -> 0xc when he faces it within 60 degrees (and it is the one
 * LurtzFaceStatue / LurtzDestroyStatue mean), else 4 (0: not Lurtz, kind 0x25); the point that far
 * before the statue; the angle to turn */
static int b_is_statue_going_to_be_hit(vaddr L, int idx)                     /* 0xb0cf0 */
{
    (void)idx;
    if (!args_types(L, "ssnnnn")) return 0;
    float dist = lua_tonumber(L, 5);
    Obj *o = named(L, 1, "IsStatueGoingToBeHit"), *s = named(L, 2, "IsStatueGoingToBeHit");
    if (!o || !s) return 0;
    const float a[3] = { o->pos.x, o->pos.y, o->pos.z }, b[3] = { s->pos.x, s->pos.y, s->pos.z };
    const float pi = 3.1415927410125732f;
    double h = heading_from(a, b);
    if ((double)pi < h) h -= (double)pi + pi;
    float diff = (float)(h - (double)o->rot.z);
    if (diff >= pi) diff = (float)((double)diff - ((double)pi + pi));
    else if (diff <= -pi) diff = (float)((double)pi + pi + (double)diff);
    int how = fabsf(diff) < 1.0470000505447388f ? 0xc : 4;
    if (o->enemy_id == 0x25) encounter.statue_hit = how == 0xc ? s : NULL;
    else how = 0;
    float d[4] = { b[0] - a[0], b[1] - a[1], b[2] - a[2], 0.0f };
    coll_normalize_xbox(d);
    lua_pushnumber(L, (float)how);
    for (int i = 0; i < 3; i++) lua_pushnumber(L, b[i] + -dist * d[i]);
    lua_pushnumber(L, diff);
    return 5;
}

static int b_lurtz_face_statue(vaddr L, int idx)                             /* 0xa87d0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !encounter.statue_hit) return 0;
    Obj *o = named(L, 1, "LurtzFaceStatue");
    Brain *b = brain_of(o, "LurtzFaceStatue");
    if (b) brain_face_plus(b, encounter.statue_hit, 0.0f);
    return 0;
}

static int b_lurtz_destroy_statue(vaddr L, int idx)                          /* 0xa87a0 */
{
    (void)L; (void)idx;
    Obj *s = encounter.statue_hit;
    if (s) obj_apply_damage(s, 5000, 0);
    encounter.statue_hit = NULL;
    return 0;
}

/* (-, four corner objects): the arena's box, the first corner's height, 5 cells */
static int b_init_boss_fight_arena(vaddr L, int idx)                         /* 0xae830 */
{
    (void)idx;
    if (!args_types(L, "sssss")) return 0;
    float lo[2] = { FLT_MAX, FLT_MAX }, hi[2] = { -FLT_MAX, -FLT_MAX }, z = 0.0f;
    for (int i = 0; i < 4; i++) {
        Obj *o = named(L, i + 2, "InitBossFightArena");
        if (!o) return 0;
        if (i == 0) z = o->pos.z;
        if (o->pos.x < lo[0]) lo[0] = o->pos.x;
        if (o->pos.y < lo[1]) lo[1] = o->pos.y;
        if (hi[0] < o->pos.x) hi[0] = o->pos.x;
        if (hi[1] < o->pos.y) hi[1] = o->pos.y;
    }
    memcpy(arena.min, lo, sizeof lo);
    memcpy(arena.max, hi, sizeof hi);
    arena.size[0] = hi[0] - lo[0];
    arena.size[1] = hi[1] - lo[1];
    arena.cells = 5.0f;
    arena.z = z;
    return 0;
}

/* 0x826d0's heading turned into a plain angle: the way from `to` to `from`, 0 = along x */
static float plain_angle(const float from[3], const float to[3])
{
    const float pi = 3.1415927410125732f, half = pi * 0.5f;
    double h = heading_from(from, to);
    if (h < (double)half) h += (double)pi + pi;
    return (float)(h - (double)half);
}

/* (boss, his place, the player's place, at him): where the boss goes next: straight away from the
 * player (or a fifth of the arena towards him), but near the arena's edge round its middle, an
 * eighth of a turn away from the player. Hands back x twice, y, z (3 is pushed under them and not
 * counted); the heights add up (the Xbox adds all four numbers) */
static int b_get_next_boss_position(vaddr L, int idx)                        /* 0xb08a0 */
{
    (void)idx;
    if (!args_types(L, "snnnnnnn")) return 0;
    float a[3], b[3];
    for (int i = 0; i < 3; i++) { a[i] = lua_tonumber(L, i + 2); b[i] = lua_tonumber(L, i + 5); }
    int at_him = lua_tonumber(L, 8) != 0.0f;
    const float pi = 3.1415927410125732f;
    float c[3] = { arena.size[0] * 0.5f + arena.min[0], arena.size[1] * 0.5f + arena.min[1], arena.z };
    float a_from_b = plain_angle(a, b), b_round = plain_angle(b, c), a_round = plain_angle(a, c);
    float mx = (float)(arena.size[0] * (1.0 / arena.cells)), my = (float)((1.0 / arena.cells) * arena.size[1]);
    double step = (double)pi * 0.25;
    double dx = (double)a[0] - c[0], dy = (double)a[1] - c[1];
    float r = (float)sqrt(dx * dx + dy * dy);
    double t = a_round, u = b_round, full = (double)pi + pi;
    if ((double)pi < fabs(t - u)) {
        t += pi; if (full < t) t -= full;
        u += pi; if (full < u) u -= full;
    }
    if (t - u < 0.0) step = -step;
    double half, lim;
    if (arena.size[0] < arena.size[1]) { half = (double)arena.size[0] * 0.5; lim = half - ((double)mx + mx); }
    else { half = (double)arena.size[1] * 0.5; lim = half - my; }
    const float *base;
    double ang, len;
    if ((double)r < lim || at_him) {
        base = a;
        ang = a_from_b;
        if (at_him) { ang = (float)((double)pi + ang); if (full < ang) ang = (float)(ang - full); len = 0.0; }
        else {
            double ex = (double)a[0] - b[0], ey = (double)a[1] - b[1];
            len = sqrt(ex * ex + ey * ey);
        }
        len += mx;
    } else {
        base = c;
        ang = step + a_round;
        len = (double)r < half ? r : half;
    }
    lua_pushnumber(L, 3.0f);
    float x = (float)(cos(ang) * len) + base[0];
    lua_pushnumber(L, x);
    lua_pushnumber(L, x);
    lua_pushnumber(L, (float)(sin(ang) * len) + base[1]);
    lua_pushnumber(L, arena.z + base[2]);
    return 4;
}

/* ---- ClGibsManager (0x8d670, 0x8d600, 0x8d6c0): broken pieces kept aside, at most 8 about ---- */
static Obj *gibs_waiting[32], *gibs_out[8];
static int gibs_nwaiting, gibs_nout;

void gibs_reset(void) { gibs_nwaiting = gibs_nout = 0; }                     /* 0x8d5d0 */

static void gibs_update(float ms)                                            /* 0x8d6c0 */
{
    (void)ms;
    for (int i = 0; i < gibs_nout;) {
        Prop *p = (Prop *)gibs_out[i];
        if (!(p->fade_length < p->fade_time)) { i++; continue; }
        Obj *o = gibs_out[i];
        prop_set_damage_state(p, 0, 0);
        obj_set_active(o, 0);
        memmove(&gibs_out[i], &gibs_out[i + 1], (size_t)(gibs_nout - i - 1) * sizeof *gibs_out);
        gibs_nout--;
        if (gibs_nwaiting < 32) gibs_waiting[gibs_nwaiting++] = o;
    }
}

static int b_add_to_gibs_pool(vaddr L, int idx)                              /* 0xa8820 */
{
    (void)idx;
    if (!args_s(L)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !is_prop(o) || gibs_nwaiting >= 32) return 0;
    set_targetable_mask(o, 0, 0, 0, 0);
    obj_set_active(o, 0);
    gibs_waiting[gibs_nwaiting++] = o;
    return 0;
}

static int b_generate_gibs(vaddr L, int idx)                                 /* 0xafc80 */
{
    (void)idx;
    if (!args_types(L, "nnn") || gibs_nout >= 8 || !gibs_nwaiting) return 0;
    Obj *o = gibs_waiting[0];
    memmove(gibs_waiting, gibs_waiting + 1, (size_t)--gibs_nwaiting * sizeof *gibs_waiting);
    gibs_out[gibs_nout++] = o;
    obj_set_position(o, lua_tonumber(L, 1), lua_tonumber(L, 2), lua_tonumber(L, 3));
    obj_set_active(o, 1);
    prop_set_damage_state((Prop *)o, 1, 6);
    return 0;
}

void actor_bindings_install_bosses(void)
{
    lua_lib[477] = b_set_num_warg_cylinders;  /* SetNumWargCylinders */
    lua_lib[453] = b_lurtz_targets_statue;    /* LurtzTargetsStatue */
    lua_lib[230] = b_prop_obb;                /* PropOBBCollision */
    lua_lib[445] = b_get_warg_retreat_point;   /* GetWargRetreatPoint */
    lua_lib[442] = b_set_troll_chain_targets_columns;/* SetTrollChainTargetsColumns */
    lua_lib[457] = b_is_statue_going_to_be_hit;/* IsStatueGoingToBeHit */
    lua_lib[494] = b_lurtz_face_statue;        /* LurtzFaceStatue */
    lua_lib[461] = b_lurtz_destroy_statue;     /* LurtzDestroyStatue */
    lua_lib[399] = b_init_boss_fight_arena;    /* InitBossFightArena */
    lua_lib[400] = b_get_next_boss_position;   /* GetNextBossPosition */
    lua_lib[458] = b_add_to_gibs_pool;         /* AddToGibsPool */
    lua_lib[459] = b_generate_gibs;            /* GenerateGibs */
    lua_lib[420] = b_get_broken_mesh;         /* GetCurrentBrokenMesh */
    lua_lib[421] = b_get_broken_texture;      /* GetCurrentBrokenTexture */
    world_hooks.gibs_update = gibs_update;
}
