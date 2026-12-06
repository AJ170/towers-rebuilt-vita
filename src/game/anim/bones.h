/* Which computation each bone gets: ConfigureBoneJumpTable.
 *
 * PS2: ClNoamFigurePs2::ConfigureBoneJumpTable 0x19e800 (picks among the templated
 * ComputeQuaternion/TranslationForBone functions). Xbox: 0x2e6d0, which fills the per-bone
 * table at figure +0x5e4 with pairs of wrappers around the generic per-bone functions
 * 0x2bcd0 / 0x2c640: the plain ones 0x2dff0-0x2e3f0 (fixed state count and loop flags),
 * the twist ones 0x2e450-0x2e690, and lip 0x2c4f0 / 0x2c9a0, back 0x2c5d0, head 0x2c560
 * (these read the figure's state count, loop flags and direction when called).
 *
 * The table is rebuilt whenever the playing animations change (the figure's "changed"
 * callback).
 */
#ifndef LOTR_ANIM_BONES_H
#define LOTR_ANIM_BONES_H

#include <stdint.h>

#include "anim/pose.h"

struct AnimFigure;

enum {
    ANIM_ROT_PLAIN,   /* anim_bone_rotation with the flags below */
    ANIM_ROT_LIP,     /* + lip lock (jaw bones) */
    ANIM_ROT_BACK,    /* + the hit recoil (back bones) */
    ANIM_ROT_HEAD,    /* + head tracking (head bone) */
    ANIM_ROT_REST,    /* the rest rotation (no rotation keys in the playing animation) */
};
enum {
    ANIM_TRANS_PLAIN,
    ANIM_TRANS_REST,  /* no translation (the root, back and head bones, missing keys) */
    ANIM_TRANS_LIP,
};

struct AnimBoneFn {
    uint8_t rot, trans;
    /* for ANIM_ROT_PLAIN / ANIM_TRANS_PLAIN: fixed when the table is built. The Xbox's plain
     * wrappers always pass "forward" as the direction (the PS2 passes the real one); it
     * only steers the key search. */
    struct AnimBoneFlags flags;
};

/* The Xbox's debug switch for head tracking (0x18d2d8, on). */
extern int anim_head_tracking_enabled;

/* ConfigureBoneJumpTable: fill f->bone_fn (one per bone of the set). Calls
 * f->attack_rotation for the playing animations as the original does. */
void anim_figure_configure_bones(struct AnimFigure *f);

/* A bone's rotation / translation through its table entry. skin: the bone matrices posed
 * so far (head tracking needs the parent's). */
void anim_figure_bone_rotation(struct AnimFigure *f, int bone, float weight,
                               const float (*skin)[16], float q[4]);
void anim_figure_bone_translation(struct AnimFigure *f, int bone, float weight, float t[3]);

#endif
