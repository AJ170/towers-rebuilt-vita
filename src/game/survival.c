/* Survival: see survival.h. */
#include "survival.h"

#include "anim/animstate.h"
#include "frontend/cheats.h"
#include "frontend/frontend.h"
#include "fx/pfx.h"
#include "hud/hud.h"
#include "level.h"
#include "platform.h"
#include "world/actor.h"
#include "world/service.h"
#include "world/gamedata.h"
#include "world/gameobj.h"
#include "world/sound.h"
#include "world/spawner.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "world/inputs.h"

const char *survival_wave_word = "Wave ";
Survival survival;
float survival_test;
void (*survival_load)(int32_t v[2]);
void (*survival_save)(const int32_t v[2]);

/* the enemies: whose spawners (by the name of what waits in them), what one costs of a wave's points, the first wave with them, how
   many at once, the effect and the sound they come with (as the level's script has them) */
typedef struct { const char *name; int cost, from, most; } Kind;
static const Kind kinds[] = {
    { "OrcMeleeObj", 2, 1, 6 }, { "orcShieldObj", 3, 1, 5 }, { "urukHaiScoutObj", 3, 2, 5 }, { "orcArcherObj", 2, 3, 3 },
    { "UrukHaiMeleeObj", 4, 4, 5 }, { "urukHaiBerserkerObj", 6, 6, 3 }, { "UrukHaiArcherObj", 5, 7, 2 }, { "TrollYardObj", 14, 5, 1 },
    { "trollObj", 14, 9, 1 },
};
#define KINDS ((int)(sizeof kinds / sizeof *kinds))
#define SPAWNERS 160
#define ALIVE 8                 /* at once, at the most */
static struct { Obj *o; int kind; } sp[SPAWNERS];
static int nsp;

/* where they come in: the ground floor's places, all round by the wall (the level's own spawners') */
static const float door[][2] = {
    { 9.8f, 34.2f }, { 28.0f, -21.2f }, { -9.0f, 33.5f }, { 0.2f, -35.1f }, { -28.2f, -20.3f }, { 34.6f, -0.1f }, { -34.7f, -0.1f },
    { 9.5f, -34.1f }, { 25.7f, 25.6f }, { -9.1f, -33.9f }, { -25.7f, 25.1f },
};
#define DOORS ((int)(sizeof door / sizeof *door))
static float door_t[DOORS];

#define OUT 24
static struct { Obj *o; float dead, age; int tough; } out[OUT];
static int nout, todo[KINDS], first;
static float next_in;
static unsigned seed = 1;

static int rnd(int n) { seed = seed * 1103515245u + 12345u; return n > 0 ? (int)(seed >> 16 & 0x7fff) % n : 0; }

void survival_begin(int from_screen)
{
    survival.on = 1;
    survival.back_to = from_screen;
    if (from_screen == FE_MAIN_MENU) gcfg_init_curr_game_data();        /* (nobody's game: a new one, with all the skills: level_start) */
    survival.mission = gcfg_mission_file;
    gcfg_clear_respawn();
    gcfg_set_mission_file(12);
}

static void keep_record(void)
{
    if (survival.wave < survival.best_wave || (survival.wave == survival.best_wave && survival.kills <= survival.best_kills)) return;
    survival.best_wave = survival.wave;
    survival.best_kills = survival.kills;
    survival.record = 1;
    const int32_t v[2] = { survival.best_wave, survival.best_kills };
    if (survival_save) survival_save(v);
}

int survival_quit(void)
{
    if (!survival.on) return 0;
    if (survival.wave > 0) keep_record();
    survival.on = 0;
    gcfg_clear_respawn();
    gcfg_set_mission_file(survival.mission);
    return survival.back_to == FE_LEVEL_SELECT ? FE_LEVEL_SELECT : FE_MAIN_MENU;
}

int survival_stops(const char *name)
{
    if (!survival.on || !name) return 0;
    return strstr(name, "_expander") || strstr(name, "_delayExpander") || strstr(name, "_trigDelay");
}

static int is_kind(const char *s, int k)
{
    size_t n = strlen(kinds[k].name);
    return s && !strncmp(s, kinds[k].name, n) && (!s[n] || (s[n] >= '0' && s[n] <= '9'));
}

