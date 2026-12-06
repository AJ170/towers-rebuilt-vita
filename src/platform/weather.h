/* Rain and snow (no GL): the falling particles and the rain splashes of the game's ClRain, as the
 * formats session decoded them (docs/formats.md "Rain and snow"; reference implementation
 * tools/formats/rainfx.py on branch claude/formats-d30f07, which tests/weather_check.c matches).
 *
 *   rain (17TOP1, 18HOLE1, 20YARD1): up to 1536 drops, one every 0.0006 s, 30 units/s, spawned
 *     within 60 units of the camera just above the top of the view; every 4th one slanted
 *     (0.1, 0.1, -0.99); each falls until the impact-height grid (DDA walk along its path).
 *     Splashes: 128 kept around the camera (60 x 60), 0.5 s each, 8 / 4 / 1 droplets by
 *     distance, sprayed in straight lines (VU1 microcode 0x30b440, the VU random generator).
 *   snow (02GATE2): 128 drops, 20 units/s, radius 45, at most pi s, swaying sideways, moved
 *     with the camera.
 * The random generator is the game's SfRandf (seed 0x58CD5D1B), shared by splashes and drops in
 * the order the game ticks them (splashes first, then drops). Doubles, like the reference. */
#ifndef LOTR_PLATFORM_WEATHER_H   /* (src/game/world/weather.h is the game's ClRain / ClWind) */
#define LOTR_PLATFORM_WEATHER_H

#include "xbox_world.h"

#define WEATHER_MAX_DROPS 1536
#define WEATHER_MAX_SPLASHES 128

typedef struct { double x, y, z, phase, age; int count; } WxSplash;
typedef struct { double s[3], dir[3], speed, age, life; } WxDrop;

typedef struct {
    const XbRain *grid;
    int snow;                       /* 0 rain, 1 snow */
    int splashes_on;                /* rain: 1 */
    uint32_t seed;
    double t_splash, t_drop;
    WxSplash splash[WEATHER_MAX_SPLASHES]; int splash_count;
    WxDrop drop[WEATHER_MAX_DROPS];  int drop_count;
    int max_drops, tally;
    double V, R, F;                 /* drop speed, spawn radius, tan(fov / 2) */
    double side[3];                 /* snow sway: (0, 0, 1) x (3 x camera axis) */
    double wind[3], wind_strength;  /* rain only (ClWind; zero until the game drives it) */
    /* the values ClRain::initialize sets (weather_init's are the reference's; weather_game.c
       puts the game's own, src/game/world/weather.h, in their place) */
    double drop_interval;           /* +0x838: a new drop every 0.0006 s */
    double splash_interval;         /* +0x858: a new splash every 0.0005 s */
    int max_splashes;               /* +0x850: 128 */
    double straight[3], slant[3];   /* getRainDelta (0, 0, -1); every 4th drop +0x8d0 */
} Weather;

/* Wind (ClWind, tick 0x289b20; tools/formats/cloth.py Wind): phases a, b; a += 0.3 dt,
   b += 0.2 dt x gust; strength m = sin b (negative x 0.2); gust 2 while m > 0.6; the base
   direction (the game: minus the camera's viewing direction) turned about the vertical by
   sin(a) x 0.2 x (1 - m), normalised, x m = the wind vector. */
typedef struct { double a, b, m, gust, base[3], vec[3]; } WxWind;
void wind_init(WxWind *w);
void wind_tick(WxWind *w, double dt);

/* Water drops on the camera lens (ClLenseWater; tools/formats/lensdrops.py Lens): positions in a
   128 x 128 picture laid over the screen. */
#define LENS_MAX 100
typedef struct { double x, y; int size0; double age; } WxLensDrop;
typedef struct {
    double rate, life, xy, fz;      /* drops per lifetime, lifetime 0.6 s, drip stretch 8, forward z >= 0 */
    uint32_t rng, jit;
    WxLensDrop d[LENS_MAX]; int n;
    double t, last, shake;
} WxLens;
void lens_init(WxLens *l, double rate, double forward_z);
void lens_tick(WxLens *l, double dt);
/* The drops' quads now (as lensdrops.py mask(), including its jitter): fn(ctx, x, y, width,
   height, alpha) in pixels of the 128 x 128 picture, y down. */
void lens_quads(WxLens *l, void (*fn)(void *ctx, int x, int y, int w, int h, double a), void *ctx);

/* 0 = ok; -1 = the level has no weather. tan_half_fov: the view's; axis: the camera's horizontal
   viewing direction (for the snow sway; (1, 0, 0) in the reference). */
int  weather_init(Weather *w, const XbRain *grid, double tan_half_fov, const double axis[3]);
/* Advance dt seconds with the camera at P (spawn centre = P); cam_delta moves the snow along. */
void weather_tick(Weather *w, double dt, const double P[3], const double cam_delta[3]);
void weather_tick_splashes(Weather *w, double dt, const double cam[3]);
void weather_tick_drops(Weather *w, double dt, const double P[3], const double centre[3], const double cam_delta[3]);
/* Drop i's position now. */
void weather_drop_pos(const Weather *w, int i, double out[3]);
/* The splash droplets now: calls fn(x, y, z, alpha 0..1) for each. */
void weather_droplets(const Weather *w, void (*fn)(void *ctx, double x, double y, double z, double a), void *ctx);
/* The impact grid's height at (x, y) (cell clamped), and along a path (rainfx.py impact_along). */
double weather_impact(const XbRain *g, double x, double y);
double weather_impact_along(const XbRain *g, const double p[3], const double d[3]);

#endif
