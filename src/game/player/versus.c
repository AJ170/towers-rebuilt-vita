/* Versus: see versus.h. */
#include "versus.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "player.h"
#include "world/gamedata.h"
#include "world/actor.h"
#include "world/brain.h"
#include "world/collision.h"
#include "world/pathmap.h"
#include "world/pickup.h"
#include "world/sound.h"
#include "world/service.h"

int versus_on, versus_rules;

/* Enemies in the arenas (TooTawersRecomp's): on Amon Hen, in Fangorn, on the Plains of Rohan, the Breached Wall and in the
   Hornburg's courtyard a few of the level's own orcs and Uruk-hai are made - of its records of type 3 with an orc's or an Uruk's
   name (no archers, no bombers, no named leaders) each by chance (a seed new each load), eight at most. Not in a Troll Battle.
   LOTR_VS_NO_FOES (tests) none, LOTR_VS_FOE_PCT the chance (30), LOTR_VS_FOE_MOST how many (8). */
#define FOES 16
static struct { uint32_t seed; int kept, n, placed; Obj *o[FOES]; uint8_t up[FOES]; } foes;
int versus_foes_on(void)
{
    const int mf = gcfg_mission_file;
    return versus_on && versus_rules != VERSUS_TROLLS && !getenv("LOTR_VS_NO_FOES") && (mf == 4 || mf == 5 || mf == 6 || mf == 7 || mf == 10 || mf == 11);
}
static int foe_kept(const uint8_t *record, uint32_t size)
{
    char n[48];
    uint32_t i = 0;
    if (!versus_foes_on() || size < 16) return 0;
    for (; i < 47 && 8 + i < size && record[8 + i]; i++) n[i] = (char)(record[8 + i] | 0x20);
    n[i] = 0;
    if (!strstr(n, "uruk") && !strstr(n, "orc")) return 0;
    static const char *const no[] = { "archer", "bomber", "lurtz", "captain", "boss", "ugluk", "sharku" };
    for (unsigned k = 0; k < sizeof no / sizeof no[0]; k++) if (strstr(n, no[k])) return 0;
    const char *e = getenv("LOTR_VS_FOE_MOST"), *p = getenv("LOTR_VS_FOE_PCT");
    if (foes.kept >= (e ? atoi(e) : 8)) return 0;
    uint32_t h = foes.seed;
    for (i = 0; n[i]; i++) h = (h ^ (uint8_t)n[i]) * 16777619u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    if ((int)(h % 100u) >= (p ? atoi(p) : 30)) return 0;
    foes.kept++;
    plat_log(PLAT_LOG_INFO, "versus: enemy %s kept (%d)", (const char *)record + 8, foes.kept);
    return 1;
}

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
    if (type == OBJT_ACTOR3 && foe_kept(record, size)) return 0;
    return type < 31 && (out >> type & 1);
}

/* The bot: the second hero's pad when nobody holds a controller for him. It runs at the first hero, and beside him swings (a
   fast blow, now and then a fierce one) and holds its guard for a while after one of his swings begins. With arrows left it
   takes to its bow now and then (below). */
