/* ClCameraPath (PS2 0x187180-0x187420; Xbox initialize 0x61280, addPathPoint 0x61360,
 * getPathPoint 0x612c0, getPointAlongPath 0x61340, projectPointToBSpline 0x61320) and its cubic
 * B-spline (Xbox 0x5f4a0 setup, 0x5f5a0 evaluate, 0x5fac0 nearest point, 0x5feb0 point at a
 * parameter, 0x5ffa0 clear), ClCameraPlane::initialize (0x61460), and the two B-spline solvers
 * (ConstrainedToBSpline 0x63bc0, ClampedToBSpline 0x657e0).
 *
 * The spline is a uniform cubic B-spline over the path's points with clamped ends: the first
 * two and the last two segments have their own basis functions. Arithmetic as the Xbox: x87 in
 * double, rounded where it stores a float; squared distances in single-precision SSE.
 */
#include "camera.h"
#include "world/object.h"

#include <math.h>
#include <string.h>

typedef double D;

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

/* getPathPoint (0x612c0) outside 0..31 answers (0, 0, 0, 1) */
static const float zero4[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* the SSE squared length of a - b (x, y, z; the difference stored as floats) */
static float dist2(const float a[4], const float b[4])
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    float x = dx * dx, y = dy * dy, z = dz * dz;
    return (x + y) + z;
}

/* ---- the spline --------------------------------------------------------------------------- */

static void spline_clear(CamSpline *s)                                     /* 0x5ffa0 */
{
    s->n = 0;
    s->pts = NULL;
    s->k = 0;
    s->total = 0.0f;
    for (int i = 0; i < 32; i++) {
        s->len[i] = 0.0f;
        s->param[i] = 1.0f;
    }
}

/* 0x5f4a0: n points, k steps a segment; the segment lengths (point to point, the first n - 3)
 * and each one's start as a fraction of the total */
static void spline_setup(CamSpline *s, uint32_t n, const float (*pts)[4], int32_t k)
{
    s->n = n;
    s->pts = pts;
    s->k = k;
    s->total = 0.0f;
    int m = (int)n - 4;
    if (m < 0) m = (int)n - 1;
    if (m >= 0)
        for (int j = 0; j <= m && j < 32; j++) {
            D l = sqrt((D)dist2(pts[j + 1], pts[j]));
            s->len[j] = (float)l;
            s->total = (float)(l + s->total);
        }
    D acc = 0.0;
    for (int j = 0; j <= m && j < 32; j++) {
        s->param[j] = (float)(acc / s->total);
        acc += s->len[j];
    }
}

