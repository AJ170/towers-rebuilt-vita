/* ClHud: the in-game display's state machine (see hud.h). Follows the Xbox code: every float
 * expression is done the way the x87 does it (in double, stored to float where the Xbox
 * stores), every float-to-int as __ftol (0xff7bc: truncation). */
#include "hud.h"
#include "hud_internal.h"
#include "player/player.h"
#include "world/actor.h"
#include "world/gamedata.h"
#include "world/service.h"
#include "world/progression.h"
#include "platform.h"

#include <math.h>
#include <string.h>

Hud hud;
HudData hud_data;
HudHooks hud_hooks;
uint32_t hud_texture[HUD_TEXTURES_MAX];

/* the records: the 21 elements one after the other (Xbox 0x1baae4 {records, count, id}) */
static const uint8_t el_count[HUD_ELEMENTS] = { 27, 16, 5, 5, 5, 5, 5, 5, 5, 5, 11, 7, 5, 7, 7, 7, 9, 7, 1, 7, 9 };
static uint16_t el_first[HUD_ELEMENTS];
HudControl hud_rec[HUD_RECORDS];

/* The records' templates (index, type, x, y, w, h, texture extent u / v, colour, shown, alignment,
   font, shadow - the first 0x34 bytes of each 0xDC-byte template; the rest is zero) are game data:
   they are read from the user's own Default.xbe (hud_load_layout), not kept in the port. Where
   ClHud::initialize (0xCF4B0, through 0xC88A0) copies them from, in hud.h's element order: */
static const uint32_t el_template[HUD_ELEMENTS] = {
    0x1b2110, 0x1b3848, 0x1b4608, 0x1b4a58, 0x1b4ea8, 0x1b52f8, 0x1b5748, 0x1b5b98, 0x1b5fe8, 0x1b6438,
    0x1b6888, 0x1b7808, 0x1b7e10, 0x1b7200, 0x1b8a20, 0x1b9028, 0x1b8260, 0x1b9630, 0x1baa00, 0x1b9c38,
    0x1ba240 };
static int32_t layout[HUD_RECORDS][13];
static int layout_state;   /* 0 not tried, 1 loaded, -1 failed */

/* a virtual address of the .xbe to its file offset (section headers: base +0x104, count +0x11c,
   headers at +0x120, 56 bytes each: +4 address, +8 size, +12 file offset, +16 file size) */
static long xbe_offset(const uint8_t *x, size_t len, uint32_t va, uint32_t need)
{
    uint32_t base, n, sh;
    memcpy(&base, x + 0x104, 4);
    memcpy(&n, x + 0x11c, 4);
    memcpy(&sh, x + 0x120, 4);
    for (uint32_t i = 0; i < n; i++) {
        size_t h = (size_t)(sh - base) + 56u * i;
        if (sh < base || h + 20 > len) return -1;
        uint32_t sva, svs, sra, srs;
        memcpy(&sva, x + h + 4, 4);
        memcpy(&svs, x + h + 8, 4);
        memcpy(&sra, x + h + 12, 4);
        memcpy(&srs, x + h + 16, 4);
        if (va >= sva && va - sva < svs && va - sva + need <= srs) {
            size_t o = (size_t)sra + (va - sva);
            return o + need <= len ? (long)o : -1;
        }
    }
    return -1;
}

int hud_load_layout_xbe(const uint8_t *x, size_t len)
{
    if (!x || len < 0x200 || memcmp(x, "XBEH", 4) != 0) return 0;
    int k = 0;
    for (int e = 0; e < HUD_ELEMENTS; e++)
        for (int i = 0; i < el_count[e]; i++, k++) {
            long o = xbe_offset(x, len, el_template[e] + 0xdcu * (uint32_t)i, 0x34);
            if (o < 0) return 0;
            for (int f = 0; f < 13; f++) {
                uint32_t v = (uint32_t)x[o + 4 * f] | (uint32_t)x[o + 4 * f + 1] << 8 |
                             (uint32_t)x[o + 4 * f + 2] << 16 | (uint32_t)x[o + 4 * f + 3] << 24;
                layout[k][f] = (int32_t)v;
            }
        }
    layout_state = 1;
    return 1;
}

int hud_load_layout(void)
{
    if (layout_state == 1) return 1;
    size_t len = 0;
    uint8_t *x = (uint8_t *)plat_file_load("default.xbe", &len);
    int ok = hud_load_layout_xbe(x, len);
    if (x) plat_free(x);
    if (!ok)
        plat_log(PLAT_LOG_ERROR, "HUD: %s in the data folder (%s): the HUD's layout is read from the "
                 "Xbox disc's Default.xbe", x ? "default.xbe is not the Xbox game's" : "no default.xbe",
                 plat_data_root() ? plat_data_root() : "?");
    layout_state = ok ? 1 : -1;
    return ok;
}

