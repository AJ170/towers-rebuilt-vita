/* Particle effects: the simulation (ClPfxMachine, ClPfxSystem, ClPfxPattern), Xbox build.
 *
 * Data: bundle tag 700 ("arxb", version 13; docs/formats.md section 3d). An effect is a
 * ClPfxSystemHeader: 8 emitter slots and light settings. An emitter slot names four
 * function blocks (emit, tick, second tick, kill) and a settings block (ClPfxPatternParams).
 * A running effect is a PfxSystem with up to 8 PfxPatterns (one per slot); a pattern owns a
 * linked list of particles taken from one shared pool.
 *
 * Xbox layouts (all fields at the original offsets, see the structs below):
 *   particle 0x80 bytes, pool of 4096 (Xbox 0x2aaeb8; PS2: 2048 x 0x90), free list at 0x32af84
 *   ClPfxPattern 0xc0, ClPfxSystem 0xc0, machine header pointer 0x32af90, valid flag 0x32af94
 *   settings: +0 colour start RGBA bytes, +4 colour end, +8 / +0xc size min / max, +0x10 / +0x14
 *     life min / max, +0x18 u16 rate (per s), +0x1a u16 max particles, +0x1c u32 flags (bits
 *     0-3 kill mode (1 / 3: the particle owns a trail), 8-11 start rule, 12-15 stop rule, 16
 *     random U flip, 17 random V flip, 18 fade out when stopping, 19 particles in the emitter's
 *     space, 20 velocity not turned), +0x20 start parameter (time or 1-based pattern index),
 *     +0x24 stop parameter, +0x28 u32 frame count (low byte) + 0x100 no animation, 0x200 clamp
 *     at the last frame, 0x400 start at a random frame, +0x2c frame time, +0x30 u32 frames[]
 *     (after loading: index of the texture in the file's "ptex" block).
 *   system header: +0x00 u32 slots[8], +0x20 u32 light flags (bits 8-11 light kind, 12-15
 *     how the fade acts: 0 / 2 radius, 1 colour), +0x22 u8 light start rule, +0x23 u8 stop
 *     rule, +0x25..0x27 colour bytes (b, g, r), +0x28 radius, +0x2c second light value, +0x30
 *     fade in (s), +0x34 fade out, +0x38 offset[3], +0x44 start parameter, +0x48 stop parameter.
 *   Start / stop rules: 1 at once, 2 never, 3 after the parameter's time, 4 once pattern
 *     [param - 1] has particles, 5 once it stops, 6 once it is dead.
 *
 * Rounding: the Xbox code is x87 (values kept in 80-bit registers, double in the recompiled
 * code) with a few SSE single-precision parts (vector x matrix). The port keeps every
 * intermediate the original keeps in a register as a double (`x87`) and rounds to float
 * exactly where the original stores; matrix products are float. Build without FMA
 * contraction (-ffp-contract=off) so float products are not fused.
 *
 * Replaces (PS2 / Xbox): ClPfxMachine::initialize 0x22bd80 / 0x36740 (the effect and frame
 * fix-ups; textures and props go to hooks), initializeSystem 0x22bc50 / 0x36c50, emitElement
 * 0x22bc20 / 0x36ce0, killElement 0x22bbb0 / 0x36d00; ClPfxSystem ctor 0x1b36d0 / 0x3b440,
 * initialize 0x1b3330 / 0x3b720, startSystem 0x1b2560 / 0x3b910, startSystem(pos, m) 0x1b2630 /
 * 0x3b820, setWorldPosition 0x1b2420 / 0x3ba00, setRotation 0x1b2390 / 0x3ba90, isDead
 * 0x1b2330 / 0x3bba0, tick 0x1b27e0 / 0x3bbe0, release 0x1b3420 / 0x3b5d0, hardKill 0x1b3580 /
 * 0x3b580, softKill 0x1b3620 / 0x3b510; ClPfxPattern initialize 0x1faec0 / 0x3abe0,
 * setPattern 0x1fa9a0 / 0x3b0b0, setWorldPosition 0x1fa950 / 0x3b100, startPattern 0x1fb010 /
 * 0x3ab20, softKill 0x1fb0a0 / 0x3aab0, hardKill 0x1fb030 / 0x3aac0, release 0x1faf80 /
 * 0x3ab40, tick 0x1faa20 / 0x3acd0, initializeBasicParticle 0x1fa4f0 / 0x3b140,
 * initializeBillboard 0x1fa200 / 0x3b330, initializeTrailHead 0x1fa1c0 / 0x3b410; the
 * ClPfxMachineFuncs table 0x1a6680 / 0x36130 and the functions listed in pfx_funcs.c.
 */
