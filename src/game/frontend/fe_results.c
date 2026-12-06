/* ClGameModeEndMission: the results after a level.
 *
 * Replaces (Xbox / PS2): enter 0x71f60 / 0x1cd740, tick 0x72ed0 / 0x1cc370, the level's numbers
 * 0x71970 (part of the PS2's enter), the count updateScreen 0x72320 / 0x1cb2f0, the experience
 * bar 0x71780 / 0x71e70 (updateExp 0x1ca860), the step clock 0x71430, the hurry 0x71250. The
 * meters, the rune and the flashing numbers (0x71280, 0x71480, 0x71630, 0x721c0, 0x713c0) are
 * pictures: the renderer's, from this screen's fields.
 *
 * The count: fifteen steps (0x1a3f0c: 1, 0.1, count, 0.5, 0.1, count, 0.5, 0.1, count, 0.5, 0.1,
 * count, 1, 2, wait s). Steps 2, 5, 8, 11 count the kills of grade D, C, B, A an eighth of a
 * kill a frame (0x173c34) and hand out the level's experience as they go - the level's
 * experience / the enemies killed (whole numbers), an eighth a frame - and the end of A gives
 * what is left, so the hero has the level's experience in the end. Step 13 shows the kill grade
 * (calculateGrade); then Left / Right pick Replay / Continue. A before then shortens every wait to
 * 0.1 s (the counting itself is not hurried).
 * Where it goes: Continue -> the shop; after the prologue the first time (mission file 1,
 * Weathertop not done) and after the fourth hero's level (14) -> the moves kept (Commit) and
 * "save the game?" (Yes: Save; No: Weathertop / the credits); after the prologue again -> the
 * moves kept, the map. Replay -> "replay?" (Yes: the moves forgotten, the level again).
 * The level's numbers are read when it is entered from a level: every hero's level goes back to
 * where it was before the level and its experience to 0 (missionInitForEndMission), to be given
 * again by the count (and the skill points to spend are set first: beginBuying).
 */
#include "frontend.h"
#include "world/gamedata.h"

const float rs_step_length[RS_STEPS] = {
    1.0f, 0.1f, -1.0f, 0.5f, 0.1f, -1.0f, 0.5f, 0.1f, -1.0f, 0.5f, 0.1f, -1.0f, 1.0f, 2.0f, -1.0f,
};

#define RS_FADE_RATE 5.0f       /* 0x173c20 */
#define RS_FLASH 0.3f           /* 0x173c30 */
#define RS_COUNT_STEPS 8.0f     /* 0x173c34 */

/* __ftol (0xff7bc), as in progression.c */
static int32_t x87_ftol(double v)
{
    if (v != v || v >= 9223372036854775808.0 || v < -9223372036854775808.0) return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)v;
}

static int sfx(int id, float pan) { return fe_hooks.sfx ? fe_hooks.sfx(id, pan) : 0; }
static void sfx_stop(int h) { if (fe_hooks.sfx_stop) fe_hooks.sfx_stop(h); }
static void particle(int id) { if (fe_hooks.particle) fe_hooks.particle(id, -1, -1); }
static void particle_on(int id, int on) { if (fe_hooks.particle_on) fe_hooks.particle_on(id, on); }

void results_data(FeResults *r)                                             /* 0x71970 */
{
    int hero = gcfg_hero();
    gcfg_begin_buying(hero);
    for (int g = 0; g < 4; g++) {
        r->shown[g] = 0.0f;
        r->count[g] = gcfg_grade_count(hero, g);
    }
    r->killed = gcfg_mission_enemies_killed(hero);
    r->most = r->count[0] >= 1 ? r->count[0] : 0;
    for (int g = 1; g < 4; g++) if (r->most < r->count[g]) r->most = r->count[g];
    r->xp_given = 0.0f;
    r->mission_xp = gcfg_mission_experience(hero);
    r->mission_max = gcfg_mission_max_experience(hero);
    r->spendable = gcfg_spendable();
    for (int h = 0; h < 4; h++) stats_mission_init_end(&game_config.stats[h]);
    r->done = 0;
}

/* the hero's place in the level (0x71780 / the first half of 0x71e70) */
static void bar_values(FeResults *r)
{
    PlayerStats *s = gcfg_stats(gcfg_hero());
    int this_level = stats_experience_this_level(s);
    int have = x87_ftol(s->mission_experience) + s->experience;
    if (s->level < 9) {
        r->bar_span = stats_experience_next_level(s) - this_level;
        r->bar_now = have - this_level;
    } else {
        r->bar_span = 10000;
        r->bar_now = have % 10000;
    }
}
void results_bar(FeResults *r) { bar_values(r); }                          /* 0x71780 */

