/* The 2D layer over the scene (PC OpenGL and vitaGL, the same code), in the game's 640 x 480
 * screen space scaled to the real screen: rectangles, the screen fader and the cut-scene
 * letterbox, as the Xbox code draws and runs them (decoded 2026-11-26):
 *   - 0xE11B0 screen rectangle (x, y, w, h, ARGB): an untextured quad (vertex shader 0x24),
 *     no depth test or writes, blended unless the alpha is 255;
 *   - ClFader (0x3EC40 tick / 0x3ECD0 draw; the HUD's in-game fader 0x4A6CA8 is another one):
 *     {state, level, speed, colour}: state 1 fading in (level += dt x speed; at 1 -> state 2),
 *     2 in (nothing drawn), 3 fading out (level -= dt x speed; at 0 -> state 4), 4 -> 5 -> 0
 *     out; drawn as one full-screen rectangle of its colour with alpha (1 - level) x 255;
 *   - the letterbox (ClHud::turnOnLetterBox 0xCC3A0 / turnOffLetterBox 0xCC3F0, tick in
 *     0xCFDD0, draw 0xCF310): black bars at the top and bottom, 51 of the 480 lines high when
 *     on; turning on over t seconds the height is 51 (1 - left / t), turning off 51 left / t;
 *     t <= 0 switches at once. States 0 turning on, 1 turning off, 2 on, 3 off.
 */
#ifndef LOTR_SCREEN2D_GL_H
#define LOTR_SCREEN2D_GL_H

#include <stdint.h>

/* Begin 2D drawing on a w x h screen (or target): sets the state, keeps nothing else. The game's
   units stay square: 480 of them from top to bottom, screen2d_width() across (640 on a 4:3
   screen, about 847 on the Vita's 960 x 544); full-screen boxes use that width. */
void screen2d_begin(int w, int h);
float screen2d_width(void);
/* Add dx to every x drawn after this (until screen2d_begin or the next call): the HUD moves the
   pieces of the right side of its 640-unit layout to the right edge of a wider screen. */
void screen2d_shift(float dx);
/* A rectangle in 640 x 480 coordinates, colour r g b a (0..255). */
void screen2d_rect(float x, float y, float w, float h, int r, int g, int b, int a);
/* A textured box (x0, y0)-(x1, y1) in 640 x 480 coordinates with texture coordinates (u0, v0)-
   (u1, v1) (0..1), times the colour argb (0xAARRGGBB, the D3D order); tex 0 = plain colour.
   blend: 0 none, 1 alpha (SRC_ALPHA, 1 - SRC_ALPHA), 2 added (SRC_ALPHA, ONE). */
void screen2d_quad(unsigned tex, float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, uint32_t argb, int blend);
/* n boxes {x0, y0, x1, y1, u0, v0, u1, v1} with one texture and colour, blended (text). */
void screen2d_quads(unsigned tex, const float *q, int n, uint32_t argb);
/* A triangle fan of n vertices {x, y, u, v}, blended. */
void screen2d_fan(unsigned tex, const float *xyuv, int n, uint32_t argb);
void screen2d_end(void);
void screen2d_free(void);

typedef struct {
    int state;                      /* +0x0 */
    float level, speed;             /* +0x4 (1 = the picture fully shown), +0x8 per second */
    uint8_t rgb[3];                 /* +0xc */
} ScreenFader;

void fader_fade_in(ScreenFader *f, float speed, int r, int g, int b);
void fader_fade_out(ScreenFader *f, float speed, int r, int g, int b);
void fader_tick(ScreenFader *f, float dt);       /* 0x3EC40 */
void fader_draw(const ScreenFader *f);           /* 0x3ECD0 (inside screen2d_begin / _end) */
/* the same for any ClFader's fields (the camera's, the HUD's in-game one: play2d_gl.h) */
void fader_draw_state(int state, float level, int r, int g, int b);

typedef struct {
    int state;                      /* 0x1BAE60: 0 turning on, 1 turning off, 2 on, 3 off */
    float left, total;              /* 0x4A90CC / 0x4A90D0 */
} Letterbox;

void letterbox_on(Letterbox *l, float seconds);  /* 0xCC3A0 */
void letterbox_off(Letterbox *l, float seconds); /* 0xCC3F0 */
void letterbox_tick(Letterbox *l, float dt);     /* in 0xCFDD0 */
void letterbox_draw(const Letterbox *l);         /* 0xCF310 */

#endif
