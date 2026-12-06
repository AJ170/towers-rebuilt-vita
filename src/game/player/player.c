/* ClPlayer: the statics, start-up, the camera-cut / attack-notify / rumble / delayed-effect
 * helpers and update (see player.h). Written from the Xbox (Default.xbe) and checked against it
 * with the oracle (tests/oracle/oracle.c, "player_*" tests). */
#include "player/player.h"

#include <math.h>
#include <string.h>

#include "anim/animstate.h"
#include "world/actor.h"
#include "world/brain.h"
#include "world/machine.h"
#include "world/progression.h"
#include "world/service.h"

typedef double D;

PlayerStatics player;
int32_t player_last_attack_type = 3;
Obj *player_attack_trigger;
PlayerHooks player_hooks;

void player_reset_statics(void)
{
    memset(&player, 0, sizeof player);
    player.face_on_attack = 1;
    player.use_exp_debug = 1;
    player.unacceptable_dist = 15.0f;
    player.head_target[2] = 8.0f;
    player.two_pi = 6.2831855f;
    player.last_pos[3] = 1.0f;
    player.far_range = 10000.0f;
    player.time_since_blast = 10000.0f;
    player.link_time = 100.0f;
    player.timer_c48 = -1.0f;
    player.rumble = -1;
    player.f_c60 = 1.0f;
    player.display_targeting = 1;
    player.state = 4;
    player.delayed_time = -1.0f;
    player.last_player_pos[3] = 1.0f;
    player.delta_pos[3] = 1.0f;
    player.first_time = 1;
    player.rumble_last = -1;
    player.rumble_time = 100.0f;
    player.block_time = -1.0f;
    player_last_attack_type = 3;
    player_attack_trigger = NULL;
    for (int i = 0; i < 15; i++) player.render_pos[i][3] = 1.0f;
    actor_closest_attacker = NULL;
    actor_closest_dist = 1e8f;
    actor_closest_timer = 100.0f;
    player_acceptable_dist = 0.0f;
    player_state.last_dt = 1.0f / 60.0f;
    player_state.true_world_col = 1;
    player_set_paused(0);
}

void player_set_paused(uint8_t p)
{
    player.paused = p;
    actor_player_invulnerable = p;
    player_state.paused = p;
}

/* ---- shared helpers --------------------------------------------------------------------- */

double player_heading_x87(D p1, D p2)       /* 0x189f0: x87, returned unrounded */
{
    if (p2 == 0.0 && p1 == 0.0) return 0.0;
    D a = p2 < 0.0 ? -p2 : p2, b = p1 < 0.0 ? -p1 : p1, h;
    int lt = a < b;
    if (0.0 < p2) {
        if (p1 <= 0.0) h = lt ? a / b + 6.0 : (1.0 - b / a) + 7.0;
        else h = lt ? (1.0 - a / b) + 1.0 : b / a;
    } else if (p1 <= 0.0) {
        h = lt ? (1.0 - a / b) + 5.0 : b / a + 4.0;
    } else {
        h = lt ? a / b + 2.0 : (1.0 - b / a) + 3.0;
    }
    return (D)6.2831855f * (D)0.125f * h;
}

void player_orbit(const Obj *a, float r, float heading, float out[4])    /* 0xb6090 */
{
    float s = (float)sin((D)heading), c = (float)cos((D)heading);
    out[0] = (float)((D)-s * r + a->pos.x);
    out[1] = (float)((D)c * r + a->pos.y);
    out[2] = a->pos.z;
    out[3] = 1.0f;
}

/* the brain's goto point on the camera module's circle at the player's own heading */
void player_steer_ahead(void)
{
    Obj *a = world.player;
    float r = player_hooks.cam_radius ? player_hooks.cam_radius() : 0.0f;
    if (player_state.brain && a) player_orbit(a, r, a->rot.z, player_state.brain->goto_pos);
}

int player_anim_test(int input)          /* CAnimStateController::testInput 0x53130 */
{
    Obj *a = world.player;
    if (!a) return 0;
    if (a->anim_state) return anim_state_test_input(a->anim_state, input);
    uint64_t b = (uint64_t)1 << (input & 63);
    return !(a->anim_locked & b) && (a->anim_inputs & b);
}

