/* ClEncounter - see encounter.h.
 *
 * Arithmetic as on the Xbox: the heading round the player is the game's octant heading of
 * (engager - player) worked out in x87 precision (Xbox 0x189f0), the spread test subtracts two
 * of those in x87 and wraps by 2 pi; distances are x87 square roots of float differences.
 *
 * Quirks kept: a free engager near the player takes slot 0 of the attacker list even when the
 * list is empty (the count stays 0); the engagers list has no bound check against the player's
 * max_attackers (here: at most ENC_ENGAGERS); the player's own target joins the camera list
 * without the 63-entry check. The lists the target detector gets have no bound checks on the
 * Xbox (here: 64 attackers, 128 targets).
 */
#include "prop.h"
#include "encounter.h"
#include "../player/versus.h"
#include "actor.h"
#include "brain.h"
#include "controller.h"
#include "service.h"
#include "target.h"

#include <math.h>
#include <string.h>

Encounter enc;
float clock_mission_milli;
float num_player_attackers = 1.0f;

typedef double D;

#define PI_F 3.14159274f            /* Xbox 0x172204 */
#define LADDER_UP_X 0.3            /* ClSiegeLadder::getStatus: rot.x below this = up (0x172328, a
                                    * double: the Xbox compares with FCOMP double) */

static void input(Obj *a, int n)
{
    if (a && a->brain) brain_ctrl_input(&a->brain->ctrl, n);
}

void encounter_init(void)                                                   /* 0x278780 */
{
    enc.nfollowers = enc.nnpcs = enc.nenemies = enc.nprops = 0;
    enc.min_spread = 1.57079637f;
    enc.max_spread = 6.28318548f;
    enc.change_condition = 3;
    enc.monster_frame = 0;
    enc.ncamera = 0;
    num_player_attackers = 1.0f;
    encounter.enforce_player_bubble = 1;
    encounter.nengagers = 0;
    encounter.nlast_player_attackers = 0;
    encounter.always_find_target = 0;
    encounter.troll_boss_column = NULL;
    encounter.lurtz_statue = NULL;
    encounter.statue_hit = NULL;    /* (the Xbox keeps it into the next level; it would point to nothing here) */
    gibs_reset();
}

int encounter_is_player_attacker(const Obj *a)                              /* 0x57680 */
{
    for (int i = 0; i < encounter.nlast_player_attackers; i++)
        if (encounter.last_player_attackers[i] == a) return 1;
    return 0;
}

int encounter_is_engager(const Obj *a)                                      /* 0x576a0 */
{
    for (int i = 0; i < encounter.nengagers; i++)
        if (encounter.engagers[i] == a) return 1;
    return 0;
}

/* ---- GatherActors (0x5a450) ------------------------------------------------------------- */

static void gather_actor(Obj *o, void *ctx)
{
    (void)ctx;
    Obj *p = world.player;
    if (o == p) return;
    if (!(o->flags101 & 0x10) || actor_health(o) < 1 || o->script_controlled || !(o->flags101 & 0x20)) {
        if (o->brain) brain_removed_from_active_area(o->brain);
    } else if (o->brain && o->brain->leader == p) {
        if (enc.nfollowers < ENC_FOLLOWERS) enc.followers[enc.nfollowers++] = o;
    } else if (o->type == 3) {
        if (enc.nenemies < ENC_LIST) enc.enemies[enc.nenemies++] = o;
    } else {
        if (enc.nnpcs < ENC_LIST) enc.npcs[enc.nnpcs++] = o;
    }
}

/* closer to the player than the player body's range_far */
static int near_player(const Obj *o)
{
    const Obj *p = world.player;
    const Brain *pb = player_state.brain;
    if (!p || !pb || !pb->body) return 0;
    float dx = o->pos.x - p->pos.x, dy = o->pos.y - p->pos.y, dz = o->pos.z - p->pos.z;
    return sqrt((D)dx * dx + (D)dy * dy + (D)dz * dz) < (D)pb->body->range_far;
}

