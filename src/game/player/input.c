/* ClPlayer: the pad -> the hero's animation inputs, heading and camera (the button handlers
 * update walks, Xbox table 0x1b0f68). See player.h. */
#include "player/player.h"

#include <math.h>

#include "world/actor.h"
#include "world/brain.h"
#include "world/gamedata.h"
#include "world/service.h"
#include "world/inputs.h"

typedef double D;

#define PI_F 3.1415927f

static void anim(int input) { anim_input(world.player, input); }
static void cam_mode(int m) { if (player_hooks.cam_set_mode) player_hooks.cam_set_mode(m); }
static void cam_2c(float v) { if (player_hooks.cam_set_2c) player_hooks.cam_set_2c(v); }
static int cam_flag(int off) { return player_hooks.cam_flag && player_hooks.cam_flag(off); }
static int held(int b) { return player_hooks.held && player_hooks.held(player.pad, b); }
static int pressed(int b) { return player_hooks.pressed && player_hooks.pressed(player.pad, b); }
static int released(int b) { return player_hooks.released && player_hooks.released(player.pad, b); }
static int raw_pressed(int b) { return player_hooks.raw_pressed && player_hooks.raw_pressed(player.pad, b); }
static int raw_released(int b) { return player_hooks.raw_released && player_hooks.raw_released(player.pad, b); }
static void attack(int kind) { if (player_hooks.attack) player_hooks.attack(world.player, kind); }
static float absf(float v) { return v < 0.0f ? -v : v; }

const PlayerHandler player_handlers[19] = {
    { 0x0b, player_update_block, 0 },
    { 0x07, player_update_do_nothing, 0 },
    { 0x08, player_update_do_nothing, 0 },
    { 0x09, player_update_radial_lock, 0 },
    { 0x0a, player_update_do_nothing, 0 },
    { 0x00, player_update_left_stick, 1 },
    { 0x01, player_update_right_stick, 0 },
    { 0x02, player_update_do_nothing, 1 },
    { 0x03, player_update_do_nothing, 1 },
    { 0x04, player_update_do_nothing, 1 },
    { 0x05, player_update_do_nothing, 1 },
    { 0x06, player_update_do_nothing, 0 },
    { 0x0c, player_update_speed_attack, 0 },
    { 0x0d, player_update_knockback, 0 },
    { 0x0e, player_update_damage_attack, 0 },
    { 0x0f, player_update_shoot, 0 },
    { 0x11, player_update_do_nothing, 0 },
    { 0x12, player_update_do_nothing, 0 },
    { 0x10, player_update_killing_move, 0 },
};

void player_update_do_nothing(float dt) { (void)dt; }                      /* 0x98460 */

void player_start_link_combo_countdown(void)                               /* 0x98670 */
{
    if (0.6f < player.link_time || player.link_state == 0) {
        player.link_state = 1;
        player.link_time = 0.0f;
    }
}

/* does the player at `heading` face the closest attacker to within `tol` (0x98f70) */
int player_facing_within(const Obj *t, float heading, float tol)
{
    const Obj *p = world.player;
    D h = (D)player_heading_x87(-(D)(float)(t->pos.x - p->pos.x), (D)(float)(t->pos.y - p->pos.y)) - (D)heading;
    if ((D)PI_F < h) h -= (D)PI_F + (D)PI_F;
    if (h < -(D)PI_F) h = (D)PI_F + (D)PI_F + h;
    if (h < 0.0) h = -h;
    return h < (D)tol;
}

/* ---- the left stick ------------------------------------------------------------------------ */

void player_update_left_stick(float dt)                                    /* 0x9a850 */
{
    if (cam_flag(0x8e)) player_update_left_stick_debug_cam(dt);
    else player_update_left_stick_no_radial_lock(dt);
}

static void run_or_walk(float dt)
{
    if (player.run_time <= (float)0.05) player.run_time += dt;
    else { anim(0x1f); cam_2c(0.0f); }
}

