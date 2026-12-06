/* ClPlayer: the three heroes' weapons - the damage multipliers, damage types, particles and
 * trail colours their bought moves give, the weapon particles, and the bow (see player.h).
 *
 * Heroes (ClGameConfig::getHero): 1 Aragorn and 4 (Isildur) share their tables, 2 Legolas,
 * 3 Gimli. The moves that change them (ClPlayerAbilities): 0xd-0xf the devastating attack's
 * grades (Legolas has no third), 0x11-0x14 the arrows' grades (Legolas has four), 0x25 / 0x26
 * Aragorn's / Gimli's stronger speed / fierce attacks, 0xb / 0xc the knockback's. */
#include "player/player.h"

#include <string.h>

#include "world/brain.h"
#include "world/gamedata.h"
#include "world/gamedb.h"
#include "world/progression.h"
#include "world/service.h"

typedef double D;

static int has(int ability) { return player_have_ability(ability); }

int player_enemy_class(const Obj *e)                                       /* 0x985c0 */
{
    if (!e) return 4;
    const EnemyRecord *r = enemy_db_record(e->enemy_id);
    if (!r) return 4;
    switch (r->id) {
    case 1: case 0x1e: return 0;
    case 2: case 0x1a: return 1;
    case 5: case 0x1d: case 0x50: return 2;
    }
    return 4;
}

/* while perfect (and not aiming the bow) the multiplier is scaled by the player's own enemy
 * record (+0x140); the infinite-missiles cheat doubles it */
static D perfect_and_cheat(D v, int keep_float)
{
    if (player_perfect && !player_state.ranged_lock) {
        const EnemyRecord *r = enemy_db_record(world.player->enemy_id);
        if (r) v = keep_float ? (D)(float)(v * (D)r->perfect_mult) : v * (D)r->perfect_mult;
    }
    if (player.infinite_missiles) v = v + v;
    return v;
}

double player_attack_damage_mult_x87(int type)
{
    if (type == 0) {   /* 0x9b790, its product left on the x87 */
        float v;
        if (gcfg_hero() != 2 && has(0xf)) v = 2.0f;
        else v = has(0xe) ? 1.5f : 1.0f;
        return perfect_and_cheat(v, 0);
    }
    if (type == 1) return player_speed_damage_mult();
    if (type == 2) return player_fierce_damage_mult();
    return 1.0;
}

float player_dev_damage_mult(void)                                         /* 0x9b790 */
{
    float v;
    if (gcfg_hero() != 2 && has(0xf)) v = 2.0f;
    else v = has(0xe) ? 1.5f : 1.0f;
    return (float)perfect_and_cheat(v, 0);
}

float player_speed_damage_mult(void)                                       /* 0x9b830 */
{
    float v = 1.0f;
    int h = gcfg_hero();
    if ((h == 1 || h == 4) && has(0x25)) v = 1.5f;
    return (float)perfect_and_cheat(v, 1);
}

float player_fierce_damage_mult(void)                                      /* 0x9b8c0 */
{
    float v = 1.0f;
    if (gcfg_hero() == 3 && has(0x26)) v = 1.5f;
    return (float)perfect_and_cheat(v, 1);
}

int player_dev_damage_type(int type)                                       /* 0x9ba50 */
{
    if (gcfg_hero() != 2 && has(0xf)) return 7;
    return type;
}

float player_kd_translation_mult(void)                                     /* 0x9ba80 */
{
    if (has(0xc)) return 1.5f;
    if (has(0xb)) return 1.25f;
    return 1.0f;
}

int player_arrow_damage_type(void)                                         /* 0x9bad0 */
{
    if (gcfg_hero() == 2) {
        if (has(0x14)) return 0xc;
        if (has(0x13)) return 7;
    }
    return 5;
}

int player_dev_particle_type(void)                                         /* 0x9b950 */
{
    int h = gcfg_hero();
    if (h == 1 || h == 4) return has(0xf) ? 0xe9 : has(0xe) ? 0x91 : 0xe7;
    if (h == 3) return has(0xf) ? 0x122 : has(0xe) ? 0x120 : 0xf7;
    if (h == 2) return has(0xe) ? 0x124 : 0xe8;
    return -1;
}

