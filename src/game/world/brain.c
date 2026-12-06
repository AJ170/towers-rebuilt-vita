/* CBrain - see brain.h.
 *
 * Quirks kept: Update's distance to the player is taken even for brains far away (the
 * original reads the player actor unconditionally - the port skips it when there is none);
 * the keep-target timer is set to -1 and THEN still counts down by dt; the delayed input
 * repeats every frame after it fired while delay_repeat is set (cleared each Update), and
 * the delayed target is added at 1.5 x its distance; AddTarget ignores a target already
 * listed and drops the farthest of four.
 */
#include "brain.h"

#include <math.h>
#include <string.h>

#include "service.h"
#include "../anim/animstate.h"
#include "inputs.h"

float player_acceptable_dist;
float brain_default_keep_target = 1.0f;

enum { ANIMIN_STOP = 9 };   /* CAnimStateController input sent by Pause / Stop */

int actor_ctrl_paused(const Obj *a) { return a && brain_paused(a->brain); }

int actor_onscreen(const Brain *brain)
{
    return brain && brain->body && (brain->body->flags49c >> 8 & 1);
}

static float dist3(const Obj *a, const Obj *b)
{
    float dx = a->pos.x - b->pos.x, dy = a->pos.y - b->pos.y, dz = a->pos.z - b->pos.z;
    return sqrtf(dz * dz + dx * dx + dy * dy);
}

void anim_input(Obj *body, int input)
{
    /* CAnimStateController::Input on CActor +0x3d8: locked-out inputs are ignored. A body
     * without its state controller (the older tests' bodies) keeps them in anim_inputs. */
    if (body && body->anim_state) { anim_state_input(body->anim_state, input); return; }
    uint64_t bit = (uint64_t)1 << input;
    if (body && !(body->anim_locked & bit)) body->anim_inputs |= bit;
}

/* ---- ClSpecificTargetWeighting ---------------------------------------------------------- */

void weighting_clear(TargetWeighting *w)
{
    w->kind = 0;
    w->valid = 1.0f;
    w->invalid = 1.0f;
}

float weighting_for(const TargetWeighting *w, const Obj *t)
{
    int match = 0;
    if (w->kind == 2) match = (w->types >> (t->type & 31) & 1) != 0;
    else if (w->kind == 1) match = t == w->obj;
    return match ? w->valid : w->invalid;
}

/* ---- construction ----------------------------------------------------------------------- */

void brain_init(Brain *b)
{
    memset(b, 0, sizeof *b);
    brain_ctrl_init(&b->ctrl);
    weighting_clear(&b->weighting);
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++) weighting_clear(&b->sets[s].w[k]);
    for (int k = 0; k < 4; k++) b->cand_dist[k] = 10000.0f;
    b->target_value = 10000.0f;
    b->ctrl.brain = b;                  /* CBrainStateController::SetBrain */
    b->delay_time = -1.0f;
    b->f11c = 15.0f;
    b->target_changes = 1000;
    b->keep_time = -1.0f;
    b->keep_value = brain_default_keep_target;
    b->target_pos[3] = 1.0f;
}

/* ---- targets ---------------------------------------------------------------------------- */

void brain_add_target(Brain *b, Obj *t, float dist, int kind)
{
    int i = 0;
    for (;; i++) {
        if (i > 3 || b->cand[i] == t) return;
        if (dist < b->cand_dist[i]) break;
    }
    for (int k = 3; k > i; k--) {
        b->cand[k] = b->cand[k - 1];
        b->cand_dist[k] = b->cand_dist[k - 1];
        b->cand_kind[k] = b->cand_kind[k - 1];
    }
    b->cand[i] = t;
    b->cand_dist[i] = dist;
    b->cand_kind[i] = kind;
}

void brain_set_target_possible(Brain *b, Obj *t, float value, int ac, float b0)
{
    b->target = t;
    b->attacker = NULL;
    b->target_value = value;
    b->ac = ac;
    b->b0 = b0;
}