void player_brain_target_both(Brain *b, Obj *t)                          /* 0x53ae0 */
{
    b->target = t;
    b->final_target = t;
}

static void player_anim(int input) { anim_input(world.player, input); }
static void cam_mode(int m) { if (player_hooks.cam_set_mode) player_hooks.cam_set_mode(m); }

/* ---- start-up ----------------------------------------------------------------------------- */

void player_initialize(void)                                               /* 0x97b10 */
{
    if (player.first_time) {
        /* the dev menu's entries and the "LIGHT_BULB" / "PLAYER_TRUE_WORLDCOL" dev settings
         * (ClDevConfiguration is empty on the Xbox: nothing changes) */
        player.first_time = 0;
    }
    world.player = NULL;
    /* the player camera (800 bytes, ClGameCameraObj's constructor 0x68700) is the camera code's */
    player.f0e8 = 0;
    player.f0ec = 0;
    player.f0f0 = 0.0f;
    player.f0f4 = 0.0f;
    player.f104 = 0;
    player.f111 = 0;
    player.pad = 0;
    player_state.ranged_lock = 0;
    player_state.use_last_camera_heading = 0;
    player_set_paused(0);
    player.f1d4 = 0;
    player_attack_trigger = NULL;   /* (the same 0x43b1d4: the Xbox clears the whole dword, mov [0x43b1d4], ebx = 0) */
    player.debug_target = NULL;
    player.ignore_next_cut = 0;
    player.mission_time = 0.0f;
    player.run_time = 0.0f;
    player.face_on_attack = 1;
    player.cam_lead = 0.0f;
    player_state.last_camera_heading = 0.0f;
    player.last_cam_stick_angle = 0.0f;
    player.last_cam_stick_mag = 0.0f;
    player.last_pos[0] = player.last_pos[1] = player.last_pos[2] = 0.0f;
    player.last_pos[3] = 1.0f;
    player_acceptable_dist = 20.0f;
    player.unacceptable_dist = 15.0f;
    player.use_exp_debug = 1;
    player.f_c60 = 1.0f;
    player.f0f8 = 0.0f;
    player.time_since_blast = 10000.0f;
}

void player_init_after_load(Obj *a)                                        /* 0x99000 */
{
    world.player = a;
    if (!a) return;
    player_state.brain = a->brain;
    Brain *b = a->brain;
    if (!b) return;
    b->flags |= 0x8000;
    b->f11c = 0.0f;
    if (player_hooks.cam_initialize) player_hooks.cam_initialize();
    const float p[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f };
    memcpy(player.last_pos, p, sizeof p);
    memcpy(player.last_player_pos, p, sizeof p);
    for (int i = 0; i < 15; i++) {
        memcpy(player.render_pos[i], p, sizeof p);
        player.render_dt[i] = 1.0f;
    }
    player.ignore_next_cut = 0;
    player.time_since_blast = 1000.0f;
    memset(player.easy, 0, sizeof player.easy);
    player.send_easy = 0;
    player.infinite_missiles = 0;
    player.always_devastating = 0;
    player.rumble = -1;
}

/* ---- the camera's cuts -------------------------------------------------------------------- */

void player_camera_has_cut(void)                                           /* 0x97e10 */
{
    if (!player_state.use_last_camera_heading) {
        player_state.use_last_camera_heading = 1;
        player_state.last_camera_heading = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
        player.last_cam_stick_angle = player_state.stick_angle;
        player.last_cam_stick_mag = player_state.stick_magnitude;
    }
    if (player.ignore_next_cut) {
        player_state.use_last_camera_heading = 0;
        player.ignore_next_cut = 0;
    }
}

void player_on_deactivate_bard_camera(void) { player.ignore_next_cut = 1; }   /* 0x98470 */
void player_set_perfect(uint8_t b) { player_perfect = b; }                   /* 0x982e0 */
void player_toggle_infinite_missiles(void) { player.infinite_missiles = !player.infinite_missiles; }
void player_toggle_always_devastating(void) { player.always_devastating = !player.always_devastating; }

