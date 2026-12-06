/* ClTargetDetector - see target.h.
 *
 * Written from the Xbox build (0x56140-0x5a330), which the oracle runs; names and structure from
 * the PS2 symbols. Where the Xbox differs from the PS2 (it was reworked: tuning globals, helper
 * functions), the Xbox is followed - see "PS2 differences" in docs/actors.md:
 *  - NegotiateAttackPos uses the "Target Push" tweakable (4) instead of max_space_multiplier,
 *    the nearest point on the attacker->target segment, and a 3D-normalized push;
 *  - BasicPositionWeighting / the archer test multiply kind-3 targets by 1.0 when the attacker
 *    is behind them (a no-op test kept), and use the attacker's own +0x334;
 *  - DefaultEncounterFitness asks whether the TARGET's brain is lost for the 0.85 / 0.7 factors;
 *  - the PS2 ClEncounter sets ATTACKING_ME / CONTINUITY to 1.15, the Xbox 1.35 / 1.05
 *    (encounter.* here, set by the caller).
 * Quirks kept: SaveTopTarget leaves a candidate's distance / kind when the list entry is
 * empty; GrabTarget gives the player and target-locked brains attack value 0; BumbAttacker
 * keeps re-bumping the same slot while bumped attackers land in it again; a kind-0 target's
 * fitness is 1 (ignored by every caller); targeting position = position (CEngineObj).
 */
#include "target.h"
#include "pathmap.h"

#include "gamedb.h"

#include <math.h>
#include <string.h>

TargetDetector target_detector;
EncounterState encounter = {
    .attacking_me_weight = 1.25f, .continuity_weight = 1.15f, .different_area_penalty = 0.9f,
    .target_push = 4.0f, .berserk_factor = 1000.0f, .unacceptable_dist2player = 15.0f,
};
const uint8_t *(*enemy_record)(int id) = enemy_db_bytes;   /* (tests put their own in) */
int (*nav_route)(int from_room, int to_room, float a[3], float b[3], float *dist) = pathmap_route;   /* (tests clear it) */

#define PI_F 3.1415927f

static int is_actor(const Obj *o) { return o && (o->flags114 & OBJ_IS_ACTOR); }
static float attack_value(const Brain *b) { return b->body->attack_value; }
static int lost(const Brain *b) { return b->lost; }
static int locked(const Brain *b) { return b && b->keep_flag; }     /* +0x243 */
static const WeightingSet *set_of(const Brain *b) { return &b->sets[b->set_index & 1]; }

static float enemy_f(const Obj *o, int off)
{
    const uint8_t *r = enemy_record ? enemy_record(o->enemy_id) : NULL;
    float f;
    if (!r) return -1.0f;
    memcpy(&f, r + off, 4);
    return f;
}

/* the Xbox's vector normalize (D3DX style, 0xff043 2D / 0xff0c2 3D): a vector whose squared
 * length is within 1e-5 of 1 is left as it is */
static void normalize_n(float *v, int n)
{
    float l2 = v[0] * v[0] + v[1] * v[1];
    if (n == 3) l2 += v[2] * v[2];
    if (fabsf(l2 - 1.0f) < 1e-5f || l2 < 1e-10f) return;
    float inv = (float)(1.0 / (double)(float)sqrt((double)l2));
    for (int k = 0; k < n; k++) v[k] = inv * v[k];
}

/* ClTargetCheck::ValidTarget / ClSpecificTargetWeighting::GetWeightForTarget */
static int check_matches(const TargetWeighting *w, const Obj *t)
{
    if (w->kind == 2) return (w->types >> (t->type & 31)) & 1;
    if (w->kind == 1) return t == w->obj;
    return 0;
}

static float weight_for(const TargetWeighting *w, const Obj *t)
{
    return check_matches(w, t) ? w->valid : w->invalid;
}

int actor_is_ally(const Obj *a, const Obj *b)
{
    if (a->type == 3) return b->type == 3;
    return b->type == 1 || b->type == 2 || b->type == 0x17;
}

float actor_traversal_distance(const Obj *a, const Obj *t)
{
    if (a->room == t->room) {
        float dx = a->pos.x - t->pos.x, dy = a->pos.y - t->pos.y, dz = a->pos.z - t->pos.z;
        return sqrtf(dx * dx + dy * dy + dz * dz);
    }
    float p[3], q[3], d;
    if (t->room != -1 && a->room != -1 && !(a->flags49c & 0x200) && nav_route &&
        nav_route(a->room, t->room, p, q, &d)) {
        float ax = p[0] - a->pos.x, ay = p[1] - a->pos.y, az = p[2] - a->pos.z;
        float bx = t->pos.x - q[0], by = t->pos.y - q[1], bz = t->pos.z - q[2];
        return sqrtf(bx * bx + by * by + bz * bz) + (sqrtf(ax * ax + ay * ay + az * az) + d);
    }
    return 100000.0f;
}

/* ClTargetDetector::ValidTarget (Xbox 0x56210): not a target that already has its fill */
static int td_valid_target(const Obj *body, const Obj *t)
{
    if (!t) return 0;
    if (!is_actor(t)) return 1;
    const Brain *tb = t->brain;
    if (body->brain->final_target != t && (float)brain_max_attackers(tb) <= tb->attackers_close) return 0;
    return 1;
}