void brain_finalize_target(Brain *b)
{
    if (b->final_target != b->target) {
        if (b->force_new) b->keep_time = 5.0f;
        if (b->keep_flag) b->keep_time = 5.0f;
        b->keep_flag = 0;
        b->force_new = 0;
        b->target_changes = 0;
        brain_ctrl_input(&b->ctrl, INP_TARGET_CHANGE);
        if (!b->target) brain_ctrl_input(&b->ctrl, INP_UNALERT);
        memcpy(b->last_target_pos, b->target_pos, sizeof b->target_pos);
        b->b247 = 0;
    }
    b->target_changes++;
}

void brain_set_target(Brain *b, Obj *t, float value, int ac, float b0)
{
    brain_set_target_possible(b, t, value, ac, b0);
    brain_finalize_target(b);
}

void brain_force_target(Brain *b, Obj *t) { b->target = b->final_target = t; }

void brain_force_new_target(Brain *b)
{
    b->force_new = 1;
    b->keep_time = -1.0f;
}

void brain_removed_from_active_area(Brain *b) { b->target = b->final_target = NULL; }

Obj *brain_wanted_target(const Brain *b)
{
    const WeightingSet *s = &b->sets[b->set_index & 1];
    return s->active ? s->w[0].obj : b->final_target;
}

int brain_max_attackers(const Brain *b)
{
    int n = b->body->max_attackers;
    if (b->attackers < (float)n) n = (int)b->attackers + 1;
    return n;
}

/* ---- pause / stop ------------------------------------------------------------------------ */

void brain_unpause(Brain *b) { b->flags &= ~0x8000u; }

void brain_pause(Brain *b)
{
    b->flags |= 0x8000u;
    anim_input(b->body, ANIMIN_STOP);
}

void brain_stop(Brain *b)
{
    anim_input(b->body, ANIMIN_STOP);
    Request *r = b->goto_req;
    if (!r || REQ_DEAD(r) || REQ_TYPE(r) != SVC_BRAIN_GOTO) return;
    if (r->u.brain_goto.brain == b && r->master == b->body) r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
    Request *a = b->aux_req;
    if (a && a->master == b->body) {
        a->b0 = (uint8_t)((a->b0 & 0xBF) | 0x40);
        b->aux_req = NULL;
    }
    b->goto_req = NULL;
}

/* ---- the frame ---------------------------------------------------------------------------- */

void brain_update(Brain *b, float dt)
{
    Request *g = b->goto_req;
    if (g && (g->u.brain_goto.brain != b || g->master != b->body)) b->goto_req = NULL;
    if (brain_paused(b)) return;
    Obj *body = b->body, *t = b->target, *player = world.player;
    if (t && (t->flags114 & OBJ_IS_ACTOR)) {   /* the target is an actor */
        if (t->flags49c & ACTOR_BLOCKING) brain_ctrl_input(&b->ctrl, INP_TARGET_BLOCKING);
        if (t->flags49c & ACTOR_ON_GROUND) brain_ctrl_input(&b->ctrl, INP_TARGET_ONGROUND);
    }
    if (body->flags49c & ACTOR_BLOCKING) brain_ctrl_input(&b->ctrl, INP_BLOCKING);
    if (player) {
        b->dist_to_player = dist3(player, body);
        if (t != player && b->leader != player && b->dist_to_player < player_acceptable_dist &&
            !(player->flags100 & 2) && !(t && (t->flags114 & OBJ_IS_PROP)))
            brain_ctrl_input(&b->ctrl, INP_PLAYER_TOO_CLOSE);
    }
    brain_ctrl_update(&b->ctrl, dt);
    b->lost = b->leader ? body->lose_dist < dist3(body, b->leader) : 0;
    if (0.0f <= b->delay_time) {
        b->delay_time -= dt;
        if (b->delay_time < 0.0f) {
            brain_ctrl_input(&b->ctrl, b->delay_input);
            b->delay_fired = 1;
            if (b->delay_target)
                brain_add_target(b, b->delay_target, dist3(b->delay_target, body) * 1.5f, 1);
        }
    } else if (b->delay_fired) {
        if (!b->delay_repeat) {
            b->delay_input = 0;
            b->delay_target = NULL;
            b->delay_fired = 0;
        } else {
            brain_ctrl_input(&b->ctrl, b->delay_input);
        }
    }
    b->keep_value = b->keep_flag ? 0.0f : b->force_new ? 0.01f : brain_default_keep_target;
    if (0.0f < b->keep_time) {
        Obj *f = b->final_target;
        if (!f || !(f->flags101 & 0x10) || !(f->flags101 & 0x40) || b->target_value < body->melee_range0)
            b->keep_time = -1.0f;
        b->keep_time -= dt;
    }
    b->delay_repeat = 0;
    if (0.0f < b->weighting_time) b->weighting_time -= dt;
    if (b->weighting_time < 0.0f) weighting_clear(&b->weighting);
    if (0.0f < b->alert_time) {
        b->alert_time -= dt;
        brain_ctrl_input(&b->ctrl, INP_ATTACK_REFRAIN);
    }
}

