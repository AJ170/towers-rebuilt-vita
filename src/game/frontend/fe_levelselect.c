/* ClGameModeLevelSelect: the map of Middle-earth between levels - its 28 places (the 13
 * missions, the hero towers, films, galleries, the secret codes), what is unlocked, the
 * character select and the "start the level?" question.
 *
 * Replaces (Xbox / PS2): isItemUnlocked 0x739a0 / 0x1c4da0, handleNavigation 0x74f70 / 0x1c51d0,
 * updateMissionMenu 0x76440 / 0x1c5770 (the choice; its texts are the renderer's), enter
 * 0x768c0 / 0x1c9a20, tick 0x77040 / 0x1c7590, and the Xbox's small helpers: Orthanc done
 * 0x73960, the highest unlocked mission 0x73be0, the heroes on offer 0x74f20, the mission file
 * 0x73930, the hero carousel 0x76740 / 0x76800, the hero's greeting 0x73830.
 *
 * Xbox vs PS2 (the port follows the Xbox):
 * - the map moves with the stick at a faster repeat (1.0 s / 0.3 s against 0.7 / 0.15) and the
 *   tick does the four moves itself (handleNavigation keeps them);
 * - holding both triggers, White and Black and pressing B turns the Orthanc cheat on / off
 *   (sIsOrthCheatEnabled: the three Orthanc towers open without their level);
 * - choosing mission 0 or 1 again needs Orthanc finished (mission 11 by any of the three);
 * - "Options" is X on the map (the PS2: Select), the menu's Back is the pad's B.
 * The map's question (+0x28, a ClDialog: Back on the map asks "save the game?" (0x125); its No
 * asks "quit to the main menu?" (0x41)) is a Yes / No list filled on entering (0xc9200).
 */
#include "frontend.h"
#include "world/gamedata.h"
#include "world/heroes.h"

#include <string.h>

/* saLevelSelectItemMap (Xbox 0x1a4340): id, type, highlight boxes (count, first element),
 * mission (-1: none), film, its subtitles, -. Types: 1 mission, 2 stills, 3 film, 4 codes. */
const LsItem ls_items[LS_ITEMS] = {
    { 0, 1, 1, 30, 0, 0, 0, 0 },   { 1, 1, 1, 31, 1, 0, 0, 0 },   { 2, 1, 1, 32, 2, 0, 0, 0 },
    { 3, 1, 1, 33, 3, 0, 0, 0 },   { 4, 1, 1, 34, 4, 0, 0, 0 },   { 5, 1, 1, 35, 5, 0, 0, 0 },
    { 6, 1, 1, 36, 6, 0, 0, 0 },   { 7, 1, 1, 37, 7, 0, 0, 0 },   { 8, 1, 1, 38, 8, 0, 0, 0 },
    { 9, 1, 1, 39, 9, 0, 0, 0 },   { 10, 1, 1, 40, 10, 0, 0, 0 }, { 11, 1, 1, 41, 11, 0, 0, 0 },
    { 12, 1, 1, 42, 12, 0, 0, 0 },
    { 13, 3, 1, 43, -1, "pjboint", 25, 0 }, { 14, 3, 1, 44, -1, "ewint", 20, 0 },
    { 15, 3, 1, 45, -1, "imint", 24, 0 }, { 16, 3, 1, 46, -1, "makingof", 26, 0 },
    { 17, 2, 1, 47, -1, "ui\\stills4", 0, 0 }, { 18, 2, 1, 48, -1, "ui\\stills1", 0, 0 },
    { 19, 2, 1, 49, -1, "ui\\stills2", 0, 0 }, { 20, 2, 1, 50, -1, "ui\\stills3", 0, 0 },
    { 21, 3, 2, 51, -1, "vmint", 22, 0 }, { 22, 1, 2, 53, 12, 0, 0, 0 },
    { 23, 3, 2, 55, -1, "obint", 23, 0 }, { 24, 1, 2, 57, 12, 0, 0, 0 },
    { 25, 3, 2, 59, -1, "jrdint", 21, 0 }, { 26, 1, 2, 61, 12, 0, 0, 0 },
    { 27, 4, 1, 63, -1, 0, 0, 0 },
};