/* most archers have a place of their own to shoot from, on another floor (the script's firePoint); these do not */
static int free_archer(const char *s)
{
    int n = atoi(s + strlen("orcArcherObj"));
    return (n >= 40 && n <= 43) || (n >= 64 && n <= 75) || (n >= 96 && n <= 101);
}

static void gather(Obj *o, void *ctx)
{
    (void)ctx;
    if (!o->spawner || nsp >= SPAWNERS || !o->spawner->node[0].obj || !o->spawner->node[0].obj->name) return;
    for (int k = 0; k < KINDS; k++) {
        const char *s = o->spawner->node[0].obj->name;
        if (!is_kind(s, k) || (!strncmp(s, "orcArcherObj", 12) && !free_archer(s))) continue;
        sp[nsp].o = o;
        sp[nsp++].kind = k;
        return;
    }
}

void survival_level_start(void)
{
    if (!survival.on) return;
    int32_t v[2] = { 0, 0 };
    if (survival_load) survival_load(v);
    survival.best_wave = v[0];
    survival.best_kills = v[1];
    survival.wave = survival.kills = survival.left = survival.record = 0;
    survival.pause = 4.0f;
    survival.shown = 0;
    nsp = nout = 0;
    memset(todo, 0, sizeof todo);
    memset(door_t, 0, sizeof door_t);
    seed = (unsigned)plat_ticks_us() | 1u;
    world_foreach(1u << OBJT_SPAWNER, gather, NULL);
    if (survival.back_to == FE_MAIN_MENU) cheats_activate(CHEAT_FX_ALL_SKILLS);
    int per[KINDS] = { 0 };
    for (int i = 0; i < nsp; i++) per[sp[i].kind] += sp[i].o->spawner->pooled;
    for (int k = 0; k < KINDS; k++) plat_log(PLAT_LOG_INFO, "survival: %d of %s", per[k], kinds[k].name);
    plat_log(PLAT_LOG_INFO, "survival: %d spawners; the record is wave %d, %d kills", nsp, survival.best_wave, survival.best_kills);
}

/* what a wave is made of: points to spend, each kind as often as chance will; every fifth has a troll */
static void compose(int wave)
{
    int points = 8 + wave * 5, kind_n = 0, can[KINDS];
    memset(todo, 0, sizeof todo);
    survival.left = 0;
    if (wave % 5 == 0) {
        int k = wave >= 10 && rnd(2) ? KINDS - 1 : KINDS - 2;
        todo[k] = 1 + (wave >= 15) + (wave >= 25);
        points -= 14 * todo[k];
        survival.left += todo[k];
    }
    for (int k = 0; k < KINDS - 2; k++) if (wave >= kinds[k].from) can[kind_n++] = k;
    while (points >= 2 && survival.left < 40) {
        int k = can[rnd(kind_n)];
        if (kinds[k].cost > points) { if (points < 3) k = 0; else continue; }
        todo[k]++;
        points -= kinds[k].cost;
        survival.left++;
    }
}

static int alive(int kind)      /* of a kind; -1: all of them */
{
    int n = 0;
    for (int i = 0; i < nout; i++) {
        if (actor_health(out[i].o) < 1) continue;
        n += kind < 0 || is_kind(out[i].o->name, kind);
    }
    return n;
}

/* one of them comes in: a spawner of his kind is taken to a door that is free and not beside the hero, and does what it does */
static int send_in(int kind)
{
    const Obj *h = world.player;
    int who[SPAWNERS], n = 0, where[DOORS], m = 0;
    for (int i = 0; i < nsp; i++) if (sp[i].kind == kind && sp[i].o->spawner->waiting.count > 0) who[n++] = i;
    if (!n || nout >= OUT) return 0;
    for (int d = 0; d < DOORS; d++) {
        float x = door[d][0] - h->pos.x, y = door[d][1] - h->pos.y;
        if (door_t[d] <= 0.0f && x * x + y * y > 14.0f * 14.0f) where[m++] = d;
    }
    if (!m) return 0;
    int d = where[rnd(m)];
    Obj *s = sp[who[rnd(n)]].o;
    const float at[4] = { door[d][0], door[d][1], 0.0f, 1.0f }, e[4] = { 0, 0, 0, 0 };
    obj_set_position(s, at[0], at[1], at[2]);
    obj_set_rotation(s, 0.0f, 0.0f, atan2f(-at[0], at[1]) + 3.14159265f);       /* (towards the middle, as the level's stand) */
    Obj *o = spawner_spawn(s, 0);
    if (!o) return 0;
    door_t[d] = 2.5f;
    pfx_generate(330, at, e, -1.0f);
    sound_play_at(2621, at);
    out[nout].o = o;
    out[nout].dead = out[nout].age = 0;
    out[nout++].tough = 1;
    return 1;
}