void player_update_left_stick_no_radial_lock(float dt)                     /* 0x99140 */
{
    Obj *a = world.player;
    Brain *b = player_state.brain;
    float mag = player_state.stick_magnitude, ang = player_state.stick_angle;
    float r = player_hooks.cam_radius ? player_hooks.cam_radius() : 0.0f;
    if (mag < 0.2f) {
        anim(9);
        cam_mode(1);
        player.cam_lead *= 0.909090877f;
        player.run_time = 0.0f;
        if (!(a->flags49c >> 10 & 1)) { player.run_time = 0.0f; return; }
        player_orbit(a, r, a->rot.z, b->goto_pos);
        return;
    }
    D h0 = player_heading_x87(-(D)player.stick[0], player.stick[1]);
    float local = (float)h0;
    if (h0 < 0.0) local = player.two_pi + local;
    if (player.two_pi < local) local = local - player.two_pi;
    if (player_hooks.cam_mode && player_hooks.cam_mode() == 0) cam_mode(1);
    int req = player_hooks.cam_requested_mode ? player_hooks.cam_requested_mode() : 0;
    if (req != 5) {
        int reset = 1;
        if (player_state.ranged_lock) {
            anim(9);
            cam_mode(1);
        } else if ((((D)ang <= (D)PI_F * 0.625 || (D)PI_F * 1.375 <= (D)ang) &&
                    ((D)PI_F * -0.625 <= (D)ang || (D)ang <= (D)PI_F * -1.375))) {
            /* forward */
            if (0.2f < mag && mag < 0.9f) {
                if (player.run_time <= (float)0.05) { player.run_time += dt; cam_mode(2); }
                else { anim(0x1f); cam_2c(0.0f); cam_mode(2); }
                reset = 0;
            } else if (0.9f <= mag) {
                player.run_time = 0.0f;
                anim(0x19);
                cam_2c(0.0f);
                cam_mode(2);
                reset = 0;
            } else {
                anim(9);
                cam_mode(1);
            }
        } else if (player.stick[1] < (float)-0.1) {
            /* pulled back */
            int m = player_hooks.cam_mode ? player_hooks.cam_mode() : -1;
            D al = absf(local);
            int req2 = player_hooks.cam_requested_mode ? player_hooks.cam_requested_mode() : 0;
            if (m == 4 && ((D)PI_F * (D)1.66666663f < al || al < (D)PI_F * (D)0.333333343f || req2 == 0)) {
                anim(0x1f);
                anim(0x17);
                player.run_time = 0.0f;
                cam_mode(0);
                reset = 0;
            } else {
                cam_mode(2);
                if (mag < 0.9f) {
                    run_or_walk(dt);
                    reset = 0;
                } else {
                    anim(0x19);
                    cam_2c(0.0f);
                }
            }
        } else {
            reset = 0;
        }
        if (reset) player.run_time = 0.0f;
    }
    /* the heading: the stick's, turned by the camera's */
    float cam;
    if (!cam_flag(0x8d) || cam_flag(0x8e)) {
        cam = player_state.use_last_camera_heading ? player_state.last_camera_heading
                                                   : (player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f);
    } else {
        const float *p = player_hooks.cam_points();
        float dx = (float)((D)p[0] - p[4]), dy = (float)((D)p[1] - p[5]);
        cam = (float)player_heading_x87(-(D)dx, dy);
    }
    D h = player_heading_x87(-(D)player.stick[0], player.stick[1]);
    if (h < 0.0) h += player.two_pi;
    if ((D)player.two_pi < h) h -= player.two_pi;
    D sum = h + (D)cam;
    local = (float)sum;
    if ((D)player.two_pi < sum) local = local - player.two_pi;
    if (local < 0.0f) local = player.two_pi + local;
    player_orbit(a, r, local, b->goto_pos);
    player.last_pos[0] = a->pos.x - player.last_pos[0];
    player.last_pos[1] = a->pos.y - player.last_pos[1];
    player.last_pos[2] = a->pos.z - player.last_pos[2];
    player.lead_heading = local - player.lead_heading;
    if (player.lead_heading < 0.0f) player.lead_heading = -player.lead_heading;
    const float *d = player.last_pos;
    if ((D)3.1415927f * (D)0.166666672f <= (D)player.lead_heading ||
        sqrt((D)d[0] * d[0] + (D)d[1] * d[1] + (D)d[2] * d[2]) <= (D)0.2f) {
        player.cam_lead = player.cam_lead * 0.5f;
    } else {
        D lead = (D)mag * dt + player.cam_lead;   /* (stored, then compared unrounded) */
        player.cam_lead = (float)lead;
        if (2.0 < lead) player.cam_lead = 2.0f;
    }
    player.last_pos[3] = 1.0f;
    player.last_pos[2] = a->pos.z;
    player.last_pos[1] = a->pos.y;
    player.last_pos[0] = a->pos.x;
    player.handled = 1;
    player.lead_heading = local;
}

