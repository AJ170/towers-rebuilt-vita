/* ClGameModeOptions: music and effects volume, the sound mode, subtitles, vibration and the
 * difficulty; opened from the main menu, the map or a level's pause, and back to it.
 *
 * Replaces (Xbox / PS2): enter 0x7aaf0 / 0x163e40, tick 0x7ad00 / 0x162ef0 (the PS2 splits the
 * rows into updateDifficulty 0x162590, updateVibration 0x162700, updateSubtitles 0x1627e0,
 * updateSound 0x1628b0). The row's look (0x7a9c0) and the sliders are the renderer's.
 *
 * Rows (up / down, left / right change the value):
 *   0 music, 1 effects: 0 ... 1 in steps of 0.1 (0x18ac68); left at or under 0.12 (0x17bd84)
 *     goes to 0, right at or over 0.88 (0x173f64) to 1; at the end the "can't" sound 0xa95.
 *   2 the sound mode 0-2; 3 subtitles (left on, right off); 4 vibration (left on, right off);
 *   5 the difficulty (left easier, right harder: 0-2).
 * Back (B or the Back button) returns to the screen it came from (+8); the music pauses unless
 * that is a level.
 * Xbox vs PS2: the Xbox adds the sound mode row and the pulled-controller hold; its subtitle
 * flag is the byte 0x4acf98 (1 = on; choosing French or German at start-up turns it on, and a
 * film with subtitles turns it on while it plays when the language isn't English).
 * The port, with cheats_menu: the vibration's row has extras instead (no motors in a Vita): the cheats' list and, not over a
 * level, the character viewer (fe_viewer.c), the survival (survival.h) and the films.
 * The sound's row (mono, stereo, surround) has the voices' volume then: the port plays stereo, whatever it says.
 */
#include "frontend.h"
#include "cheats.h"
#include "survival.h"
#include "world/gamedata.h"

FeSettings fe_settings = { 1.0f, 1.0f, 1, 0, 1, 0.8f, 0, 0, 1, 2, { 0 }, 0 };

/* the films in the story's order: before, in and after each level; then the disc's extras */
const FeFilm fe_films[] = {
    { "mont", 101, 0 }, { "isi0_1", 85, 0 }, { "wea1_2", 86, 1 }, { "wea1_3", 86, 2 }, { "gat1_1", 87, 1 }, { "gat1_2", 87, 2 },
    { "bal1_1", 88, 1 }, { "bal1_2", 88, 2 }, { "bal1_3", 88, 3 }, { "bal1_4", 88, 4 }, { "hal2_1", 89, 1 }, { "amo1_2", 89, 2 }, { "amo1_3", 89, 3 },
    { "fan1_1", 90, 1 }, { "fan2_1", 90, 2 }, { "roh2_1", 91, 0 }, { "roh1_1", 92, 0 }, { "roh3_1", 93, 1 }, { "roh3_2", 93, 2 },
    { "top1_1", 94, 1 }, { "top1_3", 94, 2 }, { "hol1_1", 95, 1 }, { "hol1_2", 95, 2 }, { "yar1_1", 96, 1 }, { "yar1_2", 96, 2 },
    { "attract", 0, 0 }, { "makingof", 845, 0 }, { "pjboint", 841, 0 }, { "ewint", 842, 0 }, { "imint", 843, 0 }, { "vmint", 852, 0 },
    { "obint", 853, 0 }, { "jrdint", 854, 0 },
};
const int fe_film_count = (int)(sizeof fe_films / sizeof *fe_films);

/* the game's buttons of the hero's moves (player.h PBTN_*: knockback 0xc, block 7, shoot 6, kill 0xb, radial 5). The tester, playing: Cross
   (game button 9, player.h's "fierce") gives the speed attack, Triangle (8, its "speed") the fierce one - named here as they play */
const FeControl fe_controls[FE_CONTROLS] = {
    { "Speed attack", 9 }, { "Fierce attack", 8 }, { "Knockback", 0xc }, { "Parry", 7 }, { "Ranged attack", 6 }, { "Killing move", 0xb },
    { "Jump back", 5 },
};

int fe_options_extras(const FeOptions *o, int ids[5])
{
    static const int all[5] = { 0, 1, 2, 3, 4 }, level[2] = { 0, 4 };
    const int n = !o->from_level && fe_hooks.viewer_count ? 5 : 2;
    for (int i = 0; i < n; i++) ids[i] = n == 5 ? all[i] : level[i];
    return n;
}

