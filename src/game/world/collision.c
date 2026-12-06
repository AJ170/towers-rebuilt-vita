/* Collision triangles and tests (see collision.h). */
#include "collision.h"

#include <math.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* ClCollisionTriangle::initialize (PS2 0x17ffd0, Xbox 0x410d0). The face normal is
 * (b - a) x (c - a) taken in the order the Xbox helper 0x3fca0 writes it; every corner gets
 * 1 / |n x edge| of its edge (a->b, b->c, c->a) and n.w = 1 / |n|. */
void colltri_init(CollTri *t, const float *a, const float *b, const float *c)
{
    for (int k = 0; k < 4; k++) {
        t->v0[k] = a[k];
        t->v1[k] = b[k];
        t->v2[k] = c[k];
    }
    float e0x = b[0] - a[0], e0y = b[1] - a[1], e0z = b[2] - a[2];   /* a -> b */
    float e1x = c[0] - b[0], e1y = c[1] - b[1], e1z = c[2] - b[2];   /* b -> c */
    float e2x = a[0] - c[0], e2y = a[1] - c[1], e2z = a[2] - c[2];   /* c -> a */
    float fx = c[0] - a[0], fy = c[1] - a[1], fz = c[2] - a[2];
    float nx = fz * e0y - fy * e0z;
    float ny = e0z * fx - fz * e0x;
    float nz = fy * e0x - fx * e0y;
    t->n[3] = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
    nx *= t->n[3];
    ny *= t->n[3];
    nz *= t->n[3];
    float ax = ny * e0z - nz * e0y, ay = nz * e0x - e0z * nx, az = e0y * nx - ny * e0x;
    float bx = ny * e1z - nz * e1y, by = nz * e1x - e1z * nx, bz = e1y * nx - ny * e1x;
    float cx = ny * e2z - nz * e2y, cy = nz * e2x - e2z * nx, cz = e2y * nx - ny * e2x;
    t->v0[3] = 1.0f / sqrtf(ax * ax + ay * ay + az * az);
    t->v1[3] = 1.0f / sqrtf(bx * bx + by * by + bz * bz);
    t->v2[3] = 1.0f / sqrtf(cx * cx + cy * cy + cz * cz);
}

/* ClCollisionTriangle::getInterpolationFactors (PS2 0x17f230, Xbox 0x40cf0) */
void colltri_interp(const CollTri *t, const float *p, float *u, float *v)
{
    float ex = t->v2[0] - t->v0[0], ey = t->v2[1] - t->v0[1], ez = t->v2[2] - t->v0[2];
    float l = sqrtf(ex * ex + ey * ey + ez * ez);
    if (l != 0.0f) l = 1.0f / l;
    float s = (ex * (p[0] - t->v0[0]) + ey * (p[1] - t->v0[1]) + ez * (p[2] - t->v0[2])) * l * l;
    s = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
    *v = s;
    float fx = (t->v1[0] - t->v0[0]) - ex * s;
    float fy = (t->v1[1] - t->v0[1]) - ey * s;
    float fz = (t->v1[2] - t->v0[2]) - ez * s;
    float m = sqrtf(fx * fx + fy * fy + fz * fz);
    if (m != 0.0f) m = 1.0f / m;
    float w = (fx * (p[0] - (ex * s + t->v0[0])) + fy * (p[1] - (ey * s + t->v0[1])) +
               fz * (p[2] - (ez * s + t->v0[2]))) * m * m;
    *u = w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
}

/* ClCollisionTriangle::isPointCollision (PS2 0x17ed50, Xbox 0x3fd30). Built twice like the
 * tile lines in pathmap.c: single precision (the port) and with the Xbox's rounding for the
 * oracle's check of near-ties. On the Xbox the dot products run in single-precision SSE
 * ((x x' + y y') + z z'), the cross products, the fraction and the hit point on the x87
 * (double here), rounded to float where it stores them. */
static float sse_dot(float ax, float ay, float az, float bx, float by, float bz)
{
    float x = ax * bx, y = ay * by, z = az * bz;
    float s = x + y;
    return s + z;
}

