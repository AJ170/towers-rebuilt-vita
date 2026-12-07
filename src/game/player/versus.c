/* Versus: see versus.h. */
#include "versus.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "player.h"
#include "world/actor.h"
#include "world/brain.h"
#include "world/service.h"

int versus_on;

/* The arena: the level's other characters, its triggers, its scripts and its cut-scenes are not made (TooTawersRecomp's list:
   record types 2, 3, 5, 11, 16 and 29; here the allies of type 23 too). LOTR_VS_OUT=<bits> (tests) is another list, a bit a type. */
int versus_arena_leaves_out(const uint8_t *record, uint32_t size)
{
    static uint32_t out;
    if (!out) {
        const char *e = getenv("LOTR_VS_OUT");
        out = e ? (uint32_t)strtoul(e, NULL, 0) | 0x80000000u
                : 1u << OBJT_ACTOR2 | 1u << OBJT_ACTOR3 | 1u << OBJT_ACTOR4 | 1u << OBJT_TRIGGER | 1u << OBJT_SCRIPT | 1u << OBJT_CINEMATIC | 1u << OBJT_SCRIPT3;
    }
    if (size < 4) return 0;
    uint32_t type;
    memcpy(&type, record, 4);
    return type < 31 && (out >> type & 1);
}

/* The bot: the second hero's pad when nobody holds a controller for him. It runs at the first hero, and beside him swings (a
   fast blow, now and then a fierce one) and holds its guard for a while after one of his swings begins. */
typedef struct { float t, swing_in, guard; } Bot;
static void bot(Bot *B, SecondPad *pad, float dt, Obj *me, Obj *him)
{
    if (!me || !him || me == him) return;
    B->t += dt;
    float dx = him->pos.x - me->pos.x, dy = him->pos.y - me->pos.y;
    float dist = sqrtf(dx * dx + dy * dy);
    if (versus_frozen || me->health <= 0 || him->health <= 0) return;
    /* the stick: the way to him, taken off the camera's heading (ClPlayer adds it back) */
    float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    float local = (float)player_heading_x87(-(double)dx, (double)dy) - cam;
    float push = dist > 7.0f ? 1.0f : dist > 3.5f ? 0.6f : 0.0f;
    pad->axis[0] = -sinf(local) * push;
    pad->axis[1] = cosf(local) * push;
    if (dist > 5.0f) { B->swing_in = 0.2f; return; }
    if (B->guard > 0.0f) { B->guard -= dt; pad->held |= 1u << PBTN_BLOCK; return; }
    B->swing_in -= dt;
    if (B->swing_in <= 0.0f) {
        int n = (int)(B->t * 7.0f);
        pad->held |= 1u << (n % 4 == 3 ? PBTN_FIERCE : PBTN_SPEED);
        if (B->swing_in < -0.05f) {                    /* (held three frames: a press) */
            B->swing_in = 0.45f + 0.1f * (float)(n % 3);
            if (n % 5 == 0) B->guard = 0.7f;
        }
    }
}
void versus_bot(SecondPad *pad, float dt)
{
    static Bot b;
    bot(&b, pad, dt, second_hero, world.player);
}

/* ---- the match ---------------------------------------------------------------------------------------------------------- */

enum { VS_IDLE, VS_COUNT, VS_FIGHT, VS_ROUND_END, VS_MATCH_END };
#define GOOD 4
static struct {
    int state, round, wins[2], need, winner, health;
    float t;
    float start[2][3], face[2];
    uint8_t flags[2];                   /* a live hero's object flags (+0x110): death takes two of them */
    float good[2][GOOD][3], good_t;     /* where each stood, half a second apart (the newest first) */
    VersusResults res;
    int was[2], done;                   /* each one's health a frame ago; the results were answered */
    PlayerHooks real;                   /* the first player's pad, behind ours */
} vs;
int versus_frozen, versus_over, versus_rounds, versus_health_each;
int versus_health_most(void) { return versus_health_each > 0 ? versus_health_each : VERSUS_HEALTH; }

