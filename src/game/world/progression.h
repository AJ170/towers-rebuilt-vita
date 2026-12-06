/* The hero's progression: experience and levels (ClPlayerStats), the kill meter (ClKillMeter),
 * the bought moves (ClPlayerAbilities) and the ClGameConfig accessors that hold them per hero.
 *
 * Replaces (PS2 / Xbox), following the Xbox build:
 *   ClPlayerStats  0x1cfe80-0x1d1800 / 0x9d3d0-0x9e0a0: loadDB 0x9da50, initialize 0x9dc30,
 *     setup 0x9d3d0, missionInit 0x9d7d0, missionInitForEndMission 0x9d810, Commit 0x9d6e0,
 *     the level for the experience 0x9d650 (inlined on the PS2), getExperienceForThisLevel
 *     0x9d6d0, getExperienceForNextLevel 0x9d6a0, getLevelExperienceMultipler 0x9d830,
 *     getDamageMultiplier 0x9d490, getPickupFromPickupClass 0x9d4c0, giveArrows 0x9d460,
 *     healDamage 0x9d400, awardExperience 0x9dde0, incrementExperience 0x9dd90,
 *     incrementMaxExperience 0x9d3e0, update 0x9e080.
 *   ClKillMeter (the first 0x64 bytes of ClPlayerStats) 0x1d0160-0x1d0ad0: init 0x9d850,
 *     loadDB 0x9d8e0, add 0x9d9d0, getKillGradeLevel 0x9da00, getGrade 0x9de10, the decay /
 *     get-hit rate getters 0x9de60 / 0x9de90 (inlined on the PS2), damage 0x9dec0, update 0x9df70.
 *   ClPlayerAbilities 0x1d1800-0x1d2510 / 0x9ca90-0x9d3c0: initialize 0x9cb90 (+ its tail
 *     0x9d0f4), missionInit 0x9cb70, Commit 0x9cb50, giveAbility 0x9cad0, removeAbility 0x9caf0,
 *     hasAbility 0x9cab0, give / removeAbilityCheat 0x9cb10 / 0x9cb30, getKillMeterValue 0x9ca90;
 *     update / setup are empty (0x9d3b0, 0xe47d0).
 *   ClGameConfig (PS2 0x1c1cb0-0x1c2bc0 / Xbox 0xd2270-0xd2820): see the gcfg_ functions.
 *
 * Xbox vs PS2 (the port follows the Xbox):
 * - The Xbox's ClPlayerStats::update only loads the tables and runs the kill meter: the PS2's
 *   time / health tallies (+0xc8, +0x324, +0x328) and the debug key are gone. ClPlayerStats is
 *   0x348 bytes (PS2 0x350).
 * - The player actor's fields: HP +0x2fc (PS2 +0x300), arrows +0x304 / max +0x306 (PS2 +0x308 /
 *   +0x30a); its vtable getHP +0x98, setHP +0x9c, getMaxHP +0xa4 (PS2 +0x9c / +0xa0 / +0xa8).
 * - ClDevConfiguration (the developers' "<name>.CFG" overrides: "xp_xp%d", "xp_skill%d",
 *   "xp_mult%d", "ABILITIES_*", "DIFFICULTY"...) is compiled out of the Xbox game: its table count
 *   (0x4b91ec) is only ever set to 0, so ClDevConfiguration::get (0xe3af0) always answers NULL.
 *   The port keeps the look-ups behind `prog_hooks.dev_config` (NULL = the retail game).
 * Quirks kept: Commit with hero 4 (or any hero outside 1-3) unlocks the item numbered by the
 *   commit argument itself (the Xbox reuses the argument's register); initialize leaves +0x64
 *   cleared only by the later write and keeps +0x5c (the kill meter's perfect timer) as it was.
 */
#ifndef LOTR_PROGRESSION_H
#define LOTR_PROGRESSION_H

#include <stdint.h>

/* ClKillMeter, 0x64 bytes */
typedef struct {
    uint8_t loaded;             /* +0x00: loadDB has run */
    uint8_t pad01[3];
    float value;                /* +0x04: 0 .. 100 */
    float decay;                /* +0x08: falls `decay` x the grade's rate a second (10) */
    float kill_levels[4];       /* +0x0c: __ABILITIES_KILL_LEVELS (80, 58, 25, 0) */
    float f1c;                  /* +0x1c */
    float tax_rates[4];         /* +0x20: __ABILITIES_TAX_RATES */
    float f30;                  /* +0x30 (never written) */
    float decay_rates[4];       /* +0x34: __ABILITIES_DECAY_RATES (grade A..D) */
    float f44;                  /* +0x44 (never written) */
    float gethit_rates[4];      /* +0x48: __ABILITIES_GETHIT_RATES */
    float f58;                  /* +0x58 (never written) */
    float perfect_time;         /* +0x5c: > 0 = "perfect" (the meter stays) */
    float perfect_duration;     /* +0x60: 10 s */
} KillMeter;

