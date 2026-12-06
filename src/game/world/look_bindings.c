/* Script commands that only change how the level looks: the weapon trails, the gradual burning, the
 * marks on the ground, the rain, the shiny floor. Argument checks as ClScriptVM's VerifyNumArgs /
 * VerifyArgType do them; a name no object has is skipped (the Xbox reads through NULL).
 *
 * Replaces (Xbox): SetRainSpawnRadiusFactor 0xb4290 [326], SetRainSpawnRateFactor 0xb42e0 [327],
 * SetRainDropVelocityFactor 0xb4340 [328], SetRainDropAlphaFactor 0xb4390 [329], ToggleShimmer 0xb2090 [249], WeaponTrailEnable
 * 0xb1d60 [379], LightGlowEffect 0xb2120 [251], EnableGradualBurn 0xa7fc0 [380], EndGradualBurn 0xaf4b0 [437], SetReflectionParams
 * 0xb24a0 [447], SetDecal 0xb2520 [476]. */
#include "look_bindings.h"
#include "actor.h"
#include "decals.h"
#include "machine.h"
#include "object.h"
#include "service.h"
#include "weather.h"
#include "../fx/trails.h"
#include "script/lua.h"

#include <string.h>

FloorReflection floor_reflection;
LookHaze look_haze[LOOK_LIST];
LookGlow look_glow[LOOK_LIST];
int look_hazes, look_glows;

void look_frame_start(void) { look_hazes = look_glows = 0; }

void look_add_haze(const float pos[3], const uint32_t v[5])
{
    if (look_hazes >= LOOK_LIST) return;
    LookHaze *h = &look_haze[look_hazes++];
    memcpy(h->pos, pos, sizeof h->pos);
    memcpy(h->v, v, sizeof h->v);
}

void look_add_glow(const void *light, const uint32_t v[5], uint8_t flag)
{
    if (look_glows >= LOOK_LIST) return;
    LookGlow *g = &look_glow[look_glows++];
    g->obj = light;
    memcpy(g->pos, v, sizeof g->pos);
    memcpy(&g->size, &v[4], 4);
    g->perspective = flag != 0;
}

static int one_number(vaddr L, float *v)
{
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    *v = lua_tonumber(L, 1);
    return 1;
}

static Obj *object(vaddr L, int i) { return get_obj((const char *)(vm_base + lua_tostring(L, i))); }

static int b_rain_radius(vaddr L, int idx) { (void)idx; float v; if (one_number(L, &v)) rain_scale_radius(v); return 0; }
static int b_rain_rate(vaddr L, int idx) { (void)idx; float v; if (one_number(L, &v)) rain_set_rate(v); return 0; }
static int b_rain_speed(vaddr L, int idx) { (void)idx; float v; if (one_number(L, &v)) rain_scale_speed(v); return 0; }
static int b_rain_alpha(vaddr L, int idx) { (void)idx; float v; if (one_number(L, &v)) rain_scale_alpha(v); return 0; }
static int b_trail_enable(vaddr L, int idx) { (void)idx; float v; if (one_number(L, &v)) weapon_trails_on = v != 0.0f; return 0; }

/* EnableGradualBurn(any object, the one that burns) */
static int b_enable_burn(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    Obj *o = object(L, 2);
    if (o && (o->flags114 & OBJ_IS_ACTOR)) actor_begin_gradual_burn(o);   /* (the Xbox does not ask: always a character) */
    return 0;
}

static int b_end_burn(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = object(L, 1);
    if (o && (o->flags114 & OBJ_IS_ACTOR)) actor_end_gradual_burn(o);
    return 0;
}

/* ToggleShimmer(object, on): +0x110 bit 18, the object is drawn only as a shine (Frodo with the Ring on) */
static int b_shimmer(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    Obj *o = object(L, 1);
    if (o) obj_set_shimmer(o, lua_tonumber(L, 2) != 0.0f);
    return 0;
}

/* SetReflectionParams(the floor's height, on) */
static int b_reflection(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    floor_reflection.height = lua_tonumber(L, 1);
    floor_reflection.on = lua_tonumber(L, 2) != 0.0f;
    return 0;
}

/* LightGlowEffect(object, x, y, z, size, perspective, which of its pictures): a request on the object. The Xbox
 * hands on the picture (+0x170 + 4 n); the port hands on the object, whose one picture the drawing knows */
static int b_light_glow(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 7) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 7; i++) if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = object(L, 1);
    if (!o) return 0;
    const float f[5] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f, lua_tonumber(L, 5) };
    uint32_t v[5];
    memcpy(v, f, sizeof v);
    light_glow_create(o, o, v, lua_tonumber(L, 6) != 0.0f);
    return 0;
}

/* SetDecal(object, picture, size, seconds as it is, seconds of fading) */
static int b_set_decal(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    for (int i = 2; i <= 5; i++) if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = object(L, 1);
    if (!o) return 0;
    const float at[3] = { o->pos.x, o->pos.y, o->pos.z };
    decal_add(lua_tonumber(L, 3), at, (int32_t)((double)lua_tonumber(L, 4) * 1000.0),
              (int32_t)((double)lua_tonumber(L, 5) * 1000.0), lua_f2i(lua_tonumber(L, 2)));
    return 0;
}

void look_level_start(void)
{
    floor_reflection.on = 0;
    floor_reflection.height = 0.0f;
    look_frame_start();
    weapon_trails_reset();
    decals_reset();
}

void look_bindings_install(void)
{
    lua_lib[249] = b_shimmer;           /* ToggleShimmer */
    lua_lib[251] = b_light_glow;        /* LightGlowEffect */
    lua_lib[326] = b_rain_radius;       /* SetRainSpawnRadiusFactor */
    lua_lib[327] = b_rain_rate;         /* SetRainSpawnRateFactor */
    lua_lib[328] = b_rain_speed;        /* SetRainDropVelocityFactor */
    lua_lib[329] = b_rain_alpha;        /* SetRainDropAlphaFactor */
    lua_lib[379] = b_trail_enable;      /* WeaponTrailEnable */
    lua_lib[380] = b_enable_burn;       /* EnableGradualBurn */
    lua_lib[437] = b_end_burn;          /* EndGradualBurn */
    lua_lib[447] = b_reflection;        /* SetReflectionParams */
    lua_lib[476] = b_set_decal;         /* SetDecal */
}
