/* The front end's shared pieces: the hooks, ClFader, ClTempMenu and ClGame's screen switch.
 * See frontend.h. */
#include "frontend.h"

#include <string.h>

FeHooks fe_hooks;
FeGame fe_game;
int (*fe_other)(int screen, int prev, const FeInput *in, int entering);

/* ---- ClFader ---- */
void fe_fader_tick(FeFader *f, float dt)                                    /* 0x3ec40 */
{
    switch (f->state) {
    case 1:
        f->value = dt * f->rate + f->value;
        if (f->value > 1.0f) { f->value = 1.0f; f->state = 2; }
        break;
    case 3:
        f->value = f->value - dt * f->rate;
        if (f->value < 0.0f) { f->value = 0.0f; f->state = 4; }
        break;
    case 4: f->state = 5; break;
    case 5: f->state = 0; break;
    }
}
void fe_fader_in(FeFader *f) { f->state = 1; f->value = 0.0f; }
void fe_fader_out(FeFader *f) { f->state = 3; f->value = 1.0f; }

/* ---- ClTempMenu ---- */
static void menu_reset_entries(FeMenu *m)
{
    for (uint32_t i = 0; i < FE_MENU_MAX; i++) {
        m->entry[i] = 0;
        m->enabled[i] = 1;
        m->color[i] = 0xffffffffu;
    }
    m->current = 0;
    m->count = 0;
    m->first = 0;
}
void fe_menu_init(FeMenu *m)                                                /* 0xd0450 */
{
    menu_reset_entries(m);
    m->highlight = 0;
    m->cursor = 1;
    m->shown = 5;
    m->font = 1;
}
void fe_menu_clear(FeMenu *m)                                               /* 0xd04b0 */
{
    menu_reset_entries(m);
    m->shown = 5;
}
int fe_menu_add(FeMenu *m, uint32_t text)                                   /* 0xd0510 */
{
    if (m->count >= FE_MENU_MAX) return 0;
    m->entry[m->count] = text;
    m->enabled[m->count] = 1;
    m->color[m->count] = 0xffffffffu;
    m->count++;
    m->current = 0;
    m->first = 0;
    return 1;
}
int fe_menu_set(FeMenu *m, uint32_t i)                                      /* 0xd0570 */
{
    if (i >= m->count || !m->enabled[i]) return 0;
    m->current = i;
    if (i < m->shown) m->first = 0;
    else if (i >= m->count - m->shown) m->first = m->count - m->shown;
    else m->first = i;
    return 1;
}
void fe_menu_set_color(FeMenu *m, uint32_t i, uint32_t argb)                /* 0xd05d0 */
{
    if (i < m->count) m->color[i] = argb;
}
/* The Xbox reads enabled[current] with the index as it is (up to 47 + 1 past the end is still
 * inside the 0xf0-byte block: the bytes after enabled[] are the menu's own fields). */
static uint8_t menu_enabled_at(const FeMenu *m, uint32_t i)
{
    if (i < FE_MENU_MAX) return m->enabled[i];
    return 1;   /* (only reached with a corrupt index; the Xbox would read beyond its array) */
}
void fe_menu_next(FeMenu *m)                                                /* 0xd05f0 */
{
    uint32_t n = m->count;
    do {
        if (n != 0) {
            uint32_t was = m->current, i = was + 1;
            m->current = i;
            if (i == n) m->current = m->shown < n ? was : 0;
            else if (m->shown + m->first <= i) m->first++;
        }
    } while (!menu_enabled_at(m, m->current) && m->current != n - 1);
}
void fe_menu_prev(FeMenu *m)                                                /* 0xd0660 */
{
    uint32_t n = m->count;
    do {
        if (n != 0) {
            if (m->current == 0) {
                if (n <= m->shown) m->current = n - 1;
            } else {
                m->current--;
                if (m->current < m->first) m->first = m->current;
            }
        }
    } while (!menu_enabled_at(m, m->current) && m->current != 0);
}

