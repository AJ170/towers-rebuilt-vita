/* The props' script commands (ClProp, prop.c).
 *
 * Replaces (PS2 / Xbox; [command index]): wSetDamageState 0x1e4f60 / 0xab290 [62],
 * wSetPropUsesLocalDamage 0x1d8d40 / 0xafae0 [450], wGetPropBrokenState 0x1d93b0 / 0xaf650
 * [444], wSetPropBreaksOnDevastating 0x1dc680 / 0xa8180 [383], wSetWhoCanHitProp 0x1dc730 /
 * 0xa8020 [382], wFallingTreeHit 0x1dfd10 / 0xacdd0 [242].
 *
 * - SetDamageState(state, anim) works on the script's current object, SetDamageState(name,
 *   state, anim) on a named prop; states other than 0 and 1 do nothing.
 * - GetPropBrokenState returns the prop's +0x5f2 stage, which the game only ever sets to 0.
 * - SetPropBreaksOnDevastating / SetWhoCanHitProp do not check what they get: the Xbox writes
 *   the prop's fields into any object (or through NULL). The port only changes props and logs
 *   the rest.
 * - FallingTreeHit(tree, hitter, angle, tolerance): the tree's fall direction (its local
 *   (-sin a, cos a, 0) turned by its rotation) against the way to the hitter (a held weapon or
 *   arrow counts as its carrier), both flat; within tolerance / 2 degrees the tree breaks
 *   (SetDamageState(1, animation 6)), otherwise it shakes (0.125 for 0.25 s). The PS2 does its
 *   own sine polynomials; the port follows the Xbox's x87 and D3DX arithmetic.
 */
#include "prop.h"
#include "collision.h"
#include "machine.h"
#include "service.h"
#include "../fx/pfx.h"
#include "script/lua.h"
#include "platform.h"

#include <math.h>
#include <string.h>

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

/* the named object if it is a prop (the ClGameObj +0x124 bit 5 check the commands make) */
static Prop *named_prop(vaddr L, int i)
{
    Obj *o = get_obj(arg_str(L, i));
    return o && (o->flags114 & OBJ_IS_PROP) ? prop_of(o) : NULL;
}

static void set_state(Prop *p, int state, int anim)
{
    if (!p) return;
    if (state == 0) prop_set_damage_state(p, 0, anim);
    else if (state == 1) prop_set_damage_state(p, 1, anim);
}

static int b_set_damage_state(vaddr L, int idx)                              /* 0xab290 */
{
    (void)idx;
    if (lua_gettop(L) == 2) {
        if (!script_verify_arg_type(L, LUA_TNUMBER, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
        Obj *o = script_current_obj;
        int state = lua_f2i(lua_tonumber(L, 1)), anim = lua_f2i(lua_tonumber(L, 2));
        set_state(prop_of(o), state, anim);
        return 0;
    }
    if (lua_gettop(L) != 3 || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3))
        return 0;
    Prop *p = named_prop(L, 1);
    if (!p) return 0;
    int state = lua_f2i(lua_tonumber(L, 2)), anim = lua_f2i(lua_tonumber(L, 3));
    set_state(p, state, anim);
    return 0;
}

static int b_set_prop_uses_local_damage(vaddr L, int idx)                    /* 0xafae0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2))
        return 0;
    Prop *p = named_prop(L, 1);
    int on = lua_f2i(lua_tonumber(L, 2));
    if (p) prop_set_local_damage(p, on != 0);
    return 0;
}

static int b_get_prop_broken_state(vaddr L, int idx)                         /* 0xaf650 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o) { plat_log(PLAT_LOG_WARN, "GetPropBrokenState: no object (the original reads through NULL)"); return 0; }
    if (!(o->flags114 & OBJ_IS_PROP) || !is_prop(o)) return 0;
    lua_pushnumber(L, (float)((Prop *)o)->pending_stage);
    return 1;
}

static int b_set_prop_breaks_on_devastating(vaddr L, int idx)                /* 0xa8180 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2))
        return 0;
    const char *name = arg_str(L, 1);
    float on = lua_tonumber(L, 2);
    Prop *p = prop_of(get_obj(name));
    if (p) prop_set_devastating_breaks(p, on != 0.0f);
    else plat_log(PLAT_LOG_WARN, "SetPropBreaksOnDevastating: '%s' is not a prop (the original writes into it)", name);
    return 0;
}

static int b_set_who_can_hit_prop(vaddr L, int idx)                          /* 0xa8020 */
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1))
        return 0;
    for (int i = 2; i <= 5; i++) if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    const char *name = arg_str(L, 1);
    float pl = lua_tonumber(L, 2), fe = lua_tonumber(L, 3), en = lua_tonumber(L, 4), np = lua_tonumber(L, 5);
    Prop *p = prop_of(get_obj(name));
    if (p) prop_set_who_can_hit(p, pl != 0.0f, fe != 0.0f, en != 0.0f, np != 0.0f);
    else plat_log(PLAT_LOG_WARN, "SetWhoCanHitProp: '%s' is not a prop (the original writes into it)", name);
    return 0;
}

