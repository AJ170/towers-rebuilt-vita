/* ClSpawner (record type 0x0f) and ClSiegeLadder (type 0x18, built on it): objects that keep a
 * pool of up to 9 other objects (characters the level made earlier) and put them into the level
 * when a script asks (SpawnAnObject), at the spawner's place - for a siege ladder at its top.
 *
 * They are not characters: ClSpawner derives from ClGameObj, not CActor. The levels have no
 * other character classes than CActor and the warg (PS2 symbols: only CActor and ClActorWarg;
 * Xbox: only the vtables 0x1741c0 and 0x1743c8 point into CActor's functions).
 *
 * Xbox: ClSpawner vtable 0x174b60 (ctor 0x934c0, Init 0x934a0, Update 0x92fe0, SpawnObject
 * 0x930f0 at +0xc4, AddToPool 0x93250, RemoveFromPool 0x93320, spawnedObjIsAlive 0x93460),
 * CreateSpawner 0xf1bb0. ClSiegeLadder vtable 0x174a90 (ctor 0x92ee0, Init 0x92d20, Update
 * 0x92390, SetActive 0x92a60, UpdateBoundingInfo 0x92df0, SpawnObject 0x92a40, getStatus
 * 0x92ce0, determineModulationColor 0x92b00, AddToDisplayList 0x925b0), createSiegeLadder
 * 0xf4ba0. PS2: ClSpawner 0x2301a0-0x2308f0, ClSiegeLadder 0x259950-0x25a630, createSpawner
 * 0x114e00, createSiegeLadder 0x112850. ClLinkedList (Xbox): removeFirstElement 0xd0990,
 * addAtTail 0xd09d0, removeElement 0xd0ab0.
 */
#ifndef LOTR_SPAWNER_H
#define LOTR_SPAWNER_H

#include "object.h"
#include "../bundle.h"

/* ClListElement (0x10 bytes) and ClLinkedList (0x0c) */
typedef struct SpawnNode {
    int32_t linked;             /* +0x00: 1 while in a list */
    struct SpawnNode *next;     /* +0x04 */
    struct SpawnNode *prev;     /* +0x08 */
    Obj *obj;                   /* +0x0c */
} SpawnNode;

typedef struct {
    int32_t count;              /* +0x00 */
    SpawnNode *head, *tail;     /* +0x04, +0x08 */
} SpawnList;

#define SPAWN_POOL 9

typedef struct Spawner {
    SpawnList waiting;          /* Xbox +0x3d0: in the pool, ready to be spawned */
    SpawnList spawned;          /* +0x3dc: out in the level */
    int32_t pooled;             /* +0x3e8: objects added to the pool (node[] in use) */
    SpawnNode node[SPAWN_POOL]; /* +0x3ec */
    /* ClSiegeLadder (Xbox offsets) */
    float alpha;                /* +0x480 (SetAlpha / GetAlpha) */
    float tint[4];              /* +0x484: setModulationColor (from determineModulationColor) */
    int32_t light_cell;         /* +0x494: the second value determineModulationColor hands on ... */
    float light_uv[2];          /* +0x498 */
    uint8_t light_lit;          /* +0x4a0 */
    const uint8_t *prop;        /* +0x4a4 (CAsset) -> +0x4ac (its ClStaticPropData, whose +0 points
                                 * at the tag 200 asset data): here that data */
    const uint8_t *texture;     /* +0x4a8: its texture (tag 300 asset data) */
    float height;               /* +0x4b0: setHeight (the record's +0x24) */
    float end[4];               /* +0x4b4: getEndPoint - the top, matrix x (0, 0, height) */
    float target[4];            /* +0x4c4: GetTargetingPosition - matrix x (0, 2, height + 1.1) */
    Obj *last;                  /* +0x4d4: what its SpawnObject put out last */
    uint32_t prop_hash;         /* the record's +0x28 / +0x2c: the assets' name hashes (port only, */
    uint32_t texture_hash;      /* for the renderer to find its copies) */
} Spawner;

