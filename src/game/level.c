/* Playing a level (see level.h). */
#include <stdlib.h>
#include "player/second.h"
#include "player/versus.h"
#include "player/coop.h"
#include "fx/pfx.h"
#include "level.h"
#include "survival.h"
#include "world/sectors.h"
#include "world/collision.h"
#include "player/player.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/actor.h"
#include "world/game_links.h"
#include "world/actor_create.h"
#include "world/brain.h"
#include "world/encounter.h"
#include "world/gamedata.h"
#include "world/machine.h"
#include "world/pickup.h"
#include "world/service.h"
#include "world/sound.h"
#include "world/weather.h"
#include "world/look_bindings.h"
#include "world/levelobjs.h"
#include "world/music.h"
#include "bard/bard.h"
#include "bard/film.h"
#include "anim/animobj.h"
#include "anim/boxes.h"
#include "anim/controller.h"
#include "anim/figure.h"
#include "hud/hud.h"
#include "frontend/cheats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

GameCamera level_camera;
GameCamera level_shown;
float level_view_from[7];

static struct { const char *what; uint64_t us; } marks[48];
static int nmarks;
static uint64_t marks_t0;
void load_marks_reset(void) { nmarks = 0; marks_t0 = plat_ticks_us(); }
void load_mark(const char *what, ...)
{
    if (nmarks < 48) { marks[nmarks].what = what; marks[nmarks].us = plat_ticks_us(); nmarks++; }
    plat_crumb(what);
    if (getenv("LOTR_LOAD_TRACE")) plat_log(PLAT_LOG_INFO, "load step done: %s", what);   /* (tests: where a load stops) */
}
void load_marks_log(void)
{
    char line[1600];
    int n = snprintf(line, sizeof line, "LOAD STEPS (ms):");
    uint64_t t = marks_t0;
    /* (a mark is where a step ends; level_view's name the step that begins there: "(before) ...". Repeats are added up) */
    for (int i = 0; i < nmarks && n < (int)sizeof line - 80; i++) {
        int j = i;
        while (j + 1 < nmarks && marks[j + 1].what == marks[i].what) j++;
        n += snprintf(line + n, sizeof line - (size_t)n, " %s %u;", marks[i].what, (unsigned)((marks[j].us - t) / 1000));
        t = marks[j].us;
        i = j;
    }
    plat_log(PLAT_LOG_INFO, "%s", line);
}
int level_free_look;
float (*level_look_reach)(const float from[3], const float to[3]);
static struct { float yaw, pitch, rest, reach, lift; } look;   /* the view's turn (radians), how long the stick has been let go; lift: higher over a wall */
FePlay level_play;
uint32_t level_frames;
float level_time;

static struct { int slow, dev; float mult, phys; double total; } clk = { 0, 0, 0.3f, 1.0f / 60.0f, 0 };
float level_clock_scale = 1.0f;
static int clk_slow(float *physical_dt) { if (clk.slow) *physical_dt = clk.phys; return clk.slow; }
static void clk_unslow(void) { clk.slow = 0; }
static void clk_slow_by(float mult) { clk.mult = mult; clk.slow = 1; }
static void clk_dev_slow(void) { clk.dev = 1; }
static void clk_dev_unslow(void) { clk.dev = 0; }
static int clk_dev(void) { return clk.dev; }
static int clk_normal(void) { int dev = clk.dev; clk.slow = clk.dev = 0; return dev; }
static int clk_paused(void) { return level_play.paused || clk.slow || clk.dev; }
static void clk_freeze(int on) { if (on) clk.slow = 0; }        /* (the pause menu: the slow motion ends first, 0x7c5af) */
/* the frame's time as the game sees it, ms */
static float clk_tick(float ms)
{
    clk.phys = ms * 0.001f;
    clk.total += clk.phys;
    float v = clk.dev ? 6.0f : clk.slow ? ms * clk.mult : ms;
    level_clock_scale = ms > 0.0f ? v / ms : 1.0f;
    return v;
}
uint32_t level_missing_calls[512], level_command_calls[512];
int script_command_now = -1;

/* ---- the pad (ClGameConfig's button mapping / ClInput, through player_hooks) -------------- */

static LevelPad pad_now, pad_prev;

static int pl_held(int pad, int b) { (void)pad; return b >= 0 && b < 32 && (pad_now.buttons >> b & 1); }
static int pl_pressed(int pad, int b)
{
    (void)pad;
    return b >= 0 && b < 32 && (pad_now.buttons >> b & 1) && !(pad_prev.buttons >> b & 1);
}
static int pl_released(int pad, int b)
{
    (void)pad;
    return b >= 0 && b < 32 && !(pad_now.buttons >> b & 1) && (pad_prev.buttons >> b & 1);
}
static int pl_raw_pressed(int pad, int b)
{
    (void)pad;
    return b >= 0 && b < 32 && (pad_now.pad_buttons >> b & 1) && !(pad_prev.pad_buttons >> b & 1);
}
static int pl_raw_released(int pad, int b)
{
    (void)pad;
    return b >= 0 && b < 32 && !(pad_now.pad_buttons >> b & 1) && (pad_prev.pad_buttons >> b & 1);
}
static float pl_axis(int pad, int a) { (void)pad; return a >= 0 && a < (level_free_look ? 2 : 4) ? pad_now.axis[a] : 0.0f; }

/* ---- ClPlayer's view of the player camera (ClGameCameraObj, Xbox 0x43b164) ---------------- */