/* the debug camera (ClGameCameraObj +0x8e): the stick turns the eye round the look-at point */
void player_update_left_stick_debug_cam(float dt)                          /* 0x98130 */
{
    if (!(0.1f < player_state.stick_magnitude)) return;
    /* (ClClock's slow motion would replace dt here: 0x4b8b84 / 0x4b8b8c -> 0x4b8bc0) */
    player.debug_cam[1] = (float)((D)player.debug_cam[1] - ((D)player.stick[1] * dt + (D)player.stick[1] * dt));
    player.debug_cam[0] = (float)((D)player.debug_cam[0] - ((D)player.stick[0] * dt + (D)player.stick[0] * dt));
    float x = player.debug_cam[1], z = player.debug_cam[0];
    float cx = (float)cos((D)x), sx = (float)sin((D)x), cz = (float)cos((D)z), sz = (float)sin((D)z);
    /* (0, 1, 0) through R(x, 0, z): its second row */
    float v[3] = { -sz * cx, cz * cx, sx };
    float *p = player_hooks.cam_points ? player_hooks.cam_points() : NULL;
    if (!p) return;
    p[2] = p[6] + v[2];
    p[3] = p[7] + 1.0f;
    p[0] = p[4] + v[0];
    p[1] = p[5] + v[1];
}

/* ---- the right stick ----------------------------------------------------------------------- */

static void normalize3_d3dx(float v[3])                                    /* D3DX 0xff0c2 */
{
    float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    float lsq = (x + y) + z;
    D d = (D)lsq - 1.0;
    if (-9.99999975e-06f <= d && d <= 9.99999975e-06f) return;
    if (lsq > 9.99999944e-11f) {
        float s = (float)sqrt((D)lsq);
        D rinv = 1.0 / s;               /* (z by the x87's reciprocal, x and y by the float) */
        float inv = (float)rinv;
        v[2] = (float)(rinv * v[2]);
        v[1] = (float)((D)inv * v[1]);
        v[0] = (float)((D)inv * v[0]);
    } else {
        v[0] = v[1] = v[2] = 0.0f;
    }
}

void player_update_right_stick(float dt)                                   /* 0x997e0 */
{
    (void)dt;
    if (absf(player.rstick[0]) == 0.0f && absf(player.rstick[1]) == 0.0f) return;
    if (cam_flag(0x8e)) {
        /* the debug camera moves along its view */
        float *p = player_hooks.cam_points();
        float d[4] = { p[0] - p[4], p[1] - p[5], p[2] - p[6], p[3] - p[7] };
        normalize3_d3dx(d);
        float s = 0.0f;
        if (0.2f < player.rstick[1]) s = 3.0f;
        else if (player.rstick[1] < -0.2f) s = -3.0f;
        if (s != 0.0f) for (int k = 0; k < 4; k++) d[k] *= s;
        for (int k = 0; k < 4; k++) { p[4 + k] += d[k]; p[k] += d[k]; }
        return;
    }
    player.run_time = 0.0f;
    if (player_hooks.cam_set_user_angle) player_hooks.cam_set_user_angle(player.rstick[0] < 0.0f ? 0.0625f : -0.0625f);
    cam_mode(7);
    player.handled = 1;
}

/* ---- the buttons --------------------------------------------------------------------------- */

void player_update_block(float dt)                                         /* 0x9a8e0 */
{
    int r = raw_pressed(0xf), p = pressed(PBTN_BLOCK);
    int skip_hold = 0;
    if (!p && !r) {
        int rr = raw_released(0xf), rl = released(PBTN_BLOCK);
        if (rl || rr) { player.block_time = -1.0f; skip_hold = 1; }
    } else {
        player.block_time = 0.0f;
        anim(0x10);
        cam_mode(6);
        player_steer_ahead();
        player.easy[0] = 0;
        player.handled = 1;
    }
    if (!skip_hold && 0.0f <= player.block_time) {
        D t = (D)player.block_time + dt;   /* (stored, then compared unrounded) */
        player.block_time = (float)t;
        if ((D)0.35f < t) anim(0x34);
    }
    Obj *t = actor_closest_attacker;
    if (t && !player_facing_within(t, world.player->rot.z, (float)((D)PI_F * (D)0.7f))) anim(0x37);
    player_clear_attack_notify(dt);
}