static void results_exp(FeResults *r)                                       /* 0x71e70 */
{
    r->bar_was = r->bar_now;
    bar_values(r);
    PlayerStats *s = gcfg_stats(gcfg_hero());
    uint8_t up = s->leveled_up;
    s->leveled_up = 0;
    if (up) {               /* a new level: its sound and sparks */
        sfx(0xaaf, 0.0f);
        particle(7);
        particle(6);
    }
}

void results_step_timer(FeResults *r, float dt)                             /* 0x71430 */
{
    if (r->step < 0 || r->step >= RS_STEPS) return;
    RsStep *st = &r->steps[r->step];
    if (st->length != -1.0f) {
        st->left -= dt;
        if (st->left <= 0.0f) r->step++;
    }
}

void results_skip(FeResults *r)                                             /* 0x71250 */
{
    for (int i = 0; i < RS_STEPS; i++) r->steps[i].left = 0.1f;
}

/* one frame of counting grade g (0 A ... 3 D); returns 1 when it is over */
static int count_grade(FeResults *r, int g, float each, float step)
{
    RsStep *st = &r->steps[r->step];
    int hero = gcfg_hero();
    if ((float)r->count[g] <= r->shown[g]) return 1;
    if (!st->started) {
        r->sfx = sfx(0xa9f, 0.0f);
        st->started = 1;
    }
    r->xp_given = each + r->xp_given;
    gcfg_inc_experience(hero, each);
    r->shown[g] = step + r->shown[g];
    return 0;
}

static void start_grade(FeResults *r)
{
    RsStep *st = &r->steps[r->step];
    if (st->started) return;
    r->flash = RS_FLASH;
    st->started = 1;
    sfx(0xa9c, 0.0f);
}

void results_update(FeResults *r)                                           /* 0x72320 */
{
    float step = 1.0f / RS_COUNT_STEPS, each = 0.0f;
    if (r->dialog != RS_DLG_NONE) return;
    if (r->killed > 0) each = (float)(r->mission_xp / r->killed) * step;
    int hero = gcfg_hero();
    switch (r->step) {
    case 1:
        if (!r->steps[1].started) { sfx(0xa9d, -1.0f); sfx(0xa9e, 1.0f); }
        start_grade(r);
        break;
    case 4: case 7: case 10: start_grade(r); break;
    case 2: case 5: case 8:
        if (count_grade(r, r->step == 2 ? 3 : r->step == 5 ? 2 : 1, each, step)) {
            sfx_stop(r->sfx);
            r->step++;
        }
        break;
    case 11:
        if ((float)r->count[0] <= r->shown[0]) {    /* the rest of the experience */
            sfx_stop(r->sfx);
            gcfg_inc_experience(hero, (float)r->mission_xp - r->xp_given);
            r->xp_given = (float)r->mission_xp;
            r->step++;
        } else {
            count_grade(r, 0, each, step);
        }
        break;
    case 13:
        if (!r->steps[13].started) {
            r->done = 1;
            r->grade = gcfg_calculate_grade();
            r->steps[13].started = 1;
            sfx(0xa9d, -1.0f);
            sfx(0xa9e, 1.0f);
        }
        break;
    case 14:
        if (!r->steps[14].started) {
            particle(0x1d);
            r->steps[14].started = 1;
        }
        break;
    }
    results_exp(r);
}

void fe_results_enter(FeResults *r, int prev)                               /* 0x71f60 */
{
    gcfg_set_in_front_end(1);
    if (prev == FE_PLAY) results_data(r);
    r->no_shop = 0;
    r->dialog = RS_DLG_NONE;
    r->next = FE_STAY;
    r->choice = RS_CONTINUE;
    results_bar(r);
    for (int i = 0; i < RS_STEPS; i++) {
        r->steps[i].length = rs_step_length[i];
        r->steps[i].left = rs_step_length[i];
        r->steps[i].started = 0;
    }
    r->step = 0;
    r->flash = 0.0f;
    r->meter = 0.0f;
    if (fe_hooks.help) fe_hooks.help(3);
    r->blocked = 0;
    r->fade.rate = RS_FADE_RATE;
    fe_fader_in(&r->fade);
    r->fade.r = r->fade.g = r->fade.b = 0;
}

static void ask(FeResults *r, int text, uint32_t default_choice, int dialog)
{
    fe_dialog_yes_no(&r->yesno, &r->dialog_text);
    r->dialog_text = text;
    fe_menu_set(&r->yesno, default_choice);
    r->dialog = dialog;
}

