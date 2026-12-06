/* ClHud's other elements (the aux health bars, the 17-top meter, the villagers, the controller
 * pictures, the orcs' count, the bosses, Orthanc's floor), its setters, and ClHudData. Xbox
 * addresses in hud.h. */
#include "hud.h"
#include "hud_internal.h"
#include "bard/bard.h"
#include "survival.h"
#include "world/object.h"
#include "world/progression.h"
#include "world/scene.h"

#include <ctype.h>
#include <string.h>

int hud_bard_draws_player_hud(void) { return bard_draw_player_hud(); }

/* saAbilityStringMap (0x1babe0, 0x10 bytes an ability): the special moves' names for Aragorn /
   Frodo (+4), Legolas (+8), Gimli (+0xc) */
uint32_t hud_ability_string(int ability, int column)
{
    static const uint16_t map[9][3] = {
        { 610, 670, 640 }, { 611, 671, 641 }, { 616, 675, 646 }, { 617, 676, 647 }, { 622, 681, 653 },
        { 627, 686, 659 }, { 612, 672, 642 }, { 618, 680, 648 }, { 626, 685, 658 } };
    return map[ability - 0x1b][column];
}

/* ---- enableElement 0xCC450: an element on, its textures (re)set ------------------------------ */
void hud_enable_element(int e)
{
    const uint32_t *t = hud_texture;
    hud.enabled[e] = 1;
    switch (e) {
    case HUD_17TOP:
        R(e, 2)->tex = t[0x5f];
        for (int i = 3; i <= 10; i++) R(e, i)->tex = t[0x60];
        R(e, 1)->tex = t[0x7];
        R(e, 0)->tex = t[0x5e];
        for (int i = 3; i <= 10; i++) R(e, i)->shown = 0;
        break;
    case HUD_VILLAGERS:
        R(e, 0)->tex = t[0x50];
        R(e, 1)->tex = t[0x7];
        R(e, 2)->tex = t[0x7];
        R(e, 3)->tex = t[0x51];
        R(e, 1)->shown = 0;
        R(e, 4)->tex = t[0x52];
        R(e, 5)->tex = t[0x53];
        R(e, 6)->tex = t[0x54];
        break;
    case HUD_CONTROLLER:
        R(e, 0)->tex = t[0x5c];
        R(e, 1)->tex = t[0x5b];
        R(e, 2)->tex = t[0x5d];
        break;
    case HUD_ORC_HEALTH:
        R(e, 2)->tex = t[0x55];
        R(e, 0)->tex = t[0x56];
        R(e, 1)->start = (float)((double)hud.two_pi * 0.25);
        R(e, 3)->tex = t[0x59];
        R(e, 4)->tex = t[0x5a];
        R(e, 2)->shown = 1;
        R(e, 0)->shown = 1;
        R(e, 1)->sweep = hud.two_pi;
        break;
    case HUD_SHARKU: case HUD_TROLL: case HUD_SARUMAN: case HUD_LURTZ: case HUD_WATCHER: case HUD_CATAPULT: {
        /* the portrait, the bar's two layers at x, the pictures */
        static const struct { uint8_t el, face, first, n; int16_t x; } B[] = {
            { HUD_SHARKU, 0x4a, 0x46, 4, 0x22c }, { HUD_TROLL, 0x4f, 0x4b, 4, 0x22c },
            { HUD_SARUMAN, 0x45, 0x3f, 6, 0x1fb }, { HUD_LURTZ, 0x65, 0x61, 4, 0x22c },
            { HUD_WATCHER, 0x6a, 0x66, 4, 0x229 }, { HUD_CATAPULT, 0x71, 0x6b, 6, 0x1d0 } };
        for (unsigned k = 0; k < sizeof B / sizeof *B; k++) {
            if (B[k].el != e) continue;
            R(e, 0)->tex = t[B[k].face];
            R(e, 1)->tex = t[0x7];
            R(e, 2)->tex = t[0x7];
            R(e, 1)->x = B[k].x;
            R(e, 2)->x = B[k].x;
            for (int i = 0; i < B[k].n; i++) R(e, 3 + i)->tex = t[B[k].first + i];
        }
        break;
    }
    default:
        break;
    }
}

/* ---- the aux health bars (0xCD650, 0xCBDE0) ------------------------------------------------- */

