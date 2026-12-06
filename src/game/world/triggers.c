/* Trigger volumes - see triggers.h.
 *
 * Arithmetic as on the Xbox: the triangles are ClCollisionTriangle::initialize (colltri_init) and
 * isPointCollision (colltri_hit; bit for bit with coll_x87); a face's plane is the cross product
 * of its first triangle's edges (Xbox 0x3fca0: b - a in the x87, c - a's x and y stored) times that
 * triangle's 1 / |normal|.
 *
 * Quirks kept: the centre's w is 1 plus one for every corner, times the averaging factor; a
 * created element whose object is not a scene object (+0x124 bit 6) stays in the list with no
 * object (the Xbox's update would then crash; here it is skipped).
 */
#include "triggers.h"

#include <math.h>
#include <string.h>

TriggerManager trigger_manager;
TriggerHooks trigger_hooks;

typedef double D;

#define TRIG_SIXTH 0.166666672f   /* 0x17058c */

static void corner4(float out[4], const float c[3]) { out[0] = c[0]; out[1] = c[1]; out[2] = c[2]; out[3] = 1.0f; }

/* (b - a) x (c - a) as Xbox 0x3fca0 works it out: b - a kept in the x87, c - a's x and y stored */
static void cross3(float out[3], const float *a, const float *b, const float *c)
{
    D d1x = (D)b[0] - a[0], d1y = (D)b[1] - a[1], d1z = (D)b[2] - a[2];
    float d2x = (float)((D)c[0] - a[0]), d2y = (float)((D)c[1] - a[1]);
    D d2z = (D)c[2] - a[2];
    out[0] = (float)(d2z * d1y - (D)d2y * d1z);
    out[1] = (float)(d1z * d2x - d2z * d1x);
    out[2] = (float)((D)d2y * d1x - (D)d2x * d1y);
}

static float inv_sse_len(const float v[3])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return (float)(1.0 / (D)sqrtf(s));
}

/* ClCollisionTriangle::initialize (Xbox 0x410d0) bit for bit: the normal from 0x3fca0, each edge's
 * inward normal n x edge with the products unrounded (collision.c's colltri_init rounds them) */
static void tri_init_x87(CollTri *t, const float *a, const float *b, const float *c)
{
    for (int k = 0; k < 4; k++) { t->v0[k] = a[k]; t->v1[k] = b[k]; t->v2[k] = c[k]; }
    float e[3][3];
    for (int k = 0; k < 3; k++) {
        e[0][k] = (float)((D)b[k] - a[k]);
        e[1][k] = (float)((D)c[k] - b[k]);
        e[2][k] = (float)((D)a[k] - c[k]);
    }
    float n[3];
    cross3(n, a, b, c);
    t->n[3] = inv_sse_len(n);
    for (int k = 0; k < 3; k++) n[k] = n[k] * t->n[3];
    float *w[3] = { &t->v0[3], &t->v1[3], &t->v2[3] };
    for (int i = 0; i < 3; i++) {
        const float *ed = e[i];
        float m[3];
        m[0] = (float)((D)n[1] * ed[2] - (D)n[2] * ed[1]);
        m[1] = (float)((D)n[2] * ed[0] - (D)ed[2] * n[0]);
        m[2] = (float)((D)ed[1] * n[0] - (D)n[1] * ed[0]);
        *w[i] = inv_sse_len(m);
    }
    /* (the normal itself is not kept: only its 1 / length at +0x3c) */
}

static void tri(CollTri *t, const TriggerObj *o, int a, int b, int c)
{
    float pa[4], pb[4], pc[4];
    corner4(pa, o->corner[a]); corner4(pb, o->corner[b]); corner4(pc, o->corner[c]);
    tri_init_x87(t, pa, pb, pc);
}

/* 0x3fca0 (out = (b - a) x (c - a)), then x the triangle's 1 / |normal| */
static void plane(float out[4], const CollTri *t)
{
    const float *a = t->v0, *b = t->v1, *c = t->v2;
    D d1x = (D)b[0] - a[0], d1y = (D)b[1] - a[1], d1z = (D)b[2] - a[2];
    float d2x = (float)((D)c[0] - a[0]), d2y = (float)((D)c[1] - a[1]);
    D d2z = (D)c[2] - a[2];
    float x = (float)(d2z * d1y - (D)d2y * d1z);
    float y = (float)(d1z * d2x - d2z * d1x);
    float z = (float)((D)d2y * d1x - (D)d2x * d1y);
    D s = t->n[3];
    out[0] = (float)(s * x);
    out[1] = (float)(s * y);
    out[2] = (float)(s * z);
    out[3] = (float)(s * 0.0f);
}