int fe_film_subtitles(const char *film)
{
    for (int i = 0; i < LS_ITEMS; i++)
        if (ls_items[i].type == LS_TYPE_FMV && ls_items[i].fmv && !strcmp(ls_items[i].fmv, film)) return ls_items[i].subtitle;
    return 0;
}

/* saLevelSelectNavigationMap (Xbox 0x1a4110): id, left, right, up, down */
const LsNav ls_nav[LS_ITEMS] = {
    { 0, 0, 1, 13, 0 },    { 1, 0, 2, 1, 1 },     { 2, 1, 3, 2, 2 },      { 3, 2, 4, 3, 18 },
    { 4, 3, 5, 4, 4 },     { 5, 4, 6, 5, 19 },    { 6, 5, 7, 20, 6 },     { 7, 6, 8, 7, 7 },
    { 8, 7, 9, 8, 8 },     { 9, 8, 10, 9, 9 },    { 10, 9, 11, 10, 10 },  { 11, 10, 11, 11, 11 },
    { 12, 24, 27, 22, 26 }, { 13, 0, 14, 14, 0 }, { 14, 13, 15, 15, 13 }, { 15, 14, 16, 15, 16 },
    { 16, 15, 17, 15, 17 }, { 17, 16, 17, 16, 17 }, { 18, 3, 25, 3, 25 }, { 19, 5, 23, 5, 23 },
    { 20, 6, 21, 21, 6 },  { 21, 20, 22, 22, 20 }, { 22, 21, 12, 22, 12 }, { 23, 19, 24, 19, 24 },
    { 24, 23, 12, 12, 23 }, { 25, 18, 26, 18, 26 }, { 26, 25, 12, 12, 25 }, { 27, 12, 27, 27, 27 },
};
const int32_t ls_char_hero[4] = { 1, 2, 3, 4 };    /* saCharacterMap: Aragorn, Legolas, Gimli, the 4th */
uint8_t ls_orthanc_cheat;

#define LS_FADE_RATE 5.0f       /* 0x173d90 */

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }
static void particle_on(int id, int on) { if (fe_hooks.particle_on) fe_hooks.particle_on(id, on); }
static void music_pause(void) { if (fe_hooks.music_pause) fe_hooks.music_pause(); }
static void help(int page) { if (fe_hooks.help) fe_hooks.help(page); }
static void anim(int slot, int a, int loop, int blend) { if (fe_hooks.anim) fe_hooks.anim(slot, a, loop, blend); }
static void sfx_stop(int h) { if (fe_hooks.sfx_stop) fe_hooks.sfx_stop(h); }
static int sfx_playing(int h) { return fe_hooks.sfx_playing ? fe_hooks.sfx_playing(h) : 0; }

static int done_by_any(uint8_t m)   /* by Aragorn, Legolas or Gimli */
{
    return gcfg_mission_complete(m, 1) == 1 || gcfg_mission_complete(m, 2) == 1 ||
           gcfg_mission_complete(m, 3) == 1;
}

int ls_orthanc_done(void) { return done_by_any(0xb); }                     /* 0x73960 */

/* the Xbox: what is done can be chosen again once Orthanc is done; the port's switch (the cheats' list): at once */
int ls_replay(void) { return ls_orthanc_done() || fe_settings.replay; }

int ls_item_unlocked(uint32_t item)                                         /* 0x739a0 */
{
    while (item < LS_ITEMS) {
        switch (item) {
        case 0: case 1: case 2: case 13: case 14: case 15: case 16: case 17:
            return 1;
        default:    /* 3 ... 11: the mission before it, by any of the three */
            return done_by_any((uint8_t)(item - 1));
        case 12:    /* the secret hero's level: Orthanc and mission 13 */
            return ls_orthanc_done() && done_by_any(0xd);
        case 18: item = 4; break;     /* the stills open with their mission */
        case 19: item = 6; break;
        case 20: item = 7; break;
        /* (the levels are compared unsigned, as on the Xbox: a negative one counts as high) */
        case 21: return (uint32_t)gcfg_pre_mission_level(1) >= 4 && ls_item_unlocked(7);
        case 23: return (uint32_t)gcfg_pre_mission_level(2) >= 4 && ls_item_unlocked(6);
        case 25: return (uint32_t)gcfg_pre_mission_level(3) >= 4 && ls_item_unlocked(4);
        case 22: case 24: case 26: {  /* the heroes' Orthanc towers: level 9 */
            int hero = item == 22 ? 1 : item == 24 ? 2 : 3;
            if (ls_orthanc_cheat) return 1;
            if (!ls_orthanc_done()) return 0;
            return (uint32_t)gcfg_pre_mission_level(hero) >= 9;
        }
        case 27: return gcfg_mission_complete(0xc, 4) == 1;   /* the codes: the 4th hero's level */
        }
    }
    return 0;
}

