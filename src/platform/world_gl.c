/* First world renderer: see world_gl.h. */
#include "world_gl.h"
#include "fog_gl.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "platform.h"
#include "light_gl.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* Plain GLSL ES 1.00 as vitaGL takes it (docs/xbox-pixel-shaders.md, "vitaGL lessons"). */
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec2 a_uv2;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec2 u_uvoff;\n"
    FOG_VS_DECL
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec2 v_uv2;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    FOG_VS_CALC("a_pos")
    "  v_col = a_col.zyxw;\n"                 /* the bytes are B, G, R, A */
    "  v_uv = a_uv + u_uvoff;\n"
    "  v_uv2 = a_uv2;\n"
    "}\n";

/* the same with the swaying shade's coordinates in v_uv2 (xbworld_shade_matrix) */
static const char *VS_SHADE =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_shade[2];\n"
    FOG_VS_DECL
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec2 v_uv2;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    FOG_VS_CALC("a_pos")
    "  v_col = a_col.zyxw;\n"
    "  v_uv = a_uv;\n"
    "  v_uv2 = vec2(dot(vec3(a_pos.xy, 1.0), u_shade[0]), dot(vec3(a_pos.xy, 1.0), u_shade[1]));\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_lm;\n"
    "uniform vec2 u_mode;\n"                  /* x: 1 = light map; y: 1 = alpha test */
    FOG_FS_DECL
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec2 v_uv2;\n"
    "void main()\n"
    "{\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  vec4 light = v_col;\n"
    "  if (u_mode.x > 0.5)\n"
    "    light = texture2D(u_lm, v_uv2);\n"
    "  if (u_mode.y > 0.5 && u_mode.y < 1.5 && c.a < 0.01)\n"
    "    discard;\n"
    "  vec4 o = vec4(c.rgb * light.rgb, c.a * light.a);\n"
    "  if (u_mode.y > 1.5)\n"
    "    o.a = c.a * 0.675;\n"             /* the see-through batches (0x47E10: c100.w = 0.675) */
    FOG_FS_APPLY("o")
    "  gl_FragColor = o;\n"
    "}\n";

/* the same, one shader a case (world_gl.h, prog): the alpha test, the light and the fog chosen here
   instead of per pixel */
#define FS_CASE(decl, cut, light, fogdecl, fog) \
    "uniform sampler2D u_tex;\n" \
    decl \
    fogdecl \
    "varying vec4 v_col;\n" \
    "varying vec2 v_uv;\n" \
    "varying vec2 v_uv2;\n" \
    "void main()\n" \
    "{\n" \
    "  vec4 c = texture2D(u_tex, v_uv);\n" \
    cut \
    "  vec4 light = " light ";\n" \
    "  vec4 o = vec4(c.rgb * light.rgb, 1.0);\n" \
    fog \
    "  gl_FragColor = o;\n" \
    "}\n"
#define FS_LIGHTS(cut, fogdecl, fog) { \
    FS_CASE("", cut, "v_col", fogdecl, fog), \
    FS_CASE("uniform sampler2D u_lm;\n", cut, "texture2D(u_lm, v_uv2)", fogdecl, fog), \
    FS_CASE("uniform sampler2D u_lm;\n", cut, "v_col * (texture2D(u_lm, v_uv2).a * 2.0)", fogdecl, fog) }
#define FS_FOG(fogdecl, fog) { FS_LIGHTS("", fogdecl, fog), FS_LIGHTS("  if (c.a < 0.01)\n    discard;\n", fogdecl, fog) }
/* (FOG_FS_APPLY with its branches taken; drawn solid: alpha = what the fog leaves, for the shadows) */
#define FOG_RATIO "  float fr = min(u_fog.y / max(v_fogd, 0.001), 1.0);\n"
static const char *const FS_CASES[3][2][3] = {
    FS_FOG("", ""),
    FS_FOG(FOG_FS_DECL, FOG_RATIO "  o.a = min(fr / u_fog.z, 1.0);\n  o.rgb = mix(u_fogcol, o.rgb, o.a);\n"),
    FS_FOG(FOG_FS_DECL, FOG_RATIO "  o.a = exp((fr - 1.0) * u_fog.z);\n  o.rgb = mix(u_fogcol, o.rgb, o.a);\n"),
};

static struct WorldGLProg *world_prog(WorldGL *g, int fog, int cut, int lm)
{
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", "a_uv2", NULL };
    struct WorldGLProg *P = &g->prog[fog][cut][lm];
    if (P->program) return P;
    P->program = gl_api_program_shared(lm == 2 ? VS_SHADE : VS, FS_CASES[fog][cut][lm], attribs, lm == 2 ? "world (with the shade)" : "world (one case)");
    P->u_mvp = glGetUniformLocation(P->program, "u_mvp");
    P->u_tex = glGetUniformLocation(P->program, "u_tex");
    P->u_lm = lm ? glGetUniformLocation(P->program, "u_lm") : -1;
    P->u_fog = fog ? glGetUniformLocation(P->program, "u_fog") : -1;
    P->u_fogcol = fog ? glGetUniformLocation(P->program, "u_fogcol") : -1;
    P->u_eye = glGetUniformLocation(P->program, "u_eye");
    P->u_uvoff = lm == 2 ? -1 : glGetUniformLocation(P->program, "u_uvoff");
    P->u_shade = lm == 2 ? glGetUniformLocation(P->program, "u_shade") : -1;
    return P;
}

/* the fog this frame, as prog's first index */
static int fog_case(void)
{
    return fog_gl.on && fog_gl_enabled && fog_gl.density > 0 ? fog_gl.func == 0 ? 1 : 2 : 0;
}

static struct WorldGLProg *world_prog_use(WorldGL *g, int fog, int cut, int lm, const float mvp[16])
{
    struct WorldGLProg *P = world_prog(g, fog, cut, lm);
    glUseProgram(P->program);
    if (fog) fog_gl_uniforms(P->u_fog, P->u_fogcol, P->u_eye, 1);
    glUniformMatrix4fv(P->u_mvp, 1, GL_FALSE, mvp);
    glUniform1i(P->u_tex, 0);
    if (lm) glUniform1i(P->u_lm, 1);
    if (lm == 2) glUniform3fv(P->u_shade, 2, g->shade[0]);
    else glUniform2f(P->u_uvoff, 0, 0);
    return P;
}

/* ---- plants, water, sky, clouds ------------------------------------------------------ */

float world_gl_cloud_far = 300.0f;

typedef struct { float x, y, z; uint8_t b, g, r, a; float u, v, u2, v2; } XV;   /* the world's layout */

static uint8_t to_byte(float f) { return (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : f * 255.0f + 0.5f); }

static void xv(XV *o, const float p[3], float u, float v, const float rgba[4])
{
    o->x = p[0]; o->y = p[1]; o->z = p[2];
    o->r = to_byte(rgba[0]); o->g = to_byte(rgba[1]); o->b = to_byte(rgba[2]); o->a = to_byte(rgba[3]);
    o->u = u; o->v = v; o->u2 = o->v2 = 0;
}

/* the game's sine of degrees, exact at 0 / 90 / 180 / 270 (formats session) */
static float sin_deg(float d)
{
    float m = fmodf(d, 360.0f);
    if (m < 0) m += 360.0f;
    if (m == 0.0f || m == 180.0f) return 0.0f;
    if (m == 90.0f) return 1.0f;
    if (m == 270.0f) return -1.0f;
    return sinf(m * 3.14159265f / 180.0f);
}

static const float WATER_SPEEDS[7] = { 0.0f, 0.2f, 0.4f, 0.8f, 1.6f, 0.067f, 0.033f };   /* sWaterSpeeds 0x377e30 */

/* Sky box (PS2 ClSkyDome 0x245720, tables 0x35e160 / 0x35e1b0 / 0x35e110, as world.py sky_faces):
   a template square at y = +10000 over x, z in [-10000, 10000], per face scaled, moved, rotated. */
static void sky_face(int i, float out[4][3], float uv[4][2])
{
    static const float SC[6][3] = { {1,1,1}, {1,1,1}, {1,1,.5f}, {1,1,.5f}, {1,1,.5f}, {1,1,.5f} };
    static const float TR[6][3] = { {0,-5000,0}, {0,-5000,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0} };
    const float P = 3.14159265f;
    const float RO[6][3] = { {P/2,0,P}, {-P/2,0,0}, {0,0,P/2}, {0,0,-P/2}, {0,0,P}, {0,0,0} };
    float sa = sinf(RO[i][0]), ca = cosf(RO[i][0]), sb = sinf(RO[i][1]), cb = cosf(RO[i][1]);
    float sc = sinf(RO[i][2]), cc = cosf(RO[i][2]);
    float r[3][3] = { { cb * cc, cb * sc, -sb },
                      { sb * cc * sa - ca * sc, ca * cc + sc * sa * sb, cb * sa },
                      { sa * sc + sb * ca * cc, sc * ca * sb - cc * sa, ca * cb } };
    static const float XZ[4][2] = { {-10000,-10000}, {10000,-10000}, {-10000,10000}, {10000,10000} };
    for (int k = 0; k < 4; k++) {
        float x = XZ[k][0], z = XZ[k][1];
        float p[3] = { x * SC[i][0] + TR[i][0], 10000 * SC[i][1] + TR[i][1], z * SC[i][2] + TR[i][2] };
        for (int j = 0; j < 3; j++) out[k][j] = p[0] * r[0][j] + p[1] * r[1][j] + p[2] * r[2][j];
        uv[k][0] = (10000 - x) / 20000;
        uv[k][1] = 1.0f - (z + 10000) / 20000;   /* Xbox sky images are upside down vs the PS2 */
    }
}


/* ---- Xbox procedural water (kind 2): ripple simulation + bent texture lookup ---------------
 * The Xbox runs it on the GPU (docs/formats.md "Xbox procedural water": simulation 0x4ac00 /
 * 0x4ae00 / 0x4afc0 with pixel shaders 10 / 11 / 12, drawn by 0x49c88 with pixel shader 13).
 * Here the same steps on the CPU (128 x 128 is small):
 *   L  = the 4 neighbours 0.85 texel off along the diagonals - 4 h + 0.169 (0.5 - h)     (pixel shaders 10, 11)
 *   v' = v + 0.102 L,   h' = 0.98 (h + 0.102 (2 v' - 1))                                 (11)
 *   slope map: x / y height differences into red / green   (pixel shader 11)
 *   draw (0x49810 with vertex shader 49 / pixel shader 13, decoded 2026-11-25): a lighting
 *   lookup, not a bent texture - per vertex the half vector H = normalize(normalize(camera -
 *   vertex) + sun) (c135 = the camera position, c139 = the world's sun direction, header +0xe0,
 *   normalised: 0x43fd0); per pixel the slope map's normal n (signed) gives s = H . n and
 *   t = c140 . n = 0 (c140 is zero); the patch texture - in every Xbox level a 128 x 128 ramp,
 *   white at u = 0 to black at u = 1 - is read at (s, t), clamped; colour = ramp x vertex
 *   colour, alpha = vertex alpha. So the water darkens where it faces the half vector and stays
 *   bright at glancing angles, and the ripples' slopes shift that.
 * One texel = 0.5 world units, the maps tile every 64 units (UV = world x, y / 64).
 * A drop (0x4a470 -> 0x4a570) is added to the speed v: two cones in a square of 16 x strength texels (2 units for the
 * 0.26 of somebody wading). This file's slope map holds 4 x the height differences, of
 * the opposite sign to the Xbox's: the shader takes -0.25 of them. */
#define WSIM 128
#define WSIM_RATE 30.0f                    /* steps a second (the Xbox: one a frame, of 30) */

