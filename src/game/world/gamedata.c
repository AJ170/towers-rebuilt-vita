/* The current game's data and the save slots - see gamedata.h.
 *
 * The Xbox indexes these arrays with whatever it is given (a mission is a byte, a hero 1-4, a
 * slot 0-9) and writes past them; the port reaches the same bytes inside sCurrentGameData /
 * the slots and ignores what would fall outside.
 *
 * Quirks kept:
 * - Commit's grade slot is mission file - 1, except mission file 14 (the 13th index) which
 *   counts as 13 - 1 = 12; and it marks the mission complete for getHero(), not the hero given.
 * - FMV bits: name n sets 1 << (n & 31) in the low word and, as a sign-extended 64-bit value,
 *   all of the high word when n = 31; name 32 (yar1_2) shares bit 0 with amo1_2. An unknown
 *   name counts as played.
 * - initCurrGameData gives hero 4 every move and level 9; with no mission file set (0) also
 *   hero 1.
 * Left out: the developer overrides of initCurrGameData (DIFFICULTY, the six "DIFFICULTY/..."
 * multipliers: ClDevConfiguration is compiled out of the Xbox game) and its one-time debug
 * tweak registration of the multipliers (0xe4dc0, flag 0x1bb384).
 */
#include "gamedata.h"
#include "heroes.h"
#include "platform.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

_Static_assert(offsetof(GameConfig, difficulty) == 0x004, "+0x004");
_Static_assert(offsetof(GameConfig, mission_complete) == 0x006, "+0x006");
_Static_assert(offsetof(GameConfig, mission) == 0x044, "+0x044");
_Static_assert(offsetof(GameConfig, num_projectiles) == 0x224, "+0x224");
_Static_assert(offsetof(GameConfig, first_time_unlocked) == 0x234, "+0x234");
_Static_assert(offsetof(GameConfig, stats) == 0x248, "+0x248");
_Static_assert(offsetof(GameConfig, abilities) == 0xf68, "+0xf68");
_Static_assert(offsetof(GameConfig, saved) == 0x13f0, "+0x13f0");
_Static_assert(offsetof(GameConfig, fmv_played) == 0x1440, "+0x1440");
_Static_assert(offsetof(GameConfig, in_front_end) == CURR_GAME_DATA_SIZE, "the block's end");

uint8_t save_slots[SAVE_SLOTS][SAVE_SLOT_SIZE];
int32_t gcfg_mission_file;
RespawnData gcfg_respawn_data;

#define CG_VA 0x004AB698u   /* sCurrentGameData's Xbox address: offsets below are from it */

/* the bytes at Xbox address `va` .. va + n inside sCurrentGameData, or NULL */
static uint8_t *cg(int64_t va, int n)
{
    int64_t off = va - (int64_t)CG_VA;
    if (off < 0 || off + n > CURR_GAME_DATA_SIZE) return NULL;
    return (uint8_t *)&game_config + off;
}
static int32_t cg_rd32(int64_t va) { int32_t v = 0; uint8_t *p = cg(va, 4); if (p) memcpy(&v, p, 4); return v; }
static void cg_wr32(int64_t va, int32_t v) { uint8_t *p = cg(va, 4); if (p) memcpy(p, &v, 4); }
static uint8_t cg_rd8(int64_t va) { uint8_t *p = cg(va, 1); return p ? *p : 0; }
static void cg_wr8(int64_t va, uint8_t v) { uint8_t *p = cg(va, 1); if (p) *p = v; }

/* x87 fistp after a chop (the CRT's _ftol 0xff7bc) */
static int32_t ftol(double v)
{
    if (v != v || v >= 2147483648.0 || v <= -2147483649.0) return INT32_MIN;
    return (int32_t)v;
}

/* ---- ClSaveGame -------------------------------------------------------------------------- */

static uint8_t *sg(int slot, int64_t off, int n)
{
    if (slot < 0 || slot >= SAVE_SLOTS || off < 0 || off + n > SAVE_SLOT_SIZE) return NULL;
    return save_slots[slot] + off;
}
static int32_t sg_rd32(int slot, int64_t off) { int32_t v = 0; uint8_t *p = sg(slot, off, 4); if (p) memcpy(&v, p, 4); return v; }
static void sg_wr32(int slot, int64_t off, int32_t v) { uint8_t *p = sg(slot, off, 4); if (p) memcpy(p, &v, 4); }
static uint8_t sg_rd8(int slot, int64_t off) { uint8_t *p = sg(slot, off, 1); return p ? *p : 0; }
static void sg_wr8(int slot, int64_t off, uint8_t v) { uint8_t *p = sg(slot, off, 1); if (p) *p = v; }

