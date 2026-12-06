/* Boulders - see boulders.h.
 *
 * Arithmetic as on the Xbox: the vector helpers store every component (0x1d770 v x s, 0x1d710
 * v + w, 0x1d7b0 v / s with the reciprocal kept in the x87, 0x1bc10 v - w); x87 products and sums
 * in double, rounded where the Xbox stores them; dot products and lengths are SSE single
 * precision; D3DX-style rotations (fsincos rounded to floats) and products (pfx_mat_mul).
 *
 * Quirks kept: the collision arguments' object mask (+0x48) and second excluded object are left
 * as whatever was on the Xbox's stack (here: all objects, none); the boulder's own prop is left out
 * of the world test but not of the actor test.
 */
#include "boulders.h"
#include "collision.h"
#include "scene.h"
#include "../fx/pfx.h"

#include <math.h>
#include <string.h>

BoulderManager boulder_manager;
BoulderHooks boulder_hooks;
void (*boulder_query_check)(int kind, const struct CollArg *in, const struct CollArg *out);
float boulder_spin_scale = 1.0f;   /* set at start-up (Xbox 0x10e500 / 0x10e530) */

typedef double D;

#ifndef BOULDER_XBOX_RESOLVE
#define BOULDER_XBOX_RESOLVE 1
#endif

#ifndef BOULDER_C_SPIN
#define BOULDER_C_SPIN 1.0f
#endif
#define C_INERTIA  BOULDER_C_INERTIA    /* 0x1744c4 */
#define C_WEIGHT   BOULDER_C_WEIGHT     /* 0x1744cc */
#define C_GRAV0    BOULDER_C_GRAV0      /* 0x1744d0 */
#ifndef BOULDER_C_INERTIA
#define BOULDER_C_INERTIA 3.14159274f
#define BOULDER_C_WEIGHT -32.1739998f
#define BOULDER_C_GRAV0 -100.0f
#endif

static void v_scale(float out[4], const float v[4], float s) { for (int k = 0; k < 4; k++) out[k] = (float)((D)s * v[k]); }   /* 0x1d770 */
static void v_add(float a[4], const float b[4]) { for (int k = 0; k < 4; k++) a[k] = (float)((D)b[k] + a[k]); }               /* 0x1d710 */
static void v_div(float out[4], const float v[4], float s)                                                                    /* 0x1d7b0 */
{
    D inv = 1.0 / (D)s;
    for (int k = 0; k < 4; k++) out[k] = (float)(inv * v[k]);
}
static void v_sub(float out[4], const float a[4], const float b[4]) { for (int k = 0; k < 4; k++) out[k] = (float)((D)a[k] - b[k]); } /* 0x1bc10 */

static float sse_dot(const float a[4], const float b[4])
{
    volatile float xx = a[0] * b[0], yy = a[1] * b[1], zz = a[2] * b[2];
    volatile float s = xx + yy;
    return s + zz;
}

static void m_identity(float m[4][4]) { memset(m, 0, 16 * sizeof(float)); m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f; }
static void m_mul_r(float m[4][4], const float r[4][4]) { float o[4][4]; pfx_mat_mul((const float (*)[4])m, r, o); memcpy(m, o, sizeof o); }
static void m_rot(float m[4][4], int axis, float a)            /* 0x24030 / 0x2b590 / 0x2b680 */
{
    float r[4][4], c = (float)cos((D)a), s = (float)sin((D)a);
    m_identity(r);
    if (axis == 0) { r[1][1] = c; r[1][2] = s; r[2][1] = -s; r[2][2] = c; }
    else if (axis == 1) { r[0][0] = c; r[0][2] = -s; r[2][0] = s; r[2][2] = c; }
    else { r[0][0] = c; r[0][1] = s; r[1][0] = -s; r[1][1] = c; }
    m_mul_r(m, r);
}

