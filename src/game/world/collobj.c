/* Collision against objects and characters (CCollObj and the Sf* shape tests).
 *
 * An object collides as one of four shapes (CCollObj +0x2a0): 0 = sphere (around the
 * bounding info's centre, radius +0x2ac), 1 = upright cylinder (radius +0x2ac between the
 * bounding box's lowest and highest z), 2 = nothing, 3 = oriented box (the bounding info's
 * six planes). The bounding info is what getCollisionBoundingInfo returns (on the Xbox
 * CCollObj's own, at +0x170); classes that derive from CCollObj fill it.
 *
 * Replaces (PS2 / Xbox): SfIsSphereCollision 0x134ed0 / 0xdd870 (+ its quadratic 0xdd7d0),
 * SfIsCylinderCollision 0x134880 / 0xdde00, SfIsOBBCollision 0x134160 / 0xde380, CCollObj::
 * isPointCollision 0x136de0 / 0xde710, isSphereCollision 0x1360e0 / 0xde900,
 * isSpherePenetrating 0x135c50 / 0xdef00 (CCollObj's vtable +0x78 / direct / +0x7c),
 * isSphereIntersection 0x135070 / 0xdf6d0 (+0x80, with SfIsSphereIntersection 0x134d50 /
 * 0xdda80, SfIsCylinderIntersection 0x134350 / 0xdf430, SfClipLine / 0xde150,
 * SfIsCircleIntersection / 0xddc50); the warg's overrides of the three (Xbox vtable 0x1743c8:
 * 0x87440, 0x86cc0, 0x87080; PS2 ClActorWarg), and the
 * object part of ClWorldCollisionNode::endPointCollisionAll / endSphereCollisionAll /
 * endSpherePenetratingAll (Xbox 0x46b80 / 0x46ca0 / 0x46d90). The debug drawing of the
 * originals is left out.
 */
#include "collision.h"

#include <math.h>
#include <string.h>

/* the Xbox's vector normalise (0xff0c2): a vector already within 1e-5 of unit length (as a
 * square) is kept as it is, one shorter than 1e-5 becomes 0 */
void coll_normalize(float *v)
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    float d = l2 - 1.0f;
    if (-1e-5f <= d && d <= 1e-5f) return;
    if (l2 <= 1e-10f) { v[0] = v[1] = v[2] = 0.0f; return; }
    float inv = 1.0f / sqrtf(l2);
    v[0] *= inv;
    v[1] *= inv;
    v[2] *= inv;
}

/* the same bit-exact as the Xbox (D3DXVec3Normalize 0xff0c2): the squared length in single-
 * precision SSE ((x + y) + z), the length rounded to a float, then x and y scaled by 1 / length
 * rounded to a float but z by the unrounded (x87) one. Used for the penetration normals, which
 * Obj2Pathroom passes on in its messages (the swept tests keep the version above: it matches
 * them, the oracles obj2world / worldsphobj) */
void coll_normalize_xbox(float *v)
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float xy = xx + yy;
    float l2 = xy + zz;
    double d = (double)l2 - 1.0;
    if ((double)-1e-5f <= d && d <= (double)1e-5f) return;
    if (l2 <= 1e-10f) { v[0] = v[1] = v[2] = 0.0f; return; }
    float len = (float)sqrt((double)l2);
    double inv = 1.0 / (double)len;
    float invf = (float)inv;
    v[2] = (float)(inv * v[2]);
    v[1] = invf * v[1];
    v[0] = invf * v[0];
}

static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/* SfIsSphereCollision: two spheres moving from p1 (velocity v1, radius r1) and p2 (v2, r2);
 * *t = the first time >= 0.01 at which they touch (both roots of the quadratic). Built twice
 * like the triangle tests: the Xbox has SSE dot products and solves the quadratic (0xdd7d0)
 * on the x87, taking the root of the discriminant after storing it as a float. */
#define SF_SPHERE_FN(NAME, R)                                                                  static int NAME(const float *p1, const float *v1, float r1, const float *p2, const float *v2,                  float r2, float *t)                                                            {                                                                                                  float f[3] = { v2[0] - v1[0], v2[1] - v1[1], v2[2] - v1[2] };                                  float l[3] = { p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2] };                                  float r = r1 + r2;                                                                             float a = dot3(f, f), b = (float)((R)dot3(l, f) * 2), c = (float)((R)dot3(l, l) - (R)r * r);     float ta, tb;                                                                                  if (a == 0.0f) {                                                                                   if (b == 0.0f) return 0;                                                                       ta = tb = (float)-((R)c / b);                                                              } else {                                                                                           R disc = (R)b * b - (R)a * c * 4;                                                              if (disc < 0) return 0;                                                                        R inv = (R)1 / ((R)a + a), sq = sqrt((double)(float)disc);                                     ta = (float)((sq - b) * inv);                                                                  tb = (float)((-(R)b - sq) * inv);                                                          }                                                                                              if (ta >= 0.01f) {                                                                                 *t = tb >= 0.01f && tb < ta ? tb : ta;                                                         return 1;                                                                                  }                                                                                              if (tb >= 0.01f) { *t = tb; return 1; }                                                        return 0;                                                                                  }

