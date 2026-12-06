/* ClConstraintFunctions: the camera solvers (PS2 0x188c50-0x191530, Xbox 0x63230-0x67340), the
 * per-type default parameters (saDefaultCameraParams) and the solver table.
 *
 * Each solver takes the camera position and look-at point the previous one left and returns
 * its own (0 = no change). All 34 are ported (follow.c, views in this file, locks.c, path.c,
 * special.c); a NULL entry would leave the camera where the earlier solvers put it.
 */
#include "camera.h"
#include "world/object.h"

#include <string.h>

typedef double D;

/* saDefaultCameraParams (Xbox 0x19ca48, PS2 0x3453f0): the same set for every type but the
 * player camera's */
#define CAM_STD { 12.5f, 7.5f, 45.0f, 2.0f, 2.0f, 2.0f, 2.0f, 6.0f, 15.0f, 20.0f, 4.0f, 4.0f, 10.0f, \
                  0.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0, 0 }
const CamParams cam_default_params[CAM_MODULE_TYPES] = {
    { 12.0f, 9.0f, 45.0f, 2.0f, 4.0f, 2.0f, 2.0f, 3.0f, 6.0f, 20.0f, 4.0f, 4.0f, 10.0f,
      0.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, 0.0f, 0.5f, 1.0f, 0, 0, 0, 0 },
    CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD,
    CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD, CAM_STD,
    CAM_STD,
};

/* the death views' start: the fader goes to black (ClFader::setColor 0x3ebe0 on the player
 * camera's fader) and the death FMV plays over the game */
static void death_begin(float fade_speed, int player)
{
    GameCamera *c = player_camera;
    c->fade_speed = fade_speed;
    c->fade_a = 1.0f;
    c->fade_mode = 3;
    c->fade_rgb[0] = c->fade_rgb[1] = c->fade_rgb[2] = 0;
    if (camera_hooks.death_fx_begin) camera_hooks.death_fx_begin(player);
}

/* the view's end: back to the saved camera, the fader off, and the mission is lost */
static void death_end(CamModule *m)
{
    cam_module_force_terminate_if_dynamic(m);
    player_camera->fade_mode = 2;
    if (camera_hooks.game_over) camera_hooks.game_over();
}

/* solvePlayerDeathCam (Xbox 0x64d40, PS2 0x18cf10). The Xbox works out the PS2's circling
 * position (3 from the player, turning 2 x 2 pi over the view, rising 6 (t + 1)) and then
 * returns the camera it was given: the camera stays where the player died. Over the view the
 * FMV fades in and the clock slows from 0.5 to 0. */
static int solve_player_death(const float pos[4], const float target[4], float out_pos[4],
                              float out_target[4], float dt, CamModule *m)
{
    float t = m->timer, d = m->duration;
    if (m->terminated) return 0;
    float f = t / d;
    if (t == 0.0f) death_begin(0.1f, 1);
    if (camera_hooks.death_fx_amount) camera_hooks.death_fx_amount(f);
    memcpy(out_target, target, 16);
    memcpy(out_pos, pos, 16);
    if (camera_hooks.clock_slow_multiplier) camera_hooks.clock_slow_multiplier(0.5f - f * 0.5f);
    m->timer = t + dt;
    if ((D)t + dt > d) death_end(m);
    return 1;
}

/* solveFellowshipDeath (Xbox 0x654a0, PS2 0x18bc30): circle the dying member once, 1 out and
 * 15 up, looking at it */
static int solve_fellowship_death(const float pos[4], const float target[4], float out_pos[4],
                                  float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target;
    Obj *a = m->actor;
    if (!a) return 0;
    float t = m->timer, d = m->duration;
    if (m->terminated) return 0;
    float f = t / d;
    if (t == 0.0f) death_begin(0.2f, 0);
    if (camera_hooks.death_fx_amount) camera_hooks.death_fx_amount(f);
    float c[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f };
    memcpy(out_target, c, 16);
    float o[4];
    cam_orbit_point(c, 1.0f, (float)((D)cam_death_spin * f * 2.0), o);
    out_pos[0] = o[0];
    out_pos[1] = o[1];
    out_pos[2] = o[2] + 15.0f;
    out_pos[3] = o[3] + 1.0f;
    m->timer = t + dt;
    if ((D)t + dt > d) death_end(m);
    return 1;
}