/* CBrainTargetingInfo::GetArbitraryWeighting (Xbox 0x54270) */
float brain_arbitrary_weighting(const Brain *b, const Obj *t, int *matched)
{
    const WeightingSet *s = set_of(b);
    int n = (int8_t)s->b0;
    if (!s->active) {                        /* GetArbitraryWeightingStandard */
        float all = 1.0f, hit = 1.0f;
        int any = 0;
        for (int k = 0; k < n; k++) {
            float w = weight_for(&s->w[k], t);
            all *= w;
            if (check_matches(&s->w[k], t)) { hit *= w; any = 1; }
        }
        *matched = any;
        return any ? hit : all;
    }
    int idx = -1, valid = 0;
    for (int k = 0; k < n; k++) {
        if (check_matches(&s->w[k], t)) { idx = valid; break; }
        if (td_valid_target(b->body, s->w[k].obj)) valid++;
    }
    *matched = 0;
    if (idx == -1) return n ? s->w[n - 1].invalid : 0.0f;
    if (idx == 0) { *matched = 1; return s->w[0].valid; }
    return s->w[0].invalid;
}

/* CBrainTargetingInfo::InPriorityList and the "wanted anyway" test (Xbox 0x57820) */
static int priority_target(const Brain *b, const Obj *t)
{
    if (t == b->attacker || t == b->final_target) return 1;
    const WeightingSet *s = set_of(b);
    if (s->active)
        for (int k = 0; k < (int8_t)s->b0; k++)
            if (check_matches(&s->w[k], t)) return 1;
    return encounter.always_find_target && !b->final_target;
}

static int weighting_matches(const Brain *b, const Obj *t) { return check_matches(&b->weighting, t); }

/* is `a` within `limit` of straight ahead of `t` (heading h)? (Xbox 0x57880) */
static int in_front_of(const Obj *a, const Obj *t, float h, float limit)
{
    float d = octant_heading(a->pos.x - t->pos.x, a->pos.y - t->pos.y) - h;
    if (PI_F < d) d -= PI_F + PI_F;
    if (d < -PI_F) d += PI_F + PI_F;
    if (d < 0.0f) d = -d;
    return d < limit;
}

static int is_last_player_attacker(const Obj *o)
{
    for (int i = 0; i < encounter.nlast_player_attackers; i++)
        if (encounter.last_player_attackers[i] == o) return 1;
    return 0;
}

static int is_engager(const Obj *o)
{
    for (int i = 0; i < encounter.nengagers; i++) if (encounter.engagers[i] == o) return 1;
    return 0;
}

/* ---- the weightings ------------------------------------------------------------------------ */

static float base_fitness(const Obj *a, const Obj *t, float dist, float f)    /* Xbox 0x57e90 */
{
    const Brain *b = a->brain;
    if (t == b->final_target) return ((encounter.continuity_weight - 1.0f) + f) * b->keep_value;
    if (b->body->reach < dist && b->final_target && t != world.player) return 0.4f * f;
    return f;
}

static float distance_fitness(float dist) { return ((200.0f - dist) / 10.0f) * 0.1f; }

static float leader_range(const Obj *a, const Obj *t, float f)               /* Xbox 0x56470 */
{
    const Brain *b = a->brain;
    if (!b || !b->leader) return f;
    const Obj *l = b->leader;
    float dx = t->pos.x - l->pos.x, dy = t->pos.y - l->pos.y, dz = t->pos.z - l->pos.z;
    float d = sqrtf(dx * dx + dy * dy + dz * dz);
    const Obj *body = b->body;
    if (d <= body->lose_dist && (d <= (body->lose_dist - body->follow_close) * 0.5f || t == b->final_target))
        return f;
    return f * 0.01f;
}

static float area_penalty(const Obj *a, const Obj *t, float dist)            /* Xbox 0x56260 */
{
    float near = a->brain->body->melee_range0;
    if (t->room == -1 && a->room != -1 && near < dist) return 0.0f;
    if (near < dist && a->room != t->room) return encounter.different_area_penalty;
    return 1.0f;
}

/* BasicTacticsWeighting (Xbox 0x562e0): t is an actor */
static float tactics_weighting(const Obj *a, const Obj *t, float dist, int attacking_me)
{
    const Brain *b = a->brain, *tb = t->brain;
    const Obj *fin = b->final_target, *fa = is_actor(fin) ? fin : NULL;
    float r = 1.0f;
    if (t == fin) {
        if (b->body->melee_range0 < dist) r = 1.0f - (tb->attackers - 1.0f) * 0.05f;
    } else {
        r = 1.0f - tb->attackers * 0.05f;
    }
    if (attacking_me) r = encounter.attacking_me_weight * r;
    if ((float)brain_max_attackers(tb) <= tb->attackers_close) r = 0.9f * r;
    r = (weighting_matches(b, t) ? b->weighting.valid : b->weighting.invalid) * r;
    if (tb->attackers == 0.0f && (!fa || 1.0f < fa->brain->attackers)) r = 1.05f * r;
    return r;
}

