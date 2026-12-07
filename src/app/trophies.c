#include "trophies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "player/coop.h"
#include "player/second.h"
#include "player/versus.h"
#include "world/actor.h"
#include "world/gamedata.h"
#include "world/heroes.h"
#include "world/progression.h"

int trophies_off, trophies_versus_off;
static unsigned char earned[TROPHY_COUNT];   /* kept in TROPHIES.CFG beside the saves ("1" or "0" for each, in order) */
#define STORY 12
static unsigned char imp_won[STORY];         /* the story's levels won on Impossible: the file's second line, the same way */
/* the running counts and the sets behind some of them (the file's further lines: "c <key> <n>", "s <key> <item>") */
static struct { char k[12]; long v; } cnt[24];
static struct { char k[10], it[28]; } set[96];
static int ncnt, nset;
static int loaded;

static void load(void)
{
    loaded = 1;
    size_t n = 0;
    char *d = plat_save_read("TROPHIES.CFG", &n);
    size_t at = 0;
    for (size_t i = 0; d && i < n && i < TROPHY_COUNT && d[i] != 10; i++) earned[i] = d[i] == '1';   /* (a file of fewer trophies: its line ends sooner) */
    while (d && at < n && d[at] != 10) at++;
    at++;
    for (size_t i = 0; d && at + i < n && i < STORY && d[at + i] != 10; i++) imp_won[i] = d[at + i] == '1';
    while (d && at < n) {                       /* the lines after the second */
        while (at < n && d[at] != 10) at++;
        at++;
        if (at + 2 >= n) break;
        char line[64];
        size_t len = 0;
        while (at + len < n && d[at + len] != 10 && d[at + len] != 13 && len < sizeof line - 1) { line[len] = d[at + len]; len++; }
        line[len] = 0;
        char *key = line + 2, *rest = strchr(key, ' ');
        if (line[1] != ' ' || !rest) continue;
        *rest++ = 0;
        if (line[0] == 'c' && ncnt < (int)(sizeof cnt / sizeof *cnt)) { snprintf(cnt[ncnt].k, sizeof cnt[0].k, "%.11s", key); cnt[ncnt++].v = atol(rest); }
        if (line[0] == 's' && nset < (int)(sizeof set / sizeof *set)) { snprintf(set[nset].k, sizeof set[0].k, "%.9s", key); snprintf(set[nset++].it, sizeof set[0].it, "%.27s", rest); }
    }
    plat_free(d);
    for (int i = 0; i < TROPHY_COUNT; i++)          /* (again to the system: earned while it could not take them) */
        if (earned[i]) plat_trophy_unlock(i);
}

static void keep(void)
{
    static char t[TROPHY_COUNT + STORY + 2 + 24 * 28 + 96 * 44];
    int n = 0;
    for (int i = 0; i < TROPHY_COUNT; i++) t[n++] = earned[i] ? '1' : '0';
    t[n++] = 10;                    /* (a newline) */
    for (int i = 0; i < STORY; i++) t[n++] = imp_won[i] ? '1' : '0';
    t[n++] = 10;
    for (int i = 0; i < ncnt; i++) n += snprintf(t + n, sizeof t - (size_t)n, "c %s %ld\n", cnt[i].k, cnt[i].v);
    for (int i = 0; i < nset; i++) n += snprintf(t + n, sizeof t - (size_t)n, "s %s %s\n", set[i].k, set[i].it);
    plat_save_write("TROPHIES.CFG", t, (size_t)n);
}

static void earn(int id)
{
    if (earned[id]) return;
    earned[id] = 1;
    keep();
    plat_trophy_unlock(id);
}

/* a count grown by n: what it is now */
static long count_add(const char *key, long n)
{
    int i = 0;
    while (i < ncnt && strcmp(cnt[i].k, key)) i++;
    if (i == ncnt) {
        if (ncnt >= (int)(sizeof cnt / sizeof *cnt)) return 0;
        snprintf(cnt[ncnt++].k, sizeof cnt[0].k, "%s", key);
    }
    cnt[i].v += n;
    keep();
    return cnt[i].v;
}