#define BOW_FROM 10.0f                  /* the bot thinks of its bow from this far */
static int shield_goal(float *x, float *y);     /* Find the Shield: nobody has it (1), and where it lies */
typedef struct { float t, swing_in, guard, bow, back, rest, wish, at[2], at_t, round; } Bot;     /* (bow: into its turn with the bow; back: of that, backing away; rest: no bow for this long; wish: until it next wants the bow) */
static void bot(Bot *B, SecondPad *pad, float dt, Obj *me, Obj *him)
{
    if (!me || !him || me == him) return;
    if (B->t == 0.0f) B->wish = 2.0f + (float)(rand() % 600) * 0.01f;      /* (not all at once) */
    B->t += dt;
    float dx = him->pos.x - me->pos.x, dy = him->pos.y - me->pos.y;
    float dist = sqrtf(dx * dx + dy * dy);
    if (versus_frozen || me->health <= 0 || him->health <= 0) return;
    /* the stick: the way to him, taken off the camera's heading (ClPlayer adds it back) */
    float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    {   /* Find the Shield, nobody has it: to the shield, no blows */
        float sx, sy;
        if (shield_goal(&sx, &sy)) {
            const float to = (float)player_heading_x87(-(double)(sx - me->pos.x), (double)(sy - me->pos.y)) - cam;
            /* (straight at it; where something is in the way - it has not come a unit in a second - round it for a while, one
               side and then the other) */
            if ((B->at_t += dt) >= 1.0f) {
                const float mx = me->pos.x - B->at[0], my = me->pos.y - B->at[1];
                if (mx * mx + my * my < 1.0f && B->round == 0.0f) B->round = (int)(B->t) & 1 ? 1.4f : -1.4f;
                B->at[0] = me->pos.x; B->at[1] = me->pos.y; B->at_t = 0.0f;
            }
            float turn = 0.0f;
            if (B->round > 0.0f) { turn = 1.3f; B->round = B->round > dt ? B->round - dt : 0.0f; }
            else if (B->round < 0.0f) { turn = -1.3f; B->round = B->round < -dt ? B->round + dt : 0.0f; }
            pad->axis[0] = -sinf(to + turn);
            pad->axis[1] = cosf(to + turn);
            return;
        }
    }
    float local = (float)player_heading_x87(-(double)dx, (double)dy) - cam;
    float push = dist > 7.0f ? 1.0f : dist > 3.5f ? 0.6f : 0.0f;
    pad->axis[0] = -sinf(local) * push;
    pad->axis[1] = cosf(local) * push;
    static int shoots = -1;                             /* LOTR_VS_BOT_SHOOT=1 (tests): it stands and shoots, a shot each 1.5 s */
    if (shoots < 0) shoots = getenv("LOTR_VS_BOT_SHOOT") != NULL;
    /* the bow, with arrows left: when he is far off, and beside him every so often of its own accord. It backs away for a
       moment if he is near, stands with the bow drawn for 2.6 s and looses two (1.2 s and 2.3 s in), then comes on again;
       it gives the bow up when he is upon it */
    if (!shoots && me->arrow_count > 0) {
        if (B->rest > 0.0f) B->rest -= dt;
        B->wish -= dt;
        if (B->bow <= 0.0f && ((dist > BOW_FROM && B->rest <= 0.0f) || (B->wish <= 0.0f && dist > 2.0f))) {
            B->bow = 0.0001f;
            B->back = dist < 8.0f ? 1.2f : 0.0f;
            B->wish = 6.0f + (float)(rand() % 700) * 0.01f;
        }
        if (B->bow > 0.0f) {
            B->bow += dt;
            B->swing_in = 0.2f;
            const float t = B->bow - B->back;
            if (t < 0.0f) { pad->axis[0] = sinf(local); pad->axis[1] = -cosf(local); return; }       /* (away from him) */
            if (t < 2.6f && dist > 2.5f) {
                pad->axis[0] = -sinf(local) * 0.3f; pad->axis[1] = cosf(local) * 0.3f;      /* (the stick: its aim) */
                pad->held |= 1u << PBTN_SHOOT;
                if ((t > 1.2f && t < 1.3f) || (t > 2.3f && t < 2.4f)) pad->held |= 1u << PBTN_SPEED;
                return;
            }
            B->bow = 0.0f;
            B->rest = 1.8f;
        }
    } else B->bow = 0.0f;
    if (shoots && me->arrow_count > 0) {
        { const float go = dist > 12.0f ? 1.0f : 0.3f; pad->axis[0] = -sinf(local) * go; pad->axis[1] = cosf(local) * go; }
        pad->held |= 1u << PBTN_SHOOT;
        if (fmodf(B->t, 0.5f) < 0.1f) pad->held |= 1u << PBTN_SPEED;        /* (as fast as it is let) */
        static int n;
        if (++n % 120 == 0) plat_log(PLAT_LOG_INFO, "versus: shooter has %d arrows, the other %d health, %.1f apart", (int)me->arrow_count, (int)him->health, (double)dist);
        return;
    }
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
/* ---- the match ---------------------------------------------------------------------------------------------------------- */

enum { VS_IDLE, VS_COUNT, VS_FIGHT, VS_ROUND_END, VS_MATCH_END };
#define GOOD 4
#define MOST VERSUS_PLAYERS
static struct {
    int state, round, wins[MOST], need, winner, health;     /* (wins, winner: a team's) */
    int tick;                           /* the countdown's number last sounded */
    float t;
    float start[MOST][3], face[MOST];
    uint8_t flags[MOST];                /* a live hero's object flags (+0x110): death takes two of them */
    float good[MOST][GOOD][3], good_t;  /* where each stood, half a second apart (the newest first) */
    VersusResults res;
    int was[MOST], done;                /* each one's health a frame ago; the results were answered */
    float shot_wait[MOST];              /* until each one may shoot again */
    float shot_t[MOST]; int shot_by[MOST];      /* a shot struck him a moment ago: whose (1 + the player) */
    float kick_t[MOST];                 /* he pressed his knock-back button a moment ago */
    int took[MOST];                     /* the damage each took this round */
    uint32_t kick_held;                 /* the others' knock-back buttons this frame (bit: the player) */
    int arrows_was[MOST];               /* each one's arrows a frame ago */
    uint8_t foe_struck[MOST];           /* an enemy's blow landed on him since the last frame: what he lost is no hero's doing */
    int carrier1, pts;                  /* Find the Shield: 1 + who carries it (0 nobody); what the last fall was worth */
    int shield_out;                     /* ... it lies at shield_at */
    float shield_at[3], shield_t;       /* ... for this long */
    int shp[MOST];                      /* the shield orc's shield: blows it still takes (0: none, or broken) */
    uint8_t broke[MOST];                /* ... broken this round */
    const char *note; int note_num; float note_t;       /* a line under the banner, for this long */
    PickupObj *pk[8];                   /* the round's pickups */
    int npk;
    PlayerHooks real;                   /* the first player's pad, behind ours (the last: a level's reset leaves it) */
} vs;
int versus_frozen, versus_over, versus_rounds, versus_health_each, versus_kind;
int versus_health_most(void) { return versus_health_each > 0 ? versus_health_each : VERSUS_HEALTH; }

static Obj *hero(int i) { return i ? (i <= second_count ? second_heroes[i - 1] : NULL) : second_first(); }
int versus_players(void) { return versus_on && second_count ? 1 + second_count : 0; }
/* players 1 and 3 against 2 and 4, or each for himself */
int versus_team(int p) { return versus_kind == VERSUS_TEAMS ? p & 1 : p; }
int versus_teams(void) { return versus_kind == VERSUS_TEAMS ? 2 : versus_players(); }
static int index_of(const Obj *o)
{
    if (!o) return -1;
    if (o == second_first()) return 0;
    int k = second_slot(o);
    return k ? k : -1;
}
/* the nearest foe of player i who stands (-1: none) */
static int foe_of(int i)
{
    Obj *me = hero(i);
    int best = -1;
    float bd = 0.0f;
    for (int j = 0; me && j < versus_players(); j++) {
        Obj *o = hero(j);
        if (!o || versus_team(j) == versus_team(i) || o->health < 1) continue;
        float dx = o->pos.x - me->pos.x, dy = o->pos.y - me->pos.y, d = dx * dx + dy * dy;
        if (best < 0 || d < bd) { best = j; bd = d; }
    }
    return best;
}

/* a blow sent by `from` (a hero, or something of his) at hero `to`: 1 = they are on one team, it does not land */
int versus_mates(const Obj *from, const Obj *to)
{
    if (!versus_on || versus_kind != VERSUS_TEAMS || !from || !to) return 0;
    int a = index_of(from), b = index_of(to);
    if (a < 0 && from->parent) a = index_of(from->parent);
    if (a < 0 || b < 0 || a == b || versus_team(a) != versus_team(b)) return 0;
    static int said;
    if (!said++) plat_log(PLAT_LOG_INFO, "versus: a blow of player %d's on his team-mate, player %d, does not land (said once)", a + 1, b + 1);
    return 1;
}

void versus_bot(SecondPad *pad, float dt)
{
    static Bot b[MOST];
    int i = second_asking >= 1 && second_asking <= second_count ? second_asking : 1, f = foe_of(i);
    if (f >= 0) bot(&b[i], pad, dt, hero(i), hero(f));
}

/* (tests: LOTR_VS_P1BOT=1, the bot plays the first hero too) */
static struct { int on; SecondPad pad; uint32_t was; Bot b; } p1;
/* A shot a second (TooTawersRecomp's rule): for that long after one's arrow has left, with the bow up, what looses the next -
   the two attack buttons, the right stick - is not passed on. */
#define SHOT_EVERY 1.0f
static int p1_bow(int p) { return p1.on ? (int)(p1.pad.held >> PBTN_SHOOT & 1) : vs.real.held(p, PBTN_SHOOT); }
static int p1_waits(int p, int b) { return vs.shot_wait[0] > 0.0f && (b == PBTN_SPEED || b == PBTN_FIERCE) && p1_bow(p); }
void (*versus_event)(int kind, int who, int a, int b, int c);
static void tell(int kind, int who, int a, int b, int c) { if (versus_event) versus_event(kind, who, a, b, c); }
void versus_pad_rules(int k, SecondPad *pad)
{
    if (versus_on && k > 0 && k < MOST) vs.kick_held = (vs.kick_held & ~(1u << k)) | ((pad->held >> PBTN_KNOCKBACK & 1u) << k);
    if (!versus_on || k < 0 || k >= MOST || !(vs.shot_wait[k] > 0.0f) || !(pad->held >> PBTN_SHOOT & 1)) return;
    pad->held &= ~(1u << PBTN_SPEED | 1u << PBTN_FIERCE);
    pad->axis[2] = pad->axis[3] = 0.0f;
}
static int f_held(int p, int b) { return versus_frozen || p1_waits(p, b) ? 0 : p1.on ? (int)(p1.pad.held >> b & 1) : vs.real.held(p, b); }
static int f_pressed(int p, int b) { return versus_frozen || p1_waits(p, b) ? 0 : p1.on ? (int)((p1.pad.held & ~p1.was) >> b & 1) : vs.real.pressed(p, b); }
static int f_released(int p, int b) { return versus_frozen ? 0 : p1.on ? (int)((~p1.pad.held & p1.was) >> b & 1) : vs.real.released(p, b); }
static float f_axis(int p, int a) { return versus_frozen || (a >= 2 && vs.shot_wait[0] > 0.0f && p1_bow(p)) ? 0.0f : p1.on ? (a >= 0 && a < 4 ? p1.pad.axis[a] : 0.0f) : vs.real.axis(p, a); }

void versus_level_reset(void)
{
    memset(&vs.state, 0, sizeof vs - offsetof(__typeof__(vs), state) - sizeof vs.real);
    versus_frozen = versus_on;
    versus_over = 0;
    memset(&foes, 0, sizeof foes);
    foes.seed = ((uint32_t)plat_ticks_us() ^ (uint32_t)(plat_ticks_us() >> 20) * 40503u) * 2654435761u | 1u;
}

int versus_hero(const Obj *o) { return versus_on && second_count && index_of(o) >= 0; }
int versus_spared(const Obj *o) { return versus_frozen && versus_hero(o); }
int versus_wins(int p) { return p >= 0 && p < MOST ? vs.wins[versus_team(p)] : 0; }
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
    vs.res.players = versus_players();
    vs.res.teams = versus_kind == VERSUS_TEAMS;
    for (int p = 0; p < MOST; p++) vs.res.rounds[p] = versus_wins(p);
    return &vs.res;
}
void versus_results_done(void) { if (vs.state == VS_MATCH_END && vs.t >= 3.0f) vs.done = 1; }

