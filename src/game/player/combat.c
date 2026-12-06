/* ClPlayer: the combat bookkeeping - the combos the player strings together, the kill meter and
 * the experience for a kill (see player.h).
 *
 * The combos: each of the eight (COMBO_*) keeps the index of its next step, 100 when broken.
 * The attack states' enter / exit callbacks (the player's animation machine calls them) move
 * them on; a combo that completes counts its ability once for every enemy the attacks hit (the
 * hit list) and once more on the HUD. sendComboInputs gives the animation machine the inputs
 * that let the next step of an owned combo start. `easy` is the easy-combo queue (the buttons
 * pressed during an attack), replayed by updateEasyComboInputs. */
#include "player/player.h"

#include <string.h>

#include "world/brain.h"
#include "world/gamedata.h"
#include "world/gamedb.h"
#include "world/progression.h"
#include "world/service.h"
#include "world/inputs.h"

typedef double D;

static void anim(int input) { anim_input(world.player, input); }
static void hud_used(int ability) { if (player_hooks.hud_used_ability) player_hooks.hud_used_ability(ability); }

int player_have_ability(int ability)                                       /* 0x99a90 */
{
    return abil_has(gcfg_abilities(gcfg_hero()), ability);
}

int player_is_in_kd_attack(void) { return player.state == 2; }             /* 0x98970 */
void player_on_enter_dev_attack(void) { player.state = 3; }                /* 0x98980 */

void player_easy_shift(void)                                               /* 0x98990 */
{
    player.easy[0] = player.easy[1];
    player.easy[1] = player.easy[2];
    player.easy[2] = player.easy[3];
    player.easy[3] = 0;
}

static void easy_clear(void) { memset(player.easy, 0, sizeof player.easy); }
static void hits_clear(void) { memset(player.hit_list, 0, sizeof player.hit_list); }
static void combos_break(void) { for (int i = 0; i < COMBO_COUNT; i++) player.combo[i] = 100; }

static void combo_reset(void)                                              /* 0x98b70 */
{
    combos_break();
    hits_clear();
}

/* ---- the kill meter ---------------------------------------------------------------------- */

/* usedAbility (0x99ab0): the ability's kill-meter value goes into the meter in the bands of its
 * grades (the higher grades taxed by their rates), the HUD shows it and the hero's tally of
 * that ability goes up */
void player_used_ability(int ability, Obj *actor)
{
    (void)actor;
    PlayerStats *s = gcfg_stats(gcfg_hero());
    KillMeter *m = &s->meter;
    float value = m->value;
    float amount[4] = { 0, 0, 0, 0 };
    float level[4] = { kmeter_grade_level(3), kmeter_grade_level(2), kmeter_grade_level(1),
                       kmeter_grade_level(0) };
    hud_used(ability);
    D kv = abil_kill_meter_value(ability);
    if ((D)value + kv > 100.0) kv = 100.0 - (D)value;   /* (the x87 keeps it unrounded) */
    for (int i = 0; i < 4; i++) level[i] = (float)((D)level[i] - value);
    /* from the top grade down: what lies above each grade's level goes to that grade */
    for (int i = 3; i >= 0; i--) {
        if (level[i] < 0.0f) {
            amount[i] = (float)kv;
            break;
        }
        if (kv > (D)level[i]) {
            amount[i] = (float)(kv - level[i]);
            kv = level[i];
        }
    }
    if (!m->loaded) kmeter_load_db(m);
    m->loaded = 1;
    amount[0] = m->tax_rates[3] * amount[0];
    amount[1] = m->tax_rates[2] * amount[1];
    amount[2] = m->tax_rates[1] * amount[2];
    amount[3] = m->tax_rates[0] * amount[3];
    kmeter_add(m, (float)((((D)amount[3] + amount[2]) + amount[1]) + amount[0]));
    int16_t *used = (int16_t *)(gcfg_stats(gcfg_hero())->rest + (0xd8 - 0xb4));
    used[ability]++;
}

void player_used_ability_on_hits(int ability)                              /* 0x99c60 */
{
    for (int i = 0; i < 10; i++)
        if (player.hit_list[i]) player_used_ability(ability, player.hit_list[i]);
    hud_used(ability);
}