#ifndef LOTR_PFX_H
#define LOTR_PFX_H

#include <stdint.h>

#define PFX_POOL_SIZE   4096
#define PFX_SLOTS       8
#define PFX_MAX_EFFECTS 1024

/* ClPfxMachineFuncs ids (the u16 at the start of a function block) */
enum {
    PFX_EMIT_FOUNTAIN = 1000, PFX_EMIT_CIRCLE, PFX_EMIT_ELLIPSOID, PFX_EMIT_FOUNTAIN_TRAIL,
    PFX_EMIT_FOUNTAIN_GEOMETRY, PFX_EMIT_LIGHTNING, PFX_EMIT_LINE_SEQUENCE, PFX_EMIT_FOUNTAIN_QUAD,
    PFX_EMIT_FOUNTAIN_NOPOSVEL, PFX_EMIT_FOUNTAIN_NOPOS, PFX_EMIT_CIRCLE_QUAD,
    PFX_TICK_GRAVITY = 2000, PFX_TICK_SCALE, PFX_TICK_ALPHA, PFX_TICK_GENERAL, PFX_TICK_GRAVITY_TRAIL,
    PFX_TICK_GRAVITY_GEOMETRY, PFX_TICK_LIGHTNING, PFX_TICK_GRAVITY_QUAD, PFX_TICK_GRAVITY_NOCHANGE,
    PFX_TICK_GRAVITY_ZGRAV, PFX_TICK_GENERAL_GRAVITY, PFX_TICK_GENERAL_GRAVITY_NOCHANGE,
    PFX_TICK_GENERAL_GRAVITY_ZGRAV,
    PFX_KILL_AGE = 3000, PFX_KILL_ALPHA, PFX_KILL_SCALE,
};

/* settings flags (+0x1c) */
#define PFX_F_KILL_MODE    0x0000000Fu
#define PFX_F_START_RULE   0x00000F00u
#define PFX_F_STOP_RULE    0x0000F000u
#define PFX_F_FLIP_U       0x00010000u
#define PFX_F_FLIP_V       0x00020000u
#define PFX_F_FADE_OUT     0x00040000u
#define PFX_F_LOCAL        0x00080000u
#define PFX_F_NO_ROTATE    0x00100000u
/* frame info (+0x28) */
#define PFX_FR_COUNT       0x000000FFu
#define PFX_FR_STILL       0x00000100u
#define PFX_FR_CLAMP       0x00000200u
#define PFX_FR_RANDOM      0x00000400u

/* One particle (Xbox ClPfxBasicParticle / billboard, 0x80 bytes). The renderer reads these:
 * pos, rgb + alpha, size, frame / frame_next / blend (texture indices and their cross-fade),
 * flip_u / flip_v. */
