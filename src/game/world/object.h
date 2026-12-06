/* Game objects, the level's object registry and the message queue.
 *
 * Memory model (docs/port-architecture.md): engine objects are native C structs (the PS2 and
 * Xbox builds lay them out differently: CodeWarrior puts CObj's fields first and the vtable at
 * +0x0c, MSVC puts the vtable first and CObj at +0x10). Only the Lua heap and the bundle data
 * stay in game memory. Each field names its PS2 / Xbox offset where it is known.
 *
 * Replaces (PS2): CObj 0x14abc0-0x14ac20, CYoGameData::GetObj(uint) 0x110630,
 * GetObj(const char*) 0x1d2510, the object part of CYoGameData::loadObjectInstance 0x119ab0,
 * the init walk at the end of parseBFFEntries 0x10eff0, MessageManager 0x149720-0x14a9b0.
 */
#ifndef LOTR_OBJECT_H
#define LOTR_OBJECT_H

#include <stdint.h>

#include "../bundle.h"
#include "../vm.h"

/* object types (record word 0; loadObjectInstance's switch) */
enum {
    OBJT_NONE = 0, OBJT_ACTOR1 = 1, OBJT_ACTOR2 = 2, OBJT_ACTOR3 = 3, OBJT_LOOKAT = 4,
    OBJT_TRIGGER = 5, OBJT_CAMERA = 6, OBJT_PROP = 7, OBJT_LIGHT = 8, OBJT_PARTICLE = 9,
    OBJT_SCRIPT = 0x0b, OBJT_ANIM_MACHINE = 0x0c, OBJT_BRAIN_MACHINE = 0x0d, OBJT_PICKUP = 0x0e,
    OBJT_SPAWNER = 0x0f, OBJT_CINEMATIC = 0x10, OBJT_PROJECTILE = 0x11, OBJT_PATROL_PATH = 0x12,
    OBJT_SCRIPT2 = 0x13, OBJT_SOUND_PATH = 0x14, OBJT_MUSIC_CHANGE = 0x15, OBJT_PROP2 = 0x16,
    OBJT_ACTOR4 = 0x17, OBJT_SIEGE_LADDER = 0x18,
    OBJT_BARD_ACTOR = 0x19, OBJT_BARD_PROP = 0x1a,     /* made by a cinematic, gone with it (bard_game.c) */
    OBJT_EFFECT = 0x1b, OBJT_FLOCKER = 0x1c,
    OBJT_SCRIPT3 = 0x1d, OBJT_INSTANCED_ANIM = 0x1e, OBJT_COLLISION_PLANE = 0x1f,
    OBJT_COUNT = 0x21,
};

/* What an object is (Obj.flags114, PS2 / Xbox +0x114 / +0x124): CEngineObj::isA(kind) tests bit
 * `kind`. Each class's constructor sets its own bit on top of its base classes' (a character:
 * ENGINE | SCRIPT | COLL | GAME | ANIM | ACTOR). The names follow the constructors that set them;
 * bits 14, 20 and 25 and up are not set by any ported class. */
enum {
    OBJ_IS_ENGINE = 0x1,              /* CEngineObj */
    OBJ_IS_SCRIPT = 0x2,              /* ClScriptObj */
    OBJ_IS_COLL = 0x4,                /* CCollObj (0xde660) */
    OBJ_IS_PARTICLE = 0x8,            /* ClParticleObj (fx/pfx_manager.c) */
    OBJ_IS_GAME = 0x10,               /* ClGameObj: has health */
    OBJ_IS_PROP = 0x20,               /* ClProp */
    OBJ_IS_TRIGGER = 0x40,            /* ClTriggerObj */
    OBJ_IS_PROJECTILE = 0x80,         /* ClProjectileObj */
    OBJ_IS_ANIM = 0x100,              /* CAnimObj: animated */
    OBJ_IS_ACTOR = 0x200,             /* CActor: a character */
    OBJ_IS_PICKUP = 0x400,            /* ClPickupObj */
    OBJ_IS_SPAWNER = 0x800,           /* ClSpawner */
    OBJ_IS_CINEMATIC = 0x1000,        /* the cinematic record's object */
    OBJ_IS_PATROL_PATH = 0x2000,
    OBJ_IS_CAMERA = 0x8000,           /* ClCameraObj */
    OBJ_IS_SOUND_PATH = 0x10000,
    OBJ_IS_SIEGE_LADDER = 0x20000,
    OBJ_IS_EFFECT = 0x40000,
    OBJ_IS_MUSIC_CHANGE = 0x80000,
    OBJ_IS_LOOKAT = 0x200000,
    OBJ_IS_COLL_PLANE = 0x400000,
    OBJ_IS_ANIM_MACHINE = 0x800000,
    OBJ_IS_BRAIN_MACHINE = 0x1000000,
};

