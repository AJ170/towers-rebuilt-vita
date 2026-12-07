/* Projectiles - see projectile.h.
 *
 * Arithmetic as on the Xbox: x87 sums and products in double, rounded to a float where the Xbox
 * stores one; vector lengths are SSE single precision ((x*x + y*y) + z*z, sqrtss), the
 * normalise is D3DXVec3Normalize (coll_normalize_xbox), the matrix helpers are D3DX's (rotations
 * from fsincos rounded to floats, products through 0xff246 = pfx_mat_mul).
 *
 * Quirks kept: with no aim point the aim is RANGE along the direction but 4 lower, and its w
 * one less; the flat direction keeps the aim's w difference (only x and y are normalised).
 */
#include "projectile.h"
#include "../player/versus.h"
#include "collision.h"
#include "../fx/pfx.h"
#include "blast.h"
#include "brain.h"
#include "controller.h"
#include "machine.h"
#include "gamedb.h"
#include "gameobj.h"
#include "level_heap.h"
#include "service.h"
#include "../anim/animstate.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "inputs.h"

ProjManager proj_manager;
ProjHooks proj_hooks;
float proj_two_pi = 6.28318548f;

typedef double D;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

#define C_ONE        1.0f            /* 0x18ac38 */
#define C_HALF       0.5f            /* 0x18ac34 */
#define C_FOUR       4.0f            /* 0x170444 */
#define C_AIM_TIME   PROJ_C_AIM_TIME /* 0x1743b0 */

#ifndef PROJ_C_TAIL
#define PROJ_C_TAIL -0.5f        /* 0x170620 */
#endif
#ifndef PROJ_C_AIM_TIME
#define PROJ_C_AIM_TIME 9.99999975e-05f
#endif

/* ---- the D3DX-style helpers ------------------------------------------------------------- */

static void m_identity(float m[4][4])                                       /* 0x1fed0 */
{
    memset(m, 0, 16 * sizeof(float));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}

static void m_mul_r(float m[4][4], const float r[4][4])     /* m = m x r (0xff246) */
{
    float o[4][4];
    pfx_mat_mul((const float (*)[4])m, r, o);
    memcpy(m, o, sizeof o);
}

static void m_translate(float m[4][4], float x, float y, float z)         /* 0x1ff40 */
{
    float t[4][4];
    m_identity(t);
    t[3][0] = x; t[3][1] = y; t[3][2] = z;
    m_mul_r(m, t);
}

static void m_rot_y(float m[4][4], float a)                                 /* 0x2b590 */
{
    float r[4][4], c = (float)cos((D)a), s = (float)sin((D)a);
    m_identity(r);
    r[0][0] = c; r[0][2] = -s; r[2][0] = s; r[2][2] = c;
    m_mul_r(m, r);
}

static void m_rot_z(float m[4][4], float a)                                 /* 0x2b680 */
{
    float r[4][4], c = (float)cos((D)a), s = (float)sin((D)a);
    m_identity(r);
    r[0][0] = c; r[0][1] = s; r[1][0] = -s; r[1][1] = c;
    m_mul_r(m, r);
}

/* D3DXVec3TransformCoord (0x257b0 -> 0xff13d): row vector x the matrix, SSE lanes */
static void transform_coord(float out[4], const float v[4], const float m[4][4])
{
    float r[4];
    for (int k = 0; k < 4; k++) {
        volatile float a = v[0] * m[0][k];
        a = a + m[3][k];
        volatile float b = v[1] * m[1][k];
        a = a + b;
        volatile float c = v[2] * m[2][k];
        r[k] = a + c;
    }
    if (r[3] != 1.0f) {
        D inv = 1.0 / (D)r[3];
        for (int k = 0; k < 3; k++) r[k] = (float)((D)r[k] * inv);
    }
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2]; out[3] = 1.0f;
}

/* the SSE length (0x1cc10) */
static float sse_len(const float v[4])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return sqrtf(s);
}

/* Xbox 0x189f0: the octant heading of (b = -dx, a = dy) in x87, rounded to a float */
static float heading_x87(float b, float a)
{
    if (a == 0.0f && b == 0.0f) return 0.0f;
    D fa = fabs((D)a), fb = fabs((D)b), h;
    int lt = fa < fb;
    if (0.0f < a) {
        if (b <= 0.0f) h = lt ? fa / fb + 6.0 : (1.0 - fb / fa) + 7.0;
        else           h = lt ? (1.0 - fa / fb) + 1.0 : fb / fa;
    } else if (b <= 0.0f) {
        h = lt ? (1.0 - fa / fb) + 5.0 : fb / fa + 4.0;
    } else {
        h = lt ? fa / fb + 2.0 : (1.0 - fb / fa) + 3.0;
    }
    return (float)((D)3.14159274f * (D)0.25f * h);
}

static void v4(float d[4], const float s[4]) { memcpy(d, s, 4 * sizeof(float)); }

/* ---- ClProjectileObj -------------------------------------------------------------------- */

void proj_construct(ProjectileObj *p)                                       /* 0xd6380 */
{
    Obj keep = p->obj;
    memset(p, 0, sizeof *p);
    p->obj = keep;
    p->obj.flags114 |= OBJ_IS_PROJECTILE;
    p->pitch = 3.14159274f;            /* 0x17bc78 */
    p->type = p->state = p->fly_type = -1;
    m_identity(p->orient);
    p->obj.type = 0x11;
    p->obj.cls = &proj_class;
}

void proj_set_alpha(ProjectileObj *p, float a)                             /* 0xd6500 */
{
    if (a < p->alpha) p->alpha = a;
}

int proj_is_permanent(const ProjectileObj *p)                              /* 0xd5030 */
{
    return p->type != 10 && p->type != 8;
}

/* 0xd5050: the thrown oil bag (type 10), whose shooter hears where it fell */
static int proj_reports_landing(const ProjectileObj *p) { return p->type == 10; }

void proj_setup(ProjectileObj *p, const float start[4], const float *aim, const float vel[4],
                int type, struct CollObj *owner)                            /* 0xd9460 */
{
    p->owner_coll = owner;
    p->type = type;
    p->carried = NULL;
    p->target_actor = NULL;
    v4(p->start, start);
    int has_vz = 0;
    v4(p->vel, vel);
    if (!(vel[2] == 0.0f)) {
        p->vz = vel[2];
        has_vz = 1;
        p->vel[2] = 0.0f;
    }
    v4(p->vel0, p->vel);
    p->rec = projectile_db_record(type);
    if (!p->rec) return;
    float speed = sse_len(p->vel), dist;
    const ProjectileRecord *r = p->rec;
    p->gravity = r->gravity;
    p->length = r->length;
    p->range = r->range;
    p->lifetime = r->max_lifetime;
    p->fly_type = r->fly_type;
    p->dampen[0] = r->initial_dampen; p->dampen[1] = r->tip_dampen; p->dampen[2] = r->tail_dampen;
    if (aim) {
        v4(p->target, aim);
        float d[4];
        for (int i = 0; i < 4; i++) d[i] = aim[i] - start[i];
        {   /* 0x1bc50: the squared distance in SSE, then fsqrt */
            volatile float xx = d[0] * d[0], yy = d[1] * d[1], zz = d[2] * d[2];
            volatile float s = xx + yy;
            s = s + zz;
            dist = (float)sqrt((D)s);
        }
    } else {
        float n[4];
        v4(n, p->vel);
        coll_normalize_xbox(n);
        D rg = p->range;
        float a = (float)(n[0] * rg), b = (float)(n[1] * rg), c = (float)(n[2] * rg);
        p->target[0] = (float)((D)a + start[0]);
        p->target[1] = (float)((D)b + start[1]);
        p->target[2] = (float)((D)c + start[2]);
        p->target[3] = (float)(n[3] * rg + (D)start[3]);
        dist = p->range;
        p->target[2] = (float)((D)p->target[2] - C_FOUR);
        p->target[3] = (float)((D)p->target[3] - C_ONE);
    }
    p->alpha = 1.0f;
    v4(p->pos, start);
    const ProjectileRecord *r2 = projectile_db_record(type);
    float len = r2 ? r2->length : 1.0f;
    {
        float n[4];
        v4(n, vel);
        coll_normalize_xbox(n);
        D ax = (D)n[0] * len, ay = (D)n[1] * len;
        float az = (float)((D)n[2] * len), aw = (float)((D)n[3] * len);
        float ax2 = (float)(ax + ax), ay2 = (float)(ay + ay), aw2 = (float)((D)aw + aw);
        D az2 = (D)az + az;
        p->prev[0] = (float)((D)start[0] - ax2);
        p->prev[1] = (float)((D)start[1] - ay2);
        p->prev[2] = (float)((D)start[2] - az2);
        p->prev[3] = (float)((D)start[3] - aw2);
    }
    p->obj.prev_pos = (Vec3){ p->prev[0], p->prev[1], p->prev[2] };    /* vtable +0x64 (+0x140) */
    p->speed = speed;
    p->flight_time = (float)((D)dist / speed);
    if (p->type == 0x18) p->flight_time = p->lifetime;
    if (!has_vz) {
        int t = p->type;
        if (p->obj.parent && p->obj.parent == world.player && t >= 0xd && t <= 0x17 &&
            p->flight_time > C_AIM_TIME) {
            D ft = p->flight_time;
            D dz = (D)p->target[2] - p->start[2];
            p->vz = (float)((ft * ft * p->gravity * 0.5 + dz) / ft);
        } else {
            D dz = (D)p->target[2] - p->start[2];
            p->vz = (float)(dz * speed / dist + (D)dist * p->gravity / ((D)speed + speed));
        }
    }
    {   /* the pitch at the start: the heading of (vz, speed) */
        float sp = (float)((D)speed * 0.02f - (D)speed * 0.01f);   /* 0x1707e0, 0x1702fc */
        float zz = (float)((D)p->vz * 0.02f - (D)p->vz * 0.01f);
        p->pitch = heading_x87(zz, sp);
    }
    if (p->state == PROJ_STUCK && p->obj.parent && (p->obj.parent->flags114 & OBJ_IS_ANIM) && proj_hooks.detach)
        proj_hooks.detach(p->obj.parent, p);
    p->state = PROJ_LAUNCHED;
    p->time = 0.0f;
    p->done = 0;
    p->blocked = p->charged = p->f53a = 0;
    p->particle = 0;
    for (int k = 0; k < 4; k++)
        p->assets[k] = type > -1 && type < PROJ_TYPES ? proj_manager.asset[k][type] : 0;
    p->age = 0.0f;
    p->still_time = 0.0f;
    v4(p->still_pos, start);
    proj_update_launched(p, 1e-6f);
}