/* BasicPositionWeighting (Xbox 0x57c90) */
static float position_weighting(const Obj *a, const Obj *t, float dist, float kind, int attacking_me)
{
    const Brain *b = a->brain;
    const Obj *body = b->body;
    float r = 1.0f;
    if (!locked(b) && kind != 3.0f && !attacking_me && !priority_target(b, t)) {
        if (kind == 2.0f)
            r = (dist < body->melee_range0 || (dist < body->reach && t == world.player)) ? 0.99f : 0.4f;
        else if (kind == 1.0f)
            r = body->melee_range0 <= dist ? 0.35f : 0.95f;
    }
    if (dist < a->melee_range0) {
        if (kind == 3.0f) {
            r = 1.1f * r;
            if (!in_front_of(a, t, t->rot.z, PI_F * 0.5f)) r = 1.0f * r;
        }
        if (dist < body->dist_hold) r = 2.0f * r;
        r = 1.1f * r;
    }
    float dz = fabsf(a->pos.z - t->pos.z) / dist;
    if (dz <= 0.3f) return r;
    return (1.0f - dz) * r;
}

/* the common tail of the weightings: the brain's arbitrary weighting and the target's own */
static float apply_arbitrary(const Obj *a, const Obj *t, float f, int *matched)
{
    return brain_arbitrary_weighting(a->brain, t, matched) * f;
}

static float default_char_fitness(const Obj *a, const Obj *t, float dist, int kind) /* 0x57f00 */
{
    const Brain *b = a->brain;
    const Obj *ta = is_actor(t) ? t : NULL;
    float f = base_fitness(a, t, dist, distance_fitness(dist));
    if (b->leader) f = leader_range(a, t, f);
    int att = 0;
    if (ta) {
        f = area_penalty(a, ta, dist) * f;
        if (ta->brain->final_target == a && dist < (b->body->dist_hold + b->body->melee_range0) * 0.5f) att = 1;
        if (!locked(b)) f = tactics_weighting(a, ta, dist, att) * f;
    }
    float pre = position_weighting(a, t, dist, (float)kind, att) * f;
    int m;
    float fw = apply_arbitrary(a, t, pre, &m);
    if (dist < b->body->melee_range0 && (kind == 3 || weighting_matches(b, t)) && fw < pre && ta) return pre;
    if (!m) fw *= t->target_weight;
    return fw;
}

static float berserker_fitness(const Obj *a, const Obj *t, float dist, float dot, int kind) /* 0x58100 */
{
    const Brain *b = a->brain;
    const Obj *ta = is_actor(t) ? t : NULL;
    float f = base_fitness(a, t, dist, distance_fitness(dist));
    int att = 0;
    if (ta) {
        f = area_penalty(a, ta, dist) * f;
        if (ta->brain->final_target == a && dist < (b->body->dist_hold + b->body->melee_range0) * 0.5f) att = 1;
        if (!locked(b)) f = tactics_weighting(a, ta, dist, att) * f;
    }
    f = position_weighting(a, t, dist, (float)kind, att) * f;
    if (dist < b->body->dist_hold && (!ta || actor_is_ally(a, t)) && 0.9f < dot)
        f = encounter.berserk_factor * f;
    float pre = f;
    int m;
    float fw = apply_arbitrary(a, t, f, &m);
    if (dist < b->body->melee_range0 && (kind == 3 || weighting_matches(b, t))) {
        if (m) return fw;
        if (ta) return pre;
    } else if (m) {
        return fw;
    }
    if (actor_is_ally(a, t)) return 0.0f * fw;
    return fw * t->target_weight;
}

static float target_list_fitness(const Obj *a, const Obj *t, float dist, int kind) /* 0x58350 */
{
    const Brain *b = a->brain;
    const Obj *ta = is_actor(t) ? t : NULL;
    float f = base_fitness(a, t, dist, distance_fitness(dist));
    int att = 0;
    if (ta && !locked(b)) {
        float ap = area_penalty(a, ta, dist);
        if (ta->brain->final_target == a && dist < (b->body->dist_hold + b->body->melee_range0) * 0.5f) att = 1;
        f = tactics_weighting(a, ta, dist, att) * (ap * f);
    }
    float pre = position_weighting(a, t, dist, (float)kind, att) * f;
    int m;
    float fw = apply_arbitrary(a, t, pre, &m);
    if (dist < b->body->dist_hold + 3.0f && (kind == 3 || weighting_matches(b, t)) && fw < pre) fw = pre;
    if (!m) fw *= t->target_weight;
    return fw;
}