int player_dev_particle_trail_type(void)                                   /* 0x9bb30 */
{
    int h = gcfg_hero();
    if (h == 1 || h == 4) return has(0xf) ? 0xec : has(0xe) ? 0xb7 : 0xea;
    if (h == 3) return has(0xf) ? 0x123 : has(0xe) ? 0x121 : 0xfe;
    if (h == 2) return has(0xe) ? 0x125 : 0xeb;
    return -1;
}

int player_arrow_particle_type(void)                                       /* 0x9bc30 */
{
    int h = gcfg_hero();
    if (h == 1 || h == 4) return has(0x12) ? 0x134 : has(0x11) ? 0x107 : -1;
    if (h == 3) return has(0x12) ? 0x136 : has(0x11) ? 0x109 : -1;
    if (h == 2) return has(0x14) ? 0xfb : has(0x13) ? 0x10d : has(0x12) ? 0x134 : has(0x11) ? 0xfa : -1;
    return -1;
}

int player_projectile_type(void)                                           /* 0x9bd60 */
{
    int h = gcfg_hero();
    if (h == 1 || h == 4) return has(0x12) ? 0xf : has(0x11) ? 0xe : 0xd;
    if (h == 3) return has(0x12) ? 0x12 : has(0x11) ? 0x11 : 0x10;
    if (h == 2) return has(0x14) ? 0x17 : has(0x13) ? 0x16 : has(0x12) ? 0x15 : has(0x11) ? 0x14 : 0x13;
    return -1;
}

static void rgb(float *r, float *g, float *b, float vr, float vg, float vb) { *r = vr; *g = vg; *b = vb; }

void player_dev_trail_color(float *r, float *g, float *b, float *a)        /* 0x9b4d0 */
{
    rgb(r, g, b, 0.5f, 0.5f, 0.5f);
    *a = 0.3f;
    int h = gcfg_hero();
    if (h == 1 || h == 4) {
        if (has(0xf)) { rgb(r, g, b, 1.0f, 0.5f, 0.5f); return; }
        if (has(0xe)) { rgb(r, g, b, 0.5f, 0.5f, 1.0f); return; }
        if (has(0xd)) rgb(r, g, b, 0.5f, 1.0f, 0.5f);
    } else if (h == 3) {
        if (has(0xf)) { rgb(r, g, b, 1.0f, 0.5f, 0.5f); return; }
        if (has(0xe)) { rgb(r, g, b, 0.5f, 0.5f, 1.0f); return; }
        if (has(0xd)) rgb(r, g, b, 1.0f, 0.5f, 0.0f);
    } else if (h == 2) {
        if (has(0xe)) { rgb(r, g, b, 0.5f, 0.5f, 1.0f); return; }
        if (has(0xd)) rgb(r, g, b, 0.7f, 0.7f, 0.7f);
    }
}

void player_spd_trail_color(float *r, float *g, float *b, float *a)        /* 0x9b6a0 */
{
    rgb(r, g, b, 0.5f, 0.5f, 0.5f);
    *a = 0.3f;
    int h = gcfg_hero();
    if ((h == 1 || h == 4) && has(0x25)) { rgb(r, g, b, 1.0f, 1.0f, 0.3f); *a = 0.2f; }
}

void player_frc_trail_color(float *r, float *g, float *b, float *a)        /* 0x9b720 */
{
    rgb(r, g, b, 0.5f, 0.5f, 0.5f);
    *a = 0.3f;
    if (gcfg_hero() == 3 && has(0x26)) { rgb(r, g, b, 1.0f, 1.0f, 0.3f); *a = 0.2f; }
}

/* ---- the weapon particles (seven slots: 0 the knockback's, 5 / 6 the perfect glow) ------- */

void player_stop_weapon_pfx(int slot, int soft)                            /* 0x987f0 */
{
    if (slot < 0 || slot >= 7) return;
    if (player.weapon_pfx_obj[slot]) player.weapon_pfx_obj[slot] = NULL;
    if (player.weapon_pfx[slot]) {
        if (player_hooks.pfx_stop) player_hooks.pfx_stop(player.weapon_pfx[slot], soft);
        player.weapon_pfx[slot] = 0;
    }
}

