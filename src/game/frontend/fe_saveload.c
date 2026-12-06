/* ClGameModeLoad and ClGameModeSave: choosing a saved game to carry on, and writing the game
 * to a slot (from the map, or after a level's shop).
 *
 * Replaces (Xbox / PS2): Load enter 0x78510 / 0x160210, tick 0x78760 / 0x15f540, its list
 * 0x78370; Save enter 0x7d460 / 0x168360, tick 0x7d8d0 / 0x166eb0, its list 0x7d7c0 and its
 * question's title 0x7d0e0 (step 2).
 *
 * The port's own part: the Xbox chose a memory unit or the hard disk first (step 0, its
 * messages 1 / 2: no device, full) and kept a "RING.SAV" per saved game, listing only the games
 * there (Save: plus one new row). The port has one save folder with ten slot files
 * (gamedata.c: SLOT<n>.SAV), so there is no device step, Load lists the slots that hold a game
 * and Save lists all ten. The decisions are the Xbox's: the rows and their moves, the
 * question before writing (0x3e "save here?", 0x43 when the slot holds a game), the messages,
 * and where each screen goes next:
 * - a loaded game goes to Weathertop (mission file 1, Aragorn) if Aragorn has done the
 *   prologue but not Weathertop yet, else to the map;
 * - Save (or its Back) goes to Weathertop the same way; after the last mission with the
 *   fourth hero from the results screen, to the credits; else to the map - except that a game
 *   saved from the map goes to the main menu.
 */
#include "frontend.h"
#include "world/gamedata.h"

int fe_last_slot = -1;

#define SL_FADE_RATE 5.0f       /* 0x173e70 / 0x174008 */

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }
static void music_pause(void) { if (fe_hooks.music_pause) fe_hooks.music_pause(); }
static void swoosh(int row) { if (fe_hooks.particle) fe_hooks.particle(0x21, 0x140, (int)((float)row * 23.3f + 155.0f)); }
static int slot_used(int slot) { return save_slots[slot][0x314] != 0; }

static int weathertop_next(void)
{
    if (gcfg_mission_complete(1, 1) == 0 && gcfg_mission_complete(0, 1) == 1) {
        gcfg_set_hero(1);
        gcfg_set_mission_file(1);
        return 1;
    }
    return 0;
}

int fe_after_load(void) { return weathertop_next() ? FE_PLAY : FE_LEVEL_SELECT; }

int fe_after_save(int prev, int saved)
{
    if (weathertop_next()) return FE_PLAY;
    if (gcfg_mission_file == 0xe && gcfg_hero() == 4 && prev == FE_END_MISSION) return FE_CREDITS;
    if (!saved) return FE_LEVEL_SELECT;
    return prev != FE_LEVEL_SELECT ? FE_LEVEL_SELECT : FE_MAIN_MENU;
}

static int list_moves(FeSaveLoad *s, const FeInput *in)
{
    int to = s->row;
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) {
        if (s->row == 0) { sfx(0xa95, 0.0f); return 1; }
        to = s->row - 1;
    } else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) {
        if (s->row == s->rows - 1) { sfx(0xa95, 0.0f); return 1; }
        to = s->row + 1;
    } else return 0;
    s->row = to;
    swoosh(s->row);
    sfx(0xa9d, -1.0f);
    sfx(0xa9e, 1.0f);
    return 1;
}

static int leave(FeSaveLoad *s, int is_load)
{
    if (fe_hooks.sfx_playing && fe_hooks.sfx_playing(s->sfx)) return 0;
    if (s->next == FE_PLAY || s->next == FE_LEVEL_SELECT || s->next == (is_load ? FE_MAIN_MENU : FE_CREDITS))
        if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
    return 1;
}

/* ---- Load ---- */
static void load_list(FeSaveLoad *s)                                        /* 0x78370 */
{
    s->rows = 0;
    for (int i = 0; i < SL_ROWS; i++) s->slot_of_row[i] = -1;
    for (int slot = 0; slot < SAVE_SLOTS && s->rows < SL_ROWS; slot++)
        if (slot_used(slot)) s->slot_of_row[s->rows++] = (int8_t)slot;
    s->step = SL_LIST;
    s->row = 0;
    swoosh(0);
}

void fe_load_enter(FeSaveLoad *s, int prev)                                 /* 0x78510 */
{
    s->next = FE_STAY;
    s->prev = prev;
    s->blocked = 0;
    s->sfx = 0;
    if (prev == FE_MAIN_MENU && fe_hooks.music_resume) fe_hooks.music_resume();
    int damaged = 0;
    for (int slot = 0; slot < SAVE_SLOTS; slot++)
        if (savegame_read(slot) == SAVE_DAMAGED) damaged = 1;
    load_list(s);
    s->message = damaged ? SL_MSG_DAMAGED : s->rows == 0 ? SL_MSG_NO_SAVES : SL_MSG_NONE;
    s->fade.rate = SL_FADE_RATE;
    fe_fader_in(&s->fade);
    s->fade.r = s->fade.g = s->fade.b = 0;
}

