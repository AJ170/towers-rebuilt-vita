/* State machine construction - see machine.h.
 *
 * Rule bytecode (CStateRule::code): 0xcb '[' ... 0xcc ']' around the parsed condition; the
 * condition string's characters map to 0xc9 '(', 0xca ')', 0xcb '[', 0xcc ']', 0xcd '<',
 * 0xce '>', inputs "I<name>," -> one byte = index in gAnimInputNames (0-63), else in
 * gBrainInputNames (0-63), else 64. AnimAddRule appends 0x21 when its bool argument is 0
 * (negation). ',' and ' ' are skipped.
 *
 * Quirks kept:
 * - ParseInput copies the input name only when a ',' follows (it always does in the data);
 *   any other character than the ones above would hang the original's parser loop.
 * - StateBranch: the first state of a branch keeps prob = its raw weight; later additions
 *   are put at the front and the whole list is normalised. The sum is single precision,
 *   as on the PS2; the Xbox's x87 sums in extended precision, so its probabilities can
 *   differ by 1 ulp (accepted and counted by tests/oracle machine_build).
 * - AddGeneralRule links into whichever rule was added last (shared "last" pointer).
 * - AddTransition: an id > nstates is a mask; id == nstates is used as a state row.
 * - CAnimMachine::Init clears states 0-31 and transitions [0-31][0-31] only.
 * - AddTransition indexes the 64x64 table without bounds checks (see anim_set_transition).
 * - Bindings that read registers never set when arguments are missing use 0 here and count
 *   in machine_uninit_args.
 */
#include "world/level_heap.h"
#include "machine.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "../script/lua.h"

MachineManager as_manager, bs_manager;
uint32_t machine_uninit_args;
uint32_t script_error_reports;

static const char *const anim_inputs[64] = {
#include "anim_inputs.inc"
};
static const char *const brain_inputs[64] = {
#include "brain_inputs.inc"
};

/* ---- rules and branches ---------------------------------------------------------------- */

static void rule_emit(StateRule *r, uint8_t b)
{
    if (r->len < 32) r->code[r->len] = b;
    r->len++;
}

static const char *parse_input(StateRule *r, const char *s)
{
    char name[1024] = "";
    const char *comma = strchr(s, ',');
    if (comma) {
        size_t n = (size_t)(comma - s);
        if (n > sizeof name - 1) n = sizeof name - 1;
        memcpy(name, s, n);
        name[n] = '\0';
    }
    int i;
    for (i = 0; i < 64 && strcmp(anim_inputs[i], name); i++) {}
    if (i == 64)
        for (i = 0; i < 64 && strcmp(brain_inputs[i], name); i++) {}
    rule_emit(r, (uint8_t)i);
    return comma;
}

static void rule_parse(StateRule *r, const char *s)
{
    while (s && *s) {
        switch (*s) {
        case 'I': s = parse_input(r, s); break;
        case ',': case ' ': s++; break;
        case '>': rule_emit(r, 0xCE); s++; break;
        case '<': rule_emit(r, 0xCD); s++; break;
        case ']': rule_emit(r, 0xCC); s++; break;
        case '[': rule_emit(r, 0xCB); s++; break;
        case ')': rule_emit(r, 0xCA); s++; break;
        case '(': rule_emit(r, 0xC9); s++; break;
        default:
            plat_log(PLAT_LOG_WARN, "state rule: unexpected '%c' (the original would hang)", *s);
            return;
        }
    }
}

static StateBranch *branch_new(void)
{
    StateBranch *b = level_alloc(sizeof *b);
    b->state = -1;
    b->prob = 1.0f;
    return b;
}

static StateBranch *branch_add(StateBranch *b, int state, float weight)
{
    if (b->state == -1) {
        b->state = state;
        b->weight = weight;
        b->prob = weight;
        return b;
    }
    StateBranch *n = branch_new();
    n->state = state;
    n->weight = weight;
    n->next = b;
    float sum = 0.0f;
    for (StateBranch *p = n; p; p = p->next) sum += p->weight;
    if (sum != 0.0f)
        for (StateBranch *p = n; p; p = p->next) p->prob = p->weight / sum;
    return n;
}