/* EnemyHit (0x99e00): an attack hit an enemy. -1 = the ability of the attack under way (speed
 * 0, fierce 1, devastating 0xd; none for a knockback). The enemy goes into the hit list (the
 * last free slot of the first nine, else the tenth when that is free). */
void player_enemy_hit(Obj *e, int ability)
{
    int ok = 1;
    if (ability == -1) {
        ability = player.state;
        if (player.state != 0 && player.state != 1) {
            if (player.state == 3) ability = 0xd;
            else ok = 0;
        }
    }
    if (ok) player_used_ability(ability, e);
    int idx = -1;
    for (int i = 0; i < 9; i++) if (!player.hit_list[i]) idx = i;
    if (player.hit_list[9]) {
        if (idx != -1) player.hit_list[idx] = e;
        return;
    }
    player.hit_list[9] = e;
}

/* the experience for killing `e` (0x99ca0): its record's experience x the kill meter (x 2 while
 * perfect; `max` = as if the meter were full) x the mission's multiplier, truncated */
int player_kill_experience(Obj *e, int max)
{
    if (!e) return 0;
    const EnemyRecord *r = enemy_db_record(e->enemy_id);
    if (!r) return 0;
    float base = (float)r->experience;
    PlayerStats *s = gcfg_stats(gcfg_hero());
    float m = max ? 1.0f : (float)((D)s->meter.value * (D)0.01f);
    if (s->meter.perfect_time > 0.0f) m = 2.0f;
    PlayerStats *s2 = gcfg_stats(gcfg_hero());
    (void)s2;
    D x = (D)stats_level_experience_mult(gcfg_mission_file) * (D)m * (D)base;
    return (int)x;
}

void player_killed_by_player(Obj *e)                                       /* 0x99d40 */
{
    PlayerStats *s = gcfg_stats(gcfg_hero());
    int grade = kmeter_grade(&s->meter);
    if (player_hooks.hud_kill) player_hooks.hud_kill(grade, e);
    stats_increment_experience(gcfg_stats(gcfg_hero()), (float)player_kill_experience(e, 0));
    stats_increment_max_experience(gcfg_stats(gcfg_hero()), player_kill_experience(e, 1));
    s = gcfg_stats(gcfg_hero());
    s->grade_count[grade]++;
    s->enemies_killed++;
    const EnemyRecord *r = enemy_db_record(e->enemy_id);
    if (r) {
        int16_t *kills = (int16_t *)(gcfg_stats(gcfg_hero())->rest + (0x128 - 0xb4));
        kills[r->id]++;
    }
}

/* ---- the attack states' callbacks -------------------------------------------------------- */

void player_on_enter_frc_attack(void)                                      /* 0x989c0 */
{
    player.state = 1;
    if (player.combo[COMBO_FF] && player.combo[COMBO_FSSF] && player.combo[COMBO_FFKF]) {
        if (player.easy[0] == 0x30) player_easy_shift();
        player.send_easy = 1;
        return;
    }
    player.send_easy = 1;
    easy_clear();
}

void player_on_enter_spd_attack(void)                                      /* 0x9a140 */
{
    player.state = 0;
    Brain *b = player_state.brain;
    if (player.combo[COMBO_SSS] == 1 && b && b->target && (b->target->flags114 & OBJ_IS_ACTOR) &&
        b->target->brain)
        brain_ctrl_input(&b->target->brain->ctrl, INP_BRAIN_COMBO);   /* CBrain::ComboedAt (0x540f0) */
    if (player.combo[COMBO_SSS] && player.combo[COMBO_SSF] && player.combo[COMBO_SKF] &&
        player.combo[COMBO_SFSS] && player.combo[COMBO_SKK]) {
        if (player.easy[0] == 0xc) player_easy_shift();
        player.send_easy = 1;
        return;
    }
    easy_clear();
    player.send_easy = 1;
}

void player_on_enter_kd_attack(void)                                       /* 0x9c2f0 */
{
    player.state = 2;
    if (player_have_ability(0xc) || player_have_ability(0xb)) player_start_weapon_pfx(0, 0xfd, 6);
    player.send_easy = 1;
    if (player.easy[0] == 0xf) player_easy_shift();
}