/* follow.c: the player camera's */
int cam_solve_view_target(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_stay_back(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_stay_close(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_cam_height(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_get_behind(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_user_camera(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_world_collide(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_unobstructed(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_frame_combatants(const float *, const float *, float *, float *, float, CamModule *);
/* views.c */
int cam_solve_anchor_position(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_anchor_look_at(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_target_frame_height(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_target_frame_height_no_fov(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_circle_target(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_hero_cam(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_battle_cam(const float *, const float *, float *, float *, float, CamModule *);
/* locks.c */
int cam_solve_prevent_gimbal_lock(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_prison_limits(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_view_direction_hard_lock(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_first_person_enemy(const float *, const float *, float *, float *, float, CamModule *);
/* path.c */
int cam_solve_constrained_to_bspline(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_clamped_to_bspline(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_constrained_to_quad(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_tread(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_double_tread(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_double_tread_timed(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_enemy_cam(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_boss_cam(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_arrow_cam(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_bard_camera(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_troll_cam(const float *, const float *, float *, float *, float, CamModule *);
int cam_solve_sharku_cam(const float *, const float *, float *, float *, float, CamModule *);

const CamSolveFn cam_solvers[CS_COUNT] = {
    [CS_VIEW_TARGET] = cam_solve_view_target,
    [CS_STAY_BACK] = cam_solve_stay_back,
    [CS_STAY_CLOSE] = cam_solve_stay_close,
    [CS_CAM_HEIGHT] = cam_solve_cam_height,
    [CS_GET_BEHIND] = cam_solve_get_behind,
    [CS_USER_CAMERA] = cam_solve_user_camera,
    [CS_WORLD_COLLIDE] = cam_solve_world_collide,
    [CS_UNOBSTRUCTED] = cam_solve_unobstructed,
    [CS_FRAME_COMBATANTS] = cam_solve_frame_combatants,
    [CS_ANCHOR_POSITION] = cam_solve_anchor_position,
    [CS_ANCHOR_LOOK_AT] = cam_solve_anchor_look_at,
    [CS_TARGET_FRAME_HEIGHT] = cam_solve_target_frame_height,
    [CS_TARGET_FRAME_HEIGHT_NO_FOV] = cam_solve_target_frame_height_no_fov,
    [CS_CIRCLE_TARGET] = cam_solve_circle_target,
    [CS_HERO_CAM] = cam_solve_hero_cam,
    [CS_BATTLE_CAM] = cam_solve_battle_cam,
    [CS_PREVENT_GIMBAL_LOCK] = cam_solve_prevent_gimbal_lock,
    [CS_PRISON_LIMITS] = cam_solve_prison_limits,
    [CS_VIEW_DIRECTION_HARD_LOCK] = cam_solve_view_direction_hard_lock,
    [CS_FIRST_PERSON_ENEMY] = cam_solve_first_person_enemy,
    [CS_CONSTRAINED_TO_BSPLINE] = cam_solve_constrained_to_bspline,
    [CS_CLAMPED_TO_BSPLINE] = cam_solve_clamped_to_bspline,
    [CS_CONSTRAINED_TO_QUAD] = cam_solve_constrained_to_quad,
    [CS_TREAD] = cam_solve_tread,
    [CS_DOUBLE_TREAD] = cam_solve_double_tread,
    [CS_DOUBLE_TREAD_TIMED] = cam_solve_double_tread_timed,
    [CS_PLAYER_DEATH] = solve_player_death,
    [CS_FELLOWSHIP_DEATH] = solve_fellowship_death,
    [CS_ENEMY_CAM] = cam_solve_enemy_cam,
    [CS_BOSS_CAM] = cam_solve_boss_cam,
    [CS_ARROW_CAM] = cam_solve_arrow_cam,
    [CS_BARD_CAMERA] = cam_solve_bard_camera,
    [CS_TROLL_CAM] = cam_solve_troll_cam,
    [CS_SHARKU_CAM] = cam_solve_sharku_cam,
};

/* the Xbox function of each solver (from setupConstraints, Xbox 0x60ad0 / PS2 0x185c70) */
const uint32_t cam_solver_xbox[CS_COUNT] = {
    [CS_VIEW_TARGET] = 0x63230, [CS_STAY_BACK] = 0x661f0, [CS_STAY_CLOSE] = 0x662b0,
    [CS_CAM_HEIGHT] = 0x63770, [CS_GET_BEHIND] = 0x660f0, [CS_USER_CAMERA] = 0x635d0,
    [CS_WORLD_COLLIDE] = 0x63360, [CS_UNOBSTRUCTED] = 0x63860, [CS_FRAME_COMBATANTS] = 0x66780,
    [CS_ANCHOR_POSITION] = 0x63c30, [CS_PRISON_LIMITS] = 0x641a0,
    [CS_TARGET_FRAME_HEIGHT] = 0x64ef0, [CS_TARGET_FRAME_HEIGHT_NO_FOV] = 0x65020,
    [CS_FIRST_PERSON_ENEMY] = 0x670e0, [CS_CONSTRAINED_TO_BSPLINE] = 0x63bc0,
    [CS_CONSTRAINED_TO_QUAD] = 0x63ae0, [CS_PREVENT_GIMBAL_LOCK] = 0x648b0,
    [CS_ANCHOR_LOOK_AT] = 0x63c90, [CS_TREAD] = 0x63cf0, [CS_DOUBLE_TREAD] = 0x63db0,
    [CS_ENEMY_CAM] = 0x66370, [CS_VIEW_DIRECTION_HARD_LOCK] = 0x64610,
    [CS_DOUBLE_TREAD_TIMED] = 0x63e90, [CS_BATTLE_CAM] = 0x65170, [CS_BOSS_CAM] = 0x66580,
    [CS_CLAMPED_TO_BSPLINE] = 0x657e0, [CS_TROLL_CAM] = 0x65920, [CS_SHARKU_CAM] = 0x67340,
    [CS_BARD_CAMERA] = 0x640d0, [CS_CIRCLE_TARGET] = 0x64c10, [CS_PLAYER_DEATH] = 0x64d40,
    [CS_HERO_CAM] = 0x65270, [CS_FELLOWSHIP_DEATH] = 0x654a0, [CS_ARROW_CAM] = 0x655f0,
};
