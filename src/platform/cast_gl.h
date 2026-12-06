/* The game's characters one at a time, whatever level they belong to: only his model, his animation set, his textures and what he
 * holds are read from that level's file and put together as a small bundle. For the character viewer (viewer_gl.c) and the hero's
 * guests (guest_gl.c). */
#ifndef LOTR_CAST_GL_H
#define LOTR_CAST_GL_H

#include "chars_gl.h"
#include "props_gl.h"
#include "xbox_chars.h"
#include "xbox_props.h"

#define CAST_HELD 4
typedef struct {
    uint8_t *pack;                  /* the small bundle */
    size_t size;
    const uint8_t *set;             /* his animation set in it */
    XbChars c;                      /* one model, one set */
    CharGL g;
    XbProps props;
    PropsGL pgl;
    int have, have_props, nheld;
    struct { int prop, tex, gloss, bone, point; } held[CAST_HELD];
    float height, width, low;       /* of the model as it was built */
} CastChar;

int  cast_count(void);
const char *cast_name(int who);
int  cast_find(const char *name);       /* -1: nobody */
int  cast_load(CastChar *C, int who);   /* 0 = ok; without light (char_gl_sun / char_gl_level_light) */
void cast_free(CastChar *C);
int  cast_point_bone(const uint8_t *set, int point);    /* an attachment point's bone (0x282e0), -1 none */

#endif
