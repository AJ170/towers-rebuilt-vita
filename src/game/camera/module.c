/* ClCameraUtils, ClCameraModule and ClCameraTransition (see camera.h for the addresses).
 *
 * A module is one way of placing the camera: setupConstraints gives each type its list of
 * solvers (ClConstraintFunctions::solve*), solveConstraints runs them in order, each one taking
 * the previous one's camera position and look-at point. A transition blends the camera from
 * one module to another (a cut, a cosine or a linear blend) while both keep solving.
 */
#include "camera.h"
#include "world/object.h"
#include "world/collision.h"
#include "world/brain.h"

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f   /* (Xbox 0x17245c / 0x172364) */

/* ---- ClCameraUtils ---------------------------------------------------------------------- */

float cam_len3(const float v[3])
{
    float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    return sqrtf((x + y) + z);
}

float cam_lerp(float a, float b, float t)                                  /* 0x62be0 */
{
    return (float)((1.0 - (D)t) * a + (D)b * t);
}

float cam_cosine_interpolate(float a, float b, float t)                    /* 0x62c00 */
{
    D f = (1.0 - cos((D)PI_F * t)) * 0.5;
    return (float)((1.0 - f) * a + f * b);
}

void cam_vector_lerp(const float a[4], const float b[4], float t, float out[4])   /* 0x62c30 */
{
    if (t > 1.0f) t = 1.0f;   /* (a not-a-number stays) */
    D f = 1.0 - (D)t;
    float r0 = (float)(f * a[0] + (D)t * b[0]);
    float r1 = (float)(f * a[1] + (D)t * b[1]);
    float r2 = (float)(f * a[2] + (D)t * b[2]);
    out[0] = r0; out[1] = r1; out[2] = r2; out[3] = 1.0f;
}

/* 0x62cb0: the first component uses 1 - f as the x87 holds it, the other two the float it
 * stored */
void cam_vector_cosine_interpolate(const float a[4], const float b[4], float t, float out[4])
{
    D f = (1.0 - cos((D)PI_F * t)) * 0.5, g = 1.0 - f;
    float gf = (float)g;
    float r0 = (float)(g * a[0] + f * b[0]);
    float r1 = (float)((D)gf * a[1] + f * b[1]);
    float r2 = (float)((D)gf * a[2] + f * b[2]);
    out[0] = r0; out[1] = r1; out[2] = r2; out[3] = 1.0f;
}

/* 0x62d30: nothing between a and b, tested from both ends (isPointCollisionAll, object types
 * 1, 3 and 7) */
int cam_unblocked_both_ways(const float a[4], const float b[4])
{
    if (!coll_world) return 1;
    for (int pass = 0; pass < 2; pass++) {
        const float *s = pass ? b : a, *e = pass ? a : b;
        CollArg arg;
        memset(&arg, 0, sizeof arg);
        for (int k = 0; k < 4; k++) {
            arg.start[k] = s[k];
            arg.end[k] = e[k];
            arg.dir[k] = e[k] - s[k];
        }
        arg.type_mask = 0x8a;
        world_point_collision_all(coll_world, &arg);
        if (arg.flags & 1) return 0;
    }
    return 1;
}

void cam_normalize3_d3dx(float v[3])                                       /* 0xff0c2 */
{
    float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    float lsq = (x + y) + z;
    D d = (D)lsq - 1.0;
    if (-9.99999975e-06f <= d && d <= 9.99999975e-06f) return;
    if (lsq > 9.99999944e-11f) {
        float s = (float)sqrt((D)lsq);
        D rinv = 1.0 / s;               /* (z by the x87's reciprocal, x and y by the float) */
        float inv = (float)rinv;
        v[2] = (float)(rinv * v[2]);
        v[1] = (float)((D)inv * v[1]);
        v[0] = (float)((D)inv * v[0]);
    } else {
        v[0] = v[1] = v[2] = 0.0f;
    }
}

/* ---- ClCameraModule --------------------------------------------------------------------- */

