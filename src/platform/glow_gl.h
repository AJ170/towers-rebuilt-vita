/* Light glows (the game's ClLightGlow; PC OpenGL and vitaGL, the same code), as the Xbox draws
 * them (decoded 2026-11-26, docs/renderer.md "Light glows"):
 *   - a level script asks for one with LightGlowEffect(object, x, y, z, size, perspective,
 *     texture n) (binding 0xB2120 -> ClLightGlowService 0x21, handler 0xBF6A0): while the
 *     request lives, its glow joins the frame's list (0x1EE300: at most 10, cleared once drawn);
 *     the texture is the object's n-th one. Only Rohan 1 uses one: its sun (sunGlowObj, object type
 *     27: position, one tag-300 texture, size 1, not perspective);
 *   - 0x23AD0 draws them: the light is projected; behind the camera nothing. How much of it is
 *     seen comes from a visibility test (0x23890): a 16 x 16 (of 640 x 480) square at the light's
 *     depth drawn without colour, its passed pixels counted by the GPU and read back 4 frames later
 *     (5 queries per list slot in turn); alpha = passed x 255 / 256; a square entirely off the
 *     screen gives 0. The glow: the texture over a square of half-side viewport x proj[0] x size x
 *     0.5 (/ w when perspective) round the light's point, white with that alpha, added
 *     (SRC_ALPHA, ONE), no depth test.
 * LensFlareEffect does nothing on the Xbox (0xB1C30) nor on the PS2.
 */
#ifndef LOTR_GLOW_GL_H
#define LOTR_GLOW_GL_H

#define GLOW_GL_MAX 10

/* Add a glow to this frame's list (texture: a GL texture). */
void glow_gl_add(unsigned tex, const float pos[3], float size, int perspective);
/* Draw the list over the picture just drawn (its depth buffer still there) and clear it.
   vp: the camera's view-projection (column-major); proj11: its projection's [1][1]
   (1 / tan(vertical fov / 2)); fbw x fbh: the target's size in pixels. */
void glow_gl_ready(void);   /* its program made now (a level loads), not when the first one shows: a third of a second on the Vita */
void glow_gl_draw(const float vp[16], float proj11, int fbw, int fbh);
/* The last frame's coverage (0..255) of list slot i, for logs. */
int  glow_gl_coverage(int i);
void glow_gl_free(void);

#endif
