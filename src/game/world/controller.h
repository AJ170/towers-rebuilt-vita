/* State controllers: the bridge between an actor's inputs and its state machines.
 * Layout and behaviour: docs/actors.md. */
#ifndef LOTR_CONTROLLER_H
#define LOTR_CONTROLLER_H

#include "machine.h"

/* exe data (SLUS_205.78 0x381318-0x381360, Xbox 0x19ca08-0x19ca1c) */
#define FRAMEWISE_BRAININPUTS            0x0E8A07AFFF7FF9E6ull
#define PERSISTENT_BRAININPUTS           0x0001400000000000ull
#define OFFSCREEN_CAUSEEVAL_BRAININPUTS  0x04008033FF4B81F6ull
#define FRAMEWISE_ANIMINPUTS             0x1D6C0090C3E00300ull
#define PERSISTENT_ANIMINPUTS            0x8000000000100080ull
#define OFFSCREEN_CAUSEEVAL_ANIMINPUTS   0x4000D800D2000B6Eull

typedef struct {                /* CBrainStateController, 0x44 bytes in the original */
    float limit;                /* +0x00: random time limit of the current state */
    Obj *actor;                 /* +0x08 */
    uint64_t inputs;            /* +0x10 */
    uint64_t evaluated;         /* +0x18: inputs at the last evaluation */
    uint64_t at_change;         /* +0x20: inputs at the last state change */
    uint64_t lockout;           /* +0x28 */
    BrainMachine *machine;      /* +0x30 */
    struct Brain *brain;        /* +0x34: CBrain (its body's on-screen flag is read) */
    int32_t state;              /* +0x38 */
    int32_t prev_state;         /* +0x3c */
    float time;                 /* +0x40: time in the current state */
} BrainController;

void brain_ctrl_init(BrainController *c);                           /* ctor 0x134040 */
void brain_ctrl_set_machine(BrainController *c, BrainMachine *m, int state); /* 0x133bd0 */
void brain_ctrl_update(BrainController *c, float dt);               /* 0x133d00 */
void brain_ctrl_input(BrainController *c, int input);               /* 0x134010 */
void brain_ctrl_clear_input(BrainController *c, int input);         /* 0x133ff0 */
int brain_ctrl_test_input(const BrainController *c, int input);     /* 0x133fb0 */

#endif
