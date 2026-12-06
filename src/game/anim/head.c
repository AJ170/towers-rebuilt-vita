/* Head tracking (see head.h). Written from the PS2 functions and checked against the Xbox.
 * The arithmetic follows the Xbox, which keeps x87 precision between float stores: products
 * of two floats are exact in double, so most steps are worked out in double and rounded
 * where the original stores a float. */
#include "anim/head.h"
#include "anim/figure.h"

#include <math.h>
#include <string.h>

/* The Xbox's degrees -> radians factor, set at start-up (0x109930) as float pi times
 * float 1/180: one bit above the nearest float to pi/180. */
#define DEG ((float)((double)3.14159265358979323846f * (double)(1.0f / 180.0f)))

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

const struct AnimHeadInfo *anim_set_head_info(const uint8_t *set)
{
    const uint8_t *p = set + rd32(set + 8);
    p += rd32(p + 0x14);
    uint32_t o = rd32(p + 0x38);
    return o ? (const struct AnimHeadInfo *)(p + o) : NULL;
}

int anim_figure_can_head_track(const struct AnimFigure *f, int anim)
{
    if (!f->head_allowed || f->head_frozen || (anim & 0x8000)) return 0;
    if (!anim_set_head_info(f->set)) return 0;
    uint32_t o = rd32(f->set + rd32(f->set + 0x10) + 4 * (uint32_t)anim);
    if (!o) return 0;   /* the original would read the set's header here; never reached */
    return f->set[o + 0x3d] != 0;
}

/* a x b (Xbox 0x1d840), w = 0 */
static void cross(float o[4], const float a[4], const float b[4])
{
    float x = (float)((double)b[2] * a[1] - (double)a[2] * b[1]);
    float y = (float)((double)a[2] * b[0] - (double)b[2] * a[0]);
    float z = (float)((double)a[0] * b[1] - (double)b[0] * a[1]);
    o[0] = x; o[1] = y; o[2] = z; o[3] = 0.0f;
}

/* 3-component normalise (Xbox 0xff0c2): unchanged when the length is 1 within 1e-5,
 * zero when it is tiny. */
static void normalize3(float v[4])
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];   /* single precision (SSE) */
    double d = (double)l2 - 1.0;
    if (d >= (double)-1e-5f && d <= (double)1e-5f) return;
    if (l2 <= 1e-10f) {
        v[0] = v[1] = v[2] = 0.0f;
        return;
    }
    float inv = (float)(1.0 / (double)(float)sqrt(l2));
    v[0] = (float)((double)inv * v[0]);
    v[1] = (float)((double)inv * v[1]);
    v[2] = (float)((double)inv * v[2]);
}

/* rigid inverse (Xbox 0x27a30): transposed rotation, translation -t R^T */
static void rigid_inverse(float m[16])
{
    float r[16] = {
        m[0], m[4], m[8], 0.0f,
        m[1], m[5], m[9], 0.0f,
        m[2], m[6], m[10], 0.0f,
        (float)-((double)m[12] * m[0] + (double)m[14] * m[2] + (double)m[13] * m[1]),
        (float)-((double)m[14] * m[6] + (double)m[5] * m[13] + (double)m[12] * m[4]),
        (float)-((double)m[12] * m[8] + (double)m[13] * m[9] + (double)m[10] * m[14]),
        1.0f,
    };
    memcpy(m, r, sizeof r);
}

