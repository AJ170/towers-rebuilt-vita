/* A character that catches fire bit by bit (CActor's gradual burning).
 *
 * Replaces (Xbox; PS2 in brackets): CActor::beginGradualBurn 0x81e50 [0x11cec0], updateGradualBurn
 * 0x81eb0 [0x11cb60], endGradualBurn 0x82180 [0x11cab0]. Started by the script command
 * EnableGradualBurn (the Ringwraiths of Weathertop), kept up by ClGradualBurnService every frame,
 * ended by EndGradualBurn and by death.
 *
 * The animation set's bone list 11 names the bones (at most 8). The less health is left, the more of
 * them burn: (1.2 - health / most) x half their number, each a flame (particle 0x106) hanging on its
 * bone. A character whose death waits for its last-stand object and is down to its last health: all
 * of them, and the fourth one's flame becomes the big one (particle 0x15a).
 * Once a flame burns it stays until the end, also when health comes back. */
#include "actor.h"
#include "service.h"
#include "../anim/controller.h"
#include "../anim/figure.h"

#define BURN_LIST  11
#define BURN_FLAME 0x106
#define BURN_LAST  0x15a

void actor_begin_gradual_burn(Obj *o)
{
    if (o->burn_started) return;
    uint32_t n = 0;
    o->burn_bones = o->anim_ctl && o->anim_ctl->fig && o->anim_ctl->fig->set ?
                    anim_set_bone_index(o->anim_ctl->fig->set, BURN_LIST, &n) : NULL;
    o->burn_count = (uint8_t)n;
    if (!o->burn_bones) return;
    if (o->burn_count > 8) o->burn_count = 8;
    gradual_burn_create(o, o);
    o->burn_started = 1;
}

static int32_t flame(Obj *o, int particle, int i)
{
    return actor_hooks.flame_start ? actor_hooks.flame_start(o, particle, (int)o->burn_bones[i]) : 0;
}

/* flames on bones burn_lit .. burn_lit + n - 1 */
static void light(Obj *o, int n)
{
    for (int i = o->burn_lit; i < o->burn_lit + n; i++)
        if (i >= 0 && i < 8) o->flames[i] = flame(o, BURN_FLAME, i);
    o->burn_lit = (int8_t)(o->burn_lit + n);
}

void actor_update_gradual_burn(Obj *o)
{
    if (!o || !o->burn_started) return;
    double share = 1.0 - ((double)(float)o->health / (double)actor_get_max_health(o) - (double)0.200000003f);
    if (share < 0.0) share = 0.0;
    int n = (int)((double)o->burn_count * 0.5 * share) - o->burn_lit;
    if (n > 0) light(o, n);
    if (o->burn_all || !o->last_stand || o->health > 1) return;
    light(o, (int)o->burn_count - o->burn_lit);
    if (o->flames[3] && actor_hooks.flame_stop) actor_hooks.flame_stop(o, o->flames[3]);
    if (o->burn_count > 3) o->flames[3] = flame(o, BURN_LAST, 3);   /* (the Xbox reads the fourth bone unasked) */
    o->burn_all = 1;
}

void actor_end_gradual_burn(Obj *o)
{
    if (!o->burn_started) return;
    for (int i = 0; i < o->burn_lit && i < 8; i++)
        if (o->flames[i] && actor_hooks.flame_stop) actor_hooks.flame_stop(o, o->flames[i]);
    o->burn_started = 0;
}

void actor_electrify(Obj *o)                                                 /* 0x825c0 */
{
    uint32_t n = 0;
    const uint32_t *b = o->anim_ctl && o->anim_ctl->fig && o->anim_ctl->fig->set ? anim_set_bone_index(o->anim_ctl->fig->set, 7, &n) : NULL;
    for (uint32_t i = 0; b && i < n && i < 8; i++)
        if (actor_hooks.flame_start) actor_hooks.flame_start(o, 0x12a, (int)b[i]);
}
