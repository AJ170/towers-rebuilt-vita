/* ClGameModeMainMenu: "press start", the four choices (New Game, Load Game, Options,
 * Credits), the difficulty for a new game and the attract film after 30 s without a press.
 *
 * Replaces (Xbox / PS2): enter 0x79260 / 0x161b70, tick 0x799a0 / 0x160bb0, the up / down
 * moves 0x790f0 / 0x79180 (inlined in the PS2's tick). Drawing (updateScreen 0x79870 / drawScreen
 * 0x78f50) and the textures loaded once (0x4ab450) are the platform's: fe_hooks.draw.
 *
 * Xbox vs PS2 (the port follows the Xbox):
 * - the swoosh behind the choice moves 0x1c a row from y 0x104 (PS2 0x1e from 0x106); the
 *   difficulty's swoosh sits at y 0x18a (PS2 0x185);
 * - after the attract film the menu goes back to "press start" (the PS2 stays on the list);
 * - a pulled controller holds the sound until it is back (not on "press start");
 * The port's, with fe_title_languages: the title has the languages in a row in place of "press start", and B on the list goes back to it.
 * - the developers' TEST_SCREEN switch is compiled out (state 2 is never reached).
 */
#include "frontend.h"
#include "world/gamedata.h"

#define MM_IDLE 30.0f           /* 0x173edc */
#define MM_FADE_RATE 5.0f       /* 0x173ecc */

int fe_title_languages, fe_title_language;
FeVersus fe_versus = { 1, 7, 3, 0, { 0, 0 }, 0, 0, 0, 0 };
FeCoop fe_coop = { 2, 1, 1, 1, 0, 0, 0, 0, 0, 0 };
/* the arenas: the levels that are a place to fight in without their story (mission files) */
const int fe_versus_arenas[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };   /* (the mission files; not 0, Isildur's) */
const int fe_versus_arena_count = (int)(sizeof fe_versus_arenas / sizeof fe_versus_arenas[0]);
#define VS_ROW_Y(r) (FE_VS_ROW_Y(r) + 12)

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }
static void particle(int id, int x, int y) { if (fe_hooks.particle) fe_hooks.particle(id, x, y); }
static void particle_on(int id, int on) { if (fe_hooks.particle_on) fe_hooks.particle_on(id, on); }
static void music_pause(void) { if (fe_hooks.music_pause) fe_hooks.music_pause(); }
static void music_resume(void) { if (fe_hooks.music_resume) fe_hooks.music_resume(); }
static void help(int page) { if (fe_hooks.help) fe_hooks.help(page); }
static void swoosh(const FeMainMenu *m) { particle(0x1a, 0x140, m->item * FE_MM_ROW + 0x101 - 11); }
static void move_sound(void) { sfx(0xa9d, -1.0f); sfx(0xa9e, 1.0f); }

void fe_mainmenu_up(FeMainMenu *m)                                          /* 0x790f0 */
{
    if (m->item != 0) {
        m->item--;
        swoosh(m);
        move_sound();
        return;
    }
    sfx(0xa95, 0.0f);
}

void fe_mainmenu_down(FeMainMenu *m)                                        /* 0x79180 */
{
    if (m->item < MM_COOP_ITEM) {
        m->item++;
        swoosh(m);
        move_sound();
        return;
    }
    sfx(0xa95, 0.0f);
}

void fe_mainmenu_enter(FeMainMenu *m, int prev)                             /* 0x79260 */
{
    gcfg_set_in_front_end(1);
    if (prev == FE_PLAY) {
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(0);
    } else if (prev == FE_STARTUP || prev == FE_LEVEL_SELECT || prev == FE_SAVE ||
               prev == FE_OPTIONS || prev == FE_LOAD || prev == FE_CREDITS) {
        music_resume();     /* (and the main menu's sound banks) */
    }
    m->item = 0;
    if (prev == FE_STARTUP) {
        m->state = MM_PRESS_START;
        particle_on(0x1b, 1);
        particle(0x1b, -1, -1);
    } else {
        m->state = MM_MENU;
        particle_on(0x1b, 0);
        particle(0x19, -1, -1);
        swoosh(m);
        move_sound();
    }
    m->fade.rate = MM_FADE_RATE;
    fe_fader_in(&m->fade);
    m->fade.r = m->fade.g = m->fade.b = 0;
    m->idle = MM_IDLE;
    m->next = FE_STAY;
    m->sfx = 0;
    help(0);
    m->blocked = 0;
    m->language = fe_title_language;
    m->to_title = 0;
}

