/* Versus (the port's own; the rules follow TooTawersRecomp's Versus: github.com/Gumpolas/TooTawersRecomp, COOP.md): the first
 * hero against the second (player/second.h). */
#ifndef LOTR_VERSUS_H
#define LOTR_VERSUS_H

#include "second.h"

void versus_pad_rules(int k, SecondPad *pad);       /* the k-th other hero's pad for the frame, by the match's rules (a shot a second) */
void versus_targets(void);
/* what happens in a match, for whoever keeps count (the trophies): `who` a player (a side for the two wins) */
enum {
    VSE_BEGIN,          /* a match begins */
    VSE_ROUND,          /* a round won by side who: a his health left, b the damage he took in it, c its length (ms) */
    VSE_HIT,            /* who hurt another: a the damage, b 1 a shot, c 1 after his knock-back button */
    VSE_PICKUP,         /* who took a pickup */
    VSE_MATCH,          /* the match won by side who */
    VSE_FOE,            /* who slew one of the arena's enemies */
    VSE_SHIELDBREAK     /* who broke the shield orc's shield */
};
extern void (*versus_event)(int kind, int who, int a, int b, int c);
void versus_shot_landed(const Obj *by, const Obj *on);      /* projectile.c: a hero's shot struck another */              /* after the game's targeting pass: the heroes' targets among each other */
extern int versus_on;                           /* a Versus match: the heroes' blows land on each other */
/* the arena is the level without its story: 1 = this level record (an object's) is not made */
int versus_arena_leaves_out(const uint8_t *record, uint32_t size);
void versus_bot(SecondPad *pad, float dt);

/* The match: rounds to a number of wins (three). A round begins with a countdown, nobody moving, and ends when a hero's health
   is gone; he stays down until the next one, where both stand at their starts again with the same health. */
#define VERSUS_HEALTH 1500                      /* each hero's health in a round */
extern int versus_health_each;                   /* another health for the match (0: VERSUS_HEALTH; Troll Battle's 4000) */
int versus_health_most(void);
extern int versus_rounds;                       /* rounds to win the match (0: three) */
extern int versus_frozen;                       /* nobody moves, nobody is hurt (the countdown, a round's end) */
extern int versus_over;                         /* the match is over and its last words were shown: 1 + the winner */
void versus_level_reset(void);                  /* a level's load begins */
void versus_frame(float dt);                    /* each frame of play, before the heroes' updates */
int versus_spared(const Obj *o);                /* a hero while nobody is hurt */
int versus_hero(const Obj *o);                  /* one of the players */
/* the kind of match: two players; four in two teams (players 1 and 3 against 2 and 4); three or four, each for himself.
   How many play is how many heroes the level has (second_wanted before its load). A round ends when one side is left standing. */
enum { VERSUS_DUEL, VERSUS_TEAMS, VERSUS_ALL };
#define VERSUS_PLAYERS 4
extern int versus_kind;
/* the match's rules beside its kind: plain; a Troll Battle (no enemies in the arena); Find the Shield */
enum { VERSUS_PLAIN, VERSUS_TROLLS, VERSUS_SHIELD };
extern int versus_rules;
int versus_foes_on(void);                       /* the arena has a few of the level's enemies in it */
/* a blow of `amount` about to land on o (actor_apply_damage): what it does by the match's rules - an enemy's is a fixed one,
   Find the Shield's carrier deals a third more and nothing lands while nobody carries it, the shield orc's shield halves it
   until it breaks; 0: nothing */
int versus_blow(Obj *o, int amount);
extern uint32_t versus_orcs;                    /* the players who are the shield orc (a bit each; the set-up's) */
int versus_shield_gone(int player);             /* his shield is broken: not drawn for the rest of the round */
int versus_shield_lies(float at[3]);            /* Find the Shield: it lies there (1) */
int versus_carrier(void);                       /* who carries it (-1 nobody, or another kind of match) */
const char *versus_note(int num[3], int *count);        /* a second line under the banner (the shield's whereabouts ...); NULL none */
int versus_players(void);
int versus_team(int player);
int versus_teams(void);
int versus_mates(const Obj *from, const Obj *to);      /* a blow from one to the other does not land: team-mates */
const char *versus_side_name(int side);         /* "PLAYER 2", "RED TEAM" */
/* for the screen: the words in the middle (NULL none), a player's rounds won, his health and its most */
const char *versus_banner(int num[3], int *count);      /* a language pack's line and its numbers */
const char *versus_won_line(int num[3], int *count);
int versus_wins(int player);
int versus_health(int player, int *most);
/* the match's numbers, for its results (NULL until its last words have been up a while): the winner, and each player's rounds
   won, damage dealt, blows landed, the hardest of them; the time fought. versus_results_done: a button was pressed on them */
typedef struct { int winner, players, teams, rounds[VERSUS_PLAYERS], damage[VERSUS_PLAYERS], blows[VERSUS_PLAYERS], hardest[VERSUS_PLAYERS]; float time; } VersusResults;   /* (winner: a player, or with teams 0 / 1; rounds: his side's) */
const VersusResults *versus_results(void);
void versus_results_done(void);      /* player 2 without a controller: walks up to the first hero and fights */

#endif
