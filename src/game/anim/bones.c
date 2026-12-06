/* ConfigureBoneJumpTable (see bones.h). Written from the Xbox 0x2e6d0 and its wrappers. */
#include "anim/bones.h"
#include "anim/figure.h"
#include "anim/head.h"
#include "anim/lip.h"

#include <string.h>

int anim_head_tracking_enabled = 1;

static int is_one_of(int bone, const uint32_t *list, uint32_t n)
{
    return list && ((uint32_t)bone == list[0] || (n == 2 && (uint32_t)bone == list[1]));
}

static int attack(struct AnimFigure *f, int anim)
{
    return f->attack_rotation ? f->attack_rotation(f, anim) : 0;
}

void anim_figure_configure_bones(struct AnimFigure *f)
{
    const uint8_t *set = f->set;
    struct AnimState *a = &f->st[0], *b = &f->st[1];
    uint32_t n4 = 0, n5 = 0, n6 = 0, n8 = 0;
    const uint32_t *j4 = anim_set_bone_index(set, 4, &n4);
    const uint32_t *j5 = anim_set_bone_index(set, 5, &n5);
    int lip = f->lip.on && !f->simplified && ((j4 && n4 == 1) || (j5 && n5 == 1));
    const uint32_t *b6 = anim_set_bone_index(set, 6, &n6);
    int back = n6 != 0 && !f->simplified;
    const uint32_t *h8 = anim_set_bone_index(set, 8, &n8);
    int head = f->head_allowed && anim_head_tracking_enabled && anim_set_head_info(set) && h8 &&
               !f->simplified && n8 != 0 &&
               ((f->states != 0 && !(a->anim & 0x8000)) || (f->states >= 2 && !(b->anim & 0x8000)));
    /* in this order: the attack check also sets the twist axis and angle */
    int att_a = n6 != 0 && f->states != 0 && !f->simplified && !(a->anim & 0x8000) &&
                attack(f, a->anim);
    int att_b = n6 != 0 && f->states > 1 && !f->simplified && !(b->anim & 0x8000) &&
                attack(f, b->anim);
    int loop_a = a->loop != 0, loop_b = b->loop != 0;

    int bones = (int)anim_set_bone_count(set);
    for (int i = 0; i < bones; i++) {
        struct AnimBoneFn *e = &f->bone_fn[i];
        memset(e, 0, sizeof *e);
        e->rot = ANIM_ROT_PLAIN;
        e->trans = ANIM_TRANS_PLAIN;
        e->flags.states = (int)f->states > 2 ? 0 : (int)f->states;
        if (f->states == 1) {
            e->flags.loop_a = loop_a;
        } else if (f->states == 2) {
            e->flags.loop_a = loop_a;
            e->flags.loop_b = loop_b;
        }
        if (f->states > 2) e->trans = ANIM_TRANS_PLAIN;   /* not reached: at most two */
        if (f->states == 1) {
            /* a bone without keys in the playing animation: the rest pose */
            const struct AnimStream *s = &a->streams[i];
            if (!s->rot_keys || !s->rot_count) e->rot = ANIM_ROT_REST;
            if ((!s->rot_keys && !s->rot_count) || !s->trans_count) e->trans = ANIM_TRANS_REST;
        }
        if (lip && ((j4 && (uint32_t)i == j4[0]) || (j5 && (uint32_t)i == j5[0]))) {
            e->rot = ANIM_ROT_LIP;
            e->trans = ANIM_TRANS_LIP;
        }
        if (back && is_one_of(i, b6, n6)) {
            e->trans = ANIM_TRANS_REST;
            e->rot = ANIM_ROT_BACK;
        }
        if ((att_a || att_b) && is_one_of(i, b6, n6)) {
            /* the twist wrappers: plain sampling with the twist; with two animations only
             * when the second one twists (the first one alone is never twisted then) */
            if (f->states == 1 && att_a) {
                e->rot = ANIM_ROT_PLAIN;
                e->flags.states = 1;
                e->flags.twist_a = 1;
            } else if (f->states == 2 && att_b) {
                e->rot = ANIM_ROT_PLAIN;
                e->flags.states = 2;
                e->flags.twist_a = att_a;
                e->flags.twist_b = 1;
            }
        }
        if (head && h8[0] == (uint32_t)i) {
            e->trans = ANIM_TRANS_REST;
            e->rot = ANIM_ROT_HEAD;
        }
        if (i == 0) e->trans = ANIM_TRANS_REST;
    }
}

/* the flags the lip / back / head wrappers pass: read from the figure when called */
static void live_flags(const struct AnimFigure *f, struct AnimBoneFlags *fl)
{
    memset(fl, 0, sizeof *fl);
    fl->states = (int)f->states;
    fl->reverse = f->speed < 0.0f;
    fl->loop_a = f->st[0].loop;
    fl->loop_b = f->st[1].loop;
}

void anim_figure_bone_rotation(struct AnimFigure *f, int bone, float weight,
                               const float (*skin)[16], float q[4])
{
    const struct AnimBoneFn *e = &f->bone_fn[bone];
    if (e->rot == ANIM_ROT_REST) {
        q[0] = q[1] = q[2] = 0.0f;
        q[3] = 1.0f;
        return;
    }
    if (e->rot == ANIM_ROT_PLAIN) {
        struct AnimBoneFlags fl = e->flags;
        fl.twist_axis = f->twist_axis;
        fl.twist_angle = f->twist_angle;
        anim_bone_rotation(q, &f->st[0], &f->st[1], bone, weight, &fl);
        return;
    }
    struct AnimBoneFlags fl;
    live_flags(f, &fl);
    anim_bone_rotation(q, &f->st[0], &f->st[1], bone, weight, &fl);
    if (e->rot == ANIM_ROT_LIP) anim_lip_rotation(f, bone, q);
    else if (e->rot == ANIM_ROT_BACK) anim_back_recoil(f, bone, q);
    else anim_head_rotation(f, bone, skin, q);
}

void anim_figure_bone_translation(struct AnimFigure *f, int bone, float weight, float t[3])
{
    const struct AnimBoneFn *e = &f->bone_fn[bone];
    if (e->trans == ANIM_TRANS_REST) {
        t[0] = t[1] = t[2] = 0.0f;
        return;
    }
    if (e->trans == ANIM_TRANS_PLAIN) {
        anim_bone_translation(t, &f->st[0], &f->st[1], bone, weight, &e->flags);
        return;
    }
    struct AnimBoneFlags fl;
    live_flags(f, &fl);
    anim_bone_translation(t, &f->st[0], &f->st[1], bone, weight, &fl);
    anim_lip_translation(f, bone, t);
}
