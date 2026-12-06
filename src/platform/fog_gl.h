/* Distance fog shared by the world, water and prop shaders (PC OpenGL and vitaGL).
 *
 * Decoded (docs/world-rendering.md "Fog"): the level's fog block (world header +0x50, read by the
 * world loader 0x437B5): u16 function (0 "LIN", 1 / 2 exponential: vertex shader 56 / 57), a flag
 * (bit 17), float density, float start distance, R, G, B bytes; fog is on when the block exists
 * (GRAPHICS/Fog/Enable). The game turns them into vertex-shader constant c100 = (1 / depth of
 * the start distance, LIN: 1 / density, EXP: density / ln 2, 0, 1) (0xE19E0 / 0xE1C20).
 *
 * Inferred (not read): the shape of the curve over distance d. Taking the shaders' depth ratio
 * as start / d (the only reading in which the fog grows with distance):
 *     ratio r = min(start / d, 1)
 *     LIN: visibility f = min(r / density, 1)          (clear to start / density, then ~1 / d)
 *     EXP: visibility f = exp(-(1 - r) x density)     (clear to start, at most 1 - e^-density fog)
 *     colour = mix(fog colour, colour, f)
 * To be compared with the original once a picture of the same view is at hand. */
#ifndef LOTR_FOG_GL_H
#define LOTR_FOG_GL_H

typedef struct {
    int on, func;                   /* func 0 linear, else exponential */
    float start, density, col[3];   /* colour 0..1 */
    float eye[3];                   /* this frame's camera (world_gl_render sets it) */
} FogGL;

extern FogGL fog_gl;                /* the current level's fog (world_gl.c owns it) */
extern int fog_gl_enabled;          /* 1 (default): draw fog where the level has it */

/* GLSL pieces in vitaGL's plain style */
#define FOG_VS_DECL "uniform vec3 u_eye;\n" "varying float v_fogd;\n"
#define FOG_VS_CALC(pos) "  v_fogd = length(" pos " - u_eye);\n"
#define FOG_FS_DECL "uniform vec4 u_fog;\n" "uniform vec3 u_fogcol;\n" "varying float v_fogd;\n"
/* (fv: how much of the colour the fog leaves. What is drawn solid puts it into the picture's alpha, for the shadows) */
#define FOG_FS_APPLY(var) \
    "  float fv = 1.0;\n" \
    "  if (u_fog.w > 0.5) {\n" \
    "    float fr = min(u_fog.y / max(v_fogd, 0.001), 1.0);\n" \
    "    fv = (u_fog.x < 0.5) ? min(fr / u_fog.z, 1.0) : exp((fr - 1.0) * u_fog.z);\n" \
    "    " var ".rgb = mix(u_fogcol, " var ".rgb, fv);\n" \
    "  }\n"

/* Upload the fog uniforms (locations may be -1); on = 0 switches fog off for this draw. */
void fog_gl_uniforms(int u_fog, int u_fogcol, int u_eye, int on);

#endif
