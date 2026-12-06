/* Animation and AI state machines: construction (the scripts' OnInitAnimMachine /
 * OnInitBrainMachine build them through bindings) - evaluation comes later.
 *
 * Replaces (PS2): CAnimMachine 0x126da0-0x127ae0, CBrainMachine 0x12ea60-0x12eff0,
 * ASManager / BSManager (Reset, AddMachine, InitMachines), CStateRule ctor / ParseInput /
 * ParseThenAddCondition 0x15bec0-0x15c780, StateBranch 0x15c7d0 / 0x15c900,
 * CAnimTransition 0x129920-0x129980, CAnimState / CBrainState ctors, and the bindings
 * AnimAddRule, BrainAddRule, AnimAddState, BrainAddState, AnimAddTransition,
 * AnimCreateMask, BrainCreateMask, Anim/BrainCreateExclusionMask,
 * Anim/BrainAddBranchToLastRule, AnimAddGeneralRule, AnimAddDefaultTransition.
 * PS2 offsets in comments are those of the original objects.
 */
#ifndef LOTR_MACHINE_H
#define LOTR_MACHINE_H

#include "object.h"

typedef struct StateBranch StateBranch;
struct StateBranch {            /* 0x10 bytes */
    int32_t state;              /* -1 = empty */
    float weight;
    float prob;                 /* weight / sum of the list's weights (see quirk in .c) */
    StateBranch *next;
};

typedef struct StateRule StateRule;
struct StateRule {              /* CStateRule, 0x38 bytes */
    uint64_t states;            /* +0x00: states the rule applies in */
    int32_t len;                /* +0x08 */
    uint8_t code[32];           /* +0x0c: condition bytecode (see .c) */
    StateBranch *branch;        /* +0x2c */
    StateRule *next;            /* +0x30 */
};

typedef struct {                /* CAnimState, 0x14 bytes */
    int32_t id, anim;           /* +0x00, +0x04 */
    uint8_t flag;               /* +0x08 */
    float f0c, f10;             /* +0x0c, +0x10 */
} AnimState;

typedef struct {                /* CBrainState, 0x10 bytes */
    int32_t id;                 /* +0x00 */
    float f4, f8, f0c;          /* +0x04 = arg1, +0x08 = arg3, +0x0c = arg3 - arg2 */
} BrainState;

typedef struct {                /* CAnimTransition, 0x10 bytes */
    int32_t time;               /* +0x00 */
    int32_t cycle_dependent;    /* +0x04 */
    uint8_t b8;                 /* +0x08 */
    int32_t start;              /* +0x0c */
} AnimTransition;

#define MACHINE_MAX 64

typedef struct {
    Obj obj;                    /* ClScriptObj part */
    int32_t nstates, nmasks, ngeneral;          /* +0x170, +0x174, +0x178 */
    AnimState *states[MACHINE_MAX];             /* +0x17c */
    uint64_t masks[MACHINE_MAX];                /* +0x280 */
    StateRule *rules, *general, *last;          /* +0x480, +0x484, +0x488 */
    AnimTransition *trans[MACHINE_MAX][MACHINE_MAX]; /* +0x48c: [from][to] */
} AnimMachine;                  /* 0x4490 bytes */

typedef struct {
    Obj obj;
    int32_t nstates, nmasks;                    /* +0x170, +0x174 */
    BrainState *states[MACHINE_MAX];            /* +0x178 */
    uint64_t masks[MACHINE_MAX];                /* +0x278 */
    StateRule *rules, *last;                    /* +0x478, +0x47c */
} BrainMachine;                 /* 0x480 bytes */

typedef struct {
    int32_t count;
    Obj *machines[256];
} MachineManager;               /* ASManager 0x38e820 / BSManager 0x38ec50 */

extern MachineManager as_manager, bs_manager;
extern uint32_t machine_uninit_args;   /* bindings that read uninitialised registers */
extern uint32_t machine_trans_out_of_range; /* AddTransition writes past the table */

Obj *anim_machine_create(const uint8_t *record, uint32_t hash);
Obj *brain_machine_create(const uint8_t *record, uint32_t hash);
void machine_managers_reset(void);
void machine_init_all(void);           /* ASManager then BSManager InitMachines */
void event_bindings_install(void);     /* events.c: Trigger, Activate, Wait, ... */
void machine_bindings_install(void);   /* lua_lib[] entries of the 13 bindings */

/* ---- per-frame evaluation (machine_eval.c) ---- */
extern uint32_t sf_rand_seed;          /* SfRandf's seed */
float sf_randf(void);                  /* SfRandf: [0, 1) */
int rule_evaluate(StateRule *r, int32_t *state, uint64_t inputs);   /* EvaluateRuleFull */
/* return 1 = no change, 2 = state changed (callbacks sent when an animated object is given) */
int anim_evaluate_state_rules(AnimMachine *m, int32_t *state, uint64_t inputs, Obj *animobj,
                              float time, Obj *obj);
int anim_evaluate_general_rules(AnimMachine *m, int state, uint64_t inputs, Obj *animobj,
                                float time, Obj *obj);
int anim_change_state_callbacks(AnimMachine *m, int from, int to, uint64_t inputs,
                                Obj *animobj, float time, Obj *obj);
int brain_evaluate(BrainMachine *m, int32_t *state, uint64_t inputs, Obj *actor);

/* shared by the bindings of other modules */
int script_verify_num_args(vaddr L, int n);           /* VerifyNumArgs 0x1d26c0 */
int script_verify_arg_type(vaddr L, int type, int i); /* VerifyArgType 0x1d2610 */
extern uint32_t script_error_reports;                 /* ClScriptVM::ReportError count */

#endif