#define COLLTRI_HIT_FN(NAME, R, ST)                                                             static int NAME(const CollTri *t, const float *pos, const float *dir, float *tout, float *normal) {                                                                                                   const float *v0 = t->v0, *v1 = t->v1, *v2 = t->v2;                                              float e[3] = { v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2] };                                   float g[4] = { v1[0] - v2[0], v1[1] - v2[1], v1[2] - v2[2], v1[3] - v2[3] };                    float n[4];                                         /* (v1 - v2) x (v1 - v0), unit */          n[0] = (float)ST((R)(float)ST((R)e[2] * g[1] - (R)e[1] * g[2]) * t->n[3]);                      n[1] = (float)ST((R)(float)ST((R)e[0] * g[2] - (R)e[2] * g[0]) * t->n[3]);                      n[2] = (float)ST((R)(float)ST((R)e[1] * g[0] - (R)e[0] * g[1]) * t->n[3]);                      n[3] = g[3] * t->n[3];                                                                          for (int k = 0; k < 4; k++) normal[k] = n[k];                                                   float d = sse_dot(n[0], n[1], n[2], dir[0], dir[1], dir[2]);                                    if (!(d < 0.0f)) return 0;                          /* parallel or from behind */              float nv = sse_dot(n[0], n[1], n[2], v0[0], v0[1], v0[2]);                                      float np = sse_dot(n[0], n[1], n[2], pos[0], pos[1], pos[2]);                                   float s = (float)ST((-(R)nv + (R)np) * ((R)-1.0f / (R)d));                                      if (s < -0.001f || !(s <= 1.001f)) return 0;                                                    if (s > 1.0f) s = 1.0f;                                                                         float h[3];                                                                                     for (int k = 0; k < 3; k++) h[k] = (float)ST((R)(float)ST((R)dir[k] * s) + pos[k]);             /* inside all three edges (n x edge points inwards), 0.005 of slack */                         const float *a[3] = { v0, v1, v2 }, *b[3] = { v1, v2, v0 };                                     for (int i = 0; i < 3; i++) {                                                                       float ed[3], q[3], m[3];                                                                        for (int k = 0; k < 3; k++) {                                                                       ed[k] = (b[i][k] - a[i][k]) * a[i][3];                                                          q[k] = h[k] - a[i][k];                                                                      }                                                                                               m[0] = (float)ST((R)ed[2] * n[1] - (R)n[2] * ed[1]);   /* n x ed (Xbox 0x1d840) */             m[1] = (float)ST((R)n[2] * ed[0] - (R)ed[2] * n[0]);                                            m[2] = (float)ST((R)n[0] * ed[1] - (R)ed[0] * n[1]);                                            if (sse_dot(q[0], q[1], q[2], m[0], m[1], m[2]) < -0.005f) return 0;                        }                                                                                               *tout = s;                                                                                      return 1;                                                                                   }

#define COLL_ST_NONE(v) (v)
#define COLL_ST_FLOAT(v) ((double)(float)(v))
COLLTRI_HIT_FN(colltri_hit_f, float, COLL_ST_NONE)
COLLTRI_HIT_FN(colltri_hit_x87, double, COLL_ST_FLOAT)

int coll_x87;

int colltri_hit(const CollTri *t, const float *pos, const float *dir, float *tout, float *normal)
{
    return coll_x87 ? colltri_hit_x87(t, pos, dir, tout, normal) : colltri_hit_f(t, pos, dir, tout, normal);
}

/* ---- the world's collision tree ------------------------------------------------------------ */

uint32_t wc_leaf[WC_MAX_LEAVES];
int wc_leaves;

static uint32_t wc_u32(const WorldColl *w, uint32_t off)
{
    uint32_t v = 0;
    if (off + 4 <= w->size) memcpy(&v, w->base + off, 4);
    return v;
}

int world_coll_open(WorldColl *w, const uint8_t *asset, uint32_t size)
{
    w->base = asset;
    w->size = size;
    w->root = 0;
    if (size < 0x100 || memcmp(asset, "XBWB", 4) != 0) return -1;
    w->root = wc_u32(w, 0x44);
    return w->root && w->root + 0x60 <= size ? 0 : -1;
}

/* ClWorldCollisionNode::isLineInside (Xbox 0x45ec0 + 0x45c10): the box grown by r + 0.1
 * against the segment a..b, by the separating axis test (3 box axes, 3 cross axes). Built
 * twice: the Xbox passes the grown box and the segment's offset as floats and does the
 * rest on the x87. */