static int ci_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

/* 0xCBDE0: the portrait by the name the script gave: records 3 (its picture) and 4 (the picture
   flashing in, moving and growing as the bar comes on, or the hurt picture) */
static void aux_portrait(int i)
{
    static const int16_t pos[HUD_AUX_COUNT][2] = {
        { 0x228, 0x1c }, { 0x1e8, 0x1c }, { 0x1a8, 0x1c }, { 0x228, 0x5c },
        { 0x1e8, 0x5c }, { 0x168, 0x1c }, { 0x1a8, 0x5c }, { 0x168, 0x5c } };
    static const struct { const char *name; uint8_t slot; } faces[] = {
        { "Legolas", 0x1e }, { "Barricade", 0x21 }, { "Gimli", 0x24 }, { "Aragorn", 0x27 },
        { "Gandalf", 0x2a }, { "Villager", 0x2d }, { "VillagerGroup1", 0x30 }, { "VillagerGroup2", 0x33 },
        { "Boromir", 0x36 }, { "Frodo", 0x39 }, { "Gate", 0x3c } };
    const char *name = hud_data_aux_name(i);
    int e = HUD_AUX1 + i;
    HudControl *r0 = R(e, 0), *r1 = R(e, 1), *r2 = R(e, 2), *pic = R(e, 3), *fl = R(e, 4);
    int x = pos[i][0], y = pos[i][1];
    float hurt = hud.aux_hurt[i], white = hud.aux_white[i];
    if (!name) return;
    int slot = i;   /* a name not in the list keeps the slot number itself (the Xbox's quirk) */
    for (unsigned k = 0; k < sizeof faces / sizeof *faces; k++)
        if (ci_eq(name, faces[k].name)) { slot = faces[k].slot; break; }
    int second;
    if (!(white > 0.0f)) {
        second = slot + 1;
        double h = (double)0.28f * 0.5;
        fl->h = fl->w = 0x40;
        fl->x = x;
        fl->y = y;
        if ((double)hurt < h) {
            if (!(hurt > 0.0f)) { alpha(pic, 0xff); alpha(fl, 0); }
            else {
                double u = (double)hurt / h;
                alpha(fl, hud_ftol(255.0 * u));
                alpha(pic, hud_ftol((1.0 - u) * 255.0));
            }
        } else {
            double u = ((double)hurt - h) / h;
            alpha(pic, hud_ftol(255.0 * u));
            alpha(fl, hud_ftol((1.0 - u) * 255.0));
        }
    } else {
        second = slot + 2;
        double q = (double)1.0f * 0.25;
        if ((double)white < q) {
            if (white > 0.0f) {
                double u = (double)white / q;
                alpha(fl, hud_ftol(255.0 * u));
                int a = hud_ftol((1.0 - u) * 255.0);
                alpha(pic, a); alpha(r0, a); alpha(r2, a); alpha(r1, a);
                fl->x = x;
                fl->y = y;
                fl->h = fl->w = 0x40;
            }
        } else {
            double u = ((double)white - q) / ((double)1.0f * 0.75);
            alpha(pic, 0); alpha(r0, 0); alpha(r2, 0); alpha(r1, 0);
            alpha(fl, hud_ftol((1.0 - u) * 255.0));
            int d = hud_ftol(32.0 * u);
            fl->x = x - d;
            fl->y = y - d;
            d = hud_ftol(u * -64.0);
            fl->h = fl->w = 0x40 - d;
        }
    }
    pic->tex = hud_texture[slot];
    fl->tex = hud_texture[second];
}

