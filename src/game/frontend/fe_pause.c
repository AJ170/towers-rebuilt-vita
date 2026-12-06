/* ClGameModePlay's front-end part: pausing, the pause and death menus, the cheat codes' jumps
 * and where a level goes when it is over. The level's world, drawing and sound are not here:
 * the port's ClGameModePlay::tick calls fe_play_frame once a frame.
 *
 * Replaces (Xbox / PS2): closing the pause 0x7b850, the pause list 0x7b880, the death list
 * 0x7b8f0, handlePauseInput 0x7b950 / 0x164720, handleDeadInput 0x7bfc0 / 0x164470, and from
 * tick 0x7c340 / 0x164f80: opening the pause, and the level's end.
 *
 * The pause (Start): the clock frozen, the sound held, the list Options (0) / Quit (1) /
 * Upgrades (2, not in the prologue). A: Options (5) or the shop from the level (10) leave at
 * once; Quit asks "quit?" (No first) - Yes: back to the map, or to the main menu if the game is
 * still before Weathertop. B or Start closes it. The cheat codes typed in the pause (ClCheatCodes)
 * can jump: to the map (the same "early on" rule), to the main menu, or to the level's end (as if
 * won: mission file 12 goes on to 13 without results; 13 with the fourth hero to the credits;
 * else the next mission file and the results). While a code is being typed (msPauseCheatOn) the
 * menu takes nothing, and a direction, X, A, D or B ends the typing. (The codes themselves are
 * cheats.c, run first each frame; the jumps are only looked at in a frame a code matched. In
 * the retail Xbox game nothing sets the four jump flags: ClCheatCodes only clears them.)
 * The level over (0xf2ff0): won -> the next mission file and the results (9) - but from 12
 * straight on to 13 (6); 6 -> mission file 13; failed (2 / 3) -> the same level again; died ->
 * the death list: restart (the mission file kept, the checkpoint if one was reached: 0x9c) or
 * quit (the map / the main menu as above). The port's, on request: after a checkpoint the list is "Restart from
 * checkpoint", the game's own "Replay mission" (0x9a: the level from its start, the checkpoint forgotten) and quit.
 */
#include "frontend.h"
#include "cheats.h"
#include "survival.h"
#include "world/gamedata.h"

uint8_t fe_cheat_pause, fe_cheat_goto_map, fe_cheat_goto_menu, fe_cheat_level_end;

static void sfx(int id) { if (fe_hooks.sfx) fe_hooks.sfx(id, 0.0f); }
static void freeze(int on) { if (fe_hooks.clock_freeze) fe_hooks.clock_freeze(on); }
static void sound_hold(int on) { if (fe_hooks.sound_hold) fe_hooks.sound_hold(on); }

int fe_quit_to(void)
{
    int s = survival_quit();
    if (s) return s;
    int mf = gcfg_mission_file;
    if ((mf == 0 || mf == 1) && gcfg_mission_complete(1, 1) == 0) return FE_MAIN_MENU;
    return FE_LEVEL_SELECT;
}

void play_pause_menu(FePlay *p)                                             /* 0x7b880 */
{
    p->menu_title = 0x18;
    fe_menu_init(&p->menu);             /* (their constructor's: the cursor shows) */
    fe_menu_init(&p->quit);
    fe_menu_add(&p->menu, 0x12);
    fe_menu_add(&p->menu, 0x97);
    if (gcfg_mission_file != 0) fe_menu_add(&p->menu, 0x96);
    fe_dialog_yes_no(&p->quit, &p->quit_title);
}

void play_death_menu(FePlay *p)                                             /* 0x7b8f0 */
{
    p->death_title = 0x99;
    fe_menu_init(&p->death);
    if (gcfg_respawn_data.v[0] >= 1) fe_menu_add(&p->death, FE_LINE_CHECKPOINT);   /* (the game's: 0x9c "Try Again") */
    fe_menu_add(&p->death, 0x9a);
    fe_menu_add(&p->death, 0x9b);
}

void play_pause_close(FePlay *p)                                            /* 0x7b850 */
{
    sound_hold(0);
    p->menu_up = 0;
    p->confirm = 0;
    freeze(0);
    p->paused = 0;
}

void play_pause_open(FePlay *p, const FeInput *in)
{
    freeze(1);
    sound_hold(1);
    if (in->connected) p->menu_up = 1;
    p->confirm = 0;
    fe_menu_set(&p->menu, 0);
    p->paused = 1;
    cheats_initialize();    /* the cheat codes start listening (0xc5b30) */
}

static int moves(FeMenu *m, const FeInput *in)
{
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) { fe_menu_prev(m); sfx(0xbb6); return 1; }
    if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) { fe_menu_next(m); sfx(0xbb6); return 1; }
    return 0;
}

static void fade_out(FePlay *p) { fe_fader_out(&p->fade); }