static float cam_stick[2];      /* +0x1c / +0x20 (only the debug camera reads them) */
static float cam_2c;            /* +0x2c */
static float cam_points[8];     /* +0x90: the debug camera's eye and look-at */

/* the camera frames the encounter's engagers (Xbox 0x410eb8 / 0x411504) and the player's
 * followers (0x4110c0 / 0x411394): the same lists ClEncounter keeps */
static void cam_sync(void)
{
    camera_player = world.player;
    player_cam_lead = player.cam_lead;
    player_hero_cam_turn = player.hero_cam_turn;
    player_hero_cam_raise = player.hero_cam_raise;
    int n = enc.ncamera < 8 ? enc.ncamera : 8;
    cam_combat.nengaged = n;
    for (int i = 0; i < n; i++) cam_combat.engaged[i] = enc.camera[i].obj;
    n = enc.nfollowers < 64 ? enc.nfollowers : 64;
    cam_combat.nframed = n;
    for (int i = 0; i < n; i++) cam_combat.framed[i] = enc.followers[i];
}

/* (Versus' own camera, further down: its heading is the one the sticks go by) */
static float shown_heading;
static int shown_on;

/* the words of the camera, ClBard and ClGameConfig that the turning / targeting code reads
 * directly on the Xbox (service.c FaceZ, target.c): the camera's heading (+0x60), whether a player
 * cinematic runs (ClBard::playerCanTrigger 0x175f0), the hero */
static void state_sync(void)
{
    player_state.camera_heading = shown_on ? shown_heading : level_camera.heading + look.yaw;
    player_state.bard_blocks = !bard_player_can_trigger();
    player_state.hero = gcfg_hero();
}
static void pc_initialize(void) { cam_sync(); game_camera_initialize(&level_camera); state_sync(); }
static void pc_update(float dt) { cam_sync(); game_camera_update(&level_camera, dt); state_sync(); }
static void level_bard_tick(float ms) { bard_tick(ms); state_sync(); }
static void pc_set_mode(int m) { level_camera.hint = m; }
static int pc_requested(void) { return level_camera.hint; }
static int pc_mode(void) { return game_camera_module_type(&level_camera); }
static float pc_heading(void) { return shown_on ? shown_heading : level_camera.heading + look.yaw; }
static void pc_stick(float x, float y) { cam_stick[0] = x; cam_stick[1] = y; }
static int pc_flag(int off) { return off == 0x8d ? level_camera.dbg8d : off == 0x8e ? level_camera.dbg8e : 0; }
static float pc_radius(void) { return level_camera.module ? level_camera.module->p.target_lead : 0.0f; }
static float *pc_points(void) { return cam_points; }
static void pc_set_2c(float v) { cam_2c = v; }
static void pc_user_angle(float v) { level_camera.user_angle = v; }

/* ---- the hit boxes of the last drawing (ClNoamController 0x26650 / 0x26660) ---------------- */

static const struct AnimFigure *fig_of(const Obj *o) { return o && o->anim_ctl ? o->anim_ctl->fig : NULL; }
static const float *w2w_box(Obj *o, int box) { return anim_figure_world_to_box(fig_of(o), box); }
static int box_point(Obj *o, int box, float out[4])     /* the box's origin: its matrix x (0, 0, 0, 1) */
{
    const float *m = anim_figure_box_to_world(fig_of(o), box);
    if (!m) return 0;
    memcpy(out, m + 12, 16);
    return 1;
}
static void cam_box_point(Obj *o, int box, float out[3])
{
    float p[4];
    if (box_point(o, box, p)) memcpy(out, p, 12);
}

/* ---- the level's status (CYoGameData::setUpdateStatus) ------------------------------------ */

static void check_pickups(Obj *o)       /* CActor::Update's 0x8f0a0(itself, its position) */
{
    float p[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    pickup_check_all(o, p);
}
static void hold_sound(int on) { if (on) sound_pause(); else sound_resume(); }   /* 0xc35b0 / 0xc35c0 */
static void game_over(void) { world_status = PLAY_DIED; }
static void death_view(int player) { if (player) music_play_death(); }   /* 0xc38a0 */
static void wade(int on) { if (on) sound_wade_start(); else sound_wade_stop(); }

/* every script command is counted (level_command_calls); the ones that are not ported
 * (level_missing_calls) return nothing */
static LuaLibFn ported[512];
static int count_command(vaddr L, int index)
{
    if (index < 0 || index >= 512) return 0;
    script_command_now = index;
    level_command_calls[index]++;
    if (ported[index]) return ported[index](L, index);
    level_missing_calls[index]++;
    return 0;
}

/* ---- stand-ins for script commands a level cannot start without (until the script-command
 * work ports them; an entry already filled is kept) ---- */

static Obj *arg_obj(vaddr L, int i)
{
    vaddr s = lua_tostring(L, i);
    return s ? get_obj((const char *)(vm_base + s)) : NULL;
}

/* wAnimSetMachine (PS2 0x1ef8f0) / wBrainSetMachine (0x1d4ae0): (object, machine, state) ->
 * MessageManager::SetAnimMachine / SetBrainMachine (0x149940 / 0x149890): message 0x30 / 0x31,
 * deferred, the machine as its sender and the state at +0x0c */
static int set_machine(vaddr L, int type)
{
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3))
        return 0;
    Obj *o = arg_obj(L, 1), *m = arg_obj(L, 2);
    int state = (int)lua_tonumber(L, 3);
    msg_defer_simple(type, o, m, state);
    return 0;
}
static int b_set_anim_machine(vaddr L, int idx) { (void)idx; return set_machine(L, 0x30); }
static int b_set_brain_machine(vaddr L, int idx) { (void)idx; return set_machine(L, 0x31); }

