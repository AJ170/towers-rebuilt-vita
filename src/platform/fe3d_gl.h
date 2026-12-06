/* The front end's 3D heroes (the hero choice on the map, the shop): ClFrontEndAnimInterface /
 * the figure list at 0x49FBE0 (Xbox 0xCA6D0 make, 0xCAD90 add asset, 0xCA490 make a figure,
 * 0xCA2E0 tick, 0xCA930 draw), drawn with the level characters' code (chars_gl.c).
 *
 * The figures come from the screen's bundle (UI/mainmenu.BFF for the map, UI/upgbig<hero>.BFF
 * for the shop) in its asset order: per hero a model (tag 1050), its animation set (1100), its
 * colour texture (1150) and gloss mask (1151); then its props (1200 + 1250, held in a bone) and a
 * free prop (1300 + 1350). Each figure stands where its animation puts it: the figures' own
 * transform is the identity (0xCA6D0), the camera too (the renderer object 0x49FBE0: 0xCB060 - a
 * 45-degree field of view, 4:3, near 2, far 300, the view the identity: x right, y up, z ahead).
 * Light (0xCA6D0's end): ambient 0.5 and one white directional light (-100, 0, 50).
 * Animations: idle 0x22 (Gimli 0xA0) when a figure is made (0xCAB50), then what the screens ask
 * (fe_hooks.anim: the greeting 0x25, the choice 0x28, a move in the shop).
 * Not yet: the props, the hero carousel's turn.
 */
#ifndef LOTR_FE3D_GL_H
#define LOTR_FE3D_GL_H

#include <stddef.h>
#include <stdint.h>

/* The figures of a bundle (it is copied: the figures read their data in place). 0 = ok. */
int  fe3d_load(const uint8_t *bundle, size_t size);
void fe3d_free(void);
int  fe3d_count(void);
/* fe_hooks.anim: figure `slot` plays animation `anim` (loop: repeat; blend: not used yet). */
void fe3d_anim(int slot, int anim, int loop, int blend);
/* 0xCA430: a figure shown or not. */
void fe3d_show(int slot, int on);
/* Where a figure stands (the world: x right, y ahead, z up) and its turn about z (radians). */
void fe3d_place(int slot, const float pos[3], float turn);
/* A figure's fade (+0x1D4: the hero choice's side heroes 0.35, the shop's unbuyable move 0.4);
   kept for the labels, the figures are drawn whole (not yet faded). */
void fe3d_alpha(int slot, float a);
/* A world point on the 640 x 480 screen (the front end's camera); 0 if behind it. */
int  fe3d_project(const float w[3], float *sx, float *sy);
/* A figure's place and fade (as set). 0 if no such figure. */
int  fe3d_where(int slot, float pos[3], float *alpha);
/* 1 when a figure's (non-looping) animation has ended. */
int  fe3d_anim_done(int slot);
/* 0xCAEF0: a 640 x 480 screen point at a depth ahead, in the world. */
void fe3d_screen_point(float sx, float sy, float depth, float out[3]);
/* The front end's camera: view x projection (column-major) for the world (x right, y ahead, z up). */
void fe3d_view_proj(float VP[16]);
/* Tick (dt seconds) and draw the shown figures in the 4:3 middle of a w x h screen. */
void fe3d_draw(int w, int h, int y, float dt);

#endif