int play_pause_input(FePlay *p, const FeInput *in)                          /* 0x7b950 */
{
    int hit = cheats_tick();    /* ClCheatCodes::tick 0xc5b50: 1 = a code was typed */
    FeInput own;
    if (!cheat_hooks.pressed && cheat_pad_taken) {
        /* buttons the cheats took (getAndDebounce) are not pressed for the menu */
        own = *in;
        own.pressed &= ~cheat_pad_taken;
        own.repeat &= ~cheat_pad_taken;
        in = &own;
    }
    if (hit && !p->confirm) {   /* the cheat codes' jumps */
        if (fe_cheat_pause) return 0;
        if (fe_cheat_goto_map) {
            freeze(0);
            fade_out(p);
            p->next = fe_quit_to();
        } else if (fe_cheat_goto_menu) {
            if (fe_hooks.music_pause) fe_hooks.music_pause();
            freeze(0);
            fade_out(p);
            p->next = FE_MAIN_MENU;
        } else if (fe_cheat_level_end) {
            int mf = gcfg_mission_file;
            if (mf == 0xc) { gcfg_set_mission_file(0xd); p->next = FE_PLAY; }
            else if (mf == 0xd && gcfg_hero() == 4) p->next = FE_CREDITS;
            else { gcfg_set_mission_file(mf + 1); p->next = FE_END_MISSION; }
            freeze(0);
            p->paused = 0;
            sound_hold(0);
            p->menu_up = 0;
            p->confirm = 0;
            return 1;
        }
    }
    if (fe_cheat_pause) {
        uint32_t ends = FE_BIT(FE_BTN_UP) | FE_BIT(FE_BTN_DOWN) | FE_BIT(FE_BTN_LEFT) | FE_BIT(FE_BTN_RIGHT) |
                        FE_BIT(FE_BTN_X) | FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_D) | FE_BIT(FE_BTN_B);
        if (in->repeat & ends) fe_cheat_pause = 0;
        return 0;
    }
    if (!p->confirm) {
        if (!p->menu_up) {      /* paused without the list (no pad when it paused) */
            if (in->pressed & (FE_BIT(FE_BTN_START) | FE_BIT(FE_BTN_X))) {
                sound_hold(0);
                freeze(0);
                p->paused = 0;
            }
            return 0;
        }
        if (moves(&p->menu, in)) return 0;
        if (in->pressed & FE_BIT(FE_BTN_A)) {
            sfx(0xbb6);
            switch (p->menu.current) {
            case 0: p->next = FE_OPTIONS; return 1;
            case 2: p->next = FE_BUY; return 1;
            case 1: p->confirm = 1; fe_menu_set(&p->quit, 1); return 0;
            }
            return 0;
        }
        if (in->back || (in->pressed & FE_BIT(FE_BTN_START))) play_pause_close(p);
        return 0;
    }
    if (moves(&p->quit, in)) return 0;  /* "quit?" */
    if (in->back) { p->confirm = 0; sfx(0xbb6); return 0; }
    if (!in->accept) return 0;
    sfx(0xbb6);
    if (p->quit.current == 0) {
        freeze(0);
        fade_out(p);
        p->next = fe_quit_to();
    } else if (p->quit.current == 1) {
        p->confirm = 0;
        p->menu_up = 1;
    }
    return 0;
}

int play_death_input(FePlay *p, const FeInput *in)                          /* 0x7bfc0 */
{
    if (moves(&p->death, in)) return 0;
    if (!in->accept) return 0;
    sfx(0xbb6);
    p->confirm = 0;
    p->menu_up = 0;
    uint32_t e = p->death.current < p->death.count ? p->death.entry[p->death.current] : 0;
    if (e == FE_LINE_CHECKPOINT || e == 0x9a) {        /* restart: from the checkpoint, or the level from its start */
        if (e == 0x9a) gcfg_clear_respawn();
        gcfg_set_mission_file(gcfg_mission_file);
        p->restart = 0;
        p->next = FE_PLAY;
    } else if (e == 0x9b) {
        p->next = fe_quit_to();
    }
    return 1;
}

int play_level_over(FePlay *p, int outcome)
{
    if (outcome == PLAY_GOING) return 0;
    if (outcome == PLAY_DIED) {
        play_death_menu(p);
        p->dead = 1;
        return 0;
    }
    int mf = gcfg_mission_file;
    switch (outcome) {
    case PLAY_WON:
        if (mf != 0xc) {
            gcfg_set_mission_file(mf + 1);
            p->next = FE_END_MISSION;
            break;
        }
        /* from 12 straight on to 13 */
        __attribute__((fallthrough));
    case PLAY_ON_TO_13:
        gcfg_set_mission_file(0xd);
        p->next = FE_PLAY;
        break;
    case PLAY_FAILED: case PLAY_FAILED2:
        gcfg_set_mission_file(mf);
        p->next = FE_PLAY;
        break;
    }
    return 1;
}

void fe_play_enter(FePlay *p)
{
    p->next = FE_STAY;
    p->confirm = p->paused = p->menu_up = p->dead = 0;
    p->start_delay = 0;
    p->fade.rate = 5.0f;
    fe_fader_in(&p->fade);
    play_pause_menu(p);
}

int fe_play_frame(FePlay *p, const FeInput *in, int outcome, int in_cinematic)  /* from 0x7c340 */
{
    if (!cheat_hooks.held) cheats_pad_frame(in->held);  /* the cheats' pad (see cheats.h) */
    fe_fader_tick(&p->fade, in->dt);
    if (!in->connected) {
        p->pad_gone = 1;
        sound_hold(1);
    }
    if (p->dead) {
        if (p->pad_gone && in->connected) { p->pad_gone = 0; sound_hold(0); }
        else if (play_death_input(p, in)) return 1;
    } else if (p->paused) {
        if (in->connected) {
            if (p->pad_gone) {      /* the pad is back: a pause it caused ends */
                p->pad_gone = 0;
                if (!p->menu_up) { play_pause_close(p); sound_hold(0); }
            } else if (play_pause_input(p, in)) return 1;
        }
    } else {
        int want = !in->connected;  /* a pulled pad pauses too */
        if (p->start_delay < 1 || --p->start_delay < 1) want |= (in->pressed & FE_BIT(FE_BTN_START)) != 0;
        if (want && !in_cinematic) play_pause_open(p, in);
        if (play_level_over(p, outcome)) return 1;
    }
    if (p->fade.state == 0) {   /* faded out (quitting): leave */
        p->confirm = 0;
        p->menu_up = 0;
        return 1;
    }
    return 0;
}
