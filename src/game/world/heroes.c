/* The extra heroes: see heroes.h. */
#include "player/versus.h"
#include "heroes.h"

#include "gamedata.h"
#include "progression.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

#define FILE_NAME "HEROES.SAV"

/* the order of the mod's character select */
static const struct { const char *id, *title, *cast; } who[EXTRA_HEROES] = {
    { "boromir", "Boromir", "Boromir" },
    { "gandalf", "Gandalf", "Gandalf the Grey" },
    { "frodo", "Frodo", "Frodo" },
    { "lurtz", "Lurtz", "Lurtz" },
    { "elrond", "Elrond", "Elrond" },
    { "uruk", "Berserker", "Uruk-hai berserker" },
    { "sauron", "Sauron", "Sauron" },
};

/* what the game keeps of a hero (gcfg_load_slot / gcfg_save_slot, and all of his statistics and moves as they are in play) */
typedef struct {
    uint8_t complete[15], pad;
    MissionScore mission[15];
    int32_t projectiles;
    PlayerStats stats;
    PlayerAbilities abilities;
} Record;

static Record rec[EXTRA_HEROES + 1];        /* the extra heroes', then Isildur's while another is in his place */
static uint8_t have[EXTRA_HEROES + 1];
static int owner = -1;                      /* whose hero 4's records are now */
static int loaded, changed;
int heroes_forced;

const char *heroes_title(int k) { return k >= 0 && k < EXTRA_HEROES ? who[k].title : ""; }
const char *heroes_cast(int k) { return k >= 0 && k < EXTRA_HEROES ? who[k].cast : ""; }
/* (as the mod: Gandalf's and Sauron's shots a beam, Frodo and the Berserker throw; Lurtz has his own bow, the others the hero's) */
int heroes_shot(int k) { return k == 1 || k == 6 ? 1 : k == 2 || k == 5 ? 2 : k == 3 ? 3 : 0; }
int heroes_extra(void) { return owner; }
int heroes_playing(void) { return gcfg_hero() == 4 && !versus_on ? owner : -1; }     /* (Versus: who each player is is its set-up's) */
/* (as the mod: Frodo is of Gimli's height, and plays Gimli's levels with Gimli's moves) */
int heroes_variant(void) { return heroes_playing() == 2 && !getenv("LOTR_FRODO_TALL") ? 3 : gcfg_hero(); }

int heroes_open(void)
{
    if (heroes_forced) return 1;
    int last = 0, secret = 0;               /* (as the fourth hero: ls_character_count) */
    for (int h = 1; h <= 3; h++) {
        last |= gcfg_mission_complete(0xb, h) == 1;
        secret |= gcfg_mission_complete(0xd, h) == 1;
    }
    return last && secret;
}

static void take(Record *r)
{
    GameConfig *g = &game_config;
    memset(r, 0, sizeof *r);
    memcpy(r->complete, g->mission_complete[3], sizeof r->complete);
    memcpy(r->mission, g->mission[3], sizeof r->mission);
    r->projectiles = g->num_projectiles[3];
    r->stats = g->stats[3];
    r->abilities = g->abilities[3];
}

static void give(const Record *r)
{
    GameConfig *g = &game_config;
    memcpy(g->mission_complete[3], r->complete, sizeof r->complete);
    memcpy(g->mission[3], r->mission, sizeof r->mission);
    g->num_projectiles[3] = r->projectiles;
    g->stats[3] = r->stats;
    g->abilities[3] = r->abilities;
}

/* a new hero: level 1, nothing done, nothing bought */
static void fresh(void)
{
    GameConfig *g = &game_config;
    g->num_projectiles[3] = 0;
    for (int m = 0; m < 15; m++) {
        g->mission_complete[3][m] = 0;
        g->mission[3][m].grade = 3;
        g->mission[3][m].points = 0;
    }
    memset(&g->stats[3], 0, sizeof g->stats[3]);
    kmeter_init(&g->stats[3].meter);
    stats_initialize(&g->stats[3], 3, 0);
    stats_setup(&g->stats[3]);
    abil_initialize(&g->abilities[3], 0);
    abil_setup(&g->abilities[3]);
}