/* 0x5f5a0: the point at u (0..1) along segment i (points i .. i + 3) */
void cam_spline_eval(const CamSpline *s, uint32_t i, float u, float out[4])
{
    const float (*P)[4] = s->pts;
    /* (a 32-bit index: the nearest-point search can ask for segment -1, and the Xbox then reads
     * the 16 bytes before the path - the module's last plane corner, as the port does too) */
    int32_t si = (int32_t)i;
    D x, y, z;
    if (i == 0) {
        D u2 = (D)u * u, u3 = (D)u * u2;
        float b1 = (float)((1.75f * u3 - u2 * 4.5f) + (D)u * 3.0f);
        D v = 1.0 - (D)u;
        float b0 = (float)(v * v * v);
        float b2 = (float)((1.5f - (D)u * 0.916666687f) * u * u);
        float b3 = (float)(u3 * 0.166666672f);
        x = (((D)P[3][0] * b3 + (D)P[2][0] * b2) + (D)P[1][0] * b1) + (D)b0 * P[0][0];
        y = (((D)P[3][1] * b3 + (D)P[2][1] * b2) + (D)P[0][1] * b0) + (D)P[1][1] * b1;
        z = (((D)P[3][2] * b3 + (D)P[2][2] * b2) + (D)P[0][2] * b0) + (D)P[1][2] * b1;
    } else if (i == 1) {
        D u2 = (D)u * u, u3 = (D)u * u2;
        float ba = (float)(((0.583333313f * u3 - u2 * 1.25f) + (D)u * 0.25f) + 0.583333313f);
        D v = 1.0 - (D)u;
        float bb = (float)(v * v * v * 0.25f);
        float bc = (float)((((0.5f - (D)u * 0.5f) * u + 0.5f) * u) + 0.166666672f);
        float bd = (float)(u3 * 0.166666672f);
        x = (((D)P[3][0] * bc + (D)P[4][0] * bd) + (D)P[2][0] * ba) + (D)bb * P[1][0];
        y = (((D)P[3][1] * bc + (D)P[1][1] * bb) + (D)P[2][1] * ba) + (D)P[4][1] * bd;
        z = (((D)P[3][2] * bc + (D)P[1][2] * bb) + (D)P[2][2] * ba) + (D)P[4][2] * bd;
    } else if (i >= s->n - 5u && i == s->n - 5u) {
        D w = 1.0 - (D)u, w2 = w * w, w3 = w * w2;
        float w3f = (float)w3;
        float ba = (float)(((w3 * 0.583333313f - w2 * 1.25f) + w * 0.25f) + 0.583333313f);
        D v = 1.0 - w;
        float bb = (float)(v * v * v * 0.25f);
        float bc = (float)((((0.5f - 0.5f * w) * w + 0.5f) * w) + 0.166666672f);
        float bd = (float)((D)w3f * 0.166666672f);
        const float *p0 = P[si], *p1 = P[si + 1], *p2 = P[si + 2], *p3 = P[si + 3];
        x = (((D)p3[0] * bb + (D)p2[0] * ba) + (D)p1[0] * bc) + (D)bd * p0[0];
        y = (((D)p1[1] * bc + (D)p3[1] * bb) + (D)p2[1] * ba) + (D)p0[1] * bd;
        z = (((D)p1[2] * bc + (D)p3[2] * bb) + (D)p2[2] * ba) + (D)p0[2] * bd;
    } else if (i >= s->n - 5u && i == s->n - 4u) {
        D w = 1.0 - (D)u, w2 = w * w, w3 = w * w2;
        float w3f = (float)w3;
        float ba = (float)((w3 * 1.75f - w2 * 4.5f) + w * 3.0f);
        D v = 1.0 - w;
        float bb = (float)(v * v * v);
        float bc = (float)((1.5f - 0.916666687f * w) * w * w);
        float bd = (float)((D)w3f * 0.166666672f);
        const float *p0 = P[si], *p1 = P[si + 1], *p2 = P[si + 2], *p3 = P[si + 3];
        x = (((D)p3[0] * bb + (D)p2[0] * ba) + (D)p1[0] * bc) + (D)bd * p0[0];
        y = (((D)p0[1] * bd + (D)p1[1] * bc) + (D)p3[1] * bb) + (D)p2[1] * ba;
        z = (((D)p0[2] * bd + (D)p1[2] * bc) + (D)p3[2] * bb) + (D)p2[2] * ba;
    } else {
        D w = 1.0 - (D)u;
        float bb = (float)(w * w * w * 0.166666672f);
        float bc = (float)((((0.5f - (D)u * 0.5f) * u + 0.5f) * u) + 0.166666672f);
        D u2 = (D)u * u, u3 = (D)u * u2;
        float ba = (float)((0.5f * u3 - u2) + 0.666666687f);
        float bd = (float)(u3 * 0.166666672f);
        const float *p0 = P[si], *p1 = P[si + 1], *p2 = P[si + 2], *p3 = P[si + 3];
        x = (((D)p2[0] * bc + (D)p3[0] * bd) + (D)p1[0] * ba) + (D)bb * p0[0];
        y = (((D)p1[1] * ba + (D)p0[1] * bb) + (D)p2[1] * bc) + (D)p3[1] * bd;
        z = (((D)p1[2] * ba + (D)p0[2] * bb) + (D)p2[2] * bc) + (D)p3[2] * bd;
    }
    out[3] = 1.0f;
    out[0] = (float)x;
    out[1] = (float)y;
    out[2] = (float)z;
}

/* 0x5fac0: the point of the spline nearest q - by the nearest control point's neighbouring
 * segments at 1 / k steps, then 1 / (10 k) steps within half a segment either side (into the
 * next or previous segment); fewer than 6 points: the first one */
