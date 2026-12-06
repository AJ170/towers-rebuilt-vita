/* Rain and snow on the GPU (PC OpenGL and vitaGL, the same code): the simulation of weather.h
 * drawn after the scene, blended, depth-tested, no depth writes.
 *   rain drops: streaks (GL_LINES) along their direction, grey 0.8, alpha 0.15 (top) to 0.275
 *     (bottom) as decoded; the streak length (0.5 units = one 60 Hz frame of fall) is an estimate.
 *   splash droplets: 2 x 2 pixel squares in the rain colour, alpha 48 - 96 x age (of 128).
 *   snow: camera-facing sprites of about 0.3 units with the level's snow texture.
 *   wind (ClWind): base direction = minus the camera's viewing direction; the rain leans by the
 *     wind vector x 1 (the strength factor is not decoded; 1 is an estimate).
 *   lens drops (ClLenseWater, rain levels): while the wind's strength m > 0.6 the rate is m x 60,
 *     afterwards it falls by 20 a second; each drop shows a blurred copy of the screen behind it
 *     (the game: a 128 x 128 copy; here a 9-tap blur of a full-size copy). */
#ifndef LOTR_WEATHER_GL_H
#define LOTR_WEATHER_GL_H

#include "weather.h"

typedef struct {
    Weather sim;
    unsigned program, vbo, white, snow_tex;
    int u_mvp, u_tex;
    float *verts;                   /* x y z, rgba (4 bytes), u v: 6 floats-worth per vertex */
    int cap, n_lines, n_tris;       /* vertices */
    double last_eye[3];
    int have_last;
    int drawn_drops, drawn_droplets;
    /* wind (blows towards the camera; leans the rain) and, in rain levels during strong gusts,
       water drops on the lens: a blurred copy of the screen inside each drop */
    WxWind wind;
    int wind_on;                    /* ClWind's +0x30 (1) */
    float alpha_k[2];               /* the streaks' top and bottom alpha x this (1) */
    uint8_t grey[3];                /* the rain's colour (ClRain::setColor: 0.8 each) */
    WxLens lens;
    unsigned lens_prog, lens_tex, lens_vbo;
    int lu_tex, lu_px, lens_tw, lens_th, drawn_lens;
    unsigned fbo, fbo_depth;        /* off-screen target while drops are possible */
    int fbo_state, in_fbo;          /* fbo_state: 0 untried, 1 complete, -1 unusable (copy instead) */
} WeatherGL;

/* -1 = the level has no rain or snow (nothing to draw); fov_deg: the view's vertical field. */
int  weather_gl_init(WeatherGL *g, const XbWorld *w, float fov_deg);
/* Advance dt seconds with the camera at eye looking along fwd (unit vector). */
void weather_gl_update(WeatherGL *g, float dt, const float eye[3], const float fwd[3]);
/* Draw: view-projection (column-major), camera right / up unit vectors, and the size of one
   pixel at distance 1 (2 tan(fov / 2) / screen height). */
void weather_gl_draw(WeatherGL *g, const float vp[16], const float eye[3], const float right[3],
                     const float up[3], float pixel_at_1);
/* The same in two steps: the vertices worked out (no OpenGL, like weather_gl_update: on any thread),
   then drawn. */
void weather_gl_build(WeatherGL *g, const float eye[3], const float right[3], const float up[3], float pixel_at_1);
void weather_gl_submit(WeatherGL *g, const float vp[16]);
/* Call before drawing the frame (before gfx_gl_begin_frame): while lens drops are possible the
   frame goes to an off-screen target, which weather_gl_draw_lens then puts on the screen. */
void weather_gl_begin(WeatherGL *g, int width, int height);
/* The lens drops, over everything (call last, before presenting): screen width / height. */
void weather_gl_draw_lens(WeatherGL *g, int width, int height);
void weather_gl_free(WeatherGL *g);

/* Free the vertex buffers every level's weather shares (at the end, before the GL is shut down). */
void weather_gl_free_shared(void);

#endif