int ls_highest_unlocked(void)                                               /* 0x73be0 */
{
    for (int i = 0xc; i >= 0; i--)
        if (ls_item_unlocked((uint32_t)i)) return i;
    return 0;
}

int ls_character_count(void)                                                /* 0x74f20 */
{
    return (ls_orthanc_done() && done_by_any(0xd)) || heroes_forced ? 4 : 3;   /* (heroes_forced: tests) */
}

static int hero_item(int item) { return item == 0x16 || item == 0x18 || item == 0x1a || item == 0xc; }

void ls_set_mission_file(FeLevelSelect *s)                                  /* 0x73930 */
{
    gcfg_set_mission_file(hero_item(s->item) ? 0xc : s->mission);
}

static void start_level(FeLevelSelect *s, int hero)
{
    heroes_switch(-1);          /* (from the map: the fourth hero is Isildur) */
    s->hero_set = 1;
    gcfg_set_hero(hero);
    s->next = FE_PLAY;
    s->fade.state = 3;
}

void ls_navigate(FeLevelSelect *s, int how)                                 /* 0x74f70 */
{
    switch (how) {
    case FE_BTN_UP: s->item = ls_nav[s->item].up; return;
    case FE_BTN_DOWN: s->item = ls_nav[s->item].down; return;
    case FE_BTN_LEFT: s->item = ls_nav[s->item].left; return;
    case FE_BTN_RIGHT: s->item = ls_nav[s->item].right; return;
    case FE_BTN_A: break;
    default: return;
    }
    int item = s->item;
    switch (ls_items[item].type) {
    case LS_TYPE_MISSION: {
        int m = s->mission, hero;
        if (!ls_item_unlocked((uint32_t)item)) return;
        if (item == 0x16) hero = 1;
        else if (item == 0x18) hero = 2;
        else if (item == 0x1a) hero = 3;
        else if (item == 0xc) hero = 4;
        else {
            /* done by all three: only again once Orthanc is done */
            if (gcfg_mission_complete((uint8_t)m, 1) == 1 && gcfg_mission_complete((uint8_t)m, 2) == 1 &&
                gcfg_mission_complete((uint8_t)m, 3) == 1 && !ls_replay())
                return;
            if (s->mission != 0 && s->mission != 1) {   /* the character select, after the fade */
                s->hero_set = 0;
                s->f224 = 1.0f;     /* 0x173d9c */
                int n = ls_character_count();
                for (int i = 0; i < n; i++) anim(i, i == 2 ? 0xa0 : 0x22, 1, 0);
                s->fade.state = 3;
                s->fade.value = 1.0f;
                s->chosen = 1;
                ls_set_mission_file(s);
                return;
            }
            if (!ls_orthanc_done() && !(fe_settings.replay && gcfg_mission_complete((uint8_t)m, 1) == 1)) return;
            if (s->mission == 0) { gcfg_save_aragorn(); gcfg_prologue_again = 1; }
            hero = 1;
        }
        start_level(s, hero);
        s->fade.value = 1.0f;
        s->chosen = 1;
        ls_set_mission_file(s);
        return;
    }
    case LS_TYPE_STILLS:
        if (!ls_item_unlocked((uint32_t)item)) return;
        switch (item) {
        case 0x11: gcfg_set_stills_index(3); break;
        case 0x12: gcfg_set_stills_index(0); break;
        case 0x13: gcfg_set_stills_index(1); break;
        case 0x14: gcfg_set_stills_index(2); break;
        }
        s->next = FE_STILLS;
        music_pause();
        break;
    case LS_TYPE_FMV:
        if (!ls_item_unlocked((uint32_t)item)) return;
        music_pause();
        break;
    case LS_TYPE_CODES:
        if (!ls_item_unlocked((uint32_t)item)) return;
        break;
    default:
        return;
    }
    s->fade.state = 3;
    s->fade.value = 1.0f;
}

