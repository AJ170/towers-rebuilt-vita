/* The character viewer (the port's own page, opened from the options: "Extras"): everybody in the game, one at a time, going
 * through all his movements. Left / right: who; up / down: one movement before or after, which then goes round; A: all of them
 * in a row again; the left stick turns him, the right one brings him nearer and goes up and down him; X (the Vita's
 * triangle): play as him (guest_gl.h); B back to the options.
 * What he looks like is the platform's (fe_hooks.viewer_*). */
#include "frontend.h"

#include <math.h>
#include <string.h>

#define BETWEEN 0.6f            /* seconds between two movements (the PS2's unused hall waits 2) */
#define BLEND 0.15f

static void sfx(int id) { if (fe_hooks.sfx) fe_hooks.sfx(id, 0.0f); }

static void start(FeViewer *v, int move)
{
    v->from = v->moves > 0 ? v->move : -1;
    v->from_t = v->t;
    v->move = move;
    v->t = 0;
}

static void choose(FeViewer *v, int who)
{
    int n = fe_hooks.viewer_count ? fe_hooks.viewer_count() : 0;
    v->who = n > 0 ? (who % n + n) % n : 0;
    v->wait = 3;                /* (its name first, then the disc) */
    v->moves = 0;
    v->move = 0;
    v->from = -1;
    v->t = 0;
    v->row = 1;
    v->guest = fe_hooks.viewer_guest ? fe_hooks.viewer_guest(v->who, 0) : -1;
}

void fe_viewer_enter(FeViewer *v, int prev)
{
    (void)prev;
    v->next = FE_STAY;
    v->fade.rate = 5.0f;
    v->fade.r = v->fade.g = v->fade.b = 0;
    fe_fader_in(&v->fade);
    v->turn = 0.35f;
    v->nearer = 1.0f;
    v->up = 0.5f;
    choose(v, v->who);
}

int fe_viewer_tick(FeViewer *v, const FeInput *in)
{
    fe_fader_tick(&v->fade, in->dt);
    if (v->wait > 0 && --v->wait == 0) v->moves = fe_hooks.viewer_load ? fe_hooks.viewer_load(v->who) : 0;
    if (v->fade.state == 0) {
        if (fe_hooks.viewer_load) fe_hooks.viewer_load(-1);     /* gone */
        v->next = FE_OPTIONS;
        return 1;
    }
    if (v->fade.state == 2) {
        const int step = (in->repeat & FE_BIT(FE_BTN_RIGHT)) ? 1 : (in->repeat & FE_BIT(FE_BTN_LEFT)) ? -1 : 0;
        const int turn = (in->repeat & FE_BIT(FE_BTN_DOWN)) ? 1 : (in->repeat & FE_BIT(FE_BTN_UP)) ? -1 : 0;
        if (in->back) {
            sfx(0xa91);
            fe_fader_out(&v->fade);
        } else if (step) {
            sfx(0xa8d);
            choose(v, v->who + step);
        } else if (turn && v->moves > 0) {
            sfx(0xa97);
            start(v, (v->move + turn + v->moves) % v->moves);
            v->row = 0;
        } else if ((in->pressed & FE_BIT(FE_BTN_A)) && v->moves > 0) {
            sfx(0xa97);
            v->row = !v->row;
        } else if (in->pressed & FE_BIT(FE_BTN_X)) {        /* (the triangle) */
            if (v->guest >= 0) v->guest = fe_hooks.viewer_guest(v->who, 1);
            sfx(v->guest >= 0 ? 0xa99 : 0xa95);
        }
        const float *a = in->axis;
        if (fabsf(a[0]) > 0.2f) v->turn += a[0] * 2.5f * in->dt;
        if (fabsf(a[3]) > 0.2f) v->nearer *= 1.0f + a[3] * 1.2f * in->dt;
        if (fabsf(a[1]) > 0.2f) v->up += a[1] * 0.8f * in->dt;
        v->nearer = v->nearer < 0.6f ? 0.6f : v->nearer > 5.0f ? 5.0f : v->nearer;
        v->up = v->up < 0.0f ? 0.0f : v->up > 1.0f ? 1.0f : v->up;
    }
    if (v->moves > 0) {
        float len = fe_hooks.viewer_length ? fe_hooks.viewer_length(v->move) : 0.0f;
        v->t += in->dt;
        if (v->from >= 0 && v->t >= BLEND) v->from = -1;
        if (v->row && v->t > len + BETWEEN) start(v, (v->move + 1) % v->moves);
        else if (!v->row && v->t > len) v->t = len > 0.0f ? fmodf(v->t, len) : 0.0f;
    }
    v->blend = v->from >= 0 ? v->t / BLEND : 1.0f;
    if (fe_hooks.draw) fe_hooks.draw(FE_VIEWER, v);
    return 0;
}