static void gather_prop(Obj *o, void *ctx)
{
    int ladder = *(const int *)ctx;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40) || actor_health(o) <= 0 || !(o->flags101 & 0x20))
        return;
    if (ladder ? !((D)o->rot.x < LADDER_UP_X) : !(o->targetable & 1)) return;
    if (near_player(o) && enc.nprops < ENC_LIST) enc.props[enc.nprops++] = o;
}

void encounter_gather_actors(void)                                          /* 0x5a450 */
{
    enc.nfollowers = enc.nnpcs = enc.nenemies = enc.nprops = 0;
    enc.num_engagers = world.player ? world.player->max_attackers : 0;
    world_foreach(0x80000Eu, gather_actor, NULL);
    int ladder = 0;
    world_foreach(0x80u, gather_prop, &ladder);
    ladder = 1;
    world_foreach(0x1000000u, gather_prop, &ladder);
}

/* ---- PickTargets (0x5a920) -------------------------------------------------------------- */

static int append(Obj **dst, int n, int cap, Obj *const *src, int ns)
{
    for (int i = 0; i < ns && n < cap; i++) dst[n++] = src[i];
    return n;
}

void encounter_pick_targets(void)                                           /* 0x5a920 */
{
    static Obj *good[1 + ENC_FOLLOWERS + ENC_LIST], *tg[TD_TARGETS];
    int ng = 0, nt = 0;
    good[ng++] = world.player;
    ng = append(good, ng, TD_ATTACKERS, enc.followers, enc.nfollowers);
    ng = append(good, ng, TD_ATTACKERS, enc.npcs, enc.nnpcs);
    TargetDetector *d = &target_detector;
    if (!enc.monster_frame) {
        nt = append(tg, nt, TD_TARGETS, enc.enemies, enc.nenemies);
        nt = append(tg, nt, TD_TARGETS, enc.props, enc.nprops);
        encounter.attacking_me_weight = 1.15f;
        encounter.continuity_weight = 1.15f;
        td_init_for_pass(d, good, ng, tg, nt);
    } else {
        nt = append(tg, nt, TD_TARGETS, good, ng);
        nt = append(tg, nt, TD_TARGETS, enc.props, enc.nprops);
        encounter.attacking_me_weight = 1.35f;
        encounter.continuity_weight = 1.05f;
        td_init_for_pass(d, enc.enemies, enc.nenemies, tg, nt);
    }
    for (int i = 0; i < d->nattackers; i++) td_create_target_list(d, i);
    td_pick_targets(d, 1);
    enc.monster_frame = !enc.monster_frame;
    versus_targets();                   /* (port: a Versus match's heroes target each other) */
}

/* ---- PlayerEngage (0x59140) ------------------------------------------------------------- */

/* Xbox 0x189f0 (b = -dx, a = dy): the octant heading in x87, rounded to a float at the end */
static float heading_x87(float b, float a)
{
    if (a == 0.0f && b == 0.0f) return 0.0f;
    D fa = fabs((D)a), fb = fabs((D)b), h;
    int lt = fa < fb;
    if (0.0f < a) {
        if (b <= 0.0f) h = lt ? fa / fb + 6.0 : (1.0 - fb / fa) + 7.0;
        else           h = lt ? (1.0 - fa / fb) + 1.0 : fb / fa;
    } else if (b <= 0.0f) {
        h = lt ? (1.0 - fa / fb) + 5.0 : fb / fa + 4.0;
    } else {
        h = lt ? fa / fb + 2.0 : (1.0 - fb / fa) + 3.0;
    }
    return (float)((D)3.14159274f * (D)0.25f * h);
}

static void remove_attacker(int idx)
{
    int n = encounter.nlast_player_attackers;
    for (int j = idx; j < n - 1; j++) {
        enc.frames[j] = enc.frames[j + 1];
        encounter.last_player_attackers[j] = encounter.last_player_attackers[j + 1];
    }
    encounter.last_player_attackers[n - 1] = NULL;
    enc.frames[n - 1] = 0;
    encounter.nlast_player_attackers = n - 1;
}