void ls_update_mission(FeLevelSelect *s)                                    /* 0x76440 */
{
    int item = s->item;
    if (ls_items[item].type == LS_TYPE_MISSION && item < 0xc) s->mission = ls_items[item].mission;
    else if (!hero_item(item)) s->mission = -1;
}

void ls_char_right(FeLevelSelect *s)                                        /* 0x76740 */
{
    int n = ls_character_count();
    /* the extra heroes (world/heroes.h) stand in the fourth hero's place, one after the other: after Isildur, before Gimli */
    if (n == 4 && heroes_open()) {
        if (s->character == 3 && heroes_extra() < EXTRA_HEROES - 1) { heroes_switch(heroes_extra() + 1); s->char_dir = 1; return; }
        if (s->character == 1) heroes_switch(-1);
    }
    switch (s->character) {
    case 0: s->character = 1; break;
    case 1: s->character = (n != 3) + 2; break;
    case 2: s->character = 0; break;
    case 3: s->character = (n == 3) + 2; break;
    }
    s->char_dir = 1;
}

void ls_char_left(FeLevelSelect *s)                                         /* 0x76800 */
{
    int n = ls_character_count();
    if (n == 4 && heroes_open()) {
        if (s->character == 3 && heroes_extra() >= 0) { heroes_switch(heroes_extra() - 1); s->char_dir = 0; return; }
        if (s->character == 2) heroes_switch(EXTRA_HEROES - 1);
    }
    switch (s->character) {
    case 0: s->character = 2; break;
    case 1: s->character = 0; break;
    case 2: s->character = (n != 3) * 2 + 1; break;
    case 3: s->character = (n == 3) * 2 + 1; break;
    }
    s->char_dir = 0;
}

static void greet(FeLevelSelect *s)                                         /* 0x73830 */
{
    static const int voice[4] = { 0xaa8, 0xaac, 0xaaa, 0xaa8 };
    if (s->character < 0 || s->character > 3) return;
    anim(s->character, 0x25, 0, 100);
    sfx_stop(s->sfx);
    if (s->character == 3 && heroes_extra() >= 0) { s->sfx = fe_hooks.hero_line ? fe_hooks.hero_line(heroes_extra(), 0) : 0; return; }
    s->sfx = sfx(voice[s->character], 0.0f);
}

void fe_levelselect_enter(FeLevelSelect *s, int prev)                       /* 0x768c0 */
{
    gcfg_set_in_front_end(1);
    if (prev == FE_PLAY && fe_hooks.sound_hold) fe_hooks.sound_hold(0);
    if (prev != FE_STILLS && prev != FE_OPTIONS) {
        s->item = ls_highest_unlocked();
        s->mission = ls_highest_unlocked();
    }
    s->f224 = 1.0f;
    s->step = LS_MAP;
    s->chosen = 0;
    s->next = FE_STAY;
    s->f21c = 0;
    s->character = 0;
    s->hero_set = 0;
    fe_dialog_yes_no(&s->menu, &s->menu_title);
    s->fade.rate = LS_FADE_RATE;
    fe_fader_in(&s->fade);
    s->fade.r = s->fade.g = s->fade.b = 0;
    s->blocked = 0;
    ls_update_mission(s);
}

static void map_moved(FeLevelSelect *s)
{
    ls_update_mission(s);
    if (ls_items[s->item].type == LS_TYPE_MISSION && s->item < 0xc) { sfx(0xab4, -1.0f); sfx(0xab5, 1.0f); }
    else { sfx(0xab8, -1.0f); sfx(0xab9, 1.0f); }
}

static int menu_moves(FeLevelSelect *s, const FeInput *in)
{
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) { fe_menu_prev(&s->menu); sfx(0xbb6, 0.0f); return 1; }
    if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) { fe_menu_next(&s->menu); sfx(0xbb6, 0.0f); return 1; }
    return 0;
}

static void block(FeLevelSelect *s) { sfx(0xa94, 0.0f); s->blocked = 1; }

