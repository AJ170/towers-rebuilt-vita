/* The special-purpose camera solvers (see follow.c for the conventions): EnemyCam 0x66370 and
 * BossCam 0x66580 (the camera behind the player / the enemy on their line), ArrowCam 0x655f0
 * (behind a flying arrow, looking at the archer), BardCamera 0x640d0 (a cinematic's camera),
 * TrollCam 0x65920 and SharkuCam 0x67340.
 */
#include "camera.h"
#include "world/object.h"

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

static void obj_pos4(const Obj *o, float p[4])
{
    p[0] = o->pos.x; p[1] = o->pos.y; p[2] = o->pos.z; p[3] = 1.0f;
}

/* ClCameraModule's enemy (0x609c0): the object with the module's script id (+0xa60), looked up
 * once (CYoGameData::GetObj); a first lookup of an object without flag bit 0 (+0x124) gives
 * none - but the object stays remembered, and later calls give it */
Obj *cam_module_enemy(CamModule *m)
{
    if (m->enemy || !m->a60) return m->enemy;
    m->enemy = world_get_obj((uint32_t)m->a60);
    if (!m->enemy || !(m->enemy->flags114 & OBJ_IS_ENGINE)) return NULL;
    return m->enemy;
}

/* the player's view point (its position + 0x19d1f4: 0, 0, 4, 1) */
static void view_point(float t[4])
{
    float pl[4];
    obj_pos4(camera_player, pl);
    for (int k = 0; k < 4; k++) t[k] = cam_view_offset[k] + pl[k];
}

/* EnemyCam (0x66370) / BossCam (0x66580): with an enemy, the camera at the maximum follow
 * distance round the enemy (EnemyCam) / the player (BossCam), on the far side from the other,
 * the camera height up (w + 1); without, behind the player's view point by its heading. Both
 * look at the player's view point. */
static int enemy_boss(float out_pos[4], float out_target[4], CamModule *m, int boss)
{
    const Obj *pl = camera_player;
    const Obj *en = cam_module_enemy(m);
    float o[4];
    if (en) {
        const Obj *a = boss ? en : pl, *b = boss ? pl : en;
        float dx = (float)((D)a->pos.x - b->pos.x), dy = a->pos.y - b->pos.y;
        float h = (float)(cam_heading_x87(-dx, dy) + PI_F);
        float c[4];
        obj_pos4(boss ? pl : en, c);
        cam_orbit_point(c, m->p.max_follow, h, o);
        out_pos[0] = o[0];
        out_pos[1] = o[1];
        out_pos[2] = o[2] + m->p.height;
        out_pos[3] = o[3] + 1.0f;
    } else {
        float c[4];
        view_point(c);
        cam_orbit_point(c, m->p.max_follow, PI_F + pl->rot.z, o);
        v4cpy(out_pos, o);
    }
    view_point(out_target);
    return 1;
}

int cam_solve_enemy_cam(const float pos[4], const float target[4], float out_pos[4],
                        float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target; (void)dt;
    return enemy_boss(out_pos, out_target, m, 0);
}

int cam_solve_boss_cam(const float pos[4], const float target[4], float out_pos[4],
                       float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target; (void)dt;
    return enemy_boss(out_pos, out_target, m, 1);
}

/* ArrowCam (0x655f0): the camera behind the arrow (its current point less its last step, 1
 * higher), looking at the archer's bone 1; the clock slowed to 0.3 - 0.5 and the field of view
 * widened 45 - 65 as the timer runs; past the duration the view ends */
