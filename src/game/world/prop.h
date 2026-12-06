/* ClProp: the level's props - scenery (record type 7 "propObj") and the weapons lying in the
 * level (type 0x16 "weaponObj"). A prop has health (ClGameObj), can be hit by weapons, blasts
 * and projectiles, steps through up to three damaged models / four damaged textures as its
 * health drops, and at the end breaks into pieces (its destroyed model's parts, each carried by
 * a ClTetraBody from the bodies manager) that fall and fade out over 4 s. Props with moving
 * parts carry a ClNoamController (the weapons: their animation set and mesh).
 *
 * Written from the PS2 symbols (SLUS_205.78) and checked against the Xbox (the port follows the
 * Xbox where they differ). Xbox vtable 0x174980.
 *
 *   function                         PS2        Xbox
 *   CYoGameData::CreateProp          0x115640   0xf3ac0
 *   constructor                      0x2276c0   0x8fd80
 *   Init                             0x227440   0x8ffe0   (vtable +0x00)
 *   Update                           0x226f70   0x90240   (+0x04)
 *   SetPosition                      0x2256f0   0x91ba0   (+0x28)
 *   SetRotation                      0x225670   0x90b10   (+0x2c)
 *   SetActive                        0x225510   0x90c10   (+0x30)
 *   HandleMessage                    0x225770   0x91ac0   (+0x54)
 *   UpdateBoundingInfo               0x226770   0x91200   (+0x6c)
 *   Die                              0x226310   0x909e0   (+0x90)
 *   Ressurect                        0x226290   0x91fd0   (+0x94)
 *   applyDamage                      0x225e40   0x92000   (+0xa8)
 *   EndMovementChecks                0x224f20   0x90eb0   (+0xb4)
 *   Struck                           0x2259a0   0x91920
 *   checkForBreakage                 0x226340   0x91dc0
 *   SetDamageState                   0x226690   0x91d40
 *   setupDestroyedStaticProp         0x2252f0   0x91bf0
 *   getSubObjectMatrix / set         0x225140 / 0x225080   0x90de0 / 0x90e20
 *   ClTetraBody::associateProp       0x246420   0xdcf10
 *   ClTetraBody::updateProp          (inline)   0xdc010
 *   BoundingInfo::setObjectAligned   0x26eac0   0x6b020 (with the box 0x6a9d0)
 *   BoundingInfo::setAxisAligned(v)  0x26eda0   0x6a3f0
 *   ClStaticPropData parts / box     0x201170.. 0x3d9b0 / 0x3d9c0 / 0x3da30 / 0x3d980
 *
 * Not ported (hooks or left out): the drawing (AddToDisplayList 0x905d0, the modulation
 * colour from the world's lights 0x90f60 = prop_hooks.tint), the rumble, the oriented box of an
 * animated prop with OBB collision (getOrientedBBoxArray), the particles that follow the pieces
 * (prop_hooks.attach_particle), the Bard's control of props.
 */
#ifndef LOTR_PROP_H
#define LOTR_PROP_H

#include "object.h"
#include "collision.h"
#include "service.h"
#include "../anim/controller.h"
#include "../bundle.h"
#include "gamedb.h"
#include "bodies.h"

/* ClProp's flags (Xbox +0x5ec; PS2 +0x5dc bits 0-7, +0x5dd bits 0-2 as bits 8-10) */
enum {
    PROPF_DAMAGEABLE   = 0x001,   /* bit 0 is Obj.targetable bit 0 (SetPropIsTargettable) */
    PROPF_BARD         = 0x002,   /* setUnderBardControl */
    PROPF_DAMAGED      = 0x004,   /* a damage stage was reached (checkForBreakage) */
    PROPF_DEVASTATING  = 0x008,   /* setDevastatingBreaks: a devastating hit (kind 4) breaks it */
    PROPF_FADING       = 0x010,   /* the destroyed pieces are fading out */
    PROPF_RECORD_60    = 0x020,   /* the record's +0x60 word is not 0 (vtable +0x8c reads it) */
    PROPF_40           = 0x040,
    PROPF_BARD_GRAVITY = 0x080,   /* setBardGravity (set by the constructor and Init) */
    PROPF_LOCAL_DAMAGE = 0x100,   /* SetPropUsesLocalDamage: particles where the blow landed */
    PROPF_STATE_SHIFT  = 9,       /* bits 9-10: the damage state (0 whole, 1 destroyed) */
    PROPF_STATE_MASK   = 0x600,
};