static void input(FeLevelSelect *s, const FeInput *in)
{
    if (s->in_menu) {   /* "go to the main menu?" */
        if (menu_moves(s, in)) return;
        if (in->back) {
            s->in_menu = 0;
            s->menu_title = 0x125;
            fe_menu_set(&s->menu, 0);
            sfx(0xbb6, 0.0f);
            return;
        }
        if (!in->accept) return;
        if (s->menu.current == 0) {
            if (s->step == LS_MENU) music_pause();
            s->next = FE_MAIN_MENU;
            s->in_menu = 0;
            fe_fader_out(&s->fade);
        } else if (s->menu.current == 1) {
            s->in_menu = 0;
            if (s->step == LS_MENU) { s->menu_title = 0x125; fe_menu_set(&s->menu, 0); }
        }
        sfx(0xbb6, 0.0f);
        return;
    }
    switch (s->step) {
    case LS_MENU:       /* Save Game / Main Menu */
        if (menu_moves(s, in)) return;
        if (in->back) s->step = LS_MAP;
        else if (in->accept) {
            if (s->menu.current == 0) {
                music_pause();
                s->next = FE_SAVE;
                fe_fader_out(&s->fade);
            } else if (s->menu.current == 1) {
                s->in_menu = 1;
                s->menu_title = 0x41;
                fe_menu_set(&s->menu, 1);
            }
        } else return;
        sfx(0xbb6, 0.0f);
        return;
    case LS_MAP:
        if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) ls_navigate(s, FE_BTN_UP);
        else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) ls_navigate(s, FE_BTN_DOWN);
        else if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) ls_navigate(s, FE_BTN_LEFT);
        else if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) ls_navigate(s, FE_BTN_RIGHT);
        else {
            if (in->pressed & FE_BIT(FE_BTN_X)) {
                music_pause();
                s->next = FE_OPTIONS;
                fe_fader_out(&s->fade);
                for (int k = 79; k <= 83; k++) particle_on(k, 0);
            } else if (in->pressed & FE_BIT(FE_BTN_D)) {
                block(s);
            } else if (in->back) {
                sfx(0xa91, 0.0f);
                s->step = LS_MENU;
                s->menu_title = 0x125;
                fe_menu_set(&s->menu, 0);
            } else if (in->accept) {
                ls_navigate(s, FE_BTN_A);
                if (ls_items[s->item].type == LS_TYPE_MISSION && s->item < 0xc) { sfx(0xab6, -1.0f); sfx(0xab7, 1.0f); }
                else {
                    if (sfx_playing(s->sfx)) sfx_stop(s->sfx);
                    sfx(0xa99, -1.0f);
                    s->sfx = sfx(0xa9a, 1.0f);
                }
            }
            return;
        }
        map_moved(s);
        return;
    case LS_CHARACTER:
        if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) { sfx(0xa97, 0.0f); ls_char_left(s); return; }
        if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) { sfx(0xa97, 0.0f); ls_char_right(s); return; }
        if (in->pressed & FE_BIT(FE_BTN_D)) { block(s); return; }
        if (in->back) { sfx(0xa91, 0.0f); fe_fader_out(&s->fade); return; }
        if (!in->accept) return;
        {
            static const int voice[4] = { 0xaa9, 0xaad, 0xaab, 0xaa9 };
            int m = s->mission, hero = ls_char_hero[s->character & 3];
            if ((ls_highest_unlocked() < m && m != 0xe) ||
                (gcfg_mission_complete((uint8_t)m, hero) == 1 && !ls_replay() && m != 0xe))
                return;
            s->hero_set = 1;
            gcfg_set_hero(hero);
            sfx(0xa99, -1.0f);
            sfx(0xa9a, 1.0f);
            particle_on(78, 1);
            /* 0xcb650(0x27): its table is the main one from entry 39 on (0x1b1b4c = 0x1b166c + 39 x 32), so entry 78 - the
               Continue glow again from its start; not 39 (the first place's marker, which then burned on over the hero choice) */
            if (fe_hooks.particle) fe_hooks.particle(0x27 + 39, -1, -1);
            s->step = LS_CONFIRM_YES;
            if (s->character >= 0 && s->character <= 3 && heroes_playing() < 0) {
                anim(s->character, 0x28, 0, 100);
                sfx_stop(s->sfx);
                s->sfx = sfx(voice[s->character], 0.0f);
            } else if (heroes_playing() >= 0) {         /* an extra hero: his line (the figure is the port's own, guest_gl) */
                sfx_stop(s->sfx);
                s->sfx = fe_hooks.hero_line ? fe_hooks.hero_line(heroes_playing(), 1) : 0;
            }
        }
        return;
    case LS_CONFIRM_YES:
        if ((in->pressed & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
            particle_on(77, 1); particle_on(78, 0); s->step = LS_CONFIRM_NO; return;
        }
        if (in->pressed & FE_BIT(FE_BTN_D)) { block(s); return; }
        if (in->back) { sfx(0xa91, 0.0f); particle_on(78, 0); s->step = LS_CHARACTER; s->hero_set = 0; return; }
        if (in->accept) {
            s->next = FE_PLAY;
            music_pause();
            fe_fader_out(&s->fade);
            sfx_stop(s->sfx);
            sfx(0xa8f, -1.0f);
            s->sfx = sfx(0xa90, 1.0f);
        }
        return;
    case LS_CONFIRM_NO:
        if ((in->pressed & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
            particle_on(77, 0); particle_on(78, 1); s->step = LS_CONFIRM_YES; return;
        }
        if (in->pressed & FE_BIT(FE_BTN_D)) { block(s); return; }
        if (in->back) { sfx(0xa91, 0.0f); particle_on(77, 0); s->step = LS_CHARACTER; s->hero_set = 0; return; }
        if (in->accept) { sfx(0xa91, 0.0f); particle_on(77, 0); fe_fader_out(&s->fade); }   /* back to the map */
        return;
    case LS_CODES:
        if (in->pressed & FE_BIT(FE_BTN_D)) { block(s); return; }
        if (in->back) { sfx(0xa91, 0.0f); fe_fader_out(&s->fade); }
        return;
    }
}