/* an item put into a set: how many it holds now */
static int set_add(const char *key, const char *item)
{
    int have = 0, in = 0;
    for (int i = 0; i < nset; i++) if (!strcmp(set[i].k, key)) { have++; in |= !strncmp(set[i].it, item, sizeof set[0].it - 1); }
    if (in || nset >= (int)(sizeof set / sizeof *set)) return have;
    snprintf(set[nset].k, sizeof set[0].k, "%s", key);
    snprintf(set[nset++].it, sizeof set[0].it, "%s", item);
    keep();
    return have + 1;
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
    if (heroes_open() && !heroes_forced) earn(TROPHY_EXTRA_ALL);       /* (here they are all offered at once) */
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
    if (heroes_playing() >= 0) earn(TROPHY_EXTRA_HERO);
    if (mission_file > 0 && hero >= 1 && hero <= 3 && level_now > level_before) {   /* (a level-up in it, not a hero handed his levels) */
        if (level_now >= 4) earn(TROPHY_LEVEL5);
        if (level_now >= 9) earn(TROPHY_LEVEL10);
    }
    if (coop_on && second_count >= 1 && mission_file >= 0 && mission_file <= 13) {      /* co-op, by how many played */
        const int players = 1 + second_count;
        char m[8];
        snprintf(m, sizeof m, "%d", mission_file);
        earn(TROPHY_COOP_LEVEL);
        if (mission_file == 9) earn(TROPHY_COOP_WALL);
        if (players >= 3) { earn(TROPHY_COOP3_LEVEL); if (set_add("coop34", m) >= 5) earn(TROPHY_COOP4_FIVE); }
        if (players >= 4) { earn(TROPHY_COOP4_LEVEL); if (mission_file >= 12) earn(TROPHY_COOP4_SECRET); }
    }
    follow();
}

/* ---- a match's: counted as TooTawersRecomp's achievements are (achieve.c there) ---- */

extern const char *guest_forced[4];     /* (guest_gl.h: who each player is drawn as) */

/* who a player is: the cast's name, or the hero's */
static const char *figure(int p);
const char *trophies_figure(int p) { return figure(p); }
static const char *figure(int p)
{
    static const char *const base[4] = { "Aragorn", "Legolas", "Gimli", "Isildur" };
    const char *g = p >= 0 && p < 4 ? guest_forced[p] : NULL;
    if (g && g[0]) return g;
    if (!g && p >= 2) return figure(p - 2);             /* (the third as the first, the fourth as the second) */
    if (!g && p == 1 && guest_forced[0] && guest_forced[0][0]) return guest_forced[0];
    const int h = gcfg_hero();
    return base[h >= 1 && h <= 4 ? h - 1 : 0];
}

/* the eleven with a trophy for three matches won, and the three with one for a match */
static const char *const three[11] = { "Saruman", "Treebeard", "Uruk-hai captain", "Elf of the Last Alliance", "Lurtz", "Sauron", "Gandalf",
                                       "Elrond", "Boromir", "Frodo", "Uruk-hai berserker" };

