/* Posing a skeleton (see pose.h). Written from the PS2 templates and checked against the
 * Xbox generic per-bone functions and hierarchy. */
#include "anim/pose.h"
#include "anim/keys.h"

#include <math.h>
#include <string.h>

void anim_quat_nlerp(float out[4], const float a[4], const float b[4], float w)
{
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    if (a[3] * bw + a[2] * bz + a[0] * bx + a[1] * by < 0.0f) {
        bx = -bx; by = -by; bz = -bz; bw = -bw;
    }
    float v = 1.0f - w;
    float x = w * bx + v * a[0];
    float y = w * by + v * a[1];
    float z = w * bz + v * a[2];
    float s = w * bw + v * a[3];
    float inv = 1.0f / sqrtf(s * s + z * z + y * y + x * x);
    out[0] = x * inv;
    out[1] = y * inv;
    out[2] = z * inv;
    out[3] = s * inv;
}

static void sample_rotation(float q[4], struct AnimState *s, int bone, int loop, int reverse)
{
    struct AnimStream *st = &s->streams[bone];
    if (!st->rot_keys) {
        q[0] = q[1] = q[2] = 0.0f;
        q[3] = 1.0f;
        return;
    }
    /* The rotation sampler has no reverse search; the flag only exists in the Xbox call. */
    (void)reverse;
    anim_sample_quat(q, (uint16_t)s->time, s->end_time, st->rot_keys, st->rot_count, loop,
                     &st->rot_cursor);
}

/* 0 when the bone has no keys at all (the original tests rot_keys + rot_count * 8). */
static int sample_translation(float t[3], struct AnimState *s, int bone, int loop, int reverse)
{
    struct AnimStream *st = &s->streams[bone];
    if (!st->rot_keys) return 0;
    anim_sample_trans(t, (uint16_t)s->time, s->end_time, st->rot_keys + 4 * st->rot_count,
                      st->trans_count, loop, &st->trans_cursor, reverse);
    return 1;
}

/* The attack twist: q's matrix turned about one axis, back to a quaternion. */
static void twist(float q[4], int axis, float angle)
{
    float m[16], r[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    anim_quat_to_matrix(m, q);
    if (axis >= 0 && axis <= 5) {
        float a = (axis == 2 || axis == 3 || axis == 4) ? -angle : angle;
        float c = (float)cos((double)a), s = (float)sin((double)a);
        switch (axis % 3) {
        case 0:   /* Xbox 0x24030 */
            r[5] = c; r[6] = s; r[9] = -s; r[10] = c;
            break;
        case 1:   /* 0x2b590 */
            r[0] = c; r[2] = -s; r[8] = s; r[10] = c;
            break;
        default:  /* 0x2b680 */
            r[0] = c; r[1] = s; r[4] = -s; r[5] = c;
            break;
        }
        anim_mat_mul(m, m, r);
    }
    anim_quat_from_matrix(q, m);
    anim_quat_normalize(q);
}

void anim_bone_rotation(float out[4], struct AnimState *a, struct AnimState *b, int bone,
                        float weight, const struct AnimBoneFlags *f)
{
    if (f->states == 1) {
        sample_rotation(out, a, bone, f->loop_a, f->reverse);
        if (f->twist_a) twist(out, f->twist_axis, f->twist_angle);
        return;
    }
    if (f->states == 2) {
        float qa[4], qb[4];
        sample_rotation(qa, a, bone, f->loop_a, f->reverse);
        if (f->twist_a) twist(qa, f->twist_axis, f->twist_angle);
        sample_rotation(qb, b, bone, f->loop_b, f->reverse);
        if (f->twist_b) twist(qb, f->twist_axis, f->twist_angle);
        anim_quat_nlerp(out, qa, qb, weight);
        return;
    }
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
}

void anim_bone_translation(float out[3], struct AnimState *a, struct AnimState *b, int bone,
                           float weight, const struct AnimBoneFlags *f)
{
    if (f->states == 1) {
        if (!sample_translation(out, a, bone, f->loop_a, f->reverse))
            out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    if (f->states == 2) {
        float ta[3] = { 0, 0, 0 }, tb[3] = { 0, 0, 0 };
        sample_translation(ta, a, bone, f->loop_a, f->reverse);
        sample_translation(tb, b, bone, b->loop, f->reverse);
        for (int i = 0; i < 3; i++) out[i] = (tb[i] - ta[i]) * weight + ta[i];
        return;
    }
    out[0] = out[1] = out[2] = 0.0f;
}

/* r = a * b, 4x4 row-major. */
static void mul4(float r[16], const float a[16], const float b[16])
{
    float t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i * 4 + j] = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] +
                           a[i * 4 + 2] * b[2 * 4 + j] + a[i * 4 + 3] * b[3 * 4 + j];
    memcpy(r, t, sizeof t);
}