void cam_module_set_current_pos(CamModule *m, const float p[4])             /* 0x60750 */
{
    memcpy(m->pos, p, sizeof m->pos);
}

void cam_module_set_current_target(CamModule *m, const float p[4])          /* 0x67cc0 */
{
    memcpy(m->target, p, sizeof m->target);
}

static void cam_constraint_initialize(CamConstraint *c) { c->solver = -1; }   /* 0x60060 */

void cam_module_initialize(CamModule *m)                                    /* 0x60a00 */
{
    for (int i = 0; i < 16; i++) cam_constraint_initialize(&m->cons[i]);
    m->ncons = 0;
    cam_path_initialize(&m->path[0]);
    cam_plane_initialize(&m->plane);
    cam_path_initialize(&m->path[1]);
    cam_path_initialize(&m->path[2]);
    m->a4c = 0.0f;
    m->pitch = m->yaw = 0.0f;
    m->sector = 0;
    m->a60 = 0;
    m->enemy = NULL;
    m->a64 = 0;
    m->a6c = 0;
    m->af8 = 0;
    m->owner = NULL;
    m->actor = NULL;
    m->b4 = 0;
    m->arrow = NULL;
    m->terminated = 0;
    m->timer = 0.0f;
    m->duration = 0.0f;
    m->afc = 20.0f;
    m->b00 = 30.0f;
    m->b04 = 12.0f;
}

void cam_module_setup(CamModule *m, int type)                               /* 0x60e40 */
{
    m->type = type;
    m->terminated = 0;
    m->timer = 0.0f;
    m->duration = 0.0f;
    for (int i = 0; i < 16; i++) cam_constraint_initialize(&m->cons[i]);
    m->ncons = 0;
    cam_module_setup_constraints(m);
    cam_module_setup_params(m);
}

void cam_module_setup_params(CamModule *m)                                  /* 0x600a0 */
{
    m->p = cam_default_params[m->type];
    switch (m->type) {
    case CAM_CIRCLE_TARGET:
        m->heading = camera_player ? (float)((D)camera_player->rot.z - (D)PI_F * 0.5f) : 0.0f;
        /* fall through */
    case CAM_PLAYER_DEATH:
    case CAM_FELLOWSHIP_DEATH:
        m->duration = 10.0f;
        m->timer = 0.0f;
        break;
    case CAM_HERO:
        m->timer = 0.0f;
        m->duration = 4.0f;
        /* the player's brain's target, if it is a hero (+0x124 bit 9) */
        m->actor = camera_player && camera_player->brain ? camera_player->brain->target : NULL;
        if (m->actor && !(m->actor->flags114 & OBJ_IS_ACTOR)) m->actor = NULL;
        break;
    case CAM_ARROW:
        m->duration = 5.0f;
        /* fall through */
    case CAM_DOUBLE_TREAD_TIMED:
        m->timer = 0.0f;
        break;
    default:
        break;
    }
}

static void cam_add(CamModule *m, int solver)                               /* 0x60780 */
{
    if (m->ncons < 16) m->cons[m->ncons++].solver = solver;
}