void encounter_player_engage(void)                                          /* 0x59140 */
{
    Obj *p = world.player;
    float dist[ENC_ENGAGERS];
    for (int i = 0; i < ENC_ENGAGERS; i++) dist[i] = 1000.0f;
    int ne = enc.num_engagers > ENC_ENGAGERS ? ENC_ENGAGERS : enc.num_engagers;
    encounter.nengagers = 0;
    /* the enemies after the player, nearest first */
    for (int k = 0; k < enc.nenemies; k++) {
        Obj *e = enc.enemies[k];
        if (e->brain->target != p) continue;
        float d = e->brain->dist_to_player;
        for (int i = 0; i < ne; i++) {
            if (!(d < dist[i])) continue;
            for (int j = ne - 1; j > i; j--) {
                dist[j] = dist[j - 1];
                encounter.engagers[j] = encounter.engagers[j - 1];
            }
            dist[i] = d;
            encounter.engagers[i] = e;
            if (encounter.nengagers < ne) encounter.nengagers++;
            break;
        }
    }
    for (int k = 0; k < enc.nenemies; k++) {
        Obj *e = enc.enemies[k];
        if (e->brain->target != p || encounter_is_engager(e)) continue;
        input(e, 0x32);
        input(e, 0x33);
    }
    int na = encounter.nengagers;
    Obj *free_[ENC_ENGAGERS];
    for (int i = 0; i < ENC_ENGAGERS; i++) free_[i] = i < na ? encounter.engagers[i] : NULL;

    /* the attackers that stay, and the slots that come free */
    int removed[ENC_ENGAGERS], nrem = 0;
    for (int k = 0; k < encounter.nlast_player_attackers; k++) {
        Obj *a = encounter.last_player_attackers[k];
        int found = 0;
        for (int i = 0; i < na; i++)
            if (a == encounter.engagers[i]) { free_[i] = NULL; found = 1; break; }
        if (!found) {
            removed[nrem++] = k;
            encounter.last_player_attackers[k] = NULL;
            enc.frames[k] = 0;
            continue;
        }
        int fr = ++enc.frames[k];
        if (enc.change_condition < 1 || enc.change_condition > 4) continue;
        if (a->flags49c & ACTOR_ON_GROUND) {
            removed[nrem++] = k;
            encounter.last_player_attackers[k] = NULL;
            continue;
        }
        if (a->flags49c & 0x80) {
            removed[nrem++] = k;
            a->flags49c &= ~0x80u;
            encounter.last_player_attackers[k] = NULL;
            continue;
        }
        if (!a->brain->keep_flag) {
            if (fr < 0x3d) { enc.frames[k] = fr + 1; continue; }
            Obj *f = free_[0];
            if (!f || (f->flags49c & ACTOR_ON_GROUND) || (f->flags49c & 0x80) ||
                !(f->brain->dist_to_player < a->brain->dist_to_player * 0.5f))
                continue;
        }
        removed[nrem++] = k;
        a->flags49c &= ~0x80u;
        encounter.last_player_attackers[k] = NULL;
    }
    if (na > 0 && free_[0] && free_[0]->brain->dist_to_player < 6.0f &&
        !(free_[0]->flags49c & ACTOR_ON_GROUND) && !(free_[0]->flags49c & 0x80)) {
        encounter.last_player_attackers[0] = free_[0];
        enc.frames[0] = 0;
        free_[0] = NULL;
    }
    /* free slots go to the next free engagers; once none is left, the slots close */
    int searching = 1, shifted = 0;
    for (int r = 0; r < nrem; r++) {
        if (searching) {
            searching = 0;
            for (int i = 0; i < na; i++) {
                if (free_[i] && !(free_[i]->flags49c & ACTOR_ON_GROUND)) {
                    encounter.last_player_attackers[removed[r]] = free_[i];
                    enc.frames[removed[r]] = 0;
                    free_[i] = NULL;
                    searching = 1;
                    break;
                }
            }
            if (searching) continue;
        }
        remove_attacker(removed[r] - shifted);
        shifted++;
    }
    /* nothing came free: take on more engagers while their costs fit */
    if (shifted == 0) {
        D sum = 0.0;
        for (int k = 0; k < encounter.nlast_player_attackers; k++)
            sum += encounter.last_player_attackers[k]->brain->body->engage_cost;
        for (int i = 0; i < na; i++) {
            Obj *f = free_[i];
            if (!f || (f->flags49c & ACTOR_ON_GROUND)) continue;
            D c = f->brain->body->engage_cost;
            if (!(c + sum <= (D)num_player_attackers) || encounter.nlast_player_attackers >= ENC_ENGAGERS) continue;
            int n = encounter.nlast_player_attackers++;
            encounter.last_player_attackers[n] = f;
            enc.frames[n] = 0;
            sum += c;
            free_[i] = NULL;
        }
    }
    for (int k = 0; k < encounter.nlast_player_attackers; k++) {
        Obj *a = encounter.last_player_attackers[k];
        if (a->enemy_id == 0x1e && (int)clock_mission_milli % 5000 > 500) input(a, 0x33);
    }
    /* the others hold back; everyone spreads round the player */
    float ang[ENC_ENGAGERS];
    for (int i = 0; i < na; i++) {
        if (free_[i]) input(free_[i], 0x33);
        Obj *e = encounter.engagers[i];
        float dy = e->pos.y - p->pos.y, dx = e->pos.x - p->pos.x;
        ang[i] = heading_x87(-dx, dy);
    }
    for (int i = 0; i + 1 < na; i++)
        for (int j = i + 1; j < na; j++) {
            D d = (D)ang[i] - ang[j];
            if (d > (D)PI_F) d -= (D)PI_F + PI_F;
            else if (d < -(D)PI_F) d += (D)PI_F + PI_F;
            Obj *a = encounter.engagers[i], *b = encounter.engagers[j];
            if (d < 0.0) {
                if (-d < (D)enc.min_spread) { input(a, 0x35); input(b, 0x34); }
                else if (-d > (D)enc.max_spread) { input(a, 0x34); input(b, 0x35); }
            } else {
                if (d < (D)enc.min_spread) { input(a, 0x34); input(b, 0x35); }
                else if (d > (D)enc.max_spread) { input(a, 0x35); input(b, 0x34); }
            }
        }
    encounter_build_camera_engagers();
}