/* the centre of the first n corners and the radius of the box round them */
static void sphere(TriggerElem *e, const TriggerObj *o, int n, float factor)
{
    float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < 3; i++) c[i] = (float)((D)o->corner[k][i] + c[i]);
        c[3] = (float)((D)c[3] + 1.0f);
    }
    for (int i = 0; i < 4; i++) e->centre[i] = (float)((D)c[i] * factor);
    float m[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < n; k++) {
            float d = e->centre[i] - o->corner[k][i];
            if (d < 0.0f) d = -d;
            if (m[i] < d) m[i] = d;
        }
    {   /* SSE: ((x x + y y) + z z), sqrtss */
        volatile float xx = m[0] * m[0], yy = m[1] * m[1], zz = m[2] * m[2];
        volatile float s = xx + yy;
        s = s + zz;
        e->radius = sqrtf(s);
    }
}

/* trigger_obj_class: the real ClTriggerObj, in triggerobj.c */

void trigger_set_object(TriggerElem *e, TriggerObj *o)                     /* 0x94070 */
{
    e->trig = o;
    if (!o) return;
    switch (o->shape) {
    case 0:
        tri(&e->tri[0], o, 0, 1, 3);
        tri(&e->tri[1], o, 1, 2, 3);
        plane(e->plane[0], &e->tri[0]);
        sphere(e, o, 4, 0.25f);
        break;
    case 1: {
        static const int f[6][6] = {
            { 0, 1, 3, 1, 2, 3 }, { 7, 6, 4, 6, 5, 4 }, { 3, 2, 7, 2, 6, 7 },
            { 4, 5, 0, 5, 1, 0 }, { 4, 0, 7, 0, 3, 7 }, { 1, 5, 2, 5, 6, 2 },
        };
        for (int k = 0; k < 6; k++) {
            tri(&e->tri[2 * k], o, f[k][0], f[k][1], f[k][2]);
            tri(&e->tri[2 * k + 1], o, f[k][3], f[k][4], f[k][5]);
            plane(e->plane[k], &e->tri[2 * k]);
        }
        sphere(e, o, 8, 0.125f);
        break;
    }
    case 2:
        tri(&e->tri[0], o, 0, 1, 3);
        tri(&e->tri[1], o, 1, 2, 3);
        tri(&e->tri[2], o, 0, 4, 5);
        tri(&e->tri[3], o, 0, 5, 1);
        plane(e->plane[0], &e->tri[0]);
        plane(e->plane[1], &e->tri[1]);
        sphere(e, o, 6, TRIG_SIXTH);
        break;
    }
}

/* ---- ClTriggerManager ------------------------------------------------------------------- */

void trigger_manager_init(void)                                            /* 0x961d0 */
{
    TriggerManager *m = &trigger_manager;
    m->num_triggers = 0;
    m->nactive = m->nfree = 0;
    m->elapsed = 0.0f;
    m->player_collides = 1;
    for (int i = 0; i < TRIGGER_POOL; i++) {
        m->elem[i].trig = NULL;
        m->free_[m->nfree++] = i;
    }
}

TriggerElem *trigger_create(TriggerObj *t)                                 /* 0x96100 */
{
    TriggerManager *m = &trigger_manager;
    if (m->nactive >= 0x80 || m->nfree < 1) return NULL;
    int i = m->free_[0];
    memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
    m->active[m->nactive++] = i;
    m->num_triggers++;
    TriggerElem *e = &m->elem[i];
    if (t->obj.flags114 & OBJ_IS_TRIGGER) {
        if (trigger_hooks.scene_register) trigger_hooks.scene_register(t);
        /* SetSectorActive (vtable +0x38), its sector's state (ClWorld 0x434b0) */
        obj_set_sector_active(&t->obj, trigger_hooks.sector_active ? trigger_hooks.sector_active(t) : 1);
        trigger_set_object(e, t);
    }
    return e;
}

/* ClTriggerObj's move (0x96530): its corners go along by the move (a quad's 4, a box's 8, a wedge's 6; x kept in the x87,
   y and z stored), then the position (vtable +0x28) */
void trigger_move_to(TriggerObj *t, float x, float y, float z)
{
    D dx = (D)x - t->obj.pos.x;
    float dy = (float)((D)y - t->obj.pos.y), dz = (float)((D)z - t->obj.pos.z);
    int n = t->shape == 0 ? 4 : t->shape == 1 ? 8 : t->shape == 2 ? 6 : 0;
    for (int k = 0; k < n; k++) {
        t->corner[k][0] = (float)(dx + t->corner[k][0]);
        t->corner[k][1] = (float)((D)dy + t->corner[k][1]);
        t->corner[k][2] = (float)((D)dz + t->corner[k][2]);
    }
    obj_set_position(&t->obj, x, y, z);
}

void trigger_reset(TriggerObj *t)                                          /* 0x96180 */
{
    TriggerManager *m = &trigger_manager;
    for (int k = 0; k < m->nactive; k++) {
        TriggerElem *e = &m->elem[m->active[k]];
        if (e->trig != t) continue;
        if (t->obj.flags114 & OBJ_IS_TRIGGER) {
            if (trigger_hooks.scene_unregister) trigger_hooks.scene_unregister(t);
            if (trigger_hooks.scene_register) trigger_hooks.scene_register(t);
            trigger_set_object(e, t);
        }
        return;
    }
}

