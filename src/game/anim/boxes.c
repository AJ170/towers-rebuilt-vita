/* see boxes.h */
#include "anim/boxes.h"

#include <string.h>

#include "anim/figure.h"
#include "anim/pose.h"
#include "world/level_heap.h"

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

const uint8_t *anim_set_boxes(const uint8_t *set, unsigned *n)
{
    *n = 0;
    if (!set) return NULL;
    const uint8_t *a = set + rd32(set + 8);
    const uint8_t *c = a + rd32(a + 0x14);
    uint16_t cnt;
    memcpy(&cnt, c + 0x14, 2);
    *n = cnt;
    return cnt ? c + rd32(c + 0x18) : NULL;
}

/* 0x27a30: the transposed rotation, the translation -t R^T (the sums on the x87) */
static void rigid_inverse(const float m[16], float o[16])
{
    typedef double D;
    float r[16] = { m[0], m[4], m[8], 0.0f, m[1], m[5], m[9], 0.0f, m[2], m[6], m[10], 0.0f, 0, 0, 0, 1.0f };
    r[12] = (float)-(((D)m[12] * m[0] + (D)m[14] * m[2]) + (D)m[13] * m[1]);
    r[13] = (float)-(((D)m[14] * m[6] + (D)m[5] * m[13]) + (D)m[12] * m[4]);
    r[14] = (float)-(((D)m[12] * m[8] + (D)m[13] * m[9]) + (D)m[10] * m[14]);
    memcpy(o, r, sizeof r);
}

void anim_figure_pose_boxes(struct AnimFigure *f, const float (*skin)[16], const float world[16])
{
    unsigned n;
    const uint8_t *box = anim_set_boxes(f->set, &n);
    if (!box) return;
    if (!f->boxes) {        /* (the Xbox's figure has room for them from its set-up on) */
        f->boxes = level_alloc(n * sizeof *f->boxes);
        if (!f->boxes) return;
        f->nboxes = n;
    }
    const uint8_t *h = f->set + rd32(f->set + 8);       /* "hier": per bone the inverse bind, the bind matrix */
    const uint8_t *bones = h + rd32(h + 0xc);
    for (unsigned i = 0; i < f->nboxes && i < n; i++, box += 0xac) {
        uint32_t bone = rd32(box);
        if (bone >= f->bone_count) continue;
        float bind[16], t[16];
        memcpy(bind, bones + 0x80 * bone + 0x40, sizeof bind);
        anim_mat_mul(t, bind, skin[bone]);
        anim_mat_mul(f->boxes[i].to_world, t, world);
        rigid_inverse(f->boxes[i].to_world, f->boxes[i].to_box);
    }
}

const float *anim_figure_box_to_world(const struct AnimFigure *f, int box)
{
    return f && f->boxes && box >= 0 && (unsigned)box < f->nboxes ? f->boxes[box].to_world : NULL;
}

const float *anim_figure_world_to_box(const struct AnimFigure *f, int box)
{
    return f && f->boxes && box >= 0 && (unsigned)box < f->nboxes ? f->boxes[box].to_box : NULL;
}