typedef struct Prop {
    Obj obj;
    CollObj coll;               /* the CCollObj part; coll.bound = getCollisionBoundingInfo
                                 * (Xbox +0x440), coll.radius_xy = its +0x12c (+0x56c) */
    MotionManager motion;       /* Xbox +0x130 */
    BoundingInfo draw_bound;    /* CCollObj's own (Xbox +0x170) */
    float draw_radius_xy;       /* +0x29c */
    float tint[4];              /* +0x410: the modulation colour (1, 1, 1, 1) */
    float light[4];             /* +0x420: the light value and colour set with it (0x8ff50) */
    uint8_t light_flag;         /* +0x42c */
    float strike_pos[4];        /* +0x430: where the last blow landed (Struck) */
    float alpha;                /* +0x570 */
    uint32_t who_can_hit;       /* +0x574: bit per attacker type (0x80000e) */
    struct AnimController *ctl; /* +0x578: the moving parts (NULL: none) */
    const uint8_t *anim_set;    /* +0x57c: CAsset of list 3 (tag 150) - its data */
    const uint8_t *mesh;        /* +0x580: list 2 (tag 100) */
    const uint8_t *static_asset;     /* +0x584: list 1 (tag 200), the prop's model */
    const uint8_t *stage_asset[3];   /* +0x588: the damaged models */
    const uint8_t *destroyed_asset;  /* +0x594: the destroyed model (its parts are the pieces) */
    const uint8_t *tex[3];           /* +0x598 .. +0x5a0: textures (list 0, tag 300) */
    const uint8_t *diffuse_broken[4];/* +0x5a4 */
    const uint8_t *gloss_broken[4];  /* +0x5b4 */
    const uint8_t *static_data;      /* +0x5c4: the model in use (Init: +0x584's data) */
    const uint8_t *stage_data[3];    /* +0x5c8 */
    const uint8_t *destroyed_data;   /* +0x5d4 */
    int32_t piece_particle;     /* +0x5d8: a particle on each piece (-1 = none) */
    float (*piece_matrix)[4][4];/* +0x5dc: the pieces' matrices (the destroyed model's parts) */
    struct PfxObj **piece_pfx;  /* +0x5e0: their particles (only when +0x5d8 is set) */
    float fade_time;            /* +0x5e4 */
    float fade_length;          /* +0x5e8: 4 s once broken */
    uint32_t flags;             /* +0x5ec: PROPF_* (bit 0 kept in obj.targetable) */
    int8_t mesh_stage;          /* +0x5f0: the damaged model in use (0-2) */
    int8_t tex_stage;           /* +0x5f1: the damaged texture in use (0-3) */
    int8_t pending_stage;       /* +0x5f2: the stage whose effects play (always 0 here) */
    float container_local[4][4];/* +0x3d0: its matrix relative to a ClContainer's owner */
} Prop;

typedef struct {
    /* determineModulationColor (Xbox 0x90f60): the tint from the world's light under it */
    void (*tint)(Prop *p, const float pos[4]);
    /* ClRumbleManager::vibrate (0x1f6c0)(0, 1, strength, seconds) */
    void (*rumble)(float strength, float seconds);
    /* the particle made on a piece: ClParticleObj 0x90c80 (attach to the piece) */
    void (*attach_particle)(struct PfxObj *pfx, Prop *p, int piece);
    void (*kill_particle)(struct PfxObj *pfx);   /* ClParticleObj::hardKill 0x8e700 */
    int (*sector_active)(Prop *p);   /* ClWorld::isSectorActive (0x434b0) of its sector; NULL: yes */
} PropHooks;
extern PropHooks prop_hooks;