void hud_update_aux(int i, uint8_t shifted, float dt)
{
    hud.enabled[HUD_AUX1 + i] = (uint8_t)hud_data_aux_on(i);
    if (!hud_data_aux_on(i)) return;
    int prev = hud.aux_cur[i];
    if (prev > hud_data_aux_hp(i) && !shifted && !(hud.aux_white[i] > 0.0f)) hud.aux_hurt[i] = 0.28f;
    hud.aux_last[i] = prev;
    hud.aux_cur[i] = hud_data_aux_hp(i);
    int max = hud_data_aux_max(i);
    hud.aux_max[i] = max;
    if (hud.aux_white[i] > 0.0f) hud.aux_white[i] = (float)((double)hud.aux_white[i] - (double)dt);
    if (hud.aux_hurt[i] > 0.0f) hud.aux_hurt[i] = (float)((double)hud.aux_hurt[i] - (double)dt);
    int e = HUD_AUX1 + i, cur = hud.aux_cur[i], last = hud.aux_last[i];
    HudControl *under = R(e, 1), *bar = R(e, 2);
    if ((double)cur <= (double)max * 0.2 && (double)0.4f * 0.5 < (double)hud.health_flash) {
        bar->argb = 0xffffffffu;
        under->argb = 0xffffffffu;
    } else {
        bar->argb = 0xff00c747u;
        under->argb = 0xff00048bu;
    }
    hud_update_meter(cur, last, max, 0x2a, bar);
    hud_update_meter(cur, last, max, 0x2a, under);
    if (!(hud.aux_white[i] > 0.0f)) alpha(bar, hud_ftol((double)cur / (double)max * 255.0));
    float rate = hud.aux_flash_rate[i];
    if (rate > 0.0f) {   /* the scripts' flashing bar (SetHudMeterFlashRate) */
        float f = hud.aux_flash[i];
        if ((double)rate * 0.5 < (double)f) hud.aux_flash[i] = (float)((double)f - (double)dt);
        else if (f > 0.0f) {
            under->argb = 0xffffffffu;
            bar->argb = 0xffffffffu;
            hud.aux_flash[i] = (float)((double)hud.aux_flash[i] - (double)dt);
        } else hud.aux_flash[i] = rate;
    }
    aux_portrait(i);
}

/* ---- the 17-top meter (0xCE110 and its setters) -------------------------------------------- */

void hud_set_17top_max(int max)
{
    hud.top_max = max;
    R(HUD_17TOP, 1)->w = 0;
    hud_update_meter(0, 0, max, 0x80, R(HUD_17TOP, 1));
}

/* set17TopMeterCurr 0xCC890: at the top it starts flashing (faster and faster) */
void hud_set_17top_curr(int cur)
{
    hud.top_cur = cur;
    if (hud.top_max == 0) return;
    if (cur < hud.top_max) {
        if (hud.top_flash) { hud.top_flash = 0; hud.top_timer = 0.0f; }
    } else if (!hud.top_flash) {
        hud.top_flash = 1;
        hud.top_timer = 1.0f;
        hud.top_rate_timer = 1.0f;
    }
}

void hud_set_17top_max_flash_time(float t) { hud.top_max_time = t; }
int  hud_17top_max(void) { return hud.top_max; }
int  hud_17top_curr(void) { return hud.top_cur; }
void hud_toggle_ladder_indicator(int i, int on) { R(HUD_17TOP, 3 + i)->shown = (uint8_t)on; }

void hud_update_17top(float dt)
{
    if (bard_playing()) return;
    int shown = hud.top_cur;
    if (hud.top_max < shown) shown = hud.top_max;
    hud.top_shown = shown;
    HudControl *bar = R(HUD_17TOP, 1);
    hud_update_meter(shown, shown, hud.top_max, 0x80, bar);
    if (hud.top_flash) {
        if (hud.top_rate_timer > 0.0f) {
            bar->argb = 0xff2547dau;
            hud.top_rate_timer = (float)((double)hud.top_rate_timer - (double)dt);
            return;
        }
        bar->argb = 0xffffffffu;
        if (hud.top_rate_timer > -0.05f) {
            hud.top_rate_timer = (float)((double)hud.top_rate_timer - (double)dt);
            return;
        }
        double t = (double)hud.top_timer - (double)0.04285714402794838f;
        hud.top_timer = (float)t;
        if (t < (double)0.05f) hud.top_timer = 0.05f;
        hud.top_rate_timer = hud.top_timer;
        return;
    }
    if ((double)hud.top_max * 0.33 >= (double)shown) { bar->argb = 0xffff0000u; return; }
    bar->argb = 0xff00ffffu;
    if ((double)hud.top_max * 0.67 < (double)shown) bar->argb = 0xff2547dau;
}

/* ---- the villagers (0xCE330, incVillagerRescue 0xCC9C0) ------------------------------------- */

