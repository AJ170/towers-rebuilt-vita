/* Linked attacks: two characters in one pair of animations (linked.c) */
#ifndef LOTR_LINKED_H
#define LOTR_LINKED_H

#include "gamedb.h"
#include "object.h"

struct AnimController;

const LinkedAnimRecord *linked_record(int my, int victim, int attacker, int type);   /* 0x6d150 */
/* 0x26d20: a pair can start; sets where both have to stand and what they play */
int linked_can_start(Obj *o, Obj *t);
void linked_play(struct AnimController *c, int second);     /* 0x27600: anim states 1001 / 1002 */
int linked_start(Obj *a, Obj *t);                           /* 0x81330: the pair starts (1) or cannot (0) */

#endif