/* wSetEnemyID (0x1e3e30): (object, id) -> the object's setEnemyDBID when id >= 0 */
static int b_set_enemy_id(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2)) return 0;
    Obj *o = arg_obj(L, 1);
    int id = (int)lua_tonumber(L, 2);
    if (id > -1 && o) actor_set_enemy_db_id(o, id);
    return 0;
}

/* wGetRespawnId (0x1d7fe0): the checkpoint the level started from */
static int b_get_respawn_id(vaddr L, int idx)
{
    (void)idx;
    lua_pushnumber(L, (float)gcfg_respawn_data.v[0]);
    return 1;
}

void level_connect(void)
{
    player_reset_statics();         /* ClPlayer's start values (the .xbe's data and static constructors) */
    machine_bindings_install();
    event_bindings_install();       /* (with the item and service commands) */
    camera_bindings_install();
    sound_bindings_install();
    look_bindings_install();        /* trails, gradual burning, marks, rain, the shiny floor */
    bard_bindings_install();        /* CinematicPlay / Stop / Preload, PlayFMV */
    if (!lua_lib[152]) lua_lib[152] = b_set_anim_machine;     /* SetAnimMachine */
    if (!lua_lib[155]) lua_lib[155] = b_set_brain_machine;    /* SetBrainMachine */
    if (!lua_lib[170]) lua_lib[170] = b_set_enemy_id;         /* SetEnemyID */
    if (!lua_lib[471]) lua_lib[471] = b_get_respawn_id;       /* GetRespawnId */
    game_links_install();           /* the hooks nobody else fills, with four script commands */
    for (int i = 0; i < 512; i++) {
        ported[i] = lua_lib[i];
        lua_lib[i] = count_command;
    }
    camera_connect_hooks();
    camera_hooks.portal_sector = world_portal_sector;   /* isPortalCollision (0x43b00): the camera's sector across the portals */
    camera_hooks.clock_slow = clk_slow;
    camera_hooks.clock_unslow = clk_unslow;
    camera_hooks.clock_slow_multiplier = clk_slow_by;
    damage_hooks.clock_paused = clk_paused;
    cheat_hooks.dev_slowed = clk_dev;
    cheat_hooks.dev_slow = clk_dev_slow;
    cheat_hooks.dev_unslow = clk_dev_unslow;
    fe_hooks.clock_freeze = clk_freeze;
    bard_connect_hooks();           /* the cinematics (after the camera's) */
    bard_hooks.slow_time = clk_slow_by;
    bard_hooks.clock_unslow = clk_unslow;
    bard_hooks.clock_normal = clk_normal;
    bard_hooks.dev_slow = clk_dev_slow;
    bard_game_connect();
    camera_hooks.bard_left = player_on_deactivate_bard_camera;
    world_hooks.bard_tick = level_bard_tick;
    hud_connect_hooks();            /* (after the camera's: it wraps the hero's death) */
    sound_connect_hooks();
    fe_hooks.sound_hold = hold_sound;
    player_connect_hooks();
    actor_hooks.update_bounds = animobj_update_bounding_info;   /* CActor::Update's +0x6c */
    camera_hooks.game_over = game_over;
    camera_hooks.death_fx_begin = death_view;
    player_hooks.held = pl_held;
    player_hooks.pressed = pl_pressed;
    player_hooks.released = pl_released;
    player_hooks.raw_pressed = pl_raw_pressed;
    player_hooks.raw_released = pl_raw_released;
    player_hooks.axis = pl_axis;
    player_hooks.cam_initialize = pc_initialize;
    player_hooks.cam_update = pc_update;
    player_hooks.cam_set_mode = pc_set_mode;
    player_hooks.cam_requested_mode = pc_requested;
    player_hooks.cam_mode = pc_mode;
    player_hooks.cam_heading = pc_heading;
    player_hooks.cam_set_stick = pc_stick;
    player_hooks.cam_flag = pc_flag;
    player_hooks.cam_radius = pc_radius;
    player_hooks.cam_points = pc_points;
    player_hooks.cam_set_2c = pc_set_2c;
    player_hooks.cam_set_user_angle = pc_user_angle;
    w2w_hooks.obb_matrix = w2w_box;
    actor_hooks.check_pickups = check_pickups;
    player_hooks.attack = actor_attack;
    player_hooks.bone_point = box_point;
    camera_hooks.bone_position = cam_box_point;
    player_hooks.walk_sound = wade;     /* 0xc3fa0 / 0xc3720: the wading sound */
    sound_init();
}

/* finishParseBFFEntries (PS2 0x10e9e0, Xbox 0xf55e0): every character (types 1, 2, 3, 0x17)
 * that is not waiting in a spawner's pool (PS2 +0x3c4 / Xbox +0x3b8 = Obj.in_pool: set by
 * ClSpawner::AddToPool 0x93250 and the MakeReadyForRespawn binding 0xab5b0, cleared by
 * SpawnObject 0x930f0 and the Ressurect binding 0xafd20) gets message 1 (deferred); then the
 * heroes and enemies (types 1, 3) their vtable +0x70 (Xbox +0x6c = CAnimObj::
 * UpdateBoundingInfo 0x86900). Pooled characters come back when they are spawned. */
