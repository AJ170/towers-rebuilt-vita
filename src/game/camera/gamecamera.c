/* ClGameCameraObj: the player camera (see camera.h for the addresses).
 *
 * Each frame (update) the current module solves the camera position and look-at point, or
 * the transition to a new module blends them; the shake moves the look-at point; the heading
 * and the camera's sector follow. The special views (a fellowship member's death, the
 * player's death) save the current camera on a small stack, switch to their own module and
 * restore the saved one when they end (forceTerminateIfDynamic).
 *
 * Xbox vs PS2 (the port follows the Xbox): the Xbox object is smaller (the transition at
 * +0xb0, PS2 +0xc0; the special views' flag +0x18b, PS2 +0x1c3) and its player death view
 * leaves the camera where it is (the PS2 one circles the player).
 */
#include "camera.h"
#include "world/object.h"
#include "world/collision.h"
#include "world/brain.h"
#include "world/sectors.h"   /* world_portal_hit_t (walk_sector_to_camera) */

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f
#define TWO_PI_F 6.28318548f   /* (Xbox statics 0x420704 / 0x42499c, set at start-up) */

CamModule cam_player_module, cam_player_death_module, cam_fellowship_death_module;
GameCamera *player_camera;
Obj *camera_player;
CamModule *cam_stack[8];
int cam_stack_pos;
float cam_death_spin = TWO_PI_F;
float cam_default_fov = TWO_PI_F;
CameraHooks camera_hooks;

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

/* 0x67d20 */
static void cam_queue_initialize(GameCamera *c)
{
    c->q314 = 0;
    c->qread = 0;
    c->nqueued = 0;
    c->q31c = 0;
    for (int i = 0; i < 32; i++) {
        c->queue[i].cam = NULL;
        c->queue[i].sector = -1;
        c->queue[i].i8 = 0;
    }
}

/* 0x68cd0: the oldest waiting activation; 0 = none */
static int cam_queue_pop(GameCamera *c, CameraObj **cam, int32_t *sector)
{
    if (!c->nqueued) return 0;
    *cam = c->queue[c->qread].cam;
    *sector = c->queue[c->qread].sector;
    if (++c->qread > 0x1f) c->qread = 0;
    c->nqueued--;
    return 1;
}

void game_camera_construct(GameCamera *c)                                   /* 0x68700 */
{
    c->sector = -1;
    c->bard_sector = -1;
    c->dbg8d = 0;
    c->dbg8e = 0;
    cam_transition_initialize(&c->trans);
    c->bard = 0;
    c->solved = 0;
    c->b188 = 0;
    c->fade_mode = 2;
}

int camera_floor_sector_at(const float pos[4])
{
    CollArg a;
    memset(&a, 0, sizeof a);
    v4cpy(a.start, pos);
    a.end[0] = pos[0];
    a.end[1] = pos[1];
    a.end[2] = pos[2] - 1000.0f;
    a.end[3] = 1.0f;
    a.dir[2] = -1000.0f;
    a.dir[3] = 1.0f;
    a.coll_mask = 0xffffffffu;
    if (coll_world) world_point_collision(coll_world, &a);
    return (a.flags & 1) ? a.sector : 0;
}

void game_camera_find_floor_sector(GameCamera *c)                           /* 0x68410 */
{
    c->sector = camera_floor_sector_at(c->pos);
}

void game_camera_initialize(GameCamera *c)                                  /* 0x68750 */
{
    Obj *pl = camera_player;
    CamModule *m = &cam_player_module;
    cam_module_initialize(m);
    cam_module_setup(m, CAM_PLAYER);
    m->sector = 0;
    c->module = m;
    c->target[0] = pl->pos.x;
    c->target[1] = pl->pos.y;
    c->target[2] = pl->pos.z + 5.0f;
    c->target[3] = 2.0f;                       /* (the player's w + 1) */
    cam_orbit_point(c->target, m->p.min_follow, PI_F + pl->rot.z, c->pos);
    cam_module_set_current_pos(m, c->pos);
    cam_module_set_current_target(m, c->target);
    c->fov_want = m->p.fov;
    game_camera_find_floor_sector(c);
    v4cpy(c->prev_pos, c->pos);
    v4cpy(c->prev_target, c->target);
    c->bard = 0;
    cam_shake_initialize();
    memset(cam_stack, 0, sizeof cam_stack);
    c->solved = 0;
    c->b188 = 0;
    c->allow_hero_cam = 1;
    c->enabled = 1;
    c->allow_arrow_cam = 0;
    cam_stack_pos = 0;
    cam_queue_initialize(c);
}