HudControl *R(int e, int i) { return &hud_rec[el_first[e] + i]; }

HudControl *hud_element(int e, int *n)
{
    if (e < 0 || e >= HUD_ELEMENTS) { if (n) *n = 0; return NULL; }
    if (n) *n = el_count[e];
    return R(e, 0);
}

int hud_enabled(int e) { return e >= 0 && e < HUD_ELEMENTS && hud.enabled[e]; }

/* __ftol: cut toward zero to 64 bits, the low 32 kept (NaN / out of range: 0) */
int32_t hud_ftol(double v)
{
    if (v != v || v >= 9223372036854775808.0 || v < -9223372036854775808.0) return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)v;
}

static void sfx(int sound) { if (hud_hooks.sfx) hud_hooks.sfx(sound); }

/* ---- the meters ---------------------------------------------------------------------------- */

/* updateMeter 0xCBA90: the bar's width toward cur / max of `width`, at most 5 units a call from
   the width last's value gave (or from where the bar is, when the value stayed); never 0 while
   cur > 0 */
void hud_update_meter(int cur, int last, int max, int width, HudControl *r)
{
    if (max < 1 || cur < 0) return;
    if (last > cur) {
        int a = hud_ftol((double)last / (double)max * (double)width);
        int b = hud_ftol((double)cur / (double)max * (double)width);
        r->w = a - 5 < b ? b : a - 5;
    } else if (last < cur) {
        int a = hud_ftol((double)last / (double)max * (double)width);
        int b = hud_ftol((double)cur / (double)max * (double)width);
        r->w = a + 5 <= b ? a + 5 : b;
    } else {
        int w = r->w;
        int b = hud_ftol((double)cur / (double)max * (double)width);
        if (w < b) r->w = w + 5 > b ? b : w + 5;
        else if (w > b) r->w = w - 5 >= b ? w - 5 : b;
    }
    if (r->w == 0 && cur > 0) r->w = 1;
}

/* updateReverseMeter 0xCBCD0: the same growing to the left (x moves with it); reset to empty
   when last is 0 (and cur > 0) */
void hud_update_reverse_meter(int cur, int last, int max, int width, HudControl *r)
{
    if (max < 1 || cur < 0) return;
    int w;
    if (cur > 0 && last == 0) { w = 0; r->w = 0; }
    else w = r->w;
    int b = hud_ftol((double)cur / (double)max * (double)width);
    if (b == w) return;
    int d = b - w;
    if ((d < 0 ? -d : d) > 5) d = d < 1 ? -5 : 5;
    r->w += d;
    r->x -= d;
    if (r->w == 0 && cur > 0) { r->w = 1; r->x -= 1; }
}

/* 0xCBD60: the experience just gained, a box from y of the gained part's height, fading */
static void xp_gain(int cur, int last, int max, int width, int y, HudControl *r)
{
    if (cur < last) r->shown = 0;
    if (last < cur) {
        int a = hud_ftol((double)cur / (double)max * (double)width);
        int b = hud_ftol((double)last / (double)max * (double)width);
        r->h = a - b;
        r->y = y;
        r->shown = 1;
        r->argb = 0xffffffffu;
        return;
    }
    if (r->shown) {
        uint8_t a = (uint8_t)(r->argb >> 24);
        if (a >= 10) { alpha(r, a - 10); return; }
        r->shown = 0;
    }
}

/* ---- initialize ---------------------------------------------------------------------------- */

void hud_textures_from(const uint8_t *present, int n)
{
    memset(hud_texture, 0, sizeof hud_texture);
    for (int i = 0; i < n && i < HUD_TEXTURES_MAX; i++) if (present[i]) hud_texture[i] = (uint32_t)i + 1;
}

/* getNumHPUpgrades 0xCCA50: the highest health upgrade owned (abilities 0x15 .. 0x1a), 0 none */
int hud_num_hp_upgrades(void)
{
    for (int ab = 0x1a, n = 6; ab >= 0x15; ab--, n--)
        if (gcfg_has_ability(ab, gcfg_hero())) return n;
    return 0;
}