#define SEGBOX_FN(NAME, R)                                                                      \
static int NAME(const float *bmin, const float *bmax, const float *a, const float *b, float r) \
{                                                                                               \
    r += 0.1f;                                                                                  \
    float lo[3] = { bmin[0] - r, bmin[1] - r, bmin[2] - r }, hi[3] = { bmax[0] + r, bmax[1] + r, bmax[2] + r }; \
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];                                 \
    float hx = dx * 0.5f, hy = dy * 0.5f, hz = dz * 0.5f;                                       \
    R ex = ((R)hi[0] - lo[0]) * (R)0.5f, ey = ((R)hi[1] - lo[1]) * (R)0.5f, ez = ((R)hi[2] - lo[2]) * (R)0.5f; \
    R cx = ((R)a[0] + hx) - (lo[0] + ex), cy = ((R)a[1] + hy) - (lo[1] + ey), cz = ((R)a[2] + hz) - (lo[2] + ez); \
    R px = cz * hy - cy * hz, py = hz * cx - cz * hx, pz = cy * hx - hy * cx;                  \
    R ax = fabs(hx), ay = fabs(hy), az = fabs(hz);                                              \
    if (!(fabs(cx) <= ax + ex) || !(fabs(cy) <= ey + ay) || !(fabs(cz) <= ez + az)) return 0;  \
    if (!(fabs(px) <= ey * az + ez * ay)) return 0;                                             \
    if (!(fabs(py) <= az * ex + ez * ax)) return 0;                                             \
    return ay * ex + ey * ax >= fabs(pz);                                                       \
}

SEGBOX_FN(segbox_f, float)
SEGBOX_FN(segbox_x87, double)

int coll_segment_box(const float *bmin, const float *bmax, const float *a, const float *b, float r)
{
    return coll_x87 ? segbox_x87(bmin, bmax, a, b, r) : segbox_f(bmin, bmax, a, b, r);
}

/* beginCollision (Xbox 0x46010) */
static void world_coll_begin(CollArg *arg)
{
    arg->t = 1e7f;
    arg->tri = NULL;
    arg->flags &= ~1u;
    arg->obj = NULL;
    wc_leaves = 0;
}

/* isCollisionRecursive (Xbox 0x46120): the nodes the (thick) segment passes, depth first */
static void world_coll_collect(const WorldColl *w, uint32_t node, const CollArg *arg)
{
    const float *bmin = (const float *)(w->base + node), *bmax = (const float *)(w->base + node + 0x10);
    if (!coll_segment_box(bmin, bmax, arg->start, arg->end, arg->radius)) return;
    if (wc_u32(w, node + 0x48) && wc_leaves < WC_MAX_LEAVES) wc_leaf[wc_leaves++] = node;
    int n = (int)wc_u32(w, node + 0x44);
    for (int k = 0; k < n && k < 8; k++) {
        uint32_t c = wc_u32(w, node + 0x20 + 4u * (uint32_t)k);
        if (c) world_coll_collect(w, c, arg);
    }
}

/* the triangle lists of every visited node through `test` (Xbox 0x46040 / 0x460b0 / ...) */
static void world_coll_tris(const WorldColl *w, CollArg *arg,
                            void (*test)(const CollTri *t, int sector, CollArg *arg))
{
    for (int i = 0; i < wc_leaves; i++) {
        uint32_t lists = wc_u32(w, wc_leaf[i] + 0x48);
        int n = (int)wc_u32(w, lists);
        uint32_t ent = wc_u32(w, lists + 4);
        for (int k = 0; k < n; k++) {
            int sector = (int)wc_u32(w, ent + 8u * (uint32_t)k);
            uint32_t list = wc_u32(w, ent + 8u * (uint32_t)k + 4);
            if (!list) continue;
            int count = (int)wc_u32(w, list);
            uint32_t tris = wc_u32(w, list + 4);
            for (int j = 0; j < count; j++) {
                const CollTri *t = (const CollTri *)(w->base + tris + 0x50u * (uint32_t)j);
                if (tris + 0x50u * (uint32_t)(j + 1) > w->size) break;
                test(t, sector, arg);
            }
        }
    }
}

/* The box round the segment of a point test, grown by 1 unit: a triangle wholly beside it cannot be
 * hit - the hit lies on the segment (t -0.001 .. 1) and within 0.005 of the three edges' insides, which
 * reaches past a corner by 0.005 / sin(half its angle). The thin triangles where that comes near 1 unit
 * (17TOP1 has one; their normals are rough too) always get the full test. Not on the Xbox: the same
 * answers (oracle worldcoll), quicker. */
