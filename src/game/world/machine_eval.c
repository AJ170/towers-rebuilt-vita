/* State machine evaluation (per frame) - see machine.h.
 *
 * Replaces (PS2 / Xbox): CStateRule::EvaluateRuleFull 0x15c580 / 0xc8810,
 * EvaluateAND 0x15c2d0, EvaluateOR 0x15c410, EvaluateNOT 0x15c190 (Xbox 0xc8260 / 0xc84e0 /
 * 0xc85c0), SfRandf (inlined on PS2 / 0xf8980), StateBranch pick (Xbox 0xc81e0),
 * CAnimMachine::EvaluateStateRules 0x127620 / 0x528a0, EvaluateGeneralRules 0x127510 /
 * 0x52960, ChangeStateCallbacks 0x1277c0 / 0x52800, CBrainMachine::Evaluate 0x12ed20 /
 * 0x55980, CAnimState / CBrainState OnEnter / OnExit (messages of type 9 / 10).
 *
 * Quirks kept:
 * - the rule's length field is the read cursor: evaluation overwrites it;
 * - the machines' "last rule" pointer is the loop cursor: evaluation overwrites it;
 * - an input byte tests bit (byte & 63) of the 64-bit mask, as the PS2's dsllv does (the
 *   Xbox's 64-bit shift gives 0 for input 64 - no shipped rule uses it, checked over all
 *   levels; the longest rule is 24 bytes, so the 32-byte code array is never overrun);
 * - the 0x21 byte AnimAddRule appends for "false" is evaluated as a test of input 33
 *   (32,229 of the shipped rules end with it).
 */
#include "machine.h"

uint32_t sf_rand_seed = 0x58CD5D1Bu;   /* SfRandf's static seed (Xbox 0x1d80a0) */

float sf_randf(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (float)(sf_rand_seed & 0x7FFFFFFFu) / 2147483648.0f;
}

static uint8_t rule_byte(const StateRule *r)
{
    return r->len >= 0 && r->len < 32 ? r->code[r->len] : 0;
}

static int input_bit(uint64_t inputs, uint8_t b) { return (int)(inputs >> (b & 63) & 1); }

static int eval_and(StateRule *r, uint64_t in);
static int eval_or(StateRule *r, uint64_t in);
static int eval_not(StateRule *r, uint64_t in);

/* AND groups '[' ... ']' and NOT groups '<' ... '>' run the same loop; `end` closes it */
static int eval_and_like(StateRule *r, uint64_t in, uint8_t end)
{
    int acc = 1, cur = 1;
    for (;;) {
        uint8_t b = rule_byte(r);
        if (b == 0) return 0;
        if (b == 0xCD) { r->len++; int v = eval_not(r, in); acc &= v; cur &= v; continue; }
        if (b == 0xCB) { r->len++; int v = eval_and(r, in); acc &= v; cur &= v; continue; }
        if (b == 0xC9) { r->len++; int v = eval_or(r, in); acc &= v; cur &= v; continue; }
        if (b == end) break;
        cur = acc && input_bit(in, b);
        r->len++;
        acc = cur;
    }
    r->len++;
    return cur;
}

static int eval_and(StateRule *r, uint64_t in) { return eval_and_like(r, in, 0xCC); }
static int eval_not(StateRule *r, uint64_t in) { return !eval_and_like(r, in, 0xCE); }

static int eval_or(StateRule *r, uint64_t in)
{
    int acc = 0;
    for (;;) {
        uint8_t b = rule_byte(r);
        if (b == 0) return 0;
        if (b == 0xCD) { r->len++; acc |= eval_not(r, in); continue; }
        if (b == 0xCB) { r->len++; acc |= eval_and(r, in); continue; }
        if (b == 0xC9) { r->len++; acc |= eval_or(r, in); continue; }
        if (b == 0xCA) break;
        acc = acc || input_bit(in, b);
        r->len++;
    }
    r->len++;
    return acc;
}

static int branch_pick(const StateBranch *b)
{
    if (b->prob == 1.0f) return b->state;   /* no random number drawn */
    float r = sf_randf(), sum = 0.0f;
    for (; b; b = b->next) {
        sum += b->prob;
        if (r < sum) return b->state;
    }
    return -1;
}

int rule_evaluate(StateRule *r, int32_t *state, uint64_t inputs)
{
    r->len = 0;
    uint8_t b = rule_byte(r);
    int ok = 0;
    if (b == 0xCD) { r->len++; ok = eval_not(r, inputs); }
    else if (b == 0xCB) { r->len++; ok = eval_and(r, inputs); }
    else if (b == 0xC9) { r->len++; ok = eval_or(r, inputs); }
    if (!ok) return 0;
    int cur = *state, next = branch_pick(r->branch);
    switch (next) {
    case 0x65: *state = cur + 1; break;   /* next state */
    case 0x66: *state = cur + 2; break;
    case 0x67: *state = cur; break;       /* stay */
    case 0x68: *state = cur - 1; break;   /* previous */
    default: *state = next; break;
    }
    return 1;
}

static int rule_applies(const StateRule *r, int state)
{
    return (int)(r->states >> (state & 63) & 1);
}

int anim_change_state_callbacks(AnimMachine *m, int from, int to, uint64_t inputs,
                                Obj *animobj, float time, Obj *obj)
{
    if (from == to) {
        msg_anim_state_callback(&m->obj, animobj, from, from, inputs, time, obj, 0, 9);
        return 1;
    }
    if (animobj) {  /* CAnimState::OnExit (kind 1) then OnEnter (kind 0): only with an object */
        int a = m->states[from & 63]->id, b = m->states[to & 63]->id;
        msg_anim_state_callback(&m->obj, animobj, a, b, inputs, time, obj, 1, 9);
        msg_anim_state_callback(&m->obj, animobj, b, a, inputs, time, obj, 0, 9);
    }
    return 1;
}

int anim_evaluate_state_rules(AnimMachine *m, int32_t *state, uint64_t inputs, Obj *animobj,
                              float time, Obj *obj)
{
    int old = *state;
    for (m->last = m->rules; m->last; m->last = m->last->next)
        if (rule_applies(m->last, old) && rule_evaluate(m->last, state, inputs)) break;
    if (!m->last || *state == old) return 1;
    anim_change_state_callbacks(m, old, *state, inputs, animobj, time, obj);
    return 2;
}

int anim_evaluate_general_rules(AnimMachine *m, int state, uint64_t inputs, Obj *animobj,
                                float time, Obj *obj)
{
    for (m->last = m->general; m->last; m->last = m->last->next) {
        int32_t s = state;
        if (rule_applies(m->last, state) && rule_evaluate(m->last, &s, inputs) &&
            s > m->nstates + m->nmasks - 1)
            msg_anim_state_callback(&m->obj, animobj, s, s, inputs, time, obj, 0, 9);
    }
    return 1;
}

int brain_evaluate(BrainMachine *m, int32_t *state, uint64_t inputs, Obj *actor)
{
    int old = *state;
    for (m->last = m->rules; m->last; m->last = m->last->next)
        if (rule_applies(m->last, old) && rule_evaluate(m->last, state, inputs)) break;
    if (!m->last || *state == old) return 1;
    if (actor) {   /* CBrainState::OnExit (kind 1) then OnEnter (kind 0), message type 10 */
        int a = m->states[old & 63]->id, b = m->states[*state & 63]->id;
        msg_anim_state_callback(&m->obj, actor, a, b, inputs, 0.0f, NULL, 1, 10);
        msg_anim_state_callback(&m->obj, actor, b, a, inputs, 0.0f, NULL, 0, 10);
    }
    return 2;
}