void hud_inc_villager_rescue(void)
{
    if (hud.villagers <= 0) return;
    int n = hud.villagers--;
    hud.villager_timer = 0.28f;
    int a = hud_ftol((double)n * 0.125 * 106.0);
    int b = hud_ftol((double)hud.villagers * 0.125 * 106.0);
    HudControl *r = R(HUD_VILLAGERS, 1);   /* the piece just lost, fading */
    r->w = a - b;
    r->x = 0x22f - a;
    r->shown = 1;
    r->argb = 0xffffffffu;
}

void hud_update_villagers(float dt)
{
    HudControl *lost = R(HUD_VILLAGERS, 1), *bar = R(HUD_VILLAGERS, 2);
    if (lost->shown) {
        uint8_t a = (uint8_t)(lost->argb >> 24);
        if (a < 10) lost->shown = 0;
        else alpha(lost, a - 10);
    }
    bar->w = hud_ftol((double)hud.villagers * 0.125 * 106.0);
    bar->x = 0x22f - bar->w;
    if (hud.villager_timer > 0.0f) hud.villager_timer = (float)((double)hud.villager_timer - (double)dt);
    double h = (double)0.28f * 0.5, t = hud.villager_timer;
    HudControl *a3 = R(HUD_VILLAGERS, 3), *a4 = R(HUD_VILLAGERS, 4), *b5 = R(HUD_VILLAGERS, 5), *b6 = R(HUD_VILLAGERS, 6);
    if (!(t < h)) {
        double u = (t - h) / h;
        int a = hud_ftol(255.0 * u), b = hud_ftol((1.0 - u) * 255.0);
        alpha(a3, a); alpha(a4, a); alpha(b5, b); alpha(b6, b);
    } else if (t > 0.0) {
        double u = t / h;
        int a = hud_ftol(255.0 * u), b = hud_ftol((1.0 - u) * 255.0);
        alpha(b5, a); alpha(b6, a); alpha(a3, b); alpha(a4, b);
    } else {
        alpha(b5, 0); alpha(b6, 0); alpha(a3, 0xff); alpha(a4, 0xff);
    }
}

/* ---- the controller pictures (0xCE470, toggleControllerButtonFlash 0xCC350) ------------------ */

void hud_toggle_controller_flash(int button, int on)
{
    hud.ctrl_flash = (uint8_t)on;
    if (on) { hud.ctrl_button = button; hud.ctrl_timer = 0.5f; return; }
    hud.ctrl_timer = 0.0f;
    for (int i = 0; i < 5; i++) R(HUD_CONTROLLER, i)->shown = 0;
}

/* one picture (record 0, 1 or 2) and its two lines of text (records 3 and 4) */
static void ctrl_show(int pic, uint32_t s3, uint32_t s4)
{
    for (int i = 0; i < 3; i++) R(HUD_CONTROLLER, i)->shown = i == pic;
    R(HUD_CONTROLLER, 3)->shown = R(HUD_CONTROLLER, 4)->shown = 1;
    R(HUD_CONTROLLER, 3)->text = HUD_TEXT_STRING(s3);
    R(HUD_CONTROLLER, 4)->text = HUD_TEXT_STRING(s4);
}