typedef struct PfxParticle {
    float pos[4];               /* +0x00 (w is not a coordinate: 2 + the emitter's w) */
    float vel[4];               /* +0x10 */
    float rgb[3];               /* +0x20 0..1 */
    float alpha;                /* +0x2c */
    struct PfxParticle *next;   /* +0x30 the pattern's list / the free list */
    float size;                 /* +0x34 */
    float size0;                /* +0x38 size picked at birth */
    float age;                  /* +0x3c s */
    float life;                 /* +0x40 s */
    float alpha0;               /* +0x44 alpha picked at birth */
    uint8_t flip_u;             /* +0x48 */
    uint8_t flip_v;             /* +0x49 */
    uint8_t frame;              /* +0x4a texture index */
    uint8_t frame_next;         /* +0x4b the next frame of the animation */
    uint8_t frame_base;         /* +0x4c random start frame (frame flag 0x400) */
    uint8_t blend;              /* +0x4d 0..255 from frame to frame_next */
    float rot[4];               /* +0x50 quads (kill mode 4): angles x, y, z in degrees */
    float spin[4];              /* +0x60 quads: degrees per second */
    /* meshes (kill mode 2; initializeBasicParticle only, no frames / flips): */
    float mesh_rot[4];          /* +0x48 angles (degrees) */
    float mesh_spin[4];         /* +0x58 */
    int32_t prop;               /* +0x68 index into the file's prop table */
    /* trails (kill mode 1): a head (in the pattern's list, +0x48 = the first frame word) owns
     * a chain of points taken straight from the pool; on the Xbox these fields overlap the
     * ones above, here they are kept apart */
    struct PfxParticle *trail_prev;  /* +0x48 a point: the one before (0 = first) */
    struct PfxParticle *trail_next;  /* +0x4c the head: its first point; a point: the next */
    struct PfxParticle *trail_last;  /* +0x50 the head: its last point */
    int32_t trail_count;             /* +0x54 the head: points taken */
    /* lightning (kill mode 3): a trail-like head; its bolt is struck again every interval */
    float bolt_a[4];            /* +0x58 emitLightning +0x54[3], 1 (handed to the renderer) */
    float bolt_b[4];            /* +0x68 emitLightning +0x60[3], 1 */
    float bolt_time;            /* +0x78 since the last strike */
    float bolt_c;               /* +0x7c emitLightning +0x6c */
} PfxParticle;

typedef struct PfxPattern {     /* ClPfxPattern (Xbox 0xc0 bytes) */
    float matrix[4][4];         /* +0x00 the system's rotation */
    float pos[4];               /* +0x40 */
    float prev_pos[4];          /* +0x50 position of the frame before (new particles spread
                                 * along the move) */
    float bbox_min[4];          /* +0x60 */
    float bbox_max[4];          /* +0x70 */
    uint16_t id_emit, id_tick, id_tick2, id_kill;   /* +0x80 (0xbbb = none) */
    const uint8_t *emit;        /* +0x88 function blocks (0 = the pattern is unused) */
    float circle_angle;         /* +0x8c emitCircle / emitCircleQuad: where on the circle
                                 * (degrees); emitLineSequence: how far along its line (0..1) */
    uint32_t unk90[3];          /* +0x90..0x98 (zeroed by initialize) */
    const uint8_t *tick;        /* +0x9c */
    const uint8_t *tick2;       /* +0xa0 */
    const uint8_t *kill;        /* +0xa4 */
    const uint8_t *settings;    /* +0xa8 ClPfxPatternParams */
    PfxParticle *list;          /* +0xac */
    float emit_acc;             /* +0xb0 time not spent on particles yet */
    float bbox_pad;             /* +0xb4 */
    float time;                 /* +0xb8 since start */
    uint16_t count;             /* +0xbc particles in the list */
    uint8_t stopped;            /* +0xbe no more emission */
    uint8_t state;              /* +0xbf 0 waiting, 1 running, 2 stopping, 3 dead */
} PfxPattern;

enum { PFX_LIGHT_WAIT, PFX_LIGHT_FADE_IN, PFX_LIGHT_ON, PFX_LIGHT_FADE_OUT, PFX_LIGHT_OFF };

typedef struct PfxSystem {      /* ClPfxSystem (Xbox 0xc0 bytes) */
    float pos[4];               /* +0x00 */
    float prev_pos[4];          /* +0x10 */
    float matrix[4][4];         /* +0x20 */
    uint8_t paused;             /* +0x60 */
    const uint8_t *header;      /* +0x64 ClPfxSystemHeader */
    uint8_t soft_killed;        /* +0x68 */
    int32_t light_state;        /* +0x6c PFX_LIGHT_* */
    int32_t light;              /* +0x70 light handle, -1 = none */
    float light_time;           /* +0x74 */
    float light_level;          /* +0x78 0..1 */
    float time;                 /* +0x7c */
    PfxPattern *pattern[PFX_SLOTS]; /* +0x80 */
    float bbox_min[4];          /* +0xa0 */
    float bbox_max[4];          /* +0xb0 */
} PfxSystem;