void cam_spline_nearest(const CamSpline *s, const float q[4], float out[4])
{
    if (s->n < 6) {
        v4cpy(out, s->pts[0]);
        return;
    }
    uint32_t bi = 0xffffffffu;
    float best = 999999.0f;
    for (uint32_t i = 0; i < s->n; i++) {
        float d = dist2(s->pts[i], q);
        if (d < best) {
            best = d;
            bi = i;
        }
    }
    /* (unsigned, as on the Xbox: with the nearest control point the first or second, lo wraps
     * to the last segment, the first pass runs no steps and the second starts from the stack's
     * left-over "best parameter" - taken as 0 here) */
    uint32_t lo = bi - 2, hi = bi + 1, last = s->n - 4;
    if (lo > last) lo = last;
    if (hi > last) hi = last;
    float step = (float)(1.0 / (D)(uint32_t)s->k);
    best = 999999.0f;
    float res[4], bt = 0.0f;
    v4cpy(res, s->pts[lo]);
    for (uint32_t i = lo; i <= hi; i++) {
        float t = 0.0f;
        do {
            float pt[4];
            cam_spline_eval(s, i, t, pt);
            float d = dist2(q, pt);
            if (d < best) {
                best = d;
                v4cpy(res, pt);
                bt = t;
                bi = i;
            }
            t = t + step;
        } while (t < 1.0f);
    }
    float t = bt - 0.5f, end = bt + 0.5f;
    best = 999999.0f;
    float step2 = (float)(1.0 / ((D)(uint32_t)s->k * 10.0f));
    while (t < end) {
        float u = t;
        uint32_t seg = bi;
        if (t < 0.0f) {
            u = t + 1.0f;
            seg = bi - 1;
        } else if (t > 0.999989986f) {
            u = t - 1.0f;
            seg = bi + 1;
        }
        float pt[4];
        cam_spline_eval(s, seg, u, pt);
        float d = dist2(q, pt);
        if (d < best) {
            best = d;
            v4cpy(res, pt);
        }
        t = t + step2;
    }
    v4cpy(out, res);
}

/* ---- ClCameraPath / ClCameraPlane ---------------------------------------------------------- */

void cam_path_initialize(CamPath *p)                                       /* 0x61280 */
{
    for (int i = 0; i < 32; i++) {
        p->pts[i][0] = p->pts[i][1] = p->pts[i][2] = 0.0f;
        p->pts[i][3] = 1.0f;
    }
    p->count = 0;
    p->spline.n = 0;
    p->spline.pts = NULL;
    p->spline.k = 0;
    p->spline.total = 0.0f;
    for (int i = 0; i < 32; i++) {
        p->spline.len[i] = 0.0f;
        p->spline.param[i] = 1.0f;
    }
}

void cam_path_add_point(CamPath *p, const float pt[4])                     /* 0x61360 */
{
    if (p->count >= 32) return;
    v4cpy(p->pts[p->count++], pt);
    spline_clear(&p->spline);
    spline_setup(&p->spline, (uint32_t)p->count, (const float (*)[4])p->pts, 5);
}

void cam_plane_initialize(CamPlane *pl)                                    /* 0x61460 */
{
    for (int i = 0; i < 4; i++) {
        pl->corner[i][0] = pl->corner[i][1] = pl->corner[i][2] = 0.0f;
        pl->corner[i][3] = 1.0f;
    }
}

/* ---- the solvers ---------------------------------------------------------------------------- */

/* ConstrainedToBSpline (0x63bc0): the camera eases a fifth of the way to the nearest point of
 * the module's first path; returns 1 even when it does nothing (no path) */
int cam_solve_constrained_to_bspline(const float pos[4], const float target[4], float out_pos[4],
                                     float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    if (m->path[0].count <= 0) return 1;
    float n[4];
    cam_spline_nearest(&m->path[0].spline, pos, n);
    cam_vector_lerp(pos, n, 0.200000003f, out_pos);
    v4cpy(out_target, target);
    return 1;
}

/* ClampedToBSpline (0x657e0): no path at all - the camera 20 out along the line from the
 * look-at point, then that point's direction times 30, at a height of 12 */
int cam_solve_clamped_to_bspline(const float pos[4], const float target[4], float out_pos[4],
                                 float out_target[4], float dt, CamModule *m)
{
    (void)dt; (void)m;
    float d[4];
    for (int i = 0; i < 4; i++) d[i] = pos[i] - target[i];
    cam_normalize3_d3dx(d);
    float e[4];
    for (int i = 0; i < 4; i++) {
        d[i] = d[i] * 20.0f;
        e[i] = d[i] + target[i];
    }
    cam_normalize3_d3dx(e);
    out_pos[0] = e[0] * 30.0f;
    out_pos[1] = e[1] * 30.0f;
    out_pos[3] = e[3] * 30.0f;
    out_pos[2] = 12.0f;
    v4cpy(out_target, target);
    return 1;
}

/* ---- the plane: constrainPointToQuad 0x62030, planeTraversalRatio 0x614d0 ------------------ */

static void sub4(float o[4], const float a[4], const float b[4])
{
    for (int k = 0; k < 4; k++) o[k] = a[k] - b[k];
}

/* the SSE dot of x, y, z: (a0 b0 + a1 b1) + a2 b2 */
static float sdot(const float a[4], const float b[4])
{
    float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    return (x + y) + z;
}

