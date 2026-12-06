/* Boulders: props that a script sets rolling (StartBoulderRoll / BoulderHit) and that roll under
 * gravity, bounce off the world and crush the hero or enemies they run into (ClBoulder /
 * ClBoulderManager).
 *
 * Replaces (PS2 / Xbox): ClBoulder ctor 0x274400 / 0x88480, reset (inlined on the PS2) / 0x88590,
 * setup (inlined) / 0x88650, activate 0x273910 / 0x88710, resolveCollisions 0x273550 / 0x88870,
 * update 0x271ed0 / 0x88dd0; ClBoulderManager registerBoulderProp 0x271960 / 0x88c70,
 * startBoulderProp 0x271c40 / 0x88c20, initialize 0x271cd0 / 0x89210, update 0x2718f0 / 0x89220.
 * The port follows the Xbox (much simpler there: the PS2 inlines the vector and matrix helpers).
 *
 * Each frame a rolling boulder (state 1) gets gravity -(weight / C) and, while its push lasts,
 * the push x that; the acceleration (that / (gravity x inertia factor)) changes its velocity, the
 * velocity its position. A sphere of its radius penetrating the world from its last position is
 * resolved: the velocity loses the part along the triangle's normal (x the restitution), the move
 * is tried again (up to 5 times), and the boulder spins about (move x normal) at speed / inertia.
 * A prop it hits that breaks things (+0x124 bit 5) breaks it (damage state 1, 6); an actor (types
 * 1 / 3) within radius + 0.5 gets message 0x32 and breaks it too (state 2). Then the prop gets the
 * new position and the rotation turned by the spin.
 */
#ifndef LOTR_BOULDERS_H
#define LOTR_BOULDERS_H

#include "object.h"

#include <stdint.h>

typedef struct {                /* ClBoulder, 0xc0 bytes on the Xbox */
    float restitution;          /* +0x00: "CfR" (1.7) */
    float weight;               /* +0x04: (100) */
    float radius;               /* +0x08 */
    float inertia_factor;       /* +0x0c: (4) */
    uint8_t world_only;         /* +0x10: "world collide" (dev menu; 0) */
    Obj *prop;                  /* +0x14 */
    float gravity;              /* +0x18: -(weight / C) */
    float start_pos[4];         /* +0x1c */
    float pos[4];               /* +0x2c */
    float start_vel[4];         /* +0x3c */
    float vel[4];               /* +0x4c */
    float f5c[4];               /* +0x5c */
    float axis[4];              /* +0x6c: the spin axis */
    float start_spin;           /* +0x7c */
    float spin;                 /* +0x80 */
    float start_rot[4];         /* +0x84 */
    float rot[4];               /* +0x94 */
    float inertia;              /* +0xa4: radius^2 x C */
    int32_t state;              /* +0xa8: 0 waiting, 1 rolling, 2 broken */
    float push_time;            /* +0xac */
    float push[4];              /* +0xb0 */
} Boulder;

#define BOULDERS 16

typedef struct {
    Boulder b[BOULDERS];        /* Xbox 0x438440 */
    int count;                  /* 0x438420 */
} BoulderManager;

extern BoulderManager boulder_manager;
extern float boulder_spin_scale;        /* Xbox 0x438438 */

typedef struct {
    void (*set_damage_state)(Obj *prop, int state, int how);   /* ClProp::SetDamageState 0x91d40 */
    /* MessageManager 0xc72a0: the boulder (its prop) crushes an actor (amount 0x32) */
    void (*crush)(Obj *prop, Obj *actor, int amount);
} BoulderHooks;
extern BoulderHooks boulder_hooks;
/* the oracle's check of each world query (0 penetrating, 1 sphere collision); NULL = none */
struct CollArg;
extern void (*boulder_query_check)(int kind, const struct CollArg *in, const struct CollArg *out);

void boulder_construct(Boulder *b);                             /* 0x88480 */
void boulder_reset(Boulder *b);                                 /* 0x88590 */
void boulder_setup(Boulder *b, Obj *prop, float radius);        /* 0x88650 */
void boulder_activate(Boulder *b, float speed, float push_time); /* 0x88710 */
void boulder_update(Boulder *b, float dt);                      /* 0x88dd0 */
/* resolveCollisions: the penetration `a` resolved, up to `depth` more tries */
void boulder_resolve(Boulder *b, const struct CollArg *a, float dt, int depth);   /* 0x88870 */

void boulder_manager_init(void);                                /* 0x89210 */
void boulder_register(Obj *prop, float radius);                 /* registerBoulderProp 0x88c70 */
void boulder_start(Obj *prop, float speed, float push_time);    /* startBoulderProp 0x88c20 */
void boulder_manager_update(float dt);                          /* 0x89220 */

#endif
