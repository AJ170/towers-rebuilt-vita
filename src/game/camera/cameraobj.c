/* ClCameraObj: a level's camera object (record type 6), and the script commands that work on
 * cameras.
 *
 * Replaces (Xbox; PS2 names): CYoGameData::CreateCamera 0xf1470 (PS2 0x118540),
 * ClCameraObj::ClCameraObj 0x611e0 (0x1b6a20), setupCameraModule 0x60e90 (0x1b6990), the
 * setters 0x60f50-0x611d0 (0x1b6710-0x1b6980), setLevelStartCamera 0x611b0 (0x1b6720),
 * CYoGameData::triggerLevelStartCamera 0xf2670 (0x10e2f0); the bindings CameraActivate
 * 0xa2e00, the parameter setters 0xa2f70-0xa3970, TriggerShake 0xa39f0, SaveCurrentCamera
 * 0xa3a20, RestoreSavedCurrentCamera 0xa3a50, SetUseFOVForFrameHeight 0xa3b20,
 * CameraWillActivate 0xa3bc0, SetUseEnemyView 0xa3c50, SetClampToPath 0xa3cf0, AllowHeroCam /
 * AllowDeathCam / AllowArrowCam 0xa3d90 / 0xa3de0 / 0xa3e30, SetIgnoreAllShakes 0xa3e80,
 * ForceCameraShake 0xa86a0, SetCameraShakeParamsReal 0xaf8d0.
 *
 * The object's own virtual functions are ClGameObj's (it overrides none).
 *
 * The record's data (after the name): a word, position, rotation, module type, transition type,
 * transition duration, path type, the plane's four corners (x y z each), the look-at point (x y
 * z), n points (the first path for the spline cameras 2 / 9 / 0xd, else the first tread path),
 * m points (the second tread path), then 14 words: three angles in degrees (module +0xa4c,
 * +0xa50, +0xa54), the enemy's script id (+0xa60), the sector (+0xa58), the duration (+0xa44),
 * a whole number (+0xaf8, truncated), +0xa64, the "dynamic" flag (+0x4), "is a level start
 * camera" and the respawn point it is for, and three floats (+0xafc, +0xb00, +0xb04).
 *
 * Quirks kept: the flag words are tested as bit patterns (-0.0 counts as set); a level start
 * camera is only taken when its respawn word equals ClGameConfig's current respawn point;
 * RestoreSavedCurrentCamera knows "Lerp" and "Cut" only (CameraActivate also "Linear"); an
 * unknown transition name is a cut; ForceCameraShake checks its four numbers (when it has
 * any) and then ignores them.
 * Not here: SetCameraShakeParams (0xa6bb0, a ClGameConfig call), Shake (0xa4760, the object
 * shake service), SetupLookAt (0xad450, a look-at object) - they are not camera code.
 */
#include "world/level_heap.h"
#include "camera.h"
#include "world/object.h"
#include "world/gameobj.h"
#include "world/gamedata.h"
#include "world/machine.h"   /* script_verify_* */

#include <string.h>
#include <strings.h>

#include "platform.h"
#include "script/lua.h"

typedef double D;

CameraObj *cam_level_start_camera;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* 0x8d2500: pi / 180 as the start-up code forms it */
static float deg_to_rad(void) { return (float)((D)3.14159274f * 0.00555555569f); }

static void camera_init(Obj *o)
{
    gameobj_init(o);
    script_object_init(o);
}

static const ObjClass camera_class = { "ClCameraObj", camera_init, NULL, gameobj_handle_message,
                                       NULL, NULL, NULL, NULL };

CameraObj *camera_of(Obj *o)
{
    return o && (o->flags114 & OBJ_IS_CAMERA) ? o->camera : NULL;
}

/* setupCameraModule (0x60e90): the module set up for its type, anchored at the object */
static void camera_setup_module(CameraObj *c, int type)
{
    Obj *o = c->obj;
    c->module_type = type;
    cam_module_initialize(&c->module);
    cam_module_setup(&c->module, type);
    c->module.anchor[0] = o->pos.x;
    c->module.anchor[1] = o->pos.y;
    c->module.anchor[2] = o->pos.z;
    c->module.anchor[3] = 1.0f;
    c->module.anchor_rot[0] = o->rot.x;
    c->module.anchor_rot[1] = o->rot.y;
    c->module.anchor_rot[2] = o->rot.z;
    c->module.anchor_rot[3] = 0.0f;
    c->module.owner = c;
}

