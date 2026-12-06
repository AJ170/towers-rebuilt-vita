/* A guest's own moves: which of his animations stands in for which of the hero's, and where in it he is. Only what is drawn: the hero's
 * own animation goes on underneath and decides when a blow lands, so his blow is laid over the hero's in time (both animations say from
 * when to when the weapon strikes). What he has no move of his own for he does as the hero does (guest_gl.c). */
#ifndef LOTR_GUEST_MOVES_H
#define LOTR_GUEST_MOVES_H

#include "xbox_chars.h"

#define GUEST_SLOTS 256
enum { MOVE_HERO, MOVE_GAIT, MOVE_STAND, MOVE_ONCE };
typedef struct {
    uint8_t kind, slot;             /* his animation */
    float g0, rate;                 /* once: there at the hero's h0 and so fast until h1, then at his own pace */
    float h0, h1;
    float gait;                     /* a step: of his animation's length to the hero's, by how far each goes */
} GuestMove;

/* blows: "light|heavy|death", each a list of his slots (".1": the second blow in it); NULL: as the hero */
void guest_moves_plan(GuestMove plan[GUEST_SLOTS], const XbAnimSet *hero, const uint8_t *hero_set, const XbAnimSet *his, const uint8_t *his_set,
                      const char *blows, float shrunk);
/* ticks of his animation for the hero's tick (once) */
float guest_move_tick(const GuestMove *m, const XbAnimSet *his, float hero_tick);

#endif