void proj_update_launched(ProjectileObj *p, float dt)                     /* 0xd6530 */
{
    if (p->done) return;
    float t = p->time;
    float n[4] = { p->target[0] - p->start[0], p->target[1] - p->start[1], 0.0f,
                   p->target[3] - p->start[3] };
    coll_normalize_xbox(n);
    D s = (D)dt * p->speed;
    float sf = (float)s;
    float v[4];
    v[0] = (float)((D)p->pos[0] + n[0] * s);
    v[1] = (float)((D)p->pos[1] + (float)((D)n[1] * sf));
    v[2] = (float)((D)n[2] * sf);
    v[3] = (float)((D)p->pos[3] + (float)((D)n[3] * sf));
    float m[4][4];
    m_identity(m);
    m_translate(m, v[0], v[1], v[2]);                       /* 0x2b840 */
    float z = (float)(((D)t * p->vz + p->start[2]) - (D)t * p->gravity * t * C_HALF);
    float pitch = p->pitch;
    if (p->time > 0.0f)
        pitch = heading_x87((float)((D)z - p->last_z), (float)((D)t * p->speed - p->last_dist));
    m_rot_y(m, pitch);
    float dot;
    {
        volatile float xx = n[0] * 1.0f, yy = n[1] * 0.0f, zz = n[2] * 0.0f;
        volatile float a = xx + yy;
        dot = a + zz;
    }
    float yaw = (float)acos((D)dot);
    if (n[1] < 0.0f) yaw = (float)((D)proj_two_pi - yaw);
    m_rot_z(m, yaw);
    m_translate(m, 0.0f, 0.0f, z);
    p->last_z = z;
    p->last_dist = (float)((D)t * p->speed);
    v[2] = z;
    m_identity(p->orient);
    float tip[4];
    int t2 = p->type;
    float qz = (float)((D)3.14159274f + yaw);    /* 0x17bc78 + yaw */
    if (t2 == 0x10 || t2 == 0x11 || t2 == 0x12 || t2 == 8 || t2 == 10 || t2 == 0xc) {
        m_rot_y(p->orient, pitch);
        m_rot_z(p->orient, qz);
        float o[4] = { p->length, 0.0f, 0.0f, 1.0f }, r[4];
        transform_coord(r, o, (const float (*)[4])p->orient);
        tip[0] = (float)((D)r[0] + v[0]);
        tip[1] = (float)((D)r[1] + v[1]);
        tip[2] = (float)((D)r[2] + z);
        tip[3] = (float)((D)r[3] + v[3]);
        m_identity(p->orient);
        m_translate(p->orient, (float)((D)p->length * PROJ_C_TAIL), 0.0f, 0.0f);
        m_rot_y(p->orient, (float)((D)3.14159274f * C_HALF - (D)proj_two_pi * p->age * 3.0f));
        m_rot_z(p->orient, qz);
    } else {
        m_rot_y(p->orient, pitch);
        m_rot_z(p->orient, qz);
        float o[4] = { p->length, 0.0f, 0.0f, 1.0f }, r[4];
        transform_coord(r, o, (const float (*)[4])p->orient);
        for (int i = 0; i < 4; i++) tip[i] = (float)((D)r[i] + v[i]);   /* 0x1d710 */
    }
    v4(p->pos, v);
    v4(p->tip, tip);
    float d[4];
    for (int i = 0; i < 4; i++) d[i] = (float)((D)p->pos[i] - p->prev[i]);
    D inv = 1.0 / (D)dt;
    float invf = (float)inv;
    p->vel[0] = (float)(((D)p->pos[0] - p->prev[0]) * inv);   /* (the x difference stays in the x87) */
    p->vel[1] = (float)((D)d[1] * invf);
    p->vel[2] = (float)((D)d[2] * invf);
    p->vel[3] = (float)((D)d[3] * invf);
}

/* ---- Update: the states ------------------------------------------------------------------ */

#ifndef PROJ_C_STILL
#define PROJ_C_STILL      3.0f      /* 0x18ac50: moved this far = not lying still */
#endif
#ifndef PROJ_C_WARN
#define PROJ_C_WARN       0.189999998f  /* 0x17bd80: seconds before the end its target is warned */
#endif
#ifndef PROJ_C_STOP
#define PROJ_C_STOP       2.5f      /* 0x1743bc: slower than this = it comes to rest */
#endif
#ifndef PROJ_C_NUDGE
#define PROJ_C_NUDGE      0.1f      /* 0x18ac68 */
#endif
#ifndef PROJ_C_EPS
#define PROJ_C_EPS        0.01f     /* 0x1702fc */
#endif
#ifndef PROJ_C_TWIST
#define PROJ_C_TWIST      30.0f     /* 0x171080: the trail's twist per second */
#endif
#define C_REST_TIME       1.0f      /* 0x17bc84 / 0x17bc88: a resting one's last second */
#ifndef PROJ_C_KB1
#define PROJ_C_KB1        0.25f     /* 0x170580 */
#define PROJ_C_KB2        0.150000006f  /* 0x1742b4 */
#define PROJ_C_PITCH      0.05f     /* 0x17429c */
#define PROJ_C_SPARK      5.0f      /* 0x170448 */
#ifndef PROJ_C_MIN_TIME
#define PROJ_C_MIN_TIME   1e-5      /* 0x170788 (a double) */
#endif
#endif

float proj_trail_twist;             /* Xbox 0x4acf90 */

/* the SSE dot (MOVSS / MOVHPS lanes: (x x' + y y') + z z') */
static float sse_dot3(const float a[4], const float b[4])
{
    volatile float xx = a[0] * b[0], yy = a[1] * b[1], zz = a[2] * b[2];
    volatile float s = xx + yy;
    return s + zz;
}

/* SetPosition (vtable +0x28 = 0xde630): CEngineObj::SetPosition, then UpdateBoundingInfo */
static void proj_set_position(ProjectileObj *p, const float v[4])
{
    engine_set_position(&p->obj, v[0], v[1], v[2]);
    if (proj_hooks.update_bounds) proj_hooks.update_bounds(p);
}

/* reflect = in_dir mirrored about the normal: 2 (n . in) n - in, the x87 way (the products
 * x, y, z stored, w kept) */
static void proj_mirror(ProjectileObj *p)
{
    D d2 = (D)sse_dot3(p->hit_normal, p->in_dir);
    d2 = d2 + d2;
    for (int k = 0; k < 3; k++) p->reflect[k] = (float)((D)(float)(d2 * p->hit_normal[k]) - p->in_dir[k]);
    p->reflect[3] = (float)(d2 * p->hit_normal[3] - p->in_dir[3]);
}

int proj_release(ProjectileObj *p)                                         /* 0xd5960 */
{
    Obj *c = p->carried;
    if (c) {
        c->flags100 |= 0x20;
        c->flags101 |= 0x02;
        if (proj_hooks.release) proj_hooks.release(c);
    }
    p->done = 1;
    return 0;
}

int proj_unstick(ProjectileObj *p)                                         /* 0xd59e0 */
{
    Obj *par = p->obj.parent;
    if (par && (par->flags114 & OBJ_IS_ANIM)) {
        if (proj_hooks.detach) proj_hooks.detach(par, p);
        p->done = 1;
        return 0;
    }
    if (!par) return 0;
    /* the Xbox returns the low byte of the flags word >> 12 when bit 12 is clear */
    if (!(par->flags101 >> 4 & 1)) return (uint8_t)(par->flags101 >> 4 | par->flags102 << 4);
    return proj_hooks.stuck_parent ? proj_hooks.stuck_parent(par) : 0;
}

/* the end of the flight (0xd5820): from now on it falls free (deflected); one that bounces
 * (FLY_TYPE 2) keeps its speeds along its last two frames' movement */
int proj_end_flight(ProjectileObj *p, const float oldprev[4])
{
    p->state = PROJ_DEFLECTED;
    if (p->fly_type == 2) {
        float sv = sse_len(p->vel), sv0 = sse_len(p->vel0);
        for (int k = 0; k < 4; k++) p->vel0[k] = p->pos[k] - oldprev[k];
        coll_normalize_xbox(p->vel0);
        for (int k = 0; k < 4; k++) p->vel0[k] = (float)((D)sv0 * p->vel0[k]);
        for (int k = 0; k < 4; k++) p->vel[k] = p->tip[k] - p->prev_tip[k];
        coll_normalize_xbox(p->vel);
        for (int k = 0; k < 4; k++) p->vel[k] = (float)((D)sv * p->vel[k]);
    }
    return 0;
}

