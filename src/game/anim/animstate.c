/* CAnimStateController (see animstate.h). Written from the PS2 functions and checked
 * against the Xbox ones. */
#include "anim/animstate.h"
#include "anim/controller.h"
#include "world/controller.h"   /* the input masks */

#include <string.h>
#include "world/inputs.h"

int anim_parry_index;

/* the five parry animations the "parry" state picks from (Xbox 0x171908) */
static const int32_t parry_anims[5] = { 152, 153, 154, 196, 197 };

/* SfRandf kept unrounded (x87) */
static double randd(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(sf_rand_seed & 0x7FFFFFFFu) * (double)4.656612873077393e-10f;
}

/* the character's speed variation: base + var * (2r - 1) (Xbox 0x52f90) */
static double rand_speed(const Obj *a)
{
    double r = randd() * a->anim_speed_var;
    return ((r + r) - a->anim_speed_var) + a->anim_speed_base;
}

/* __ftol: toward zero, the low 32 bits of a 64-bit cut */
static int32_t cut(double x)
{
    if (!(x > -9.2e18 && x < 9.2e18)) return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)x;
}

static const AnimState *state_of(const AnimMachine *m, int s)
{
    if (!m || s < 0 || s >= MACHINE_MAX) return NULL;
    return m->states[s];
}

static const AnimTransition *trans_of(const AnimMachine *m, int from, int to)
{
    if (from < 0 || from >= MACHINE_MAX || to < 0 || to >= MACHINE_MAX) return NULL;
    return m->trans[from][to];
}

int anim_machine_trans_time(const AnimMachine *m, int from, int to)
{
    const AnimTransition *t = trans_of(m, from, to);
    return t ? t->time : 250;
}

int anim_machine_trans_start(const AnimMachine *m, int from, int to)
{
    const AnimTransition *t = trans_of(m, from, to);
    return t ? t->start : 0;
}

int anim_machine_trans_sync(const AnimMachine *m, int from, int to)
{
    const AnimTransition *t = trans_of(m, from, to);
    return t ? t->cycle_dependent : 0;
}

void animobj_set_next_anim(Obj *o, int anim, int segment, int length, int sync, float speed,
                           int loop, int start)
{
    (void)segment;   /* always the whole body (3) */
    struct AnimController *c = o->anim_ctl;
    const uint8_t *set = c->fig->set;
    /* ClNoamController::canPlayAnim (Xbox 0x259e0): a slot of the first set that holds one */
    uint16_t n = (uint16_t)(set[6] | set[7] << 8);
    if (!((uint32_t)anim < n && anim_set_end_time(set, anim) != -1)) return;
    anim_ctl_set_next_anim(c, anim, length, sync, speed, loop, start);
    o->weapon_on = 0;
}

void anim_state_init(AnimStateController *c)
{
    memset(c, 0, sizeof *c);
    c->state = -1;
    c->parry_anim = 0x98;
    c->script_anim = -1;
}

void anim_state_set_lockout(AnimStateController *c, float time, uint64_t inputs)
{
    c->lock_time = time;
    c->locked = inputs;
}

void anim_state_input(AnimStateController *c, int input)
{
    uint64_t b = (uint64_t)1 << (input & 63);
    if (!(c->locked & b)) c->inputs |= b;
}

void anim_state_clear_input(AnimStateController *c, int input)
{
    c->inputs &= ~((uint64_t)1 << (input & 63));
}

void anim_state_remember_input(AnimStateController *c, int input)
{
    c->remembered |= (uint64_t)1 << (input & 63);
}

int anim_state_test_input(const AnimStateController *c, int input)
{
    uint64_t b = (uint64_t)1 << (input & 63);
    return !(c->locked & b) && (c->inputs & b);
}

void anim_state_set_machine(AnimStateController *c, AnimMachine *m, int state)
{
    if (!m) return;
    c->state = state;
    const AnimState *st = state_of(m, state);
    c->remembered = 0;
    if (!c->machine && st && c->ctl) {
        /* OnEnter (Xbox 0x52ee0): the callback is sent only for a real animated object */
        if (c->actor)
            msg_anim_state_callback(&m->obj, c->actor, st->id, st->id, c->inputs, c->time_arg,
                                    c->obj_arg, 0, 9);
        anim_ctl_set_next_anim(c->ctl, st->anim, 250, 0, st->f0c, st->flag, 0);
    }
    c->time = 0.0f;
    c->machine = m;
    c->limit = 0.25f;
}

void anim_state_force(AnimStateController *c, int state)
{
    if (state < 0) return;
    int old = c->state;
    c->state = state;
    const AnimState *st = state_of(c->machine, state);
    if (st) {
        float speed = (float)(rand_speed(c->actor) * st->f0c);
        anim_ctl_set_next_anim(c->ctl, st->anim, 250, 0, speed, st->flag, 0);
    }
    anim_change_state_callbacks(c->machine, old, c->state, c->inputs, c->actor, c->time_arg,
                                c->obj_arg);
}