static void attract(FeMainMenu *m)
{
    music_resume();
    if (fe_hooks.play_fmv) fe_hooks.play_fmv("attract");
    music_resume();
    m->idle = MM_IDLE;
}

static void idle_count(FeMainMenu *m, const FeInput *in)
{
    if (in->any) m->idle = MM_IDLE;
    else m->idle -= in->dt;
}

static void menu_input(FeMainMenu *m, const FeInput *in)
{
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) {
        fe_mainmenu_up(m);
        m->idle = MM_IDLE;
    } else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) {
        fe_mainmenu_down(m);
        m->idle = MM_IDLE;
    } else if (in->pressed & FE_BIT(FE_BTN_D)) {
        sfx(0xa94, 0.0f);
        m->blocked = 1;
    } else if (in->accept) {
        switch (m->item) {
        case MM_NEW_GAME: fe_fader_out(&m->fade); if (fe_hooks.coop_set) fe_hooks.coop_set(0); break;     /* then the difficulty */
        case MM_LOAD_GAME: music_pause(); m->next = FE_LOAD; if (fe_hooks.coop_set) fe_hooks.coop_set(0); break;
        case MM_OPTIONS: music_pause(); m->next = FE_OPTIONS; break;
        case MM_CREDITS: m->next = FE_CREDITS; music_pause(); break;
        case MM_VERSUS_ITEM: case MM_COOP_ITEM: break;       /* then its set-up */
        }
        sfx(0xa99, -1.0f);
        sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        m->idle = MM_IDLE;
    } else if (fe_title_languages > 1 && in->back) {
        sfx(0xa91, 0.0f);
        m->to_title = 1;
        fe_fader_out(&m->fade);
        m->idle = MM_IDLE;
    } else {
        idle_count(m, in);
    }
    if (m->idle <= 0.0f) {
        fe_fader_out(&m->fade);
        music_pause();
    }
}

/* the title's languages: left and right, A or Start takes one */
static void language_input(FeMainMenu *m, const FeInput *in)
{
    int l = (in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f, r = (in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f;
    if (l || r) {
        int to = m->language + (r ? 1 : -1);
        if (to < 0 || to >= fe_title_languages) sfx(0xa95, 0.0f);
        else { m->language = to; move_sound(); }
        m->idle = MM_IDLE;
    } else if (in->accept) {
        fe_title_language = m->language;
        if (fe_hooks.language) fe_hooks.language(m->language);
        sfx(0xa99, -1.0f);
        sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        m->idle = MM_IDLE;
        particle_on(0x1b, 0);
    } else {
        idle_count(m, in);
    }
    if (m->idle <= 0.0f) {
        fe_fader_out(&m->fade);
        music_pause();
    }
}

/* the four difficulties' middles on the row (the Xbox's three were at 0x84, 0x140, 0x1fc) */
const int fe_mm_difficulty_x[4] = { 75, 205, 350, 520 };

static void difficulty_input(FeMainMenu *m, const FeInput *in)
{
    const int *x = fe_mm_difficulty_x;
    int d = -1;
    if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
        if (m->difficulty == 0) { sfx(0xa95, 0.0f); return; }
        d = m->difficulty - 1;
    } else if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
        if (m->difficulty > 2) { sfx(0xa95, 0.0f); return; }
        d = m->difficulty + 1;
    }
    if (d >= 0) {
        m->difficulty = d;
        particle(0x1a, x[d], 0x18a);
        move_sound();
        return;
    }
    if (in->pressed & FE_BIT(FE_BTN_D)) {
        sfx(0xa94, 0.0f);
        m->blocked = 1;
    } else if (in->back) {
        sfx(0xa91, 0.0f);
        fe_fader_out(&m->fade);
        particle_on(0x1b, 0);
    } else if (in->accept) {
        gcfg_set_difficulty_choice(m->difficulty);
        sfx(0xa99, -1.0f);
        m->sfx = sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        music_pause();
        gcfg_set_mission_file(0);
        uint8_t keep = gcfg_difficulty();
        gcfg_init_curr_game_data();
        gcfg_set_difficulty(keep);
        m->next = FE_PLAY;
    }
}