/* 0x4e250: m = R x m, R the rotation by a about the axis (not normalised), the x87 way */
static void m_rot_axis_pre(float m[4][4], const float ax[3], float a)
{
    float c = (float)cos((D)a), s = (float)sin((D)a);
    D t = 1.0 - (D)c;
    D X = ax[0], Y = ax[1], Z = ax[2];
    float r[4][4];
    memset(r, 0, sizeof r);
    D yt = Y * t, xyt = X * yt, sz = (D)s * Z;
    r[0][0] = (float)(X * t * X + c);
    r[0][1] = (float)(xyt + sz);
    float tz = (float)(t * Z);
    float ta = (float)(t * Z * X), tb = (float)((D)s * Y);
    r[0][2] = (float)((D)ta - tb);
    r[1][0] = (float)(xyt - sz);
    r[1][1] = (float)(yt * Y + c);
    D tzy = (D)tz * Y, sx = (D)s * X;
    r[1][2] = (float)(tzy + sx);
    r[2][0] = (float)((D)tb + ta);
    r[2][1] = (float)(tzy - sx);
    r[2][2] = (float)((D)tz * Z + c);
    r[3][3] = 1.0f;
    float o[4][4];
    pfx_mat_mul((const float (*)[4])r, (const float (*)[4])m, o);
    memcpy(m, o, sizeof o);
}

