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

extern int second_wanted;       /* set before a level loads: build the second hero */
extern Obj *second_hero;        /* NULL: none in this level */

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