/* ---- buildCameraEngagerList (0x576d0) --------------------------------------------------- */

static int camera_touch(const Obj *o, float now)
{
    int found = 0;
    for (int k = 0; k < enc.ncamera; k++)
        if (enc.camera[k].obj == o) { enc.camera[k].time = now; found = 1; }
    return found;
}

void encounter_build_camera_engagers(void)                                  /* 0x576d0 */
{
    float now = actor_clock;
    for (int i = 0; i < encounter.nengagers; i++) {
        Obj *e = encounter.engagers[i];
        if (camera_touch(e, now)) continue;
        if (actor_health(e) > 0 && enc.ncamera < 0x3f) {
            enc.camera[enc.ncamera].obj = e;
            enc.camera[enc.ncamera].time = now;
            enc.ncamera++;
        }
    }
    Obj *t = world.player && world.player->brain ? world.player->brain->target : NULL;
    if (t && !camera_touch(t, now) && enc.ncamera < ENC_CAMERA) {
        enc.camera[enc.ncamera].obj = t;
        enc.camera[enc.ncamera].time = now;
        enc.ncamera++;
    }
    for (int k = 0; k < enc.ncamera;) {
        if ((D)enc.camera[k].time + 10.0 < (D)now) {
            memmove(enc.camera + k, enc.camera + k + 1, (size_t)(enc.ncamera - k - 1) * sizeof *enc.camera);
            enc.ncamera--;
        } else {
            k++;
        }
    }
}

void encounter_update(float dt)                                             /* 0x5aac0 */
{
    (void)dt;
    encounter_gather_actors();
    /* the Xbox always has a player with a brain here; the port may not (yet) */
    if (!world.player || !world.player->brain || !player_state.brain) return;
    encounter_pick_targets();
    encounter_player_engage();
}