/* ---- messages ----------------------------------------------------------------------------
 * CBrain::HandleMessage 0x1299a0, SwungAt 0x12c890, HowManyCurrentlyFollowingLeader 0x12d040.
 * Brain flags (+0x00): bit 17 "deaf" (only message 0x25 gets through), bit 18 ignores being
 * swung at, bit 21 makes 0x20 / 0x22 forget the leader. Quirks kept: the follower count
 * uses the body's TYPE NUMBER as a mask of type lists (type 0x17 answers 2 without counting);
 * the side test of 0x20 / 0x22 / 0x23 only fires within 15 degrees of the leader's heading.
 * Message 0x25 also files a BrainFollowService request (service 6, service.c).
 */

enum { BRAIN_DEAF = 1u << 17, BRAIN_NO_SWING = 1u << 18, BRAIN_FORGET_LEADER = 1u << 21 };

static float wrap_pi(float a)
{
    if (3.1415927f < a) a -= 6.2831855f;
    if (a < -3.1415927f) a += 6.2831855f;
    return a;
}

/* the brain's body relative to its moving leader: returns 0 = not moving, 1 = outside 15
 * degrees of the leader's heading, 2 = within it and on the near side (input 0x19), 3 = on
 * the far side (input 0x1a) */
static int leader_side(const Brain *b)
{
    const Obj *l = b->leader, *body = b->body;
    float mx = l->pos.x - l->prev_pos.x, my = l->pos.y - l->prev_pos.y;
    if (mx == 0.0f && my == 0.0f) return 0;
    float h_move = octant_heading(mx, my);
    float h_to = octant_heading(body->pos.x - l->pos.x, body->pos.y - l->pos.y);
    if (!(fabsf(wrap_pi(h_to - h_move)) < 0.2617994f)) return 1;
    return 1.5707964f <= fabsf(wrap_pi(h_to - (h_move + 1.5707964f))) ? 3 : 2;
}

static void side_input(Brain *b, int side)
{
    if (side == 3) brain_ctrl_input(&b->ctrl, INP_LEADER_TOO_CLOSE_RIGHT);
    else if (side == 2) brain_ctrl_input(&b->ctrl, INP_LEADER_TOO_CLOSE_LEFT);
}

/* schedule `input` after the body's reaction delay - unless `keep` is already pending (0x1d
 * does not replace a pending 10 from SwungAt, 0x1b does not restart a pending 0x14) */
static void delay_input(Brain *b, int input, int keep, Obj *target)
{
    if (b->delay_input != keep) {
        b->delay_time = b->body->react_delay;
        b->delay_input = input;
        b->delay_target = target;
        b->delay_fired = 0;
    }
    b->delay_repeat = 1;
}

int brain_count_following(const Brain *b, const Obj *leader)
{
    uint32_t mask = (uint32_t)b->body->type;
    if (mask == 0x17) return 2;
    int n = 0;
    for (int t = 0; t < 32 && t < OBJT_COUNT; t++) {
        if (!(mask >> t & 1)) continue;
        for (const Obj *o = world.lists[t]; o; o = o->next)
            if (o->brain && o->brain->leader == leader) n++;
    }
    return n;
}

