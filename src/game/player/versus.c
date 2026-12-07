/* Versus: see versus.h. */
#include "versus.h"

#include <math.h>
#include <string.h>

#include "player.h"

int versus_on;

/* The bot: the second hero's pad when nobody holds a controller for him. It runs at the first hero, and beside him swings (a
   fast blow, now and then a fierce one) and holds its guard for a while after one of his swings begins. */
void versus_bot(SecondPad *pad, float dt)
{
    static float t, swing_in, guard;
    Obj *me = second_hero, *him = world.player;
    if (!me || !him || me == him) return;
    t += dt;
    float dx = him->pos.x - me->pos.x, dy = him->pos.y - me->pos.y;
    float dist = sqrtf(dx * dx + dy * dy);
    if (me->health <= 0 || him->health <= 0) return;
    /* the stick: the way to him, taken off the camera's heading (ClPlayer adds it back) */
    float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    float local = (float)player_heading_x87(-(double)dx, (double)dy) - cam;
    float push = dist > 7.0f ? 1.0f : dist > 3.5f ? 0.6f : 0.0f;
    pad->axis[0] = -sinf(local) * push;
    pad->axis[1] = cosf(local) * push;
    if (dist > 5.0f) { swing_in = 0.2f; return; }
    if (guard > 0.0f) { guard -= dt; pad->held |= 1u << PBTN_BLOCK; return; }
    swing_in -= dt;
    if (swing_in <= 0.0f) {
        int n = (int)(t * 7.0f);
        pad->held |= 1u << (n % 4 == 3 ? PBTN_FIERCE : PBTN_SPEED);
        if (swing_in < -0.05f) {                    /* (held three frames: a press) */
            swing_in = 0.45f + 0.1f * (float)(n % 3);
            if (n % 5 == 0) guard = 0.7f;
        }
    }
}
