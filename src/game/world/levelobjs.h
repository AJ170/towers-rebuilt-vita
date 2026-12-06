/* The level's smaller object kinds: look-at points, cinematics, patrol paths, sound paths,
 * music changes, effects, collision planes and lights (record types 4, 0x10, 0x12, 0x14,
 * 0x15, 0x1b, 0x1f, 8). Particle objects (type 9) are in fx/pfx_manager.c (pfx_level_create).
 *
 * Xbox (Default.xbe; the port follows it), CYoGameData::loadObjectInstance 0xf5bc0's cases:
 *   look-at        CreateLookAtObj 0xf1f40, ClLookAtObj ctor 0x8e040 (vtable 0x1746d0), Update
 *                  0x8e0c0, setup 0x8e0a0 (wSetupLookAt 0xad450, binding 276)
 *   cinematic      CreateCinematic 0xf5810, ClCinematicObj ctor 0x89260 (ClScriptObj's vtable
 *                  0x174830), setBRX 0x892e0, setSubtitle 0x89310, the asset search 0xf5530 /
 *                  0xf2730 / 0xf2b10; preloadLevelStartCinematic 0xf2630 (spLevelStartCinematic
 *                  0x8d2488, its ClBardParams 0x1d8000 for playLevelStartCinematic 0xf2640)
 *   patrol path    CreatePatrolPath 0xf1ce0, ctor 0x8ed50, addPoint 0x8ed10 (ClScriptObj's vtable)
 *   sound path     CreateSoundPath 0xf1d80, ClSoundPathObj ctor 0xc54e0 (vtable 0x17b3f0),
 *                  addPoint 0xc56c0, toggle 0xc54a0 (wSndToggleSoundPath 0xb3d30, binding 108),
 *                  Update 0xc5570 with the path helper 0xc44c0 / 0xc50f0 / 0xc4aa0 / 0xc4990 /
 *                  0xc44d0
 *   music change   CreateMusicChangeObj 0xf1e90, ctor 0x8e100 (ClScriptObj's vtable)
 *   effect         CreateEffectObj 0xf4dd0, ctor 0xf11e0 (ClScriptObj's vtable)
 *   collision      CreateCollisionPlane 0xf1ff0, ClCollisionPlaneObj ctor 0x89530 (vtable
 *   plane          0x1745e8), Init 0x895e0, Update 0x89930
 *   light          CreateLight 0xf2810 -> ClWorld's light list 0x23410 (no object of its own)
 *
 * The objects come from level_alloc; the asset lists they look in are the level bundle's (as
 * CYoGameData +0x2784: list 0 = tag 300 textures, 6 = tag 750 cinematics, 7 / 8 / 9 = tags
 * 905 / 906 / 907 subtitles; newest first, so the last asset of a name wins).
 */
#ifndef LOTR_LEVELOBJS_H
#define LOTR_LEVELOBJS_H

#include "object.h"
#include "collision.h"
#include "../bard/film.h"

/* ---- look-at points (type 4) ------------------------------------------------------------- */
typedef struct LookAtObj {
    Obj obj;
    float radius;               /* +0x170: the player looks at it from closer than this
                                 * (left as the allocator had it by the constructor: 0 here) */
    float time;                 /* +0x174: how long it stays on after SetupLookAt */
    float timer;                /* +0x178 */
} LookAtObj;

/* ---- cinematics (type 0x10) --------------------------------------------------------------- */
typedef struct CineObj {
    Obj obj;
    BardCine cine;              /* +0x170..+0x198 (film.h) */
} CineObj;

/* playLevelStartCinematic's ClBardParams (Xbox 0x1d8000), filled by the level-start record */
typedef struct LevelStartCine {
    CineObj *obj;               /* spLevelStartCinematic (0x8d2488): the level-start record of the
                                 * checkpoint the level starts from */
    uint32_t flags;             /* +0x00: bit 2 = the record's +0x20 word bit 0 */
    const char *in, *out;       /* +0x08 / +0x0c: "Cut" / "Lerp" (in the record) */
    float in_time, out_time;    /* +0x10 / +0x14 */
} LevelStartCine;
extern LevelStartCine level_start_cine;

