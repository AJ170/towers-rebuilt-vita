# Renderer: what the Xbox draws, and how the Vita will draw it

Status 2026-11-21: analysis only (whole-frame numbers and the game's render states measured), plus the groundwork that exists (`src/platform/gfx_gl.c`, one
fixed-function GL path that runs unchanged on the PC through SDL2 + OpenGL and on the Vita through
vitaGL; `tests/gl_demo`, `tests/vita/vita_test.c`).

**In short:** the Xbox game draws everything with small GPU programs (vertex programs and
"register combiner" pixel setups), a handful of texture formats, render-to-texture for effects,
and stencil shadows for characters. The Vita port should not imitate Direct3D 8 or the Xbox GPU;
it should port the game's own drawing code (world, characters, effects) onto a small renderer of
our own, written once in GLSL for vitaGL and run on the PC with the same code.

## 1. Sources and how far each goes

| Source | What it gave | Limits |
|---|---|---|
| PS2 `SLUS_205.78` symbols (`tools/formats/elfsyms.py`) | the game-side renderer classes and their method names (section 3) | PS2 code: GS / VU1 microcode instead of D3D; the Xbox classes are D3D8 rewrites with the same roles |
| TooTawersRecomp `src/kernel/nv2a_*.c/inc` (read only) | how the Xbox frame really reaches the GPU, game-specific notes (shadows, heat haze, depth-as-texture) | written for running the game, not documenting it |
| TooTawersRecomp's method counter (`RECOMP_METHOD_HIST=1`, in play in 04BALIN1) | **whole-frame totals**: draws, vertex and index words, constants per frame (section 2.3) | counts only, no per-draw detail |
| TooTawersRecomp frame captures (`RECOMP_CAPTURE`; 10 frames of 04BALIN1 and 01WEAT1, decoded with `tools/xbox/nv2a_capture.py`) | per-draw states of the effects / particles / HUD part: vertex programs, combiner stages, textures, blending, targets | **partial:** ~200 of ~730 draws per frame; the world and character batches never reach the recorder (also with `RECOMP_GPU_SYNC=1`) |
| The Xbox code itself: `tools/ghidra/D3DCallers.java` (game -> library calls), `tools/xbox/xbe_regwrites.py` (GPU registers set at each call) | the 52 D3D functions the game calls, from ~330 game functions; every render state the game sets, with its values (section 2.4) | the game functions have no names yet (only 4 of the 330 are in the PS2 match table) |
| xboxrecomp `src/d3d/` + `docs/technical/d3d-translation.md` | the D3D8 API surface and Xbox texture format codes | generic layer for other titles; **The Two Towers does not use it** (below) |

### How the Xbox frame reaches the GPU

The XDK's Direct3D 8 is a static library inside `Default.xbe` (game data 0x122E00-0x1275B0, device
global at 0x124930). Each D3D call writes NV2A GPU commands into a "pushbuffer". TooTawersRecomp
does **not** translate D3D calls for this game (its `src/d3d` COM layer is for other titles): it
runs the lifted D3D library as game code and replays the resulting pushbuffer on Direct3D 11
(`nv2a_pb_exec.c`, `nv2a_d3d11.inc`; vertex programs `nv2a_d3d11_vp.inc`, combiners
`nv2a_d3d11_ps.inc`). Its `twotowers/src/d3d_native.inc` names the hottest library entry points:

| Xbox address | D3D8 function |
|---|---|
| 0x00118440 | `DrawVertices(primitive, first, count)` |
| 0x001184E0 | `DrawIndexedVertices(primitive, count, u16 indices)` |
| 0x00118300 | `DrawIndexedVerticesUP` (indexed vertices copied into the pushbuffer) |
| 0x00116A40 | one vertex shader constant (`SetVertexShaderConstant`) |
| 0x0011AA20 | make pushbuffer space |

Identified from the decompiled library code (the GPU registers each one writes) - the functions the
game calls most (`tools/ghidra/D3DCallers.java`: callers / calls):

| Xbox address | Role | Game callers / calls |
|---|---|---|
| 0x00114AF0 | write one GPU register (header, value): how the game sets most render states | 102 / 271 |
| 0x00117AD0 | `SetTexture` (texture stage registers 0x1B0C.. ) | 66 / 104 |
| 0x00116A40, 0x00116AA0, 0x00116C30 | vertex shader constants (1, 4 = a matrix, n registers) | 47, 32, 13 |
| 0x00114F20 | cull mode (0x0308 / 0x039C) | 46 / 50 |
| 0x001181A0 | draw: begin + the stream's vertices copied into the pushbuffer | 39 / 45 |
| 0x00116C70 / 0x00117C80 | `SetStreamSource(stream, buffer, stride)` / `SetIndices` | 15 / 4 |
| 0x001184E0 / 0x00118440 | `DrawIndexedVertices` / `DrawVertices` | 9 / 7 |
| 0x00117020 | `SetVertexShader` (execution mode, program start) | 6 |
| 0x00119260, 0x00119220 / 0x00119460 | `SetPixelShader` (register combiners) / pixel shader constants | 2, 1 / 2 |
| 0x00118A90 | `SetRenderTarget` (surface format) | 4 |
| 0x00115F60 / 0x00115FF0 | depth test / stencil test enable | 6 / 5 |
| 0x0011ACD0, 0x0011AD50 | callbacks / present (called from `ClDisplay::Flip`) | 2 |

So the game's drawing code is ~330 functions that call these (D3DX / XGRPH helpers: 6 more). Few
of them are named yet; naming them (matching to the PS2 classes of section 3) is the first step of
porting the renderer.

## 2. What a frame looks like

### 2.1 Device

