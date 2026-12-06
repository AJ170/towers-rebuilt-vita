/* The level's 2D layer over the 3D scene, drawn from the game's own state (src/game), in the
 * order ClGameModePlay::tick (Xbox 0x7C340) draws it after the scene (decoded 2026-11-28):
 *
 *   1. the player camera's fader (0x3ECD0 on ClGameCameraObj +0x30; not in state 2) - the
 *      death views fade through it;
 *   2. (ClHud::tick 0xCFC50 - the port runs it in level_frame), then ClBard::drawUI 0x18B70:
 *      a playing cut-scene's fade (its ClFader at +0xD0, black);
 *   3. the letterbox (0xCF310: hud.letterbox_state / _timer / _time);
 *   4. unless the level is paused or the hero is dead (Play +0x4DDC / +0x4DDE; also +0x4DDF and
 *      a film playing, which the port does not have):
 *        no cut-scene owns the screen (ClBard::drawPlayerHud 0x175B0): 0xCF450 - the HUD's
 *        records when hud.draw_hud, then the in-game fader;
 *        else 0xCC440 - the in-game fader alone;
 *      the in-game fader (ClFader at 0x4A6CA8, set by the SetInGameFader script command) covers
 *      the screen with hud.fader_rgb at alpha 255 x (1 - hud.fader_alpha) unless its state is 2;
 *   5. then the front end (the pause / death menus, the level's own fade) and the debug text.
 */
#ifndef LOTR_PLAY2D_GL_H
#define LOTR_PLAY2D_GL_H

struct GameCamera;

/* Steps 1-4 inside screen2d_begin / screen2d_end. cam: the player camera (NULL: none). paused:
   the HUD part is left out. hud_records(ctx) draws the HUD's records (step 4's first half; NULL:
   nothing) - it is called only when the original would draw them. */
void play2d_draw(const struct GameCamera *cam, int paused, void (*hud_records)(void *ctx), void *ctx);

/* The single steps, for programs that draw only some of them. */
void play2d_camera_fader(const struct GameCamera *cam);
void play2d_letterbox(void);
void play2d_hud_fader(void);

#endif