static float rdf_le(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

static const char *WATER_VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec2 a_uv2;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_sun;\n"
    FOG_VS_DECL
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_h;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    FOG_VS_CALC("a_pos")
    "  v_col = a_col.zyxw;\n"
    "  v_uv = a_uv;\n"
    "  v_h = normalize(u_sun - normalize(a_pos - u_eye));\n"       /* (not u_eye - a_pos: the Vita's compiler took the fog's a_pos - u_eye for it) */
    "}\n";

static const char *WATER_FS =
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_nrm;\n"
    FOG_FS_DECL
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_h;\n"
    "void main()\n"
    "{\n"
    "  vec3 n = texture2D(u_nrm, v_uv).rgb * 2.0 - 1.0;\n"
    "  n.xy *= -0.25;\n"
    "  float s = dot(v_h, n);\n"
    "  vec4 c = texture2D(u_tex, vec2(s, 0.0));\n"
    "  vec4 o = vec4(c.rgb * v_col.rgb, v_col.a);\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = o;\n"
    "}\n";

/* Water reflections (0x4b570 with reflections on: 0x40e910 = 0x3a31d4 && 0x40e950; labels
 * "WORLD WATER/Reflections" / "Environment" / "Perturbation"; decoded 2026-11-25):
 *   1. 0x49250: render target = a 256 x 256 picture (surface 0x40e578, depth 0x40bc04),
 *      viewport 256 x 256; 0x49640 marks the water patches in it (colour and alpha 0);
 *   2. 0x3d020(1): the sky drawn into it mirrored - the camera matrix with z scaled by -1 and
 *      moved by 2 x the camera height, i.e. upside down about the camera's own height - blended
 *      by the picture's alpha (src 1 - dst alpha, dst dst alpha: only where the water was marked);
 *   3. 0x49fd0(0.5, 0, 1): every water patch again (vertex shader 45, pixel shader 14): the slope
 *      map at world xy / 64 (wrapping) bends the lookup into the picture (clamped) by texm3x2 dot
 *      products, s = 0.67 n.x + n.z x screen x / 640, t = 0.67 n.y + n.z x screen y / 480
 *      (c135 / c136 / c137; 0.67 = 0x18d748); colour = picture, alpha = the patch's alpha
 *      (its word +0xa / 256), blended.
 * That sky (2 and 3) is off on the Xbox as it starts ("Environment", 0x40e950): pictures of 02GATE2 show the characters alone,
 * half as strong as the water under them - 0x50b40 draws who is in the water into the picture too, upside down about its
 * height, and 0x49fd0(0.5, alpha test, 0) lays that over it. So here, with world_gl_water_sky = 1 for the sky as well.
 * Only while the level has procedural water (0x40e94c > 0, read as the procedural patches'
 * count). Here: the sky box and clouds drawn mirrored into a 256 x 256 off-screen picture
 * (cleared, not marked: the pass only looks it up on the water), then the water drawn again
 * with it, alpha = the patch's vertex alpha. Not ported: the per-vertex height wobble (c102 /
 * c103+: v1.z picks a row of a table the game fills each frame). With reflections off the game
 * calls 0x49fd0 too (0.5, alpha test) but the picture then holds only the marked water (alpha
 * 0), so that pass is all but invisible: not drawn here.
 * The slope map here is this file's CPU one: its slopes are 4 x the height differences and of
 * the opposite sign to the Xbox's, so the shader takes -0.25 x 0.67 of them. */
int world_gl_water_env = 1, world_gl_water_sky;
#define REFL_SIZE 512          /* (256 for the Xbox's 640 x 480) */

static const char *ENV_VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec2 a_uv2;\n"
    "uniform mat4 u_mvp;\n"
    "varying vec4 v_clip;\n"
    "varying vec2 v_nuv;\n"
    "varying float v_a;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "  v_clip = gl_Position;\n"
    "  v_nuv = a_pos.xy * 0.015625;\n"
    "  v_a = a_col.w;\n"
    "}\n";

static const char *ENV_FS =
    "uniform sampler2D u_nrm;\n"
    "uniform sampler2D u_refl;\n"
    "uniform float u_k;\n"
    "uniform float u_ra;\n"
    "varying vec4 v_clip;\n"
    "varying vec2 v_nuv;\n"
    "varying float v_a;\n"
    "void main()\n"
    "{\n"
    "  vec3 n = texture2D(u_nrm, v_nuv).rgb * 2.0 - 1.0;\n"
    "  vec2 scr = v_clip.xy / v_clip.w * 0.5 + 0.5;\n"
    "  vec2 uv = scr * n.z + vec2(1.0, -1.0) * n.xy * u_k;\n"   /* the Xbox's screen t runs down */
    "  vec4 c = texture2D(u_refl, uv);\n"
    "  if (c.a < 0.02)\n"
    "    discard;\n"
    "  gl_FragColor = vec4(c.rgb, min(c.a * 8.0, 1.0) * u_ra);\n"       /* (the characters' alpha: what the fog leaves) */
    "}\n";

/* the reflection picture: one for the whole program, never freed (in Vita3K, freeing an
   off-screen target with a level and loading the next level crashed the emulator) */
static unsigned refl_fbo, refl_tex;
static int refl_state;                   /* 0 untried, 1 ready, -1 unusable */

static int refl_target(void)
{
    if (refl_state) return refl_state > 0;
    glGenTextures(1, &refl_tex);
    glBindTexture(GL_TEXTURE_2D, refl_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, REFL_SIZE, REFL_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);
    GLint prev = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glGenFramebuffers(1, &refl_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, refl_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, refl_tex, 0);
    GLuint depth = 0;                        /* (for the characters in it) */
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, REFL_SIZE, REFL_SIZE);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    refl_state = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? 1 : -1;
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    return refl_state > 0;
}

struct WaterSim {
    float h[2][WSIM * WSIM], v[WSIM * WSIM];        /* heights (now / next), speeds; 0.5 = still */
    int cur, fresh;                                 /* (fresh: rgba not given to OpenGL yet) */
    float t_last;
    uint8_t rgba[WSIM * WSIM * 4];
};

static unsigned water_nrm_all;   /* the water slope texture, kept for the whole program */
static unsigned water_vbo_all;   /* the water's vertex buffer, the same */

/* a drop at a world position (0x4a470: texel = frac(x / 64) x 128), wrapping at the tile's edges */
void world_gl_water_ripple(WorldGL *g, float x, float y, float strength)
{
    struct WaterSim *s = g->water_sim;
    if (!s || !(strength > 0.0f) || strength > 4.0f) return;
    float fx = (x / 64.0f - floorf(x / 64.0f)) * WSIM, fy = (y / 64.0f - floorf(y / 64.0f)) * WSIM;
    float half = 8.0f * strength;                    /* (texels; the picture of it is 16 x 16) */
    for (int iy = (int)floorf(fy - half); iy <= (int)ceilf(fy + half); iy++)
        for (int ix = (int)floorf(fx - half); ix <= (int)ceilf(fx + half); ix++) {
            float dx = ((float)ix + 0.5f - fx) / strength, dy = ((float)iy + 0.5f - fy) / strength, d = dx * dx + dy * dy, a = 0;
            if (d < 64.0f) a += (1.0f - d / 64.0f) * 0.1f;
            if (d < 16.0f) a += (1.0f - d / 16.0f) * 0.1f;
            float *v = &s->v[(iy & (WSIM - 1)) * WSIM + (ix & (WSIM - 1))];
            /* (the Xbox adds it. Drops on one spot frame after frame then dig a bowl, as with somebody who treads there at 60 a
               second; so here a drop only brings the speed up to its own) */
            if (*v < 0.5f + a) *v = 0.5f + a;
        }
}

/* 0.85 texel off along both: the corner x 0.7225, the sides x 0.1275 each, the middle x 0.0225 */
#define WS_CORNER 0.7225f
#define WS_SIDE 0.255f
#define WS_MIDDLE (0.09f - 4.0f - 0.169f)
static void water_sim_step(struct WaterSim *s)
{
    const float *h = s->h[s->cur];
    float *o = s->h[s->cur ^ 1];
    for (int y = 0; y < WSIM; y++) {
        const float *hc = h + y * WSIM, *hu = h + ((y + 1) & (WSIM - 1)) * WSIM, *hd = h + ((y - 1) & (WSIM - 1)) * WSIM;
        float *oc = o + y * WSIM, *v = s->v + y * WSIM;
        int x = 0;
#ifdef __ARM_NEON
        /* columns 1 to 124 four at a time (the same sums); 0 and 125 to 127 below */
        const float32x4_t vzero = vdupq_n_f32(0.0f), vone = vdupq_n_f32(1.0f), vpull = vdupq_n_f32(0.102f * 0.169f * 0.5f);
        for (int k = 1; k + 4 <= WSIM - 1; k += 4) {
            float32x4_t c = vld1q_f32(hc + k);
            float32x4_t corner = vaddq_f32(vaddq_f32(vld1q_f32(hu + k + 1), vld1q_f32(hu + k - 1)),
                                           vaddq_f32(vld1q_f32(hd + k + 1), vld1q_f32(hd + k - 1)));
            float32x4_t side = vaddq_f32(vaddq_f32(vld1q_f32(hu + k), vld1q_f32(hd + k)),
                                         vaddq_f32(vld1q_f32(hc + k + 1), vld1q_f32(hc + k - 1)));
            float32x4_t n = vaddq_f32(vld1q_f32(v + k), vpull);
            n = vmlaq_n_f32(n, corner, 0.102f * WS_CORNER);
            n = vmlaq_n_f32(n, side, 0.102f * WS_SIDE);
            n = vmlaq_n_f32(n, c, 0.102f * WS_MIDDLE);
            n = vminq_f32(vmaxq_f32(n, vzero), vone);
            vst1q_f32(v + k, n);
            float32x4_t m = vmlaq_n_f32(vsubq_f32(c, vdupq_n_f32(0.102f)), n, 0.204f);
            vst1q_f32(oc + k, vminq_f32(vmaxq_f32(vmulq_n_f32(m, 0.98f), vzero), vone));
        }
#endif
        for (; x < WSIM; x++) {
#ifdef __ARM_NEON
            if (x == 1) x = 1 + (WSIM - 2) / 4 * 4;
#endif
            int xr = (x + 1) & (WSIM - 1), xl = (x - 1) & (WSIM - 1);
            float L = WS_CORNER * (hu[xr] + hu[xl] + hd[xr] + hd[xl]) + WS_SIDE * (hu[x] + hd[x] + hc[xr] + hc[xl]) + WS_MIDDLE * hc[x] + 0.169f * 0.5f;
            float n = v[x] + 0.102f * L;
            v[x] = n = n < 0.0f ? 0.0f : n > 1.0f ? 1.0f : n;
            float m = 0.98f * (hc[x] + 0.102f * (2.0f * n - 1.0f));
            oc[x] = m < 0.0f ? 0.0f : m > 1.0f ? 1.0f : m;
        }
    }
    s->cur ^= 1;
}

static void water_sim_normals(struct WaterSim *s)
{
    const float *h = s->h[s->cur];
    for (int y = 0; y < WSIM; y++) {
#ifdef __ARM_NEON
        const float *hc = h + y * WSIM, *hu = h + ((y + 1) & (WSIM - 1)) * WSIM, *hd = h + ((y - 1) & (WSIM - 1)) * WSIM;
        uint32_t *out = (uint32_t *)(void *)(s->rgba + 4 * y * WSIM);
        const float32x4_t k4 = vdupq_n_f32(4.0f * 255.0f), kh = vdupq_n_f32(0.5f * 255.0f), top = vdupq_n_f32(255.0f);
        for (int k = 1; k + 4 <= WSIM - 1; k += 4) {   /* (the conversion takes a negative to 0) */
            uint32x4_t r = vcvtq_u32_f32(vminq_f32(vmlaq_f32(kh, vsubq_f32(vld1q_f32(hc + k + 1), vld1q_f32(hc + k - 1)), k4), top));
            uint32x4_t gr = vcvtq_u32_f32(vminq_f32(vmlaq_f32(kh, vsubq_f32(vld1q_f32(hu + k), vld1q_f32(hd + k)), k4), top));
            vst1q_u32(out + k, vorrq_u32(vorrq_u32(r, vshlq_n_u32(gr, 8)), vdupq_n_u32(0xffff0000u)));
        }
#endif
        for (int x = 0; x < WSIM; x++) {
#ifdef __ARM_NEON
            if (x == 1) x = 1 + (WSIM - 2) / 4 * 4;
#endif
            float dx = h[y * WSIM + ((x + 1) & (WSIM - 1))] - h[y * WSIM + ((x - 1) & (WSIM - 1))];
            float dy = h[((y + 1) & (WSIM - 1)) * WSIM + x] - h[((y - 1) & (WSIM - 1)) * WSIM + x];
            uint8_t *p = s->rgba + 4 * (y * WSIM + x);
            float r = 0.5f + dx * 4.0f, gg = 0.5f + dy * 4.0f;
            p[0] = (uint8_t)(r < 0 ? 0 : r > 1 ? 255 : r * 255.0f);
            p[1] = (uint8_t)(gg < 0 ? 0 : gg > 1 ? 255 : gg * 255.0f);
            p[2] = 255; p[3] = 255;
        }
    }
}

