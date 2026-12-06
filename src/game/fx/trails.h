/* Weapon trails: the streaks behind swung weapons and the hero's arrows (ClWeaponTrail).
 *
 * Replaces (Xbox; PS2 in brackets): initialize 0x23ec0 [0x2717b0], getTrail 0x23f60 [0x271540],
 * addSamplePoint 0x24410 [0x270530], update 0x24500 [0x270170], updateProjectile 0x247f0 [0x26f9e0],
 * tick 0x24120 [0x271690], the curve 0x24200 [0x271380], the strip of draw 0x24c80 / 0x24e10
 * [0x270670], setWeaponTrailEnable 0x24020.
 *
 * - 13 trails of up to 30 samples {age, blade base, blade tip}; slots 0-2 are only for what a hero
 *   (parent type 1 or 2) holds.
 * - A swing (Weapon2World, each frame of a request) gives the weapon and a colour: the trail's time,
 *   where the blade starts and ends along the weapon's y axis and, without a colour, four colours
 *   come from the weapon's record (time at most 0.25 s). With a colour the base's alpha is a tenth.
 * - The first call writes two samples, later ones move the newest; once 1/30 s has passed a new one
 *   starts. At 30 the trail is full and another takes over.
 * - The tick: the samples age; a trail lives while its newest one is younger than its time; one that
 *   was not updated this frame gets no more samples.
 * - The strip: from the newest sample to the oldest, 11 steps a sample along a Lagrange curve
 *   through up to 4 samples, each a pair (tip, base); the colours go from the new to the old ones,
 *   the alpha x (1 - (age + 1/300) / time).
 * The Xbox ticks in its draw; here the game's frame does (world_update), so the drawing only reads:
 * plain CPU work without OpenGL, src/platform/trail_gl.c draws the result. */
#ifndef LOTR_FX_TRAILS_H
#define LOTR_FX_TRAILS_H

#include <stdint.h>

#include "world/object.h"

#define TRAIL_MAX     13
#define TRAIL_SAMPLES 30
#define TRAIL_VERTS   0x1000            /* (the Xbox stops adding at 0xffd) */

typedef struct { float age, base[3], tip[3]; } TrailSample;

typedef struct {                        /* 0x370 bytes at 0x1fe458 */
    uint8_t tip_new[4], tip_old[4];     /* +0x00: RGBA */
    uint8_t base_new[4], base_old[4];   /* +0x08 */
    TrailSample s[TRAIL_SAMPLES];       /* +0x10 */
    uint8_t due;                        /* +0x358: the next update starts a new sample */
    uint8_t live, updated, dying;       /* +0x359 .. +0x35b */
    float time;                         /* +0x35c */
    float acc;                          /* +0x360: since the last new sample */
    uint32_t owner;                     /* +0x364: the object's name hash */
    int32_t count;                      /* +0x36c */
} WeaponTrail;

typedef struct { float pos[3]; uint8_t rgba[4]; } TrailVert;

extern WeaponTrail weapon_trail[TRAIL_MAX];
extern int weapon_trail_live;           /* 0x1ee440: trails alive after the last tick */
/* the port's: where a weapon is drawn when that is not where it is (a guest's in the hero's place); NULL: there */
extern const float (*(*weapon_trail_drawn)(const Obj *weapon))[4];
extern uint8_t weapon_trails_on;        /* 0x18d289: the script command WeaponTrailEnable */

void weapon_trails_reset(void);         /* 0x23ec0: no trails */
WeaponTrail *weapon_trail_get(uint32_t owner, int hero);                                /* 0x23f60 */
void weapon_trail_add(WeaponTrail *t, const float base[3], const float tip[3]);         /* 0x24410 */
/* 0x24500: colour r | g << 8 | b << 16 | a << 24 (0 with seconds 0: the record's colours); length > 0:
 * the blade from 0 to `length` for `seconds`, otherwise both from the weapon's record */
void weapon_trail_update(const Obj *weapon, uint32_t colour, float seconds, float length);
/* 0x247f0: a shot - the line from..to across it, 3 ahead, turned by `twist` about its axis */
void weapon_trail_shot(const Obj *shot, uint32_t colour, float seconds, float from, float to, float twist);
void weapon_trails_tick(float dt);                                                      /* 0x24120 */
void weapon_trail_curve(const WeaponTrail *t, int i, float u, float tip[3], float base[3]);   /* 0x24200 */
/* the strip of every live trail (at most TRAIL_VERTS vertices); reflected: in a shiny floor, x 0.3375 */
int weapon_trails_build(TrailVert *v, int reflected);

#endif