void anim_bone_matrix(float out[16], const float q[4], const float t[3],
                      const float inv_bind[16], const float bind[16], const float parent[16])
{
    float x = q[0], y = q[1], z = q[2], w = q[3];
    /* 2 / |q|^2 (the Xbox uses the approximate reciprocal rcpps; exact here and in the
     * recompiled reference) */
    float k = 1.0f / (z * z + x * x + w * w + y * y);
    float X = x * k * 2.0f, Y = y * k * 2.0f, Z = z * k * 2.0f;
    float wx = w * X, xx = x * X;
    float r[16] = {
        1.0f - (y * Y + z * Z), x * Y - w * Z,          x * Z + w * Y,          0.0f,
        x * Y + w * Z,          1.0f - (xx + z * Z),    y * Z - wx,             0.0f,
        x * Z - w * Y,          y * Z + wx,             1.0f - (xx + y * Y),    0.0f,
        0.0f,                   0.0f,                   0.0f,                   1.0f,
    };
    float tm[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, t[0], t[1], t[2], 1 };
    float m[16];
    mul4(m, inv_bind, r);
    mul4(m, m, tm);
    mul4(m, m, bind);
    mul4(out, m, parent);
}

void anim_pose_skeleton(float (*out)[16], const struct AnimSkeleton *sk, struct AnimState *a,
                        struct AnimState *b, float weight, const struct AnimBoneFlags *flags)
{
    static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    memcpy(out[0], ident, sizeof ident);
    for (int i = 0; i < sk->bone_count; i++) {
        float q[4], t[3];
        anim_bone_rotation(q, a, b, i, weight, &flags[i]);
        anim_bone_translation(t, a, b, i, weight, &flags[i]);
        anim_bone_matrix(out[1 + i], q, t, sk->bones[i], sk->bones[i] + 16,
                         out[sk->parents[i]]);
    }
}

void anim_mat_mul(float r[16], const float a[16], const float b[16])
{
    float t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i * 4 + j] = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] +
                           a[i * 4 + 2] * b[2 * 4 + j] + a[i * 4 + 3] * b[3 * 4 + j];
    memcpy(r, t, sizeof t);
}

/* rotation part of a row-major matrix -> quaternion (Xbox 0xf8200) */
void anim_quat_from_matrix(float q[4], const float m[16])
{
    float tr = m[10] + m[5] + m[0];
    if (tr > 0.0f) {
        float s = (float)sqrt((double)tr + 1.0);
        q[3] = (float)(0.5 * s);
        float k = (float)(0.5 / s);
        q[0] = (float)(((double)m[9] - m[6]) * k);
        q[1] = (float)(((double)m[2] - m[8]) * k);
        q[2] = (float)(((double)m[4] - m[1]) * k);
        return;
    }
    static const int next[3] = { 1, 2, 0 };
    int i = m[0] < m[5];
    if (m[i * 5] < m[10]) i = 2;
    int j = next[i], k = next[j];
    float s = (float)sqrt(((double)m[i * 5] - ((double)m[k * 5] + m[j * 5])) + 1.0);
    q[i] = (float)(0.5 * s);
    if (s != 0.0f) s = (float)(0.5 / s);
    q[3] = (float)(((double)m[j + k * 4] - m[k + j * 4]) * s);
    q[j] = (float)(((double)m[j + i * 4] + m[i + j * 4]) * s);
    q[k] = (float)(((double)m[i + k * 4] + m[k + i * 4]) * s);
}

/* normalise a quaternion (Xbox 0xf83b0) */
void anim_quat_normalize(float q[4])
{
    float l2 = (float)((double)q[3] * q[3] + (double)q[2] * q[2] + (double)q[1] * q[1] +
                       (double)q[0] * q[0]);
    float s = 1.0f;
    if (l2 > 0.0f) s = (float)(1.0 / sqrt((double)l2));
    for (int i = 0; i < 4; i++) q[i] = s * q[i];
}

/* Xbox 0xf8080: identity when x = y = z = 0 */
void anim_quat_to_matrix(float m[16], const float q[4])
{
    static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (q[0] == 0.0f && q[1] == 0.0f && q[2] == 0.0f) {
        memcpy(m, ident, sizeof ident);
        return;
    }
    double x = q[0], y = q[1], z = q[2], w = q[3];
    double s = 2.0 / (((w * w + z * z) + y * y) + x * x);
    double sy = (float)(s * y), sz = (float)(s * z);
    double sxw = (float)(s * x * w), sxx = (float)(s * x * x);
    float r[16] = {
        (float)(1.0 - (sz * z + sy * y)), (float)(sy * x - sz * w), (float)(sz * x + sy * w), 0.0f,
        (float)(sy * x + sz * w), (float)(1.0 - (sz * z + sxx)), (float)(sz * y - sxw), 0.0f,
        (float)(sz * x - sy * w), (float)(sxw + sz * y), (float)(1.0 - (sy * y + sxx)), 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    memcpy(m, r, sizeof r);
}

/* Xbox 0xf8420 */
void anim_quat_mul(float q[4], const float r[4])
{
    double x = q[0], y = q[1], z = q[2], w = q[3];
    q[0] = (float)((z * r[1] + x * r[3] + w * r[0]) - y * r[2]);
    q[1] = (float)((y * r[3] + r[2] * x + r[1] * w) - z * r[0]);
    q[2] = (float)((y * r[0] + z * r[3] + r[2] * w) - r[1] * x);
    q[3] = (float)(((w * r[3] - r[0] * x) - y * r[1]) - z * r[2]);
}
