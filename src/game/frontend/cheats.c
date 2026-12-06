/* ClCheatCodes: see cheats.h. */
#include "cheats.h"
#include "frontend.h"
#include "bard/bard.h"
#include "player/player.h"
#include "world/gamedata.h"
#include "world/object.h"
#include "world/progression.h"
#include "platform.h"

#include <string.h>

CheatCode cheat_codes[CHEAT_CODES];
int32_t cheat_entry[4];
int32_t cheat_entry_index;
uint8_t cheat_mini_enemies;
CheatHooks cheat_hooks;
uint32_t cheat_pad_held, cheat_pad_used, cheat_pad_taken;

static int codes_state;     /* 0 not tried, 1 loaded, -1 failed */

/* ---- the code list from the .xbe (scCodes, 13 records of 0x18 bytes at 0x1b13d0) ---- */
#define CODES_VA 0x1b13d0u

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

static int known_effect(uint32_t a)
{
    switch (a) {
    case CHEAT_FX_LEVEL2: case CHEAT_FX_LEVEL3: case CHEAT_FX_LEVEL4: case CHEAT_FX_LEVEL5:
    case CHEAT_FX_MINI: case CHEAT_FX_INF_MISSILES: case CHEAT_FX_DEVASTATING: case CHEAT_FX_MISSILES:
    case CHEAT_FX_EXP: case CHEAT_FX_HEALTH: case CHEAT_FX_INVULNERABLE: case CHEAT_FX_ALL_SKILLS:
    case CHEAT_FX_SLOW:
        return 1;
    }
    return 0;
}