static void add_point(CamPath *p, const uint8_t *d)
{
    float pt[4] = { rdf(d), rdf(d + 4), rdf(d + 8), 1.0f };
    cam_path_add_point(p, pt);
}

Obj *camera_object_create(const uint8_t *record, uint32_t hash)
{
    Obj *o = level_alloc(sizeof *o);
    CameraObj *c = level_alloc(sizeof *c);
    memset(c, 0, sizeof *c);
    script_object_init_fields(o, record, hash);
    /* CCollObj's constructor (0xde660) flags, then ClGameObj's */
    o->flags114 |= OBJ_IS_COLL;
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    gameobj_init_fields(o);
    o->cls = &camera_class;
    o->camera = c;
    c->obj = o;
    c->module_type = c->transition = c->path_type = -1;
    o->flags114 |= OBJ_IS_CAMERA;
    c->duration = 3.0f;
    const uint8_t *d = record + 8 + rd32(record + 4) + 4;
    obj_set_position(o, rdf(d), rdf(d + 4), rdf(d + 8));
    obj_set_rotation(o, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    d += 24;
    int type = (int)rd32(d);
    camera_setup_module(c, type);
    c->transition = (int)rd32(d + 4);
    c->duration = rdf(d + 8);
    c->path_type = (int)rd32(d + 12);
    d += 16;
    for (int i = 0; i < 4; i++, d += 12) {
        float *pc = c->module.plane.corner[i];
        pc[0] = rdf(d); pc[1] = rdf(d + 4); pc[2] = rdf(d + 8); pc[3] = 1.0f;
    }
    c->look_at[0] = rdf(d); c->look_at[1] = rdf(d + 4); c->look_at[2] = rdf(d + 8);
    c->look_at[3] = 1.0f;
    d += 12;
    int n = (int)rd32(d);
    d += 4;
    for (int i = 0; i < n; i++, d += 12)
        add_point(&c->module.path[type == CAM_BSPLINE || type == CAM_BSPLINE_LOCKED ||
                                  type == CAM_CLAMPED_BSPLINE ? 0 : 1], d);
    n = (int)rd32(d);
    d += 4;
    for (int i = 0; i < n; i++, d += 12) add_point(&c->module.path[2], d);
    const float k = deg_to_rad();
    CamModule *m = &c->module;
    m->a4c = rdf(d) * k;
    m->pitch = rdf(d + 4) * k;
    m->yaw = rdf(d + 8) * k;
    m->a60 = (int32_t)rd32(d + 12);
    m->sector = (int32_t)rd32(d + 16);
    m->duration = rdf(d + 20);
    m->af8 = lua_f2i(rdf(d + 24));
    m->a64 = (int32_t)rd32(d + 28);
    m->b4 = rd32(d + 32) != 0;
    if (rd32(d + 36) != 0 && rd32(d + 40) == (uint32_t)gcfg_respawn_data.v[0])
        cam_level_start_camera = c;
    m->afc = rdf(d + 44);
    m->b00 = rdf(d + 48);
    m->b04 = rdf(d + 52);
    o->prev_pos = o->pos;
    o->prev_rot = o->rot;
    c->pos[0] = o->pos.x; c->pos[1] = o->pos.y; c->pos[2] = o->pos.z; c->pos[3] = 1.0f;
    return o;
}

/* triggerLevelStartCamera (0xf2670): straight to the level's start camera - outside a mission
 * file with frame height 0.5 and target lead 3 */
void camera_trigger_level_start(void)
{
    CameraObj *c = cam_level_start_camera;
    if (!c) return;
    if (!gcfg_mission_file) {
        c->module.p.frame_height = 0.5f;
        c->module.p.target_lead = 3.0f;
    }
    if (player_camera) game_camera_initialize_from(player_camera, c, c->module.sector);
}

/* ---- the bindings ------------------------------------------------------------------------ */

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

static int transition_of(const char *s, int linear)
{
    if (!strcasecmp(s, "Lerp")) return 1;
    if (!strcasecmp(s, "Cut")) return 0;
    if (linear && !strcasecmp(s, "Linear")) return 2;
    return 0;
}

/* CameraActivate(camera, transition, duration, sector): unless it is already the camera in
 * charge or a death view is running */
static int b_camera_activate(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4))
        return 0;
    const char *name = arg_str(L, 1), *tr = arg_str(L, 2);
    float dur = lua_tonumber(L, 3), sec = lua_tonumber(L, 4);
    CameraObj *c = camera_of(get_obj(name));
    if (!c || !player_camera) return 0;
    int t = transition_of(tr, 1);
    if (c == game_camera_current_obj(player_camera)) return 0;
    const CamModule *cur = player_camera->module;
    if (cur && (cur->type == CAM_PLAYER_DEATH || cur->type == CAM_FELLOWSHIP_DEATH)) return 0;
    c->transition = t;
    c->duration = dur;
    game_camera_activate(player_camera, c, lua_f2i(sec));
    return 0;
}