static void water_init(WorldGL *g)
{
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", "a_uv2", NULL };
    int any = 0;
    for (int i = 0; i < g->group_count; i++) any |= g->group[i].kind == 2;
    g->water_program = gl_api_program_shared(WATER_VS, WATER_FS, attribs, "procedural water");
    if (!any || !g->water_program) return;
    g->wu_mvp = glGetUniformLocation(g->water_program, "u_mvp");
    g->wu_tex = glGetUniformLocation(g->water_program, "u_tex");
    g->wu_nrm = glGetUniformLocation(g->water_program, "u_nrm");
    g->wu_sun = glGetUniformLocation(g->water_program, "u_sun");
    /* the sun: world header +0xe0, normalised (0x43fd0 reads it; 0x49810 normalises it) */
    float sl = 0;
    for (int k = 0; k < 3; k++) { g->sun[k] = rdf_le(g->world->data + 0xe0 + 4 * k); sl += g->sun[k] * g->sun[k]; }
    if (sl > 0) { sl = sqrtf(sl); for (int k = 0; k < 3; k++) g->sun[k] /= sl; } else { g->sun[2] = 1; }
    g->wu_uvoff = glGetUniformLocation(g->water_program, "u_uvoff");
    g->wu_fog = glGetUniformLocation(g->water_program, "u_fog");
    g->wu_fogcol = glGetUniformLocation(g->water_program, "u_fogcol");
    g->wu_eye = glGetUniformLocation(g->water_program, "u_eye");
    struct WaterSim *s = calloc(1, sizeof *s);
    for (int i = 0; i < WSIM * WSIM; i++) s->h[0][i] = s->h[1][i] = s->v[i] = 0.5f;   /* 0x80 = flat */
    s->t_last = -1.0f;
    g->water_sim = s;
    g->env_program = gl_api_program_shared(ENV_VS, ENV_FS, attribs, "water reflections");
    if (g->env_program) {
        g->eu_mvp = glGetUniformLocation(g->env_program, "u_mvp");
        g->eu_nrm = glGetUniformLocation(g->env_program, "u_nrm");
        g->eu_refl = glGetUniformLocation(g->env_program, "u_refl");
        g->eu_k = glGetUniformLocation(g->env_program, "u_k");
        g->eu_ra = glGetUniformLocation(g->env_program, "u_ra");
    }
    /* init 0x4b1b0: four ripples of strength 0.26 */
    world_gl_water_ripple(g, 0, 0, 0.26f);
    world_gl_water_ripple(g, 32, 0, 0.26f);
    world_gl_water_ripple(g, 0, 32, 0.26f);
    world_gl_water_ripple(g, 32, 32, 0.26f);
    water_sim_normals(s);
    /* one slope texture for the whole program, shared by the levels with procedural water: it is
       rewritten every frame, and deleting it with its level was followed by Vita3K going down
       during the next level change (after 02GATE2, about 1 run in 3), like the off-screen
       targets before */
    if (!water_nrm_all) {
        glGenTextures(1, &water_nrm_all);
        glBindTexture(GL_TEXTURE_2D, water_nrm_all);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, WSIM, WSIM, 0, GL_RGBA, GL_UNSIGNED_BYTE, s->rgba);
    } else {
        glBindTexture(GL_TEXTURE_2D, water_nrm_all);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WSIM, WSIM, GL_RGBA, GL_UNSIGNED_BYTE, s->rgba);
    }
    g->water_nrm = water_nrm_all;
    glBindTexture(GL_TEXTURE_2D, 0);
}

/* advance to game time t: fixed steps (no OpenGL: see world_gl_water_work) */
static void water_update(WorldGL *g, float t)
{
    struct WaterSim *s = g->water_sim;
    if (!s) return;
    if (s->t_last < 0 || t < s->t_last) s->t_last = t;
    int steps = (int)((t - s->t_last) * WSIM_RATE);
    if (steps <= 0) return;
    s->t_last += (float)steps / WSIM_RATE;
    if (steps > 4) steps = 4;                       /* the game caps a frame at 0.1 s */
    for (int i = 0; i < steps; i++) water_sim_step(s);
    water_sim_normals(s);
    s->fresh = 1;
}
static void water_update_texture(WorldGL *g)
{
    struct WaterSim *s = g->water_sim;
    if (!s || !s->fresh) return;
    s->fresh = 0;
    glBindTexture(GL_TEXTURE_2D, g->water_nrm);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WSIM, WSIM, GL_RGBA, GL_UNSIGNED_BYTE, s->rgba);
}


/* a water patch's colour as 0x49810 sets it (c100): colour byte 0 / 1 / 2 = red / green / blue,
   each / 128 x the sun colour (world header +0xd0, 0x44010); alpha = alpha byte / 128.
   second = 1: the second texture's colour (0x49d60) */
static void water_colour(const XbWorld *w, const XbWater *P, float rgba[4], int second)
{
    for (int k = 0; k < 3; k++) {
        float sun = 1.0f;
        if (!second) memcpy(&sun, w->data + 0xd0 + 4 * k, 4);
        rgba[k] = (float)((P->colour_raw >> (8 * k)) & 255) / 128.0f * sun;
    }
    /* the second texture (0x49d60): the colour bytes alone, alpha = byte +0x9 / 128 */
    rgba[3] = (float)(second ? P->alpha2_byte : P->alpha_byte) / 128.0f;
}

/* a face of the sky box: not tiled, or its far edge's colour shows along the near one (lines where the faces meet) */
static unsigned sky_texture(const XbTexture *t)
{
    unsigned id = gfx_gl_texture_xbox(t, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return id;
}

static void build_extras(WorldGL *g, const XbWorld *w)
{
    int nq2 = 0;                            /* water patches with a second texture (0x49d60) */
    for (int i = 0; i < w->water_count; i++) nq2 += w->water[i].texture2 >= 0;
    int nq = w->plant_count + w->water_count + nq2;
    int ncl = w->cloud_count, n = 16;
    size_t mesh_v = 0, mesh_i = 0;          /* water patches' own meshes */
    for (int i = 0; i < w->water_count; i++)
        if (w->water[i].nverts) {
            size_t c = w->water[i].texture2 >= 0 ? 2 : 1;
            mesh_v += c * (size_t)w->water[i].nverts; mesh_i += c * 3u * (size_t)(w->water[i].nverts - 2);
        }
    size_t nv = (size_t)nq * 4 + mesh_v + 24 + (size_t)ncl * (n + 1) * (n + 1);
    size_t ni = (size_t)nq * 6 + mesh_i + 36 + (size_t)ncl * n * n * 6;
    XV *v = calloc(nv, sizeof *v);
    uint16_t *ix = calloc(ni, sizeof *ix);
    /* plants and water: one quad each, grouped by (kind, texture, scroll) into index ranges.
       Quads are sorted by group first, so every group is one draw. */
    typedef struct { int kind, texture, src, wave; float scroll[2], ra; } Q;
    Q *q = calloc((size_t)nq + 1, sizeof *q);
    int k = 0;
    for (int i = 0; i < w->plant_count; i++, k++) { q[k].kind = 0; q[k].texture = w->plant[i].texture; q[k].src = i; }
    for (int i = 0; i < w->water_count; i++, k++) {
        const XbWater *P = &w->water[i];
        q[k].kind = P->kind == 2 ? 2 : 1; q[k].texture = P->texture; q[k].src = i;
        q[k].wave = P->speed >= 0 && P->speed < 7 ? P->speed : 0;   /* the wave set (0x40e9c8 + speed x 0x200) */
        q[k].ra = (float)P->refl_alpha_word / 256.0f;                   /* the reflections' alpha (0x49fd0) */
        if (P->kind != 2) {
            float sp = P->speed >= 0 && P->speed < 7 ? WATER_SPEEDS[P->speed] : 0.0f;
            q[k].scroll[0] = -sin_deg(P->rotation_deg) * sp;
            q[k].scroll[1] = -sin_deg(P->rotation_deg + 90.0f) * sp;
        }
    }
    /* kind 3: the second texture of a patch, drawn again over it (0x4a420 lists the patch under
       its second texture with the flag 1; 0x49d60 draws those) */
    for (int i = 0; i < w->water_count; i++) {
        const XbWater *P = &w->water[i];
        if (P->texture2 < 0) continue;
        q[k].kind = 3; q[k].texture = P->texture2; q[k].src = i;
        q[k].wave = P->speed >= 0 && P->speed < 7 ? P->speed : 0;
        k++;
    }
    /* stable order: kind, texture, then scroll (insertion sort keeps it simple for these sizes) */
    for (int i = 1; i < nq; i++) {
        Q t = q[i];
        int j = i - 1;
        while (j >= 0 && (q[j].kind > t.kind || (q[j].kind == t.kind && (q[j].texture > t.texture ||
               (q[j].texture == t.texture && (q[j].wave > t.wave || (q[j].wave == t.wave &&
                (q[j].ra > t.ra || (q[j].ra == t.ra && q[j].scroll[0] > t.scroll[0]) ||
                 (q[j].scroll[0] == t.scroll[0] && q[j].scroll[1] > t.scroll[1]))))))))) { q[j + 1] = q[j]; j--; }
        q[j + 1] = t;
    }
    g->group = calloc((size_t)nq + 1, sizeof *g->group);
    /* the water's vertices come first (0 .. W-1: their own buffer, moved each frame), then the
       plants, sky and clouds */
    unsigned W = 0;
    for (int i = 0; i < w->water_count; i++)
        W += (w->water[i].nverts ? (unsigned)w->water[i].nverts : 4u) * (w->water[i].texture2 >= 0 ? 2u : 1u);
    if (W > 30000) W = 30000;
    unsigned vi = W, vw = 0, ii = 0;
    unsigned char *wset = calloc(W + 1, 1);
    for (int i = 0; i < nq; i++) {
        struct WorldGLGroup *G = g->group_count ? &g->group[g->group_count - 1] : NULL;
        if (!G || G->kind != q[i].kind || G->texture != q[i].texture || G->wave != q[i].wave || G->ra != q[i].ra ||
            G->scroll[0] != q[i].scroll[0] || G->scroll[1] != q[i].scroll[1]) {
            G = &g->group[g->group_count++];
            G->kind = q[i].kind; G->texture = q[i].texture; G->wave = q[i].wave; G->ra = q[i].ra; G->first = ii; G->count = 0;
            G->scroll[0] = q[i].scroll[0]; G->scroll[1] = q[i].scroll[1];
        }
        static const int QI[6] = { 0, 1, 2, 2, 1, 3 };
        if (q[i].kind != 0 && vw + (w->water[q[i].src].nverts ? (unsigned)w->water[q[i].src].nverts : 4u) > W) break;
        XV *o = v + (q[i].kind == 0 ? vi : vw);
        if (q[i].kind == 0) {
            const XbPlant *P = &w->plant[q[i].src];
            for (int c = 0; c < 4; c++) xv(&o[c], P->pos[c], P->uv[c][0], P->uv[c][1], P->rgba[c]);
            for (int j = 0; j < 6; j++) ix[ii++] = (uint16_t)(vi + (unsigned)QI[j]);
            G->count += 6;
            vi += 4;
        } else if (w->water[q[i].src].nverts) {
            /* the patch's own mesh (0x49810: a strip of 24-byte vertices x y z, u v, wave
               number): UVs as stored (kind 2: world x, y / 64), a_uv2 = (wave number, wave
               height) for the wobble */
            const XbWater *P = &w->water[q[i].src];
            float rgba[4];
            int second = q[i].kind == 3;
            water_colour(w, P, rgba, second);
            const uint8_t *d = w->data + P->verts;
            for (int c = 0; c < P->nverts; c++) {
                float f[6];
                memcpy(f, d + 24 * c, sizeof f);
                float u = f[3], vv = f[4];
                if (second) vv = 1.0f - vv;                 /* vertex shader 52: uv x (1, -1) + (0, 1) */
                else if (P->kind == 2) { u = f[0] / 64.0f; vv = f[1] / 64.0f; }
                xv(&o[c], f, u, vv, rgba);
                o[c].u2 = f[5]; o[c].v2 = P->uv_scale;
            }
            for (int j = 0; j + 2 < P->nverts; j++) {
                int t0 = j, t1 = j + 1, t2 = j + 2;
                if ((o[t0].x == o[t1].x && o[t0].y == o[t1].y && o[t0].z == o[t1].z) ||
                    (o[t1].x == o[t2].x && o[t1].y == o[t2].y && o[t1].z == o[t2].z) ||
                    (o[t0].x == o[t2].x && o[t0].y == o[t2].y && o[t0].z == o[t2].z)) continue;   /* strip joins */
                if (j & 1) { int sw = t0; t0 = t1; t1 = sw; }
                ix[ii++] = (uint16_t)(vw + (unsigned)t0);
                ix[ii++] = (uint16_t)(vw + (unsigned)t1);
                ix[ii++] = (uint16_t)(vw + (unsigned)t2);
                G->count += 3;
            }
            memset(wset + vw, q[i].wave, (size_t)P->nverts);
            vw += (unsigned)P->nverts;
        } else {
            const XbWater *P = &w->water[q[i].src];
            float l1 = sqrtf(P->edge1[0] * P->edge1[0] + P->edge1[1] * P->edge1[1] + P->edge1[2] * P->edge1[2]) * P->uv_scale;
            float l2 = sqrtf(P->edge2[0] * P->edge2[0] + P->edge2[1] * P->edge2[1] + P->edge2[2] * P->edge2[2]) * P->uv_scale;
            float pts[4][3], uvs[4][2] = { {0, 0}, {l1, 0}, {0, l2}, {l1, l2} };
            float rgba[4];
            int second = q[i].kind == 3;
            water_colour(w, P, rgba, second);
            if (second) { uvs[0][0] = 0; uvs[0][1] = 1; uvs[1][0] = 1; uvs[1][1] = 1; uvs[2][0] = 0; uvs[2][1] = 0; uvs[3][0] = 1; uvs[3][1] = 0; }
            for (int j = 0; j < 3; j++) {
                pts[0][j] = P->origin[j]; pts[1][j] = P->origin[j] + P->edge1[j];
                pts[2][j] = P->origin[j] + P->edge2[j]; pts[3][j] = P->origin[j] + P->edge1[j] + P->edge2[j];
            }
            for (int c = 0; c < 4; c++) {
                if (P->kind == 2 && !second) { uvs[c][0] = pts[c][0] / 64.0f; uvs[c][1] = pts[c][1] / 64.0f; }
                xv(&o[c], pts[c], uvs[c][0], uvs[c][1], rgba);
            }
            for (int j = 0; j < 6; j++) ix[ii++] = (uint16_t)(vw + (unsigned)QI[j]);
            G->count += 6;
            memset(wset + vw, q[i].wave, 4);
            vw += 4;
        }
        if (vi > 60000) break;   /* 16-bit indices: plenty for the shipped levels */
    }
    free(q);
    /* sky box: 6 quads, around the origin (the camera) */
    static const float white[4] = { 1, 1, 1, 1 };
    g->sky_first = ii;
    for (int f = 0; f < 6; f++) {
        float p[4][3], uv[4][2];
        sky_face(f, p, uv);
        for (int c = 0; c < 4; c++) xv(&v[vi + (unsigned)c], p[c], uv[c][0], uv[c][1], white);
        static const int QI[6] = { 0, 1, 2, 2, 1, 3 };
        for (int j = 0; j < 6; j++) ix[ii++] = (uint16_t)(vi + (unsigned)QI[j]);
        vi += 4;
        XbTexture t;
        g->sky_tex[f] = f < w->sky_count && xbworld_texture_at(w, w->sky[f], &t) == 0 ? sky_texture(&t) : 0;
        g->sky_refl_tex[f] = w->sky_count == 12 && xbworld_texture_at(w, w->sky[6 + f], &t) == 0 ? sky_texture(&t) : 0;
    }
    /* cloud layers (PS2 ClCloud 0x284280 / 0x283ab0 / 0x283df0, as world.py cloud_mesh): a 17 x 17
       grid over [-far, far]^2, height far - distance (alpha 0 where <= 0), scaled (size / far + 1)
       sideways, (size + 50) / far upwards, lifted by the layer height; around the camera */
    float cfar = world_gl_cloud_far;
    g->clouds = ncl;
    g->cloud_count_idx = (unsigned)(n * n * 6);
    for (int c = 0; c < ncl; c++) {
        const XbCloud *C = &w->cloud[c];
        float sxy = C->size / cfar + 1.0f, sz = (C->size + 50.0f) / cfar;
        unsigned base = vi;
        for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++) {
                float x = -cfar + 2 * cfar * i / n, y = -cfar + 2 * cfar * j / n;
                float h = cfar - sqrtf(x * x + y * y);
                float p[3] = { x * sxy, y * sxy, h * sz + C->height };
                float rgba[4] = { 1, 1, 1, h > 0 ? 1.0f : 0.0f };
                xv(&v[vi++], p, (float)i / n * C->tile_u, (float)j / n * C->tile_v, rgba);
            }
        g->cloud_first[c] = ii;
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                unsigned a = base + (unsigned)(j * (n + 1) + i);
                unsigned t6[6] = { a, a + 1, a + (unsigned)n + 1, a + 1, a + (unsigned)n + 2, a + (unsigned)n + 1 };
                for (int e = 0; e < 6; e++) ix[ii++] = (uint16_t)t6[e];
            }
        g->cloud_scroll[c][0] = -sin_deg(C->direction_deg) * C->speed;
        g->cloud_scroll[c][1] = -sin_deg(C->direction_deg + 90.0f) * C->speed;
        XbTexture t;
        g->cloud_tex[c] = xbworld_texture_at(w, C->texture, &t) == 0 ? gfx_gl_texture_xbox(&t, NULL) : 0;
    }
    glGenBuffers(1, &g->extra_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g->extra_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(vi * sizeof *v), v, GL_STATIC_DRAW);
    /* the water's positions in their own buffer (moved by the wobble each frame) */
    if (vw) {
        g->water_pos = malloc(vw * 3 * sizeof *g->water_pos);
        g->water_base = malloc(vw * sizeof *g->water_base);
        g->water_high = malloc(vw * sizeof *g->water_high);
        g->water_wave = malloc(vw);
        if (g->water_pos && g->water_base && g->water_high && g->water_wave) g->water_nv = (int)vw;
        g->water_still = 1;
        for (unsigned k2 = 0; k2 < (unsigned)g->water_nv; k2++) {
            int set = wset[k2], k = (int)(v[k2].u2 + 0.5f);
            g->water_pos[3 * k2] = v[k2].x; g->water_pos[3 * k2 + 1] = v[k2].y; g->water_pos[3 * k2 + 2] = v[k2].z;
            g->water_base[k2] = v[k2].z;
            g->water_high[k2] = v[k2].v2;
            g->water_wave[k2] = (unsigned char)(set < 7 && k >= 0 && k < 32 ? set * 32 + k : 7 * 32);
            if (v[k2].v2 != 0.0f) g->water_still = 0;
        }
        /* one buffer for the whole program, like the slope texture: rewritten every frame */
        if (!water_vbo_all) glGenBuffers(1, &water_vbo_all);
        g->water_vbo = water_vbo_all;
    }
    free(wset);
    glGenBuffers(1, &g->extra_ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->extra_ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ii * sizeof *ix), ix, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    free(v);
    free(ix);
}

