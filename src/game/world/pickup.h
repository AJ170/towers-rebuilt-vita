/* Pickups: health, arrows, the elf stone and the rest (ClPickupObj, ClPickupManager).
 *
 * Replaces (PS2 / Xbox), following the Xbox:
 *   ClPickupObj: the constructor 0x2300e0 / 0x8f3a0, setup 0x22feb0 / 0x8f410, spawnPickup
 *     0x22fdd0 / 0x8f640, despawnPickup 0x22fd50 / 0x8f700, Update 0x22f950 / 0x8f820,
 *     isPickupUseful 0x22f4d0 / 0x8fb60, handlePickup 0x22f670 / 0x8f960, checkPickup 0x22fc20 /
 *     0x8fce0, HandleMessage 0x22f450 / 0x8fc60.
 *   ClPickupManager: initialize / reset 0x23fe60 / 0x8edd0, the asset tables' getters / setters
 *     0x8ef10-0x8f030, getPickupDuration 0x23fdb0 / 0x8ee60, addToFreePool 0x23fd50 / 0x8f060,
 *     requestPickup 0x23f440 / 0x8f180, the element release 0x8eeb0, generatePickup 0x23f6c0 /
 *     0x8f2e0, checkPickups 0x23f7f0 / 0x8f0a0, update 0x23fb60 / 0x8f230.
 *
 * Pickup types: 0 small healing, 1 orc draught (full health), 2-3 experience, 4 cake (CAKE_HEAL),
 * 5 cake (full health), 6 / 7 small / large arrows, 8 elf stone (experience = ELF_STONE), 10-13
 * pickup classes (ClPlayerStats::getPickupFromPickupClass chooses). A pickup is taken when the
 * player comes within its radius (4) across and twice its height (6) up or down, and it is of use
 * (health or arrows not full, experience not at 100,000...): it gets the Pickup message (0x0d),
 * which does the effect, plays its sound and despawns it.
 */
#ifndef LOTR_PICKUP_H
#define LOTR_PICKUP_H

#include "object.h"

#include <stdint.h>

#define PICKUP_TYPES 14

/* ClPickupObj (0x438 bytes on the Xbox; the fields after the CGameObj part) */
typedef struct {
    Obj obj;                    /* type OBJT_PICKUP; flags101 bit 5 = in an active sector (Xbox
                                 * +0x110 bit 13), flags102 bit 1 = rendered (bit 17) */
    float pos_w;                /* +0xfc (the position's 4th lane) */
    int32_t type;               /* +0x3d0 */
    uintptr_t static_mesh, mesh, anim, diffuse, gloss;   /* +0x3d4 .. +0x3e4 (assets) */
    int32_t particle_id;        /* +0x3e8: -1 none */
    uintptr_t static_data;      /* +0x3ec: the static mesh's +0xc */
    uintptr_t model;            /* +0x3f0: the ClNoamController of a mesh + anim pickup */
    uint32_t particle;          /* +0x3f4: the effect's handle */
    uint32_t flags;             /* +0x3f8: bit 0 taken, 1 spawned, 2 despawned, 3 never times out */
    float duration;             /* +0x3fc: seconds; 0 = for ever */
    float timer;                /* +0x400 */
    float spawn_pos[4];         /* +0x404 */
    int32_t heal_small, orc_draught, cake_heal, cake, small_arrows, large_arrows, elf_stone;
                                /* +0x414 .. +0x42c: pickup record 0's values */
    float radius, height;       /* +0x430 (4), +0x434 (6) */
} PickupObj;

typedef struct {
    /* the scene registration (ClSceneRegistration::registerObject 0x42ed0 / unregisterObject
     * 0x430a0) */
    void (*scene_register)(PickupObj *p);
    void (*scene_unregister)(PickupObj *p);
    int (*sector_active)(PickupObj *p);   /* ClWorld::isSectorActive(+0x11a) (NULL: yes) */
    /* ClParticleManager::generateParticle(id, pos, dir, -1) 0x8e470 / destroyParticle 0x8e1b0 */
    uint32_t (*particle_create)(int id, const float pos[4], const float dir[4]);
    void (*particle_destroy)(uint32_t handle);
    void (*play_sfx)(int id);           /* ClGameSound::playSfx(id, 1, 0, 0, 1, 0) 0xc3640 */
    /* a ClNoamController for a mesh + anim pickup (0x26a30 + init 0x25980; NULL: none, setup
     * stops there as on the Xbox when the allocation fails) */
    uintptr_t (*model_create)(PickupObj *p);
    void (*update_bounds)(PickupObj *p);    /* UpdateBoundingInfo 0x8f8e0 (vtable +0x6c) */
} PickupHooks;
extern PickupHooks pickup_hooks;
extern const ObjClass pickup_class;