int anim_head_aim(const struct AnimFigure *f, const float parent[16], const float inv_bind[16],
                  const float target[4], float q[4])
{
    const struct AnimHeadInfo *h = anim_set_head_info(f->set);
    if (!h) return 0;
    const float *pos = f->head_pos;
    float d[4], r0[4], r1[4], r2[4];
    int fw = h->forward, up = h->up, toward = fw < 3, axis = fw % 3;
    if (fw > 5) return 0;
    for (int i = 0; i < 4; i++)
        d[i] = toward ? target[i] - pos[i] : pos[i] - target[i];
    /* the "up" helper is always world z, +1 or -1 */
    float zs = up < 3 ? 1.0f : -1.0f;
    float zv[4] = { 0.0f, 0.0f, zs, 1.0f };
    int ua = up % 3;
    if (up > 5 || ua == axis) return 0;   /* the original uses unset vectors here */
    if (axis == 0) {
        r0[0] = d[0]; r0[1] = d[1]; r0[2] = d[2]; r0[3] = d[3];
        if (ua == 1) {          /* z axis = d x up, y = z x d */
            float zz[4] = { 0.0f, 0.0f, zs, 0.0f };
            cross(r2, d, zz);
            cross(r1, r2, d);
        } else {                /* y = up x d, z = d x y */
            cross(r1, zv, d);
            cross(r2, d, r1);
        }
    } else if (axis == 1) {
        r1[0] = d[0]; r1[1] = d[1]; r1[2] = d[2]; r1[3] = d[3];
        if (ua == 0) {          /* z = up x d, x = d x z */
            cross(r2, zv, d);
            cross(r0, d, r2);
        } else {                /* x = d x up, z = x x d */
            cross(r0, d, zv);
            cross(r2, r0, d);
        }
    } else {
        r2[0] = d[0]; r2[1] = d[1]; r2[2] = d[2]; r2[3] = d[3];
        if (ua == 0) {          /* y = up x d, x = d x y */
            cross(r1, zv, d);
            cross(r0, d, r1);
        } else {                /* x = up x d, y = d x x */
            cross(r0, zv, d);
            cross(r1, d, r0);
        }
    }
    normalize3(r0);
    normalize3(r1);
    normalize3(r2);
    float m[16] = {
        r0[0], r0[1], r0[2], 0.0f,
        r1[0], r1[1], r1[2], 0.0f,
        r2[0], r2[1], r2[2], 0.0f,
        pos[0], pos[1], pos[2], 1.0f,
    };
    float w[16], p[16];
    memcpy(w, f->world, sizeof w);
    memcpy(p, parent, sizeof p);
    rigid_inverse(w);
    rigid_inverse(p);
    anim_mat_mul(m, m, w);
    anim_mat_mul(m, m, p);
    anim_mat_mul(m, m, inv_bind);
    float hq[4];
    anim_quat_from_matrix(hq, m);

    /* angle and axis (Xbox 0xf7fa0), then the axis scaled by the angle */
    double a2 = 2.0 * acos((double)hq[3]);
    float angle = (float)a2;
    float ax[3];
    if (a2 == 0.0 || (hq[0] == 0.0f && hq[1] == 0.0f && hq[2] == 0.0f)) {
        ax[0] = ax[1] = 0.0f;
        ax[2] = 1.0f;
        if (a2 != 0.0) angle = 0.0f;
    } else {
        float inv = (float)(1.0 / sqrt((double)hq[2] * hq[2] + (double)hq[1] * hq[1] +
                                       (double)hq[0] * hq[0]));
        ax[0] = hq[0] * inv;
        ax[1] = inv * hq[1];
        ax[2] = inv * hq[2];
    }
    float v[3] = { ax[0] * angle, ax[1] * angle, ax[2] * angle };
    /* the x and y limits are rounded to floats first, the z ones compared unrounded */
    for (int i = 0; i < 3; i++) {
        double lo = (double)DEG * h->min[i], hi = (double)DEG * h->max[i];
        if (i < 2) {
            lo = (float)lo;
            hi = (float)hi;
        }
        if (!(v[i] <= hi && lo <= v[i])) return 0;
    }
    /* inside the limits: clamp to +-90 degrees around x, +-60 around y and z (the upper
     * x and z bounds compared unrounded, the rest as floats) */
    for (int i = 0; i < 3; i++) {
        double hi = (double)DEG * (i == 0 ? 90.0f : 60.0f);
        float lo = (float)((double)DEG * (i == 0 ? -90.0f : -60.0f));
        double hic = i == 1 ? (double)(float)hi : hi;
        if (!(v[i] <= hic)) v[i] = (float)hi;
        else if (v[i] < lo) v[i] = lo;
    }
    float turn = 1.0f;   /* sic: the clamped vector is used as the axis of a 1-radian turn */
    if (v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f) {
        v[2] = 1.0f;
        turn = 0.0f;
    }
    double sn = sin((double)turn * 0.5);
    q[0] = (float)(sn * v[0]);
    q[1] = (float)((double)v[1] * sn);
    q[2] = (float)((double)v[2] * sn);
    q[3] = (float)cos((double)turn * 0.5);
    anim_quat_normalize(q);
    return 1;
}

void anim_head_limit(const struct AnimFigure *f, float q[4], float dt)
{
    if (f->head_frozen || dt == 0.0f) return;
    const struct AnimHeadInfo *h = anim_set_head_info(f->set);
    const float *a = f->head_prev;
    double s = 0.0;
    for (int i = 0; i < 4; i++) s += ((double)q[i] - a[i]) * ((double)q[i] - a[i]);
    float rate = (float)(sqrt(s) / dt);
    if (!(h->max_rate < rate)) return;
    float t = (float)((double)h->max_rate / rate);
    /* sign-corrected linear blend from the last rotation (Xbox 0xf84b0) */
    float dot = (float)((double)a[0] * q[0] + (double)q[3] * a[3] + (double)a[1] * q[1] +
                        (double)a[2] * q[2]);
    float b[4] = { q[0], q[1], q[2], q[3] };
    if (!(dot >= 0.0f)) {
        b[0] = -b[0]; b[1] = -b[1]; b[2] = -b[2]; b[3] = -b[3];
    }
    float u = 1.0f - t;
    for (int i = 0; i < 4; i++) q[i] = (float)((double)b[i] * t + (double)u * a[i]);
}

void anim_head_rotation(struct AnimFigure *f, int bone, const float (*skin)[16], float q[4])
{
    if (!f->head_allowed || !anim_set_head_info(f->set)) return;
    uint32_t n = 0;
    const uint32_t *hb = anim_set_bone_index(f->set, 8, &n);
    if (!hb || hb[0] != (uint32_t)bone) return;
    struct AnimState *a = &f->st[0], *b = &f->st[1];
    if (anim_figure_can_head_track(f, a->anim) || anim_figure_can_head_track(f, b->anim)) {
        float target[4];
        if (f->head_target && f->head_target(f, target)) {
            const uint8_t *sk = f->set + rd32(f->set + 8);
            const uint8_t *parents = sk + rd32(sk + 0x10);
            const float *bones = (const float *)(sk + rd32(sk + 0xc));
            anim_head_aim(f, skin[parents[bone]], bones + 32 * bone, target, q);
        }
    }
    float dt = (float)(a->time - a->prev_time);
    if (dt == 0.0f && f->states > 1) dt = (float)(b->time - b->prev_time);
    anim_head_limit(f, q, dt);
    anim_quat_normalize(q);
    memcpy(f->head_prev, q, sizeof f->head_prev);
}

void anim_back_recoil(const struct AnimFigure *f, int bone, float q[4])
{
    if (!f->head_allowed || !f->recoil) return;
    uint32_t n = 0;
    const uint32_t *bb = anim_set_bone_index(f->set, 6, &n);
    if (!bb || bb[0] != (uint32_t)bone) return;
    anim_quat_mul(q, f->recoil);
}