static float seg_lo[4], seg_hi[4];
static void point_bounds(const CollArg *arg)
{
    for (int k = 0; k < 3; k++) {
        float a = arg->start[k], b = a + arg->dir[k], m = 1.0f + fabsf(arg->dir[k]) * 0.002f;
        seg_lo[k] = (a < b ? a : b) - m;
        seg_hi[k] = (a < b ? b : a) + m;
    }
    seg_lo[3] = -INFINITY;
    seg_hi[3] = INFINITY;
}
/* a corner's sine = the two edges' 1 / length (the corners' w) multiplied, / (1 / the cross product's
 * length) (n.w): under 0.02, or no number at all */
static int tri_thin(const CollTri *t)
{
    float a = t->v0[3] * t->v1[3], b = t->v1[3] * t->v2[3], c = t->v2[3] * t->v0[3], k = t->n[3] * 0.02f;
    return !(k <= a && k <= b && k <= c);
}
static inline int tri_beside(const CollTri *t)
{
#ifdef __ARM_NEON
    float32x4_t a = vld1q_f32(t->v0), b = vld1q_f32(t->v1), c = vld1q_f32(t->v2);
    uint32x4_t out = vorrq_u32(vcltq_f32(vmaxq_f32(vmaxq_f32(a, b), c), vld1q_f32(seg_lo)),
                               vcgtq_f32(vminq_f32(vminq_f32(a, b), c), vld1q_f32(seg_hi)));
    uint32x2_t o = vorr_u32(vget_low_u32(out), vget_high_u32(out));
    return vget_lane_u32(vpmax_u32(o, o), 0) != 0;
#else
    for (int k = 0; k < 3; k++) {
        float a = t->v0[k], b = t->v1[k], c = t->v2[k];
        if ((a < seg_lo[k] && b < seg_lo[k] && c < seg_lo[k]) || (a > seg_hi[k] && b > seg_hi[k] && c > seg_hi[k])) return 1;
    }
    return 0;
#endif
}

/* ClWorldCollisionData's point test (Xbox 0x458d0): the nearest hit wins */
static void point_tri(const CollTri *t, int sector, CollArg *arg)
{
    float s, n[4];
    if (tri_beside(t) && !tri_thin(t)) return;
    if (arg->tri_mask & ((const uint8_t *)t)[0x4c]) return;
    if (!colltri_hit(t, arg->start, arg->dir, &s, n)) return;
    if (arg->flags & 1) {
        if (arg->t <= s) return;
    } else arg->flags |= 1;
    arg->t = s;
    for (int k = 0; k < 4; k++) arg->normal[k] = n[k];
    arg->sector = sector;
    arg->tri = t;
}

/* ClCollision::isPointCollisionAll (PS2 0x204930, Xbox 0x699c0) */
void world_point_collision_all(const WorldColl *w, CollArg *arg)
{
    arg->radius = 0.0f;
    world_coll_begin(arg);
    world_coll_collect(w, w->root, arg);
    point_bounds(arg);
    world_coll_tris(w, arg, point_tri);
    world_coll_objects(arg, WC_POINT);   /* then the objects registered in those nodes */
}

/* ClWorld::isPointCollision (PS2 0x205c80, Xbox 0x44760): triangles only */
void world_point_collision(const WorldColl *w, CollArg *arg)
{
    arg->radius = 0.0f;
    world_coll_begin(arg);
    world_coll_collect(w, w->root, arg);
    point_bounds(arg);
    world_coll_tris(w, arg, point_tri);
}

const WorldColl *coll_world;

/* ClCollisionTriangle::minimumPoint (PS2 0x17fab0, Xbox 0x406a0): the point of the triangle
 * nearest to p (the regions of the classic closest-point solution; Xbox branch order). Built
 * twice: on the Xbox the five dot products are single-precision SSE, the rest x87, and the
 * region test adds the second factor straight from its x87 register. */