/* initTextures 0xCCC10 (without the loading: hud_texture[] is filled by the caller) */
void hud_init_textures(void)
{
    const uint32_t *t = hud_texture;
    R(HUD_PLAYER, 16)->tex = t[0x0];
    R(HUD_EXPERIENCE, 5)->start = (float)((double)hud.two_pi * 0.25 - 0.2247);
    R(HUD_PLAYER, 7)->tex = t[0x7];
    R(HUD_PLAYER, 8)->tex = t[0x7];
    R(HUD_PLAYER, 0)->tex = t[0x1];
    R(HUD_PLAYER, 24)->tex = t[0x6];
    for (int e = HUD_AUX1; e <= HUD_AUX5; e++) { R(e, 1)->tex = t[0x7]; R(e, 2)->tex = t[0x7]; }
    R(HUD_PLAYER, 25)->tex = t[0xd];
    for (int e = HUD_AUX1; e <= HUD_AUX5; e++) R(e, 0)->tex = t[0x1d];
    R(HUD_EXPERIENCE, 6)->tex = t[0x14];
    R(HUD_EXPERIENCE, 3)->tex = t[0x15];
    R(HUD_EXPERIENCE, 4)->tex = t[0xa];
    R(HUD_EXPERIENCE, 0)->tex = t[0x18];
    R(HUD_EXPERIENCE, 1)->tex = t[0xc];
    R(HUD_EXPERIENCE, 2)->tex = t[0xc];
    R(HUD_EXPERIENCE, 11)->tex = t[0xe];
    R(HUD_EXPERIENCE, 12)->tex = t[0x1c];
    R(HUD_EXPERIENCE, 13)->tex = t[0xf];
    R(HUD_EXPERIENCE, 7)->tex = t[0x1a];
    R(HUD_EXPERIENCE, 8)->tex = t[0x19];
    R(HUD_EXPERIENCE, 11)->shown = 0;
    R(HUD_EXPERIENCE, 12)->shown = 0;
    R(HUD_EXPERIENCE, 13)->shown = 0;
    R(HUD_EXPERIENCE, 9)->tex = t[0x1b];
    R(HUD_EXPERIENCE, 7)->shown = 0;
    R(HUD_EXPERIENCE, 8)->shown = 0;
    R(HUD_EXPERIENCE, 9)->shown = 0;
    R(HUD_EXPERIENCE, 5)->tex = t[0x16];
    R(HUD_EXPERIENCE, 10)->tex = t[0x17];
    R(HUD_EXPERIENCE, 10)->shown = 0;
    R(HUD_EXPERIENCE, 14)->shown = 0;
    R(HUD_EXPERIENCE, 5)->sweep = 0.0f;
    /* the health upgrades: pieces 1..n of the sword's three rows (records n, 9 + n, 16 + n), the
       last one's own textures; the grey bar (record 9) as long as the pieces */
    int n = hud_num_hp_upgrades(), len = 0;
    hud.upgrade_length = 0;
    if (n == 0) {
        for (int k = 1; k <= 6; k++) R(HUD_PLAYER, k)->shown = R(HUD_PLAYER, 9 + k)->shown = R(HUD_PLAYER, 16 + k)->shown = 0;
        R(HUD_PLAYER, 9)->shown = 0;
        return;
    }
    for (int k = 6; k > n; k--) R(HUD_PLAYER, k)->shown = R(HUD_PLAYER, 9 + k)->shown = R(HUD_PLAYER, 16 + k)->shown = 0;
    /* the last piece (the loop counts n - (n - 1) = 1 piece) */
    R(HUD_PLAYER, n)->shown = R(HUD_PLAYER, 9 + n)->shown = R(HUD_PLAYER, 16 + n)->shown = 1;
    R(HUD_PLAYER, n)->tex = t[0x3];
    R(HUD_PLAYER, 9 + n)->tex = t[0x2];
    len = 0x1c;
    hud.upgrade_length = len;
    if (n - 1 > 0) {
        len += (n - 1) * 0x1b;
        hud.upgrade_length = len;
        for (int k = n - 1; k > 0; k--) {
            R(HUD_PLAYER, k)->shown = R(HUD_PLAYER, 9 + k)->shown = R(HUD_PLAYER, 16 + k)->shown = 1;
            R(HUD_PLAYER, k)->tex = t[0x5];
            R(HUD_PLAYER, 9 + k)->tex = t[0x4];
        }
    }
    R(HUD_PLAYER, 9)->w = len;
    R(HUD_PLAYER, 9)->tex = t[0x7];
    R(HUD_PLAYER, 9)->shown = 1;
}