void hud_update_controller(float dt)
{
    /* the tutorial follows the player's target: its enemy type (ClPlayer 0x98860: brain +0x98,
       its +0x2f0) and its animation state (0x98890); -1 without one */
    int kind = hud_hooks.target_kind ? hud_hooks.target_kind() : -1;
    int anim = hud_hooks.target_anim ? hud_hooks.target_anim() : -1;
    if (hud.ctrl_flash) {
        switch (hud.ctrl_button) {
        case 0: ctrl_show(0, 0x1d0, 0x1d1); break;
        case 1: ctrl_show(1, 0x1ce, 0); break;
        case 2: ctrl_show(2, 0x1cc, 0x1cf); break;
        default: break;
        }
    } else if (kind != hud.target_kind) {
        hud.target_kind = kind;
        hud.ctrl_timer = 0.5f;
        if (kind == 2) ctrl_show(0, 0x1d0, 0x1d1);
        else if (kind == 0x1a) {
            R(HUD_CONTROLLER, 0)->shown = 0;
            if (anim == 0x2d) ctrl_show(1, 0x1ce, 0);
            else ctrl_show(2, 0x1cc, 0x1cf);
        } else {
            for (int i = 0; i < 5; i++) R(HUD_CONTROLLER, i)->shown = 0;
        }
    } else if (hud.target_anim != anim) {
        if (kind == 0x1a) {
            if (anim == 0x2d) ctrl_show(1, 0x1ce, 0);
            else if (hud.target_anim == 0x2d) ctrl_show(2, 0x1cc, 0x1cf);
            else R(HUD_CONTROLLER, 3)->shown = R(HUD_CONTROLLER, 4)->shown = 1;
        }
        hud.target_anim = anim;
        hud.ctrl_timer = 0.5f;
    }
    double t = (double)hud.ctrl_timer - (double)dt;
    if (t < 0.0) hud.ctrl_timer = 0.5f;
    else hud.ctrl_timer = (float)t;
    double h = (double)0.5f * 0.5;
    int a;
    if (!((double)hud.ctrl_timer < h)) a = hud_ftol((1.0 - ((double)hud.ctrl_timer - h) / h) * 255.0);
    else a = hud_ftol((double)hud.ctrl_timer / h * 255.0);
    for (int i = 0; i < 5; i++) alpha(R(HUD_CONTROLLER, i), a);
}

/* ---- the orcs' count (0xCE770 and its setters) --------------------------------------------- */

void hud_set_orc_health_max(int n) { hud.orc_max = n; }
void hud_set_orc_health_curr(int n) { hud.orc_cur = n; }
void hud_set_orc_flash_rate(float t) { hud.orc_flash_rate = t; }
void hud_dec_orc_health(void) { if (hud.orc_cur > 0) hud.orc_cur--; }
void hud_set_orc_kill_timer_max(float t) { hud.orc_kill_max = t; }
void hud_set_orc_kill_timer_curr(float t) { hud.orc_kill_cur = t; }

/* setHudMeterFlashRate 0xCC950: element 2 (the first aux bar) or 0xd (the orcs) */
void hud_set_meter_flash_rate(int element, float rate)
{
    if (element == 2) hud.aux_flash_rate[0] = rate;
    else if (element == 0xd) hud.orc_flash_rate = rate;
}

void hud_update_orc_health(float dt)
{
    hud_itoa(R(HUD_ORC_HEALTH, 6)->buf, hud.orc_cur);
    if (hud.orc_kill_cur > 0.0f) hud.orc_kill_cur = (float)((double)hud.orc_kill_cur - (double)dt);
    R(HUD_ORC_HEALTH, 5)->tex = hud_texture[hud.orc_cur > 0 ? 0x57 : 0x58];
    if (hud.orc_kill_max > 0.0f && hud.orc_kill_cur >= 0.0f)   /* the kill clock's arc */
        R(HUD_ORC_HEALTH, 1)->sweep = (float)((double)hud.orc_kill_cur / (double)hud.orc_kill_max * (double)hud.two_pi);
}

/* ---- the bosses (one code, the records and widths differ) ---------------------------------- */

void hud_update_boss(int e, float dt)
{
    int pics = (e == HUD_SARUMAN || e == HUD_CATAPULT) ? 3 : 2;   /* normal pictures; as many hurt */
    int width = e == HUD_WATCHER ? 0xec : e == HUD_SARUMAN ? 0xce : e == HUD_CATAPULT ? 0x96 : 0xd9;
    int cur = hud_data.boss_hp, last = hud.boss_last, max = hud_data.boss_max;
    if (last > cur && !(hud.boss_hurt > 0.0f)) hud.boss_hurt = 0.28f;
    hud.boss_last2 = last;
    hud.boss_last = cur;
    hud.boss_max = max;
    if (hud.boss_hurt > 0.0f) hud.boss_hurt = (float)((double)hud.boss_hurt - (double)dt);
    double h = (double)0.28f * 0.5, t = hud.boss_hurt;
    int a, b;   /* the normal and the hurt pictures' alpha */
    if (!(t < h)) {
        double u = (t - h) / h;
        a = hud_ftol(255.0 * u);
        b = hud_ftol((1.0 - u) * 255.0);
    } else if (t > 0.0) {
        double u = t / h;
        b = hud_ftol(255.0 * u);
        a = hud_ftol((1.0 - u) * 255.0);
    } else {
        a = 0xff;
        b = 0;
    }
    for (int i = 0; i < pics; i++) { alpha(R(e, 3 + i), a); alpha(R(e, 3 + pics + i), b); }
    HudControl *bar = R(e, 2), *under = R(e, 1);
    bar->argb = 0xff00c747u;
    under->argb = 0xff00048bu;
    hud_update_reverse_meter(cur, last, max, width, bar);
    hud_update_reverse_meter(cur, last, max, width, under);
    alpha(bar, hud_ftol((double)hud_data.boss_hp / (double)hud_data.boss_max * 255.0));
}

