/* The player camera's solvers (module type 0, in this order: ViewTarget, StayBack, StayClose,
 * CamHeight, GetBehind, UserCamera, WorldCollide, Unobstructed, FrameCombatants).
 * PS2 ClConstraintFunctions::solve* 0x188c50-0x191530; Xbox addresses at each function.
 *
 * Arithmetic as the Xbox does it: x87 work in double (the recompiled oracle computes the x87 in
 * double as well), rounded to float where the Xbox stores a float; lengths are its
 * single-precision SSE (x^2 + y^2) + z^2; the vector normalize is D3DX's (3 components).
 */
#include "camera.h"
#include "world/object.h"
#include "world/collision.h"
#include "world/brain.h"

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f

float cam_view_offset[4] = { 0.0f, 0.0f, 4.0f, 1.0f };
float cam_rad_to_deg = 57.2957764f;   /* (Xbox 0x4206ec, set at start-up; the PS2's literal) */
float cam_deg_to_rad = 0.0174532924f; /* (Xbox 0x42071c) */
float player_cam_lead;

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

/* the player's position as a vector (its w is 1) */
static void player_pos(float p[4])
{
    const Obj *pl = camera_player;
    p[0] = pl->pos.x; p[1] = pl->pos.y; p[2] = pl->pos.z; p[3] = 1.0f;
}

/* 0x61fb0: |b - a| (the difference stored as floats, then the SSE length) */
static float cam_dist(const float a[4], const float b[4])
{
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    return cam_len3(d);
}

/* D3DXVec3Normalize (Xbox 0xff0c2): x, y, z only; a length within 1e-5 of 1 is left alone */
static void cam_normalize3(float v[3])
{
    float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    float lsq = (x + y) + z;
    D d = (D)lsq - 1.0;
    if (-9.99999975e-06f <= d && d <= 9.99999975e-06f) return;
    if (lsq > 9.99999944e-11f) {
        float s = (float)sqrt((D)lsq);
        D rinv = 1.0 / s;               /* (0xfef93: z by the x87's reciprocal, x and y by */
        float inv = (float)rinv;        /* the float it stored) */
        v[2] = (float)(rinv * v[2]);
        v[1] = (float)((D)inv * v[1]);
        v[0] = (float)((D)inv * v[0]);
    } else {
        v[0] = v[1] = v[2] = 0.0f;
    }
}

/* 0x63120: a heading x turned toward y - not at all while they are within a x 1/4 of each
 * other, else by (a x b) of the (wrapped) difference; both first wrapped into -pi .. pi */
static D cam_turn_toward(float x, float y, float a, float b)
{
    float step = a * b;
    const D two_pi = (D)PI_F + PI_F;
    const float neg_pi = -PI_F;
    D X = x, Y = y;
    if (X > PI_F) X -= two_pi;
    if (X < neg_pi) X += two_pi;
    if (Y > PI_F) Y -= two_pi;
    if (Y < neg_pi) Y += two_pi;
    D dd = Y - X;
    if (fabs(dd) < (D)a * 0.25) return X;
    if (dd > PI_F) dd -= two_pi;
    if (dd < neg_pi) dd += two_pi;
    return X + dd * step;
}

/* solveViewTarget (0x63230): the look-at point eases toward a point ahead of the player (4 up,
 * the target lead plus twice ClPlayer's extra lead ahead along the player's heading) */
int cam_solve_view_target(const float pos[4], const float target[4], float out_pos[4],
                          float out_target[4], float dt, CamModule *m)
{
    if (m->b4) return 0;
    float pl[4], c[4], o[4], t[4];
    player_pos(pl);
    for (int k = 0; k < 4; k++) c[k] = cam_view_offset[k] + pl[k];
    float r = (float)((D)player_cam_lead + player_cam_lead + m->p.target_lead);
    cam_orbit_point(c, r, camera_player->rot.z, o);
    cam_vector_lerp(target, o, (float)((D)m->p.view_target_lerp * dt), t);
    v4cpy(out_pos, pos);
    v4cpy(out_target, t);
    return 1;
}

/* solveStayBack (0x661f0) / solveStayClose (0x662b0): closer than the minimum follow distance
 * (farther than the maximum), the camera eases out (in) to that distance on its line to the
 * look-at point */
static int stay_at(const float pos[4], const float target[4], float out_pos[4],
                   float out_target[4], float dt, float dist, float lerp)
{
    float dx = target[0] - pos[0], dy = target[1] - pos[1], o[4];
    float h = (float)(cam_heading_x87(-dx, dy) + PI_F);
    cam_orbit_point(target, dist, h, o);
    cam_vector_lerp(pos, o, lerp * dt, out_pos);
    v4cpy(out_target, target);
    return 1;
}