/* the port's Versus set-up: up and down its rows, left and right a row's choice, A on Start (or Start anywhere) begins */
static void versus_input(FeMainMenu *m, const FeInput *in)
{
    FeVersus *v = &fe_versus;
    int ud = (in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f ? -1 : (in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f ? 1 : 0;
    int lr = (in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f ? -1 : (in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f ? 1 : 0;
    if (ud) {
        int to = m->vs_row + ud;
        while (to >= 0 && to < VS_ROWS && !FE_VS_ROW_ON(to)) to += ud;      /* (the rows of players who are not in this mode) */
        if (to < 0 || to >= VS_ROWS) { sfx(0xa95, 0.0f); return; }
        m->vs_row = to;
        particle(0x1a, 0x140, VS_ROW_Y(to));
        move_sound();
    } else if (lr && ((FE_VS_TROLL(v->mode) && m->vs_row >= VS_ROW_HERO && m->vs_row <= VS_ROW_HERO4) ||
                      ((m->vs_row == VS_ROW_HERO2 || m->vs_row == VS_ROW_HERO3 || m->vs_row == VS_ROW_HERO4) && (!FE_VS_P2_FREE(v->who[0]) || !v->cast)))) {
        sfx(0xa95, 0.0f);                 /* (a Troll Battle is the trolls') */
    } else if (lr && m->vs_row == VS_ROW_MODE) {
        static const int order[FE_VS_MODES] = { 0, 6, 1, 5, 2, 3, 4 };      /* (as the list reads: Deathmatch, Find the Shield, the Troll Battles ...) */
        int at = 0;
        for (int i = 0; i < FE_VS_MODES; i++) if (order[i] == v->mode) at = i;
        do at = (at + lr + FE_VS_MODES) % FE_VS_MODES; while (FE_VS_TROLL(order[at]) && !v->cast);      /* (no cave troll to draw) */
        v->mode = order[at];
        if (FE_VS_TROLL(v->mode) && v->arena != 3 && v->arena != 4) v->arena = 3;
        move_sound();
    } else if (lr && m->vs_row != VS_ROW_START) {
        if (m->vs_row == VS_ROW_HERO) {
            { const int n = v->cast > 4 ? v->cast : 4; v->who[0] = (v->who[0] + lr + n) % n; }
        } else if (m->vs_row == VS_ROW_HERO2) v->who[1] = (v->who[1] + lr + 1 + v->cast) % (1 + v->cast);
        else if (m->vs_row == VS_ROW_HERO3) v->who[2] = (v->who[2] + lr + 1 + v->cast) % (1 + v->cast);
        else if (m->vs_row == VS_ROW_HERO4) v->who[3] = (v->who[3] + lr + 1 + v->cast) % (1 + v->cast);
        else if (m->vs_row == VS_ROW_P2) v->p2 = (v->p2 + lr + 3) % 3;
        else if (m->vs_row == VS_ROW_P3) v->p3 = (v->p3 + lr + 3) % 3;
        else if (m->vs_row == VS_ROW_P4) v->p4 = (v->p4 + lr + 3) % 3;
        else if (m->vs_row == VS_ROW_ROUNDS) v->rounds = v->rounds + 2 * lr < 3 ? 7 : v->rounds + 2 * lr > 7 ? 3 : v->rounds + 2 * lr;
        else if (FE_VS_TROLL(v->mode)) v->arena = v->arena == 3 ? 4 : 3;
        else {
            int at = 0;
            for (int i = 0; i < fe_versus_arena_count; i++) if (fe_versus_arenas[i] == v->arena) at = i;
            v->arena = fe_versus_arenas[(at + lr + fe_versus_arena_count) % fe_versus_arena_count];
        }
        move_sound();
    } else if (in->pressed & FE_BIT(FE_BTN_D)) {
        sfx(0xa94, 0.0f);
        m->blocked = 1;
    } else if (in->back) {
        sfx(0xa91, 0.0f);
        fe_fader_out(&m->fade);
        particle_on(0x1b, 0);
    } else if ((in->accept && m->vs_row == VS_ROW_START) || (in->pressed & FE_BIT(FE_BTN_START))) {
        sfx(0xa99, -1.0f);
        m->sfx = sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        music_pause();
        if (fe_hooks.versus_start) fe_hooks.versus_start();
        m->next = FE_PLAY;
    } else if (in->accept) {
        sfx(0xa95, 0.0f);
    }
}

/* the port's Co-op screen: up and down its rows, left and right a row's choice, A on New Game or Load Game */
static void coop_input(FeMainMenu *m, const FeInput *in)
{
    FeCoop *c = &fe_coop;
    int ud = (in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f ? -1 : (in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f ? 1 : 0;
    int lr = (in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f ? -1 : (in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f ? 1 : 0;
    if (ud) {
        int to = m->vs_row + ud;
        while (to >= 0 && to < CO_ROWS && !FE_CO_ROW_ON(to)) to += ud;      /* (a row that is not there: past it) */
        if (to < 0 || to >= CO_ROWS) { sfx(0xa95, 0.0f); return; }
        m->vs_row = to;
        particle(0x1a, 0x140, FE_CO_ROW_Y(to) + 12);
        move_sound();
    } else if (lr && (m->vs_row < CO_ROW_PLAYERS)) {
        sfx(0xa95, 0.0f);
    } else if (lr) {
        if (m->vs_row == CO_ROW_PLAYERS) c->players = 2 + (c->players - 2 + lr + 3) % 3;
        else if (m->vs_row == CO_ROW_DIFF) c->difficulty = (c->difficulty + lr + 4) % 4;
        else if (m->vs_row == CO_ROW_HERO2) c->who2 = (c->who2 + lr + 1 + fe_versus.cast) % (1 + fe_versus.cast);
        else if (m->vs_row == CO_ROW_HERO3) c->who3 = (c->who3 + lr + 1 + fe_versus.cast) % (1 + fe_versus.cast);
        else if (m->vs_row == CO_ROW_HERO4) c->who4 = (c->who4 + lr + 1 + fe_versus.cast) % (1 + fe_versus.cast);
        else if (m->vs_row == CO_ROW_ICONS) c->icons = !c->icons;
        else if (m->vs_row == CO_ROW_ZOOM) c->zoom = (c->zoom + lr + 3) % 3;
        else if (m->vs_row == CO_ROW_P3) c->p3 = (c->p3 + lr + 3) % 3;
        else if (m->vs_row == CO_ROW_P4) c->p4 = (c->p4 + lr + 3) % 3;
        else c->p2 = (c->p2 + lr + 3) % 3;
        move_sound();
    } else if (in->pressed & FE_BIT(FE_BTN_D)) {
        sfx(0xa94, 0.0f);
        m->blocked = 1;
    } else if (in->back) {
        sfx(0xa91, 0.0f);
        fe_fader_out(&m->fade);
        particle_on(0x1b, 0);
    } else if (in->accept && m->vs_row == CO_ROW_NEW) {
        if (fe_hooks.coop_set) fe_hooks.coop_set(1);
        gcfg_set_difficulty_choice(c->difficulty);
        sfx(0xa99, -1.0f);
        m->sfx = sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        music_pause();
        gcfg_set_mission_file(0);
        uint8_t keep = gcfg_difficulty();
        gcfg_init_curr_game_data();
        gcfg_set_difficulty(keep);
        m->next = FE_PLAY;
    } else if (in->accept && m->vs_row == CO_ROW_LOAD) {
        if (fe_hooks.coop_set) fe_hooks.coop_set(1);
        sfx(0xa99, -1.0f);
        m->sfx = sfx(0xa9a, 1.0f);
        fe_fader_out(&m->fade);
        music_pause();
        m->next = FE_LOAD;
    } else if (in->accept) {
        sfx(0xa95, 0.0f);
    }
}

/* 1 = leave for m->next */
int fe_mainmenu_tick(FeMainMenu *m, const FeInput *in)                      /* 0x799a0 */
{
    if (in->released & FE_BIT(FE_BTN_D)) m->blocked = 0;
    fe_fader_tick(&m->fade, in->dt);
    if (m->fade.state == 2 && !m->blocked) {
        switch (m->state) {
        case MM_MENU: menu_input(m, in); break;
        case MM_PRESS_START:
            if (fe_title_languages > 1) { language_input(m, in); break; }
            if (in->pressed & FE_BIT(FE_BTN_START)) {
                fe_fader_out(&m->fade);
                m->idle = MM_IDLE;
                particle_on(0x1b, 0);
            } else {
                idle_count(m, in);
            }
            if (m->idle <= 0.0f) {
                fe_fader_out(&m->fade);
                music_pause();
            }
            break;
        case MM_TEST:
            if (in->accept) fe_fader_out(&m->fade);
            break;
        case MM_DIFFICULTY: difficulty_input(m, in); break;
        case MM_VERSUS: versus_input(m, in); break;
        case MM_COOP: coop_input(m, in); break;
        }
    } else if (m->fade.state == 0) {
        switch (m->state) {
        case MM_MENU:
            if (m->idle <= 0.0f) {
                attract(m);
                m->item = 0;
                move_sound();
                m->state = MM_PRESS_START;
                fe_fader_in(&m->fade);
                return 0;
            }
            if (m->to_title) {
                m->to_title = 0;
                m->item = 0;
                m->language = fe_title_language;
                m->state = MM_PRESS_START;
                particle_on(0x19, 0);
                particle_on(0x1a, 0);
                particle(0x1b, -1, -1);
                particle_on(0x1b, 1);
                fe_fader_in(&m->fade);
                break;
            }
            if (m->item == MM_COOP_ITEM) {
                m->vs_row = 0;
                m->state = MM_COOP;
                fe_fader_in(&m->fade);
                particle_on(0x19, 0);
                move_sound();
                help(0xb);
                particle(0x1a, 0x140, FE_CO_ROW_Y(0) + 12);
                break;
            }
            if (m->item == MM_VERSUS_ITEM) {
                m->vs_row = 0;
                m->state = MM_VERSUS;
                fe_fader_in(&m->fade);
                particle_on(0x19, 0);
                move_sound();
                help(0xb);
                particle(0x1a, 0x140, VS_ROW_Y(0));
                break;
            }
            if (m->item != MM_NEW_GAME) {
                if (m->next == FE_PLAY) music_pause();
                if (m->next == FE_PLAY || m->next == FE_LOAD || m->next == FE_SAVE || m->next == FE_CREDITS)
                    if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
                return 1;
            }
            m->difficulty = 1;
            m->state = MM_DIFFICULTY;
            fe_fader_in(&m->fade);
            particle_on(0x19, 0);
            move_sound();
            help(0xb);
            particle(0x1a, 0x140, 0x18a);
            break;
        case MM_PRESS_START:
            if (m->idle <= 0.0f) {
                attract(m);
                fe_fader_in(&m->fade);
                return 0;
            }
            m->state = MM_MENU;
            fe_fader_in(&m->fade);
            particle(0x19, -1, -1);
            swoosh(m);
            move_sound();
            break;
        case MM_TEST:
            m->state = MM_PRESS_START;
            fe_fader_in(&m->fade);
            break;
        case MM_COOP:
            if (m->next == FE_LOAD) {
                if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
                return 1;
            }
            /* fall through */
        case MM_DIFFICULTY:
        case MM_VERSUS:
            if (m->next == FE_PLAY) {
                if (!(fe_hooks.sfx_playing && fe_hooks.sfx_playing(m->sfx))) {
                    if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
                    return 1;
                }
            } else {
                m->state = MM_MENU;
                fe_fader_in(&m->fade);
                particle(0x19, -1, -1);
                swoosh(m);
                move_sound();
                help(0);
            }
            break;
        }
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_MAIN_MENU, m);
    if (!in->connected && m->state != MM_PRESS_START) {
        m->pad_gone = 1;
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(1);
    }
    if (m->pad_gone && in->connected) {
        m->pad_gone = 0;
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(0);
        m->blocked = 0;
    }
    return 0;
}
