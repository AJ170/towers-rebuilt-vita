/* Bodies - see bodies.h.
 *
 * Arithmetic as on the Xbox: x87 sums and products in double, rounded to a float where the Xbox
 * stores one (the halves of an edge's x and y stay in the x87, z and w are stored, and so on);
 * vector lengths are SSE single precision ((x*x + y*y) + z*z, sqrtss), the normalise is
 * D3DXVec3Normalize (coll_normalize_xbox).
 *
 * Quirks kept: the manager adds dt to its clock twice a frame (update, then collide); the w of
 * every point takes the blast push's w (1) and dt each frame like the other components.
 */
#include "bodies.h"
#include "blast.h"
#include "collision.h"
#include "prop.h"

#include <math.h>
#include <string.h>

BodyManager body_manager;
BodyHooks body_hooks;

typedef double D;

#define C_SIZE      BODY_C_SIZE     /* 0x17bd98: the tetrahedron's size and edge length */
#define C_LOW       BODY_C_LOW      /* 0x17bda4: the lowest-point search starts here */
#define C_LIFT      BODY_C_LIFT     /* 0x17429c: a ground hit puts the point this far out */
#define C_BOUNCE    BODY_C_BOUNCE   /* 0x17bd9c: speed kept by a bounce */
#define C_GRAVITY   BODY_C_GRAVITY  /* 0x17bda0 */
#define C_APART     BODY_C_APART    /* 0x1744bc: bodies closer than this push apart */

#ifndef BODY_C_SIZE
#define BODY_C_SIZE 2.0f
#define BODY_C_LOW 99999.0f
#define BODY_C_LIFT 0.0500000007f
#define BODY_C_BOUNCE 0.899999976f
#define BODY_C_GRAVITY -32.0f
#define BODY_C_APART 2.0f
#endif

static float sse_len(const float v[4])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return sqrtf(s);
}

static float sse_dot(const float a[4], const float b[4])
{
    volatile float xx = a[0] * b[0], yy = a[1] * b[1], zz = a[2] * b[2];
    volatile float s = xx + yy;
    return s + zz;
}

/* ---- ClTetraBody ------------------------------------------------------------------------ */

void tetra_init(TetraBody *b)                                               /* 0xdbc80 */
{
    static const float shape[4][4] = {
        { 0.0f, 0.559017f, -0.559017f, 1.0f }, { 0.5f, -0.559017f, -0.559017f, 1.0f },
        { -0.5f, -0.559017f, -0.559017f, 1.0f }, { 0.0f, 0.0f, 0.559017f, 1.0f },
    };
    static const int32_t edges[6][2] = { { 0, 1 }, { 1, 2 }, { 2, 0 }, { 0, 3 }, { 1, 3 }, { 2, 3 } };
    union { uint32_t u; float f; } k = { 0x3f0f1bbdu };
    for (int i = 0; i < 4; i++)
        for (int c = 0; c < 4; c++) {
            float s = shape[i][c];
            if (s == 0.559017f) s = k.f;
            else if (s == -0.559017f) s = -k.f;
            b->v[i][c] = C_SIZE * s;
        }
    memcpy(b->edge, edges, sizeof edges);
    for (int i = 0; i < 4; i++) {
        b->vel[i][0] = b->vel[i][1] = b->vel[i][2] = 0.0f;
        b->vel[i][3] = 1.0f;
    }
    b->active = 0;
    b->dead = 0;
    b->prop = NULL;
    b->age = 0.0f;
}

void tetra_setup(TetraBody *b, const float pos[4])                         /* 0xdbe40 */
{
    memcpy(b->centre, pos, sizeof b->centre);
    memcpy(b->origin, pos, sizeof b->origin);
    for (int i = 0; i < 4; i++) {
        for (int c = 0; c < 4; c++) b->v[i][c] = pos[c] + b->v[i][c];
        memcpy(b->pv[i], b->v[i], sizeof b->pv[i]);
    }
    for (int i = 0; i < 4; i++) {
        b->vel[i][0] = b->vel[i][1] = b->vel[i][2] = 0.0f;
        b->vel[i][3] = 1.0f;
    }
    b->frames = 0;
}