/* (tests: LOTR_VS_P1BOT=1, the bot plays the first hero too) */
static struct { int on; SecondPad pad; uint32_t was; Bot b; } p1;
static int f_held(int p, int b) { return versus_frozen ? 0 : p1.on ? (int)(p1.pad.held >> b & 1) : vs.real.held(p, b); }
static int f_pressed(int p, int b) { return versus_frozen ? 0 : p1.on ? (int)((p1.pad.held & ~p1.was) >> b & 1) : vs.real.pressed(p, b); }
static int f_released(int p, int b) { return versus_frozen ? 0 : p1.on ? (int)((~p1.pad.held & p1.was) >> b & 1) : vs.real.released(p, b); }
static float f_axis(int p, int a) { return versus_frozen ? 0.0f : p1.on ? (a >= 0 && a < 4 ? p1.pad.axis[a] : 0.0f) : vs.real.axis(p, a); }

void versus_level_reset(void)
{
    memset(&vs.state, 0, sizeof vs - offsetof(__typeof__(vs), state) - sizeof vs.real);
    versus_frozen = versus_on;
    versus_over = 0;
}

static Obj *hero(int i) { return i ? second_hero : second_first(); }
int versus_hero(const Obj *o) { return versus_on && o && second_hero && (o == second_hero || o == second_first()); }
int versus_spared(const Obj *o) { return versus_frozen && versus_hero(o); }
int versus_wins(int p) { return vs.wins[p & 1]; }
int versus_health(int p, int *most)
{
    Obj *o = hero(p);
    if (most) *most = vs.health;
    return o ? o->health : 0;
}

const VersusResults *versus_results(void)
{
    if (vs.state != VS_MATCH_END || vs.t < 2.5f) return NULL;
    vs.res.winner = vs.winner;
    vs.res.rounds[0] = vs.wins[0]; vs.res.rounds[1] = vs.wins[1];
    return &vs.res;
}
void versus_results_done(void) { if (vs.state == VS_MATCH_END && vs.t >= 3.0f) vs.done = 1; }

const char *versus_banner(void)
{
    static char text[40];
    switch (vs.state) {
    case VS_COUNT:
        if (vs.t < 1.2f) snprintf(text, sizeof text, "ROUND %d", vs.round);
        else if (vs.t < 4.2f) snprintf(text, sizeof text, "%d", 3 - (int)((vs.t - 1.2f)));
        else return NULL;
        return text;
    case VS_FIGHT: return vs.t < 1.0f ? "FIGHT!" : NULL;
    case VS_ROUND_END:
        if (vs.t < 0.8f) return NULL;
        if (vs.winner < 0) return "DRAW";
        snprintf(text, sizeof text, "PLAYER %d WINS THE ROUND", vs.winner + 1);
        return text;
    case VS_MATCH_END:
        if (vs.t < 0.8f || vs.t >= 2.5f) return NULL;       /* (then the results) */
        snprintf(text, sizeof text, "PLAYER %d WINS", vs.winner + 1);
        return text;
    }
    return NULL;
}

static void put(Obj *o, const float at[3])
{
    obj_set_position(o, at[0], at[1], at[2]);
}

/* a fallen hero is on his feet again (asked again through the countdown's first second: one still falling when the round
   ended goes on to lie dead first) */
static void stand(int i)
{
    Obj *o = hero(i);
    if (o->health >= 1) return;
    if (i) second_enter();
    actor_ressurect(o);
    if (o->brain) brain_pause(o->brain);                /* (a hero: his pad, not his brain) */
    o->flags100 |= vs.flags[i] & 0x28;                  /* (a spawner gives an enemy these back; nothing does a hero) */
    o->health = vs.health;
    if (i) second_leave();
}

/* a round begins: both on their feet at their starts, with the same health */
static void round_begin(void)
{
    for (int i = 0; i < 2; i++) {
        Obj *o = hero(i);
        stand(i);
        o->health = vs.health;
        if (i) second_enter();
        put(o, vs.start[i]);
        o->rot.z = vs.face[i];
        if (i) second_leave();
        for (int k = 0; k < GOOD; k++) memcpy(vs.good[i][k], vs.start[i], sizeof vs.start[i]);
    }
    vs.was[0] = vs.was[1] = vs.health;
    vs.state = VS_COUNT;
    vs.t = 0.0f;
}

