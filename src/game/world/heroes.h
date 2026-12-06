/* The extra heroes: seven more of the game's characters to play, each a hero of his own.
 *
 * After the Extra Heroes mod of The128ReBits as it is in Gumpolas' TooTawersRecomp (heroes.c there; docs/third-party.md), and as
 * there: an extra hero plays as hero 4, in Isildur's place. Hero 4's records (the levels done and their scores, experience,
 * upgrade points, what was bought) are kept once for every extra hero and put into the game's when he is chosen; a new one
 * starts at level 1 with nothing bought. They are offered on the character select once the fourth hero is (the last level and the
 * secret one done).
 *
 * The saved games hold Isildur's records in hero 4's place whoever is in it, so a saved game is the same with or without the
 * extra heroes; theirs are in HEROES.SAV beside the saved games, one set for all of them.
 *
 * What he looks like and how he moves is the platform's (src/platform/guest_gl.h). */
#ifndef LOTR_HEROES_H
#define LOTR_HEROES_H

#define EXTRA_HEROES 7

const char *heroes_title(int k);        /* as the menus show him */
const char *heroes_cast(int k);         /* his model: the name of the cast's (src/platform/cast_gl.h) */
int  heroes_shot(int k);                /* what he shoots: 0 arrows from the hero's bow, 1 a bolt from his staff or his hand, 2 stones,
                                           3 arrows from a bow of his own */
int  heroes_open(void);                 /* offered on the character select */
int  heroes_extra(void);                /* whose records hero 4 holds: 0 - 6, -1 Isildur's */
int  heroes_playing(void);              /* the extra hero being played (the hero is the fourth and one is in his place), or -1 */
int  heroes_variant(void);              /* whose variant of a level the hero plays (1-4): his own, but Gimli's for Frodo */
void heroes_switch(int k);              /* hero 4 becomes extra hero k (-1: Isildur again) */
void heroes_keep(void);                 /* their records to HEROES.SAV, if any changed */

/* gamedata.c's: around writing hero 4 into a saved game (Isildur's go there), and before a game is loaded or begun */
int  heroes_save_begin(void);
void heroes_save_end(int was);
void heroes_reset(void);

extern int heroes_forced;               /* tests (game.txt "heroes"): offered from the start */

#endif