/* one edge's case: the nearest point of edge c0 -> c1 to q (cosv = the edge direction . the
 * direction to q, v = q - c0): the far corner when the projection is longer than the edge,
 * else c0 + the edge direction x (|v| cosv) */
static void quad_edge(const float c0[4], const float c1[4], const float e[4], const float n[4],
                      const float v[4], float cosv, float out[4])
{
    float el = sdot(e, e);
    float w[4];
    for (int k = 0; k < 4; k++) w[k] = cosv * v[k];
    float wl = sdot(w, w);
    if (el < wl) {
        v4cpy(out, c1);
        return;
    }
    float s = (float)(sqrt((D)sdot(v, v)) * cosv);
    for (int k = 0; k < 4; k++) out[k] = c0[k] + s * n[k];
}

/* constrainPointToQuad (0x62030): the point of the quad a -> b -> c -> d nearest q - inside
 * (by the four side tests) q projected onto the quad's plane, else the nearest point of the
 * edge q lies beside (or that edge's far corner) */
void cam_constrain_to_quad(const float q[4], const float a[4], const float b[4], const float c[4],
                           const float d[4], float out[4])
{
    float e1[4], e2[4], e3[4], e4[4], n1[4], n2[4], n3[4], n4[4];
    sub4(e1, b, a);
    sub4(e2, c, b);
    sub4(e3, d, c);
    sub4(e4, a, d);
    v4cpy(n1, e1); cam_normalize3_d3dx(n1);
    v4cpy(n2, e2); cam_normalize3_d3dx(n2);
    v4cpy(n3, e3); cam_normalize3_d3dx(n3);
    v4cpy(n4, e4); cam_normalize3_d3dx(n4);
    float v1[4], v2[4], v3[4], v4[4], u1[4], u2[4], u3[4], u4[4];
    sub4(v1, q, a);
    sub4(v2, q, b);
    sub4(v3, q, c);
    sub4(v4, q, d);
    v4cpy(u1, v1); cam_normalize3_d3dx(u1);
    v4cpy(u2, v2); cam_normalize3_d3dx(u2);
    v4cpy(u3, v3); cam_normalize3_d3dx(u3);
    v4cpy(u4, v4); cam_normalize3_d3dx(u4);
    /* the plane's normal (c - a) x e1, and q projected onto it (c - a's x, and its z in the
     * first component, as the x87 holds them; elsewhere the stored floats) */
    D cax = (D)c[0] - a[0], caz_x87 = (D)c[2] - a[2];
    float cay = c[1] - a[1], caz = (float)caz_x87;
    float nn[4];
    nn[0] = (float)(caz_x87 * e1[1] - (D)cay * e1[2]);
    nn[1] = (float)((D)e1[2] * cax - (D)caz * e1[0]);
    nn[2] = (float)((D)cay * e1[0] - (D)e1[1] * cax);
    nn[3] = 0.0f;
    cam_normalize3_d3dx(nn);
    float dist = sdot(v1, nn);
    const float k = -1.0f;   /* (0x170334) */
    D pxk = (D)nn[0] * k, pyk = (D)nn[1] * k;
    float pzk = nn[2] * k, pwk = nn[3] * k;
    float px = (float)(pxk * dist);
    D py = pyk * dist, pz = (D)pzk * dist;
    float pw = pwk * dist;
    float r[4];
    r[0] = px + q[0];
    r[1] = (float)(py + q[1]);
    r[2] = (float)(pz + q[2]);
    r[3] = pw + q[3];
    float d1 = sdot(n1, u1), d2 = sdot(u2, n2), d3 = sdot(n3, u3), d4 = sdot(n4, u4);
    if (d1 >= 0.0f && d2 < 0.0f) quad_edge(a, b, e1, n1, v1, d1, out);
    else if (d2 >= 0.0f && d3 < 0.0f) quad_edge(b, c, e2, n2, v2, d2, out);
    else if (d3 >= 0.0f && d4 < 0.0f) quad_edge(c, d, e3, n3, v3, d3, out);
    else if (d4 >= 0.0f && d1 < 0.0f) quad_edge(d, a, e4, n4, v4, d4, out);
    else v4cpy(out, r);
}

/* planeTraversalRatio (0x614d0): q constrained to the plane, then how far along the edge
 * corner 0 -> corner 1 it lies (measured back from corner 1) over the edge's length */