static float archer_fitness(const Obj *a, const Obj *t, float dist, int kind)    /* 0x58520 */
{
    const Brain *b = a->brain;
    const Obj *body = b->body, *fin = b->final_target;
    float dz = fabsf(a->pos.z - t->pos.z) / dist;
    int in_range = dist < body->dist_archer && dz < 0.2f;
    if (dist == 0.0f) dist = 0.01f;
    const Obj *fa = is_actor(fin) ? fin : NULL, *ta = is_actor(t) ? t : NULL;
    float r = distance_fitness(dist);
    if (kind == 3 || t == fin) r *= 1.0f;
    else if (kind == 2 || kind == 1) {
        float k = kind == 2 ? 0.99f : 0.95f;
        r *= (dist < body->reach || (dist < body->dist_player_range && t == world.player)) ? k : 0.0f;
    }
    if (in_range) {
        if (kind == 3) {
            r = 1.1f * r;
            if (!in_front_of(a, t, t->rot.z, PI_F * 0.5f)) r = 1.0f * r;
        }
        if (dist < body->melee_range0) r *= 2.0f;
        r *= 1.1f;
    }
    if (0.5f < dz) r = (1.0f - dz) * r;
    if (ta) {
        const Brain *tb = ta->brain;
        if (tb->attackers_close < 1.0f && in_range) r *= 1.5f;
        if (tb->final_target == a && in_range) r *= encounter.attacking_me_weight;
        if (ta == world.player && in_range) r *= encounter.attacking_me_weight;
        r = (weighting_matches(b, t) ? b->weighting.valid : b->weighting.invalid) * r;
        if (t == fin) {
            r = ((in_range ? encounter.continuity_weight : 1.0f) - 1.0f) + r;
            if (1.0f < tb->attackers / attack_value(b) && body->dist_archer < dist) r = 0.95f * r;
            if (tb->attackers / attack_value(b) == 1.0f) r = 1.05f * r;
        } else {
            if ((float)brain_max_attackers(tb) <= tb->attackers_close) r = 0.9f * r;
            if (tb->attackers != 0.0f && body->dist_archer < dist) r = 0.95f * r;
        }
        if (tb->attackers == 0.0f && (!fa || 1.0f < fa->brain->attackers)) r = 1.05f * r;
    }
    float pre = r;
    int m;
    float fw = apply_arbitrary(a, t, r, &m);
    if (fw < pre && (in_range || weighting_matches(b, t)) && ta) return pre;
    if (!m) fw *= t->target_weight;
    return fw;
}

static float one_v_one(const Obj *a, const Obj *t)                           /* Xbox 0x58a30 */
{
    const Brain *tb = t->brain;
    const Obj *p = world.player;
    float r = 1.0f;
    if (tb->final_target == p && !locked(a->brain) && !is_last_player_attacker(t) && is_engager(t))
        r = 0.7f;
    if (tb->dist_to_player < encounter.unacceptable_dist2player && p != t && !locked(a->brain) &&
        t->room == p->room)
        r *= 0.1f;
    return r;
}

static float encounter_fitness(const Obj *a, const Obj *t, float f, float dist)  /* 0x58af0 */
{
    const Brain *b = a->brain;
    float r = f;
    if (is_actor(t)) {
        if (t == world.player) {
            const Brain *tb = t->brain;
            if (t == b->final_target && !lost(b)) {
                if (tb->attackers <= (float)brain_max_attackers(tb)) r = 1.0f * f;
                if (tb->attackers == 1.0f) r = 4.0f * r;
                if (is_last_player_attacker(a)) r = 1.45f * r;
            }
            if (dist < b->body->melee_range0 && !lost(b) && (!set_of(b)->active || tb->attackers_close < 1.0f))
                r = 2.0f * r;
            if (dist < b->body->reach && (t == brain_wanted_target(b) || tb->attackers_close < 1.0f))
                r = 1.5f * r;
            if ((float)brain_max_attackers(tb) < tb->attackers && !locked(b)) r = 0.95f * r;
            if (tb->attackers == 0.0f && r != 0.0f) r = ((encounter.continuity_weight - 1.0f) + r) * 4.0f;
            if (tb->attackers < (float)brain_max_attackers(tb) && !lost(b) && dist < b->body->reach)
                r = 1.05f * r;
        }
        if (t->brain) {
            if (lost(t->brain)) {
                r = 0.85f * r;
                if (!b->leader) r = 0.7f * r;
            }
            if (encounter.enforce_player_bubble) r = one_v_one(a, t) * r;
        }
    }
    if (locked(b)) return 3.5f * r;
    return r;
}

static float player_fitness(const Obj *t, float dist, float dot, const float d[4], const float stick[4]) /* 0x566c0 */
{
    const Obj *pb = player_state.brain->body;
    float range = pb->player_melee_range;
    if (!(dist <= range) || !((t->flags114 & OBJ_IS_ACTOR) || (t->flags114 & OBJ_IS_PROP) || (t->flags114 & OBJ_IS_SIEGE_LADDER)))
        return -1.0f;
    float v2[2] = { d[0], d[1] };
    if (0.0f < sqrtf(v2[0] * v2[0] + v2[1] * v2[1])) normalize_n(v2, 2);
    float vx = v2[0], vy = v2[1];
    float s = dot;
    if (0.25f < player_state.stick_magnitude) s = stick[0] * vx + stick[1] * vy + stick[2] * 0.0f;
    if (t == player_state.brain->final_target && cosf(PI_F * (1.0f / 7.0f)) < s) return 100.0f;
    float r = ((range - dist) / range + 0.1f) * s;
    return 0.0f <= r ? r : -1.0f;
}