void proj_update_deflected(ProjectileObj *p, float dt)                    /* 0xd50d0 */
{
    if (p->done) return;
    v4(p->prev, p->pos);
    v4(p->prev_tip, p->tip);
    D t = dt;
    /* the tail and the tip each move with their own velocity (x products kept in the x87) */
    p->pos[0] = (float)(t * p->vel[0] + p->pos[0]);
    for (int k = 1; k < 4; k++) p->pos[k] = (float)((D)(float)(t * p->vel[k]) + p->pos[k]);
    if (!p->blocked) {
        p->tip[0] = (float)(t * p->vel0[0] + p->tip[0]);
        for (int k = 1; k < 4; k++) p->tip[k] = (float)((D)(float)(t * p->vel0[k]) + p->tip[k]);
    } else {    /* spinning: the tip twice as fast */
        p->tip[0] = (float)((D)(float)((D)p->vel0[0] * 2 * t) + p->tip[0]);
        p->tip[1] = (float)((D)(float)((D)p->vel0[1] * 2 * t) + p->tip[1]);
        p->tip[2] = (float)((D)(p->vel0[2] + p->vel0[2]) * t + p->tip[2]);
        p->tip[3] = (float)((D)(float)((D)(p->vel0[3] + p->vel0[3]) * t) + p->tip[3]);
    }
    /* a rigid stick between them, LENGTH long: both ends move half the error */
    float d[4];
    for (int k = 0; k < 4; k++) d[k] = p->tip[k] - p->pos[k];
    float len = sse_len(d);
    D q = ((D)len - p->length) / len;
    D h[4] = { (D)d[0] * 0.5, (D)d[1] * 0.5, (D)d[2] * 0.5, (D)d[3] * 0.5 };
    p->pos[0] = (float)((D)(float)(h[0] * q) + p->pos[0]);
    p->pos[1] = (float)(h[1] * q + p->pos[1]);
    p->pos[2] = (float)(h[2] * q + p->pos[2]);
    p->pos[3] = (float)((D)(float)(h[3] * q) + p->pos[3]);
    p->tip[0] = (float)(p->tip[0] - (D)(float)(h[0] * q));
    p->tip[1] = (float)(p->tip[1] - h[1] * q);
    p->tip[2] = (float)(p->tip[2] - (D)(float)(h[2] * q));
    p->tip[3] = (float)(p->tip[3] - (D)(float)(h[3] * q));
    /* the model turned from +x onto the stick */
    float n[4];
    v4(n, d);
    coll_normalize_xbox(n);
    static const float X1[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
    float dot = sse_dot3(n, X1);
    if (dot == 0.0f) {
        for (int k = 0; k < 3; k++) n[k] = n[k] + PROJ_C_EPS;
        dot = sse_dot3(n, X1);
    }
    float ax[3] = { (float)(0.0 * n[1] - 0.0 * n[2]), (float)((D)n[2] * 1.0 - 0.0 * n[0]),
                    (float)(0.0 * n[0] - (D)n[1] * 1.0) };
    m_identity(p->orient);
    p->tip[0] = p->length; p->tip[1] = 0.0f; p->tip[2] = 0.0f; p->tip[3] = 1.0f;
    m_rot_axis_pre(p->orient, ax, (float)-acos((D)dot));
    float r[4];
    transform_coord(r, p->tip, (const float (*)[4])p->orient);
    for (int k = 0; k < 4; k++) p->tip[k] = (float)((D)p->pos[k] + r[k]);
    /* gravity on both ends */
    D g = -(D)p->gravity;
    float z0 = (float)(t * 0.0);
    p->vel[0] = (float)((D)z0 + p->vel[0]);
    p->vel[1] = (float)((D)z0 + p->vel[1]);
    p->vel[2] = (float)(t * g + p->vel[2]);
    p->vel[3] = (float)((D)dt + p->vel[3]);
    p->vel0[0] = (float)((D)z0 + p->vel0[0]);
    p->vel0[1] = (float)((D)z0 + p->vel0[1]);
    p->vel0[2] = (float)(g * t + p->vel0[2]);
    p->vel0[3] = (float)((D)dt + p->vel0[3]);
}

/* a world query along a segment (ClCollision::isPointCollisionAll) */
static void proj_query(CollArg *a, const float from[4], const float to[4], uint32_t types,
                       uint32_t coll_mask, const struct CollObj *ex0, const struct CollObj *ex1)
{
    memset(a, 0, sizeof *a);
    v4(a->start, from);
    v4(a->end, to);
    for (int k = 0; k < 4; k++) a->dir[k] = to[k] - from[k];
    a->exclude[0] = ex0;
    a->exclude[1] = ex1;
    a->type_mask = types;
    a->tri_mask = 4;
    a->coll_mask = coll_mask;
    if (coll_world) world_point_collision_all(coll_world, a);
}

/* one end of a falling projectile against the world (0xd6b40's two halves): on a hit it goes
 * back to last frame's place, onto the surface (a floor, normal z > 1/2; the tail also 0.1 off
 * it) or, off a wall it hit within the first tenth of the way, 0.1 out along the normal;
 * it bounces off along the mirror direction at the tail's speed / the end's DAMPEN (1 off
 * walls). Returns whether it hit; *floor, *tri as found */
static int proj_end_hit(ProjectileObj *p, float *end, const float *last, float *vel, float damp,
                        uint32_t coll_mask, int nudge_floor, int *floor, const CollTri **tri)
{
    CollArg a;
    float from[4], d[4];
    v4(from, last);
    for (int k = 0; k < 4; k++) d[k] = end[k] - last[k];
    proj_query(&a, from, end, 0, coll_mask, NULL, NULL);
    *tri = a.tri;
    if (!(a.flags & 1)) return 0;
    v4(p->hit_normal, a.normal);
    static const float Z1[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    *floor = sse_dot3(p->hit_normal, Z1) > C_HALF;
    for (int k = 0; k < 4; k++) p->in_dir[k] = -d[k];
    coll_normalize_xbox(p->in_dir);
    proj_mirror(p);
    v4(end, last);
    D t = a.t;
    if (*floor) {
        end[0] = (float)((D)d[0] * t + end[0]);
        end[1] = (float)((D)d[1] * t + end[1]);
        for (int k = 2; k < 4; k++) end[k] = (float)((D)(float)((D)d[k] * t) + end[k]);
        if (nudge_floor) {
            D c = PROJ_C_NUDGE;
            end[0] = (float)(p->hit_normal[0] * c + end[0]);
            end[1] = (float)(p->hit_normal[1] * c + end[1]);
            for (int k = 2; k < 4; k++) end[k] = (float)((D)(float)(p->hit_normal[k] * c) + end[k]);
        }
    } else if (a.t < PROJ_C_NUDGE) {
        for (int k = 0; k < 4; k++) end[k] = (float)((D)end[k] + (float)((D)0.1f * p->hit_normal[k]));
    }
    p->time = 0.0f;
    D s = (D)sse_len(p->vel) / (*floor ? damp : 1.0f);
    for (int k = 0; k < 4; k++) vel[k] = (float)(s * p->reflect[k]);
    p->spin_rate = 0.0f;
    return 1;
}

void proj_check_deflected(ProjectileObj *p)                                /* 0xd6b40 */
{
    int rest = 1, floor1 = 0, floor2 = 0;
    const CollTri *t1 = NULL, *t2 = NULL;
    int h1 = proj_end_hit(p, p->pos, p->prev, p->vel, p->dampen[1], 4, 1, &floor1, &t1);
    if (h1 && (p->type != 10 || t1)) rest = floor1;
    int h2 = proj_end_hit(p, p->tip, p->prev_tip, p->vel0, p->dampen[2], 1, 0, &floor2, &t2);
    if (h2 && !floor2) rest = 0;      /* (a tip on a floor leaves it as it was) */
    if (p->type == 10) {
        if (!(h1 && t1) && !(h2 && t2)) return;
        if (!(sse_len(p->vel) < PROJ_C_STOP)) return;
    } else {
        if (!rest) return;
        if (!(sse_len(p->vel) < PROJ_C_STOP)) return;
        if (!(sse_len(p->vel0) < PROJ_C_STOP)) return;
    }
    p->state = PROJ_STOPPED;
    p->lifetime = (float)((D)C_REST_TIME + p->age);
    if (p->carried) proj_release(p);
}

/* off a surface (0xd5a40): the mirror direction, the tail back where it was last frame (the
 * bombs 4 and 0x1a at the hit point), the tail's velocity along the mirror at speed / INITIAL
 * DAMPEN, the tip's half way between the normal and the mirror */
void proj_deflect(ProjectileObj *p, const float normal[4], float t)
{
    float d[4];
    for (int k = 0; k < 4; k++) d[k] = p->pos[k] - p->prev[k];
    v4(p->hit_normal, normal);
    for (int k = 0; k < 4; k++) p->in_dir[k] = -d[k];
    coll_normalize_xbox(p->in_dir);
    proj_mirror(p);
    if (p->type == 4 || p->type == 0x1a) {
        p->pos[0] = (float)((D)d[0] * t + p->prev[0]);
        for (int k = 1; k < 4; k++) p->pos[k] = (float)((D)(float)((D)d[k] * t) + p->prev[k]);
    } else {
        v4(p->pos, p->prev);
    }
    D s = (D)sse_len(p->vel) / p->dampen[0];
    for (int k = 0; k < 4; k++) p->vel[k] = (float)(s * p->reflect[k]);
    float h[4];
    h[0] = (float)(((D)p->hit_normal[0] + p->reflect[0]) * C_HALF);
    h[1] = (float)(((D)p->hit_normal[1] + p->reflect[1]) * C_HALF);
    h[2] = (float)((D)(float)((D)p->hit_normal[2] + p->reflect[2]) * C_HALF);
    h[3] = (float)((D)(float)((D)p->hit_normal[3] + p->reflect[3]) * C_HALF);
    D s2 = (D)sse_len(p->vel) / p->dampen[0];
    for (int k = 0; k < 4; k++) p->vel0[k] = (float)((D)h[k] * s2);
}

/* the record's impact effects at the position: explosion (with its camera shake), particle,
 * sound */
static void proj_impact_effects(ProjectileObj *p)
{
    const ProjectileRecord *r = p->rec;
    if (r->impact_explosion != -1) {
        blast_create(r->impact_explosion, p->pos, p->obj.parent);
        if (proj_hooks.shake) proj_hooks.shake(p);
    }
    if (r->impact_particle != -1 && proj_hooks.particle) {
        float dir[4] = { p->obj.rot.x, p->obj.rot.y, p->obj.rot.z, 1.0f };   /* (+0xe0) */
        proj_hooks.particle(r->impact_particle, p->pos, dir);
    }
    if (r->impact_sound != -1 && proj_hooks.sound) proj_hooks.sound(r->impact_sound, p->pos);
}

/* the explosive types' impact (0xda110): the lava bomb 4 (0xd7530) and the type 0x1a
 * (0xd9f10) burst at the hit point - particles, the projectile's own camera shake, a sound,
 * blast 9 / 10 with the projectile's BlastThrowParams, the flight particle stopped, done;
 * type 7 (0xd5780) stops its particle and shakes the pad near the player; type 9 (0xd5750)
 * lets its carried actor go (flags +0x110 bit 5, anim input 6) */
static void proj_explode(ProjectileObj *p, const CollArg *a, float dt)    /* 0xda110 */
{
    (void)dt;
    int t = p->type;
    if (t == 9) {
        if (p->carried) { p->carried->flags100 |= 0x20; anim_input(p->carried, 6); }
        return;
    }
    if (t == 7) {
        if (proj_hooks.particle_stop) proj_hooks.particle_stop(p->particle);
        if (proj_hooks.rumble_near) proj_hooks.rumble_near(p);
        return;
    }
    if (t != 4 && t != 0x1a) return;
    float at[4];
    v4(at, p->pos);
    if (a) {   /* the hit point again, from last frame's position */
        D tt = a->t;
        float dz = p->pos[2] - p->prev[2], dw = p->pos[3] - p->prev[3];
        at[0] = (float)((D)p->prev[0] + (float)(((D)p->pos[0] - p->prev[0]) * tt));
        at[1] = (float)((D)(float)(((D)p->pos[1] - p->prev[1]) * tt) + p->prev[1]);
        at[2] = (float)((D)(float)((D)dz * tt) + p->prev[2]);
        at[3] = (float)((D)(float)((D)dw * tt) + p->prev[3]);
    }
    float dir[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    if (t == 4) {
        if (!p->f5b0) {
            if (proj_hooks.particle) {
                proj_hooks.particle(0x73, at, dir);
                proj_hooks.particle(0x74, at, dir);
                proj_hooks.particle(0x6f, at, dir);
            }
        } else {   /* turned the way it came from the start */
            dir[2] = heading_x87(-(p->start[0] - at[0]), p->start[1] - at[1]);
            if (proj_hooks.particle) proj_hooks.particle(0x84, at, dir);
        }
    } else if (proj_hooks.particle) {
        proj_hooks.particle(0x103, at, dir);
        proj_hooks.particle(0x103, at, dir);
    }
    if (proj_hooks.shake) proj_hooks.shake(p);
    if (t == 0x1a && proj_hooks.burst_flash) proj_hooks.burst_flash(15.0f);   /* 0xd9dc0 */
    if (proj_hooks.sound2d) proj_hooks.sound2d(0x9ad);    /* ClGameSound 0xc3640(id, 1, 0, 0, 1, 0) */
    blast_create(t == 4 ? 9 : 10, at, p->obj.parent);
    memcpy(&blast_throw_params, p->blast_throw, sizeof blast_throw_params);
    if (proj_hooks.particle_stop) proj_hooks.particle_stop(p->particle);
    p->done = 1;
}

/* ---- handleLaunchedCollision: characters and props (0xda180's object part) ---------------- */

float proj_spin_scale;              /* Xbox 0x4acf70: a glanced-off one's spin rate / 2.5 */
int proj_player_hittable = 1;       /* Xbox 0x1bb2a4 (0xd1bf0): 0 = shots pass the player by */
uint8_t proj_thrown_damage;         /* Xbox 0x43b191: the player's thrown weapons use PERFECT_MULT */
uint32_t proj_crt_seed = 1;         /* the CRT rand()'s seed (Xbox per-thread data +0x14) */

static int crt_rand(void)           /* _rand 0x10011d */
{
    proj_crt_seed = proj_crt_seed * 0x343fdu + 0x269ec3u;
    return (int)(proj_crt_seed >> 16 & 0x7fff);
}

static int is_actor(const Obj *o) { return o && (o->flags114 & OBJ_IS_ACTOR); }
static int is_warg(const Obj *o)    /* SfIsWarg 0x86be0 */
{
    return o && (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}
static int is_side(const Obj *o) { return o->type == 1 || o->type == 2 || o->type == 0x17; }
/* 0xd4ff0: an actor whose hits sound like stone / wood (kinds 4, 0x47, 0x4f, 0x65) */
static int is_hard(const Obj *o)
{
    return is_actor(o) && (o->enemy_id == 4 || o->enemy_id == 0x47 || o->enemy_id == 0x4f || o->enemy_id == 0x65);
}

/* 0xd62f0: is `from` within `half` radians of the way `o` (heading h) faces? */
static int facing(const Obj *o, float h, const Obj *from, float half)
{
    D a = (D)heading_x87(-(from->pos.x - o->pos.x), from->pos.y - o->pos.y) - h;
    D pi = 3.14159274f;
    if (pi < a) a = a - (pi + pi);
    if (a < -pi) a = pi + pi + a;
    if (a < 0.0) a = -a;
    return a < (D)half;
}

/* 0x25800: m = m x R(x, y, z), the rows of CEngineObj's rotation, the x87 way */
static void m_rot_euler(float m[4][4], float x, float y, float z)
{
    D sx = (float)sin((D)x), cx = (float)cos((D)x);
    D sy = (float)sin((D)y), cy = (float)cos((D)y);
    D sz = (float)sin((D)z), cz = (float)cos((D)z);
    float r[4][4];
    memset(r, 0, sizeof r);
    r[0][0] = (float)(cz * cy); r[0][1] = (float)(sz * cy); r[0][2] = (float)-sy;
    D czsy = cz * sy, szsy = sz * sy;
    r[1][0] = (float)(sx * czsy - sz * cx);
    r[1][1] = (float)(sx * szsy + cz * cx);
    r[1][2] = (float)(cy * sx);
    r[2][0] = (float)(czsy * cx + sz * sx);
    r[2][1] = (float)(szsy * cx - cz * sx);
    r[2][2] = (float)(cy * cx);
    r[3][3] = 1.0f;
    m_mul_r(m, r);
}

/* (x, y, z, 1) x m (0x2f710: SSE, ((x r0 + y r1) + z r2) + r3) */
static void m_transform_sse(float out[4], const float v[4], const float m[4][4])
{
    for (int k = 0; k < 4; k++) {
        volatile float a = v[0] * m[0][k], b = v[1] * m[1][k], c = v[2] * m[2][k];
        volatile float s = a + b;
        s = s + c;
        out[k] = s + m[3][k];
    }
}

/* 0xd5d90: off a blocking actor - turned up to half a turn each way at random about x and
 * y from straight back, out at 1.5 x INITIAL DAMPEN, moved up to 2 at random, spinning */
static void proj_glance(ProjectileObj *p, Obj *actor)
{
    if (world.player == p->obj.parent && p->charged && p->f53a) { p->blocked = 0; return; }
    if (p->blocked) { p->spin_rate = 0.0f; return; }
    p->blocked = 1;
    proj_set_position(p, p->tip);
    if (proj_hooks.block_point) proj_hooks.block_point(actor, p->tip);   /* (CActor +0x480) */
    {   /* CActor 0x80690: sparks at the tip, pulled within PROJ_C_SPARK of the actor (flat) */
        float d[4] = { p->tip[0] - actor->pos.x, p->tip[1] - actor->pos.y, 0.0f, p->tip[3] - 1.0f };
        float len = sse_len(d);
        if (PROJ_C_SPARK < len) {
            D f = (D)PROJ_C_SPARK / len;
            for (int k = 0; k < 4; k++) d[k] = (float)((D)d[k] * f);
        }
        float at[4] = { (float)((D)actor->pos.x + d[0]), (float)((D)actor->pos.y + d[1]), p->tip[2], 1.0f };
        int32_t snd[3] = { 0xab, 0xac, 0xad };
        if (is_hard(actor)) snd[0] = snd[1] = snd[2] = 0xdd;
        sparks_create(actor, NULL, at, 0x5a, snd);
    }
    float d[4] = { -p->vel[0], -p->vel[1], -p->vel[2], -p->vel[3] };
    coll_normalize_xbox(d);
    float r1 = (float)(pfx_rand() - C_HALF), r2 = (float)(pfx_rand() - C_HALF), r3 = (float)(pfx_rand() - C_HALF);
    float m[4][4];
    m_identity(m);
    D pi = 3.14159274f;
    m_rot_euler(m, (float)(pi * r1), (float)(pi * r2), 0.0f);
    float n[4];
    m_transform_sse(n, d, (const float (*)[4])m);
    p->state = PROJ_DEFLECTED;
    p->dampen[0] = 1.5f;
    proj_deflect(p, n, 0.899999976f);
    D a = ((D)r1 + C_HALF) * 2, b = (D)r2 * 2;
    float c = (float)((D)r3 * 2);
    p->pos[0] = (float)(a + p->pos[0]);
    p->pos[1] = (float)(b + p->pos[1]);
    p->pos[2] = (float)((D)c + p->pos[2]);
    p->pos[3] = (float)((D)p->pos[3] + C_ONE);
    p->tip[0] = (float)(a + p->tip[0]);
    p->tip[1] = (float)(b + p->tip[1]);
    p->tip[2] = (float)((D)c + p->tip[2]);
    p->tip[3] = (float)((D)p->tip[3] + C_ONE);
    proj_set_position(p, p->tip);
    p->spin_rate = (float)((D)proj_spin_scale * PROJ_C_STOP);
}

static int bone_hit(ProjectileObj *p, Obj *o, float pos[4], float dir[4], int mode)   /* 0xd9d80 */
{
    return proj_hooks.bone_hit ? proj_hooks.bone_hit(p, o, pos, dir, mode) : -1;
}

/* the object part of 0xda180: `o` the object hit, mult the damage factor */
static void proj_hit_object(ProjectileObj *p, CollArg *a, float dt, Obj *o, float mult)
{
    Obj *par = p->obj.parent;
    Obj *attacker = world.player;
    float pos[4] = { 0 }, dir[4] = { 0 };   /* (left unset on some paths on the Xbox: stack data) */
    int bone = -1;
    if (is_actor(par)) {
        attacker = par;
        msg_defer_simple(MSG_YOUR_WEAPON_COLLIDED, par, o, 0);  /* MessageManager 0xc7130: hit what it aimed at */
    } else if (is_actor(o)) {
        attacker = o;
    }
    if (!is_actor(o)) {   /* a prop */
        if (o->flags114 & OBJ_IS_PROP) {
            if (p->type == 0x18) {
                p->done = 1;
                if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 1);
            } else {
                p->state = PROJ_DEFLECTED;
                proj_deflect(p, a->normal, a->t);
                proj_explode(p, a, dt);
            }
        }
        goto struck;
    }
    if (attacker && attacker != o && is_side(o) && is_side(attacker) &&
        !(versus_hero(o) && versus_hero(attacker) && !versus_mates(attacker, o))) { p->done = 1; return; }  /* friendly fire (port: not
                                                                             between a Versus match's opponents) */
    if (o == world.player && !proj_player_hittable) { p->done = 1; return; }
    if (versus_on && attacker) versus_shot_landed(attacker, o);      /* (port: whose shot it was, for the match's count) */
    if (p->type == 0x18) {
        p->done = 1;
        if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 1);
        anim_input(o, 0x13);
        goto struck;
    }
    if ((o->flags49c & ACTOR_BLOCKING) || (is_warg(o) && o->brain && o->enemy_id == 0x5e && o->brain->ctrl.state == 10)) {
        /* blocking, or the warg rearing: facing the shot (the player always) */
        if (o == world.player || (attacker && facing(o, o->rot.z, attacker, (float)((D)3.14159274f * C_HALF)))) {
            const EnemyRecord *er = enemy_db_record(o->enemy_id);
            if (er && (er->id == 2 || er->id == 0x1e)) {   /* a shield */
                if (!p->charged) {
                    float at[4] = { p->obj.pos.x, p->obj.pos.y, p->obj.pos.z, 1.0f };
                    bone = bone_hit(p, o, pos, dir, 1);
                    if (bone != -1) {   /* stuck in the shield */
                        if (proj_hooks.knockback && attacker)
                            proj_hooks.knockback(o, attacker, (float)((D)3.14159274f * PROJ_C_KB1), (float)((D)3.14159274f * PROJ_C_KB2));
                        static const float up[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                        if (proj_hooks.particle) proj_hooks.particle(0x160, at, up);
                        float pitch = (float)(pfx_rand() * PROJ_C_NUDGE - PROJ_C_PITCH);
                        if (proj_hooks.sound_pitch) proj_hooks.sound_pitch(is_hard(o) ? 0xdd : 0x213, 0.75f, pitch, at);
                        p->state = PROJ_STUCK;
                        p->blocked = 1;
                        if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 0);
                        if (proj_hooks.stun) {
                            if (p->type == 0x17) proj_hooks.stun(o, 5.0f, 0x145);
                            else if (p->type == 0x16) proj_hooks.stun(o, 5.0f, 3);
                        }
                        goto struck;
                    }
                } else {
                    msg_defer_simple(MSG_BREAK_SHIELD, o, NULL, 0);
                }
            }
            proj_glance(p, o);
            if (o == world.player && proj_hooks.rumble) proj_hooks.rumble();
            anim_input(o, 0x31);
            Brain *br = o->brain;
            if (br && par && !(proj_hooks.brain_busy && proj_hooks.brain_busy(br->body))) {
                br->target = par;
                brain_ctrl_input(&br->ctrl, INP_TARGET_CHANGE);
            }
            goto struck;
        }
    }
    if (p->type == 0x17) goto struck;
    bone = bone_hit(p, o, pos, dir, p->charged ? 2 : 0);
    if (bone == -1 || !proj_is_permanent(p)) {   /* missed the body: off it */
        p->state = PROJ_DEFLECTED;
        proj_deflect(p, a->normal, a->t);
        proj_explode(p, a, dt);
        if (p->type != 10) {
            for (int k = 0; k < 4; k++) dir[k] = a->dir[k];
            for (int k = 0; k < 4; k++) pos[k] = (float)((D)(float)((D)a->dir[k] * a->t) + a->start[k]);
            if (p->f53a && (o->flags114 & OBJ_IS_GAME) && proj_hooks.kill) proj_hooks.kill(o);
            p->done = 1;
        }
    } else {   /* in the body: stuck */
        p->state = PROJ_STUCK;
        if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 0);
        if (p->charged) {   /* pinned: the actor is carried along the shot */
            float d[4];
            for (int k = 0; k < 4; k++) d[k] = (float)((D)p->tip[k] - p->pos[k]);
            for (int k = 0; k < 4; k++) pos[k] = p->pos[k];
            for (int k = 0; k < 4; k++) dir[k] = -d[k];
            coll_normalize_xbox(d);
            if (proj_hooks.pin) proj_hooks.pin(o, d, p->pos);   /* CActor +0x470 / +0x480 / +0x4ac */
        }
        if (o->type == 1 || o->type == 2) p->done = 1;
        if (o->enemy_id == 0xc) p->done = 1;
    }
struck:
    if (p->blocked) return;
    {
        int dmg = (int)(int64_t)((D)p->rec->damage * mult);   /* (__ftol) */
        if (p->charged) dmg *= 4;
        int kind = 5;
        if (attacker == world.player) {
            if (proj_hooks.has_ability && proj_hooks.has_ability(0x27) && proj_hooks.hero && proj_hooks.hero() == 2)
                dmg = dmg + dmg / 4;
            kind = proj_hooks.hit_kind ? proj_hooks.hit_kind() : 5;
        }
        if (p->rec->fire_chance > 0 && crt_rand() % 100 < p->rec->fire_chance) kind = 7;   /* set alight */
        if (p->type == 0x18) kind = 0xb;
        msg_struck_by_weapon(o, &p->obj, attacker, pos, dir, dmg, kind, bone, 1);
        if (is_actor(o)) {
            float away[4] = { dir[0], dir[1], dir[2], dir[3] };
            if (attacker) {
                for (int k = 0; k < 4; k++) away[k] = (float)((D)(k == 0 ? attacker->pos.x : k == 1 ? attacker->pos.y : k == 2 ? attacker->pos.z : 1.0f)
                                                         - (k == 0 ? o->pos.x : k == 1 ? o->pos.y : k == 2 ? o->pos.z : 1.0f));
                away[2] = 0.0f;
                coll_normalize_xbox(away);
            }
            Obj *weapon = p->obj.flags114 & OBJ_IS_GAME ? &p->obj : NULL;
            if (proj_hooks.hit_spark) proj_hooks.hit_spark(o, away, pos, attacker, weapon, kind, dmg);
            if (proj_hooks.hit_blood) proj_hooks.hit_blood(o, away, pos, attacker, weapon, kind, dmg, 1);
        }
        if (p->f53a && (o->flags114 & OBJ_IS_GAME) && proj_hooks.kill) proj_hooks.kill(o);
        const ProjectileRecord *r = p->rec;
        if (r->impact_explosion != -1) {
            blast_create(r->impact_explosion, p->pos, p->obj.parent);
            if (proj_hooks.shake) proj_hooks.shake(p);
        }
        if (r->impact_particle != -1 && proj_hooks.particle) {
            float rd[4] = { p->obj.rot.x, p->obj.rot.y, p->obj.rot.z, 1.0f };
            proj_hooks.particle(r->impact_particle, p->pos, rd);
        }
        if (r->impact_sound != -1 && proj_hooks.sound) {
            int s = r->impact_sound;
            if (p->fly_type == 0 && is_hard(o)) s = 0xdd;
            proj_hooks.sound(s, p->pos);
        }
    }
}
void proj_hit(ProjectileObj *p, CollArg *a, float dt)                      /* 0xda180 */
{
    float mult = 1.0f;   /* the player's thrown weapons: their PERFECT_MULT */
    Obj *pl = world.player;
    if (p->obj.parent == pl && pl && p->type > 0xc && p->type < 0x18 && proj_thrown_damage) {
        const EnemyRecord *er = enemy_db_record(pl->enemy_id);
        if (er) mult = er->perfect_mult;
    }
    if (p->type == 0x18 && proj_hooks.shake_heavy) proj_hooks.shake_heavy();
    if (a->obj) {   /* a character or a prop */
        if (a->obj->obj) proj_hit_object(p, a, dt, a->obj->obj, mult);
        return;
    }
    if (p->type == 0x18) {   /* the heavy one ends where it lands */
        proj_impact_effects(p);
        proj_explode(p, a, dt);
        p->done = 1;
        return;
    }
    int st = PROJ_DEFLECTED;
    if (p->type != 10 && p->type != 8 && a->tri && (((const uint8_t *)a->tri)[0x4d] & 1)) st = PROJ_STOPPED;
    p->state = st;
    if (st == PROJ_STOPPED) {   /* a surface that holds it: it stays at the hit point */
        D t = a->t;
        float d[4], last[4];
        for (int k = 0; k < 4; k++) d[k] = p->pos[k] - p->prev[k];
        v4(last, p->prev);
        for (int k = 0; k < 3; k++) p->pos[k] = (float)((D)(float)((D)d[k] * t) + last[k]);
        p->pos[3] = 1.0f;
        p->prev[3] = 1.0f;
        return;
    }
    proj_deflect(p, a->normal, a->t);
    proj_impact_effects(p);
    proj_explode(p, a, dt);
    p->time = 0.0f;
}

void proj_check_launched(ProjectileObj *p, float dt)                       /* 0xdad20 */
{
    Obj *par = p->obj.parent;
    const struct CollObj *ex0 = par && (par->flags114 & OBJ_IS_COLL) ? par->coll : NULL;
    uint32_t types = 0x80008e;   /* actors (1-3), 7, 0x17 */
    if (p->type == 4 || p->type == 9 || p->type == 0x1a) types = 0;
    else if (p->type == 0x18) types = 0x88;
    CollArg a;
    proj_query(&a, p->prev, p->pos, types, 4, ex0, p->owner_coll);
    if (a.flags & 1) proj_hit(p, &a, dt);
    if (par && (par->flags114 & OBJ_IS_ACTOR) && par == world.player && proj_hooks.bone_hits) proj_hooks.bone_hits(p);
}

void proj_update(ProjectileObj *p, float dt)                               /* 0xdb150 */
{
    if (p->done) return;
    p->time = (float)((D)dt + p->time);
    p->age = (float)((D)dt + p->age);
    if (p->lifetime < p->age) p->done = 1;
    float dv[4];
    for (int k = 0; k < 4; k++) dv[k] = p->still_pos[k] - p->pos[k];
    if (PROJ_C_STILL < sse_len(dv)) {
        v4(p->still_pos, p->pos);
        p->still_time = 0.0f;
    }
    p->still_time = (float)((D)dt + p->still_time);
    D last_sec = (D)p->lifetime - C_REST_TIME;
    if (C_ONE < p->still_time && (p->state == 0 || p->state == 2 || p->state == 1) && p->age < last_sec)
        p->age = (float)last_sec;
    if (p->type != 10 && last_sec <= p->age) {   /* fading out over the last second */
        D f = (D)p->lifetime - p->age;
        if (f < 0.0) f = 0.0;
        proj_set_alpha(p, (float)(f / C_REST_TIME));
    }
    if (p->done) return;
    float oldprev[4];
    v4(oldprev, p->prev);
    v4(p->prev, p->pos);
    v4(p->prev_tip, p->tip);
    switch (p->state) {
    case PROJ_LAUNCHED:
        proj_update_launched(p, dt);
        proj_check_launched(p, dt);
        if (p->flight_time <= p->time && !proj_end_flight(p, oldprev)) return;
        proj_set_position(p, p->tip);
        if (p->obj.parent && p->obj.parent == world.player) {   /* the player's shot leaves a trail */
            proj_trail_twist = (float)((D)dt * PROJ_C_TWIST + proj_trail_twist);
            D two_pi = (D)3.14159274f + 3.14159274f;
            if (two_pi < proj_trail_twist) proj_trail_twist = (float)(proj_trail_twist - two_pi);
            uint32_t colour = 0x20ffffffu;
            if (proj_hooks.has_ability && proj_hooks.has_ability(0x27) && proj_hooks.hero && proj_hooks.hero() == 2)
                colour = 0x2000ffffu;
            if (proj_hooks.trail) proj_hooks.trail(p, colour, proj_trail_twist);
        }
        proj_set_position(p, p->pos);
        if (p->time < p->flight_time && p->target_actor && proj_hooks.warn_target &&
            (D)p->flight_time - p->time < PROJ_C_WARN)
            proj_hooks.warn_target(p);
        break;
    case PROJ_STOPPED:
        if (p->lifetime <= p->age) { p->done = 1; return; }
        break;
    case PROJ_DEFLECTED:
        proj_update_deflected(p, dt);
        proj_check_deflected(p);
        if (!p->done && p->age < p->lifetime) break;
        if (!proj_release(p)) return;
        break;
    case PROJ_STUCK:
        p->pos[0] = p->obj.matrix[3][0]; p->pos[1] = p->obj.matrix[3][1]; p->pos[2] = p->obj.matrix[3][2];
        p->pos[3] = 1.0f;
        if (p->age < p->lifetime) break;
        if (!proj_unstick(p)) return;
        break;
    }
    proj_set_position(p, p->pos);
    if (proj_hooks.particle_follow) proj_hooks.particle_follow(p);
}

/* ---- ClProjectileManager ---------------------------------------------------------------- */

void proj_manager_init(void)                                                /* 0xd4100 */
{
    ProjManager *m = &proj_manager;
    m->num_projectiles = 0;
    m->nactive = m->nfree = m->nelem = 0;
    m->elapsed = 0.0f;
}

/* CreateProjectile (Xbox 0xf4800): a level's projectile record (type 0x11; 32 in each level). Its
 * data: {has, count}, then count x {type, then the hashes of four assets: kind 2 (a tag-200
 * model), kind 4, kind 8, kind 1 (a tag-300 texture)}. With `has` set and a count other than 0 /
 * -1, each type's four go to the asset tables (setters 0xd4000-0xd4060, no bounds check; the port
 * keeps types below PROJ_TYPES). The Xbox stores the level's CAsset of that kind and hash (0 if
 * none); the port stores the hash (nothing in the game code reads the tables but the projectiles'
 * copies in assets[]; the drawing finds the asset by it). Then a ClProjectileObj (0x5d0 bytes,
 * the constructor 0xd6380 over ClGameObj's 0x8cf70) with the record's hash (+0x14) and name
 * (+0x18), given to the free pool when `has` is set. It is not in the object table: configure
 * registers it when it is fired. */
void proj_create_from_record(const uint8_t *record, uint32_t hash)
{
    const uint8_t *d = record + 8 + rd32(record + 4);
    uint32_t has = rd32(d);
    if (has) {
        uint32_t n = rd32(d + 4);
        if (n != 0xffffffffu && n != 0)
            for (uint32_t i = 0; i < n; i++) {
                const uint8_t *e = d + 8 + 20 * i;
                int32_t type = (int32_t)rd32(e);
                if (type < 0 || type >= PROJ_TYPES) continue;
                for (int k = 0; k < 4; k++) proj_manager.asset[k][type] = (int32_t)rd32(e + 4 + 4 * k);
            }
    }
    ProjectileObj *p = level_alloc(sizeof *p);
    /* ClGameObj's constructor (0x8cf70): the CGameObj base's defaults (Xbox +0x110..+0x112 =
     * 60 7d 02, +0x124 = 0x17), then its own fields */
    p->obj.flags100 = 0x60;
    p->obj.flags101 = 0x7d;
    p->obj.flags102 = 0x02;
    p->obj.flags114 = OBJ_IS_ENGINE | OBJ_IS_SCRIPT | OBJ_IS_COLL | OBJ_IS_GAME;
    gameobj_init_fields(&p->obj);
    proj_construct(p);
    p->obj.hash = hash;
    p->obj.name = (const char *)record + 8;
    p->obj.record = record;
    if (has) proj_add_to_free_pool(p);
}

void proj_add_to_free_pool(ProjectileObj *p)                                /* 0xd4140 */
{
    ProjManager *m = &proj_manager;
    if (!p || m->nelem >= PROJ_POOL) return;
    int i = m->nelem++;
    m->elem[i].obj = p;
    m->elem[i].time = 0.0f;
    m->free_[m->nfree++] = i;
}

static int elem_index(const ProjElem *e) { return (int)(e - proj_manager.elem); }

void proj_remove(ProjElem *e)                                               /* 0xd4260 */
{
    ProjManager *m = &proj_manager;
    ProjectileObj *p = e->obj;
    if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 1);
    if (proj_reports_landing(p) && proj_hooks.landed) proj_hooks.landed(p->obj.parent, p->pos);
    world_unregister(&p->obj, 0x11);
    if (proj_hooks.scene_unregister) proj_hooks.scene_unregister(p);
    if (m->nactive > 0) {
        int idx = elem_index(e), k;
        for (k = 0; k < m->nactive && m->active[k] != idx; k++) {}
        if (k < m->nactive) {
            memmove(m->active + k, m->active + k + 1, (size_t)(m->nactive - k - 1) * sizeof *m->active);
            m->nactive--;
            m->free_[m->nfree++] = idx;
            m->num_projectiles--;
        }
    }
    Obj *par = p->obj.parent;
    if (par && (par->flags114 & OBJ_IS_ANIM)) {
        if (proj_hooks.detach) proj_hooks.detach(par, p);
        if (p->obj.flags102 & 1) {      /* Xbox +0x110 bit 16 (PS2 +0x102 bit 0) */
            p->obj.flags102 &= ~1u;
            p->obj.parent = NULL;
        }
    }
}

