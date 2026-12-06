/* First world renderer (PC OpenGL and vitaGL, the same code): the Xbox level geometry
 * (xbox_world.h) drawn from the game's own vertex buffers, uploaded unchanged (one
 * buffer pair per texture), the batches of one state joined into few draws, with the lighting rule the
 * formats session found: colour = texture(uv) x (light map(uv2) if the batch has one, else the
 * vertex colour); alpha test for render flags 4 / 7 and textures with alpha bits. Leaves outside the view are skipped.
 *
 * This is groundwork: the game's own drawing code (docs/xbox-render-functions.md: 0x45720 /
 * 0x48380) and its shaders (docs/xbox-*-shaders.md) replace these simple shaders when ported.
 */
#ifndef LOTR_WORLD_GL_H
#define LOTR_WORLD_GL_H

#include "xbox_world.h"

typedef struct {
    const XbWorld *world;
    unsigned program;
    int u_mvp, u_tex, u_lm, u_mode;
    int u_fog, u_fogcol, u_eye, wu_fog, wu_fogcol, wu_eye;   /* fog_gl.h */
    unsigned *vbo, *ibo;            /* per texture (0 = none) */
    /* the solid batches in drawing order: by state (texture, light map, render flags), so that
       each state is one stretch of its index buffer. The index buffers are rebuilt at init in that
       order, the strips joined by degenerate triangles; batch_first[b] is batch b's first index
       there (every pass draws from them). */
    uint32_t *batch_first;
    struct WorldGLItem { uint32_t first, count; int leaf; } *item;
    struct WorldGLState { int texture, lightmap, lit, cut; unsigned flags; int first_item, items; } *state;
    int state_count;
    unsigned char *leaf_vis;        /* this frame, per leaf: 0 out of view, 1 in view, 2 its sector is off, 3 the portals hide it */
    /* the level's shader (g->program) cut down to what a batch needs, the same sums: by the fog (0
       none, 1 linear, 2 exponential), the alpha test (without it the Vita's GPU need not shade what
       is covered later) and the light (0 the vertex colours, 1 the light map, 2 with the shade). Made at init for the
       level's own fog, the others when first asked for. */
    struct WorldGLProg { unsigned program; int u_mvp, u_tex, u_lm, u_fog, u_fogcol, u_eye, u_uvoff, u_shade; } prog[3][2][3];
    int shaded;                     /* the level has the swaying shade (xbworld_shade_matrix) */
    float shade[2][3];
    unsigned *tex;                  /* per world texture (surfaces and light maps) */
    unsigned char *cutout;          /* per texture: its format has alpha bits -> alpha test */
    unsigned white;                 /* for batches without a texture */
    /* decals (ClDecalManager): the four textures (tag 1400) and the live ones */
    unsigned decal_tex[4], decal_program;
    int du_mvp, du_tex, du_centre, du_size, du_alpha, du_fog, du_fogcol, du_eye;
    struct WorldGLDecal { float size, pos[3]; int hold, fade, slot, age; } decal[16];
    int decal_count, decals_drawn;
    /* dynamic lights on the level (0x47950): the lit leaves again, additive */
    int lit_leaves, lit_draws;      /* last frame */
    int blend_waiting, blended_drawn;   /* see-through batches (0x47E10) */
    int textures, compressed;
    double upload_s;
    int u_uvoff;
    /* plants, water, sky, clouds (formats session's decoding; built at init) */
    unsigned extra_vbo, extra_ibo;
    struct WorldGLGroup { int texture, kind, wave; unsigned first, count; float scroll[2], ra; } *group;
    int group_count;                /* kind 0 plants (alpha test), 1 water (blended), 2 procedural water */
    /* procedural water: CPU ripple simulation -> slope map (world_gl.c) */
    struct WaterSim *water_sim;     /* NULL when the level has no kind-2 water */
    unsigned water_program, water_nrm;
    int wu_mvp, wu_tex, wu_nrm, wu_sun, wu_uvoff;
    float sun[3];                   /* the world's sun direction (header +0xe0), normalised */
    /* water reflections (0x3d020 + 0x49fd0): the sky mirrored into a 256 x 256 picture, bent
       by the slope map over the water (world_gl.c) */
    unsigned env_program;
    int eu_mvp, eu_nrm, eu_refl, eu_k, eu_ra, refl_ready, env_drawn;
    unsigned sky_tex[6], cloud_tex[8];
    unsigned sky_refl_tex[6];       /* the reflection set (sky faces 6..11 when the level has 12) */
    /* the water's up-and-down wobble (0x495a0 / 0x4b2c0): 7 sets (by the patch's speed number) of
       32 waves, each 0.5 (sin(2 pi phase) + 1), phase += dt x speed */
    float wave_phase[7][32], wave_speed[7][32], wave_z[7][32], wave_t;
    int wave_started;
    /* the water vertices (the first water_nv of the extras): their positions in their own buffer,
       re-uploaded each frame with the wobble - z = the base height + the wave height x the wave
       (its number in wave_z; 7 x 32 = none) */
    unsigned water_vbo;
    int water_nv, water_still, water_up;   /* still: no vertex has a wave; up: uploaded */
    float (*water_box)[5];                 /* per patch: x from, to, y from, to, height (from > to: none) */
    float *water_pos, *water_base, *water_high;
    unsigned char *water_wave;
    unsigned sky_first, cloud_first[8], cloud_count_idx;
    float cloud_scroll[8][2];
    int clouds;
    /* drawn after the level, before plants and water (e.g. props_gl_draw); NULL = none */
    void (*after_level)(void *ctx, const float view_proj[16]);
    /* called before the see-through parts when the level has some in view (21ORTH1's shiny floor: what
       shows in it) */
    int water_worked;               /* world_gl_water_work was called for this frame's water */
    int water_after;                /* 1: the caller draws the water itself (world_gl_water), after the characters: it hides what is in it (0x522E0) */
    float water_mvp[16], water_t;
    void (*reflect)(void *ctx);     /* what the water mirrors besides the sky: drawn into its picture, the viewport set (0x52370) */
    void (*before_blended)(void *ctx, const float view_proj[16]);
    void *after_ctx;
    /* the sectors switched on (the game's ShowSector: world_sector_visibility in
       src/game/world/sectors.h): one byte a sector, 0 = not drawn; NULL = all (a world drawn
       through its portals has no table) */
    const unsigned char *sector_on;
    int sector_on_count;
    /* per frame */
    int draws, leaves_drawn, triangles;
    /* the CPU's microseconds in world_gl_render's parts: the sky, the level, its extra passes
       (see-through, decals, lights), the hook (props), plants and water */
    unsigned us[5];
} WorldGL;

