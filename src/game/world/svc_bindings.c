/* Script commands that file service requests, and the hero's experience commands.
 *
 * Replaces (Xbox): Jostle 0xa95a0 (binding 290), Wobble 0xa9700 (294), HeatHaze 0xb1f70 (218),
 * CreateTimerTrigger 0xa77d0 (356), RotTo 0xa8fc0 (9, with MotionManager::RotateTo 0xc2b60),
 * GiveExperience 0xa88e0 (465),
 * AddToMaxExperience 0xa8930 (466); with their helpers: the object's Jostle / Wobble 0xc5f70 /
 * 0xc5fa0 (MotionManager::Jostle / Wobble), the HeatHaze and countdown CreateRequests 0xc67d0 /
 * 0xc68a0, the matrix helpers 0x1fed0 (identity), 0x1ff40 (translate), 0x25800 (Euler rotate) and
 * D3DXMatrixMultiply 0xff246.
 *
 * - Jostle(master, ref, amount, trigger) / Wobble(master, ref, degrees, seconds, trigger): the
 *   push / tilt direction is (0, 1, 0) turned about Z by the heading of ref's parent, or of ref
 *   itself (Wobble: when ref is the master and has no parent, a random heading SfRandf x 2 pi).
 * - HeatHaze(name, a, b, c, d, e): a heat haze request on the object (its five values for the
 *   renderer). CreateTimerTrigger(master, target, seconds, once): a countdown that triggers the
 *   target every `seconds` (once: only the first time), starting paused.
 * - RotTo(name, x, y, z, seconds, easing, trigger): the object turns to the angles (degrees) in
 *   `seconds` (MotionManager::RotateTo 0xc2b60 through the EventManager 0xc5ef0).
 * - GiveExperience(n): the hero's experience + n. AddToMaxExperience(n): the hero's mission most
 *   experience + n (an int).
 * The Xbox reads through NULL for unknown names in Jostle / Wobble; the port does nothing.
 */
#include "service.h"
#include "collision.h"
#include "gamedata.h"
#include "machine.h"
#include "script/lua.h"
#include "../fx/pfx.h"

#include <math.h>
#include <string.h>

typedef double D;

#define TWO_PI_F  6.28318548f   /* the run-time 2 pi (Xbox 0x43b984, set by 0x108840) */
#define DEG2RAD_F 0.0174532942f /* the run-time pi / 180 (Xbox 0x43b98c = 0x3c8efa36: pi x (1 / 180) in floats) */

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

/* 0x25800 for (0, 0, az): the rotation built as the Xbox does it (x87 products, kept
 * unrounded until stored as floats; sin / cos of the float angles) */
static void euler_matrix(float R[4][4], float ax, float ay, float az)
{
    float sax = (float)sin((D)ax), cax = (float)cos((D)ax);
    float say = (float)sin((D)ay), cay = (float)cos((D)ay);
    float saz = (float)sin((D)az), caz = (float)cos((D)az);
    memset(R, 0, sizeof(float) * 16);
    R[0][0] = (float)((D)caz * cay);
    R[0][1] = (float)((D)saz * cay);
    R[0][2] = -say;
    D cs = (D)caz * say, ss = (D)saz * say;
    R[1][0] = (float)((D)sax * cs - (D)saz * cax);
    R[1][1] = (float)((D)sax * ss + (D)caz * cax);
    R[1][2] = (float)((D)cay * sax);
    R[2][0] = (float)(cs * cax + (D)saz * sax);
    R[2][1] = (float)(ss * cax - (D)caz * sax);
    R[2][2] = (float)((D)cay * cax);
    R[3][3] = 1.0f;
}

/* the direction (0, 1, 0) turned by `heading`: T(0, 1, 0) x R(0, 0, heading), its translation
 * row by D3DXMatrixMultiply's SSE lanes ((a.x B0 + a.y B1) + a.z B2) + a.w B3, normalized */
static void heading_dir(float out[4], float heading)
{
    float R[4][4];
    euler_matrix(R, 0.0f, 0.0f, heading);
    static const float a[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
    for (int k = 0; k < 4; k++) {
        volatile float p0 = a[0] * R[0][k], p1 = a[1] * R[1][k], p2 = a[2] * R[2][k], p3 = a[3] * R[3][k];
        volatile float s = p0 + p1;
        s = s + p2;
        out[k] = s + p3;
    }
    out[3] = 1.0f;
    coll_normalize_xbox(out);
}

static float heading_of(const Obj *o)
{
    return o->parent ? o->parent->rot.z : o->rot.z;
}

static int b_jostle(vaddr L, int idx)                                        /* 0xa95a0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4)) return 0;
    const char *n1 = arg_str(L, 1), *n2 = arg_str(L, 2);
    float amount = lua_tonumber(L, 3);
    int trigger = lua_f2i(lua_tonumber(L, 4));
    Obj *m = get_obj(n1), *ref = get_obj(n2);
    if (!m || !ref || !m->motion) return 0;   /* (the Xbox reads through NULL) */
    float dir[4];
    heading_dir(dir, heading_of(ref));
    motion_jostle(m->motion, dir, amount, trigger);
    return 0;
}