/* ---- patrol paths (type 0x12) and sound paths (type 0x14) ---------------------------------- */
#define PATH_POINTS 32
typedef struct PathObj {
    Obj obj;
    float point[PATH_POINTS][4];    /* +0x170: (x, y, z, 1) */
    int32_t count;              /* +0x370 */
    /* ClSoundPathObj only */
    uint32_t sound;             /* +0x374: the sound id */
    int32_t range;              /* +0x378: heard from this close (the record's float, truncated) */
    uint32_t voice;             /* +0x37c: the playing sound (0 = none) */
    int32_t f380, f384;         /* +0x380 (200) / +0x384 (20): the constructor's */
    uint8_t on;                 /* +0x388 (1) */
} PathObj;

/* ---- effects (type 0x1b) ------------------------------------------------------------------ */
#define EFFECT_TEXTURES 4       /* (the Xbox object has room for 4 after +0x170; the levels have 1) */
typedef struct EffectObj {
    Obj obj;
    int32_t count;              /* the record's texture count */
    const uint8_t *texture[EFFECT_TEXTURES];   /* +0x170: the textures (tag 300 asset data) */
} EffectObj;

/* ---- collision planes (type 0x1f) --------------------------------------------------------- */
typedef struct CollPlaneObj {
    Obj obj;
    CollObj coll;               /* the CCollObj part (+0x170 bound, +0x2a0 ..) */
    float corner[4][3];         /* +0x2c0 .. +0x2ec */
    int32_t f2f0;               /* +0x2f0: the record's last word */
} CollPlaneObj;

/* ---- lights (type 8): no object; ClWorld's light list (0x23410) is the renderer's -------- */
typedef struct LevelLight {
    int32_t kind;               /* the record's first word: 0, 3 or 4 (the others are skipped) */
    float pos[3];               /* +0x04 */
    float rgb[3];               /* the colour word's top three bytes / 255 (0x170a60) */
    uint32_t colour;            /* the word itself (0xRRGGBBxx) */
    float radius;               /* +0x14 */
    uint32_t extra[2];          /* kinds 3 / 4: +0x18 (and kind 4: +0x1c) */
} LevelLight;
/* the platform's light list (NULL: none) */
extern void (*level_light_hook)(const LevelLight *l);

Obj *lookat_create(const uint8_t *record, uint32_t hash);
Obj *cinematic_create(const uint8_t *record, uint32_t hash, const Bundle *assets);
Obj *patrol_path_create(const uint8_t *record, uint32_t hash);
Obj *sound_path_create(const uint8_t *record, uint32_t hash);
Obj *music_change_create(const uint8_t *record, uint32_t hash);
Obj *effect_create(const uint8_t *record, uint32_t hash, const Bundle *assets);
Obj *coll_plane_create(const uint8_t *record, uint32_t hash);
void light_create(const uint8_t *record);

/* the object's own part, NULL when it is not that kind */
LookAtObj *lookat_of(Obj *o);
CineObj *cine_obj_of(Obj *o);
PathObj *patrol_path_of(Obj *o);       /* ObjectGoto / PatrolToNextPoint read its points */
PathObj *sound_path_of(Obj *o);
EffectObj *effect_of(Obj *o);
CollPlaneObj *coll_plane_of(Obj *o);

void lookat_setup(Obj *o, float radius, float time);   /* SetupLookAt's 0x8e0a0 + fields */
void sound_path_toggle(PathObj *p);                    /* 0xc54a0 */
/* the sound path's nearest place to P and its distance, as its Update (0xc5570) finds it
 * (0xc50f0) */
void sound_path_nearest(const PathObj *p, const float P[4], float out[4], float *dist);

/* the level's start: forget the last level's level-start cinematic (CYoGameData::ResetAll) */
void level_objects_reset(void);
/* preloadLevelStartCinematic (0xf2630): the level-start film's voice stream loaded; 0 = none */
int level_preload_start_cinematic(void);
/* playLevelStartCinematic (0xf2640): that film played; 0 = none */
int level_play_start_cinematic(void);
/* the hooks this file fills (bard_cine_of, the player's look-at radius) and its two bindings */
void level_objects_bindings_install(void);

#endif
