/* The game's level state that the drawing follows: see level_state_gl.h. */
#include "level_state_gl.h"
#include "xbox_texture.h"
#include "gfx_gl.h"

#include <string.h>

#include "world/decals.h"
#include "world/level_heap.h"
#include "world/sectors.h"
#include "world/weather.h"

/* the weather buffers the last level_state_start took from the level heap: a program that draws
   level after level without running the game gives them back (unless the heap was reset since) */
static void *held[6];
static size_t held_resets = (size_t)-1;

void level_state_start(const XbWorld *w)
{
    if (level_heap_stats().resets == held_resets)
        for (int i = 0; i < 6; i++) level_heap_free(held[i]);
    weather_level_start(w->data, (uint32_t)w->size);
    world_sectors_load(w->data, (uint32_t)w->size);
    const RainData *r = &level_weather.rain;
    void *now[6] = { r->a_buf, r->b_buf, r->c_buf, r->d_buf, r->e_buf, r->f_buf };
    if (!level_weather.present) memset(now, 0, sizeof now);
    memcpy(held, now, sizeof held);
    held_resets = level_heap_stats().resets;
}

int level_state_weather_init(WeatherGL *g, const XbWorld *w, float fov_deg)
{
    const LevelWeather *lw = &level_weather;
    if (!lw->present) { memset(g, 0, sizeof *g); return -1; }
    if (weather_gl_init(g, w, fov_deg) != 0) return -1;
    const RainData *r = &lw->rain;
    Weather *s = &g->sim;
    int snow = r->kind == 1;
    if (snow != s->snow) {   /* (the same record on both sides: never seen) */
        s->snow = snow;
        s->splashes_on = !snow;
    }
    s->max_drops = r->a_count;
    s->drop_interval = r->drop_interval;
    s->V = r->drop_speed;
    s->R = r->spawn_radius;
    s->max_splashes = r->b_count;
    s->splashes_on = r->b_count > 0;
    s->splash_interval = r->f858 > 0 ? r->f858 : s->splash_interval;
    if (!snow) {
        for (int k = 0; k < 3; k++) {
            s->straight[k] = r->delta[k];
            s->slant[k] = r->offset_dir[k];
        }
    }
    for (int k = 0; k < 3; k++) {
        float c = r->color[k] * 255.0f + 0.5f;
        g->grey[k] = (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c);
    }
    g->wind_on = lw->wind.on != 0;
    if (snow && r->snow_texture >= 0 && r->snow_texture < w->textures &&
        (uint32_t)r->snow_texture != w->rain.snow_texture) {   /* the game's texture number */
        XbTexture t;
        if (xbworld_texture(w, r->snow_texture, &t) == 0) {
            if (g->snow_tex) gfx_gl_texture_free(g->snow_tex);
            g->snow_tex = gfx_gl_texture_xbox(&t, NULL);
        }
    }
    return 0;
}

void level_state_weather_follow(WeatherGL *g)
{
    const RainData *r = &level_weather.rain;
    g->sim.drop_interval = r->drop_interval;
    g->sim.V = r->drop_speed;
    g->sim.R = r->spawn_radius;
    /* the streaks' alpha: the decoded 0.15 (top) and 0.275 (bottom) x the script's factor (the game
       multiplies its start values 0.05 and 0.1 by it) */
    g->alpha_k[0] = r->drop_alpha_top / 0.05f;
    g->alpha_k[1] = r->drop_alpha_bottom / 0.1f;
}

void level_state_decals(WorldGL *g)
{
    g->decal_count = 0;
    for (int i = 0; i < decal_count && i < 16; i++) {
        const Decal *d = &decal[i];
        if (world_gl_decal_add(g, d->slot, d->size, d->pos, d->hold, d->fade) == 0) g->decal[g->decal_count - 1].age = d->age;
    }
}

void level_state_sectors(WorldGL *g)
{
    g->sector_on = world_sector_visibility(&g->sector_on_count);
}