void player_on_exit_kb_attack(void)                                        /* 0x98a20 */
{
    int *c = player.combo;
    c[COMBO_SKF] = c[COMBO_SKF] == 1 ? 2 : 100;
    c[COMBO_SKK] = c[COMBO_SKK] == 1 ? 2 : 100;
    c[COMBO_SSS] = c[COMBO_FF] = c[COMBO_SSF] = c[COMBO_FSSF] = c[COMBO_SFSS] = 100;
    c[COMBO_FFKF] = c[COMBO_FFKF] == 2 ? 3 : 100;
}

void player_on_exit_kd_attack(void)                                        /* 0x98a90 */
{
    player.state = 4;
    if (player.weapon_pfx_obj[0]) player.weapon_pfx_obj[0] = NULL;
    if (player.weapon_pfx[0]) {
        if (player_hooks.pfx_stop) player_hooks.pfx_stop(player.weapon_pfx[0], 0);
        player.weapon_pfx[0] = 0;
    }
    world.player->anim_scale = 1.0f;
    player.send_easy = 0;
    player_on_exit_kb_attack();
}

void player_on_combo_break(void)                                           /* 0x98af0 */
{
    player.state = 4;
    memset(player.combo, 0, sizeof player.combo);
    hits_clear();
    easy_clear();
}

void player_on_exit_bow_attack(void) { combo_reset(); }                    /* 0x9a130 */

void player_on_exit_dev_attack(void)                                       /* 0x9a120 */
{
    player.state = 4;
    combo_reset();
}

void player_on_exit_speed_attack(void)                                     /* 0x99ef0 */
{
    int *c = player.combo;
    player.state = 4;
    if (c[COMBO_SSS] == 0 || c[COMBO_SSS] == 1 || c[COMBO_SSS] == 2) {
        if (++c[COMBO_SSS] == 3) {
            player_used_ability_on_hits(2);
            hits_clear();
            combos_break();
            return;
        }
    } else {
        c[COMBO_SSS] = 100;
    }
    c[COMBO_FF] = 100;
    c[COMBO_SSF] = c[COMBO_SSF] == 0 || c[COMBO_SSF] == 1 ? c[COMBO_SSF] + 1 : 100;
    c[COMBO_FSSF] = c[COMBO_FSSF] == 1 || c[COMBO_FSSF] == 2 ? c[COMBO_FSSF] + 1 : 100;
    c[COMBO_SKF] = c[COMBO_SKF] != 0 ? 100 : 1;
    if (c[COMBO_SFSS] == 0 || c[COMBO_SFSS] == 2 || c[COMBO_SFSS] == 3) {
        if (++c[COMBO_SFSS] == 4) {
            player_used_ability_on_hits(0x1e);
            combos_break();
            hits_clear();
            return;
        }
    } else {
        c[COMBO_SFSS] = 100;
    }
    c[COMBO_SKK] = c[COMBO_SKK] != 0 ? 100 : 1;
    c[COMBO_FFKF] = 100;
    player.send_easy = 0;
}

void player_on_exit_fierce_attack(void)                                    /* 0x99fe0 */
{
    int *c = player.combo;
    player.state = 4;
    c[COMBO_SSS] = 100;
    int keep_ff = 0;
    if (c[COMBO_FF] == 0 || c[COMBO_FF] == 1) {
        if (++c[COMBO_FF] != 2) keep_ff = 1;
        else player_used_ability_on_hits(3);
    }
    if (!keep_ff) c[COMBO_FF] = 100;
    if (c[COMBO_SSF] == 2) {
        c[COMBO_SSF] = 3;
        player_used_ability_on_hits(0x1b);
    } else {
        c[COMBO_SSF] = 100;
        if (c[COMBO_FSSF] == 0 || c[COMBO_FSSF] == 3) {
            if (++c[COMBO_FSSF] == 4) {
                player_used_ability_on_hits(0x1c);
                hits_clear();
                combos_break();
                return;
            }
        } else {
            c[COMBO_FSSF] = 100;
        }
        if (c[COMBO_SKF] != 2) {
            c[COMBO_SFSS] = c[COMBO_SFSS] != 1 ? 100 : 2;
            c[COMBO_SKF] = 100;
            c[COMBO_SKK] = 100;
            if (c[COMBO_FFKF] == 0) c[COMBO_FFKF] = 1;
            else if (c[COMBO_FFKF] == 1) c[COMBO_FFKF] = 2;
            else if (c[COMBO_FFKF] == 3) {
                player_used_ability_on_hits(0x20);
                combo_reset();
            } else {
                c[COMBO_FFKF] = 100;
            }
            player.send_easy = 0;
            return;
        }
        c[COMBO_SKF] = 3;
        player_used_ability_on_hits(0x1d);
    }
    combos_break();
    hits_clear();
}