SF_SPHERE_FN(sf_sphere_f, float)
SF_SPHERE_FN(sf_sphere_x87, double)

int sf_sphere(const float *p1, const float *v1, float r1, const float *p2, const float *v2, float r2,
              float *t)
{
    return coll_x87 ? sf_sphere_x87(p1, v1, r1, p2, v2, r2, t) : sf_sphere_f(p1, v1, r1, p2, v2, r2, t);
}

/* SfIsCylinderCollision: a sphere (radius r) moving from start along dir against an upright
 * cylinder through `axis` (x, y; cyl = {z min, z max, radius}). Quirks of the original, kept:
 * the start's height is taken relative to axis z (= the cylinder's z min) but compared with
 * the absolute z range, and the "normal" it returns is the normalised hit position. */
int sf_cylinder(float r, const float *start, const float *dir, const float *axis, const float *cyl,
                float *normal, float *t)
{
    static const float unit_z[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    float rr = cyl[2] + r, rp = rr + 0.1f;
    float d[4] = { start[0] - axis[0], start[1] - axis[1], start[2] - axis[2], start[3] - axis[3] };
    float ax = fabsf(dir[0]), ay = fabsf(dir[1]);
    if (d[0] + ax < -rp || d[0] - ax > rp) return 0;
    if (d[1] + ay < -rp || d[1] - ay > rp) return 0;
    if (d[2] < cyl[0] || cyl[1] < d[2]) return 0;
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    float u[4] = { dir[0], dir[1], dir[2], dir[3] };
    coll_normalize(u);
    float c[3] = { u[1] * unit_z[2] - u[2] * unit_z[1], u[2] * unit_z[0] - unit_z[2] * u[0],
                   u[0] * unit_z[1] - unit_z[0] * u[1] };   /* u x Z */
    float clen = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    float m[3] = { c[0], c[1], c[2] };
    coll_normalize(m);
    float dist = fabsf(dot3(d, m));                       /* line to axis */
    if (dist > rr) return 0;
    float w[3] = { d[1] * unit_z[2] - d[2] * unit_z[1], d[2] * unit_z[0] - unit_z[2] * d[0],
                   d[0] * unit_z[1] - unit_z[0] * d[1] };   /* d x Z */
    float s = -(dot3(w, m) / clen);
    if (s < 0.0f) return 0;
    float n2[3] = { m[1] * unit_z[2] - m[2] * unit_z[1], m[2] * unit_z[0] - unit_z[2] * m[0],
                    m[0] * unit_z[1] - unit_z[0] * m[1] };  /* m x Z */
    coll_normalize(n2);
    float half = sqrtf(rr * rr - dist * dist);
    s -= fabsf(half / dot3(u, n2));
    float v[3] = { u[0] * s, u[1] * s, u[2] * s };
    float tt = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / len;
    if (tt > 1.0f) return 0;
    normal[0] = start[0] + dir[0] * tt;
    normal[1] = start[1] + dir[1] * tt;
    normal[2] = start[2] + dir[2] * tt;
    normal[3] = 0.0f + dir[3] * tt;
    coll_normalize(normal);
    *t = tt;
    return 1;
}

/* SfIsOBBCollision: a sphere (radius r) moving from start along dir against the box of the
 * six planes (slabs); *t = the entry fraction, normal = the plane entered last */
int sf_obb(const float *start, const float *dir, float r, const BoundingInfo *b, float *normal, float *t)
{
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len == 0.0f) return 0;
    float inv = 1.0f / len, tmin = -100000.0f, tmax = len;
    for (int i = 0; i < 6; i++) {
        const float *p = b->plane[i];
        float num = (b->plane_d[i] - r) + (p[0] * start[0] + p[1] * start[1] + p[2] * start[2]);
        float den = p[0] * inv * dir[0] + p[1] * dir[1] * inv + p[2] * dir[2] * inv;
        if (fabsf(den) <= 0.005f) {
            if (num > 0.0f) return 0;                     /* parallel and outside */
        } else {
            float s = -num / den;
            if (den >= 0.0f) {                            /* leaving through this plane */
                if (s < 0.0f) return 0;
                if (s < tmax) tmax = s;
            } else if (s > tmin) {                        /* entering */
                for (int k = 0; k < 4; k++) normal[k] = p[k];
                tmin = s;
            }
        }
        if (tmax < tmin) return 0;
    }
    if (fabsf(tmin) > fabsf(tmax)) return 0;
    *t = inv * tmin;
    return 1;
}

