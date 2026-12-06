/* The game program's picture of a level (PC OpenGL and vitaGL, the same code): what the test
 * programs draw (tests/full_scene.c, world_view --play, the Vita test's part 7), but from the
 * running game's own state (src/game) instead of made-up values:
 *   - the level (world_gl, props_gl), its rain / snow, wind and lens drops (level_state_gl:
 *     the game's ClRain / ClWind values) and its sectors (ShowSector), the decals;
 *   - seen from the game's player camera (level_camera: position, look-at point, field of view);
 *   - every character the game has (heroes, enemies, allies: world objects with a figure) where
 *     the game puts it (its matrix), with the animation its figure plays (state 0, and state 1
 *     blended in while a blend runs), lit by the level, with its shadow volume;
 *   - the game's particle effects (ClParticleManager's running systems) with their lights;
 *   - the light glows (the props' glow objects);
 *   - the 2D layer in the Xbox order (play2d_gl.c: the camera fader, the letterbox, the HUD and the
 *     in-game fader), the player's HUD (health bar from the hero's health).
 *   - the instanced background crowds (crowds.c's groups: one pose per group, drawn at each of
 *     its instances);
 *   - the weapons (the game's weaponObj props: on the ground, or in a hand - AttachToBone - where
 *     each frame's bone matrix puts them) and the projectiles (arrows, axes, spears, rocks: the
 *     projectile manager's active ones, with the level's projectile record's models).
 * Not drawn yet (see the report): pickups and other non-character game objects that move (props
 * are drawn where the level file puts them), heat haze and motion
 * blur (both took Vita3K down in the test app), weapon trails, the pause / death menus' own
 * pictures (a plain text stand-in is drawn).
 */
#ifndef LOTR_APP_LEVEL_VIEW_H
#define LOTR_APP_LEVEL_VIEW_H

#include <stddef.h>
#include <stdint.h>

/* Load the drawing side of the level the game has just started (after level_start, from the
   same bundle bytes, which stay alive until level_view_free). 0 = ok. */
int  level_view_load(const uint8_t *bundle, size_t size, const char *file);
/* One frame of the level: dt = seconds since the last frame; the pause / death menus are
   drawn when the front end has them up. */
void level_view_draw(int w, int h, float dt);
void level_view_free(void);
int  level_view_loaded(void);

/* last frame's counts (for the log) */
typedef struct {
    int draws, chars, chars_skipped, chars_culled, shadow_tris, particles, props, props_hidden, lights, weapons, projectiles;
    int crowd, crowd_culled;   /* the instanced crowds' copies drawn / out of the view */
    float fov;
    /* the CPU's milliseconds (the GPU works on behind it): the level with its props and water,
       the characters with their shadows, the particles, everything else (weather, glows, 2D) */
    float ms_world, ms_chars, ms_particles, ms_rest;
    float ms_fx[3];         /* the particles: the list worked out (on another core), waited for, given to the GPU */
    int fx_draws, fx_unseen, fx_systems;
    float ms_shadows;   /* (inside ms_chars) the shadow volumes */
    float ms_pose;      /* (inside ms_chars) the bones' matrices */
    float ms_level[5];  /* (inside ms_world) world_gl.h's us[]: sky, level, its extra passes, props, plants and water */
    int leaves;         /* level leaves in view */
    int trail_verts;    /* the weapon trails' strip */
    int stuck;          /* arrows in bodies */
    int decals;         /* marks on the ground */
    int burning;        /* characters in view burning bit by bit (EnableGradualBurn), with a flame at least */
    int shimmers;       /* characters drawn as a shine only */
    int hazes, glows;   /* heat hazes, light glows */
    int props_broken, ladders, pickups;     /* drawn: damaged, broken or moving props, Helm's Deep's ladders, pickups */
    int mirrored;       /* characters drawn again in a shiny floor */
    uint32_t hud;       /* the parts of the display drawn with something showing: a bit per HUD_ element */
} LevelViewStats;
LevelViewStats level_view_stats(void);
/* the heat haze over fires (docs/renderer.md "Heat haze"); 0: game.txt "no-haze" */
extern int level_view_haze;
/* 1: log each loading step (game.txt "trace") */
extern int level_view_trace;

#endif