float cam_plane_ratio(const CamPlane *pl, const float q[4])
{
    const float (*c)[4] = (const float (*)[4])pl->corner;
    float pq[4];
    cam_constrain_to_quad(q, c[0], c[1], c[2], c[3], pq);
    float e[4], en[4], g[4], gn[4];
    sub4(e, c[1], c[0]);
    v4cpy(en, e);
    cam_normalize3_d3dx(en);
    sub4(g, c[1], pq);
    v4cpy(gn, g);
    cam_normalize3_d3dx(gn);
    float cs = sdot(gn, en);
    D proj = sqrt((D)sdot(g, g)) * cs;
    float h[4];
    for (int k = 0; k < 4; k++) h[k] = (float)((D)en[k] * proj);
    return (float)(sqrt((D)sdot(h, h)) / sqrt((D)sdot(e, e)));
}

/* the spline's point at t (0..1 of its length; 0x5feb0, getPointAlongPath 0x61340) */
void cam_spline_at(const CamSpline *s, float t, float out[4])
{
    if (s->n < 6) {
        v4cpy(out, s->pts[0]);
        return;
    }
    if (t > 0.999998987f) t = 1.0f;
    float prev = 0.0f;
    uint32_t m = s->n - 3;
    for (uint32_t j = 1; j <= m; j++) {
        float cur = s->param[j];
        if (cur > 0.999998987f) cur = 1.0f;
        if (prev < t && t <= cur) {
            cam_spline_eval(s, j - 1, (float)(((D)t - prev) / ((D)cur - prev)), out);
            return;
        }
        prev = cur;
    }
    v4cpy(out, s->pts[0]);
}

/* ---- the plane / tread solvers -------------------------------------------------------------- */

/* ConstrainedToQuad (0x63ae0): the camera kept on the module's quad */
int cam_solve_constrained_to_quad(const float pos[4], const float target[4], float out_pos[4],
                                  float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    float c[4][4];
    memcpy(c, m->plane.corner, sizeof c);
    cam_constrain_to_quad(pos, c[0], c[1], c[2], c[3], out_pos);
    v4cpy(out_target, target);
    return 1;
}

static float tread_ratio(const CamModule *m)
{
    const Obj *pl = camera_player;
    float q[4] = { pl->pos.x, pl->pos.y, pl->pos.z, 1.0f };
    return cam_plane_ratio(&m->plane, q);
}

/* Tread (0x63cf0): the camera at the point of the second path as far along as the player is
 * across the module's plane */
int cam_solve_tread(const float pos[4], const float target[4], float out_pos[4],
                    float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)dt;
    float r = tread_ratio(m), p[4];
    cam_spline_at(&m->path[1].spline, r, p);
    v4cpy(out_pos, p);
    v4cpy(out_target, target);
    return 1;
}

/* DoubleTread (0x63db0): the same for the camera (second path) and the look-at point (third) */
int cam_solve_double_tread(const float pos[4], const float target[4], float out_pos[4],
                           float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target; (void)dt;
    float r = tread_ratio(m), p[4];
    cam_spline_at(&m->path[1].spline, r, p);
    v4cpy(out_pos, p);
    cam_spline_at(&m->path[2].spline, r, p);
    v4cpy(out_target, p);
    return 1;
}

static float len3sse(const float a[4], const float b[4])
{
    float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    return cam_len3(d);
}

static const float *path_last(const CamPath *p)   /* getPathPoint(count - 1), 0x612c0 */
{
    int i = p->count - 1;
    return i >= 0 && i < 32 ? p->pts[i] : zero4;
}

/* DoubleTreadTimed (0x63e90): both paths run through by the module's timer over its duration
 * (the camera eased toward them by dt); at their ends (99.99 % of the time gone and both within
 * 0.01 together) the view ends: duration 0, message 0xb to the module's camera object,
 * terminated */
int cam_solve_double_tread_timed(const float pos[4], const float target[4], float out_pos[4],
                                 float out_target[4], float dt, CamModule *m)
{
    if (m->terminated) return 0;
    float f = m->timer / m->duration;
    float a[4], b[4];
    cam_spline_at(&m->path[1].spline, f, a);
    cam_spline_at(&m->path[2].spline, f, b);
    if (m->timer == 0.0f) {
        v4cpy(out_pos, a);
        v4cpy(out_target, b);
    } else {
        cam_vector_lerp(pos, a, dt, out_pos);
        cam_vector_lerp(target, b, dt, out_target);
        float l2 = len3sse(out_target, path_last(&m->path[2]));
        float l1 = len3sse(out_pos, path_last(&m->path[1]));
        if (!(f < 0.999899983f) && (D)l2 + l1 < 0.00999999978f) {
            m->duration = 0.0f;
            if (camera_hooks.camera_message) camera_hooks.camera_message(m->owner, 0xb);
            m->terminated = 1;
        }
    }
    m->timer = dt + m->timer;
    return 1;
}
