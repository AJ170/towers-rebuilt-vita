/* Co-op (the port's own, after TooTawersRecomp's: github.com/Gumpolas/TooTawersRecomp, COOP.md): the second hero
 * (player/second.h) plays the story's levels beside the first. */
#ifndef LOTR_COOP_H
#define LOTR_COOP_H

#include "second.h"

extern int coop_on;                             /* the levels are played by two */
extern int coop_icons;                          /* P1 / P2 over the heroes */
extern int coop_zoom;                           /* the camera draws back as they part: 0 off, 1 normal, 2 wide */
/* player 2 without a controller: he keeps by the first hero and fights the enemies near them */
void coop_bot(SecondPad *pad, float dt);
/* each frame of play, before the heroes' updates: a fallen second hero stands again after a while, one left far behind is put
   beside the first */
void coop_frame(float dt);
void coop_level_reset(void);
int coop_down_of(int k);                        /* the same of the k-th other hero (1: the second) */
int coop_down(void);                            /* the second hero is down: the seconds until he stands, rounded up (0: he is up) */

#endif
