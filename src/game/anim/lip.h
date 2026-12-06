/* Lip lock: a mouth animation played on the jaw bones on top of the body animation.
 *
 * PS2: BlendLipAnimation 0x19b230, ComputeQuaternionForBoneLipLock 0x1a1700,
 * ComputeTranslationForBoneLipLock 0x19fd20, ClQuaternion::slerp 0x15cee0.
 * Xbox: 0x2a0a0; per bone the generic 0x2bcd0 / 0x2c640 with the lip flag (wrappers
 * 0x2c4f0 / 0x2c9a0); slerp 0xf8680 (through 0x2b950).
 *
 * The jaw bones are the set's bone-index lists of kind 4 and kind 5 (one bone each). The
 * lip animation fades in over `length` ticks (slerp from the body pose to the lip pose),
 * then replaces the body pose on those bones, then fades back out. Its clock and fades are
 * advanced by anim_figure_update_time / anim_figure_update_blending.
 */
#ifndef LOTR_ANIM_LIP_H
#define LOTR_ANIM_LIP_H

#include <stdint.h>

#include "anim/pose.h"

struct AnimFigure;

/* Real spherical interpolation (not the normalised blend of anim_quat_nlerp). */
void anim_quat_slerp(float out[4], const float a[4], const float b[4], float t);

/* Start the lip animation `anim` (bit 15: the second set) at tick `start`, fading in over
 * `length` ticks. `speed` is stored but not used by the playback. */
void anim_figure_blend_lip(struct AnimFigure *f, int anim, uint32_t length, float speed,
                           int start);

/* Apply the lip animation to a jaw bone's body rotation / translation (in place). Bones
 * that are not one of the two jaw bones are left alone (the original is only ever called
 * for them). */
void anim_lip_rotation(struct AnimFigure *f, int bone, float q[4]);
void anim_lip_translation(struct AnimFigure *f, int bone, float t[3]);

#endif
