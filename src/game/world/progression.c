/* The hero's progression - see progression.h. Follows the Xbox build (x87 arithmetic kept as
 * doubles, float-to-int as __ftol: cut toward zero). */
#include "progression.h"
#include "gamedb.h"
#include "machine.h"

#include <stdio.h>
#include <string.h>

#include <stddef.h>

_Static_assert(sizeof(KillMeter) == 0x64, "ClKillMeter");
_Static_assert(sizeof(PlayerStats) == 0x348, "ClPlayerStats (Xbox)");
_Static_assert(offsetof(PlayerStats, mission_experience) == 0x90, "+0x90");
_Static_assert(offsetof(PlayerStats, grade_count) == 0xa0, "+0xa0");
_Static_assert(offsetof(KillMeter, perfect_time) == 0x5c, "+0x5c");
_Static_assert(sizeof(PlayerAbilities) == 0x50, "ClPlayerAbilities");

ProgHooks prog_hooks;
uint8_t player_perfect;
GameConfig game_config = { .hero = 1, .in_front_end = 0, .in_game = 1 };

/* the .xbe's start values (0x1b10b0 / 0x1b1128) */
static const int32_t start_experience[10] = { 0, 5000, 15000, 30000, 45000, 60000, 65000, 70000,
                                              80000, 100000 };
Advancement prog_advancement[10] = {
    { 0, 0, 0 }, { 1, 5000, 2000 }, { 2, 15000, 2000 }, { 3, 30000, 2000 }, { 4, 45000, 2000 },
    { 5, 60000, 2000 }, { 6, 65000, 2000 }, { 7, 70000, 2000 }, { 8, 80000, 2000 },
    { 9, 100000, 2000 },
};
float prog_level_xp_mult[15] = { 0.5f, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
uint8_t prog_db_loaded;

void prog_reset_tables(void)
{
    for (int i = 0; i < 10; i++)
        prog_advancement[i] = (Advancement){ i, start_experience[i], i ? 2000 : 0 };
    prog_level_xp_mult[0] = 0.5f;
    for (int i = 1; i < 15; i++) prog_level_xp_mult[i] = 1.0f;
    prog_db_loaded = 0;
}

/* __ftol (0xff7bc): the x87 value cut toward zero to 64 bits, the low 32 kept (NaN and values
 * beyond +-2^63 give the "integer indefinite" 0x8000000000000000, low half 0) */
static int32_t x87_ftol(double v)
{
    if (v != v || v >= 9223372036854775808.0 || v < -9223372036854775808.0) return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)v;
}

/* ClUpgradeDB::getUpgradeRecord (0x6d910) whose name is `name` (compared with its NUL) */
static const uint8_t *named_upgrade(int id, const char *name)
{
    const uint8_t *r = (const uint8_t *)upgrade_db_record(id);
    return r && !memcmp(r, name, strlen(name) + 1) ? r : NULL;
}