/* what ClDynamicLightManager::getLightObject gets (the Xbox fills it on the stack) */
typedef struct PfxLightProps {
    int32_t kind;               /* 0 / 3 / 5 / 6 for light kinds 1..4 (-1: other) */
    float pos[4];               /* the system's position + the header's offset (w + 1) */
    float rgb[3];
    float radius;
    float value2;               /* header +0x2c */
} PfxLightProps;

/* ---- hooks (what is not ported: lights, wind, the renderer's textures and props) ------- */
extern int32_t (*pfx_hook_light_get)(const PfxLightProps *props);   /* default: -1 (none) */
extern void (*pfx_hook_light_free)(int32_t light);
extern void (*pfx_hook_light_pos)(int32_t light, const float pos[4]);
extern void (*pfx_hook_light_radius)(int32_t light, float radius);
extern void (*pfx_hook_light_colour)(int32_t light, float r, float g, float b);
extern void (*pfx_hook_wind)(float out[4]);                     /* ClWind::getWindVector */
/* a function block whose function is not ported: emit / tick get called, kill answers
 * "dead?" (default: nothing / nothing / 1) */
extern int (*pfx_hook_func)(PfxPattern *p, const uint8_t *block, float dt, PfxParticle *e);

/* 1: reproduce the recompiled PC build (recomp/twotowers) instead of the Xbox at the three
 * places in ClPfxSystem::tick (0x3bd12, 0x3bfdc, 0x3c191) where the recompiler tests a stale
 * flag variable instead of the comparison: there the start rules 3 / 5 / 6 of patterns and the
 * start / stop rules 3 / 5 / 6 of lights always fire. Default 0 (the Xbox); the oracle sets 1. */
extern int pfx_recomp_quirks;

/* ---- the machine ------------------------------------------------------------------------- */
extern PfxParticle pfx_pool[PFX_POOL_SIZE];
extern PfxParticle *pfx_free;           /* free list (spElementPool) */
extern int32_t pfx_spawned, pfx_alive;  /* the Xbox's debug counters (0x2a9680 / 0x2a9684) */

/* ClPfxMachine::initialize on a tag-700 asset (kept and changed in place: frame numbers
 * become texture indices). Returns 1 when the data is valid. The pool is relinked; old
 * particle data stays in it (as on the Xbox). */
/* The port's: the machine with all its particles set aside and taken back as it was (the pause menu's options and shop have effects
   of their own and use it meanwhile, while the level's systems still point into it). drop: the level is not gone on with. */
void pfx_machine_put_by(void);
int pfx_machine_take_back(void);
void pfx_machine_drop(void);
int pfx_machine_init(uint8_t *data, uint32_t size);
int pfx_machine_valid(void);
int pfx_effect_count(void);
uint32_t pfx_effect_id(int i);
/* the texture block: count and the frame number texture i stands for */
int pfx_texture_count(void);
uint32_t pfx_texture_frame(int i);

PfxParticle *pfx_emit_element(void);                    /* emitElement */
void pfx_kill_element(PfxParticle *e, uint32_t mode);   /* killElement */
/* initializeSystem: set up `s` (its patterns already allocated) for effect `id`; 0 if unknown */
int pfx_init_system(PfxSystem *s, uint32_t id);

/* ---- systems and patterns ---------------------------------------------------------------- */
void pfx_system_construct(PfxSystem *s);    /* the constructor (patterns not allocated) */
void pfx_system_initialize(PfxSystem *s, const uint8_t *header);
void pfx_system_start(PfxSystem *s);
void pfx_system_start_at(PfxSystem *s, const float pos[4], const float m[4][4]);
void pfx_system_set_position(PfxSystem *s, const float pos[4]);
void pfx_system_set_rotation(PfxSystem *s, const float m[4][4]);
int pfx_system_is_dead(const PfxSystem *s);
void pfx_system_tick(PfxSystem *s, float dt);
void pfx_system_release(PfxSystem *s);
void pfx_system_hard_kill(PfxSystem *s);
void pfx_system_soft_kill(PfxSystem *s);

void pfx_pattern_construct(PfxPattern *p);
void pfx_pattern_initialize(PfxPattern *p, const uint8_t *settings, const uint8_t *emit,
                            const uint8_t *tick, const uint8_t *tick2, const uint8_t *kill);