void player_damage_kill_meter(int amount)                                  /* 0x98ef0 */
{
    (void)amount;   /* ClKillMeter::damage takes it but the Xbox's ignores it */
    kmeter_damage(&gcfg_stats(gcfg_hero())->meter);
}

/* ---- the closest attacking enemy ---------------------------------------------------------- */

static float dist2(const Obj *a, const Obj *b)   /* 0x1bc50: b - a, SSE single precision */
{
    float dx = b->pos.x - a->pos.x, dy = b->pos.y - a->pos.y, dz = b->pos.z - a->pos.z;
    volatile float x = dx * dx, y = dy * dy, z = dz * dz;
    volatile float s = x + y;
    return s + z;
}

void player_impending_attack_notify(Obj *e)                                /* 0x986b0 */
{
    float d = dist2(e, world.player);
    if (actor_closest_dist <= d && actor_closest_timer <= 1.0f) return;
    actor_closest_attacker = e;
    actor_closest_dist = d;
    actor_closest_timer = 0.0f;
}

void player_clear_attack_notify(float dt)                                  /* 0x98710 */
{
    D t = (D)actor_closest_timer + dt;   /* (stored, then compared unrounded: so are the other timers) */
    actor_closest_timer = (float)t;
    if (1.0 < t) {
        actor_closest_timer = 0.0f;
        actor_closest_dist = 1e8f;
        actor_closest_attacker = NULL;
        return;
    }
    if (actor_closest_attacker) actor_closest_dist = dist2(actor_closest_attacker, world.player);
}

/* ---- the hero camera at a killing move ------------------------------------------------------ */

float player_hero_cam_heading(void)                                        /* 0x98780 */
{
    if (!player.hero_cam_scale_set) {
        player.hero_cam_scale = (float)((D)3.1415927f + (D)3.1415927f);
        player.hero_cam_scale_set = 1;
    }
    return (float)((D)player.hero_cam_turn * (D)player.hero_cam_scale);
}

float player_hero_cam_height(void)                                         /* 0x987c0 */
{
    return (float)((D)10.0f * (D)player.hero_cam_raise - (D)10.0f * (D)0.5f);
}

int player_curr_enemy_db_id(void)                                          /* 0x98860 */
{
    Obj *t = world.player->brain->target;
    if (t && (t->flags114 & OBJ_IS_ACTOR)) return t->enemy_id;
    return -1;
}

int player_curr_enemy_anim_id(void)                                        /* 0x98890 */
{
    Obj *t = world.player->brain->target;
    if (!t || !(t->flags114 & OBJ_IS_ACTOR)) return -1;
    const AnimStateController *c = t->anim_state;
    if (!c || !c->machine || c->state < 0 || c->state >= MACHINE_MAX || !c->machine->states[c->state]) return -1;
    return c->machine->states[c->state]->anim;
}

/* where the hero's head looks (0x9b170): the dev menu's point; else the brain's target - a
 * bone-carrying one (flags +0x124 bit 8) by its bone 0 when that is within 10 of it, one with
 * bit 2 by its bounding info, else its position; with no target (and +0x49c bit 10 off) the
 * nearest look-at object whose radius takes the player in. 0 = nowhere. */