static float player_bow_fitness(const Obj *t, float dist, float dot, const float d[4], const float fwd[4],
                                const float stick[4])                      /* Xbox 0x56890 */
{
    const Obj *pb = player_state.brain->body;
    float range = pb->player_bow_range;
    if (!(dist <= range) || !((t->flags114 & OBJ_IS_ACTOR) || (t->flags114 & OBJ_IS_PROP))) return -1.0f;
    float vx = d[0], vy = d[1], vz = 0.0f;
    float lxy = sqrtf(vx * vx + vy * vy);
    float elev = acosf(lxy / sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    float horiz = acosf(vx * fwd[0] + vy * fwd[1] + vz * fwd[2]);
    if (d[2] < 0.0f) elev = -elev;
    if (0.0f < lxy) { float inv = 1.0f / lxy; vx *= inv; vy *= inv; vz = inv * 0.0f; }
    float rec = enemy_f(t, 0x13c);
    if (0.5f < player_state.stick_magnitude) {
        float s = stick[0] * vx + stick[1] * vy + stick[2] * vz;
        if (is_actor(t) && (t->flags49c & ACTOR_ON_GROUND)) s *= 0.25f;
        return enemy_record && enemy_record(t->enemy_id) ? s * rec : s;
    }
    if (t == player_state.brain->final_target) return 100.0f;
    float r = (range - dist) / range;
    r = r * r;
    if (is_actor(t)) {
        if (t->flags49c & ACTOR_ON_GROUND) r *= 0.25f;
        if (enemy_record && enemy_record(t->enemy_id)) r *= rec;
    }
    float out = (r + 0.1f) * dot;
    if (elev <= PI_F * (1.0f / 3.0f) && PI_F * (-1.0f / 3.0f) <= elev) {
        if (PI_F * 0.25f < elev || elev < PI_F * -0.25f) out *= 0.1f;
        else if (PI_F * (1.0f / 6.0f) < elev || elev < PI_F * (-1.0f / 6.0f)) out *= 0.75f;
        if (fabsf(horiz) < PI_F * 0.125f) return out;
    }
    return -1.0f;
}

/* the attacker keeps its present target whatever happens (Xbox 0x56140) */
static int keeps_target(const Obj *a)
{
    const Brain *b = a->brain;
    const Obj *fin = b->final_target;
    int forced = ((a->flags49c & 0x400) || a->ctrl_hold) && fin && (fin->flags101 & 0x10) &&
                 (fin->flags101 & 0x40);
    if (a == world.player) return 0;
    return forced || (b->flags >> 18 & 1) || (b->flags >> 17 & 1) || 0.0f < b->keep_time;
}

static int target_kind(const Obj *a, const Obj *t, float dist, float dot)  /* Xbox 0x58dd0 */
{
    const Obj *body = a->brain->body;
    if (!(t->flags100 & 2) && body->kind2_dot < dot) return body->kind3_dot < dot ? 3 : 2;
    if (dist < body->dist_engage || lost(a->brain) || priority_target(a->brain, t)) return 1;
    return 0;
}

static float find_target_fitness(TargetDetector *d, const Obj *a, const Obj *t, float *dist,
                                 int *kind, const float fwd[4], const float stick[4])  /* 0x599c0 */
{
    if (!((t->targeted_by >> (a->type & 31)) & 1) || (t->flags100 & 2) || t == a ||
        ((a->flags49c & 0x200) && a->room != t->room)) {
        *kind = 0;
        return -1.0f;
    }
    float v[4] = { t->pos.x - d->pos[0], t->pos.y - d->pos[1], t->pos.z - d->pos[2], 1.0f - d->pos[3] };
    *dist = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    float inv = 1.0f / *dist;
    for (int k = 0; k < 4; k++) v[k] *= inv;
    float dot = fwd[0] * v[0] + fwd[1] * v[1];
    const Brain *b = a->brain;
    if (!(b->flags >> 20 & 1) && t->room != a->room && b->body->melee_range0 < *dist && fabsf(v[2]) < 1.0f &&
        t->type != 0x18)
        *dist = actor_traversal_distance(a, t);
    uint32_t fl = (uint32_t)d->flags;
    if (fl & 0x800) { *kind = 1; return t == world.player ? 1.0f : 0.0f; }
    if (fl & 0x1000) {
        ((Obj *)a)->flags101 |= 0x80;
        *kind = 1;
        return ((t == world.player && !encounter.troll_boss_column) ||
                (t->type == 7 && t == encounter.troll_boss_column)) ? 1.0f : 0.0f;
    }
    if (fl & 0x2000) {
        *kind = 1;
        return ((t == world.player && !encounter.lurtz_statue) ||
                (t->type == 7 && t == encounter.lurtz_statue)) ? 1.0f : 0.0f;
    }
    *kind = target_kind(a, t, *dist, dot);
    if (keeps_target(a)) return t == b->final_target ? 1000.0f : 0.0f;
    float f = 1.0f;
    if (!*kind) return f;
    if (fl & 1) f = default_char_fitness(a, t, *dist, *kind);
    if (fl & 0x200) f = distance_fitness(*dist);
    if (fl & 0x10) f = archer_fitness(a, t, *dist, *kind);
    if (fl & 0x100) f = berserker_fitness(a, t, *dist, dot, *kind);
    if (fl & 0x20) f = target_list_fitness(a, t, *dist, *kind);
    if (fl & 0x40) f = leader_range(a, t, f);
    if (fl & 2) f = encounter_fitness(a, t, f, *dist);
    if (fl & 4) f = player_fitness(t, *dist, dot, v, stick);
    if (fl & 0x80) f = player_bow_fitness(t, *dist, dot, v, fwd, stick);
    if (fl & 0x400) f = 1.0f / *dist;
    return f;
}

/* ---- the attacker's sorted list ---------------------------------------------------------------- */

static void list_init(TargetList *l)                                       /* Xbox 0x579a0 */
{
    for (int i = 0; i < TD_NODES; i++) {
        l->n[i] = (TargetNode){ 0.0f, -1, -1.0f, 0, 0.0f, (int8_t)(i + 1), (int8_t)(i - 1), (int8_t)i };
    }
    l->head = 0;
    l->tail = TD_NODES - 1;
    l->n[0].prev = -1;
    l->n[TD_NODES - 1].next = -1;
    l->cursor = l->head;
    l->min = l->n[l->tail].fitness;
}

static void list_insert(TargetList *l, const TargetNode *e)                /* Xbox 0x59910 */
{
    if (e->fitness <= l->min) return;
    int at = l->head;
    while (at >= 0 && !(l->n[at].fitness <= e->fitness)) at = l->n[at].next;
    if (at >= 0) {
        TargetNode *p = &l->n[at];
        if (l->tail == at) {
            int8_t nx = p->next, pv = p->prev, sf = p->self;
            *p = *e;
            p->next = nx; p->prev = pv; p->self = sf;
        } else {                             /* the tail node moves in before `at` */
            TargetNode *t = &l->n[l->tail];
            l->tail = t->prev;
            l->n[l->tail].next = -1;
            t->next = p->self;
            t->prev = p->prev;
            if (p->prev != -1) l->n[p->prev].next = t->self;
            p->prev = t->self;
            int8_t nx = t->next, pv = t->prev, sf = t->self;
            *t = *e;
            t->next = nx; t->prev = pv; t->self = sf;
            if (at == l->head) l->head = sf;
        }
    }
    l->min = l->n[l->tail].fitness;
}

/* ---- the pass ------------------------------------------------------------------------------ */

void td_init_for_pass(TargetDetector *d, Obj **attackers, int na, Obj **targets, int nt)  /* 0x57a70 */
{
    d->ntargets = nt;
    d->nattackers = 0;
    for (int i = 0; i < na; i++) {
        Obj *a = attackers[i];
        Brain *b = a->brain;
        if (b->body->no_targeting || (a->flags49c & 0x40000)) continue;
        b->final_target = b->target;
        b->target = NULL;
        for (int k = 0; k < 4; k++) b->last_target_pos[k] = b->target_pos[k] * 0.2f + b->last_target_pos[k] * 0.8f;
        b->target_pos[0] = b->target_pos[1] = b->target_pos[2] = 0.0f;
        b->target_pos[3] = 1.0f;
        if ((b->flags >> 18 & 1) || (b->flags >> 17 & 1)) {
            brain_set_target(b, NULL, 0.0f, 0, 0.0f);
        } else {
            d->attackers[d->nattackers] = a;
            d->assigned[d->nattackers] = 0;
            d->bumps[d->nattackers] = 0;
            d->nattackers++;
        }
    }
    for (int i = 0; i < nt; i++) d->targets[i] = targets[i];
    for (int t = 0; t < TD_TARGETS; t++)
        for (int k = 0; k < TD_SLOTS; k++) {
            d->slots[t][k].fitness = -1.0f;
            d->slots[t][k].attacker = -1;
            d->slots[t][k].attack_value = 0.0f;
        }
}

static void heading_dir(float h, float out[4]) { out[0] = -sinf(h); out[1] = cosf(h); out[2] = 0.0f; out[3] = 1.0f; }

static void stick_dir(float out[4])
{
    float c = (player_state.use_last_camera_heading ? player_state.last_camera_heading
                                                    : player_state.camera_heading) + player_state.stick_angle;
    const float two_pi = PI_F + PI_F;
    if (0.0f <= c) {
        if (two_pi <= c && (c -= two_pi, two_pi <= c)) c -= two_pi;
    } else {
        c += two_pi;
        if (c < 0.0f) c += two_pi;
    }
    heading_dir(c, out);
}

static void attacker_setup(TargetDetector *d, const Obj *a, float fwd[4], float stick[4])
{
    d->flags = set_of(a->brain)->q8;
    d->pos[0] = a->pos.x; d->pos[1] = a->pos.y; d->pos[2] = a->pos.z; d->pos[3] = 1.0f;
    heading_dir(a->rot.z, fwd);
    stick_dir(stick);
}

void td_create_target_list(TargetDetector *d, int i)                      /* Xbox 0x59ee0 */
{
    TargetList *l = &d->lists[i];
    list_init(l);
    Obj *a = d->attackers[i];
    if (a->flags49c & 0x40000) return;
    float fwd[4], stick[4];
    attacker_setup(d, a, fwd, stick);
    if (a == world.player) {
        player_state.min_enemy_dist = 10000.0f;
        player_state.closest_enemy = NULL;
    }
    /* `dist` is not reset per target: a target rejected straight away leaves the previous
     * one's distance for the closest-enemy test (the original reuses its index parameter for
     * it, so it starts as attacker index i's bit pattern) */
    float dist;
    memcpy(&dist, &i, sizeof dist);
    for (int k = 0; k < d->ntargets; k++) {
        Obj *t = d->targets[k];
        int kind;
        float f = find_target_fitness(d, a, t, &dist, &kind, fwd, stick);
        if (kind) {
            TargetNode e = { f, k, dist, kind, 0.0f, 0, 0, 0 };
            list_insert(l, &e);
        }
        if (is_actor(t) && a == world.player && dist < player_state.min_enemy_dist) {
            player_state.min_enemy_dist = dist;
            player_state.closest_enemy = t;
        }
    }
}

static int grab_target(TargetDetector *d, int i);

static void bump_attacker(TargetDetector *d, int t, int k, int cap, float sum)   /* 0x56c10 */
{
    TargetSlot *s = d->slots[t];
    int last = s[TD_SLOTS - 1].attacker;
    for (int j = TD_SLOTS - 1; j > k; j--) s[j] = s[j - 1];
    for (int j = k; j < TD_SLOTS; j++) {
        if ((float)cap <= sum) {
            while (s[j].attacker >= 0) {
                d->bumps[s[j].attacker]++;
                grab_target(d, s[j].attacker);
                s[j] = (TargetSlot){ 0.0f, -1, 0.0f, 0, 0.0f };
            }
            break;
        }
        sum += s[j].attack_value;
    }
    if (last >= 0) {
        d->bumps[last]++;
        grab_target(d, last);
    }
}

static int add_target(TargetDetector *d, int t, int attacker, float f, float dist, int kind,
                      float av)                                            /* Xbox 0x56d30 */
{
    Obj *to = d->targets[t];
    int cap = is_actor(to) ? brain_max_attackers(to->brain) : 8;
    if (f <= 0.0f) return 0;
    float sum = 0.0f;
    for (int k = 0; k < TD_SLOTS && sum < (float)cap; k++) {
        if (d->slots[t][k].fitness < f) {
            bump_attacker(d, t, k, cap, sum);
            d->slots[t][k] = (TargetSlot){ f, attacker, dist, kind, av };
            return 1;
        }
        sum += d->slots[t][k].attack_value;
    }
    return 0;
}

static int grab_target(TargetDetector *d, int i)                          /* Xbox 0x58e70 */
{
    TargetList *l = &d->lists[i];
    while (d->bumps[i] < 5) {
        if (l->cursor < 0) return 0;
        const TargetNode *n = &l->n[l->cursor];
        float av = attack_value(d->attackers[i]->brain);
        Obj *a = d->attackers[i];
        if (a == world.player || locked(a->brain)) av = 0.0f;
        if (n->target == -1 || n->fitness < 0.0f) return 0;
        if (add_target(d, n->target, i, n->fitness, n->dist, n->kind, av)) return 1;
        l->cursor = l->n[l->cursor].next;
    }
    return 0;
}

/* nearest point to p on the line a -> b (x / y), as a fraction (Xbox 0x56ef0). The direction
 * of the push below is the difference of two nearly equal points when the other attacker
 * stands close to that line, so this follows the original's roundings: products and sums in
 * single precision where it stores them, the fraction and the x product in x87 precision
 * (double here). */
static double nearest_on_line(const float p[4], const float a[4], const float b[4], float q[4])
{
    float e[4], d[2];
    for (int k = 0; k < 4; k++) e[k] = b[k] - a[k];
    d[0] = p[0] - a[0]; d[1] = p[1] - a[1];
    float l2 = e[0] * e[0] + e[1] * e[1];
    double t = 0.0;
    if (l2 != 0.0f) t = (double)(d[0] * e[0] + d[1] * e[1]) / (double)l2;
    q[0] = (float)((double)e[0] * t + (double)a[0]);
    for (int k = 1; k < 4; k++) q[k] = (float)((double)e[k] * t) + a[k];
    return t;
}

void td_negotiate_attack_pos(const Obj *a, const Obj *o, const Obj *t)          /* 0x57050 */
{
    float pa[4] = { a->pos.x, a->pos.y, a->pos.z, 1.0f }, po[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    float pt[4] = { t->pos.x, t->pos.y, t->pos.z, 1.0f }, q[4];
    if (!(nearest_on_line(po, pa, pt, q) < 1.0)) return;
    float v[4], e[3];
    for (int k = 0; k < 4; k++) v[k] = q[k] - po[k];
    for (int k = 0; k < 3; k++) e[k] = pa[k] - pt[k];
    double le = sqrt((double)e[0] * e[0] + (double)e[1] * e[1] + (double)e[2] * e[2]);
    float r = a->pivot_height + o->pivot_height, push = encounter.target_push * r;
    if (le <= 45.0 && (push = (float)(le * push * (double)(1.0f / 45.0f)), push < r)) push = r;
    double lv = sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]);
    if (!(lv < push)) return;
    normalize_n(v, 3);
    Brain *ba = a->brain, *bo = o->brain;
    for (int k = 0; k < 4; k++) {
        float s = (float)((double)v[k] * push * 1.2000000476837158);
        ba->target_pos[k] = s + ba->target_pos[k];
        bo->target_pos[k] = bo->target_pos[k] - s;
    }
}