/* Set*(camera, value): one of the camera's module parameters */
static int set_param(vaddr L, int field)
{
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2))
        return 0;
    const char *name = arg_str(L, 1);
    float v = lua_tonumber(L, 2);
    CameraObj *c = camera_of(get_obj(name));
    if (c) ((float *)&c->module.p)[field] = v;
    return 0;
}
#define SETTER(n, f) static int b_set_##n(vaddr L, int idx) { (void)idx; return set_param(L, f); }
SETTER(height, 0) SETTER(target_lead, 1) SETTER(fov, 2) SETTER(radius, 3) SETTER(get_behind, 4)
SETTER(view_target, 5) SETTER(height_tol, 6) SETTER(height_lerp, 7) SETTER(min_follow, 8)
SETTER(max_follow, 9) SETTER(stay_close, 10) SETTER(stay_back, 11) SETTER(obstructed, 12)
SETTER(shake_master, 13) SETTER(shake_x, 14) SETTER(shake_y, 15) SETTER(shake_z, 16)
SETTER(shake_frames, 17) SETTER(shake_freq, 18) SETTER(shake_max, 19) SETTER(frame_height, 20)

/* the flag setters (camera, value): value != 0 */
static int set_flag(vaddr L, int which)
{
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2))
        return 0;
    const char *name = arg_str(L, 1);
    float v = lua_tonumber(L, 2);
    CameraObj *c = camera_of(get_obj(name));
    if (!c) return 0;
    uint8_t f = v != 0.0f;
    switch (which) {
    case 0: c->module.p.use_fov_for_height = f; break;
    case 1: c->module.p.use_enemy_view = f; break;
    case 2: c->module.p.clamp_to_path = f; break;
    default: c->module.p.ignore_shakes = f; break;
    }
    return 0;
}
static int b_use_fov(vaddr L, int idx) { (void)idx; return set_flag(L, 0); }
static int b_use_enemy_view(vaddr L, int idx) { (void)idx; return set_flag(L, 1); }
static int b_clamp_to_path(vaddr L, int idx) { (void)idx; return set_flag(L, 2); }
static int b_ignore_shakes(vaddr L, int idx) { (void)idx; return set_flag(L, 3); }

static int b_trigger_shake(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 0) && player_camera) game_camera_trigger_shake(player_camera);
    return 0;
}

static int b_save_camera(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 0) && player_camera) game_camera_save_current(player_camera);
    return 0;
}

/* RestoreSavedCurrentCamera(transition, duration, sector) */
static int b_restore_camera(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3))
        return 0;
    const char *tr = arg_str(L, 1);
    float dur = lua_tonumber(L, 2), sec = lua_tonumber(L, 3);
    int t = transition_of(tr, 0);
    if (player_camera) game_camera_restore_saved(player_camera, t, dur, lua_f2i(sec));
    return 0;
}