void pfx_pattern_set(PfxPattern *p, const float pos[4], const float m[4][4]);
void pfx_pattern_set_position(PfxPattern *p, const float pos[4]);
void pfx_pattern_start(PfxPattern *p);
void pfx_pattern_soft_kill(PfxPattern *p);
void pfx_pattern_hard_kill(PfxPattern *p);
void pfx_pattern_release(PfxPattern *p);
void pfx_pattern_tick(PfxPattern *p, float dt);
PfxParticle *pfx_pattern_new_particle(PfxPattern *p, float age);    /* initializeBasicParticle */
PfxParticle *pfx_pattern_new_billboard(PfxPattern *p, float age);   /* initializeBillboard */
PfxParticle *pfx_pattern_new_trail_head(PfxPattern *p, float age);  /* initializeTrailHead */

/* ---- the function table (pfx_funcs.c) ------------------------------------------------------ */
int pfx_func_ported(uint16_t id);
void pfx_func_emit(PfxPattern *p, const uint8_t *block, float dt);
void pfx_func_tick(PfxPattern *p, const uint8_t *block, float dt);
int pfx_func_kill(PfxPattern *p, const uint8_t *block, PfxParticle *e);

/* SfRandf as the Xbox uses it here (0xf8980): the 31-bit result stays a double */
double pfx_rand(void);

/* The Vita works the effects out in single precision (its processor does several at a time, and they are only seen): the same random
 * numbers, cut so that times a whole number they stay under it */
#ifdef __vita__
float pfx_rand_single(void);
#define PFX_X87 float
#else
#define PFX_X87 double
#endif
/* the next particle asked for while this one is worked out: they lie all over the memory */
#define PFX_AHEAD(e) do { const char *n_ = (const char *)(e)->next; __builtin_prefetch(n_); __builtin_prefetch(n_ + 32); __builtin_prefetch(n_ + 64); } while (0)

/* little-endian field access into the effect data */
static inline uint32_t pfx_u32(const uint8_t *b, uint32_t o)
{
    return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24;
}
static inline uint16_t pfx_u16(const uint8_t *b, uint32_t o) { return (uint16_t)(b[o] | b[o + 1] << 8); }
static inline float pfx_f32(const uint8_t *b, uint32_t o)
{
    union { uint32_t u; float f; } v;
    v.u = pfx_u32(b, o);
    return v.f;
}

/* ---- particle objects and the manager (pfx_manager.c) -------------------------------------- */
#include "world/collision.h"

#define PFX_MGR_OBJS 64

typedef struct PfxObj {         /* ClParticleObj (Xbox 0x310 bytes; a CCollObj) */
    Obj obj;                    /* name "dynamicParticleObjN", type 9, pos (+0xf0), rot (+0xe0),
                                 * flags100..102 = Xbox +0x110 bits 0-23 (0x1000 active, 0x2000
                                 * sector active, 0x8000 seen, 0x10000 attached, 0x20000 running) */
    uint8_t flags_hi;           /* +0x110 bits 24-31 */
    float pos_w;                /* +0xfc */
    CollObj coll;               /* the CCollObj part: bound (+0x170), radius (+0x2ac), sector */
    float radius_xy;            /* bound +0x12c: the box's radius in x / y */
    Obj *parent;                /* +0x11c: the bone / prop it is attached to (detach = hook) */
    float local[4][4];          /* +0x2c0 its place on the parent (identity) */
    float prev_matrix[4][4];    /* +0xa0 CEngineObj: the matrix before the last SetMatrix */
    float rot_w;                /* +0xec (the rotation's w) */
    PfxSystem system;           /* +0x300 (a pointer on the Xbox) */
    PfxPattern patterns[PFX_SLOTS];
    uint32_t effect;            /* +0x304 */
    uint8_t soft_killed;        /* +0x308 bit 0 */
} PfxObj;

typedef struct PfxElem {        /* the manager's list entry (Xbox 0x1c bytes) */
    int32_t in_list;            /* +0x00 */
    struct PfxElem *next;       /* +0x04 */
    struct PfxElem *prev;       /* +0x08 */
    PfxObj *obj;                /* +0x0c */
    float start;                /* +0x10 the manager's time at generateParticle */
    float lifetime;             /* +0x14 (< 0: until the effect dies) */
    int32_t id;                 /* +0x18 */
} PfxElem;

