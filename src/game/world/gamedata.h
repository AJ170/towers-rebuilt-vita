/* The current game's data and the save slots: ClGameConfig's game data (the first 0x1450 bytes
 * of `game_config`, Xbox sCurrentGameData 0x4ab698) and ClSaveGame (10 slots of 0x328 bytes,
 * Xbox 0x4a9170).
 *
 * Replaces (PS2 / Xbox), following the Xbox:
 *   ClGameConfig: initCurrGameData 0x1c3340 / 0xd1c10, maxCurrGameData 0x1c3130 / 0xd1f30,
 *     setCurrGameData (load a slot) 0x1c2f10 / 0xd2000, setSaveGameData (fill a slot)
 *     0x1c2d10 / 0xd2130, setSaveGameTime 0x1c2ce0 / 0xd2250, get / setControllerConfig
 *     0xd2350 / 0xd2360 (+ the pointer 0xd2370), get / setDifficulty 0xd2390 / 0xd2380, the
 *     good / bad guy difficulty multipliers 0xd23a0 / 0xd23b0, setMaxUnlockedMission 0xd23c0,
 *     getMissionComplete 0xd2420, getMissionGrade 0xd2440, clear / get / setRespawn 0xd2490 /
 *     0xd24e0 / 0xd24f0, getClipPlanes 0xd2520, getFmvPlayedState 0xd2820, set / getFmvPlayed
 *     0xd2840 / 0xd28a0, get / setStillsIndex 0xd2900 / 0xd2910, calculateGrade 0xd2920,
 *     setMissionComplete 0xd2a30, Commit 0xd2b90, setMissionFile 0xd1c00.
 *   ClSaveGame's slot accessors 0xd0cd0-0xd1010 (the PS2's 0x250590-0x250b40).
 *
 * Heroes are 1-4 (1 Aragorn, 2 Legolas, 3 Gimli, 4 the secret one), missions 0-14 (mission file
 * n = mission n - 1). A grade is 0 (best) ... 3; a mission's stored grade only gets better.
 */
#ifndef LOTR_GAMEDATA_H
#define LOTR_GAMEDATA_H

#include "progression.h"

#include <stdint.h>

/* ---- ClSaveGame: the save slots (each the image written to the memory unit) ---- */
#define SAVE_SLOTS 10
#define SAVE_SLOT_SIZE 0x328
/* Slot layout (heroes 1-4): +0x000 u32 FMVs played[2]; +0x008 u32 banked experience[4];
 * +0x018 skill points[4]; +0x028 level[4] (the pre-mission level); +0x038 projectiles[4];
 * +0x048 experience +0x70[4]; +0x058 u8 mission complete[4][15]; +0x094 {grade, points}[4][15];
 * +0x274 u8 has ability[4][40]; +0x314 u8 valid; +0x315 u32 save time[2] (unaligned). */
extern uint8_t save_slots[SAVE_SLOTS][SAVE_SLOT_SIZE];
uint8_t *savegame_slot(int slot);                       /* 0xd1010: NULL unless 0-9 */
void savegame_set_valid(uint8_t valid, int slot);       /* 0xd0cd0 */

/* The slots on disk (the port's own; the Xbox wrote them to the memory unit): "SLOT<n>.SAV" in
 * the platform's save folder = 16-byte header ("LTTSAVE\0", u32 version 1, u32 0x328), the
 * 0x328-byte slot image, u32 FNV-1a checksum of all before it. Little-endian. */
enum { SAVE_OK = 0, SAVE_NONE = 1, SAVE_DAMAGED = -1, SAVE_FAILED = -2 };
int savegame_write(int slot);       /* save_slots[slot] to its file */
int savegame_read(int slot);        /* its file to save_slots[slot] (cleared if none / damaged) */
int savegame_read_all(void);        /* every slot; returns how many were read */
int savegame_delete(int slot);      /* the file, and the slot cleared */

/* ---- ClGameConfig ---- */
extern int32_t gcfg_mission_file;     /* sMissionFile (Xbox 0x1bb2a4): 1 ... 15 */
typedef struct { int32_t v[12]; } RespawnData;   /* v[0] = the checkpoint's order */
extern RespawnData gcfg_respawn_data; /* sRespawnData (Xbox 0x1bb354) */

void gcfg_set_mission_file(int n);                      /* 0xd1c00 */
void gcfg_construct(void);                              /* 0xd29d0, when the program starts: the skill meters (a loaded game has none) */
void gcfg_init_curr_game_data(void);                    /* 0xd1c10: a new game */
void gcfg_max_curr_game_data(void);                     /* 0xd1f30: everything unlocked */
/* (the port's, for Versus) the game in progress put aside while a match has its own data, and back as it was */
void gcfg_keep(void);
void gcfg_put_back(void);
void gcfg_load_slot(int slot);                          /* setCurrGameData 0xd2000 */
void gcfg_save_slot(int slot);                          /* setSaveGameData 0xd2130 */
void gcfg_set_save_game_time(int slot, uint32_t t0, uint32_t t1);   /* 0xd2250 */
uint8_t gcfg_controller_config(void);                   /* 0xd2350 */
void gcfg_set_controller_config(uint8_t c);             /* 0xd2360 */
uint8_t gcfg_difficulty(void);                          /* 0xd2390 */
void gcfg_set_difficulty(uint8_t d);                    /* 0xd2380: 0-2, others ignored */
/* the port's fourth difficulty, Impossible: Expert with "any enemy's second blow fells the hero" */
int gcfg_impossible(void);                              /* on, and the game on Expert */
int gcfg_impossible_kept(void);                         /* the setting alone (kept with the options) */
void gcfg_set_impossible(int on);
int gcfg_difficulty_choice(void);                       /* the menus': 0-2 the game's, 3 Impossible */
void gcfg_set_difficulty_choice(int d);
int gcfg_impossible_blow(int h, int most, int dmg);     /* what a blow takes on Impossible */
float gcfg_good_guy_mult(void);                         /* 0xd23a0 */
float gcfg_bad_guy_mult(void);                          /* 0xd23b0 */
void gcfg_set_max_unlocked_mission(uint8_t n, int hero);   /* 0xd23c0: missions 0..n-1 open */
uint8_t gcfg_mission_complete(uint8_t m, int hero);     /* 0xd2420 */
int32_t gcfg_mission_grade(uint8_t m, int hero);        /* 0xd2440 */
void gcfg_set_mission_complete(uint8_t m, int complete, int hero);   /* 0xd2a30 */
int gcfg_calculate_grade(void);                         /* 0xd2920: the hero's kill grades */
extern uint8_t gcfg_prologue_again;     /* (the port's) the prologue was chosen on the map, after it had been done */
void gcfg_commit(int hero, uint32_t commit);            /* Commit 0xd2b90 (low byte = commit) */
void gcfg_clear_respawn(void);                          /* 0xd2490 */
void gcfg_set_respawn(const RespawnData *r);            /* 0xd24f0: kept if v[0] is higher */
void gcfg_clip_planes(float *near_plane, float *far_plane);   /* 0xd2520: for the mission file */
void gcfg_fmv_played_state(uint32_t out[2]);            /* 0xd2820 */
void gcfg_set_fmv_played(const char *name);             /* 0xd2840 */
int gcfg_fmv_played(const char *name);                  /* 0xd28a0 (unknown names: 1) */
int32_t gcfg_stills_index(void);                        /* 0xd2900 */
void gcfg_set_stills_index(int32_t i);                  /* 0xd2910 */

#endif