#define COLLTRI_CLOSEST_FN(NAME, R, X87)                                                        \
static void NAME(const CollTri *t, const float *p, float *out)                                  \
{                                                                                               \
    const float *v0 = t->v0, *v1 = t->v1, *v2 = t->v2;                                          \
    float e0x = v1[0] - v0[0], e0y = v1[1] - v0[1], e0z = v1[2] - v0[2];                        \
    float e1x = v2[0] - v0[0], e1y = v2[1] - v0[1], e1z = v2[2] - v0[2];                        \
    float dx = v0[0] - p[0], dy = v0[1] - p[1], dz = v0[2] - p[2];                              \
    R a = sse_dot(e0x, e0y, e0z, e0x, e0y, e0z), b = sse_dot(e0x, e0y, e0z, e1x, e1y, e1z);     \
    R c = sse_dot(e1x, e1y, e1z, e1x, e1y, e1z);                                                \
    R d = sse_dot(e0x, e0y, e0z, dx, dy, dz), e = sse_dot(e1x, e1y, e1z, dx, dy, dz);           \
    R det = (float)fabs(c * a - b * b);                                                         \
    R s = (float)(e * b - d * c), ttr = d * b - e * a, tt = (float)ttr;                         \
    R u = 0, v = 0;                                                                             \
    R st = s + (X87 ? ttr : tt);                                                                \
    if (st > det || isnan(st) || isnan(det)) {             /* outside the far edge */          \
        if (s >= 0) {                                                                           \
            if (tt >= 0) {                                                                      \
                R num = ((e + c) - b) - d;                                                      \
                if (num > 0) {                                                                  \
                    R den = (a - (b + b)) + c;                                                  \
                    u = 1;                                                                      \
                    if (num < den) u = num / den;                                               \
                }                                                                               \
            } else {                                                                            \
                R t0 = d + a, t1 = e + b;                                                       \
                if (t0 <= t1) {                                                                 \
                    if (t0 <= 0) { u = 1; goto done; }                                          \
                    if (d >= 0) goto done;                                                      \
                    u = -(d / a);                                                               \
                    goto done;                                                                  \
                }                                                                               \
                R num = t0 - t1, den = (a - (b + b)) + c;                                       \
                u = 1;                                                                          \
                if (num < den) u = num / den;                                                   \
            }                                                                                   \
        } else {                                                                                \
            R t0 = e + c, t1 = d + b;                                                           \
            if (t0 <= t1) {                                                                     \
                if (t0 <= 0) { v = 1; goto done; }                                              \
                if (e >= 0) goto done;                                                          \
                v = -(e / c);                                                                   \
                goto done;                                                                      \
            }                                                                                   \
            R num = t0 - t1, den = (a - (b + b)) + c;                                           \
            u = 1;                                                                              \
            if (num < den) u = num / den;                                                       \
        }                                                                                       \
        v = 1 - u;                                                                              \
    } else {                                                                                    \
        if (s >= 0) {                                                                           \
            if (tt >= 0) { u = ((R)1 / det) * s; v = ((R)1 / det) * tt; goto done; }            \
            if (d >= 0) goto done;                                                              \
        } else if (tt >= 0 || d >= 0) {                                                         \
            if (e >= 0) goto done;                                                              \
            v = 1;                                                                              \
            if (c <= -e) goto done;                                                             \
            v = -(e / c);                                                                       \
            goto done;                                                                          \
        }                                                                                       \
        u = 1;                                                                                  \
        if (a <= -d) goto done;                                                                 \
        u = -(d / a);                                                                           \
    }                                                                                           \
done:                                                                                           \
    out[0] = (float)(e0x * u + v0[0] + e1x * v);                                                \
    out[1] = (float)(e0y * u + v0[1] + e1y * v);                                                \
    out[2] = (float)(e0z * u + v0[2] + e1z * v);                                                \
    out[3] = (float)((R)(v1[3] - v0[3]) * u + v0[3] + v * (v2[3] - v0[3]));                     \
}

COLLTRI_CLOSEST_FN(colltri_closest_f, float, 0)
COLLTRI_CLOSEST_FN(colltri_closest_x87, double, 1)

void colltri_closest(const CollTri *t, const float *p, float *out)
{
    if (coll_x87) colltri_closest_x87(t, p, out);
    else colltri_closest_f(t, p, out);
}

/* the sphere test of isSpherePenetrating (Xbox 0x41bd0): a front-facing triangle (against
 * dir) whose nearest point lies within r2 (a squared radius) of the centre */