static void bind_vbo(WorldGL *g, unsigned vbo)
{
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->extra_ibo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 32, (const void *)12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)16);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
}
/* plants, sky, clouds */
static void bind_extra(WorldGL *g) { bind_vbo(g, g->extra_vbo); }
/* the water: the first water_nv of the extras, their positions from a buffer of their own */
static void bind_water(WorldGL *g)
{
    bind_vbo(g, g->extra_vbo);
    if (!g->water_nv) return;
    glBindBuffer(GL_ARRAY_BUFFER, g->water_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (const void *)0);
}

static void decals_draw(WorldGL *g, const float mvp[16]);
static void lights_draw(WorldGL *g, const float mvp[16]);
static void blended_draw(WorldGL *g, const float mvp[16]);
static float frac(float x) { return x - floorf(x); }

/* the wobble table at game time t (0x4b2c0 start, 0x495a0 each frame with dt <= 0.1 s) */
static void waves_update(WorldGL *g, float t)
{
    static const float BASE[7] = { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 0.084f, 0.042f };   /* 0x1711c8 */
    if (!g->wave_started) {
        uint32_t r = 0x2468aceu;
        for (int s = 0; s < 7; s++)
            for (int i = 0; i < 32; i++) {
                r = r * 1664525u + 1013904223u; g->wave_phase[s][i] = (r >> 8) / 16777216.0f;
                r = r * 1664525u + 1013904223u;
                g->wave_speed[s][i] = BASE[s] * ((r >> 8) / 16777216.0f * 0.4f + 0.8f);
            }
        g->wave_started = 1;
        g->wave_t = t;
    }
    float dt = t - g->wave_t;
    g->wave_t = t;
    if (!(dt > 0.0f)) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    for (int s = 0; s < 7; s++)
        for (int i = 0; i < 32; i++) {
            float ph = g->wave_phase[s][i] + dt * g->wave_speed[s][i];
            if (ph > 1.0f) ph -= 1.0f;
            g->wave_phase[s][i] = ph;
            g->wave_z[s][i] = 0.5f * (sinf(6.2831853f * ph) + 1.0f);
        }
}

int world_gl_wobble = 1;

/* the water's positions with this frame's wobble, then uploaded anew (vitaGL frees the old copy once
   the GPU is done with it, as for the rain and the labels); the rest of its vertices do not
   change (extra_vbo). Water without waves is uploaded once. */
static void water_wobble(WorldGL *g)
{
    if (g->water_still && g->water_up) return;
    float wz[7 * 32 + 1];
    memcpy(wz, g->wave_z, sizeof g->wave_z);
    wz[7 * 32] = 0.0f;
    if (!world_gl_wobble) memset(wz, 0, sizeof wz);
    float *p = g->water_pos;
    for (int i = 0; i < g->water_nv; i++) p[3 * i + 2] = g->water_base[i] + g->water_high[i] * wz[g->water_wave[i]];
}
static void water_upload(WorldGL *g)
{
    if (g->water_still && g->water_up) return;
    const float *p = g->water_pos;
    glBindBuffer(GL_ARRAY_BUFFER, g->water_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->water_nv * 3 * sizeof *p), p, GL_STREAM_DRAW);
    g->water_up = 1;
}

/* sky box and cloud layers around the camera (program, attributes and extra buffers set) */
static void draw_sky(WorldGL *g, const float sky_mvp[16], float t, const unsigned *faces)
{
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    /* in the fog like everything else, unless the level says not (bit 17 of its fog: 0x3d28c; 02GATE2, 17TOP1 and 20YARD1 do not) */
    world_prog_use(g, g->world->fog.flag ? 0 : fog_case(), 0, 0, sky_mvp);
    for (int f = 0; f < 6; f++) {
        if (!faces[f]) continue;
        glBindTexture(GL_TEXTURE_2D, faces[f]);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * (g->sky_first + 6u * (unsigned)f)));
    }
    /* clouds: blended over the sky, around the camera */
    glUseProgram(g->program);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, sky_mvp);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int c = 0; c < g->clouds; c++) {
        if (!g->cloud_tex[c]) continue;
        glBindTexture(GL_TEXTURE_2D, g->cloud_tex[c]);
        glUniform2f(g->u_uvoff, frac(g->cloud_scroll[c][0] * t), frac(g->cloud_scroll[c][1] * t));
        glDrawElements(GL_TRIANGLES, (GLsizei)g->cloud_count_idx, GL_UNSIGNED_SHORT,
                       (const void *)(uintptr_t)(2u * g->cloud_first[c]));
    }
    glDisable(GL_BLEND);
    glUniform2f(g->u_uvoff, 0, 0);
}

/* step 2 of the reflections: the sky mirrored about the camera's height into the picture
   (the sky matrix with z scaled by -1); the screen's framebuffer and viewport are kept */