uint8_t *savegame_slot(int slot) { return slot >= 0 && slot < SAVE_SLOTS ? save_slots[slot] : NULL; }  /* 0xd1010 */
void savegame_set_valid(uint8_t valid, int slot) { sg_wr8(slot, 0x314, valid); }   /* 0xd0cd0 */
/* -- the slots on disk -- */
#define SAVE_FILE_SIZE (16 + SAVE_SLOT_SIZE + 4)
static const char save_magic[8] = { 'L', 'T', 'T', 'S', 'A', 'V', 'E', 0 };

static uint32_t fnv1a(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void save_name(int slot, char *out, size_t n) { snprintf(out, n, "SLOT%d.SAV", slot); }

int savegame_write(int slot)
{
    if (!savegame_slot(slot)) return SAVE_FAILED;
    uint8_t buf[SAVE_FILE_SIZE];
    memcpy(buf, save_magic, 8);
    put32(buf + 8, 1);
    put32(buf + 12, SAVE_SLOT_SIZE);
    memcpy(buf + 16, save_slots[slot], SAVE_SLOT_SIZE);
    put32(buf + 16 + SAVE_SLOT_SIZE, fnv1a(buf, 16 + SAVE_SLOT_SIZE));
    char name[16];
    save_name(slot, name, sizeof name);
    return plat_save_write(name, buf, sizeof buf) == 0 ? SAVE_OK : SAVE_FAILED;
}

int savegame_read(int slot)
{
    if (!savegame_slot(slot)) return SAVE_FAILED;
    char name[16];
    save_name(slot, name, sizeof name);
    size_t size = 0;
    uint8_t *buf = plat_save_read(name, &size);
    memset(save_slots[slot], 0, SAVE_SLOT_SIZE);
    if (!buf) return SAVE_NONE;
    int ok = size == SAVE_FILE_SIZE && !memcmp(buf, save_magic, 8) && get32(buf + 8) == 1 &&
             get32(buf + 12) == SAVE_SLOT_SIZE &&
             get32(buf + 16 + SAVE_SLOT_SIZE) == fnv1a(buf, 16 + SAVE_SLOT_SIZE);
    if (ok) memcpy(save_slots[slot], buf + 16, SAVE_SLOT_SIZE);
    plat_free(buf);
    if (!ok) plat_log(PLAT_LOG_WARN, "save game %s is damaged; slot %d left empty", name, slot);
    return ok ? SAVE_OK : SAVE_DAMAGED;
}

int savegame_read_all(void)
{
    int n = 0;
    for (int s = 0; s < SAVE_SLOTS; s++) n += savegame_read(s) == SAVE_OK;
    return n;
}

int savegame_delete(int slot)
{
    if (!savegame_slot(slot)) return SAVE_FAILED;
    char name[16];
    save_name(slot, name, sizeof name);
    memset(save_slots[slot], 0, SAVE_SLOT_SIZE);
    return plat_save_delete(name) == 0 ? SAVE_OK : SAVE_FAILED;
}

/* the per-hero fields (heroes 1-4: the Xbox's slot + base + hero x 4) */
#define SG_EXPERIENCE  0x04   /* 0xd0e90 / 0xd0eb0 */
#define SG_SKILL       0x14   /* 0xd0ef0 / 0xd0ed0 */
#define SG_LEVEL       0x24   /* 0xd0f30 / 0xd0f10 */
#define SG_PROJECTILES 0x34   /* 0xd0f50 / 0xd0f70 */
#define SG_MAX_EXP     0x44   /* 0xd0f90 / 0xd0fb0 */
static int64_t sg_complete(int m, int hero) { return 0x49 + (int64_t)m + (int64_t)hero * 15; }      /* 0xd0cf0 / 0xd0d70 */
static int64_t sg_score(int m, int hero) { return 0x1c + ((int64_t)hero * 15 + m) * 8; }            /* 0xd0da0 / 0xd0dc0 (+4: 0xd0df0 / 0xd0e10) */
static int64_t sg_ability(int a, int hero) { return 0x24c + (int64_t)hero * 0x28 + a; }            /* 0xd0e40 / 0xd0e60 */

/* ---- ClGameConfig ------------------------------------------------------------------------ */

void gcfg_set_mission_file(int n) { gcfg_mission_file = n; }                 /* 0xd1c00 */

/* ClGameConfig's constructor: a loaded game brings no skill meter. Without this its "perfect" lasted 0 seconds, and the HUD's sound for
 * its start (time left == its length: 0 == 0) started again in every frame */
void gcfg_construct(void)                                                    /* 0xd29d0 */
{
    for (int h = 0; h < 4; h++) kmeter_init(&game_config.stats[h].meter);
}

void gcfg_init_curr_game_data(void)                                          /* 0xd1c10 */
{
    GameConfig *g = &game_config;
    heroes_reset();
    memset(g, 0, CURR_GAME_DATA_SIZE);
    g->controller_config = 1;
    g->difficulty = 1;
    g->hero = 1;
    g->fmv_played[0] = g->fmv_played[1] = 0;
    memset(g->first_time_unlocked, 0, sizeof g->first_time_unlocked);
    for (int h = 0; h < 4; h++) {
        g->num_projectiles[h] = 0;
        for (int m = 0; m < 15; m++) {
            g->mission_complete[h][m] = 0;
            g->mission[h][m].grade = 3;
            g->mission[h][m].points = 0;
        }
    }
    for (int h = 0; h < 4; h++) {
        uint8_t all = h == 3 || (gcfg_mission_file == 0 && h == 0);
        stats_initialize(&g->stats[h], h, all ? 9 : 0);
        stats_setup(&g->stats[h]);
        abil_initialize(&g->abilities[h], all);
        abil_setup(&g->abilities[h]);
    }
}

static GameConfig kept_config;
static int32_t kept_mission;
static int kept;
void gcfg_keep(void) { if (!kept) { kept_config = game_config; kept_mission = gcfg_mission_file; kept = 1; } }
void gcfg_put_back(void) { if (kept) { game_config = kept_config; gcfg_mission_file = kept_mission; kept = 0; } }

void gcfg_max_curr_game_data(void)                                           /* 0xd1f30 */
{
    GameConfig *g = &game_config;
    heroes_reset();
    memset(g, 0, CURR_GAME_DATA_SIZE);
    g->fmv_played[0] = g->fmv_played[1] = 0xFFFFFFFFu;
    g->controller_config = 1;
    g->difficulty = 1;
    g->hero = 1;
    for (int h = 0; h < 4; h++) {
        g->num_projectiles[h] = 0;
        for (int m = 0; m < 15; m++) {
            g->mission_complete[h][m] = 1;
            g->mission[h][m].grade = 3;
            g->mission[h][m].points = 0;
        }
    }
    for (int h = 0; h < 4; h++) {
        stats_initialize(&g->stats[h], h, 9);
        stats_setup(&g->stats[h]);
        abil_initialize(&g->abilities[h], 1);
        abil_setup(&g->abilities[h]);
    }
}

void gcfg_load_slot(int slot)                                                /* 0xd2000 */
{
    GameConfig *g = &game_config;
    heroes_reset();                 /* (hero 4: Isildur's of this saved game) */
    g->hero = 1;
    g->fmv_played[0] = (uint32_t)sg_rd32(slot, 0);
    g->fmv_played[1] = (uint32_t)sg_rd32(slot, 4);
    for (int h = 1; h <= 4; h++) {
        for (int m = 0; m < 15; m++) {
            g->mission_complete[h - 1][m] = sg_rd8(slot, sg_complete(m, h));
            g->mission[h - 1][m].grade = sg_rd32(slot, sg_score(m, h));
            g->mission[h - 1][m].points = sg_rd32(slot, sg_score(m, h) + 4);
        }
        g->num_projectiles[h - 1] = sg_rd32(slot, SG_PROJECTILES + 4 * h);
        for (int a = 0; a < ABILITY_COUNT; a++) {
            if (sg_rd8(slot, sg_ability(a, h))) abil_give_cheat(&g->abilities[h - 1], a);
            else abil_remove_cheat(&g->abilities[h - 1], a);
        }
        PlayerStats *s = &g->stats[h - 1];
        s->experience = sg_rd32(slot, SG_EXPERIENCE + 4 * h);
        s->skill_points = sg_rd32(slot, SG_SKILL + 4 * h);
        s->pre_mission_level = sg_rd32(slot, SG_LEVEL + 4 * h);
        s->f70 = sg_rd32(slot, SG_MAX_EXP + 4 * h);
    }
}

void gcfg_save_slot(int slot)                                                /* 0xd2130 */
{
    GameConfig *g = &game_config;
    const int extra = heroes_save_begin();      /* (hero 4: Isildur's go into the saved game, an extra hero's into HEROES.SAV) */
    sg_wr32(slot, 0, (int32_t)g->fmv_played[0]);
    sg_wr32(slot, 4, (int32_t)g->fmv_played[1]);
    savegame_set_valid(1, slot);
    for (int h = 1; h <= 4; h++) {
        for (int m = 0; m < 15; m++) {
            sg_wr8(slot, sg_complete(m, h), g->mission_complete[h - 1][m]);
            sg_wr32(slot, sg_score(m, h), g->mission[h - 1][m].grade);
            sg_wr32(slot, sg_score(m, h) + 4, g->mission[h - 1][m].points);
        }
        for (int a = 0; a < ABILITY_COUNT; a++)
            sg_wr8(slot, sg_ability(a, h), abil_has(&g->abilities[h - 1], a));
        const PlayerStats *s = &g->stats[h - 1];
        sg_wr32(slot, SG_EXPERIENCE + 4 * h, s->experience);
        sg_wr32(slot, SG_SKILL + 4 * h, s->skill_points);
        sg_wr32(slot, SG_LEVEL + 4 * h, s->pre_mission_level);
        sg_wr32(slot, SG_PROJECTILES + 4 * h, g->num_projectiles[h - 1]);
        sg_wr32(slot, SG_MAX_EXP + 4 * h, s->f70);
    }
    heroes_save_end(extra);
}

void gcfg_set_save_game_time(int slot, uint32_t t0, uint32_t t1)             /* 0xd2250 */
{
    sg_wr32(slot, 0x315, (int32_t)t0);
    sg_wr32(slot, 0x319, (int32_t)t1);
}

uint8_t gcfg_controller_config(void) { return (uint8_t)game_config.controller_config; }  /* 0xd2350 */
void gcfg_set_controller_config(uint8_t c) { game_config.controller_config = c; }        /* 0xd2360 */
uint8_t gcfg_difficulty(void) { return game_config.difficulty; }                         /* 0xd2390 */
void gcfg_set_difficulty(uint8_t d) { if (d < 3) game_config.difficulty = d; }           /* 0xd2380 */

/* Impossible (the port's own, after TooTawersRecomp's): the game's Expert with a rule on top (actor_apply_damage). The saved
   game has room for the game's three only, so it is a setting kept beside the saves: on, every game played on Expert is on it */
static uint8_t impossible_kept;
int gcfg_impossible(void) { return impossible_kept && game_config.difficulty == 2; }
int gcfg_impossible_kept(void) { return impossible_kept; }
void gcfg_set_impossible(int on) { impossible_kept = on != 0; }
int gcfg_difficulty_choice(void) { return gcfg_impossible() ? 3 : game_config.difficulty; }
void gcfg_set_difficulty_choice(int d)
{
    if (d < 0 || d > 3) return;
    game_config.difficulty = (uint8_t)(d > 2 ? 2 : d);
    impossible_kept = d == 3;
}
/* a blow of dmg on a hero with health h of most: what it takes from him. From more than half: down to half at least, never
   his death; from half or less: all of it. So any enemy's second blow fells him */
int gcfg_impossible_blow(int h, int most, int dmg)
{
    if (dmg <= 0 || h <= 0 || most <= 0) return dmg;
    if (h > most / 2 + 1) {
        int left = h - dmg;
        if (left >= most / 2) left = most / 2;
        if (left < 1) left = 1;
        return h - left;
    }
    return h;
}

/* the "DIFFICULTY/Good Guy Easy / Normal / Hard" and "Bad Guy ..." values (Xbox 0x1bb2b8) */
static const float difficulty_mult[6] = { 0.7f, 1.0f, 1.3f, 1.3f, 1.0f, 0.7f };
float gcfg_good_guy_mult(void)                                               /* 0xd23a0 */
{
    unsigned i = game_config.difficulty;
    return i < 6 ? difficulty_mult[i] : 0.0f;   /* (the Xbox reads on past the table) */
}
float gcfg_bad_guy_mult(void)                                                /* 0xd23b0 */
{
    unsigned i = 3u + game_config.difficulty;
    return i < 6 ? difficulty_mult[i] : 0.0f;
}

static int64_t complete_va(int m, int hero) { return 0x004AB68F + (int64_t)m + (int64_t)hero * 15; }
static int64_t grade_va(int m, int hero) { return 0x004AB664 + ((int64_t)hero * 15 + m) * 8; }

void gcfg_set_max_unlocked_mission(uint8_t n, int hero)                      /* 0xd23c0 */
{
    for (int i = 0; i < n; i++) cg_wr8(complete_va(i, hero), 1);
    for (int i = n; i < 15; i++) cg_wr8(complete_va(i, hero), 0);
}
uint8_t gcfg_mission_complete(uint8_t m, int hero) { return cg_rd8(complete_va(m, hero)); }   /* 0xd2420 */
int32_t gcfg_mission_grade(uint8_t m, int hero) { return cg_rd32(grade_va(m, hero)); }        /* 0xd2440 */

void gcfg_set_mission_complete(uint8_t m, int complete, int hero)            /* 0xd2a30 */
{
    GameConfig *g = &game_config;
    int8_t *ft = g->first_time_unlocked;
    if (!cg_rd8(0x004AB69E + m) && !cg_rd8(0x004AB6AD + m) && !cg_rd8(0x004AB6BC + m) && complete) {
        if (m < 11) {
            cg_wr8(0x004AB8CD + m, 1);
            if (m == 3 && g->stats[2].level > 3) ft[0xf] = 1;
            else if (m == 5 && g->stats[1].level > 3) ft[0xe] = 1;
            else if (m == 6 && g->stats[0].level > 3) ft[0xd] = 1;
        } else if (m == 11) {
            if (g->stats[0].level > 8) ft[0x10] = 1;
            if (g->stats[2].level > 8) ft[0x12] = 1;
            if (g->stats[1].level > 8) ft[0x11] = 1;
        } else if (m == 12) {
            ft[0xc] = 1;
        }
    } else if (m == 12 && !g->mission_complete[3][12] && complete) {
        ft[0x13] = 1;
    }
    cg_wr8(complete_va(m, hero), (uint8_t)complete);
}

int gcfg_calculate_grade(void)                                               /* 0xd2920 */
{
    const PlayerStats *s = &game_config.stats[gcfg_hero() - 1];
    int32_t a = s->grade_count[0] * 4, b = s->grade_count[1] * 3, c = s->grade_count[2] * 2;
    int32_t d = s->grade_count[3];
    int r = 0;
    int32_t best = a;
    if (a < b) { best = b; r = 1; }
    if (best < c) { best = c; r = 2; }
    if (best < d) return 3;
    if (r == 0 && a == d) r = a == 0 ? 3 : 1;
    return r;
}

uint8_t gcfg_prologue_again;
void gcfg_commit(int hero, uint32_t commit)                                  /* 0xd2b90 */
{
    GameConfig *g = &game_config;
    uint8_t c = (uint8_t)commit;
    int32_t mf = gcfg_mission_file;
    if (c) {
        int32_t m = mf - 1, idx = m == 13 ? mf - 2 : m;
        int64_t gva = 0x004AB664 + ((int64_t)hero * 15 + idx) * 8;
        if (gcfg_calculate_grade() < cg_rd32(gva)) cg_wr32(gva, gcfg_calculate_grade());
        if (m == 13) {
            gcfg_set_mission_complete((uint8_t)(mf - 2), 1, gcfg_hero());
            gcfg_set_mission_complete((uint8_t)(mf - 1), 1, gcfg_hero());
        } else {
            gcfg_set_mission_complete((uint8_t)(mf - 1), 1, gcfg_hero());
        }
        if (m == 1 && !g->mission_complete[0][2] && !g->mission_complete[1][2] &&
            !g->mission_complete[2][2]) {
            gcfg_set_max_unlocked_mission(2, 1);
            gcfg_set_max_unlocked_mission(2, 2);
            gcfg_set_max_unlocked_mission(2, 3);
        }
    }
    if (g->buying) {
        g->buying = 0;
        if (c) cg_wr32(0x004AB600 + (int64_t)hero * 0x348, g->spent);   /* stats[hero - 1].skill_base */
        else g->spendable = 0;
    }
    if (mf == 1) {
        /* (the first time Aragorn begins with what Isildur got. The Xbox never gets here again before mission 2 is done; with the
           port's replays this would take from Aragorn what he has) */
        int again = gcfg_prologue_again && gcfg_mission_complete(1, 1) == 1;
        if (!again && !g->mission_complete[0][2] && !g->mission_complete[1][2] && !g->mission_complete[2][2] && c) {
            float xp;
            uint8_t *p = cg(0x004AB628 + (int64_t)hero * 0x348, 4);   /* stats[hero - 1].mission_experience */
            memcpy(&xp, p ? p : (const uint8_t *)"\0\0\0\0", 4);
            int32_t n = ftol(xp);
            stats_initialize(&g->stats[0], 0, 0);
            stats_setup(&g->stats[0]);
            abil_initialize(&g->abilities[0], 0);
            abil_setup(&g->abilities[0]);
            stats_increment_experience(gcfg_stats(gcfg_hero()), (float)n);   /* ClPlayer::getPlayerStats */
        } else if (c) {
            gcfg_restore_aragorn();
        }
    }
    if (hero >= 1 && hero <= 4) {
        stats_commit(&g->stats[hero - 1], commit);
        abil_commit(&g->abilities[hero - 1], c);
    }
}

void gcfg_clear_respawn(void)                                                /* 0xd2490 */
{
    memset(&gcfg_respawn_data, 0, sizeof gcfg_respawn_data);
    gcfg_respawn_data.v[1] = gcfg_respawn_data.v[2] = -1;
}
void gcfg_set_respawn(const RespawnData *r)                                  /* 0xd24f0 */
{
    if (gcfg_respawn_data.v[0] < r->v[0]) gcfg_respawn_data = *r;
}

/* the Xbox's table 0x17b820: {mission file, near, far} */
static const struct { int32_t mission; float near_plane, far_plane; } clip_planes[15] = {
    { 0, 2.0f, 800.0f }, { 1, 2.0f, 300.0f }, { 2, 2.0f, 300.0f }, { 3, 2.0f, 300.0f },
    { 4, 2.0f, 300.0f }, { 5, 2.0f, 300.0f }, { 6, 2.0f, 300.0f }, { 7, 2.0f, 300.0f },
    { 8, 2.0f, 400.0f }, { 9, 2.0f, 300.0f }, { 10, 2.0f, 300.0f }, { 11, 2.0f, 300.0f },
    { 12, 2.0f, 300.0f }, { 13, 2.0f, 300.0f }, { 14, 2.0f, 300.0f },
};
void gcfg_clip_planes(float *near_plane, float *far_plane)                   /* 0xd2520 */
{
    for (int i = 0; i < 15; i++)
        if (clip_planes[i].mission == gcfg_mission_file) {
            *near_plane = clip_planes[i].near_plane;
            *far_plane = clip_planes[i].far_plane;
            return;
        }
    *near_plane = 2.0f;
    *far_plane = 300.0f;
}

/* the FMV names (Xbox 0x1bb2d0) */
static const char *const fmv_names[33] = {
    "amo1_2", "amo1_3", "Attract", "bal1_1", "bal1_2", "bal1_3", "bal1_4", "death", "E3End",
    "E3Start", "ealogo", "fan1_1", "fan2_1", "gat1_1", "gat1_2", "hal2_1", "hol1_1", "hol1_2",
    "isi0_1", "mont", "NewLine", "roh1_1", "roh2_1", "roh3_1", "roh3_2", "sfslogo", "titlecrd",
    "top1_1", "top1_3", "wea1_2", "wea1_3", "yar1_1", "yar1_2",
};
static int fmv_index(const char *name)
{
    for (int i = 0; i < 33; i++)
        if (!strcasecmp(fmv_names[i], name)) return i;
    return -1;
}
void gcfg_fmv_played_state(uint32_t out[2])                                  /* 0xd2820 */
{
    out[0] = game_config.fmv_played[0];
    out[1] = game_config.fmv_played[1];
}
void gcfg_set_fmv_played(const char *name)                                   /* 0xd2840 */
{
    int i = fmv_index(name);
    if (i < 0) return;
    uint32_t bit = 1u << (i & 31);
    game_config.fmv_played[0] |= bit;
    game_config.fmv_played[1] |= (uint32_t)((int32_t)bit >> 31);
}
int gcfg_fmv_played(const char *name)                                        /* 0xd28a0 */
{
    int i = fmv_index(name);
    if (i < 0) return 1;
    uint32_t bit = 1u << (i & 31);
    return (bit & game_config.fmv_played[0]) || ((uint32_t)((int32_t)bit >> 31) & game_config.fmv_played[1]);
}

int32_t gcfg_stills_index(void) { return game_config.stills_index; }         /* 0xd2900 */
void gcfg_set_stills_index(int32_t i) { game_config.stills_index = i; }      /* 0xd2910 */
