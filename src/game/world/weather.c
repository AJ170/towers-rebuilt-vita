/* The level's rain / snow and wind at the start (see weather.h). */
#include "weather.h"
#include "level_heap.h"

#include <string.h>

LevelWeather level_weather;

static float clamp01(float v)
{
    if (0.0f <= v) return 1.0f < v ? 1.0f : v;
    return 0.0f;
}

void rain_set_drop_alpha_range(float top, float bottom)                       /* 0x4b890 */
{
    level_weather.rain.drop_alpha_top = clamp01(top);
    level_weather.rain.drop_alpha_bottom = clamp01(bottom);
}

void rain_set_4b910(float a, float b)                                        /* 0x4b910 */
{
    RainData *r = &level_weather.rain;
    r->f85c = clamp01(a);
    r->f860 = clamp01(b);
    r->f864 = (float)(((double)r->f860 - r->f85c) / 0.5f);
}

void rain_set_color(float r, float g, float b)                               /* 0x4b9b0 */
{
    level_weather.rain.color[0] = clamp01(r);
    level_weather.rain.color[1] = clamp01(g);
    level_weather.rain.color[2] = clamp01(b);
}

void rain_scale_radius(float k)                                              /* 0x4b810 */
{
    float v = (float)((double)60.0f * k);
    level_weather.rain.spawn_radius = v < 0.0f ? -v : v;
}

void rain_set_rate(float k)                                                  /* 0x4b840 */
{
    if (!(k > 0.0f)) level_weather.rain.drop_interval = 1e+08f;
    else level_weather.rain.drop_interval = (float)(1.0 / ((1.0 / (double)0.0006000000284984708f) * k));
}

void rain_scale_speed(float k) { level_weather.rain.drop_speed = (float)((double)30.0f * k); }

void rain_scale_alpha(float k) { rain_set_drop_alpha_range((float)((double)0.05f * k), (float)((double)0.1f * k)); }

static void *buffer(uint32_t bytes, uint32_t *size)   /* ClMemory::allocate (0xe6b50) */
{
    *size = bytes;
    return level_alloc(bytes);
}

static void v4(float *d, float x, float y, float z, float w) { d[0] = x; d[1] = y; d[2] = z; d[3] = w; }

void rain_initialize(const WorldRain *rec)                                   /* 0x4c260 */
{
    LevelWeather *lw = &level_weather;
    RainData *r = &lw->rain;
    /* hasRain (0x43c00) / hasSnow (0x43c20): a record of kind 0 / 1 */
    lw->present = rec && (rec->kind == 0 || rec->kind == 1);
    if (!lw->present) {
        /* (the Xbox leaves everything as the last level left it, its buffers in a heap that
         * has been reset; the port forgets the buffers) */
        r->a_buf = r->a_next = r->b_buf = r->b_next = r->c_buf = r->c_next = NULL;
        r->d_buf = r->e_buf = r->f_buf = NULL;
        lw->a_bytes = lw->b_bytes = lw->c_bytes = lw->d_bytes = lw->e_bytes = lw->f_bytes = 0;
        return;
    }
    r->kind = rec->kind;                                   /* getRainEffectType 0x43c40 */
    if (r->kind == 0) {          /* rain */
        r->snow_texture = r->snowflake_texture = -1;
        r->a_buf = buffer(0x12000, &lw->a_bytes);
        r->a_count = 0x600;
        r->a_used = 0;
        r->a_next = r->a_buf;
        r->b_buf = buffer(0x1600, &lw->b_bytes);
        r->drop_interval = 0.0006000000284984708f;
        r->b_count = 0x80;
        r->b_used = 0;
        r->drop_speed = 30.0f;
        r->b_next = r->b_buf;
        rain_set_drop_alpha_range(0.05f, 0.1f);
        r->f858 = 0.0005000000237487257f;
        rain_set_4b910(0.125f, 0.0f);
        v4(r->delta, 0.0f, 0.0f, -1.0f, 1.0f);             /* getRainDelta (0x43f40), a record */
        v4(r->offset_dir, 0.1f, 0.1f, -0.9898999929428101f, 1.0f);   /* 0x18d7ec */
        r->spawn_radius = 60.0f;
        r->c_buf = r->c_next = NULL;
        r->c_count = r->c_used = 0;
        lw->c_bytes = 0;
        r->d_buf = buffer(0xc000, &lw->d_bytes);
        r->e_buf = buffer(0x5000, &lw->e_bytes);
        r->f_buf = NULL;
        lw->f_bytes = 0;
    } else {                     /* snow */
        r->snow_texture = rec->tex_a;                      /* getSnowTexture 0x44180 */
        r->snowflake_texture = rec->tex_b;                 /* getSnowflakeTexture 0x441b0 */
        r->a_buf = buffer(0x1800, &lw->a_bytes);
        r->a_count = 0x80;
        r->a_used = 0;
        r->a_next = r->a_buf;
        r->c_buf = buffer(0x1800, &lw->c_bytes);
        r->drop_interval = 0.0006000000284984708f;
        r->c_count = 0x80;
        r->c_used = 0;
        r->drop_speed = 20.0f;
        r->c_next = r->c_buf;
        rain_set_drop_alpha_range(0.05f, 0.1f);
        r->f878 = 0.009999999776482582f;
        r->f87c = 10.0f;
        r->spawn_radius = 45.0f;
        r->b_buf = r->b_next = NULL;
        r->b_count = r->b_used = 0;
        lw->b_bytes = 0;
        r->d_buf = r->e_buf = NULL;
        lw->d_bytes = lw->e_bytes = 0;
        r->f_buf = buffer(0xa00, &lw->f_bytes);
    }
    rain_set_color(0.8f, 0.8f, 0.8f);
    r->f88c = 3.0f;
    r->on = 1;
    r->f8ac = 0;
    v4(r->f8b0, 0.0f, 0.0f, 0.0f, 1.0f);
    v4(r->f8e0, 0.0f, 0.0f, 0.0f, 1.0f);
    lw->delta_time = 0.0f;
    /* (ClDevMenu::addBool "GRAPHICS/Draw Rain or Snow": the debug menu, not ported) */
}

void wind_initialize(void)                                                   /* 0x4d940 */
{
    WindData *w = &level_weather.wind;
    static const float start[12] = { 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 1 };   /* 0x40f9a8.. */
    memcpy(w->w, start, sizeof start);
    w->on = 1;
    w->f9dc = 0.6000000238418579f;
    w->f9e0 = 0.0f;
    w->f9e4 = 0.0f;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

WorldRain world_rain_record(const uint8_t *w, uint32_t size)
{
    WorldRain r = { -1, 0, 0 };
    if (!w || size < 0x100 || memcmp(w, "XBWB", 4) != 0) return r;
    uint32_t off = rd32(w + 0x54);                         /* ClWorld +0x54 */
    if (!off || off > size || size - off < 0x2c) return r;
    r.kind = (int32_t)rd32(w + off + 0x20);
    r.tex_a = (int32_t)rd32(w + off + 0x24);
    r.tex_b = (int32_t)rd32(w + off + 0x28);
    return r;
}

void weather_level_start(const uint8_t *world_asset, uint32_t size)
{
    WorldRain rec = world_rain_record(world_asset, size);
    rain_initialize(rec.kind >= 0 ? &rec : NULL);
    wind_initialize();
}