/* ClPlayerStats, 0x348 bytes (one per hero in ClGameConfig) */
typedef struct {
    KillMeter meter;            /* +0x00 */
    int32_t skill_points;       /* +0x64: skill points earned in all */
    int32_t skill_base;         /* +0x68: taken off the mission's experience at Commit */
    int32_t experience;         /* +0x6c: banked experience */
    int32_t f70;                /* +0x70 */
    int32_t pre_mission_level;  /* +0x74 */
    int32_t level;              /* +0x78: 0 .. 9 */
    uint8_t leveled_up;         /* +0x7c */
    uint8_t pad7d[3];
    int32_t damage_kind;        /* +0x80: which multiplier getDamageMultiplier answers */
    float damage_mult[3];       /* +0x84 */
    float mission_experience;   /* +0x90: this mission's experience */
    int32_t mission_max_experience; /* +0x94 */
    int32_t enemies_killed;     /* +0x98 */
    int32_t enemies_spawned;    /* +0x9c */
    int32_t grade_count[5];     /* +0xa0: kills per kill-meter grade */
    uint8_t rest[0x348 - 0xb4]; /* +0xb4 (not touched here) */
} PlayerStats;

/* ClPlayerAbilities, 0x50 bytes: the moves owned now and at the last Commit */
#define ABILITY_COUNT 0x28
typedef struct {
    uint8_t has[ABILITY_COUNT];       /* +0x00 */
    uint8_t committed[ABILITY_COUNT]; /* +0x28 */
} PlayerAbilities;

/* the level table (Xbox 0x1b10b0): level, experience to reach it, skill points */
typedef struct { int32_t level, experience, skill; } Advancement;
extern Advancement prog_advancement[10];
extern float prog_level_xp_mult[15];      /* saLevelExperienceMultipliers (0x1b1128) */
extern uint8_t prog_db_loaded;            /* ClPlayerStats::mDBLoaded (0x43b410) */
void prog_reset_tables(void);             /* the tables as the game starts (the .xbe's values) */

/* What the progression needs from unported systems. NULL entries: no player (HP 0 of 0, no
 * arrows, healing / arrows do nothing), no level-up effect, no dev configuration. */
typedef struct {
    int (*hp)(void);            /* the player actor's getHP (vtable +0x98) */
    int (*max_hp)(void);        /* getMaxHP (+0xa4) */
    void (*set_hp)(int hp);     /* setHP (+0x9c) */
    void (*add_hp)(int amount); /* healDamage's raw add to the HP field (+0x2fc) */
    int16_t *(*arrows)(void);   /* the player actor's arrows: [0] now (+0x304), [1] most (+0x306) */
    void (*leveled_up)(void);   /* ClPlayer::onLeveledUp (0x988d0: the level-up effect 0x1b7) */
    const int32_t *(*dev_config)(const char *name);  /* ClDevConfiguration::get (retail: NULL) */
} ProgHooks;
extern ProgHooks prog_hooks;
extern uint8_t player_perfect;            /* ClPlayer::setPerfect's flag (Xbox 0x43b191) */

/* ---- ClKillMeter ---- */
void kmeter_init(KillMeter *m);
void kmeter_load_db(KillMeter *m);
void kmeter_add(KillMeter *m, float kills);
float kmeter_grade_level(int grade);
int kmeter_grade(const KillMeter *m);     /* 0 = A ... 3 = D */
float kmeter_decay_rate(KillMeter *m, int i);
float kmeter_gethit_rate(KillMeter *m, int i);
void kmeter_damage(KillMeter *m);
void kmeter_update(KillMeter *m, float dt);

/* ---- ClPlayerStats ---- */
void stats_load_db(void);
void stats_initialize(PlayerStats *s, int hero_index, int level);
void stats_setup(PlayerStats *s);
void stats_mission_init(PlayerStats *s);
void stats_mission_init_end(PlayerStats *s);
void stats_commit(PlayerStats *s, uint32_t commit);  /* the low byte says commit; see the quirk */
int stats_level_for_experience(const PlayerStats *s);
int stats_experience_this_level(const PlayerStats *s);
int stats_experience_next_level(const PlayerStats *s);
float stats_level_experience_mult(int level);
float stats_damage_mult(const PlayerStats *s);
int stats_pickup_from_class(int pickup_class);
void stats_give_arrows(int n);
void stats_heal(int amount);
void stats_award_experience(PlayerStats *s, int enemy_id);
void stats_increment_experience(PlayerStats *s, float xp);
void stats_increment_max_experience(PlayerStats *s, int xp);
void stats_update(PlayerStats *s, float dt);

/* ---- ClPlayerAbilities ---- */
void abil_initialize(PlayerAbilities *a, uint8_t all);
void abil_mission_init(PlayerAbilities *a);
void abil_commit(PlayerAbilities *a, uint8_t commit);
void abil_give(PlayerAbilities *a, int ability);
void abil_remove(PlayerAbilities *a, int ability);
uint8_t abil_has(const PlayerAbilities *a, int ability);
void abil_give_cheat(PlayerAbilities *a, int ability);
void abil_remove_cheat(PlayerAbilities *a, int ability);
float abil_kill_meter_value(int ability);   /* the upgrade record's +0x28 as a float */
void abil_update(PlayerAbilities *a, float dt);
void abil_setup(PlayerAbilities *a);

