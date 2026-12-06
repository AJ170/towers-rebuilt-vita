/* Script bindings that act on engine objects through EventManager / MessageManager / the
 * services (the first batch: the ones that need no actor classes).
 *
 * Replaces (PS2): wTrigger 0x1e5110, wGetPosition 0x1e57b0, wEventActivate 0x1ec650,
 * wEventDeactivate 0x1ec5c0, wEventWait 0x1e6660, wEventMissionTimeWait 0x1e65c0,
 * wGetScriptGlobal 0x1e3d50, wEventBump 0x1eb570, wEventLockHeading 0x1e7890,
 * wEventUnlockHeading 0x1e7820, wEnable/DisableZLockHeading 0x1e9d80 / 0x1e9d70 (empty),
 * and the EventManager functions they call (0x140bc0-0x141f50).
 *
 * Quirks kept: Trigger and Bump pass a NULL object on (the message goes nowhere);
 * GetGlobal returns 1 result even when its argument check fails (then the argument itself);
 * Activate / Deactivate take any number of names and skip the bad ones; Wait and
 * MissionTimeWait act on the CURRENT script object, not a named one. Deviation: the
 * original GetPosition reads through a NULL object for an unknown name - the port pushes
 * 0, 0, 0 and logs it.
 */
#include "object.h"
#include "service.h"
#include "machine.h"   /* script_verify_* */
#include "sectors.h"
#include "pickup.h"    /* item_bindings_install */
#include "prop.h"      /* prop_bindings_install */
#include "spawner.h"   /* spawner_bindings_install */
#include "hud/hud.h"   /* hud_bindings_install */
#include "player/player.h"   /* player_bindings_install */
#include "levelobjs.h"  /* level_objects_bindings_install */

#include <math.h>
#include <string.h>

#include "platform.h"
#include "script/lua.h"

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

int (*trigger_stopped)(const char *name);

static int b_trigger(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        const char *name = arg_str(L, 1);
        float n = lua_tonumber(L, 2);
        if (trigger_stopped && trigger_stopped(name)) return 0;     /* (the port's: survival.h) */
        msg_trigger(get_obj(name), lua_f2i(n));
    }
    return 0;
}

static int b_get_position(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    const char *name = arg_str(L, 1);
    Obj *o = get_obj(name);
    if (!o) {
        plat_log(PLAT_LOG_WARN, "ObjGetPosition: no object '%s'", name);
        lua_pushnumber(L, 0.0f);
        lua_pushnumber(L, 0.0f);
        lua_pushnumber(L, 0.0f);
        return 3;
    }
    lua_pushnumber(L, o->pos.x);
    lua_pushnumber(L, o->pos.y);
    lua_pushnumber(L, o->pos.z);
    return 3;
}

static int set_active_all(vaddr L, int on)
{
    for (int i = 1; i <= lua_gettop(L); i++) {
        if (!script_verify_arg_type(L, LUA_TSTRING, i)) continue;
        Obj *o = get_obj(arg_str(L, i));
        if (o) obj_set_active(o, on);
    }
    return 0;
}

static int b_activate(vaddr L, int idx) { (void)idx; return set_active_all(L, 1); }
static int b_deactivate(vaddr L, int idx) { (void)idx; return set_active_all(L, 0); }

static int wait_common(vaddr L, int timer_type)
{
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        float seconds = lua_tonumber(L, 1);
        float n = lua_tonumber(L, 2);
        timer_create(script_current_obj, lua_f2i(n), seconds, timer_type);
    }
    return 0;
}

static int b_wait(vaddr L, int idx) { (void)idx; return wait_common(L, 1); }
static int b_mission_time_wait(vaddr L, int idx) { (void)idx; return wait_common(L, 0); }

static int b_get_global(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1))
        lua_getglobalfast(L, arg_str(L, 1));
    return 1;
}