void tetra_centroid(TetraBody *b)                                           /* 0xdce40 */
{
    const float (*v)[4] = (const float (*)[4])b->v;
    float x01 = (float)((D)v[0][0] + v[1][0]);
    D y01 = (D)v[0][1] + v[1][1];
    D z01 = (D)v[0][2] + v[1][2];
    float w0 = (float)((D)v[0][3] + 1.0f);
    float w01 = (float)((D)w0 + v[1][3]);
    float x012 = (float)((D)x01 + v[2][0]);
    float y012 = (float)(y01 + v[2][1]);
    D z012 = z01 + v[2][2];
    D w012 = (D)w01 + v[2][3];
    float x = (float)((D)x012 + v[3][0]);
    float y = (float)((D)y012 + v[3][1]);
    float z = (float)(z012 + v[3][2]);
    D w = w012 + v[3][3];
    b->centre[2] = (float)((D)z * 0.25f);
    b->centre[3] = (float)(w * 0.25f);
    b->centre[0] = (float)((D)x * 0.25f);
    b->centre[1] = (float)((D)y * 0.25f);
}

void tetra_springs(TetraBody *b)                                            /* 0xdc390 */
{
    for (int e = 0; e < 6; e++) {
        float *a = b->v[b->edge[e][0]];
        float d[4];
        for (int c = 0; c < 4; c++) d[c] = (float)((D)a[c] - b->v[b->edge[e][1]][c]);
        float len = sse_len(d);
        D k = ((D)len - C_SIZE) / len;
        D hx = (D)d[0] * 0.5f, hy = (D)d[1] * 0.5f;
        float hz = (float)((D)d[2] * 0.5f), hw = (float)((D)d[3] * 0.5f);
        float mx = (float)(hx * k);
        D my = hy * k, mz = (D)hz * k;
        float mw = (float)((D)hw * k);
        a[0] = (float)((D)a[0] - mx);
        a[1] = (float)((D)a[1] - my);
        a[2] = (float)((D)a[2] - mz);
        a[3] = (float)((D)a[3] - mw);
        float *o = b->v[b->edge[e][1]];
        float hz2 = (float)((D)d[2] * 0.5f), hw2 = (float)((D)d[3] * 0.5f);
        float px = (float)(hx * k);
        D py = hy * k;
        float pz = (float)((D)hz2 * k), pw = (float)((D)hw2 * k);
        o[0] = (float)((D)px + o[0]);
        o[1] = (float)(py + o[1]);
        o[2] = (float)((D)pz + o[2]);
        o[3] = (float)((D)pw + o[3]);
    }
}

void tetra_collide(TetraBody *b)                                            /* 0xdc570 */
{
    if (!b->active || b->frames == 0 || !coll_world) return;
    float low = C_LOW;
    if (b->v[0][2] < low) low = b->v[0][2];
    float m1 = low;
    if (b->v[1][2] < low) m1 = b->v[1][2];
    int u = b->v[1][2] < low;
    if (b->v[2][2] < m1) { u = 2; m1 = b->v[2][2]; }
    if (b->v[3][2] < m1) u = 3;
    float *p = b->v[u], *q = b->pv[u];
    float dir[4];
    for (int c = 0; c < 4; c++) dir[c] = (float)((D)p[c] - q[c]);
    CollArg arg;
    memset(&arg, 0, sizeof arg);
    memcpy(arg.start, q, sizeof arg.start);
    memcpy(arg.end, p, sizeof arg.end);
    memcpy(arg.dir, dir, sizeof arg.dir);
    arg.coll_mask = 0xffffffffu;
    world_point_collision_all(coll_world, &arg);
    if (!(arg.flags & 1)) return;
    float n[4] = { -dir[0], -dir[1], -dir[2], -dir[3] };
    coll_normalize_xbox(n);
    const float *N = arg.normal;
    D dn = (D)sse_dot(N, n);
    dn = dn + dn;
    float r[4];                     /* the reflection, stored */
    for (int c = 0; c < 4; c++) {
        D rc = (D)N[c] * dn;
        if (c > 0) rc = (float)rc;
        r[c] = (float)(rc - n[c]);
    }
    D t = arg.t;
    /* where it hit: x and w stored, y and z kept in the x87; then lifted off along the normal */
    float h0x = (float)((D)dir[0] * t + q[0]);
    D h0y = (D)dir[1] * t + q[1];
    D h0z = (D)(float)((D)dir[2] * t) + q[2];
    float h0w = (float)((D)(float)((D)dir[3] * t) + q[3]);
    float hit[4];
    hit[0] = (float)((D)N[0] * C_LIFT + h0x);
    hit[1] = (float)((D)N[1] * C_LIFT + h0y);
    hit[2] = (float)((D)(float)((D)N[2] * C_LIFT) + h0z);
    hit[3] = (float)((D)(float)((D)N[3] * C_LIFT) + h0w);
    float back[4];
    for (int c = 0; c < 4; c++) back[c] = (float)((D)q[c] - hit[c]);
    float dist = sse_len(back);
    float npx = (float)((D)r[0] * dist + hit[0]);
    D npy = (D)r[1] * dist + hit[1];
    D npz = (D)(float)((D)r[2] * dist) + hit[2];
    float npw = (float)((D)(float)((D)r[3] * dist) + hit[3]);
    float shift[4];
    shift[0] = (float)((D)p[0] - npx);
    shift[1] = (float)((D)p[1] - npy);
    shift[2] = (float)((D)p[2] - npz);
    shift[3] = (float)((D)p[3] - npw);
    for (int k = 0; k < 4; k++) {
        D s = (D)sse_len(b->vel[k]) * C_BOUNCE;
        float *v = b->vel[k];
        if (k == u) {
            for (int c = 0; c < 4; c++) v[c] = (float)((D)r[c] * s);
        } else {
            float x = (float)(((D)r[0] * s + v[0]) * 0.5f);
            for (int c = 1; c < 4; c++) v[c] = (float)((D)(float)((D)(float)((D)r[c] * s) + v[c]) * 0.5f);
            v[0] = x;
        }
        for (int c = 0; c < 4; c++) b->v[k][c] = (float)((D)b->v[k][c] - shift[c]);
    }
}