/* 0x88330: m = m x the rotation by angle a about the (unit) axis */
static void m_rot_axis(float m[4][4], const float ax[4], float a)
{
    float c = (float)cos((D)a), s = (float)sin((D)a);
    D t = 1.0 - (D)c;
    float x = ax[0], y = ax[1], z = ax[2];
    float r[4][4];
    m_identity(r);
    r[0][0] = (float)((D)x * t * x + c);
    r[0][1] = (float)((D)x * t * y + (D)s * z);
    r[0][2] = (float)((D)x * t * z - (D)s * y);
    r[1][0] = (float)((D)y * t * x - (D)s * z);
    r[1][1] = (float)((D)y * t * y + c);
    r[1][2] = (float)((D)y * t * z + (D)s * x);
    r[2][0] = (float)((D)z * t * x + (D)s * y);
    r[2][1] = (float)((D)z * t * y - (D)s * x);
    r[2][2] = (float)((D)z * t * z + c);
    m_mul_r(m, r);
}

/* (x, y, z, 1) x m (0x2f710: SSE, ((x r0 + y r1) + z r2) + r3) */
static void m_transform(float out[4], const float v[4], const float m[4][4])
{
    for (int k = 0; k < 4; k++) {
        volatile float a = v[0] * m[0][k], b = v[1] * m[1][k], c = v[2] * m[2][k];
        volatile float s = a + b;
        s = s + c;
        out[k] = s + m[3][k];
    }
}

/* ---- ClBoulder -------------------------------------------------------------------------- */

void boulder_construct(Boulder *b)                                         /* 0x88480 */
{
    memset(b, 0, sizeof *b);
    b->restitution = 1.70000005f;
    b->weight = 100.0f;
    b->radius = 1.0f;
    b->inertia_factor = 4.0f;
    b->gravity = (float)((D)C_GRAV0 / C_WEIGHT);
    for (int k = 0; k < 4; k++) b->start_pos[k] = b->pos[k] = b->start_vel[k] = b->vel[k] = 0.0f;
    b->start_pos[3] = b->pos[3] = b->start_vel[3] = b->vel[3] = 1.0f;
    b->f5c[0] = 1.0f; b->f5c[3] = 1.0f;
    memcpy(b->axis, b->f5c, sizeof b->axis);
    for (int k = 0; k < 4; k++) b->start_rot[k] = b->rot[k] = 0.0f;
    b->start_rot[3] = b->rot[3] = 1.0f;
    b->push[3] = 1.0f;
    b->inertia = C_INERTIA;
}

void boulder_reset(Boulder *b)                                             /* 0x88590 */
{
    memcpy(b->pos, b->start_pos, sizeof b->pos);
    memcpy(b->vel, b->start_vel, sizeof b->vel);
    b->axis[0] = 1.0f; b->axis[1] = 0.0f; b->axis[2] = 0.0f; b->axis[3] = 1.0f;
    b->spin = b->start_spin;
    b->state = 0;
    if (b->prop) {
        obj_set_position(b->prop, b->start_pos[0], b->start_pos[1], b->start_pos[2]);
        obj_set_rotation(b->prop, b->start_rot[0], b->start_rot[1], b->start_rot[2]);
        if (boulder_hooks.set_damage_state) boulder_hooks.set_damage_state(b->prop, 0, 0);
    }
}

void boulder_setup(Boulder *b, Obj *prop, float radius)                   /* 0x88650 */
{
    b->prop = prop;
    if (!prop) return;
    b->start_pos[0] = prop->pos.x; b->start_pos[1] = prop->pos.y; b->start_pos[2] = prop->pos.z; b->start_pos[3] = 1.0f;
    memcpy(b->pos, b->start_pos, sizeof b->pos);
    b->start_rot[0] = prop->rot.x; b->start_rot[1] = prop->rot.y; b->start_rot[2] = prop->rot.z; b->start_rot[3] = 1.0f;
    memcpy(b->rot, b->start_rot, sizeof b->rot);
    b->radius = radius;
}

void boulder_activate(Boulder *b, float speed, float push_time)            /* 0x88710 */
{
    if (b->state != 0 || !b->prop) return;
    float m[4][4], v[4] = { 0.0f, speed, 0.0f, 1.0f };
    m_identity(m);
    m_rot(m, 0, b->prop->rot.x);
    m_rot(m, 1, b->prop->rot.y);
    m_rot(m, 2, b->prop->rot.z);
    m_transform(b->push, v, (const float (*)[4])m);
    b->push_time = push_time;
    b->state = 1;
}

