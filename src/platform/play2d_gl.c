/* The level's 2D layer over the 3D scene (see play2d_gl.h). */
#include "play2d_gl.h"
#include "screen2d_gl.h"

#include "bard/bard.h"
#include "camera/camera.h"
#include "hud/hud.h"

void play2d_camera_fader(const GameCamera *cam)
{
    if (cam) fader_draw_state(cam->fade_mode, cam->fade_a, cam->fade_rgb[0], cam->fade_rgb[1], cam->fade_rgb[2]);
}

/* ClBard::drawUI's fade: a ClFader in state 1 with no colour set (black) */
static void bard_fader(float alpha) { fader_draw_state(1, alpha, 0, 0, 0); }

void play2d_letterbox(void)
{
    Letterbox l;
    l.state = hud.letterbox_state;
    l.left = hud.letterbox_timer;
    l.total = hud.letterbox_time;
    letterbox_draw(&l);
}

void play2d_hud_fader(void)
{
    fader_draw_state(hud.fader_mode, hud.fader_alpha, hud.fader_rgb[0], hud.fader_rgb[1], hud.fader_rgb[2]);
}

void play2d_draw(const GameCamera *cam, int paused, void (*hud_records)(void *ctx), void *ctx)
{
    play2d_camera_fader(cam);
    bard_hooks.fader = bard_fader;
    bard_draw_ui();
    play2d_letterbox();
    if (paused) return;
    if (bard_draw_player_hud() && hud.draw_hud && hud_records) hud_records(ctx);   /* 0xCF450 */
    play2d_hud_fader();                                                           /* (or 0xCC440) */
}