int player_head_target_pos(float out[4])
{
    if (player.head_target_on) {
        out[3] = 1.0f;
        out[0] = player.head_target[0];
        out[1] = player.head_target[1];
        out[2] = player.head_target[2];
        return 1;
    }
    Obj *t = player_state.brain->target;
    if (t) {
        if (t->flags114 & OBJ_IS_ANIM) {
            if (!t->anim_ctl || !player_hooks.bone_point || !player_hooks.bone_point(t, 0, out)) return 0;
            /* (0x7f9e0) the distance in x and y */
            volatile float dx = (float)((D)out[0] - t->pos.x), dy = (float)((D)out[1] - t->pos.y);
            volatile float xx = dx * dx, yy = dy * dy;
            volatile float d2 = xx + yy;
            return sqrt((D)d2) <= (D)10.0f;
        }
        if (t->flags114 & OBJ_IS_COLL) {
            float b[4] = { 0, 0, 0, 1 };
            if (player_hooks.bounds_point) player_hooks.bounds_point(t, b);
            out[0] = b[0]; out[1] = b[1]; out[2] = b[2]; out[3] = 1.0f;
            return 1;
        }
        out[0] = t->pos.x; out[1] = t->pos.y; out[2] = t->pos.z; out[3] = 1.0f;
        return 1;
    }
    Obj *a = world.player;
    if (a->flags49c >> 10 & 1) return 0;
    Obj *best = NULL;
    float bd = 1e12f;
    for (Obj *o = world.lists[OBJT_LOOKAT]; o; o = o->next) {
        if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40) || !(o->flags101 & 0x20)) continue;
        volatile float dx = o->pos.x - a->pos.x, dy = o->pos.y - a->pos.y, dz = o->pos.z - a->pos.z;
        volatile float xx = dx * dx, yy = dy * dy, zz = dz * dz;
        volatile float s = xx + yy;
        float d = sqrtf(s + zz);
        float r = player_hooks.lookat_radius ? player_hooks.lookat_radius(o) : 0.0f;
        if (d < r && d < bd) { bd = d; best = o; }
    }
    if (!best) return 0;
    out[0] = best->pos.x; out[1] = best->pos.y; out[2] = best->pos.z; out[3] = 1.0f;
    return 1;
}

/* ---- the special rumble --------------------------------------------------------------------- */

void player_start_special_rumble(int kind) { player.rumble = kind; }      /* 0x98480 */
void player_stop_special_rumble(void) { player.rumble = -1; }             /* 0x98490 */

void player_update_special_rumble(float dt)                                /* 0x984a0 */
{
    player.rumble_time += dt;
    if (player.rumble == -1) {
        player.rumble_time = 100.0f;
        return;
    }
    if (player.rumble_time <= 0.25f && player.rumble_last == player.rumble) return;
    if (player.paused) return;
    float s = -1.0f;
    switch (player.rumble) {
    case 0: case 3: s = 0.15f; break;
    case 1: case 4: s = 0.25f; break;
    case 2: s = 0.35f; break;
    case 5: s = 0.3f; break;
    }
    if (s >= 0.0f && player_hooks.rumble) player_hooks.rumble(s, 0.25f * 0.75f);
    player.rumble_time = 0.0f;
    player.rumble_last = player.rumble;
}

/* ---- an effect a little later, placed round the player -------------------------------------- */

void player_start_delayed_pfx(int effect, const float off[4], float delay)  /* 0x98d10 */
{
    player.delayed_pfx = effect;
    memcpy(player.delayed_pos, off, sizeof player.delayed_pos);
    player.delayed_time = delay;
}

void player_update_delayed_pfx(float dt)                                   /* 0x98d50 */
{
    if (!(0.0f < player.delayed_time)) return;
    D t = (D)player.delayed_time - dt;
    player.delayed_time = (float)t;
    if (!(t <= 0.0)) return;
    Obj *a = world.player;
    /* the offset turned by the player's heading (0x25800 on the identity, then 0x2f710) */
    float c = (float)cos((D)a->rot.z), s = (float)sin((D)a->rot.z);
    const float *v = player.delayed_pos;
    float x = v[0] * c + v[1] * -s, y = v[0] * s + v[1] * c;
    player.delayed_pos[0] = x + a->pos.x;
    player.delayed_pos[1] = y + a->pos.y;
    player.delayed_pos[2] = v[2] + a->pos.z;
    player.delayed_pos[3] = 1.0f + 1.0f;
    const float dir[4] = { a->rot.x, a->rot.y, a->rot.z, 0.0f };
    if (player_hooks.pfx_start) player_hooks.pfx_start(player.delayed_pfx, player.delayed_pos, dir);
}

/* ---- the target symbol (the "light bulb" over the brain's target) ---------------------------- */

static int start_target_pfx(void)
{
    if (player.target_pfx == 0) {
        const float a[4] = { 0, 0, 0, 1 }, p[4] = { world.player->pos.x, world.player->pos.y, world.player->pos.z, 1.0f };
        player.target_pfx = player_hooks.pfx_start ? player_hooks.pfx_start(8, p, a) : 0;
        if (player.target_pfx == 0) return 0;
    }
    return player_hooks.pfx_alive && player_hooks.pfx_alive(player.target_pfx);
}