static void finish_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (!o->in_pool) msg_defer_simple(MSG_SPAWN, o, NULL, 0);
}
static void finish_bounds(Obj *o, void *ctx)
{
    (void)ctx;
    animobj_update_bounding_info(o);
}

/* the checkpoint's health and arrows (ClGameModePlay::enter: the player's vtable +0xa0 PS2 /
 * +0x9c Xbox 0x61250 = the health word, and +0x308 PS2 / +0x304 Xbox = the arrows), only the
 * ones above 0 */
static void player_restore(int hp, int arrows)
{
    Obj *h = world.player;
    if (!h) return;
    if (hp > 0) h->health = hp;
    if (arrows > 0) h->arrow_count = (int16_t)arrows;
}

/* The port's own checkpoints: the levels' prepared starts (a TrigMissionStart with that respawnId, its hero placed for
 * it) that no script ever chose, now chosen when the story passes that place (the trigger named, sent on). Death then
 * offers "restart from checkpoint" there, as at the Gates of Moria's boss. */
static const struct { int mission_file; const char *trigger; int id; } own_checkpoints[] = {
    { 3, "delayExpander_2nd", 1 },      /* 04BALIN1: the cave troll's fight (trigMissionStartObj2) */
    { 6, "delayExpander", 1 },          /* 16ROHAN2: into the village, the hostages' film (bard_triggger; trigMissionStartObj) */
    { 8, "delayExpanderObj3_____2", 1 },  /* 16ROHAN3: Sharku on his warg, his health shown (trigCapacitorObj6; trigMissionStartObj2) */
};

static unsigned own_checkpoints_passed;    /* (once a level: a delay expander sends itself on as well) */

static void own_checkpoint(Obj *target, int32_t n)
{
    if (n <= 0 || !target || !target->name || survival.on) return;
    for (size_t i = 0; i < sizeof own_checkpoints / sizeof own_checkpoints[0]; i++)
        if (!(own_checkpoints_passed >> i & 1) && own_checkpoints[i].mission_file == gcfg_mission_file &&
            !strcmp(target->name, own_checkpoints[i].trigger)) {
            own_checkpoints_passed |= 1u << i;
            player_save_checkpoint(own_checkpoints[i].id);
            plat_log(PLAT_LOG_INFO, "checkpoint %d (%s)", own_checkpoints[i].id, target->name);
        }
}

static FeLevelStart level_start_info;
void (*level_film_hook)(const char *name, int may_skip);

int level_start(const Bundle *b)
{
    trigger_stopped = survival_stops;
    msg_trigger_seen = own_checkpoint;
    own_checkpoints_passed = 0;
    damage_hero_box_scale = gcfg_mission_file == 4 ? 0.5f : 1.0f;   /* (on request) 13AMON1's oil fires: half to the heroes */
    /* ClGameModePlay::enter (0x7cad0) before initAndLoad: ClHudData::initialize 0xd2d60 and
     * setInGameFader(0, 2) 0xcf3b0 - the in-game fader clear */
    hud_data_initialize();
    hud_set_in_game_fader(0.0f, 2);
    /* initAndLoad (Xbox 0xf2c5d.., PS2 0x11b730): the managers' resets that world_load_level
     * does not do itself: allocateServices (0xc7b20), then ResetAll's ServiceManager::Reset */
    services_allocate();
    services_reset();
    msg_reset();
    actor_breathing = 0;
    music_bank_ready(0);            /* 0xc3880: the streams wait for their bank */
    bard_initialize(world_bard_mode);
    second_level_reset();
    player_initialize();
    memset(&level_camera, 0, sizeof level_camera);
    game_camera_construct(&level_camera);
    player_camera = &level_camera;
    memset(&look, 0, sizeof look);
    look.reach = 1.0f;
    level_shown = level_camera;
    camera_player = NULL;
    memset(level_missing_calls, 0, sizeof level_missing_calls);
    memset(level_command_calls, 0, sizeof level_command_calls);
    level_frames = 0;
    level_time = 0.0f;
    clk.slow = 0;
    clock_mission_milli = 0.0f;
    /* ClGameModePlay::enter, the front end's part: the pause / death menus, then a fresh
     * level's decisions (the respawn data cleared unless a checkpoint was reached, the films) */
    fe_play_enter(&level_play);
    fe_level_begin(&level_play, &level_start_info);
    actor_respawn_point = gcfg_respawn_data.v[0];
    /* (the intro film, level_start_info.intro, is not played: no film player) */
    {   /* its pictures (ClHud::initTextures): the level's, by asset name */
        uint8_t have[HUD_TEXTURES_MAX] = { 0 };
        for (uint32_t i = 0; i < b->count; i++)
            if (bundle_tag(b, i) == 350 && bundle_name(b, i) < HUD_TEXTURES_MAX) have[bundle_name(b, i)] = 1;
        hud_textures_from(have, HUD_TEXTURES_MAX);
    }
    hud_initialize();   /* ClHud::initialize 0xcf4b0: after initAndLoad, BEFORE the objects (0xf5e50), whose
                         * first triggers set its meters up (keeps the fader) */
    look_level_start();     /* trails, marks, the shiny floor: none yet */
    /* parseBFFEntries, its deferred messages, finishParseBFFEntries */
    load_mark("hud");
    if (world_load_level(b) != 0) return -1;
    if (!world.player) plat_log(PLAT_LOG_WARN, "level: no hero (respawn point %d)", actor_respawn_point);
    msg_handle_deferred();
    world_foreach(0x80000Eu, finish_one, NULL);
    world_foreach(0x0Au, finish_bounds, NULL);
    load_mark("finish");
    level_preload_start_cinematic();   /* preloadLevelStartCinematic (0xf2630): the voice stream */
    load_mark("cinematic voice");
    {   /* ClRain::initialize, ClWind::initialize (0x4c260 / 0x4d940; weather.c), the mid-game
         * film's name cleared (0x435f90) */
        int wi = bundle_find(b, 0);
        if (wi >= 0) weather_level_start(bundle_data(b, (uint32_t)wi), bundle_asset_size(b, (uint32_t)wi));
        else weather_level_start(NULL, 0);
        bard_mid_film[0] = 0;
    }
    msg_handle_deferred();
    /* a checkpoint: the hero as he was there */
    if (!fe_hooks.player_restore) fe_hooks.player_restore = player_restore;
    fe_level_restore();
    camera_trigger_level_start();   /* triggerLevelStartCamera */
    cheats_level_start();           /* (the port's: the cheats that are on) */
    survival_level_start();
    level_play_start_cinematic();
    memset(&pad_prev, 0, sizeof pad_prev);
    memset(&pad_now, 0, sizeof pad_now);
    return 0;
}