ProjElem *proj_request(void)                                                /* 0xd4330 */
{
    ProjManager *m = &proj_manager;
    if (m->nactive >= 0x20) {
        float best = 999999.0f;        /* 0x1744c0 */
        int bi = -1;
        for (int k = 0; k < m->nactive; k++)
            if (m->elem[m->active[k]].time < best) { best = m->elem[m->active[k]].time; bi = m->active[k]; }
        if (bi < 0) return NULL;
        proj_remove(&m->elem[bi]);
    }
    if (m->nfree < 1) return NULL;   /* (the Xbox's removeFirstElement gives NULL; the caller crashes) */
    int i = m->free_[0];
    memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
    m->active[m->nactive++] = i;
    if (m->elem[i].obj && proj_hooks.init) proj_hooks.init(m->elem[i].obj);
    m->num_projectiles++;
    return &m->elem[i];
}

void proj_kill_all(void)                                                    /* 0xd43b0 */
{
    while (proj_manager.nactive) proj_remove(&proj_manager.elem[proj_manager.active[0]]);
}

void proj_manager_update(float dt)                                          /* 0xd43e0 */
{
    ProjManager *m = &proj_manager;
    m->elapsed = (float)((D)m->elapsed + dt);
    for (int k = 0; k < m->nactive;) {
        int i = m->active[k];
        ProjectileObj *p = m->elem[i].obj;
        int n = m->nactive;
        if (p->done) {
            proj_remove(&m->elem[i]);
        } else {
            if (proj_hooks.scene_tick) proj_hooks.scene_tick(p);
            obj_set_active(&p->obj, proj_hooks.sector_active ? proj_hooks.sector_active(p) : 1);
        }
        if (m->nactive == n) k++;
    }
}

