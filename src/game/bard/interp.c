/* The cinematics' key tracks: ClBrxInterpolator (1D / 3D / quaternion keys, linear, eased,
 * Hermite and B-spline) and ClBardSpline (the B-spline through a camera's keys).
 *
 * Written from the PS2 functions (names) and checked against the Xbox (the order of the float
 * operations and what the x87 keeps unrounded follow the Xbox; D below is the x87's extended
 * value, float the stored one). PS2: ClBrxInterpolator 0x231050-0x231ed0, ClBardSpline
 * 0x2a09f0-0x2a1720. Xbox: initialize 0x1ca50, set1d 0x1ca60, set3d 0x1ca90, set4d 0x1cb20,
 * getKeyValue1d 0x1cb50, initializeQuaternion 0x1ccc0, getKeyValue3d 0x1cd00, getKeyValueQuat
 * 0x1cd50, tick1d 0x1cda0, tick3dBSpline 0x1ce60, tickQuaternion 0x1d0c0, tick3d 0x1d440;
 * ClBardSpline initialize 0x1bcd0, setSpline 0x1bd00, getSplinePos 0x1be30,
 * getPointAlongPath 0x1c330; SfSmoothStep 0xf8930.
 */
#include "bard/bard.h"
#include "anim/lip.h"

#include <math.h>
#include <string.h>

typedef double D;

static float kf(const uint8_t *k, int off)
{
    float f;
    memcpy(&f, k + off, 4);
    return f;
}

static int32_t ki(const uint8_t *k, int off)
{
    int32_t v;
    memcpy(&v, k + off, 4);
    return v;
}

/* SfSmoothStep (0xf8930): 0 below lo, 1 from hi on, else (3 - 2 r) r r with r = (x - lo) /
 * (hi - lo), all on the x87 */
D bard_smoothstep(float x, float lo, float hi)
{
    if (x < lo) return 0.0;
    if (!(x < hi)) return 1.0;
    D r = ((D)x - lo) / ((D)hi - lo);
    return ((3.0f - (r + r)) * r) * r;
}

/* ---- ClBardSpline ------------------------------------------------------------------------ */

void bard_spline_init(BardSpline *s)
{
    s->keys = NULL;
    s->count = 0;
    s->res = 0;
    s->total = 0.0f;
    for (int i = 0; i < 32; i++) {
        s->seg[i] = 0.0f;
        s->param[i] = 1.0f;
    }
}

/* setSpline (0x1bd00): the lengths of the first count - 4 segments (count - 1 when fewer than 4
 * keys; each the x87 root of (dz dz + dy dy) + dx dx, summed into the float total) and each
 * segment's start as a share of the total (the running sum kept on the x87) */
void bard_spline_set(BardSpline *s, int count, const uint8_t *keys, int res)
{
    s->res = res;
    s->count = count;
    s->total = 0.0f;
    s->keys = keys;
    for (int i = 0; i < count; i++) {   /* (the Xbox has no bound on count here) */
        s->seg[i] = 0.0f;
        s->param[i] = 1.0f;
    }
    int n = s->count - 4;
    if (n < 0) n = s->count - 1;
    for (int i = 0; i <= n; i++) {
        const uint8_t *a = keys + 0x20 * i, *b = a + 0x20;
        D dx = (D)kf(b, 8) - kf(a, 8), dy = (D)kf(b, 0xc) - kf(a, 0xc), dz = (D)kf(b, 0x10) - kf(a, 0x10);
        D len = sqrt((dz * dz + dy * dy) + dx * dx);
        s->seg[i] = (float)len;
        s->total = (float)(len + s->total);
    }
    D acc = 0.0f;
    for (int i = 0; i <= n; i++) {
        s->param[i] = (float)(acc / s->total);
        acc = acc + s->seg[i];
    }
}

/* the point at w0 k0 + ... (as the x87 adds them, in the order given; the first weight may be
 * the unrounded one for x) */
static void sp_out(float out[4], const uint8_t *k0, D w0x, float w0, const uint8_t *k1, float w1,
                   const uint8_t *k2, float w2, const uint8_t *k3, float w3)
{
    for (int c = 0; c < 3; c++) {
        D a = c == 0 ? w0x : (D)w0;
        D r = a * kf(k0, 8 + 4 * c);
        r = r + (D)w1 * kf(k1, 8 + 4 * c);
        r = r + (D)w2 * kf(k2, 8 + 4 * c);
        r = r + (D)w3 * kf(k3, 8 + 4 * c);
        out[c] = (float)r;
    }
    out[3] = 1.0f;
}

/* getSplinePos (0x1be30): the cubic B-spline of segment seg at t, with the end segments'
 * open-curve weights (0, 1 and count - 5, count - 4 mirrored) */
