/* Playing a level: what ClGameModePlay does around CYoGameData (Xbox enter 0x7cad0 / tick
 * 0x7c340, PS2 0x165e60 / 0x164f80) - the parts the port has.
 *
 *   level_connect()            once at start-up: the script commands and the systems' hooks
 *                              (camera, sound, ClPlayer's pad and camera, the level's status)
 *   level_start(bundle)        initAndLoad's resets, parseBFFEntries (world_load_level: the
 *                              objects, their Init, the hero), the deferred messages,
 *                              finishParseBFFEntries, triggerLevelStartCamera, the front end's
 *                              level screen (fe_play_enter)
 *                              (fe_play_enter / fe_level_begin first, fe_level_restore after)
 *   level_frame(pad, ms)       one frame: ClClock, CYoGameData::Update (world_update) unless
 *                              paused, ClSound::tick, then the level screen (fe_play_frame);
 *                              1 = the level is over (level_play.next says where to go)
 *
 * Left out (drawing, films, the HUD, the dev console) are listed in docs/verification.md under
 * "Level loop". The pad is the game's buttons (PBTN_*, player.h) and the front end's (FE_BTN_*).
 */
#ifndef LOTR_LEVEL_H
#define LOTR_LEVEL_H

#include <stdint.h>

#include "bundle.h"
#include "camera/camera.h"
#include "frontend/frontend.h"

typedef struct {
    uint32_t buttons;       /* bit PBTN_x: the game button is held (ClGameConfig's mapping done) */
    uint32_t pad_buttons;   /* bit FE_BTN_x: the pad's own buttons (Start, Back, the d-pad ...) */
    float axis[4];          /* left x, left y, right x, right y: -1 .. 1 (y > 0 = up) */
    uint8_t connected;      /* the pad is plugged in */
} LevelPad;

extern GameCamera level_camera;     /* the player camera (ClPlayer::smpPlayerCamera) */
/* the port's: 1 = the right stick swings the view round the hero (and no longer attacks, as it does on the Xbox). The game's own
 * camera goes on as it is; level_shown is that one turned, what is seen and heard. Without it, or the stick, the same */
extern int level_free_look;
/* the drawing's part in it: how far (0 .. 1) the camera gets from the hero towards a place before a wall is in the way */
extern float (*level_look_reach)(const float from[3], const float to[3]);
extern GameCamera level_shown;
/* a level's loading, step by step: load_mark("what") at the end of each (only the string's address is kept; any more arguments are left
   out), load_marks_log() a line with each step's milliseconds; load_marks_reset() before the first */
void load_mark(const char *what, ...);
void load_marks_reset(void);
void load_marks_log(void);
extern float level_view_from[7];      /* tests: the view from here (its place, what it looks at, fov > 0), to lay pictures beside the original's */
extern FePlay level_play;           /* ClGameModePlay's front-end part */
extern uint32_t level_frames;       /* frames run since level_start */
extern float level_time;            /* ClClock::smTimeSec */
/* script commands by lua_lib index: calls to the ones the port does not have, and all calls */
extern uint32_t level_missing_calls[512], level_command_calls[512];

/* a film the level's scripts asked for (PlayFMV): play it to its end or until it is skipped
 * (may_skip: it has been seen before). NULL: no film, the level goes on at once. */
extern void (*level_film_hook)(const char *name, int may_skip);

/* the picture's width / height (the drawing sets it; 4:3 without one) */
extern float level_view_aspect;
/* what the drawing does for the game on the Xbox (ClSceneRegistration 0x42af0, from the frame's
 * drawing 0x7c340): every object filed in the collision tree whose bounding box the camera sees gets
 * +0x110 bit 15; its next Update reads it (CActor: +0x49c bit 8) and clears it. level_frame does it.
 * Not like the Xbox: the whole view counts, not only what shows through the open doorways (the
 * sectors' clipped views 0x425f0). */
void level_mark_on_screen(void);

/* ClClock (Xbox 0xe3540, statics 0x4b8b80..): the game's own time. Slow (0xe3510): the frame x a multiplier, the cameras and
 * the hero's death view go by the real time; the slow motion cheat: 6 ms a frame. level_clock_scale: the game's time / the
 * real time this frame (the drawing's) */
extern float level_clock_scale;
void level_connect(void);
int level_start(const Bundle *b);   /* 0 = loaded */
int level_frame(const LevelPad *pad, float delta_ms);
/* leaving the level (after level_frame returned 1): what is kept, the ending film's record,
 * then everything the level allocated is freed (world_unload_level) - except when the next
 * screen is the shop or the options (the original keeps the level for those) */
void level_end(void);

#endif
