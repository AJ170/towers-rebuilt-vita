/* Versus (the port's own; the rules follow TooTawersRecomp's Versus: github.com/Gumpolas/TooTawersRecomp, COOP.md): the first
 * hero against the second (player/second.h). */
#ifndef LOTR_VERSUS_H
#define LOTR_VERSUS_H

#include "second.h"

extern int versus_on;                           /* a Versus match: the heroes' blows land on each other */
void versus_bot(SecondPad *pad, float dt);      /* player 2 without a controller: walks up to the first hero and fights */

#endif
