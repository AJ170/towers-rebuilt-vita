/* Head tracking: the head bone turns toward a point the character looks at.
 *
 * PS2: ComputeQuaternionForBoneHeadTracking 0x1a1280, calculateHeadBoneQuat 0x1966a0,
 * calculateBoneLimit 0x196560, canDoHeadTracking 0x1955a0.
 * Xbox: the generic per-bone rotation 0x2bcd0 with flag 13; calculateHeadBoneQuat 0x28ff0,
 * the turn-speed limit 0x29970, canDoHeadTracking 0x29c40; ClAnimBin's head-tracking block
 * 0x25690.
 *
 * The head bone is the set's bone of kind 8. It is aimed only when the character allows it
 * (its object flag bit 9), the animation allows it (byte +0x3d of the animation header)
 * and the aim lies within the skeleton's limits; then it is turned no faster than the
 * skeleton's maximum rate, from the rotation it had last frame.
 */
#ifndef LOTR_ANIM_HEAD_H
#define LOTR_ANIM_HEAD_H

#include <stdint.h>

#include "anim/pose.h"

struct AnimFigure;

/* ClAnimBin's head-tracking block (NULL if the skeleton has none). */
struct AnimHeadInfo {
    float min[3];     /* degrees, around x / y / z */
    float max[3];
    float max_rate;   /* +0x18: quaternion distance per tick */
    uint8_t forward;  /* +0x1c: the head's forward axis, 0-2 = +x/+y/+z toward the target,
                         3-5 = the same axes away from it */
    uint8_t up;       /* +0x1d: the axis kept closest to world z (same codes) */
};
const struct AnimHeadInfo *anim_set_head_info(const uint8_t *set);

/* canDoHeadTracking: the character allows it and the animation `anim` does. */
int anim_figure_can_head_track(const struct AnimFigure *f, int anim);

/* calculateHeadBoneQuat: the head rotation that faces `target` (world), given the parent
 * bone's skin matrix and the head bone's inverse bind matrix. Returns 0 and leaves q alone
 * when the aim is outside the skeleton's limits (or the axis codes are unusable). */
int anim_head_aim(const struct AnimFigure *f, const float parent[16], const float inv_bind[16],
                  const float target[4], float q[4]);

/* calculateBoneLimit: turn from the last frame's head rotation toward q no faster than the
 * skeleton allows over dt ticks (q in place). */
void anim_head_limit(const struct AnimFigure *f, float q[4], float dt);

/* The head-tracking part of a bone's rotation (Xbox 0x2bcd0, flag 13): q is the animated
 * rotation, skin the bone matrices posed so far (index 0 = identity, bone i at i + 1). */
void anim_head_rotation(struct AnimFigure *f, int bone, const float (*skin)[16], float q[4]);

/* The hit recoil on the back bone (Xbox 0x2bcd0 flag 12, PS2 ComputeQuaternionForBackBone
 * 0x1a0240): q times the character's recoil rotation, for the first bone of kind 6. */
void anim_back_recoil(const struct AnimFigure *f, int bone, float q[4]);

#endif