void game_camera_trigger_shake(GameCamera *c)                               /* 0x685e0 */
{
    CamModule *m = c->module;
    if (!m || !(0.0f < m->p.shake_master)) return;
    CamShake *s = &cam_shake;
    s->next_master = m->p.shake_master;
    s->next_frames = (int32_t)m->p.shake_frames;
    s->next_max_frames = (int32_t)m->p.shake_max_frames;
    s->next_frequency = (int32_t)m->p.shake_frequency;
    s->next_amp[0] = m->p.shake_amp[0];
    s->next_amp[1] = m->p.shake_amp[1];
    s->next_amp[2] = m->p.shake_amp[2];
    cam_shake_trigger();
}

void game_camera_shaken_target(GameCamera *c, float out[4])                 /* 0x68660 */
{
    cam_shake_update();
    CamModule *m = c->module;
    if (m && (c->bard || m->p.ignore_shakes != 0)) {
        v4cpy(out, c->target);
        return;
    }
    for (int k = 0; k < 4; k++) out[k] = cam_shake.vec[k] + c->target[k];
}

int game_camera_module_type(const GameCamera *c)                            /* 0x67cf0 */
{
    return c->module ? c->module->type : -1;
}

/* the Xbox's heading helper (0x189f0) on the x87: the octant's sum and the x 2 pi / 8 at
 * extended precision, not rounded (the same steps as coll_services.c's b2w_heading) */
double cam_heading_x87(float p1, float p2)
{
    if (p2 == 0.0f && p1 == 0.0f) return 0.0;
    D a = p2 < 0.0f ? -(D)p2 : p2, b = p1 < 0.0f ? -(D)p1 : p1, h;
    int lt = a < b;
    if (0.0f < p2) {
        if (p1 <= 0.0f) h = lt ? a / b + 6.0 : (1.0 - b / a) + 7.0;
        else h = lt ? (1.0 - a / b) + 1.0 : b / a;
    } else if (p1 <= 0.0f) {
        h = lt ? (1.0 - a / b) + 5.0 : b / a + 4.0;
    } else {
        h = lt ? a / b + 2.0 : (1.0 - b / a) + 3.0;
    }
    return (D)TWO_PI_F * 0.125 * h;
}

void game_camera_save_current(GameCamera *c)                                /* 0x683a0 */
{
    if (c->trans.active && c->trans.to) cam_module_force_terminate_if_dynamic(c->trans.to);
    cam_module_force_terminate_if_dynamic(c->module);
    if (cam_stack_pos >= 8) return;
    CamModule *m = c->module;
    if (c->trans.active) {
        m = c->trans.to;
        game_camera_finish_transition(c);
    }
    cam_stack[cam_stack_pos++] = m;
}

void game_camera_restore_saved(GameCamera *c, int type, float duration, int sector)   /* 0x68d30 */
{
    if (!cam_stack_pos) return;
    CamModule *m = cam_stack[--cam_stack_pos];
    CameraObj *obj = m ? m->owner : NULL;
    if (obj) {
        obj->transition = type;
        obj->duration = duration;
        game_camera_activate(c, obj, sector);
    }
    cam_stack[cam_stack_pos] = NULL;
}

/* 0x67e50's end: the path and plane modules carry the sector to where the camera is - a path module from its path's first
 * point along its points (the first path of a spline module, else the first tread path) up to the first portal crossed or
 * the point nearest the camera (the distance to the camera grows again); the anchored module (3) from its anchor straight
 * to the camera, through every portal on the way (each time on from 0.01 past it) */