/* a type's static model and texture by asset name (port only: for the drawing) */
extern uint32_t pickup_look[PICKUP_TYPES][2];
struct Bundle;
Obj *pickup_create(const uint8_t *record, uint32_t hash, const Bundle *b);   /* createPickup 0xf4380; NULL: into the pool */

/* ---- ClPickupObj ---- */
void pickup_construct(PickupObj *p, int type);                       /* 0x8f3a0 */
void pickup_setup(PickupObj *p, const float pos[4], int type);       /* 0x8f410 (its 2nd vector) */
void pickup_spawn(PickupObj *p);                                     /* 0x8f640 */
void pickup_despawn(PickupObj *p);                                   /* 0x8f700 */
void pickup_update(PickupObj *p, float dt);                          /* 0x8f820 */
int pickup_is_useful(const PickupObj *p);                            /* 0x8fb60 */
void pickup_handle(PickupObj *p);                                    /* handlePickup 0x8f960 */
int pickup_check(PickupObj *p, Obj *actor, const float pos[4]);      /* checkPickup 0x8fce0 */
void pickup_handle_message(Obj *o, int type, Msg *m);                /* 0x8fc60 */

/* ---- ClPickupManager ---- */
typedef struct {
    PickupObj *obj;             /* +0x0c */
    float time;                 /* +0x10: smElapsedTime when it was handed out */
} PickupElem;
#define PICKUP_ELEMS 256
typedef struct {
    PickupElem elem[PICKUP_ELEMS];
    int nelem;
    int active[PICKUP_ELEMS], nactive;  /* smPickupList (0x43af38), oldest first */
    int free_[PICKUP_ELEMS], nfree;     /* smPickupPool (0x43af2c) */
    int32_t num_pickups;                /* smNumPickups (0x43ad90) */
    int32_t per_type[PICKUP_TYPES];     /* smNumPickupsPerType (0x43aee4) */
    float elapsed;                      /* smElapsedTime (0x43ad8c) */
    uintptr_t anim[PICKUP_TYPES], gloss[PICKUP_TYPES], mesh[PICKUP_TYPES], static_mesh[PICKUP_TYPES],
              diffuse[PICKUP_TYPES];    /* 0x43ad94, 0x43ae74, 0x43ae04, 0x43adcc, 0x43aeac */
    int32_t particle_id[PICKUP_TYPES];  /* 0x43ae3c */
} PickupManager;
extern PickupManager pickup_manager;

void pickup_manager_init(void);                       /* 0x8edd0 (the pool is left behind) */
float pickup_duration(int type);                      /* 0x8ee60 */
void pickup_set_static_mesh(int type, uintptr_t a);   /* 0x8ef10 */
void pickup_set_mesh(int type, uintptr_t a);          /* 0x8ef30 */
void pickup_set_anim(int type, uintptr_t a);          /* 0x8ef50 */
void pickup_set_diffuse(int type, uintptr_t a);       /* 0x8ef70 */
void pickup_set_particle(int type, int32_t id);       /* 0x8ef90 */
void pickup_add_to_free_pool(PickupObj *p);           /* 0x8f060 */
PickupElem *pickup_request(int type);                 /* 0x8f180 */
/* a pickup of `type` set up at `b`, then moved to `a`, spawned and registered */
void pickup_generate(const float a[4], const float b[4], int type);     /* 0x8f2e0 */
int pickup_check_all(Obj *actor, const float pos[4]); /* checkPickups 0x8f0a0 */
void pickup_manager_update(void);                     /* 0x8f230: releases despawned pickups */

/* ---- the script commands (item_bindings.c) ---- */
extern uint8_t pickup_drops_enabled;                  /* gDropPickups (Xbox 0x1b0bfd) */
void gameobj_drop_pickup(Obj *o);                     /* ClGameObj::dropPickup 0x8cad0 */
typedef struct {
    void (*particle)(int32_t id, const float pos[4]); /* SetBlast's effect (NULL: pfx_generate, 3 s) */
    void (*trigger_move)(Obj *trigger, const float pos[4]);   /* CTrigger 0x96530 + 0x96180 */
} ItemHooks;
extern ItemHooks item_hooks;
/* SpawnPickup, DropPickup, HandPlacedPickup, PlayerNeedsPickup, SetBlast, SetBlastThrowParams */
void item_bindings_install(void);

#endif
