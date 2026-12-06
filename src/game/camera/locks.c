/* The camera solvers built on rotations: PreventGimbalLock 0x648b0, PrisonCamLimits 0x641a0,
 * ViewDirectionHardLock 0x64610 and FirstPersonEnemy 0x670e0, with the matrix helpers they use,
 * ported to give the Xbox's bits: ClMatrix::rotate (Euler, 0x25800), the axis-angle rotation
 * 0x4e250, D3DX's matrix multiply 0xff246 and vector transform 0xff200 (single-precision SSE,
 * lane by lane in the Xbox's order), the C library's acos (x87 FPATAN form).
 */
#include "camera.h"
#include "world/object.h"
#include "world/machine.h"

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

/* ---- the helpers ------------------------------------------------------------------------- */

static void mat_identity(float m[16])
{
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* D3DXMatrixMultiply (0xff246): out = a b, each row ((a0 b0 + a1 b1) + a2 b2) + a3 b3 */
static void mat_mul(float out[16], const float a[16], const float b[16])
{
    float r[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = a[i * 4 + 0] * b[0 * 4 + j];
            s = s + a[i * 4 + 1] * b[1 * 4 + j];
            s = s + a[i * 4 + 2] * b[2 * 4 + j];
            s = s + a[i * 4 + 3] * b[3 * 4 + j];
            r[i * 4 + j] = s;
        }
    memcpy(out, r, 64);
}

/* D3DXVec4Transform (0xff200) of (x, y, z, 1) (ClMatrix::transformCoord 0x2f710) */
static void mat_transform(float out[4], const float v[3], const float m[16])
{
    float in[4] = { v[0], v[1], v[2], 1.0f }, r[4];
    for (int j = 0; j < 4; j++) {
        float s = in[0] * m[0 * 4 + j];
        s = s + in[1] * m[1 * 4 + j];
        s = s + in[2] * m[2 * 4 + j];
        s = s + in[3] * m[3 * 4 + j];
        r[j] = s;
    }
    v4cpy(out, r);
}

/* ClMatrix::rotate (0x25800): m = m R(x, y, z), R's entries on the x87 */
static void mat_rotate_euler(float m[16], float x, float y, float z)
{
    float sx = (float)sin((D)x), cx = (float)cos((D)x);
    float sy = (float)sin((D)y), cy = (float)cos((D)y);
    float sz = (float)sin((D)z), cz = (float)cos((D)z);
    D czsy = (D)cz * sy, szsy = (D)sz * sy;
    float r[16] = {
        cz * cy, sz * cy, -sy, 0.0f,
        (float)((D)sx * czsy - (D)sz * cx), (float)((D)cz * cx + (D)sx * szsy), cy * sx, 0.0f,
        (float)((D)sz * sx + czsy * cx), (float)(szsy * cx - (D)cz * sx), cy * cx, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    mat_mul(m, m, r);
}

/* the rotation by a round the unit axis v (0x4e250): m = R m */
static void mat_rotate_axis(float m[16], const float v[3], float a)
{
    float x = v[0], y = v[1], z = v[2];
    float s = (float)sin((D)a), c = (float)cos((D)a);
    D t = 1.0 - (D)c;
    D yt = (D)y * t, xyt = (D)x * yt, sz = (D)s * z;
    D tz_x87 = t * z;
    float tz = (float)tz_x87;               /* (stored; x t z uses the x87's unrounded one) */
    float xtz = (float)(tz_x87 * x), sy = (float)((D)s * y);
    D ytz = (D)tz * y, sx = (D)s * x;
    float r[16] = {
        (float)((D)x * t * x + c), (float)(sz + xyt), (float)((D)xtz - sy), 0.0f,
        (float)(xyt - sz), (float)(yt * y + c), (float)(sx + ytz), 0.0f,
        sy + xtz, (float)(ytz - sx), (float)((D)tz * z + c), 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    mat_mul(m, r, m);
}

/* D3DXVec3Normalize (0xff0c2; see follow.c) */
static void normalize3(float v[3])
{
    float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    float lsq = (x + y) + z;
    D d = (D)lsq - 1.0;
    if (-9.99999975e-06f <= d && d <= 9.99999975e-06f) return;
    if (lsq > 9.99999944e-11f) {
        float s = (float)sqrt((D)lsq);
        D rinv = 1.0 / s;
        float inv = (float)rinv;
        v[2] = (float)(rinv * v[2]);
        v[1] = (float)((D)inv * v[1]);
        v[0] = (float)((D)inv * v[0]);
    } else {
        v[0] = v[1] = v[2] = 0.0f;
    }
}

/* the SSE dot product of x, y, z: (ax bx + ay by) + az bz */
static float dot3(const float a[3], const float b[3])
{
    float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    return (x + y) + z;
}

/* acos as the C library computes it on the x87 (0xff834): atan2(sqrt((1 + x)(1 - x)), x) */
static D acos_x87(float x)
{
    D xd = x;
    return atan2(sqrt((1.0 + xd) * (1.0 - xd)), xd);
}

/* ---- the direction limits ----------------------------------------------------------------- */

/* the look-at point turned (about look-dir x ref) by `turn`, at its distance from the camera */
static void turn_target(const float pos[4], const float n[4], const float d0[3], const float ref[3],
                        float turn, float out_target[4])
{
    float c[3];
    c[0] = (float)((D)n[1] * ref[2] - (D)n[2] * ref[1]);
    c[1] = (float)((D)n[2] * ref[0] - (D)ref[2] * n[0]);
    c[2] = (float)((D)ref[1] * n[0] - (D)n[1] * ref[0]);
    normalize3(c);
    float m[16], v[4];
    mat_identity(m);
    mat_rotate_axis(m, c, turn);
    mat_transform(v, n, m);
    float len = cam_len3(d0);
    float py = v[1] * len, pz = v[2] * len, pw = v[3] * len;
    out_target[0] = (float)((D)v[0] * len + pos[0]);
    out_target[1] = py + pos[1];
    out_target[2] = pz + pos[2];
    out_target[3] = pw + pos[3];
}

/* PreventGimbalLock (0x648b0): the view kept at least 45 degrees from straight down */
int cam_solve_prevent_gimbal_lock(const float pos[4], const float target[4], float out_pos[4],
                                  float out_target[4], float dt, CamModule *m)
{
    (void)dt; (void)m;
    static const float down[3] = { 0.0f, 0.0f, -1.0f };
    const float k = PI_F * 0.25f;   /* (a static set on first use, 0x4206d8) */
    float n[4], d0[3];
    for (int i = 0; i < 4; i++) n[i] = target[i] - pos[i];
    memcpy(d0, n, 12);
    normalize3(n);
    float a = (float)acos_x87(dot3(n, down));
    v4cpy(out_pos, pos);
    if (a < k) turn_target(pos, n, d0, down, a - k, out_target);
    else v4cpy(out_target, target);
    return 1;
}

/* PrisonCamLimits (0x641a0): the view kept within half the module's +0xa4c (radians) of the
 * anchor's facing (the anchor's Euler angles +0x9f0 applied to +y) */
int cam_solve_prison_limits(const float pos[4], const float target[4], float out_pos[4],
                            float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    float mt[16], r[4];
    static const float y_axis[3] = { 0.0f, 1.0f, 0.0f };
    mat_identity(mt);
    mat_rotate_euler(mt, m->anchor_rot[0], m->anchor_rot[1], m->anchor_rot[2]);
    mat_transform(r, y_axis, mt);
    float limit = m->a4c;
    float n[4], d0[3];
    for (int i = 0; i < 4; i++) n[i] = target[i] - pos[i];
    memcpy(d0, n, 12);
    normalize3(n);
    float a = (float)acos_x87(dot3(n, r));
    float half = limit * 0.5f;
    v4cpy(out_pos, pos);
    if (a > half) turn_target(pos, n, d0, r, a - half, out_target);
    else v4cpy(out_target, target);
    return 1;
}

/* ViewDirectionHardLock (0x64610): the camera and the look-at point on the line through the
 * player's view point along the module's pitch (+0xa50) and yaw (+0xa54): the camera where that
 * line meets its own height, the look-at point the target lead ahead (at the view point's
 * height: the Xbox multiplies the lead by 0 for z); both halfway there each call */
int cam_solve_view_direction_hard_lock(const float pos[4], const float target[4], float out_pos[4],
                                       float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    float mt[16], dir[4];
    static const float y_axis[3] = { 0.0f, 1.0f, 0.0f };
    float pitch = m->pitch;
    mat_identity(mt);
    mat_rotate_euler(mt, pitch, 0.0f, m->yaw);
    mat_transform(dir, y_axis, mt);
    normalize3(dir);
    const Obj *pl = camera_player;
    float c[4] = { cam_view_offset[0] + pl->pos.x, cam_view_offset[1] + pl->pos.y,
                   cam_view_offset[2] + pl->pos.z, cam_view_offset[3] + 1.0f };
    D k = ((D)pos[2] - c[2]) / sin((D)pitch);
    float px = (float)((D)dir[0] * k), py = (float)((D)dir[1] * k), pz = (float)((D)dir[2] * k);
    float o[4];
    o[0] = (float)((D)px + c[0]);
    o[1] = (float)((D)py + c[1]);
    o[2] = pz + c[2];
    o[3] = (float)(k * dir[3] + c[3]);
    cam_vector_lerp(pos, o, 0.5f, out_pos);
    float l = m->p.target_lead;
    float qx = dir[0] * l, qy = dir[1] * l, qz = 0.0f * l;
    float q[4] = { c[0] - qx, c[1] - qy, c[2] - qz, (float)((D)c[3] - (D)l * dir[3]) };
    cam_vector_lerp(target, q, 0.5f, out_target);
    return 1;
}

/* ---- FirstPersonEnemy --------------------------------------------------------------------- */

float cam_fpe_pos[4], cam_fpe_target[4];   /* (Xbox statics 0x4206f4 / 0x420708) */
uint32_t cam_rand_seed = 1;                /* the C library's rand (its thread's +0x14) */

static int cam_rand(void)                  /* rand 0x10011d */
{
    cam_rand_seed = cam_rand_seed * 0x343fdu + 0x269ec3u;
    return (int)(cam_rand_seed >> 16 & 0x7fff);
}

/* SfRandf as the x87 returns it (see shake.c) */
static D sf_randf_x87(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

/* FirstPersonEnemy (0x670e0; the prison camera with "use the enemy's view"): the camera sways
 * round the anchor (0.7 sin(2 t) out, a quarter turn off the anchor -> look-at line, bobbing
 * 0.1 cos(t / 2)), and now and then (rand % 100 < 2) the point it looks toward jumps to 1 from
 * the anchor along that line, plus up to 1 at random in x and z; the look-at point
 * eases toward that by dt. The module's timer runs whether or not the flag is set. */
int cam_solve_first_person_enemy(const float pos[4], const float target[4], float out_pos[4],
                                 float out_target[4], float dt, CamModule *m)
{
    v4cpy(cam_fpe_pos, pos);
    float t = m->timer + dt;
    v4cpy(cam_fpe_target, target);
    m->timer = t;
    if (m->p.use_enemy_view == 0) return 0;
    float h = (float)cam_heading_x87(-(target[0] - m->anchor[0]), target[1] - m->anchor[1]);
    /* round the anchor, bobbing 0.1 cos(t / 2) */
    float l[4] = { m->anchor[0], m->anchor[1], (float)(cos((D)t * 0.5f) * 0.100000001f + m->anchor[2]),
                   m->anchor[3] + 1.0f };
    float r = (float)(sin((D)t + t) * 0.699999988f);
    float o[4];
    cam_orbit_point(l, r, (float)((D)PI_F * 0.5f + h), o);
    v4cpy(cam_fpe_pos, o);
    if (cam_rand() % 100 < 2) {
        D ra = sf_randf_x87();
        (void)sf_randf_x87();
        D rc = sf_randf_x87();
        float j[4];
        cam_orbit_point(m->anchor, 1.0f, h, j);
        cam_fpe_target[0] = (float)((ra + ra) - 1.0) + j[0];
        cam_fpe_target[1] = j[1];
        cam_fpe_target[2] = (float)((rc + rc) - 1.0) + j[2];
        cam_fpe_target[3] = j[3] + 1.0f;
    }
    v4cpy(out_pos, cam_fpe_pos);
    cam_vector_lerp(target, cam_fpe_target, dt, out_target);
    return 1;
}
