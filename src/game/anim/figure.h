/* ClNoamFigure playback: starting an animation, blending into another, advancing time.
 *
 * PS2: StartAnimation 0x19b420, BlendAnimation 0x19a270, UpdateTime 0x199d10,
 * UpdateBlending 0x199ba0. Xbox: 0x29da0, 0x2a200, 0x28310, 0x28600 (the Xbox fields are
 * given below; the PS2 figure is laid out differently, e.g. states at +0xc0 / +0x110).
 *
 * The figure holds up to two playing animations: state 0 is the current one, state 1 the
 * one being blended in. When the blend completes, state 1 becomes state 0 (their bone
 * stream tables swap).
 */
#ifndef LOTR_ANIM_FIGURE_H
#define LOTR_ANIM_FIGURE_H

#include <stdint.h>

#include "anim/pose.h"
#include "anim/bones.h"
#include "anim/triggers.h"

/* Blend start-time choices (BlendAnimation's 4th argument). */
enum {
    ANIM_SYNC_NONE = 0,     /* start at the given tick (the last tick when reversed) */
    ANIM_SYNC_SCALED = 1,   /* the same fraction of the animation as the current one */
    ANIM_SYNC_MIRROR = 2,   /* one minus that fraction */
    ANIM_SYNC_SAME = 3,     /* the current one's tick */
};

/* Lip animation (lip.h). Started by anim_figure_blend_lip. */
struct AnimLip {
    uint32_t blend;              /* +0x04, fade position in ticks */
    uint32_t length;             /* +0x08, fade length */
    float speed;                 /* +0x0c, stored only */
    uint8_t on;                  /* +0x11 */
    uint8_t fade_in;             /* +0x12 */
    uint8_t fade_out;            /* +0x13 */
    int anim;                    /* +0x18 */
    int prev_time;               /* +0x1c */
    int time;                    /* +0x20 */
    int end;                     /* +0x24 */
    int f28;                     /* +0x28, cleared on start, not used here */
    int loop;                    /* +0x2c, cleared on start */
    int done;                    /* +0x30, the end was reached */
    struct AnimStream *streams;  /* +0x54, two entries: jaw bone kind 4, kind 5 */
};

struct AnimFigure {
    struct AnimLip lip;          /* +0x04 .. +0x54, see lip.h */

    const uint8_t *set;          /* +0x58, the animation set ("aniz") */
    uint32_t bone_count;         /* +0x5c */
    float head_pos[4];           /* +0x64, where the head looks from (world) */
    float head_prev[4];          /* +0x74, the head bone's rotation last frame */
    const float *world;          /* +0x84, the figure's world matrix (4x4, row-major) */
    int twist_axis;              /* +0x88, attack twist of the back bones (pose.h) */
    float twist_angle;           /* +0x8c */
    uint8_t matrices_done;       /* +0x90, cleared every frame */
    struct AnimState st[2];      /* +0x94, +0xd8 */
    int data_count;              /* +0x11c, the data triggers collected this frame */
    struct AnimDataTrigger data_trig[ANIM_DATA_TRIGGERS];   /* +0x120 */
    uint32_t blend_time;         /* +0x520 */
    uint32_t blend_length;       /* +0x524 */
    uint32_t states;             /* +0x528, 0-2 */
    int blend_done;              /* +0x52c */
    int frame_ticks;             /* +0x530, this frame's ticks (time x speed) */
    float speed;                 /* +0x534, negative = playing backwards */
    float root_scale;            /* +0x538 */
    float root_motion[4];        /* +0x540, the root bone's movement so far, times root_scale */
    const uint8_t *alt_set;      /* +0x55c, used for slot numbers with bit 15 set */
    struct AnimBoneFn *bone_fn;  /* +0x5e4, one per bone (bones.h) */
    struct AnimBoxPose { float to_world[16], to_box[16]; } *boxes;   /* +0x5dc, the hit boxes' matrices
                                    of the last drawing (boxes.h) */
    unsigned nboxes;
    uint8_t simplified;          /* +0x5e8: no lip, back, head or twist bones (set by
                                    Xbox 0x28030 / 0x28090) */
    float bbox_min[4];           /* +0x5bc: the posed figure's box, filled when it is drawn */
    float bbox_max[4];           /* +0x5cc  (the constructor: FLT_MAX / -FLT_MAX = none yet) */
    /* the character's assets (anim_figure_construct): CAnimObj +0x450's data and the
     * three CAssets +0x454 .. +0x45c (drawing: kept, not used yet) */
    const uint8_t *mesh;         /* +0x5ec */
    float f5f0;                  /* +0x5f0: 1 */
    const void *assets[3];       /* +0x5f4 .. +0x5fc */