static float rd_float(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* ---- ClKillMeter ------------------------------------------------------------------------- */

void kmeter_init(KillMeter *m)                                               /* 0x9d850 */
{
    m->decay = 10.0f;
    m->value = 0;
    m->f1c = 0;
    m->kill_levels[3] = 0;
    m->kill_levels[2] = 25.0f;
    m->kill_levels[1] = 58.0f;
    m->kill_levels[0] = 80.0f;
    m->tax_rates[3] = 1.0f;
    m->tax_rates[2] = 0.65f;
    m->tax_rates[1] = 0.55f;
    m->tax_rates[0] = 0.35f;
    m->decay_rates[3] = 0.8f;
    m->decay_rates[2] = 0.9f;
    m->decay_rates[1] = 1.1f;
    m->decay_rates[0] = 0.8f;
    m->gethit_rates[3] = 0.9f;
    m->gethit_rates[2] = 0.75f;
    m->gethit_rates[1] = 0.5f;
    m->gethit_rates[0] = 0.25f;
    m->loaded = 0;
    m->perfect_duration = 10.0f;
}

void kmeter_load_db(KillMeter *m)                                            /* 0x9d8e0 */
{
    static const char *const names[4] = { "__ABILITIES_KILL_LEVELS", "__ABILITIES_TAX_RATES",
                                          "__ABILITIES_DECAY_RATES", "__ABILITIES_GETHIT_RATES" };
    float *dst[4] = { m->kill_levels, m->tax_rates, m->decay_rates, m->gethit_rates };
    for (int k = 0; k < 4; k++) {
        const uint8_t *r = named_upgrade(0x28 + k, names[k]);
        if (r) memcpy(dst[k], r + 0x24, 16);     /* the raw fields +0x24 .. +0x30 */
    }
}

void kmeter_add(KillMeter *m, float kills)                                   /* 0x9d9d0 */
{
    double v = (double)kills * 1.5 + m->value;
    m->value = (float)v;
    if (v > 100.0) m->value = 100.0f;
}

float kmeter_grade_level(int grade)                                          /* 0x9da00 */
{
    switch (grade) {
    case 0: return 98.0f;
    case 1: return 58.0f;
    case 2: return 25.0f;
    default: return 0.0f;
    }
}

int kmeter_grade(const KillMeter *m)                                         /* 0x9de10 */
{
    if (m->value > 98.0f) return 0;
    if (m->value > 58.0f) return 1;
    return m->value > 25.0f ? 2 : 3;
}

static void ensure_loaded(KillMeter *m)
{
    if (!m->loaded) kmeter_load_db(m);
    m->loaded = 1;
}

float kmeter_decay_rate(KillMeter *m, int i)                                 /* 0x9de60 */
{
    ensure_loaded(m);
    return m->decay_rates[i];
}

float kmeter_gethit_rate(KillMeter *m, int i)                                /* 0x9de90 */
{
    ensure_loaded(m);
    return m->gethit_rates[i];
}

void kmeter_damage(KillMeter *m)                                             /* 0x9dec0 */
{
    if (m->perfect_time > 0.0f) return;
    double rate;
    if (m->value < 0.0f) { ensure_loaded(m); rate = m->gethit_rates[3]; }
    else if (m->value < 25.0f) { ensure_loaded(m); rate = m->gethit_rates[2]; }
    else if (m->value < 58.0f) rate = kmeter_gethit_rate(m, 1);
    else rate = kmeter_gethit_rate(m, 0);
    m->value = (float)(rate * m->value);
}

void kmeter_update(KillMeter *m, float dt)                                   /* 0x9df70 */
{
    if (m->perfect_time > 0.0f) {
        double t = (double)m->perfect_time - dt;
        m->perfect_time = (float)t;
        if (!(t > 0.0)) m->value = 0.0f;
    } else {
        double base = m->decay, fall;
        if (m->value < 25.0f) { ensure_loaded(m); fall = base * m->decay_rates[3]; }
        else if (m->value < 58.0f) { ensure_loaded(m); fall = base * m->decay_rates[2]; }
        else if (m->value < 98.0f) fall = (double)kmeter_decay_rate(m, 1) * base;
        else { m->perfect_time = m->perfect_duration; fall = base; }
        fall *= dt;
        m->value = (float)((double)m->value - fall);
    }
    if (m->value < 0.0f) m->value = 0.0f;
    player_perfect = m->perfect_time > 0.0f;                    /* ClPlayer::setPerfect 0x982e0 */
}

/* ---- ClPlayerStats ----------------------------------------------------------------------- */

void stats_load_db(void)                                                     /* 0x9da50 */
{
    static const struct { int id, n; const char *name; } mult[4] = {
        { 0x2c, 4, "__ABILITIES_LEVELMULT_1TO4" }, { 0x2d, 4, "__ABILITIES_LEVELMULT_5TO8" },
        { 0x2e, 4, "__ABILITIES_LEVELMULT_9TO12" }, { 0x2f, 1, "__ABILITIES_LEVELMULT_13TO16" },
    };
    static const struct { int id, n; const char *name; } up[3] = {
        { 0x30, 4, "__ABILITIES_LEVELUP_2TO5" }, { 0x31, 4, "__ABILITIES_LEVELUP_6TO9" },
        { 0x32, 1, "__ABILITIES_LEVELUP_10PLUS" },
    };
    prog_db_loaded = 1;
    for (int k = 0, at = 0; k < 4; at += mult[k].n, k++) {
        const uint8_t *r = named_upgrade(mult[k].id, mult[k].name);
        if (r) memcpy(&prog_level_xp_mult[at], r + 0x24, 4u * (unsigned)mult[k].n);
    }
    for (int k = 0, at = 1; k < 3; at += up[k].n, k++) {
        const uint8_t *r = named_upgrade(up[k].id, up[k].name);
        if (r)
            for (int i = 0; i < up[k].n; i++)
                prog_advancement[at + i].experience = x87_ftol(rd_float(r + 0x24 + 4 * i));
    }
}

static const int32_t *dev_config(const char *name)
{
    return prog_hooks.dev_config ? prog_hooks.dev_config(name) : NULL;
}

void stats_initialize(PlayerStats *s, int hero_index, int level)             /* 0x9dc30 */
{
    char name[32];
    const int32_t *v;
    for (int i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "xp_xp%d", i + 1);
        if ((v = dev_config(name))) prog_advancement[i].experience = *v;
        snprintf(name, sizeof name, "xp_skill%d", i + 1);
        if ((v = dev_config(name))) prog_advancement[i].skill = *v;
    }
    for (int i = 0; i < 15; i++) {
        snprintf(name, sizeof name, "xp_mult%d", i + 1);
        if ((v = dev_config(name))) memcpy(&prog_level_xp_mult[i], v, 4);
    }
    s->experience = 0;
    s->f70 = 0;
    s->mission_experience = 0;
    s->mission_max_experience = 0;
    s->enemies_killed = 0;
    s->enemies_spawned = 0;
    s->grade_count[0] = 0;
    s->damage_mult[0] = s->damage_mult[1] = s->damage_mult[2] = 1.0f;
    s->leveled_up = 0;
    s->pre_mission_level = level;
    s->skill_points = 0;
    /* (the Xbox reads past the table for a level outside 0-9; the port takes 0) */
    s->experience = level >= 0 && level < 10 ? prog_advancement[level].experience : 0;
    if (level == 0 && (hero_index == 1 || hero_index == 2))
        s->experience = s->skill_points = s->f70 = 0xf23;
    kmeter_init(&s->meter);
}

