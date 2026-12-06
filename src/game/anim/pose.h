/* Posing a skeleton: per-bone rotation / translation from one or two playing animations,
 * then the bone matrices down the hierarchy.
 *
 * PS2: the TemplatedComputeQuaternionForBone / TemplatedComputeTranslationForBone variants
 * (0x19f0d0-0x1a6590, picked per bone by ClNoamFigurePs2::ConfigureBoneJumpTable) and
 * ClNoamFigurePs2::ComputeSkeletalHierarchy 0x19e1b0 (bone matrices in VU0 microcode).
 * Xbox: one generic per-bone rotation 0x2bcd0 and translation 0x2c640 that small wrappers
 * (0x2dff0-0x2e450) call with fixed flags, a per-bone table of those wrappers at figure
 * +0x5e4 (filled by 0x2e6d0 / 0x2e81c), and the hierarchy 0x2ca60.
 *
 * Lip lock (flag 11) is in lip.h, head tracking (flag 13) and the back bone's hit recoil
 * (flag 12) in head.h; the attack twist (flags 14 / 15) is part of anim_bone_rotation.
 */
#ifndef LOTR_ANIM_POSE_H
#define LOTR_ANIM_POSE_H

#include <stdint.h>

/* One bone's key streams in a playing animation (8 bytes in both originals). rot_keys = 0:
 * the bone is not animated (identity rotation, zero translation). The translation keys
 * follow the rotation keys. */
struct AnimStream {
    const uint16_t *rot_keys;
    uint8_t rot_cursor;     /* +4 */
    uint8_t trans_cursor;   /* +5 */
    uint8_t rot_count;      /* +6 */
    uint8_t trans_count;    /* +7 */
};

/* A playing animation (ClNoamFigure::AnimationState: 0x50 bytes on the PS2, 0x44 on the
 * Xbox; the offsets are the same up to +0x40). */
struct AnimState {
    int f00;                     /* +0x00, not used by the animation code */
    int anim;                    /* +0x04, slot number; bit 15 = the figure's second set */
    int prev_time;               /* +0x08 */
    int time;                    /* +0x0c, ticks (the samplers take the low 16 bits) */
    int end_time;                /* +0x10 */
    int stopped;                 /* +0x14, a non-looping animation reached its end */
    int loop;                    /* +0x18 */
    int status;                  /* +0x1c, 1 = end reached this frame, 2 = within 50 ticks */
    float root_start[4];         /* +0x20, root bone translation at the start (w = 1), then
                                    at the last frame (anim_figure_root_motion) */
    float root_end[4];           /* +0x30, ... at the last tick */
    struct AnimStream *streams;  /* +0x40, one per bone */
};

/* Skeleton ("hier" block): per bone an inverse bind matrix and a bind matrix (row-major,
 * row vectors), and the parent list (parent + 1, 0 = root). */
struct AnimSkeleton {
    int bone_count;
    const float (*bones)[32];
    const uint8_t *parents;
};

/* The flags the per-bone wrappers fix (Xbox 0x2bcd0 arguments 7-10). */
struct AnimBoneFlags {
    int states;     /* 0 = rest pose, 1 = animation a, 2 = a blended into b */
    int reverse;    /* playing backwards */
    int loop_a, loop_b;
    /* attack twist (Xbox flags 14 / 15, PS2 template argument): the back bones (kind 6)
     * turn by twist_angle about the axis code twist_axis (0-2 = +x/+y/-z, 3-5 = -x/-y/+z)
     * in animation a / b, set by canDoAttackRotation (figure +0x88 / +0x8c) */
    int twist_a, twist_b;
    int twist_axis;
    float twist_angle;
};

/* ClQuaternion::fastSlerp: normalised lerp along the shorter way. */
void anim_quat_nlerp(float out[4], const float a[4], const float b[4], float w);

/* Shared helpers (Xbox matrix product 0xff246, quaternion <-> matrix 0xf8200 / 0xf8080,
 * normalise 0xf83b0, product 0xf8420). Matrices are row-major 4x4. */
void anim_mat_mul(float r[16], const float a[16], const float b[16]);
void anim_quat_from_matrix(float q[4], const float m[16]);
void anim_quat_to_matrix(float m[16], const float q[4]);
void anim_quat_normalize(float q[4]);
void anim_quat_mul(float q[4], const float r[4]);   /* q = q r */

void anim_bone_rotation(float out[4], struct AnimState *a, struct AnimState *b, int bone,
                        float weight, const struct AnimBoneFlags *f);
/* The second animation's loop flag is its own (b->loop), as in both originals. */
void anim_bone_translation(float out[3], struct AnimState *a, struct AnimState *b, int bone,
                           float weight, const struct AnimBoneFlags *f);

/* out = inv_bind * R(q) * T(t) * bind * parent. */
void anim_bone_matrix(float out[16], const float q[4], const float t[3],
                      const float inv_bind[16], const float bind[16], const float parent[16]);

/* Bone matrices for the whole skeleton: out[0] = identity, out[1 + i] = bone i. flags: one
 * entry per bone (the wrapper table). */
void anim_pose_skeleton(float (*out)[16], const struct AnimSkeleton *sk, struct AnimState *a,
                        struct AnimState *b, float weight, const struct AnimBoneFlags *flags);

#endif