void brain_swung_at(Brain *b, Obj *attacker)
{
    if (b->flags & (BRAIN_NO_SWING | BRAIN_DEAF)) return;
    Obj *body = b->body;
    if (dist3(attacker, body) < body->reach && (attacker->flags114 & OBJ_IS_ACTOR)) {
        b->weighting_time = body->react_delay + 1.0f;
        b->weighting.kind = 1;                      /* ClTargetCheck::InitTargetActor */
        b->weighting.obj = attacker;
        b->weighting.valid = attacker == world.player ? 5.5f : 1.05f;
        b->weighting.invalid = 1.0f;
    }
    b->attacker = attacker;
    if (b->delay_input != 10) {
        b->delay_time = body->react_delay;
        b->delay_input = 10;
        b->delay_target = NULL;
        b->delay_fired = 0;
    }
    b->delay_repeat = 1;
}

void brain_handle_message(Brain *b, int type, Msg *m)
{
    if (type == MSG_FOLLOW_LEADER) {
        Obj *leader = m->sender;
        b->leader = leader;
        brain_follow_create(b, 0);   /* BrainFollowService, die condition 0 */
        if ((b->leader->flags114 & OBJ_IS_ACTOR) && leader) b->followers = brain_count_following(b, leader);
    }
    if (b->flags & BRAIN_DEAF) return;
    switch (type) {
    case 0x26: {
        b->b247++;
        Request *a = b->aux_req;
        if ((int8_t)b->b247 < 0x15 || !a || a->u.pathfind.goal != b->final_target) {
            brain_ctrl_input(&b->ctrl, INP_RECOVERED);
        } else {
            b->keep_flag = 1;
            b->force_new = 1;
            b->keep_time = -1.0f;
        }
        break;
    }
    case MSG_ANIM_TRIGGER: brain_ctrl_input(&b->ctrl, INP_BRAIN_LOOPED); break;
    case 0x24: brain_ctrl_input(&b->ctrl, INP_LEADER_TOO_FAR_COMBAT); break;
    case MSG_FOLLOW_FAR: {
        int side = leader_side(b);
        if (side <= 1) brain_ctrl_input(&b->ctrl, INP_LEADER_TOO_FAR_NONCOMBAT);
        else side_input(b, side);
        break;
    }
    case MSG_FOLLOW_NEAR:
    case MSG_FOLLOW_CLOSE:
        if (b->flags & BRAIN_FORGET_LEADER) b->leader = NULL;
        brain_ctrl_input(&b->ctrl, INP_LEADER_GOOD_DISTANCE);
        if (b->leader && (b->leader->flags114 & OBJ_IS_ACTOR)) {
            if (type == MSG_FOLLOW_CLOSE) brain_ctrl_input(&b->ctrl, INP_LEADER_WAY_TOO_CLOSE);
            side_input(b, leader_side(b));
        }
        break;
    case 0x1d: delay_input(b, 9, 10, m->sender); break;
    case MSG_SWUNG_AT: brain_swung_at(b, m->sender); break;
    case 0x1b:
        if (b->target) delay_input(b, 0x14, 0x14, NULL);
        break;
    case 0x1a:
        b->attacker = NULL;
        b->target_value = 100.0f;
        b->ac = 1;
        b->b0 = 10.0f;
        brain_finalize_target(b);
        break;
    }
}

/* ---- BrainsCommunicate ------------------------------------------------------------------
 * Every active (+0x101 bits 4 and 6), living, not excluded (+0x464) actor of types 1-3
 * whose brain follows an actor joins its leader's group. For each group two points 6 units
 * either side of the leader (its heading rot.z +- pi/2 applied to (0, 1, 0)) are measured
 * from the first two followers; brain +0x118 (`followers`, here meaning "side": 0 / 1) is
 * set for those two only. Followers past the second are measured but never told.
 * The original writes its distance tables one slot off. With up to two followers per leader
 * this is harmless and both builds agree (oracle brains_comm). With three or more, the PS2
 * (ported) lets the 3rd / 4th followers' left distances overwrite the right-hand table; the
 * Xbox overruns into its own group count instead and reads garbage groups (it crashes in
 * the oracle) - docs/verification.md.
 * Port limit: the original keeps at most what fits its stack tables (6 groups of 15, the
 * later writes run over); the port keeps 5 groups and measures 2 followers each.
 */