static void reflection_picture(WorldGL *g, const float sky_mvp[16], float t)
{
    if (!world_gl_water_env || !g->env_program || !refl_target()) return;
    GLint prev = 0, vp[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glGetIntegerv(GL_VIEWPORT, vp);
    float m[16];
    memcpy(m, sky_mvp, sizeof m);
    for (int k = 8; k < 12; k++) m[k] = -m[k];
    glBindFramebuffer(GL_FRAMEBUFFER, refl_fbo);
    glViewport(0, 0, REFL_SIZE, REFL_SIZE);
    glClearColor(0, 0, 0, 0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (world_gl_water_sky) {
        /* the level's reflection set of sky faces when it has one (world.py: faces 6..11) */
        int refl = 0;
        for (int f = 0; f < 6; f++) refl |= g->sky_refl_tex[f] != 0;
        draw_sky(g, m, t, refl ? g->sky_refl_tex : g->sky_tex);
    }
    if (g->reflect) {                        /* (it leaves nothing bound) */
        for (int k = 0; k < 4; k++) glDisableVertexAttribArray((GLuint)k);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        g->reflect(g->after_ctx);
        glUseProgram(g->program);
        for (int k = 0; k < 4; k++) glEnableVertexAttribArray((GLuint)k);
        bind_extra(g);
        glActiveTexture(GL_TEXTURE0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    g->refl_ready = 1;
}

static void water_boxes(WorldGL *g)
{
    const XbWorld *w = g->world;
    g->water_box = calloc((size_t)w->water_count + 1, sizeof *g->water_box);
    for (int i = 0; g->water_box && i < w->water_count; i++) {
        const XbWater *P = &w->water[i];
        float *b = g->water_box[i];
        b[0] = b[2] = FLT_MAX; b[1] = b[3] = -FLT_MAX;
        float l1 = sqrtf(P->edge1[0] * P->edge1[0] + P->edge1[1] * P->edge1[1]), l2 = sqrtf(P->edge2[0] * P->edge2[0] + P->edge2[1] * P->edge2[1]);
        if (P->kind == 1 || fabsf(P->edge1[2]) > 0.1f * l1 || fabsf(P->edge2[2]) > 0.1f * l2) continue;         /* (falling or steep) */
        for (int k = 0; k < (P->nverts ? P->nverts : 4); k++) {
            float v[3];
            if (P->nverts) memcpy(v, w->data + P->verts + 24 * k, sizeof v);
            else for (int a = 0; a < 3; a++) v[a] = P->origin[a] + (k & 1 ? P->edge1[a] : 0) + (k & 2 ? P->edge2[a] : 0);
            b[0] = fminf(b[0], v[0]); b[1] = fmaxf(b[1], v[0]); b[2] = fminf(b[2], v[1]); b[3] = fmaxf(b[3], v[1]);
        }
        b[4] = P->origin[2];
    }
}

int world_gl_water_over(const WorldGL *g, float x, float y, float r, float *z)
{
    for (int i = 0; g->water_box && i < g->world->water_count; i++) {
        const float *b = g->water_box[i];
        if (b[0] <= x + r && b[1] >= x - r && b[2] <= y + r && b[3] >= y - r) { *z = b[4]; return 1; }
    }
    return 0;
}

int world_gl_water_near(const WorldGL *g, float x, float y, float reach, float *z)
{
    float best = reach * reach;
    int found = 0;
    for (int i = 0; g->water_sim && i < g->world->water_count; i++) {
        const XbWater *P = &g->world->water[i];
        if (P->kind != 2) continue;
        float dx = P->origin[0] + 0.5f * (P->edge1[0] + P->edge2[0]) - x, dy = P->origin[1] + 0.5f * (P->edge1[1] + P->edge2[1]) - y, d = dx * dx + dy * dy;
        if (d < best) { best = d; *z = P->origin[2]; found = 1; }
    }
    return found;
}

void world_gl_reflections(WorldGL *g, float yaw, float pitch, float fov_deg, float aspect, float t)
{
    if (!g->water_sim) return;
    static const float origin[3] = { 0, 0, 0 };
    float sky_mvp[16];
    world_gl_camera(sky_mvp, origin, yaw, pitch, fov_deg, aspect, 10.0f, 40000.0f);
    glUseProgram(g->program);
    glUniform1i(g->u_tex, 0);
    glUniform1i(g->u_lm, 1);
    glUniform2f(g->u_mode, 0, 0);
    fog_gl.on = 0;
    fog_gl_uniforms(g->u_fog, g->u_fogcol, g->u_eye, 0);
    for (int a = 0; a < 4; a++) glEnableVertexAttribArray((GLuint)a);
    bind_extra(g);
    glActiveTexture(GL_TEXTURE0);
    reflection_picture(g, sky_mvp, t);
    for (int a = 0; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

/* the second textures (0x49d60, vertex shader 52 / pixel shader 1): texture x colour, blended,
   clamped, no scrolling; program g->program in use, blending on */
static void water_second(WorldGL *g, float t)
{
    (void)t;
    bind_water(g);
    glUniform2f(g->u_mode, 0, 0);
    glUniform2f(g->u_uvoff, 0, 0);
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < g->group_count; i++) {
        const struct WorldGLGroup *G = &g->group[i];
        if (G->kind != 3) continue;
        unsigned tex = G->texture >= 0 && G->texture < g->textures && g->tex[G->texture] ? g->tex[G->texture] : g->white;
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glDrawElements(GL_TRIANGLES, (GLsizei)G->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * G->first));
        g->draws++;
    }
}

/* step 3 (0x49fd0), after the other water; attributes 0..3 enabled and the extra buffers bound
   on entry, as on exit */
static void water_env(WorldGL *g, const float mvp[16])
{
    g->env_drawn = 0;
    if (!g->refl_ready) return;
    g->refl_ready = 0;                    /* drawn again next frame */
    glUseProgram(g->env_program);
    glUniformMatrix4fv(g->eu_mvp, 1, GL_FALSE, mvp);
    glUniform1i(g->eu_refl, 0);
    glUniform1i(g->eu_nrm, 1);
    glUniform1f(g->eu_k, -0.25f * 0.67f);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g->water_nrm);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, refl_tex);
    bind_water(g);
    for (int i = 0; i < g->group_count; i++) {
        const struct WorldGLGroup *G = &g->group[i];
        if (G->kind != 1 && G->kind != 2) continue;
        glUniform1f(g->eu_ra, world_gl_water_sky ? G->ra : 0.5f);
        glDrawElements(GL_TRIANGLES, (GLsizei)G->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * G->first));
        g->draws++;
        g->env_drawn++;
    }
    glUseProgram(g->program);
}

FogGL fog_gl;
int world_gl_verbose;
#define WTRACE(...) do { if (world_gl_verbose) plat_log(PLAT_LOG_INFO, __VA_ARGS__); } while (0)
int fog_gl_enabled = 1;

void fog_gl_uniforms(int u_fog, int u_fogcol, int u_eye, int on)
{
    on = on && fog_gl.on && fog_gl_enabled && fog_gl.density > 0;
    glUniform4f(u_fog, fog_gl.func == 0 ? 0.0f : 1.0f, fog_gl.start, fog_gl.density, on ? 1.0f : 0.0f);
    glUniform3f(u_fogcol, fog_gl.col[0], fog_gl.col[1], fog_gl.col[2]);
    glUniform3f(u_eye, fog_gl.eye[0], fog_gl.eye[1], fog_gl.eye[2]);
}

void world_gl_water_work(WorldGL *g, float t)
{
    waves_update(g, t);
    if (g->water_nv) water_wobble(g);
    water_update(g, t);
    g->water_worked = 1;
}

/* pass 0: plants (alpha-tested, depth written); 1: water (blended, depth tested, not written) */
static void plants_water(WorldGL *g, const float mvp[16], float t, int pass)
{
    glUseProgram(g->program);
    fog_gl_uniforms(g->u_fog, g->u_fogcol, g->u_eye, 1);
    for (int a = 0; a < 4; a++) glEnableVertexAttribArray((GLuint)a);
    bind_extra(g);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, mvp);
    glEnable(GL_DEPTH_TEST);
    glActiveTexture(GL_TEXTURE0);
    if (pass) {
        if (!g->water_worked) world_gl_water_work(g, t);
        g->water_worked = 0;
        if (g->water_nv) water_upload(g);
        bind_extra(g);
    }
    {
        glDepthMask(pass == 0 ? GL_TRUE : GL_FALSE);
        if (pass) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else glDisable(GL_BLEND);   /* (0x48F30: solid) */
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, pass ? GL_FALSE : GL_TRUE);
        struct WorldGLProg *P = pass == 0 ? world_prog_use(g, fog_case(), 1, 0, mvp) : NULL;
        if (pass == 1) { glUseProgram(g->program); glUniform2f(g->u_mode, 0, 0); }
        for (int i = 0; i < g->group_count; i++) {
            const struct WorldGLGroup *G = &g->group[i];
            if (G->kind != pass) continue;
            unsigned tex = G->texture >= 0 && G->texture < g->textures && g->tex[G->texture] ? g->tex[G->texture] : g->white;
            glBindTexture(GL_TEXTURE_2D, tex);
            /* the level's batches set clamp / wrap per batch; plants and scrolling water tile */
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glUniform2f(P ? P->u_uvoff : g->u_uvoff, frac(G->scroll[0] * t), frac(G->scroll[1] * t));
            if (G->kind != 0) bind_water(g); else bind_extra(g);
            glDrawElements(GL_TRIANGLES, (GLsizei)G->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * G->first));
            g->draws++;
        }
    }
    /* procedural water (kind 2): blended like the other water, texture bent by the ripples */
    if (pass && g->water_sim) {
        water_update_texture(g);
        glUseProgram(g->water_program);
        glUniformMatrix4fv(g->wu_mvp, 1, GL_FALSE, mvp);
        glUniform1i(g->wu_tex, 0);
        glUniform1i(g->wu_nrm, 1);
        glUniform3f(g->wu_sun, g->sun[0], g->sun[1], g->sun[2]);
        fog_gl_uniforms(g->wu_fog, g->wu_fogcol, g->wu_eye, 1);
        glUniform2f(g->wu_uvoff, 0, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g->water_nrm);
        glActiveTexture(GL_TEXTURE0);
        bind_water(g);
        for (int i = 0; i < g->group_count; i++) {
            const struct WorldGLGroup *G = &g->group[i];
            if (G->kind != 2) continue;
            unsigned tex = G->texture >= 0 && G->texture < g->textures && g->tex[G->texture] ? g->tex[G->texture] : g->white;
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glDrawElements(GL_TRIANGLES, (GLsizei)G->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * G->first));
            g->draws++;
        }
        glUseProgram(g->program);
        water_second(g, t);
        water_env(g, mvp);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glUniform2f(g->u_uvoff, 0, 0);
    for (int a = 0; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void world_gl_water(WorldGL *g)
{
    uint64_t t0 = plat_ticks_us();
    plants_water(g, g->water_mvp, g->water_t, 1);
    g->us[4] += (unsigned)(plat_ticks_us() - t0);
}

static float view_eye[3];        /* (world_gl_render's, for the portals' edge planes) */
void world_gl_render(WorldGL *g, const float eye[3], float yaw, float pitch, float fov_deg,
                     float aspect, float znear, float zfar, float t)
{
    static const float origin[3] = { 0, 0, 0 };
    float sky_mvp[16], mvp[16];
    memcpy(view_eye, eye, sizeof view_eye);
    uint64_t t0 = plat_ticks_us(), t1;
    world_gl_camera(sky_mvp, origin, yaw, pitch, fov_deg, aspect, 10.0f, 40000.0f);
    world_gl_camera(mvp, eye, yaw, pitch, fov_deg, aspect, znear, zfar);
    /* this level's fog and this frame's camera, for every fogged shader (fog_gl.h) */
    const XbFog *F = &g->world->fog;
    fog_gl.on = F->present;
    fog_gl.func = F->func;
    fog_gl.start = F->start;
    fog_gl.density = F->density;
    for (int k = 0; k < 3; k++) { fog_gl.col[k] = F->rgb[k] / 255.0f; fog_gl.eye[k] = eye[k]; }
    glUseProgram(g->program);
    glUniform1i(g->u_tex, 0);
    glUniform1i(g->u_lm, 1);
    glUniform2f(g->u_mode, 0, 0);
    fog_gl_uniforms(g->u_fog, g->u_fogcol, g->u_eye, 0);     /* the sky and clouds are not fogged */
    if (g->shaded) xbworld_shade_matrix(g->world, t, g->shade);
    for (int a = 0; a < 4; a++) glEnableVertexAttribArray((GLuint)a);
    bind_extra(g);
    glActiveTexture(GL_TEXTURE0);
    /* the reflection picture first (its own target), then the sky box behind everything */
    if (g->water_sim && !g->refl_ready) reflection_picture(g, sky_mvp, t);
    draw_sky(g, sky_mvp, t, g->sky_tex);
    for (int a = 0; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    /* the level, then what is hooked after it (props) */
    t1 = plat_ticks_us(); g->us[0] = (unsigned)(t1 - t0); t0 = t1;
    world_gl_draw(g, mvp);
    t1 = plat_ticks_us(); g->us[1] = (unsigned)(t1 - t0); t0 = t1;
    if (g->blend_waiting && g->before_blended) g->before_blended(g->after_ctx, mvp);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);      /* (the alpha stays the fog's) */
    blended_draw(g, mvp);
    decals_draw(g, mvp);
    lights_draw(g, mvp);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    t1 = plat_ticks_us(); g->us[2] = (unsigned)(t1 - t0); t0 = t1;
    int level_draws = g->draws;
    if (g->after_level) g->after_level(g->after_ctx, mvp);
    g->draws = level_draws;
    t1 = plat_ticks_us(); g->us[3] = (unsigned)(t1 - t0); t0 = t1;
    plants_water(g, mvp, t, 0);
    if (!g->water_after) plants_water(g, mvp, t, 1);
    memcpy(g->water_mvp, mvp, sizeof g->water_mvp);
    g->water_t = t;
    g->us[4] = (unsigned)(plat_ticks_us() - t0);
}

static int batch_cut(const WorldGL *g, const XbBatch *B);
static int leaf_hidden(const WorldGL *g, const XbLeaf *L);

float world_gl_reach(const WorldGL *g, const float from[3], const float (*to)[3], int n)
{
    const XbWorld *w = g->world;
    float best = 1.0f, lo[3], hi[3];
    for (int k = 0; k < 3; k++) {
        lo[k] = hi[k] = from[k];
        for (int r = 0; r < n; r++) { if (to[r][k] < lo[k]) lo[k] = to[r][k]; if (to[r][k] > hi[k]) hi[k] = to[r][k]; }
    }
    for (int l = 0; l < w->leaf_count; l++) {
        const XbLeaf *L = &w->leaf[l];
        /* (all of the level, also what is not drawn now: else a wall of a part out of sight let the turned camera through it, Balin's Tomb) */
        if (L->min[0] > hi[0] || L->max[0] < lo[0] || L->min[1] > hi[1] || L->max[1] < lo[1] || L->min[2] > hi[2] || L->max[2] < lo[2]) continue;
        for (int b = L->first_batch; b < L->first_batch + L->batch_count; b++) {
            const XbBatch *B = &w->batch[b];
            uint32_t vb = 0, ib = 0;
            const uint8_t *v = xbworld_vertices(w, B->texture, &vb), *ix = xbworld_indices(w, B->texture, &ib);
            if (!v || !ix || B->blended || batch_cut(g, B) || B->index_count < 3 || ((uint64_t)B->first_index + B->index_count) * 2 > ib) continue;
            ix += 2 * (size_t)B->first_index;
            float p[3][3];
            int have = 0;
            for (uint32_t i = 0; i < B->index_count; i++) {
                uint32_t at = 32u * (uint32_t)(ix[2 * i] | ix[2 * i + 1] << 8);
                if (at + 12 > vb) { have = 0; continue; }
                memcpy(p[i % 3], v + at, 12);
                if (++have < 3) continue;
                const float *q = p[0], *s = p[1], *t = p[2];
                int out = 0;
                for (int k = 0; k < 3; k++)
                    out |= (q[k] < lo[k] && s[k] < lo[k] && t[k] < lo[k]) || (q[k] > hi[k] && s[k] > hi[k] && t[k] > hi[k]);
                if (out) continue;
                float e[3], f[3], d[3], h[3], u[3], c[3];
                for (int k = 0; k < 3; k++) { e[k] = s[k] - q[k]; f[k] = t[k] - q[k]; u[k] = from[k] - q[k]; }
                c[0] = u[1] * e[2] - u[2] * e[1]; c[1] = u[2] * e[0] - u[0] * e[2]; c[2] = u[0] * e[1] - u[1] * e[0];
                for (int r = 0; r < n; r++) {
                    for (int k = 0; k < 3; k++) d[k] = to[r][k] - from[k];
                    h[0] = d[1] * f[2] - d[2] * f[1]; h[1] = d[2] * f[0] - d[0] * f[2]; h[2] = d[0] * f[1] - d[1] * f[0];
                    float det = e[0] * h[0] + e[1] * h[1] + e[2] * h[2];
                    if (fabsf(det) < 1e-7f) continue;
                    float x = (u[0] * h[0] + u[1] * h[1] + u[2] * h[2]) / det, y = (d[0] * c[0] + d[1] * c[1] + d[2] * c[2]) / det;
                    if (x < 0 || y < 0 || x + y > 1) continue;
                    float z = (f[0] * c[0] + f[1] * c[1] + f[2] * c[2]) / det;
                    if (z > 0 && z < best) best = z;
                }
            }
        }
    }
    return best;
}

float world_gl_mission_far(const char *name)
{
    const char *b = name;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    if (!strncmp(b, "00isul1", 7) || !strncmp(b, "00ISUL1", 7)) return 800.0f;
    if (!strncmp(b, "16rohan3", 8) || !strncmp(b, "16ROHAN3", 8)) return 400.0f;
    return 300.0f;
}

/* ---- the level's batches by state ----------------------------------------------------- */

/* alpha test: render flags 4 and 7 (both always on A1R5G5B5 cut-out textures: plants, Fangorn's
   tree cards) and any texture whose format carries alpha bits; flags 0 / 7 are the two-sided
   cut-outs; this is what the data shows (docs/world-rendering.md) */
static int batch_cut(const WorldGL *g, const XbBatch *B)
{
    return B->flags == 4 || B->flags == 7 || (B->texture < g->textures && g->cutout[B->texture]);
}

/* lit: 0 the vertex colours, 1 a light map, 2 the vertex colours and the swaying shade (lightmap: that picture) */
typedef struct { int batch, cut, lit, lightmap, texture; unsigned flags; } StateKey;

static int state_cmp(const StateKey *a, const StateKey *b)   /* the same state: 0 */
{
    if (a->cut != b->cut) return a->cut - b->cut;             /* the solid ones first */
    if (a->lit != b->lit) return a->lit - b->lit;             /* (the program) */
    if (a->texture != b->texture) return a->texture < b->texture ? -1 : 1;
    if (a->flags != b->flags) return a->flags < b->flags ? -1 : 1;
    if (a->lightmap != b->lightmap) return a->lightmap < b->lightmap ? -1 : 1;
    return 0;
}

static int key_cmp(const void *pa, const void *pb)
{
    const StateKey *a = pa, *b = pb;
    int c = state_cmp(a, b);
    return c ? c : a->batch - b->batch;                        /* within a state: the level's order */
}

/* The index buffers anew, each texture's batches in state order. A batch there is: its first index
   twice, its strip, its last index once or twice, so that it starts and ends at an even index and
   a stretch of batches is one strip (the triangles between them have no area, and every strip
   keeps its winding). The see-through batches come last, for their own pass. */
static int build_states(WorldGL *g, int nbuf)
{
    const XbWorld *w = g->world;
    StateKey *key = calloc((size_t)w->batch_count + 1, sizeof *key);
    uint32_t *need = calloc((size_t)nbuf + 1, sizeof *need);
    uint16_t **out = calloc((size_t)nbuf + 1, sizeof *out);
    g->batch_first = calloc((size_t)w->batch_count + 1, sizeof *g->batch_first);
    g->item = calloc((size_t)w->batch_count + 1, sizeof *g->item);
    g->state = calloc((size_t)w->batch_count + 1, sizeof *g->state);
    g->leaf_vis = calloc((size_t)w->leaf_count + 1, 1);
    int ok = key && need && out && g->batch_first && g->item && g->state && g->leaf_vis;
    int n = 0;
    for (int b = 0; ok && b < w->batch_count; b++) {
        const XbBatch *B = &w->batch[b];
        uint32_t ib = 0;
        if (B->texture >= nbuf || !g->vbo[B->texture] || B->index_count < 3) continue;
        if (!xbworld_indices(w, B->texture, &ib) || (uint64_t)B->first_index + B->index_count > ib / 2) continue;
        key[n].batch = b;
        key[n].cut = B->blended ? 2 : batch_cut(g, B);
        key[n].lightmap = B->lightmap >= 0 && g->tex[B->lightmap] ? B->lightmap : -1;
        key[n].lit = key[n].lightmap >= 0;
        if (g->shaded && B->shade >= 0 && g->tex[B->shade]) { key[n].lightmap = B->shade; key[n].lit = 2; }
        key[n].texture = B->texture;
        key[n].flags = B->flags & 7u;
        n++;
        need[B->texture] += B->index_count + 4;
    }
    if (ok) qsort(key, (size_t)n, sizeof *key, key_cmp);
    for (int i = 0; ok && i < nbuf; i++)
        if (need[i]) { out[i] = malloc((size_t)need[i] * 2); ok = out[i] != NULL; need[i] = 0; }
    int items = 0;
    for (int k = 0; ok && k < n; k++) {
        const XbBatch *B = &w->batch[key[k].batch];
        uint32_t ib = 0, at = need[B->texture];
        const uint8_t *ix = xbworld_indices(w, B->texture, &ib) + 2 * (size_t)B->first_index;
        uint16_t *o = out[B->texture];
        uint16_t first = (uint16_t)(ix[0] | ix[1] << 8), last = 0;
        o[at++] = first;
        o[at++] = first;
        g->batch_first[key[k].batch] = at;
        for (uint32_t i = 0; i < B->index_count; i++) o[at++] = last = (uint16_t)(ix[2 * i] | ix[2 * i + 1] << 8);
        o[at++] = last;
        if (at & 1) o[at++] = last;
        need[B->texture] = at;
        if (key[k].cut == 2) continue;                         /* (drawn by blended_draw) */
        if (!items || state_cmp(&key[k], &key[k - 1])) {
            struct WorldGLState *S = &g->state[g->state_count++];
            S->texture = key[k].texture; S->lightmap = key[k].lightmap; S->lit = key[k].lit; S->cut = key[k].cut; S->flags = key[k].flags;
            S->first_item = items;
        }
        g->state[g->state_count - 1].items++;
        g->item[items].first = g->batch_first[key[k].batch];
        g->item[items].count = B->index_count;
        g->item[items].leaf = B->leaf;
        items++;
    }
    for (int i = 0; ok && i < nbuf; i++) {
        if (!need[i]) {                                        /* no batch: nothing draws from it */
            if (g->vbo[i]) glDeleteBuffers(1, &g->vbo[i]);
            g->vbo[i] = 0;
            continue;
        }
        glGenBuffers(1, &g->ibo[i]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[i]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)need[i] * 2, out[i], GL_STATIC_DRAW);
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    for (int i = 0; out && i < nbuf; i++) free(out[i]);
    free(out); free(need); free(key);
    if (!ok) plat_log(PLAT_LOG_ERROR, "the level's drawing order: not enough memory");
    return ok ? 0 : -1;
}

int world_gl_init(WorldGL *g, const XbWorld *w)
{
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", "a_uv2", NULL };
    memset(g, 0, sizeof *g);
    g->world = w;
    for (int b = 0; b < w->batch_count && !g->shaded; b++) g->shaded = w->batch[b].shade >= 0;
    g->shaded = g->shaded && xbworld_shade_matrix(w, 0, g->shade);
    WTRACE("world_gl_init: program");
    g->program = gl_api_program_shared(VS, FS, attribs, "world");
    if (!g->program) return -1;
    WTRACE("world_gl_init: buffers");
    g->u_mvp = glGetUniformLocation(g->program, "u_mvp");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    g->u_lm = glGetUniformLocation(g->program, "u_lm");
    g->u_mode = glGetUniformLocation(g->program, "u_mode");
    g->u_fog = glGetUniformLocation(g->program, "u_fog");
    g->u_fogcol = glGetUniformLocation(g->program, "u_fogcol");
    g->u_eye = glGetUniformLocation(g->program, "u_eye");
    g->u_uvoff = glGetUniformLocation(g->program, "u_uvoff");
    int fog = w->fog.present && w->fog.density > 0 ? w->fog.func == 0 ? 1 : 2 : 0;
    for (int k = 0; k < 4; k++) if (!world_prog(g, fog, k >> 1, k & 1)->program) return -1;
    for (int k = 0; g->shaded && k < 2; k++) if (!world_prog(g, fog, k, 2)->program) return -1;
    if (!world_prog(g, 0, 0, 0)->program) return -1;           /* the sky */

    uint64_t t0 = plat_ticks_us();
    int nbuf = w->vertex_buffers > w->index_buffers ? w->vertex_buffers : w->index_buffers;
    g->vbo = calloc((size_t)nbuf + 1, sizeof *g->vbo);
    g->ibo = calloc((size_t)nbuf + 1, sizeof *g->ibo);
    for (int i = 0; i < nbuf; i++) {
        uint32_t vb = 0, ib = 0;
        const uint8_t *v = xbworld_vertices(w, i, &vb);
        if (!v || !xbworld_indices(w, i, &ib)) continue;
        glGenBuffers(1, &g->vbo[i]);
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo[i]);
        glBufferData(GL_ARRAY_BUFFER, vb, v, GL_STATIC_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    WTRACE("world_gl_init: textures");
    g->textures = w->textures;
    g->tex = calloc((size_t)w->textures + 1, sizeof *g->tex);
    g->cutout = calloc((size_t)w->textures + 1, 1);
    for (int i = 0; i < w->textures; i++) {
        XbTexture t;
        int comp = 0;
        if (xbworld_texture(w, i, &t) == 0) {
            WTRACE("  texture %d: %dx%d format %d mips %d", i, t.w, t.h, t.format, t.mips);
            g->tex[i] = gfx_gl_texture_xbox(&t, &comp);
            gfx_gl_texture_filter(&t);
            g->cutout[i] = (unsigned char)xbtex_has_holes(&t);
        }
        g->compressed += comp;
    }
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    g->white = gfx_gl_texture_rgba(1, 1, white);
    WTRACE("world_gl_init: index buffers");
    if (build_states(g, nbuf) != 0) return -1;   /* (needs the textures: the cut-outs) */
    WTRACE("world_gl_init: extras");
    build_extras(g, w);
    WTRACE("world_gl_init: water");
    water_init(g);
    water_boxes(g);
    WTRACE("world_gl_init: done");
    g->upload_s = (plat_ticks_us() - t0) / 1e6;
    return 0;
}

/* Is the box entirely outside one clip plane? (8 corners against the 6 planes in clip space) */
/* ---- decals (ClDecalManager: 0x4DF10..0x4E1F5, drawn by 0x48000) --------------------------
 * Each: {size, position, hold, fade, texture slot, age}. 0x48000 draws the level's nodes inside
 * the decal's box (x, y +- size / 2, z +- 2: 0x4E0D0 / 0x4DE20) again with vertex shader 2:
 * uv = (world x, y - centre) / size + 0.5 (the matrix T(-x, -y) S(1 / size) T(0.5, 0.5)),
 * colour c100 = (0, 0, 0, alpha) x the texture (no pixel shader: modulate), texture clamped,
 * alpha test GREATER (the reference 0x407db4 is set at run time: here > 0), depth EQUAL, no
 * depth writes, blended SRC_ALPHA / 1 - SRC_ALPHA: a dark mark. alpha = 1 while age <= hold,
 * then (hold + fade - age) / fade (0x4E050); gone after hold + fade (0x4DFB0). Here depth
 * LEQUAL with a small polygon offset (the same surfaces drawn again). */
static const char *DECAL_VS =
    "attribute vec3 a_pos;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec2 u_centre;\n"
    "uniform float u_size;\n"
    FOG_VS_DECL
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    FOG_VS_CALC("a_pos")
    "  v_uv = (a_pos.xy - u_centre) / u_size + 0.5;\n"
    "}\n";

static const char *DECAL_FS =
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"
    FOG_FS_DECL
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  float a = texture2D(u_tex, v_uv).a * u_alpha;\n"
    "  if (a <= 0.0)\n"
    "    discard;\n"
    "  vec4 o = vec4(0.0, 0.0, 0.0, a);\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = o;\n"
    "}\n";

static uint32_t decal_rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void world_gl_decal_textures(WorldGL *g, const uint8_t *d, size_t size)
{
    if (size < 8 || d[0] != 9) return;
    uint32_t tab = decal_rd32(d + 4);
    if ((size_t)tab + 4 > size) return;
    uint32_t n = decal_rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        uint32_t tag = decal_rd32(e), off = decal_rd32(e + 4), slot = decal_rd32(e + 8);
        if (tag != 1400 || slot > 3 || off >= size || g->decal_tex[slot]) continue;
        uint32_t end = tab;   /* the asset ends where the next one starts */
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = decal_rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        XbTexture t;
        if (xbtex_parse(d + off, NULL, d + end, &t) != 0) continue;
        g->decal_tex[slot] = gfx_gl_texture_xbox(&t, NULL);
        if (g->decal_tex[slot]) {
            glBindTexture(GL_TEXTURE_2D, g->decal_tex[slot]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!g->decal_program) {
        static const char *const attribs[] = { "a_pos", NULL };
        g->decal_program = gl_api_program_shared(DECAL_VS, DECAL_FS, attribs, "decals");
        if (g->decal_program) {
            g->du_mvp = glGetUniformLocation(g->decal_program, "u_mvp");
            g->du_tex = glGetUniformLocation(g->decal_program, "u_tex");
            g->du_centre = glGetUniformLocation(g->decal_program, "u_centre");
            g->du_size = glGetUniformLocation(g->decal_program, "u_size");
            g->du_alpha = glGetUniformLocation(g->decal_program, "u_alpha");
            g->du_fog = glGetUniformLocation(g->decal_program, "u_fog");
            g->du_fogcol = glGetUniformLocation(g->decal_program, "u_fogcol");
            g->du_eye = glGetUniformLocation(g->decal_program, "u_eye");
        }
    }
}

int world_gl_decal_add(WorldGL *g, int slot, float size, const float pos[3], int hold, int fade)
{
    if (g->decal_count >= 16 || slot < 0 || slot > 3 || size <= 0) return -1;   /* 0x4E0D0: at most 16 */
    struct WorldGLDecal *D = &g->decal[g->decal_count++];
    D->size = size;
    D->pos[0] = pos[0]; D->pos[1] = pos[1]; D->pos[2] = pos[2];
    D->hold = hold; D->fade = fade; D->slot = slot; D->age = 0;
    return 0;
}

void world_gl_decals_tick(WorldGL *g, int ms)
{
    /* 0x4DFB0: age += the tick; a decal past hold + fade is dropped (the last one moves in) */
    for (int i = 0; i < g->decal_count; ) {
        struct WorldGLDecal *D = &g->decal[i];
        D->age += ms;
        if (D->age > D->hold + D->fade) { *D = g->decal[--g->decal_count]; continue; }
        i++;
    }
}

static int box_outside(const float m[16], const float mn[3], const float mx[3]);
/* a leaf of a sector the game switched off (ShowSector; ClWorld's draw 0x45430 skips it) */
static int leaf_hidden(const WorldGL *g, const XbLeaf *L)
{
    return g->sector_on && L->sector >= 0 && L->sector < g->sector_on_count && !g->sector_on[L->sector];
}

/* ---- dynamic lights on the level (0x47950, decoded 2026-11-26) ----------------------------
 * The world registers each level node a dynamic light reaches with up to three of its lights
 * (0x47120; the light records as the characters' - colour +0x8, range +0x14, position +0x18)
 * and draws those nodes again after the level: vertex shader 8 gives each light's texture
 * coordinates (p - L) x 0.5 / range + 0.5 (the matrix T(-L) S(0.5 / range) T(0.5)), stages 0-2
 * look up a 64 x 64 x 64 volume (0x46EA0: 255 max(0, 1 - |2 i / 63 - 1|), i.e. 1 - distance /
 * range, border 0 outside), each times its light's colour (the per-stage constant), pixel
 * shader 5 adds them and multiplies by the surface texture (stage 3); blend ONE / ONE, depth
 * EQUAL. Here: per leaf in view, the (up to) three lights of light_gl_list whose sphere reaches
 * its box; the falloff computed in the pixel shader (the same 1 - d / r); no fog on this pass. */
static const char *LIGHT_VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "uniform mat4 u_mvp;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_p;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "  v_uv = a_uv;\n"
    "  v_p = a_pos;\n"
    "}\n";

static const char *LIGHT_FS =
    "uniform sampler2D u_tex;\n"
    "uniform float u_cut;\n"
    "uniform vec4 u_p0;\n"      /* position, 1 / range (0: none) */
    "uniform vec4 u_p1;\n"
    "uniform vec4 u_p2;\n"
    "uniform vec3 u_c0;\n"
    "uniform vec3 u_c1;\n"
    "uniform vec3 u_c2;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_p;\n"
    "void main()\n"
    "{\n"
    "  vec4 t = texture2D(u_tex, v_uv);\n"
    "  if (u_cut > 0.5 && t.a < 0.01)\n"
    "    discard;\n"
    "  vec3 l = u_c0 * max(1.0 - length(v_p - u_p0.xyz) * u_p0.w, 0.0)\n"
    "         + u_c1 * max(1.0 - length(v_p - u_p1.xyz) * u_p1.w, 0.0)\n"
    "         + u_c2 * max(1.0 - length(v_p - u_p2.xyz) * u_p2.w, 0.0);\n"
    "  gl_FragColor = vec4(t.rgb * l, 1.0);\n"
    "}\n";

int world_gl_level_lights = 1;
/* one program for the whole run, made when a light first reaches a level (compiling a shader
   costs vitaGL a noticeable moment: once, not with every level) */
static unsigned lights_prog;
static int lp_mvp, lp_tex, lp_cut, lp_p[3], lp_c[3];

static void lights_ready(void)
{
    if (!lights_prog) {
        static const char *const attribs[] = { "a_pos", "a_col", "a_uv", NULL };
        lights_prog = gl_api_program(LIGHT_VS, LIGHT_FS, attribs, "level lights");
        if (!lights_prog) { world_gl_level_lights = 0; return; }
        lp_mvp = glGetUniformLocation(lights_prog, "u_mvp");
        lp_tex = glGetUniformLocation(lights_prog, "u_tex");
        lp_cut = glGetUniformLocation(lights_prog, "u_cut");
        static const char *const pn[3] = { "u_p0", "u_p1", "u_p2" }, *const cn[3] = { "u_c0", "u_c1", "u_c2" };
        for (int k = 0; k < 3; k++) {
            lp_p[k] = glGetUniformLocation(lights_prog, pn[k]);
            lp_c[k] = glGetUniformLocation(lights_prog, cn[k]);
        }
    }
}

void world_gl_ready(WorldGL *g)
{
    lights_ready();
    for (int k = 0; k < 4; k++) world_prog(g, fog_case(), k & 1, k >> 1);
}

static void lights_draw(WorldGL *g, const float mvp[16])
{
    const XbWorld *w = g->world;
    g->lit_leaves = g->lit_draws = 0;
    if (!world_gl_level_lights || light_gl_count <= 0) return;
    /* the lights that reach the level's box at all (most frames: none or one or two) */
    int act[LIGHT_GL_MAX], na = 0;
    for (int i = 0; i < light_gl_count && i < LIGHT_GL_MAX; i++) {
        const PointLightGL *P = &light_gl_list[i];
        if (P->range <= 0) continue;
        float d2 = 0;
        for (int k = 0; k < 3; k++) {
            float c = P->pos[k] < w->min[k] ? w->min[k] : P->pos[k] > w->max[k] ? w->max[k] : P->pos[k];
            d2 += (c - P->pos[k]) * (c - P->pos[k]);
        }
        if (d2 < P->range * P->range) act[na++] = i;
    }
    if (!na) return;
    lights_ready();
    if (!lights_prog) return;
    int started = 0;
    int bound = -1;
    for (int l = 0; l < w->leaf_count; l++) {
        const XbLeaf *L = &w->leaf[l];
        if (g->leaf_vis[l] != 1) continue;
        /* the lights reaching this leaf (sphere against box), at most three (0x47120) */
        int pick[3], n = 0;
        for (int j = 0; j < na && n < 3; j++) {
            int i = act[j];
            const PointLightGL *P = &light_gl_list[i];
            float d2 = 0;
            for (int k = 0; k < 3; k++) {
                float c = P->pos[k] < L->min[k] ? L->min[k] : P->pos[k] > L->max[k] ? L->max[k] : P->pos[k];
                d2 += (c - P->pos[k]) * (c - P->pos[k]);
            }
            if (d2 < P->range * P->range) pick[n++] = i;
        }
        if (!n) continue;
        if (!started) {
            started = 1;
            glUseProgram(lights_prog);
            glUniformMatrix4fv(lp_mvp, 1, GL_FALSE, mvp);
            glUniform1i(lp_tex, 0);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glDepthMask(GL_FALSE);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.0f, -1.0f);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
            glDisable(GL_CULL_FACE);
            glActiveTexture(GL_TEXTURE0);
            for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
            glDisableVertexAttribArray(3);
        }
        for (int k = 0; k < 3; k++) {
            if (k < n) {
                const PointLightGL *P = &light_gl_list[pick[k]];
                glUniform4f(lp_p[k], P->pos[0], P->pos[1], P->pos[2], 1.0f / P->range);
                glUniform3f(lp_c[k], P->col[0], P->col[1], P->col[2]);
            } else {
                glUniform4f(lp_p[k], 0, 0, 0, 0);
                glUniform3f(lp_c[k], 0, 0, 0);
            }
        }
        g->lit_leaves++;
        for (int b = L->first_batch; b < L->first_batch + L->batch_count; b++) {
            const XbBatch *B = &w->batch[b];
            if (!g->batch_first[b]) continue;
            if (bound != B->texture) {
                glBindBuffer(GL_ARRAY_BUFFER, g->vbo[B->texture]);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[B->texture]);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
                glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 32, (const void *)12);
                glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)16);
                bound = B->texture;
                unsigned t = B->texture < g->textures && g->tex[B->texture] ? g->tex[B->texture] : g->white;
                glBindTexture(GL_TEXTURE_2D, t);
            }
            int cut = batch_cut(g, B);
            glUniform1f(lp_cut, cut ? 1.0f : 0.0f);
            glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)B->index_count, GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)(2u * g->batch_first[b]));
            g->draws++;
            g->lit_draws++;
        }
    }
    if (!started) return;
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