int fe_load_tick(FeSaveLoad *s, const FeInput *in)                          /* 0x78760 */
{
    if ((in->released & FE_BIT(FE_BTN_D)) || !in->connected) s->blocked = 0;
    fe_fader_tick(&s->fade, in->dt);
    if (s->fade.state == 2 && !s->blocked) {
        if (s->message != SL_MSG_NONE) {
            if (in->accept) {
                if (s->rows == 0) {     /* (the port: nothing to load -> back to the main menu) */
                    s->next = FE_MAIN_MENU;
                    fe_fader_out(&s->fade);
                    music_pause();
                }
                s->message = SL_MSG_NONE;
            }
        } else if (!list_moves(s, in)) {
            if (in->pressed & FE_BIT(FE_BTN_D)) {
                sfx(0xa94, 0.0f);
                s->blocked = 1;
            } else if (in->back) {
                sfx(0xa91, 0.0f);
                s->next = FE_MAIN_MENU;
                fe_fader_out(&s->fade);
                music_pause();
            } else if (in->accept && s->row >= 0 && s->row < s->rows && slot_used(s->slot_of_row[s->row])) {
                sfx(0xa99, -1.0f);
                s->sfx = sfx(0xa9a, 1.0f);
                gcfg_load_slot(s->slot_of_row[s->row]);
                fe_last_slot = s->slot_of_row[s->row];
                s->next = fe_after_load();
                fe_fader_out(&s->fade);
            }
        }
    } else if (s->fade.state == 0) {
        if (s->next == FE_STAY) fe_fader_in(&s->fade);
        else if (leave(s, 1)) return 1;
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_LOAD, s);
    return 0;
}

/* ---- Save ---- */
static void save_list(FeSaveLoad *s)                                        /* 0x7d7c0 */
{
    s->rows = SL_ROWS;
    for (int i = 0; i < SL_ROWS; i++) s->slot_of_row[i] = (int8_t)i;
    s->step = SL_LIST;
    s->row = fe_last_slot >= 0 && fe_last_slot < SL_ROWS ? fe_last_slot : 0;
    swoosh(s->row);
}

void fe_save_enter(FeSaveLoad *s, int prev)                                 /* 0x7d460 */
{
    s->prev = prev;
    s->next = FE_STAY;
    s->message = SL_MSG_NONE;
    s->blocked = 0;
    s->sfx = 0;
    if (fe_hooks.music_resume) fe_hooks.music_resume();
    savegame_read_all();
    save_list(s);
    s->fade.rate = SL_FADE_RATE;
    fe_fader_in(&s->fade);
    s->fade.r = s->fade.g = s->fade.b = 0;
}

static int write_slot(int slot)
{
    uint32_t t[2] = { 0, 0 };
    if (fe_hooks.clock) fe_hooks.clock(t);
    gcfg_save_slot(slot);
    gcfg_set_save_game_time(slot, t[0], t[1]);
    return savegame_write(slot);
}

int fe_save_tick(FeSaveLoad *s, const FeInput *in)                          /* 0x7d8d0 */
{
    if ((in->released & FE_BIT(FE_BTN_D)) || !in->connected) s->blocked = 0;
    fe_fader_tick(&s->fade, in->dt);
    if (s->fade.state == 2 && !s->blocked) {
        if (s->message != SL_MSG_NONE) {
            if (in->accept) {
                if (s->message == SL_MSG_SAVED) {
                    s->next = fe_after_save(s->prev, 1);
                    music_pause();
                    fe_fader_out(&s->fade);
                } else {
                    s->message = SL_MSG_NONE;
                    s->step = SL_LIST;
                }
            }
        } else if (s->step == SL_LIST) {
            if (list_moves(s, in)) {
            } else if (in->pressed & FE_BIT(FE_BTN_D)) {
                sfx(0xa94, 0.0f);
                s->blocked = 1;
            } else if (in->back) {
                sfx(0xa91, 0.0f);
                s->next = fe_after_save(s->prev, 0);
                music_pause();
                fe_fader_out(&s->fade);
            } else if (in->accept) {
                sfx(0xa99, -1.0f);
                s->sfx = sfx(0xa9a, 1.0f);
                s->step = SL_CONFIRM;
                fe_dialog_yes_no(&s->yesno, &s->yesno_title);
                s->yesno_title = slot_used(s->slot_of_row[s->row]) ? 0x43 : 0x3e;
                fe_menu_set(&s->yesno, 1);
            }
        } else if (s->step == SL_CONFIRM) {
            if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) fe_menu_prev(&s->yesno);
            else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) fe_menu_next(&s->yesno);
            else if (in->back) s->step = SL_LIST;
            else if (in->accept) {
                if (s->yesno.current == 0) {
                    int slot = s->slot_of_row[s->row];
                    s->message = write_slot(slot) == SAVE_OK ? SL_MSG_SAVED : SL_MSG_FAILED;
                    if (s->message == SL_MSG_SAVED) fe_last_slot = slot;
                } else {
                    s->step = SL_LIST;
                }
            } else goto draw;
            sfx(0xbb6, 0.0f);
        }
    } else if (s->fade.state == 0) {
        if (s->next == FE_STAY) fe_fader_in(&s->fade);
        else if (leave(s, 0)) return 1;
    }
draw:
    if (fe_hooks.draw) fe_hooks.draw(FE_SAVE, s);
    return 0;
}