/* ---- ClGameConfig: the heroes' progression (Xbox 0x4ab598 + hero x 0x348, 0x4ac5b0 + hero x
 * 0x50; heroes 1-4) ----
 * The first 0x1450 bytes are sCurrentGameData exactly as on the Xbox (0x4ab698; the save game
 * code in gamedata.c copies them to and from the save slots); the rest are other statics. */
typedef struct { int32_t grade, points; } MissionScore;   /* grade: 0 best ... 3 */
typedef struct {
    uint32_t controller_config; /* +0x000 (0x4ab698) */
    uint8_t difficulty;         /* +0x004 (0x4ab69c): 0 easy, 1 normal, 2 hard */
    uint8_t hero;               /* +0x005 (0x4ab69d) */
    uint8_t mission_complete[4][15];    /* +0x006 (0x4ab69e): per hero 1-4, per mission */
    uint8_t pad42[2];
    MissionScore mission[4][15];        /* +0x044 (0x4ab6dc) */
    int32_t num_projectiles[4];         /* +0x224 (0x4ab8bc) */
    int8_t first_time_unlocked[0x14];   /* +0x234 (0x4ab8cc) */
    PlayerStats stats[4];       /* +0x248 (0x4ab8e0) */
    PlayerAbilities abilities[4];   /* +0xf68 (0x4ac600) */
    PlayerStats stats5;         /* +0x10a8 (0x4ac740): a fifth, built by the constructor only */
    PlayerAbilities saved;      /* +0x13f0 (0x4aca88): hero 1's moves while all are given */
    uint32_t fmv_played[2];     /* +0x1440 (0x4acad8): a bit per FMV (see gamedata.c) */
    int32_t stills_index;       /* +0x1448 (0x4acae0) */
    uint32_t f144c;             /* +0x144c */
    /* --- not part of the saved block --- */
    uint8_t in_front_end;       /* 0x1bb2a8 */
    uint8_t in_game;            /* 0x18d741 = !in_front_end */
    uint8_t buying;             /* sBuying 0x4ab678 */
    int32_t spendable;          /* sSpendableSkillPoints 0x4ab67c */
    int32_t spent;              /* sSpent 0x4ab270 */
} GameConfig;
#define CURR_GAME_DATA_SIZE 0x1450   /* sCurrentGameData: the first bytes of GameConfig */
extern GameConfig game_config;

int gcfg_hero(void);                                  /* getHero 0xd2310: 1-4 */
void gcfg_set_hero(int hero);                         /* setHero 0xd2300 */
uint8_t gcfg_in_front_end(void);                      /* 0xd27e0 */
void gcfg_set_in_front_end(uint8_t b);                /* 0xd27f0 */
void gcfg_set_first_time_unlocked(int item, uint8_t b);  /* 0xd2460 */
int gcfg_first_time_unlocked(int item);               /* 0xd2470 */
PlayerStats *gcfg_stats(int hero);                    /* getPlayerStatsPtr 0xd26f0 */
PlayerAbilities *gcfg_abilities(int hero);            /* getPlayerAbilitiesPtr 0xd2710 */
void gcfg_set_has_ability(int ability, uint8_t b, int hero);   /* 0xd2570 */
uint8_t gcfg_has_ability(int ability, int hero);      /* 0xd25b0 */
void gcfg_inc_experience(int hero, float xp);         /* incCurrExperience 0xd25d0 */
int gcfg_curr_level(int hero);                        /* 0xd25f0 */
int gcfg_pre_mission_level(int hero);                 /* 0xd2610 */
void gcfg_begin_buying(int hero);                     /* 0xd2630 */
int gcfg_spendable(void);                             /* 0xd2670 */
uint8_t gcfg_spend(int hero, int n);                  /* spendSpendableSkillPoints 0xd2680 */
uint8_t gcfg_return_spent(int hero, int n);           /* returnSpendableSkillPoints 0xd26b0 */
int gcfg_grade_count(int hero, int grade);            /* 0xd26d0 */
int gcfg_mission_experience(int hero);                /* 0xd2720 */
int gcfg_mission_max_experience(int hero);            /* 0xd2740 */
int gcfg_mission_enemies_killed(int hero);            /* 0xd27c0 */
void gcfg_mission_init(void);                         /* 0xd2760 */
void gcfg_mission_init_end(void);                     /* 0xd27a0 */
void gcfg_save_aragorn(void);     /* 0xd2270: hero 1's moves into `saved`, then all of them */
void gcfg_restore_aragorn(void);  /* 0xd22c0 (restoreAragornGameData): hero 1's moves from `saved` */

#endif