int cam_solve_arrow_cam(const float pos[4], const float target[4], float out_pos[4],
                        float out_target[4], float dt, CamModule *m)
{
    (void)target;
    float timer = m->timer, dur = m->duration;
    if (m->terminated) return 0;
    float f = timer / dur;
    v4cpy(out_pos, pos);
    if (m->arrow && camera_hooks.arrow_points) {
        float a[4], b[4];
        camera_hooks.arrow_points(m->arrow, a, b);
        float dx = (float)((D)a[0] - b[0]), dy = (float)((D)a[1] - b[1]);
        float dw = (float)((D)a[3] - b[3]);
        D dz1 = ((D)a[2] - b[2]) - 1.0f;
        out_pos[0] = (float)((D)b[0] - dx);
        out_pos[1] = (float)((D)b[1] - dy);
        out_pos[2] = (float)((D)b[2] - dz1);
        out_pos[3] = (float)((D)b[3] - dw);
    }
    if (m->actor && camera_hooks.bone_position) {
        float p[3];
        camera_hooks.bone_position(m->actor, 1, p);
        out_target[0] = p[0]; out_target[1] = p[1]; out_target[2] = p[2]; out_target[3] = 1.0f;
    }
    if (camera_hooks.clock_slow_multiplier)
        camera_hooks.clock_slow_multiplier((float)((D)f * 0.200000003f + 0.300000012f));
    m->p.fov = (float)((D)f * 20.0f + 45.0f);
    m->timer = (float)((D)timer + dt);
    if (m->timer > dur) cam_module_force_terminate_if_dynamic(m);
    return 1;
}

/* ---- BardCamera ------------------------------------------------------------------------- */

/* D3DXVec4Transform (0xff200) of (x, y, z, 1) (ClMatrix::transformCoord 0x2f710; as locks.c) */
static void mat_transform(float out[4], const float v[3], const float m[16])
{
    float in[4] = { v[0], v[1], v[2], 1.0f };
    for (int j = 0; j < 4; j++) {
        float s = in[0] * m[0 * 4 + j];
        s = s + in[1] * m[1 * 4 + j];
        s = s + in[2] * m[2 * 4 + j];
        s = s + in[3] * m[3 * 4 + j];
        out[j] = s;
    }
}

/* ClMatrix from a quaternion (0xf8080): x, y, z all 0 gives the identity; else the rotation
 * with s = 2 / (((w w + z z) + y y) + x x), the products as the x87 keeps or stores them */
void cam_quat_matrix(const float q[4], float m[16])
{
    memset(m, 0, 64);
    m[15] = 1.0f;
    if (q[0] == 0.0f && q[1] == 0.0f && q[2] == 0.0f) {
        m[0] = m[5] = m[10] = 1.0f;
        return;
    }
    D x = q[0], y = q[1], z = q[2], w = q[3];
    D s = 2.0 / ((((w * w) + z * z) + y * y) + x * x);
    D xs = s * x;
    float ys = (float)(s * y), zs = (float)(s * z);
    float wx = (float)(xs * w), wy = (float)((D)ys * w), wz = (float)((D)zs * w);
    D xx = xs * x, xy = (D)ys * x, xz = (D)zs * x;
    float yy = (float)((D)ys * y);
    D yz = (D)zs * y;
    float zz = (float)((D)zs * z);
    m[0] = (float)(1.0f - ((D)zz + yy));
    m[1] = (float)(xy - wz);
    m[2] = (float)(xz + wy);
    m[4] = (float)(xy + wz);
    m[5] = (float)(1.0f - ((D)zz + xx));
    m[6] = (float)(yz - wx);
    m[8] = (float)(xz - wy);
    m[9] = (float)(yz + wx);
    m[10] = (float)(1.0f - ((D)yy + xx));
}

/* BardCamera (0x640d0): while a cinematic drives the camera (the game camera's +0x14), its
 * camera: the position, looking along its rotation's y axis (1 ahead), its field of view */
int cam_solve_bard_camera(const float pos[4], const float target[4], float out_pos[4],
                          float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target; (void)dt;
    if (!player_camera || !player_camera->bard) return 0;
    float p[4] = { 0, 0, 0, 1 }, q[4] = { 1, 0, 0, 0 }, fov = 45.0f;
    if (camera_hooks.bard_view && !camera_hooks.bard_view(p, q, &fov)) {
        float p0[4] = { 0, 0, 0, 1 }, q0[4] = { 1, 0, 0, 0 };
        v4cpy(p, p0); v4cpy(q, q0); fov = 45.0f;
    }
    v4cpy(out_pos, p);
    float mtx[16], d[4];
    static const float ahead[3] = { 0.0f, 1.0f, 0.0f };
    cam_quat_matrix(q, mtx);
    mat_transform(d, ahead, mtx);
    for (int k = 0; k < 4; k++) out_target[k] = d[k] + out_pos[k];
    m->p.fov = fov;
    return 1;
}

