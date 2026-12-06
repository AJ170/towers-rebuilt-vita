/* ClGameModeBuy: the upgrade shop between levels (and, from a level, the shop on its own):
 * five tabs of moves per hero, each opened by the hero's level; a move is bought with the skill
 * points the level earned once the moves it builds on are owned; then Continue (keep what was
 * bought, offer to save, back to the map) or Replay (forget it and play the level again).
 *
 * Replaces (Xbox / PS2): enter 0x6f670 / 0x23e7c0, tick 0x6fca0 / 0x23c840, setStartingSkillSet
 * 0x6f240 / 0x23a490 (the first tab and the level-up show), the level-up show 0x6f440 /
 * updateLevelUp 0x23a2c0, open the tab 0x6f5d0, updateMenu 0x6ef90 / 0x23a8a0 (the rows: name,
 * cost or "owned", colour), the tests affordable 0x6e2d0, requirements 0x6e350, owned 0x6e410.
 * The table of moves (saBuyElementMap, Xbox 0x19d6b0, 4 heroes x 5 tabs x 10 rows of 0x34
 * bytes) is the .xbe's; drawing and the hero's animations are the platform's.
 *
 * The heroes' rows in the table: Aragorn, Gimli, Legolas, the fourth (hero 1, 3, 2, 4).
 * Colours of a row: owned 0xffd2d2d2, can be bought 0xff427b64, not yet 0x4cd2d2d2.
 * Quirks kept: the level-up show steps the tab at half its 2 s and opens it at 0 (after 0.5 s more,
 * 0x173b68); the cheat that sells a move back (a developer switch) is compiled out of the Xbox.
 */
#include "frontend.h"
#include "world/gamedata.h"