/* ---- Orthanc's floor (0xCF1B0, setOrthancFloor 0xCCB00) ------------------------------------ */

void hud_set_orthanc_floor(int floor)
{
    int changed = hud.orthanc_floor != floor;
    hud.orthanc_last = hud.orthanc_floor;
    hud.orthanc_floor = floor;
    if (changed) hud.orthanc_timer = 1.5f;
}

static void wcat(uint16_t *d, const uint16_t *s)
{
    if (!d || !s) return;
    while (*d) d++;
    while ((*d++ = *s++) != 0) {}
}

void hud_update_orthanc(float dt)
{
    HudControl *r = R(HUD_ORTHANC, 0);
    int floor;
    if (hud.orthanc_timer > 0.0f) {
        hud.orthanc_timer = (float)((double)hud.orthanc_timer - (double)dt);
        double h = (double)1.5f * 0.5, t = hud.orthanc_timer;
        if (!(t < h)) {   /* the old floor fading out, then the new one in */
            alpha(r, hud_ftol((t - h) / h * 255.0));
            floor = hud.orthanc_last;
        } else if (t > 0.0) {
            alpha(r, hud_ftol((1.0 - t / h) * 255.0));
            floor = hud.orthanc_floor;
        } else {
            alpha(r, 0xff);
            floor = hud.orthanc_floor;
        }
    } else {
        alpha(r, 0xff);
        floor = hud.orthanc_floor;
    }
    /* "<string 0x78> <floor> <string 0x1c> 20" (0xC9120 copy, 0xC9150 append) */
    static const uint16_t space[2] = { ' ', 0 };
    uint16_t num[16];
    const uint16_t *s = hud_hooks.string ? hud_hooks.string(0x78) : NULL;
    int k = 0;
    if (s) while ((r->buf[k] = s[k]) != 0) k++;
    else r->buf[0] = 0;   /* (no text table: port only; the old text kept would grow every frame) */
    wcat(r->buf, space);
    hud_itoa(num, floor);
    wcat(r->buf, num);
    if (survival.on) {          /* (the port's) "Wave 3" */
        uint16_t wave[16];
        int w = 0;
        for (const char *c = survival_wave_word; *c && w < 15; c++) wave[w++] = (uint8_t)*c;
        wave[w] = 0;
        r->buf[0] = 0;
        wcat(r->buf, wave);
        hud_itoa(num, survival.wave);
        wcat(r->buf, num);
        return;
    }
    wcat(r->buf, space);
    wcat(r->buf, hud_hooks.string ? hud_hooks.string(0x1c) : NULL);
    wcat(r->buf, space);
    hud_itoa(num, 0x14);
    wcat(r->buf, num);
}

/* ---- the letterbox (turnOnLetterBox 0xCC3A0 / turnOffLetterBox 0xCC3F0) --------------------- */

void hud_letterbox_on(float t)
{
    if (t <= 0.0f) { hud.letterbox_state = 2; hud.letterbox_timer = 0.0f; return; }
    hud.letterbox_state = 0;
    hud.letterbox_timer = t;
    hud.letterbox_time = t;
}

void hud_letterbox_off(float t)
{
    if (t <= 0.0f) { hud.letterbox_state = 3; hud.letterbox_timer = 0.0f; return; }
    hud.letterbox_state = 1;
    hud.letterbox_timer = t;
    hud.letterbox_time = t;
}

/* ---- ClHudData ------------------------------------------------------------------------------ */

void hud_data_initialize(void)                  /* 0xD2D60 */
{
    memset(&hud_data, 0, sizeof hud_data);
    hud_data.hero_damage_kind = -1;
}

