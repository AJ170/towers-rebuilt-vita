/* Flocks: birds (flying) and fish or bats (swimming) that move as a group inside a box
 * (ClFlockManager / ClFlockGroup / ClFlockerObj).
 *
 * Replaces (PS2 / Xbox): ClFlockManager initialize 0x293510 / 0x89bf0, reset 0x293460 / 0x89c60,
 * requestFlock 0x2932f0 / 0x89cb0, addFlockActor 0x2931a0 / 0x89d50, update 0x292e60 / 0x8c340;
 * ClFlockerObj initialize 0x293b20 / 0x899b0, setState 0x293720 / 0x89ad0, tick 0x293890 /
 * 0x89b60, isDoneInitializing 0x293b10 / 0x89ac0; tickFly 0x291aa0 / 0x89e40, tickSoloFly
 * 0x290c70 / 0x8a7f0, tickSwim 0x28f750 / 0x8af30, tickSoloSwim 0x28e780 / 0x8ba80, the speed
 * limit (inlined on the PS2) / 0x89e00. The port follows the Xbox.
 *
 * Every frame each flocker steers (boids): away from the box's walls, away from neighbours that
 * are too close (swimmers also from the player), towards the neighbours' centre, along their
 * average velocity, plus a random wander; a flocker flies alone for a while now and then (the
 * solo ticks: walls, crowding and the centre only). The steering, times a random 0.?-1.? and dt,
 * changes its velocity (capped); the velocity moves it; its actor gets the position, a pitch from
 * the climb and a heading from the flat direction, and an animation when it starts climbing or
 * diving or now and then.
 */
#ifndef LOTR_FLOCKS_H
#define LOTR_FLOCKS_H

#include "object.h"

#include <stdint.h>

typedef struct Flocker {        /* ClFlockerObj, 0x3c bytes on the Xbox (a ClListElement) */
    struct Flocker *next;       /* +0x04 */
    float pos[4];               /* +0x0c */
    float vel[4];               /* +0x1c */
    float heading;              /* +0x2c */
    int16_t anim_timer;         /* +0x30: ms until the next random animation */
    int16_t solo_timer;         /* +0x32: ms of flying alone (< 1 = with the flock) */
    int32_t state;              /* +0x34: 0 dive, 1 / 2 climb */
    Obj *actor;                 /* +0x38 */
} Flocker;

#define FLOCK_GROUPS 10
#define FLOCKERS     40

typedef struct {                /* ClFlockGroup, 0x40 bytes (Xbox 0x439a30) */
    float min[4];               /* +0x00: the box */
    float max[4];               /* +0x10 */
    uint8_t kind;               /* +0x30: 0 free, 1 fly, 2 swim */
    uint8_t ready, f32;         /* +0x32, +0x33 (cleared when a flocker is not ready) */
    Flocker *list[FLOCKERS];    /* +0x34: the flockers, in order (count +0x34, head +0x38) */
    int count;
} FlockGroup;

typedef struct {
    FlockGroup group[FLOCK_GROUPS];
    Flocker flocker[FLOCKERS];  /* (Xbox 0x4390a8, 0x3c apart) */
    int free_[FLOCKERS], nfree; /* the pool list */
} FlockManager;

extern FlockManager flock_manager;
extern float flock_two_pi;      /* Xbox 0x439a28 (set at start-up) */

typedef struct {
    /* CAnimObj::SetNextAnim(anim, 3, 0, 0, speed, 1, 0) (Xbox 0x86580) */
    void (*set_next_anim)(Obj *actor, int anim, float speed);
    void (*set_shadows)(Obj *actor, int on);    /* CAnimObj::SetShadows (0x86660) */
} FlockHooks;
extern FlockHooks flock_hooks;

void flock_manager_init(void);                                  /* 0x89bf0 */
void flock_manager_reset(void);                                 /* 0x89c60 */
int flock_request(int kind, const float min[4], const float max[4]);   /* 0x89cb0: group 1.., 0 = none */
void flock_add_actor(int group, Obj *actor);                    /* 0x89d50 */
void flock_manager_update(int ms);                              /* 0x8c340 */

void flocker_init(Flocker *f, Obj *actor, const float a[4], const float b[4]);   /* 0x899b0 */
void flocker_set_state(Flocker *f, int state);                  /* 0x89ad0 */
void flocker_place(Flocker *f);                                 /* 0x89b60 */
/* the four steering ticks (ms of frame time): fly / swim, with the flock or alone */
void flocker_tick(Flocker *f, FlockGroup *g, float ms, int swim, int solo);

#endif