int colltri_penetrates(const CollTri *t, const float *centre, float r2, const float *dir, float *normal)
{
    const float *v0 = t->v0, *v1 = t->v1, *v2 = t->v2;
    /* the normal exactly as the Xbox works it out: (v1 - v0).x rounded to float, .y and .z
     * kept at x87 precision, v1 - v2 rounded, each cross term rounded, then x n.w rounded.
     * In plain single precision a sliver triangle's normal (17TOP1 has one) came out 0.1 %
     * off, and its w - which the callers carry along - further. */
    float e0 = v1[0] - v0[0];
    double e1 = (double)v1[1] - v0[1], e2 = (double)v1[2] - v0[2];
    float g[4] = { v1[0] - v2[0], v1[1] - v2[1], v1[2] - v2[2], v1[3] - v2[3] };
    float c0 = (float)(e2 * g[1] - e1 * g[2]);
    float c1 = (float)((double)e0 * g[2] - e2 * g[0]);
    float c2 = (float)(e1 * g[0] - (double)e0 * g[1]);
    normal[0] = (float)((double)t->n[3] * c0);
    normal[1] = (float)((double)t->n[3] * c1);
    normal[2] = (float)((double)t->n[3] * c2);
    normal[3] = (float)((double)t->n[3] * g[3]);
    if (!(sse_dot(normal[0], normal[1], normal[2], dir[0], dir[1], dir[2]) < 0.0f)) return 0;
    float q[4];
    colltri_closest(t, centre, q);
    float dd = (q[0] - centre[0]) * (q[0] - centre[0]) + (q[1] - centre[1]) * (q[1] - centre[1]) +
               (q[2] - centre[2]) * (q[2] - centre[2]);
    return dd <= r2;
}

/* ClCollision::isSpherePenetratingAll (PS2 0x204870, Xbox 0x69aa0), the triangle part of
 * endSpherePenetratingAll (0x25d150 / 0x46d90, list test 0x45a80): the first triangle (tree
 * order) the sphere at `end` (squared radius radius2) touches; t = 0 */
void world_sphere_penetrating_all(const WorldColl *w, CollArg *arg)
{
    world_coll_begin(arg);
    world_coll_collect(w, w->root, arg);
    for (int i = 0; i < wc_leaves; i++) {
        uint32_t lists = wc_u32(w, wc_leaf[i] + 0x48);
        int n = (int)wc_u32(w, lists);
        uint32_t ent = wc_u32(w, lists + 4);
        for (int k = 0; k < n; k++) {
            int sector = (int)wc_u32(w, ent + 8u * (uint32_t)k);
            uint32_t list = wc_u32(w, ent + 8u * (uint32_t)k + 4);
            if (!list) continue;
            int count = (int)wc_u32(w, list);
            uint32_t tris = wc_u32(w, list + 4);
            for (int j = 0; j < count && tris + 0x50u * (uint32_t)(j + 1) <= w->size; j++) {
                const CollTri *t = (const CollTri *)(w->base + tris + 0x50u * (uint32_t)j);
                float nrm[4];
                if (arg->tri_mask & ((const uint8_t *)t)[0x4c]) continue;
                if (!colltri_penetrates(t, arg->end, arg->radius2, arg->dir, nrm)) continue;
                for (int c = 0; c < 4; c++) arg->normal[c] = nrm[c];
                arg->sector = sector;
                arg->flags |= 1;
                arg->t = 0.0f;
                arg->tri = t;
                goto objects;
            }
        }
    }
objects:
    world_coll_objects(arg, WC_PENETRATING);
}

/* ---- the moving sphere against a triangle ------------------------------------------------
 * isSphereCollision of a triangle (Xbox 0x41450, with the edge test 0x40280; the PS2 does
 * this in VU0 microcode). The sphere (radius r) moves from start along dir (t = 0..1):
 * 1. the point of the sphere that leads (start - r n) crosses the triangle's plane at t; if
 *    that crossing lies inside all three edges (0.5 of slack) the hit is at t;
 * 2. else the first edge the crossing lies outside of decides: the sphere's centre against
 *    the point of that edge nearest the crossing, |start + t dir - C|^2 = r^2 + 0.1, the
 *    smaller root.
 * t must lie in -0.1 .. 1.1 and is clamped to 1. Built twice like the point test: single
 * precision and with the Xbox's rounding (x87 parts in double, SSE dot products in float;
 * the second and third edge's inside tests use the x87 dot 0x1d800). */
