/* Co-op: see coop.h. */
#include "coop.h"

#include <math.h>
#include <string.h>

#include "platform.h"
#include "player.h"
#include "versus.h"
#include "bard/bard.h"
#include "world/actor.h"
#include "world/brain.h"
#include "world/target.h"
#include "world/service.h"

int coop_on, coop_zoom = 1, coop_icons = 1;

#define UP_AFTER 8.0f                           /* a fallen hero stands again after this long ... */
#define FAR 55.0f                               /* ... and one this far from the first is put beside him */
static struct { float down, swing_in, guard, t, lost; uint8_t flags; int flags_kept; } cos_[SECOND_MAX];   /* (each other hero's) */

void coop_level_reset(void) { memset(cos_, 0, sizeof cos_); }
int coop_down_of(int k)
{
    const Obj *o = k >= 1 && k <= second_count ? second_heroes[k - 1] : NULL;
    return o && o->health < 1 ? (int)ceilf(UP_AFTER - cos_[k - 1].down) : 0;
}
int coop_down(void) { return coop_down_of(1); }

typedef struct { const Obj *me; Obj *best; float d2; } Near;
static void nearer(Obj *o, void *ctx)
{
    Near *n = ctx;
    if (o == n->me || o == second_first() || second_slot(o) || !(o->flags114 & OBJ_IS_ACTOR) || o->health < 1 || o->script_controlled) return;
    if (actor_is_ally(n->me, o)) return;
    float dx = o->pos.x - n->me->pos.x, dy = o->pos.y - n->me->pos.y, dz = o->pos.z - n->me->pos.z;
    if (fabsf(dz) > 6.0f) return;
    float d2 = dx * dx + dy * dy;
    if (d2 < n->d2) { n->d2 = d2; n->best = o; }
}

/* the bot of the hero whose pad is asked (second_asking): he keeps by the first hero - each a little further out than the
   one before, so they do not stand in each other - and fights the enemies near */
void coop_bot(SecondPad *pad, float dt)
{
    const int k = second_asking >= 1 && second_asking <= second_count ? second_asking : 1;
    Obj *me = second_heroes[k - 1], *him = world.player;
    if (!me || !him || me == him || me->health < 1 || him->script_controlled || !bard_player_can_trigger()) return;
    __typeof__(cos_[0]) *co = &cos_[k - 1];
    co->t += dt;
    float hx = him->pos.x - me->pos.x, hy = him->pos.y - me->pos.y, hd = sqrtf(hx * hx + hy * hy);
    Near n = { me, NULL, 22.0f * 22.0f };
    if (hd < 28.0f) world_foreach(1u << OBJT_ACTOR2 | 1u << OBJT_ACTOR3 | 1u << OBJT_ACTOR4, nearer, &n);
    float dx = hx, dy = hy, dist = hd, stop = 7.0f + 2.5f * (float)(k - 1), slow = stop + 4.0f;
    if (n.best) { dx = n.best->pos.x - me->pos.x; dy = n.best->pos.y - me->pos.y; dist = sqrtf(n.d2); stop = 3.5f; slow = 7.0f; }
    /* the stick: the way there, taken off the camera's heading (ClPlayer adds it back) */
    float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    float local = (float)player_heading_x87(-(double)dx, (double)dy) - cam;
    float push = dist > slow ? 1.0f : dist > stop ? 0.6f : 0.0f;
    pad->axis[0] = -sinf(local) * push;
    pad->axis[1] = cosf(local) * push;
    if (!n.best || dist > 5.0f) { co->swing_in = 0.2f; return; }
    if (co->guard > 0.0f) { co->guard -= dt; pad->held |= 1u << PBTN_BLOCK; return; }
    co->swing_in -= dt;
    if (co->swing_in <= 0.0f) {
        int q = (int)(co->t * 7.0f) + k;
        pad->held |= 1u << (q % 4 == 3 ? PBTN_FIERCE : PBTN_SPEED);
        if (co->swing_in < -0.05f) {                    /* (held three frames: a press) */
            co->swing_in = 0.4f + 0.1f * (float)(q % 3);
            if (q % 6 == 0) co->guard = 0.6f;
        }
    }
}

void coop_frame(float dt)
{
    Obj *a = second_first();
    if (!coop_on || versus_on || !a || !second_count) return;
    for (int k = 1; k <= second_count; k++) {
        Obj *b = second_heroes[k - 1];
        __typeof__(cos_[0]) *co = &cos_[k - 1];
        if (!b || a == b) continue;
        if (!co->flags_kept && b->health > 0) { co->flags = b->flags100; co->flags_kept = 1; }
        float dx = a->pos.x - b->pos.x, dy = a->pos.y - b->pos.y, dz = a->pos.z - b->pos.z;
        int far = dx * dx + dy * dy > FAR * FAR || fabsf(dz) > 25.0f;
        co->lost = far ? co->lost + dt : 0.0f;
        int up = 0;
        if (b->health < 1) {
            co->down += dt;
            if (co->down >= UP_AFTER && a->health > 0) up = 1;
        } else co->down = 0.0f;
        if (!up && !(co->lost > 1.5f && b->health > 0)) continue;
        if (a->script_controlled || !bard_player_can_trigger()) continue;
        second_enter_as(k);
        if (up) {
            actor_ressurect(b);
            if (b->brain) brain_pause(b->brain);                /* (a hero: his pad, not his brain) */
            b->flags100 |= co->flags & 0x28;
            b->health = actor_get_max_health(b) / 2;
            co->down = 0.0f;
            plat_log(PLAT_LOG_INFO, "co-op: player %d stands again, health %d", k + 1, (int)b->health);
        } else plat_log(PLAT_LOG_INFO, "co-op: player %d was left behind (%.0f away): beside the first", k + 1, (double)sqrtf(dx * dx + dy * dy));
        obj_set_position(b, a->pos.x + 2.5f * (float)k, a->pos.y, a->pos.z + 0.3f);
        co->lost = 0.0f;
        second_leave();
    }
}