void bard_spline_pos(const BardSpline *s, float out[4], int seg, float t)
{
    const uint8_t *k = s->keys;
    if (seg == 0) {
        D tt = (D)t * t, ttt = (D)t * tt;
        float w1 = (float)(((1.75f * ttt) - tt * 4.5f) + (D)t * 3.0f);
        D u = 1.0f - (D)t;
        float w0 = (float)(u * u * u);
        float w2 = (float)(((1.5f - (D)t * 0.916666687f) * t) * t);
        D w3d = ttt * 0.166666672f;
        float w3 = (float)w3d;
        sp_out(out, k + 0x60, w3d, w3, k + 0x40, w2, k, w0, k + 0x20, w1);
        return;
    }
    if (seg == 1) {
        D tt = (D)t * t, ttt = (D)t * tt;
        float w1 = (float)((((0.583333313f * ttt) - tt * 1.25f) + (D)t * 0.25f) + 0.583333313f);
        D u = 1.0f - (D)t;
        float w0 = (float)(u * u * u * 0.25f);
        float w2 = (float)((((0.5f - (D)t * 0.5f) * t) + 0.5f) * t + 0.166666672f);
        float w3 = (float)(ttt * 0.166666672f);
        sp_out(out, k + 0x60, w2, w2, k + 0x20, w0, k + 0x40, w1, k + 0x80, w3);
        return;
    }
    const uint8_t *b = k + 0x20 * seg;
    if (seg < 1 || seg >= s->count - 5) {
        if (seg == s->count - 5) {
            D r = 1.0f - (D)t, rr = r * r, rrr = rr * r;
            float r3 = (float)rrr;
            float w1 = (float)((((rrr * 0.583333313f) - rr * 1.25f) + r * 0.25f) + 0.583333313f);
            D v = 1.0f - r;
            float w0 = (float)(v * v * v * 0.25f);
            float w2 = (float)((((0.5f - 0.5f * r) * r) + 0.5f) * r + 0.166666672f);
            D w3d = (D)r3 * 0.166666672f;
            sp_out(out, b, w3d, (float)w3d, b + 0x20, w2, b + 0x60, w0, b + 0x40, w1);
            return;
        }
        if (seg == s->count - 4) {
            D r = 1.0f - (D)t, rr = r * r, rrr = rr * r;
            float r3 = (float)rrr;
            float w1 = (float)(((rrr * 1.75f) - rr * 4.5f) + r * 3.0f);
            D v = 1.0f - r;
            float w0 = (float)(v * v * v);
            float w2 = (float)(((1.5f - 0.916666687f * r) * r) * r);
            D w3d = (D)r3 * 0.166666672f;
            sp_out(out, b, w3d, (float)w3d, b + 0x20, w2, b + 0x60, w0, b + 0x40, w1);
            return;
        }
    }
    D u = 1.0f - (D)t;
    float w0 = (float)(u * u * u * 0.166666672f);
    D tt = (D)t * t, ttt = (D)t * tt;
    float w1 = (float)(((0.5f * ttt) - tt) + 0.666666687f);
    float w2 = (float)((((0.5f - (D)t * 0.5f) * t) + 0.5f) * t + 0.166666672f);
    float w3 = (float)(ttt * 0.166666672f);
    sp_out(out, b + 0x20, w1, w1, b, w0, b + 0x40, w2, b + 0x60, w3);
}

/* getPointAlongPath (0x1c330): the point at the share t of the whole length (t past 0.999999
 * is 1; each segment's end share likewise); fewer than 6 keys: the first key */
void bard_spline_point(const BardSpline *s, float out[4], float t)
{
    const uint8_t *k = s->keys;
    if (s->count >= 6) {
        if (!(t <= 0.999998987f)) t = 1.0f;
        float prev = 0.0f;
        for (int i = 1; i <= s->count - 3; i++) {
            float cur = s->param[i];
            if (!(cur <= 0.999998987f)) cur = 1.0f;
            if (prev < t && t <= cur) {
                bard_spline_pos(s, out, i - 1, (float)(((D)t - prev) / ((D)cur - prev)));
                return;
            }
            prev = cur;
        }
    }
    out[0] = kf(k, 8);
    out[1] = kf(k, 0xc);
    out[2] = kf(k, 0x10);
    out[3] = 1.0f;
}

/* ---- ClBrxInterpolator ------------------------------------------------------------------- */

void bard_interp_init(BrxInterp *it)
{
    memset(it, 0, sizeof *it);
}

void bard_interp_init_quat(BrxInterp *it)
{
    memset(it, 0, sizeof *it);
    it->v[3] = 1.0f;   /* ClQuaternion::identity (0xf8380) */
}

