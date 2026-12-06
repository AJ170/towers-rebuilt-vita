/* Heat haze (the game's ClHeatHaze; PC OpenGL and vitaGL, the same code), as the Xbox draws it
 * (decoded 2026-11-26, docs/renderer.md "Heat haze"):
 *   - a level script asks for it with HeatHaze(object, baseWidth, topWidth, height, splitX,
 *     splitZ) (ClHeatHazeService 0x1f, handler 0xBF160): while the request lives, 0x200B0 adds an
 *     effect at the object each frame (at most 10): a trapezoid standing on the object, facing the
 *     camera, topWidth wide at the top (height up), baseWidth at the base, cut into splitX columns
 *     and max(splitZ, height) rows; kept when its screen box touches the 640 x 480 screen;
 *   - 0x21970 draws them: the screen boxes (2 pixels bigger) are copied into a screen-size texture
 *     (made once, 0x20030), then each grid is drawn with that copy: every vertex samples the copy
 *     at its own place on the screen, but the inner vertices are drawn moved sideways by 0.05 x a
 *     sine (0x21040: the sine picked by a hash of the vertex's row and column, (r ^ c) x
 *     0x19FB4787 + 0x37ED14FF mod 11; the upward move has the factor 0), so the picture inside
 *     wobbles;
 *   - the 11 sines' phases start at random in [-pi/2, pi/2) and move away from 0 at 3 pi radians
 *     a second (0x20790).
 */
#ifndef LOTR_HAZE_GL_H
#define LOTR_HAZE_GL_H

#define HAZE_GL_MAX 10

/* Add this frame's effect at `at`; v = baseWidth, topWidth, height, splitX, splitZ. */
void haze_gl_add(const float at[3], const float v[5], const float eye[3], const float vp[16], int fbw, int fbh);
/* Advance the wobble (seconds). */
void haze_gl_tick(float dt);
/* Draw this frame's effects over the picture just drawn (its depth buffer still there) and
   clear the list. Returns how many were drawn. */
int  haze_gl_draw(const float vp[16], int fbw, int fbh);
/* the frame's view, each frame (the Vita's haze samples the picture shown from where things were in it) */
void haze_gl_seen(const float vp[16]);
void haze_gl_free(void);

#endif