/* initialize 0xCF4B0 */
void hud_initialize(void)
{
    int k = 0;
    for (int e = 0; e < HUD_ELEMENTS; e++) { el_first[e] = (uint16_t)k; k += el_count[e]; }
    memset(hud_rec, 0, sizeof hud_rec);
    if (layout_state == 0) hud_load_layout();   /* (failed: the records stay empty, nothing shows) */
    for (int i = 0; i < HUD_RECORDS; i++) {
        const int32_t *v = layout[i];
        HudControl *r = &hud_rec[i];
        r->index = v[0]; r->type = v[1]; r->x = v[2]; r->y = v[3]; r->w = v[4]; r->h = v[5];
        r->tu = v[6]; r->tv = v[7]; r->argb = (uint32_t)v[8]; r->shown = (uint8_t)v[9];
        r->align = v[10]; r->font = v[11]; r->shadow = v[12];
    }
    /* what initialize leaves as it was */
    Hud keep = hud;
    memset(&hud, 0, sizeof hud);
    hud.two_pi = keep.two_pi ? keep.two_pi : (float)((double)3.1415927410125732f + (double)3.1415927410125732f);
    hud.orc_kill_max = keep.orc_kill_max;
    hud.orc_kill_cur = keep.orc_kill_cur;
    hud.ctrl_button = keep.ctrl_button;
    hud.orthanc_last = keep.orthanc_last;
    hud.fader_mode = keep.fader_mode;       /* (the fader: only its colour is set) */
    hud.fader_alpha = keep.fader_alpha;
    hud.fader_rate = keep.fader_rate;
    hud.draw_hud = 1;
    hud.enabled[HUD_PLAYER] = 1;
    hud.enabled[HUD_EXPERIENCE] = 1;
    /* the arrow count and its picture: not in the first two missions' files */
    int mf = gcfg_mission_file;   /* getMissionFile 0xd1bf0 */
    uint8_t arrows = mf != 0 && mf != 1;
    R(HUD_PLAYER, 26)->shown = R(HUD_PLAYER, 24)->shown = R(HUD_PLAYER, 25)->shown = arrows;
    hud.health_flash = 0.4f;
    hud.target_kind = -1;
    hud.target_anim = -1;
    hud.meter_max = 100.0f;
    hud.letterbox_state = 3;
    hud.letterbox_time = 1.0f;
    hud.villagers = 8;
    hud.orthanc_floor = 1;
    hud.fader_rgb[0] = hud.fader_rgb[1] = hud.fader_rgb[2] = 0;   /* ClFader::setColor 0x3ebe0 */
    hud_init_textures();
}

/* ---- the player element: the health sword and the arrows (0xCCF30, 0xCBB80) ---------------- */

/* a pair of records crossfading with a timer: above half its time the first fades out of the
   second, below half the second fades back */
static void health_bar(void)
{
    if (hud.max_hp < 1 || hud.cur_hp < 0) return;
    int cur = hud.cur_hp;
    double len = (double)hud.upgrade_length + 181.0;
    int w;
    if (hud.last_hp > cur) {
        int a = hud_ftol((double)hud.last_hp / (double)hud.max_hp * len);
        int b = hud_ftol((double)cur / (double)hud.max_hp * len);
        w = a - 5 < b ? b : a - 5;
    } else if (hud.last_hp < cur) {
        int a = hud_ftol((double)hud.last_hp / (double)hud.max_hp * len);
        int b = hud_ftol((double)cur / (double)hud.max_hp * len);
        w = a + 5 > b ? b : a + 5;
    } else {
        w = R(HUD_PLAYER, 8)->w + R(HUD_PLAYER, 9)->w;
        int b = hud_ftol((double)cur / (double)hud.max_hp * len);
        if (w < b) { w += 5; if (w > b) w = b; }
        else if (w > b) { w -= 5; if (w < b) w = b; }
    }
    if (w > 0xb5) {
        R(HUD_PLAYER, 9)->w = w - 0xb5;
        alpha(R(HUD_PLAYER, 8), 0xff);
        R(HUD_PLAYER, 8)->w = 0xb5;
        R(HUD_PLAYER, 7)->w = 0xb5;
        return;
    }
    R(HUD_PLAYER, 8)->w = w;
    R(HUD_PLAYER, 7)->w = w;
    alpha(R(HUD_PLAYER, 8), hud_ftol((double)w * (double)0.005524862091988325f * 255.0));
    R(HUD_PLAYER, 9)->w = 0;
    if (w == 0 && cur > 0) { R(HUD_PLAYER, 8)->w = 1; R(HUD_PLAYER, 7)->w = 1; }
}