int cheats_load_xbe(const uint8_t *x, size_t len)
{
    if (!x || len < 0x200 || memcmp(x, "XBEH", 4) != 0) return 0;
    long o = xbe_offset(x, len, CODES_VA, CHEAT_CODES * 0x18u);
    if (o < 0) return 0;
    CheatCode c[CHEAT_CODES];
    for (int i = 0; i < CHEAT_CODES; i++) {
        int32_t f[6];
        for (int k = 0; k < 6; k++) {
            const uint8_t *p = x + o + 0x18 * i + 4 * k;
            f[k] = (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
        }
        for (int k = 0; k < 4; k++) {
            int b = f[k];
            if (!((b >= FE_BTN_UP && b <= FE_BTN_RIGHT) || (b >= FE_BTN_X && b <= FE_BTN_B))) return 0;
            c[i].button[k] = b;
        }
        c[i].effect = (uint32_t)f[4];
        c[i].need = f[5];
        if (!known_effect(c[i].effect) || c[i].need < 0 || c[i].need > 2) return 0;
    }
    memcpy(cheat_codes, c, sizeof c);
    codes_state = 1;
    return 1;
}

int cheats_load(void)
{
    if (codes_state == 1) return 1;
    size_t len = 0;
    uint8_t *x = (uint8_t *)plat_file_load("default.xbe", &len);
    int ok = cheats_load_xbe(x, len);
    if (x) plat_free(x);
    if (!ok)
        plat_log(PLAT_LOG_ERROR, "cheats: %s in the data folder (%s): the cheat codes are read from the "
                 "Xbox disc's Default.xbe", x ? "default.xbe is not the Xbox game's" : "no default.xbe",
                 plat_data_root() ? plat_data_root() : "?");
    codes_state = ok ? 1 : -1;
    return ok;
}

/* ---- the pad ---- */
void cheats_pad_frame(uint32_t held)
{
    cheat_pad_held = held;
    cheat_pad_used &= held;
    cheat_pad_taken = 0;
}

static int pad_held(int b)                                                  /* ClPad::get 0xe88b0 */
{
    if (cheat_hooks.held) return cheat_hooks.held(b) != 0;
    uint32_t m = FE_BIT(b);
    return (cheat_pad_held & m) && !(cheat_pad_used & m);
}

static int pad_pressed(int b)                                       /* getAndDebounce 0xe8960 */
{
    if (cheat_hooks.pressed) return cheat_hooks.pressed(b) != 0;
    if (!pad_held(b)) return 0;
    cheat_pad_used |= FE_BIT(b);
    cheat_pad_taken |= FE_BIT(b);
    return 1;
}

/* ---- the effects ---- */
static PlayerAbilities *abilities(void) { return gcfg_abilities(gcfg_hero()); }   /* 0x98ed0 */
static PlayerStats *stats(void) { return gcfg_stats(gcfg_hero()); }               /* 0x98ee0 */

static void give(const uint8_t *list, int n)
{
    PlayerAbilities *a = abilities();
    for (int i = 0; i < n; i++) abil_give(a, list[i]);
}
#define GIVE(...) do { static const uint8_t l_[] = { __VA_ARGS__ }; give(l_, (int)sizeof l_); } while (0)

static void first_skills(void)                                              /* 0xc5700 */
{
    GIVE(0x00, 0x01, 0x04, 0x02, 0x03, 0x05, 0x0a, 0x10);
}

static void level2_skills(void)                                             /* 0xc5760 */
{
    switch (gcfg_hero()) {
    case 1: case 4: GIVE(0x0b, 0x24, 0x1b, 0x1f, 0x0d, 0x15); break;
    case 2: GIVE(0x0b, 0x0d, 0x1b, 0x1f, 0x15, 0x11); break;
    case 3: GIVE(0x0b, 0x0d, 0x1b, 0x1f, 0x15, 0x16); break;
    }
}

static void level3_skills(void)                                             /* 0xc5840 */
{
    switch (gcfg_hero()) {
    case 1: case 4: GIVE(0x21, 0x0c, 0x1d, 0x1e, 0x11, 0x16); break;
    case 2: GIVE(0x21, 0x0c, 0x24, 0x1d, 0x1e, 0x12); break;
    case 3: GIVE(0x21, 0x0c, 0x24, 0x1d, 0x1e, 0x17); break;
    }
}

static void level4_skills(void)                                             /* 0xc5920 */
{
    switch (gcfg_hero()) {
    case 1: case 4: GIVE(0x22, 0x1c, 0x17, 0x0e, 0x25); break;
    case 2: GIVE(0x22, 0x1c, 0x13, 0x16, 0x0e); break;
    case 3: GIVE(0x22, 0x1c, 0x18, 0x19, 0x11, 0x0e); break;
    }
}

static void level5_skills(void)                                             /* 0xc59f0 */
{
    switch (gcfg_hero()) {
    case 1: case 4: GIVE(0x23, 0x20, 0x18, 0x0f, 0x12); break;
    case 2: GIVE(0x23, 0x20, 0x14, 0x27); break;
    case 3: GIVE(0x23, 0x1a, 0x20, 0x0f, 0x12, 0x26); break;
    }
}

static void mini_enemies(void)                                  /* 0xc5ab0 -> CYoGameData 0xf5750 */
{
    cheat_mini_enemies = !cheat_mini_enemies;
    /* every registered object but the anim / brain machines (mask 0xffffcfff; list 0 first),
       the bad guys (type 3) told */
    for (int t = 0; t < 32 && t < OBJT_COUNT; t++) {
        if (t != 0 && !((0xffffcfffu >> t) & 1u)) continue;
        for (Obj *o = world.lists[t]; o; o = o->next)
            if (o->type == 3 && cheat_hooks.mini_enemy) cheat_hooks.mini_enemy(o, cheat_mini_enemies);
    }
}

static void restore_health(void)                                            /* 0xc5d30 */
{
    int hp = prog_hooks.hp ? prog_hooks.hp() : 0;               /* the player's vtable +0x98 */
    if (hp > 0) stats_heal(prog_hooks.max_hp ? prog_hooks.max_hp() : 0);   /* +0xa4, 0x9d400 */
}

static void slow_motion(void)                                               /* 0xc5de0 */
{
    int slowed = cheat_hooks.dev_slowed ? cheat_hooks.dev_slowed() : 0;
    if (!slowed && !bard_dev_slow_pending()) {
        if (bard_playing()) bard_mark_dev_slow();
        else if (cheat_hooks.dev_slow) cheat_hooks.dev_slow();
    } else {
        if (bard_playing()) bard_clear_dev_slow();
        else if (cheat_hooks.dev_unslow) cheat_hooks.dev_unslow();
    }
}

void cheats_activate(uint32_t effect)
{
    switch (effect) {
    case CHEAT_FX_LEVEL2: level2_skills(); break;
    case CHEAT_FX_LEVEL3: level3_skills(); break;
    case CHEAT_FX_LEVEL4: level4_skills(); break;
    case CHEAT_FX_LEVEL5: level5_skills(); break;
    case CHEAT_FX_MINI: mini_enemies(); break;
    case CHEAT_FX_INF_MISSILES: player_toggle_infinite_missiles(); break;          /* 0x98f10 */
    case CHEAT_FX_DEVASTATING: player_toggle_always_devastating(); break;          /* 0x98f20 */
    case CHEAT_FX_MISSILES: stats_give_arrows(1000); break;                        /* 0x9d460 */
    case CHEAT_FX_EXP:
        stats_increment_max_experience(stats(), 1000);                             /* 0x9d3e0 */
        gcfg_inc_experience(gcfg_hero(), 1000.0f);                                 /* 0xd25d0 */
        break;
    case CHEAT_FX_HEALTH: restore_health(); break;
    case CHEAT_FX_INVULNERABLE:         /* the player actor's +0x110 bit 0 (applyDamage: 1000) */
        if (world.player) world.player->flags100 ^= 1u;
        break;
    case CHEAT_FX_ALL_SKILLS:
        first_skills();
        level2_skills();
        level3_skills();
        level4_skills();
        level5_skills();
        restore_health();
        break;
    case CHEAT_FX_SLOW: slow_motion(); break;
    }
}

/* ---- ClCheatCodes ---- */
void cheats_initialize(void)                                                /* 0xc5b30 */
{
    if (codes_state == 0) cheats_load();
    cheat_entry_index = 0;
    fe_cheat_goto_map = 0;
    fe_cheat_level_end = 0;
    fe_cheat_goto_menu = 0;
    fe_cheat_pause = 0;
}

int cheats_tick(void)                                                       /* 0xc5b50 */
{
    static const uint8_t keys[8] = { FE_BTN_UP, FE_BTN_DOWN, FE_BTN_LEFT, FE_BTN_RIGHT,
                                     FE_BTN_X, FE_BTN_A, FE_BTN_D, FE_BTN_B };
    fe_cheat_goto_map = 0;
    fe_cheat_level_end = 0;
    if (!pad_held(FE_BTN_LTRIG) || !pad_held(FE_BTN_BLACK)) {
        cheat_entry_index = 0;
        return 0;
    }
    for (int i = 0; i < 8; i++)
        if (pad_pressed(keys[i])) {
            if (cheat_entry_index >= 0 && cheat_entry_index < 4) cheat_entry[cheat_entry_index] = keys[i];
            cheat_entry_index++;
            break;
        }
    if (cheat_entry_index != 4) return 0;
    cheat_entry_index = 0;
    if (codes_state != 1) return 0;     /* no code list (no Default.xbe): nothing matches */
    for (int c = 0; c < CHEAT_CODES; c++) {
        const CheatCode *k = &cheat_codes[c];
        if (k->button[0] != cheat_entry[0] || k->button[1] != cheat_entry[1] ||
            k->button[2] != cheat_entry[2] || k->button[3] != cheat_entry[3]) continue;
        pad_pressed(FE_BTN_LTRIG);
        pad_pressed(FE_BTN_RTRIG);
        pad_pressed(FE_BTN_WHITE);
        pad_pressed(FE_BTN_BLACK);
        if (k->need == 1) return 1;
        if (k->need == 2 && gcfg_mission_complete(0xc, 4) != 1) return 1;
        if (cheat_hooks.sfx) cheat_hooks.sfx(0xd9);
        cheats_activate(k->effect);
        return 1;
    }
    return 0;
}

/* ---- the port's list ------------------------------------------------------------------------
 * (player.c's names for two switches are the wrong way round: 0x43b214, "infinite missiles", doubles the blow and lights the
 * blade as the perfect mode does - always devastating -, 0x43b215 keeps the arrows) */
int cheats_menu;
static uint8_t kept[CHEAT_SWITCHES];
static const struct { uint32_t effect; const char *name; } rows[CHEAT_ROWS] = {
    { CHEAT_FX_INVULNERABLE, "Invulnerable" },
    { CHEAT_FX_DEVASTATING, "Unlimited arrows" },
    { CHEAT_FX_INF_MISSILES, "Always devastating" },
    { CHEAT_FX_MINI, "Small enemies" },
    { CHEAT_FX_SLOW, "Slow motion" },
    { 0, "Replay finished levels" },
    { CHEAT_FX_HEALTH, "Full health" },
    { CHEAT_FX_MISSILES, "Full arrows" },
    { CHEAT_FX_EXP, "1000 experience points" },
    { CHEAT_FX_LEVEL2, "Level 2 skills" },
    { CHEAT_FX_LEVEL3, "Level 3 skills" },
    { CHEAT_FX_LEVEL4, "Level 4 skills" },
    { CHEAT_FX_LEVEL5, "Level 5 skills" },
    { CHEAT_FX_ALL_SKILLS, "All skills" },
};

const char *cheats_row_name(int row) { return row >= 0 && row < CHEAT_ROWS ? rows[row].name : ""; }

static int now_on(int row)
{
    switch (rows[row].effect) {
    case CHEAT_FX_INVULNERABLE: return world.player && (world.player->flags100 & 1u);
    case CHEAT_FX_DEVASTATING: return player.always_devastating != 0;
    case CHEAT_FX_INF_MISSILES: return player.infinite_missiles != 0;
    case CHEAT_FX_MINI: return cheat_mini_enemies != 0;
    case CHEAT_FX_SLOW: return cheat_hooks.dev_slowed && cheat_hooks.dev_slowed();
    case 0: return fe_settings.replay;
    }
    return 0;
}

int cheats_row_on(int row, int in_level)
{
    if (row < 0 || row >= CHEAT_SWITCHES) return -1;
    return in_level || !rows[row].effect ? now_on(row) : kept[row];
}

void cheats_row_use(int row, int in_level)
{
    if (row < 0 || row >= CHEAT_ROWS || (!in_level && row >= CHEAT_SWITCHES)) return;
    if (!rows[row].effect) { fe_settings.replay = !fe_settings.replay; return; }
    if (in_level) cheats_activate(rows[row].effect);
    if (row < CHEAT_SWITCHES) kept[row] = (uint8_t)(in_level ? now_on(row) : !kept[row]);
}

void cheats_level_start(void)
{
    for (int i = 0; i < CHEAT_SWITCHES && cheats_menu; i++) {
        if (!rows[i].effect) continue;
        if (kept[i] != now_on(i) && (kept[i] || rows[i].effect != CHEAT_FX_INVULNERABLE)) cheats_activate(rows[i].effect);
        if (kept[i]) plat_log(PLAT_LOG_INFO, "cheat on: %s", rows[i].name);
    }
}