int cam_solve_stay_back(const float pos[4], const float target[4], float out_pos[4],
                        float out_target[4], float dt, CamModule *m)
{
    float d = cam_dist(pos, target);
    if (!(d < m->p.min_follow)) return 0;
    return stay_at(pos, target, out_pos, out_target, dt, m->p.min_follow, m->p.stay_back_lerp);
}

int cam_solve_stay_close(const float pos[4], const float target[4], float out_pos[4],
                         float out_target[4], float dt, CamModule *m)
{
    float d = cam_dist(pos, target);
    if (!(d > m->p.max_follow)) return 0;
    return stay_at(pos, target, out_pos, out_target, dt, m->p.max_follow, m->p.stay_close_lerp);
}

/* solveCamHeight (0x63770): the camera's height kept between the player's + height and that
 * + the tolerance: clamped from above, raised at once from below, else eased down to the low
 * limit */
int cam_solve_cam_height(const float pos[4], const float target[4], float out_pos[4],
                         float out_target[4], float dt, CamModule *m)
{
    D lo = (D)camera_player->pos.z + m->p.height;
    float hi = (float)(lo + m->p.height_tolerance);
    float z = pos[2];
    v4cpy(out_target, target);
    if (z > hi) {
        out_pos[0] = pos[0]; out_pos[1] = pos[1]; out_pos[2] = hi; out_pos[3] = 1.0f;
    } else if (z < lo) {
        out_pos[0] = pos[0]; out_pos[1] = pos[1]; out_pos[2] = (float)lo; out_pos[3] = 1.0f;
    } else {
        float g[4] = { pos[0], pos[1], (float)lo, 1.0f };
        cam_vector_lerp(pos, g, m->p.height_lerp * dt, out_pos);
    }
    return 1;
}

/* solveGetBehind (0x660f0): the camera swings round the player toward the player's back
 * (keeping its distance from the player and its height); not for the debug camera (hint 7) */
int cam_solve_get_behind(const float pos[4], const float target[4], float out_pos[4],
                         float out_target[4], float dt, CamModule *m)
{
    if (player_camera->hint == 7) return 0;
    float pl[4], o[4];
    player_pos(pl);
    float d = cam_dist(pl, pos);
    float dx = target[0] - pos[0], dy = target[1] - pos[1];
    float h = (float)cam_heading_x87(-dx, dy);
    float hh = (float)(cam_turn_toward(h, camera_player->rot.z, dt, 1.0f) + PI_F);
    cam_orbit_point(pl, d, hh, o);
    o[2] = pos[2];
    o[3] = 1.0f;
    cam_vector_lerp(pos, o, m->p.get_behind_lerp * dt, out_pos);
    v4cpy(out_target, target);
    return 1;
}

/* solveUserCamera (0x635d0): the debug camera (hint 7) turns the camera round the look-at point
 * by the camera's +0x88 (ClMatrix::rotateZ 0x2b680, transformCoord 0x2f710) */
int cam_solve_user_camera(const float pos[4], const float target[4], float out_pos[4],
                          float out_target[4], float dt, CamModule *m)
{
    (void)dt; (void)m;
    if (player_camera->hint != 7) return 0;
    float v[4];
    for (int k = 0; k < 4; k++) v[k] = pos[k] - target[k];
    float a = player_camera->user_angle;
    float s = (float)sin((D)a), c = (float)cos((D)a), ms = -s;
    /* the row vector (x, y, z, 1) times the rotation (rows (c, s, 0, 0), (-s, c, 0, 0),
     * (0, 0, 1, 0), (0, 0, 0, 1)), lane by lane in single precision */
    float r0 = v[0] * c, r1 = v[0] * s, r2 = v[0] * 0.0f, r3 = v[0] * 0.0f;
    r0 = r0 + v[1] * ms; r1 = r1 + v[1] * c; r2 = r2 + v[1] * 0.0f; r3 = r3 + v[1] * 0.0f;
    r0 = r0 + v[2] * 0.0f; r1 = r1 + v[2] * 0.0f; r2 = r2 + v[2] * 1.0f; r3 = r3 + v[2] * 0.0f;
    r0 = r0 + 0.0f; r1 = r1 + 0.0f; r2 = r2 + 0.0f; r3 = r3 + 1.0f;
    float t0 = target[0], t1 = target[1], t2 = target[2], t3 = target[3];
    out_pos[3] = r3 + t3;
    out_pos[0] = r0 + t0;
    out_pos[1] = r1 + t1;
    out_pos[2] = r2 + t2;
    out_target[0] = t0; out_target[1] = t1; out_target[2] = t2; out_target[3] = t3;
    return 1;
}