- 640x480, 4:3, 30 frames per second (the recomp's `fps=30` "as on the Xbox"); colour surface with
  **destination alpha** (used, see blending), 24-bit depth + 8-bit stencil.
- Several colour surfaces per frame: the back buffer plus off-screen targets (in the capture
  0x00A58000 / 0x00A98000 and others): render-to-texture.

### 2.2 Features the game uses

- **Vertex programs everywhere.** 100 % of the recorded draws (1,727 draws over four frames, 01WEAT1 and 04BALIN1) ran
  an NV2A vertex program; none used fixed-function transform and lighting. 11-12 program uploads and
  6,000-13,700 constant words (matrices, bone palettes, light values) per frame.
- **Register combiners** (the Xbox's pixel "shaders"): most draws 1 stage (texture x vertex
  colour); 2 stages with two textures (DXT1 + DXT1: the world's "split texture", base + second
  map); 5-6 stages for special effects. Texture shader stage programs seen: 0x00001 (stage 0 2D),
  0x00021 (stages 0 + 1 2D), 0x00421 (three 2D stages).
- **Textures** seen: swizzled A8R8G8B8, DXT1, A8, L8, linear A8R8G8B8; sizes 1x1 to 256x256.
  The XDK format list (`src/d3d/README.md` in xboxrecomp) adds what the data may still hold: P8
  (palette), DXT3/DXT5, R5G6B5, A1R5G5B5, A4R4G4B4. Swizzled = Morton order: unswizzle at load.
- **Blending** (counts from the 04BALIN1 frame's recorded draws):
  - additive `SRC_ALPHA, ONE` (206: particles, glows, fire),
  - alpha `SRC_ALPHA, 1-SRC_ALPHA` (55 + 15),
  - a **two-pass destination-alpha trick**: pass 1 writes alpha only (`ZERO, 1-SRC_ALPHA`,
    colour mask = alpha) (55), pass 2 writes RGB only (colour mask = RGB) (55): the frame buffer's
    alpha carries a mask between the passes,
  - `ONE, SRC_ALPHA` (1).
  - Alpha test on almost every blended draw; depth test on with depth write off for transparent
    draws.
- **Primitives:** quads (4-vertex `DRAW_ARRAYS`, the particles: 316 of 345 draws, 32x32 A8R8G8B8
  sprites), triangle strips with 16- or 32-bit indices, and vertices written straight into the
  pushbuffer (`...UP` draws: HUD, dynamic geometry).
- **Vertex layouts recorded:** position f32x3 + uv f32x2 (stride 20, particles); position f32x4 +
  D3DCOLOR + uv f32x2 (screen-space: HUD); position f32x3 + normal f32x3 + uv f32x2 (stride 32).
  (With vertex programs the attribute slots are generic; their meaning comes from the program.)
- **Stencil shadows** (recomp `nv2a_d3d11.inc`, "The game draws its character shadows as stencil
  volumes"): the CPU builds each character's shadow volume; its faces are counted into the stencil
  (decrement, then increment), colour writes off; then two full-screen passes darken where the
  stencil is not zero, the second one clearing it. The volumes are not closed everywhere (thin lit
  streaks in the original too). PS2: VU1 microcode `ShadowEdges` / `ShadowCapsOnePass`.
- **Render-to-texture effects** (recomp notes + PS2 names): a copy of the back buffer for the
  **heat haze** (`EventManager::EventHeatHaze`), the **depth buffer sampled as an A8R8G8B8 texture**,
  **reflections** (`CYoGameData::renderReflected`), **light glows** (`EventLightGlow`), lava and glow
  passes.

### 2.3 A whole frame in numbers (04BALIN1 in play, 30 fps, RECOMP_METHOD_HIST over 3 x 5 s)

| Per frame | Count | What it means |
|---|---|---|
| draws (BEGIN_END pairs) | **~650-730** | the frame's draw calls |
| of them 4-vertex `DRAW_ARRAYS` | ~230-275 | particles, sprites, screen quads |
| inline vertex words (`INLINE_ARRAY`) | **~70,000-88,000** | vertices copied into the pushbuffer every frame (D3D's `...UP` draws and 0x001181A0): roughly 8,000-11,000 vertices at ~8 words each |
| 16-bit index words (`ARRAY_ELEMENT16`) | ~14,000-17,000 | 28,000-34,000 indices of indexed draws from vertex buffers |
| vertex constant loads | ~1,300-1,600 | matrices, bone palettes, lights (each load up to 32 words) |

So the Xbox game sends most of its geometry from the CPU every frame. The Vita port should not: static
world and character meshes go into vertex buffers once per level (section 5), which leaves
~700 draw calls per frame as the number to plan for.

### 2.4 Render states the game sets (from the Xbox code: `tools/xbox/xbe_regwrites.py`)

271 calls set a GPU register directly. With their values where they are constants in the code:

- blending: enable (42 places); source factors `SRC_ALPHA`, `1-DST_ALPHA`, `CONSTANT_COLOR`; destination
  `1-SRC_ALPHA`, `ONE`, `SRC_ALPHA`, `DST_ALPHA`, `1-CONSTANT_COLOR`; **equations ADD (13),
  REVERSE_SUBTRACT (6), MAX (1)**; a constant blend colour (1 place),
- alpha test GREATER / GEQUAL with a variable reference (16),
- depth function ALWAYS (24), GEQUAL, LESS, EQUAL; depth write on / off (29),
- colour masks RGBA, RGB only, alpha only (the destination-alpha passes),
- **stencil**: function ALWAYS / NOTEQUAL, reference, masks, operations KEEP, **INCR_WRAP, DECR_WRAP**
  (the shadow volumes).

vitaGL has all of these except the constant blend colour (the Vita's GPU has none): that one draw
needs its colour folded into the fragment shader.

### 2.5 The recorded part of one frame (04BALIN1, recomp frame 2400)

```
draws    0-   9  back buffer      2 textures, opaque          (two-texture opaque geometry)
draw    10       back buffer      blended, untextured         (a fade / tint quad)
draw    11       target A58000    opaque, untextured          (clear-like quad of an off-screen pass)
draw    12       target A98000    1 texture                   (copy into a second off-screen surface)
draws  13- 122   target A58000    blended, 1 texture          (particles into the off-screen pass)
draws 123- 344   back buffer      blended, 1 texture          (particles, glows, HUD)
```

~345 recorded draws, ~4,300 vertices / indices: the effects / particles / HUD part. The world and
characters (the other ~400 draws of section 2.3) are not in the capture.

## 3. The game-side renderer (PS2 names; the Xbox code has the same roles)

| Part | Classes / functions | Notes |
|---|---|---|
| frame / state | `ClGfx` (SetBlendMode, SetZTestMode, SetFrameBuffer, SetViewport, Push/PopState...), `ClTexEnv` (SetTexture, SetTextureFunction, SetTextureFilter) | a small state API: the natural place for our renderer interface |
| world | `ClWorldDrawData` (beginDraw, draw(node, camera, lights), endDraw, drawDecal, ClassifyNodeType) and `ClDrawNode`: **drawSingleTexture, drawSplitTexture (two textures + texture function), drawDecal, drawFoliage, drawSpecularPass, drawDynamicLight, drawColumnDynamicLight** | a world = tree of `ClWorldNode`s; each node a list of draw kinds |
| sky, water, weather | `ClSkyDome`, `ClWorldWater`, `ClRain` | |
| characters | `ClNoamFigure` (+ `ClNoamFigurePs2` / `ClNoamPs2UcodeInterface` on PS2), models `CModelBin`, `setModulationColor`, shadows `CAnimObj::SetShadows` | skinned meshes: on Xbox a vertex program with the bone matrices in constants |
| effects | `ClPfxSystem`, `ClPfxPattern`, `ClPfxMachine`, `ClParticleManager`, `ClParticleObj`; `EventManager` heat haze / light glow | the additive sprite quads |
| display lists | `AddToDisplayList` on actors, machines, script and collision objects; `ClDisplayList(camera)` | what gets drawn each frame, sorted |
| 2D | `ClHud`, `ClHudData`, `ClFont`, `SfDrawPbi` (a picture on screen), front-end animations | screen-space quads |
| textures | `ClTextureAsset`, `ClPbi` (PS2 picture format; Xbox has its own texture records) | |

## 4. What the Vita renderer must reproduce

1. Every vertex program the game uses (a dozen or two: world, skinned characters, particles,
   screen-space, shadows, water, sky...), as GLSL vertex shaders with the same constant layout.
2. Every combiner setup the game uses, as small GLSL fragment shaders (table-driven).
3. Texture formats: A8R8G8B8, DXT1 (and DXT3/5 if present), A8, L8, P8 if present; Morton
   unswizzle at load; mipmaps.
4. Blending incl. separate colour masks and **destination alpha** (the two-pass trick), alpha test
   (in the fragment shader), depth test / write, culling, fog.
5. Stencil shadow volumes (stencil increment / decrement, two darkening passes).
6. Render-to-texture: off-screen targets, back-buffer copy (heat haze), depth as a texture,
   reflections.
7. 640x480 4:3 picture on the 960x544 screen (letterboxed: 725x544, or 640x480 + borders), 30 fps.

## 5. Proposed design on vitaGL

**Do not emulate D3D8 or the NV2A.** A pushbuffer replayer (what TooTawersRecomp does) costs CPU
time the Vita does not have and keeps the Xbox's quirks in the hot path. Instead:

- **Port the drawing code** (`ClGfx` / `ClTexEnv` roles, `ClWorldDrawData`, `ClDrawNode` kinds,
  characters, particles, HUD) from the Xbox code as readable C, like the rest of the core (as
  built, the drawing lives in `src/platform/*_gl.c`; `src/game/render/` was the first plan). Where it called D3D8 it calls our renderer, `src/platform/gfx_*.h`:

  ```
  gfx_set_target(target)            gfx_set_blend(mode) / gfx_set_depth(...) / gfx_set_stencil(...)
  gfx_set_program(id, consts, n)    gfx_set_textures(...)
  gfx_draw(prim, vbuf, ibuf, n)     gfx_present()
  ```

  States are plain structs; the backend turns them into GL calls, skipping unchanged state.
- **One GL backend for PC and Vita** (grown from `gfx_gl.c`): GLSL 1.00 (vitaGL's level; the PC
  runs the same shaders through its GL 2.x compatibility context), vertex buffer objects for static
  world and character geometry (built once per level), a streaming buffer for particles / HUD.
  vitaGL compiles GLSL at run time with the Vita's shader compiler (`libshacccg.suprx`); its
  shader cache (`ux0:data/...`) avoids the start-up cost after the first run.
- **Shaders by hand, checked by machine:** the vertex programs are NV2A microcode (in the XBE /
  bundles). A small offline tool disassembles them (TooTawersRecomp's `nv2a_d3d11_vp.inc` shows the
  instruction set); each is then written as clear GLSL with the same constant registers, and checked
  by running both on sample inputs. The same for the combiner setups (`nv2a_d3d11_ps.inc` /
  `d3d8_combiners.c` document the register combiner model).
- **Textures** converted when a level loads: unswizzle, DXT kept compressed (the Vita's GPU reads
  S3TC natively; vitaGL accepts `GL_COMPRESSED_RGBA_S3TC_DXT*`), P8 expanded or kept paletted, A8 /
  L8 as single-channel textures.
- **Frame buffer:** RGBA8 with alpha kept + depth 24 + stencil 8 (vitaGL `vglInitExtended` with a
  stencil buffer). Off-screen targets as framebuffer objects created **once at start-up** (lesson
  from an earlier port: recreating them mid-game crashed vitaGL's garbage collector).
- **Heat haze / depth-as-texture:** render the scene into an FBO and sample it (no back-buffer copy
  needed); depth as a texture through a depth-texture FBO if vitaGL offers it, else an extra pass
  writing depth to colour. Decide when the effect is ported.
- **Performance budget (Vita, 30 fps = 33 ms):** draw-call count is the risk, not fill. Measured in
  an earlier port on the real Vita: up to 366 draws at a steady 30 fps (and up to 571 draws per
  level in Vita3K). This game issues ~700 draws per frame (section 2.3), about twice that: merge
  draws that share state where the order allows, keep state changes sorted (the game's
  display lists already sort), static VBOs, no immediate mode, constants in uniforms set only when
  changed. 444 MHz CPU, 222 MHz GPU clocks (as the other ports).
- **Verification:** the same level, camera and frame on the PC build and in TooTawersRecomp
  (`TT_TWEAKS=SKIPMAINMENU=1;HERO=...;LEVEL=...`, `TT_SHOTS=ms:file.bmp`) compared as images;
  per-draw state compared with a recomp frame capture (scratch tool used for this document:
  decode of `RECOMP_CAPTURE` files, section 2).

## 6. Next steps (in order)

1. ~~Name the game's drawing functions~~ - done: **docs/xbox-render-functions.md** (165 drawing
   functions in 14 modules, 55 named with evidence and confidence, the frame's pass order, the
   shader tables). Per-draw detail for the world and characters now comes from porting those
   functions; the low-confidence names get confirmed then.
2. ~~Extract the shaders~~ - done: the 28 pixel shaders (**docs/xbox-pixel-shaders.md**) and the
   67 vertex shaders (**docs/xbox-vertex-shaders.md**) as GLSL, made at build time from the user's Default.xbe into `<build>/shaders/xbox/`,
   checked on the PC against independent evaluators and compiled with vitaGL.
3. ~~Textures~~ - done: **docs/xbox-textures.md** (the C loader for the Xbox "xb" records, DXT kept
   compressed on the GPU; checked against the formats session's decoder on all 11,679 textures
   and on the PC GPU; gallery on vitaGL). The asset tags and the world / prop / character formats
   are in docs/formats.md on the formats session's branch.
4. ~~First world drawing~~ - done as a viewer: **docs/world-rendering.md** (the Xbox level
   geometry from the game's own buffers, on the PC and vitaGL). Next: port the game's world drawing
   code (0x45720 / 0x48380 and the node kinds) onto it, with the game's shaders. Since done as viewers:
   sky, clouds, plants, water, placed props (docs/world-rendering.md) and animated characters
   (**docs/character-rendering.md**), particle effects (**docs/particle-effects.md**).
5. Characters (skinned vertex program), then particles, HUD and fonts.
6. Shadows, reflections, heat haze, glow, water, sky.

## The 2D layer (2026-11-26)

`src/platform/screen2d_gl.c` draws over the scene in the game's screen units, 480 from top to
bottom and kept square (640 across on a 4:3 screen, about 847 on the Vita's 960 x 544; full-screen
boxes span the whole width), as the Xbox code does. Everything drawn between `screen2d_begin` and
`screen2d_end` is collected and sent with one buffer upload at the end; the order is kept. With
one upload per box, part 7 of the Vita test fell from 56 to 46 frames per second in Vita3K once
the HUD was on.
- **screen rectangle** 0xE11B0 (x, y, w, h, ARGB): untextured, no depth, blended unless opaque;
- **ClFader** (0x3EC40 tick / 0x3ECD0 draw; the HUD's in-game fader at 0x4A6CA8 is another):
  state 1 fading in (level += dt x speed, at 1 state 2 = nothing drawn), 3 fading out (level -=
  dt x speed, at 0 state 4, then 5, then 0); a full-screen rectangle of its colour with alpha
  (1 - level) x 255;
- **letterbox** (ClHud::turnOnLetterBox 0xCC3A0 / turnOffLetterBox 0xCC3F0, tick in 0xCFDD0,
  draw 0xCF310): black bars top and bottom, 51 of 480 lines high; sliding in over t seconds
  51 (1 - left / t), out 51 x left / t.
Part 7 of the Vita test opens like a cut-scene: the game's own in-game fader (SetInGameFader's
"fade in", over 4 s so that run_vita3k.ps1 can take `fade.png` half-way) and letterbox (1 s),
drawn by `play2d_gl.c`; `world_view --cinema` does a stand-in fade on the PC.

**The level's 2D layer in order** (`src/platform/play2d_gl.c`, from ClGameModePlay::tick
0x7C340, decoded 2026-11-28): after the 3D scene the player camera's fader (0x3ECD0 on camera
+0x30); then ClHud::tick 0xCFC50, ClBard::drawUI 0x18B70 (a cut-scene's black fade), the
letterbox 0xCF310; then, unless paused or dead, 0xCF450 when no cut-scene owns the screen (the
HUD's records if shown, then the in-game fader 0x4A6CA8) or 0xCC440 (the in-game fader alone);
then the front end. So the in-game fader covers the HUD too, and is drawn even while the HUD is
off. Levels use it through their ScreenFaderObj script objects (13amon1, 16rohan2, 21orth1:
"fade in", "fade out", "all black"). `world_view --play` runs the level's game code and draws this
layer from it; `--trigger F NAME N` fires such an object, e.g.
`world_view <disc>/xbox/Worlds/16rohan2.bfa --play --trigger 30 CAMP_EA_screenfader 1` (a 1 s fade
to black); `level_run ... -trigger` logs the fader's states.

### The HUD (`src/platform/hud_gl.c`)

How the Xbox code builds it (decoded 2026-11-26):
- **Elements.** ClHud has 21 elements, listed in the table at 0x1BAAE4 as {records, count, id}.
  0xCF4B0 fills each element's records from a template in the executable's data (0xC88A0 copies
  count x 0xDC bytes; element 1 comes from 0x1B2110 and has 27 records). 0xCF450 draws, in
  order, the records of every switched-on element (flags 0x4A559C + id) through 0xC8940, then
  the HUD's own fader.
- **Records.** Each record is a "widget":
  - +4 type, +8 x, +0xC y, +0x10 w, +0x14 h;
  - +0x18 / +0x1C the texture extent in texels, so the texture coordinates run 0..extent / size;
  - +0x20 colour (A, B, G, R: red in the lowest byte), +0x24 shown;
  - +0x28 text alignment, +0x2C font slot, +0x30 text shadow, +0x34 the text;
  - +0xB8 texture, +0xC4..+0xD0 crop box, +0xD4 arc sweep, +0xD8 arc start.
- **Types.**
  - 0: text.
  - 2, 3, 8: textured box (nothing is drawn without a texture). 4: the same, cropped.
  - 5: plain box.
  - 6, 7: an arc, drawn as a fan round (x, y) with radius w, in 0.2-radian steps. h = 1 turns
    the other way. Type 7 is textured over the square of side 2w (0xC88F0).
- **Textures.** ClHud::initTextures (0xCCC10) loads the level's tag-350 textures into a table
  indexed by asset name (0x4A82C0 + 4n), then stores them into the records' +0xB8.
- **Fonts.** Tag 800. Slots 0-3 are in UI/startup.BFF; slot 4 is in every level. A character is
  its texture box drawn at (x, y)-(x + advance, y + line height). The shadow is the same text 1
  unit right and down, in black at the colour's alpha.
- **Animation.** Meters move their width toward the target value by at most 5 units a call
  (0xCBA90). The per-player meters (0xCD650) flash their colours (0xff00c747 / 0xff00048b, or
  white).

**The player's own HUD** (element 1), each record:

| record | position | what it is |
|---|---|---|
| 0 | 21, 49 | the blade backdrop (texture 1) |
| 7 / 8 | 88, 53 | the health bar, 181 x 8: dark red under yellow-green (texture 7, a white 8 x 8) |
| 16 | 23, 25 | the sword (texture 0) |
| 23 | 23, 25 | the sword's glow; the game sets its texture |
| 24 / 25 | 544, 348 | the emblem (textures 6 / 13), dark and glowing |
| 26 | 563, 399 | the emblem's number (font 0, shadowed) |
| 1-6, 10-15, 17-22 | 85-220, 63 | combo pieces (hidden until the game sets them) |

The other elements are:
- 2: the left-side meter with the combo ring arc;
- 3-10: the eight small per-player meters and portraits at the top right;
- 11-20: the boss and escort bars and the counters;
- 0 and 19: text lines.

`hud_gl.c` loads the textures and fonts of a bundle (`hud_gl_load`), draws records as 0xC8940
does (`hud_gl_draw`) and writes text (`hud_gl_text`). `hud_player_init` sets up element 1 from
the decoded template; `hud_player_health` animates its bar.

Vita3K went down during part 8's level loads once the HUD was loaded; drawing it did not
matter. Two measures fixed it, and each was needed in the runs made:
- the fonts (alpha masks) are uploaded as white + alpha, 2 bytes a pixel, instead of RGBA (2.3 MB
  for the five fonts);
- on the Vita, `gfx_gl_texture_xbox` enlarges a single-level plain texture with a side under 16
  pixels (the HUD's 8 x 8 and 16 x 8) by whole-pixel copies, as it already unpacked the small DXT
  ones.

The runs:

| small textures | fonts | result |
|---|---|---|
| as they are | none | all 14 levels |
| enlarged | RGBA | crash |
| as they are | 2 bytes a pixel | crash |
| enlarged | 2 bytes a pixel | all 14 levels, three runs out of three |

The exact cause inside vitaGL / Vita3K is not known.

On a screen wider than 4:3, the port keeps the layout's left third at the left edge, moves its
right third to the right edge and centres the middle third. That is the port's choice; the Xbox
drew 640 x 480.

The arc's step count is an estimate, read from the data rather than the code.

Part 7 of the Vita test shows the player's HUD with the health bar running down and back up,
the emblem's glow pulsing, and a line of text in font 1. On the PC:
`world_view <level> --hud <disc>/xbox/UI/startup.BFF`.

### Text (ClFont)

The game lays text out in a box. Names here are from the PS2 build; the Xbox data block is at
0x3A7820.

- **Setup.** The caller sets the box with 0x7E500 (x, y, w, h), then:
  - the alignment across: 0 centred, 2 right, otherwise left;
  - the alignment up and down: 0 centred, 4 bottom, otherwise top;
  - word wrap, and the colour;
  - then clearText, addText and draw.
- **Lines** (buildLineBufferWordWrap, PS2 0x1B5D80):
  - words end at a space or a new line; a carriage return is skipped;
  - a line's width counts its words and the spaces after them;
  - at most 50 lines;
  - a word wider than the box ends the text.
- **Drawing** (PS2 0x1B62E0). The block of lines is placed in the box, each line across it.
  Only lines whose bottom is inside the box are drawn.

A HUD text record is such a box. Its +0x28 is the alignment across, the text is centred up and
down and word-wrapped, and the shadow is the same text in black 1 unit right and down.
`hud_gl_text_box` is the port of all this, and `hud_gl_text` the same for 8-bit strings.

### Subtitles (ClSubtitleAsset)

- **Data.** Tag 905, "OBST": lines {key, text offset, start s, end s}, line 0 empty. Tags 906 / 907
  are the other language slots.
- **Cut-scene lines** (displaySubtitles, PS2 0x29CD40). They run on the cut-scene's clock. The line
  shown counts down its own length; then the next line starts once the clock is inside it. The
  Bard calls this for each playing cinematic with type 0.
- **Voice-over lines** (displayVOSubtitle, Xbox 0xDBB50, PS2 0x29CBC0).
  - The level's asset 0xF (`mspMissionVoiceOver`) holds them.
  - A line is found by its key, a hash of the sound stream's name: h = h + c + (h << (c & 7)) over
    its characters. So a line's key is not a key from the subtitle source, as docs/formats.md
    guessed.
  - The line stays for end - start seconds of the stream playing.
  - Drawn as type 2.
- **Drawing** (drawSubtitleText, Xbox 0xDB830). Font 4 (the level's), centred across, at the bottom
  of the box (margin, 55)-(640 - margin, 425). The margin is 32 for types 0 and 1 and 96 for type 2.
  The text is drawn in black 2 units right and down, then in white. (The PS2 uses y 32 and
  height 384.) On a wide screen the box keeps its margins from the screen's edges.

`hud_subs_find` / `hud_subs_tick` / `hud_subs_draw` port this, and `hud_subs_key` the hash.
Part 7 of the Vita test plays Gandalf's lines of the courtyard's cut-scene asset 0xB from 48
seconds. On the PC: `world_view <level> --hud <startup.BFF> --subs b 48`.

## Light glows (ClLightGlow, 2026-11-26)

`src/platform/glow_gl.c` draws light glows as the Xbox does.

- **Where they come from.** A level script asks for a glow with `LightGlowEffect(object, x, y, z,
  size, perspective, texture n)`. The binding is 0xB2120, the service ClLightGlowService 0x21
  (handler 0xBF6A0, ported on the services branch). While the request lives, its glow joins the
  frame's list at 0x1EE300 (at most 10, emptied once drawn). The texture is the object's n-th one.
- **Which levels.** Only Rohan 1 has one: `sunGlowObj`, object type 27. The record holds its
  position (+0x28) and one tag-300 texture (+0x4c count, +0x50 name hash), a 128 x 128 sun with
  rings. Its script table gives size 1 and perspectiveCorrect 0. `xbox_props.c` reads type-27
  objects into `XbProps.glows`.
- **How much is seen** (0x23890). A 16 x 16 square (of 640 x 480) at the light's depth is drawn
  without colour, and the GPU counts the pixels that pass the depth test (a visibility test).
  - Each list slot has 5 tests, used in turn. The result read is the one from two frames before
    (the issue counter 0x18D284 starts at 2, the read counter 0x1EE304 at 0).
  - alpha = passed x 255 / 256. A square entirely off the screen gives 0.
  - A slot that goes out of sight forgets its tests.
  - The port uses GL_SAMPLES_PASSED queries; vitaGL has them.
- **Drawing** (0x23AD0). Nothing when the light is behind the camera. Otherwise the texture over a
  square round the light's point, white with that alpha, added (SRC_ALPHA, ONE) with no depth
  test. The half side is viewport x proj[0] x size x 0.5 pixels of the 640 x 480 screen, divided
  by w when perspective. In the 2D layer's units that is 120 x proj[1][1] x size.
- **Lens flares.** `LensFlareEffect` does nothing on the Xbox (0xB1C30) nor on the PS2.

Tests:
- On the PC: `world_view <disc>/xbox/Worlds/16rohan1.bfa --glows --cam -150 -20 75 -1.162 0.03`
  shows the sun glowing behind the church spire (coverage 134 of 255).
- In the Vita test's level tour (part 8), a level with a glow starts above its CameraStart,
  facing the glow without turning, and logs the most coverage seen. Vita3K: Rohan 1's sun reaches
  144 of 255, 57.7 frames per second in that view (1,700 draws), all 14 levels pass, GL error 0x0.

## Heat haze (ClHeatHaze, 2026-11-26)

`src/platform/haze_gl.c` draws the shimmer over fires as the Xbox does.

- **Where it comes from.** A level script calls `HeatHaze(object, baseWidth, topWidth, height,
  splitX, splitZ)`. The service is ClHeatHazeService 0x1f, handler 0xBF160 (on the services
  branch). The objects are plain type-11 records named `...heatHaze...` that hold a position; their
  sizes are in their script tables, and OnInit calls HeatHaze when activeAtStart is 1.
  - Isildur: 3 (6 x 6 x 10).
  - Weathertop: 1 (4 / 2 x 7).
  - Rohan 1: 3 (2 / 5 x 5 and 11).
  - Rohan 2: 2 burning from the start, 14 more that its script turns on later.
  - `tests/haze_values.h` reads them at run time from the level's own script tables (the snapshot
    loaded into game memory), since the tests do not run the levels' scripts.
- **The effect** (0x200B0, called each frame while the request lives; at most 10).
  - A trapezoid stands on the object, facing the camera: topWidth wide at the given height,
    baseWidth at the base.
  - It is cut into splitX columns and max(splitZ, height) rows.
  - It is kept when its screen box touches the screen.
- **Drawing** (0x21970).
  - The effects' screen boxes, 2 pixels bigger, are copied into a screen-size texture (made once,
    0x20030). The port copies their union with glCopyTexSubImage2D.
  - Each grid is drawn with that copy. Every vertex samples the copy where it is on the screen,
    but the inner vertices are drawn moved sideways by 0.05 units x a sine, so the picture inside
    wobbles (0x21040).
  - The sine is chosen by a hash of the vertex's row and column: (r ^ c) x 0x19FB4787 +
    0x37ED14FF, mod 11. The upward move uses a second hash, but its factor is 0.
  - The 11 sines' phases start at random in [-pi/2, pi/2) (0x20030) and move away from 0 at 3 pi
    radians a second (0x20790).
  - Depth tested, not blended.

In the game (2026-12-02): the HeatHaze requests come through `look_haze` (look_bindings.h) and are drawn after the
particles. On the Vita (2026-12-03) the picture shown last wobbles, half see-through (`blur_gl_shown`): vitaGL's copy of the
picture being drawn waits for the GPU, 12 ms a frame (16ROHAN2: 37 frames a second with it, 60 without, 60 this way). Both ways
ran on a real Vita without a stop; the new one is not tried in Vita3K. `no-haze` in game.txt leaves it out.

Tests:
- On the PC: `world_view <disc>/xbox/Worlds/16rohan1.bfa --haze --cam -152.4 14 16 1.5708 -0.05`.
  Two effects are drawn; compared with the same view without `--haze`, only the trapezoid round
  the house's edge changes.
- A haze closer than its box fits in 512 pixels (or in a big window) used to show smeared, flat
  bands beside the shimmer: the screen copy was 512 x 512, so the rest sampled its empty part.
  The copy now grows to the boxes' union (powers of two). Seen with
  `world_view <disc>/xbox/Worlds/16rohan2.bfa --haze --cam -154.2 -100 9.5 1.5708 -0.1`; the view
  above is unchanged pixel for pixel. `--haze` also lists the level's haze objects.
- On the Vita the haze is off in the test's level tour (`g_haze_on` in tests/vita/vita_test.c).
  With it on, Weathertop draws its haze, and then Vita3K went down at some later point of the tour
  in all but one of 12 runs. The failures were at different levels or at the end, the emulator
  crashing or stopping. With it off, 3 runs out of 3 pass.
  - What did not help: a 512 x 512 copy instead of a screen-size one, the copy left out, 16 MB
    more for vitaGL (the C heap at 112 MB), and freeing the copy with each level (1 of 2 passed).
  - Leaving the drawing out passes.
  - So it is the haze's drawing on vitaGL, but the cause is not known. It should be tried on a
    real Vita before more is changed.

## Weapon trails (ClWeaponTrail, 2026-11-26)

`src/game/fx/trails.c` keeps the streaks behind swung weapons and works out their strip as the Xbox does
(compared with it: oracle `trails`), `src/platform/trail_gl.c` draws it in one call. Fed by the game's own attacks
(Weapon2World), the hero's shots and the cinematics.

- **Storage.** 13 trails (0x1FE458, 0x370 bytes each), each up to 30 samples of {age, blade base,
  blade tip}, 4 RGBA colours, its time and its owner.
- **Update** (0x24500, called while an actor's weapon swings).
  - The actor's trail comes from getTrail (0x23F60): its live, not dying trail, else a free one.
    Slots 0-2 are only for player characters (controller kind 1 or 2).
  - The values come from the weapon's record in the weapon database (tag 920):
    - +0x50 the trail time, at most 0.25 s;
    - +0x54 / +0x58 where the blade starts and ends along the weapon matrix's y axis;
    - +0x5c four RGBA colours, used as bytes: tip and base where the trail is new (TOP_LEFT /
      BOTTOM_LEFT), tip and base where it is old (TOP_RIGHT / BOTTOM_RIGHT).
  - Or one colour is given (the Bard's actorWeaponTrail); then the base's alpha is / 10.
- **Samples** (addSamplePoint 0x24410). The first call writes two samples; later calls move the
  newest one. Once 1/30 s has passed (tick's timer), a new sample starts. At 30 samples the trail
  is full and marked dying, and a new trail takes over.
- **Tick** (0x24120, inside draw). Every sample ages. A trail lives while its newest sample is
  younger than its time; one that was not updated this frame stops getting samples.
- **Drawing** (0x24C80). From the newest sample to the oldest:
  - each gap between two samples is cut into 10 steps along a Lagrange curve through up to 4
    samples (0x24200, nodes 0, 1/3, 2/3, 1; parameter step 1/30, or 1 / (10 x samples - 10) with
    fewer than 4 samples);
  - each step adds a pair of points (tip, base) to one triangle strip for all trails;
  - the colours blend from the new to the old ones along the trail (the same fraction);
  - the alpha is also x (1 - the sample's age / time);
  - added (SRC_ALPHA, ONE), depth tested, not written. Trails drawn into the water reflection
    get x 0.3375 and no depth test.
- **The weapons' values.** Aragorn's sword: time 0.4, blade 0.5 to 4.0, colour (98, 98, 128),
  alpha 46 / 20 / 16 / 5. Orc weapons are reddish (128, 108, 108), alpha 30 at the new tip, 0
  elsewhere. Seen on the screen, the trail is a faint streak.

The global 0x201118 added to the ages in the fade is 1/300 s. The reflected pass is drawn with the shiny floor
(21ORTH1, SetReflectionParams: level_view.c `draw_mirrored`).

Tests. `tests/test_swing.h` makes up a sword swing: a 0.3 s sweep every 1.5 s across the view.
- On the PC: `world_view <level> --swing`. 20YARD1, frame 10: one trail, 90 vertices; the picture
  changes only in the swept fan, by up to 19 of 255.
- In the Vita test, part 7 swings it in the courtyard (`TRAIL_ON` in tests/vita/vita_test.c; on).
  Vita3K: up to 178 vertices, part 7 at about 53.5 frames per second.
  - With the trail on, 3 of 4 runs passed all 14 levels; one went down at level 3. With it off,
    2 of 2 passed.
  - Earlier runs had the same kind of random Vita3K stop now and then, so the trail is not
    taken to be the cause.

## Loading screens (2026-11-26)

`load_screen_*` in `src/platform/hud_gl.c` draws the screens the game shows while a level loads.

**Choosing and loading** (0xCFE40). Mission 1-5 shows screen 0-4 (table 0x1BB250; other missions
none). The screen's bundle `UI/loadl2..6.BFF` is loaded and all its tag-350 textures are kept in
order (0x4A9108).

**Layout** (table 0x1BB1D8, 0x18 bytes a screen: {id, name, texts, pictures, x, y}):

| screen | picture | where | small pictures | texts |
|---|---|---|---|---|
| 0 | 512 x 256 | (0, 49) | 1 | 2 |
| 1 | 512 x 512 | (0, 10) | 3 | 10 |
| 2 | 512 x 256 | (0, 49) | 2 | 2 |
| 3, 4 | 256 x 256 | (189, 110) | - | 2 |

- Small pictures are {texture, x, y}, each drawn at its own size (0xD0040).
- Texts are {x, y, w, h, align across 1, up and down 3, string id, second string id}.

**Drawing** (0xD0100).
- The picture, then the small pictures, then the texts in font 1:
  - the first text (the explanation) is white;
  - the labels are gold (0x35D8F6, red lowest), half a line up;
  - each text has a black shadow 1 unit right and down.
- Everything fades in: alpha + 0.025 a frame.
- The strings are 800-820 of startup's string database (tag 900, database 0, "OBSS"), read by
  `hud_strings_find` / `hud_string`.
- The port centres the 640 x 480 screen on a wider one.

**What they show.** Screens 0-2 explain the controls on a picture of the controller; screens 3 and
4 explain experience points and the skill meter.

**The port uses the PS2 screens** (a design choice, 2026-11-26): the DualShock has the Vita's
buttons, and the PS2 strings name them ("Hold the L1 button ... Press the X button to fire").
- The bundles are `UI/LOADL2..6.BFF` from the PS2 disc. Their textures are PS2 "pb" records, read
  by `src/platform/ps2_texture.c`, a C copy of the formats tool's decoder: CT32 / CT24 / CT16 and
  T8 with its CSM1 palette and the GS page layout. The pictures are CT24 512 x 256 (screens 0-2)
  and 256 x 256; the highlights are T8 32 x 32 / 64 x 64.
- The PS2 game's own table is SLUS_205.78 0x35F500 (the same layout as the Xbox one; mission
  table after it, the same values):

  | screen | picture at | labels at |
  |---|---|---|
  | 0, 2 | (107, 93) | x 438 |
  | 1 | (66, 51) | x 401 |
  | 3, 4 | (289, 110) | x 440 |

- The strings come from the PS2 `UI/STARTUP.BFF`. The fonts stay the Xbox ones.
- `load_screen_open` uses the PS2 table when the bundle's textures are PS2 ones; the Xbox screens
  still work with the Xbox table.

The L1 / R1 names are the Vita's own buttons. The PS2 L2 / R2 and the stick clicks (L3 / R3) have
no Vita buttons; where the screens name them, a Vita build will want its own wording.

Tests:
- On the PC: `world_view <level> --hud <disc>/xbox/UI/startup.BFF --strings
  <disc>/ps2/files/UI/STARTUP.BFF --loadscreen <disc>/ps2/files/UI/LOADL3.BFF 1` (or an Xbox
  `UI/loadl3.BFF` with the Xbox strings).
- In the Vita test's level tour, each level change shows the next screen for 1 second (60
  frames, in the time the tour waits for vitaGL to release the old level). `make_for_vita.ps1`
  links the PS2 `UI/STARTUP.BFF` and `UI/LOADL2..6.BFF` to `ux0:data/lotr/UI/`; for Vita3K,
  `ux0:data/lotr/UI` is a junction to the PS2 disc's `UI` folder, as `WORLDS` is.
- Vita3K lesson: the screen's textures are freed 15 frames before the next level loads. Freed
  right before the load, or kept while it loads, Vita3K went down loading 21ORTH1 after 20YARD1
  every time (4 runs). With the 15 frames, 2 of 2 runs pass all 14 levels; with the PS2 screens
  3 of 4 (one random stop at level 3, as seen before without them).

## Motion blur (ClMotionBlur, 2026-11-26)

`src/platform/blur_gl.c` draws the cut-scenes' motion blur as the Xbox does.

- **Where it comes from.** The Bard's `screenMotionBlur` instruction (0x701: 1D keys {ms,
  value}; PS2 handler 0x2320F0) sets the amount (Xbox setBlur 0x22830 -> 0x1E77DC; the debug
  menu's "MOTION BLUR/Percentage" slider, default 0.1). Of the 186 cut-scenes, 38 use it: 0.3
  (19 times), 0.2 (18), 0.25 (12), 0.4 (11), up to 0.8, sometimes changing over a few hundred
  milliseconds.
- **Drawing** (0x22840, while the amount is above 0). The last frame shown is laid over the new
  one as a full-screen picture (640 x 480, white), with alpha (0.2 + 0.8 x amount) x 255,
  blended. The last frame already held the trails of the frames before it, so what moves leaves
  a fading trail. (The PS2's draw 0x293F00 does the same with the other display buffer, alpha =
  amount x 128 in GS units.)
- **The port.** The last frame is a copy of the screen (glCopyTexSubImage2D into a screen-size
  texture, kept) made right after the blur is drawn, before the 2D layer, so the HUD, subtitles
  and letterbox leave no trail.

Tests:
- On the PC: `world_view <level> --blur 0.4 --turn 1.2` (the camera turning: the fences and hills
  leave fading copies).
- Vita test: off (`g_blur_on` in tests/vita/vita_test.c). With it on in part 7 (0.3; part 7 drew
  fine at 51.6 frames per second, against 54), Vita3K went down later in the level tour in 4 runs
  out of 4, also with the copy freed when part 7 ends. That is the same trouble as the heat haze:
  both copy the screen into a texture and draw with it. To be tried on a real Vita.
- With it off, 1 of 2 runs passed; the other stopped at level 3 (02GATE2). That level-3 stop now
  shows in about 1 run in 3 without any of these effects (also in the weapon trail and PS2
  loading screen runs); its cause is not known.

## Front-end screens (`src/platform/fe_gl.c`, 2026-11-27)

The front end's screens (`src/game/frontend`, merged from master) decide; `fe_gl.c` draws, called
through `fe_hooks.draw` (`fe_gl_hook`) and `fe_gl_render` once a frame. The Xbox draws its menus
with the HUD's widget records (0xC8940, `hud_gl_draw`): each screen copies record templates from
the executable's data, puts the front end's textures and strings into them and switches records
on and off as its state changes.

- Textures: tag 350 of `UI/mainmenu.BFF`, by asset name, into the table 0x4AB278 (0x76 slots;
  `ClGameModeMainMenu::enter` 0x79260 loads them once for every screen): `hud_gl_load_fe`, records
  with `fe = 1`. Fonts and strings: `UI/startup.BFF`. Text records point at the game's strings
  (`wtext`; the Xbox's +0x34 holds the string's pointer).
- **Main menu** (`ClGameModeMainMenu`): templates 0x1AC978 (8 records) and 0x1AD058 (4) copied by
  0x78DD0; 0x78E40 puts in textures 22 (the menu's picture: Legolas, Aragorn, Gimli), 23 (the
  title picture), 25 (the button) and strings 2 (Help), 4 (press start), 0x27-0x29 (the
  difficulties), 0x10 / 0x11 / 0x12 / 0xA1 (New Game, Load Game, Options, Credits). updateScreen
  0x79870 shows the records of the state (menu / press start / difficulty) and colours the
  choice 0xFF9FD2F0, the rest 0xFF28364E; "press start" blinks (0x79060: a timer runs down from 2
  and starts again, alpha 255 x |t - 1|). drawScreen 0x78F50: the menu draws all 12 records,
  press start the title picture and its line, the difficulty the first 8. The screen's fade
  (ClFader) over it.
- **Level select (the map)** (`ClGameModeLevelSelect`): four templates copied by 0x737C2 - the
  map 0x1A4B90 (74 records -> 0x429B20), the hero choice 0x1A8B28 (8), the labels over the 3D
  heroes 0x1A9208 (8, drawn by hero_labels), the cheat codes 0x1A98E8 (41); `src/platform/game_tables.c` (read from the user's Default.xbe at start-up)
  holds them as printed from the executable. 0x74750 puts in the textures and strings and shows
  the roads by what has been done (records 3-11: missions 2-10 completed by any hero; 17-20 /
  22-25 / 26-29: places 7 / 6 / 4 unlocked; 21: mission 12 by the 4th hero). Per place
  (updateMissionMenu 0x76440 + 0x74EE0, tables 0x1A46C4 strings and 0x1A49D4 pictures): the
  title, subtitle and text (locked or unlocked strings), the picture (locked / unlocked), the
  lit markers (all off, then the place's `first_box` .. + `boxes`), and under a mission the
  heroes' lines (0x75250: "<hero> - <grade>" or "Unplayed", 3 heroes, 4 once the secret one is
  open; one for the prologue and mission 1). Under Orthanc's places one line (0x745A0) for one
  hero on Orthanc's mission (12): the towers 0x16 / 0x18 / 0x1A Aragorn / Legolas / Gimli, Orthanc
  itself Isildur (`fe_view --screen 1 --place 22 --orthanc`). The hero choice (0x763C7): the hero's name, Back /
  Continue lit by the step. Drawn by 0x76EF0: the map in the map / menu steps, the hero choice
  in its three steps, the codes in theirs; then the dialog when one is up. Entering the map
  (0x73C60, after the markers) plays the unlock effects of the places newly opened and clears
  their first-time flags (`gcfg_set_first_time_unlocked(i, 0)`): the renderer does that clearing,
  so the game's front-end code must not do it again.
- **Shop** (`ClGameModeBuy`): template 0x1A0018 (29 records -> 0x424AD0) copied by 0x6DF60; its
  own texture table (0x4AB498, 57 slots) from `UI/upgbig<hero>.BFF` between levels or
  `UI/upgrade<hero>.BFF` from a level (hero 1-4: a, l, g, i; enter 0x6F670). 0x6DF90: the
  background (0), the hero's level emblem (6 + level), titles (52 / 53), the button and Help,
  Continue (37 / lit 38) and Replay (39 / lit 40) with their texts (Back from a level). Each frame
  (0x6E86E and its copies per hero): the tabs (records 9..5 = tabs 0..4: open 1 + tab when the
  hero's level reaches the tab's first move, else 47 + tab; during the level-up show the newly
  opened one 48 + tab), the tab light (0x6E490, x 0x84 / 0xC4 / 0x106 / 0x148 / 0x18A), the
  move under the cursor: its picture (its `anim` number; size by class, table 0x19FF54) or, for a
  combo (`icon` >= 0), the combo's buttons (table 0x19D278, records 21-27), dimmed (0x66FFFFFF)
  when it is neither owned nor buyable, its text (record 18); the skill points (record 17, down by
  100 a frame to what is left, then string 5). Drawn by 0x6E1E0: the records, the moves' names
  (0xD0700 at 163, 157) and costs (at 393, 157; a cost row shows its number), the question's
  dialog (BUY_DLG_ 1-4).
- **Options** (`ClGameModeOptions`): template 0x1AD580 (45 records -> 0x4338B8); textures from
  `UI/options.BFF` (table 0x4AB478, 8; enter 0x7AAF0): 0 background, 1 slider bar, 2 / 3 the lit
  knob and ring, 4 / 5 the dim ones, 6 the button; strings 0x7A320 (rows 0x2F / 0x32 / 0x33 / 0x30
  / 0x31 / 0x26, choices 0x2A-0x2C, 8 / 9, 0x27-0x29). Per frame (0x7A9C0 and 0x7A700 / 0x7A7C0 /
  0x7A830 / 0x7A8B0): the row labels 0xFF9C978C, the current one 0xFF77EAF8; the sliders' knob at
  234 + volume x 10 x 29; each row's setting shows its pair of records (lit textures on the
  current row). Drawn by 0x7A4D0. The row's glow (0x7A540): particle entry 30 from the main menu,
  84 (the map's set) from the map, none over a level; at (x + 30, y + 23) where x is the volume
  knob's place or the chosen value's (223 / 341 / 467) and y 26, then 86 / 138 / 198 / 258 / 318
  less 3.8 x the row; started again when the screen opens or the glow's place changes
  (`fe_view --screen 5 --from 4`).
- **Load / save** (`ClGameModeLoad` / `ClGameModeSave`): templates 0x1ABC30 / 0x1AFC48 (15 records
  each); textures from `UI/loadsave.BFF` (0x4AB630, 18); title 0x46 / 0x45, header 0x35 / 0x36;
  ten rows lit 0xFF4DDAF4 at the current one (0x78100 / 0x7CFF0); a row is the slot's furthest
  place (0x7D330 from the slot's mission flags) and its save time (0xE3680), or 0xE6 for an empty
  slot. Estimate: the time as dd/mm/yy hh:mm (the Xbox follows the console's settings). Save's
  question in the dialog; the messages' boxes (0x781E0 / 0x7D0E0) in the dialog with no choices:
  load - damaged 0x123, no saved games 0x126; save - failed 0x11B, saved 0x11D (the Xbox strings;
  the Xbox adds one to each when it names a memory unit instead of the hard disk).
  **Strings on the Vita:** the Vita test uses the PS2 strings (they name the DualShock's buttons),
  but the PS2 numbers the save / load texts differently (memory cards: there the save title was
  empty and empty slots read "Game 1"). These screens' texts (titles, headers, the slots' places
  and "Empty Space") come from the Xbox's strings instead (`hud_string_xbox`, a design choice
  2026-11-27); the dialog's Yes / No and question stay the PS2's.
- **Results** (`ClGameModeEndMission`): template 0x1A1938 (44 records -> 0x426B18) copied by
  0x71232; textures from `UI/endlvl.BFF` (0x4AB580, 43; enter 0x71F60): 0-3 the hero's picture
  (3 also for the prologue), 4 + level the level emblem, 14-17 the grades' helmets, 37-40 their
  names, 18-20 the meters, 34 the rune, 24 the experience bar. 0x71A05 / 0x71970 set them up with
  the grade columns hidden; the count (0x72320) shows a column as it starts (D at step 1, C at 4,
  B at 7, A at 10): its helmet, name, number (the kills counted so far) and two meter layers
  cropped from the bottom to counted / most; the mission experience; from step 13 the kill grade
  (strings 0x1C2-0x1C5 in the colours 0xFF3E6E66 / 0xFFC1C5B9 / 0xFF5175A7 / 0xFF383994); from
  step 14 Continue / Replay lit by the choice. The rune (0x721C0) fills a quarter turn per grade
  as it is counted; the grade emblem zooms while the flash runs (0x71630: 64 + flash / 0.3 x 64);
  the experience bar rises from y 212 (0x71E70). Drawn by 0x71350 with the question's dialog.
  Estimates: the meters' fill (counted / most x height), the bar's full height (87), the points
  line (the points to spend). The meters (0x71480 each frame, 0x713C0): every 2 s their pictures
  move on in the three (18 -> 19 -> 20 -> 18); the second layer (one picture ahead) fades in over
  the first as it fades out. The rune's spark (0x721C0's end, 0x71280): when the rune grows,
  record 38 shows for 0.5 s, fading, at the arc's tip (centre + (cos, -sin) x (radius - 8), less 8).
  The level-up (0x71E70): the sign (record 36) shown and the level emblem the new level's; the
  game's port tells it only by the level-up effects 7 and 6, so the renderer takes effect 7 on the
  results as the sign (`fe_view --screen 9 --level-up`). `fe_view --screen 9 --results-demo`
  counts a made-up level (3 / 5 / 8 / 12 kills, 1500 experience); the Vita test's menu part too.
- **Galleries** (`ClGameModeStills`): template 0x1B0948 (3 records -> 0x437758); `UI/stills1-4.BFF`
  by `gcfg_stills_index` (0x437728, 11: the ten pictures and the button; enter 0x7F450); the
  picture, the button, Help (0x7F3C0).
- **Start-up** (`ClGameModeStartup`): the legal text (0x7E630, step 3): font 1, white, centred,
  string 0xD in (32, 32, 576, 416), 0xF in (32, 328, 576, 60), 0xE in (32, 388, 576, 60). The
  language (step 0: 0x7EA50, then the dialog 0xC9B60, no fade drawn over it): "Please select a
  language." (0xB4) over the languages' names (0xB5 parts 0-2); the US disc has only English, so
  the game never asks (`fe_view --screen 8 --languages 3` shows it). The memory messages (steps
  1-2: 0x7E780 / 0x7EC20, strings 0x10E-0x11A) are never reached: the port's save folder needs
  no questions, so they are not drawn.
- **Credits** (`ClGameModeCredits`): the lines are `UI/credits.BFF`'s own strings (tag 900, asset
  name 1; 901 / 902 other languages) from id 1 until "9"; "1"-"6" set the style (font 2 / 1 / 3,
  yellow 0xFF4DDAF4 or grey 0xFFD2D2D2: 0x70E70). They scroll up through the box (72, 0, 496, 480)
  at the screen's speed (2, Up 1, Down 8) a frame (`fe_hooks.credits_scroll` =
  `fe_gl_credits_scroll`; the scroller 0x3F660-0x3F9A0). Estimates: the speed per 1/60 s, a line
  wider than the box wraps (the scroller's line 0x3F760 is not decoded).
- **3D heroes** (`src/platform/fe3d_gl.c`; the figure list 0x49F440 made by 0xCA6D0, assets added
  by 0xCAD90): a screen's bundle holds per hero a model (1050), animation set (1100), colour
  texture (1150) and gloss mask (1151), then his props (1200 + 1250, held in a bone: 0xCA540) and
  a free prop (1300 + 1350: 0xCB930); figures are made in that order (0xCA490), each at the
  origin; drawn by the level characters' code (`chars_gl.c`). The camera (the renderer object
  0x49FBE0: 0xCB060 / 0x4F110): 45 degrees, 4:3, near 2, far 300, at the world's origin looking
  along +y (its axis change +0x5F0: the world's z up to the view's y up). Light (0xCA6D0):
  ambient 0.5, white from (-100, 0, 50). Idle animations 0x22 (the third figure 0xA0, 0xCAB50);
  `fe_hooks.anim` = `fe_gl_anim` plays what the screens ask (the greeting 0x25, the choice 0x28).
  The hero choice's carousel (0x758A0): each hero on a circle of radius 3 about the screen point
  (320, 340) cast to depth 17 (0xCAEF0), at 180 / 300 / 60 degrees for the hero in front (4 heroes:
  190 / 280 / 100 / 10), turning there at 0.0036 rad a ms the way the choice moved; side heroes
  fade to 0.35. The shop (0x6E5B0): the current hero only (0xCA430), at (514, 315) cast to depth
  20, facing ahead. Figures load with the front end's textures (mainmenu.BFF) and for the shop
  from `UI/upgbig<hero>.BFF`. Estimates: 0xCAEF0's cast (the identity camera), the carousel's
  facing (half a turn, by the pictures).
  Weapons (0xCA540 / 0x27800): each 1200 prop belongs to the hero made before it; the first goes
  to its attachment point 0's bone, a second to point 1's (0x25450 / 0x282E0: the animation set's
  skeleton +0x14 "skel" extra data, +0xC the attachment table, an entry {u32, u32 bone}); its
  texture the matching 1250; drawn at the bone (bind x the frame's skin matrix) with
  `props_gl_draw_tex`. Labels under the heroes (0x75430, template 0x1A9208): "Locked" (0x50),
  "Completed" (0x51) or "Level" (700) and the level + 1, at the hero's place + (-1, 0, 0.5)
  projected (x - 100, y + 28), alpha = the hero's fade x 254, shadowed from 201. The shop's
  move demonstration (0x6E5B0's end): a combo's animations in turn (table 0x19D4B4, 16 combos x 7)
  as each ends, then back to idle (0x6E140). Blending (0xCA960 -> SetNextAnim 0x259F0 with a
  length): the old animation keeps playing while the new one comes in over the length in the
  new one's ticks (milliseconds, 0xca2e0: the hero choice's 100 is a tenth of a second; until 2026-12-04 the menus ran them at the clips' own 300 a second, too slowly),
  each bone's rotation by the game's fastSlerp (normalised lerp the shorter way) and its offset
  linearly (`xbanim_skin_blend`, `char_gl_draw_blend`). The free prop (tag 1300 + its texture 1350,
  one in `UI/mainmenu.BFF` and each `UI/upgbig?.BFF`): 0xCAD00 hands it to the manager 0x4A0338
  (0xCB930), which makes a game object of the breakable-prop class (0x8FD80, vtable 0x174980) and
  keeps it in a list of 16 - and nothing reads that list again or places the object: it stays at
  the world's origin, which is the front-end camera's own place, nearer than the camera's near
  plane (2). So the Xbox never shows it, and the renderer leaves it out.
  Vita3K: the hero choice and the shop's hero drawn, the menus at 56 frames per second.
- **Particle effects** (`ClFrontEndPfxInterface` 0xCB0B0 - 0xCB880): the control table 0x1B1668
  (86 entries of 0x20 bytes: index, effect, screen x, y, turn about x; filled at start-up by
  0x111EB0 / 0x112078 / 0x1121C0 - replayed from the executable into `FE_PFX_TAB`); entries 0-38
  the menus' (cast to depth 22), 39-85 the map's (depth 20). `fe_hooks.particle(id, x, y)`
  (0xCB4C0 / 0xCB590: the entry's own place for x = y = -1) and `particle_on` (0xCB130) =
  `fe_gl_particle` / `fe_gl_particle_on`; the effects are the screen bundle's particle asset
  (tag 700) run by the game's particle code (`pfxdraw_gl`, `pfxdraw_effect_start_rot`) with the
  front end's camera, drawn after the screen's records (0xCB490). The map's own (0x73C10 /
  0x76440): a marker on each open place (entry 39 + place), the chosen place's glow (68 for a
  mission, else 67) at its marker. Seen: the main menu's ring glow (313) and swoosh (314), the
  map's place markers. Estimates: a switched-off effect is stopped (the Xbox keeps it running
  hidden); 0xCB2A0's use of the screen corners. The unlock effects along the roads: 0x73C60 (the
  level select). The map's effects go off (0x744B0: every marker, 67-76) on choosing a mission (the
  hero choice), the codes and Options, and the markers come back on the way back to the map
  (0x76440 + 0x73C10); entering the map again starts them and the unlock effects (0x768C0).
- **Dialog and menu list** (ClDialog / ClTempMenu): the frame 0xC9370 in 32-unit pieces from
  `UI/startup.BFF`'s own textures (table 0x4AB454 by asset name: 0 the corner, mirrored for the
  four corners, 1 the sides, 2 the inside, 3 top / bottom; loaded by the start-up's initialize
  0x7E530); the title (font 1, 270 across, black shadow); the rows (0xD0700: 500 across, a line
  of 25 / 30 / 40 by font, left-aligned at the bottom, black shadow, the choice 0xFF4DDAF4 when
  highlighted, disabled rows grey) and the cursor (texture 4). Estimate: the cursor's height
  (the Xbox passes y = -1, the text's current place).
- The secret codes' page (step 5, `fe_view --screen 1 --place 27`) is complete: it only lists the
  codes (Back leaves it). Typing a code happens in a level's pause and needs the game's code reader
  (ClCheatCodes, Xbox 0xC5B30), which is game logic not ported yet (src/game), not the renderer's.
- Not yet: the main menu's dialog; in the shop the title pictures' other languages (tags 351 / 352).
- PC check: `fe_view <xbox disc> [--from 8] [--screen 1 | 10] [--press 60:start ...] [--frames n --shot f.bmp]`
  (screen 1 the map, 10 the shop). Vita3K, the menus only (about 30 s instead of the whole test):
  `tools/vita/run_vita3k.ps1 -Auto -MenuOnly -ShotDir <folder>` (autotest.txt "menu ...").
  Shop in the Vita test: Vita3K 2026-11-27, the shop 230 frames, its question 70; the main menu, map
  and shop at 52.6 frames per second overall (with the textures' upload).
- Vita test: the main menu, then the map (left, right, A: the hero choice, B, B: the save
  question in its dialog) run as a part of its own; Vita3K 60 frames per second, whole test
  passes (3 runs). Earlier note: the main menu runs as a part of its own (scripted presses in automatic runs: title,
  menu, difficulty): Vita3K 60 frames per second, no GL errors. Automatic runs show it after the
  level tour (before it, Vita3K went down loading the tour's level 2, as with the video); by
  hand it comes right after the video.