static void assign_targets(TargetDetector *d, int j, int reset)            /* Xbox 0x57350 */
{
    Obj *t = d->targets[j], *ta = NULL;
    if (is_actor(t)) {
        Brain *tb = t->brain;
        tb->centroid[0] = tb->centroid[1] = tb->centroid[2] = 0.0f;
        tb->centroid[3] = 1.0f;
        ta = t;
        if (reset) { tb->attackers = 0.0f; tb->attackers_close = 0.0f; }
    }
    int n = 0;
    TargetSlot *s = d->slots[j];
    for (int k = 0; k < TD_SLOTS && s[k].attacker != -1 && n <= 7; k++) {
        Obj *a = d->attackers[s[k].attacker];
        brain_set_target_possible(a->brain, t, s[k].dist, s[k].kind, s[k].fitness);
        if (ta && ta->brain) {
            float close = a->brain->body->melee_range0 < s[k].dist ? s[k].dist : 0.0f;
            float av = attack_value(a->brain);
            Brain *tb = ta->brain;
            tb->attackers = av + tb->attackers;
            if (close == 0.0f) tb->attackers_close = av + tb->attackers_close;
            tb->centroid[0] += a->pos.x; tb->centroid[1] += a->pos.y; tb->centroid[2] += a->pos.z;
            tb->centroid[3] += 1.0f;
        }
        d->assigned[s[k].attacker] = 1;
        n++;
        for (int m = n; m < TD_SLOTS && s[m].attacker != -1; m++)
            td_negotiate_attack_pos(a, d->attackers[s[m].attacker], t);
    }
    if (ta && ta->brain) {
        Brain *tb = ta->brain;
        if (n) {
            float inv = 1.0f / (float)n;
            for (int k = 0; k < 4; k++) tb->centroid[k] = inv * tb->centroid[k];
        } else {
            tb->centroid[0] = ta->pos.x; tb->centroid[1] = ta->pos.y; tb->centroid[2] = ta->pos.z;
            tb->centroid[3] = 1.0f;
        }
    }
}