void stats_setup(PlayerStats *s) { s->leveled_up = 0; }                      /* 0x9d3d0 */

void stats_mission_init(PlayerStats *s)                                      /* 0x9d7d0 */
{
    s->level = s->pre_mission_level;
    s->mission_experience = 0;
    s->mission_max_experience = 0;
    s->skill_base = 0;
    s->enemies_killed = 0;
    s->enemies_spawned = 0;
    memset(s->grade_count, 0, sizeof s->grade_count);
}

void stats_mission_init_end(PlayerStats *s)                                  /* 0x9d810 */
{
    s->level = s->pre_mission_level;
    s->mission_experience = 0;
    s->skill_base = 0;
}

void stats_commit(PlayerStats *s, uint32_t commit)                           /* 0x9d6e0 */
{
    if (!(commit & 0xff)) return;
    uint32_t item = commit;     /* hero 4: the argument itself (the Xbox's register) */
    if (s->pre_mission_level < 4 && s->level >= 4) {
        int h = gcfg_hero();
        if (h >= 1 && h <= 3) item = 0xc + (uint32_t)h;
        gcfg_set_first_time_unlocked((int)item, 1);
    }
    if (s->pre_mission_level < 9 && s->level >= 9) {
        int h = gcfg_hero();
        if (h >= 1 && h <= 3) item = 0xf + (uint32_t)h;
        gcfg_set_first_time_unlocked((int)item, 1);
    }
    s->pre_mission_level = s->level;
    int32_t xp = x87_ftol(s->mission_experience);
    s->experience = (int32_t)((uint32_t)s->experience + (uint32_t)xp);
    s->skill_points = (int32_t)((uint32_t)s->skill_points + ((uint32_t)xp - (uint32_t)s->skill_base));
}

int stats_level_for_experience(const PlayerStats *s)                         /* 0x9d650 */
{
    int32_t total = (int32_t)((uint32_t)s->experience + (uint32_t)x87_ftol(s->mission_experience));
    for (int i = 0; i < 10; i++)
        if (total < prog_advancement[i].experience) return i - 1 < 0 ? 0 : i - 1;
    return 9;
}

int stats_experience_this_level(const PlayerStats *s)                        /* 0x9d6d0 */
{
    return s->level >= 0 && s->level < 10 ? prog_advancement[s->level].experience : 0;
}

int stats_experience_next_level(const PlayerStats *s)                        /* 0x9d6a0 */
{
    if (s->level < 9) return s->level >= -1 ? prog_advancement[s->level + 1].experience : 0;
    return (int32_t)((uint32_t)x87_ftol(s->mission_experience) + (uint32_t)s->experience);
}