/* Known bits of a character's flags49c (CActor +0x49c) */
enum {
    ACTOR_BLOCKING = 0x20,            /* brains see it as INP_BLOCKING / INP_TARGET_BLOCKING */
    ACTOR_ON_GROUND = 0x40,           /* knocked down: Fall sets it, StandUp clears it (INP_TARGET_ONGROUND) */
    ACTOR_ON_SCREEN = 0x100,          /* drawn this frame */
};

typedef struct Obj Obj;
typedef struct Msg Msg;

typedef struct {
    const char *name;
    void (*init)(Obj *o);                               /* vtable +0x08 (PS2) */
    void (*update)(Obj *o, float dt);                   /* vtable +0x0c (PS2) */
    void (*handle_message)(Obj *o, int type, Msg *m);   /* vtable +0x58 (PS2) */
    void (*set_position)(Obj *o, float x, float y, float z); /* vtable +0x30 (PS2); NULL = CEngineObj's */
    void (*die)(Obj *o);                                /* vtable +0x94 PS2 / +0x90 Xbox; NULL = ClGameObj's */
    int (*apply_damage)(Obj *o, int amount, int kind);  /* +0xac / +0xa8; NULL = ClGameObj's */
    void (*set_active)(Obj *o, int on);                 /* +0x38 / +0x30; NULL = CEngineObj's */
} ObjClass;

typedef struct { float x, y, z; } Vec3;