static void won_wave(void)
{
    Obj *h = world.player;
    int most = actor_get_max_health(h), more = most / 4;
    if (h->health + more > most) more = most - h->health;
    if (h->health > 0 && more > 0) h->health += more;
    if (h->arrow_count < h->max_arrows) h->arrow_count = (int16_t)(h->arrow_count + 6 > h->max_arrows ? h->max_arrows : h->arrow_count + 6);
    survival.pause = 5.0f;
    plat_log(PLAT_LOG_INFO, "survival: wave %d over, %d kills, health %d of %d", survival.wave, survival.kills, (int)h->health, most);
}

void survival_tick(float dt)
{
    Obj *h = world.player;
    if (!survival.on || !h) return;
    for (int d = 0; d < DOORS; d++) if (door_t[d] > 0.0f) door_t[d] -= dt;
    if (survival.shown > 0.0f) survival.shown -= dt;
    if (h->health < 1) { if (!first) { first = 1; keep_record(); } return; }
    first = 0;
    for (int i = 0; i < nout; i++) {
        Obj *o = out[i].o;
        out[i].age += dt;
        if (survival_test > 0.0f && out[i].age > survival_test && o->health > 0 && !out[i].tough) {
            if (o->anim_state) anim_state_input(o->anim_state, INP_DIE);
            obj_apply_damage(o, 10000, 6);
        }
        if (out[i].tough && o->health > 0 && level_frames > 2) {        /* (he has come to life: tougher from wave to wave) */
            out[i].tough = 0;
            if (o->health >= o->max_health) o->health = (int32_t)((float)o->health * (1.0f + 0.05f * (float)(survival.wave - 1)));
        }
        if (o->health > 0 && out[i].dead == 0.0f && !out[i].tough && (o->in_pool || !(o->flags101 & 0x10) || o->pos.z < -15.0f)) {
            survival.left--;                                            /* alive but out of the fight (put away, fallen): another for him */
            o->in_pool = 1;
            for (int k = 0; k < KINDS; k++) if (is_kind(o->name, k)) { todo[k]++; survival.left++; break; }
            out[i] = out[--nout];
            i--;
            continue;
        }
        if (o->health > 0 || out[i].tough) continue;
        if (out[i].dead == 0.0f) { survival.kills++; survival.left--; }
        out[i].dead += dt;
        if (o->in_pool || out[i].dead > 20.0f) {                        /* (his own script puts him back into the pool, some seconds later) */
            o->in_pool = 1;
            out[i] = out[--nout];
            i--;
        }
    }
    if (survival.pause > 0.0f) {
        survival.pause -= dt;
        if (survival.pause > 0.0f) return;
        survival.wave++;
        survival.shown = 3.0f;
        compose(survival.wave);
        hud_set_orthanc_floor(survival.wave);
        h->max_attackers = survival.wave < 4 ? 3 : survival.wave < 10 ? 4 : 5;
        next_in = 0.5f;
        plat_log(PLAT_LOG_INFO, "survival: wave %d: %d enemies", survival.wave, survival.left);
        return;
    }
    if (survival.wave > 0 && survival.left <= 0) { won_wave(); return; }
    next_in -= dt;
    if (next_in > 0.0f || alive(-1) >= ALIVE) return;
    int can[KINDS], n = 0;
    for (int k = 0; k < KINDS; k++) if (todo[k] > 0 && alive(k) < kinds[k].most) can[n++] = k;
    if (!n) return;
    int k = can[rnd(n)];
    if (send_in(k)) todo[k]--;
    next_in = 0.9f;
}