float stats_level_experience_mult(int level)                                 /* 0x9d830 */
{
    return level >= 0 && level < 15 ? prog_level_xp_mult[level] : 0.0f;
}

float stats_damage_mult(const PlayerStats *s)                                /* 0x9d490 */
{
    switch (s->damage_kind) {
    case 0: return s->damage_mult[0];
    case 1: return s->damage_mult[1];
    case 2: return s->damage_mult[2];
    default: return 1.0f;
    }
}

static int player_hp(void) { return prog_hooks.hp ? prog_hooks.hp() : 0; }
static int player_max_hp(void) { return prog_hooks.max_hp ? prog_hooks.max_hp() : 0; }

/* SfRandf (0xf8980) as the x87 keeps it: (seed & 0x7fffffff) x 2^-31, unrounded */
static double sf_randf_x87(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

int stats_pickup_from_class(int pickup_class)                                /* 0x9d4c0 */
{
    if (pickup_class < 10 || pickup_class > 13) return 0;
    int hp = player_hp();
    int mx = player_max_hp();
    float health = (float)((double)(float)hp / (double)mx);
    int16_t *a = prog_hooks.arrows ? prog_hooks.arrows() : NULL;
    int16_t now = a ? a[0] : 0, most = a ? a[1] : 0;
    float arrows = (float)((double)now / (double)most);
    switch (pickup_class) {
    case 10:
        if (!(sf_randf_x87() < 0.6f)) return 9;
        if (health < 0.7f) return 0;
        return arrows < 0.8f ? 6 : 9;
    case 11:
        if (!(sf_randf_x87() < 0.8f)) return 9;
        if (health < 0.4f) return 1;
        if (health < 0.8f) return 0;
        return arrows < 0.8f ? 6 : 9;
    case 12:
        if (sf_randf_x87() < 0.9f) {
            if (health < 0.4f) return 1;
            if (arrows < 0.8f) return 7;
        }
        return 9;
    default:
        return 8;
    }
}

void stats_give_arrows(int n)                                                /* 0x9d460 */
{
    int16_t *a = prog_hooks.arrows ? prog_hooks.arrows() : NULL;
    if (!a) return;
    a[0] = (int16_t)(a[0] + n);
    if (a[1] < a[0]) a[0] = a[1];
}

void stats_heal(int amount)                                                  /* 0x9d400 */
{
    if (prog_hooks.add_hp) prog_hooks.add_hp(amount);
    int hp = player_hp();
    if (player_max_hp() < hp && prog_hooks.set_hp) prog_hooks.set_hp(player_max_hp());
}

void stats_increment_experience(PlayerStats *s, float xp)                    /* 0x9dd90 */
{
    int old = s->level;
    s->mission_experience = (float)((double)xp + s->mission_experience);
    if (stats_level_for_experience(s) == old) return;
    if (stats_level_for_experience(s) > old) s->leveled_up = 1;
    s->level = stats_level_for_experience(s);
    if (!gcfg_in_front_end() && prog_hooks.leveled_up) prog_hooks.leveled_up();
}

void stats_award_experience(PlayerStats *s, int enemy_id)                    /* 0x9dde0 */
{
    const EnemyRecord *r = enemy_db_record(enemy_id);    /* ClEnemyDB::getEnemyRecord 0x6cab0 */
    if (r) stats_increment_experience(s, (float)r->experience);
}

void stats_increment_max_experience(PlayerStats *s, int xp)                  /* 0x9d3e0 */
{
    s->mission_max_experience = (int32_t)((uint32_t)s->mission_max_experience + (uint32_t)xp);
}

void stats_update(PlayerStats *s, float dt)                                  /* 0x9e080 */
{
    if (!prog_db_loaded) stats_load_db();
    kmeter_update(&s->meter, dt);
}

/* ---- ClPlayerAbilities ------------------------------------------------------------------- */

/* the developer overrides initialize looks up, in the Xbox's order (indices 6-9 have none;
 * "ABILITIES_SPEED" is asked three times) */
static const struct { const char *name; int index; } ability_names[] = {
    { "ABILITIES_SPEED", 0 }, { "ABILITIES_FIERCE", 1 }, { "ABILITIES_SPEED_SPEED_SPEED", 2 },
    { "ABILITIES_FIERCE_FIERCE", 3 }, { "ABILITIES_KILLING", 4 }, { "ABILITIES_PARRY", 5 },
    { "ABILITIES_KNOCKBACK1", 10 }, { "ABILITIES_KNOCKBACK2", 11 }, { "ABILITIES_KNOCKBACK3", 12 },
    { "ABILITIES_DEVASTATING1", 13 }, { "ABILITIES_DEVASTATING2", 14 },
    { "ABILITIES_DEVASTATING3", 15 }, { "ABILITIES_RANGED1", 16 }, { "ABILITIES_RANGED2", 17 },
    { "ABILITIES_RANGED3", 18 }, { "ABILITIES_RANGED4", 19 }, { "ABILITIES_RANGED5", 20 },
    { "ABILITIES_SPEED", 0 }, { "ABILITIES_SPEED", 0 }, { "ABILITIES_HEALTH1", 21 },
    { "ABILITIES_HEALTH2", 22 }, { "ABILITIES_HEALTH3", 23 }, { "ABILITIES_HEALTH4", 24 },
    { "ABILITIES_HEALTH5", 25 }, { "ABILITIES_HEALTH6", 26 },
    { "ABILITIES_SPEED_SPEED_FIERCE", 27 }, { "ABILITIES_FIERCE_SPEED_SPEED_FIERCE", 28 },
    { "ABILITIES_SPEED_KB_FIERCE", 29 }, { "ABILITIES_SPEED_FIERCE_SPEED_SPEED", 30 },
    { "ABILITIES_SPEED_KB_KILLING", 31 }, { "ABILITIES_GOBLIN_LINKED", 33 },
    { "ABILITIES_ORC_LINKED", 34 }, { "ABILITIES_URUK_LINKED", 35 }, { "ABILITIES_F_F_KB_F", 32 },
    { "ABILITIES_RISING_ATTACK", 36 }, { "ABILITIES_SPEED_UPGRADE", 37 },
    { "ABILITIES_FIERCE_UPGRADE", 38 }, { "ABILITIES_RANGED_UPGRADE", 39 },
};

void abil_initialize(PlayerAbilities *a, uint8_t all)                        /* 0x9cb90 */
{
    static const int start[] = { 0, 1, 0x10, 2, 3, 4, 10, 5 };   /* always owned */
    memset(a->has, all, ABILITY_COUNT);
    memset(a->committed, all, ABILITY_COUNT);
    for (unsigned i = 0; i < sizeof start / sizeof *start; i++) a->has[start[i]] = a->committed[start[i]] = 1;
    for (unsigned i = 0; i < sizeof ability_names / sizeof *ability_names; i++) {
        const int32_t *v = dev_config(ability_names[i].name);
        if (v) a->has[ability_names[i].index] = a->committed[ability_names[i].index] = *v != 0;
    }
}

void abil_mission_init(PlayerAbilities *a) { memcpy(a->has, a->committed, ABILITY_COUNT); }  /* 0x9cb70 */

void abil_commit(PlayerAbilities *a, uint8_t commit)                         /* 0x9cb50 */
{
    if (commit) memcpy(a->committed, a->has, ABILITY_COUNT);
}

#define ABILITY_OK(i) ((i) >= 0 && (i) < ABILITY_COUNT)
void abil_give(PlayerAbilities *a, int i) { if (ABILITY_OK(i)) a->has[i] = 1; }          /* 0x9cad0 */
void abil_remove(PlayerAbilities *a, int i) { if (ABILITY_OK(i)) a->has[i] = 0; }        /* 0x9caf0 */
uint8_t abil_has(const PlayerAbilities *a, int i) { return ABILITY_OK(i) ? a->has[i] : 0; }  /* 0x9cab0 */
void abil_give_cheat(PlayerAbilities *a, int i)                              /* 0x9cb10 */
{
    if (ABILITY_OK(i)) a->has[i] = a->committed[i] = 1;
}
void abil_remove_cheat(PlayerAbilities *a, int i)                            /* 0x9cb30 */
{
    if (ABILITY_OK(i)) a->has[i] = a->committed[i] = 0;
}

float abil_kill_meter_value(int ability)                                     /* 0x9ca90 */
{
    const uint8_t *r = (const uint8_t *)upgrade_db_record(ability);
    return r ? rd_float(r + 0x28) : 0.0f;
}

void abil_update(PlayerAbilities *a, float dt) { (void)a; (void)dt; }       /* 0x9d3b0 */
void abil_setup(PlayerAbilities *a) { (void)a; }                            /* 0xe47d0 */

/* ---- ClGameConfig ------------------------------------------------------------------------ */

int gcfg_hero(void)
{
    switch (game_config.hero) {
    case 2: return 2;
    case 3: return 3;
    case 4: return 4;
    default: return 1;
    }
}
void gcfg_set_hero(int hero) { game_config.hero = (uint8_t)hero; }
uint8_t gcfg_in_front_end(void) { return game_config.in_front_end; }
void gcfg_set_in_front_end(uint8_t b) { game_config.in_front_end = b; game_config.in_game = b == 0; }

/* (the Xbox writes any index: past 0x13 lands in the first hero's stats; the port ignores it) */
void gcfg_set_first_time_unlocked(int item, uint8_t b)
{
    if (item >= 0 && item < (int)sizeof game_config.first_time_unlocked)
        game_config.first_time_unlocked[item] = (int8_t)b;
}
int gcfg_first_time_unlocked(int item)
{
    return item >= 0 && item < (int)sizeof game_config.first_time_unlocked &&
           game_config.first_time_unlocked[item] > 0;
}

/* heroes are 1-4 */
PlayerStats *gcfg_stats(int hero) { return &game_config.stats[hero - 1]; }
PlayerAbilities *gcfg_abilities(int hero) { return &game_config.abilities[hero - 1]; }

void gcfg_set_has_ability(int ability, uint8_t b, int hero)
{
    if (b) abil_give(gcfg_abilities(hero), ability);
    else abil_remove(gcfg_abilities(hero), ability);
}
uint8_t gcfg_has_ability(int ability, int hero) { return abil_has(gcfg_abilities(hero), ability); }
void gcfg_inc_experience(int hero, float xp) { stats_increment_experience(gcfg_stats(hero), xp); }
int gcfg_curr_level(int hero) { return gcfg_stats(hero)->level; }
int gcfg_pre_mission_level(int hero) { return gcfg_stats(hero)->pre_mission_level; }

void gcfg_begin_buying(int hero)
{
    PlayerStats *s = gcfg_stats(hero);
    game_config.buying = 1;
    game_config.spendable = (int32_t)((uint32_t)x87_ftol(s->mission_experience) + (uint32_t)s->skill_points);
    game_config.spent = 0;
}
int gcfg_spendable(void) { return game_config.spendable; }
uint8_t gcfg_spend(int hero, int n)
{
    (void)hero;
    if (n > game_config.spendable || !game_config.buying) return 0;
    game_config.spendable -= n;
    game_config.spent += n;
    return 1;
}
uint8_t gcfg_return_spent(int hero, int n)
{
    (void)hero;
    if (!game_config.buying) return 0;
    game_config.spendable += n;
    game_config.spent -= n;
    return 1;
}
int gcfg_grade_count(int hero, int grade) { return gcfg_stats(hero)->grade_count[grade]; }
int gcfg_mission_experience(int hero) { return x87_ftol(gcfg_stats(hero)->mission_experience); }
int gcfg_mission_max_experience(int hero) { return gcfg_stats(hero)->mission_max_experience; }
int gcfg_mission_enemies_killed(int hero) { return gcfg_stats(hero)->enemies_killed; }

void gcfg_mission_init(void)
{
    for (int i = 0; i < 4; i++) {
        stats_mission_init(&game_config.stats[i]);
        abil_mission_init(&game_config.abilities[i]);
    }
}

void gcfg_mission_init_end(void)
{
    for (int i = 0; i < 4; i++) stats_mission_init_end(&game_config.stats[i]);
}

void gcfg_save_aragorn(void)
{
    PlayerAbilities *a = &game_config.abilities[0];
    for (int i = 0; i < ABILITY_COUNT; i++) {
        if (abil_has(a, i)) abil_give_cheat(&game_config.saved, i);
        else abil_remove_cheat(&game_config.saved, i);
    }
    abil_initialize(a, 1);
    abil_setup(a);
}

void gcfg_restore_aragorn(void)
{
    PlayerAbilities *a = &game_config.abilities[0];
    for (int i = 0; i < ABILITY_COUNT; i++) {
        if (abil_has(&game_config.saved, i)) abil_give_cheat(a, i);
        else abil_remove_cheat(a, i);
    }
    abil_setup(a);
}
