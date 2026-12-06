/* CBrain: an actor's AI - targets, timers and the brain state controller.
 *
 * Replaces (PS2): CBrain 0x1299a0-0x12e210 (so far: the constructor, Update, AddTarget, the
 * target setters, Pause / Unpause / Stop and the small queries), ClSpecificTargetWeighting
 * 0x27dfa0-0x27e080. Layout: PS2 offsets; the Xbox matches up to +0xb4 and is 8 bytes lower
 * from +0xd0 on (its ClVector at +0xd0 is not 16-byte aligned). docs/actors.md.
 */
#ifndef LOTR_BRAIN_H
#define LOTR_BRAIN_H

#include "controller.h"
#include "service.h"

typedef struct {                /* ClSpecificTargetWeighting, 0x18 bytes */
    int32_t kind;               /* +0x00: 0 none, 1 one object, 2 a set of types, 3 none */
    Obj *obj;                   /* +0x04 (kind 1) */
    uint32_t types;             /* +0x08 (kind 2): bit per object type (+0x104) */
    float valid;                /* +0x10: weight when the target matches */
    float invalid;              /* +0x14: weight otherwise */
} TargetWeighting;

typedef struct {                /* +0x150 / +0x1c8: two sets of four weightings */
    uint8_t b0;                 /* +0x00 */
    uint64_t q8;                /* +0x08 */
    TargetWeighting w[4];       /* +0x10 */
    uint8_t active;             /* +0x70 */
} WeightingSet;

typedef struct Brain Brain;
struct Brain {
    uint32_t flags;             /* +0x00: bit 15 paused */
    Obj *body;                  /* +0x04: the actor it drives */
    Request *goto_req;          /* +0x08: BrainGotoService request (kept while it is ours) */
    Request *aux_req;           /* +0x0c: its PathFindService request */
    float goto_pos[4];          /* +0x10: where BrainGoto steers the body this frame */
    BrainController ctrl;       /* +0x20 */
    Obj *cand[4];               /* +0x68: target candidates, nearest first */
    float cand_dist[4];         /* +0x78 */
    int32_t cand_kind[4];       /* +0x88 */
    Obj *target;                /* +0x98 */
    Obj *final_target;          /* +0x9c */
    Obj *attacker;              /* +0xa0: the last one that swung at it (SwungAt); cleared by the target setters */
    float target_value;         /* +0xa4 */
    float dist_to_player;       /* +0xa8 */
    int32_t ac;                 /* +0xac */
    float b0;                   /* +0xb0 */
    Obj *leader;                /* +0xb4: lost when farther than body->lose_dist */
    float last_seen[4];         /* +0xc0: the target's position when RangeService last saw it */
    float target_pos[4];        /* +0xd0: this pass's attack-position push (NegotiateAttackPos) */
    float last_target_pos[4];   /* +0xe0 (FinalizeTarget; blended 0.8 / 0.2 by InitForPass) */
    float centroid[4];          /* +0xf0: where the actors attacking it stand (AssignTargets) */
    float no_target_time;       /* +0x100 (Xbox +0xf8): RangeService, time without a target */
    float alert_time;           /* +0x104: input 0x33 every frame while > 0 */
    float delay_time;           /* +0x108: < 0 = no delayed input */
    float weighting_time;       /* +0x10c: the weighting at +0x138 is cleared when it runs out */
    int32_t delay_input;        /* +0x110 */
    Obj *delay_target;          /* +0x114: added as a target when the delay runs out */
    int32_t followers;          /* +0x118: brains following the same leader (message 0x25) */
    float f11c;                 /* +0x11c: 15 */
    uint8_t b120;               /* +0x120 */
    float attackers;            /* +0x124: attack value of the actors attacking it (MaxAttackers' cap) */
    int32_t target_changes;     /* +0x128: FinalizeTarget counter (1000 at start) */
    float attackers_close;      /* +0x12c: attack value of the attackers within their +0x334 */
    float keep_time;            /* +0x130: < 0 = may switch target */
    float keep_value;           /* +0x134 */
    TargetWeighting weighting;  /* +0x138 */
    WeightingSet sets[2];       /* +0x150, +0x1c8 */
    int8_t set_index;           /* +0x240 */
    uint8_t lost;               /* +0x241 */
    uint8_t targets_player;     /* +0x242: its target is the player (ClTargetDetector::PickTargets) */
    uint8_t keep_flag;          /* +0x243 */
    uint8_t force_new;          /* +0x244 */
    uint8_t delay_repeat;       /* +0x245: repeat the delayed input once more */
    uint8_t delay_fired;        /* +0x246 */
    uint8_t b247;               /* +0x247: counts message 0x26 */
};

extern float player_acceptable_dist;   /* ClPlayer::acceptableDist2Player (set at run time) */
extern float brain_default_keep_target; /* DEFAULT_KEEP_TARGET (exe data: 1.0) */

void weighting_clear(TargetWeighting *w);
float weighting_for(const TargetWeighting *w, const Obj *target);

void brain_init(Brain *b);                              /* ctor 0x12dfe0 */
void brain_update(Brain *b, float dt);                  /* 0x12d880 */
void brain_add_target(Brain *b, Obj *t, float dist, int kind);   /* 0x12c0f0 */
void brain_set_target(Brain *b, Obj *t, float value, int ac, float b0); /* 0x12de60 */
void brain_set_target_possible(Brain *b, Obj *t, float value, int ac, float b0); /* 0x12de20 */
void brain_finalize_target(Brain *b);                   /* 0x12dd70 */
void brain_force_target(Brain *b, Obj *t);              /* 0x12dd60 */
void brain_force_new_target(Brain *b);                  /* 0x12de40 */
void brain_removed_from_active_area(Brain *b);          /* 0x12dd10 */
Obj *brain_wanted_target(const Brain *b);               /* 0x12dd20 */
int brain_max_attackers(const Brain *b);                /* 0x12dcd0 */
void brain_pause(Brain *b);                             /* 0x12d780 */
void brain_unpause(Brain *b);                           /* 0x12d760 */
void brain_stop(Brain *b);                              /* 0x12d7b0 */
void anim_input(Obj *body, int input);                  /* CAnimStateController::Input */

/* CBrain::HandleMessage 0x1299a0 (messages 0x1a-0x2d) and SwungAt 0x12c890 */
void brain_handle_message(Brain *b, int type, Msg *m);
void brain_swung_at(Brain *b, Obj *attacker);
int brain_count_following(const Brain *b, const Obj *leader);   /* 0x12d040 */

/* CBrain::BrainsCommunicate 0x12b810 (static, once a frame): followers of the same leader
 * share it out left / right. `trace` (may be NULL) receives what it measured, for tests. */
typedef struct {
    int ngroups;
    struct { Obj *leader; int n; Obj *member[2]; float left[2], right[2], right_true[2]; } g[5];
} BrainsTrace;
void brains_communicate(BrainsTrace *trace);

static inline int brain_paused(const Brain *b) { return b && (b->flags >> 15 & 1); }

/* EventManager::EventSetHeading (0xc6260) -> CBrain::SetHeading (0x53e00), on g's brain (spawner.c) */
void brain_set_heading(struct Obj *g, float heading);

#endif