static StateRule *rule_new(int32_t from, int32_t nstates, int32_t nmasks, const uint64_t *masks)
{
    StateRule *r = level_alloc(sizeof *r);
    if (from < nstates) r->states = (uint64_t)1 << (from & 63);
    else if (from < nstates + nmasks) r->states = masks[from - nstates];
    return r;
}

/* ---- CAnimMachine ---------------------------------------------------------------------- */

static void anim_add_conditional(AnimMachine *m, int32_t from, int32_t to, const char *cond,
                                 float weight, int positive)
{
    StateRule *r = rule_new(from, m->nstates, m->nmasks, m->masks);
    rule_emit(r, 0xCB);
    rule_parse(r, cond);
    if (!positive) rule_emit(r, 0x21);
    rule_emit(r, 0xCC);
    r->branch = branch_add(branch_new(), to, weight);
    if (!m->rules) m->rules = r;
    else m->last->next = r;
    m->last = r;
}

static int32_t anim_add_general_rule(AnimMachine *m, int32_t from, const char *cond, float weight)
{
    StateRule *r = rule_new(from, m->nstates, m->nmasks, m->masks);
    rule_emit(r, 0xCB);
    rule_parse(r, cond);
    rule_emit(r, 0xCC);
    m->ngeneral++;
    int32_t id = m->nstates + m->ngeneral + m->nmasks - 1;
    r->branch = branch_add(branch_new(), id, weight);
    if (!m->general) m->general = r;
    else m->last->next = r;
    m->last = r;
    return id;
}

uint32_t machine_trans_out_of_range;

static void anim_set_transition(AnimMachine *m, int from, int to, int time, int cycle, int start)
{
    /* the original indexes the 64x64 table without bounds checks: [from][to] with to >= 64
     * lands in a later row (from + to / 64) - the shipped scripts do this with target ids
     * above 63 (mask / general-rule ids). Writes past the table (into whatever follows the
     * object in the original) are counted and dropped. */
    int idx = from * MACHINE_MAX + to;
    if (idx < 0 || idx >= MACHINE_MAX * MACHINE_MAX) {
        machine_trans_out_of_range++;
        return;
    }
    AnimTransition *t = level_alloc(sizeof *t);
    t->time = time;
    t->start = start;
    t->cycle_dependent = cycle;
    (&m->trans[0][0])[idx] = t;
}

static void anim_add_transition(AnimMachine *m, int32_t from, int32_t to, int time, int cycle,
                                int start)
{
    if (from > m->nstates) {
        uint64_t mask = m->masks[(from - m->nstates) & 63];
        for (int i = 0; i < m->nstates; i++)
            if (mask >> i & 1) anim_set_transition(m, i, to, time, cycle, start);
    } else {
        anim_set_transition(m, from, to, time, cycle, start);
    }
}

static int32_t anim_add_state(AnimMachine *m, int anim, int flag, float a, float b)
{
    AnimState *s = level_alloc(sizeof *s);
    s->id = m->nstates;
    s->anim = anim;
    s->flag = (uint8_t)flag;
    s->f0c = a;
    s->f10 = b;
    m->states[m->nstates & 63] = s;
    return m->nstates++;
}

static int32_t anim_add_mask(AnimMachine *m, uint64_t mask)
{
    m->masks[m->nmasks & 63] = mask;
    m->nmasks++;
    return m->nmasks + m->nstates - 1;
}

/* ---- CBrainMachine --------------------------------------------------------------------- */

static void brain_add_conditional(BrainMachine *m, int32_t from, int32_t to, const char *cond,
                                  float weight)
{
    StateRule *r = rule_new(from, m->nstates, m->nmasks, m->masks);
    rule_emit(r, 0xCB);
    rule_parse(r, cond);
    rule_emit(r, 0xCC);
    r->branch = branch_add(branch_new(), to, weight);
    if (!m->rules) m->rules = r;
    else m->last->next = r;
    m->last = r;
}

static int32_t brain_add_state(BrainMachine *m, float a, float b, float c)
{
    BrainState *s = level_alloc(sizeof *s);
    s->id = m->nstates;
    s->f4 = a;
    s->f8 = c;
    s->f0c = c - b;
    m->states[m->nstates & 63] = s;
    return m->nstates++;
}

static int32_t brain_add_mask(BrainMachine *m, uint64_t mask)
{
    m->masks[m->nmasks & 63] = mask;
    m->nmasks++;
    return m->nmasks + m->nstates - 1;
}

