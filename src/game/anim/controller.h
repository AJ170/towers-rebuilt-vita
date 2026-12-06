/* ClNoamController: the front end a character (CAnimObj / CActor) drives its figure with.
 *
 * PS2: Update 0x1bf160, GetPosition 0x1bd850, attachToBoneByIndex 0x1bd1d0,
 * detachFromBone 0x1bd130, clearAllBardAttachments 0x1bcfc0.
 * Xbox: constructor 0x26a30, Update 0x26ae0, GetPosition 0x25a80, attach 0x26140,
 * detach 0x261c0, clear the bard attachments 0x26210.
 *
 * Not here yet (they need the character): HandleAnimTrigger 0x25e80 (posts every trigger to
 * the character as a message 0x2d), the linked / bard animation setters 0x27720 and the
 * linked-animation checks, drawing.
 */
#ifndef LOTR_ANIM_CONTROLLER_H
#define LOTR_ANIM_CONTROLLER_H

#include <stdint.h>

#include "anim/figure.h"
#include "world/object.h"

#define ANIM_ATTACH_MAX 32

struct AnimAttachment {
    Obj *obj;          /* +0x74 + 8i */
    uint16_t bone;     /* +0x78 */
    uint16_t bard;     /* +0x7a: attached by the bard (script) side */
};

struct AnimController {
    Obj *client;                  /* +0x00, the character (NULL: none) */
    struct AnimFigure *fig;       /* +0x04 */
    float matrix[16];             /* +0x10, the last draw matrix */
    float facing;                 /* +0x50, turn about z */
    float rot[3];                 /* +0x54, Euler angles */
    float pos[4];                 /* +0x64, the character's position (w = 1) */
    struct AnimAttachment attach[ANIM_ATTACH_MAX];   /* +0x74 */
    int nattach;                  /* +0x174 */
    uint8_t linked;               /* +0x178, a linked animation moves the character */
    float link_from[4];           /* +0x17c, its start ... */
    float link_to[4];             /* +0x18c, ... and end position */
    int link_anim;                /* +0x1a0 */
    /* playLinkedAnim (Xbox 0x27600): needs the character's link partner (CActor +0x4b8),
     * ported with CActor; NULL: nothing happens */
    void (*play_linked)(struct AnimController *, int second);
    double ms_rest;               /* (the port's) the frame's milliseconds below a whole one, carried on (anim_ctl_whole_ms) */
};
/* playLinkedAnim for every controller without one of its own (the game: linked.c's, game_links.c) */
extern void (*anim_ctl_play_linked)(struct AnimController *, int second);

/* (the port's) a frame's time for anim_ctl_update in whole milliseconds, the part below one carried on to the next frame. The
 * original cuts each frame's to whole ones (animobj 0x857c0, the props' 0x1f4f0): 1 % slower at 30 frames a second, 4 % at 60
 * (16.7 ms counted as 16) - the tester: running less fluid than in videos. */
uint32_t anim_ctl_whole_ms(struct AnimController *c, double ms);

/* the constructor (Xbox 0x26a30): no client, no figure, no attachments, the identity draw
 * matrix, position (0, 0, 0, 1), facing and Euler angles 0 */
void anim_ctl_construct(struct AnimController *c);
/* init (Xbox 0x25980, PS2 0x1bf2b0): a new figure (anim_figure_construct with the
 * character's assets: `set` = CAnimObj +0x44c's data, `mesh` +0x450's, the other three as
 * they are), its triggers pointed here; 0 when it could not be had. */
int anim_ctl_init(struct AnimController *c, const uint8_t *set, const uint8_t *mesh,
                  const void *a454, const void *a458, const void *a45c);
/* a controller and its figure handed back to the level heap early (the original has no such
 * thing: delete is empty and ClMemory::reset drops them with the level; for tests that make and
 * drop controllers one by one) */
void anim_ctl_free(struct AnimController *c);
/* getBBox (Xbox 0x262b0): the figure's box (or, before it was ever drawn, -3..3 across and
 * 0..6 up), moved to `at` (NULL: the controller's position). Needs the figure. */
void anim_ctl_get_bbox(const struct AnimController *c, float mn[4], float mx[4], const float at[4]);

/* GetPosition: the position, after moving it by the root bone's movement since the last
 * call (turned by rot and facing) or, during a linked animation, between link_from and
 * link_to by the blend. */
void anim_ctl_get_position(struct AnimController *c, float out[3]);

/* Update: the figure's update, and the attached objects (object flags bit 3 or 9) moved
 * along with the character. */
void anim_ctl_update(struct AnimController *c, uint32_t dt);

/* the matrix the figure is drawn with, into c->matrix (CAnimObj 0x864b0: 0x25e10, then 0x26c20's
 * first half): the model's Euler angles, then the facing (the object's direction + half a turn: the
 * models look the other way), at GetPosition; a character on another object (its parent): the
 * object's own matrix. Its hit boxes and what hangs on its bones go by the same matrix. */
void anim_ctl_draw_matrix(struct AnimController *c);

/* HandleAnimTrigger (Xbox 0x25e80): one of the figure's triggers as message 0x2d to the
 * character. Not for a character under script control (+0x464) that is an animated object
 * but not the player; an "end" ends the linked animation it belongs to (and is dropped for
 * any other animation while one runs). anim_ctl_attach_figure points the figure's triggers
 * here. */
void anim_ctl_handle_trigger(struct AnimController *c, const struct AnimTrigger *t);
void anim_ctl_attach_figure(struct AnimController *c, struct AnimFigure *f);

/* SetNextAnim (Xbox 0x259f0): nothing during a linked animation (0); otherwise start the
 * animation (length 0) or blend into it, 1. */
int anim_ctl_set_next_anim(struct AnimController *c, int anim, int length, int sync,
                           float speed, int loop, int start);
/* SetPosition (0x25dc0, the gathered root movement dropped) / SetFacing (0x25e50) */
void anim_ctl_set_position(struct AnimController *c, float x, float y, float z);
void anim_ctl_set_facing(struct AnimController *c, float facing);

/* the attachment list: add (1; 0 if already there or the list is full at 32), remove (the
 * last one fills the gap), drop the bard ones */
int anim_ctl_attach(struct AnimController *c, Obj *o, int bone, int bard);
void anim_ctl_detach(struct AnimController *c, Obj *o);
void anim_ctl_clear_bard(struct AnimController *c);
/* attachToBone (Xbox 0x277a0): the object on the first bone of the animation set's bone list of
 * kind `point` (ClAnimBin 0x282e0 / 0x25450 on the figure's set); 0 when the set has no such
 * list (or the object is there already / the list is full) */
int anim_ctl_attach_to_point(struct AnimController *c, Obj *o, int point);
/* handleAttachment (Xbox 0x25fe0): attachment i follows its bone - `m` is the bone's world
 * matrix (rows) as the figure's drawing works it out each frame (Xbox 0x2d373, which calls this
 * for every attachment on a bone of the skeleton). A bard attachment takes it at once
 * (CEngineObj::SetMatrix 0x97980); the others through MessageManager::AttachmentUpdate (0xc7730:
 * message 0x2e, handled at once). Not ported: with the figure's +0x53c set the object's speed
 * from its move (its +0x100..+0x10c and +0x110 bit 22). */
void anim_ctl_handle_attachment(struct AnimController *c, int i, const float m[16]);

#endif
