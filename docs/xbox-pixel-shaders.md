# The Xbox pixel shaders, in GLSL

Status 2026-11-21: all 28 extracted and translated; **checked on the PC (compile + 52 pixel
checks) and with vitaGL in Vita3K (28 of 28 compile and link)**. Not yet used by a renderer.

## What they are

The Xbox game has no pixel shader programs in the modern sense: the NV2A GPU combines textures and
colours with **register combiners**, 1 to 8 "stages" of multiply / add / dot products on a few
registers, then a final combiner. The game defines **28 such setups** as XDK `D3DPIXELSHADERDEF`
records in the program's data (0x1BB3E0 to 0x1BCD30, 0xF0 bytes each). A table at 0x1BCE20 points to
them, and 0xE1FC0 selects one by number (docs/xbox-render-functions.md).

| Files | |
|---|---|
| `tools/xbox/pixel_shaders.py` | reads the definitions from `Default.xbe`, writes everything below |
| `<build>/shaders/xbox/xbox_ps_NN.frag` | one GLSL ES 1.00 fragment shader per definition (00-27) |
| `<build>/shaders/xbox/xbox_ps.h` | per shader: default constants, constant mappings, stage count, texture modes |
| `<build>/shaders/xbox/xbox_ps.txt` | a readable listing of every program, stage by stage |
| `tests/ps_check.c` + `<build>/shaders/xbox/xbox_ps_expect.txt` | the PC check: `ps_check <build>/shaders/xbox <build>/shaders/xbox/xbox_ps_expect.txt` |
| `tests/vita/vita_test.c` (`pixel_shader_test`) | the vitaGL check (in `LOTRTest.vpk`, `app0:shaders/`) |

All of these are made at build time from the user's own `Default.xbe` (`tools/xbox/shaders.cmake`, the cmake option `LOTR_XBE`) into `<build>/shaders/xbox/`; being made from the game, they are never kept in git. By hand: `python -I tools/xbox/pixel_shaders.py <disc>/xbox/Default.xbe <out dir> --expect <out dir>/xbox_ps_expect.txt`

## What the 28 do (read from xbox_ps.txt; probable uses in brackets)

| Shaders | Program | Probable use |
|---|---|---|
| 00 | vertex colour | untextured geometry, debug lines |
| 01, 06, 15, 18 | texture x vertex colour (06 / 15 / 18: alpha only from the texture) | the common case: HUD, particles, single-texture world |
| 02 | constant x texture x vertex colour | tinted draws |
| 03, 04, 16, 17, 19, 20 | two textures multiplied (04 / 17 / 19: x2), x vertex colour | world "split texture": base x lightmap / detail map |
| 05 | four textures, each blended in by its alpha and a constant | terrain blending (several ground textures in one pass) |
| 07, 08, 09 | 5-6 stages: diffuse x texture plus a specular term scaled by V1.a | lit props / characters with specular |
| 10, 11, 12 | 7-8 stages with expand-normal inputs and constants | water (WORLD WATER base / environment) or bump effects |
| 13, 14 | dot-product texture modes: a dependent lookup (DOTPRODUCT then DOT_ST) | heat haze / environment distortion |
| 21-27 | specular (V1 x a texture's alpha) added to texture x colour, then the **final combiner mixes in fog** | fogged, specular world and props |

All 28 use separate constants per stage (`PS_COMBINERCOUNT_UNIQUE_C0 / C1`) and the MSB mux rule.
The constants in the definitions are 0: the game sets them at run time with
`SetPixelShaderConstant`, through the mappings stored in `xbox_ps.h` (`c0_map`, `c1_map`: one
nibble per stage = the D3D constant register, F = none). Only shaders 02, 05, 10, 11 and 12 read
constants.

## The GLSL interface

The translated shaders expect these from the vertex shaders and the renderer:

```
varying vec4 v_col0, v_col1;          V0 diffuse, V1 specular (one declaration per line in the files)
varying vec4 v_tex0..v_tex3;          stage 0-3 texture coordinates (projective: xy / w)
varying float v_fog;                  fog factor, 1 = no fog (the FOG register's alpha)
uniform sampler2D u_tex0..u_tex3;
uniform vec4 u_c0[8], u_c1[8];        per-stage constants (D3DCOLOR -> RGBA 0..1)
uniform vec4 u_fc0, u_fc1;            final combiner constants
uniform vec3 u_fog_color;
uniform vec2 u_alpha_test;            x: 0 off, 1 GEQUAL, 2 GREATER; y: reference 0..1
```

Semantics follow the NV2A as TooTawersRecomp implements it for this game
(`src/kernel/nv2a_d3d11_ps.inc`). Each stage computes AB, CD and AB+CD (or a mux on r0.a) with the
input mappings unsigned / invert / expand / half-bias / signed / negate. Results are scaled
(x2, x4, /2, bias) and clamped to [-1, 1]. `r0.a` starts as `t0.a`, and the final combiner is
A*B + (1-A)*C + D with E*F and V1+R0.

## How it was checked

1. **PC** (`ps_check`, desktop OpenGL in GLSL ES 1.00 mode): 28 of 28 compile and link. Each
   shader that has no dependent lookups (26) is then drawn with two sets of fixed inputs: vertex
   colours, 1x1 textures, fog and test constants. The pixel is compared with the value from an
   independent evaluator in `pixel_shaders.py` (a register file with per-component arithmetic,
   written separately from the GLSL generator). Result: **52 of 52 match** within 8-bit rounding.
2. **vitaGL** (the Vita test app in Vita3K): **28 of 28 compile and link** with vitaGL's GLSL
   translator and the Vita's shader compiler (`libshacccg`), 8.4 s for all 28 in Vita3K.

Not checked yet: the dependent-lookup shaders 13 and 14 are only compile-checked (their texel
depends on texture coordinates). The dot-product input mapping is an approximation
(`PSDotMapping`: 0 = as is, otherwise x*2-1; the D3D signed mapping differs by under 1 %). The
shaders have not yet been compared with the game's own pictures; that waits for a renderer that
draws real geometry.

## vitaGL lessons (also for the vertex shaders to come)

- vitaGL translates GLSL ES 1.00 to Cg. Write it plainly, as the generated files do: no
  `#version` / `precision` line, no preprocessor, one declaration per line, `texture2D` only,
  register names that are not Cg words (`FOG`, `COLOR`... are semantics in Cg).
- A **vertex shader that reads a varying it has written** (`v_tex1 = v_tex0;`), with several
  varyings declared on one line, **crashed the program link** in Vita3K (found by bisecting with
  probe shaders). Write each varying from inputs or constants.
- Compiling costs ~0.3 s per program in Vita3K. On the console it will be more, so the renderer
  should compile all 28 once at start-up (vitaGL's shader cache on `ux0:` keeps them for the next run).
