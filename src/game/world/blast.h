/* Blasts: the shock waves of explosions (ClBlast / ClBlastManager).
 *
 * Replaces (PS2 / Xbox): ClBlast::initialize (Xbox 0x877f0), ClBlast::update (Xbox 0x87820),
 * ClBlast::applyBlastToPos 0x24d4f0 / 0x87860, ClBlastManager::initialize 0x24dd70 / 0x87d80,
 * createBlast 0x24d960 / 0x87ca0, applyBlastToPos 0x24dae0 / 0x87b80, update 0x24dcb0 / 0x87e00.
 * The port follows the Xbox.
 *
 * A blast is a shock front that leaves its centre at the blast record's SPEED. A point at
 * distance d is under pressure while d / SPEED <= t <= d / SPEED + TERMINATE_TIME (t = the
 * blast's age), with the Friedlander wave p = AMB + PEAK x e^(-DECAY f) x (1 - f),
 * f = (t - d / SPEED) / INFLECT_TIME; the push is the direction from the centre x p x
 * SURFACE_AREA, the damage MAX_DAMAGE x p / PEAK x (1 - min(d, MAX_RADIUS) / MAX_RADIUS). A blast
 * ends once its age passes TERMINATE_TIME. The manager keeps a pool of 32.
 *
 * Immunity (the record's IMMUNE bits): bit 0 = the blast's owner, bits 1-4 = objects of record
 * type 1 (hero), 2 (fellowship), 23 (NPC), 3 (enemy). Blast type 8 electrifies actors that can
 * be (flags114 bit 9) while it hurts them (flags49c bit 16; CActor::electrify, sound 0x793) and
 * clears the mark once the front has passed.
 */
#ifndef LOTR_BLAST_H
#define LOTR_BLAST_H

#include "object.h"

#include <stdint.h>

typedef struct {                /* ClBlast, 0x2c bytes on the Xbox */
    int32_t type;               /* +0x00: the blast record's id (-1 = none) */
    float pos[4];               /* +0x04 */
    uint8_t active;             /* +0x14 */
    int32_t frames;             /* +0x18: updates while active (never reset) */
    float elapsed;              /* +0x1c */
    float f20;                  /* +0x20 (unused) */
    float front;                /* +0x24: when the front reached the last point asked about */
    Obj *owner;                 /* +0x28 */
} Blast;

#define BLAST_POOL 32

typedef struct {
    Blast pool[BLAST_POOL];
    int active[BLAST_POOL], nactive;    /* the active list, oldest first */
    int free_[BLAST_POOL], nfree;       /* the free list, in the order they come back */
    int32_t num_blasts;                 /* smNumBlasts (Xbox 0x438388) */
} BlastManager;

extern BlastManager blast_manager;

typedef struct {
    void (*electrify)(Obj *actor);      /* CActor::electrify (Xbox 0x825c0) */
    /* ClGameSound::playSfx(id, 1.0, 0, pos, -1.0, 0, 0) (Xbox 0xc3b90) */
    void (*play_sfx)(int id, const float pos[4]);
    int (*rand)(void);                  /* the C library's rand (the explosion sound's pick) */
} BlastHooks;
extern BlastHooks blast_hooks;          /* NULL entries: nothing happens / rand() = 0 */

void blast_init(Blast *b);                                       /* 0x877f0 */
void blast_update(Blast *b, float dt);                           /* 0x87820 */
/* the pressure, push and damage at `pos` (obj = the object there, or NULL). Returns 0 and
 * writes nothing when the object is immune to it */
int blast_apply(Blast *b, Obj *obj, const float pos[4], float *pressure, float push[4],
                float *damage);                                  /* 0x87860 */

void blast_manager_init(void);                                   /* 0x87d80 */
void blast_create(int type, const float pos[4], Obj *owner);     /* createBlast 0x87ca0 */
/* every active blast's pressure, push (w starts at 1) and damage at pos, summed. If `types`
 * (a list ending in -1) holds the type of a blast that hurts, its centre goes to hit_pos and
 * 1 is returned */
/* (the port's) The Xbox takes a blast's or a fire's damage (blast_apply_to_pos) in every frame of the time it lasts: at 60 frames
 * a second twice what its own 30 gave (TooTawersRecomp's find: a gate fell to the catapults ten times as fast at 300). With
 * rate_fix set the damage is taken only in the frames blast_due is set: once in each 1/30 s of the game's time. rate_fix also
 * scales the fall's acceleration (obj2world_handle). Off (0) where nothing sets it: the tests compare with the Xbox as it is. */
extern int rate_fix, blast_due, blast_takes;
extern float blast_taken;      /* (tests, LOTR_BLAST_LOG: the damage taken and how often) */
int blast_apply_to_pos(Obj *obj, const float pos[4], float *pressure, float push[4],
                       float *damage, float hit_pos[4], const int32_t *types);   /* 0x87b80 */
void blast_manager_update(float dt);                             /* 0x87e00 */

/* SetBlastThrowParams' values (Xbox 0x438394 / 0x438398 / 0x43839c), for CActor's blast
 * reaction (0x834b0: actor_struck_by_explosion_launch): a = the launch's speed, b = its
 * time x 4 (below 0: no reaction), dir = the spin */
typedef struct { float a, b; float dir[4]; } BlastThrowParams;
extern BlastThrowParams blast_throw_params;

#endif