static void save_top_target(TargetDetector *d, int i)                      /* Xbox 0x58f80 */
{
    TargetList *l = &d->lists[i];
    Brain *b = d->attackers[i]->brain;
    l->cursor = l->head;
    for (int c = 0; c < 4; c++) {
        const TargetNode *n = &l->n[l->cursor];
        if (n->target == -1) {
            b->cand[c] = NULL;
        } else {
            b->cand[c] = d->targets[n->target];
            b->cand_dist[c] = n->dist;
            b->cand_kind[c] = n->kind;
        }
        l->cursor = n->next;
    }
}

static void check_annoying_allies(TargetDetector *d, Obj *a)              /* Xbox 0x5a150 */
{
    float fwd[4], stick[4];
    attacker_setup(d, a, fwd, stick);
    if (a == world.player) player_state.min_enemy_dist = 10000.0f;
    for (int k = 0; k < d->nattackers; k++) {
        Obj *o = d->attackers[k];
        float dist;
        int kind;
        float f = find_target_fitness(d, a, o, &dist, &kind, fwd, stick);
        if (kind && a->brain->b0 < f) brain_set_target_possible(a->brain, o, dist, kind, f);
    }
}

static void top_target(TargetDetector *d, int i)                          /* Xbox 0x56e40 */
{
    Obj *a = d->attackers[i];
    if (a == world.player) brain_force_target(a->brain, NULL);
    TargetList *l = &d->lists[i];
    l->cursor = l->head;
    const TargetNode *n = &l->n[l->head];
    if (n->target == -1 || n->fitness <= 0.0f) {
        brain_set_target_possible(a->brain, NULL, 0.0f, 0, 0.0f);
    } else if (a != world.player) {
        Obj *t = d->targets[n->target];
        brain_set_target_possible(a->brain, t, n->dist, n->kind, n->fitness);
        a->brain->targets_player = t == world.player;
    }
}

void td_pick_targets(TargetDetector *d, int reset)                         /* Xbox 0x5a330 */
{
    for (int t = 0; t < TD_TARGETS; t++)
        for (int k = 0; k < TD_SLOTS; k++) {
            d->slots[t][k].fitness = -1.0f;
            d->slots[t][k].attacker = -1;
            d->slots[t][k].attack_value = 0.0f;
        }
    for (int i = 0; i < d->nattackers; i++)
        if (!(d->attackers[i]->flags49c & 0x40000)) {
            d->lists[i].cursor = d->lists[i].head;
            grab_target(d, i);
        }
    for (int j = 0; j < d->ntargets; j++) assign_targets(d, j, reset);
    for (int i = 0; i < d->nattackers; i++) {
        Obj *a = d->attackers[i];
        if (a->flags49c & 0x40000) continue;
        if (!d->assigned[i]) top_target(d, i);
        save_top_target(d, i);
        if (enemy_record) {
            const uint8_t *r = enemy_record(a->enemy_id);
            if (r && r[0x11f]) check_annoying_allies(d, a);
        }
        brain_finalize_target(a->brain);
        a->brain->targets_player = a->brain->target == world.player;
    }
}