float level_view_aspect = 4.0f / 3.0f;

typedef struct { float plane[5][4]; } View;

static void mark_one(Obj *o, void *ctx)
{
    const View *v = ctx;
    const CollObj *k = o->type == OBJT_PARTICLE ? &((const PfxObj *)o)->coll : o->coll;      /* (an effect has its own) */
    if (!k || !k->node) return;
    for (int i = 0; i < 5; i++) {      /* the box's corner farthest along the plane's normal */
        const float *p = v->plane[i];
        float d = p[3];
        for (int a = 0; a < 3; a++) d += p[a] * (p[a] > 0.0f ? k->bound.box_max[a] : k->bound.box_min[a]);
        if (d < 0.0f) return;
    }
    o->flags101 |= 0x80;
}

/* the view turned by look.yaw and this pitch round the point c (level_shown's place and target); how far (0 .. 1) to the camera is clear */
static float look_place(const float c[3], float ax, float ay, float pitch, float *far)
{
    if (pitch > 1.3f) pitch = 1.3f;
    const float cy = cosf(look.yaw), sy = sinf(look.yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float *q[2] = { level_camera.pos, level_camera.target };
    float *p[2] = { level_shown.pos, level_shown.target };
    for (int i = 0; i < 2; i++) {
        float dx = q[i][0] - c[0], dy = q[i][1] - c[1], dz = q[i][2] - c[2];
        float out = dx * ax + dy * ay, side = dy * ax - dx * ay;
        float o = out * cp - dz * sp, z = out * sp + dz * cp;
        dx = o * ax - side * ay; dy = o * ay + side * ax;
        p[i][0] = c[0] + dx * cy - dy * sy;
        p[i][1] = c[1] + dx * sy + dy * cy;
        p[i][2] = c[2] + z;
    }
    float d[3] = { level_shown.pos[0] - c[0], level_shown.pos[1] - c[1], level_shown.pos[2] - c[2] };
    float t = level_look_reach ? level_look_reach(c, level_shown.pos) : 1.0f;
    if (far) *far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (coll_world) {                                    /* the game's own barriers: some stand where nothing is drawn */
        CollArg a;
        memset(&a, 0, sizeof a);
        for (int i = 0; i < 3; i++) { a.start[i] = c[i]; a.end[i] = level_shown.pos[i]; a.dir[i] = d[i]; }
        a.start[3] = a.end[3] = 1.0f;
        a.radius = 0.8f;
        a.radius2 = a.radius * a.radius;
        a.coll_mask = 0xffffffffu;
        world_sphere_collision_all(coll_world, &a);
        if ((a.flags & 1) && a.t < t) t = a.t;
    }
    return t;
}

/* The stick turns the view round the hero's shoulders: sideways without end, up and down a little; walls between pull it in.
 * Let go, it stays while he stands, and glides back to the game's own view as he runs on. Not in cinematics or when he is dead */
/* Versus: a camera of its own, level with the fight - it looks at the point between the two heroes from their side (the nearer
   side of the two, turning there gently), farther off the farther they part; walls between pull it in. The game's camera
   takes its heading, which the sticks go by. */
static struct { int on; float a, eye[3], at[3]; } vcam;
static void versus_camera(float dt)
{
    const Obj *p = second_first(), *q = second_hero;
    if (second_count > 1) {                                     /* more than two: the two farthest apart of those who stand */
        const Obj *h[1 + SECOND_MAX] = { p };
        int n = 1;
        for (int i = 0; i < second_count; i++) h[n++] = second_heroes[i];
        float far = -1.0f;
        for (int pass = 0; pass < 2 && far < 0.0f; pass++)       /* (nobody two standing: all of them) */
            for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
                if (!pass && (h[i]->health < 1 || h[j]->health < 1)) continue;
                float dx = h[i]->pos.x - h[j]->pos.x, dy = h[i]->pos.y - h[j]->pos.y, d = dx * dx + dy * dy;
                if (d > far) { far = d; p = h[i]; q = h[j]; }
            }
    }
    float mid[3] = { (p->pos.x + q->pos.x) * 0.5f, (p->pos.y + q->pos.y) * 0.5f, (p->pos.z + q->pos.z) * 0.5f + 4.0f };
    float lx = q->pos.x - p->pos.x, ly = q->pos.y - p->pos.y, sep = sqrtf(lx * lx + ly * ly);
    if (!vcam.on) vcam.a = atan2f(level_camera.pos[1] - level_camera.target[1], level_camera.pos[0] - level_camera.target[0]);
    const int many = second_count > 1;      /* three or four: they stand all round, and the wall test does not know every wall (Balin's Tomb's east one):
                                               the side the game's camera began on is kept; not as far off; drawn in nearer at a wall */
    if (sep > 3.0f && !many) {
        float want = atan2f(lx, -ly), d = want - vcam.a;        /* (square to the line between them) */
        while (d > 3.14159265f) d -= 6.2831853f;
        while (d < -3.14159265f) d += 6.2831853f;
        if (d > 1.5707963f) d -= 3.14159265f;                   /* (the other side is nearer) */
        if (d < -1.5707963f) d += 3.14159265f;
        float step = 1.1f * dt;
        vcam.a += d > step ? step : d < -step ? -step : d;
    }
    const int big = versus_health_each > 0;                     /* (a Troll Battle: farther off, and not drawn in as near) */
    float dist = (big ? 19.0f : 12.0f) + sep * 0.8f;
    if (dist > (many ? 30.0f : 48.0f)) dist = many ? 30.0f : 48.0f;
    float eye[3] = { mid[0] + cosf(vcam.a) * dist, mid[1] + sinf(vcam.a) * dist, mid[2] + 2.0f + dist * 0.25f };
    float t = level_look_reach ? level_look_reach(mid, eye) : 1.0f;
    if (t < 0.15f && level_look_reach) {                        /* the middle itself is in something (Balin's tomb between them): from a hero's head */
        const float head[3] = { p->pos.x, p->pos.y, p->pos.z + 5.0f };
        t = level_look_reach(head, eye);
        if (t < 0.15f) t = 1.0f;
    }
    if (t < 1.0f) {                                             /* a wall between: first from higher up, then nearer */
        float high[3] = { mid[0] + cosf(vcam.a) * dist * 0.7f, mid[1] + sinf(vcam.a) * dist * 0.7f, mid[2] + dist * 0.75f };
        float th = level_look_reach(mid, high);
        if (th > t + 0.1f) { memcpy(eye, high, sizeof eye); t = th; }
        if (t < (many ? 0.25f : 0.45f)) t = many ? 0.25f : 0.45f;
        if (t < 1.0f) for (int i = 0; i < 3; i++) eye[i] = mid[i] + (eye[i] - mid[i]) * t;
    }
    { static int n; if (getenv("LOTR_VCAM_LOG") && ++n % 150 == 0) plat_log(PLAT_LOG_INFO, "VCAM sep %.1f dist %.1f reach %.2f a %.2f mid %.1f %.1f %.1f eye %.1f %.1f %.1f p %.1f %.1f %.1f q %.1f %.1f %.1f", (double)sep, (double)dist, (double)t, (double)vcam.a, (double)mid[0], (double)mid[1], (double)mid[2], (double)eye[0], (double)eye[1], (double)eye[2], (double)p->pos.x, (double)p->pos.y, (double)p->pos.z, (double)q->pos.x, (double)q->pos.y, (double)q->pos.z); }
    float k = vcam.on ? 1.0f - expf(-5.0f * dt) : 1.0f;
    for (int i = 0; i < 3; i++) {
        vcam.eye[i] += (eye[i] - vcam.eye[i]) * k;
        vcam.at[i] += (mid[i] - vcam.at[i]) * k;
        level_shown.pos[i] = vcam.eye[i];
        level_shown.target[i] = vcam.at[i];
    }
    vcam.on = 1;
    level_shown.heading = shown_heading = (float)cam_heading_x87(-(vcam.at[0] - vcam.eye[0]), vcam.at[1] - vcam.eye[1]);
    shown_on = 1;
}