#define R(a, n0, n1, nm, lv, c, ic, an, tx) { a, { n0, n1 }, nm, lv, c, ic, an, tx }
#define E R(40, 40, 40, 0, 0, 0, 0, 0, 0)
const ShopEntry shop_table[4][SHOP_TABS][SHOP_ROWS] = {
    {   /* Aragorn */
        { R(2, -1, -1, 600, 0, 0, 0, 0, 500), R(3, -1, -1, 601, 0, 0, 1, 0, 501),
          R(4, -1, -1, 603, 0, 0, 2, 0, 503), R(10, -1, -1, 604, 0, 0, 3, 0, 504),
          R(5, -1, -1, 605, 0, 0, 4, 0, 505), R(16, -1, -1, 602, 0, 0, -1, 17, 502), E },
        { R(11, -1, -1, 608, 1, 3000, 5, 0, 508), R(36, -1, -1, 609, 1, 8000, 6, 0, 509),
          R(27, -1, -1, 610, 1, 5000, 7, 0, 510), R(31, -1, -1, 622, 1, 5000, 14, 0, 522),
          R(13, -1, -1, 606, 1, 2000, -1, 25, 506), R(21, -1, -1, 607, 1, 10000, -1, 16, 507), E },
        { R(33, -1, -1, 612, 3, 4000, 9, 0, 512), R(12, -1, 11, 615, 3, 4000, 5, 0, 515),
          R(29, -1, -1, 616, 3, 5000, 12, 0, 516), R(30, -1, -1, 617, 3, 5000, 13, 0, 517),
          R(17, -1, -1, 613, 3, 4000, -1, 19, 513), R(22, -1, 21, 614, 3, 10000, -1, 16, 514), E },
        { R(34, -1, -1, 618, 5, 6000, 10, 0, 518), R(28, -1, -1, 611, 5, 5000, 8, 0, 511),
          R(23, -1, 22, 619, 5, 10000, -1, 16, 519), R(14, -1, 13, 620, 5, 4000, -1, 24, 520),
          R(37, -1, -1, 621, 5, 10000, -1, 23, 521), E },
        { R(35, -1, -1, 626, 7, 8000, 11, 0, 526), R(32, -1, -1, 627, 7, 5000, 15, 0, 527),
          R(24, -1, 23, 623, 7, 10000, -1, 16, 523), R(15, -1, 14, 624, 7, 6000, -1, 26, 524),
          R(18, -1, 17, 625, 7, 6000, -1, 18, 525), E },
    },
    {   /* Gimli */
        { R(2, -1, -1, 630, 0, 0, 0, 0, 530), R(3, -1, -1, 631, 0, 0, 1, 0, 531),
          R(4, -1, -1, 633, 0, 0, 2, 0, 533), R(10, -1, -1, 634, 0, 0, 3, 0, 534),
          R(5, -1, -1, 635, 0, 0, 4, 0, 535), R(16, -1, -1, 632, 0, 0, -1, 31, 532), E },
        { R(11, -1, -1, 639, 1, 3000, 5, 0, 539), R(27, -1, -1, 640, 1, 5000, 7, 0, 540),
          R(31, -1, -1, 653, 1, 5000, 14, 0, 553), R(13, -1, -1, 636, 1, 2000, -1, 29, 536),
          R(21, -1, -1, 637, 1, 10000, -1, 16, 537), R(22, -1, 21, 638, 1, 10000, -1, 16, 538), E },
        { R(33, -1, -1, 642, 3, 4000, 9, 0, 542), R(12, -1, 11, 644, 3, 4000, 5, 0, 544),
          R(36, -1, -1, 645, 3, 8000, 6, 0, 545), R(29, -1, -1, 646, 3, 5000, 12, 0, 546),
          R(30, -1, -1, 647, 3, 5000, 13, 0, 547), R(23, -1, 22, 643, 3, 10000, -1, 16, 543), E },
        { R(34, -1, -1, 648, 5, 6000, 10, 0, 548), R(28, -1, -1, 641, 5, 5000, 8, 0, 541),
          R(24, -1, 23, 649, 5, 10000, -1, 16, 549), R(25, -1, 24, 650, 5, 10000, -1, 16, 550),
          R(17, -1, -1, 651, 5, 4000, -1, 33, 551), R(14, -1, 13, 652, 5, 4000, -1, 28, 552), E },
        { R(35, -1, -1, 658, 7, 8000, 11, 0, 558), R(32, -1, -1, 659, 7, 5000, 15, 0, 559),
          R(26, -1, 25, 654, 7, 10000, -1, 16, 554), R(15, -1, 14, 655, 7, 6000, -1, 30, 555),
          R(18, -1, 17, 656, 7, 6000, -1, 32, 556), R(38, -1, -1, 657, 7, 10000, -1, 27, 557), E },
    },
    {   /* Legolas */
        { R(2, -1, -1, 660, 0, 0, 0, 0, 560), R(3, -1, -1, 661, 0, 0, 1, 0, 561),
          R(4, -1, -1, 663, 0, 0, 2, 0, 563), R(10, -1, -1, 664, 0, 0, 3, 0, 564),
          R(5, -1, -1, 665, 0, 0, 4, 0, 565), R(16, -1, -1, 662, 0, 0, -1, 17, 562), E },
        { R(11, -1, -1, 668, 1, 3000, 5, 0, 568), R(27, -1, -1, 670, 1, 5000, 7, 0, 570),
          R(31, -1, -1, 681, 1, 5000, 14, 0, 581), R(13, -1, -1, 666, 1, 2000, -1, 35, 566),
          R(21, -1, -1, 667, 1, 10000, -1, 16, 567), R(17, -1, -1, 669, 1, 4000, -1, 20, 569), E },
        { R(33, -1, -1, 672, 3, 4000, 9, 0, 572), R(36, -1, -1, 683, 3, 8000, 6, 0, 583),
          R(12, -1, 11, 673, 3, 4000, 5, 0, 573), R(29, -1, -1, 675, 3, 5000, 12, 0, 575),
          R(30, -1, -1, 676, 3, 5000, 13, 0, 576), R(18, -1, 17, 674, 3, 6000, -1, 18, 574), E },
        { R(34, -1, -1, 680, 5, 6000, 10, 0, 580), R(28, -1, -1, 671, 5, 5000, 8, 0, 571),
          R(19, -1, 18, 677, 5, 8000, -1, 22, 577), R(22, -1, 21, 678, 5, 10000, -1, 16, 578),
          R(14, -1, 13, 679, 5, 4000, -1, 36, 579), E },
        { R(35, -1, -1, 685, 7, 8000, 11, 0, 585), R(32, -1, -1, 686, 7, 5000, 15, 0, 586),
          R(20, -1, 19, 682, 7, 10000, -1, 21, 582), R(39, -1, -1, 684, 7, 10000, -1, 17, 584), E },
    },
    {   /* the fourth hero */
        { R(2, -1, -1, 600, 0, 0, 0, 0, 500), R(3, -1, -1, 601, 0, 0, 1, 0, 501),
          R(4, -1, -1, 603, 0, 0, 2, 0, 503), R(10, -1, -1, 604, 0, 0, 3, 0, 504),
          R(5, -1, -1, 605, 0, 0, 4, 0, 505), R(16, -1, -1, 602, 0, 0, -1, 17, 502), E },
        { R(11, -1, -1, 608, 1, 3000, 5, 0, 508), R(36, -1, -1, 609, 1, 8000, 6, 0, 509),
          R(27, -1, -1, 610, 1, 5000, 7, 0, 510), R(31, -1, -1, 622, 1, 5000, 14, 0, 522),
          R(13, -1, -1, 606, 1, 2000, -1, 25, 506), R(21, -1, -1, 607, 1, 10000, -1, 16, 507), E },
        { R(33, -1, -1, 612, 3, 4000, 9, 0, 512), R(12, -1, 11, 615, 3, 4000, 5, 0, 515),
          R(29, -1, -1, 616, 3, 5000, 12, 0, 516), R(30, -1, -1, 617, 3, 5000, 13, 0, 517),
          R(17, -1, -1, 613, 3, 4000, -1, 19, 513), R(22, -1, 21, 614, 3, 10000, -1, 16, 514), E },
        { R(34, -1, -1, 618, 5, 6000, 10, 0, 518), R(28, -1, -1, 611, 5, 5000, 8, 0, 511),
          R(23, -1, 22, 619, 5, 10000, -1, 16, 519), R(14, -1, 13, 620, 5, 4000, -1, 24, 520),
          R(37, -1, -1, 621, 5, 10000, -1, 23, 521), E },
        { R(35, -1, -1, 626, 7, 8000, 11, 0, 526), R(32, -1, -1, 627, 7, 5000, 15, 0, 527),
          R(24, -1, 23, 623, 7, 10000, -1, 16, 523), R(15, -1, 14, 624, 7, 6000, -1, 26, 524),
          R(18, -1, 17, 625, 7, 6000, -1, 18, 525), E },
    },
};
#undef R
#undef E