/* Upload the world's buffers and textures, build the shaders. 0 = ok. */
int  world_gl_init(WorldGL *g, const XbWorld *w);
void world_gl_ready(WorldGL *g);    /* the programs some frame would need first made now (glow_gl_ready); the fog is set */
/* Draw with a column-major 4x4 view-projection matrix (world coordinates, Z up). */
void world_gl_draw(WorldGL *g, const float mvp[16]);
void world_gl_free(WorldGL *g);

/* Decals (the game's ClDecalManager, decoded 2026-11-26): dark splat marks laid flat on the
   level - the Lua command SetDecal(object, texture slot 0..3, size, hold, fade) (0xB2520 ->
   0x4E0D0, at most 16), drawn by the level pass's 0x48000. The textures are the bundle's tag-1400
   assets (A8, named 0..3; Isengard, Rohan 1 and Helm's Deep hole carry them). hold / fade in
   the world's tick units (taken as milliseconds). */
void world_gl_decal_textures(WorldGL *g, const uint8_t *bundle, size_t size);
int  world_gl_decal_add(WorldGL *g, int slot, float size, const float pos[3], int hold, int fade);
void world_gl_decals_tick(WorldGL *g, int ms);

/* Free what the levels share for the whole program (the water slope texture and vertex buffer),
   at the end, a few frames before the GL is shut down. */