void player_on_landed_kill_attack(void)                                    /* 0x9a5a0 */
{
    int *c = player.combo;
    c[COMBO_SSS] = c[COMBO_FF] = c[COMBO_SSF] = c[COMBO_FSSF] = c[COMBO_SKF] = c[COMBO_SFSS] = 100;
    if (c[COMBO_SKK] == 2) {
        c[COMBO_SKK] = 3;
        player_used_ability_on_hits(0x1f);
        combos_break();
        hits_clear();
        return;
    }
    c[COMBO_SKK] = 100;
    c[COMBO_FFKF] = 100;
}

void player_on_exit_kill_attack(void)                                      /* 0x9a5f0 */
{
    if (player.combo[COMBO_SKK] == 2) hud_used(0x1f);
    if (player.easy[0] == 0xd) player_easy_shift();
    combo_reset();
}

/* ---- the inputs the combos give ---------------------------------------------------------- */

void player_send_combo_inputs(void)                                        /* 0x9a1f0 */
{
    const int *c = player.combo;
    int st = player.state;
    if (c[COMBO_SKF] == 0 && st == 0 && (player_have_ability(0xb) || player_have_ability(0xc))) anim(0x36);
    if (c[COMBO_SSF] == 1 && st == 0 && player_have_ability(0x1b)) anim(0x27);
    if (c[COMBO_FSSF] == 0 && st == 1 && player_have_ability(0x1c)) anim(0x18);
    if (c[COMBO_FSSF] == 2 && st == 0 && player_have_ability(0x1c)) anim(0x27);
    if (c[COMBO_SKF] == 0 && st == 0 && player_have_ability(0x1d)) anim(0x36);
    if (c[COMBO_SKF] == 1 && st == 2 && player_have_ability(0x1d)) anim(0x27);
    if (c[COMBO_SFSS] == 0 && st == 0 && player_have_ability(0x1e)) anim(0x27);
    if (c[COMBO_SFSS] == 1 && st == 1 && player_have_ability(0x1e)) anim(0x18);
    if (c[COMBO_SFSS] == 2 && st == 0 && player_have_ability(0x1e)) anim(0x18);
    if (c[COMBO_SKK] == 0 && st == 0 && player_have_ability(0x1f)) anim(0x36);
    if (c[COMBO_SKF] == 1 && st == 2 && player_have_ability(0x1f)) anim(0x38);   /* (SKF, as in the game) */
    int ffkf = player_have_ability(0x20);
    if (c[COMBO_FFKF] == 0 && st == 1 && ffkf) anim(0x27);
    if (c[COMBO_FFKF] == 1 && st == 1 && ffkf) anim(0x36);
    if (c[COMBO_FFKF] == 2 && st == 2 && ffkf) anim(0x27);
    if (player_have_ability(0x24)) anim(0x3c);
}

void player_update_easy_combo_inputs(void)                                 /* 0x98be0 */
{
    void (*atk)(Obj *, int) = player_hooks.attack;
    switch (player.easy[0]) {
    case 0x0c: if (!player_anim_test(0x0c) && atk) atk(world.player, 0); break;
    case 0x0d: if (!player_anim_test(0x0d) && atk) atk(world.player, 3); break;
    case 0x0f: if (!player_anim_test(0x0f) && atk) atk(world.player, 2); break;
    case 0x30:
        if (!player_anim_test(0x30)) {
            anim(0x30);
            Obj *t = player_state.brain->target;
            if (t && (t->flags114 & OBJ_IS_ACTOR) && t->brain) {
                brain_swung_at(t->brain, world.player);
                brain_ctrl_input(&t->brain->ctrl, INP_DEV_ATTACK);
            }
        }
        break;
    }
}