struct Obj {
    Obj *next;                  /* CObj +0x00 / Xbox +0x10: per-type list link */
    uint32_t hash;              /* CObj +0x04 / +0x14: name hash (the bundle table's) */
    const char *name;           /* CObj +0x08 / +0x18: points into the bundle record */
    const ObjClass *cls;        /* vtable (+0x0c / +0x00) */
    int type;                   /* +0x104 / +0x114: record type */
    uint8_t flags100;           /* +0x100: bit 1 invisible (FlipInvisBit) */
    uint8_t flags101, flags102; /* +0x101, +0x102 (message gating bits, see scriptobj.c) */
    uint32_t flags114;          /* +0x114: what it is, OBJ_IS_* bits (CEngineObj::isA) */
    uint32_t handlers;          /* ClScriptObj +0x160: bit n = script handles event n */
    Vec3 pos, rot, extra;       /* PS2 +0xe0 / +0xd0 (Xbox +0xf0 / +0xe0); record data */
    float matrix[4][4];         /* PS2 +0x50 / Xbox +0x60: rows; row 3 = position */
    float offset_matrix[4][4];  /* PS2 +0x10 / Xbox +0x20: extra transform on top (ShakeService) */
    float prev_matrix[4][4];    /* Xbox +0xa0: the matrix before the last SetMatrix */
    struct MotionManager *motion; /* ClScriptObj +0x120 / CActor: the motion front end (NULL = none) */
    float pivot_height;         /* PS2 / Xbox +0x2ac: JostleService pivot, used when flags114 bit 2 */
    Vec3 prev_pos, prev_pos2;   /* PS2 +0x130 / +0x120 (MoveToInTime with duration 0) */
    const uint8_t *record;      /* the bundle record (type, name length, name, data) */
    /* actor fields read by other systems before CActor is ported */
    struct Brain *brain;        /* CActor +0x494 (its flags bit 15: controllers paused) */
    uint32_t flags49c;          /* CActor +0x49c: ACTOR_* bits below; the others are not named yet */
    int32_t health;             /* ClGameObj +0x300 / Xbox +0x2fc */
    int32_t max_health;         /* +0x304 / Xbox +0x300 (GetMaxHealth) */
    Obj *last_stand;            /* +0x3cc / Xbox +0x3c0: while set, damage stops at 1 health and
                                 * this object is triggered (1) instead */
    struct Service *damage_svc; /* +0x3c0 / Xbox +0x3b4: the ClDamage service while damaging */
    float melee_range0;         /* CActor +0x334 (Xbox +0x330): the enemy record's first melee range;
                                 * keeps a target worth more, RangeService band (input 0x10 / 0x36) */
    float lose_dist;            /* CActor +0x34c (Xbox +0x348): the brain is lost beyond it */
    float reach;                /* CActor +0x32c: SwungAt reacts to attackers closer than this */
    float react_delay;          /* CActor +0x36c: delay before a brain reacts */
    uint8_t script_controlled;  /* CAnimObj +0x464: held by a cinematic (0x86a30 sets, 0x86a90 clears);
                                 * left out of BrainsCommunicate when set */
    int32_t max_attackers;      /* CActor +0x374 */
    float attack_value;         /* CActor +0x3b8 (Xbox +0x3ac): AttackValue */
    uint64_t anim_inputs;       /* CActor +0x3d8: CAnimStateController inputs (Xbox +0x3e0) */
    uint64_t anim_locked;       /* its locked-out inputs (Xbox +0x428) */
    int8_t dead;                /* !ClGameObj::IsAlive (vtable +0xa4) */
    int32_t enemy_id;           /* CActor +0x2f4 (Xbox +0x2f0): ClEnemyDB record id (FaceZ: 0x4f
                                 * = gForcedPosition applies) */
    int32_t weapon_id;          /* CActor Xbox +0x2f4: ClWeaponDB record id (-1 = none; SparksService) */
    int32_t drop_type;          /* ClGameObj Xbox +0x2f8: the pickup type it drops (dropPickup) */
    /* ClTargetDetector's actor fields (PS2 offsets; Xbox -4 in 0x2f0-0x370, -0x0c at 0x3b0) */
    int32_t room;               /* +0x2f0 / Xbox +0x2ec: path room, -1 = none */
    float dist_engage;          /* +0x320: targets closer than this are "near" (kind 1) */
    float dist_player_range;    /* +0x324 */
    float dist_archer;          /* +0x328: archers like targets inside it at their height */
    float player_melee_range;   /* +0x340 (the player's body) */
    float player_bow_range;     /* +0x344 (the player's body) */
    float dist_hold;            /* +0x348 */
    uint8_t no_targeting;       /* +0x359: InitForPass leaves it out */
    float kind3_dot;            /* +0x364: target in front closer than this cosine -> kind 3 */
    /* RangeService's bands (+0x31c / +0x330 / +0x338 / +0x33c; Xbox -4) and flags */
    float range_far;            /* +0x31c: farther -> brain input 0xb */
    float attacker_range;       /* +0x330 (Xbox +0x32c): the enemy record's attacker range (input 0xf) */
    float melee_range1, melee_range2; /* +0x338 / +0x33c: its second and third melee ranges (0x10-0x12) */
    uint8_t range_flat;         /* +0x358: ignore height differences */
    float coll_zmin, coll_zmax; /* getCollisionBoundingInfo +0xf8 / +0x108 (siege ladders) */
    float kind2_dot;            /* +0x368: -> kind 2 */
    float periph_angle;         /* Xbox +0x358: the angle kind2_dot is the cosine of (ENEMY_PERIPH_RANGE;
                                 * CBrain::Alert sets it to 3.1415) */
    uint32_t targeted_by;       /* +0x3b0 / Xbox +0x3a4: bit per attacker type that may target it */
    float target_weight;        /* +0x3b4 / Xbox +0x3a8 */
    uint8_t ctrl_hold;          /* CAnimObj +0x3d0 -> ClNoamController +0x184 (Xbox +0x178): keeps
                                 * its target (animation player not ported: set by its code) */
    float follow_close;         /* CActor +0x354: BrainFollowService "close" (message 0x20) */
    float follow_near;          /* CActor +0x350: "near" (0x22); +0x34c lose_dist = "far" (0x23) */
    /* Obj2WorldCollisionService */
    float grav;                 /* +0x2b0: fall acceleration (-0.3 a second, down to -1) */
    float fall_speed;           /* +0x2b4: added to every frame (down to -2), x 30 dt = the drop */
    uint16_t sector_index;      /* CEngineObj +0x11a (Xbox; its low byte is the CCollObj material) */
    struct CollObj *coll;       /* this object's CCollObj part (left out of its own queries) */
    /* Obj2PathroomCollisionService */
    struct CameraObj *camera;   /* ClCameraObj's part (record type 6); NULL otherwise */
    Vec3 prev_rot;              /* PS2 +0x140 / Xbox +0x150: the rotation before this frame's move
                                 * (the warg's extra body spheres start there) */
    Obj *lock_target;           /* CActor Xbox +0x4bc: Cliffed tells the player camera when it is the
                                 * player */
    uint8_t cliff_cam;          /* CActor Xbox +0x526: set by Cliffed when it told the camera, and
                                 * by applyDamage when a hero (lock_target) killed it */
    uint8_t burning;            /* CActor Xbox +0x4ec: on fire (burstIntoFlames) */
    int32_t flames[8];          /* Xbox +0x4c4: the flame particles on its bones of kind 7 */
    /* CAnimObj (animation, src/game/anim) */
    struct AnimController *anim_ctl; /* +0x3d0 (PS2 and Xbox) */
    struct AnimStateController *anim_state; /* +0x3d8 (the CAnimStateController lives there) */
    int32_t f440;               /* +0x440: MSG_COLLIDED's +0x14 word (CAnimObj::HandleMessage; every
                                 * ported sender passes 0) */
    float anim_scale;           /* +0x444: the root movement's scale (1) */
    float hit_timer;            /* +0x448: seconds since the brain last heard of a hit animation */
    uint8_t is_flocker;         /* +0x465: one of a flock (CAnimObj::setIsFlocker); like +0x464, no messages */
    int32_t shadows;            /* +0x460: 6, or 2 / 6 by SetShadows */
    uint8_t weapon_on;          /* +0x466: the animation lets the weapon hit now: a data trigger of kind 4
                                 * sets / clears it, SetNextAnim clears it; Weapon2World tests nothing while 0 */
    /* +0x44c .. +0x45c: the character's five CAssets (CreateActor finds them by the record's
     * hashes); the port keeps the first two's data (CAsset +0xc): the animation set and the
     * figure's +0x5ec, and the other three as they are. CAnimObj::Init builds the figure. */
    const uint8_t *anim_set_data;   /* +0x44c */
    const uint8_t *anim_mesh_data;  /* +0x450 */
    const void *anim_asset[3];      /* +0x454, +0x458, +0x45c */
    const struct CollTri *ground_tri; /* CActor Xbox +0x53c: the triangle under it - found under
                                 * script control (its lighting), or where it last landed
                                 * (message 0x2b); its +0x4c word >> 12 = the footstep material */
    float anim_speed_base;      /* CActor Xbox +0x30c (PS2 +0x310): animation speed ... */
    float anim_speed_var;       /* Xbox +0x310 (PS2 +0x314): ... and its random variation */
    /* CActor, Ressurect's */
    float turn_speed;           /* Xbox +0x308 (PS2 +0x30c): FaceZ's speed (twice that its
                                 * acceleration) */
    int32_t f3b0;               /* Xbox +0x3b0 (PS2 +0x3bc): cleared by Ressurect */
    struct Request *pathroom_req; /* +0x4a0: its Obj2PathroomCollisionService request */
    Obj *struck_by;             /* +0x4c0: what the last blow came with (a projectile when its flags
                                 * +0x114 bit 7); cleared by Ressurect */
    /* CActor, the water under it */
    float water_z;              /* +0x530: the water surface under it now, FLT_MAX = none */
    /* CActor, Init's */
    int32_t f498;               /* +0x498: cleared by Init */
    uint8_t on_hud_meter;       /* +0x500: counted on Helm's Deep's meter (IncHelmsDeepHUD); cleared by Init */
    float bounds_pt[2][4];      /* Xbox +0x2cc / +0x2dc (PS2 +0x2d0 / +0x2e0): two points of its
                                 * bounding work (0x8d070), (0,0,0,1) after Init */
    /* CActor, Struck's */
    float struck_dir[4];        /* Xbox +0x470: the last blow's direction */
    float struck_pos[4];        /* +0x480: where it landed */
    int32_t struck_i40;         /* +0x4ac */
    int32_t struck_kind;        /* +0x4b0: its kind (1-0x0f) */
    uint8_t struck_b44;         /* +0x4ef */
    uint8_t blast_launched;     /* +0x4ee: thrown by an explosion (StruckByExplosion 0x834b0); cleared by
                                 * Ressurect */
    float kill_counted;         /* +0x538: the hero's kill already counted (message 0x16); cleared by
                                 * Ressurect */
    /* CActor::StruckBackAngleCalc (Xbox +0x504): the back's recoil after a hit */
    float struck_time;          /* +0x504: seconds since the hit */
    float struck_tilt;          /* +0x508: the tilt about the set's first axis (radians, at full) */
    float struck_twist;         /* +0x50c: the turn about the two axes' cross product */
    float struck_quat[4];       /* +0x514: the result (the figure's recoil points here) */
    Obj *parent;                /* Xbox +0x11c (PS2 +0x10c): what it rides on / is attached to */
    /* CActor, Update's */
    uint32_t flags110;          /* PS2 +0x110 / Xbox +0x120: bit 0 set when its path room changed */
    int16_t arrow_count;        /* Xbox +0x304 (PS2 +0x308): arrows left (the HUD's count); > 0 gives anim
                                 * input 0x25 every frame */
    int16_t max_arrows;         /* ClGameObj +0x306: SetProjectiles' cap on +0x304 (arrow_count) */
    uint8_t no_blast;           /* Xbox +0x3b9 (PS2 +0x3c5): blasts leave it alone */
    float breath_time;          /* +0x490: seconds since its last breath cloud */
    float last_burn;            /* +0x4e8: the clock when the fire last hurt it */
    int32_t light;              /* +0x4fc: its dynamic light, -1 = none */
    float fall_timer, stand_up_timer; /* +0x528 / +0x52c (Fall / StandUp): count down (< 0 = off); flags +0x49c bit 6 on
                                 * when the first runs out, off when the second does */
    float alive_time;           /* +0x534: seconds of updates */
    /* CActor, HandleMessage's */
    float bump_speed;           /* Xbox +0x314 (PS2 +0x318): message 0x32's push */
    /* CActor, Die's */
    int32_t shield_particle;    /* +0x4e4: the shield flame's particle */
    uint8_t shield_flame;       /* +0x4ed: the shield is alight */
    uint8_t burn_started;       /* +0x4f0: gradual burning has begun: particles at +0x4c4 (flames[]) to end at death ... */
    int8_t burn_lit;            /* +0x4f8: ... this many lit so far */
    const uint32_t *burn_bones; /* +0x4f4: gradual burning (gradual_burn.c): the bones that catch fire, */
    uint8_t burn_count;         /* +0x4f9: how many (at most 8), */
    uint8_t burn_all;           /* +0x4fa: all of them and the last big one are burning */
    /* ClPlayer's linked (killing) attacks */
    float faded;                /* SetAlpha (0x86980 -> 0x264e0, the figure's +0x570), kept as 1 - alpha: 0 solid, 1 not to be seen */
    float dim[3];               /* the light of the ground it stands on (the figure's +0x574), kept as 1 - tint: 0 full light */
    Obj *link_target;           /* CActor Xbox +0x4b8: the other side of a linked attack (for the
                                 * player also player_state.lock_target1) */
    /* ClEncounter's */
    float engage_cost;          /* CActor PS2 +0x370 / Xbox +0x36c: its share of
                                 * mNumPlayerAttackers while it attacks the player */
    uint8_t targetable;         /* ClProp PS2 +0x5dc / Xbox +0x5ec bit 0: a target for actors */
    /* fields only the script commands set so far (actor_bindings.c; Xbox offsets) */
    Obj *damage_proxy;          /* ClGameObj +0x3bc (PS2 +0x3c8): SetDamageProxy */
    float proj_vel[4];          /* ClGameObj Xbox +0x394: the launch velocity before turning and
                                 * speed (constructor (0, 1, 0, 1); SetProjectileVelocity) */
    float water_height;         /* CActor +0x2c0: its water surface (GetWaterHeight; the water check
                                 * uses the foot's own height when it is >= FLT_MAX) */
    float water_wait, water_at[2];      /* +0x2c8: until the patch is looked for again; where the last ripple was */
    uint8_t in_water;           /* (+0x2c4: the patch it stands in) */
    int32_t weapon_damage;      /* ClGameObj +0x374: the weapon record's damage (SetWeaponID; ctor 1) */
    int32_t damage_on;          /* ClGameObj +0x378: IsDamageOn (ctor 1): WeaponCollisionOn adds
                                 * weapon_damage to the blow while it is set */
    int32_t weapon_rumble[6];   /* +0x37c .. +0x390: its rumble type / intensity / duration, block the same */
    struct Request *dir_req;    /* CActor +0x4a4: its DirService request (TrackTargetDir) */
    struct Request *death_req;  /* CActor +0x4a8: its DeathService request (DetectTargetDeath) */
    /* ClSpawner / ClSiegeLadder (spawner.h) */
    struct Spawner *spawner;    /* the spawner's own part (record types 0x0f / 0x18); NULL otherwise */
    uint8_t in_pool;            /* ClGameObj PS2 +0x3c4 / Xbox +0x3b8: waiting in a spawner's pool */
};

