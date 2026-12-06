/* ClTargetDetector: once a frame, every attacker (enemies, the player's followers, NPCs)
 * scores every possible target, the targets share themselves out among their best attackers
 * (each target has 8 attack slots, capped by its MaxAttackers), and each brain gets its target,
 * its four best candidates and an attack-position push that keeps attackers of one target from
 * standing in each other's way.
 *
 * Replaces (PS2 / Xbox): ClTargetDetector 0x2787f0-0x27e080 / 0x56140-0x5a330 (InitForPass,
 * CreateTargetListForAttacker, PickTargets, GrabTarget, AddTarget, BumbAttacker,
 * AssignTargets, NegotiateAttackPos, SaveTopTarget, CheckForAnnoyingAllies, FindTargetFitness
 * and the fitness / weighting tests), CBrainTargetingInfo::GetArbitraryWeighting(Standard),
 * InPriorityList, ClSpecificTargetWeighting / ClTargetCheck helpers, CActor::IsAlly and
 * GetTraversalDistanceToGameObj (the path-room route itself is navigation's: `nav_route`).
 * The port follows the Xbox build where the two differ (docs/actors.md).
 */
#ifndef LOTR_TARGET_H
#define LOTR_TARGET_H

#include "brain.h"

#define TD_ATTACKERS 64
#define TD_TARGETS   128
#define TD_SLOTS     8
#define TD_NODES     5

typedef struct {                /* one attack slot of a target (0x14 bytes) */
    float fitness;              /* -1 = empty */
    int32_t attacker;           /* index into attackers, -1 = empty */
    float dist;
    int32_t kind;               /* 1 near, 2 / 3 in front (FindTargetFitness) */
    float attack_value;         /* the attacker's AttackValue (0 for the player / locked) */
} TargetSlot;

typedef struct {                /* one entry of an attacker's best-targets list (0x18 bytes) */
    float fitness;
    int32_t target;             /* index into targets, -1 = none */
    float dist;
    int32_t kind;
    float extra;                /* +0x10: never read */
    int8_t next, prev, self;    /* +0x14 .. +0x16 */
} TargetNode;

typedef struct {                /* 0x88 bytes: sorted best first, the worst one is recycled */
    int8_t head, tail, cursor;  /* node indices (-1 = none) */
    TargetNode n[TD_NODES];
    float min;                  /* +0x84: the tail's fitness - only better ones get in */
} TargetList;

typedef struct {
    Obj *attackers[TD_ATTACKERS];      /* +0x000 */
    Obj *targets[TD_TARGETS];          /* +0x100 */
    uint8_t assigned[TD_ATTACKERS];    /* +0x300: got a target in AssignTargets */
    int32_t nattackers, ntargets;      /* +0x340, +0x344 */
    int32_t bumps[TD_ATTACKERS];       /* +0x348: times bumped out of a slot this pass */
    float pos[4];                      /* +0x448 (PS2 +0x450): the current attacker's position */
    uint64_t flags;                    /* +0x458 (PS2 +0x460): its brain's targeting flags */
    TargetSlot slots[TD_TARGETS][TD_SLOTS]; /* +0x460 (PS2 +0x468) */
    TargetList lists[TD_ATTACKERS];    /* +0x5460 (PS2 +0x5468) */
} TargetDetector;

extern TargetDetector target_detector;

/* ClEncounter state the detector reads (ClEncounter is not ported: its code fills these),
 * with the debug-tweakable weights (Xbox values; the PS2's ClEncounter::PickTargets sets
 * ATTACKING_ME / CONTINUITY to 1.15 / 1.15 each pass, the Xbox's to 1.35 / 1.05) */
typedef struct {
    float attacking_me_weight;  /* ATTACKING_ME_WEIGHT */
    float continuity_weight;    /* CONTINUITY_WEIGHT */
    float different_area_penalty; /* DIFFERENT_AREA_PENALTY (0.9) */
    float target_push;          /* "TARGET/Target Push" (4; PS2 max_space_multiplier) */
    float berserk_factor;       /* 1000 (Xbox global 0x418b78) */
    float unacceptable_dist2player; /* ClPlayer::unacceptableDist2Player (15) */
    Obj *last_player_attackers[16]; int nlast_player_attackers;
    Obj *engagers[16]; int nengagers;   /* EngagerList / numActualEngagers */
    uint8_t always_find_target;
    uint8_t enforce_player_bubble;
    Obj *troll_boss_column;     /* smTrollBossTargetColumn */
    Obj *lurtz_statue;          /* smLurtzTargetStatue */
    Obj *statue_hit;            /* 0x43b96c: the statue his blow would hit (IsStatueGoingToBeHit) */
} EncounterState;
extern EncounterState encounter;

/* ClEnemyDB::getEnemyRecord (NULL = no record): +0x11f "checks annoying allies", +0x13c
 * the player's bow weighting. Points at gamedb.c's enemy_db_bytes (the loaded ClEnemyDB). */
extern const uint8_t *(*enemy_record)(int id);

/* PathMapManager route between two path rooms: the door in `from` (a) and the door in `to`
 * (b) and the distance between them; 0 = no route (pathmap_route). */
extern int (*nav_route)(int from_room, int to_room, float a[3], float b[3], float *dist);

void td_init_for_pass(TargetDetector *d, Obj **attackers, int na, Obj **targets, int nt);
void td_create_target_list(TargetDetector *d, int attacker);
void td_pick_targets(TargetDetector *d, int reset_counts);

/* NegotiateAttackPos: push a and o apart when o stands in a's way to t (brains' +0xd0) */
void td_negotiate_attack_pos(const Obj *a, const Obj *o, const Obj *t);

/* the helpers other code uses */
int actor_is_ally(const Obj *a, const Obj *b);                  /* CActor::IsAlly */
float actor_traversal_distance(const Obj *a, const Obj *t);     /* GetTraversalDistanceToGameObj */
float brain_arbitrary_weighting(const Brain *b, const Obj *t, int *matched);

#endif