static void look_round(float dt)
{
    level_shown = level_camera;
    if (versus_on && second_hero && second_first() && second_first() != second_hero) { versus_camera(dt); return; }
    vcam.on = shown_on = 0;
    if (coop_on && second_hero && world.player && coop_zoom > 0 && !world.player->script_controlled && bard_player_can_trigger()) {
        /* co-op: the one camera draws back as the heroes part (as TooTawersRecomp's Camera Zoom: to 1.3, or 1.5 Wide) */
        static float z = 1.0f;
        float sep = 0.0f;                               /* (with more than two: the one farthest from the first) */
        for (int k = 0; k < second_count; k++) {
            const float dx = second_heroes[k]->pos.x - world.player->pos.x, dy = second_heroes[k]->pos.y - world.player->pos.y, d = sqrtf(dx * dx + dy * dy);
            if (d > sep) sep = d;
        }
        float most = coop_zoom > 1 ? 1.5f : 1.3f, want = 1.0f + (most - 1.0f) * (sep < 6.0f ? 0.0f : sep > 30.0f ? 1.0f : (sep - 6.0f) / 24.0f);
        z += (want - z) * (1.0f - expf(-2.5f * dt));
        for (int i = 0; i < 3; i++) level_shown.pos[i] = level_shown.target[i] + (level_shown.pos[i] - level_shown.target[i]) * z;

    }
    const Obj *h = world.player;
    if (!level_free_look || !h || h->script_controlled || level_play.dead || !bard_player_can_trigger()) { look.yaw = look.pitch = look.lift = 0.0f; look.reach = 1.0f; return; }
    float x = pad_now.axis[2], y = pad_now.axis[3];
    if (x != 0.0f || y != 0.0f) {
        look.yaw -= x * fabsf(x) * 2.8f * dt;
        look.pitch -= y * fabsf(y) * 1.4f * dt;
        look.rest = 0.0f;
    } else if ((look.rest += dt) > 1.5f && fabsf(pad_now.axis[0]) + fabsf(pad_now.axis[1]) > 0.25f) {
        float k = expf(-1.2f * dt);
        look.yaw *= k;
        look.pitch *= k;
    }
    if (look.yaw > 3.14159265f) look.yaw -= 6.2831853f;
    if (look.yaw < -3.14159265f) look.yaw += 6.2831853f;
    look.pitch = look.pitch > 0.6f ? 0.6f : look.pitch < -0.3f ? -0.3f : look.pitch;
    if (fabsf(look.yaw) < 0.002f && fabsf(look.pitch) < 0.002f) { look.reach = 1.0f; look.lift = 0.0f; return; }
    const float c[3] = { h->pos.x, h->pos.y, h->pos.z + 4.5f };
    float ax = level_camera.pos[0] - c[0], ay = level_camera.pos[1] - c[1], l = sqrtf(ax * ax + ay * ay);
    if (l < 0.1f) return;
    ax /= l; ay /= l;                                    /* from the hero to the camera, level */
    /* a wall between: first higher over him, up to 1.2 more (reported: "above him instead" of close to him), only then nearer */
    float want = 0.0f, best = -1.0f;
    for (int step = 0; step <= 8; step++) {
        float tt = look_place(c, ax, ay, look.pitch + 0.15f * (float)step, NULL);
        if (tt > best + 0.05f) { best = tt; want = 0.15f * (float)step; }
        if (tt >= 0.8f) break;
    }
    look.lift += (want - look.lift) * (1.0f - expf((want > look.lift ? -6.0f : -2.0f) * dt));   /* (up quickly, down gently) */
    float far = 1.0f, t = look_place(c, ax, ay, look.pitch + look.lift, &far), d[3];
    for (int i = 0; i < 3; i++) d[i] = level_shown.pos[i] - c[i];
    if (t * far < 2.0f) t = far > 2.0f ? 2.0f / far : 1.0f;
    look.reach = t < look.reach ? t : look.reach + (t - look.reach) * (1.0f - expf(-5.0f * dt));      /* in at once, out gently */
    for (int i = 0; i < 3; i++) {
        level_shown.pos[i] = c[i] + d[i] * look.reach;
        level_shown.target[i] = c[i] + (level_shown.target[i] - c[i]) * look.reach;      /* (near him it looks at him) */
    }
}

