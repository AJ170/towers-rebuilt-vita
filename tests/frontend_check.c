/* The front end's screens driven by a pretend pad (src/game/frontend).
 *
 *   frontend_check <empty folder for save files>
 *
 * Walks the menu flow the way a player would - press start, the main menu, a new game's
 * difficulty, the map (unlocks, moving, the character select, starting a level), the shop
 * (the level-up show, buying a move, Continue, the save question), the save screen (writing a
 * slot file), the load screen (reading it back), the options - and checks each screen's
 * decisions: where it goes next and what it wrote to the game's data. Prints one line per
 * check and "N failed" at the end; exit 1 if any failed.
 */
#include "platform.h"
#include "frontend/frontend.h"
#include "frontend/cheats.h"
#include "player/player.h"
#include "world/gamedata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the pad button of a game button as main.c's map would have it (the game's configuration 0, then the options' buttons) */
static int test_pad_of(int g)
{
    static const int8_t game[18] = { 4, 5, 2, 3, -1, 7, 6, 13, 11, 12, -1, 16, 14, -1, -1, 0, 1, 8 };
    for (int i = 0; i < FE_CONTROLS; i++) if (fe_controls[i].game == g && fe_settings.buttons[i]) return fe_settings.buttons[i] - 1;
    return g >= 0 && g < 18 ? game[g] : -1;
}

static int failed, checks;
static void check(int ok, const char *what)
{
    checks++;
    if (!ok) failed++;
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
}

/* the screens not ported here: a level "plays" until told to stop */
static int other_entered[32], play_result;
static int other(int screen, int prev, const FeInput *in, int entering)
{
    (void)prev; (void)in;
    if (entering) { other_entered[screen & 31]++; return 0; }
    return screen == FE_PLAY ? play_result : 0;
}

static int sounds, last_sound;
static int sfx(int id, float pan) { (void)pan; sounds++; last_sound = id; return sounds; }
static int films;
static char last_film[32];
static void fmv(const char *name) { films++; snprintf(last_film, sizeof last_film, "%s", name); }
static int scroll_left;
static float scroll_speed;
static int scroll(float dt, float speed) { (void)dt; scroll_speed = speed; return --scroll_left > 0; }
static int restored_hp, restored_arrows;
static void restore(int hp, int arrows) { restored_hp = hp; restored_arrows = arrows; }