/* the sphere of the camera's radius swept along start..end (ClCollision::isSphereCollisionAll
 * 0x69a30); 0 = nothing hit */
static int cam_sweep(const float start[4], const float end[4], const float dir[4], float r,
                     uint32_t type_mask, float *t)
{
    if (!coll_world) return 0;
    CollArg a;
    memset(&a, 0, sizeof a);
    v4cpy(a.start, start);
    v4cpy(a.end, end);
    v4cpy(a.dir, dir);
    a.radius = r;
    a.radius2 = r * r;
    a.type_mask = type_mask;
    a.coll_mask = 0xffffffffu;
    world_sphere_collision_all(coll_world, &a);
    *t = a.t;
    return a.flags & 1;
}

/* solveWorldCollide (0x63360): the camera stops where its sphere, moving from last frame's
 * position, first touches the world; not for the debug camera */
int cam_solve_world_collide(const float pos[4], const float target[4], float out_pos[4],
                            float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    const GameCamera *c = player_camera;
    if (c->hint == 7) return 0;
    const float *p0 = c->prev_pos;
    float dir[4], t;
    for (int k = 0; k < 4; k++) dir[k] = pos[k] - p0[k];
    if (!cam_sweep(p0, pos, dir, m->p.radius, 0xffffffffu, &t)) return 0;
    float x = (float)((D)dir[0] * t + p0[0]);
    float y = (float)((D)dir[1] * t + p0[1]);
    float z = dir[2] * t + p0[2];
    float w = dir[3] * t + p0[3];
    /* (the Xbox also normalizes -dir and dots it with itself, and drops both) */
    out_pos[0] = x; out_pos[1] = y; out_pos[2] = z; out_pos[3] = w;
    v4cpy(out_target, target);
    return 1;
}

/* solveUnobstructed (0x63860): with the world between the player's view point (4 above them)
 * and the camera, the camera eases toward where a sphere of its radius swept from the view
 * point first touches it, pushed on by the radius; the Xbox moves x, y and the fourth
 * component (the height stays) - the blend then sets w to 1 */
int cam_solve_unobstructed(const float pos[4], const float target[4], float out_pos[4],
                           float out_target[4], float dt, CamModule *m)
{
    float r = m->p.radius, pl[4], c[4], dir[4], n[4], t;
    player_pos(pl);
    for (int k = 0; k < 4; k++) c[k] = pl[k] + cam_view_offset[k];
    for (int k = 0; k < 4; k++) dir[k] = pos[k] - c[k];
    v4cpy(n, dir);
    cam_normalize3(n);
    if (!cam_sweep(c, pos, dir, r, 0, &t)) return 0;
    float nx = n[0] * r, ny = n[1] * r, nw = n[3] * r;
    float tx = (float)((D)dir[0] * t + c[0]);
    float o[4];
    o[0] = tx + nx;
    o[1] = (float)((D)ny + ((D)dir[1] * t + c[1]));
    o[2] = pos[2];
    o[3] = (float)((D)nw + ((D)(dir[3] * t) + c[3]));
    cam_vector_lerp(pos, o, m->p.obstructed_lerp * dt, out_pos);
    v4cpy(out_target, target);
    return 1;
}

/* ---- solveFrameCombatants (0x66780) ------------------------------------------------------- */

CamCombat cam_combat;

static void frame_bounds(Obj *o, float mn[3], float mx[3])
{
    if (camera_hooks.bounds) {
        camera_hooks.bounds(o, mn, mx);
        return;
    }
    mn[0] = mx[0] = o->pos.x; mn[1] = mx[1] = o->pos.y; mn[2] = mx[2] = o->pos.z;
}

/* With the module's flag +4 set (ViewTarget's opposite): the player and the engaged enemies
 * still alive (at most the first two engagement slots) plus the always-framed objects are
 * boxed; the look-at point eases toward 3 parts the player's view point to 1 part the box's
 * centre (the player's brain's goto point when no slot is engaged), and the field of view
 * toward the angle the box's half-width makes at that distance (at most asin(16 / the
 * player's distance)), kept within 10 - 30 degrees. The prison camera (type 1)
 * also moves out along its anchor's line to keep them in view. Quirks kept: the box's depth
 * is min.z - min.z (always 0); the Xbox normalizes look-at - position and drops it. */