void boulder_resolve(Boulder *b, const struct CollArg *a, float dt, int depth)   /* 0x88870 */
{
    if (depth < 1 || BOULDER_XBOX_RESOLVE) {
        /* The Xbox bug (kept): after taking the push off the velocity, resolveCollisions runs its
         * new sphere test on the arguments it was given (pushed before it builds the new ones),
         * then reads the hit flag of the new, never-filled arguments - which comes out set - and
         * recurses with them until the depth runs out. So a boulder that hits the world simply
         * goes back to the frame's start with no velocity. The PS2 resolves the hit properly
         * (the code below, kept for BOULDER_XBOX_RESOLVE 0). */
        memcpy(b->pos, a->start, sizeof b->pos);
        b->vel[0] = b->vel[1] = b->vel[2] = 0.0f;
        b->vel[3] = 1.0f;
        return;
    }
    const float *N = a->normal;
    D k = (D)sse_dot(N, a->dir) * b->restitution;
    D kx = k * N[0];
    float ky = (float)(k * N[1]), kz = (float)(k * N[2]), kw = (float)(k * N[3]);
    D inv = 1.0 / (D)dt;
    float invf = (float)inv;
    D ax = kx * inv, ay = (D)ky * invf;
    float az = (float)((D)kz * invf), aw = (float)((D)kw * invf);
    b->vel[0] = (float)((D)b->vel[0] - ax);
    b->vel[1] = (float)((D)b->vel[1] - ay);
    b->vel[2] = (float)((D)b->vel[2] - az);
    b->vel[3] = (float)((D)b->vel[3] - aw);
    CollArg n;
    memset(&n, 0, sizeof n);
    memcpy(n.start, a->start, sizeof n.start);
    n.radius = b->radius;
    n.radius2 = (float)((D)b->radius * b->radius);
    n.type_mask = 0xffffffffu;
    n.coll_mask = 0xffffffffu;
    float ex = (float)((D)dt * b->vel[0] + a->start[0]);
    float ey = (float)((D)dt * b->vel[1] + a->start[1]);
    D ez = (D)(float)((D)dt * b->vel[2]) + a->start[2];
    float ew = (float)((D)(float)((D)dt * b->vel[3]) + a->start[3]);
    n.end[0] = ex; n.end[1] = ey; n.end[2] = (float)ez; n.end[3] = ew;
    n.dir[0] = (float)((D)ex - a->start[0]);
    n.dir[1] = (float)((D)ey - a->start[1]);
    n.dir[2] = (float)(ez - a->start[2]);
    n.dir[3] = (float)((D)ew - a->start[3]);
    CollArg n_in = n;
    if (coll_world) world_sphere_collision_all(coll_world, &n);
    if (boulder_query_check) boulder_query_check(1, &n_in, &n);
    if (n.flags & 1) { boulder_resolve(b, &n, dt, depth - 1); return; }
    memcpy(b->pos, n.end, sizeof b->pos);
    float d[4];
    for (int c = 0; c < 4; c++) d[c] = (float)((D)b->pos[c] - a->start[c]);
    coll_normalize_xbox(d);
    b->axis[3] = 0.0f;
    b->axis[1] = (float)((D)d[0] * N[2] - (D)d[2] * N[0]);
    b->axis[0] = (float)((D)d[2] * N[1] - (D)d[1] * N[2]);
    b->axis[2] = (float)((D)d[1] * N[0] - (D)d[0] * N[1]);
    coll_normalize_xbox(b->axis);
    volatile float xx = b->vel[0] * b->vel[0], yy = b->vel[1] * b->vel[1], zz = b->vel[2] * b->vel[2];
    volatile float s = xx + yy;
    s = s + zz;
    float sp = sqrtf(s);
    b->spin = (float)((D)sp / b->inertia * boulder_spin_scale);
}