/* ---- objects, managers, Init ------------------------------------------------------------- */

extern const ObjClass script_class_for_machines; /* scriptobj.c: ClScriptObj's handler */
void script_object_init_fields(Obj *o, const uint8_t *record, uint32_t hash);
void script_object_init(Obj *o);                 /* ClScriptObj::Init */

static void anim_init(Obj *o)
{
    AnimMachine *m = (AnimMachine *)o;
    for (int i = 0; i < 32; i++) m->states[i] = NULL;
    for (int i = 0; i < 32; i++)
        for (int j = 0; j < 32; j++) m->trans[i][j] = NULL;
    m->nstates = m->nmasks = m->ngeneral = 0;
    m->rules = m->general = m->last = NULL;
    script_object_init(o);
    msg_handle_now(MSG_INIT_ANIM_MACHINE, o, NULL);                     /* OnInitAnimMachine, immediately */
}

static void brain_init(Obj *o)
{
    BrainMachine *m = (BrainMachine *)o;
    for (int i = 0; i < 32; i++) m->states[i] = NULL;
    m->nstates = m->nmasks = 0;
    m->rules = m->last = NULL;
    script_object_init(o);
    msg_handle_now(MSG_INIT_BRAIN_MACHINE, o, NULL);                     /* OnInitBrainMachine, immediately */
}

static ObjClass anim_class, brain_class;

Obj *anim_machine_create(const uint8_t *record, uint32_t hash)
{
    AnimMachine *m = level_alloc(sizeof *m);
    script_object_init_fields(&m->obj, record, hash);
    anim_class = script_class_for_machines;
    anim_class.name = "CAnimMachine";
    anim_class.init = anim_init;
    m->obj.cls = &anim_class;
    m->obj.flags114 |= OBJ_IS_ANIM_MACHINE;
    if (as_manager.count < 256) as_manager.machines[as_manager.count++] = &m->obj;
    return &m->obj;
}

Obj *brain_machine_create(const uint8_t *record, uint32_t hash)
{
    BrainMachine *m = level_alloc(sizeof *m);
    script_object_init_fields(&m->obj, record, hash);
    brain_class = script_class_for_machines;
    brain_class.name = "CBrainMachine";
    brain_class.init = brain_init;
    m->obj.cls = &brain_class;
    m->obj.flags114 |= OBJ_IS_BRAIN_MACHINE;
    if (bs_manager.count < 256) bs_manager.machines[bs_manager.count++] = &m->obj;
    return &m->obj;
}

void machine_managers_reset(void)
{
    memset(&as_manager, 0, sizeof as_manager);
    memset(&bs_manager, 0, sizeof bs_manager);
}

void machine_init_all(void)
{
    for (int i = 0; i < as_manager.count; i++) as_manager.machines[i]->cls->init(as_manager.machines[i]);
    for (int i = 0; i < bs_manager.count; i++) bs_manager.machines[i]->cls->init(bs_manager.machines[i]);
}

/* ---- argument checks (ClScriptVM::ReportError prints and counts) --------------------------- */

int script_verify_num_args(vaddr L, int n)
{
    int top = lua_gettop(L);
    if (top == n) return 1;
    plat_log(PLAT_LOG_WARN, "Script: Expected %d argument(s), got %d", n, top);
    script_error_reports++;
    return 0;
}

int script_verify_arg_type(vaddr L, int type, int i)
{
    if (lua_type(L, i) == type) return 1;
    extern int script_command_now;
    plat_log(PLAT_LOG_WARN, "Script: Expected a %d for argument %d but got %d (command %d, %s)", type, i,
             lua_type(L, i), script_command_now, script_current_obj ? script_current_obj->name : "-");
    script_error_reports++;
    return 0;
}

/* ---- bindings -------------------------------------------------------------------------- */

static uint32_t f2u(float f)   /* the bindings' float -> unsigned conversion */
{
    if (f < 2147483648.0f) return (uint32_t)lua_f2i(f);
    return (uint32_t)lua_f2i(f - 2147483648.0f) | 0x80000000u;
}