static FeInput frame(uint32_t pressed)
{
    FeInput in;
    memset(&in, 0, sizeof in);
    in.pressed = in.repeat = pressed;
    in.accept = (pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
    in.back = (pressed & FE_BIT(FE_BTN_B)) != 0;
    in.any = pressed != 0;
    in.connected = 1;
    in.dt = 1.0f / 30;
    return in;
}

/* idle frames until the current screen takes input (its fade shown) or the screen changes */
static void settle(void)
{
    int s = fe_game.screen;
    for (int i = 0; i < 200; i++) {
        FeInput in = frame(0);
        fe_tick(&in);
        if (fe_game.screen != s) return;
        const FeFader *f = s == FE_MAIN_MENU ? &fe_game.main_menu.fade : s == FE_LEVEL_SELECT ? &fe_game.level_select.fade
                         : s == FE_BUY ? &fe_game.buy.fade : s == FE_OPTIONS ? &fe_game.options.fade
                         : s == FE_LOAD ? &fe_game.load.fade : s == FE_SAVE ? &fe_game.save.fade
                         : s == FE_END_MISSION ? &fe_game.results.fade : s == FE_CREDITS ? &fe_game.credits.fade
                         : s == FE_STILLS ? &fe_game.stills.fade : NULL;
        if (!f || (f->state == 2 && (s != FE_BUY || (fe_game.buy.level_up <= 0 && fe_game.buy.level_up2 <= 0)))) return;
    }
}
static int language_taken = -1;
static void took_language(int i) { language_taken = i; }
static int one(void) { return 1; }
static void press(int button) { FeInput in = frame(FE_BIT(button)); fe_tick(&in); settle(); }
static void go_to(int screen, int prev)
{
    fe_game.screen = screen;
    switch (screen) {
    case FE_LEVEL_SELECT: fe_levelselect_enter(&fe_game.level_select, prev); break;
    case FE_BUY: fe_buy_enter(&fe_game.buy, prev); break;
    case FE_SAVE: fe_save_enter(&fe_game.save, prev); break;
    case FE_LOAD: fe_load_enter(&fe_game.load, prev); break;
    case FE_OPTIONS: fe_options_enter(&fe_game.options, prev); break;
    }
    settle();
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: frontend_check <empty folder>\n"); return 2; }
    plat_set_save_root(argv[1]);
    for (int i = 0; i < SAVE_SLOTS; i++) savegame_delete(i);
    fe_hooks.sfx = sfx;
    fe_hooks.play_fmv = fmv;

    /* ---- start-up: the language, the legal page, then a first start goes into the prologue ---- */
    fe_language_count = 3;
    fe_start(FE_STARTUP);
    check(fe_game.startup.step == SU_LANGUAGE, "three languages on the disc: asked first");
    { FeInput in = frame(FE_BIT(FE_BTN_DOWN)); fe_tick(&in); }
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_tick(&in); }
    check(fe_language == 1 && fe_settings.subtitles == 1, "the second language: chosen, subtitles on");
    for (int i = 0; i < 2000 && fe_game.screen == FE_STARTUP; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(fe_game.screen == FE_PLAY && gcfg_mission_file == 0 && films == 0,
          "no saved game: no publisher films, straight into a new game's prologue");
    fe_settings.subtitles = 0;
    fe_language = 0;
    fe_language_count = 1;
    fe_other = other;

    /* ---- the title: press start, the main menu ---- */
    fe_start(FE_STARTUP);
    fe_game.screen = FE_MAIN_MENU;
    fe_mainmenu_enter(&fe_game.main_menu, FE_STARTUP);
    settle();
    check(fe_game.main_menu.state == MM_PRESS_START, "from the legal screens: \"press start\"");
    press(FE_BTN_START);
    check(fe_game.main_menu.state == MM_MENU && fe_game.main_menu.item == MM_NEW_GAME, "start: the menu, New Game chosen");
    press(FE_BTN_UP);
    check(fe_game.main_menu.item == 0 && last_sound == 0xa95, "up from New Game: nothing, the \"can't\" sound");
    press(FE_BTN_DOWN); press(FE_BTN_DOWN); press(FE_BTN_DOWN); press(FE_BTN_DOWN);
    check(fe_game.main_menu.item == MM_VERSUS_ITEM, "down four times: Versus (the port's row)");
    press(FE_BTN_DOWN);
    check(fe_game.main_menu.item == MM_COOP_ITEM, "down once more: Co-op (the port's row, the last)");
    press(FE_BTN_DOWN);
    check(fe_game.main_menu.item == MM_COOP_ITEM && last_sound == 0xa95, "down from Co-op: nothing, the \"can't\" sound");
    press(FE_BTN_UP); press(FE_BTN_UP); press(FE_BTN_UP); press(FE_BTN_UP); press(FE_BTN_UP);
    for (int i = 0; i < 31 * 30 && fe_game.main_menu.state == MM_MENU; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(fe_game.main_menu.state == MM_PRESS_START, "30 s without a press: the attract film, then \"press start\"");
    settle();
    press(FE_BTN_START);
    press(FE_BTN_A);
    check(fe_game.main_menu.state == MM_DIFFICULTY && fe_game.main_menu.difficulty == 1, "New Game: the difficulty, Normal chosen");
    press(FE_BTN_B);
    check(fe_game.main_menu.state == MM_MENU, "B on the difficulty: back to the menu");
    press(FE_BTN_A);
    press(FE_BTN_RIGHT); press(FE_BTN_RIGHT);
    check(fe_game.main_menu.difficulty == 3, "right twice: Hard, then the port's Impossible");
    press(FE_BTN_RIGHT);
    check(fe_game.main_menu.difficulty == 3, "right again: no further");
    press(FE_BTN_LEFT);         /* (Hard, as the checks below expect) */
    game_config.mission_complete[0][3] = 1;
    press(FE_BTN_A);
    check(fe_game.screen == FE_PLAY && other_entered[FE_PLAY] == 1, "Hard chosen: the first level starts");
    check(gcfg_difficulty() == 2 && gcfg_mission_file == 0 && game_config.mission_complete[0][3] == 0,
          "a new game: Hard kept, mission file 0 (the prologue), the old progress gone");

    /* ---- the map ---- */
    /* (the prologue gives Aragorn every move; start the rest from a game past it) */
    gcfg_set_mission_file(1);
    gcfg_init_curr_game_data();
    game_config.mission_complete[0][0] = game_config.mission_complete[0][1] = 1;
    game_config.mission_complete[1][2] = 1;
    check(ls_item_unlocked(3) && !ls_item_unlocked(4), "missions 0-2 done: mission 3 open, 4 not");
    check(ls_highest_unlocked() == 3 && ls_character_count() == 3, "the highest open mission 3; three heroes on offer");
    check(!ls_item_unlocked(12) && !ls_item_unlocked(22) && !ls_item_unlocked(27), "the secret hero, the towers and the codes shut");
    go_to(FE_LEVEL_SELECT, FE_PLAY);
    FeLevelSelect *ls = &fe_game.level_select;
    check(ls->item == 3 && ls->mission == 3 && ls->step == LS_MAP, "the map opens on the highest open mission");
    press(FE_BTN_LEFT);
    check(ls->item == 2 && ls->mission == 2, "left: mission 2");
    press(FE_BTN_RIGHT);
    press(FE_BTN_DOWN);
    check(ls->item == 18 && ls->mission == -1, "down from 3: its gallery (no mission)");
    press(FE_BTN_UP);
    press(FE_BTN_A);
    check(ls->step == LS_CHARACTER && ls->next == FE_STAY, "A on mission 3: the character select");
    check(gcfg_mission_file == 3, "the mission file set for mission 3");
    press(FE_BTN_RIGHT);
    check(ls->character == 1, "right: Legolas");
    press(FE_BTN_RIGHT); press(FE_BTN_RIGHT);
    check(ls->character == 0, "right twice more: round to Aragorn (three heroes)");
    press(FE_BTN_LEFT);
    check(ls->character == 2, "left: Gimli");
    press(FE_BTN_A);
    check(ls->step == LS_CONFIRM_YES && gcfg_hero() == 3, "A: \"start?\" asked, Gimli set");
    press(FE_BTN_LEFT);
    check(ls->step == LS_CONFIRM_NO, "left: No");
    press(FE_BTN_A);
    check(ls->step == LS_MAP, "No: back to the map");
    press(FE_BTN_A); press(FE_BTN_A); press(FE_BTN_A);
    check(fe_game.screen == FE_PLAY && gcfg_hero() == 3 && gcfg_mission_file == 3, "Yes: mission 3 starts with Gimli");

    /* ---- the shop after a level ---- */
    gcfg_set_hero(1);
    game_config.stats[0].level = 3;
    game_config.stats[0].pre_mission_level = 2;
    gcfg_begin_buying(1);
    game_config.spendable = 4500;
    go_to(FE_BUY, FE_END_MISSION);
    FeBuy *b = &fe_game.buy;
    check(b->tab == 2 && b->in_list, "level 3 reached this time: the third tab shown opening, then its list");
    const ShopEntry *e = shop_entry(2, 0);
    check(e->cost == 4000 && shop_requirements_met(2, 0) && shop_affordable(2, 0) && !shop_owned(2, 0),
          "the tab's first move: 4000 points, open, affordable");
    check(!shop_requirements_met(2, 1), "the second needs a move Aragorn hasn't got");
    press(FE_BTN_DOWN);
    press(FE_BTN_A);
    check(b->dialog == BUY_DLG_LOCKED, "A on it: \"not yet\"");
    press(FE_BTN_A);
    press(FE_BTN_UP);
    press(FE_BTN_A);
    check(b->dialog == BUY_DLG_CONFIRM && b->yesno.current == 1, "A on the first: \"buy?\", No chosen");
    press(FE_BTN_UP);
    press(FE_BTN_A);
    check(shop_owned(2, 0) && game_config.spendable == 500 && b->dialog == BUY_DLG_NONE, "Yes: the move owned, 4000 spent");
    check(b->costs.entry[0] == 0xcf && b->list.color[0] == 0xffd2d2d2u, "its row now \"owned\"");
    press(FE_BTN_DOWN);
    press(FE_BTN_A);
    check(b->dialog == BUY_DLG_LOCKED || b->dialog == BUY_DLG_NO_POINTS, "500 points left: the next can't be bought");
    press(FE_BTN_A);
    for (int i = 0; i < 8 && b->in_list; i++) press(FE_BTN_DOWN);
    check(!b->in_list && b->focus == BUY_CONTINUE, "down past the list: Continue");
    press(FE_BTN_A);
    check(b->dialog == BUY_DLG_CONFIRM && b->dialog_text == 0x44, "Continue: asked first");
    press(FE_BTN_UP); press(FE_BTN_A);
    check(b->dialog == BUY_DLG_SAVE && game_config.abilities[0].committed[e->ability], "Yes: the moves kept (committed), the save question");
    press(FE_BTN_A);
    check(fe_game.screen == FE_SAVE, "save? Yes: the save screen");

    /* ---- save into slot 2, then load it ---- */
    FeSaveLoad *sv = &fe_game.save;
    settle();
    check(sv->rows == SL_ROWS && sv->row == 0, "ten slots offered");
    press(FE_BTN_DOWN); press(FE_BTN_DOWN);
    press(FE_BTN_A);
    check(sv->step == SL_CONFIRM && sv->yesno_title == 0x3e, "slot 2 (empty): \"save here?\"");
    press(FE_BTN_UP); press(FE_BTN_A);
    check(sv->message == SL_MSG_SAVED, "saved");
    size_t len = 0;
    void *data = plat_save_read("SLOT2.SAV", &len);
    check(data && len == 16 + SAVE_SLOT_SIZE + 4, "SLOT2.SAV written");
    free(data);
    press(FE_BTN_A);
    check(fe_game.screen == FE_LEVEL_SELECT, "after saving from the shop: the map");
    gcfg_init_curr_game_data();
    check(!shop_owned(2, 0) || gcfg_hero() != 1, "(a new game: the move gone)");
    go_to(FE_LOAD, FE_MAIN_MENU);
    FeSaveLoad *ld = &fe_game.load;
    check(ld->rows == 1 && ld->slot_of_row[0] == 2 && ld->message == SL_MSG_NONE, "Load lists the one saved game (slot 2)");
    press(FE_BTN_A);
    check(fe_game.screen == FE_LEVEL_SELECT && game_config.abilities[0].has[e->ability], "loaded: the move back, to the map");

    memset(&game_config.stats[0].meter, 0, sizeof game_config.stats[0].meter);
    gcfg_construct();
    gcfg_load_slot(2);
    check(game_config.stats[0].meter.perfect_duration == 10.0f, "a loaded game has its skill meter");

    /* ---- the options ---- */
    go_to(FE_OPTIONS, FE_LEVEL_SELECT);
    FeOptions *o = &fe_game.options;
    fe_settings.music = 1.0f;
    press(FE_BTN_LEFT);
    check(fe_settings.music > 0.89f && fe_settings.music < 0.91f && last_sound == 0xa97, "music left: 0.9");
    press(FE_BTN_RIGHT); press(FE_BTN_RIGHT);
    check(fe_settings.music == 1.0f && last_sound == 0xa95, "right at the top: 1, the \"can't\" sound");
    for (int i = 0; i < 5; i++) press(FE_BTN_DOWN);
    check(o->row == OPT_DIFFICULTY, "down to the difficulty");
    uint8_t d = gcfg_difficulty();
    press(FE_BTN_LEFT);
    check(gcfg_difficulty() == (d ? d - 1 : 0), "left: easier");
    press(FE_BTN_B);
    check(fe_game.screen == FE_LEVEL_SELECT, "B: back to the map");


    /* ---- the port's cheats in the options ---- */
    cheats_menu = 1;
    go_to(FE_OPTIONS, FE_LEVEL_SELECT);
    for (int i = 0; i < 2; i++) press(FE_BTN_DOWN);
    press(FE_BTN_LEFT);
    check(o->row == OPT_SOUND_MODE && fe_settings.voices > 0.69f && fe_settings.voices < 0.71f, "the voices' volume in the sound's row: left, 0.7");
    for (int i = 0; i < 2; i++) press(FE_BTN_DOWN);
    check(o->row == OPT_VIBRATION, "down twice more: the extras");
    press(FE_BTN_A);
    check(o->cheats == 1 && !cheats_row_on(0, 0), "A on the vibration's row: the cheats' list");
    press(FE_BTN_A);
    check(cheats_row_on(0, 0) == 1, "A: the first one on");
    press(FE_BTN_UP);
    check(o->cheat_row == CHEAT_SWITCHES - 1, "up from the first: the last switch (no level: no others)");
    press(FE_BTN_DOWN); press(FE_BTN_A);
    check(cheats_row_on(0, 0) == 0, "A again: off");
    press(FE_BTN_UP); press(FE_BTN_A);
    check(fe_settings.replay == 1 && cheats_row_on(CHEAT_SWITCHES - 1, 0) == 1 && cheats_row_on(CHEAT_SWITCHES - 1, 1) == 1, "the last switch: finished levels again");
    press(FE_BTN_B);
    check(!o->cheats && fe_game.screen == FE_OPTIONS, "B: the list closed");
    press(FE_BTN_B);
    check(fe_game.screen == FE_LEVEL_SELECT, "B: back to the map");
    cheats_menu = 0;
    {
        static GameConfig was;
        was = game_config;
        FeLevelSelect t = fe_game.level_select;
        gcfg_init_curr_game_data();
        gcfg_set_mission_complete(0, 1, 1);
        for (int on = 0; on < 2; on++) for (int done = 0; done < 2; done++) {
            fe_settings.replay = (uint8_t)on;
            gcfg_set_mission_complete(1, done, 1);
            t.item = t.mission = 1;
            t.chosen = 0;
            t.next = FE_STAY;
            ls_navigate(&t, FE_BTN_A);
            check(t.chosen == (on && done), on && done ? "done and the switch on: Weathertop again" : "not done or the switch off: not");
        }
        static GameConfig before;
        stats_increment_experience(gcfg_stats(1), 5000.0f);
        gcfg_stats(1)->experience = 4000;
        abil_give_cheat(&game_config.abilities[0], 7);
        before = game_config;
        for (int guard = 1; guard >= 0; guard--) {
            int moves = 0, same = 0;
            game_config = before;
            t.item = t.mission = 0;
            t.chosen = 0;
            ls_navigate(&t, FE_BTN_A);
            for (int i = 0; i < ABILITY_COUNT; i++) moves += abil_has(&game_config.abilities[0], i) != abil_has(&before.abilities[0], i);
            check(t.chosen && gcfg_hero() == 1 && moves > 0, "the prologue again: with Isildur's moves");
            gcfg_set_mission_file(1);
            gcfg_prologue_again = (uint8_t)guard;
            gcfg_commit(1, 1);
            for (int i = 0; i < ABILITY_COUNT; i++) same += abil_has(&game_config.abilities[0], i) == abil_has(&before.abilities[0], i);
            int kept = gcfg_stats(1)->experience >= 4000 && same == ABILITY_COUNT;
            check(kept == guard, guard ? "after it: Aragorn has his experience and his moves" : "(without the guard he would not)");
        }
        fe_settings.replay = 0;
        gcfg_prologue_again = 0;
        game_config = was;
    }

    /* ---- start-up again, with a saved game: the films, then the main menu ---- */
    int films_before = films;
    fe_start(FE_STARTUP);
    check(fe_game.startup.step == SU_MEMORY, "one language: not asked");
    for (int i = 0; i < 2000 && fe_game.screen == FE_STARTUP; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(fe_game.screen == FE_MAIN_MENU && films == films_before + 1 && !strcmp(last_film, "logos"),
          "a saved game exists: the \"logos\" film, then the main menu");

    /* ---- the port's title with the languages, and the films' list ---- */
    fe_title_languages = 5;
    fe_title_language = 0;
    fe_hooks.language = took_language;
    fe_game.screen = FE_MAIN_MENU;
    fe_mainmenu_enter(&fe_game.main_menu, FE_STARTUP);
    settle();
    check(fe_game.main_menu.state == MM_PRESS_START, "the title");
    press(FE_BTN_RIGHT); press(FE_BTN_RIGHT);
    { FeInput in = frame(FE_BIT(FE_BTN_A)); in.accept = 1; fe_tick(&in); }
    for (int i = 0; i < 200 && fe_game.main_menu.state != MM_MENU; i++) { FeInput in = frame(0); fe_tick(&in); }
    settle();
    check(fe_game.main_menu.state == MM_MENU && fe_title_language == 2 && language_taken == 2, "right twice and A: the third language, then the list");
    { FeInput in = frame(FE_BIT(FE_BTN_B)); in.back = 1; fe_tick(&in); }
    for (int i = 0; i < 200 && fe_game.main_menu.state != MM_PRESS_START; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(fe_game.main_menu.state == MM_PRESS_START && fe_game.main_menu.language == 2, "B on the list: the title again, the same language marked");
    fe_title_languages = 0;
    cheats_menu = 1;
    fe_hooks.viewer_count = one;
    go_to(FE_OPTIONS, FE_LEVEL_SELECT);
    for (int i = 0; i < 4; i++) press(FE_BTN_DOWN);
    for (int i = 0; i < 3; i++) press(FE_BTN_RIGHT);
    press(FE_BTN_A);
    check(o->extra == 3 && o->films, "the extras' fourth: the films' list");
    films_before = films;
    press(FE_BTN_UP); press(FE_BTN_A);
    check(o->film == fe_film_count - 1 && films == films_before + 1 && !strcmp(last_film, fe_films[fe_film_count - 1].name), "up from the first: the last, A plays it");
    press(FE_BTN_B);
    check(!o->films && fe_game.screen == FE_OPTIONS, "B: the list closed");
    {   /* the controls' page: the fifth; the speed attack given Square takes Parry's place, Parry gets Cross */
        press(FE_BTN_RIGHT);
        press(FE_BTN_A);
        check(o->extra == 4 && o->controls, "the extras' fifth: the controls");
        fe_hooks.pad_of = test_pad_of;
        memset(fe_settings.buttons, 0, sizeof fe_settings.buttons);
        press(FE_BTN_A);
        check(o->control_wait, "A: the speed attack waits for a button");
        { FeInput in = frame(1u << 13); fe_tick(&in); fe_tick(&in); }
        check(!o->control_wait && fe_settings.buttons[0] == 14 && fe_settings.buttons[3] == 13, "Square: the speed attack's, Parry has Cross");
        for (int i = 0; i < FE_ROW_RIGHT; i++) press(FE_BTN_DOWN);
        press(FE_BTN_A);
        check(fe_settings.stick_attacks == 1, "the right stick's row, A: the attacks of the Xbox");
        press(FE_BTN_RIGHT);
        check(fe_settings.stick_attacks == 0, "right: the camera again");
        press(FE_BTN_UP);
        press(FE_BTN_A);
        check(!o->control_wait && fe_settings.stick_attacks == 0, "the left stick's row: shown only");
        for (int i = FE_ROW_LEFT; i < FE_ROW_DEFAULT; i++) press(FE_BTN_DOWN);
        check(o->control_row == FE_ROW_DEFAULT, "down past Start and Select: the last row");
        press(FE_BTN_A);
        check(!fe_settings.buttons[0] && !fe_settings.buttons[3], "the last row: the game's own again");
        press(FE_BTN_B);
        check(!o->controls, "B: the page closed");
        fe_hooks.pad_of = NULL;
    }
    press(FE_BTN_B);
    fe_hooks.viewer_count = NULL;
    cheats_menu = 0;

    /* ---- the results after a level ---- */
    gcfg_set_hero(2);
    gcfg_set_mission_file(5);
    PlayerStats *ps = gcfg_stats(2);
    ps->pre_mission_level = 1;
    ps->level = 2;
    ps->mission_experience = 2500.0f;
    ps->enemies_killed = 30;
    ps->grade_count[0] = 5; ps->grade_count[1] = 10; ps->grade_count[2] = 10; ps->grade_count[3] = 5;
    int banked = ps->experience;
    fe_game.screen = FE_END_MISSION;
    fe_results_enter(&fe_game.results, FE_PLAY);
    FeResults *rs = &fe_game.results;
    check(ps->level == 1 && ps->mission_experience == 0.0f && rs->mission_xp == 2500 && rs->killed == 30,
          "results: the level's 2500 experience taken back, to be counted out");
    for (int i = 0; i < 3000 && !rs->done; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(rs->done && rs->xp_given == 2500.0f && (int)ps->mission_experience == 2500, "counted: all 2500 given back");
    check(ps->experience == banked && rs->shown[0] >= 5.0f && rs->shown[3] >= 5.0f, "every grade's kills counted");
    { FeInput in = frame(FE_BIT(FE_BTN_LEFT)); fe_tick(&in); }
    check(rs->choice == RS_REPLAY, "left: Replay");
    { FeInput in = frame(FE_BIT(FE_BTN_RIGHT)); fe_tick(&in); }
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_tick(&in); }
    settle();
    check(fe_game.screen == FE_BUY, "Continue: the shop");

    /* the prologue the first time: the moves kept, "save?", No -> Weathertop with Aragorn */
    gcfg_set_hero(1);
    gcfg_set_mission_file(1);
    game_config.mission_complete[0][1] = 0;
    gcfg_stats(1)->enemies_killed = 0;
    for (int g = 0; g < 4; g++) gcfg_stats(1)->grade_count[g] = 0;
    fe_game.screen = FE_END_MISSION;
    fe_results_enter(rs, FE_PLAY);
    for (int i = 0; i < 3000 && !rs->done; i++) { FeInput in = frame(0); fe_tick(&in); }
    settle();
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_tick(&in); }
    check(rs->dialog == RS_DLG_SAVE && rs->next == FE_SAVE, "after the prologue: \"save?\"");
    { FeInput in = frame(FE_BIT(FE_BTN_DOWN)); fe_tick(&in); }
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_tick(&in); }
    settle();
    check(fe_game.screen == FE_PLAY && gcfg_hero() == 1 && gcfg_mission_file == 1, "No: straight on to Weathertop with Aragorn");


    /* ---- the credits ---- */
    fe_hooks.credits_scroll = scroll;
    scroll_left = 100000;
    fe_game.screen = FE_CREDITS;
    fe_credits_enter(&fe_game.credits, FE_MAIN_MENU);
    settle();
    { FeInput in = frame(0); in.held = FE_BIT(FE_BTN_DOWN); fe_tick(&in); }
    check(scroll_speed == 2.0f && fe_game.credits.speed == 8.0f, "credits: Down held speeds the scroll up");
    { FeInput in = frame(0); in.released = FE_BIT(FE_BTN_DOWN); fe_tick(&in); }
    check(fe_game.credits.speed == 2.0f, "let go: the usual speed");
    scroll_left = 3;
    for (int i = 0; i < 300 && fe_game.screen == FE_CREDITS; i++) { FeInput in = frame(0); fe_tick(&in); }
    check(fe_game.screen == FE_MAIN_MENU, "the end of the credits: back to the main menu (where they were opened)");

    /* ---- a gallery from the map ---- */
    gcfg_set_stills_index(2);
    fe_game.screen = FE_STILLS;
    fe_stills_enter(&fe_game.stills, FE_LEVEL_SELECT);
    settle();
    check(fe_game.stills.gallery == 2 && fe_game.stills.picture == 0, "the third gallery, its first picture");
    press(FE_BTN_LEFT);
    check(fe_game.stills.picture == 0 && last_sound == 0xa95, "left on the first: nothing");
    for (int i = 0; i < 12; i++) press(FE_BTN_RIGHT);
    check(fe_game.stills.picture == 9, "right: up to the tenth and no further");
    press(FE_BTN_B);
    settle();
    check(fe_game.screen == FE_LEVEL_SELECT, "B: back to the map");

    /* ---- in a level: the pause, quitting, dying, the level's end ---- */
    FePlay pl;
    memset(&pl, 0, sizeof pl);
    fe_menu_init(&pl.menu); fe_menu_init(&pl.quit); fe_menu_init(&pl.death);
    gcfg_set_mission_file(5);
    game_config.mission_complete[0][1] = 1;
    fe_play_enter(&pl);
    { FeInput in = frame(0); for (int i = 0; i < 20; i++) fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    { FeInput in = frame(FE_BIT(FE_BTN_START)); fe_play_frame(&pl, &in, PLAY_GOING, 1); }
    check(!pl.paused, "Start during a cut scene: no pause");
    { FeInput in = frame(FE_BIT(FE_BTN_START)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(pl.paused && pl.menu_up && pl.menu.count == 3, "Start: paused, Options / Quit / Upgrades");
    { FeInput in = frame(FE_BIT(FE_BTN_DOWN)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(pl.confirm && pl.quit.current == 1, "Quit: \"quit?\", No first");
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(!pl.confirm && pl.menu_up, "No: back to the list");
    { FeInput in = frame(FE_BIT(FE_BTN_B)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(!pl.paused, "B: the game goes on");
    { FeInput in = frame(0); in.connected = 0; fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(pl.paused, "the pad pulled out: paused");
    { FeInput in = frame(0); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(!pl.paused, "the pad back: the game goes on");
    { FeInput in = frame(FE_BIT(FE_BTN_START)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    { FeInput in = frame(FE_BIT(FE_BTN_DOWN)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    { FeInput in = frame(FE_BIT(FE_BTN_A)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    { FeInput in = frame(FE_BIT(FE_BTN_UP)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    int left = 0;
    { FeInput in = frame(FE_BIT(FE_BTN_A)); left = fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    for (int i = 0; i < 100 && !left; i++) { FeInput in = frame(0); left = fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(left && pl.next == FE_LEVEL_SELECT, "Quit, Yes: the level fades out, to the map");

    fe_play_enter(&pl);
    { FeInput in = frame(0); left = fe_play_frame(&pl, &in, PLAY_WON, 0); }
    check(left && pl.next == FE_END_MISSION && gcfg_mission_file == 6, "won: the next mission file, the results");
    gcfg_set_mission_file(0xc);
    fe_play_enter(&pl);
    { FeInput in = frame(0); left = fe_play_frame(&pl, &in, PLAY_WON, 0); }
    check(left && pl.next == FE_PLAY && gcfg_mission_file == 0xd, "won mission file 12: straight on to 13");
    gcfg_set_mission_file(4);
    fe_play_enter(&pl);
    gcfg_respawn_data.v[0] = 2;
    { FeInput in = frame(0); left = fe_play_frame(&pl, &in, PLAY_DIED, 0); }
    check(!left && pl.dead && pl.death.entry[0] == 0x9c, "died after a checkpoint: \"restart from the checkpoint\"");
    { FeInput in = frame(FE_BIT(FE_BTN_A)); left = fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(left && pl.next == FE_PLAY && gcfg_mission_file == 4, "restart: the same level again");
    fe_play_enter(&pl);
    { FeInput in = frame(FE_BIT(FE_BTN_START)); fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    fe_cheat_level_end = 1;
    { FeInput in = frame(0); left = fe_play_frame(&pl, &in, PLAY_GOING, 0); }
    check(!left && !fe_cheat_level_end && gcfg_mission_file == 4,
          "the skip-level flag without a code typed: nothing (ClCheatCodes::tick clears it)");
    fe_cheat_level_end = 0;

    /* ---- typing a cheat code on the pause (the built-in pad; a made-up code list in a
     * made-up .xbe: code 0 Up Up Down Down = infinite missiles, the rest never) ---- */
    {
        static uint8_t xbe[0x400 + CHEAT_CODES * 0x18];
        memset(xbe, 0, sizeof xbe);
        memcpy(xbe, "XBEH", 4);
        uint32_t hdr[] = { 0x10000u, 1u, 0x10200u };
        memcpy(xbe + 0x104, &hdr[0], 4);
        memcpy(xbe + 0x11c, &hdr[1], 4);
        memcpy(xbe + 0x120, &hdr[2], 4);
        uint32_t sec[5] = { 0, 0x1b13d0u, CHEAT_CODES * 0x18u, 0x400u, CHEAT_CODES * 0x18u };
        memcpy(xbe + 0x200, sec, sizeof sec);
        for (int c = 0; c < CHEAT_CODES; c++) {
            int32_t r[6] = { FE_BTN_X, FE_BTN_X, FE_BTN_X, FE_BTN_X, CHEAT_FX_DEVASTATING, 1 };
            if (c == 0) { int32_t r0[6] = { FE_BTN_UP, FE_BTN_UP, FE_BTN_DOWN, FE_BTN_DOWN, CHEAT_FX_INF_MISSILES, 0 }; memcpy(r, r0, sizeof r); }
            memcpy(xbe + 0x400 + 0x18 * c, r, sizeof r);
        }
        check(cheats_load_xbe(xbe, sizeof xbe), "the cheat list read from an .xbe");
        uint32_t trig = FE_BIT(FE_BTN_LTRIG) | FE_BIT(FE_BTN_BLACK);
        static const uint32_t keys[4] = { FE_BIT(FE_BTN_UP), FE_BIT(FE_BTN_UP), FE_BIT(FE_BTN_DOWN), FE_BIT(FE_BTN_DOWN) };
        fe_play_enter(&pl);
        { FeInput in = frame(FE_BIT(FE_BTN_START)); in.held = in.pressed; fe_play_frame(&pl, &in, PLAY_GOING, 0); }
        int was = player.infinite_missiles, menu_moved = 0;
        for (int k = 0; k < 4; k++) {
            FeInput in = frame(keys[k]);
            in.held = trig | keys[k];
            fe_play_frame(&pl, &in, PLAY_GOING, 0);
            menu_moved |= pl.menu.current != 0;
            in = frame(0);
            in.held = trig;
            fe_play_frame(&pl, &in, PLAY_GOING, 0);
        }
        check(player.infinite_missiles == !was && !menu_moved && pl.paused,
              "Up Up Down Down with the triggers held: the code's effect, the menu not moved");
        /* the triggers count as used after a code: one more Up Up Down Down does nothing until
         * they are let go */
        for (int k = 0; k < 4; k++) {
            FeInput in = frame(keys[k]);
            in.held = trig | keys[k];
            fe_play_frame(&pl, &in, PLAY_GOING, 0);
            in = frame(0); in.held = trig;
            fe_play_frame(&pl, &in, PLAY_GOING, 0);
        }
        check(player.infinite_missiles == !was && cheat_entry_index == 0, "a second code needs the triggers pressed again");
        play_pause_close(&pl);
    }


    /* ---- entering and leaving a level ---- */
    fe_hooks.player_restore = restore;
    check(!strcmp(fe_level_bundle(1), "worlds\\01WEAT1") && !strcmp(fe_level_intro_film(1), "wea1_2") &&
          fe_level_outro_film(6) == NULL, "mission file 1 is Weathertop, its film first; 6 has no ending film");
    FeLevelStart ls0;
    gcfg_set_hero(3);
    gcfg_set_mission_file(4);
    gcfg_clear_respawn();
    fe_play_enter(&pl);
    fe_level_begin(&pl, &ls0);
    check(!ls0.from_checkpoint && !strcmp(ls0.intro, "hal2_1") && !strcmp(ls0.outro, "amo1_3"),
          "a fresh start: the level's films before and after");
    RespawnData rd = { { 3, 140, 25, 1200, 5000, 40, 60, 7, 8, 9, 10, 0 } };
    gcfg_set_respawn(&rd);
    PlayerStats *g3 = gcfg_stats(3);
    float xp_before = g3->mission_experience;
    fe_level_begin(&pl, &ls0);
    fe_level_restore();
    check(ls0.from_checkpoint && ls0.intro == NULL, "from a checkpoint: no film first");
    check(restored_hp == 140 && restored_arrows == 25 && g3->mission_experience == xp_before + 1200.0f &&
          g3->enemies_killed == 40 && g3->grade_count[0] == 7 && g3->grade_count[3] == 10,
          "the checkpoint's health, arrows, experience and kills given back");
    pl.next = FE_OPTIONS;
    fe_level_end(&pl, &ls0);
    check(gcfg_respawn_data.v[0] == 3, "off to Options: the checkpoint kept");
    pl.restart = 0;
    pl.next = FE_PLAY;
    fe_level_end(&pl, &ls0);
    check(gcfg_respawn_data.v[0] == 3, "a restart after dying: the checkpoint kept");
    int films_was = films;
    pl.restart = 1;
    pl.next = FE_END_MISSION;
    fe_level_end(&pl, &ls0);
    check(films == films_was + 1 && !strcmp(last_film, "amo1_3") && gcfg_respawn_data.v[0] == 0,
          "on to the results: the ending film, the checkpoint cleared");

    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
