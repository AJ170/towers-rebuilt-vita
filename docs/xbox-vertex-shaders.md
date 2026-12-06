# The Xbox vertex shaders, in GLSL

Status 2026-11-21: all 67 extracted and translated. **Checked on the PC: 67 of 67 compile; 134
runs match an independent evaluator on every output. With vitaGL in Vita3K: 67 of 67 compile and
link.** Not yet used by a renderer.

## What they are

Every draw the Xbox game makes runs a vertex program on the NV2A GPU (docs/renderer.md). These
programs are microcode: 128-bit instructions, each with a vector operation (MOV MUL ADD MAD DP3
DPH DP4 DST MIN MAX SLT SGE ARL) and a scalar one (MOV RCP RCC RSQ EXP LOG LIT) side by side. They
use 16 temporaries, 192 constants and relative addressing through `a0.x`. At start-up the game
creates **67** of them (0xE2620 -> 0xE2030 -> D3D `CreateVertexShader`):

- the microcode of program i is at the pointer table 0x1C2C20[i], copied to the GPU unchanged;
- its stream declaration is at 0x1C2D30 + 32 * i: which vertex registers come from the vertex
  data, in what format (FLOAT2/3/4, D3DCOLOR);
- the handles go to the table at 0x4B81E8, from which 0xE2000 selects one per draw.

None of the 67 writes constants, so all can run as GPU vertex shaders.

| Files | |
|---|---|
| `tools/xbox/vertex_shaders.py` | reads them from `Default.xbe`, writes everything below |
| `<build>/shaders/xbox/xbox_vs_NN.vert` | one GLSL ES 1.00 vertex shader per program (00-66), each instruction commented |
| `<build>/shaders/xbox/xbox_vs.h` | per program: vertex format (declaration), inputs read, outputs written, constant range |
| `<build>/shaders/xbox/xbox_vs.txt` | a disassembly of all 67 |
| `tests/vs_check.c` + `<build>/shaders/xbox/xbox_vs_expect.txt` | the PC check: `vs_check <build>/shaders/xbox <build>/shaders/xbox/xbox_vs_expect.txt` |
| `tests/vita/vita_test.c` (`vertex_shader_test`) | the vitaGL check (`app0:shaders/` in `LOTRTest.vpk`) |

All of these are made at build time from the user's own `Default.xbe` (`tools/xbox/shaders.cmake`, the cmake option `LOTR_XBE`) into `<build>/shaders/xbox/`; being made from the game, they are never kept in git. By hand: `python -I tools/xbox/vertex_shaders.py <disc>/xbox/Default.xbe <out dir> --expect <out dir>/xbox_vs_expect.txt`

## What the 67 do (read from xbox_vs.txt; uses in brackets are probable)

| Programs | Inputs -> outputs | What the code does |
|---|---|---|
| 00-07, 39-41, 54-57, 64-66 | position, colour, 1-2 texture coordinates -> position, colour, textures (some: fog) | transform by a 4x4 matrix (c96-c99) and pass colour and coordinates through; the fog variants compute a fog distance (SLT / MAX / MIN, EXP) [world, props, effects] |
| 08, 46-48 | position (+ coordinates) -> 3-4 generated texture coordinates | texture coordinates made from the position by matrices up to c110 [projected textures, reflections, water] |
| 09-11 | position, one coordinate pair | DPH transform, optional fog [simple geometry] |
| **12-29** | position, normal, coordinates, **bone indices + weights** -> position, colours, fog, 2-3 textures | **skinned characters**: two bones blended (ARL on the indices, the 3x4 bone matrices through relative addressing), normals transformed, **4 directional lights + ambient**; 18-29 add specular through LIT [characters: ClNoamFigure] |
| 30-32, 58-60 | position, normal, coordinates -> lit colour(s), textures | normalised normals (RSQ), several lights (DP3, MAX), 58-60 with a specular colour [lit props] |
| 33 | position, colour -> position, colour, **point size** | point sprites [particles] |
| 34, 35, 53 | position, coordinates | transforms with many DPH (several matrices) [batched / instanced geometry] |
| 36, 37, 38 | already-transformed position, colour / coordinates | 2-3 MOVs: screen-space pass-through [HUD, 2D, full-screen passes] |
| 42-45, 49-52 | position, coordinates, relative constants c96-c141 | per-instance matrices picked through a0 [foliage / plants, repeated objects] |
| 61-63 | position only -> position (+ colour) | transform only [shadow volumes, stencil and depth passes] |

## The GLSL interface

```
attribute vec4 a_v0..a_v15;        the registers the program reads (xbox_vs.h: which, and their formats)
uniform vec4 u_c[192];             the constants in hardware numbering: D3D constant cN -> u_c[N + 96]
uniform vec3 u_viewport;           2 / surface width, 2 / surface height, 1 / maximum depth
uniform vec4 u_fog;                x: 0 off, 1 linear, 2 exp, 3 exp2; y, z: the GPU's fog parameters
varying v_col0, v_col1, v_tex0..v_tex3 (vec4), v_fog (float)    what the pixel shaders read
```

- **Position:** the game's programs end with D3D's screen-space step (the divide by w through
  RCC), so their position output is in window coordinates. The shader turns it back into clip
  space with `u_viewport`, as TooTawersRecomp does, with GL's -w..w depth range.
- **Colours** are clamped to 0..1 as the GPU does. D3DCOLOR vertex data is stored B, G, R, A; the
  renderer must pass it as R, G, B, A (convert when a level is loaded).
- **Fog:** the NV2A computes the fog factor per pixel from the fog coordinate. The shader computes
  it per vertex (the same formulas as the recomp) and the pixel shaders mix it in. That is exact
  for linear fog and an approximation for exp / exp2.
- **Relative addressing** out of range: the shader clamps the index to 0..191. The NV2A returns
  (0, 0, 0, 1) there; a correct program never does it.

## How it was checked

1. **PC** (`vs_check`, desktop OpenGL in GLSL ES 1.00 mode): 67 of 67 compile and link. Each
   program is then run on the GPU for one vertex, with two sets of random inputs and all 192
   constants random. Each of its 8 outputs is read back exactly through a 1x1 float render target
   (clip position, both colours, four texture coordinates, fog factor). They are compared with an
   independent evaluator in `vertex_shaders.py` (a register machine run instruction by instruction
   in double precision). Result: **134 of 134 runs match** (within 1e-3 relative). A deliberately
   wrong expectation is caught.
2. **vitaGL** (the Vita test app in Vita3K): **67 of 67 compile and link**, each with pixel shader
   01. That took 26.8 s in Vita3K, plus 9 s for the pixel shaders.

Not checked yet: the shaders against the game's own pictures; that waits for the renderer. The
evaluator and the GLSL share my reading of the instruction set (both follow TooTawersRecomp's
interpreter, which runs the game correctly), so a misreading common to both would not show. The
disassembly reading sensibly (the MVP transform, two-bone skinning with four lights) is the check
on that.

## For the renderer

- **Compile all 95 shaders once at start-up.** It takes over half a minute in Vita3K and longer on
  the console. vitaGL can keep compiled shaders in a cache on `ux0:`, so later starts are quick;
  this needs measuring on the real Vita.
- A draw = vertex program N + pixel shader M + the constants the game set (`SetVertexShaderConstant`,
  0x116A40 / 0x116AA0 / 0x116C30) + the textures. The ported drawing code (docs/xbox-render-functions.md)
  provides all four.