static int b_anim_add_rule(vaddr L, int idx)
{
    AnimMachine *m = (AnimMachine *)script_current_obj;
    if (script_verify_num_args(L, 5) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TSTRING, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3) &&
        script_verify_arg_type(L, LUA_TNUMBER, 4) && script_verify_arg_type(L, LUA_TNUMBER, 5)) {
        uint32_t from = f2u(lua_tonumber(L, 1));
        const char *cond = (const char *)(vm_base + lua_tostring(L, 2));
        int to = lua_f2i(lua_tonumber(L, 3));
        float w = lua_tonumber(L, 4);
        int positive = lua_tonumber(L, 5) != 0.0f;
        anim_add_conditional(m, (int32_t)from, to, cond, w, positive);
    }
    return 0;
}

static int b_brain_add_rule(vaddr L, int idx)
{
    BrainMachine *m = (BrainMachine *)script_current_obj;
    if (script_verify_num_args(L, 4) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TSTRING, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3) &&
        script_verify_arg_type(L, LUA_TNUMBER, 4)) {
        uint32_t from = f2u(lua_tonumber(L, 1));
        const char *cond = (const char *)(vm_base + lua_tostring(L, 2));
        int to = lua_f2i(lua_tonumber(L, 3));
        float w = lua_tonumber(L, 4);
        brain_add_conditional(m, (int32_t)from, to, cond, w);
    }
    return 0;
}

static int b_anim_add_state(vaddr L, int idx)
{
    AnimMachine *m = (AnimMachine *)script_current_obj;
    int32_t r = 0x21;
    if (script_verify_num_args(L, 4) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3) &&
        script_verify_arg_type(L, LUA_TNUMBER, 4)) {
        float anim = lua_tonumber(L, 1), flag = lua_tonumber(L, 2);
        float a = lua_tonumber(L, 3), b = lua_tonumber(L, 4);
        if (m) r = anim_add_state(m, lua_f2i(anim), flag != 0.0f, a, b);
    }
    lua_pushnumber(L, (float)r);
    return 1;
}

static int b_brain_add_state(vaddr L, int idx)
{
    BrainMachine *m = (BrainMachine *)script_current_obj;
    int32_t r = -1;
    if (script_verify_num_args(L, 3) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3)) {
        float a = lua_tonumber(L, 1), b = lua_tonumber(L, 2), c = lua_tonumber(L, 3);
        if (m) r = brain_add_state(m, a, b, c);
    }
    lua_pushnumber(L, (float)r);
    return 1;
}

static int b_anim_add_transition(vaddr L, int idx)
{
    AnimMachine *m = (AnimMachine *)script_current_obj;
    int from = -1, to = -1, a3 = 0, a4 = 0, a5 = 0, got3 = 0, got4 = 0;
    for (int i = 1; i <= lua_gettop(L); i++) {
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) continue;
        int v = lua_f2i(lua_tonumber(L, i));
        if (i == 1) from = v;
        else if (i == 2) to = v;
        else if (i == 3) { a3 = v; got3 = 1; }
        else if (i == 4) { a4 = v; got4 = 1; }
        else if (i == 5) a5 = v;
    }
    if (m && from > -1 && to > -1) {
        if (!got3 || !got4) machine_uninit_args++;
        anim_add_transition(m, from, to, a4, a3, a5);
        lua_pushnumber(L, 1.0f);
    }
    return 1; /* without a push the caller gets whatever is on top of the stack */
}

static int create_mask(vaddr L, int nstates, int nmasks, const uint64_t *masks, int exclusion,
                       uint64_t *out)
{
    uint64_t r = exclusion ? ~(uint64_t)0 : 0;
    for (int i = 1; i <= lua_gettop(L); i++) {
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) continue;
        int v = lua_f2i(lua_tonumber(L, i));
        uint64_t bits = 0;
        if (v < nstates) bits = (uint64_t)1 << (v & 63);
        else if (v < nstates + nmasks) bits = masks[(v - nstates) & 63];
        else continue;
        r = exclusion ? r ^ bits : r | bits;
    }
    *out = r;
    return 0;
}

static int b_anim_mask(vaddr L, int exclusion)
{
    AnimMachine *m = (AnimMachine *)script_current_obj;
    uint64_t mask;
    create_mask(L, m->nstates, m->nmasks, m->masks, exclusion, &mask);
    lua_pushnumber(L, (float)anim_add_mask(m, mask));
    return 1;
}