static int b_wobble(vaddr L, int idx)                                        /* 0xa9700 */
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4) || !script_verify_arg_type(L, LUA_TNUMBER, 5)) return 0;
    const char *n1 = arg_str(L, 1), *n2 = arg_str(L, 2);
    float degrees = lua_tonumber(L, 3), seconds = lua_tonumber(L, 4);
    int trigger = lua_f2i(lua_tonumber(L, 5));
    Obj *m = get_obj(n1), *ref = get_obj(n2);
    if (!ref) return 0;
    float h;
    if (ref->parent) h = ref->parent->rot.z;
    else if (ref == m) h = (float)(pfx_rand() * (D)TWO_PI_F);
    else h = ref->rot.z;
    if (!m || !m->motion) return 0;
    float dir[4];
    heading_dir(dir, h);
    motion_wobble(m->motion, dir, degrees, seconds, trigger);
    return 0;
}

static int b_heat_haze(vaddr L, int idx)                                     /* 0xb1f70 */
{
    (void)idx;
    if (!script_verify_num_args(L, 6) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 6; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    uint32_t v[5];
    for (int i = 0; i < 5; i++) {
        float f = lua_tonumber(L, 2 + i);
        memcpy(&v[i], &f, 4);
    }
    heat_haze_create(o, v);
    return 0;
}

static int b_create_timer_trigger(vaddr L, int idx)                          /* 0xa77d0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4)) return 0;
    const char *n1 = arg_str(L, 1), *n2 = arg_str(L, 2);
    float seconds = lua_tonumber(L, 3), once = lua_tonumber(L, 4);
    countdown_create(get_obj(n1), get_obj(n2), seconds, once != 0.0f);
    return 0;
}

/* MotionManager::RotateTo (Xbox 0xc2b60): the master's heading request ends (when it is the
 * master's own) and a RotateToInTime request with die condition 4 takes its place */
static Request *motion_rotate_to(MotionManager *mm, const float target[4], float seconds, int easing,
                                 int trigger)
{
    if (mm->heading) {
        if (mm->heading->master == mm->master) mm->heading->b0 = (uint8_t)(mm->heading->b0 | 0x40);
        mm->heading = NULL;
    }
    return mm->heading = rotate_to_create(target, mm->master, seconds, easing, 4, trigger);
}

static int b_rot_to(vaddr L, int idx)                                        /* 0xa8fc0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 7) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 7; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    const char *name = arg_str(L, 1);
    float rx = lua_tonumber(L, 2), ry = lua_tonumber(L, 3), rz = lua_tonumber(L, 4);
    float seconds = lua_tonumber(L, 5);
    int easing = lua_f2i(lua_tonumber(L, 6)), trigger = lua_f2i(lua_tonumber(L, 7));
    Obj *o = get_obj(name);
    if (!o || !o->motion) return 0;   /* (the Xbox reads through NULL) */
    float target[4] = { (float)((D)DEG2RAD_F * rx), (float)((D)DEG2RAD_F * ry), (float)((D)DEG2RAD_F * rz), 1.0f };
    motion_rotate_to(o->motion, target, seconds, easing, trigger);   /* (EventManager 0xc5ef0) */
    return 0;
}

static int b_give_experience(vaddr L, int idx)                               /* 0xa88e0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    gcfg_inc_experience(gcfg_hero(), lua_tonumber(L, 1));
    return 0;
}

static int b_add_to_max_experience(vaddr L, int idx)                         /* 0xa8930 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    stats_increment_max_experience(gcfg_stats(gcfg_hero()), lua_f2i(lua_tonumber(L, 1)));
    return 0;
}

void svc_bindings_install(void)
{
    lua_lib[290] = b_jostle;                  /* Jostle */
    lua_lib[294] = b_wobble;                  /* Wobble */
    lua_lib[218] = b_heat_haze;               /* HeatHaze */
    lua_lib[356] = b_create_timer_trigger;    /* CreateTimerTrigger */
    lua_lib[9] = b_rot_to;                    /* RotTo */
    lua_lib[465] = b_give_experience;         /* GiveExperience */
    lua_lib[466] = b_add_to_max_experience;   /* AddToMaxExperience */
}
