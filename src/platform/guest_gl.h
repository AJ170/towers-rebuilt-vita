/* Guests: another of the game's characters in the hero's place: an extra hero (world/heroes.h), who plays as the fourth hero. He fights
 * as Isildur does - what is drawn is
 * his: his model, his own moves where he has them (guest_moves.h) and otherwise posed after the hero's bones with his own proportions,
 * and his own weapons. Which bone follows which: guest_maps.inc (The128ReBits' Extra Heroes mod, docs/third-party.md). */
#ifndef LOTR_GUEST_GL_H
#define LOTR_GUEST_GL_H

#include "cast_gl.h"
#include "char_follow.h"
#include "guest_moves.h"

int  guest_can(const char *name);               /* may he (a name of the cast) be one? */
int  guest_is_hero(const char *name);           /* one of the four heroes as a guest: 1 - 4 (the game's hero numbers), else 0 */
/* hero 4's moves and upgrades by the extra hero's names (hud_string_rename): the text for string id, or NULL (as it is) */
const uint16_t *guest_rename(uint32_t id, const uint16_t *english);
/* (guest_shop.c) The picture that names hero 4 in a front-end file's bytes (UI/upgbigi.BFF, UI/upgradei.BFF: picture 0; UI/endlvl.BFF:
   picture 3) made the extra hero's, before its textures are made: his picture at the left and his name. 1: done. */
int guest_shop_picture(uint8_t *bundle, size_t size, uint32_t key);
const char *guest_chosen(void);                 /* the extra hero being played, by the cast's name; "" nobody */

/* the one chosen, for a level: read with the level's light */
typedef struct {
    CastChar c;
    const uint8_t *map;             /* the hero's bone each of his follows */
    uint8_t *made;                  /* that, made for this hero's skeleton (NULL: a table) */
    float (*turn)[9];               /* per bone: his limb turned onto the hero's as both were built */
    uint8_t *cloth;                 /* per bone: 1 right, 2 left, 3 in the middle: a coat's or a robe's skirt, which goes with the legs */
    float size;                     /* the hips' height, his to the hero's */
    float shrunk;                   /* the giants are drawn smaller: the camera and the doors are a man's */
    float (*skin)[16];              /* per bone, this frame */
    int hand[2];                    /* his bones where the right and the left hand hold things */
    int on;
    int pelvis;                 /* the hero's hip bone (his skirts hang on it) */
    GuestMove plan[GUEST_SLOTS];    /* per slot of the hero's */
    float phase, stood;             /* where in his step he is (0-1), how long he has stood (ticks) */
    struct { int slot; float tick; } was[2];    /* the hero's two animations last time */
} Guest;

/* a frame's pose: his own animation for each of the hero's two (NULL: as the hero) */
typedef struct { const XbAnim *a, *b; float ta, tb; } GuestPose;

int  guest_load(Guest *G, const XbWorld *w, const XbAnimSet *hero, const uint8_t *hero_set);     /* 0 = ok (nobody chosen: -1) */
/* the same for a guest by name (the second hero's, Versus' players) */
int  guest_load_as(Guest *G, const char *name, const XbWorld *w, const XbAnimSet *hero, const uint8_t *hero_set);
/* Versus and co-op: who each player is drawn as, by the cast's name (NULL: as the game has it - the hero, or the extra hero
   being played); [0] the first hero's, [1] the second's */
extern const char *guest_forced[4];        /* (a player each: the first hero, the second ... the fourth) */
int  guest_count(void);                         /* everybody who can be a guest (the first four: the heroes themselves) ... */
const char *guest_name(int i);                  /* ... by the cast's name */
int  guest_shot(const char *name);              /* what he shoots (heroes_shot's numbers) */
void guest_free(Guest *G);
/* one frame on, with what the hero's figure plays (q: char_pose_now's) */
GuestPose guest_step(Guest *G, const struct AnimFigure *f, const CharPose *q);
/* his skinning matrices; hero_skin: the hero's of this frame */
void guest_pose(const Guest *G, const XbAnimSet *hero, const CharPose *q, const GuestPose *p, const float (*hero_skin)[16], float (*out)[16]);

#endif