void fe_dialog_yes_no(FeMenu *m, int32_t *title)                            /* 0xc9200 */
{
    fe_menu_clear(m);
    *title = 0x3e;
    fe_menu_add(m, 0x3c);
    fe_menu_add(m, 0x3d);
}

/* ---- ClGame ---- */
static void screen_enter(int screen, int prev, const FeInput *in)
{
    switch (screen) {
    case FE_MAIN_MENU: fe_mainmenu_enter(&fe_game.main_menu, prev); break;
    case FE_LEVEL_SELECT: fe_levelselect_enter(&fe_game.level_select, prev); break;
    case FE_BUY: fe_buy_enter(&fe_game.buy, prev); break;
    case FE_OPTIONS: fe_options_enter(&fe_game.options, prev); break;
    case FE_LOAD: fe_load_enter(&fe_game.load, prev); break;
    case FE_SAVE: fe_save_enter(&fe_game.save, prev); break;
    case FE_STARTUP: fe_startup_enter(&fe_game.startup, prev); break;
    case FE_END_MISSION: fe_results_enter(&fe_game.results, prev); break;
    case FE_CREDITS: fe_credits_enter(&fe_game.credits, prev); break;
    case FE_STILLS: fe_stills_enter(&fe_game.stills, prev); break;
    case FE_VIEWER: fe_viewer_enter(&fe_game.viewer, prev); break;
    default: if (fe_other) fe_other(screen, prev, in, 1); break;
    }
}

void fe_start(int screen)
{
    memset(&fe_game, 0, sizeof fe_game);
    fe_menu_init(&fe_game.level_select.menu);
    fe_menu_init(&fe_game.buy.list);
    fe_menu_init(&fe_game.buy.yesno);
    fe_menu_init(&fe_game.save.yesno);
    fe_menu_init(&fe_game.startup.languages);
    fe_menu_init(&fe_game.results.yesno);
    fe_game.screen = screen;
    screen_enter(screen, 0, NULL);
}

/* ClGame::tick (PS2 0x15eb00): the screen's tick says "leave" -> its exit, then the next
 * screen's enter with the old screen's number. (The screens' exits only stop sounds and free
 * textures: they are the platform's.) */
int fe_tick(const FeInput *in)
{
    int leave = 0, next = 0;
    switch (fe_game.screen) {
    case FE_MAIN_MENU: leave = fe_mainmenu_tick(&fe_game.main_menu, in); next = fe_game.main_menu.next; break;
    case FE_LEVEL_SELECT: leave = fe_levelselect_tick(&fe_game.level_select, in); next = fe_game.level_select.next; break;
    case FE_BUY: leave = fe_buy_tick(&fe_game.buy, in); next = fe_game.buy.next; break;
    case FE_OPTIONS: leave = fe_options_tick(&fe_game.options, in); next = fe_game.options.next; break;
    case FE_LOAD: leave = fe_load_tick(&fe_game.load, in); next = fe_game.load.next; break;
    case FE_SAVE: leave = fe_save_tick(&fe_game.save, in); next = fe_game.save.next; break;
    case FE_STARTUP: leave = fe_startup_tick(&fe_game.startup, in); next = fe_game.startup.next; break;
    case FE_END_MISSION: leave = fe_results_tick(&fe_game.results, in); next = fe_game.results.next; break;
    case FE_CREDITS: leave = fe_credits_tick(&fe_game.credits, in); next = fe_game.credits.next; break;
    case FE_STILLS: leave = fe_stills_tick(&fe_game.stills, in); next = fe_game.stills.next; break;
    case FE_VIEWER: leave = fe_viewer_tick(&fe_game.viewer, in); next = fe_game.viewer.next; break;
    default:
        next = fe_other ? fe_other(fe_game.screen, 0, in, 0) : 0;
        leave = next != 0;
        break;
    }
    if (leave && next) {
        int prev = fe_game.screen;
        fe_game.screen = next;
        screen_enter(next, prev, in);
    }
    return fe_game.screen;
}