void brains_communicate(BrainsTrace *trace)
{
    struct { Obj *leader; int n; Obj *member[15]; } groups[5];
    int ng = 0;
    for (int type = 1; type <= 3; type++) {
        for (Obj *a = world.lists[type]; a; a = a->next) {
            if (!(a->flags101 & 0x10) || !(a->flags101 & 0x40) || actor_health(a) <= 0 || a->script_controlled)
                continue;
            Obj *l = a->brain ? a->brain->leader : NULL;
            if (!l || !(l->flags114 & OBJ_IS_ACTOR)) continue;
            int k = 0;
            while (k < ng && groups[k].leader != l) k++;
            if (k < ng) {
                if (groups[k].n < 15) groups[k].member[groups[k].n++] = a;
            } else if (ng < 5) {
                groups[ng].leader = l;
                groups[ng].n = 1;
                groups[ng].member[0] = a;
                ng++;
            }
        }
    }
    if (trace) trace->ngroups = ng;
    for (int k = 0; k < ng; k++) {
        Obj *l = groups[k].leader;
        float yaw = l->rot.z;
        /* (0, 1, 0) turned about z by yaw +- pi/2, 6 units out */
        float a1 = yaw + 1.5707964f, a2 = yaw - 1.5707964f;
        float lx = l->pos.x - sinf(a1) * 6.0f, ly = l->pos.y + cosf(a1) * 6.0f;
        float rx = l->pos.x - sinf(a2) * 6.0f, ry = l->pos.y + cosf(a2) * 6.0f;
        float lz = l->pos.z, rz = l->pos.z;
        float left[2] = { 100.0f, 100.0f }, right[2] = { 100.0f, 100.0f };
        int n = groups[k].n;
        for (int i = 0; i < n && i < 2; i++) {
            const Obj *m = groups[k].member[i];
            float dx = m->pos.x - lx, dy = m->pos.y - ly, dz = m->pos.z - lz;
            left[i] = sqrtf(dz * dz + dx * dx + dy * dy);
            dx = m->pos.x - rx; dy = m->pos.y - ry; dz = m->pos.z - rz;
            right[i] = sqrtf(dz * dz + dx * dx + dy * dy);
        }
        float right_true[2] = { right[0], right[1] };
        /* the third and fourth followers' left distances land on right[0] / right[1] (the
         * tables overlap; their right distances run past them) */
        for (int i = 2; i < n && i < 4; i++) {
            const Obj *m = groups[k].member[i];
            float dx = m->pos.x - lx, dy = m->pos.y - ly, dz = m->pos.z - lz;
            right[i - 2] = sqrtf(dz * dz + dx * dx + dy * dy);
        }
        Brain *b1 = groups[k].member[0]->brain;
        Brain *b2 = n >= 2 ? groups[k].member[1]->brain : NULL;
        if (n < 2) {
            b1->followers = left[0] < right[0] ? 0 : 1;
        } else if (left[0] < left[1]) {
            if (right[0] < right[1]) {
                b1->followers = left[0] < right[0] ? 0 : 1;
                b2->followers = !b1->followers;
            } else {
                b1->followers = 0; b2->followers = 1;
            }
        } else if (right[1] < right[0]) {
            b1->followers = left[1] < right[1] ? 1 : 0;
            b2->followers = !b1->followers;
        } else {
            b1->followers = 1; b2->followers = 0;
        }
        if (trace) {
            trace->g[k].leader = l;
            trace->g[k].n = n;
            for (int i = 0; i < 2; i++) {
                trace->g[k].member[i] = i < n ? groups[k].member[i] : NULL;
                trace->g[k].left[i] = left[i];
                trace->g[k].right[i] = right[i];
                trace->g[k].right_true[i] = right_true[i];
            }
        }
    }
}