/* (the object tests reject t > 1 as !(t <= 1): a NaN from the cylinder test - a movement
 * straight up or down, no sideways part - is no hit) */

/* the nearest-hit bookkeeping of the object tests */
static int take_hit(CollArg *arg, float t)
{
    if (!(arg->flags & 1)) { arg->flags |= 1; return 1; }
    return t < arg->t;
}

static void record(CollArg *arg, const CollObj *o, float t, const float *normal)
{
    arg->t = t;
    for (int k = 0; k < 4; k++) arg->normal[k] = normal[k];
    arg->sector = o->material;
    arg->obj = o;
}

/* the sphere-hit normal: from the object's centre to where the query's point is at t */
static void centre_normal(const CollArg *arg, const CollObj *o, float t, float *n)
{
    for (int k = 0; k < 4; k++) n[k] = arg->dir[k] * t + arg->start[k] - o->bound.centre[k];
    coll_normalize(n);
}

/* CCollObj::isPointCollision (Xbox 0xde710): the ray start + t dir */
static void ccollobj_point(const CollObj *o, CollArg *arg)
{
    static const float still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float t, n[4];
    if (o->coll_type < 0) return;
    if (o->coll_type < 2) {
        if (!sf_sphere(arg->start, arg->dir, 0.0f, o->bound.centre, still, o->radius, &t) || !(t <= 1.0f)) return;
        if (!take_hit(arg, t)) return;
        centre_normal(arg, o, t, n);
        record(arg, o, t, n);
    } else if (o->coll_type == 3) {
        if (!sf_obb(arg->start, arg->dir, 0.0f, &o->bound, n, &t) || !(t <= 1.0f)) return;
        if (!take_hit(arg, t)) return;
        record(arg, o, t, n);
    }
}

/* CCollObj::isSphereCollision (Xbox 0xde900): a sphere of radius arg->radius moving along dir;
 * types 1-3 all collide as the cylinder */
void collobj_sphere(const CollObj *o, CollArg *arg)
{
    static const float still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float t, n[4];
    if (o->coll_type == 0) {
        if (!sf_sphere(arg->start, arg->dir, arg->radius, o->bound.centre, still, o->radius, &t) || !(t <= 1.0f)) return;
        if (!take_hit(arg, t)) return;
        centre_normal(arg, o, t, n);
        record(arg, o, t, n);
    } else if (o->coll_type >= 1 && o->coll_type <= 3) {
        float cyl[4] = { o->bound.box_min[2], o->bound.box_max[2], o->radius, 1.0f };
        float axis[4] = { o->bound.centre[0], o->bound.centre[1], o->bound.box_min[2], o->bound.centre[3] };
        if (!sf_cylinder(arg->radius, arg->start, arg->dir, axis, cyl, n, &t) || !(t <= 1.0f)) return;
        if (!take_hit(arg, t)) return;
        record(arg, o, t, n);
    }
}

static void record_touch(CollArg *arg, const CollObj *o, const float *normal)
{
    for (int k = 0; k < 4; k++) arg->normal[k] = normal[k];
    arg->t = 0.0f;
    arg->sector = o->material;
    arg->flags |= 1;
    arg->obj = o;
}

/* CCollObj::isSpherePenetrating (Xbox 0xdef00): the sphere at arg->end (radius arg->radius)
 * already touches the object, approaching along dir */
static void ccollobj_penetrating(const CollObj *o, CollArg *arg)
{
    float n[4], t;
    if (o->coll_type == 0) {
        float d[4];
        for (int k = 0; k < 4; k++) d[k] = o->bound.centre[k] - arg->end[k];
        float r = o->radius + arg->radius;
        if (!(d[0] * arg->dir[0] + d[1] * arg->dir[1] + d[2] * arg->dir[2] > 0.0f)) return;
        if (!(d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= r * r)) return;
        for (int k = 0; k < 4; k++) n[k] = -d[k];
        coll_normalize_xbox(n);
        record_touch(arg, o, n);
    } else if (o->coll_type == 1) {
        float zmin = o->bound.box_min[2], h = (o->bound.box_max[2] - zmin) * 0.5f;
        const Obj *b = o->obj;
        float d[4] = { b->pos.x - arg->end[0], b->pos.y - arg->end[1], b->pos.z - arg->end[2],
                       o->pos_w - arg->end[3] };
        if (!(fabsf(arg->end[2] - (zmin + h)) <= h + arg->radius)) return;
        if (!(d[0] * arg->dir[0] + d[1] * arg->dir[1] > 0.0f)) return;
        float r = o->radius + arg->radius;
        if (!(d[0] * d[0] + d[1] * d[1] <= r * r)) return;
        for (int k = 0; k < 4; k++) n[k] = -d[k];
        coll_normalize_xbox(n);
        record_touch(arg, o, n);
    } else if (o->coll_type == 3) {
        if (!sf_obb(arg->start, arg->dir, arg->radius, &o->bound, n, &t)) return;
        record_touch(arg, o, n);
    }
}