/* Xbox +0x110 bit 18: shimmering (look_bindings.c) */
static inline int obj_shimmers(const Obj *o) { return o->flags102 >> 2 & 1; }
static inline void obj_set_shimmer(Obj *o, int on) { o->flags102 = (uint8_t)((o->flags102 & ~4u) | (on ? 4u : 0u)); }

static inline int obj_is_alive(const Obj *o) { return o && !o->dead; }

struct Brain;
int actor_ctrl_paused(const Obj *a);   /* brain.c: its brain's flags bit 15 */
static inline int actor_health(const Obj *a) { return a ? a->health : 0; }
/* the brain's body's on-screen flag (CBrain +4 -> CActor +0x49c bit 8) */
int actor_onscreen(const struct Brain *brain);   /* brain.c */

/* ---- registry (CYoGameData +0x00 lists, +0x80 count, +0x84 2048-slot hash table) ---------- */
typedef struct {
    Obj *lists[OBJT_COUNT];
    int16_t count;
    Obj *table[0x800];
    Obj *player;                /* ClPlayer::smpPlayerActor: what GetObj("playerObj") returns */
} World;

extern World world;

void world_reset(void);
void world_register(Obj *o);                   /* list head + hash table (linear probing) */
/* a type's list as a row, in its order; good until an object comes or goes. -1: no memory */
int world_row(int type, Obj ***v);
void world_unregister(Obj *o, int type);       /* 0x198d0: from the lists `type`.. (0x20 = all) */
Obj *world_get_obj(uint32_t hash);             /* CYoGameData::GetObj(uint) */
Obj *get_obj(const char *name);                /* GetObj(const char*) */
/* Walk all objects whose type bit is in `mask` like the original iterator: types ascending,
 * each list from its head (newest first); the next object is fetched before `fn` runs. */