/* ---- firing ------------------------------------------------------------------------------ */

static void proj_class_update(Obj *o, float dt) { proj_update((ProjectileObj *)o, dt); }
const ObjClass proj_class = { "ClProjectileObj", NULL, proj_class_update, proj_handle_message, NULL, NULL, NULL, NULL };

void proj_configure(ProjectileObj *p)                                       /* 0xd4180 */
{
    p->obj.type = OBJT_PROJECTILE;
    p->obj.cls = &proj_class;
    const ProjectileRecord *r = projectile_db_record(p->type);
    if (!r) return;
    if (r->fly_particle > -1 && proj_hooks.particle_gen) {
        static const float up[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float pos[4] = { p->obj.pos.x, p->obj.pos.y, p->obj.pos.z, 1.0f };
        p->particle = proj_hooks.particle_gen(r->fly_particle, pos, up, 5.0f);
    }
    p->obj.flags100 &= (uint8_t)~0x20;
    world_register(&p->obj);            /* CYoGameData's projectile list + table */
    if (proj_hooks.scene_register) proj_hooks.scene_register(p);   /* + the default sector */
}

/* the steps every fire function shares: a pool element stamped with the time, the setup, the
 * object placed at the start and its rotation re-applied, the projectile configured */
static ProjectileObj *proj_take(void)
{
    ProjElem *e = proj_request();
    if (!e) return NULL;
    e->time = proj_manager.elapsed;
    return e->obj;
}

static void proj_place(ProjectileObj *p, const float start[4])
{
    engine_set_position(&p->obj, start[0], start[1], start[2]);    /* vtable +0x28 */
    if (proj_hooks.update_bounds) proj_hooks.update_bounds(p);
}

int proj_fire(Obj *owner, const float start[4], const float vel[4], int type)          /* 0xd4460 */
{
    ProjectileObj *p = proj_take();
    if (!p) return 0;
    proj_setup(p, start, NULL, vel, type, NULL);   /* (sees the parent of the last shot) */
    proj_place(p, start);
    p->obj.flags102 |= 1;
    p->obj.parent = owner;
    engine_set_rotation(&p->obj, p->obj.rot.x, p->obj.rot.y, p->obj.rot.z);   /* vtable +0x68 */
    proj_configure(p);
    proj_check_launched(p, 0.1f);
    return 1;
}

int proj_fire_from_actor(Obj *owner, const float start[4], const float aim[4], const float vel[4],
                         int type, int charged, Obj *target)                           /* 0xd4500 */
{
    ProjectileObj *p = proj_take();
    if (!p) return 0;
    /* a shooter riding something (a type 3 mount): its collision part is left out */
    struct CollObj *ex = owner && owner->parent && owner->parent->type == 3 ? owner->parent->coll : NULL;
    p->obj.parent = owner;
    p->obj.flags102 |= 1;
    proj_setup(p, start, aim, vel, type, ex);
    proj_place(p, start);
    engine_set_rotation(&p->obj, p->obj.rot.x, p->obj.rot.y, p->obj.rot.z);
    proj_configure(p);
    p->charged = (uint8_t)charged;      /* setIsCharged 0xd6120 */
    p->target_actor = target;
    proj_check_launched(p, 0.1f);
    return 1;
}

int proj_fire_with_actor(Obj *owner, const float start[4], const float aim[4], const float vel[4],
                         int type, Obj *actor)                                         /* 0xd46a0 */
{
    ProjectileObj *p = proj_take();
    if (!p) return 0;
    proj_setup(p, start, aim, vel, type, NULL);
    proj_place(p, start);
    p->obj.parent = owner;
    p->obj.flags102 |= 1;
    engine_set_rotation(&p->obj, p->obj.rot.x, p->obj.rot.y, p->obj.rot.z);
    proj_configure(p);
    p->carried = actor;                 /* carried along until the projectile is done */
    actor->flags100 &= (uint8_t)~0x20;
    actor->flags101 &= (uint8_t)~0x02;
    if (proj_hooks.carry) proj_hooks.carry(actor);
    obj_set_position(actor, start[0], start[1], start[2]);
    proj_check_launched(p, 0.1f);
    return 1;
}

/* ---- the timed shot (setup 0xd99b0, fireProjectileAtWithBlast 0xd45d0) -------------------- */

ProjShakeParams proj_shake_params;  /* ClProjectileManager::smShakeParams (Xbox 0x4acd40) */

/* 0xd6130: the velocity that carries start to aim in `time` under gravity g (x and y at
 * x87 precision against 1 / time, the rest against 1 / time rounded); none under 1e-? s */
static void timed_velocity(float out[4], const float start[4], const float aim[4], float time, float g)
{
    float ng = -g;
    D at = time < 0.0f ? -(D)time : (D)time;
    if (at < PROJ_C_MIN_TIME) { out[0] = out[1] = out[2] = 0.0f; return; }   /* (w left as it was) */
    D dx = (D)aim[0] - start[0], dy = (D)aim[1] - start[1];
    float dz = aim[2] - start[2], dw = aim[3] - start[3];
    float z0 = (float)(0.0 * time);
    float h[4] = { (float)((D)z0 * 0.5), (float)((D)z0 * 0.5), (float)((D)(float)((D)ng * time) * 0.5),
                   (float)((D)time * 0.5) };
    D inv = 1.0 / (D)time;
    float invf = (float)inv;
    float vx = (float)(inv * dx), vy = (float)(dy * invf), vw = (float)((D)dw * invf);
    out[0] = (float)((D)vx - h[0]);
    out[1] = (float)((D)vy - h[1]);
    out[2] = (float)((D)dz * invf - h[2]);
    out[3] = (float)((D)vw - h[3]);
}

void proj_setup_timed(ProjectileObj *p, const float start[4], const float aim[4], float time, float g,
                      int type, struct CollObj *owner)                       /* 0xd99b0 */
{
    p->carried = NULL;
    p->target_actor = NULL;
    p->owner_coll = owner;
    float v[4] = { p->vel[0], p->vel[1], p->vel[2], p->vel[3] };   /* (out's w keeps stack data) */
    timed_velocity(v, start, aim, time, g);
    p->type = type;
    v4(p->start, start);
    p->vz = v[2];
    v4(p->vel, v);
    p->vel[2] = 0.0f;
    v4(p->vel0, p->vel);
    float speed = sse_len(p->vel);
    p->rec = projectile_db_record(type);
    if (!p->rec) return;
    const ProjectileRecord *r = p->rec;
    p->gravity = g;
    p->length = r->length;
    p->range = r->range;
    p->lifetime = r->max_lifetime;
    p->fly_type = r->fly_type;
    p->dampen[0] = r->initial_dampen; p->dampen[1] = r->tip_dampen; p->dampen[2] = r->tail_dampen;
    v4(p->target, aim);
    float dist;
    {   /* 0x1bc50: the squared distance in SSE, then fsqrt */
        float d[4];
        for (int i = 0; i < 4; i++) d[i] = aim[i] - start[i];
        volatile float xx = d[0] * d[0], yy = d[1] * d[1], zz = d[2] * d[2];
        volatile float s = xx + yy;
        s = s + zz;
        dist = (float)sqrt((D)s);
    }
    p->alpha = 1.0f;
    v4(p->pos, start);
    float len = r->length;
    {   /* the last position: two lengths back along the aim line */
        float n[4];
        for (int i = 0; i < 4; i++) n[i] = aim[i] - start[i];
        coll_normalize_xbox(n);
        D ax = (D)n[0] * len, ay = (D)n[1] * len;
        float az = (float)((D)n[2] * len), aw = (float)((D)n[3] * len);
        float ax2 = (float)(ax + ax), ay2 = (float)(ay + ay), aw2 = (float)((D)aw + aw);
        D az2 = (D)az + az;
        p->prev[0] = (float)((D)start[0] - ax2);
        p->prev[1] = (float)((D)start[1] - ay2);
        p->prev[2] = (float)((D)start[2] - az2);
        p->prev[3] = (float)((D)start[3] - aw2);
    }
    p->obj.prev_pos = (Vec3){ p->prev[0], p->prev[1], p->prev[2] };
    p->speed = speed;
    p->flight_time = (float)((D)dist / speed);
    if (p->type == 0x18) p->flight_time = p->lifetime;
    {
        float sp = (float)((D)speed * 0.02f - (D)speed * 0.01f);
        float zz = (float)((D)p->vz * 0.02f - (D)p->vz * 0.01f);
        p->pitch = heading_x87(zz, sp);
    }
    if (p->state == PROJ_STUCK && p->obj.parent && (p->obj.parent->flags114 & OBJ_IS_ANIM) && proj_hooks.detach)
        proj_hooks.detach(p->obj.parent, p);
    for (int k = 0; k < 4; k++)
        p->assets[k] = type > -1 && type < PROJ_TYPES ? proj_manager.asset[k][type] : 0;
    p->state = PROJ_LAUNCHED;
    p->time = 0.0f;
    p->done = 0;
    p->f53a = 0;
    p->particle = 0;
    p->age = 0.0f;
    p->still_time = 0.0f;
    v4(p->still_pos, start);
    proj_update_launched(p, 1e-6f);
}

int proj_fire_with_blast(Obj *owner, const float start[4], const float aim[4], float time, float g,
                         int type, int flag)                                    /* 0xd45d0 */
{
    ProjectileObj *p = proj_take();
    if (!p) return 0;
    proj_setup_timed(p, start, aim, time, g, type, NULL);
    proj_place(p, start);
    p->obj.flags102 |= 1;
    p->obj.parent = owner;
    engine_set_rotation(&p->obj, p->obj.rot.x, p->obj.rot.y, p->obj.rot.z);
    memcpy(p->shake, proj_shake_params.v, sizeof p->shake);
    memcpy(p->shake_b, proj_shake_params.b, sizeof p->shake_b);
    p->f5b0 = (uint8_t)flag;
    memcpy(p->blast_throw, &blast_throw_params, sizeof p->blast_throw);   /* setBlastThrowParams 0xd60e0 */
    proj_shake_params.b[3] = 0;        /* (the shake's "on" byte: one shot only) */
    proj_configure(p);
    proj_check_launched(p, 0.1f);
    return 1;
}

static D sf_randf_unrounded(void)   /* SfRandf (0xf8980) as the x87 returns it */
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

static int ftol_trunc(float f)   /* __ftol (0xff7bc): truncated, the low 32 bits */
{
    if (!(f > -9.2e18f && f < 9.2e18f)) return 0;   /* (NaN / out of range: the x87's 0x80000000...) */
    return (int)(int64_t)f;
}

ProjVolleyTrace proj_volley_trace;

int proj_fire_volley(Obj *owner, const float start[4], const float aim[4], float time, float g,
                     float width, float height, float n_across, float n_up, int type)   /* 0xd4790 */
{
    int na = ftol_trunc(n_across), nu = ftol_trunc(n_up);
    float v[4] = { 0, 0, 0, 0 };   /* (the Xbox's w is a stack word when the time is too short) */
    timed_velocity(v, start, aim, time, g);
    /* a = v x (0, 0, 1), b = a x v; each component one x87 expression rounded to a float */
    float a[4], b[4];
    a[0] = (float)((D)v[1] - (D)v[2] * 0.0);
    a[1] = (float)((D)v[2] * 0.0 - (D)v[0]);
    a[2] = (float)((D)v[0] * 0.0 - (D)v[1] * 0.0);
    a[3] = 0.0f;
    b[0] = (float)((D)a[1] * v[2] - (D)a[2] * v[1]);
    b[1] = (float)((D)a[2] * v[0] - (D)v[2] * a[0]);
    b[2] = (float)((D)v[1] * a[0] - (D)a[1] * v[0]);
    b[3] = 0.0f;
    float lb = sse_len(b), la = sse_len(a);
    D kb = (D)height / ((D)lb * n_up);   /* height across the n_up rows, width across n_across */
    for (int i = 0; i < 4; i++) b[i] = (float)((D)b[i] * kb);
    D ka = (D)width / ((D)la * n_across);
    for (int i = 0; i < 4; i++) a[i] = (float)((D)a[i] * ka);
    float d[4];
    for (int i = 0; i < 4; i++) d[i] = (float)((D)aim[i] - start[i]);
    /* the first corner: start - b x n_up / 2 - a x n_across / 2 (x and w partly unrounded) */
    D h8 = (D)n_across * 0.5, h9 = (D)n_up * 0.5;
    float a8[3] = { (float)((D)a[0] * h8), (float)((D)a[1] * h8), (float)((D)a[2] * h8) };
    D a8w = h8 * a[3];
    float b9[3] = { (float)((D)b[1] * h9), (float)((D)b[2] * h9), (float)((D)b[3] * h9) };
    D cx = (D)start[0] - (D)b[0] * h9;
    float t1 = (float)((D)start[1] - b9[0]), t2 = (float)((D)start[2] - b9[1]), t3 = (float)((D)start[3] - b9[2]);
    float row[4];
    row[0] = (float)(cx - a8[0]);
    row[1] = (float)((D)t1 - a8[1]);
    row[2] = (float)((D)t2 - a8[2]);
    row[3] = (float)((D)t3 - a8w);
    float u[4] = { v[0], v[1], v[2], v[3] };
    coll_normalize_xbox(u);
    int ret = 0;
    ProjVolleyTrace *tr = &proj_volley_trace;
    tr->shots = 0;
    float cur[4] = { v[0], v[1], v[2], v[3] };   /* (the Xbox's slot for it held v) */
    for (int i = nu; i > 0; i--) {
        for (int k = 0; k < 4; k++) cur[k] = row[k];
        for (int j = na; j > 0; j--) {
            D r = (sf_randf_unrounded() - 0.5) * 3.0;
            D sx = (D)u[0] * r + cur[0];
            float uy = (float)((D)u[1] * r), uz = (float)((D)u[2] * r), uw = (float)((D)u[3] * r);
            float sy = (float)((D)uy + cur[1]), sz = (float)((D)uz + cur[2]), sw = (float)((D)uw + cur[3]);
            float s[4] = { (float)sx, sy, sz, sw };
            float t[4] = { (float)(sx + d[0]), (float)((D)sy + d[1]), (float)((D)sz + d[2]), (float)((D)sw + d[3]) };
            memcpy(tr->s, s, sizeof s);
            memcpy(tr->t, t, sizeof t);
            tr->shots++;
            ret = proj_fire_with_blast(owner, s, t, time, g, type, 0);
            for (int k = 0; k < 4; k++) cur[k] = (float)((D)cur[k] + a[k]);
        }
        for (int k = 0; k < 4; k++) row[k] = (float)((D)row[k] + b[k]);
    }
    memcpy(tr->a, a, sizeof a); memcpy(tr->b, b, sizeof b); memcpy(tr->u, u, sizeof u);
    memcpy(tr->d, d, sizeof d); memcpy(tr->row, row, sizeof row); memcpy(tr->cur, cur, sizeof cur);
    return ret;
}