#define BUY_FADE_RATE 5.0f      /* 0x173b58 */
#define LEVEL_UP_TIME 2.0f      /* 0x173b64 */
#define OPEN_DELAY 0.5f         /* 0x173b68 */
#define COL_OWNED 0xffd2d2d2u
#define COL_CAN 0xff427b64u
#define COL_NOT_YET 0x4cd2d2d2u

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }
static void particle(int id) { if (fe_hooks.particle) fe_hooks.particle(id, -1, -1); }
static void particle_on(int id, int on) { if (fe_hooks.particle_on) fe_hooks.particle_on(id, on); }
static void music_pause(void) { if (fe_hooks.music_pause) fe_hooks.music_pause(); }

int shop_hero_index(int hero)
{
    switch (hero) {
    case 2: return 2;
    case 3: return 1;
    case 4: return 3;
    default: return 0;
    }
}

static const ShopEntry *entry_of(int hero, int tab, int row)
{
    static const ShopEntry none = { 0, { 0, 0 }, 0, 0, 0, 0, 0, 0 };
    if (tab < 0 || tab >= SHOP_TABS || row < 0 || row >= SHOP_ROWS) return &none;
    return &shop_table[shop_hero_index(hero)][tab][row];
}
const ShopEntry *shop_entry(int tab, int row) { return entry_of(gcfg_hero(), tab, row); }