typedef struct { int32_t count; PfxElem *head, *tail; } PfxList;   /* ClLinkedList */

typedef struct PfxManager {     /* ClParticleManager's statics */
    int32_t num;                /* smNumParticles (Xbox 0x43ac00) */
    PfxObj *objs[PFX_MGR_OBJS]; /* 0x43ac08 */
    float elapsed;              /* smElapsedTime 0x43ad08 */
    int32_t next_id;            /* smParticleId 0x43ad0c */
    PfxList used;               /* smParticleList 0x43ad1c */
    PfxList free;               /* smParticlePool 0x43ad2c */
} PfxManager;

extern PfxManager pfx_mgr;
extern PfxObj pfx_objs[PFX_MGR_OBJS];
extern PfxElem pfx_elems[PFX_MGR_OBJS];

/* hooks: the world tree (ClSceneRegistration register / unregister / tick of the object's
 * CollObj), whether a sector is active (ClWorld::isSectorActive), detaching from a parent */
extern void (*pfx_hook_obj_register)(PfxObj *o);
extern void (*pfx_hook_obj_unregister)(PfxObj *o);
extern void (*pfx_hook_obj_scene_tick)(PfxObj *o);
extern void (*pfx_hook_obj_detach)(PfxObj *o);
extern int (*pfx_hook_sector_active)(int sector);
extern int (*pfx_hook_obj_sector)(const Obj *parent);   /* the parent's sector (its +0x11a byte) */

void pfx_manager_init(void);                    /* the 64 objects, all free */
void pfx_manager_update(float dt);
/* the level (pfx_level.c): start of a level load (setHeaderInvalid + the manager's
 * initialize, scene hooks), the tag-700 asset (copied, then ClPfxMachine::initialize; 0 = not
 * an Xbox asset, no effects) and the level's collision world (the objects' registration) */
void pfx_level_reset(void);
int pfx_level_asset(const uint8_t *asset, uint32_t size);
void pfx_level_world(const WorldColl *w);
/* start effect `effect` at pos with Euler angles rot (radians); lifetime < 0: until it ends.
 * Returns its id (> 0) or 0 */
int32_t pfx_generate(int32_t effect, const float pos[3], const float rot[3], float lifetime);
void pfx_destroy(int32_t id, int soft);         /* soft: stop emitting, end when empty */
void pfx_destroy_obj(PfxObj *o, int soft);
PfxElem *pfx_get_element(int32_t id);

uint32_t pfx_obj_flags(const PfxObj *o);        /* the Xbox +0x110 word */
int pfx_obj_create_system(PfxObj *o, uint32_t effect);
void pfx_obj_destroy_system(PfxObj *o);
void pfx_obj_hard_kill(PfxObj *o);
void pfx_obj_soft_kill(PfxObj *o);
int pfx_obj_dead(const PfxObj *o);
void pfx_obj_update(PfxObj *o, float dt);       /* the object's Update (vtable) */
void pfx_obj_set_matrix(PfxObj *o, const float m[4][4]);   /* CEngineObj::SetMatrix 0x97980 */
/* message 0x2e (HandleMessage 0x8eaa0): follow the parent; m = the message's matrix (+0x20) */
void pfx_obj_follow(PfxObj *o, const float m[4][4]);
void pfx_obj_update_bounds(PfxObj *o);
void pfx_obj_set_active(PfxObj *o, int on);
void pfx_obj_set_sector_active(PfxObj *o, int on);
/* the level's particle objects (record type 9, CYoGameData::createParticle 0xf1880): from the
 * level heap; NULL for a record whose first word is set (the Xbox makes and drops it) */
Obj *pfx_level_create(const uint8_t *record, uint32_t hash);
PfxObj *pfx_level_of(Obj *o);   /* NULL: not one */

/* the quads' matrix helpers, also used by the objects (pfx_funcs.c) */
void pfx_euler_matrix(float a, float b, float c, float m[4][4]);   /* 0x30540 */
void pfx_mat_mul(const float a[4][4], const float b[4][4], float out[4][4]);   /* 0xff246 */
void pfx_matrix_euler(const float m[4][4], float out[4]);   /* 0x34ce0 */