static int b_bump(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 3) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TSTRING, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3)) {
        Obj *target = get_obj(arg_str(L, 1));
        Obj *sender = get_obj(arg_str(L, 2));
        float amount = lua_tonumber(L, 3);
        Msg *m = msg_alloc();
        if (!m) return 0;
        m->type = MSG_BUMP;
        m->target = target;
        m->sender = sender;
        memcpy(&m->i0c, &amount, 4);   /* DeferMessage(type, target, sender, float): +0x0c */
        msg_defer(m);
    }
    return 0;
}

static int heading_common(vaddr L, int lock)
{
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1)) {
        Obj *o = get_obj(arg_str(L, 1));
        MotionManager *mm = o ? o->motion : NULL;
        if (lock) motion_lock_heading(mm);
        else motion_unlock_heading(mm);
    }
    return 0;
}

static int b_lock_heading(vaddr L, int idx) { (void)idx; return heading_common(L, 1); }
static int b_unlock_heading(vaddr L, int idx) { (void)idx; return heading_common(L, 0); }
static int b_nothing(vaddr L, int idx) { (void)L; (void)idx; return 0; }

/* ---- batch 2: rotation / heading queries, Random, render offset and flags -------------------
 * Replaces (PS2): wGetRotation 0x1ebbc0, wGetHeadingObj2Obj 0x1e53d0, wEventRandom 0x1e6490,
 * wSetRenderOffset 0x1ecb70, wSetAlpha 0x1ed580, wSetRenderable 0x1eca30,
 * wFlipInvisBit 0x1e7c40 (bound as SetInvisible). Quirks kept: GetRotation returns nothing
 * for an unknown name; GetHeadingObj2Obj, SetRenderOffset, SetAlpha, SetRenderable and
 * SetInvisible do not check the name (the port logs it and does nothing); SetAlpha only
 * forwards when flags +0x114 has bit 8 or bit 5. */

#define RAD2DEG 57.295776f

static Obj *named(vaddr L, int i, const char *who)
{
    const char *name = arg_str(L, i);
    Obj *o = get_obj(name);
    if (!o) plat_log(PLAT_LOG_WARN, "%s: no object '%s' (the original reads through NULL)", who, name);
    return o;
}

static int b_get_rotation(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o) return 0;
    float y = o->rot.y, z = o->rot.z;
    lua_pushnumber(L, o->rot.x * RAD2DEG);
    lua_pushnumber(L, y * RAD2DEG);
    lua_pushnumber(L, z * RAD2DEG);
    return 3;
}

static int b_get_heading_obj2obj(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    Obj *from = named(L, 1, "GetHeadingObj2Obj"), *to = named(L, 2, "GetHeadingObj2Obj");
    float h = from && to ? octant_heading(to->pos.x - from->pos.x, to->pos.y - from->pos.y) : 0.0f;
    lua_pushnumber(L, h * RAD2DEG);
    return 1;
}

static int b_random(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    float hi = lua_tonumber(L, 1), lo = lua_tonumber(L, 2);
    /* lo + (hi - lo) * SfRandf, rounded half up through an int */
    lua_pushnumber(L, (float)lua_f2i(lo + (hi - lo) * sf_randf() + 0.5f));
    return 1;
}

static int b_set_render_offset(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 7) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 7; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = named(L, 1, "SetRenderOffset");
    float x = lua_tonumber(L, 2), y = lua_tonumber(L, 3), z = lua_tonumber(L, 4);
    float ax = lua_tonumber(L, 5) * 0.017453292f, ay = lua_tonumber(L, 6) * 0.017453292f,
          az = lua_tonumber(L, 7) * 0.017453292f;
    if (!o) return 0;
    /* the same Euler rotation as the object matrix (transform.c), then the offset as row 3 */
    float sx = sinf(ax), cx = cosf(ax), sy = sinf(ay), cy = cosf(ay), sz = sinf(az), cz = cosf(az);
    float (*m)[4] = o->offset_matrix;
    m[0][0] = cy * cz;                m[0][1] = cy * sz;                m[0][2] = -sy;     m[0][3] = 0;
    m[1][0] = sy * cz * sx - cx * sz; m[1][1] = cx * cz + sz * sx * sy; m[1][2] = cy * sx; m[1][3] = 0;
    m[2][0] = sx * sz + sy * cx * cz; m[2][1] = sz * cx * sy - cz * sx; m[2][2] = cx * cy; m[2][3] = 0;
    m[3][0] = x;                      m[3][1] = y;                      m[3][2] = z;       m[3][3] = 1;
    return 0;
}