void anim_state_update(AnimStateController *c, float dt)
{
    if (!c->machine) return;   /* (port: no machine given yet - the original always has one) */
    Obj *a = c->actor;
    if (a == world.player && world.player && world.player->script_controlled) return;
    if (c->wait) {
        if (c->locked & 0x800) return;
        if (!(c->inputs & 0x800)) return;
        c->wait = 0;
    }
    float t = c->time;
    c->time = dt + t;
    if (c->lock_time <= 0.0f) c->locked = 0;
    else c->lock_time -= dt;
    int from = c->state;
    /* past the state's time limit: input 33 (unless locked out), its own limit: input 30 */
    if (c->limit < (double)dt + t && !(c->locked & ((uint64_t)1 << 33)))
        c->inputs |= (uint64_t)1 << 33;
    const AnimState *st = state_of(c->machine, c->state);
    if (st && st->f10 < c->time && st->f10 != 0.0f) anim_state_input(c, INP_EXPIRED);

    /* evaluate when the inputs changed; an off-screen character (not the player) only for
     * the inputs that matter off screen */
    int ev = 1;
    uint64_t in = c->inputs;
    if (!(a->flags114 & OBJ_IS_ACTOR)) {
        if (in != c->evaluated)
            ev = anim_evaluate_state_rules(c->machine, &c->state, in, a, c->time_arg, c->obj_arg);
    } else if (!(a->flags49c & ACTOR_ON_SCREEN) && a != world.player) {
        if (in & OFFSCREEN_CAUSEEVAL_ANIMINPUTS & (in ^ c->evaluated))
            ev = anim_evaluate_state_rules(c->machine, &c->state, in, a, c->time_arg, c->obj_arg);
    } else {
        ev = anim_evaluate_state_rules(c->machine, &c->state, in, a, c->time_arg, c->obj_arg);
    }
    in = c->inputs;
    c->evaluated = in;
    uint64_t keep = PERSISTENT_ANIMINPUTS | c->remembered;

    if (ev == 1) {
        /* still in the state: its Update callback (Xbox 0x52f60) */
        st = state_of(c->machine, c->state);
        if (a && st)
            msg_anim_state_callback(&c->machine->obj, a, st->id, -1, ~(uint64_t)0, 0.0f, NULL, 2, 9);
    } else if (ev > 1 && ev < 4) {
        /* a new state: play its animation */
        c->at_change = in;
        c->inputs = in & keep;
        c->prev_state = from;
        c->remembered = 0;
        st = state_of(c->machine, c->state);
        int anim = st ? st->anim : 0;
        if (anim == 1001 || anim == 1002) {
            /* a linked animation (ClNoamController::playLinkedAnim 0x27600): needs the
             * character's link partner, ported with CActor */
            void (*play)(struct AnimController *, int) = c->ctl && c->ctl->play_linked ? c->ctl->play_linked : anim_ctl_play_linked;
            if (c->ctl && play) play(c->ctl, anim == 1002);
            c->time = 0.0f;
        } else {
            if (c->ctl && st) {
                if (anim == 1003) {   /* a parry: the next of the five, at random */
                    int k = cut(randd() * -3.99f);
                    anim_parry_index += 1 - k;
                    if (anim_parry_index > 4) anim_parry_index -= 5;
                    anim = parry_anims[anim_parry_index];
                    c->parry_anim = anim;
                } else if (anim == 1004) {
                    anim = c->parry_anim;
                }
                if (st->anim != 1005) {
                    int tt = anim_machine_trans_time(c->machine, from, c->state);
                    c->limit = (float)((double)tt * (double)0.001f);
                    int sync = anim_machine_trans_sync(c->machine, from, c->state);
                    float ftt = (float)anim_machine_trans_time(c->machine, from, c->state);
                    int length = cut((double)ftt / (rand_speed(a) * st->f0c));
                    float fst = (float)anim_machine_trans_start(c->machine, from, c->state);
                    int start = cut((double)fst / (rand_speed(a) * st->f0c));
                    if (length < 0) length = 0;
                    double sp = rand_speed(a) * st->f0c;
                    float speed = (float)sp;
                    if (sp < (double)0.1f || 10.0f < speed) speed = 1.0f;
                    animobj_set_next_anim(a, anim, 3, length, sync, speed, st->flag, start);
                }
            }
            c->time = 0.0f;
        }
    }
    anim_evaluate_general_rules(c->machine, c->state, c->inputs, a, c->time_arg, c->obj_arg);
    c->inputs &= ~FRAMEWISE_ANIMINPUTS;
}
