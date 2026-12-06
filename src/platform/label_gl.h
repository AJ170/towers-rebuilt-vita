/* A one-line text label on the screen (PC OpenGL and vitaGL, the same code): a built-in 5 x 7
 * pixel font (digits, A-Z, a few signs; lower case is drawn as upper case), each lit pixel a
 * small square, white on a dark box. For test screens (e.g. the level browser's level name). */
#ifndef LOTR_LABEL_GL_H
#define LOTR_LABEL_GL_H

/* Draw `text` with its top-left corner at (x, y) pixels from the top-left of a w x h screen;
   `px` = screen pixels per font pixel. Leaves depth test off, blending off, program 0. */
void label_gl_draw(const char *text, int x, int y, int px, int w, int h);
void label_gl_free(void);

#endif