int shop_affordable(int tab, int row)                                       /* 0x6e2d0 */
{
    return shop_entry(tab, row)->cost <= gcfg_spendable();
}

int shop_requirements_met(int tab, int row)                                 /* 0x6e350 */
{
    int hero = gcfg_hero();
    const ShopEntry *e = shop_entry(tab, row);
    if (e->need[0] != -1 && !gcfg_has_ability(e->need[0], hero)) return 0;
    if (e->need[1] != -1 && !gcfg_has_ability(e->need[1], hero)) return 0;
    return (uint32_t)e->level <= (uint32_t)gcfg_curr_level(gcfg_hero());
}

int shop_owned(int tab, int row)                                            /* 0x6e410 */
{
    return gcfg_has_ability(shop_entry(tab, row)->ability, gcfg_hero()) != 0;
}

int shop_buy(int tab, int row)
{
    int hero = gcfg_hero();
    const ShopEntry *e = shop_entry(tab, row);
    gcfg_set_has_ability(e->ability, 1, hero);
    return gcfg_spend(hero, e->cost);
}

void shop_build_list(FeBuy *b)                                              /* 0x6ef90 */
{
    int hero = gcfg_hero();
    fe_menu_clear(&b->list);
    fe_menu_clear(&b->costs);
    for (int row = 0; row < SHOP_ROWS; row++) {
        const ShopEntry *e = entry_of(hero, b->tab, row);
        if (e->ability == 40) break;
        fe_menu_add(&b->list, (uint32_t)e->name);
        if (e->cost == 0 || gcfg_has_ability(e->ability, hero)) fe_menu_add(&b->costs, 0xcf);
        else fe_menu_add(&b->costs, FE_COST | (uint32_t)e->cost);
        uint32_t col;
        if (gcfg_has_ability(e->ability, hero)) col = COL_OWNED;
        else if (shop_requirements_met(b->tab, row)) col = COL_CAN;
        else col = COL_NOT_YET;
        fe_menu_set_color(&b->list, (uint32_t)row, col);
        fe_menu_set_color(&b->costs, (uint32_t)row, col);
    }
    b->list.cursor = b->costs.cursor = 0;
    b->list.shown = b->costs.shown = 6;
}

/* the tab's marker when the shop is opened from a level (0x6e490: no particles there) */
static void tab_marker(FeBuy *b) { (void)b; }

void shop_starting_tab(FeBuy *b)                                            /* 0x6f240 */
{
    int hero = gcfg_hero();
    int cur = gcfg_curr_level(hero), pre = gcfg_pre_mission_level(hero);
    static const int first[5] = { 0, 1, 3, 5, 7 };     /* the level each tab opens at */
    int tab = cur >= 7 ? 4 : cur >= 5 ? 3 : cur >= 3 ? 2 : cur >= 1 ? 1 : 0;
    b->level_up = 0.0f;
    b->tab = tab;
    if (b->in_play) {
        tab_marker(b);
        b->level_up2 = OPEN_DELAY;
        return;
    }
    if (tab == 0) {
        particle(0x12);
        particle_on(18 + b->tab, 1);
        particle(0x18);
        particle_on(24, 1);
        b->level_up2 = OPEN_DELAY;
        return;
    }
    if (pre < first[tab]) {     /* a new tab this time: show it opening */
        b->tab = tab - 1;
        b->level_up = LEVEL_UP_TIME;
        if (tab == 1) particle(0x17);
        return;
    }
    particle(0x12 + tab);       /* (0x13 ... 0x16) */
    b->level_up2 = OPEN_DELAY;
}