void player_draw_target_symbol(float dt)                                   /* 0x97e60 */
{
    if (!player.display_targeting) return;
    D tt = (D)player.target_pfx_time + dt;
    player.target_pfx_time = (float)tt;
    if (1.0 < tt) {
        player.target_pfx_time = 0.0f;
        if (player.target_pfx) {
            if (player_hooks.pfx_stop) player_hooks.pfx_stop(player.target_pfx, 0);
            player.target_pfx = 0;
        }
    }
    Obj *t = player_state.brain->target;
    if (t) {
        if ((t->flags114 & OBJ_IS_ACTOR) && player_state.ranged_lock) {
            /* an actor while the bow is up: over its bone 1, when it has one */
            float pos[4];
            if (player_hooks.bone_point && player_hooks.bone_point(t, 1, pos)) {
                if (!start_target_pfx()) return;
                const float off[4] = { 0, 0, 3.0f, 1.0f };
                if (player_hooks.pfx_place) player_hooks.pfx_place(player.target_pfx, pos, off);
                return;
            }
        } else if ((t->flags114 & OBJ_IS_PROP) && player_state.ranged_lock) {
            /* something else the bow can aim at: over the top of its collision box */
            if (!start_target_pfx()) return;
            const float pos[4] = { t->pos.x, t->pos.y, t->coll_zmax, 1.0f };
            const float off[4] = { 0, 0, 2.0f, 1.0f };
            if (player_hooks.pfx_place) player_hooks.pfx_place(player.target_pfx, pos, off);
            return;
        }
    }
    if (player.target_pfx) {
        if (player_hooks.pfx_stop) player_hooks.pfx_stop(player.target_pfx, 0);
        player.target_pfx = 0;
    }
}

void player_display_inputs(void)                                           /* 0x9a640 */
{
    /* the debug display of the target and the inputs (off in the game); what stays is that a
     * debug lock ends with the debug target */
    if (!player.debug_target) player.debug_lock = 0;
}

/* ---- update ----------------------------------------------------------------------------- */