/* CameraWillActivate(camera): 1 if it is a camera object and not the one in charge */
static int b_will_activate(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1)) {
        CameraObj *c = camera_of(get_obj(arg_str(L, 1)));
        if (c && player_camera && c != game_camera_current_obj(player_camera)) {
            lua_pushnumber(L, 1.0f);
            return 1;
        }
    }
    lua_pushnumber(L, 0.0f);
    return 1;
}

/* AllowHeroCam / AllowDeathCam / AllowArrowCam(on) */
static int allow(vaddr L, int which)
{
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    uint8_t on = lua_f2i(lua_tonumber(L, 1)) != 0;
    if (!player_camera) return 0;
    if (which == 0) player_camera->allow_hero_cam = on;
    else if (which == 1) player_camera->enabled = on;
    else player_camera->allow_arrow_cam = on;
    return 0;
}
static int b_allow_hero(vaddr L, int idx) { (void)idx; return allow(L, 0); }
static int b_allow_death(vaddr L, int idx) { (void)idx; return allow(L, 1); }
static int b_allow_arrow(vaddr L, int idx) { (void)idx; return allow(L, 2); }

/* ForceCameraShake([4 numbers]): the shake asked for starts now */
static int b_force_shake(vaddr L, int idx)
{
    (void)idx;
    if (lua_gettop(L) != 0) {
        if (!script_verify_num_args(L, 4)) return 0;
        for (int i = 1; i <= 4; i++)
            if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    }
    cam_shake_force_trigger();
    return 0;
}

/* SetCameraShakeParamsReal(master, x, y, z, frames, max frames, frequency, point x y z,
 * cut-off): the next shake's parameters */
static int b_shake_params_real(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 11)) return 0;
    for (int i = 1; i <= 11; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    float a[11];
    for (int i = 0; i < 11; i++) a[i] = lua_tonumber(L, i + 1);
    CamShake *s = &cam_shake;
    s->next_master = a[0];
    s->next_amp[0] = a[1];
    s->next_amp[1] = a[2];
    s->next_amp[2] = a[3];
    s->next_frames = lua_f2i(a[4]);
    s->next_max_frames = lua_f2i(a[5]);
    s->next_frequency = lua_f2i(a[6]);
    s->next_cutoff = a[10];
    s->next_point[0] = a[7];
    s->next_point[1] = a[8];
    s->next_point[2] = a[9];
    return 0;
}

void camera_bindings_install(void)
{
    lua_lib[71] = b_camera_activate;     /* CameraActivate */
    static const LuaLibFn setters[21] = {
        b_set_height, b_set_target_lead, b_set_fov, b_set_radius, b_set_get_behind,
        b_set_view_target, b_set_height_tol, b_set_height_lerp, b_set_min_follow,
        b_set_max_follow, b_set_stay_close, b_set_stay_back, b_set_obstructed, b_set_shake_master,
        b_set_shake_x, b_set_shake_y, b_set_shake_z, b_set_shake_frames, b_set_shake_freq,
        b_set_shake_max, b_set_frame_height,
    };
    for (int i = 0; i < 21; i++) lua_lib[72 + i] = setters[i];   /* SetDesiredCameraHeight .. SetTargetFrameHeight */
    lua_lib[93] = b_trigger_shake;       /* TriggerShake */
    lua_lib[231] = b_save_camera;        /* SaveCurrentCamera */
    lua_lib[232] = b_restore_camera;     /* RestoreSavedCurrentCamera */
    lua_lib[278] = b_use_fov;            /* SetUseFOVForFrameHeight */
    lua_lib[317] = b_will_activate;      /* CameraWillActivate */
    lua_lib[345] = b_use_enemy_view;     /* SetUseEnemyView */
    lua_lib[416] = b_clamp_to_path;      /* SetClampToPath */
    lua_lib[422] = b_allow_hero;         /* AllowHeroCam */
    lua_lib[423] = b_allow_death;        /* AllowDeathCam */
    lua_lib[424] = b_allow_arrow;        /* AllowArrowCam */
    lua_lib[448] = b_force_shake;        /* ForceCameraShake */
    lua_lib[449] = b_shake_params_real;  /* SetCameraShakeParamsReal */
    lua_lib[456] = b_ignore_shakes;      /* SetIgnoreAllShakes */
}