void bard_interp_set1d(BrxInterp *it, int count, const uint8_t *keys)
{
    it->left = (int16_t)(count - 1);
    it->prev = NULL;
    it->cur = keys;
    it->last = NULL;
    it->time = 0.0f;
}

void bard_interp_set4d(BrxInterp *it, int type, int count, const uint8_t *keys)
{
    it->type = (int16_t)type;
    bard_interp_set1d(it, count, keys);
}

/* set3d: also the sum of the key times; a B-spline track (type 5) sets up its spline (one
 * with count - 1 points), or is a Hermite one (3) without a spline */
void bard_interp_set3d(BrxInterp *it, int type, int count, const uint8_t *keys)
{
    it->type = (int16_t)type;
    it->left = (int16_t)(count - 1);
    it->prev = NULL;
    it->cur = keys;
    it->last = NULL;
    it->time = 0.0f;
    it->total = 0.0f;
    if ((int16_t)(count - 1) != -1)
        for (uint32_t i = 0; i < (uint32_t)(it->left + 1); i++) it->total = it->total + kf(keys + 0x20 * i, 4);
    if (type == 5) {
        if (!it->spline) {
            it->type = 3;
            return;
        }
        bard_spline_init(it->spline);
        bard_spline_set(it->spline, it->left, keys, 100);
    }
}

/* the value of the key just passed (or of the last key once the track ended), once */
int bard_interp_key1d(BrxInterp *it, float *out)
{
    if (it->prev == it->last) return 0;
    *out = kf(it->prev ? it->prev : it->last, 8);
    it->last = it->prev;
    return 1;
}

int bard_interp_key3d(BrxInterp *it, float out[4])
{
    if (it->prev == it->last) return 0;
    const uint8_t *k = it->prev ? it->prev : it->last;
    out[0] = kf(k, 8);
    out[1] = kf(k, 0xc);
    out[2] = kf(k, 0x10);
    out[3] = 1.0f;
    it->last = it->prev;
    return 1;
}

int bard_interp_key4d(BrxInterp *it, float out[4])
{
    if (it->prev == it->last) return 0;
    const uint8_t *k = it->prev ? it->prev : it->last;
    for (int c = 0; c < 4; c++) out[c] = kf(k, 8 + 4 * c);
    it->last = it->prev;
    return 1;
}

/* the common step: the time moves on (the comparison with the unrounded sum), passing keys
 * (key times are the lengths of the steps); the value of the key passed is copied (n
 * floats). Returns 0 when there is no step to blend. */
static int advance(BrxInterp *it, float dt, int stride, int n)
{
    D s = (D)dt + it->time;
    it->time = (float)s;
    if (s >= kf(it->cur, 4)) {
        do {
            it->time = it->time - kf(it->cur, 4);
            if (it->left == 0) {
                for (int c = 0; c < n; c++) it->v[c] = kf(it->cur, 8 + 4 * c);
                it->last = it->cur;
                it->cur = NULL;
                it->prev = NULL;
                break;
            }
            it->prev = it->cur;
            it->cur += stride;
            it->left--;
            for (int c = 0; c < n; c++) it->v[c] = kf(it->prev, 8 + 4 * c);
        } while (it->time >= kf(it->cur, 4));
    }
    return it->prev != NULL;
}

void bard_interp_tick1d(BrxInterp *it, float dt)
{
    if (!it->cur) return;
    if (!advance(it, dt, 0xc, 1)) return;
    D t = (D)it->time / kf(it->cur, 4);
    if (ki(it->cur, 0) == 2) t = bard_smoothstep((float)t, 0.0f, 1.0f);
    it->v[0] = kf(it->prev, 8);
    it->v[0] = (float)(((D)kf(it->cur, 8) - kf(it->prev, 8)) * t + it->v[0]);
}

/* the Hermite weights of tick3d / tickQuaternion: t2, t3 rounded, then the four scales */
static void hermite(float t, float s[4])
{
    float t2 = (float)((D)t * t);
    float t3 = (float)(((D)t * t) * t);
    float h3 = (float)((D)t2 * 3.0f), h2 = (float)((D)t3 + t3);
    s[0] = t3 - t2;                                   /* the next key's tangent */
    s[1] = h3 - h2;                                   /* the next key */
    s[2] = (float)(((D)t3 - ((D)t2 + t2)) + t);       /* the last key's tangent */
    s[3] = (float)(((D)h2 - h3) + 1.0f);              /* the last key */
}

static float step_t(const BrxInterp *it)
{
    float t = (float)((D)it->time / kf(it->cur, 4));
    if (ki(it->cur, 0) == 2) t = (float)bard_smoothstep(t, 0.0f, 1.0f);
    return t;
}

/* tick3dBSpline (0x1ce60): along the spline by the share time / total of the path length
 * (+0x08), walking points 0.002 apart (the step halved where it overshoots by 0.0001 or
 * more); past the total time the second-to-last key */