int hud_data_aux_on(int i) { return i >= 0 && i < HUD_AUX_COUNT ? hud_data.on[i] : 0; }
int hud_data_aux_hp(int i) { return i >= 0 && i < HUD_AUX_COUNT ? hud_data.hp_of[i] : 0; }
int hud_data_aux_max(int i) { return i >= 0 && i < HUD_AUX_COUNT ? hud_data.max_of[i] : -1; }
const char *hud_data_aux_name(int i) { return i >= 0 && i < HUD_AUX_COUNT ? hud_data.name[i] : NULL; }

uint8_t hud_data_take_shifted(void)
{
    uint8_t s = hud_data.shifted;
    hud_data.shifted = 0;
    return s;
}

/* setAuxObj 0xD2E80: the first free slot takes the object (none if it already has one) */
void hud_data_set_aux_obj(const char *name, Obj *o)
{
    for (int k = 0; k < HUD_AUX_COUNT; k++) {
        if (!hud_data.on[k]) { hud_data.obj[k] = o; hud_data.name[k] = name; return; }
        if (hud_data.obj[k] == o) return;
    }
}

/* setIsAuxOn 0xD30F0: on, or off - the slots below move up one */
void hud_data_set_is_aux_on(int on, Obj *o)
{
    int k = 0;
    while (k < HUD_AUX_COUNT && hud_data.obj[k] != o) k++;
    if (k == HUD_AUX_COUNT) return;
    if (on) { hud_data.on[k] = (uint8_t)on; return; }
    if (k == HUD_AUX_COUNT - 1 || !hud_data.on[k + 1]) { hud_data.on[k] = 0; hud_data.obj[k] = NULL; return; }
    for (int j = k;; j++) {
        hud_data.obj[j] = hud_data.obj[j + 1];
        hud_data.name[j] = hud_data.name[j + 1];
        hud_data.on[j] = 1;
        if (j + 1 == HUD_AUX_COUNT - 1 || !hud_data.on[j + 2]) {
            hud_data.on[j + 1] = 0;
            hud_data.obj[j + 1] = NULL;
            hud_data.shifted = 1;
            return;
        }
    }
}

void hud_data_reset_aux(void)
{
    memset(hud_data.on, 0, sizeof hud_data.on);
    memset(hud_data.obj, 0, sizeof hud_data.obj);
}

/* the health getters: ClGameObj::GetHealth 0x61240 (+0x2fc), CActor::GetMaxHealth 0x82670 (the
   player: 200 more per health upgrade) */
static int health_of(const Obj *o) { return o->health; }
static int max_health_of(const Obj *o)
{
    if (hud_hooks.max_health) return hud_hooks.max_health(o);
    if (o != world.player) return o->max_health;
    return hud_num_hp_upgrades() * 200 + o->max_health;
}

void hud_data_update(void)
{
    PlayerStats *s = gcfg_stats(gcfg_hero());
    Obj *p = world.player;
    hud_data.hero_damage_kind = s->damage_kind;
    hud_data.hp = p ? health_of(p) : 0;
    hud_data.max_hp = p ? max_health_of(p) : 0;
    hud_data.arrows = p ? p->arrow_count : 0;
    hud_data.max_arrows = p ? p->max_arrows : 0;
    hud_data.skill_points = (int32_t)((uint32_t)hud_ftol(s->mission_experience) + (uint32_t)s->skill_points);
    hud_data.f4acb6c = 100000;
    hud_data.experience = (int32_t)((uint32_t)hud_ftol(s->mission_experience) + (uint32_t)s->experience);
    for (int i = 0; i < HUD_AUX_COUNT; i++) {
        if (!hud_data.on[i]) continue;
        hud_data.hp_of[i] = health_of(hud_data.obj[i]);
        hud_data.max_of[i] = max_health_of(hud_data.obj[i]);
    }
    if (hud_data.boss[0]) {
        hud_data.boss_hp = health_of(hud_data.boss[0]);
        hud_data.boss_max = max_health_of(hud_data.boss[0]);
        for (int k = 1; k < 3; k++)
            if (hud_data.boss[k]) {
                hud_data.boss_hp += health_of(hud_data.boss[k]);
                hud_data.boss_max += max_health_of(hud_data.boss[k]);
            }
    }
}