/* Continue (from the list or from "replay?" No... the Xbox's shared path) */
static void go_on(FeResults *r, int from_list)
{
    int hero = gcfg_hero();
    if ((gcfg_mission_file == 1 && gcfg_mission_complete(1, 1) == 0) ||
        (from_list && gcfg_mission_file == 0xe && gcfg_hero() == 4)) {
        gcfg_commit(hero, 1);
        r->next = FE_SAVE;
        ask(r, 0x125, 0, RS_DLG_SAVE);
        return;
    }
    if (gcfg_mission_file == 1) {
        gcfg_commit(hero, 1);
        r->next = FE_LEVEL_SELECT;
    } else if (!r->no_shop) {
        r->next = FE_BUY;
    }
    fe_fader_out(&r->fade);
}

static void input(FeResults *r, const FeInput *in)
{
    int moved = 0;
    if (r->dialog == RS_DLG_NONE) {
        if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
            if (!r->done || r->choice != RS_CONTINUE) return;
            particle_on(28, 1); particle_on(29, 0); particle(0x1c);
            r->choice = RS_REPLAY;
        } else if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
            if (!r->done || r->choice != RS_REPLAY) return;
            particle_on(28, 0); particle_on(29, 1); particle(0x1d);
            r->choice = RS_CONTINUE;
        } else {
            if (in->pressed & FE_BIT(FE_BTN_D)) {
                if (r->done) { sfx(0xa94, 0.0f); r->blocked = 1; }
            } else if (in->accept) {
                if (!r->done) results_skip(r);
                else {
                    if (r->choice == RS_REPLAY) ask(r, 0x40, 1, RS_DLG_REPLAY);
                    else go_on(r, 1);
                    sfx(0xa8f, -1.0f);
                    sfx(0xa90, 1.0f);
                }
            }
            return;
        }
        sfx(0xbb6, 0.0f);
        return;
    }
    if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) { fe_menu_prev(&r->yesno); moved = 1; }
    else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) { fe_menu_next(&r->yesno); moved = 1; }
    if (moved) { sfx(0xbb6, 0.0f); return; }
    if (r->dialog == RS_DLG_REPLAY) {
        if (!in->accept) return;
        if (r->yesno.current == 1) r->dialog = RS_DLG_NONE;
        else if (r->yesno.current == 0) {
            if (r->choice == RS_REPLAY) {   /* forget the level, play it again */
                gcfg_commit(gcfg_hero(), 0);
                gcfg_set_mission_file(gcfg_mission_file == 0xe ? 0xc : gcfg_mission_file - 1);
                r->next = FE_PLAY;
                fe_fader_out(&r->fade);
            } else {
                go_on(r, 0);
            }
        }
    } else {    /* save the game? */
        if (in->back || !in->accept) return;
        if (r->yesno.current == 0) {
            r->next = FE_SAVE;
        } else if (r->yesno.current == 1) {
            if (gcfg_mission_file == 0xe && gcfg_hero() == 4) r->next = FE_CREDITS;
            else {
                gcfg_set_hero(1);
                gcfg_set_mission_file(1);
                r->next = FE_PLAY;
            }
        } else { sfx(0xbb6, 0.0f); return; }
        fe_fader_out(&r->fade);
    }
    sfx(0xbb6, 0.0f);
}

int fe_results_tick(FeResults *r, const FeInput *in)                        /* 0x72ed0 */
{
    if (!in->connected) {
        r->pad_gone = 1;
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(1);
    }
    if (r->pad_gone && in->connected) {
        r->pad_gone = 0;
        if (fe_hooks.sound_hold) fe_hooks.sound_hold(0);
        r->blocked = 0;
    }
    if (!r->pad_gone) {
        if (in->released & FE_BIT(FE_BTN_D)) r->blocked = 0;
        fe_fader_tick(&r->fade, in->dt);
        results_step_timer(r, in->dt);
        if (r->flash > 0.0f) {
            r->flash -= in->dt;
            if (r->flash < 0.0f) r->flash = 0.0f;
        }
        if (r->fade.state != 2 || r->blocked) {
            if (r->fade.state == 0 && r->next != FE_STAY) {
                if (r->next == FE_LEVEL_SELECT || r->next == FE_PLAY || r->next == FE_SAVE ||
                    r->next == FE_BUY || r->next == FE_CREDITS)
                    if (fe_hooks.leave_front_end) fe_hooks.leave_front_end();
                return 1;
            }
        } else {
            input(r, in);
        }
    }
    results_update(r);
    if (fe_hooks.draw) fe_hooks.draw(FE_END_MISSION, r);
    return 0;
}