static void update_player_element(float dt)
{
    const uint32_t *t = hud_texture;
    if (hud.last_arrows < hud_data.arrows) hud.arrow_flash = 0.28f;
    hud.last_arrows = hud_data.arrows;
    int hp = hud_data.hp;
    hud.last_hp = hud.cur_hp;
    if (hud.cur_hp > hp) { hud.main_flash = 0.28f; R(HUD_PLAYER, 23)->tex = t[0x8]; }
    else if (hud.cur_hp < hp) { hud.main_flash = 0.28f; R(HUD_PLAYER, 23)->tex = t[0x9]; }
    /* low health: the bar flashes white with the health flash timer */
    if ((double)hud.cur_hp <= (double)hud.max_hp * 0.2 && (double)0.4f * 0.5 < (double)hud.health_flash) {
        R(HUD_PLAYER, 7)->argb = 0xffffffffu;
        R(HUD_PLAYER, 8)->argb = 0xffffffffu;
    } else {
        R(HUD_PLAYER, 7)->argb = 0xff00048bu;
        R(HUD_PLAYER, 8)->argb = 0xff00c747u;
    }
    int n = hud_num_hp_upgrades();
    if (n != 0) {   /* the upgrade pieces' glow: hurt or healed */
        for (int k = n; k > n - 1; k--) {
            if (hud.cur_hp > hp) R(HUD_PLAYER, 16 + k)->tex = t[0x10];
            else if (hud.cur_hp < hp) R(HUD_PLAYER, 16 + k)->tex = t[0x11];
        }
        for (int k = n - 1; k > 0; k--) {
            if (hud.cur_hp > hp) R(HUD_PLAYER, 16 + k)->tex = t[0x12];
            else if (hud.cur_hp < hp) R(HUD_PLAYER, 16 + k)->tex = t[0x13];
        }
    }
    hud.max_hp = hud_data.max_hp;
    hud.cur_hp = hp;
    if (hud.main_flash > 0.0f) hud.main_flash = (float)((double)hud.main_flash - (double)dt);
    double h = (double)0.28f * 0.5;
    if ((double)hud.main_flash >= h) {
        double u = ((double)hud.main_flash - h) / h;
        int a = hud_ftol(255.0 * u), b = hud_ftol((1.0 - u) * 255.0);
        alpha(R(HUD_PLAYER, 16), a);
        alpha(R(HUD_PLAYER, 23), b);
        for (int k = 0; k < n; k++) { alpha(R(HUD_PLAYER, 10 + k), a); alpha(R(HUD_PLAYER, 17 + k), b); }
    } else if (hud.main_flash > 0.0f) {
        double u = (double)hud.main_flash / h;
        int a = hud_ftol(255.0 * u), b = hud_ftol((1.0 - u) * 255.0);
        alpha(R(HUD_PLAYER, 23), a);
        alpha(R(HUD_PLAYER, 16), b);
        for (int k = 0; k < n; k++) { alpha(R(HUD_PLAYER, 17 + k), a); alpha(R(HUD_PLAYER, 10 + k), b); }
    } else {
        alpha(R(HUD_PLAYER, 16), 0xff);
        alpha(R(HUD_PLAYER, 23), 0);
        for (int k = 0; k < n; k++) { alpha(R(HUD_PLAYER, 10 + k), 0xff); alpha(R(HUD_PLAYER, 17 + k), 0); }
    }
    /* the arrows: the count (0xC91A0: sprintf "%d" into the record's own text) and its glow */
    if (hud.arrow_flash > 0.0f) hud.arrow_flash = (float)((double)hud.arrow_flash - (double)dt);
    hud_itoa(R(HUD_PLAYER, 26)->buf, hud.last_arrows);
    h = (double)0.28f * 0.5;
    if ((double)hud.arrow_flash >= h) {
        double u = ((double)hud.arrow_flash - h) / h;
        alpha(R(HUD_PLAYER, 24), hud_ftol(255.0 * u));
        alpha(R(HUD_PLAYER, 25), hud_ftol((1.0 - u) * 255.0));
    } else if (hud.arrow_flash > 0.0f) {
        double u = (double)hud.arrow_flash / h;
        alpha(R(HUD_PLAYER, 25), hud_ftol(255.0 * u));
        alpha(R(HUD_PLAYER, 24), hud_ftol((1.0 - u) * 255.0));
    } else {
        alpha(R(HUD_PLAYER, 24), 0xff);
        alpha(R(HUD_PLAYER, 25), 0);
    }
    health_bar();
}