void world_foreach(uint32_t mask, void (*fn)(Obj *o, void *ctx), void *ctx);

/* Create an object from a tag-500 record (loadObjectInstance). Lights (type 8) make no object
 * (levelobjs.c); the unknown types 0x0a / 0x19 / 0x1a become plain placeholder objects. Returns
 * 0 for skipped. */
Obj *world_load_object(const uint8_t *record, uint32_t hash);

/* Whole level: every tag-500 record in table order, script snapshot, init walk. It starts with
 * world_unload_level, so a level loaded over another one drops the old one first. */
int world_load_level(const Bundle *b);

/* Leaving a level: ClGameModePlay::exit's teardown (PS2 0x165c40 / Xbox 0x7b6b0) -
 * CYoGameData::ResetAll (0x1104b0 / 0xf2a60: the object lists and table, ServiceManager,
 * MessageManager, AS / BSManager, PathMapManager, ClFlockManager), ClGameSound::reset's emitters
 * (0xc3a10) and ClMemory::reset (0x170890 / 0xe6ae0, level_heap.h): every object, machine,
 * character block, brain, controller and figure the level made is freed; so are the port's own
 * separately held level data (path map, gameplay databases, the particle asset). Call it after
 * level_end's decisions; the bundle itself is the caller's. Safe to call twice. */
