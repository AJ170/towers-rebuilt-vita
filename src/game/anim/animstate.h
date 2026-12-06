/* CAnimStateController: an animated object's animation inputs -> its CAnimMachine state ->
 * the animation that plays.
 *
 * PS2: SetLockOut 0x128e60, SetAnimMachine 0x128e70, Update 0x128f40, testInput 0x1296e0,
 * RememberInput 0x129720, ClearInput 0x129740, Input 0x129760, ForceState 0x129790,
 * ctor 0x1298d0. Xbox: Update 0x53170 (+ 0x53202), SetAnimMachine 0x53560, ForceState
 * 0x53000, Input 0x53090, testInput 0x53130, the state callbacks 0x52ee0 / 0x52f20 / 0x52f60,
 * the transition lookups 0x52e00 / 0x52e30 / 0x52e60, the random speed 0x52f90.
 *
 * The port follows the Xbox, which was reworked a little: the speed variation reads the
 * character's +0x30c / +0x310 (PS2 +0x310 / +0x314) and the "time limit" input goes through
 * Input (so the lock-out applies to it).
 */
#ifndef LOTR_ANIM_ANIMSTATE_H
#define LOTR_ANIM_ANIMSTATE_H

#include <stdint.h>

#include "world/machine.h"

struct AnimController;

typedef struct AnimStateController {   /* CAnimStateController (Xbox offsets) */
    float limit;                /* +0x00: transition time of the current state, in seconds */
    uint64_t inputs;            /* +0x08 */
    uint64_t evaluated;         /* +0x10: inputs at the last evaluation */
    float time_arg;             /* +0x18: passed on to the rule callbacks */
    Obj *obj_arg;               /* +0x1c: ditto */
    AnimMachine *machine;       /* +0x20 */
    int32_t parry_anim;         /* +0x28: the parry animation picked last (0x98 at first) */
    uint8_t wait;               /* +0x2c: wait for input 11 before doing anything */
    int32_t prev_state;         /* +0x30 */
    uint64_t at_change;         /* +0x38: inputs at the last state change */
    struct AnimController *ctl; /* +0x40 */
    int32_t state;              /* +0x44 */
    float time;                 /* +0x48: time in the current state */
    float lock_time;            /* +0x4c: the lock-out runs out after this */
    uint64_t locked;            /* +0x50: inputs that are ignored while it runs */
    uint64_t remembered;        /* +0x58: inputs kept over a state change */
    Obj *actor;                 /* +0x60 */
    int32_t script_anim;        /* (the port's) a script's PlayAnimation that does not loop, until it ends; -1 none */
} AnimStateController;

/* the Xbox's parry rotation (0x410a08): which of the five parry animations is next */
extern int anim_parry_index;

void anim_state_init(AnimStateController *c);
void anim_state_set_machine(AnimStateController *c, AnimMachine *m, int state);
void anim_state_update(AnimStateController *c, float dt);
void anim_state_force(AnimStateController *c, int state);
void anim_state_set_lockout(AnimStateController *c, float time, uint64_t inputs);
void anim_state_input(AnimStateController *c, int input);
void anim_state_clear_input(AnimStateController *c, int input);
void anim_state_remember_input(AnimStateController *c, int input);
int anim_state_test_input(const AnimStateController *c, int input);

/* the transition lookups (Xbox 0x52e00 / 0x52e30 / 0x52e60): time (250 ms without one),
 * start tick and cycle-dependent sync */
int anim_machine_trans_time(const AnimMachine *m, int from, int to);
int anim_machine_trans_start(const AnimMachine *m, int from, int to);
int anim_machine_trans_sync(const AnimMachine *m, int from, int to);

/* CAnimObj::SetNextAnim (Xbox 0x86580): only an animation the set has; clears +0x466 */
void animobj_set_next_anim(Obj *o, int anim, int segment, int length, int sync, float speed,
                           int loop, int start);

#endif
