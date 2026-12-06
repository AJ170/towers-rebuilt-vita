#include "trophies.h"

#include "platform.h"
#include "world/actor.h"
#include "world/gamedata.h"
#include "world/heroes.h"
#include "world/progression.h"

int trophies_off;
static unsigned char earned[TROPHY_COUNT];   /* kept in TROPHIES.CFG beside the saves ("1" or "0" for each, in order) */
#define STORY 12
static unsigned char imp_won[STORY];         /* the story's levels won on Impossible: the file's second line, the same way */
static int loaded;

static void load(void)
{
    loaded = 1;
    size_t n = 0;
    char *d = plat_save_read("TROPHIES.CFG", &n);
    size_t line2 = 0;
    for (size_t i = 0; d && i < n && i < TROPHY_COUNT && d[i] != 10; i++) earned[i] = d[i] == '1';   /* (a file of fewer trophies: its line ends sooner) */
    while (d && line2 < n && d[line2] != 10) line2++;
    for (size_t i = 0; d && line2 + 1 + i < n && i < STORY; i++) imp_won[i] = d[line2 + 1 + i] == '1';
    plat_free(d);
    for (int i = 0; i < TROPHY_COUNT; i++)          /* (again to the system: earned while it could not take them) */
        if (earned[i]) plat_trophy_unlock(i);
}

static void keep(void)
{
    char t[TROPHY_COUNT + 1 + STORY + 1];
    for (int i = 0; i < TROPHY_COUNT; i++) t[i] = earned[i] ? '1' : '0';
    t[TROPHY_COUNT] = 10;           /* (a newline) */
    for (int i = 0; i < STORY; i++) t[TROPHY_COUNT + 1 + i] = imp_won[i] ? '1' : '0';
    t[TROPHY_COUNT + 1 + STORY] = 10;
    plat_save_write("TROPHIES.CFG", t, sizeof t);
}

static void earn(int id)
{
    if (earned[id]) return;
    earned[id] = 1;
    keep();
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
    for (int i = 1; i < TROPHY_IMP_LEVEL; i++) all &= earned[i];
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
            if (m > 0 && !(h == 4 && heroes_extra() >= 0)) earn(TROPHY_HERO1 + h - 1);  /* (the prologue's hero 1 is Isildur; hero 4's records an extra hero's: not Isildur's wins) */
        }
    follow();
}

void trophies_level_won(int mission_file, int hero, int level_before, int level_now)
{
    if (trophies_off) return;
    if (!loaded) load();
    level(mission_file);
    if (gcfg_impossible() && !actor_player_invulnerable && mission_file >= 0 && mission_file < STORY) {
        int n = 0;
        if (!imp_won[mission_file]) { imp_won[mission_file] = 1; keep(); }
        for (int i = 0; i < STORY; i++) n += imp_won[i];
        plat_log(PLAT_LOG_INFO, "trophies: level %d won on Impossible (%d of %d)", mission_file, n, STORY);
        earn(TROPHY_IMP_LEVEL);
        if (n >= 5) earn(TROPHY_IMP_FIVE);
        if (n >= STORY) earn(TROPHY_IMP_ALL);
    }
    if (mission_file > 0 && hero >= 1 && hero <= 4 && heroes_playing() < 0) earn(TROPHY_HERO1 + hero - 1);
    if (mission_file > 0 && hero >= 1 && hero <= 3 && level_now > level_before) {   /* (a level-up in it, not a hero handed his levels) */
        if (level_now >= 4) earn(TROPHY_LEVEL5);
        if (level_now >= 9) earn(TROPHY_LEVEL10);
    }
    follow();
}