/* ---- the objects registered in the world tree's nodes ------------------------------------- */

/* The node's run-time part (+0x4c.. in the original) lives beside the read-only asset, found
 * by the node's offset. */
#define NODE_RT_SLOTS 8192
static NodeRT node_rt[NODE_RT_SLOTS];

NodeRT *world_node_rt(uint32_t node)
{
    uint32_t h = (node * 2654435761u) >> 19;   /* 13 bits */
    for (uint32_t k = 0; k < NODE_RT_SLOTS; k++) {
        NodeRT *r = &node_rt[(h + k) & (NODE_RT_SLOTS - 1)];
        if (r->node == node) return r;
        if (r->node == 0) { r->node = node; return r; }
    }
    return NULL;   /* (more nodes than slots: no level comes near) */
}

void world_coll_clear_objects(void)
{
    for (int i = 0; i < NODE_RT_SLOTS; i++)
        for (CollObj *o = node_rt[i].head; o; o = o->next_in_node) o->node = 0;
    memset(node_rt, 0, sizeof node_rt);
}

/* ClWorldCollisionNode::registerObject (PS2 0x25c8f0, Xbox 0x462e0): at the end of the list */
void node_register(uint32_t node, CollObj *o)
{
    NodeRT *r = world_node_rt(node);
    if (!r) return;
    r->count++;
    o->node = node;
    o->next_in_node = NULL;
    o->prev_in_node = r->tail;
    if (r->tail) r->tail->next_in_node = o;
    else r->head = o;
    r->tail = o;
}

/* ClWorldCollisionNode::unregisterObject (PS2 0x25c840, Xbox 0x46320). The count goes down
 * first, also when the object is not in the list. */
void node_unregister(uint32_t node, CollObj *o)
{
    NodeRT *r = world_node_rt(node);
    if (!r) return;
    r->count--;
    CollObj *e = r->head;
    while (e && e != o) e = e->next_in_node;
    if (!e) return;
    if (e->prev_in_node) e->prev_in_node->next_in_node = e->next_in_node;
    else r->head = e->next_in_node;
    if (e->next_in_node) e->next_in_node->prev_in_node = e->prev_in_node;
    else r->tail = e->prev_in_node;
    e->next_in_node = e->prev_in_node = NULL;
}

int world_coll_add_object(CollObj *o, uint32_t node)
{
    node_register(node, o);
    return 0;
}

/* the filter of the node walks: not left out, active and collidable (+0x100 bit 5, +0x101
 * bits 4 and 6), of a type in the mask and sharing a collision bit */
static int object_wanted(const CollObj *o, const CollArg *arg)
{
    const Obj *b = o->obj;
    if (o == arg->exclude[0] || o == arg->exclude[1]) return 0;
    if (!(b->flags100 & 0x20) || !(b->flags101 & 0x10) || !(b->flags101 & 0x40)) return 0;
    if (!(arg->type_mask & (1u << ((unsigned)b->type & 0x1f)))) return 0;
    return (arg->coll_mask & o->coll_mask) != 0;
}

/* The penetration walk stops at the first hit - also one the triangles made before: then
 * just the first wanted object of the first node is still tested (and may replace it). */
void world_coll_objects(const CollArg *carg, int kind)
{
    CollArg *arg = (CollArg *)carg;
    /* the point query from a projectile (type 0x11) also needs +0x100 bit 6 */
    const CollObj *ex = arg->exclude[1];
    int projectile = kind == WC_POINT && ex && ex->obj && ex->obj->type == 0x11;
    for (int i = 0; i < wc_leaves; i++) {
        NodeRT *r = world_node_rt(wc_leaf[i]);
        for (const CollObj *o = r ? r->head : NULL; o; o = o->next_in_node) {
            if (!object_wanted(o, arg)) continue;
            if (projectile && !(o->obj->flags100 & 0x40)) continue;
            if (kind == WC_POINT) collobj_point(o, arg);
            else if (kind == WC_SPHERE) collobj_sphere(o, arg);
            else {
                collobj_penetrating(o, arg);
                if (arg->flags & 1) return;
            }
        }
        if (kind == WC_PENETRATING && (arg->flags & 1)) return;
    }
}

