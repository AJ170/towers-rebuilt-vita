/* see char_follow.h */
#include "char_follow.h"

#include <stdint.h>
#include <string.h>

#include "anim/boxes.h"
#include "anim/controller.h"
#include "anim/figure.h"

/* the cinematics' animation sets (asset data inside the cinematic), opened when first played */
#define BARD_SETS 64
static struct { const uint8_t *data; XbAnimSet set; int ok; } bard_set[BARD_SETS];
static int nbard_set;

void char_follow_reset(void)
{
    for (int i = 0; i < nbard_set; i++)
        if (bard_set[i].ok) xbanimset_free(&bard_set[i].set);
    memset(bard_set, 0, sizeof bard_set);
    nbard_set = 0;
}

static const XbAnimSet *bard_set_of(const uint8_t *data)
{
    if (!data) return NULL;
    for (int i = 0; i < nbard_set; i++)
        if (bard_set[i].data == data) return bard_set[i].ok ? &bard_set[i].set : NULL;
    if (nbard_set >= BARD_SETS) return NULL;
    int i = nbard_set++;
    bard_set[i].data = data;
    /* (the set's size is not kept with it; it lies whole inside the loaded cinematic) */
    bard_set[i].ok = xbanimset_load_anims(&bard_set[i].set, data, 0x1000000) == 0;
    return bard_set[i].ok ? &bard_set[i].set : NULL;
}

static const XbAnim *anim_of(const struct AnimFigure *f, const XbAnimSet *S, int slot)
{
    if (slot < 0) return NULL;
    if (slot & 0x8000) {
        const XbAnimSet *B = bard_set_of(f->alt_set);
        if (!B || B->bones != S->bones) return NULL;
        S = B;
        slot &= 0x7fff;
    }
    return slot < S->slots ? S->anim[slot] : NULL;
}

CharPose char_pose_now(const struct AnimFigure *f, const XbAnimSet *S)
{
    CharPose p;
    memset(&p, 0, sizeof p);
    if (!f || !S) return p;
    p.a = anim_of(f, S, f->st[0].anim);
    p.ta = (float)(f->st[0].time & 0xffff);
    if (f->blend_length > 0 && !f->blend_done && f->blend_time < f->blend_length) {
        p.b = anim_of(f, S, f->st[1].anim);
        p.tb = (float)(f->st[1].time & 0xffff);
        p.w = (float)f->blend_time / (float)f->blend_length;
    }
    if (p.a && p.a->end && p.ta > (float)p.a->end) p.ta = (float)p.a->end;
    if (p.b && p.b->end && p.tb > (float)p.b->end) p.tb = (float)p.b->end;
    return p;
}

static void mat4_mul_rows(const float *a, const float *b, float *out)
{
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + a[r * 4 + 3] * b[12 + c];
}

/* the inverse of an affine 4x4 (row vectors: the last column 0, 0, 0, 1) */
static void affine_inverse_rows(const float *m, float *out)
{
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], k = m[10];
    float A = e * k - f * h, B = -(d * k - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    float s = det != 0.0f ? 1.0f / det : 0.0f;
    float r[9] = { A * s, -(b * k - c * h) * s, (b * f - c * e) * s,
                   B * s, (a * k - c * g) * s, -(a * f - c * d) * s,
                   C * s, -(a * h - b * g) * s, (a * e - b * d) * s };
    for (int i = 0; i < 3; i++) {
        out[i * 4] = r[i * 3]; out[i * 4 + 1] = r[i * 3 + 1]; out[i * 4 + 2] = r[i * 3 + 2]; out[i * 4 + 3] = 0.0f;
    }
    for (int j = 0; j < 3; j++) out[12 + j] = -(m[12] * r[j] + m[13] * r[3 + j] + m[14] * r[6 + j]);
    out[15] = 1.0f;
}

/* what the scripts hung on its bones (AttachToBone: the weapons): the bone's matrix this frame
 * (bone space -> the bind pose, the inverse of the set's inverse bind matrix, x its skinning matrix
 * -> the posed model) x the matrix the character is drawn with (anim_ctl_draw_matrix) */
void char_attachments_follow(Obj *o, const XbAnimSet *S, const float (*skin)[16])
{
    struct AnimController *ac = o->anim_ctl;
    if (!ac || !S || !skin) return;
    if (ac->fig && S->bones == (int)ac->fig->bone_count) anim_figure_pose_boxes(ac->fig, skin, ac->matrix);
    for (int i = 0; i < ac->nattach && i < ANIM_ATTACH_MAX; i++) {
        int bone = ac->attach[i].bone;
        if (bone >= S->bones) continue;
        float g[16], wm[16], gb[16];
        affine_inverse_rows(S->inv_bind[bone], gb);
        mat4_mul_rows(gb, skin[bone], g);
        mat4_mul_rows(g, ac->matrix, wm);
        anim_ctl_handle_attachment(ac, i, wm);
    }
}