void shop_level_up_step(FeBuy *b, float dt)                                 /* 0x6f440 */
{
    float old = b->level_up;
    if (!(old > 0.0f)) return;
    if (old == LEVEL_UP_TIME) sfx(0xaaf, 0.0f);
    float now = old - dt;
    b->level_up = now;
    float half = LEVEL_UP_TIME * 0.5f, quarter = LEVEL_UP_TIME * 0.25f;
    if (half < old && now <= half) {
        b->tab++;
        shop_build_list(b);
        return;
    }
    if (quarter < old && now <= quarter) {
        particle(b->tab + 0xd);
        particle(b->tab + 0x12);
        particle_on(18 + b->tab, 1);
        sfx(0xaaf, 0.0f);
        return;
    }
    if (0.0f < old && now <= 0.0f) {
        particle(0x18);
        particle_on(24, 1);
        b->level_up2 = OPEN_DELAY;
    }
}

static void open_tab(FeBuy *b)                                              /* 0x6f5d0 */
{
    b->in_list = 1;
    shop_build_list(b);
    if (!b->in_play) {
        particle_on(18 + b->tab, 0);
        if (fe_hooks.particle) fe_hooks.particle((int)b->list.current + 8, -1, -1);
    } else {
        tab_marker(b);
    }
    sfx(0xab8, -1.0f);
    sfx(0xab9, 1.0f);
}

void fe_buy_enter(FeBuy *b, int prev)                                       /* 0x6f670 */
{
    gcfg_set_in_front_end(1);
    if (fe_hooks.help) fe_hooks.help(prev == FE_PLAY ? 2 : 1);
    b->in_play = prev == FE_PLAY;
    b->blocked = 0;
    if (prev != FE_SAVE) {
        if (!b->in_play && fe_hooks.music_resume) fe_hooks.music_resume();
        b->in_list = 0;
        b->focus = BUY_TABS;
        shop_starting_tab(b);
        fe_menu_set(&b->list, 0);
        fe_menu_set(&b->costs, 0);
        b->list.font = b->costs.font = 0;
        shop_build_list(b);
    }
    if (!b->in_play) b->f598 = 0;
    b->dialog = BUY_DLG_NONE;
    b->fade.rate = BUY_FADE_RATE;
    b->sfx = 0;
    fe_fader_in(&b->fade);
    b->fade.r = b->fade.g = b->fade.b = 0;
}

static void keep_row(FeBuy *b, uint32_t row)
{
    while (b->list.current < row) fe_menu_next(&b->list);
    while (b->costs.current < row) fe_menu_next(&b->costs);
}

static void confirm(FeBuy *b, int text)
{
    fe_dialog_yes_no(&b->yesno, &b->dialog_text);
    b->dialog_text = text;
    fe_menu_set(&b->yesno, 1);
    b->dialog = BUY_DLG_CONFIRM;
}

static void dialog_input(FeBuy *b, const FeInput *in)
{
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) fe_menu_prev(&b->yesno);
    else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) fe_menu_next(&b->yesno);
    else if (in->back) {
        if (b->dialog == BUY_DLG_SAVE) return;      /* (the save question can't be backed out of) */
        b->dialog = BUY_DLG_NONE;
    } else if (in->accept) {
        if (b->dialog == BUY_DLG_SAVE) {    /* save the game? Yes: Save, No: the map */
            if (b->yesno.current == 0) b->next = FE_SAVE;
            else if (b->yesno.current == 1) b->next = FE_LEVEL_SELECT;
            else { sfx(0xbb6, 0.0f); return; }
            music_pause();
            fe_fader_out(&b->fade);
        } else if (b->yesno.current == 0) {
            int hero = gcfg_hero();
            if (!b->in_list && b->focus == BUY_REPLAY) {    /* forget the level and play it again */
                gcfg_commit(hero, 0);
                gcfg_set_mission_file(gcfg_mission_file == 0xe ? 0xc : gcfg_mission_file - 1);
                b->next = FE_PLAY;
                music_pause();
                fe_fader_out(&b->fade);
            } else if (!b->in_list && b->focus == BUY_CONTINUE) {   /* keep it, then the save question */
                gcfg_commit(hero, 1);
                fe_dialog_yes_no(&b->yesno, &b->dialog_text);
                b->dialog_text = 0x125;
                fe_menu_set(&b->yesno, 0);
                b->dialog = BUY_DLG_SAVE;
            } else {        /* buy the move */
                if (fe_hooks.sfx_playing && fe_hooks.sfx_playing(b->sfx) && fe_hooks.sfx_stop) fe_hooks.sfx_stop(b->sfx);
                b->sfx = sfx(0xa9f, 0.0f);
                uint32_t row = b->list.current;
                shop_buy(b->tab, (int)row);
                shop_build_list(b);
                keep_row(b, row);
                b->dialog = BUY_DLG_NONE;
            }
        } else if (b->yesno.current == 1) {
            b->dialog = BUY_DLG_NONE;
        }
    } else return;
    sfx(0xbb6, 0.0f);
}