void boulder_update(Boulder *b, float dt)                                  /* 0x88dd0 */
{
    if (!b->prop || b->state == 0 || b->state == 3 || b->state == 2) return;
    b->inertia = (float)((D)b->radius * b->radius * C_INERTIA);
    float g = (float)-((D)b->weight / C_WEIGHT);
    b->gravity = g;
    float f[4] = { 0.0f, 0.0f, (float)((D)g * C_WEIGHT), 1.0f };
    if (b->push_time > 0.0f) {
        b->push_time = (float)((D)b->push_time - dt);
        float p[4];
        v_scale(p, b->push, g);
        v_add(f, p);
    }
    float acc[4], t[4];
    v_div(acc, f, (float)((D)g * b->inertia_factor));
    v_scale(t, acc, dt);
    v_add(b->vel, t);
    float old[4];
    memcpy(old, b->pos, sizeof old);
    v_scale(t, b->vel, dt);
    v_add(b->pos, t);
    CollArg a;
    memset(&a, 0, sizeof a);
    memcpy(a.start, old, sizeof a.start);
    memcpy(a.end, b->pos, sizeof a.end);
    v_sub(a.dir, b->pos, old);
    a.radius = b->radius;
    a.radius2 = (float)((D)b->radius * b->radius);
    a.exclude[0] = b->prop;
    a.type_mask = 0x81;
    a.coll_mask = 0xffffffffu;
    CollArg a_in = a;
    if (coll_world) world_sphere_penetrating_all(coll_world, &a);
    if (boulder_query_check) boulder_query_check(0, &a_in, &a);
    if (a.flags & 1) {
        if (a.obj && a.obj->obj && (a.obj->obj->flags114 & OBJ_IS_PROP)) {
            if (boulder_hooks.set_damage_state) boulder_hooks.set_damage_state(b->prop, 1, 6);
            b->state = 2;
        } else {
            boulder_resolve(b, &a, dt, 5);
        }
    }
    CollArg o;
    memset(&o, 0, sizeof o);
    memcpy(o.start, old, sizeof o.start);
    memcpy(o.end, b->pos, sizeof o.end);
    v_sub(o.dir, b->pos, old);
    float r = (float)((D)b->radius + 0.5f);
    o.radius = r;
    o.radius2 = (float)((D)r * r);
    o.type_mask = 10;
    o.coll_mask = 0xffffffffu;
    if (coll_world) world_sphere_penetrating_object(coll_world, &o);
    if ((o.flags & 1) && o.obj && o.obj->obj && (o.obj->obj->flags114 & OBJ_IS_ACTOR)) {
        if (boulder_hooks.crush) boulder_hooks.crush(b->prop, o.obj->obj, 0x32);
        if (boulder_hooks.set_damage_state) boulder_hooks.set_damage_state(b->prop, 1, 6);
        b->state = 2;
    }
    float m[4][4];
    m_identity(m);
    m_rot(m, 0, b->rot[0]);
    m_rot(m, 1, b->rot[1]);
    m_rot(m, 2, b->rot[2]);
    m_rot_axis(m, b->axis, (float)((D)dt * b->spin));
    pfx_matrix_euler((const float (*)[4])m, b->rot);
    obj_set_position(b->prop, b->pos[0], b->pos[1], b->pos[2]);
    obj_set_rotation(b->prop, b->rot[0], b->rot[1], b->rot[2]);
}

/* ---- ClBoulderManager ------------------------------------------------------------------- */

void boulder_manager_init(void) { boulder_manager.count = 0; }             /* 0x89210 */

void boulder_register(Obj *prop, float radius)                             /* 0x88c70 */
{
    BoulderManager *m = &boulder_manager;
    if (m->count >= BOULDERS) return;
    Boulder *b = &m->b[m->count++];
    boulder_setup(b, prop, radius);
    boulder_reset(b);
}

void boulder_start(Obj *prop, float speed, float push_time)                /* 0x88c20 */
{
    for (int i = 0; i < boulder_manager.count; i++)
        if (boulder_manager.b[i].prop == prop) boulder_activate(&boulder_manager.b[i], speed, push_time);
}

void boulder_manager_update(float dt)                                      /* 0x89220 */
{
    for (int i = 0; i < boulder_manager.count; i++) boulder_update(&boulder_manager.b[i], dt);
}