#define OPT_FADE_RATE 5.0f
#define STEP 0.1f               /* 0x18ac68 */
#define LOW 0.12f               /* 0x17bd84 */
#define HIGH 0.88f              /* 0x173f64 */

static void sfx(int id) { if (fe_hooks.sfx) fe_hooks.sfx(id, 0.0f); }

void fe_options_enter(FeOptions *o, int prev)                               /* 0x7aaf0 */
{
    if (prev == FE_VIEWER) {                                                /* (back from it: as they were) */
        o->next = FE_STAY;
        fe_fader_in(&o->fade);
        return;
    }
    o->from_level = prev == FE_PLAY;
    o->row = OPT_MUSIC;
    o->extra = 0;
    o->next = FE_STAY;
    o->in_play = 0;
    o->cheats = 0;
    o->films = 0;
    o->film = 0;
    o->controls = o->control_wait = 0;
    o->control_row = 0;
    o->cheat_row = 0;
    o->back_to = prev;
    if (fe_hooks.help) fe_hooks.help(5);
    o->blocked = 0;
    o->fade.rate = OPT_FADE_RATE;
    fe_fader_in(&o->fade);
    o->fade.r = o->fade.g = o->fade.b = 0;
    if ((prev == FE_MAIN_MENU || prev == FE_LEVEL_SELECT) && fe_hooks.music_resume) fe_hooks.music_resume();
}

/* left (-1) / right (+1) on a row; returns 1 if the value changed */
static int change(int row, int dir)
{
    float v;
    switch (row) {
    case OPT_MUSIC: case OPT_SFX:
        v = row == OPT_MUSIC ? fe_settings.music : fe_settings.sfx;
        if (dir < 0) v = v <= LOW ? 0.0f : v - STEP;
        else v = v >= HIGH ? 1.0f : v + STEP;
        if (row == OPT_MUSIC) fe_settings.music = v; else fe_settings.sfx = v;
        return 1;   /* (the sound depends on where it ended: row_input) */
    case OPT_SOUND_MODE:
        if (cheats_menu) {
            v = fe_settings.voices;
            fe_settings.voices = dir < 0 ? (v <= LOW ? 0.0f : v - STEP) : v >= HIGH ? 1.0f : v + STEP;
            return 1;
        }
        if (dir < 0 ? fe_settings.sound_mode == 0 : fe_settings.sound_mode == 2) return 0;
        fe_settings.sound_mode += dir;
        return 1;
    case OPT_SUBTITLES:
        if (dir < 0 ? fe_settings.subtitles != 0 : fe_settings.subtitles == 0) return 0;
        fe_settings.subtitles = dir < 0 ? 1 : 0;
        return 1;
    case OPT_VIBRATION:
        if (dir < 0 ? fe_settings.vibration != 0 : fe_settings.vibration == 0) return 0;
        fe_settings.vibration = dir < 0 ? 1 : 0;
        return 1;
    case OPT_DIFFICULTY: {
        int d = gcfg_difficulty_choice();           /* (the Xbox: 0 - 2; 3 the port's Impossible) */
        if (dir < 0 ? d < 1 : d > 2) return 0;
        gcfg_set_difficulty_choice(d + dir);
        return 1;
    }
    case OPT_FRAMES:
        if (dir < 0 ? fe_settings.frames == 0 : fe_settings.frames == 2) return 0;
        fe_settings.frames = (uint8_t)(fe_settings.frames + dir);
        return 1;
    case OPT_FPS:                   /* (left on, right off, as the subtitles) */
        if (dir < 0 ? fe_settings.fps != 0 : fe_settings.fps == 0) return 0;
        fe_settings.fps = dir < 0 ? 1 : 0;
        return 1;
    case OPT_TEXTURES:
        if (dir < 0 ? fe_settings.textures == 0 : fe_settings.textures >= 2) return 0;
        fe_settings.textures = (uint8_t)(fe_settings.textures + dir);
        return 1;
    }
    return 0;
}

