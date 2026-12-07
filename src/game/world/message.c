/* The message queue (MessageManager, PS2 0x149720-0x14a9b0) - see object.h.
 *
 * Messages come from a fixed pool of 0x600, taken round robin; each is queued under its type
 * (0x42 queues). HandleDeferredMessages delivers queue 0, 1, ... 0x41 in order to
 * target->HandleMessage(type, msg); messages queued while it runs wait on a pending list
 * that is fed back in, up to 16 passes per call.
 */
#include "player/second.h"
#include "object.h"

#include <string.h>

MsgMgr msgmgr;

void msg_reset(void)
{
    memset(&msgmgr, 0, sizeof msgmgr);
}

Msg *msg_alloc(void)
{
    for (int i = 0; i < MSG_POOL; i++) {
        int k = (msgmgr.next_free + i) % MSG_POOL;
        Msg *m = &msgmgr.pool[k];
        if (!(m->in_use & 1)) {
            msgmgr.next_free = k + 1;   /* stored un-wrapped, like the original */
            m->in_use = 1;   /* other fields keep their old values, like the original */
            return m;
        }
    }
    return NULL; /* the original then writes through a NULL pointer */
}

void msg_defer(Msg *m)
{
    m->link = NULL;
    if (!msgmgr.dispatching) {
        int t = m->type;
        if (!msgmgr.tail[t]) msgmgr.head[t] = m;
        else msgmgr.tail[t]->link = m;
        msgmgr.tail[t] = m;
    } else {
        if (!msgmgr.pending_tail) msgmgr.pending_head = m;
        else msgmgr.pending_tail->link = m;
        msgmgr.pending_tail = m;
    }
}

void msg_defer_simple(int type, Obj *target, Obj *sender, int32_t param)
{
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = (uint8_t)type;
    m->target = target;
    m->sender = sender;
    m->i0c = param;
    msg_defer(m);
}

void msg_defer_frame(int type, Obj *target, int32_t param, Obj *sender)
{
    /* MessageManager::DeferFrameMessage (PS2 0x14a510) */
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = (uint8_t)type;
    m->target = target;
    m->sender = sender;
    m->i0c = param;
    m->link = NULL;
    if (!msgmgr.frame_tail) msgmgr.frame_head = m;
    else msgmgr.frame_tail->link = m;
    msgmgr.frame_tail = m;
}

void msg_sort_next_frame(void)
{
    /* MessageManager::SortNextFrameList (PS2 0x14a950) */
    while (msgmgr.frame_head) {
        Msg *m = msgmgr.frame_head;
        msgmgr.frame_head = m->link;
        msg_defer(m);
    }
    msgmgr.frame_tail = NULL;
}

void (*msg_trigger_seen)(Obj *target, int32_t n);

void msg_trigger(Obj *target, int32_t n)
{
    if (msg_trigger_seen) msg_trigger_seen(target, n);
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = n < 0 ? 0x1E : MSG_TRIGGER;   /* (0x1e: not named yet) */
    m->target = target;
    m->i0c = n;
    msg_defer(m);
}

static void deliver(Msg *m)
{
    Obj *t = m->target;
    if (t && t == second_hero) second_enter();   /* (a message to the second hero: the player's statics his) */
    if (t && t->cls && t->cls->handle_message) t->cls->handle_message(t, m->type, m);
    if (t && t == second_hero) second_leave();
    m->type = 0;   /* (cleared: the slot is free again) */
    m->in_use = 0;
}

void msg_handle_deferred(void)
{
    for (int pass = 0;; pass++) {
        msgmgr.dispatching = 1;
        for (int t = 0; t < MSG_QUEUES; t++) {
            while (msgmgr.head[t]) {
                Msg *m = msgmgr.head[t];
                deliver(m);
                msgmgr.head[t] = m->link;
            }
        }
        msgmgr.dispatching = 0;
        memset(msgmgr.tail, 0, sizeof msgmgr.tail);
        if (!msgmgr.pending_head) break;
        while (msgmgr.pending_head) {
            Msg *m = msgmgr.pending_head;
            msgmgr.pending_head = m->link;
            msg_defer(m);
        }
        msgmgr.pending_tail = NULL;
        if (pass + 1 > 0xF) return;
    }
    msgmgr.pending_tail = NULL;
}

void msg_handle_now(int type, Obj *target, Obj *sender)
{
    /* MessageManager::HandleMessage(ushort, CEngineObj*, CEngineObj*) 0x14a7a0: a pool
     * message, delivered at once */
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = (uint8_t)type;
    m->target = target;
    m->sender = sender;
    deliver(m);
}

void msg_attachment_update(Obj *target, const float m[16])
{
    Msg *m2 = msg_alloc();
    if (!m2) return;
    m2->target = target;
    m2->type = MSG_ATTACHMENT_UPDATE;
    memcpy(m2->matrix, m, sizeof m2->matrix);
    deliver(m2);
}

void msg_collided(Obj *target, const float pos[4], const float normal[4], const struct CollTri *tri,
                  Obj *other, int32_t param)
{
    Msg *m = msg_alloc();
    if (!m) return;
    m->sender = other;
    m->type = other ? MSG_OBJECT_COLLIDE : MSG_COLLIDED;
    m->target = target;
    memcpy(m->coll_pos, pos, 16);
    m->w14.i = param;
    memcpy(m->coll_normal, normal, 16);
    m->coll_tri = tri;
    if (target->type == 6) deliver(m);
    else msg_defer(m);
}

void msg_collided_occupant(Obj *target, const float pos[4], const float normal[4], Obj *other)
{
    Msg *m = msg_alloc();
    if (!m) return;
    m->target = target;
    m->sender = other;
    m->type = MSG_OCCUPANT_COLLIDE;
    memcpy(m->coll_pos, pos, 16);
    m->w14.i = 0;
    memcpy(m->coll_normal, normal, 16);
    m->coll_tri = NULL;
    msg_defer(m);
}

void msg_collided_pathroom(Obj *target, const float push[4], const float normal[4])
{
    Msg *m = msg_alloc();
    if (!m) return;
    m->target = target;
    m->type = MSG_COLLIDED_PATHROOM;
    m->sender = NULL;
    memcpy(m->coll_pos, push, 16);
    memcpy(m->coll_normal, normal, 16);
    m->coll_tri = NULL;
    deliver(m);
}

void msg_anim_state_callback(Obj *machine, Obj *target, int state, int other, uint64_t inputs,
                             float time, Obj *obj, int kind, int type)
{
    /* MessageManager::AnimStateCallBack 0x149ad0 */
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = (uint8_t)type;
    m->target = machine;   /* the machine's script gets the callback, from the animated object */
    m->sender = target;
    m->w1c.i = kind;
    m->w18.i = state;
    if (kind == 0 || kind == 1) m->w20.i = other;
    m->w24.f = time;
    m->obj30 = obj;
    m->inputs28 = inputs;
    msg_defer(m);
}
