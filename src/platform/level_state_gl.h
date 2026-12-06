/* The game's level state that the drawing follows (src/game/world):
 *   - rain / snow and wind: level_weather (weather.h, ClRain / ClWind::initialize at the level's
 *     start) gives the drop count, interval, speed and spawn radius, the splashes, the drops'
 *     directions, the colour, the snow texture and whether the wind blows - the platform's
 *     simulation (weather.c) keeps only what the game leaves to the drawing;
 *   - the sectors switched on and off by the ShowSector script command (sectors.h): the world
 *     drawing skips the leaves of a sector that is off.
 * The game fills both at level_start. Programs that draw a level without running the game
 * (world_view without --play, the Vita test) call level_state_start for the same values.
 */
#ifndef LOTR_LEVEL_STATE_GL_H
#define LOTR_LEVEL_STATE_GL_H

#include "weather_gl.h"
#include "world_gl.h"

/* What level_start does for these two (ClRain / ClWind::initialize, ClWorld's sector table),
   from the level's world asset */
void level_state_start(const XbWorld *w);
/* weather_gl_init with the game's values: -1 when the game's level has no rain or snow */
int  level_state_weather_init(WeatherGL *g, const XbWorld *w, float fov_deg);
/* what the scripts change in the rain or snow (SetRainSpawnRadiusFactor and the others): each frame, before
   weather_gl_update */
void level_state_weather_follow(WeatherGL *g);
/* the marks the scripts burn into the ground (decals.h): each frame, before world_gl_render */
void level_state_decals(WorldGL *g);
/* the world drawing follows the game's sector table (call again after a new level) */
void level_state_sectors(WorldGL *g);

#endif