void level_mark_on_screen(void)
{
    const GameCamera *c = &level_shown;
    float f[3], r[3], u[3], near_z, far_z;
    for (int i = 0; i < 3; i++) f[i] = c->target[i] - c->pos[i];
    float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), flat = sqrtf(f[0] * f[0] + f[1] * f[1]);
    if (l < 1e-4f || flat < 1e-4f) return;
    for (int i = 0; i < 3; i++) f[i] /= l;
    r[0] = f[1] * l / flat; r[1] = -f[0] * l / flat; r[2] = 0.0f;
    u[0] = r[1] * f[2]; u[1] = -r[0] * f[2]; u[2] = r[0] * f[1] - r[1] * f[0];
    gcfg_clip_planes(&near_z, &far_z);
    float fov = c->fov > 5.0f && c->fov < 150.0f ? c->fov : 45.0f;
    float ty = tanf(fov * 0.5f * 3.14159265f / 180.0f), tx = ty * level_view_aspect;
    View v;
    for (int i = 0; i < 3; i++) {
        v.plane[0][i] = f[i] * tx + r[i];
        v.plane[1][i] = f[i] * tx - r[i];
        v.plane[2][i] = f[i] * ty + u[i];
        v.plane[3][i] = f[i] * ty - u[i];
        v.plane[4][i] = -f[i];
    }
    for (int k = 0; k < 5; k++)
        v.plane[k][3] = -(v.plane[k][0] * c->pos[0] + v.plane[k][1] * c->pos[1] + v.plane[k][2] * c->pos[2]) + (k == 4 ? far_z : 0.0f);
    /* (all types, as world_foreach; the box lies in the object's collision part, which is asked for ahead as well) */
    for (int t = 0; t < 32; t++) {
        Obj **o;
        int n = world.lists[t] ? world_row(t, &o) : 0;
        if (n < 0) { world_foreach(1u << t, mark_one, &v); continue; }
        for (int i = 0; i < n; i++) {
            if (i + 8 < n) { __builtin_prefetch(o[i + 8]); __builtin_prefetch(&o[i + 8]->coll); }
            const CollObj *k = i + 4 >= n ? NULL : t == OBJT_PARTICLE ? &((const PfxObj *)o[i + 4])->coll : o[i + 4]->coll;
            if (k) { __builtin_prefetch(k->bound.box_min); __builtin_prefetch(k->bound.box_max); __builtin_prefetch(&k->node); }
            mark_one(o[i], &v);
        }
    }
}