void world_unload_level(void);
/* called first thing in world_unload_level, while the level's objects still exist: for the
 * platform side to drop what it keeps of them (a renderer's cached figures, say); NULL = none */
extern void (*world_unload_hook)(void);

/* One frame: CYoGameData::Update (Xbox 0xf2ff0, PS2 0x11a0f0; docs/actors.md "One frame").
 * `delta_ms` = ClClock's frame time in milliseconds (capped at 100 here). In order: next
 * frame's messages; ClBard; ClPlayer::update (which updates the player camera) - or, in a
 * cinematic-only (Bard) level, the camera alone; the managers (boulders, projectiles, pickups,
 * particles, bodies, blasts, triggers, flocks, then the unported ones through world_hooks);
 * BrainsCommunicate; every object but the machines (Update, then +0x101 bit 7 cleared);
 * ClEncounter, deferred messages, BrainsCommunicate, the services, deferred messages; the
 * characters' trigger checks; the path rooms emptied. Returns the level's status
 * (CYoGameData +0x4808: 0 playing, see PLAY_* in frontend.h). */
int world_update(float delta_ms);

/* what the frame reaches that is not ported (NULL: nothing happens) */
typedef struct {
    void (*bard_tick)(float ms);            /* ClBard::tick 0x1bbd0 (cut scenes) */
    void (*camera_update)(float ms);        /* ClGameCameraObj::update in a Bard level */
    void (*gibs_update)(float ms);          /* ClGibsManager::update 0x8d6c0 */
    void (*subtitles_tick)(float dt);       /* ClSubtitleAsset::tick 0xdbbe0 */
    void (*weather_tick)(float dt);         /* ClRain::tick 0x4d270 when ClWorld has rain / snow */
    void (*wind_tick)(float dt);            /* ClWind setBaseDirection 0x4dd10 + tick 0x4d9f0 */
    void (*scene_pre_tick)(void);           /* ClSceneRegistration::preTick 0xe47d0 (mode 1) */
    void (*other_trigger_check)(Obj *o);    /* vtable +0x50 of projectiles / weapons */
    void (*floating_text_tick)(int ms);     /* ClFloatingText::tick 0xca210 */
} WorldHooks;
extern WorldHooks world_hooks;
extern uint8_t world_bard_mode;             /* CYoGameData +0x480c: a cinematic-only level */
extern int world_status;                    /* CYoGameData +0x4808 (setUpdateStatus) */
extern float world_player_position[4];      /* sPlayerPosition (Xbox 0x1d7ff0) */

/* CEngineObj transform (0x13fc10 SetPosition, 0x13fa00 SetRotation): the world matrix is
 * rotation(Euler rot.x, rot.y, rot.z) with the position as row 3 */
void obj_rebuild_matrix(Obj *o);
void engine_set_position(Obj *o, float x, float y, float z);
void engine_set_rotation(Obj *o, float x, float y, float z);
void obj_set_position(Obj *o, float x, float y, float z);   /* virtual SetPosition */
/* CEngineObj::SetMatrix (Xbox 0x97980): the old matrix to prev_matrix, the new one taken,
 * the position its row 3, the rotation its Euler angles */
void engine_set_matrix(Obj *o, const float m[16]);
void obj_set_rotation(Obj *o, float x, float y, float z);   /* virtual SetRotation */
float octant_heading(float dx, float dy);   /* the game's cheap heading of (dx, dy), radians */
void obj_set_active(Obj *o, int on);                        /* virtual SetActive (+0x38 PS2) */
void obj_set_renderable(Obj *o, int on);                    /* virtual SetRenderable (+0x44) */
void obj_set_alpha(Obj *o, float alpha);                    /* virtual SetAlpha (+0x1c) */

/* ---- messages (MessageManager) ------------------------------------------------------------ */

/* Message numbers (Msg.type). 0x00-0x18 are also the script events: a script object's handler
 * for message n is ClScriptVM's event n (scriptobj.c event_names: OnTrigger, OnSpawn, ...).
 * The higher ones are named after the PS2's MessageManager function that sends them, or after
 * what the port's handlers do with them; the numbers not listed are not certain yet. */