/* ---- TrollCam -------------------------------------------------------------------------- */

/* 0x61fb0: |b - a| (the difference stored as floats, then the SSE length) */
static float dist4(const float a[4], const float b[4])
{
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    return cam_len3(d);
}

/* 0x62ec0: keep the camera point c (in place, and the result) off a corner of the module's
 * quad: no farther than r from the inset point b (on their line), and with the player within
 * r of the corner a, pulled toward a by an ease of how near the player is to b (h = (1 -
 * cos(pi f^2)) / 2, f = |b - P| / r up to 1), at k times: a + (dir(a - b) h k, with z h / 2 k) */
static void troll_corner(float out[4], const float a[4], const float b[4], const float P[4],
                         float c[4], float r, float k)
{
    float v[4] = { b[0] - c[0], b[1] - c[1], b[2] - c[2], b[3] - c[3] };
    cam_normalize3_d3dx(v);
    if (dist4(c, b) > r) {
        D vx = (D)v[0] * r;
        float vy = v[1] * r, vz = v[2] * r, vw = v[3] * r;
        float x = (float)((D)b[0] - vx), y = b[1] - vy, z = b[2] - vz, w = b[3] - vw;
        c[0] = x; c[1] = y; c[2] = z; c[3] = w;
    }
    if (dist4(P, a) < r) {
        D f = (D)dist4(P, b) / r;
        if (f > 1.0) f = 1.0f;
        D h = (1.0f - cos(((D)3.14159274f * f) * f)) * 0.5f;
        float hf = (float)((1.0f - h) * 0.0f + h);
        float w4[4] = { a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3] };
        cam_normalize3_d3dx(w4);
        D wx = (D)w4[0] * hf, wy = (D)w4[1] * hf;
        float hz = hf * 0.5f;
        float ww = w4[3] * hf;
        float px = (float)(wx * k), py = (float)(wy * k);
        D pz = (D)hz * k;
        float pw = ww * k;
        float x = px + a[0], y = py + a[1];
        float z = (float)(pz + a[2]);
        float w = pw + a[3];
        c[0] = x; c[1] = y; c[2] = z; c[3] = w;
    }
    v4cpy(out, c);
}

/* the tail TrollCam and SharkuCam share: 20 from the player's view point P toward s (the
 * direction flattened), kept on the module's quad and off its corners (10 in, at 8), and the
 * camera eased (5 dt) there */
static void quad_tail(const float pos[4], const float P[4], const float s[4], float t,
                      const CamModule *m, float out_pos[4])
{
    float u[4] = { s[0] - P[0], s[1] - P[1], s[2] - P[2], s[3] - P[3] };
    cam_normalize3_d3dx(u);
    float q[4];
    q[0] = (float)((D)u[0] * 20.0f + P[0]);
    q[1] = u[1] * 20.0f + P[1];
    q[2] = 20.0f * 0.0f + P[2];
    q[3] = u[3] * 20.0f + P[3];
    float c[4][4], C[4];
    memcpy(c, m->plane.corner, sizeof c);
    cam_constrain_to_quad(q, c[0], c[1], c[2], c[3], C);
    static const float off[4][2] = { { -10, -10 }, { -10, 10 }, { 10, 10 }, { 10, -10 } };
    float K[4][4];
    for (int i = 0; i < 4; i++) {
        K[i][0] = c[i][0] + off[i][0];
        K[i][1] = c[i][1] + off[i][1];
        K[i][2] = c[i][2];
        K[i][3] = c[i][3] + 1.0f;
    }
    float dc[4];
    for (int i = 0; i < 4; i++) dc[i] = dist4(C, c[i]);
    for (int i = 0; i < 4; i++)
        if (dc[i] < 10.0f) {
            troll_corner(C, c[i], K[i], P, C, 10.0f, 8.0f);
            break;
        }
    cam_vector_lerp(pos, C, t, out_pos);
}

/* TrollCam (0x65920; run twice): the camera eased (5 dt) toward 20 past the player's view
 * point on the line from the enemy's (3 higher), that direction flattened and the point kept
 * on the module's quad and off its corners (10 in, at 8); looking 1 above the player's view
 * point */
