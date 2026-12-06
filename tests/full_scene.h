/* A full level scene for the tests (PC world_view --full and part 7 of the Vita test): on top
 * of what world_gl / props_gl / weather_gl already draw, the level's own characters standing on
 * the ground in front of a point, animated, with their shadows (stencil volumes), lit by the
 * level and by a burning torch - the game's particle effect 6 run by its own particle code -
 * whose point light also lights the props, and fogged with the level's fog.
 */
#ifndef LOTR_FULL_SCENE_H
#define LOTR_FULL_SCENE_H

#include "xbox_world.h"
#include "xbox_chars.h"
#include "chars_gl.h"
#include "shadow_gl.h"
#include "pfxdraw_gl.h"

#define FULL_CHARS 4

typedef struct {
    XbChars chars;
    int chars_live, nch;
    CharGL cg[FULL_CHARS];
    const XbAnim *anim[FULL_CHARS];
    float pos[FULL_CHARS][3];
    ShadowGL sh;
    int have_sh;
    PfxDrawGL pd;
    int have_pd, torch;
    float torch_pos[3];
    int light_slot, keep_count;
    int shadow_tris, particles;     /* last frame */
} FullScene;

/* Load from the level's bundle (kept alive by the caller) around `at` (x, y; the characters
   stand in a row 12 units along `dir` (unit x, y), on the ground the rain grid gives, or at
   at[2]). light_slot: the light_gl_list entry the torch's light takes. 0 = ok. */
int  full_scene_load(FullScene *f, const uint8_t *bundle, size_t size, const XbWorld *w, const float at[3],
                     const float dir[2], int light_slot);
/* After world_gl_render, before the weather: characters, shadows, the torch. */
void full_scene_draw(FullScene *f, const float vp[16], const float eye[3], const float fwd[3],
                     const float right[3], const float up[3], float t, float dt);
void full_scene_free(FullScene *f);

#endif