static void walk_sector_to_camera(GameCamera *c)
{
    const CamModule *m = c->module;
    if (!m || !camera_hooks.portal_sector) return;
    switch (m->type) {
    case CAM_BSPLINE: case CAM_TREAD: case CAM_DOUBLE_TREAD: case CAM_BSPLINE_LOCKED: case CAM_CLAMPED_BSPLINE: {
        const CamPath *p = &m->path[m->type == CAM_BSPLINE || m->type == CAM_BSPLINE_LOCKED || m->type == CAM_CLAMPED_BSPLINE ? 0 : 1];
        int n = p->count;
        if (n < 2) return;
        float best;
        {
            float d[3] = { c->prev_pos[0] - p->pts[0][0], c->prev_pos[1] - p->pts[0][1], c->prev_pos[2] - p->pts[0][2] };
            best = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        for (int i = 0; i + 1 < n && i < 31; i++) {
            const float *a = p->pts[i], *b = p->pts[i + 1];
            float dir[4] = { b[0] - a[0], b[1] - a[1], b[2] - a[2], b[3] - a[3] };
            int s = camera_hooks.portal_sector(c->sector, a, dir);
            if (s != -1) { c->sector = s; return; }
            float d[3] = { c->prev_pos[0] - b[0], c->prev_pos[1] - b[1], c->prev_pos[2] - b[2] };
            float now = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (best < now) return;
            best = now;
        }
        return;
    }
    case CAM_QUAD: {
        float at[4], dir[4];
        v4cpy(at, m->anchor);
        for (int k = 0; k < 4; k++) dir[k] = c->pos[k] - at[k];
        for (int guard = 0; guard < 64; guard++) {
            int s = camera_hooks.portal_sector(c->sector, at, dir);
            if (s == -1) return;
            c->sector = s;
            float f = world_portal_hit_t + 0.01f;      /* 0x1702fc */
            for (int k = 0; k < 4; k++) at[k] += dir[k] * f;
            for (int k = 0; k < 4; k++) dir[k] = c->pos[k] - at[k];
        }
        return;
    }
    default:
        return;
    }
}

/* 0x67e50: the transition's destination becomes the current module */
void game_camera_finish_transition(GameCamera *c)
{
    c->module = c->trans.to;
    c->fov_want = c->module->p.fov;
    /* (CYoGameData::updateDebugMenuPointers: the debug menu only) */
    float dummy;
    if (camera_hooks.clock_slow && camera_hooks.clock_slow(&dummy) && camera_hooks.clock_unslow)
        camera_hooks.clock_unslow();
    if (c->trans.type != 0) return;
    v4cpy(c->prev_pos, c->pos);
    v4cpy(c->prev_target, c->target);
    c->prev_heading = c->heading;
    c->sector = c->trans.sector < 0 ? c->module->sector : c->trans.sector;
    walk_sector_to_camera(c);
}

/* 0x67d60: the transition to a script camera */
static void game_camera_start_transition(GameCamera *c, CameraObj *cam, int sector)
{
    cam_transition_initialize(&c->trans);
    cam_transition_setup(&c->trans, cam->transition, cam->duration, c->module, &cam->module, sector);
    cam_transition_activate(&c->trans);
    if (cam->transition != 0) return;
    if (camera_hooks.camera_cut) camera_hooks.camera_cut(cam);   /* ClPlayer::cameraHasCut */
    if (!c->trans.done) return;
    if (c->trans.sector != -1) c->sector = c->trans.sector;
    v4cpy(c->pos, c->trans.pos);
    v4cpy(c->target, c->trans.target);
    c->fov_want = c->trans.fov;
}

void game_camera_activate(GameCamera *c, CameraObj *cam, int sector)        /* 0x68a60 */
{
    if (!cam) return;
    CamModule *m = &cam->module;
    if (!c->trans.active) {
        if (m == c->module) return;
    } else {
        if (c->trans.to == m) return;
        v4cpy(c->pos, c->trans.pos);
        v4cpy(c->target, c->trans.target);
        game_camera_finish_transition(c);
        /* (the default module is set up again - as type 1 - where the blend had got to) */
        c->module = &cam_player_module;
        cam_module_setup(&cam_player_module, 1);
        cam_module_set_current_pos(&cam_player_module, c->pos);
        cam_module_set_current_target(&cam_player_module, c->target);
        cam_player_module.a4c = cam_default_fov;
        cam_player_module.sector = -1;
    }
    if (cam->obj) {   /* (the object's position at +0xf0) */
        cam->pos[0] = cam->obj->pos.x;
        cam->pos[1] = cam->obj->pos.y;
        cam->pos[2] = cam->obj->pos.z;
    }
    cam_module_set_current_pos(m, cam->pos);
    cam_module_set_current_target(m, cam->look_at);
    game_camera_start_transition(c, cam, sector);
    if (c->trans.type != 0) v4cpy(c->prev_pos, c->pos);
    v4cpy(c->pos, c->trans.pos);
    v4cpy(c->target, c->trans.target);
    c->fov_want = c->trans.fov;
    if (c->trans.type != 0) game_camera_check_sector_change(c);
    if (c->trans.done) game_camera_finish_transition(c);
}

void game_camera_check_sector_change(GameCamera *c)                         /* 0x684c0 */
{
    if (c->bard && camera_hooks.bard_sector) {
        int s = camera_hooks.bard_sector();
        if (s != c->bard_sector) {
            c->bard_sector = s;
            if (s != -1) c->sector = s;
            return;
        }
    }
    if (c->sector == -1) {
        game_camera_find_floor_sector(c);
        return;
    }
    if (!camera_hooks.portal_sector) return;
    float d[4];
    for (int k = 0; k < 4; k++) d[k] = c->pos[k] - c->prev_pos[k];
    int s = camera_hooks.portal_sector(c->sector, c->prev_pos, d);
    if (s != -1) c->sector = s;
}

void game_camera_update(GameCamera *c, float dt)                            /* 0x68dc0 */
{
    float phys;
    if (camera_hooks.clock_slow && camera_hooks.clock_slow(&phys)) dt = phys;
    v4cpy(c->prev_pos, c->pos);
    v4cpy(c->prev_target, c->target);
    c->prev_heading = c->heading;
    float p[4], t[4];
    v4cpy(p, c->pos);
    v4cpy(t, c->target);
    int solve = 1;
    if (c->trans.active) {
        cam_transition_update(&c->trans, dt);
        v4cpy(c->pos, c->trans.pos);
        v4cpy(c->target, c->trans.target);
        c->fov_want = c->trans.fov;
        if (c->trans.done) game_camera_finish_transition(c);
        if (c->trans.active) solve = 0;
    }
    if (solve) {
        float op[4], ot[4];
        if (cam_module_solve(c->module, p, t, op, ot, dt)) {
            v4cpy(c->pos, op);
            v4cpy(c->target, ot);
            if (c->sector == -1) game_camera_find_floor_sector(c);
            if (c->solved) {
                c->b188 = 1;
                c->solved = 0;
            }
            if (!c->b188) c->solved = 1;
        }
        if (c->module->p.fov != c->fov) c->fov_want = c->module->p.fov;
    }
    float st[4];
    game_camera_shaken_target(c, st);
    v4cpy(c->target, st);
    float dy = c->target[1] - c->pos[1];
    c->heading = (float)cam_heading_x87(-(c->target[0] - c->pos[0]), dy);
    game_camera_check_sector_change(c);
    CameraObj *q;
    int32_t qs;
    if (c->trans.done && c->nqueued && cam_queue_pop(c, &q, &qs)) game_camera_activate(c, q, qs);
    /* (ClCameraModule::draw 0x60960: the debug drawing of the paths) */
}

/* ---- the cinematics ---- */

/* the player module, set up as the cinematics' (type 0x10), from where the camera is. (The Xbox
 * also writes the position and the look-at point to two statics nothing reads: 0x4249a0,
 * 0x42125c.) */
void game_camera_activate_bard(GameCamera *c, int type, float duration, int camera_only)   /* 0x69760 */
{
    CamModule *m = &cam_player_module;
    if (c->trans.active) game_camera_finish_transition(c);
    if (!camera_only) game_camera_save_current(c);
    cam_module_initialize(m);
    cam_module_setup(m, 0x10);
    cam_module_set_current_pos(m, c->pos);
    cam_module_set_current_target(m, c->target);
    m->sector = -1;
    cam_transition_initialize(&c->trans);
    cam_transition_setup(&c->trans, type, duration, c->module, m, -1);
    cam_transition_activate(&c->trans);
    game_camera_finish_transition(c);
    v4cpy(c->pos, c->module->pos);
    v4cpy(c->target, c->module->target);
    c->solved = 0;
    c->b188 = 0;
    c->bard = 1;
    c->bard_sector = c->sector = camera_hooks.bard_sector ? camera_hooks.bard_sector() : -1;
    game_camera_update(c, 0.0f);
}

void game_camera_deactivate_bard(GameCamera *c, int type, float duration)   /* 0x68d90 */
{
    if (!camera_player) return;
    c->bard = 0;
    c->bard_sector = -1;
    game_camera_restore_saved(c, type, duration, -1);
    if (camera_hooks.bard_left) camera_hooks.bard_left();
}

/* ---- the special views ------------------------------------------------------------------ */

/* the switch to one of the camera's own modules, `m` (set up by the caller) */
static void game_camera_switch(GameCamera *c, CamModule *m, int type, float duration, int sector)
{
    if (c->trans.active) {
        v4cpy(c->pos, c->trans.pos);
        v4cpy(c->target, c->trans.target);
        game_camera_finish_transition(c);
    }
    cam_transition_initialize(&c->trans);
    cam_transition_setup(&c->trans, type, duration, c->module, m, sector);
    cam_transition_activate(&c->trans);
    if (c->trans.done) game_camera_finish_transition(c);
    game_camera_update(c, 0.0f);
}

/* 0x69130 (PS2 activatePlayerDeathCamera): the player has died at `at`. With the special views
 * off it is game over at once; while the player's brain has a target, only when nothing is
 * in the way between `at` and 30 above it. */
void game_camera_activate_player_death(GameCamera *c, int type, float duration, const float at[4])
{
    if (!c->enabled) {
        if (camera_hooks.game_over) camera_hooks.game_over();
        return;
    }
    if (camera_player && camera_player->brain && camera_player->brain->target) {
        float up[4] = { at[0], at[1], at[2] + 30.0f, at[3] + 1.0f };
        if (!cam_unblocked_both_ways(at, up)) return;
    }
    game_camera_save_current(c);
    CamModule *m = &cam_player_death_module;
    cam_module_initialize(m);
    cam_module_setup(m, CAM_PLAYER_DEATH);
    cam_module_set_current_pos(m, c->pos);
    cam_module_set_current_target(m, c->target);
    m->p.fov = 45.0f;
    m->sector = c->sector;
    game_camera_switch(c, m, type, duration, c->sector);
}

/* 0x695f0 (PS2 activateFellowshipDeathCamera): the view circling a dying member of the
 * fellowship (`who`) */
void game_camera_activate_fellowship_death(GameCamera *c, Obj *who, int type, float duration)
{
    if (!c->enabled) return;
    game_camera_save_current(c);
    CamModule *m = &cam_fellowship_death_module;
    cam_module_initialize(m);
    cam_module_setup(m, CAM_FELLOWSHIP_DEATH);
    cam_module_set_current_pos(m, c->pos);
    cam_module_set_current_target(m, c->target);
    m->p.fov = 45.0f;
    m->sector = -1;
    m->actor = who;
    game_camera_switch(c, m, type, duration, -1);
}

/* ---- the character code's hooks --------------------------------------------------------- */

/* actor_hooks.player_hurt_shake (CActor::applyDamage on the player: ClGameCameraObj 0x685e0) */
void camera_player_hurt_shake(void)
{
    if (player_camera) game_camera_trigger_shake(player_camera);
}

/* actor_hooks.death_camera (applyDamage, a type-2 character's death: 0x695f0 with a cut and
 * 1.5 s; the Xbox also passes the character's +0x480, which the view never reads) */
void camera_death_view(Obj *who)
{
    if (player_camera) game_camera_activate_fellowship_death(player_camera, who, 0, 1.5f);
}

/* the camera half of actor_hooks.player_death (CActor::Die on the player: 0x69130 with a cut,
 * no blend time, at the player's position) */
void camera_player_death_view(Obj *player)
{
    if (!player_camera) return;
    float at[4] = { player->pos.x, player->pos.y, player->pos.z, 1.0f };
    game_camera_activate_player_death(player_camera, 0, 0.0f, at);
}

/* the camera object now in charge (0x67d00): during a transition its destination's, else the
 * current module's (NULL: the player camera's own modules) */
CameraObj *game_camera_current_obj(const GameCamera *c)
{
    if (c->trans.active && c->trans.to) return c->trans.to->owner;
    return c->module ? c->module->owner : NULL;
}

/* initializeFrom (0x69070): straight to `cam` - activated, the transition finished, one
 * update of no time; its module's position and look-at point taken, the queue emptied */
void game_camera_initialize_from(GameCamera *c, CameraObj *cam, int sector)
{
    game_camera_activate(c, cam, sector);
    game_camera_finish_transition(c);
    game_camera_update(c, 0.0f);
    v4cpy(c->pos, c->module->pos);
    v4cpy(c->target, c->module->target);
    c->solved = 0;
    c->b188 = 0;
    cam_queue_initialize(c);
}