typedef double D;

#define DEG2RAD_F 0.0174532942f   /* the run-time pi / 180 (0x43b98c) */
#define RAD2DEG_F 57.2957764f     /* the run-time 180 / pi (0x43b97c: 180 / pi in floats) */

/* the identity turned by (x, y, z) in that order (ClMatrix 0x24030 / 0x2b590 / 0x2b680: FSINCOS
 * rounded to floats, each product through D3DXMatrixMultiply) */
static void turn_xyz(float m[4][4], float x, float y, float z)
{
    const float a[3] = { x, y, z };
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) m[i][k] = i == k ? 1.0f : 0.0f;
    for (int axis = 0; axis < 3; axis++) {
        float sn = (float)sin((D)a[axis]), cs = (float)cos((D)a[axis]);
        float r[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
        if (axis == 0) { r[1][1] = cs; r[1][2] = sn; r[2][1] = -sn; r[2][2] = cs; }
        else if (axis == 1) { r[0][0] = cs; r[0][2] = -sn; r[2][0] = sn; r[2][2] = cs; }
        else { r[0][0] = cs; r[0][1] = sn; r[1][0] = -sn; r[1][1] = cs; }
        float o[4][4];
        pfx_mat_mul((const float (*)[4])m, (const float (*)[4])r, o);
        memcpy(m, o, sizeof o);
    }
}

static int b_falling_tree_hit(vaddr L, int idx)                              /* 0xacdd0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4))
        return 0;
    const char *tn = arg_str(L, 1), *hn = arg_str(L, 2);
    float angle = lua_tonumber(L, 3), tolerance = lua_tonumber(L, 4);
    Prop *p = prop_of(get_obj(tn));
    Obj *h = get_obj(hn);
    if (!p || !h) {
        plat_log(PLAT_LOG_WARN, "FallingTreeHit: '%s' / '%s' missing or not a prop (the original reads through it)", tn, hn);
        return 0;
    }
    Obj *t = &p->obj;
    if (prop_damage_state(p) == 1) return 0;
    if ((h->flags114 & OBJ_IS_PROP || h->flags114 & OBJ_IS_PROJECTILE) && h->parent && (h->parent->flags114 & OBJ_IS_ACTOR)) h = h->parent;
    D a = (D)DEG2RAD_F * angle;
    float dir[4] = { -(float)sin(a), (float)cos(a), 0.0f, 1.0f };
    float v[4] = { (float)((D)h->pos.x - t->pos.x), (float)((D)h->pos.y - t->pos.y), 0.0f, 0.0f };   /* (0x1bc10; z then 0) */
    float m[4][4];
    turn_xyz(m, t->rot.x, t->rot.y, t->rot.z);
    float w[4];   /* transformCoord (0x2f710): (x, y, z, 1) x m */
    for (int c = 0; c < 4; c++) {
        volatile float s0 = dir[0] * m[0][c], s1 = dir[1] * m[1][c];
        volatile float s01 = s0 + s1, s2 = dir[2] * m[2][c];
        volatile float s012 = s01 + s2;
        w[c] = s012 + m[3][c];
    }
    float f[4] = { w[0], w[1], 0.0f, w[3] };
    coll_normalize_xbox(f);
    coll_normalize_xbox(v);
    D d = (D)f[0] * v[0] + (D)f[1] * v[1] + (D)f[2] * v[2];   /* (0x1d800, in the x87) */
    D deg = atan2(sqrt((1.0 + d) * (1.0 - d)), d) * RAD2DEG_F;   /* the C library's acos (0xff834) */
    if (deg <= (D)tolerance * 0.5) prop_set_damage_state(p, 1, 6);
    else if (t->motion) motion_shake(t->motion, 0.125f, 0.25f, 0);   /* EventShake (0xc5f40) */
    return 0;
}

void prop_bindings_install(void)
{
    lua_lib[242] = b_falling_tree_hit;                   /* FallingTreeHit */
    lua_lib[62] = b_set_damage_state;                    /* SetDamageState */
    lua_lib[450] = b_set_prop_uses_local_damage;         /* SetPropUsesLocalDamage */
    lua_lib[444] = b_get_prop_broken_state;              /* GetPropBrokenState */
    lua_lib[383] = b_set_prop_breaks_on_devastating;     /* SetPropBreaksOnDevastating */
    lua_lib[382] = b_set_who_can_hit_prop;               /* SetWhoCanHitProp */
}