/* ---- drawing (pfx_draw.c) -------------------------------------------------------------------
 * What the Xbox hands to Direct3D, platform-neutral: a renderer implements the sink. Values
 * are the Xbox's (NV2A / OpenGL numbers for blending, Xbox D3DPT for primitives). */
typedef struct {
    float pos[3];
    uint32_t colour;            /* 0xAARRGGBB */
    float u, v;
} PfxVertex;                    /* the Xbox's 0x18-byte strip vertex */

enum { PFX_BLEND_ONE = 1, PFX_BLEND_INV_SRC_ALPHA = 0x303 };          /* destination factor */
enum { PFX_BLENDOP_ADD = 0x8006, PFX_BLENDOP_REVSUBTRACT = 0x800b };  /* blend equation */
enum { PFX_PRIM_TRIANGLE_STRIP = 6 };
/* the render states the passes set themselves (NV2A methods; values as the Xbox's) */
enum { PFX_RS_SRC_BLEND = 0x344, PFX_RS_DST_BLEND = 0x348, PFX_RS_BLEND_OP = 0x350, PFX_RS_COLOR_MASK = 0x358 };
/* the passes of pfx_draw_end (0x3a170); what the renderer sets up at each:
 *   BEGIN      the particle state preset (0xe1de0: blending on, source SRC_ALPHA 0x302,
 *              destination INV_SRC_ALPHA 0x303, ADD, all colour channels 0x01010101; no
 *              depth writes 0x35c = 0, fog off), the static quad as stream 0 (stride 0x14)
 *   QUADS      c70 = the camera's +0x570 matrix, transposed
 *   BILLBOARDS c60 = the view (+0x670) and c64 = +0x5b0 x +0x530, both transposed
 *   OFFSCREEN  render into the 256 x 256 particle target (0x2aaea0), the camera's viewport
 *              256 x 256, the preset again, c60 / c64 again for that camera
 *   COMPOSITE  back to the screen (640 x 480), the particle target drawn over it (0x362b0),
 *              c60 / c64 again, the preset again
 *   ADDITIVE   (vertex shader 0x22) for the additive / subtractive patterns
 *   STRIPS     (vertex shader 0x28) c60 = the QUADS matrix, for lightning, then again for trails */
enum { PFX_PASS_BEGIN, PFX_PASS_QUADS, PFX_PASS_BILLBOARDS, PFX_PASS_OFFSCREEN, PFX_PASS_COMPOSITE,
       PFX_PASS_SORTED, PFX_PASS_ADDITIVE, PFX_PASS_STRIPS };

/* a billboard: the vertex shader constants the Xbox sets before drawing the four corners of
 * its static quad (c68 position, c69 (size, size, 0, 0), c6a colour, c6b (flip u, 0, flip v,
 * 0); flips are 1 or -1) */
typedef struct {
    float pos[4];
    float size;
    float rgba[4];
    float flip_u, flip_v;
} PfxBillboard;

/* a quad (render kind 4): c68 position, c69 (half width, half height, 0, 0), c6a colour, c6b
 * flips, c6c..c6f its rotation (rows as uploaded) */
typedef struct {
    float pos[4];
    float half[2];
    float rgba[4];
    float flip_u, flip_v;
    float rot[4][4];
} PfxQuad;

/* a mesh particle: the prop model (the first particle's prop number, for the whole pattern),
 * its world matrix, colour and the emitter block's +0x6c / +0x6d flags - handed to the prop
 * drawing (0x3d8a0 -> the display list) */
typedef struct {
    int32_t prop;
    float matrix[4][4];
    float rgba[4];
    uint8_t flag_6c, flag_6d;
} PfxMesh;