static void tabs_input(FeBuy *b, const FeInput *in)
{
    int ip = b->in_play;
    if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
        if (b->in_list) {
            b->in_list = 0;
            if (!ip) { particle_on(28, 1); particle(0x1c); }
            b->focus = BUY_REPLAY;
        } else if (b->focus != BUY_TABS) {
            if (b->focus == BUY_CONTINUE && !ip) {
                b->focus = BUY_REPLAY;
                particle_on(28, 1); particle_on(29, 0); particle(0x1c);
                sfx(0xa94, 0.0f);
            }
            b->f598 = 0;
            return;
        } else if (b->tab < 1) {
            b->focus = BUY_REPLAY;
            if (ip) tab_marker(b);
            else { particle_on(28, 1); particle_on(18 + b->tab, 0); particle(0x1c); }
        } else {
            b->tab--;
            if (!ip) { particle_on(18 + b->tab, 1); particle_on(19 + b->tab, 0); particle(b->tab + 0x12); }
            else tab_marker(b);
        }
        shop_build_list(b);
        sfx(0xa8d, 0.0f);
        b->f598 = 0;
        return;
    }
    if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
        if (!b->in_list) {
            if (b->focus == BUY_TABS) {
                if (b->tab < 4) {
                    b->tab++;
                    if (!ip) { particle_on(18 + b->tab, 1); particle_on(17 + b->tab, 0); particle(b->tab + 0x12); }
                    else tab_marker(b);
                } else {
                    if (ip) { b->f598 = 0; return; }
                    b->focus = BUY_CONTINUE;
                    particle_on(29, 1); particle_on(18 + b->tab, 0); particle(0x1d);
                }
                shop_build_list(b);
                sfx(0xa8d, 0.0f);
            } else if (b->focus == BUY_REPLAY && !ip) {
                b->focus = BUY_CONTINUE;
                particle_on(29, 1); particle_on(28, 0); particle(0x1d);
                sfx(0xa94, 0.0f);
            }
        } else if (!ip) {
            b->in_list = 0;
            particle_on(29, 1); particle(0x1d);
            b->focus = BUY_CONTINUE;
            shop_build_list(b);
            sfx(0xa8d, 0.0f);
        }
        b->f598 = 0;
        return;
    }
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) {
        if (!b->in_list) {
            if (b->focus != BUY_TABS) {     /* from Continue / Replay up into the list */
                b->in_list = 1;
                shop_build_list(b);
                if (!ip) { particle_on(29, 0); particle_on(28, 0); if (fe_hooks.particle) fe_hooks.particle((int)b->list.current + 8, -1, -1); }
                sfx(0xab8, -1.0f); sfx(0xab9, 1.0f);
            }
        } else if (b->list.current == 0) {  /* up out of the list to the tabs */
            b->in_list = 0;
            b->focus = BUY_TABS;
            if (!ip) { particle_on(18 + b->tab, 1); particle(b->tab + 0x12); }
            else tab_marker(b);
            shop_build_list(b);
            sfx(0xa8d, 0.0f);
        } else {
            fe_menu_prev(&b->list);
            fe_menu_prev(&b->costs);
            if (!ip && fe_hooks.particle) fe_hooks.particle((int)b->list.current + 8, -1, -1);
            sfx(0xab8, -1.0f); sfx(0xab9, 1.0f);
        }
        return;
    }
    if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) {
        if (!b->in_list) {
            if (b->focus == BUY_TABS) open_tab(b);
        } else if (b->list.current < b->list.count - 1u) {
            fe_menu_next(&b->list);
            fe_menu_next(&b->costs);
            if (!ip && fe_hooks.particle) fe_hooks.particle((int)b->list.current + 8, -1, -1);
            sfx(0xab8, -1.0f); sfx(0xab9, 1.0f);
        } else {        /* down out of the list to Continue */
            b->in_list = 0;
            if (!ip) { particle_on(29, 1); particle(0x1d); b->focus = BUY_CONTINUE; }
            else b->focus = BUY_REPLAY;
            sfx(0xa8d, 0.0f);
        }
        b->f598 = 0;
        return;
    }
    if (in->pressed & FE_BIT(FE_BTN_D)) {
        sfx(0xa94, 0.0f);
        b->blocked = 1;
        return;
    }
    if (in->back) {
        if (ip) {
            sfx(0xa91, 0.0f);
            b->next = FE_PLAY;
            fe_fader_out(&b->fade);
        }
        return;
    }
    if (!in->accept) return;
    if (!b->in_list) {
        if (b->focus == BUY_CONTINUE || b->focus == BUY_REPLAY) {
            if (!ip) confirm(b, b->focus == BUY_CONTINUE ? 0x44 : 0x40);
            else { b->next = FE_PLAY; fe_fader_out(&b->fade); if (b->focus == BUY_REPLAY) { b->f598 = 0; return; } }
            sfx(0xa8f, -1.0f);
            sfx(0xa90, 1.0f);
        }
    } else {
        int row = (int)b->list.current;
        if (shop_owned(b->tab, row)) {
            if (!ip) sfx(0xa95, 0.0f);
        } else if (!ip) {
            if (!shop_requirements_met(b->tab, row)) {
                fe_menu_clear(&b->yesno);
                b->dialog_text = 0xd0;
                sfx(0xa95, 0.0f);
                b->dialog = BUY_DLG_LOCKED;
            } else if (!shop_affordable(b->tab, row)) {
                fe_menu_clear(&b->yesno);
                b->dialog_text = 0xd1;
                sfx(0xa95, 0.0f);
                b->dialog = BUY_DLG_NO_POINTS;
            } else {
                sfx(0xbae, -1.0f);
                sfx(0xbaf, 1.0f);
                confirm(b, 0x3f);
            }
        }
    }
    b->f598 = 0;
}