#define SPH_ST(R, v) ((R)(float)(v))
#define COLLTRI_SPHERE_FN(NAME, EDGE, R, X87)                                                   \
static int EDGE(const float *n, const float *a, const float *e, float w, const float *start,    \
                float r, const float *dir, float *tout)                                         \
{                                                                                               \
    float d = sse_dot(n[0], n[1], n[2], dir[0], dir[1], dir[2]);                                \
    float na = sse_dot(n[0], n[1], n[2], a[0], a[1], a[2]);                                     \
    float ns = sse_dot(n[0], n[1], n[2], start[0], start[1], start[2]);                         \
    R t0 = (-(R)na + (R)ns) * ((R)-1.0f / (R)d);         /* (kept in a register) */           \
    float h[4], q[4];                                                                           \
    float hx = (float)((R)(float)((R)dir[0] * t0) + start[0]);                                  \
    R hy = (X87 ? (R)dir[1] * t0 : (R)(float)((R)dir[1] * t0)) + start[1];                      \
    R hz = (R)(float)((R)dir[2] * t0) + start[2];                                               \
    float hw = (float)((R)(float)((R)dir[3] * t0) + start[3]);                                  \
    (void)h;                                                                                    \
    q[0] = (float)((R)hx - a[0]);                                                               \
    q[1] = (float)(hy - a[1]);                                                                  \
    q[2] = (float)(hz - a[2]);                                                                  \
    q[3] = (float)((R)hw - a[3]);                                                               \
    float c = sse_dot(q[0], q[1], q[2], e[0], e[1], e[2]);                                      \
    float lim = 1.0f / w, k;                                                                    \
    if (c < 0.0f) k = 0.0f;                                                                     \
    else k = c <= lim ? c : lim;                                                                \
    float cp[4], v[4];                                                                          \
    for (int i = 0; i < 4; i++) {                                                               \
        cp[i] = (float)((R)(float)((R)e[i] * k) + a[i]);                                        \
        v[i] = start[i] - cp[i];                                                                \
    }                                                                                           \
    float A = sse_dot(dir[0], dir[1], dir[2], dir[0], dir[1], dir[2]);                          \
    float B = (float)((R)sse_dot(dir[0], dir[1], dir[2], v[0], v[1], v[2]) * 2);                \
    float vv = sse_dot(v[0], v[1], v[2], v[0], v[1], v[2]);                                     \
    R C = ((R)vv - (R)r * r) - (R)0.1f;                                                         \
    float disc = (float)((R)B * B - (R)A * C * 4);                                              \
    R t;                                                                                        \
    if (A == 0.0f) t = -(C / (R)B);                                                             \
    else {                                                                                      \
        if (disc < 0.0f) { *tout = 1.0f; return 0; }                                            \
        R inv = (R)1.0f / ((R)A + A), sq = (R)sqrtf(disc);                                      \
        if (X87) sq = sqrt((double)disc);                                                       \
        float t1 = (float)((sq - B) * inv);                                                     \
        R t2 = (-(R)B - sq) * inv;                                                              \
        t = (R)t1 < t2 ? (R)t1 : t2;                                                            \
    }                                                                                           \
    if (t < (R)-0.1f || t > (R)1.1f) { *tout = 1.0f; return 0; }                                \
    if (t > 1) t = 1;                                                                           \
    *tout = (float)t;                                                                           \
    return 1;                                                                                   \
}                                                                                               \
                                                                                                \