/* ---- isSphereIntersection: which objects a moving sphere passes through ------------------ */

/* SfIsSphereIntersection (PS2 0x134d50, Xbox 0xdda80): like SfIsSphereCollision, but any root
 * >= 0 counts and the smaller root is taken (it may be negative: already inside) */
static int sf_sphere_intersection(const float *p1, const float *v1, float r1, const float *p2,
                                  const float *v2, float r2, float *t)
{
    float f[3] = { v2[0] - v1[0], v2[1] - v1[1], v2[2] - v1[2] };
    float l[3] = { p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2] };
    float r = r1 + r2;
    float a = dot3(f, f), b = dot3(l, f) * 2.0f, c = dot3(l, l) - r * r;
    float ta, tb;
    if (a == 0.0f) {
        if (b == 0.0f) return 0;
        ta = tb = -(c / b);
    } else {
        float disc = b * b - a * c * 4.0f;
        if (disc < 0.0f) return 0;
        float inv = 1.0f / (a + a), sq = sqrtf(disc);
        ta = (sq - b) * inv;
        tb = (-b - sq) * inv;
    }
    if (ta < 0.0f && tb < 0.0f) return 0;
    *t = ta < tb ? ta : tb;
    return 1;
}

/* SfIsCircleIntersection (Xbox 0xddc50): the same in x / y only */
static int sf_circle_intersection(const float *p1, const float *v1, float r1, const float *p2,
                                  const float *v2, float r2, float *t)
{
    float f[2] = { v2[0] - v1[0], v2[1] - v1[1] };
    float l[2] = { p2[0] - p1[0], p2[1] - p1[1] };
    float r = r1 + r2;
    float a = f[0] * f[0] + f[1] * f[1], b = (l[0] * f[0] + l[1] * f[1]) * 2.0f;
    float c = (l[0] * l[0] + l[1] * l[1]) - r * r, ta, tb;
    if (a == 0.0f) {
        if (b == 0.0f) return 0;
        ta = tb = -(c / b);
    } else {
        float disc = b * b - a * c * 4.0f;
        if (disc < 0.0f) return 0;
        float inv = 1.0f / (a + a), sq = sqrtf(disc);
        ta = (sq - b) * inv;
        tb = (-b - sq) * inv;
    }
    if (ta < 0.0f && tb < 0.0f) return 0;
    *t = ta < tb ? ta : tb;
    return 1;
}

/* SfClipLine (Xbox 0xde150): the part of the segment seg[0]..seg[1] where n.p + d >= 0;
 * returns how many points it wrote (0-2) */
static int sf_clip_line(const float *n, float d, const float (*seg)[4], float (*out)[4])
{
    int cnt = 0;
    float d0 = dot3(n, seg[0]) + d;
    if (d0 >= 0.0f) { memcpy(out[cnt++], seg[0], 16); }
    float e[4] = { seg[1][0] - seg[0][0], seg[1][1] - seg[0][1], seg[1][2] - seg[0][2], seg[1][3] - seg[0][3] };
    float den = dot3(n, e);
    if (den != 0.0f) {
        float t = -(d0 / den);
        if (t >= 0.0f && t <= 1.0f) {
            for (int k = 0; k < 4; k++) out[cnt][k] = e[k] * t + seg[0][k];
            if (++cnt == 2) return 2;
        }
    }
    if (dot3(n, seg[1]) + d >= 0.0f) memcpy(out[cnt++], seg[1], 16);
    return cnt;
}

/* SfIsCylinderIntersection (PS2 0x134350, Xbox 0xdf430): the segment is clipped to the
 * cylinder's height (+- r), then a circle test in x / y. Quirks: t is a fraction of the
 * clipped piece, not of dir; a piece without sideways extent (or a single point) only
 * checks its first point against the cylinder radius (without r) and gives t = 0. */
