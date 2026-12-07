/* A second hero (the port's own; the way of it follows TooTawersRecomp's co-op: github.com/Gumpolas/TooTawersRecomp, COOP.md).
 *
 * The game has one player: ClPlayer's members are all static (player.h's `player`), and so are the player's values elsewhere
 * (player_state, world.player). The second hero is a twin of the first, built from the same record as the level loads, and given
 * what the level's script gives the first (his machines, his database record, his weapons - copies of the first's). Each frame
 * his part of the game runs with those statics exchanged for his own (second_enter / second_leave): ClPlayer::update for his pad,
 * his object's update, the messages sent to him. So the game's code for "the player" works for him as it is.
 *
 * Used by Versus and co-op. Off unless second_wanted is set before a level loads. */
#ifndef LOTR_SECOND_H
#define LOTR_SECOND_H

#include <stdint.h>

#include "world/object.h"

#define SECOND_MAX 3            /* heroes beside the first, at the most (four players) */
extern int second_wanted;       /* set before a level loads: how many heroes to build beside the first (0 - SECOND_MAX) */
extern Obj *second_hero;        /* the second hero; NULL: none in this level */
extern Obj *second_heroes[SECOND_MAX];   /* all of them (the second first), second_count built */
extern int second_count;
extern int second_asking;       /* while second_think runs: whose pad it fills (1: the second hero's, 2, 3) */
int second_slot(const Obj *o);  /* 0: not one of them; 1 - 3: which */
void second_enter_as(int k);    /* as second_enter, for hero k (1 - 3); second_leave ends it */
int second_enter_for(const Obj *o);      /* the same when o is one of them: which, or 0 (then no second_leave) */

/* the second player's pad for a frame: sticks (0 / 1 left x / y, 2 / 3 right) and the game's buttons held (bit = PBTN_*) */
typedef struct { float axis[4]; uint32_t held; } SecondPad;
extern void (*second_think)(SecondPad *pad, float dt);    /* fills it each frame (a controller, or the bot); NULL: nothing held */

void second_level_reset(void);                              /* a level's load begins */
/* the load made the first hero from this record (size bytes): the twin, or NULL */
Obj *second_build(const uint8_t *record, uint32_t size, Obj *first);
void second_after_init(void);                               /* the objects' init walk is done */
void second_update_player(float dt);                        /* after ClPlayer::update: the same for the second hero */
void second_enter(void);                                    /* the player's statics become the second hero's ... */
void second_leave(void);                                    /* ... and the first's again (they nest) */
int second_inside(void);                                    /* between the two */
Obj *second_first(void);                                    /* the first hero, inside or not */
/* a script asked for an object by name and got o: what it gets instead (the twin for the first hero while his set-up is
   repeated; the twin's copy of a weapon in a command on the twin) */
Obj *second_lookup(Obj *o);
void second_debug(char *out, int size);
int second_script_begin(Obj *o, Obj *sender);
void second_script_end(int token);

#endif