int fe_levelselect_tick(FeLevelSelect *s, const FeInput *in)                /* 0x77040 */
{
    if ((in->released & FE_BIT(FE_BTN_D)) || !in->connected) s->blocked = 0;
    fe_fader_tick(&s->fade, in->dt);
    uint32_t cheat = FE_BIT(FE_BTN_LTRIG) | FE_BIT(FE_BTN_RTRIG) | FE_BIT(FE_BTN_WHITE) | FE_BIT(FE_BTN_BLACK);
    if ((in->held & cheat) == cheat && (in->pressed & FE_BIT(FE_BTN_B))) {
        ls_orthanc_cheat = !ls_orthanc_cheat;
        ls_update_mission(s);
    }
    if (s->fade.state == 2 && !s->blocked) {
        input(s, in);
    } else if (s->fade.state == 0) {
        if (s->next != FE_STAY) {
            if (s->next != FE_PLAY && s->next != FE_SAVE && s->next != FE_STILLS) return 1;
            if (sfx_playing(s->sfx)) return 0;
            if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
            return 1;
        }
        switch (s->step) {
        case LS_MAP: {
            int type = ls_items[s->item].type;
            if (type == LS_TYPE_MISSION) {
                help(8);
                s->step = LS_CHARACTER;
                greet(s);
            } else if (type == LS_TYPE_FMV) {
                if (in->connected) {
                    if (fe_hooks.music_resume) fe_hooks.music_resume();
                    if (fe_hooks.play_fmv) fe_hooks.play_fmv(ls_items[s->item].fmv);
                    if (fe_hooks.music_resume) fe_hooks.music_resume();
                    fe_fader_in(&s->fade);
                    return 0;
                }
            } else if (type == LS_TYPE_CODES) {
                for (int k = 79; k <= 83; k++) particle_on(k, 1);
                help(10);
                s->step = LS_CODES;
            }
            break;
        }
        case LS_CHARACTER: case LS_CONFIRM_NO:
            help(7);
            s->step = LS_MAP;
            ls_update_mission(s);
            break;
        case LS_CODES:
            help(7);
            s->step = LS_MAP;
            for (int k = 79; k <= 83; k++) particle_on(k, 1);
            break;
        }
        fe_fader_in(&s->fade);
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_LEVEL_SELECT, s);
    return 0;
}
