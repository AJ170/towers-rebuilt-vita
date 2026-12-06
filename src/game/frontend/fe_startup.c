/* ClGameModeStartup: what the game shows before the main menu.
 *
 * Replaces (Xbox / PS2): initialize 0x7e530 / 0x169980, enter 0x7ebe0 / 0x1698b0, tick 0x7f000 /
 * 0x1693b0, the language list 0x7e9e0 and its choice 0x7ea50 (tickLangSelect 0x168760), the
 * memory check 0x7e780 (initializeCheckMemoryCard 0x169060). The legal page's drawing (0x7e630:
 * strings 0xd, 0xf, 0xe) is the renderer's.
 *
 * Steps (+0x10):
 *   0 the language, asked only when the disc has more than one (fe_language_count); A on the
 *     first keeps English, on the second or third also turns subtitles on;
 *   1 the memory check - the Xbox looked at the hard disk and the memory units and, when one
 *     needed the player (full, damaged: its step 2 and messages 0x10e-0x11a), asked about it. The
 *     port's save folder needs nothing, so it goes straight on;
 *   3 the legal page, faded in, shown 5 s (0x174060), faded out;
 *   4 the publisher films ("logos") - only when a saved game exists; then
 *   5 off to the main menu, or, when no game was ever saved and a pad is in, straight into a new
 *     game's prologue (mission file 0).
 * The developers' SKIP_MAIN_MENU / UNLOCK_ALL / HAVESAVEGAME switches are compiled out of the
 * Xbox (ClDevConfiguration answers NULL), so they are left out here.
 */
#include "frontend.h"
#include "world/gamedata.h"

int fe_language_count = 1;
int fe_language;

#define SU_TIME 5.0f            /* 0x174060 */
#define SU_FADE_RATE 5.0f       /* 0x174054 */

void fe_startup_enter(FeStartup *s, int prev)                               /* 0x7ebe0 */
{
    (void)prev;
    if (!s->ready) {        /* initialize 0x7e530: the fades, no saved game known yet */
        s->fade.rate = SU_FADE_RATE;
        s->fade.state = 0;
        s->fade.r = s->fade.g = s->fade.b = 0;
        s->have_save = 0;
        s->ready = 1;
    }
    s->next = FE_STAY;
    s->step = fe_language_count > 1 ? SU_LANGUAGE : SU_MEMORY;
    s->timer = SU_TIME;
    gcfg_set_difficulty(1);
    fe_menu_clear(&s->languages);   /* 0x7e9e0: the three languages' names (string 0xb5, 0-2) */
    s->languages_title = 0xb4;
    for (uint32_t i = 0; i < 3; i++) fe_menu_add(&s->languages, 0xb5u | i << 16);
}

static void language_input(FeStartup *s, const FeInput *in)                 /* 0x7ea50 */
{
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) { fe_menu_prev(&s->languages); return; }
    if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) { fe_menu_next(&s->languages); return; }
    if (!in->accept) return;
    uint32_t i = s->languages.current;
    if (i == 0) fe_language = 0;
    else if (i == 1 || i == 2) { fe_language = (int)i; fe_settings.subtitles = 1; }
    s->step++;
}

int fe_startup_tick(FeStartup *s, const FeInput *in)                        /* 0x7f000 */
{
    if (s->step == SU_LANGUAGE) {
        language_input(s, in);
    } else if (s->step == SU_MEMORY || s->step == SU_MEMORY_MSG) {
        s->step = SU_LEGAL;     /* (the port's save folder needs no questions) */
        fe_fader_in(&s->fade);
    } else {
        fe_fader_tick(&s->fade, in->dt);
        if (s->fade.state == 2) {
            s->timer -= in->dt;
            if (s->timer <= 0.0f) {
                if (s->step > SU_LEGAL) {
                    if (!s->have_save && in->connected && fe_title_languages < 2) {   /* a first start: the prologue (the port: first the language) */
                        gcfg_set_mission_file(0);
                        gcfg_init_curr_game_data();
                        s->next = FE_PLAY;
                    } else {
                        s->next = FE_MAIN_MENU;
                    }
                }
                fe_fader_out(&s->fade);
            }
            if (s->step == SU_LOGOS) {
                s->have_save = savegame_read_all() > 0;
                if (s->have_save && fe_hooks.play_fmv) fe_hooks.play_fmv("logos");
                fe_fader_out(&s->fade);
                s->timer = 0.0f;
                return 0;
            }
        } else if (s->fade.state == 0) {
            if (s->next != FE_STAY) {
                if (s->next == FE_PLAY && fe_hooks.leave_front_end) fe_hooks.leave_front_end();
                return 1;
            }
            s->step++;
            if (s->step != SU_LAST) s->timer = SU_TIME;
            fe_fader_in(&s->fade);
        }
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_STARTUP, s);
    return 0;
}
