/* The extra heroes' records (src/game/world/heroes.c).
 *
 *   heroes_check <empty folder>
 *
 * Hero 4 is given records (Isildur's), then two extra heroes are chosen in turn and given theirs: each must start new and find
 * his own again; a saved game written while an extra hero is in must hold Isildur's; loading a game puts Isildur back and loses
 * nothing of the extra hero's; after a restart (the module's memory cleared) HEROES.SAV gives every one his again. Prints one
 * line per check and "N failed" at the end; exit 1 if any failed.
 */
#include "platform.h"
#include "world/gamedata.h"
#include "world/gamedb.h"
#include "world/heroes.h"

#include <stdio.h>
#include <string.h>

static int failed, checks;
static void check(int ok, const char *what)
{
    checks++;
    if (!ok) failed++;
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
}

/* hero 4's records made up from a number */
static void play(int n)
{
    for (int m = 0; m < 15; m++) {
        game_config.mission_complete[3][m] = (uint8_t)((n + m) % 3 == 0);
        game_config.mission[3][m].grade = (n + m) % 4;
        game_config.mission[3][m].points = n * 1000 + m;
    }
    game_config.num_projectiles[3] = n * 7;
    for (int a = 0; a < ABILITY_COUNT; a++) {
        if ((a * 5 + n) % 3 == 0) abil_give(&game_config.abilities[3], a);
        else abil_remove(&game_config.abilities[3], a);
    }
    PlayerStats *s = &game_config.stats[3];
    s->experience = n * 1111;
    s->skill_points = n * 13;
    s->pre_mission_level = n % 10;
    s->f70 = n * 2222;
}

static int is(int n)
{
    for (int m = 0; m < 15; m++)
        if (game_config.mission_complete[3][m] != (uint8_t)((n + m) % 3 == 0) || game_config.mission[3][m].grade != (n + m) % 4 ||
            game_config.mission[3][m].points != n * 1000 + m) return 0;
    if (game_config.num_projectiles[3] != n * 7) return 0;
    for (int a = 0; a < ABILITY_COUNT; a++) if (abil_has(&game_config.abilities[3], a) != ((a * 5 + n) % 3 == 0)) return 0;
    const PlayerStats *s = &game_config.stats[3];
    return s->experience == n * 1111 && s->skill_points == n * 13 && s->pre_mission_level == n % 10 && s->f70 == n * 2222;
}

static int is_new(void)
{
    for (int m = 0; m < 15; m++) if (game_config.mission_complete[3][m] || game_config.mission[3][m].points) return 0;
    for (int a = 0; a < ABILITY_COUNT; a++) if (abil_has(&game_config.abilities[3], a) != abil_has(&game_config.abilities[1], a)) return 0;   /* (as Legolas at the start; Aragorn has all in the prologue) */
    return game_config.stats[3].experience == 0 && game_config.stats[3].pre_mission_level == 0;
}

void heroes_forget(void);

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: heroes_check <empty folder>\n"); return 2; }
    plat_set_save_root(argv[1]);
    gcfg_construct();
    gcfg_init_curr_game_data();
    static GameConfig others;
    play(4);                                    /* Isildur */
    others = game_config;
    check(heroes_extra() == -1, "at the start hero 4 is Isildur");

    heroes_switch(0);
    check(heroes_extra() == 0 && is_new(), "Boromir chosen: a new hero, level 1, nothing done or bought");
    play(10);
    heroes_switch(1);
    check(is_new(), "Gandalf chosen: a new hero too");
    play(11);
    heroes_switch(0);
    check(is(10), "Boromir again: his records");
    heroes_switch(-1);
    check(is(4), "Isildur again: his records");
    heroes_switch(1);
    check(is(11), "Gandalf again: his records");
    check(!memcmp(game_config.mission_complete, others.mission_complete, 45) && !memcmp(game_config.stats, others.stats, 3 * sizeof(PlayerStats)),
          "the three heroes' records untouched all the while");

    /* a saved game while Gandalf is in: Isildur's go into it */
    gcfg_save_slot(2);
    check(heroes_extra() == 1 && is(11), "after saving Gandalf is still in, with his records");
    check(savegame_slot(2)[0x49 + 0 + 4 * 15] == (uint8_t)((4 + 0) % 3 == 0) && savegame_slot(2)[0x49 + 2 + 4 * 15] == (uint8_t)((4 + 2) % 3 == 0),
          "the saved game's hero 4 has Isildur's levels");
    play(12);                                   /* Gandalf plays on, unsaved */
    gcfg_load_slot(2);
    check(heroes_extra() == -1 && is(4), "the game loaded: hero 4 is Isildur with his records");
    heroes_switch(1);
    check(is(12), "Gandalf chosen after the load: as he was left");

    /* a restart */
    gcfg_save_slot(2);
    heroes_forget();
    gcfg_init_curr_game_data();
    gcfg_load_slot(2);
    check(heroes_extra() == -1 && is(4), "after a restart and a load: Isildur");
    heroes_switch(0);
    check(is(10), "after a restart: Boromir's records from HEROES.SAV");
    heroes_switch(1);
    check(is(12), "after a restart: Gandalf's");
    heroes_switch(2);
    check(is_new(), "Frodo, never played: new");
    heroes_switch(-1);
    check(is(4), "and Isildur's own again");

    /* a file of another version: left alone, everybody new */
    plat_save_write("HEROES.SAV", "LHR0 something else", 19);
    heroes_forget();
    heroes_switch(0);
    check(is_new(), "a file of another version: Boromir starts new");

    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
