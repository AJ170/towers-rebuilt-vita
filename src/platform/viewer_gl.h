/* The character viewer (the port's own; the PS2 disc has an unused level, 98NLC, that is the same idea: a hall where every
 * character goes through all its movements). One character at a time, read from the level that has it: only its model, its
 * animation set, its textures and what it holds are read from the level's file, put together as a small bundle of their own. */
#ifndef LOTR_VIEWER_GL_H
#define LOTR_VIEWER_GL_H

int  viewer_gl_count(void);
const char *viewer_gl_name(int who);
int  viewer_gl_load(int who);               /* how many movements it has; -1: cannot be read */
void viewer_gl_free(void);
float viewer_gl_length(int move);           /* seconds */
/* movement `move` at t seconds, the one before it (-1 none) blended out by 1 - w; turn 0: facing the viewer; nearer 1: all of it in
   view, 2: twice as big; up 0 - 1: what is in the middle, from the feet to the head */
void viewer_gl_port(int x, int y, int w, int h);    /* the next draw into this part of the screen only (GL's: y from below) */
void viewer_gl_draw(int w, int h, int move, float t, int from, float from_t, float blend, float turn, float nearer, float up);

#endif