/* ---- the see-through level batches (0x47E10, decoded 2026-11-26) ---------------------------
 * A batch whose texture word has bit 31 set is not drawn with the solid ones: 0x47170 puts it in
 * a list drawn after them with vertex shader 1 - texture x the vertex colour, alpha = the
 * constant c100.w = 0.675 (0x18d738) - blended SRC_ALPHA / 1 - SRC_ALPHA, alpha-tested, no
 * light map, wrap and culling by the batch's flags as usual. Only 21ORTH1 has such batches
 * (106, all with its texture 8). Drawn here with the level's own program (vertex colour, no
 * light map) and the alpha fixed through the u_mode y = 2 case of its fragment shader. */
static void blended_draw(WorldGL *g, const float mvp[16])
{
    const XbWorld *w = g->world;
    if (!g->blend_waiting) return;
    g->blend_waiting = 0;
    glUseProgram(g->program);
    fog_gl_uniforms(g->u_fog, g->u_fogcol, g->u_eye, 1);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, mvp);
    glUniform1i(g->u_tex, 0);
    glUniform2f(g->u_uvoff, 0, 0);
    glUniform2f(g->u_mode, 0, 2.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);      /* (as the game: the floor takes the shadows) */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    for (int a = 0; a < 4; a++) glEnableVertexAttribArray((GLuint)a);
    int bound = -1;
    for (int l = 0; l < w->leaf_count; l++) {
        const XbLeaf *L = &w->leaf[l];
        if (g->leaf_vis[l] != 1) continue;
        for (int b = L->first_batch; b < L->first_batch + L->batch_count; b++) {
            const XbBatch *B = &w->batch[b];
            if (!B->blended || !g->batch_first[b]) continue;
            if (bound != B->texture) {
                glBindBuffer(GL_ARRAY_BUFFER, g->vbo[B->texture]);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[B->texture]);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
                glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 32, (const void *)12);
                glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)16);
                glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
                bound = B->texture;
                unsigned t = B->texture < g->textures && g->tex[B->texture] ? g->tex[B->texture] : g->white;
                glBindTexture(GL_TEXTURE_2D, t);
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, B->flags & 1 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, B->flags & 2 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)B->index_count, GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)(2u * g->batch_first[b]));
            g->draws++;
            g->blended_drawn++;
        }
    }
    for (int a = 0; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glUniform2f(g->u_mode, 0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

static void decals_draw(WorldGL *g, const float mvp[16])
{
    const XbWorld *w = g->world;
    g->decals_drawn = 0;
    if (!g->decal_count || !g->decal_program) return;
    glUseProgram(g->decal_program);
    fog_gl_uniforms(g->du_fog, g->du_fogcol, g->du_eye, 1);
    glUniformMatrix4fv(g->du_mvp, 1, GL_FALSE, mvp);
    glUniform1i(g->du_tex, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glEnableVertexAttribArray(0);
    for (int a = 1; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    for (int i = 0; i < g->decal_count; i++) {
        const struct WorldGLDecal *D = &g->decal[i];
        if (!g->decal_tex[D->slot]) continue;
        float alpha = D->age <= D->hold ? 1.0f : D->fade > 0 ? (float)(D->hold + D->fade - D->age) / (float)D->fade : 0.0f;
        if (alpha <= 0) continue;
        float h = D->size * 0.5f;
        float mn[3] = { D->pos[0] - h, D->pos[1] - h, D->pos[2] - 2.0f }, mx[3] = { D->pos[0] + h, D->pos[1] + h, D->pos[2] + 2.0f };
        if (box_outside(mvp, mn, mx)) continue;
        glBindTexture(GL_TEXTURE_2D, g->decal_tex[D->slot]);
        glUniform2f(g->du_centre, D->pos[0], D->pos[1]);
        glUniform1f(g->du_size, D->size);
        glUniform1f(g->du_alpha, alpha);
        int bound = -1;
        for (int l = 0; l < w->leaf_count; l++) {
            const XbLeaf *L = &w->leaf[l];
            if (g->leaf_vis[l] >= 2) continue;
            if (L->max[0] < mn[0] || L->min[0] > mx[0] || L->max[1] < mn[1] || L->min[1] > mx[1] ||
                L->max[2] < mn[2] || L->min[2] > mx[2]) continue;
            for (int b = L->first_batch; b < L->first_batch + L->batch_count; b++) {
                const XbBatch *B = &w->batch[b];
                if (!g->batch_first[b]) continue;
                if (bound != B->texture) {
                    glBindBuffer(GL_ARRAY_BUFFER, g->vbo[B->texture]);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[B->texture]);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
                    bound = B->texture;
                }
                glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)B->index_count, GL_UNSIGNED_SHORT,
                               (const void *)(uintptr_t)(2u * g->batch_first[b]));
                g->draws++;
            }
        }
        g->decals_drawn++;
    }
    glDisableVertexAttribArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

static int box_outside(const float m[16], const float mn[3], const float mx[3])
{
    int out[6] = { 0 };
    for (int c = 0; c < 8; c++) {
        float p[3] = { c & 1 ? mx[0] : mn[0], c & 2 ? mx[1] : mn[1], c & 4 ? mx[2] : mn[2] };
        float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        float y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        float z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        float ww = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        out[0] += x < -ww; out[1] += x > ww; out[2] += y < -ww;
        out[3] += y > ww;  out[4] += z < -ww; out[5] += z > ww;
    }
    for (int k = 0; k < 6; k++) if (out[k] == 8) return 1;
    return 0;
}

int world_gl_view_sector = -1;
/* (src/game/world/sectors.c: ClWorld's portals) */
int world_portal_view(const float m[16], const float eye[3], int sector, uint8_t *seen, float (*rect)[4], int max);
int world_portal_box_seen(int sector, const float mn[3], const float mx[3]);
void world_portal_view_off(void);
int world_screen_rect(const float m[16], const float mn[3], const float mx[3], float r[4]);

/* which leaves are in view: for each clip plane the box's corner furthest inside (the box is out
   when that one is outside, as box_outside's eight corners). A world with portals: only the leaves of the sectors the
   portal walk reached from the view's sector, and of those only what lies within the openings it was seen through */
static void leaves_in_view(WorldGL *g, const float m[16])
{
    const XbWorld *w = g->world;
    static uint8_t seen[256];
    static float rect[256][4];
    int portals = world_gl_view_sector >= 0 ? world_portal_view(m, view_eye, world_gl_view_sector, seen, rect, 256) : 0;
    if (!portals) world_portal_view_off();
    float pl[6][4];
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < 4; k++) pl[i][k] = m[k * 4 + 3] + (i & 1 ? -m[k * 4 + i / 2] : m[k * 4 + i / 2]);
    for (int l = 0; l < w->leaf_count; l++) {
        const XbLeaf *L = &w->leaf[l];
        if (leaf_hidden(g, L)) { g->leaf_vis[l] = 2; continue; }
        int in = 1;
        for (int i = 0; i < 6 && in; i++) {
            const float *p = pl[i];
            in = (p[0] >= 0 ? L->max[0] : L->min[0]) * p[0] + (p[1] >= 0 ? L->max[1] : L->min[1]) * p[1] +
                 (p[2] >= 0 ? L->max[2] : L->min[2]) * p[2] + p[3] >= 0.0f;
        }
        if (in && portals && L->sector >= 0 && L->sector < portals) {
            float r[4];
            const float *v = rect[L->sector];
            in = seen[L->sector] && world_screen_rect(m, L->min, L->max, r) && r[0] < v[2] && r[2] > v[0] && r[1] < v[3] && r[3] > v[1] &&
                 world_portal_box_seen(L->sector, L->min, L->max);
            if (!in) { g->leaf_vis[l] = seen[L->sector] ? 0 : 3; continue; }
        }
        g->leaf_vis[l] = (unsigned char)in;
        g->leaves_drawn += in;
    }
}

/* a stretch of batches out of view this short (indices) between two in view is drawn along with
   them: cheaper than another draw. Only off the screen, never of a sector that is off or that the portals hide (16ROHAN2's
   start: the walls of a sector not seen, kept between pieces of the hill in front, floated over it) */
#define BRIDGE_INDICES 160

void world_gl_draw(WorldGL *g, const float mvp[16])
{
    const XbWorld *w = g->world;
    g->draws = g->leaves_drawn = g->triangles = 0;
    leaves_in_view(g, mvp);
    for (int b = 0; b < w->batch_count && !g->blend_waiting; b++)
        g->blend_waiting = w->batch[b].blended && g->leaf_vis[w->batch[b].leaf] == 1;   /* drawn by blended_draw */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    /* back faces culled except for render-flag bit 2 (two-sided); counter-clockwise = front
       (formats session, batch loop 0x47840 / cull state 0x114f20) */
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glDisable(GL_CULL_FACE);     /* (both sides: below) */
    int wrap_flags = -1, prog = -1, bound_buf = -1;
    unsigned bound_tex = 0, bound_lm = 0;
    const int fog = fog_case();
    for (int a = 0; a < 4; a++) glEnableVertexAttribArray((GLuint)a);
    glActiveTexture(GL_TEXTURE0);
    for (int s = 0; s < g->state_count; s++) {
        const struct WorldGLState *S = &g->state[s];
        int set = 0;
        for (int i = S->first_item, end = S->first_item + S->items; i < end;) {
            if (g->leaf_vis[g->item[i].leaf] != 1) { i++; continue; }
            /* from here to the last batch in view with only short stretches out of view between
               (never one of a sector that is off or hidden by the portals) */
            uint32_t first = g->item[i].first, stop = first + g->item[i].count;
            for (i++; i < end; i++) {
                const struct WorldGLItem *I = &g->item[i];
                int vis = g->leaf_vis[I->leaf];
                if (vis == 1) stop = I->first + I->count;
                else if (vis >= 2 || I->first + I->count - stop > BRIDGE_INDICES) break;
            }
            if (!set) {
                set = 1;
                int p = S->cut * 3 + S->lit;
                if (p != prog) {
                    prog = p;
                    world_prog_use(g, fog, S->cut, S->lit, mvp);
                    /* the cut-outs (0x471F0): what is wholly see-through is left out (alpha > 0), the rest solid: no blending
                       (with it the sky shone white round every leaf) */
                }
                if (bound_buf != S->texture) {
                    glBindBuffer(GL_ARRAY_BUFFER, g->vbo[S->texture]);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[S->texture]);
                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
                    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 32, (const void *)12);
                    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)16);
                    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
                    bound_buf = S->texture;
                }
                unsigned t = S->texture < g->textures && g->tex[S->texture] ? g->tex[S->texture] : g->white;
                if (t != bound_tex) {
                    glBindTexture(GL_TEXTURE_2D, t);
                    bound_tex = t;
                    wrap_flags = -1;
                }
                /* render flags: bit 0 = wrap U, bit 1 = wrap V (else clamp). Bit 2 says two-sided, but the game draws
                   every batch so: its "Backface cull" setting (0x407DB8) is off and nothing turns it on */
                if ((int)(S->flags & 3) != wrap_flags) {
                    wrap_flags = (int)(S->flags & 3);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_flags & 1 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_flags & 2 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                }
                if (S->lightmap >= 0 && g->tex[S->lightmap] != bound_lm) {
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, g->tex[S->lightmap]);
                    glActiveTexture(GL_TEXTURE0);
                    bound_lm = g->tex[S->lightmap];
                }
            }
            glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)(stop - first), GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(2u * first));
            g->draws++;
            g->triangles += (int)(stop - first) - 2;
        }
    }
    glDisable(GL_BLEND);
    for (int a = 0; a < 4; a++) glDisableVertexAttribArray((GLuint)a);
    glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void world_gl_free(WorldGL *g)
{
    for (int k = 0; k < 4; k++) if (g->decal_tex[k]) glDeleteTextures(1, &g->decal_tex[k]);
    g->decal_program = 0;   /* shared programs: kept for the whole run */
    const XbWorld *w = g->world;
    int nbuf = w ? (w->vertex_buffers > w->index_buffers ? w->vertex_buffers : w->index_buffers) : 0;
    for (int i = 0; i < nbuf; i++) {
        if (g->vbo[i]) glDeleteBuffers(1, &g->vbo[i]);
        if (g->ibo[i]) glDeleteBuffers(1, &g->ibo[i]);
    }
    WTRACE("world_gl_free: buffers deleted");
    for (int i = 0; i < g->textures; i++) if (g->tex[i]) gfx_gl_texture_free(g->tex[i]);
    WTRACE("world_gl_free: %d textures deleted", g->textures);
    if (g->white) gfx_gl_texture_free(g->white);
    for (int i = 0; i < 6; i++) if (g->sky_tex[i]) gfx_gl_texture_free(g->sky_tex[i]);
    for (int i = 0; i < 8; i++) if (g->cloud_tex[i]) gfx_gl_texture_free(g->cloud_tex[i]);
    WTRACE("world_gl_free: sky, clouds deleted");
    if (g->extra_vbo) glDeleteBuffers(1, &g->extra_vbo);
    g->water_vbo = 0;   /* water_vbo_all stays for the whole program */
    free(g->water_box);
    free(g->water_pos); free(g->water_base); free(g->water_high); free(g->water_wave);
    for (int f = 0; f < 6; f++) if (g->sky_refl_tex[f]) glDeleteTextures(1, &g->sky_refl_tex[f]);
    if (g->extra_ibo) glDeleteBuffers(1, &g->extra_ibo);
    WTRACE("world_gl_free: extras deleted");
    free(g->group);
    free(g->water_sim);
    g->water_nrm = 0;   /* water_nrm_all stays for the whole program */
    g->water_program = g->env_program = g->program = 0;
    WTRACE("world_gl_free: programs deleted");
    free(g->vbo); free(g->ibo); free(g->tex); free(g->cutout);
    free(g->batch_first); free(g->item); free(g->state); free(g->leaf_vis);
    memset(g, 0, sizeof *g);
}