extern const ObjClass prop_class;

/* the level bundle CreateProp finds the assets in (CYoGameData's asset lists, newest first) */
extern const Bundle *prop_assets;

int is_prop(const Obj *o);
static inline Prop *prop_of(Obj *o) { return is_prop(o) ? (Prop *)o : NULL; }

Obj *prop_create(const uint8_t *record, uint32_t hash);         /* CreateProp 0xf3ac0 */
void prop_construct(Prop *p);                                   /* 0x8fd80 */
void prop_init(Obj *o);                                         /* 0x8ffe0 */
void prop_update(Obj *o, float dt);                             /* 0x90240 */
void prop_handle_message(Obj *o, int type, Msg *m);             /* 0x91ac0 */
void prop_set_position(Obj *o, float x, float y, float z);      /* 0x91ba0 */
void prop_set_rotation(Obj *o, float x, float y, float z);      /* 0x90b10 */
void prop_set_active(Obj *o, int on);                           /* 0x90c10 */
void prop_die(Obj *o);                                          /* 0x909e0 */
void prop_ressurect(Obj *o);                                    /* 0x91fd0 */
int prop_apply_damage(Obj *o, int amount, int kind);            /* 0x92000 */
void prop_struck(Prop *p, const Msg *m);                        /* 0x91920 */
void prop_check_breakage(Prop *p, const EnemyRecord *e, int health);   /* 0x91dc0 */
void prop_set_damage_state(Prop *p, int state, int anim);       /* 0x91d40 */
void gibs_reset(void);                                          /* 0x8d5d0 (actor_bindings_bosses.c): every level start */
int prop_damage_state(const Prop *p);                           /* GetPropBrokenState */
void prop_setup_destroyed(Prop *p);                             /* 0x91bf0 */
void prop_update_bounding_info(Prop *p);                        /* 0x91200 */
void prop_end_movement_checks(Prop *p);                         /* 0x90eb0 */
int prop_get_sub_matrix(Prop *p, int i, float m[4][4]);         /* 0x90de0 */
void prop_set_sub_matrix(Prop *p, int i, const float m[4][4]);  /* 0x90e20 */
/* ClGameObj::setEnemyDBID (vtable +0xac, 0x8c850): the enemy record's values (props keep the
 * ClGameObj one) */
void prop_set_enemy_db_id(Obj *o, int id);

/* the script setters (ClProp 0x225850-0x225910 PS2) */
void prop_set_who_can_hit(Prop *p, int player, int fellowship, int enemies, int npcs);
void prop_set_devastating_breaks(Prop *p, int on);
void prop_set_local_damage(Prop *p, int on);
/* the commands SetDamageState, SetPropUsesLocalDamage, GetPropBrokenState,
 * SetPropBreaksOnDevastating, SetWhoCanHitProp (prop_bindings.c) */
void prop_bindings_install(void);

/* ClStaticPropData on the "prxb" asset: part count (+0xc), part matrix, box (+0x90), the
 * box's scale (+0x114) */
int static_prop_parts(const uint8_t *d);
void static_prop_part_matrix(const uint8_t *d, int i, float m[4][4]);
void static_prop_bbox(const uint8_t *d, float c[8][4]);
float static_prop_scale(const uint8_t *d);

/* BoundingInfo from 8 corners: object aligned (the face planes, centre, box, radii) and axis
 * aligned (the corners' box) */
void bound_set_object_aligned(BoundingInfo *b, float *radius_xy, const float c[8][4]);
void bound_set_axis_aligned(BoundingInfo *b, float *radius_xy, const float c[8][4]);


void tetra_associate_prop(TetraBody *b, Prop *p, int piece);   /* 0xdcf10 */
void tetra_update_prop(TetraBody *b);                          /* 0xdc010 */

#endif