int player_weapon_pfx(int slot)                                            /* 0x98840 */
{
    return slot >= 0 && slot < 7 ? player.weapon_pfx[slot] : 0;
}

/* -1 / -2 / -3 = the hero's devastating particle / its trail / the arrows' */
int player_start_weapon_pfx(int slot, int effect, int bone_kind)           /* 0x9bea0 */
{
    if (slot < 0 || slot >= 7) return 0;
    if (player.weapon_pfx[slot]) player_stop_weapon_pfx(slot, 0);
    if (effect == -1) effect = player_dev_particle_type();
    else if (effect == -2) effect = player_dev_particle_trail_type();
    else if (effect == -3) effect = player_arrow_particle_type();
    if (effect < 0) return 0;
    const Obj *a = world.player;
    const float pos[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f }, dir[4] = { 0, 0, 0, 1.0f };
    int h = player_hooks.pfx_start ? player_hooks.pfx_start(effect, pos, dir) : 0;
    player.weapon_pfx[slot] = h;
    if (!h) return 0;
    int bone = player_hooks.bone_of_kind ? player_hooks.bone_of_kind(bone_kind) : 0;
    void *o = player_hooks.pfx_attach ? player_hooks.pfx_attach(h, bone) : NULL;
    player.weapon_pfx_obj[slot] = o;
    return o != NULL;
}

/* the glow while perfect (or with the infinite-missiles cheat), on the weapon (Legolas: on both
 * hands), moved along with the player every frame */
void player_update_perfect_pfx(void)                                       /* 0x9bfd0 */
{
    int on = (player_perfect || player.infinite_missiles) && !player.paused && !player_state.ranged_lock;
    if (!player.perfect_pfx_on) {
        if (on) {
            int h = gcfg_hero();
            int effect = h == 3 ? 0x120 : h != 2 ? 0x91 : 0x124;
            on = player_start_weapon_pfx(5, effect, 0);
            if (gcfg_hero() == 2) {
                int on2 = player_start_weapon_pfx(6, effect, 1);
                on = on2 && on;
            }
        }
    } else if (!on) {
        player_stop_weapon_pfx(5, 0);
        player_stop_weapon_pfx(6, 0);
    }
    player.perfect_pfx_on = (uint8_t)on;
    if (player_hooks.pfx_shift) {
        if (player.weapon_pfx_obj[5]) player_hooks.pfx_shift(player.weapon_pfx_obj[5], player.delta_pos);
        if (player.weapon_pfx_obj[6]) player_hooks.pfx_shift(player.weapon_pfx_obj[6], player.delta_pos);
    }
}

void player_on_leveled_up(void)                                            /* 0x988d0 */
{
    const Obj *a = world.player;
    const float pos[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f }, dir[4] = { 0, 0, 0, 1.0f };
    int h = player_hooks.pfx_start ? player_hooks.pfx_start(0x1b7, pos, dir) : 0;
    if (h && player_hooks.pfx_attach) player_hooks.pfx_attach(h, 0);
}

/* ---- the bow ----------------------------------------------------------------------------- */

void player_update_shoot(float dt)                                         /* 0x982f0 */
{
    (void)dt;
    Brain *b = player_state.brain;
    int tutorial = gcfg_mission_file == 0 || gcfg_mission_file == 1;
    uint64_t *types = &b->sets[b->set_index].q8;
    int up = player_hooks.held && player_hooks.held(player.pad, PBTN_SHOOT);
    if (up && !tutorial && 0 < world.player->arrow_count) {
        b->flags = (b->flags & ~0x100000u) | ((uint32_t)player_state.ranged_lock << 20 & 0x100000u);
        anim_input(world.player, 0x32);
        *types = (*types | 0x80) & ~(uint64_t)4;
        if (!player_state.ranged_lock) player_brain_target_both(b, NULL);
        player_state.ranged_lock = 1;
        player.handled = 1;
        return;
    }
    if (player_state.ranged_lock) *types = (*types | 4) & ~(uint64_t)0x80;
    player_state.ranged_lock = 0;
    b->flags &= ~0x100000u;
    player.handled = 1;
}