/* a hero who left the level's ground (its edges are open where the story never comes) is put back where he stood a while ago */
static void keep_in(float dt)
{
    vs.good_t += dt;
    int note = vs.good_t >= 0.5f;
    if (note) vs.good_t = 0.0f;
    for (int i = 0; i < 2; i++) {
        Obj *o = hero(i);
        float (*g)[3] = vs.good[i];
        if (o->pos.z < g[0][2] - 12.0f) {
            plat_log(PLAT_LOG_INFO, "versus: player %d fell out of the arena at %.1f %.1f %.1f: back to %.1f %.1f %.1f", i + 1,
                     (double)o->pos.x, (double)o->pos.y, (double)o->pos.z, (double)g[GOOD - 1][0], (double)g[GOOD - 1][1], (double)g[GOOD - 1][2]);
            if (i) second_enter();
            put(o, g[GOOD - 1]);
            if (i) second_leave();
            for (int k = 0; k < GOOD - 1; k++) memcpy(g[k], g[GOOD - 1], sizeof g[0]);
        } else if (note && fabsf(o->pos.z - g[0][2]) < 1.5f) {
            memmove(g[1], g[0], sizeof g[0] * (GOOD - 1));
            g[0][0] = o->pos.x; g[0][1] = o->pos.y; g[0][2] = o->pos.z;
        } else if (note && o->pos.z > g[0][2]) {
            g[0][2] = o->pos.z;                         /* (a climb: the height follows, the place when he is level again) */
        }
    }
}

void versus_frame(float dt)
{
    Obj *a = second_first(), *b = second_hero;
    if (!versus_on || !a || !b || a == b) return;
    if (player_hooks.held != f_held && player_hooks.held) {
        vs.real = player_hooks;
        player_hooks.held = f_held;
        player_hooks.pressed = f_pressed;
        player_hooks.released = f_released;
        player_hooks.axis = f_axis;
    }
    if (vs.state == VS_IDLE) {
        for (int i = 0; i < 2; i++) {
            Obj *o = hero(i);
            vs.start[i][0] = o->pos.x; vs.start[i][1] = o->pos.y; vs.start[i][2] = o->pos.z;
            vs.face[i] = o->rot.z;
            vs.flags[i] = o->flags100;
        }
        vs.health = versus_health_most();
        vs.need = versus_rounds > 0 ? versus_rounds : 3;
        vs.round = 1;
        round_begin();
    }
    if (!p1.on && getenv("LOTR_VS_P1BOT")) p1.on = 1;
    if (p1.on) {
        p1.was = p1.pad.held;
        memset(&p1.pad, 0, sizeof p1.pad);
        bot(&p1.b, &p1.pad, dt, a, b);
        player_state.use_last_camera_heading = 0;       /* (its stick goes by the camera as it is now, as the second's) */
    }
    vs.t += dt;
    keep_in(dt);
    switch (vs.state) {
    case VS_COUNT:
        if (vs.t < 1.0f) { stand(0); stand(1); }
        if (vs.t >= 4.2f) { vs.state = VS_FIGHT; vs.t = 0.0f; vs.was[0] = a->health; vs.was[1] = b->health; }
        break;
    case VS_FIGHT:
        vs.res.time += dt;
        for (int i = 0; i < 2; i++) {                   /* what one lost, the other dealt */
            int now = hero(i)->health < 0 ? 0 : hero(i)->health, lost = vs.was[i] - now;
            if (lost > 0) {
                vs.res.damage[!i] += lost;
                vs.res.blows[!i]++;
                if (lost > vs.res.hardest[!i]) vs.res.hardest[!i] = lost;
            }
            vs.was[i] = now;
        }
        if (a->health < 1 || b->health < 1) {
            vs.winner = a->health < 1 ? (b->health < 1 ? -1 : 1) : 0;
            if (vs.winner >= 0) vs.wins[vs.winner]++;
            vs.state = vs.winner >= 0 && vs.wins[vs.winner] >= vs.need ? VS_MATCH_END : VS_ROUND_END;
            plat_log(PLAT_LOG_INFO, "versus: round %d to player %d after %.1f s (%d : %d)%s", vs.round, vs.winner + 1, (double)vs.t,
                     vs.wins[0], vs.wins[1], vs.state == VS_MATCH_END ? ", the match is his" : "");
            vs.t = 0.0f;
        }
        break;
    case VS_ROUND_END:
        if (vs.t >= 4.0f) { vs.round++; round_begin(); }
        break;
    case VS_MATCH_END:
        if (vs.done || vs.t >= 20.0f) versus_over = 1 + vs.winner;      /* (the results: until a button, or a while) */
        break;
    }
    versus_frozen = vs.state != VS_FIGHT;
}