void trigger_manager_update(float dt)                                      /* 0x93870 */
{
    (void)dt;
    TriggerManager *m = &trigger_manager;
    for (int k = 0; k < m->nactive; k++) {
        TriggerObj *t = m->elem[m->active[k]].trig;
        if (!t) continue;
        obj_set_sector_active(&t->obj, trigger_hooks.sector_active ? trigger_hooks.sector_active(t) : 1);
        if ((t->obj.flags102 & 0x10) && (t->obj.pos.x != 0.0f || t->obj.pos.y != 0.0f) && trigger_hooks.occupy)
            trigger_hooks.occupy(t);
    }
}

/* the move (start, dir) through triangle k from the front (1) / from behind (2) / not (0) */
static int crosses(const CollTri *t, const float pos[4], const float prev[4], const float dir[4])
{
    float tt, n[4];
    if (colltri_hit(t, prev, dir, &tt, n)) return 1;
    return 0;
    (void)pos;
}

static int crosses_back(const CollTri *t, const float pos[4], const float dir[4])
{
    float tt, n[4], back[4] = { -dir[0], -dir[1], -dir[2], -dir[3] };
    return colltri_hit(t, pos, back, &tt, n);
}

void trigger_check(Obj *who, const float pos[4], const float prev[4], uint32_t mask)  /* 0x93b10 */
{
    TriggerManager *m = &trigger_manager;
    if (!mask) return;
    if (trigger_hooks.player_can_trigger && !trigger_hooks.player_can_trigger()) return;
    if (who == world.player && !m->player_collides) return;
    float dir[4];
    for (int i = 0; i < 4; i++) dir[i] = pos[i] - prev[i];
    float len = (float)sqrt((D)dir[0] * dir[0] + (D)dir[1] * dir[1] + (D)dir[2] * dir[2]);
    for (int k = 0; k < m->nactive; k++) {
        TriggerElem *e = &m->elem[m->active[k]];
        TriggerObj *t = e->trig;
        if (!t || !(t->mask & mask)) continue;
        float d[4];
        for (int i = 0; i < 4; i++) d[i] = pos[i] - e->centre[i];
        float dl = (float)sqrt((D)d[0] * d[0] + (D)d[1] * d[1] + (D)d[2] * d[2]);
        if (!(dl < (float)((D)len + e->radius))) continue;
        uint8_t f = t->obj.flags101;
        if (!(f & 0x20) || !(f & 0x10) || !(f & 0x40)) continue;
        Obj *to = &t->obj;
        if (t->shape == 0) {
            if (crosses(&e->tri[0], pos, prev, dir) || crosses(&e->tri[1], pos, prev, dir))
                msg_defer_simple(MSG_OBJECT_ENTER, to, who, 0);
            else if (crosses_back(&e->tri[0], pos, dir) || crosses_back(&e->tri[1], pos, dir))
                msg_defer_simple(MSG_OBJECT_EXIT, to, who, 0);
        } else if (t->shape == 1) {
            int any = 0;
            for (int fc = 0; fc < 6; fc++) {
                if (crosses(&e->tri[2 * fc], pos, prev, dir) || crosses(&e->tri[2 * fc + 1], pos, prev, dir)) {
                    msg_defer_simple(MSG_OBJECT_ENTER, to, who, 0);
                    any = 1;
                } else if (crosses_back(&e->tri[2 * fc], pos, dir) || crosses_back(&e->tri[2 * fc + 1], pos, dir)) {
                    msg_defer_simple(MSG_OBJECT_EXIT, to, who, 0);
                    any = 1;
                }
            }
            if (!any) {
                int inside = 1;
                for (int fc = 0; fc < 6 && inside; fc++) {
                    const float *p = e->plane[fc], *v = e->tri[2 * fc].v0;
                    float np[4] = { -p[0], -p[1], -p[2], -p[3] };
                    volatile float ax = np[0] * v[0], ay = np[1] * v[1], az = np[2] * v[2];
                    volatile float a = ax + ay;
                    float off = a + az;
                    volatile float bx = p[0] * pos[0], by = p[1] * pos[1], bz = p[2] * pos[2];
                    volatile float b = bx + by;
                    float side = b + bz;
                    if (0.0f < side + off) inside = 0;
                }
                if (inside) msg_defer_simple(MSG_OBJECT_REMAINED, to, who, 0);
            }
        } else if (t->shape == 2) {
            int hit = 0;
            for (int q = 0; q < 4 && !hit; q++) hit = crosses(&e->tri[q], pos, prev, dir);
            if (hit) msg_defer_simple(MSG_OBJECT_ENTER, to, who, 0);
            else {
                for (int q = 0; q < 4 && !hit; q++) hit = crosses_back(&e->tri[q], pos, dir);
                if (hit) msg_defer_simple(MSG_OBJECT_EXIT, to, who, 0);
            }
        }
    }
}
