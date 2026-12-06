/* Animation triggers and the figure's per-frame update.
 *
 * PS2: UpdateTriggers 0x1995e0, updateSoundTriggers 0x198e80, Update 0x19a130.
 * Xbox: UpdateTriggers 0x2a610, the sound triggers 0x2ab50, the data-trigger collector
 * 0x27e50, Update 0x2b420. Every trigger goes to ClNoamController::HandleAnimTrigger
 * (Xbox 0x25e80), which posts it to the character as a message (type 0x2d); that part
 * belongs to the controller.
 */
#ifndef LOTR_ANIM_TRIGGERS_H
#define LOTR_ANIM_TRIGGERS_H

#include <stdint.h>

struct AnimFigure;

enum {
    ANIM_TRIG_BLEND_DONE = 0,   /* anim -1: a blend finished */
    ANIM_TRIG_END = 1,          /* the animation reached its end this frame */
    ANIM_TRIG_NEAR_END = 2,     /* ... is within 50 ticks of it */
    ANIM_TRIG_DATA = 3,         /* a data trigger of the animation (data, value) */
    ANIM_TRIG_SOUND = 6,        /* a sound trigger: sound id, its second word, the volume */
    ANIM_TRIG_TICK = 7,         /* the animation's single marked tick */
    ANIM_TRIG_TICKS = 8,        /* one of its list of marked ticks */
};

/* HandleAnimTrigger's arguments (PS2: uint anim, TriggerType, const ClAnimTriggerData *,
 * uint, ClVector, int, float, float). */
struct AnimTrigger {
    int anim;
    int type;
    const uint8_t *data;
    uint32_t value;
    float vec[4];          /* always (0, 0, 0, 1) from the figure */
    int sound;             /* -1 unless a sound trigger */
    uint32_t sound_word;   /* the sound entry's second word (passed on as a float) */
    float volume;          /* 1 unless a sound trigger */
};

/* The data triggers collected this frame (figure +0x11c: count, then 16-byte entries). The
 * original has room for 63 and never checks; the port stops at 63. */
#define ANIM_DATA_TRIGGERS 63
struct AnimDataTrigger {
    int anim;
    const uint8_t *data;   /* the trigger's 0x18-byte record */
    uint32_t value;
};

void anim_figure_update_triggers(struct AnimFigure *f);
/* the sound and marked-tick triggers of `anim` between ticks prev and time */
void anim_figure_sound_triggers(struct AnimFigure *f, int anim, uint32_t prev, uint32_t time);

/* ClNoamFigure::Update: advance by dt ticks (before the speed), fire the triggers, move the
 * root, ask for the attack twist. */
void anim_figure_update(struct AnimFigure *f, uint32_t dt);

#endif
