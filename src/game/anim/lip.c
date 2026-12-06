/* Lip lock (see lip.h). Written from the PS2 functions and checked against the Xbox. */
#include "anim/lip.h"
#include "anim/figure.h"
#include "anim/keys.h"

#include <math.h>

void anim_quat_slerp(float out[4], const float a[4], const float b[4], float t)
{
    /* x87 on the Xbox: the cosine is rounded to a float, the angle and 1/sin kept as
     * floats between steps, the sines and the final sums in extended precision. */
    float d = (float)((double)a[2] * b[2] + (double)a[1] * b[1] + (double)b[3] * a[3] +
                      (double)a[0] * b[0]);
    float c[4] = { b[0], b[1], b[2], b[3] };
    if (d < 0.0f) {
        d = -d;
        c[0] = -c[0]; c[1] = -c[1]; c[2] = -c[2]; c[3] = -c[3];
    }
    double s0, s1;
    if (1.0 - (double)d <= (double)1e-6f) {
        s0 = 1.0 - (double)t;   /* nearly the same: plain linear blend */
        s1 = t;
    } else {
        double theta = acos((double)d);
        float th = (float)theta;
        float inv = (float)(1.0 / sin(theta));
        s0 = sin((1.0 - (double)t) * th) * inv;
        s1 = sin((double)th * t) * inv;
    }
    for (int i = 0; i < 4; i++) out[i] = (float)(s0 * a[i] + s1 * c[i]);
}

void anim_figure_blend_lip(struct AnimFigure *f, int anim, uint32_t length, float speed,
                           int start)
{
    int slot = anim & 0x7fff;
    const uint8_t *set = (anim & 0x8000) ? f->alt_set : f->set;
    uint32_t bones = anim_set_bone_count(set);
    struct AnimLip *l = &f->lip;
    l->on = 1;
    l->fade_in = 1;
    l->fade_out = 0;
    l->anim = anim;
    l->prev_time = start;
    l->time = start;
    l->end = anim_set_end_time(set, slot);
    l->speed = speed;
    l->length = length;
    l->blend = 0;
    l->f28 = 0;
    l->loop = 0;
    l->done = 0;
    /* the jaw lists come from the first set, the keys from the animation's set */
    uint32_t n4 = 0, n5 = 0;
    const uint32_t *j4 = anim_set_bone_index(f->set, 4, &n4);
    const uint32_t *j5 = anim_set_bone_index(f->set, 5, &n5);
    for (uint32_t i = 0; i < bones; i++) {
        const uint8_t *h = anim_set_bone_header(set, slot, (int)i);
        if (!h) continue;   /* an entry without keys keeps what it had */
        struct AnimStream *st;
        if (j4 && i == j4[0]) st = &l->streams[0];
        else if (j5 && i == j5[0]) st = &l->streams[1];
        else continue;
        st->rot_keys = (const uint16_t *)(h + 4);
        st->rot_cursor = st->trans_cursor = 1;
        st->rot_count = h[0];
        st->trans_count = h[1];
    }
    if (f->changed) f->changed(f);
}

/* Which of the two lip streams drives this bone (-1: neither). */
static int jaw_of(const struct AnimFigure *f, int bone)
{
    uint32_t n4 = 0, n5 = 0;
    const uint32_t *j4 = anim_set_bone_index(f->set, 4, &n4);
    const uint32_t *j5 = anim_set_bone_index(f->set, 5, &n5);
    if (j4 && (uint32_t)bone == j4[0]) return 0;
    if (j5 && (uint32_t)bone == j5[0]) return 1;
    return -1;
}

/* blend / length, both unsigned, divided in double and rounded once (x87) */
static double fade_weight(const struct AnimLip *l)
{
    return (double)l->blend / (double)l->length;
}

void anim_lip_rotation(struct AnimFigure *f, int bone, float q[4])
{
    int j = jaw_of(f, bone);
    if (j < 0) return;
    struct AnimLip *l = &f->lip;
    struct AnimStream *st = &l->streams[j];
    if (!st->rot_keys) return;
    float lq[4];
    anim_sample_quat(lq, (uint16_t)l->time, l->end, st->rot_keys, st->rot_count, l->loop,
                     &st->rot_cursor);
    if (l->fade_in) {
        float w = (float)fade_weight(l);
        float body[4] = { q[0], q[1], q[2], q[3] };
        anim_quat_slerp(q, body, lq, w);
    } else if (l->fade_out) {
        float w = (float)fade_weight(l);
        float body[4] = { q[0], q[1], q[2], q[3] };
        anim_quat_slerp(q, lq, body, w);
    } else {
        q[0] = lq[0]; q[1] = lq[1]; q[2] = lq[2]; q[3] = lq[3];
    }
}

void anim_lip_translation(struct AnimFigure *f, int bone, float t[3])
{
    int j = jaw_of(f, bone);
    if (j < 0) return;
    struct AnimLip *l = &f->lip;
    struct AnimStream *st = &l->streams[j];
    if (!st->rot_keys) return;   /* the original tests rot_keys + rot_count * 8 */
    float lt[3];
    anim_sample_trans(lt, (uint16_t)l->time, l->end, st->rot_keys + 4 * st->rot_count,
                      st->trans_count, l->loop, &st->trans_cursor, 0);
    if (l->fade_in) {
        double w = fade_weight(l);
        for (int i = 0; i < 3; i++) t[i] = (float)(((double)lt[i] - t[i]) * w + t[i]);
    } else if (l->fade_out) {
        double w = fade_weight(l);
        for (int i = 0; i < 3; i++) t[i] = (float)(((double)t[i] - lt[i]) * w + lt[i]);
    } else {
        t[0] = lt[0]; t[1] = lt[1]; t[2] = lt[2];
    }
}