void tetra_bounce(TetraBody *b, const float at[4], float amount)            /* 0xdcb90 */
{
    float d[4];
    for (int c = 0; c < 4; c++) d[c] = (float)((D)b->centre[c] - at[c]);
    coll_normalize_xbox(d);
    for (int k = 0; k < 4; k++) {
        float *v = b->vel[k];
        float m[4] = { v[0], v[1], v[2], v[3] };
        float s = sse_len(m);
        coll_normalize_xbox(m);
        for (int c = 0; c < 4; c++) m[c] = -m[c];
        D dd = (D)sse_dot(d, m);
        dd = dd + dd;
        D rx = (D)d[0] * dd;
        float ry = (float)((D)d[1] * dd), rz = (float)((D)d[2] * dd), rw = (float)((D)d[3] * dd);
        D ex = rx - m[0];
        D ey = (D)ry - m[1];
        float ez = (float)((D)rz - m[2]), ew = (float)((D)rw - m[3]);
        float f = (float)((D)C_BOUNCE * s);
        float ax = (float)(ex * f);
        D ay = ey * f, az = (D)ez * f;
        float aw = (float)((D)ew * f);
        v[0] = (float)((D)ax + v[0]);
        v[1] = (float)(ay + v[1]);
        v[2] = (float)(az + v[2]);
        v[3] = (float)((D)aw + v[3]);
        for (int c = 0; c < 4; c++) v[c] = (float)((D)v[c] * 0.5f);
        D px = (D)d[0] * amount, py = (D)d[1] * amount;
        float pz = (float)((D)d[2] * amount), pw = (float)((D)d[3] * amount);
        float *pt = b->v[k];
        pt[0] = (float)(px + pt[0]);
        pt[1] = (float)(py + pt[1]);
        pt[2] = (float)((D)pz + pt[2]);
        pt[3] = (float)((D)pw + pt[3]);
    }
}

static void update_prop(TetraBody *b)                                       /* 0xdc010 */
{
    if (b->prop) tetra_update_prop(b);   /* the piece follows the body (prop.c) */
}