enum {
    MSG_TRIGGER = 0x00,             /* OnTrigger(n): n in Msg.i0c */
    MSG_SPAWN = 0x01,               /* OnSpawn: a character comes (back) to life (Ressurect) */
    MSG_DIE = 0x02,                 /* OnDie */
    MSG_WEAPON_COLLIDE = 0x03,      /* OnWeaponCollide: MessageManager::StruckByWeapon */
    MSG_RECOIL = 0x04,              /* OnRecoil */
    MSG_ALERT = 0x05,               /* OnAlert */
    MSG_UNALERT = 0x06,             /* OnUnalert */
    MSG_INIT_ANIM_MACHINE = 0x07,   /* OnInitAnimMachine */
    MSG_INIT_BRAIN_MACHINE = 0x08,  /* OnInitBrainMachine */
    MSG_ANIM_STATE = 0x09,          /* OnAnimStateEnter / Exit / Update (MessageManager::AnimStateCallBack) */
    MSG_BRAIN_STATE = 0x0a,         /* OnBrainStateEnter / Exit / Update */
    MSG_OBJECT_COLLIDE = 0x0b,      /* OnObjectCollide: MessageManager::Collided with an object */
    MSG_OCCUPANT_COLLIDE = 0x0c,    /* OnObjectCollide: MessageManager::CollidedPathroomOccupant */
    MSG_OBJECT_ENTER = 0x0d,        /* OnObjectEnter (a trigger volume; a pickup taken) */
    MSG_OBJECT_EXIT = 0x0e,         /* OnObjectExit */
    MSG_OBJECT_REMAINED = 0x0f,     /* OnObjectRemained */
    MSG_CINEMATIC_END = 0x10,       /* OnCinematicEnd */
    MSG_PREP_PROJECTILE = 0x11,     /* OnPrepProjectile */
    MSG_FIRE_PROJECTILE = 0x12,     /* OnFireProjectile */
    MSG_LAND_PROJECTILE = 0x13,     /* OnLandProjectile: MessageManager::ProjectileLanded */
    MSG_HIDE_PROJECTILE = 0x14,     /* OnHideProjectile */
    MSG_INIT = 0x15,                /* OnInit */
    MSG_KILLING_BLOW = 0x16,        /* OnKillingBlow */
    MSG_NPC_DROPPED_OFF = 0x17,     /* OnNPCDroppedOff */
    MSG_BREAK_SHIELD = 0x18,        /* OnBreakShield */
    MSG_SCRIPT_EVENTS = 0x19,       /* (the number of script events) */
    MSG_SWUNG_AT = 0x1c,            /* to a brain: someone swung at it (CBrain::SwungAt) */
    MSG_FOLLOW_CLOSE = 0x20,        /* to a brain: BrainFollowService, the leader is close */
    MSG_FOLLOW_NEAR = 0x22,         /* ... near */
    MSG_FOLLOW_FAR = 0x23,          /* ... far */
    MSG_FOLLOW_LEADER = 0x25,       /* to a brain: follow the sender (starts a BrainFollowService) */
    MSG_YOUR_WEAPON_COLLIDED = 0x28, /* MessageManager::YourWeaponCollided: what the sender's weapon hit */
    MSG_COLLIDED_PATHROOM = 0x29,   /* MessageManager::CollidedPathroom */
    MSG_COLLIDED = 0x2b,            /* MessageManager::Collided with the world */
    MSG_ANIM_TRIGGER = 0x2d,        /* MessageManager::AnimCallBack: an animation's trigger fired */
    MSG_ATTACHMENT_UPDATE = 0x2e,   /* MessageManager::AttachmentUpdate: the parent moved */
    MSG_SET_ANIM_MACHINE = 0x30,    /* MessageManager::SetAnimMachine */
    MSG_SET_BRAIN_MACHINE = 0x31,   /* MessageManager::SetBrainMachine */
    MSG_BUMP = 0x33,                /* pushed back by the sender (Msg.i0c: the push) */
    MSG_BEGIN_DAMAGING = 0x34,      /* MessageManager::BeginDamaging */
    MSG_SINGLE_DAMAGE = 0x36,       /* MessageManager::SingleDamage */
};
struct Msg {
    uint8_t type;               /* +0x00: message / event number */
    uint8_t in_use;             /* +0x01 bit 0 */
    Obj *sender;                /* +0x04 (CallEventHandler reads its name) */
    Obj *target;                /* +0x08 */
    int32_t i0c;                /* +0x0c: OnTrigger / OnFireProjectile number */
    Msg *link;                  /* +0x10 */
    union { float f; int32_t i; } w14, w18, w1c, w20, w24; /* +0x14 .. +0x24 */
    uint64_t inputs28;          /* +0x28: AnimStateCallBack's input mask */
    Obj *obj30;                 /* +0x30 */
    /* StruckByWeapon (message 3; Xbox offsets): +0x1c attacker, +0x14 damage, +0x18 kind */
    Obj *attacker;              /* +0x1c */
    float pos[4], dir[4];       /* +0x20, +0x30 */
    int32_t i40;                /* +0x40 */
    uint8_t b44;                /* +0x44 */
    /* Collided (0x2b, 0x0b with an object) / CollidedPathroomOccupant (0x0c); Xbox offsets */
    float coll_pos[4];          /* +0x18 */
    float coll_normal[4];       /* +0x28 */
    const struct CollTri *coll_tri; /* +0x38 */
    /* AnimTrigger (0x2d, ClNoamController::HandleAnimTrigger -> MessageManager 0xc7690; Xbox
     * offsets): +0x14 vector, +0x24 sound, +0x28 its second word, +0x2c volume, +0x30 kind
     * (1 end, 2 blend done, 3 data, 6 sound, 7 / 8 marked ticks, 10 near the end), +0x34 the
     * frame, +0x38 value, +0x3c animation, +0x40 the data record */
    struct {
        float vec[4];
        int32_t sound;
        uint32_t sound_word;
        float volume;
        int32_t kind, frame;
        uint32_t value;
        int32_t anim;
        const uint8_t *data;
    } trig;
    float matrix[16];           /* SetMatrix (0x2e): +0x20, the object's new matrix (rows) */
};