void world_gl_free_shared(void);

/* 1 (default): the point lights of light_gl_list (torches, the effects' lights) light the level
   too - the game's dynamic-light pass (0x47950): + texture x colour x max(0, 1 - d / range),
   up to three lights per leaf */
extern int world_gl_level_lights;

/* The whole scene from a camera: sky box and cloud layers around it, the level, plants, water.
   t = game time in seconds (water and clouds scroll with it); cloud_far = the mission's far
   clip plane (world_gl_mission_far). */
void world_gl_render(WorldGL *g, const float eye[3], float yaw, float pitch, float fov_deg,
                     float aspect, float znear, float zfar, float t);
void world_gl_water(WorldGL *g);
/* The water's part for the processor (ripples, waves; no OpenGL: on any thread, between world_gl_water_ripple's calls and
   the water's drawing, which does it itself when nobody has): t as world_gl_render's */
void world_gl_water_work(WorldGL *g, float t);
/* The far clip plane of a level (PS2 scaMissionClipPlaneMap 0x36c160, from the formats session):
   800 for 00ISUL1, 400 for 16ROHAN3, else 300. name = the bundle's file name. */
float world_gl_mission_far(const char *name);
/* set before world_gl_init: the far plane the cloud domes are built for */
extern float world_gl_cloud_far;
/* 1: log each step of world_gl_init (debugging) */
extern int world_gl_verbose;
/* the sector the view is in (the camera's, ClGameCameraObj +8): a world with portals is drawn through them from there, as
   ClWorld's draw (0x45430 -> 0x44ac0); -1: everything in view (and always for a world without portals) */
extern int world_gl_view_sector;
/* Procedural water: add a ripple at a world position (the game: characters wading, scripts;
   strength 0.26). */
void world_gl_water_ripple(WorldGL *g, float x, float y, float strength);
/* How far (0 .. 1) one gets from a point towards n others before what is drawn of the level is in the way, the nearest of
 * them; leaves and other cut-outs do not count. */
float world_gl_reach(const WorldGL *g, const float from[3], const float (*to)[3], int n);
/* Is a place (within r to each side) over a patch of water (0x494b0: not over one that falls, kind 1)? *z: its height */
int world_gl_water_over(const WorldGL *g, float x, float y, float r, float *z);
/* The height of the procedural water patch nearest to a place, within `reach`; 0: none. */
int world_gl_water_near(const WorldGL *g, float x, float y, float reach, float *z);
/* The water reflections' picture (the sky mirrored, 256 x 256 off-screen) for this frame: call
   first in the frame, before binding any off-screen target of your own (vitaGL / Vita3K: switching
   targets in the middle of another target's frame and freeing that target later crashed the
   emulator); world_gl_render draws it itself when this was not called. */
void world_gl_reflections(WorldGL *g, float yaw, float pitch, float fov_deg, float aspect, float t);
/* 1 (default): the water's up-and-down wobble */
extern int world_gl_wobble;
/* 1 (default): the reflections on the water of levels with procedural water */
extern int world_gl_water_env;
extern int world_gl_water_sky;       /* 1: the sky in the water's mirror too (off as on the Xbox) */

/* A camera for viewers: eye, yaw (radians, 0 = +X), pitch; perspective (vertical fov
   degrees); writes a column-major view-projection matrix. */
void world_gl_camera(float out[16], const float eye[3], float yaw, float pitch, float fov_deg,
                     float aspect, float znear, float zfar);
/* The same camera's unit vectors: forward, right, up (any may be NULL). */
void world_gl_camera_basis(float yaw, float pitch, float fwd[3], float right[3], float up[3]);

#endif
