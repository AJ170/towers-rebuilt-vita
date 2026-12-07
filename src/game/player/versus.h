/* Versus (the port's own; the rules follow TooTawersRecomp's Versus: github.com/Gumpolas/TooTawersRecomp, COOP.md): the first
 * hero against the second (player/second.h). */
#ifndef LOTR_VERSUS_H
#define LOTR_VERSUS_H

#include "second.h"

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
int versus_hero(const Obj *o);                  /* one of the two */
/* for the screen: the words in the middle (NULL none), a player's rounds won, his health and its most */
const char *versus_banner(void);
int versus_wins(int player);
int versus_health(int player, int *most);
/* the match's numbers, for its results (NULL until its last words have been up a while): the winner, and each player's rounds
   won, damage dealt, blows landed, the hardest of them; the time fought. versus_results_done: a button was pressed on them */
typedef struct { int winner, rounds[2], damage[2], blows[2], hardest[2]; float time; } VersusResults;
const VersusResults *versus_results(void);
void versus_results_done(void);      /* player 2 without a controller: walks up to the first hero and fights */

#endif