typedef struct PfxDrawSink {
    void (*blend)(void *ctx, uint32_t dst_factor, uint32_t op);   /* D3DRS_DESTBLEND, BLENDOP */
    void (*texture)(void *ctx, int stage, int tex);               /* the asset's texture number */
    void (*prims)(void *ctx, int prim, const PfxVertex *v, int n);  /* DrawVerticesUP */
    void (*billboard)(void *ctx, const PfxBillboard *b);          /* constants + DrawVertices(quad) */
    /* a quad pattern's space, once before its quads: c60..c63 the pivot offset, c64..c67 the
     * pattern's matrix when emitter-local (else identity), both as uploaded (transposed) */
    void (*quad_space)(void *ctx, const float pivot[4][4], const float local[4][4]);
    void (*quad)(void *ctx, const PfxQuad *q);
    void (*render_state)(void *ctx, uint32_t rs, uint32_t value);   /* PFX_RS_* */
    void (*pass)(void *ctx, int pass);                               /* PFX_PASS_* */
    void (*mesh)(void *ctx, const PfxMesh *m);                       /* a prop model, drawn at once */
    void *ctx;
} PfxDrawSink;

typedef struct PfxCamera {      /* the parts of ClCamera the drawing reads */
    float m430[4][4];           /* +0x430: a camera matrix whose column 1 the strips' width runs across
                                 * (the port fills it with the view; what the Xbox keeps there is not
                                 * confirmed) */
    float view[4][4];           /* +0x670: the view matrix (billboards' depth: z of the point through it) */
} PfxCamera;

extern int32_t pfx_stat_trail_draws;   /* Xbox 0x2a968c */
void pfx_draw_trails(const PfxPattern *p, const PfxCamera *cam, int reflected, const PfxDrawSink *s);   /* 0x38590 */
void pfx_draw_lightning(const PfxPattern *p, const PfxCamera *cam, int reflected, const PfxDrawSink *s);   /* 0x38d00 */

/* normal-blend billboards: collected over the frame's patterns into depth-keyed records
 * (0x39dd0), sorted (0x37180) and drawn back to front (0x38400) */
#define PFX_RECORDS 0x1000
typedef struct {
    float rgba[4];              /* +0x00 */
    float pos[4];               /* +0x10 */
    float size;                 /* +0x20 */
    int32_t frame;              /* +0x24 */
    float flip_u, zero_u, flip_v, zero_v;   /* +0x28 */
    uint16_t key;               /* +0x38 view depth x 12 */
} PfxRecord;
extern PfxRecord pfx_records[PFX_RECORDS];
extern int32_t pfx_record_count;   /* Xbox 0x32af88 */
void pfx_draw_collect(const PfxPattern *p, const PfxCamera *cam);   /* 0x39dd0 */
void pfx_draw_sort(void);                                           /* 0x37180 */
void pfx_draw_sorted(const PfxDrawSink *s);                         /* 0x38400 */
/* additive / subtractive billboards, a pattern at a time (0x37f10; the blend from the
 * settings' bits 4..7, the reflected pass normal) */
void pfx_draw_additive(const PfxPattern *p, int reflected, const PfxDrawSink *s);
void pfx_draw_quads(const PfxPattern *p, int reflected, const PfxDrawSink *s);   /* 0x37860 */

/* the frame: startDrawing (0x36d60), the systems' patterns queued (ClPfxSystem::draw 0x3b790 ->
 * drawPattern 0x36e00; at most 0x400 a frame; meshes are not queued - not ported yet), then the
 * passes (endDrawing 0x3a170; reflected = the mirrored pass, 0x3a940) */
#define PFX_QUEUE 0x400
extern const PfxPattern *pfx_queue[PFX_QUEUE];
extern int32_t pfx_queue_count;     /* Xbox 0x32af7c */
extern int pfx_draw_lowres;          /* 0x18d561 (on): normal billboards through the 256 x 256 target */
void pfx_draw_begin(void);
void pfx_draw_pattern(const PfxPattern *p, const PfxDrawSink *s);   /* meshes are drawn here */
void pfx_draw_system(const PfxSystem *sys, const PfxDrawSink *s);
/* a mesh particle's matrix: scale (size) x rotation x, y, z (mesh_rot, degrees) with the position
 * as the last row, x the pattern's matrix when emitter-local (0x36e00 with 0x2b770 / 0x24030 /
 * 0x2b590 / 0x2b680 / 0xff246) */
void pfx_draw_mesh_matrix(const PfxPattern *p, const PfxParticle *e, float out[4][4]);
void pfx_draw_end(const PfxCamera *cam, int reflected, const PfxDrawSink *s);

#endif