void cam_module_setup_constraints(CamModule *m)                             /* 0x60ad0 */
{
    static const signed char lists[CAM_MODULE_TYPES][11] = {
        [CAM_PLAYER] = { CS_VIEW_TARGET, CS_STAY_BACK, CS_STAY_CLOSE, CS_CAM_HEIGHT, CS_GET_BEHIND,
                         CS_USER_CAMERA, CS_WORLD_COLLIDE, CS_UNOBSTRUCTED, CS_FRAME_COMBATANTS, -1 },
        [CAM_PRISON] = { CS_VIEW_TARGET, CS_ANCHOR_POSITION, CS_PRISON_LIMITS, CS_TARGET_FRAME_HEIGHT,
                         CS_TARGET_FRAME_HEIGHT_NO_FOV, CS_FIRST_PERSON_ENEMY, CS_FRAME_COMBATANTS, -1 },
        [CAM_BSPLINE] = { CS_VIEW_TARGET, CS_STAY_CLOSE, CS_STAY_BACK, CS_CONSTRAINED_TO_BSPLINE,
                          CS_FRAME_COMBATANTS, -1 },
        [CAM_QUAD] = { CS_VIEW_TARGET, CS_STAY_BACK, CS_STAY_CLOSE, CS_CONSTRAINED_TO_QUAD,
                       CS_PREVENT_GIMBAL_LOCK, CS_FRAME_COMBATANTS, -1 },
        [CAM_ANCHORED] = { CS_ANCHOR_POSITION, CS_ANCHOR_LOOK_AT, -1 },
        [CAM_TREAD] = { CS_VIEW_TARGET, CS_TREAD, CS_FRAME_COMBATANTS, -1 },
        [CAM_DOUBLE_TREAD] = { CS_DOUBLE_TREAD, -1 },
        [CAM_ENEMY] = { CS_ENEMY_CAM, CS_FRAME_COMBATANTS, -1 },
        [CAM_QUAD_LOCKED] = { CS_CONSTRAINED_TO_QUAD, CS_VIEW_DIRECTION_HARD_LOCK, CS_CONSTRAINED_TO_QUAD,
                              CS_PREVENT_GIMBAL_LOCK, CS_FRAME_COMBATANTS, -1 },
        [CAM_BSPLINE_LOCKED] = { CS_VIEW_DIRECTION_HARD_LOCK, CS_CONSTRAINED_TO_BSPLINE,
                                 CS_PREVENT_GIMBAL_LOCK, CS_FRAME_COMBATANTS, -1 },
        [CAM_DOUBLE_TREAD_TIMED] = { CS_DOUBLE_TREAD_TIMED, -1 },
        [CAM_BATTLE] = { CS_CONSTRAINED_TO_QUAD, CS_PREVENT_GIMBAL_LOCK, CS_VIEW_TARGET, CS_STAY_BACK,
                         CS_STAY_CLOSE, CS_CAM_HEIGHT, CS_GET_BEHIND, CS_BATTLE_CAM, CS_USER_CAMERA,
                         CS_FRAME_COMBATANTS, -1 },
        [CAM_BOSS] = { CS_BOSS_CAM, CS_FRAME_COMBATANTS, -1 },
        [CAM_CLAMPED_BSPLINE] = { CS_VIEW_TARGET, CS_FRAME_COMBATANTS, CS_CLAMPED_TO_BSPLINE, -1 },
        [CAM_TROLL] = { CS_TROLL_CAM, CS_TROLL_CAM, CS_FRAME_COMBATANTS, CS_PREVENT_GIMBAL_LOCK, -1 },
        [CAM_SHARKU] = { CS_SHARKU_CAM, CS_SHARKU_CAM, CS_FRAME_COMBATANTS, CS_PREVENT_GIMBAL_LOCK, -1 },
        [CAM_BARD] = { CS_BARD_CAMERA, -1 },
        [CAM_CIRCLE_TARGET] = { CS_CIRCLE_TARGET, -1 },
        [CAM_PLAYER_DEATH] = { CS_PLAYER_DEATH, -1 },
        [CAM_HERO] = { CS_HERO_CAM, -1 },
        [CAM_FELLOWSHIP_DEATH] = { CS_FELLOWSHIP_DEATH, -1 },
        [CAM_ARROW] = { CS_ARROW_CAM, -1 },
    };
    if (m->type < 0 || m->type >= CAM_MODULE_TYPES) return;
    for (int i = 0; i < 11 && lists[m->type][i] >= 0; i++) cam_add(m, lists[m->type][i]);
}

/* 0x60710: a dynamic module (the timed views) ends once: the saved camera comes back over
 * 1.5 s and the clock runs at its normal speed again */
