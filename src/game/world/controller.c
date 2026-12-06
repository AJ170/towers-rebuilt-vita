/* State controllers - see controller.h and docs/actors.md.
 *
 * Replaces (PS2 / Xbox): CBrainStateController ctor 0x134040, SetBrainMachine 0x133bd0,
 * Update 0x133d00 / 0x55d20, Input 0x134010, ClearInput 0x133ff0, testInput 0x133fb0.
 * What it reads from its actor goes through actor_* (object.h): bit 15 of the word that
 * CActor +0x494 points to (controller paused), GetHealth (vtable +0x9c), and the brain's body's +0x49c bit 8 (on screen).
 */
#include "controller.h"

static float state_limit(const BrainState *s)
{
    return s->f8 - s->f0c * sf_randf();
}

void brain_ctrl_init(BrainController *c)
{
    c->machine = NULL;
    c->brain = NULL;
    c->state = -1;
    c->time = 0.0f;
    c->lockout = 0;
}

void brain_ctrl_set_machine(BrainController *c, BrainMachine *m, int state)
{
    if (!m) return;
    c->state = state;
    BrainState *s = m->states[state & 63];
    if (!c->machine && s) {
        /* CBrainState::OnEnter (kind 0, type 10) when the controller had no machine yet */
        if (c->actor)
            msg_anim_state_callback(&m->obj, c->actor, s->id, s->id, c->inputs, 0.0f, NULL, 0, 10);
        c->limit = state_limit(s);
    }
    c->time = 0.0f;
    c->machine = m;
}

void brain_ctrl_update(BrainController *c, float dt)
{
    if (!c->machine) return;   /* (port: no machine given yet - the original always has one) */
    if (actor_ctrl_paused(c->actor)) return;
    if (actor_health(c->actor) < 1) c->inputs &= ~(uint64_t)4;
    c->time += dt;
    BrainState *s = c->machine->states[c->state & 63];
    if (s->f4 < c->time && !(c->lockout & 8)) c->inputs |= 8;
    if (c->limit < c->time && !(c->lockout & 0x10)) c->inputs |= 0x10;

    int result = 1, old = c->state;
    uint64_t changed = c->evaluated ^ c->inputs;
    int onscreen = actor_onscreen(c->brain);
    if (onscreen ? changed != 0 : (changed & OFFSCREEN_CAUSEEVAL_BRAININPUTS & c->inputs) != 0)
        result = brain_evaluate(c->machine, &c->state, c->inputs, c->actor);
    c->evaluated = c->inputs;

    if (result == 1 || result == 4) {
        /* CBrainState::Update: kind 2, type 10 */
        if (c->actor)
            msg_anim_state_callback(&c->machine->obj, c->actor, c->machine->states[c->state & 63]->id,
                                    -1, ~(uint64_t)0, 0.0f, NULL, 2, 10);
    } else if (result == 2 || result == 3) {
        c->prev_state = old;
        c->at_change = c->inputs;
        c->inputs &= PERSISTENT_BRAININPUTS;
        c->limit = state_limit(c->machine->states[c->state & 63]);
        c->time = 0.0f;
    }
    c->inputs &= ~FRAMEWISE_BRAININPUTS;
}

void brain_ctrl_input(BrainController *c, int input)
{
    uint64_t bit = (uint64_t)1 << (input & 63);
    if (!(c->lockout & bit)) c->inputs |= bit;
}

void brain_ctrl_clear_input(BrainController *c, int input)
{
    c->inputs &= ~((uint64_t)1 << (input & 63));
}

int brain_ctrl_test_input(const BrainController *c, int input)
{
    uint64_t bit = (uint64_t)1 << (input & 63);
    return !(c->lockout & bit) && (c->inputs & bit);
}