#define MSG_POOL   0x600
#define MSG_QUEUES 0x42

typedef struct {
    uint8_t dispatching;        /* +0x00 */
    Msg pool[MSG_POOL];         /* +0x08, 0x80 bytes each in the original */
    int next_free;              /* +0x30008 */
    Msg *head[MSG_QUEUES];      /* +0x3000c */
    Msg *pending_head;          /* +0x30114 */
    Msg *tail[MSG_QUEUES];      /* +0x30118 */
    Msg *pending_tail;          /* +0x30220 */
    Msg *frame_head;            /* +0x30224: next frame's messages (DeferFrameMessage) */
    Msg *frame_tail;            /* +0x30228 */
} MsgMgr;

extern MsgMgr msgmgr;

void msg_reset(void);
Msg *msg_alloc(void);                          /* round-robin over the pool; 0 if full */
void msg_defer(Msg *m);                        /* DeferMessage(CMsg*) */
void msg_defer_simple(int type, Obj *target, Obj *sender, int32_t param); /* DeferMessage(ushort, ...) */
extern int (*trigger_stopped)(const char *name);       /* (the port's) Trigger does nothing for these */
void msg_trigger(Obj *target, int32_t n);      /* Trigger: OnTrigger(n), type 0x1e if n < 0 */
extern void (*msg_trigger_seen)(Obj *target, int32_t n);   /* (the port's) told of each one: level.c's checkpoints */
void msg_handle_deferred(void);                /* HandleDeferredMessages */
/* DeferFrameMessage(type, target, int, sender) and SortNextFrameList (start of the next frame:
 * the frame list goes into the deferred queues) */
void msg_defer_frame(int type, Obj *target, int32_t param, Obj *sender);
void msg_sort_next_frame(void);
void msg_handle_now(int type, Obj *target, Obj *sender); /* HandleMessage(ushort, ...) */
/* MessageManager::AttachmentUpdate (Xbox 0xc7730): message 0x2e (SetMatrix) with the matrix,
 * handled at once (no sender) */
void msg_attachment_update(Obj *target, const float m[16]);
/* MessageManager::Collided (Xbox 0xc7480): 0x2b, or 0x0b when `other` is set; a camera
 * (type 6) gets it at once. CollidedPathroomOccupant (0xc7520): 0x0c from `other`. */
void msg_collided(Obj *target, const float pos[4], const float normal[4], const struct CollTri *tri,
                  Obj *other, int32_t param);
void msg_collided_occupant(Obj *target, const float pos[4], const float normal[4], Obj *other);
/* CollidedPathroom (Xbox 0xc7590): 0x29 with the push and the wall's normal, handled at once */
void msg_collided_pathroom(Obj *target, const float push[4], const float normal[4]);
/* AnimStateCallBack: a state machine's enter (kind 0) / exit (1) / update (2) message (type 9 =
 * anim, 10 = brain), sent to the machine (its script handles it) from the animated object
 * `target` (PS2 0x149ad0: message +0x08 = the machine, +0x04 = the object) */
void msg_anim_state_callback(Obj *machine, Obj *target, int state, int other, uint64_t inputs,
                             float time, Obj *obj, int kind, int type);

/* ---- script objects (ClScriptObj) and ClScriptVM ------------------------------------------- */
Obj *script_object_create(const uint8_t *record, uint32_t hash);
void script_object_init_fields(Obj *o, const uint8_t *record, uint32_t hash);  /* the constructors' part */
void script_object_init(Obj *o);              /* ClScriptObj::Init: handlers, OnInit */
void script_object_handle_message(Obj *o, int type, Msg *m);   /* ClScriptObj::HandleMessage */
uint32_t script_register_handlers(Obj *o);     /* ClScriptVM::RegisterEventHandlers */
extern void (*script_event_hook)(Obj *o, int event, Msg *m);   /* sees each event handler run (tests) */
void script_call_event(Obj *o, int event, Msg *m); /* ClScriptVM::CallEventHandler */
int script_set_data(const uint8_t *blob, uint32_t size); /* ClScriptVM::SetScriptData */
extern vaddr script_state;                     /* ClScriptVM::mpState (lua_State) */
extern Obj *script_current_obj;                /* ClScriptVM::mpCurrentObj */

#endif