/* HEROES.SAV: "LHR1", the size of a record, then for each extra hero his name (16 bytes), whether he has records, and them */
static void load(void)
{
    if (loaded) return;
    loaded = 1;
    size_t n = 0;
    uint8_t *d = plat_save_read(FILE_NAME, &n);
    uint32_t size = 0;
    if (d && n >= 8) memcpy(&size, d + 4, 4);
    if (d && n >= 8 && !memcmp(d, "LHR1", 4) && size == sizeof(Record)) {
        for (size_t at = 8; at + 17 + sizeof(Record) <= n; at += 17 + sizeof(Record))
            for (int k = 0; k < EXTRA_HEROES; k++)
                if (!strncmp((const char *)d + at, who[k].id, 16) && d[at + 16] == 1) {
                    memcpy(&rec[k], d + at + 17, sizeof(Record));
                    have[k] = 1;
                }
    } else if (d) {
        plat_log(PLAT_LOG_WARN, "extra heroes: %s is not of this version; they start anew", FILE_NAME);
    }
    plat_free(d);
}

void heroes_keep(void)
{
    if (!loaded) return;
    if (owner >= 0) {                       /* (the one in play: as he is now) */
        Record now;
        take(&now);
        if (!have[owner] || memcmp(&now, &rec[owner], sizeof now)) { rec[owner] = now; have[owner] = 1; changed = 1; }
    }
    if (!changed) return;
    static uint8_t t[8 + EXTRA_HEROES * (17 + sizeof(Record))];
    uint32_t size = sizeof(Record);
    memset(t, 0, sizeof t);
    memcpy(t, "LHR1", 4);
    memcpy(t + 4, &size, 4);
    for (int k = 0; k < EXTRA_HEROES; k++) {
        uint8_t *p = t + 8 + (size_t)k * (17 + sizeof(Record));
        strncpy((char *)p, who[k].id, 16);
        p[16] = have[k];
        memcpy(p + 17, &rec[k], sizeof(Record));
    }
    if (plat_save_write(FILE_NAME, t, sizeof t) == 0) changed = 0;
    else plat_log(PLAT_LOG_WARN, "extra heroes: %s NOT written", FILE_NAME);
}

static int slot(int k) { return k < 0 ? EXTRA_HEROES : k; }

void heroes_switch(int k)
{
    if (k < -1 || k >= EXTRA_HEROES) k = -1;
    load();
    if (k == owner) return;
    Record now;
    take(&now);
    if (owner >= 0 && (!have[owner] || memcmp(&now, &rec[owner], sizeof now))) changed = 1;
    rec[slot(owner)] = now;
    have[slot(owner)] = 1;
    if (have[slot(k)]) give(&rec[slot(k)]);
    else fresh();
    owner = k;
    plat_log(PLAT_LOG_INFO, "extra heroes: hero 4 is %s", k < 0 ? "Isildur" : who[k].title);
}

/* tests: as after a restart */
void heroes_forget(void)
{
    memset(rec, 0, sizeof rec);
    memset(have, 0, sizeof have);
    owner = -1;
    loaded = changed = 0;
}

/* a saved game holds Isildur's: his records into hero 4 while it is written, then the extra hero's again */
int heroes_save_begin(void)
{
    int was = owner;
    if (was >= 0) {
        take(&rec[was]);
        have[was] = 1;
        changed = 1;
        give(&rec[EXTRA_HEROES]);
        owner = -1;
    }
    return was;
}

void heroes_save_end(int was)
{
    if (was >= 0) {
        take(&rec[EXTRA_HEROES]);
        give(&rec[was]);
        owner = was;
    }
    heroes_keep();
}

/* a game is loaded or begun: hero 4 will be Isildur's of that game. The extra hero's records as they are now are kept */
void heroes_reset(void)
{
    if (owner < 0) return;
    take(&rec[owner]);
    have[owner] = 1;
    changed = 1;
    owner = -1;
    heroes_keep();
}