int cam_solve_troll_cam(const float pos[4], const float target[4], float out_pos[4],
                        float out_target[4], float dt, CamModule *m)
{
    (void)target;
    const Obj *en = cam_module_enemy(m);
    if (!en) return 0;   /* (the Xbox reads through the null object) */
    float P[4], E[4], e[4];
    view_point(P);
    obj_pos4(en, e);
    for (int k = 0; k < 4; k++) E[k] = cam_view_offset[k] + e[k];
    E[2] = E[2] + 3.0f;
    E[3] = E[3] + 1.0f;
    float v[4] = { P[0] - E[0], P[1] - E[1], P[2] - E[2], P[3] - E[3] };
    cam_normalize3_d3dx(v);
    float d[4];
    d[0] = (float)((D)v[0] * 20.0f + P[0]);
    d[1] = v[1] * 20.0f + P[1];
    d[2] = v[2] * 20.0f + P[2];
    d[3] = v[3] * 20.0f + P[3];
    float t = 5.0f * dt, L[4];
    cam_vector_lerp(pos, d, t, L);
    out_target[0] = P[0];
    out_target[1] = P[1];
    out_target[2] = P[2] + 1.0f;
    out_target[3] = P[3] + 1.0f;
    quad_tail(pos, P, L, t, m, out_pos);
    return 1;
}

/* ---- SharkuCam ------------------------------------------------------------------------- */

static float two_pi_f(void) { return (float)((D)3.14159274f + 3.14159274f); }   /* (0x4206e0) */

/* SharkuCam (0x67340; run twice): like TrollCam, but the camera only moves toward 20 past the
 * player's view point (from the enemy's) when its heading round the player is 20 degrees or
 * more off that line - faster the farther off (2 f + 1 times 5 dt, f = (off - 25) / 90 in
 * 0..1); looking at the player's view point */
int cam_solve_sharku_cam(const float pos[4], const float target[4], float out_pos[4],
                         float out_target[4], float dt, CamModule *m)
{
    (void)target;
    const Obj *en = cam_module_enemy(m);
    if (!en) return 0;   /* (the Xbox reads through the null object) */
    float P[4], E[4], e[4];
    view_point(P);
    obj_pos4(en, e);
    for (int k = 0; k < 4; k++) E[k] = cam_view_offset[k] + e[k];
    float v[4];
    v[0] = (float)((D)P[0] - E[0]);
    v[1] = P[1] - E[1];
    v[2] = P[2] - E[2];
    v[3] = P[3] - E[3];
    cam_normalize3_d3dx(v);
    float d[4];
    d[0] = (float)((D)v[0] * 20.0f + P[0]);
    d[1] = v[1] * 20.0f + P[1];
    d[2] = v[2] * 20.0f + P[2];
    d[3] = v[3] * 20.0f + P[3];
    const float two_pi = two_pi_f();
    float h1 = (float)cam_heading_x87(-v[0], v[1]);
    if (-PI_F > h1) h1 = (float)((D)two_pi + h1);
    else if (h1 > PI_F) h1 = (float)((D)h1 - two_pi);
    float w[4] = { pos[0] - P[0], pos[1] - P[1], pos[2] - P[2], pos[3] - P[3] };
    cam_normalize3_d3dx(w);
    D h2 = cam_heading_x87(-w[0], w[1]);
    if (h2 < -PI_F) h2 += two_pi;
    else if (h2 > PI_F) h2 -= two_pi;
    D off = fabs(((D)h1 - h2) * cam_rad_to_deg);
    float s[4];
    if (off < 20.0f) v4cpy(s, pos);
    else {
        D f = (off - ((D)5.0f + 20.0f)) / 90.0f;
        if (f > 1.0f) f = 1.0f;
        else if (f < 0.0f) f = 0.0f;
        cam_vector_lerp(pos, d, (float)((f + f + 1.0f) * 5.0f * dt), s);
    }
    v4cpy(out_target, P);
    quad_tail(pos, P, s, 5.0f * dt, m, out_pos);
    return 1;
}
