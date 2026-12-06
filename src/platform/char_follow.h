/* A character of the game as the drawing sees it: which animations its figure plays now, and what
 * hangs on its bones moved along with them. Used by the game program's drawing
 * (src/app/level_view.c) and by the play-through test, which draws nothing but must move the weapons
 * as the drawing does (on the Xbox the figure's drawing 0x2d373 calls handleAttachment 0x25fe0). */
#ifndef LOTR_CHAR_FOLLOW_H
#define LOTR_CHAR_FOLLOW_H

#include "world/object.h"
#include "xbox_chars.h"

typedef struct {
    const XbAnim *a, *b;        /* the current animation, the one blended in (NULL: none) */
    float ta, tb, w;            /* their ticks, b's weight */
} CharPose;

/* What the figure plays. S: the character's own animation set; a slot with bit 15 is one of the
 * cinematic's own (the figure's second set +0x55c, read in place and kept until
 * char_follow_reset). */
struct AnimFigure;
CharPose char_pose_now(const struct AnimFigure *f, const XbAnimSet *S);
/* The hit boxes (anim/boxes.h) take this frame's pose, and everything attached to o's bones takes
 * its bone's matrix: skin = the skinning matrices
 * of char_pose_now's pose on S, o's anim_ctl_draw_matrix just worked out. */
void char_attachments_follow(Obj *o, const XbAnimSet *S, const float (*skin)[16]);
/* the cinematics' sets forgotten: before the level's bundle is freed */
void char_follow_reset(void);

#endif