static int sf_cylinder_intersection(float r, const float *start, const float *dir, const float *axis,
                                    const float *cyl, float *t)
{
    static const float down[4] = { 0.0f, 0.0f, -1.0f, 1.0f }, up[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    static const float still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float seg[2][4], a[2][4];
    for (int k = 0; k < 4; k++) { seg[0][k] = start[k]; seg[1][k] = start[k] + dir[k]; }
    int n = sf_clip_line(down, r + cyl[1], (const float (*)[4])seg, a);
    if (n == 0) return 0;
    if (n == 1) memcpy(a[1], a[0], 16);
    n = sf_clip_line(up, -(cyl[0] - r), (const float (*)[4])a, seg);
    if (n == 0) return 0;
    float d[4] = { seg[1][0] - seg[0][0], seg[1][1] - seg[0][1], seg[1][2] - seg[0][2], seg[1][3] - seg[0][3] };
    if (d[1] * d[1] + d[0] * d[0] == 0.0f || n != 2) {
        float x = axis[0] - seg[0][0], y = axis[1] - seg[0][1];
        if (sqrtf(y * y + x * x) <= cyl[2]) { *t = 0.0f; return 1; }
        return 0;
    }
    if (!sf_circle_intersection(seg[0], d, r, axis, still, cyl[2], t)) return 0;
    return *t <= 1.0f;
}

static void add_overlap(const CollObj *o, CollArg *arg)
{
    if (arg->count >= 8) return;
    arg->flags |= 1;
    arg->hits[arg->count++] = o;
}

/* CCollObj::isSphereIntersection (PS2 0x135070, Xbox 0xdf6d0, vtable +0x80): a sphere of
 * radius arg->radius moving from start along dir passes through the object; collects up to
 * 8 objects (arg->hits / arg->count) */
static void ccollobj_intersection(const CollObj *o, CollArg *arg)
{
    static const float still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float t, n[4];
    switch (o->coll_type) {
    case 0:
        if (sf_sphere_intersection(arg->start, arg->dir, arg->radius, o->bound.centre, still, o->radius, &t) &&
            t <= 1.0f)
            add_overlap(o, arg);
        break;
    case 1:
    case 2: {
        float cyl[4] = { o->bound.box_min[2], o->bound.box_max[2], o->radius, 1.0f };
        float axis[4] = { o->bound.centre[0], o->bound.centre[1], o->bound.box_min[2], o->bound.centre[3] };
        if (sf_cylinder_intersection(arg->radius, arg->start, arg->dir, axis, cyl, &t) && t <= 1.0f)
            add_overlap(o, arg);
        break;
    }
    case 3:
        if (sf_obb(arg->start, arg->dir, arg->radius, &o->bound, n, &t)) add_overlap(o, arg);
        break;
    default:
        break;
    }
}

/* ---- the warg's own tests (Xbox vtable 0x1743c8, PS2 ClActorWarg) ---------------------- */

/* The warg (character kinds 0x0b and 0x5e) is several bodies in a row along its own y axis.
 * Its rotation is built like CMatrix::rotate (Xbox 0x25800) from the Euler angles at +0xe0:
 * the products of three factors go through the x87 (one rounding), the rest is float. */
static void warg_matrix(const CollObj *o, float m[4][4])
{
    const Obj *b = o->obj;
    float ca = (float)cos((double)b->rot.x), sa = (float)sin((double)b->rot.x);
    float cb = (float)cos((double)b->rot.y), sb = (float)sin((double)b->rot.y);
    float cc = (float)cos((double)b->rot.z), sc = (float)sin((double)b->rot.z);
    double p = (double)cc * sb, q = (double)sc * sb;
    m[0][0] = cc * cb; m[0][1] = sc * cb; m[0][2] = -sb; m[0][3] = 0.0f;
    m[1][0] = (float)(sa * p - (double)sc * ca);
    m[1][1] = (float)(sa * q + (double)cc * ca);
    m[1][2] = cb * sa; m[1][3] = 0.0f;
    m[2][0] = (float)(p * ca + (double)sc * sa);
    m[2][1] = (float)(q * ca - (double)cc * sa);
    m[2][2] = cb * ca; m[2][3] = 0.0f;
    m[3][0] = m[3][1] = m[3][2] = 0.0f; m[3][3] = 1.0f;
}

/* the vector times the matrix (Xbox 0xff200, SSE: ((x r0 + y r1) + z r2) + w r3) */
static void vec_mul_matrix(const float *v, const float m[4][4], float *out)
{
    for (int j = 0; j < 4; j++) {
        float a = v[0] * m[0][j], b = v[1] * m[1][j], c = v[2] * m[2][j], d = v[3] * m[3][j];
        out[j] = ((a + b) + c) + d;
    }
}

#define WARG_SPHERE_SCALE 1.35f   /* 0x1743c4: the point test's spheres, radius x this apart */
#define WARG_PART_SHIFT  -2.5f    /* 0x1743c0: the query moved per part */
#define WARG_PART_STEP    2.5f    /* 0x1743bc: the part recorded as hit (+0x540) */

/* the warg's isPointCollision (Xbox 0x87440): three spheres of radius 1.35 r, 1.35 r apart
 * along its y axis at height 3.5; the first that the ray hits (t <= 1) ends the test - and
 * none is tested when the ray had already hit something before (the world's triangles). The
 * normal points from the bounding info's centre, as for one sphere. Kind 0x5e and shapes
 * other than sphere / cylinder test as a plain CCollObj. */
static void warg_point(const CollObj *o, CollArg *arg)
{
    static const float still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    if (o->char_kind == 0x5e || o->coll_type < 0 || o->coll_type > 1) { ccollobj_point(o, arg); return; }
    float m[4][4], rs = o->radius * WARG_SPHERE_SCALE;
    warg_matrix(o, m);
    for (int k = 0; k < 4; k++) arg->dir[k] = arg->end[k] - arg->start[k];
    for (int part = 0; part < 3 && !(arg->flags & 1); part++) {
        float v[4] = { 0.0f, (float)part * rs, 3.5f, 1.0f }, c[4], t, n[4];
        vec_mul_matrix(v, m, c);
        c[0] += o->obj->pos.x; c[1] += o->obj->pos.y; c[2] += o->obj->pos.z; c[3] += o->pos_w;
        if (!sf_sphere(arg->start, arg->dir, 0.0f, c, still, rs, &t) || !(t <= 1.0f)) continue;
        if (!take_hit(arg, t)) continue;
        centre_normal(arg, o, t, n);
        record(arg, o, t, n);
    }
}

/* the warg's isSpherePenetrating (0x86cc0) and isSphereIntersection (0x87080): the plain
 * test with the query moved by -2.5 per part along the warg's y axis (parts: +0x550 for the
 * first, always 3 for the second) until one hits; the query is put back, and on a hit -
 * also one made before the call - +0x540 gets the position of the part 2.5 x (that part)
 * along the axis (part 0 when the hit was earlier) */
static void warg_parts(const CollObj *o, CollArg *arg, int parts,
                       void (*test)(const CollObj *o, CollArg *arg))
{
    float s[4], e[4], m[4][4];
    int hit_part = 0;
    memcpy(s, arg->start, sizeof s);
    memcpy(e, arg->end, sizeof e);
    warg_matrix(o, m);
    for (int part = 0; part < parts && !(arg->flags & 1); part++) {
        float v[4] = { 0.0f, (float)part * WARG_PART_SHIFT, 0.0f, 1.0f }, off[4];
        vec_mul_matrix(v, m, off);
        for (int k = 0; k < 4; k++) { arg->start[k] = off[k] + s[k]; arg->end[k] = off[k] + e[k]; }
        for (int k = 0; k < 4; k++) arg->dir[k] = arg->end[k] - arg->start[k];
        test(o, arg);
        if (arg->flags & 1) hit_part = part;
    }
    memcpy(arg->start, s, sizeof s);
    memcpy(arg->end, e, sizeof e);
    for (int k = 0; k < 4; k++) arg->dir[k] = arg->end[k] - arg->start[k];
    if (arg->flags & 1) {
        float v[4] = { 0.0f, (float)hit_part * WARG_PART_STEP, 0.0f, 1.0f }, off[4];
        const float pos[4] = { o->obj->pos.x, o->obj->pos.y, o->obj->pos.z, o->pos_w };
        float *out = ((CollObj *)o)->part_hit;   /* the original writes it from the const test */
        vec_mul_matrix(v, m, off);
        for (int k = 0; k < 4; k++) out[k] = off[k] + pos[k];
    }
}

/* the tests by the object's class (its vtable +0x78 / +0x7c / +0x80) */
void collobj_point(const CollObj *o, CollArg *arg)
{
    if (o->coll_class == COLL_CLASS_WARG) warg_point(o, arg);
    else ccollobj_point(o, arg);
}

void collobj_penetrating(const CollObj *o, CollArg *arg)
{
    if (o->coll_class == COLL_CLASS_WARG) warg_parts(o, arg, o->parts, ccollobj_penetrating);
    else ccollobj_penetrating(o, arg);
}

void collobj_intersection(const CollObj *o, CollArg *arg)
{
    if (o->coll_class == COLL_CLASS_WARG) warg_parts(o, arg, 3, ccollobj_intersection);
    else ccollobj_intersection(o, arg);
}

/* the SSE three-term dot product the Xbox inlines (lanes x, 0, y, z): (x x' + y y') + z z' */
static float dot3_sse(const float *a, const float *b)
{
    float xx = a[0] * b[0], yy = a[1] * b[1], zz = a[2] * b[2];
    return (xx + yy) + zz;
}

/* BoundingInfo::setObjectAligned (Xbox 0x6b020, then the box and radii 0x6a9d0): the eight
 * corners as given, their mean (from (0, 0, 0, 1), so w = 1.125), the six faces' normals from
 * corner triples (a face of three equal corners keeps (1, 1, 1, 1)) and distances, then the
 * axis-aligned box round them and the two radii */
void collobj_set_object_aligned(CollObj *o, const float corners[8][4])
{
    static const int8_t face[6][3] = { { 0, 1, 2 }, { 4, 5, 6 }, { 1, 4, 7 }, { 5, 0, 3 }, { 5, 4, 1 }, { 3, 2, 7 } };
    BoundingInfo *b = &o->bound;
    float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 4; k++) {
            b->corner[i][k] = corners[i][k];
            c[k] = c[k] + b->corner[i][k];
        }
    for (int k = 0; k < 4; k++) b->centre[k] = c[k] * 0.125f;
    b->sphere_radius = 0.0f;
    for (int f = 0; f < 6; f++) {
        const float *p0 = b->corner[face[f][0]], *p1 = b->corner[face[f][1]], *p2 = b->corner[face[f][2]];
        float a[3] = { p0[0] - p1[0], p0[1] - p1[1], p0[2] - p1[2] };
        float e[3] = { p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
        float *n = b->plane[f];
        if (e[0] + a[0] == 0.0f && e[1] + a[1] == 0.0f && e[2] + a[2] == 0.0f) {
            n[0] = n[1] = n[2] = n[3] = 1.0f;
        } else {   /* the cross product on the x87, one rounding to float */
            n[3] = 0.0f;
            n[0] = (float)((double)e[2] * a[1] - (double)e[1] * a[2]);
            n[1] = (float)((double)a[2] * e[0] - (double)e[2] * a[0]);
            n[2] = (float)((double)e[1] * a[0] - (double)a[1] * e[0]);
            coll_normalize_xbox(n);
        }
        b->plane_d[f] = -dot3_sse(p0, n);
    }
    float mn[3], mx[3];
    for (int k = 0; k < 3; k++) mn[k] = mx[k] = b->corner[0][k];
    for (int i = 1; i < 8; i++)
        for (int k = 0; k < 3; k++) {
            float v = b->corner[i][k];
            if (v < mn[k]) mn[k] = v;
            if (mx[k] < v) mx[k] = v;
        }
    for (int k = 0; k < 3; k++) { b->box_min[k] = mn[k]; b->box_max[k] = mx[k]; }
    b->box_min[3] = b->box_max[3] = 1.0f;
    float h[3];
    for (int k = 0; k < 3; k++) h[k] = (float)(((double)mx[k] - mn[k]) * 0.5);
    float xy = h[0] * h[0] + h[1] * h[1];
    o->radius_xy = (float)sqrt((double)xy);
    b->sphere_radius = (float)sqrt((double)(xy + h[2] * h[2]));
}

/* BoundingInfo::setAxisAligned (Xbox 0x6a1f0): the half sizes across stay in x87 registers
 * (double here), the one up is stored as a float first */
void collobj_set_axis_aligned(CollObj *o, float x0, float x1, float y0, float y1, float z0, float z1)
{
    BoundingInfo *b = &o->bound;
    b->centre[0] = (x0 + x1) * 0.5f;
    b->centre[1] = (y0 + y1) * 0.5f;
    b->centre[2] = (z0 + z1) * 0.5f;
    b->centre[3] = 1.0f;
    const float c[8][3] = {
        { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z0 }, { x0, y1, z1 },
        { x1, y0, z0 }, { x1, y0, z1 }, { x1, y1, z0 }, { x1, y1, z1 },
    };
    for (int i = 0; i < 8; i++) {
        b->corner[i][0] = c[i][0];
        b->corner[i][1] = c[i][1];
        b->corner[i][2] = c[i][2];
        b->corner[i][3] = 1.0f;
    }
    double hx = ((double)x1 - x0) * 0.5, hy = ((double)y1 - y0) * 0.5;
    float hz = (float)(((double)z1 - z0) * 0.5);
    double xx = hx * hx, yy = hy * hy;
    o->radius_xy = (float)sqrt(xx + yy);
    b->sphere_radius = (float)sqrt(((double)hz * hz + xx) + yy);
    b->box_min[0] = x0; b->box_min[1] = y0; b->box_min[2] = z0; b->box_min[3] = 1.0f;
    b->box_max[0] = x1; b->box_max[1] = y1; b->box_max[2] = z1; b->box_max[3] = 1.0f;
}