static int NAME(const CollTri *tr, const float *start, float r, const float *dir, float *tout,  \
                float *normal)                                                                  \
{                                                                                               \
    const float *v0 = tr->v0, *v1 = tr->v1, *v2 = tr->v2;                                       \
    float e[4] = { v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2], v1[3] - v0[3] };                \
    float g[4] = { v1[0] - v2[0], v1[1] - v2[1], v1[2] - v2[2], v1[3] - v2[3] };                \
    float n[4];                                                                                 \
    n[0] = (float)((R)(float)((R)e[2] * g[1] - (R)e[1] * g[2]) * tr->n[3]);                     \
    n[1] = (float)((R)(float)((R)e[0] * g[2] - (R)e[2] * g[0]) * tr->n[3]);                     \
    n[2] = (float)((R)(float)((R)e[1] * g[0] - (R)e[0] * g[1]) * tr->n[3]);                     \
    n[3] = g[3] * tr->n[3];                                                                     \
    for (int k = 0; k < 4; k++) normal[k] = n[k];                                               \
    float p0[4];                                     /* the leading point of the sphere */      \
    for (int k = 0; k < 4; k++) p0[k] = n[k] * -r + start[k];                                   \
    float d = sse_dot(n[0], n[1], n[2], dir[0], dir[1], dir[2]);                                \
    if (!(d < 0.0f)) { *tout = 1.0f; return 0; }                                                \
    float nv = sse_dot(n[0], n[1], n[2], v0[0], v0[1], v0[2]);                                  \
    float np = sse_dot(n[0], n[1], n[2], p0[0], p0[1], p0[2]);                                  \
    R s0 = (-(R)nv + (R)np) * ((R)-1.0f / (R)d);                                                \
    float s = (float)s0;                                                                        \
    if (s0 < (R)-0.1f) { *tout = 1.0f; return 0; }                                              \
    if (!(s <= 1.1f)) { *tout = 1.0f; return 0; }                                               \
    if (s > 1.0f) s = 1.0f;                                                                     \
    float h[4];                                                                                 \
    h[0] = (float)((R)(float)((R)dir[0] * s) + p0[0]);                                          \
    h[1] = (float)((X87 ? (R)dir[1] * s : (R)(float)((R)dir[1] * s)) + p0[1]);                  \
    h[2] = (float)((X87 ? (R)dir[2] * s : (R)(float)((R)dir[2] * s)) + p0[2]);                  \
    h[3] = (float)((R)(float)((R)dir[3] * s) + p0[3]);                                          \
    const float *va[3] = { v0, v1, v2 }, *vb[3] = { v1, v2, v0 };                               \
    for (int i = 0; i < 3; i++) {                                                               \
        float ed[4], q[3], m[3];                                                                \
        for (int k = 0; k < 4; k++) {                                                           \
            R diff = (R)vb[i][k] - va[i][k];                                                    \
            if (!X87 || i == 0 || i == 2 || k == 0 || k == 3) diff = (R)(float)diff;            \
            ed[k] = (float)(diff * va[i][3]);                                                   \
        }                                                                                       \
        for (int k = 0; k < 3; k++) q[k] = h[k] - va[i][k];                                     \
        m[0] = (float)((R)ed[2] * n[1] - (R)n[2] * ed[1]);                                      \
        m[1] = (float)((R)n[2] * ed[0] - (R)ed[2] * n[0]);                                      \
        m[2] = (float)((R)n[0] * ed[1] - (R)ed[0] * n[1]);                                      \
        R dq = (i == 0 || !X87) ? (R)sse_dot(q[0], q[1], q[2], m[0], m[1], m[2])                \
                                : (R)q[0] * m[0] + (R)q[1] * m[1] + (R)q[2] * m[2];             \
        if (dq <= (R)-0.5f) return EDGE(n, va[i], ed, va[i][3], start, r, dir, tout);           \
    }                                                                                           \
    *tout = s;                                                                                  \
    return 1;                                                                                   \
}

COLLTRI_SPHERE_FN(colltri_sphere_f, sphere_edge_f, float, 0)
COLLTRI_SPHERE_FN(colltri_sphere_x87, sphere_edge_x87, double, 1)

int colltri_sphere(const CollTri *t, const float *start, float r, const float *dir, float *tout,
                   float *normal)
{
    return coll_x87 ? colltri_sphere_x87(t, start, r, dir, tout, normal)
                    : colltri_sphere_f(t, start, r, dir, tout, normal);
}

/* ClWorldCollisionData's sphere test (Xbox 0x459a0): the nearest hit wins */
static void sphere_tri(const CollTri *t, int sector, CollArg *arg)
{
    float s, n[4];
    if (arg->tri_mask & ((const uint8_t *)t)[0x4c]) return;
    if (!colltri_sphere(t, arg->start, arg->radius, arg->dir, &s, n)) return;
    if (arg->flags & 1) {
        if (arg->t <= s) return;
    } else arg->flags |= 1;
    arg->t = s;
    for (int k = 0; k < 4; k++) arg->normal[k] = n[k];
    arg->sector = sector;
    arg->tri = t;
}

/* ClCollision::isSphereCollisionAll (PS2 0x2048d0, Xbox 0x69a30) */
void world_sphere_collision_all(const WorldColl *w, CollArg *arg)
{
    world_coll_begin(arg);
    world_coll_collect(w, w->root, arg);
    world_coll_tris(w, arg, sphere_tri);
    world_coll_objects(arg, WC_SPHERE);
}