/* the end of ClGameModePlay::tick (0x7c9f5): the film PlayFMV asked for, then message 0 (1) to
 * the object that asked */
static void mid_game_film(void)
{
    if (!bard_mid_film[0]) return;
    if (level_film_hook) {
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(1);
        level_film_hook(bard_mid_film, gcfg_fmv_played(bard_mid_film));
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(0);
    }
    gcfg_set_fmv_played(bard_mid_film);
    bard_mid_film[0] = 0;
    if (bard_mid_film_obj) msg_defer_simple(MSG_TRIGGER, bard_mid_film_obj, NULL, 1);
    msg_handle_deferred();
}

int level_frame(const LevelPad *pad, float delta_ms)
{
    if (!music.bank_ready) music_bank_ready(1);     /* tick 0x7c340: 0xc3180(1) once the level runs */
    pad_prev = pad_now;
    pad_now = *pad;
    /* ClClock::tick (the parts the game code reads) */
    float real_dt = (delta_ms <= 100.0f ? delta_ms : 100.0f) * 0.001f;
    delta_ms = clk_tick(delta_ms <= 100.0f ? delta_ms : 100.0f);
    float dt = (delta_ms <= 100.0f ? delta_ms : 100.0f) * 0.001f;
    level_time += dt;
    actor_clock = level_time;
    clock_mission_milli += delta_ms <= 100.0f ? delta_ms : 100.0f;
    int status = world_status;
    if (!level_play.paused && !level_play.dead) {
        status = world_update(delta_ms);
        survival_tick(dt);
        /* the frame's drawing sets the view up (0xe3060): the field of view the cameras and cinematics want is the one seen */
        if (level_camera.fov_want > 0.0f) level_camera.fov = level_camera.fov_want;
        look_round(real_dt);
        if (level_view_from[6] > 0.0f) {
            memcpy(level_shown.pos, level_view_from, 12);
            memcpy(level_shown.target, level_view_from + 3, 12);
            level_shown.fov = level_view_from[6];
            level_shown.sector = camera_floor_sector_at(level_shown.pos);
        } else if (vcam.on) {                           /* (Versus' own camera: what is seen from where the game's camera is, at the first hero) */
            level_shown.sector = level_camera.sector;
        } else if (memcmp(level_shown.pos, level_camera.pos, 12) != 0 && level_camera.sector >= 0) {
            /* (the port's look round: the sector across a portal between the camera and the view, as the camera's own) */
            float d[4] = { level_shown.pos[0] - level_camera.pos[0], level_shown.pos[1] - level_camera.pos[1], level_shown.pos[2] - level_camera.pos[2], 0.0f };
            int s = world_portal_sector(level_camera.sector, level_camera.pos, d);
            level_shown.sector = s >= 0 ? s : level_camera.sector;
        }
        level_mark_on_screen();
    } else if (level_play.dead) look_round(real_dt);
    {   /* ClGameSound 0xc4090: the time, the listener (the camera), the player, then ClSound::tick */
        const Obj *h = world.player;
        float at[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        if (h) { at[0] = h->pos.x; at[1] = h->pos.y; at[2] = h->pos.z; }
        sound_ears_n = 0;                           /* (port: the other heroes hear too) */
        for (int k = 0; k < second_count && sound_ears_n < 3; k++) {
            const Obj *o = second_heroes[k];
            if (!o) continue;
            float *e = sound_ears[sound_ears_n++];
            e[0] = o->pos.x; e[1] = o->pos.y; e[2] = o->pos.z; e[3] = 1.0f;
        }
        sound_game_tick(dt, h ? at : NULL, level_shown.target, level_shown.pos);
    }
    hud_tick(dt);                   /* ClHud::tick 0xcfc50: every frame, paused or not */
    level_frames++;
    FeInput in;
    memset(&in, 0, sizeof in);
    for (int b2 = 0; b2 < 32; b2++) {
        uint32_t bit = 1u << b2;
        int now = (pad_now.pad_buttons & bit) != 0, was = (pad_prev.pad_buttons & bit) != 0;
        if (now) in.held |= bit;
        if (now && !was) in.pressed |= in.repeat |= bit;
        if (!now && was) in.released |= bit;
    }
    in.accept = (in.pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
    in.back = (in.pressed & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) != 0;
    in.any = in.pressed != 0;
    in.connected = pad_now.connected;
    in.dt = dt;
    int dead = level_play.dead;
    if (fe_play_frame(&level_play, &in, status, 0)) return 1;
    if (level_play.dead && !dead) {                 /* the hero's death (0x7c340): its music alone, in a big room */
        music_play_death();
        sound_set_dfx(4, 0.1f);
    }
    mid_game_film();
    return 0;
}

void level_end(void)
{
    fe_level_end(&level_play, &level_start_info);   /* ClGameModePlay::exit's decisions */
    /* then its teardown: ResetAll, the sound's reset, ClMemory::reset (world_unload_level) -
     * not when the shop or the options screen was asked for from the level (modes 10 / 5: the
     * level stays as it is, exit only pushes the effects volume and closes the death film) */
    if (level_play.next == FE_BUY || level_play.next == FE_OPTIONS) return;
    music_end();                    /* endStreams 0xc3030 */
    world_unload_level();
    player_camera = NULL;
    memset(&level_camera, 0, sizeof level_camera);
}