void hud_itoa(uint16_t *dst, int v)
{
    char s[16];
    int n = 0;
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    char tmp[12];
    int k = 0;
    do { tmp[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) s[n++] = '-';
    while (k) s[n++] = tmp[--k];
    for (int i = 0; i < n; i++) dst[i] = (uint16_t)s[i];
    dst[n] = 0;
}

/* ---- the experience element: experience, level up, kill meter, pop-ups (0xCF9A0) ----------- */

/* 0xCD2A0: the kill's grade (record 14, flying in) and its emblem (record 10, growing) */
static void grade_popup(float dt)
{
    if (!(hud.grade_timer > 0.0f)) return;
    double t0 = (double)hud.grade_timer - (double)dt;
    hud.grade_timer = (float)t0;
    HudControl *g = R(HUD_EXPERIENCE, 14), *e = R(HUD_EXPERIENCE, 10);
    if (!(t0 > 0.0)) { hud.grade_timer = 0.0f; g->shown = 0; e->shown = 0; return; }
    g->shown = 1;
    double h = (double)1.0f * 0.5;
    double t = hud.grade_timer;
    if (t < h) {
        double u = t / h;
        alpha(g, hud_ftol(255.0 * u));
        u = 1.0 - u;
        g->x = hud_ftol(85.0 - 43.0 * u);
        g->y = hud_ftol(285.0 - u * 0.0);
    } else {
        alpha(g, 0xff);
        g->x = 0x55;
        g->y = 0x11d;
    }
    if (t < h) {
        alpha(e, hud_ftol(t / h * 255.0));
        e->w = e->h = 0x40;
        e->x = 0x20;
        e->y = 0x17b;
    } else {
        double v = (t - h) / h * 64.0;
        alpha(e, 0xff);
        e->w = e->h = hud_ftol(64.0 + v);
        v *= 0.5;
        e->x = hud_ftol(32.0 - v);
        e->y = hud_ftol(379.0 - v);
    }
}

/* the kill grade pop-up (0xCB9D0): grade 0 (A) .. 3, its colour and text (strings 450-453) */
void hud_kill_grade(int grade)
{
    static const uint32_t colour[4] = { 0xff3e6e66u, 0xffc1c5b9u, 0xff5175a7u, 0xff383994u };
    hud.grade_timer = 1.0f;
    R(HUD_EXPERIENCE, 10)->shown = 1;
    R(HUD_EXPERIENCE, 14)->shown = 1;
    if (grade < 0 || grade > 3) return;
    R(HUD_EXPERIENCE, 14)->argb = colour[grade];
    R(HUD_EXPERIENCE, 14)->text = HUD_TEXT_STRING(0x1c2 + grade);
}

/* 0xCE250: the kill meter's arc end marker (record 6, at the end of arc record 5) and its glow */
static void meter_marker(float dt)
{
    HudControl *a = R(HUD_EXPERIENCE, 5), *m = R(HUD_EXPERIENCE, 6);
    if (hud.meter_rise > 0.0f && (hud.meter_rise = (float)((double)hud.meter_rise - (double)dt)) > 0.0f)
        alpha(m, hud_ftol((double)hud.meter_rise / (double)0.5f * 255.0));
    else
        m->shown = 0;
    float r = (float)(a->w - 8);
    double ang = (double)a->sweep;
    if (a->h == 1) ang = (double)a->sweep * -1.0;
    ang += (double)a->start;
    m->x = hud_ftol(cos(ang) * (double)r + (double)a->x - 8.0);
    m->y = hud_ftol((double)a->y - sin(ang) * (double)r - 8.0);
}

/* 0xCF910 + 0xCD420: the kill meter's arc and the "perfect" glow (records 7-9) */
static void kill_meter(float dt)
{
    PlayerStats *s = gcfg_stats(gcfg_hero());
    hud.meter_last = hud.meter_cur;
    hud.meter_cur = s->meter.value;
    if (!(hud.meter_max <= 0.0f) && !(hud.meter_cur < 0.0f))
        R(HUD_EXPERIENCE, 5)->sweep = (float)(((double)hud.two_pi - 0.4494) * ((double)hud.meter_cur / (double)hud.meter_max));
    if (hud.meter_last < hud.meter_cur) {
        hud.meter_rise = 0.5f;
        R(HUD_EXPERIENCE, 6)->shown = 1;
    }
    meter_marker(dt);
    /* 0xCD420 */
    float dur = s->meter.perfect_duration, t = s->meter.perfect_time;
    if (t == dur) sfx(0xab1);
    HudControl *p7 = R(HUD_EXPERIENCE, 7), *p8 = R(HUD_EXPERIENCE, 8), *p9 = R(HUD_EXPERIENCE, 9);
    if (!(t > 0.0f)) {
        alpha(R(HUD_EXPERIENCE, 5), 0xff);
        p7->shown = p8->shown = p9->shown = 0;
        return;
    }
    p7->shown = p8->shown = p9->shown = 1;
    double m = fmod((double)t, 1.25);
    int a;
    if (m > (double)0.625f) {
        a = hud_ftol((1.0 - (m - (double)0.625f) * (double)1.6f) * 153.0 + 102.0);
    } else {
        m *= (double)1.6f;
        if (t > 0.625f) a = hud_ftol(m * 153.0 + 102.0);
        else { a = hud_ftol(m * 255.0); alpha(R(HUD_EXPERIENCE, 5), a); }
    }
    alpha(p7, a); alpha(p8, a); alpha(p9, a);
}

/* 0xCD570: the ability's name (record 15, flying in) */
static void combo_popup(float dt)
{
    HudControl *c = R(HUD_EXPERIENCE, 15);
    if (hud.combo_timer > 0.0f) {
        double t0 = (double)hud.combo_timer - (double)dt;
        hud.combo_timer = (float)t0;
        if (t0 > 0.0) {
            c->shown = 1;
            double h = (double)1.0f * 0.5, t = hud.combo_timer;
            if (!(t < h)) { alpha(c, 0xff); c->x = 0x73; c->y = 0x170; return; }
            double u = t / h;
            alpha(c, hud_ftol(255.0 * u));
            u = 1.0 - u;
            c->x = hud_ftol(115.0 - 73.0 * u);
            c->y = hud_ftol(368.0 - u * -50.0);
            return;
        }
        hud.combo_timer = 0.0f;
    }
    c->shown = 0;
}

static void update_experience_element(float dt)
{
    hud.xp_last = hud.xp_cur;
    PlayerStats *s = gcfg_stats(gcfg_hero());
    if (s->level < 9) {
        int base = stats_experience_this_level(s);
        hud.xp_needed = stats_experience_next_level(s) - base;
        hud.xp_cur = (int32_t)((uint32_t)hud_ftol(s->mission_experience) + (uint32_t)s->experience - (uint32_t)base);
    } else {
        hud.xp_needed = 10000;
        hud.xp_cur = (int32_t)((uint32_t)hud_ftol(s->mission_experience) + (uint32_t)s->experience) % 10000;
    }
    uint8_t up = s->leveled_up;
    s->leveled_up = 0;
    if (up) {
        sfx(0xaaf);
        R(HUD_EXPERIENCE, 11)->shown = R(HUD_EXPERIENCE, 12)->shown = R(HUD_EXPERIENCE, 13)->shown = 1;
        hud.level_up_timer = 7.0f;
    }
    grade_popup(dt);
    kill_meter(dt);
    combo_popup(dt);
    int need = hud.xp_needed, cur = hud.xp_cur, y;
    HudControl *bar = R(HUD_EXPERIENCE, 1);
    if (need < 1 || cur < 0) { bar->h = 0; y = 0x195; }
    else { bar->h = hud_ftol((double)cur / (double)need * 87.0); y = 0x195 - bar->h; }
    bar->y = y;
    /* the level up: the words (records 11, 12) and the star (13) */
    HudControl *l1 = R(HUD_EXPERIENCE, 11), *l2 = R(HUD_EXPERIENCE, 12), *st = R(HUD_EXPERIENCE, 13);
    int star = 0;   /* 1: the star's own animation set its alpha */
    if (hud.level_up_timer > 0.0f &&
        (hud.level_up_timer = (float)((double)hud.level_up_timer - (double)dt)) > 0.0f) {
        double t = hud.level_up_timer;
        double m = fmod(t, 1.0);
        float k = (float)((double)7.0f - 1.0);
        if (!(t < (double)k)) {
            double u = t - (double)k;
            int a = hud_ftol((1.0 - u) * 255.0);
            alpha(l1, a); alpha(l2, a);
            alpha(st, hud_ftol(255.0 * u));
            int c = hud_ftol(48.0 * u);
            st->x = 7 - c;
            st->y = 0x10b - c;
            c = hud_ftol(u * -96.0);
            st->w = st->h = 0x80 - c;
            star = 1;
        } else if (m > 0.5) {
            int a = hud_ftol((m - 0.5) * 2.0 * 255.0);
            alpha(l1, a); alpha(l2, a);
        } else {
            int a = hud_ftol((1.0 - (m + m)) * 255.0);
            if (t > 0.5) { alpha(l2, a); alpha(l1, a); }
            else { alpha(l2, 0); alpha(l1, a); }
        }
    } else {
        alpha(l1, 0xff);
    }
    if (!star) alpha(st, 0);
    xp_gain(hud.xp_cur, hud.xp_last, hud.xp_needed, 0x57, y, R(HUD_EXPERIENCE, 2));
}

/* usedAbility 0xCCB30: a special move (0x1b .. 0x23) the hero owns shows its name for 1 s */
void hud_used_ability(int ability)
{
    if (ability < 0x1b || ability > 0x23) return;
    if (!gcfg_has_ability(ability, gcfg_hero())) return;
    hud.combo_timer = 1.0f;
    uint32_t id;
    switch (gcfg_hero()) {
    case 1: case 4: id = hud_ability_string(ability, 0); break;
    case 2: id = hud_ability_string(ability, 1); break;
    case 3: id = hud_ability_string(ability, 2); break;
    default: id = (uint32_t)ability; break;
    }
    R(HUD_EXPERIENCE, 15)->text = HUD_TEXT_STRING(id);
}

/* ---- the elements' switches ---------------------------------------------------------------- */

void hud_disable_element(int e) { hud.enabled[e] = 0; }
void hud_toggle_element(int e, int on) { if (on) hud_enable_element(e); else hud.enabled[e] = 0; }

void hud_player_death(void)
{
    for (int e = 0; e < HUD_ELEMENTS; e++) hud_disable_element(e);
    hud_data_reset_aux();
}

/* ---- tick 0xCFC50 ---------------------------------------------------------------------------- */
void hud_tick(float dt)
{
    hud_data_update();
    double f = (double)hud.health_flash - (double)dt;
    hud.health_flash = (float)f;
    if (f < 0.0) {
        do f = (double)0.4f - f; while (f < 0.0);
        hud.health_flash = (float)f;
    }
    if (hud.enabled[HUD_EXPERIENCE] && hud_bard_draws_player_hud()) update_experience_element(dt);
    for (int i = 0; i < HUD_AUX_COUNT; i++)
        if (!hud.enabled[HUD_AUX1 + i] && hud_data_aux_on(i)) {
            sfx(0xa8c);
            hud.aux_white[i] = 1.0f;
        }
    if (hud.enabled[HUD_PLAYER]) update_player_element(dt);
    uint8_t shifted = hud_data_take_shifted();
    for (int i = 0; i < HUD_AUX_COUNT; i++) hud_update_aux(i, shifted, dt);
    if (hud.enabled[HUD_17TOP]) hud_update_17top(dt);
    if (hud.enabled[HUD_VILLAGERS]) hud_update_villagers(dt);
    if (hud.enabled[HUD_CONTROLLER]) hud_update_controller(dt);
    if (hud.enabled[HUD_ORC_HEALTH]) hud_update_orc_health(dt);
    if (hud.enabled[HUD_SHARKU]) hud_update_boss(HUD_SHARKU, dt);
    if (hud.enabled[HUD_TROLL]) hud_update_boss(HUD_TROLL, dt);
    if (hud.enabled[HUD_SARUMAN]) hud_update_boss(HUD_SARUMAN, dt);
    if (hud.enabled[HUD_LURTZ]) hud_update_boss(HUD_LURTZ, dt);
    if (hud.enabled[HUD_ORTHANC]) hud_update_orthanc(dt);
    if (hud.enabled[HUD_WATCHER]) hud_update_boss(HUD_WATCHER, dt);
    if (hud.enabled[HUD_CATAPULT]) hud_update_boss(HUD_CATAPULT, dt);
    hud_letterbox_tick(dt);
    hud_fader_tick(dt);
}

/* the end of tick 0xCFC50: the letterbox's timer */
void hud_letterbox_tick(float dt)
{
    hud.letterbox_timer = (float)((double)hud.letterbox_timer - (double)dt);
    if (hud.letterbox_timer < 0.0f) {
        hud.letterbox_timer = 0.0f;
        if (hud.letterbox_state == 0) hud.letterbox_state = 2;
        else if (hud.letterbox_state == 1) hud.letterbox_state = 3;
    }
}

/* ClFader::tick 0x3ec40 on the in-game fader (x87: the sum is compared before it is rounded) */
void hud_fader_tick(float dt)
{
    double v;
    switch (hud.fader_mode) {
    case 1:
        v = (double)dt * (double)hud.fader_rate + (double)hud.fader_alpha;
        hud.fader_alpha = (float)v;
        if (v > 1.0) { hud.fader_alpha = 1.0f; hud.fader_mode = 2; }
        break;
    case 3:
        v = (double)hud.fader_alpha - (double)dt * (double)hud.fader_rate;
        hud.fader_alpha = (float)v;
        if (v < 0.0) { hud.fader_alpha = 0.0f; hud.fader_mode = 4; }
        break;
    case 4: hud.fader_mode = 5; break;
    case 5: hud.fader_mode = 0; break;
    default: break;
    }
}

/* ---- the hooks --------------------------------------------------------------------------------- */

static void (*camera_death)(Obj *o);

/* CActor::Die on the player (0x838e0): the camera's death view (0x69130, set before), then every
   element off and the aux slots cleared */
static void player_death(Obj *o)
{
    if (camera_death) camera_death(o);
    hud_player_death();
}

static void kill_grade(int grade, Obj *enemy) { (void)enemy; hud_kill_grade(grade); }

void hud_connect_hooks(void)
{
    player_hooks.hud_used_ability = hud_used_ability;
    player_hooks.hud_kill = kill_grade;
    damage_hooks.meter_now = hud_17top_curr;
    damage_hooks.meter_max = hud_17top_max;
    damage_hooks.meter_set = hud_set_17top_curr;
    if (actor_hooks.player_death != player_death) {
        camera_death = actor_hooks.player_death;
        actor_hooks.player_death = player_death;
    }
}