static void tick3d_bspline(BrxInterp *it, float dt)
{
    if (!it->cur) return;
    it->time = (float)((D)dt + it->time);
    if (!(it->time <= it->total)) {
        const uint8_t *k = it->cur + 0x20 * it->left - 0x20;
        it->v[0] = kf(k, 8);
        it->v[1] = kf(k, 0xc);
        it->v[2] = kf(k, 0x10);
        it->prev = NULL;
        it->cur = NULL;
        return;
    }
    float target = (float)(((D)it->time / it->total) * it->path_len);
    float len = 0.0f, prev_len = 0.0f, step = 0.002f, u = 0.002f;
    float p[4], q[4];
    bard_spline_point(it->spline, p, 0.0f);
    if (0.0f < target) {
        while (u < 1.0f) {
            bard_spline_point(it->spline, q, u);
            float d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
            float seg = sqrtf((d[0] * d[0] + d[1] * d[1]) + d[2] * d[2]);
            D nl = (D)seg + len;
            len = (float)nl;
            D base;
            if (!(nl <= target)) {
                if (fabs((D)len - target) < (D)1e-4f)
                    base = 1.0f;
                else {
                    base = (D)u - step;
                    len = prev_len;
                    step = step * 0.5f;
                }
            } else
                base = u;
            u = (float)(base + step);
            memcpy(p, q, sizeof p);
            prev_len = len;
            if (!(len < target)) break;
        }
    }
    it->v[0] = p[0];
    it->v[1] = p[1];
    it->v[2] = p[2];
}

void bard_interp_tick3d(BrxInterp *it, float dt)
{
    if (it->type == 5) {
        tick3d_bspline(it, dt);
        return;
    }
    if (!it->cur) return;
    if (!advance(it, dt, 0x20, 3)) return;
    float t = step_t(it);
    const uint8_t *a = it->prev, *b = it->cur;
    switch (it->type) {
    case 2:
    case 4: {
        D u = 1.0f - (D)t;
        for (int c = 0; c < 3; c++) it->v[c] = (float)(u * kf(a, 8 + 4 * c) + (D)t * kf(b, 8 + 4 * c));
        break;
    }
    case 3:
    case 5: {
        float s[4];
        hermite(t, s);
        for (int c = 0; c < 3; c++) {
            float o1 = s[0] * kf(b, 0x14 + 4 * c), o2 = s[1] * kf(b, 8 + 4 * c);
            float o3 = s[2] * kf(a, 0x14 + 4 * c), o4 = s[3] * kf(a, 8 + 4 * c);
            it->v[c] = o1 + (o2 + (o3 + o4));
        }
        break;
    }
    }
}

/* 0xf84b0: the blend along the shorter way (b turned round when the x87 dot is below 0); the
 * first component with the unrounded 1 - t, the others with it rounded */
static void quat_lerp(const float a[4], const float b[4], float t, float out[4])
{
    D dot = (((D)a[2] * b[2] + (D)a[1] * b[1]) + (D)b[3] * a[3]) + (D)a[0] * b[0];
    float c[4] = { b[0], b[1], b[2], b[3] };
    if (dot < 0.0) {
        c[0] = -c[0]; c[1] = -c[1]; c[2] = -c[2]; c[3] = -c[3];
    }
    D ud = 1.0f - (D)t;
    float u = (float)ud;
    out[0] = (float)(ud * a[0] + (D)c[0] * t);
    for (int i = 1; i < 4; i++) out[i] = (float)((D)u * a[i] + (D)c[i] * t);
}

void bard_interp_tick_quat(BrxInterp *it, float dt)
{
    if (!it->cur) return;
    if (!advance(it, dt, 0x28, 4)) return;
    float t = step_t(it);
    const uint8_t *a = it->prev, *b = it->cur;
    float qa[4], qb[4];
    for (int c = 0; c < 4; c++) {
        qa[c] = kf(a, 8 + 4 * c);
        qb[c] = kf(b, 8 + 4 * c);
    }
    switch (it->type) {
    case 2:
        quat_lerp(qa, qb, t, it->v);
        break;
    case 3:
    case 5: {
        float s[4];
        hermite(t, s);
        for (int c = 0; c < 4; c++) {
            float o1 = s[0] * kf(b, 0x18 + 4 * c), o2 = s[1] * qb[c];
            float o3 = s[2] * kf(a, 0x18 + 4 * c), o4 = s[3] * qa[c];
            it->v[c] = ((o4 + o3) + o2) + o1;
        }
        break;
    }
    case 4: {
        float o[4];
        anim_quat_slerp(o, qa, qb, t);
        memcpy(it->v, o, sizeof o);
        break;
    }
    }
}