int fe_buy_tick(FeBuy *b, const FeInput *in)                                /* 0x6fca0 */
{
    if (!in->connected) {
        b->pad_gone = 1;
        if (!b->in_play && fe_hooks.sound_hold) fe_hooks.sound_hold(1);
    }
    if (b->pad_gone && in->connected) {
        b->pad_gone = 0;
        if (!b->in_play && fe_hooks.sound_hold) fe_hooks.sound_hold(0);
    }
    if ((in->released & FE_BIT(FE_BTN_D)) || !in->connected) b->blocked = 0;
    fe_fader_tick(&b->fade, in->dt);
    if (b->level_up <= 0.0f) {
        if (b->level_up2 > 0.0f) {
            b->level_up2 -= in->dt;
            if (b->level_up2 <= 0.0f) open_tab(b);
        }
    } else {
        shop_level_up_step(b, in->dt);
    }
    if (b->fade.state != 2 || b->blocked || b->level_up > 0.0f || b->level_up2 > 0.0f) {
        if (b->fade.state == 0) {
            if ((b->next == FE_PLAY || b->next == FE_LEVEL_SELECT || b->next == FE_SAVE) && !b->in_play)
                if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
            return 1;
        }
    } else if (b->dialog == BUY_DLG_CONFIRM || b->dialog == BUY_DLG_SAVE) {
        dialog_input(b, in);
    } else if (b->dialog == BUY_DLG_NO_POINTS || b->dialog == BUY_DLG_LOCKED) {
        if (in->accept) b->dialog = BUY_DLG_NONE;
    } else {
        tabs_input(b, in);
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_BUY, b);
    return 0;
}
