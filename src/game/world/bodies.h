/* Bodies: the pieces a destroyed static prop breaks into, each a small tetrahedron of four
 * points on springs that falls, bounces off the ground and off the other pieces, and is pushed
 * by blasts (ClTetraBody / ClBodyManager).
 *
 * Replaces (PS2 / Xbox): ClTetraBody initialize 0x247d80 / 0xdbc80, setup 0x247c70 / 0xdbe40,
 * update 0x2476b0 / 0xdd1c0, collide 0x246b00 / 0xdc570, the edge springs (inlined on the PS2) /
 * 0xdc390, bounce 0x246900 / 0xdcb90, computeCentroid 0x246810 / 0xdce40; ClBodyManager
 * initialize 0x26f6c0 / 0x88290, requestBody 0x26f1b0 / 0x88150 (with the removal 0x88110),
 * generateBody 0x26f2c0 / 0x88250, collide 0x26f3a0 / 0x87e80, update 0x26f5e0 / 0x881c0.
 * The prop side (associateProp 0xdcf10, updateProp 0xdc010: the prop's bone follows the body)
 * goes through `body_hooks`. The port follows the Xbox.
 *
 * Each frame an attached body (active): every point gets the blasts' push added to its
 * velocity, moves by velocity x dt; the lowest point is traced from its last position, and on a
 * hit its velocity is reflected off the ground (x 0.?, the others averaged with it) and the body
 * moved back out; the six edges are pulled back to their rest length twice; gravity; the prop
 * follows; after its lifetime it is dead and the manager takes it back. The manager also pushes
 * bodies apart whose centres come closer than a set distance.
 */
#ifndef LOTR_BODIES_H
#define LOTR_BODIES_H

#include "object.h"

#include <stdint.h>

typedef struct {                /* ClTetraBody, 0x128 bytes on the Xbox */
    int32_t edge[6][2];         /* +0x00: point pairs */
    float v[4][4];              /* +0x30: the points */
    float pv[4][4];             /* +0x70: last frame's points */
    float vel[4][4];            /* +0xb0 */
    float centre[4];            /* +0xf0 */
    float origin[4];            /* +0x100 */
    uint8_t active;             /* +0x110: attached to a prop */
    uint8_t dead;               /* +0x111 */
    float lifetime;             /* +0x114: the prop's (+0x5e8) */
    float age;                  /* +0x118 */
    int32_t frames;             /* +0x11c: updates since setup */
    Obj *prop;                  /* +0x120 */
    int32_t bone;               /* +0x124 */
} TetraBody;

#define BODY_POOL 0x80

typedef struct {
    TetraBody body[BODY_POOL];
    struct { TetraBody *body; float time; } elem[BODY_POOL];
    int active[BODY_POOL], nactive;     /* smBodyList (Xbox 0x4383f8 / head 0x4383fc) */
    int free_[BODY_POOL], nfree;        /* smBodyPool (0x438404) */
    int32_t num_bodies;                 /* smNumBodies (0x4383e4) */
    float elapsed;                      /* smElapsedTime (0x4383e0) */
} BodyManager;

extern BodyManager body_manager;

typedef struct {
    /* ClProp's bone matrix (0x90de0 get / 0x90e20 set), 16 floats, rows */
    int (*get_bone)(Obj *prop, int bone, float m[4][4]);
    void (*set_bone)(Obj *prop, int bone, const float m[4][4]);
    float (*prop_lifetime)(Obj *prop);          /* ClProp +0x5e8 */
} BodyHooks;
extern BodyHooks body_hooks;

void tetra_init(TetraBody *b);                                  /* 0xdbc80 */
void tetra_setup(TetraBody *b, const float pos[4]);             /* 0xdbe40 */
void tetra_update(TetraBody *b, float dt);                      /* 0xdd1c0 */
void tetra_collide(TetraBody *b);                               /* 0xdc570 */
void tetra_springs(TetraBody *b);                               /* 0xdc390 */
void tetra_bounce(TetraBody *b, const float at[4], float amount); /* 0xdcb90 */
void tetra_centroid(TetraBody *b);                              /* 0xdce40 */

void body_manager_init(void);                                   /* 0x88290 */
int body_request(void);                                         /* 0x88150: element index, -1 = none */
void body_remove(int elem);                                     /* 0x88110 */
TetraBody *body_generate(const float pos[4]);                   /* 0x88250 */
void body_manager_collide(float dt);                            /* 0x87e80 */
void body_manager_update(float dt);                             /* 0x881c0 */

#endif