/* the cheats' list: up and down round and round, A (or left / right) uses one, B closes it */
static void cheats_input(FeOptions *o, const FeInput *in)
{
    int n = o->from_level ? CHEAT_ROWS : CHEAT_SWITCHES;
    int up = (in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f, down = (in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f;
    if (up || down) {
        o->cheat_row = (o->cheat_row + (up ? n - 1 : 1)) % n;
        o->cheat_used = -1;
        sfx(0xa97);
    } else if ((in->pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_LEFT) | FE_BIT(FE_BTN_RIGHT))) &&
               ((in->pressed & FE_BIT(FE_BTN_A)) || o->cheat_row < CHEAT_SWITCHES)) {
        cheats_row_use(o->cheat_row, o->from_level);
        o->cheat_used = o->cheat_row;
        sfx(0xa97);
    } else if (in->pressed & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) {
        o->cheats = 0;
        sfx(0xa91);
    }
}

/* the controls' page: up and down, A: the row waits for a button and takes it (an action that had it gets the row's old one); then the right
   stick's row (A, left or right: the camera / the attacks of the Xbox), the last row gives all the game's own buttons back; B closes it.
   Waiting: Start or Select gives up */
static void controls_input(FeOptions *o, const FeInput *in)
{
    if (o->control_wait) {
        /* the pad's bits (PAD_*): A 12, B 14, X 13, Y 11, the triggers 6 / 16, Black 7 (the d-pad's down is Black too) */
        static const int pads[8] = { 12, 14, 13, 11, 6, 16, 7, 3 };
        if (in->pressed & (FE_BIT(FE_BTN_START) | FE_BIT(FE_BTN_BACK))) { o->control_wait = 0; sfx(0xa91); return; }
        for (int k = 0; k < 8; k++) {
            if (!(in->pressed >> pads[k] & 1)) continue;
            const int pad = pads[k] == 3 ? 7 : pads[k], i = o->control_row;
            const int old = fe_hooks.pad_of ? fe_hooks.pad_of(fe_controls[i].game) : -1;
            for (int j = 0; j < FE_CONTROLS; j++)
                if (j != i && fe_hooks.pad_of && fe_hooks.pad_of(fe_controls[j].game) == pad) fe_settings.buttons[j] = (uint8_t)(old >= 0 ? old + 1 : 0);
            fe_settings.buttons[i] = (uint8_t)(pad + 1);
            o->control_wait = 0;
            sfx(0xa99);
            return;
        }
        return;
    }
    int up = (in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f, down = (in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f;
    if (up || down) {
        o->control_row = (o->control_row + (up ? FE_CONTROL_ROWS - 1 : 1)) % FE_CONTROL_ROWS;
        sfx(0xa97);
    } else if (o->control_row == FE_ROW_RIGHT && (in->pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_LEFT) | FE_BIT(FE_BTN_RIGHT)))) {
        fe_settings.stick_attacks = !fe_settings.stick_attacks;
        sfx(0xa97);
    } else if (in->pressed & FE_BIT(FE_BTN_A)) {
        if (o->control_row == FE_ROW_DEFAULT) { for (int j = 0; j < FE_CONTROLS; j++) fe_settings.buttons[j] = 0; sfx(0xa99); }
        else if (o->control_row >= FE_CONTROLS) sfx(0xa95);       /* (shown only: the left stick, Start, Select) */
        else { o->control_wait = 1; sfx(0xa97); }
    } else if (in->pressed & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) {
        o->controls = 0;
        sfx(0xa91);
    }
}