int cam_solve_frame_combatants(const float pos[4], const float target[4], float out_pos[4],
                               float out_target[4], float dt, CamModule *m)
{
    if (!m->b4) return 0;
    float pl[4], c[4];
    player_pos(pl);
    for (int k = 0; k < 4; k++) c[k] = cam_view_offset[k] + pl[k];
    int slots = cam_combat.nengaged < 2 ? cam_combat.nengaged : 2;
    v4cpy(out_pos, pos);
    v4cpy(out_target, target);
    float mn[3] = { 1e7f, 1e7f, 1e7f }, mx[3] = { -1e7f, -1e7f, -1e7f };
    Obj *list[125];
    int n = 0;
    list[n++] = camera_player;
    for (int i = 0; i < cam_combat.nframed && n < 125; i++) list[n++] = cam_combat.framed[i];
    for (int i = 0; i < slots; i++) {
        Obj *e = cam_combat.engaged[i];
        if (e && e->health > 0 && n < 125) list[n++] = e;
    }
    for (int i = 0; i < n; i++) {
        if (!list[i]) continue;
        float bmn[3], bmx[3];
        frame_bounds(list[i], bmn, bmx);
        for (int k = 0; k < 3; k++) {
            if (bmn[k] < mn[k]) mn[k] = bmn[k];
            if (bmx[k] > mx[k]) mx[k] = bmx[k];
        }
    }
    /* the half-width of the box's diagonal in x, y */
    float diag[3] = { mn[1] - mx[1], mn[0] - mx[0], mn[2] - mn[2] };
    float half = cam_len3(diag) * 0.5f;
    /* the box's centre */
    float f[4];
    D fy;
    f[0] = (float)(((D)mx[0] + mn[0]) * 0.5);
    f[1] = (mx[1] + mn[1]) * 0.5f;
    f[2] = (mx[2] + mn[2]) * 0.5f;
    f[3] = 1.0f;
    fy = f[1];
    if (slots == 0) {
        const float *b = camera_player->brain->goto_pos;
        D bx = (D)cam_view_offset[0] + b[0];
        fy = (D)cam_view_offset[1] + b[1];
        f[2] = cam_view_offset[2] + b[2];
        f[3] = cam_view_offset[3] + b[3];
        f[0] = (float)bx;
    }
    /* the framing point: (3 x the view point + the centre) / 4 */
    const float k3 = 3.0f;
    float inv = (float)(1.0 / ((D)k3 + 1.0));
    float sx = (float)((D)c[0] * k3 + f[0]);
    D sy = fy + (D)c[1] * k3;
    float cz3 = c[2] * k3, cw3 = c[3] * k3;
    D sz = (D)cz3 + f[2];
    float sw = cw3 + f[3];
    float g[4];
    g[0] = (float)((D)sx * inv);
    g[1] = (float)(sy * inv);
    D gz = sz * inv;
    g[3] = (float)((D)sw * inv);
    g[2] = (float)gz;
    float e[3] = { (float)((D)g[0] - pos[0]), (float)((D)g[1] - pos[1]), (float)(gz - pos[2]) };
    float de = cam_len3(e);
    D hk = cam_heading_x87(half, de) * cam_rad_to_deg;
    float fov = (float)(hk + hk);
    float pp[3] = { pl[0] - pos[0], pl[1] - pos[1], pl[2] - pos[2] };
    float dp = cam_len3(pp);
    /* asin (the C library's, 0xff698): nearer than 16 it is not a number and the field of
     * view is left as it is (the Xbox's math error handler runs too) */
    D near_ = asin((D)16.0f / dp) * cam_rad_to_deg;
    if (fov > near_) fov = (float)near_;
    if (fov > 30.0f) fov = 30.0f;
    if (fov < 10.0f) fov = 10.0f;
    cam_vector_lerp(target, g, 1.5f * dt, out_target);
    m->p.fov = cam_lerp(m->p.fov, fov, dt);
    if (slots > 0 && m->type == CAM_PRISON) {
        float a[4], q[4], v[3];
        for (int k = 0; k < 4; k++) a[k] = out_target[k] - m->anchor[k];
        v4cpy(q, a);
        cam_normalize3(q);
        for (int k = 0; k < 3; k++) v[k] = out_target[k] - c[k];
        D num = (D)cam_len3(v) + 4.0f;
        D s = sin((D)fov * 0.5 * cam_deg_to_rad);
        if (!(s < -9.99999997e-07f) && s <= 9.99999997e-07f) s = 1.00000001e-07f;
        D qq = num / s;
        if (qq < 0.0) qq = -qq;
        D h = sqrt(qq * qq + num * num);
        if (h > 90.0f) h = 90.0f;
        float o[4];
        o[0] = g[0] - (float)((D)q[0] * h);
        o[1] = g[1] - (float)((D)q[1] * h);
        o[2] = g[2] - (float)((D)q[2] * h);
        o[3] = (float)((D)g[3] - (D)q[3] * h);
        cam_vector_lerp(pos, o, 1.5f * dt, out_pos);
    }
    return 1;
}
