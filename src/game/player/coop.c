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

#define UP_AFTER 8.0f                           /* a fallen second hero stands again after this long ... */
#define FAR 55.0f                               /* ... and one this far from the first is put beside him */
static struct { float down, swing_in, guard, t, lost; uint8_t flags; int flags_kept; } co;

void coop_level_reset(void) { memset(&co, 0, sizeof co); }
int coop_down(void) { return second_hero && second_hero->health < 1 ? (int)ceilf(UP_AFTER - co.down) : 0; }

typedef struct { const Obj *me; Obj *best; float d2; } Near;
static void nearer(Obj *o, void *ctx)
{
    Near *n = ctx;
    if (o == n->me || o == second_first() || o == second_hero || !(o->flags114 & OBJ_IS_ACTOR) || o->health < 1 || o->script_controlled) return;
    if (actor_is_ally(n->me, o)) return;
    float dx = o->pos.x - n->me->pos.x, dy = o->pos.y - n->me->pos.y, dz = o->pos.z - n->me->pos.z;
    if (fabsf(dz) > 6.0f) return;
    float d2 = dx * dx + dy * dy;
    if (d2 < n->d2) { n->d2 = d2; n->best = o; }
}

void coop_bot(SecondPad *pad, float dt)
{
    Obj *me = second_hero, *him = world.player;
    if (!me || !him || me == him || me->health < 1 || him->script_controlled || !bard_player_can_trigger()) return;
    co.t += dt;
    float hx = him->pos.x - me->pos.x, hy = him->pos.y - me->pos.y, hd = sqrtf(hx * hx + hy * hy);
    Near n = { me, NULL, 22.0f * 22.0f };
    if (hd < 28.0f) world_foreach(1u << OBJT_ACTOR2 | 1u << OBJT_ACTOR3 | 1u << OBJT_ACTOR4, nearer, &n);
    float dx = hx, dy = hy, dist = hd, stop = 7.0f, slow = 11.0f;
    if (n.best) { dx = n.best->pos.x - me->pos.x; dy = n.best->pos.y - me->pos.y; dist = sqrtf(n.d2); stop = 3.5f; slow = 7.0f; }
    /* the stick: the way there, taken off the camera's heading (ClPlayer adds it back) */
    float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    float local = (float)player_heading_x87(-(double)dx, (double)dy) - cam;
    float push = dist > slow ? 1.0f : dist > stop ? 0.6f : 0.0f;
    pad->axis[0] = -sinf(local) * push;
    pad->axis[1] = cosf(local) * push;
    if (!n.best || dist > 5.0f) { co.swing_in = 0.2f; return; }
    if (co.guard > 0.0f) { co.guard -= dt; pad->held |= 1u << PBTN_BLOCK; return; }
    co.swing_in -= dt;
    if (co.swing_in <= 0.0f) {
        int k = (int)(co.t * 7.0f);
        pad->held |= 1u << (k % 4 == 3 ? PBTN_FIERCE : PBTN_SPEED);
        if (co.swing_in < -0.05f) {                     /* (held three frames: a press) */
            co.swing_in = 0.4f + 0.1f * (float)(k % 3);
            if (k % 6 == 0) co.guard = 0.6f;
        }
    }
}

void coop_frame(float dt)
{
    Obj *a = second_first(), *b = second_hero;
    if (!coop_on || versus_on || !a || !b || a == b) return;
    if (!co.flags_kept && b->health > 0) { co.flags = b->flags100; co.flags_kept = 1; }
    float dx = a->pos.x - b->pos.x, dy = a->pos.y - b->pos.y, dz = a->pos.z - b->pos.z;
    int far = dx * dx + dy * dy > FAR * FAR || fabsf(dz) > 25.0f;
    co.lost = far ? co.lost + dt : 0.0f;
    int up = 0;
    if (b->health < 1) {
        co.down += dt;
        if (co.down >= UP_AFTER && a->health > 0) up = 1;
    } else co.down = 0.0f;
    if (!up && !(co.lost > 1.5f && b->health > 0)) return;
    if (a->script_controlled || !bard_player_can_trigger()) return;
    second_enter();
    if (up) {
        actor_ressurect(b);
        if (b->brain) brain_pause(b->brain);                /* (a hero: his pad, not his brain) */
        b->flags100 |= co.flags & 0x28;
        b->health = actor_get_max_health(b) / 2;
        co.down = 0.0f;
        plat_log(PLAT_LOG_INFO, "co-op: the second hero stands again, health %d", (int)b->health);
    } else plat_log(PLAT_LOG_INFO, "co-op: the second hero was left behind (%.0f away): beside the first", (double)sqrtf(dx * dx + dy * dy));
    obj_set_position(b, a->pos.x + 2.5f, a->pos.y, a->pos.z + 0.3f);
    co.lost = 0.0f;
    second_leave();
}
