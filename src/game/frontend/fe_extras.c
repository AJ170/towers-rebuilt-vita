/* The credits (ClGameModeCredits) and the concept-art galleries (ClGameModeStills).
 *
 * Replaces (Xbox / PS2): Credits initialize 0x70e50, exit 0x70e60, the scroller's text 0x70e70
 * (initScroller 0x29e1e0), leaving 0x70fe0, enter 0x71010 / 0x29e560, tick 0x71080 / 0x29e340;
 * Stills initialize 0x7f380, enter 0x7f450 / 0x2c9630, tick 0x7f5a0 / 0x2c9240 (drawing 0x7f3c0
 * is the renderer's).
 * Credits: scrolled at 2 (0x173bf4) - Up held 1, Down held 8, back to 2 when let go; B (with
 *   0xa91) or the end of the text leaves, back to the main menu if it came from there, else to
 *   the map; leaving fades from half way (value 0.5). Without a pad nothing moves.
 * Stills: Left / Right through the ten pictures (0xa8d; 0xa95 at either end), B (0xa91) back to
 *   the map once its sound is over.
 */
#include "frontend.h"
#include "world/gamedata.h"

#define CR_FADE_RATE 5.0f       /* 0x173bf0 */
#define CR_SPEED 2.0f           /* 0x173bf4 */
#define ST_FADE_RATE 5.0f       /* 0x1740c4 */

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }

void fe_credits_enter(FeCredits *c, int prev)                               /* 0x71010 */
{
    c->speed = CR_SPEED;    /* (0x70e70 also lays out the text) */
    c->back_to = prev;
    c->next = FE_STAY;
    c->fade.rate = CR_FADE_RATE;
    fe_fader_in(&c->fade);
    c->fade.r = c->fade.g = c->fade.b = 0;
    if (fe_hooks.music_resume) fe_hooks.music_resume();
}

static void credits_leave(FeCredits *c)                                     /* 0x70fe0 */
{
    c->next = c->back_to == FE_MAIN_MENU ? FE_MAIN_MENU : FE_LEVEL_SELECT;
    if (fe_hooks.music_pause) fe_hooks.music_pause();
    c->fade.state = 3;
    c->fade.value = 0.5f;
}

int fe_credits_tick(FeCredits *c, const FeInput *in)                        /* 0x71080 */
{
    if (in->connected) {
        fe_fader_tick(&c->fade, in->dt);
        if (c->fade.state == 2) {
            if (!(fe_hooks.credits_scroll && fe_hooks.credits_scroll(in->dt, c->speed))) {
                credits_leave(c);
            } else if (in->held & FE_BIT(FE_BTN_UP)) {
                c->speed = 1.0f;
            } else if (in->held & FE_BIT(FE_BTN_DOWN)) {
                c->speed = 8.0f;
            } else if (in->back) {
                sfx(0xa91, 0.0f);
                credits_leave(c);
            } else if (in->released & (FE_BIT(FE_BTN_UP) | FE_BIT(FE_BTN_DOWN))) {
                c->speed = CR_SPEED;
            }
        } else if (c->fade.state == 0) {
            if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
            return 1;
        }
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_CREDITS, c);
    return 0;
}

void fe_stills_enter(FeStills *s, int prev)                                 /* 0x7f450 */
{
    (void)prev;
    s->gallery = gcfg_stills_index();   /* its pictures: "ui\stills<gallery + 1>" */
    if (fe_hooks.music_resume) fe_hooks.music_resume();
    s->next = FE_STAY;
    if (fe_hooks.help) fe_hooks.help(9);
    s->fade.rate = ST_FADE_RATE;
    s->blocked = 0;
    s->picture = 0;
    s->sfx = 0;
    fe_fader_in(&s->fade);
    s->fade.r = s->fade.g = s->fade.b = 0;
}

int fe_stills_tick(FeStills *s, const FeInput *in)                          /* 0x7f5a0 */
{
    if ((in->released & FE_BIT(FE_BTN_D)) || !in->connected) s->blocked = 0;
    fe_fader_tick(&s->fade, in->dt);
    if (s->fade.state == 2 && !s->blocked) {
        if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
            if (s->picture < 1) sfx(0xa95, 0.0f);
            else { s->picture--; sfx(0xa8d, 0.0f); }
        } else if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
            if (s->picture < 9) { s->picture++; sfx(0xa8d, 0.0f); }
            else sfx(0xa95, 0.0f);
        } else if (in->pressed & FE_BIT(FE_BTN_D)) {
            sfx(0xa94, 0.0f);
            s->blocked = 1;
        } else if (in->back) {
            s->sfx = sfx(0xa91, 0.0f);
            fe_fader_out(&s->fade);
            s->next = FE_LEVEL_SELECT;
        }
    } else if (s->fade.state == 0) {
        if (!(fe_hooks.sfx_playing && fe_hooks.sfx_playing(s->sfx))) {
            if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
            return 1;
        }
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_STILLS, s);
    return 0;
}