void trophies_versus(int kind, int who, int a, int b, int c)
{
    static int streak[2], behind[2];        /* a duel's: rounds won in a row, the most each has trailed by */
    if (trophies_versus_off || who < 0 || who > 3) return;
    if (!loaded) load();
    const int duel = versus_kind == VERSUS_DUEL;
    const int troll = guest_forced[0] && !strcmp(guest_forced[0], "Cave troll");
    const char *me = figure(who);
    switch (kind) {
    case VSE_BEGIN:
        streak[0] = streak[1] = behind[0] = behind[1] = 0;
        break;
    case VSE_ROUND: {
        const int most = versus_health_most();
        earn(TROPHY_VS_ROUND);
        if (b <= 0) earn(TROPHY_VS_FLAWLESS);
        if (most > 0 && a > 0 && a * 10 < most) earn(TROPHY_VS_CLOSE);
        if (count_add("rounds", 1) >= 100) earn(TROPHY_VS_ROUNDS100);
        if (troll && c > 0 && c < 20000) earn(TROPHY_TROLL_FAST);
        if (duel && who < 2) {
            streak[who]++; streak[who ^ 1] = 0;
            if (streak[who] >= 5) earn(who ? TROPHY_VS_STREAK_P2 : TROPHY_VS_STREAK_P1);
            const int s0 = versus_wins(0), s1 = versus_wins(1);
            if (s1 - s0 > behind[0]) behind[0] = s1 - s0;
            if (s0 - s1 > behind[1]) behind[1] = s0 - s1;
        }
        break;
    }
    case VSE_HIT:
        if (troll) {
            if (a >= 400) earn(TROPHY_TROLL_SMASH);
            if (count_add("trolldmg", a) >= 25000) earn(TROPHY_TROLL_DAMAGE);
            if (b && count_add("trolllogs", 1) >= 25) earn(TROPHY_TROLL_LOGS);
            break;
        }
        if (b && !strcmp(me, "Treebeard")) { if (count_add("entrocks", 1) >= 20) earn(TROPHY_VS_ENT_ROCKS); }
        else if (b && count_add("arrows", 1) >= 40) earn(TROPHY_VS_ARROWS);
        if (c && count_add("kicks", 1) >= 50) earn(TROPHY_VS_KICKS);
        break;
    case VSE_PICKUP:
        if (count_add("pickups", 1) >= 30) earn(TROPHY_VS_PICKUPS);
        break;
    case VSE_FOE: {
        const long n = count_add("foes", 1);
        if (n >= 25) earn(TROPHY_VS_FOES25);
        if (n >= 150) earn(TROPHY_VS_FOES150);
        break;
    }
    case VSE_SHIELDBREAK:
        earn(TROPHY_VS_SHIELDBREAK);
        break;
    case VSE_MATCH: {
        char key[12], arena[16];
        const int mf = gcfg_mission_file, goal        /* (in a match: the arena as it was set) */ = versus_rounds > 0 ? versus_rounds : 3;
        snprintf(arena, sizeof arena, "%d", mf);
        plat_log(PLAT_LOG_INFO, "trophies: a match won by side %d (%s), arena %d, %s", who + 1, me, mf, troll ? "Troll Battle" : versus_rules == VERSUS_SHIELD ? "Find the Shield" : duel ? "Deathmatch" : versus_kind == VERSUS_TEAMS ? "teams" : "Free-for-all");
        if (versus_kind == VERSUS_ALL && troll) {       /* (a Troll Battle of four: its own, none of the Free-for-all's) */
            if (versus_players() >= 4) earn(TROPHY_TROLL_FOUR);
            break;
        }
        if (versus_kind == VERSUS_ALL) {
            earn(TROPHY_FFA_WIN);
            if (count_add("ffawins", 1) >= 5) earn(TROPHY_FFA_WIN5);
            earn(TROPHY_FFA_P1 + who);
            break;
        }
        if (versus_kind == VERSUS_TEAMS) {
            earn(TROPHY_TDM_WIN);
            if (count_add("tdmwins", 1) >= 5) earn(TROPHY_TDM_WIN5);
            earn(who ? TROPHY_TDM_RED : TROPHY_TDM_ORANGE);
            earn(TROPHY_TDM_P1 + (who & 1));            /* (both of the team: players 1 and 3, or 2 and 4) */
            earn(TROPHY_TDM_P3 + (who & 1));
            break;
        }
        const int lost = versus_wins(who ^ 1);
        if (troll) {
            const long n = count_add("trollwins", 1);
            earn(TROPHY_TROLL_WIN1);
            if (n >= 3) earn(TROPHY_TROLL_WIN3);
            if (n >= 10) earn(TROPHY_TROLL_WIN10);
            if (lost == 0) earn(TROPHY_TROLL_FLAWLESS);
            break;
        }
        earn(versus_rules == VERSUS_SHIELD ? TROPHY_VS_SHIELD : TROPHY_VS_MATCH);
        if (!strcmp(me, "Ringwraith")) earn(TROPHY_VS_NAZGUL);
        if (!strcmp(me, "Orc with shield")) earn(TROPHY_VS_ORC);
        if (!strcmp(me, "Captain of Rohan")) earn(TROPHY_VS_EOMER);
        if (lost == 0) earn(TROPHY_VS_PERFECT);
        if (who < 2 && behind[who] >= 3) earn(TROPHY_VS_COMEBACK);
        if (set_add("arena", arena) >= 8) earn(TROPHY_VS_ARENAS);
        if (set_add("hero", me) >= 10) earn(TROPHY_VS_HEROES);
        for (int i = 0; i < 11; i++) {                  /* (either Gandalf is Gandalf) */
            if (strncmp(me, three[i], strlen(three[i]))) continue;
            snprintf(key, sizeof key, "won%d", i);
            if (count_add(key, 1) >= 3) earn(TROPHY_VS3_SARUMAN + i);
        }
        if (!strcmp(me, figure(who ^ 1)) && goal >= 5) earn(TROPHY_VS_MIRROR);
        if ((mf == 4 || mf == 5 || mf == 6 || mf == 10 || mf == 11) && set_add("foearena", arena) >= 5) earn(TROPHY_VS_FOE_ARENAS);
        break;
    }
    }
    (void)c;
}
