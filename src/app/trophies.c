#include "trophies.h"

#include "platform.h"
#include "world/gamedata.h"
#include "world/progression.h"

int trophies_off;
static unsigned char earned[TROPHY_COUNT];   /* kept in TROPHIES.CFG beside the saves ("1" or "0" for each, in order) */
static int loaded;

static void load(void)
{
    loaded = 1;
    size_t n = 0;
    char *d = plat_save_read("TROPHIES.CFG", &n);
    for (size_t i = 0; d && i < n && i < TROPHY_COUNT; i++) earned[i] = d[i] == '1';
    plat_free(d);
    for (int i = 0; i < TROPHY_COUNT; i++)          /* (again to the system: earned while it could not take them) */
        if (earned[i]) plat_trophy_unlock(i);
}

static void earn(int id)
{
    if (earned[id]) return;
    earned[id] = 1;
    char t[TROPHY_COUNT + 1];
    for (int i = 0; i < TROPHY_COUNT; i++) t[i] = earned[i] ? '1' : '0';
    t[TROPHY_COUNT] = 10;           /* (a newline) */
    plat_save_write("TROPHIES.CFG", t, sizeof t);
    plat_trophy_unlock(id);
}

/* the ones that follow from others */
static void follow(void)
{
    int story = 1;
    for (int m = 0; m <= 11; m++) story &= earned[TROPHY_LEVEL0 + m];
    if (story) earn(TROPHY_STORY);
    if (earned[TROPHY_HERO1] && earned[TROPHY_HERO1 + 1] && earned[TROPHY_HERO1 + 2]) earn(TROPHY_HUNTERS);
    int all = 1;
    for (int i = 1; i < TROPHY_COUNT; i++) all &= earned[i];
    if (all) earn(TROPHY_PLATINUM);
}

static void level(int m)
{
    if (m >= 0 && m <= 11) earn(TROPHY_LEVEL0 + m);
    else if (m == 12 || m == 13) earn(TROPHY_ORTHANC);
}

void trophies_check(void)
{
    if (trophies_off) return;
    if (!loaded) load();
    for (int m = 0; m <= 13; m++)
        for (int h = 1; h <= 4; h++) {
            if (gcfg_mission_complete((uint8_t)m, h) != 1 || gcfg_mission_grade((uint8_t)m, h) >= 3) continue;
            level(m);
            if (m > 0) earn(TROPHY_HERO1 + h - 1);  /* (the prologue's hero 1 is Isildur) */
        }
    follow();
}

void trophies_level_won(int mission_file, int hero, int level_before, int level_now)
{
    if (trophies_off) return;
    if (!loaded) load();
    level(mission_file);
    if (mission_file > 0 && hero >= 1 && hero <= 4) earn(TROPHY_HERO1 + hero - 1);
    if (mission_file > 0 && hero >= 1 && hero <= 3 && level_now > level_before) {   /* (a level-up in it, not a hero handed his levels) */
        if (level_now >= 4) earn(TROPHY_LEVEL5);
        if (level_now >= 9) earn(TROPHY_LEVEL10);
    }
    follow();
}
