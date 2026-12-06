/* Weapon trails drawn (PC OpenGL and vitaGL, the same code): the strip that src/game/fx/trails.c
 * works out, added to the picture (SRC_ALPHA, ONE), depth tested but not written (Xbox 0x24c80, its
 * vertex shader 0x27: the colour as given); reflected ones (in a shiny floor) without a depth test.
 * One draw for all trails. */
#ifndef LOTR_TRAIL_GL_H
#define LOTR_TRAIL_GL_H

/* vp: view-projection (column-major); reflected: the mirrored one. Returns the vertices drawn. */
int  trail_gl_draw(const float vp[16], int reflected);
void trail_gl_ready(void);  /* its program made now (glow_gl_ready) */
void trail_gl_free(void);

#endif
