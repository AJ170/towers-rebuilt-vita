/* The instanced background crowds: ClInstancedAnimationManager (PS2 names, Xbox code).
 *
 * Xbox: initialize 0x8d800, tick 0x8d860, render 0x8dac0 (the frustum test and the display list
 * 0x51f20, drawn by 0x50fc0), setEnabled 0x8db70, addAnimatedObject 0x8df90, ClAnimation::
 * addInstance 0x8db80; the level records (object type 0x1e) go through
 * CYoGameData::createInstancedAnimation 0xf4fa0 (loadObjectInstance 0xf5bc0 -> 0xf5b90).
 * PS2: initialize 0x29b990, tick 0x29b620, render 0x29b540, addAnimatedObject 0x29b840,
 * addInstance 0x29ba00, createInstancedAnimation 0x1112d0.
 *
 * A group ("ClAnimation") is one animation controller - one figure, one animation set, one
 * looping animation - and a list of instances, each only a matrix: every instance of a group
 * shows the same pose (the Xbox draws the group's figure once per instance). The groups live in a
 * fixed table of 8 (Xbox 0x439d70, 0x1c0 bytes each; the count at 0x439d40); the table has no
 * bound check (no level has more than 6 groups). Only 00isul1 (24 instances in 5 groups), 18hole1
 * (8 in 6) and 20yard1 (10 in 2) have any. Drawing is the renderer's (level_view.c).
 */
#ifndef LOTR_CROWDS_H
#define LOTR_CROWDS_H

#include <stdint.h>

#include "bundle.h"
#include "anim/controller.h"
#include "world/collision.h"

#define CROWD_GROUPS 8

/* ClAnimation's instance (0x1a0 bytes on the Xbox, from the game's allocator) */
typedef struct CrowdInstance {
    float matrix[16];           /* +0x000: rows, the position in row 3 */
    BoundingInfo bound;         /* +0x040: an axis-aligned box -3..3 across, 0..6 up (0x6a1f0) */
    float radius_xy;            /* +0x16c: the box's half diagonal across */
    int32_t n;                  /* +0x170: the record's +8 (also its turn: (n + 1) x pi) */
    float color[4];             /* +0x174: the ground's light under it (0.5 grey, 1 alpha) */
    float uv[2];                /* +0x184: where in the light map (modulationColor) */
    uint8_t lit;                /* +0x18c */
    int32_t light;              /* +0x190: the light cell (0 none) */
    struct CrowdInstance *next; /* +0x194 */
} CrowdInstance;

/* ClAnimation (the table's entries) */
typedef struct {
    int32_t id;                 /* +0x00: the record's +4 (-1 empty) */
    int32_t count;              /* +0x04: instances */
    CrowdInstance *list;        /* +0x08: in the order added */
    const uint8_t *texture;     /* +0x0c: the record's tag-300 asset (Xbox: the CAsset - 4) */
    struct AnimController ctl;  /* +0x10: no character; the figure's pose is every instance's */
    /* port only: the assets' name hashes, for the renderer to find its copies */
    uint32_t mesh_hash, set_hash, texture_hash;
} CrowdGroup;

typedef struct {
    int count;                  /* 0x439d40 */
    CrowdGroup group[CROWD_GROUPS];
} CrowdManager;

extern CrowdManager crowd_manager;
/* setEnabled (0x8db70; SetInstancedCharactersEnabled, script command 441): 0 = neither ticked nor
 * drawn. 0x43ab70, defined in actor_bindings_anim.c; initialize sets it to 1 */
extern uint8_t instanced_characters_enabled;

/* what the crowds reach that is not ported (NULL: nothing happens) */
typedef struct {
    /* ClCollisionTriangle::modulationColor (0x41dc0) on the ground triangle under a new instance:
     * the light cell, the colour, the light-map place and "lit" (the instance keeps 0, 0.5 grey,
     * 0 0 and 0 without it) */
    void (*ground_color)(const CollTri *tri, const float pos[4], int32_t *light, float color[4],
                         float uv[2], uint8_t *lit);
} CrowdHooks;
extern CrowdHooks crowd_hooks;

/* initialize (0x8d800, from initAndLoad 0xf2c50): every entry emptied (id -1, no instances, no
 * texture), the count 0, the switch on. (The instances were the level heap's.) */
void crowd_manager_init(void);

/* createInstancedAnimation (0xf4fa0): a type-0x1e record (the object record itself) - the
 * matrix T(0, +0x10, 0) R(0, 0, (+8 + 1) pi) R(+0x20..) T(+0x14..), the assets by name (+0x38 the
 * mesh, tag 100; +0x3c the animation set, 150; +0x40 the texture, 300; the last of each in
 * `assets`), then addAnimatedObject(+4 id, ..., +8, +0xc the animation). Records whose first data
 * word is not 0 are left out (0xf5b90). */
void crowd_create(const uint8_t *record, const Bundle *assets);
/* the instance matrix createInstancedAnimation builds from the record's data (`p` = the record's
 * data + 4, the Xbox's view of it) */
void crowd_record_matrix(const uint8_t *p, float m[16]);

/* addAnimatedObject (0x8df90): the group with this id gets the instance; a new group first gets
 * its figure (ClNoamController::init 0x25980 with the set and the mesh, the texture as the
 * figure's third asset), the instance, then its animation (SetNextAnim(anim, 3, 0, 0, 1, 1, 0):
 * started, looping) */
void crowd_add(int32_t id, const float matrix[16], const uint8_t *mesh, const uint8_t *set,
               const uint8_t *texture, int32_t n, int32_t anim);

/* tick (0x8d860, the frame's milliseconds; nothing while switched off): each group's controller
 * updated, then the figure's root movement taken (and cleared) and every instance moved by it
 * (T(movement) x its matrix), its box set again round its position */
void crowd_manager_tick(uint32_t ms);

#endif