void player_update(float dt)                                               /* 0x9c380 */
{
    Obj *a = world.player;
    Brain *b = player_state.brain;
    player_state.last_dt = dt;
    if (dt <= 0.001f) player_state.last_dt = 0.016666668f;
    if (player.timing) player.timed += dt;
    if (player.link_time < 100.0f) player.link_time += dt;
    if (0.0f <= player.timer_1b8 && player.timer_1b8 < 100.0f) player.timer_1b8 += dt;
    if (-1.0f <= player.timer_c48) player.timer_c48 -= dt;
    if (player.timer_c48 < 0.0f && 0.0 <= (D)player.timer_c48 + (D)dt) player_anim(0x12);
    if (0.0f < player.freeze_time) {
        D t = (D)player.freeze_time - dt;
        player.freeze_time = (float)t;
        if (t <= 0.0) {
            if (player_hooks.unfreeze) player_hooks.unfreeze();
            player.freeze_time = 0.0f;
        }
    }
    player.time_since_blast += dt;
    player.delta_pos[0] = a->pos.x - player.last_player_pos[0];
    player.delta_pos[1] = a->pos.y - player.last_player_pos[1];
    player.delta_pos[2] = a->pos.z - player.last_player_pos[2];
    player.delta_pos[3] = 1.0f - player.last_player_pos[3];
    player_update_perfect_pfx();
    player_update_delayed_pfx(dt);
    player_send_combo_inputs();
    if (player.send_easy) player_update_easy_combo_inputs();
    player_draw_target_symbol(dt);
    player_update_special_rumble(dt);
    if (player_hooks.set_config) player_hooks.set_config(game_config.controller_config & 0xff);
    player.mission_time += dt;
    int free_cam = player_hooks.cam_flag && player_hooks.cam_flag(0x8e);
    if (!free_cam) {
        float (*ax)(int, int) = player_hooks.axis;
        player.stick[0] = ax ? ax(player.pad, 0) : 0.0f;
        player.stick[1] = ax ? ax(player.pad, 1) : 0.0f;
        player.rstick[0] = ax ? ax(player.pad, 2) : 0.0f;
        player.rstick[1] = ax ? ax(player.pad, 3) : 0.0f;
        D h = player_heading_x87(-(D)player.stick[0], player.stick[1]);
        if (h < 0.0) h += player.two_pi;
        if ((D)player.two_pi < h) h -= player.two_pi;
        player_state.stick_angle = (float)h;
        float ay = player.stick[1] < 0.0f ? -player.stick[1] : player.stick[1];
        float ax0 = 0.0f <= player.stick[0] ? player.stick[0] : -player.stick[0];
        player_state.stick_magnitude = ax0 + ay;
    }
    float range = player_state.ranged_lock ? b->body->player_bow_range : b->body->player_melee_range;
    if (player.far_range < range) player_anim(0x3b);
    if (!free_cam) {
        if (!(b->flags & 0x8000) || player.paused) {
            if (player_hooks.cam_set_stick) player_hooks.cam_set_stick(player.stick[0], player.stick[1]);
            if (player_hooks.cam_update) player_hooks.cam_update(dt);
            return;
        }
        uint8_t taken = 0;
        player.handled = 0;
        for (int i = 0; i < 19; i++) {
            const PlayerHandler *h = &player_handlers[i];
            if (h->type == 0 || (h->type == 1 && !taken)) {
                h->fn(dt);
                taken = player.handled;
            }
        }
        player.stick_held += dt;
        player.stick_rest += dt;
        float mag = player_state.stick_magnitude, last = player.last_stick_mag;
        if (0.25f < mag || last <= 0.25f) {
            if (0.25f < mag && last <= 0.25f) player.stick_held = 0.0f;
        } else {
            player.stick_rest = 0.0f;
        }
        player.last_stick_mag = mag;
        if (mag == 0.0f && !taken) {
            player.run_time = 0.0f;
            player_anim(9);
            cam_mode(1);
        }
        if (player_hooks.cam_set_stick) player_hooks.cam_set_stick(player.stick[0], player.stick[1]);
        player.last_rstick[0] = player.rstick[0];
        player.last_rstick[1] = player.rstick[1];
    }
    if (player_state.use_last_camera_heading) {
        float d1 = player.last_cam_stick_mag - player_state.stick_magnitude;
        if (d1 < 0.0f) d1 = -d1;
        float d2 = player.last_cam_stick_angle - player_state.stick_angle;
        if (d2 < 0.0f) d2 = -d2;
        if (0.3f < d1 || 1.0f < d2) player_state.use_last_camera_heading = 0;
    }
    int hero = gcfg_hero();
    stats_update(gcfg_stats(hero), dt);
    abil_update(gcfg_abilities(gcfg_hero()), dt);
    if (player_hooks.cam_update) player_hooks.cam_update(dt);
    player_display_inputs();
    if (!player.first_delta_set) {
        player.first_delta[0] = a->pos.x - player.last_player_pos[0];
        player.first_delta_set = 1;
        player.first_delta[1] = a->pos.y - player.last_player_pos[1];
        player.first_delta[2] = a->pos.z - player.last_player_pos[2];
        player.first_delta[3] = 1.0f - player.last_player_pos[3];
    }
    float dx = player.last_player_pos[0] - a->pos.x, dy = player.last_player_pos[1] - a->pos.y,
          dz = player.last_player_pos[2] - a->pos.z;
    if ((D)dx * dx + (D)dy * dy + (D)dz * dz < (D)0.01f || !(a->flags49c >> 11 & 1)) {
        if (player.walking) {
            if (player_hooks.walk_sound) player_hooks.walk_sound(0);
            player.walking = 0;
        }
    } else if (!player.walking) {
        if (player_hooks.walk_sound) player_hooks.walk_sound(1);
        player.walking = 1;
    }
    player.last_player_pos[3] = 1.0f;
    player.last_player_pos[2] = a->pos.z;
    player.last_player_pos[1] = a->pos.y;
    player.last_player_pos[0] = a->pos.x;
}

static void player_leveled_up_hook(void) { player_on_leveled_up(); }

void player_connect_hooks(void)
{
    prog_hooks.leveled_up = player_leveled_up_hook;
}
