/* Cut-scene motion blur (the game's ClMotionBlur; PC OpenGL and vitaGL, the same code), as the
 * Xbox draws it (decoded 2026-11-26, docs/renderer.md "Motion blur"):
 *   - the Bard's screenMotionBlur instruction (0x701: 1D keys {ms, value}) sets the amount
 *     (setBlur 0x22830 -> 0x1E77DC); 38 of the 186 cut-scenes use it (values 0.2 - 0.8);
 *   - 0x22840, when the amount is above 0: the last frame shown is laid over the new one as a
 *     full-screen picture, white with alpha (0.2 + 0.8 x amount) x 255, blended - so what moves
 *     leaves a fading trail (the last frame held the trails of the frames before).
 * Here the last frame is a copy of the screen made right after the blur is drawn (before the 2D
 * layer, so the HUD and the letterbox leave no trail).
 */
#ifndef LOTR_BLUR_GL_H
#define LOTR_BLUR_GL_H

/* The amount (0 = off), as the Bard's screenMotionBlur sets it. */
void blur_gl_set(float amount);
float blur_gl_amount(void);
/* After the 3D picture of a frame (fbw x fbh pixels): lay the last frame over it, keep the
   result for the next frame. Does nothing while the amount is 0. */
void blur_gl_apply(int fbw, int fbh);
void blur_gl_free(void);
extern int blur_gl_off;             /* never drawn */

#ifdef __vita__
/* the picture shown last as a texture (its top row first), without a copy; 0: none */
unsigned blur_gl_shown(int fbw, int fbh);
#endif

#endif
