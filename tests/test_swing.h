/* A made-up sword swing for the weapon trail tests (they have no actors): every 1.5 s a 0.3 s sweep of a
 * weapon about a shoulder point, across the view, from 110 degrees up-left to 70 degrees down-right; the
 * trail is updated only while it sweeps, as the game does during an attack. 4 units long, the colour of
 * Aragorn's sword in the weapon database (98, 98, 128, alpha 46). The trails' code is the game's own
 * (src/game/fx/trails.c). */
#ifndef LOTR_TEST_SWING_H
#define LOTR_TEST_SWING_H

#include <math.h>
#include <string.h>
#include "fx/trails.h"
#include "trail_gl.h"

/* Swing at time t about `shoulder`; right / up: the camera's axes (the sweep is across the view). */
static void test_swing(float t, const float shoulder[3], const float right[3], const float up[3])
{
    float c = fmodf(t, 1.5f);
    if (c > 0.3f) return;   /* between swings: no update, the trail fades */
    float a = (110.0f - 180.0f * c / 0.3f) * 3.14159265f / 180.0f;
    float m[16] = { 0 };
    float y[3], z[3] = { right[1] * up[2] - right[2] * up[1], right[2] * up[0] - right[0] * up[2],
                         right[0] * up[1] - right[1] * up[0] };
    for (int k = 0; k < 3; k++) y[k] = cosf(a) * right[k] * -1.0f + sinf(a) * up[k];
    float x[3] = { y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0] };
    for (int k = 0; k < 3; k++) { m[k] = x[k]; m[4 + k] = y[k]; m[8 + k] = z[k]; m[12 + k] = shoulder[k]; }
    m[15] = 1;
    static Obj hero, sword;
    hero.type = 1;
    sword.hash = 1;
    sword.parent = &hero;
    memcpy(sword.matrix, m, sizeof sword.matrix);
    weapon_trail_update(&sword, 98u | 98u << 8 | 128u << 16 | 46u << 24, 0.25f, 4.0f);
}

#endif
