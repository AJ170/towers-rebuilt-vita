/* The level's rain / snow and wind state at the level's start (the game side; the drawing is
 * the platform's).
 *
 * ClGameModePlay::enter (Xbox 0x7cad0) after finishParseBFFEntries and
 * preloadLevelStartCinematic: ClRain::initialize (Xbox 0x4c260, PS2 0x283620), ClWind::
 * initialize (0x4d940, PS2 0x28a590), and the mid-game film's name cleared (0x435f90). The
 * PS2 also calls ClFog::setState there; the Xbox does not (its fog is ClFog's script commands
 * and the drawing's own).
 *
 * ClRain reads the world's rain record (world header +0x54, 0 = none; record +0x20 the kind:
 * 0 rain, 1 snow; +0x24 / +0x28 the snow's two textures, indices into the world's texture
 * list). Without a record ClRain::initialize does nothing at all (the last level's values stay;
 * the drawing checks ClWorld::hasRain / hasSnow). The Xbox allocates the drawing's buffers
 * there from the level heap; the port does too (level_alloc, freed with the level) and records
 * their sizes, so that the platform can fill them as it likes.
 *
 * Every word below is at the Xbox address named (RainData = ClRain::smData 0x40f830, WindData
 * = ClWind::smData 0x40f9a8). Names from the PS2 executable's ClRain setters where one writes the
 * word (the PS2's smData has the same layout); the words still named by address are only known
 * from what initialize sets.
 */
#ifndef LOTR_WEATHER_H
#define LOTR_WEATHER_H

#include <stdint.h>

typedef struct RainData {
    int32_t a_count;            /* 0x40f830: drops (rain 0x600, snow 0x80) */
    int32_t a_used;             /* 0x40f834 */
    float drop_interval;        /* 0x40f838: seconds between drops (setDropsPerSecond: 1 / (n x 1666.67));
                                 * rain and snow 0.0006 */
    float drop_speed;           /* 0x40f83c: setDropVelocity (getDefaultDropVelocity 30); snow 20 */
    float drop_alpha_top, drop_alpha_bottom; /* 0x40f840 / 0x40f844: setDropAlphaRange(top, bottom) (0x4b890,
                                 * each clamped to 0..1; wSetRainDropAlphaFactor passes the top first):
                                 * a drop's alpha at its top and bottom end, 0.05 / 0.1 */
    void *a_buf, *a_next;       /* 0x40f848 / 0x40f84c: a_count x 0x30 bytes */
    int32_t b_count;            /* 0x40f850: rain 0x80 (splashes), snow 0 */
    int32_t b_used;             /* 0x40f854 */
    float f858;                 /* rain 0.0005 */
    float f85c, f860, f864;     /* 0x4b910 (clamped): rain 0.125, 0, (f860 - f85c) / 0.5 */
    void *b_buf, *b_next;       /* 0x40f868 / 0x40f86c: rain 0x1600 bytes */
    int32_t c_count;            /* 0x40f870: snow 0x80 */
    int32_t c_used;             /* 0x40f874 */
    float f878, f87c;           /* snow 0.01 / 10 */
    void *c_buf, *c_next;       /* 0x40f880 / 0x40f884: snow 0x1800 bytes */
    float spawn_radius;         /* 0x40f888: setSpawnRadius (getDefaultDropSpawnRadius 60); snow 45 */
    float f88c;                 /* 3 */
    float color[3];             /* 0x40f890: ClRain::setColor 0x4b9b0, 0.8 each (clamped) */
    int32_t on;                 /* 0x40f89c: 1 */
    int32_t kind;               /* 0x40f8a0: getRainEffectType (0 rain, 1 snow) */
    /* 0x40f8a4 / 0x40f8a8: the snow's textures (getSnowTexture 0x44180 / getSnowflakeTexture
     * 0x441b0: pointers into the world's texture list on the Xbox; here the indices, -1 none) */
    int32_t snow_texture, snowflake_texture;
    int32_t f8ac;               /* 0 */
    float f8b0[4];              /* 0, 0, 0, 1 */
    float delta[4];             /* 0x40f8c0: rain only, getRainDelta 0x43f40 = 0, 0, -1, 1 */
    float offset_dir[4];        /* 0x40f8d0: rain only, 0.1, 0.1, -0.9899, 1 */
    float f8e0[4];              /* 0, 0, 0, 1 */
    void *d_buf, *e_buf;        /* 0x40f8f0 / 0x40f8f4: rain 0xc000 / 0x5000 bytes */
    void *f_buf;                /* 0x40f8f8: snow 0xa00 bytes */
} RainData;

typedef struct WindData {       /* ClWind::smData (0x40f9a8, 16 words) */
    float w[12];                /* 0x40f9a8 - 0x40f9d4 */
    int32_t on;                 /* 0x40f9d8: 1 */
    float f9dc, f9e0, f9e4;     /* 0.6, 0, 0 */
} WindData;

typedef struct LevelWeather {
    int present;                /* the world has a rain record (hasRain || hasSnow) */
    float delta_time;           /* ClRain's sDeltaTime (0x40f818) */
    RainData rain;
    WindData wind;
    /* the buffers' sizes in bytes (0: none), for the platform */
    uint32_t a_bytes, b_bytes, c_bytes, d_bytes, e_bytes, f_bytes;
} LevelWeather;

extern LevelWeather level_weather;

/* the world's rain record as the game reads it: kind (-1 = no record), texture indices */
typedef struct { int32_t kind, tex_a, tex_b; } WorldRain;
/* from the world asset (bundle tag 0, "XBWB"; offsets as the file has them) */
WorldRain world_rain_record(const uint8_t *world_asset, uint32_t size);

void rain_initialize(const WorldRain *rec);      /* ClRain::initialize (0x4c260) */
void wind_initialize(void);                      /* ClWind::initialize (0x4d940) */
/* ClRain's setters (each value clamped to 0..1) */
void rain_set_drop_alpha_range(float top, float bottom);
void rain_set_4b910(float a, float b);
void rain_set_color(float r, float g, float b);  /* 0x4b9b0 */

/* the script commands' (the factors are of the rain's start values, also in snow) */
void rain_scale_radius(float k);                 /* 0xb4290: 0x4b810, |60 k| */
void rain_set_rate(float k);                     /* 0xb42e0: 0x4b840, a drop every 0.0006 / k s (k <= 0: none) */
void rain_scale_speed(float k);                  /* 0xb4340: 0x4b880, 30 k */
void rain_scale_alpha(float k);                  /* 0xb4390: 0x4b890, 0.05 k and 0.1 k */

/* the whole start: rain, wind (level.c calls it after finishParseBFFEntries) */
void weather_level_start(const uint8_t *world_asset, uint32_t size);

#endif