void cam_module_force_terminate_if_dynamic(CamModule *m)
{
    if (m->terminated) return;
    if (m->type != CAM_DOUBLE_TREAD_TIMED && (m->type < CAM_CIRCLE_TARGET || m->type > CAM_ARROW))
        return;
    m->terminated = 1;
    if (m->type == CAM_DOUBLE_TREAD_TIMED) return;
    game_camera_restore_saved(player_camera, 1, 1.5f, -1);
    if (camera_hooks.clock_unslow) camera_hooks.clock_unslow();
}

/* the point at `heading` on the circle of radius r round c (Xbox 0xb6090: a z rotation of
 * (0, 1, 0), times r, plus c; z = c's, w = 1) */
static void cam_orbit(const float c[4], float r, float heading, float out[4])
{
    float s = (float)sin((D)heading), co = (float)cos((D)heading);
    float x = (float)((D)-s * r + c[0]), y = (float)((D)co * r + c[1]), z = c[2];
    out[0] = x; out[1] = y; out[2] = z; out[3] = 1.0f;
}
void cam_orbit_point(const float c[4], float r, float heading, float out[4])
{
    cam_orbit(c, r, heading, out);
}

/* the camera's sector after moving from p to q (ClWorld::isPortalCollision from `sector`) */
static void cam_track_sector(int32_t *sector, const float p[4], const float q[4])
{
    if (!camera_hooks.portal_sector) return;
    float d[4] = { q[0] - p[0], q[1] - p[1], q[2] - p[2], q[3] - p[3] };
    int s = camera_hooks.portal_sector(*sector, p, d);
    if (s != -1) *sector = s;
}

static int cam_run(int solver, const float *pos, const float *tgt, float *op, float *ot, float dt,
                   CamModule *m)
{
    CamSolveFn f = solver >= 0 && solver < CS_COUNT ? cam_solvers[solver] : NULL;
    return f ? f(pos, tgt, op, ot, dt, m) : 0;
}

/* 0x60190: the module's first placement, without blending (types 0, 1 and 5; the others keep
 * what they have) */
void cam_module_cut_to(CamModule *m)
{
    float op[4], ot[4];
    if (m->type == CAM_PLAYER) {
        Obj *pl = camera_player;
        if (!pl) return;
        m->target[0] = pl->pos.x; m->target[1] = pl->pos.y;
        m->target[2] = pl->pos.z; m->target[3] = 1.0f;
        float up[4] = { 0.0f, 0.0f, m->p.height, 1.0f };
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = m->target[k] + up[k];
        memcpy(m->pos, c, sizeof c);
        cam_orbit(c, 1.0f, (float)((D)pl->rot.z + PI_F), m->pos);
    } else if (m->type == CAM_PRISON || m->type == CAM_TREAD) {
        float before[4];
        memcpy(m->pos, m->anchor, sizeof m->pos);
        memcpy(before, m->pos, sizeof before);
        Obj *pl = camera_player;
        m->target[0] = pl->pos.x; m->target[1] = pl->pos.y;
        m->target[2] = (float)((D)pl->pos.z + 7.0f);
        m->target[3] = 2.0f;
        static const int prison[] = { CS_VIEW_TARGET, CS_PRISON_LIMITS, CS_TARGET_FRAME_HEIGHT_NO_FOV };
        static const int tread[] = { CS_VIEW_TARGET, CS_TREAD };
        const int *list = m->type == CAM_PRISON ? prison : tread;
        int n = m->type == CAM_PRISON ? 3 : 2;
        for (int i = 0; i < n; i++)
            if (cam_run(list[i], m->pos, m->target, op, ot, 1.0f, m)) {
                memcpy(m->pos, op, sizeof op);
                memcpy(m->target, ot, sizeof ot);
            }
        cam_track_sector(&m->sector, before, m->pos);
    }
}

/* 0x607c0: every solver in turn, each from the last one's result; the result is kept as the
 * module's current position / look-at point */