static int b_set_alpha(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        float a = lua_tonumber(L, 2);
        Obj *o = named(L, 1, "SetAlpha");
        if (o && (o->flags114 & (OBJ_IS_PROP | OBJ_IS_ANIM))) obj_set_alpha(o, a);
    }
    return 0;
}

static int b_set_renderable(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        float on = lua_tonumber(L, 2);
        Obj *o = named(L, 1, "SetRenderable");
        if (o) obj_set_renderable(o, on != 0.0f);
    }
    return 0;
}

static int b_set_invisible(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        float on = lua_tonumber(L, 2);
        Obj *o = named(L, 1, "SetInvisible");
        if (o) o->flags100 = (uint8_t)((o->flags100 & 0xFD) | (on != 0.0f ? 2 : 0));
    }
    return 0;
}

/* wAlphaFade 0x1ed660: AlphaFade(name, start, rate, seconds, trigger) */
static int b_alpha_fade(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 5; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    float start = lua_tonumber(L, 2), rate = lua_tonumber(L, 3), seconds = lua_tonumber(L, 4);
    float trig = lua_tonumber(L, 5);
    alpha_fade_create(get_obj(arg_str(L, 1)), start, rate, seconds, lua_f2i(trig));
    return 0;
}

void event_bindings_install(void)
{
    item_bindings_install();             /* pickups and blasts (item_bindings.c) */
    svc_bindings_install();              /* service-filing and experience commands (svc_bindings.c) */
    actor_bindings_install();            /* actor / object fields and switches (actor_bindings.c) */
    weapon_services_bindings_install();   /* RegisterContainerService (weapon_services.c) */
    prop_bindings_install();             /* the props' damage states and who may hit them (prop_bindings.c) */
    spawner_bindings_install();          /* spawner pools (spawner_bindings.c) */
    hud_bindings_install();              /* the HUD (hud/hud_bindings.c) */
    player_bindings_install();           /* the hero's stats, checkpoint, mission end (player_bindings.c) */
    world_bindings_install();            /* ShowSector (sectors.c) */
    level_objects_bindings_install();    /* SetupLookAt, ToggleSoundPath (levelobjs.c) */
    lua_lib[172] = b_alpha_fade;         /* AlphaFade */
    lua_lib[208] = b_get_rotation;       /* GetRotation */
    lua_lib[136] = b_get_heading_obj2obj; /* GetHeadingObj2Obj */
    lua_lib[54] = b_random;              /* Random */
    lua_lib[376] = b_set_render_offset;  /* SetRenderOffset */
    lua_lib[176] = b_set_alpha;          /* SetAlpha */
    lua_lib[405] = b_set_renderable;     /* SetRenderable */
    lua_lib[438] = b_set_invisible;      /* SetInvisible (wFlipInvisBit) */
    lua_lib[61] = b_trigger;             /* Trigger */
    lua_lib[132] = b_get_position;       /* ObjGetPosition */
    lua_lib[0] = b_activate;             /* Activate */
    lua_lib[1] = b_deactivate;           /* Deactivate */
    lua_lib[53] = b_wait;                /* Wait */
    lua_lib[282] = b_mission_time_wait;  /* MissionTimeWait */
    lua_lib[161] = b_get_global;         /* GetGlobal */
    lua_lib[13] = b_bump;                /* Bump */
    lua_lib[45] = b_lock_heading;        /* LockHeading */
    lua_lib[46] = b_unlock_heading;      /* UnlockHeading */
    lua_lib[197] = b_nothing;            /* EnableZLockHeading */
    lua_lib[198] = b_nothing;            /* DisableZLockHeading */
}
