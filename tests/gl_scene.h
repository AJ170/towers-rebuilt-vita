/* GL test picture shared by tests/gl_demo.c (PC) and tests/vita/vita_test.c. */
#ifndef LOTR_GL_SCENE_H
#define LOTR_GL_SCENE_H

int  gl_scene_init(void);                       /* after plat_video_init; 0 = ok */
void gl_scene_free(void);
void gl_scene_draw(int frame, int fb_w, int fb_h);
/* Read back the drawn frame (before presenting it): 0 = every part looks right,
   -1 = something is wrong, 1 = read-back gave nothing (all black: Vita3K). msg gets the
   pixel values found. */
int  gl_scene_check(int fb_w, int fb_h, char *msg, int msg_size);

#endif