/* a winner's name: a player, or his team (TooTawersRecomp's: the orange team is players 1 and 3, the red 2 and 4) */
const char *versus_side_name(int side)
{
    static char text[24];
    if (versus_kind == VERSUS_TEAMS) return side ? "RED TEAM" : "ORANGE TEAM";
    snprintf(text, sizeof text, "PLAYER %d", side + 1);
    return text;
}

/* who won the match, as a pack's line: the two sides' rounds, or with more sides the winner's */
const char *versus_won_line(int num[3], int *count)
{
    const int w = vs.winner < 0 ? 0 : vs.winner;
    num[0] = w + 1; num[1] = vs.wins[w];
    if (versus_teams() > 2) { *count = 2; return "PLAYER {1} WINS  {2}"; }
    num[2] = vs.wins[w ^ 1];
    *count = 3;
    return versus_kind == VERSUS_TEAMS ? "TEAM {1} WINS  {2} - {3}" : "PLAYER {1} WINS  {2} - {3}";
}

/* the banner: a line as the language packs have it (TooTawersRecomp's words) and its numbers; NULL none */
const char *versus_banner(int num[3], int *count)
{
    const int teams = versus_kind == VERSUS_TEAMS, w = vs.winner;
    *count = 0;
    switch (vs.state) {
    case VS_COUNT:
        if (vs.t >= 4.2f) return NULL;
        *count = 1;
        if (vs.t < 1.2f) { num[0] = vs.round; return "ROUND {1}"; }
        num[0] = 3 - (int)(vs.t - 1.2f);
        return "{1}";
    case VS_FIGHT: return vs.t < 1.0f ? "FIGHT!" : NULL;
    case VS_ROUND_END:
        if (vs.t < 0.8f) return NULL;
        if (w < 0) { *count = 1; num[0] = vs.round; return "ROUND {1}: A DRAW"; }
        *count = 2; num[0] = w + 1; num[1] = vs.round;
        if (versus_rules == VERSUS_SHIELD) { num[1] = vs.pts; return "PLAYER {1} +{2}"; }
        return teams ? "TEAM {1} WINS ROUND {2}" : "PLAYER {1} WINS ROUND {2}";
    case VS_MATCH_END:
        if (vs.t < 0.8f || vs.t >= 2.5f || w < 0) return NULL;       /* (then the results) */
        return versus_won_line(num, count);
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
    if (!o || o->health >= 1) return;
    if (i) second_enter_as(i);
    actor_ressurect(o);
    if (o->brain) brain_pause(o->brain);                /* (a hero: his pad, not his brain) */
    o->flags100 |= vs.flags[i] & 0x28;                  /* (a spawner gives an enemy these back; nothing does a hero) */
    o->health = vs.health;
    if (i) second_leave();
}

/* ---- the match's sounds: the game's own (the menus' and the level-up's), no files of ours. The countdown's ticks, the
   round's start (the cheats' chime), a round won, the match won. Only what a level's banks hold: the menus' own sounds are
   not loaded in play */
#define VS_ARROWS 10                    /* each one's arrows a round, and the most a pickup fills him to */
int sound_bank_find(int id);         /* world/sound.c: the wave of a sound in the banks loaded, < 0 none */
static struct { int id; float pan, t; } snd[4];
static void vs_sfx(int id, float pan)
{
    if (sound_bank_find(id) < 0) return;
    for (int k = 0; k < 4; k++) if (!snd[k].id) { snd[k].id = id; snd[k].pan = pan; snd[k].t = 0.0f; return; }
}
/* each frame: a 2D sound gets a voice or nothing, and at a killing blow every voice is busy - asked again for a second */
static void vs_sfx_run(float dt)
{
    for (int k = 0; k < 4; k++) {
        if (!snd[k].id) continue;
        if (sound_play_2d(snd[k].id, 1.0f, 0.0f, snd[k].pan, 0.0f, 0) || (snd[k].t += dt) > 1.0f) snd[k].id = 0;
    }
    if (getenv("LOTR_VS_SFX_LIST")) {
        static int once;
        static const int ids[] = { 0xbb6, 0xab8, 0xab9, 0xab4, 0xab5, 0xaaf, 0xa8d, 0xa91, 0xa94, 0xa95, 0xa9f, 0xd9, 0x9c5, 0x9c6, 0x9cd, 0x9d1, 0xbae, 0xbaf };
        if (!once++) for (unsigned k = 0; k < sizeof ids / sizeof ids[0]; k++) plat_log(PLAT_LOG_INFO, "versus: sound 0x%x: %s", ids[k], sound_bank_find(ids[k]) >= 0 ? "loaded" : "not loaded");
    }
}

/* ---- the round's pickups: health in the middle between the first two starts and, where the heroes carry arrows, arrows to
   either side of it. They lie there for the round (no timing out) and anybody takes them: a hero within reach who is short
   of what one gives. Enemies' drops in an arena are taken the same way. (The modes' rules follow TooTawersRecomp's.) */
#define PK_REACH 1.7f
static void pk_clear(void)
{
    for (int k = 0; k < vs.npk; k++) {
        PickupObj *p = vs.pk[k];
        for (int a = 0; a < pickup_manager.nactive; a++)        /* (still the manager's: not handed to something else since) */
            if (pickup_manager.elem[pickup_manager.active[a]].obj == p && (p->flags & 2)) pickup_despawn(p);
    }
    vs.npk = 0;
}
static void pk_out(float x, float y, float z, int type)
{
    if (vs.npk >= (int)(sizeof vs.pk / sizeof vs.pk[0])) return;
    const float at[4] = { x, y, z, 1.0f };
    const int before = pickup_manager.nactive;
    pickup_generate(at, at, type);
    if (pickup_manager.nactive < 1 || pickup_manager.nactive < before) return;
    PickupObj *p = pickup_manager.elem[pickup_manager.active[pickup_manager.nactive - 1]].obj;
    if (!p || !(p->flags & 2) || p->type != type || p->obj.pos.x != x || p->obj.pos.y != y) return;      /* (the level has no pool: none) */
    p->flags |= 8;
    p->duration = 0.0f;
    vs.pk[vs.npk++] = p;
}
static void pk_round(void)
{
    pk_clear();
    if (getenv("LOTR_VS_NO_PICKUPS") || versus_players() < 2) return;
    const float mx = (vs.start[0][0] + vs.start[1][0]) * 0.5f, my = (vs.start[0][1] + vs.start[1][1]) * 0.5f;
    const float mz = (vs.start[0][2] + vs.start[1][2]) * 0.5f;
    float dx = vs.start[1][0] - vs.start[0][0], dy = vs.start[1][1] - vs.start[0][1], d = sqrtf(dx * dx + dy * dy);
    if (d < 0.1f) { dx = 1.0f; dy = 0.0f; d = 1.0f; }
    dx /= d; dy /= d;
    pk_out(mx, my, mz, 0);
    Obj *a = hero(0);
    if (a && a->max_arrows > 0) {
        pk_out(mx - dy * 6.0f - dx * 2.0f, my + dx * 6.0f - dy * 2.0f, mz, 6);
        pk_out(mx + dy * 6.0f + dx * 2.0f, my - dx * 6.0f + dy * 2.0f, mz, 6);
    }
    plat_log(PLAT_LOG_INFO, "versus: round %d: %d pickups out about %.1f %.1f %.1f", vs.round, vs.npk, (double)mx, (double)my, (double)mz);
}
static void pk_touch(void)
{
    const int n = versus_players();
    for (int k = 0; k < pickup_manager.nactive; k++) {
        PickupObj *p = pickup_manager.elem[pickup_manager.active[k]].obj;
        if (!p || !(p->flags & 2) || (p->flags & 5)) continue;
        const int heals = p->type == 0 || p->type == 1 || p->type == 4 || p->type == 5, arrows = p->type == 6 || p->type == 7;
        if (!heals && !arrows) continue;
        for (int i = 0; i < n; i++) {
            Obj *o = hero(i);
            if (!o || o->health < 1) continue;
            const float ex = o->pos.x - p->obj.pos.x, ey = o->pos.y - p->obj.pos.y, ez = o->pos.z - p->obj.pos.z;
            if (ex * ex + ey * ey > PK_REACH * PK_REACH || ez > 4.0f || ez < -5.0f) continue;
            if (heals) {
                if (o->health >= vs.health) continue;
                const int h = o->health + (p->type == 0 || p->type == 4 ? vs.health / 3 : vs.health);
                o->health = h > vs.health ? vs.health : h;
                vs.was[i] = o->health;
            } else {
                if (o->arrow_count >= o->max_arrows) continue;
                const int c = o->arrow_count + (p->type == 6 ? 5 : 10);
                o->arrow_count = (int16_t)(c > o->max_arrows ? o->max_arrows : c);
            }
            p->flags |= 1;
            if (pickup_hooks.play_sfx) pickup_hooks.play_sfx(heals ? 0x9c5 : 0x9d1);
            pickup_despawn(p);
            tell(VSE_PICKUP, i, 0, 0, 0);
            plat_log(PLAT_LOG_INFO, "versus: player %d takes %s: health %d, arrows %d", i + 1, heals ? "health" : "arrows", (int)o->health, (int)o->arrow_count);
            break;
        }
    }
}

/* ---- a line under the banner */
static void say(const char *line, int num, float secs) { vs.note = line; vs.note_num = num; vs.note_t = secs; }

/* ---- a place on the level's ground: a cell of the path map without walls, the ground under it by the level's collision, and a way
   there from the first hero's start through the path rooms. 0: not this time (asked again) */
static uint32_t rng_state;
static uint32_t rnd(void)
{
    if (!rng_state) rng_state = foes.seed | 1u;
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}
static int spot(float out[3])
{
    if (pathmap.rooms < 1 || !coll_world) return 0;
    const PathRoom *r = pathmap_get_room(&pathmap, (int)(rnd() % (uint32_t)pathmap.rooms));
    if (!r || !room_good(r) || r->cols < 1 || r->rows < 1) return 0;
    const int c = (int)(rnd() % (uint32_t)r->cols), w = (int)(rnd() % (uint32_t)r->rows);
    const unsigned tile = (unsigned)(w * r->cols + c);
    for (int d = 0; d < 4; d++) if (room_weight(r, tile, d, 0) != 0) return 0;
    const float x = r->box_min[0] + ((float)c + 0.5f) * (float)r->cell_size, y = r->box_min[1] + ((float)w + 0.5f) * (float)r->cell_size;
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = x; a.start[1] = y; a.start[2] = r->box_max[2] + 3.0f; a.start[3] = 2.0f;
    a.end[0] = x; a.end[1] = y; a.end[2] = r->box_min[2] - 6.0f; a.end[3] = 2.0f;
    a.dir[2] = a.end[2] - a.start[2];
    world_point_collision(coll_world, &a);
    if (!(a.flags & 1) || a.normal[2] < 0.8f) return 0;        /* (level ground) */
    const float from_at[4] = { vs.start[0][0], vs.start[0][1], vs.start[0][2], 1.0f };
    const int from = pathmap_which_room(&pathmap, from_at);
    if (from >= 0 && from != r->index) {
        float d1[3], d2[3], way;
        if (!pathmap_route(from, r->index, d1, d2, &way)) return 0;
    }
    out[0] = x; out[1] = y; out[2] = a.start[2] + a.t * a.dir[2];
    return 1;
}
/* how far a place is from the nearest hero who stands (level) */
static float heroes_from(const float at[3])
{
    float best = 1e9f;
    for (int i = 0; i < versus_players(); i++) {
        const Obj *o = hero(i);
        if (!o) continue;
        const float dx = o->pos.x - at[0], dy = o->pos.y - at[1], d = sqrtf(dx * dx + dy * dy);
        if (d < best) best = d;
    }
    return best;
}

/* ---- the arena's enemies (foe_kept): once, as the match begins, spread over the map in pairs - each pair at a place 18 units at
   least from every hero and 30 from another pair (the level has them where its story brings them). They fight whoever is near,
   their blows a hero's own (FOE_BLOW) and nobody's score; one slain is the nearest hero's within 10 units (the trophies' count).
   The slain stay so for the match. LOTR_VS_FOE_NEAR (tests): the first two beside the first two heroes. */
#define FOE_BLOW 60
static void foe_note(Obj *o, void *ctx)
{
    (void)ctx;
    if (foes.n < FOES && index_of(o) < 0 && o->health >= 1) foes.o[foes.n++] = o;
}
static void foes_spread(void)
{
    float sp[8][3];
    int ns = 0;
    foes.placed = 1;
    foes.n = 0;
    if (!versus_foes_on()) return;
    world_foreach(1u << OBJT_ACTOR3, foe_note, NULL);
    for (int tries = 0; tries < 600 && ns < 8 && foes.n; tries++) {
        float p[3];
        if (!spot(p) || heroes_from(p) < 18.0f || fabsf(p[2] - vs.start[0][2]) > 25.0f) continue;
        int ok = 1;
        for (int k = 0; k < ns && ok; k++) { const float dx = p[0] - sp[k][0], dy = p[1] - sp[k][1]; if (dx * dx + dy * dy < 30.0f * 30.0f) ok = 0; }
        if (ok) { memcpy(sp[ns], p, sizeof p); ns++; }
    }
    for (int k = 0; k < foes.n; k++) {
        Obj *o = foes.o[k];
        foes.up[k] = 1;
        if (getenv("LOTR_VS_FOE_NEAR") && k < 2 && hero(k)) {
            const float at[3] = { hero(k)->pos.x + 3.0f, hero(k)->pos.y + 2.0f * (float)k, hero(k)->pos.z + 0.5f };
            put(o, at);
        } else if (ns) {
            const float *q = sp[(k / 2) % ns], ang = (float)(k & 1) * 3.14159f + (float)(k / 2);
            const float at[3] = { q[0] + 1.8f * cosf(ang), q[1] + 1.8f * sinf(ang), q[2] + 0.5f };
            put(o, at);
        }
        plat_log(PLAT_LOG_INFO, "versus: enemy %d at %.1f %.1f %.1f", k + 1, (double)o->pos.x, (double)o->pos.y, (double)o->pos.z);
    }
    plat_log(PLAT_LOG_INFO, "versus: %d enemies spread over %d places", foes.n, ns);
}
static void foes_frame(void)
{
    for (int k = 0; k < foes.n; k++) {
        const Obj *o = foes.o[k];
        if (!foes.up[k] || o->health >= 1) continue;
        foes.up[k] = 0;
        int who = -1;
        float bd = 10.0f * 10.0f;
        for (int i = 0; i < versus_players(); i++) {
            const Obj *h = hero(i);
            const float dx = h->pos.x - o->pos.x, dy = h->pos.y - o->pos.y, d = dx * dx + dy * dy;
            if (d < bd) { bd = d; who = i; }
        }
        plat_log(PLAT_LOG_INFO, "versus: enemy %d slain%s%.0d", k + 1, who >= 0 ? " by player " : "", who + 1);
        if (who >= 0) tell(VSE_FOE, who, 0, 0, 0);
    }
}

/* ---- Find the Shield (TooTawersRecomp's): the shield lies somewhere on the map, 14 to 30 units from the heroes, and until
   somebody takes it no blow counts. Its carrier deals a third more; felling the carrier is a point and the shield goes to a new
   place, the carrier felling another is two and he keeps it. The first to the rounds asked for wins. What lies there to see is a
   pickup of the level's (arrows, else health) with the word over it; a shield nobody reached in a while goes somewhere else. */
#define SHIELD_REACH 1.8f
#define SHIELD_MOVES 45.0f
static void pk_clear(void);
static void pk_out(float x, float y, float z, int type);
static void shield_place(void)
{
    float p[3] = { 0, 0, 0 };
    int found = 0;
    for (int tries = 0; tries < 900 && !found; tries++) {
        const float near = tries < 600 ? 14.0f : 8.0f, far = tries < 600 ? 30.0f : 70.0f;
        if (!spot(p)) continue;
        const float d = heroes_from(p);
        found = d >= near && d <= far && fabsf(p[2] - hero(0)->pos.z) < 3.0f;
    }
    if (!found) {                                       /* (no path map: between the starts) */
        p[0] = (vs.start[0][0] + vs.start[1][0]) * 0.5f; p[1] = (vs.start[0][1] + vs.start[1][1]) * 0.5f;
        p[2] = (vs.start[0][2] + vs.start[1][2]) * 0.5f;
    }
    memcpy(vs.shield_at, p, sizeof p);
    vs.shield_out = 1;
    vs.shield_t = 0.0f;
    pk_clear();
    static const int kinds[3] = { 7, 6, 0 };
    for (int k = 0; k < 3 && !vs.npk; k++) pk_out(p[0], p[1], p[2] + 0.2f, kinds[k]);
    plat_log(PLAT_LOG_INFO, "versus: the shield lies at %.1f %.1f %.1f, %.1f from the nearest hero%s", (double)p[0], (double)p[1], (double)p[2],
             (double)heroes_from(p), found ? "" : " (no place found: between the starts)");
}
static void shield_frame(float dt)
{
    if (vs.carrier1) return;
    if (!vs.shield_out || (vs.shield_t += dt) > SHIELD_MOVES) shield_place();
    for (int i = 0; i < versus_players(); i++) {
        const Obj *o = hero(i);
        if (!o || o->health < 1) continue;
        const float dx = o->pos.x - vs.shield_at[0], dy = o->pos.y - vs.shield_at[1], dz = o->pos.z - vs.shield_at[2];
        if (dx * dx + dy * dy > SHIELD_REACH * SHIELD_REACH || fabsf(dz) > 5.0f) continue;
        vs.carrier1 = i + 1;
        vs.shield_out = 0;
        pk_clear();
        say("PLAYER {1} HAS THE SHIELD!", i + 1, 2.5f);
        vs_sfx(0x9cd, 0.0f);
        plat_log(PLAT_LOG_INFO, "versus: player %d takes the shield", i + 1);
        return;
    }
}
static int shield_goal(float *x, float *y)
{
    if (versus_rules != VERSUS_SHIELD || vs.carrier1 || !vs.shield_out || vs.state != VS_FIGHT) return 0;
    *x = vs.shield_at[0]; *y = vs.shield_at[1];
    return 1;
}
int versus_shield_lies(float at[3])
{
    if (!versus_on || versus_rules != VERSUS_SHIELD || vs.carrier1 || !vs.shield_out) return 0;
    memcpy(at, vs.shield_at, sizeof vs.shield_at);
    return 1;
}
int versus_carrier(void) { return versus_on && versus_rules == VERSUS_SHIELD ? vs.carrier1 - 1 : -1; }
const char *versus_note(int num[3], int *count)
{
    *count = 1;
    num[0] = vs.note_num;
    if (vs.note && vs.note_t > 0.0f) return vs.note;
    float sx, sy;
    const Obj *me = hero(0);
    if (!me || !shield_goal(&sx, &sy)) return NULL;
    /* where it is from the first player, by the camera's facing */
    const float cam = player_hooks.cam_heading ? player_hooks.cam_heading() : 0.0f;
    const float dx = sx - me->pos.x, dy = sy - me->pos.y;
    const float ahead = -sinf(cam) * dx + cosf(cam) * dy, right = cosf(cam) * dx + sinf(cam) * dy;
    num[0] = (int)(sqrtf(dx * dx + dy * dy) + 0.5f);
    if (fabsf(ahead) >= fabsf(right)) return ahead >= 0.0f ? "FIND THE SHIELD: {1} AHEAD" : "FIND THE SHIELD: {1} BEHIND";
    return right >= 0.0f ? "FIND THE SHIELD: {1} TO THE RIGHT" : "FIND THE SHIELD: {1} TO THE LEFT";
}

/* ---- what a blow does (actor_apply_damage asks). The shield orc's shield (TooTawersRecomp's): while it holds, each blow on him
   does half and wears it - six blows, a heavy one (100 or more) two; then it is broken for the round and gone from his arm. */
#define ORC_SHIELD 6
uint32_t versus_orcs;
int versus_shield_gone(int p) { return versus_on && p >= 0 && p < MOST && vs.broke[p]; }
int versus_blow(Obj *o, int amount)
{
    const int i = index_of(o);
    if (!versus_on || !second_count || i < 0 || amount < 1 || vs.state != VS_FIGHT) return amount;
    const Obj *by = o->lock_target;
    int j = index_of(by);
    if (j < 0 && by && by->parent) j = index_of(by->parent);
    if (versus_rules == VERSUS_SHIELD && !vs.carrier1) return 0;
    if (j < 0 && by && by->type == OBJT_ACTOR3) {       /* one of the arena's enemies */
        amount = FOE_BLOW;
        vs.foe_struck[i] = 1;
        static int said;
        if (said++ < 6) plat_log(PLAT_LOG_INFO, "versus: an enemy's blow on player %d: %d (said six times)", i + 1, amount);
    } else if (versus_rules == VERSUS_SHIELD && j >= 0 && vs.carrier1 == j + 1) amount = amount * 4 / 3;
    if (vs.shp[i] > 0) {
        const int was = vs.shp[i];
        vs.shp[i] -= amount >= 100 ? 2 : 1;
        amount /= 2;
        if (amount < 1) amount = 1;
        if (vs.shp[i] <= 0) {
            vs.shp[i] = 0;
            vs.broke[i] = 1;
            say("P{1}'S SHIELD IS BROKEN!", i + 1, 2.0f);
            vs_sfx(0xe1, 0.0f);
            plat_log(PLAT_LOG_INFO, "versus: player %d's shield is broken%s%.0d", i + 1, j >= 0 ? " by player " : "", j + 1);
            if (j >= 0) tell(VSE_SHIELDBREAK, j, 0, 0, 0);
        } else {
            vs_sfx(0xdd, 0.0f);
            if (vs.shp[i] <= ORC_SHIELD / 2 && was > ORC_SHIELD / 2) say("P{1}'S SHIELD CRACKS!", i + 1, 1.2f);
        }
    }
    return amount;
}

/* a round begins: all on their feet at their starts, with the same health */
static void round_begin(void)
{
    for (int i = 0; i < versus_players(); i++) {
        Obj *o = hero(i);
        stand(i);
        o->health = vs.health;
        if (o->max_arrows > 0) { o->max_arrows = VS_ARROWS; o->arrow_count = VS_ARROWS; }     /* (a level without the bow: none) */
        vs.arrows_was[i] = o->arrow_count;
        vs.shot_wait[i] = 0.0f;
        vs.took[i] = 0; vs.shot_t[i] = vs.kick_t[i] = 0.0f; vs.shot_by[i] = 0;
        o->targeted_by |= 1u << (o->type & 31);          /* (a hero may be another hero's target: the bow's lock, a swing's turn) */
        vs.shp[i] = versus_orcs >> i & 1 ? ORC_SHIELD : 0;
        vs.broke[i] = 0;
        vs.foe_struck[i] = 0;
        if (versus_rules != VERSUS_SHIELD || vs.round == 1) {       /* (Find the Shield: on from where they stand) */
            if (i) second_enter_as(i);
            put(o, vs.start[i]);
            o->rot.z = vs.face[i];
            if (i) second_leave();
            for (int k = 0; k < GOOD; k++) memcpy(vs.good[i][k], vs.start[i], sizeof vs.start[i]);
        }
        vs.was[i] = vs.health;
    }
    if (versus_rules != VERSUS_SHIELD) pk_clear();
    vs.state = VS_COUNT;
    vs.t = 0.0f;
    vs.tick = 0;
    if (vs.round == 1) tell(VSE_BEGIN, 0, 0, 0, 0);
    if (!(sound.default_dropoff > 0.0f)) sound_set_default_dropoff(12.0f);       /* (how far sounds carry: a level's script sets it, and a match runs none - without it all but a hero's own are silent) */
}

/* After the game's targeting pass (encounter.c), which gives the first hero a target among the enemies and the props and no
   hero another hero: in a round each hero without one gets the nearest standing opponent within the bow's reach and a sixth of
   a turn of his heading - what his shot is aimed at when it leaves (it flies straight: a step aside dodges it) and what his
   swings turn to. (TooTawersRecomp's rule.) */
void versus_shot_landed(const Obj *by, const Obj *on)
{
    int a = -1, b = -1;
    for (int i = 0; versus_on && i < versus_players(); i++) { if (hero(i) == by) a = i; if (hero(i) == on) b = i; }
    if (a < 0 || b < 0) return;
    vs.shot_by[b] = a + 1;
    vs.shot_t[b] = 0.4f;
}

void versus_targets(void)
{
    if (!versus_on || vs.state != VS_FIGHT) return;
    const int n = versus_players();
    for (int i = 0; i < n; i++) {
        Obj *o = hero(i);
        if (!o || !o->brain || o->health < 1) continue;
        Obj *now = o->brain->target;
        if (now && index_of(now) < 0) continue;         /* (an enemy or a prop of the arena: the game's pick stays) */
        Obj *best = NULL;
        float best_d = o->brain->body && o->brain->body->player_bow_range > 0.0f ? o->brain->body->player_bow_range : 60.0f;
        for (int j = 0; j < n; j++) {
            Obj *t = hero(j);
            if (j == i || !t || t->health < 1 || versus_team(j) == versus_team(i)) continue;
            const float dx = t->pos.x - o->pos.x, dy = t->pos.y - o->pos.y, d = sqrtf(dx * dx + dy * dy);
            if (d >= best_d || d < 0.01f) continue;
            if ((-sinf(o->rot.z) * dx + cosf(o->rot.z) * dy) / d < 0.5f) continue;
            best = t;
            best_d = d;
        }
        if (best != now) player_brain_target_both(o->brain, best);
    }
}

/* a hero who left the level's ground (its edges are open where the story never comes) is put back where he stood a while ago */
static void keep_in(float dt)
{
    vs.good_t += dt;
    int note = vs.good_t >= 0.5f;
    if (note) vs.good_t = 0.0f;
    for (int i = 0; i < versus_players(); i++) {
        Obj *o = hero(i);
        float (*g)[3] = vs.good[i];
        if (o->pos.z < g[0][2] - 12.0f) {
            plat_log(PLAT_LOG_INFO, "versus: player %d fell out of the arena at %.1f %.1f %.1f: back to %.1f %.1f %.1f", i + 1,
                     (double)o->pos.x, (double)o->pos.y, (double)o->pos.z, (double)g[GOOD - 1][0], (double)g[GOOD - 1][1], (double)g[GOOD - 1][2]);
            if (i) second_enter_as(i);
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
    const int n = versus_players();
    if (!versus_on || !a || !b || a == b) return;
    if (player_hooks.held != f_held && player_hooks.held) {
        vs.real = player_hooks;
        player_hooks.held = f_held;
        player_hooks.pressed = f_pressed;
        player_hooks.released = f_released;
        player_hooks.axis = f_axis;
    }
    if (vs.state == VS_IDLE) {
        if (versus_kind == VERSUS_TEAMS && n < 4) versus_kind = VERSUS_DUEL;
        for (int i = 0; i < n; i++) {
            Obj *o = hero(i);
            vs.start[i][0] = o->pos.x; vs.start[i][1] = o->pos.y; vs.start[i][2] = o->pos.z;
            vs.face[i] = o->rot.z;
            vs.flags[i] = o->flags100;
        }
        /* the third and the fourth: beside the first and the second (the level's load put them in a row past the second, where an
           arena may have no ground) */
        float ax = vs.start[1][0] - vs.start[0][0], ay = vs.start[1][1] - vs.start[0][1], al = sqrtf(ax * ax + ay * ay);
        if (al < 0.01f) { ax = 1.0f; ay = 0.0f; al = 1.0f; }
        for (int i = 2; i < n; i++) {
            vs.start[i][0] = vs.start[i - 2][0] - ay / al * 4.0f;
            vs.start[i][1] = vs.start[i - 2][1] + ax / al * 4.0f;
            vs.start[i][2] = vs.start[i - 2][2];
            vs.face[i] = vs.face[i - 2];
        }
        vs.health = versus_health_most();
        vs.need = versus_rounds > 0 ? versus_rounds : 3;
        if (getenv("LOTR_VS_ROUNDS")) vs.need = atoi(getenv("LOTR_VS_ROUNDS"));         /* (tests: a shorter match) */
        vs.round = 1;
        if (getenv("LOTR_VS_ORCS")) versus_orcs = (uint32_t)strtoul(getenv("LOTR_VS_ORCS"), NULL, 0);     /* (tests) */
        round_begin();
        foes_spread();
    }
    if (!p1.on && getenv("LOTR_VS_P1BOT")) p1.on = 1;
    if (p1.on) {
        p1.was = p1.pad.held;
        memset(&p1.pad, 0, sizeof p1.pad);
        int f = foe_of(0);
        if (f >= 0) bot(&p1.b, &p1.pad, dt, a, hero(f));
        player_state.use_last_camera_heading = 0;       /* (its stick goes by the camera as it is now, as the second's) */
    }
    vs.t += dt;
    if (vs.note_t > 0.0f) vs.note_t -= dt;
    vs_sfx_run(dt);
    keep_in(dt);
    switch (vs.state) {
    case VS_COUNT:
        if (vs.t < 1.0f) for (int i = 0; i < n; i++) stand(i);
        if (vs.t >= 1.2f && vs.t < 4.2f && vs.tick != 1 + (int)(vs.t - 1.2f)) { vs.tick = 1 + (int)(vs.t - 1.2f); vs_sfx(0xbb6, 0.0f); }     /* (3, 2, 1: the menus' tick) */
        if (vs.t >= 4.2f) { vs.state = VS_FIGHT; vs.t = 0.0f; for (int i = 0; i < n; i++) vs.was[i] = hero(i)->health; if (versus_rules != VERSUS_SHIELD) pk_round(); vs_sfx(0xd9, 0.0f); }
        break;
    case VS_FIGHT: {
        vs.res.time += dt;
        if (versus_rules == VERSUS_SHIELD) shield_frame(dt); else pk_touch();
        foes_frame();
        for (int i = 0; i < n; i++) {                   /* an arrow less: his shot has left */
            const int c = hero(i)->arrow_count;
            if (vs.shot_wait[i] > 0.0f) vs.shot_wait[i] -= dt;
            if (c < vs.arrows_was[i]) {
                vs.shot_wait[i] = SHOT_EVERY;
                if (getenv("LOTR_VS_BOW_LOG")) plat_log(PLAT_LOG_INFO, "versus: player %d shoots at %.2f s, %d arrows left", i + 1, (double)vs.res.time, c);
            }
            vs.arrows_was[i] = c;
        }
        for (int i = 0; i < n; i++) {                   /* what one lost, a foe dealt (with more than one: the nearest of them) */
            int now = hero(i)->health < 0 ? 0 : hero(i)->health, lost = vs.was[i] - now, by = foe_of(i);
            const int shot = vs.shot_t[i] > 0.0f && vs.shot_by[i] && !vs.foe_struck[i];
            if (shot) by = vs.shot_by[i] - 1;
            if (vs.foe_struck[i]) by = -1;              /* (an enemy's blow: nobody's) */
            vs.foe_struck[i] = 0;
            if (vs.shot_t[i] > 0.0f) vs.shot_t[i] -= dt;
            if (lost > 0) vs.took[i] += lost;
            if (lost > 0 && by >= 0) {
                tell(VSE_HIT, by, lost, shot, !shot && vs.kick_t[by] > 0.0f);
                if (shot) vs.shot_t[i] = 0.0f; else vs.kick_t[by] = 0.0f;
                vs.res.damage[by] += lost;
                vs.res.blows[by]++;
                if (lost > vs.res.hardest[by]) vs.res.hardest[by] = lost;
            }
            vs.was[i] = now;
        }
        for (int i = 0; i < n; i++) {                   /* the knock-back button, for a moment after it */
            const int held = i ? (int)(vs.kick_held >> i & 1) : p1.on ? (int)(p1.pad.held >> PBTN_KNOCKBACK & 1) : vs.real.held ? vs.real.held(0, PBTN_KNOCKBACK) : 0;
            if (held) vs.kick_t[i] = 0.8f; else if (vs.kick_t[i] > 0.0f) vs.kick_t[i] -= dt;
        }
        int up = 0, side = -1;                          /* the teams with somebody standing */
        for (int i = 0; i < n; i++) {
            if (hero(i)->health < 1 || versus_team(i) == side) continue;
            int seen = 0;
            for (int j = 0; j < i; j++) seen |= hero(j)->health >= 1 && versus_team(j) == versus_team(i);
            if (!seen) { up++; side = versus_team(i); }
        }
        if (up <= 1) {
            vs.winner = up ? side : -1;
            vs.pts = 1;
            if (versus_rules == VERSUS_SHIELD) {        /* the carrier's fall: one, and the shield lies somewhere new; his blow: two */
                if (vs.carrier1 && vs.carrier1 == vs.winner + 1) vs.pts = 2;
                else { vs.carrier1 = 0; vs.shield_out = 0; }
            }
            if (vs.winner >= 0) vs.wins[vs.winner] += vs.pts;
            vs.state = vs.winner >= 0 && vs.wins[vs.winner] >= vs.need ? VS_MATCH_END : VS_ROUND_END;
            if (vs.winner >= 0) {
                int who = vs.winner;                    /* (a team: the one of it who stands) */
                for (int i = 0; i < n; i++) if (versus_team(i) == vs.winner && hero(i)->health >= 1) { who = i; break; }
                tell(VSE_ROUND, vs.winner, hero(who)->health, vs.took[who], (int)(vs.t * 1000.0f));
                if (vs.state == VS_MATCH_END) tell(VSE_MATCH, vs.winner, 0, 0, 0);
            }
            if (vs.winner >= 0) vs_sfx(0xaaf, 0.0f);         /* (the level-up's; the match: the elf stone's with it) */
            if (vs.state == VS_MATCH_END) vs_sfx(0x9cd, 0.0f);
            plat_log(PLAT_LOG_INFO, "versus: round %d to %s after %.1f s (%d : %d : %d : %d)%s", vs.round, vs.winner < 0 ? "nobody" : versus_side_name(vs.winner),
                     (double)vs.t, vs.wins[0], vs.wins[1], vs.wins[2], vs.wins[3], vs.state == VS_MATCH_END ? ", the match is won" : "");
            vs.t = 0.0f;
        }
        break;
    }
    case VS_ROUND_END:
        if (vs.t >= 4.0f) { vs.round++; round_begin(); }
        break;
    case VS_MATCH_END:
        if (vs.done || vs.t >= 20.0f) versus_over = 1 + vs.winner;      /* (the results: until a button, or a while) */
        break;
    }
    versus_frozen = vs.state != VS_FIGHT;
}
