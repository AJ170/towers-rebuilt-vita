/* The port's trophies (the Vita's own, through the NoTrpDrm plugin; the PC logs them). Their names, pictures and grades are in
 * tools/vita_trophies.py (TROPHY.TRP), in this order; what earns each is here.
 *
 * Mostly as it happens (a level won, by whom, a level-up in it). The game's progress cannot say all of it afterwards: a
 * mission's "complete" byte (gcfg_mission_complete, by mission file) is 1 for a level won and as well for the ones the game
 * opens to the other heroes (0xd23c0, after Weathertop); its grade starts at 3 and only a win lowers it. So from a save made
 * before, a level counts when a hero has it complete with a grade below 3 (a win at the lowest grade is not seen). */
#ifndef LOTR_TROPHIES_H
#define LOTR_TROPHIES_H

enum {
    TROPHY_PLATINUM,
    TROPHY_LEVEL0,                      /* + the mission file: the prologue 0, Weathertop 1 ... the Hornburg 11 */
    TROPHY_STORY = TROPHY_LEVEL0 + 12,
    TROPHY_ORTHANC,                     /* the secret mission (mission files 12, 13) */
    TROPHY_HERO1,                       /* + hero - 1: Aragorn, Legolas, Gimli, Isildur (after the prologue) */
    TROPHY_HUNTERS = TROPHY_HERO1 + 4,
    TROPHY_LEVEL5,
    TROPHY_LEVEL10,
    TROPHY_IMP_LEVEL,                   /* a level won on Impossible; five of the story's; all twelve (none of the three counts for the platinum) */
    TROPHY_IMP_FIVE,
    TROPHY_IMP_ALL,
    TROPHY_COUNT
};

/* what an earlier save shows (after a game is loaded, and when the menus change) */
void trophies_check(void);
/* a level won: its mission file (0 - 13), the hero (1 - 4), his level before it and now (the kept ones, shown + 1) */
void trophies_level_won(int mission_file, int hero, int level_before, int level_now);
/* off for the tests (game.txt's auto / level: they mark levels won) */
extern int trophies_off;

#endif