/* the films' list: up and down (left and right: ten at a time), A plays one, B closes it */
static void films_input(FeOptions *o, const FeInput *in)
{
    int d = (in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f ? -1 : (in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f ? 1 :
            (in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f ? -10 : (in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f ? 10 : 0;
    if (d) {
        o->film += d;
        if (d == -1 || d == 1) o->film = (o->film + fe_film_count) % fe_film_count;
        else o->film = o->film < 0 ? 0 : o->film >= fe_film_count ? fe_film_count - 1 : o->film;
        sfx(0xa97);
    } else if (in->pressed & FE_BIT(FE_BTN_A)) {
        if (fe_hooks.play_fmv) fe_hooks.play_fmv(fe_films[o->film].name);
    } else if (in->pressed & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) {
        o->films = 0;
        sfx(0xa91);
    }
}

static void row_input(FeOptions *o, int dir)
{
    if (o->row == OPT_VIBRATION && cheats_menu) {
        int ids[5], n = fe_options_extras(o, ids), at = 0;
        while (at < n && ids[at] != o->extra) at++;
        if (dir == 0 && o->extra == 4) { o->controls = 1; o->control_wait = 0; o->control_row = 0; sfx(0xa97); return; }
        if (dir == 0 && o->extra == 3) { o->films = 1; sfx(0xa97); return; }
        if (dir == 0 && o->extra == 1) { o->next = FE_VIEWER; fe_fader_out(&o->fade); sfx(0xa99); return; }
        if (dir == 0 && o->extra == 2) {
            survival_begin(o->back_to);
            o->next = FE_PLAY;
            if (fe_hooks.music_pause) fe_hooks.music_pause();
            fe_fader_out(&o->fade);
            sfx(0xa99);
            return;
        }
        if (dir == 0) { o->cheats = 1; o->cheat_used = -1; }
        else if (at + dir >= 0 && at + dir < n) o->extra = ids[at + dir];
        else { sfx(0xa95); return; }
        sfx(0xa97);
        return;
    }
    if (o->row == OPT_MUSIC || o->row == OPT_SFX || (o->row == OPT_SOUND_MODE && cheats_menu)) {
        change(o->row, dir);
        float v = o->row == OPT_MUSIC ? fe_settings.music : o->row == OPT_SFX ? fe_settings.sfx : fe_settings.voices;
        /* (the Xbox: moved and not at 1 and not at 0 -> 0xa97; at either end 0xa95) */
        sfx(v != 1.0f && v != 0.0f ? 0xa97 : 0xa95);
        return;
    }
    if (o->row == OPT_SOUND_MODE) {
        sfx(change(o->row, dir) ? 0xa97 : 0xa95);
        return;
    }
    if (o->row >= OPT_SUBTITLES && o->row <= OPT_TEXTURES) {
        sfx(change(o->row, dir) ? 0xa97 : 0xa95);
    }
}

int fe_options_tick(FeOptions *o, const FeInput *in)                        /* 0x7ad00 */
{
    if (!in->connected) {
        o->pad_gone = 1;
        o->blocked = 0;
        if (!o->from_level && fe_hooks.sound_hold) fe_hooks.sound_hold(1);
    }
    if (o->pad_gone && in->connected) {
        o->pad_gone = 0;
        if (!o->from_level && fe_hooks.sound_hold) fe_hooks.sound_hold(0);
    }
    if (in->released & FE_BIT(FE_BTN_D)) o->blocked = 0;
    if (o->in_play == 0) fe_fader_tick(&o->fade, in->dt);
    if (o->fade.state != 2 || o->blocked) {
        if (o->fade.state == 0 && o->next != FE_STAY) return 1;
    } else if (o->in_play == 0 && o->cheats) {
        cheats_input(o, in);
    } else if (o->in_play == 0 && o->controls) {
        controls_input(o, in);
    } else if (o->in_play == 0 && o->films) {
        films_input(o, in);
    } else if (o->in_play == 0) {
        if (cheats_menu && o->row == OPT_VIBRATION && (in->pressed & FE_BIT(FE_BTN_A))) row_input(o, 0);
        else if ((in->repeat & FE_BIT(FE_BTN_UP)) || in->stick_y > 0.0f) {
            if (o->row > 0) { o->row--; sfx(0xa97); } else sfx(0xa95);
        } else if ((in->repeat & FE_BIT(FE_BTN_DOWN)) || in->stick_y < 0.0f) {
            if (o->row < (cheats_menu ? OPT_TEXTURES : OPT_DIFFICULTY)) { o->row++; sfx(0xa97); } else sfx(0xa95);
        } else if ((in->repeat & FE_BIT(FE_BTN_LEFT)) || in->stick_x < 0.0f) {
            row_input(o, -1);
        } else if ((in->repeat & FE_BIT(FE_BTN_RIGHT)) || in->stick_x > 0.0f) {
            row_input(o, +1);
        } else if (in->pressed & FE_BIT(FE_BTN_D)) {
            sfx(0xa94);
            o->blocked = 1;
        } else if ((in->pressed & FE_BIT(FE_BTN_B)) || (in->pressed & FE_BIT(FE_BTN_BACK))) {
            sfx(0xa91);
            if (o->back_to != FE_PLAY && fe_hooks.music_pause) fe_hooks.music_pause();
            o->next = o->back_to;
            fe_fader_out(&o->fade);
        }
    }
    if (fe_hooks.draw) fe_hooks.draw(FE_OPTIONS, o);
    return 0;
}
