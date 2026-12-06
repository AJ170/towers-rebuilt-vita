/* Point lights (torches, fires, effects) for the prop shader, as the game's prop lighting uses
 * them (decoded 2026-11-21, docs/world-rendering.md "Props: lighting").
 *
 * The levels hold almost no fixed lights (object records of type 8: two in 02GATE2, of types
 * the loader 0xF2810 skips); the game makes them at run time (effects 0x3C0D8, the script
 * command 0xADB20 with range 50, ...). So this is a list the game code fills; the viewers can
 * add one by hand. Per prop the game picks the two lights that reach it most (0x3DA80) and
 * vertex shader 30 adds, for each, max(N . L, 0) x colour x max(range^2 - distance^2, 0). */
#ifndef LOTR_LIGHT_GL_H
#define LOTR_LIGHT_GL_H

#define LIGHT_GL_MAX 32

typedef struct { float pos[3], col[3], range; } PointLightGL;

extern PointLightGL light_gl_list[LIGHT_GL_MAX];
extern int light_gl_count;

/* The two lights that reach point p most (largest range^2 - distance^2 > 0), as vertex-shader
   values: pos_r2[i] = (x, y, z, range^2), col[i] = colour; unused slots get range^2 = 0. */
void light_gl_pick(const float p[3], float pos_r2[2][4], float col[2][3]);

#endif