/* what the ladder reaches that is drawing (NULL: nothing happens) */
typedef struct {
    /* determineModulationColor (0x92b00): the ground's light under `pos` (a point query 250
     * down, then ClCollisionTriangle::modulationColor 0x41dc0 or the world's default light
     * 0x43f90), stored with SetModulationColor (+0x44 -> tint) and +0x48 (light_cell, uv,
     * lit) */
    void (*tint)(Obj *o, const float pos[4]);
} SpawnerHooks;
extern SpawnerHooks spawner_hooks;

/* the objects themselves: the Obj with its CollObj, MotionManager and Spawner parts */
/* CreateSpawner (Xbox 0xf1bb0): the record's position (+0) and rotation (+0x0c) */
Obj *spawner_create(const uint8_t *record, uint32_t hash);
/* createSiegeLadder (0xf4ba0): position, rotation, +0x24 height, +0x28 prop and +0x2c texture
 * (looked up by name in `assets`, the last of that tag with the name), the MotionManager's
 * position / rotation, the height */
Obj *siege_ladder_create(const uint8_t *record, uint32_t hash, const Bundle *assets);

/* ClSpawner: Init (registers in the scene, empties the pool), Update (pooled objects that are
 * still active are switched off; one spawned object that went back into its pool moves to the
 * waiting list), SpawnObject (kind 1 / 2 = a character starts in motion state 6) */
void spawner_init(Obj *o);
void spawner_update(Obj *o, float dt);
Obj *spawner_spawn(Obj *o, int kind);
int spawner_add_to_pool(Obj *o, Obj *g);        /* AddToPool: 0 when 9 are in already */
int spawner_remove_from_pool(Obj *o, Obj *g);   /* RemoveFromPool */
int spawner_obj_is_alive(Obj *o, Obj *g);       /* spawnedObjIsAlive: g is out and alive */
int spawner_num_alive(Obj *o);                  /* numSpawnedAlive (PS2 0x230210) */
int spawner_all_dead(Obj *o);                   /* spawnedAllDead (PS2 0x230280) */
extern const ObjClass spawner_class;
/* ClSceneRegistration::tick (0x42f40), then +0x110 bit 13 = its new sector is active */
void spawner_scene_tick(Obj *o);

/* ClSiegeLadder */
void siege_ladder_init(Obj *o);
void siege_ladder_update(Obj *o, float dt);
void siege_ladder_set_active(Obj *o, int on);
void siege_ladder_set_position(Obj *o, float x, float y, float z);   /* CCollObj's, with its box */
void siege_ladder_update_bounding_info(Obj *o);
Obj *siege_ladder_spawn(Obj *o, int kind);      /* SpawnObject: always kind 0, remembered */
/* getStatus (0x92ce0): 1 = raised (rot.x below 0.3, a double on the Xbox too) */
int siege_ladder_status(const Obj *o);

/* What drawing a siege ladder needs (ClSiegeLadder::AddToDisplayList 0x925b0 draws each part
 * of its static prop model with its world matrix, alpha and tint, textured, through
 * ClStaticPropData 0x3d8a0; then a debug line from it to its top and, with names on, its name).
 * The game side only says what to draw: the platform layer draws it. */
typedef struct {
    const Obj *obj;
    uint32_t prop_hash, texture_hash;   /* the model (tag 200) and texture (tag 300) asset names */
    const uint8_t *model, *texture;     /* their data in the level bundle (NULL: not found) */
    const float *matrix;                /* 16 floats, rows (row 3 = position): the world matrix */
    float alpha;                        /* +0x480 */
    float tint[4];                      /* +0x484: the modulation colour (r, g, b, a) */
    float top[4];                       /* +0x4b4: its top (the debug line's end) */
} SiegeLadderView;
/* 1 and *v filled when the ladder is drawn this frame: +0x110 bits 12 and 15 (flags101 bits 4
 * and 7) and its sector active (ClWorld::isSectorActive 0x434b0), as AddToDisplayList tests */
int siege_ladder_view(const Obj *o, SiegeLadderView *v);
/* every siege ladder of the level drawn this frame, at most `max`; returns how many */
int siege_ladder_views(SiegeLadderView *out, int max);
extern const ObjClass siege_ladder_class;

/* SpawnObject through the class (vtable +0xc4): the ladder's or the spawner's */
Obj *obj_spawn(Obj *o, int kind);
void spawner_bindings_install(void);   /* spawner_bindings.c: the scripts' spawner commands */

#endif