void tetra_update(TetraBody *b, float dt)                                   /* 0xdd1c0 */
{
    if (!b->active) return;
    for (int k = 0; k < 4; k++) {
        float pressure = 0.0f, push[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, damage = 0.0f;
        blast_apply_to_pos(NULL, b->v[k], &pressure, push, &damage, NULL, NULL);
        for (int c = 0; c < 4; c++) b->vel[k][c] = (float)((D)push[c] + b->vel[k][c]);
    }
    for (int k = 0; k < 4; k++)
        for (int c = 0; c < 4; c++) {   /* (z and w: the product is stored first) */
            D s = (D)dt * b->vel[k][c];
            if (c >= 2) s = (float)s;
            b->v[k][c] = (float)(s + b->v[k][c]);
        }
    tetra_collide(b);
    tetra_springs(b);
    tetra_springs(b);
    memcpy(b->pv, b->v, sizeof b->pv);
    float zero = (float)((D)dt * 0.0f);
    for (int k = 0; k < 4; k++) {
        b->vel[k][0] = (float)((D)zero + b->vel[k][0]);
        b->vel[k][1] = (float)((D)zero + b->vel[k][1]);
        b->vel[k][2] = (float)((D)C_GRAVITY * dt + b->vel[k][2]);
        b->vel[k][3] = (float)((D)dt + b->vel[k][3]);
    }
    update_prop(b);
    D age = (D)dt + b->age;     /* (stored rounded, but compared as the x87 has it) */
    b->frames++;
    b->age = (float)age;
    if (b->lifetime < age) b->dead = 1;
}

/* ---- ClBodyManager ---------------------------------------------------------------------- */

void body_manager_init(void)                                                /* 0x88290 */
{
    BodyManager *m = &body_manager;
    m->num_bodies = 0;
    m->nactive = m->nfree = 0;
    m->elapsed = 0.0f;
    for (int i = 0; i < BODY_POOL; i++) {
        m->elem[i].body = &m->body[i];
        m->elem[i].time = 0.0f;
        m->free_[m->nfree++] = i;
    }
}

void body_remove(int e)                                                     /* 0x88110 */
{
    BodyManager *m = &body_manager;
    if (m->nactive <= 0 || e < 0) return;
    int k;
    for (k = 0; k < m->nactive && m->active[k] != e; k++) {}
    if (k == m->nactive) return;
    memmove(m->active + k, m->active + k + 1, (size_t)(m->nactive - k - 1) * sizeof *m->active);
    m->nactive--;
    m->free_[m->nfree++] = e;
    m->num_bodies--;
}

int body_request(void)                                                      /* 0x88150 */
{
    BodyManager *m = &body_manager;
    if (m->nactive >= 0x80) {
        float best = 999999.0f;
        int bi = -1;
        for (int k = 0; k < m->nactive; k++)
            if (m->elem[m->active[k]].time < best) { best = m->elem[m->active[k]].time; bi = m->active[k]; }
        if (bi < 0) return -1;
        body_remove(bi);
    }
    if (m->nfree < 1) return -1;
    int i = m->free_[0];
    memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
    m->active[m->nactive++] = i;
    m->num_bodies++;
    return i;
}

TetraBody *body_generate(const float pos[4])                               /* 0x88250 */
{
    int e = body_request();
    if (e < 0) return NULL;
    body_manager.elem[e].time = body_manager.elapsed;
    TetraBody *b = body_manager.elem[e].body;
    tetra_init(b);
    tetra_setup(b, pos);
    return b;
}

void body_manager_collide(float dt)                                         /* 0x87e80 */
{
    BodyManager *m = &body_manager;
    m->elapsed = (float)((D)m->elapsed + dt);
    for (int k = 0; k < m->nactive; k++) tetra_centroid(m->elem[m->active[k]].body);
    float cap = (float)((D)C_APART * 0.5f);
    for (int i = 0; i < m->nactive; i++) {
        TetraBody *a = m->elem[m->active[i]].body;
        for (int j = 0; j < m->nactive; j++) {
            if (i == j) continue;
            TetraBody *o = m->elem[m->active[j]].body;
            float mid[4];
            mid[0] = (float)(((D)o->centre[0] + a->centre[0]) * 0.5f);
            for (int c = 1; c < 4; c++) mid[c] = (float)((D)(float)((D)o->centre[c] + a->centre[c]) * 0.5f);
            float d[4] = { o->centre[0] - a->centre[0], o->centre[1] - a->centre[1], o->centre[2] - a->centre[2], 0.0f };
            volatile float xx = d[0] * d[0], yy = d[1] * d[1], zz = d[2] * d[2];
            volatile float s = xx + yy;
            s = s + zz;
            float gap = (float)(sqrt((D)s) - C_APART);
            if (!(gap < 0.0f)) continue;
            if (gap < 0.0f) gap = -gap;
            if (gap > cap) gap = cap;
            tetra_bounce(a, mid, gap);
            tetra_centroid(a);
            tetra_bounce(o, mid, gap);
            tetra_centroid(o);
        }
    }
}

void body_manager_update(float dt)                                          /* 0x881c0 */
{
    BodyManager *m = &body_manager;
    m->elapsed = (float)((D)m->elapsed + dt);
    body_manager_collide(dt);
    for (int k = 0; k < m->nactive;) {
        int e = m->active[k];
        TetraBody *b = m->elem[e].body;
        tetra_update(b, dt);
        int n = m->nactive;
        if (b->dead) body_remove(e);
        if (m->nactive == n) k++;
    }
}
