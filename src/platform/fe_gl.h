/* The front end's pictures (PC OpenGL and vitaGL, the same code): what the Xbox draws for each
 * front-end screen (src/game/frontend runs the screens and calls fe_hooks.draw once a frame with
 * the screen's state). The Xbox draws its menus with the HUD's widget records (0xC8940, hud_gl.h):
 * each screen copies record templates out of the executable's data, puts the front end's textures
 * (UI/mainmenu.BFF, by asset name) and its strings into them, and switches records on and off and
 * recolours them as the screen's state changes.
 *
 * Done: the main menu (ClGameModeMainMenu: templates 0x1AC978 x 8 and 0x1AD058 x 4 copied by
 * 0x78DD0, textures and strings put in by 0x78E40, the records' state by updateScreen 0x79870 and
 * the blinking "press start" 0x79060, drawn by drawScreen 0x78F50) and the screen fade.
 * Not yet: the main menu's particles (the glow and swoosh, ClFrontEndPfxInterface ids 0x19 /
 * 0x1A / 0x1B) and its dialog; the other screens (level select, shop, options, save / load,
 * results, start-up, credits, stills).
 */
#ifndef LOTR_FE_GL_H
#define LOTR_FE_GL_H

#include "../game/frontend/frontend.h"

#include <stddef.h>
#include <stdint.h>

/* The front end's textures: UI/mainmenu.BFF (all screens use its table). The fonts and strings
   come from UI/startup.BFF (hud_gl_load, hud_strings_find). 0 = ok. */
int  fe_gl_load(const uint8_t *mainmenu_bff, size_t size);
void fe_gl_free(void);
/* fe_hooks.draw: keeps the screen and its state for fe_gl_render. */
void fe_gl_hook(int screen, const void *state);
/* Draw the front end's picture for this frame (after the screen's tick): dt in seconds. */
void fe_gl_render(int w, int h, float dt);
/* fe_hooks.credits_scroll: the credits' lines move on; 0 when they have all gone. */
int  fe_gl_credits_scroll(float dt, float speed);
/* fe_hooks.help: which help the page has (-1 none); whether its button is held: shown while it is. */
void fe_gl_help(int page);
void fe_gl_help_held(int on);
/* The game's dialog box with a title and a menu, for the level's pause and death menus (inside screen2d_begin / _end). */
void fe_gl_language(void);      /* another language was chosen: the pages take their words anew */
void fe_gl_dialog(int w, int h, const uint16_t *title, const FeMenu *m);
/* fe_hooks.anim: a 3D hero plays an animation (fe3d_gl.h). */
void fe_gl_anim(int slot, int anim, int loop, int blend);
/* fe_hooks.particle / particle_on: the front end's particle effects by control-table entry. */
void fe_gl_particle(int id, int x, int y);
void fe_gl_particle_on(int id, int on);

#endif