void world_gl_camera_basis(float yaw, float pitch, float fwd[3], float right[3], float up[3])
{
    float f[3] = { cosf(pitch) * cosf(yaw), cosf(pitch) * sinf(yaw), sinf(pitch) };
    float r[3] = { f[1], -f[0], 0 };
    float rl = sqrtf(r[0] * r[0] + r[1] * r[1]);
    if (rl < 1e-6f) { r[0] = 1; r[1] = 0; rl = 1; }
    r[0] /= rl; r[1] /= rl;
    float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
    for (int k = 0; k < 3; k++) {
        if (fwd) fwd[k] = f[k];
        if (right) right[k] = r[k];
        if (up) up[k] = u[k];
    }
}

void world_gl_camera(float m[16], const float eye[3], float yaw, float pitch, float fov_deg,
                     float aspect, float zn, float zf)
{
    /* view: forward f (Z up), right r = f x up, true up u = r x f */
    float f[3] = { cosf(pitch) * cosf(yaw), cosf(pitch) * sinf(yaw), sinf(pitch) };
    float r[3] = { f[1], -f[0], 0 };
    float rl = sqrtf(r[0] * r[0] + r[1] * r[1]);
    if (rl < 1e-6f) { r[0] = 1; r[1] = 0; rl = 1; }
    r[0] /= rl; r[1] /= rl;
    float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
    float v[16] = { r[0], u[0], -f[0], 0,  r[1], u[1], -f[1], 0,  r[2], u[2], -f[2], 0,
                    -(r[0] * eye[0] + r[1] * eye[1] + r[2] * eye[2]),
                    -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]),
                    (f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2]), 1 };
    float t = 1.0f / tanf(fov_deg * 3.14159265f / 360.0f);
    float p[16] = { t / aspect, 0, 0, 0,  0, t, 0, 0,  0, 0, (zf + zn) / (zn - zf), -1,
                    0, 0, 2 * zf * zn / (zn - zf), 0 };
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += p[k * 4 + rr] * v[c * 4 + k];
            m[c * 4 + rr] = s;
        }
}

void world_gl_free_shared(void)
{
    if (water_nrm_all) glDeleteTextures(1, &water_nrm_all);
    if (water_vbo_all) glDeleteBuffers(1, &water_vbo_all);
    water_nrm_all = water_vbo_all = 0;
}
