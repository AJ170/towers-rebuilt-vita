/* Trigger volumes: the quads, boxes and wedges level scripts use to notice who walks into or
 * through an area (ClTriggerManager / ClTriggerElement).
 *
 * Replaces (PS2 / Xbox): ClTriggerManager initialize 0x24bf00 / 0x961d0, createTrigger 0x24b300 /
 * 0x96100, resetTrigger 0x24b270 / 0x96180, update 0x24be10 / 0x93870, checkTriggers 0x24b3c0 /
 * 0x93b10 (+ 0x93bc6), setPlayerCollides 0x24b260; ClTriggerElement::setTriggerObject 0x247f40 /
 * 0x94070. The port follows the Xbox.
 *
 * A trigger object's corners (+0x2c0, eight 3-vectors) make its shape (+0x320): 0 a quad (two
 * triangles c0 c1 c3 / c1 c2 c3 and its plane), 1 a box (six faces of two triangles each and their
 * planes, c0-c3 one end and c4-c7 the other), 2 a wedge (four triangles). The element keeps a
 * bounding sphere round the corners. checkTriggers(who, position, last position, mask) for every
 * trigger whose mask (+0x324) shares a bit with `mask`, that is active, in an active sector and
 * on (+0x110 bits 12-14), and whose sphere the move can reach: a move crossing a triangle from the
 * front sends the trigger message 0x0d (from `who`), from behind 0x0e; a box that nothing crossed
 * but that holds the position (on the inside of all six planes) gets 0x0f.
 */
#ifndef LOTR_TRIGGERS_H
#define LOTR_TRIGGERS_H

#include "object.h"
#include "collision.h"

#include <stdint.h>

typedef struct {                /* ClTriggerObj's part the manager reads */
    Obj obj;
    float corner[8][3];         /* +0x2c0 */
    int32_t shape;              /* +0x320: 0 quad, 1 box, 2 wedge */
    uint32_t mask;              /* +0x324: who sets it off (checkTriggers' mask) */
} TriggerObj;

typedef struct {                /* ClTriggerElement, 0x384 bytes on the Xbox */
    float centre[4];            /* +0x0c */
    float radius;               /* +0x1c */
    CollTri tri[12];            /* +0x20, 0x40 apart (v0, v1, v2, normal) */
    float plane[6][4];          /* +0x320 */
    TriggerObj *trig;           /* +0x380 */
} TriggerElem;

#define TRIGGER_POOL 0x80

typedef struct {
    TriggerElem elem[TRIGGER_POOL];
    int active[TRIGGER_POOL], nactive;  /* smTriggerList (Xbox 0x43b064 / head 0x43b068) */
    int free_[TRIGGER_POOL], nfree;     /* smTriggerPool (0x43b080) */
    int32_t num_triggers;               /* smNumTriggers (0x43b05c) */
    float elapsed;                      /* (0x43b060) */
    uint8_t player_collides;            /* smPlayerCollides (0x43b058) */
} TriggerManager;

extern TriggerManager trigger_manager;

typedef struct {
    void (*scene_register)(TriggerObj *t);      /* ClSceneRegistration 0x42ed0 */
    void (*scene_unregister)(TriggerObj *t);    /* 0x430a0 */
    int (*sector_active)(TriggerObj *t);        /* ClWorld 0x434b0 of its sector */
    /* PathMapManager: the path room the trigger stands in occupies its tiles (+0x110 bit 20) */
    void (*occupy)(TriggerObj *t);
    int (*player_can_trigger)(void);            /* ClBard::playerCanTrigger (0x175f0) */
} TriggerHooks;
extern TriggerHooks trigger_hooks;

/* the class of objects that really are TriggerObjs (record type 5 objects created as
 * ClTriggerObj); the script commands that write the mask check for it */
extern const ObjClass trigger_obj_class;
/* SetSectorActive (vtable +0x38; PS2 +0x40): CEngineObj's (Xbox 0x52550) sets +0x110 bit 13 (the
 * +0x111 bit 5); a ClTriggerObj's (0x971f0) also, when its sector goes off while it is on and
 * bit 20 is set, fires OnTrigger(0x41) and kills its service requests (triggerobj.c) */
void obj_set_sector_active(Obj *o, int on);

void trigger_manager_init(void);                                /* 0x961d0 */
TriggerElem *trigger_create(TriggerObj *t);                     /* 0x96100 */
void trigger_move_to(TriggerObj *t, float x, float y, float z);   /* 0x96530 */
void trigger_reset(TriggerObj *t);                              /* 0x96180 */
void trigger_set_object(TriggerElem *e, TriggerObj *t);         /* 0x94070 */
void trigger_manager_update(float dt);                          /* 0x93870 */
void trigger_check(Obj *who, const float pos[4], const float prev[4], uint32_t mask); /* 0x93b10 */

#endif
