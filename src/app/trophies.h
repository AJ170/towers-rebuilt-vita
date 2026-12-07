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
    /* the rest of TooTawersRecomp's ninety, in its order (tools/vita_trophies.py); none counts for the platinum. Not to be had
       yet, for want of what they ask: VS_SHIELD (a Find the Shield match), VS_SHIELDBREAK, TROLL_FOUR, VS_FOES25 / 150 */
    TROPHY_EXTRA_HERO,
    TROPHY_EXTRA_ALL,
    TROPHY_COOP_LEVEL,
    TROPHY_COOP_WALL,
    TROPHY_VS_ROUND,
    TROPHY_VS_MATCH,
    TROPHY_VS_FLAWLESS,
    TROPHY_VS_CLOSE,
    TROPHY_VS_SHIELD,
    TROPHY_VS_NAZGUL,
    TROPHY_VS_ORC,
    TROPHY_VS_EOMER,
    TROPHY_VS_SHIELDBREAK,
    TROPHY_VS_STREAK_P1,
    TROPHY_VS_STREAK_P2,
    TROPHY_VS_KICKS,
    TROPHY_VS_ARROWS,
    TROPHY_VS_PICKUPS,
    TROPHY_VS_PERFECT,
    TROPHY_VS_COMEBACK,
    TROPHY_VS_ROUNDS100,
    TROPHY_VS_ARENAS,
    TROPHY_VS_HEROES,
    TROPHY_TROLL_WIN1,
    TROPHY_TROLL_WIN3,
    TROPHY_TROLL_WIN10,
    TROPHY_TROLL_FLAWLESS,
    TROPHY_TROLL_SMASH,
    TROPHY_TROLL_DAMAGE,
    TROPHY_TROLL_FAST,
    TROPHY_TROLL_LOGS,
    TROPHY_VS_FOES25,
    TROPHY_VS_FOES150,
    TROPHY_VS_FOE_ARENAS,
    TROPHY_VS3_SARUMAN,
    TROPHY_VS3_ENT,
    TROPHY_VS3_URUKCAP,
    TROPHY_VS3_ELVENWARRIOR,
    TROPHY_VS3_LURTZ,
    TROPHY_VS3_SAURON,
    TROPHY_VS3_GANDALF,
    TROPHY_VS3_ELROND,
    TROPHY_VS3_BOROMIR,
    TROPHY_VS3_FRODO,
    TROPHY_VS3_URUK,
    TROPHY_VS_ENT_ROCKS,
    TROPHY_VS_MIRROR,
    TROPHY_FFA_WIN,
    TROPHY_FFA_WIN5,
    TROPHY_TDM_WIN,
    TROPHY_TDM_WIN5,
    TROPHY_FFA_P1,
    TROPHY_FFA_P2,
    TROPHY_FFA_P3,
    TROPHY_FFA_P4,
    TROPHY_TDM_ORANGE,
    TROPHY_TDM_RED,
    TROPHY_TDM_P1,
    TROPHY_TDM_P2,
    TROPHY_TDM_P3,
    TROPHY_TDM_P4,
    TROPHY_TROLL_FOUR,
    TROPHY_COOP3_LEVEL,
    TROPHY_COOP4_LEVEL,
    TROPHY_COOP4_FIVE,
    TROPHY_COOP4_SECRET,
    TROPHY_COUNT
};

/* what an earlier save shows (after a game is loaded, and when the menus change) */
void trophies_check(void);
/* a level won: its mission file (0 - 13), the hero (1 - 4), his level before it and now (the kept ones, shown + 1) */
void trophies_level_won(int mission_file, int hero, int level_before, int level_now);
/* off for the tests (game.txt's auto / level: they mark levels won) */
extern int trophies_off;
extern int trophies_versus_off;                 /* the same for a match's (trophies_off is set through a match: its level is no win) */
/* a match's events (versus.h's versus_event) */
void trophies_versus(int kind, int who, int a, int b, int c);
const char *trophies_figure(int player);        /* who a match's player is: the cast's name, or the hero's */

#endif