void player_update_radial_lock(float dt)                                   /* 0x9a890 */
{
    (void)dt;
    if (pressed(PBTN_RADIAL)) {
        anim(0x23);
        anim(0x17);
        player.easy[0] = 0;
    }
}

void player_update_speed_attack(float dt)                                  /* 0x9aa90 */
{
    (void)dt;
    player.handled = 1;
    int stick = 0.5f <= absf(player.rstick[1]);
    int now = held(PBTN_SPEED) || stick;
    int mission = gcfg_mission_file;
    if (!player.speed_held && now) {
        player.easy[0] = 0;
        anim(0x30);
        if (mission != 1 && player_have_ability(0xd)) anim(0x35);
        Obj *t = player_state.brain->target;
        if (t && (t->flags114 & OBJ_IS_ACTOR) && t->brain) {
            brain_swung_at(t->brain, world.player);
            brain_ctrl_input(&t->brain->ctrl, INP_DEV_ATTACK);
        }
    }
    player.speed_held = (uint8_t)now;
    if (mission != 1 && now && player_have_ability(0xd)) {
        anim(0x35);
        cam_mode(player.face_on_attack ? 2 : 8);
        player_steer_ahead();
        player.debug_lock = 0;
    }
}

void player_update_knockback(float dt)                                     /* 0x9ac80 */
{
    (void)dt;
    int r = raw_pressed(0x11), p = pressed(PBTN_KNOCKBACK);
    if (!p && !r) return;
    player.easy[0] = 0;
    attack(2);
    cam_mode(player.face_on_attack ? 2 : 8);
    player_steer_ahead();
    player.handled = 1;
}

void player_update_damage_attack(float dt)                                 /* 0x9ad50 */
{
    (void)dt;
    int stick = 0.5f <= absf(player.rstick[0]);
    int now = held(PBTN_FIERCE) || stick;
    int edge = !player.fierce_held && now;
    player.handled = 1;
    player.fierce_held = (uint8_t)now;
    if (player_state.ranged_lock) {
        int other = now;
        if (!other) {
            int small = absf(player.rstick[1]) < 0.5f;
            other = held(PBTN_SPEED) || !small;
        }
        if (other) { anim(0x33); return; }   /* the bow: shoot */
    }
    if (!edge) return;
    if (player.link_state == 1) player.link_state = 2;
    player.easy[0] = 0;
    attack(0);
    cam_mode(player.face_on_attack ? 2 : 8);
    player_steer_ahead();
    player.handled = 1;
    player.debug_lock = 0;
}

void player_update_killing_move(float dt)                                  /* 0x9af00 */
{
    (void)dt;
    if (!pressed(PBTN_KILL)) return;
    Obj *a = world.player;
    Obj *t = a->lock_target;
    int linked = 0;
    if (t) {
        int c = player_enemy_class(t), ab = c == 0 ? 0x21 : c == 1 ? 0x22 : c == 2 ? 0x23 : 0;
        if (ab && player_have_ability(ab) && player.link_state == 2 && player.link_time < 0.6f) {
            linked = 1;
            if (player_hooks.can_link && player_hooks.can_link(a, t)) {
                player.hero_cam_raise = sf_randf();
                player.hero_cam_turn = sf_randf();
                player_used_ability(ab, NULL);
                a->link_target = t;
                t->link_target = a;
                anim(0x29);
                anim_input(t, 0x2a);
                player_brain_target_both(a->brain, a->link_target);
                const Obj *l = a->link_target;
                const float at[4] = { l->pos.x + 0.0f, l->pos.y + 0.0f, l->pos.z + 4.0f, 1.0f + 1.0f };
                if (player_hooks.cam_kill_move) player_hooks.cam_kill_move(0, 1.5f, at);
                t->lock_target = a;
                a->lock_target = NULL;
                player_state.lock_target1 = a->link_target;
                player_state.lock_target3 = NULL;
            }
            player.link_state = 0;
            player.link_time = 0.0f;
        }
    }
    if (!linked) {
        player.easy[0] = 0;
        attack(3);
    }
    player_steer_ahead();
    player.handled = 1;
}
