/* ClEncounter: who fights whom, once a frame (CYoGameData::Update step 7, before the deferred
 * messages and the services).
 *
 * Replaces (PS2 / Xbox): ClEncounter::Init 0x278780, Update 0x278750 / 0x5aac0,
 * GatherActors 0x277b00 / 0x5a450, PickTargets 0x277120 / 0x5a920, PlayerEngage 0x2762e0 /
 * 0x59140, buildCameraEngagerList 0x276090 / 0x576d0, isAPlayerAttacker 0x278700 / 0x57680,
 * isAnEngager (Xbox 0x576a0). The port follows the Xbox.
 *
 * GatherActors sorts the live actors (types 1, 2, 3, 0x17: active, health > 0, in an active
 * sector, not +0x464) into the player's followers (brain leader = the player), enemies (type 3)
 * and NPCs; the others lose their targets (CBrain::RemovedFromActiveArea). Props (type 7) and
 * raised siege ladders (0x18) the player could reach (closer than the player body's range_far)
 * become targets too.
 *
 * PickTargets runs the target detector (target.c) for one side a frame, turn about: the good
 * side (the player, followers, NPCs) against the enemies and props (ATTACKING_ME / CONTINUITY
 * 1.15 / 1.15), then the enemies against the good side and props (1.35 / 1.05).
 *
 * PlayerEngage: the enemies whose target is the player, nearest first (brain dist_to_player),
 * up to the player's max_attackers, are the engagers; the rest of those get brain inputs 0x32 +
 * 0x33 (back off). Of the engagers, a group whose engage costs sum to at most
 * mNumPlayerAttackers are the player's attackers (`last_player_attackers`): an attacker stays
 * until it is no longer an engager, is hit away (+0x49c bit 6) or told to stop (bit 7, cleared),
 * its brain keeps no target (keep_flag) - or, after about 30 frames, when a free engager stands
 * at less than half its distance. A free engager within 6 of the player takes slot 0 at once.
 * Engagers that are not attackers get input 0x33; pairs closer around the player than
 * minSpreadAngle get 0x34 / 0x35 (spread out), pairs farther than maxSpreadAngle the reverse.
 * Enemy 0x1e attacking gets 0x33 for 4.5 s in every 5. buildCameraEngagerList keeps the living
 * engagers and the player's target, for 10 s after they were last one.
 */
#ifndef LOTR_ENCOUNTER_H
#define LOTR_ENCOUNTER_H

#include "object.h"

#include <stdint.h>

#define ENC_FOLLOWERS 32
#define ENC_LIST      64
#define ENC_ENGAGERS  16
#define ENC_CAMERA    64

typedef struct {
    Obj *followers[ENC_FOLLOWERS]; int nfollowers;  /* Xbox 0x4110c0 / count 0x411394 */
    Obj *enemies[ENC_LIST]; int nenemies;           /* 0x411140 / 0x4114ac */
    Obj *npcs[ENC_LIST]; int nnpcs;                 /* 0x411250 / 0x4114a4 */
    Obj *props[ENC_LIST]; int nprops;               /* MiscList 0x411398 / 0x4110bc */
    int num_engagers;                               /* 0x4114a8: the player's max_attackers */
    /* engagers / numActualEngagers and lastPlayerAttacker are target.h's `encounter` */
    int32_t frames[ENC_ENGAGERS];                   /* cheapyFrameCounter 0x418b90 */
    int32_t change_condition;                       /* eAttackerChangeCondition 0x41134c (3) */
    float min_spread, max_spread;                   /* 0x41149c (pi / 2), 0x4114b8 (2 pi) */
    uint8_t monster_frame;                          /* 0x4114bd: whose turn PickTargets is */
    struct { Obj *obj; float time; } camera[ENC_CAMERA]; int ncamera;   /* 0x410eb8 / 0x411504 */
} Encounter;

extern Encounter enc;

/* outside state ClEncounter reads */
extern float clock_mission_milli;      /* ClClock (Xbox 0x4b8ba4): the mission clock in ms */
extern float num_player_attackers;     /* ClPlayer::mNumPlayerAttackers (Xbox 0x1b0c60) */

void encounter_init(void);                          /* Init */
void encounter_update(float dt);                    /* Update: gather, pick targets, engage */
void encounter_gather_actors(void);
void encounter_pick_targets(void);
void encounter_player_engage(void);
void encounter_build_camera_engagers(void);
int encounter_is_player_attacker(const Obj *a);
int encounter_is_engager(const Obj *a);

#endif
