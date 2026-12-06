/* ClSceneRegistration: objects filed into the world collision tree (see scene.c). */
#ifndef LOTR_SCENE_H
#define LOTR_SCENE_H

#include <stdint.h>

#include "collision.h"

#define SCENE_MAX 1000

/* ClObjectNode (PS2 0x50 bytes / Xbox 0x48) */
typedef struct SceneEntry {
    float pos[4];               /* +0x00: the object's position when last filed */
    float bmin[4], bmax[4];     /* +0x10, +0x20: its bounding box then */
    CollObj *obj;               /* +0x30 */
    struct SceneEntry *next;    /* +0x34 */
    struct SceneEntry *prev;    /* +0x38 */
    uint32_t node;              /* +0x3c: the tree node it is filed in (offset; 0 = none) */
    int32_t sector;             /* +0x40: -1 free */
    uint8_t active;             /* +0x44 */
    uint8_t moved;              /* +0x45 */
} SceneEntry;

/* ClSceneRegistration::ClData (Xbox at 0x3b1b20) */
typedef struct {
    int32_t mode;               /* 0 = the tree (the only mode the levels use), 1 = dense */
    SceneEntry entry[SCENE_MAX];
    SceneEntry *head, *tail;    /* the objects filed, oldest first */
    SceneEntry *free_list;
    int32_t count;
} SceneData;

extern SceneData scene;

void scene_init(void);
int scene_default_sector(const WorldColl *w);   /* the sector named "Default", else 0 */                                       /* ClData's constructor */
/* registerObject: files the object, sets its sector; returns the word stored at the object's
 * +0x118 (sector << 16 | entry index) */
uint32_t scene_register(const WorldColl *w, CollObj *o);
void scene_unregister(const WorldColl *w, CollObj *o);
/* tick: re-files the object when its bounding box changed */
uint32_t scene_tick(const WorldColl *w, CollObj *o, int *checked);
/* ClCollision::isSpherePenetratingObject / isSphereIntersectionObject: the objects only,
 * walking the tree by the per-node counts */
void world_sphere_penetrating_object(const WorldColl *w, CollArg *arg);
void world_sphere_intersection_object(const WorldColl *w, CollArg *arg);

#endif