    /* virtual, called after every change of the playing animations (vtable +0x28 on the
     * Xbox, +0x20 on the PS2: rebuilds the per-bone function table) */
    void (*changed)(struct AnimFigure *);

    /* the character driving the figure (ClNoamController's client, a CActor) */
    uint8_t head_allowed;        /* it exists and its object flags (+0x124) have bit 9 */
    uint8_t head_frozen;         /* its byte +0x464: no head tracking, no turn limit */
    /* CActor::getHeadTargetPos (Xbox 0x81cc0): 1 and the point to look at, or 0 */
    int (*head_target)(struct AnimFigure *, float out[4]);
    /* its hit recoil, CActor::StruckBackAngleCalc (+0x514): a rotation for the back bone */
    const float *recoil;
    /* canDoAttackRotation (Xbox 0x2af70): 1 when the upper body should twist toward the
     * attack target in animation `anim`, after setting twist_axis / twist_angle; NULL: never */
    int (*attack_rotation)(struct AnimFigure *, int anim);
    /* ClNoamController::HandleAnimTrigger (Xbox 0x25e80): every trigger (triggers.h) */
    void (*trigger)(struct AnimFigure *, const struct AnimTrigger *);
    void *owner;                 /* the controller (for its trigger handler) */
};

/* Animation set accessors (ClAnimBin). */
uint32_t anim_set_bone_count(const uint8_t *set);
int anim_set_end_time(const uint8_t *set, int slot);   /* -1: no animation in the slot */
int anim_set_recoil(const uint8_t *set, int slot);    /* the animation's +0x3e flag: the back may recoil */
int anim_set_loops(const uint8_t *set, int slot);      /* the animation's +0x12 byte: it loops */
const uint8_t *anim_set_bone_header(const uint8_t *set, int slot, int bone);
/* The set's list of bones of a kind (4, 5: jaw; 6: back/twist; 8: head), NULL if none. */
const uint32_t *anim_set_bone_index(const uint8_t *set, int kind, uint32_t *count);

/* The ClNoamFigureXbox constructor (Xbox 0x2b9a0 with the base ClNoamFigure one 0x29ca0;
 * PS2 ClNoamFigurePs2 0x1a3ae0): every field to its start value (no animation, speed and
 * root scale 1, no box yet), `owner` the controller, `set` the animation set (CAnimObj
 * +0x44c's data), `mesh` and the three assets kept. Then the set-up step (Xbox 0x28030):
 * with a set, the two stream tables, the lip streams and the per-bone table (bone_count
 * entries each, zeroed; calloc'd, never freed: the figure's destructor is not ported), the
 * head rotations (0, 0, 0, 1), and `changed` (anim_figure_configure_bones) called once.
 * Without a set the figure stays without them (the original too). The skin-matrix arrays
 * and the drawing fields are left out. */
void anim_figure_construct(struct AnimFigure *f, void *owner, const uint8_t *set,
                           const uint8_t *mesh, const void *a454, const void *a458,
                           const void *a45c);

void anim_figure_start(struct AnimFigure *f, int anim, float speed, int loop);
void anim_figure_blend(struct AnimFigure *f, int anim, uint32_t length, int sync, float speed,
                       int loop, int start_time);
/* dt: elapsed ticks before the speed is applied. */
void anim_figure_update_time(struct AnimFigure *f, uint32_t dt);
void anim_figure_update_blending(struct AnimFigure *f);
/* CalculateRootBoneTranslation (PS2 0x197520, Xbox 0x286b0): add this frame's movement of
 * the root bone, times root_scale, to root_motion (the character moves by it). */
void anim_figure_root_motion(struct AnimFigure *f);

#endif