static int b_brain_mask(vaddr L, int exclusion)
{
    BrainMachine *m = (BrainMachine *)script_current_obj;
    uint64_t mask;
    create_mask(L, m->nstates, m->nmasks, m->masks, exclusion, &mask);
    lua_pushnumber(L, (float)brain_add_mask(m, mask));
    return 1;
}

static int b_anim_create_mask(vaddr L, int idx) { return b_anim_mask(L, 0); }
static int b_anim_create_excl(vaddr L, int idx) { return b_anim_mask(L, 1); }
static int b_brain_create_mask(vaddr L, int idx) { return b_brain_mask(L, 0); }
static int b_brain_create_excl(vaddr L, int idx) { return b_brain_mask(L, 1); }

static int b_brain_add_branch(vaddr L, int idx)
{
    BrainMachine *m = (BrainMachine *)script_current_obj;
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        int state = lua_f2i(lua_tonumber(L, 1));
        float w = lua_tonumber(L, 2);
        m->last->branch = branch_add(m->last->branch, state, w);
    }
    return 0;
}

static int b_anim_add_branch(vaddr L, int idx)
{
    if (script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TNUMBER, 2)) {
        int state = lua_f2i(lua_tonumber(L, 1));
        float w = lua_tonumber(L, 2);
        AnimMachine *m = (AnimMachine *)script_current_obj;
        m->last->branch = branch_add(m->last->branch, state, w);
    }
    return 0;
}

static int b_anim_add_general_rule(vaddr L, int idx)
{
    int32_t r = 0;
    if (script_verify_num_args(L, 3) && script_verify_arg_type(L, LUA_TNUMBER, 1) &&
        script_verify_arg_type(L, LUA_TSTRING, 2) && script_verify_arg_type(L, LUA_TNUMBER, 3)) {
        uint32_t from = f2u(lua_tonumber(L, 1));
        const char *cond = (const char *)(vm_base + lua_tostring(L, 2));
        float w = lua_tonumber(L, 3);
        r = anim_add_general_rule((AnimMachine *)script_current_obj, (int32_t)from, cond, w);
    } else {
        machine_uninit_args++;   /* the original pushes an uninitialised register */
    }
    lua_pushnumber(L, (float)r);
    return 1;
}

static int b_anim_add_default_transition(vaddr L, int idx)
{
    AnimMachine *m = (AnimMachine *)script_current_obj;
    int a1 = 0, a2 = 0, a3 = 0, got1 = 0, got2 = 0;
    for (int i = 1; i <= lua_gettop(L); i++) {
        if (!script_verify_arg_type(L, LUA_TNUMBER, i) || i == 4) continue;
        int v = lua_f2i(lua_tonumber(L, i));
        if (i == 3) a3 = v;
        else if (i == 2) { a2 = v; got2 = 1; }
        else if (i == 1) { a1 = v; got1 = 1; }
    }
    if (m) {
        if (!got1 || !got2) machine_uninit_args++;
        for (int i = 0; i < m->nstates; i++)
            for (int j = 0; j < m->nstates; j++)
                if (i != j) anim_add_transition(m, i, j, a2, a1, a3);
    }
    return 0;
}

void machine_bindings_install(void)
{
    /* binding numbers = entries of the exe's registration table (m_aLibFunctions) */
    lua_lib[150] = b_anim_add_rule;            /* AddAnimRule */
    lua_lib[153] = b_brain_add_rule;           /* AddBrainRule */
    lua_lib[94] = b_anim_add_state;            /* AddState */
    lua_lib[99] = b_brain_add_state;           /* AddBrainState */
    lua_lib[95] = b_anim_add_transition;       /* AddTransition */
    lua_lib[166] = b_anim_create_mask;         /* AnimCreateMask */
    lua_lib[167] = b_brain_create_mask;        /* BrainCreateMask */
    lua_lib[154] = b_brain_add_branch;         /* AddBrainBranch */
    lua_lib[151] = b_anim_add_branch;          /* AddAnimBranch */
    lua_lib[334] = b_anim_create_excl;         /* AnimCreateExclusionMask */
    lua_lib[188] = b_anim_add_general_rule;    /* AnimAddGeneralRule */
    lua_lib[426] = b_brain_create_excl;        /* BrainCreateExclusionMask */
    lua_lib[272] = b_anim_add_default_transition; /* AddDefaultTransition */
}