int cam_module_solve(CamModule *m, const float pos[4], const float target[4], float out_pos[4],
                     float out_target[4], float dt)
{
    float p[4], t[4], op[4], ot[4];
    memcpy(p, pos, sizeof p);
    memcpy(t, target, sizeof t);
    for (int i = 0; i < m->ncons; i++)
        if (cam_run(m->cons[i].solver, p, t, op, ot, dt, m)) {
            memcpy(p, op, sizeof p);
            memcpy(t, ot, sizeof t);
        }
    memcpy(out_pos, p, sizeof p);
    memcpy(m->pos, p, sizeof p);
    memcpy(out_target, t, sizeof t);
    memcpy(m->target, t, sizeof t);
    return 1;
}

/* ---- ClCameraTransition ----------------------------------------------------------------- */

void cam_transition_initialize(CamTransition *t)                            /* 0x61a40 */
{
    memset(&t->p, 0, sizeof t->p);
    static const float unit[4] = { 0, 0, 0, 1 };
    memcpy(t->pos, unit, sizeof unit);
    memcpy(t->target, unit, sizeof unit);
    t->active = 0;
    t->elapsed = 0.0f;
    t->done = 0;
    t->sector = -1;
}

void cam_transition_setup(CamTransition *t, int type, float duration, CamModule *from,
                          CamModule *to, int sector)                        /* 0x61ab0 */
{
    if (!from || !to) return;
    t->to = to;
    t->from = from;
    t->type = type;
    memcpy(t->pos, from->pos, sizeof t->pos);
    memcpy(t->target, from->target, sizeof t->target);
    memcpy(t->from_pos, t->pos, sizeof t->pos);
    memcpy(t->from_target, t->target, sizeof t->target);
    memcpy(t->to_pos, t->pos, sizeof t->pos);
    memcpy(t->to_target, t->target, sizeof t->target);
    t->fov = from->p.fov;
    t->sector = sector;
    t->active = 0;
    t->elapsed = 0.0f;
    t->done = 0;
    t->duration = duration;
}

void cam_transition_activate(CamTransition *t)                              /* 0x61f90 */
{
    t->active = 1;
    t->done = 0;
    t->elapsed = 0.0f;
    cam_transition_update(t, 0.0f);
}

static void cam_transition_solve(CamTransition *t, float dt)                /* 0x61c40 */
{
    if (!t->active || t->done) return;
    float p[4], q[4];
    memcpy(p, t->from_pos, sizeof p);
    memcpy(q, t->from_target, sizeof q);
    cam_module_solve(t->from, p, q, t->from_pos, t->from_target, dt);
    memcpy(p, t->to_pos, sizeof p);
    memcpy(q, t->to_target, sizeof q);
    cam_module_solve(t->to, p, q, t->to_pos, t->to_target, dt);
}

void cam_transition_update(CamTransition *t, float dt)                      /* 0x61ef0 */
{
    if (!t->active || t->done) return;
    cam_transition_solve(t, dt);
    if (t->type == 0) {                                     /* 0x61d10: a cut */
        cam_module_force_terminate_if_dynamic(t->from);
        cam_module_cut_to(t->to);
        t->p = t->to->p;
        memcpy(t->pos, t->to->pos, sizeof t->pos);
        memcpy(t->target, t->to->target, sizeof t->target);
        t->active = 0;
        t->active = 0;
        t->done = 1;
    } else if (t->type == 1 || t->type == 2) {              /* 0x61dd0 / 0x61e60 */
        float f = t->elapsed / t->duration;
        if (t->type == 1) {
            cam_vector_cosine_interpolate(t->from_pos, t->to_pos, f, t->pos);
            cam_vector_cosine_interpolate(t->from_target, t->to_target, f, t->target);
            t->fov = cam_cosine_interpolate(t->from->p.fov, t->to->p.fov, f);
        } else {
            cam_vector_lerp(t->from_pos, t->to_pos, f, t->pos);
            cam_vector_lerp(t->from_target, t->to_target, f, t->target);
            t->fov = cam_lerp(t->from->p.fov, t->to->p.fov, f);
        }
    }
    if (t->duration <= t->elapsed) {
        t->done = 1;
        t->active = 0;
        return;
    }
    t->elapsed = dt + t->elapsed;
}
