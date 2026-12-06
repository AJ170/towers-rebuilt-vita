# First world rendering

Status 2026-11-21: **the Xbox level geometry draws on the PC and with vitaGL (Vita3K), with the
same code.** The reader matches the formats session's world.py on all 56 Xbox level bundles.
Not yet the game's own drawing code: this is a viewer that shows the levels as the data describes
them, to build the renderer on.

## What is drawn

The level geometry of a bundle's "XBWB" world asset. The format was decoded by the formats session
(docs/formats.md section 3, tools/formats/world.py on branch `claude/formats-d30f07`):
sectors -> octree leaves -> "XBDD" batches. One vertex buffer and one index buffer per texture,
32-byte vertices (position, B G R A colour, UV, light-map UV), every batch a triangle strip.

- The game's buffers go to the GPU **unchanged**, one vertex / index buffer pair per texture. Each
  batch is one `glDrawElements(GL_TRIANGLE_STRIP)` into its texture's buffers. The colour bytes
  stay B, G, R, A and the shader swizzles them.
- Lighting rule (formats session): **colour = texture(uv) x (light map(uv2) if the batch has one,
  else the vertex colour)**, plain multiply: x1, confirmed by the formats session (the Xbox colours are exactly twice the PS2's,
  whose scale is 128 = 1.0).
- **Render flags** (decoded by the formats session from the batch loop 0x47840 and the cull
  state at 0x114f20): bit 0 = the texture tiles in U, bit 1 = tiles in V (a clear bit clamps),
  bit 2 = two-sided. So 0 = clamped, 3 = tiled, 4 = clamped two-sided, 7 = tiled two-sided. Every batch is drawn from both
  sides: culling needs the setting "GRAPHICS/Backface cull" (0x407DB8), which nothing turns on (2026-12-03, pictures of the
  original: half of Fangorn's moss was missing with culling).
- Each texture's own filter (0x471F0): header +0x14 bigger (0 nearest, 1 linear), +0x10 smaller (0 nearest, 1 linear, 2 nearest
  mip, 3 / 5 linear in linear mips, 4 linear in the nearest mip). `gfx_gl_texture_filter`.
- Alpha test, alpha > 0 and no blending, for every batch (0x471F0); here only where the texture can have holes: flags 4 and 7
  (A1R5G5B5), formats with alpha bits and DXT1 textures with holes.
- Leaves outside the view are skipped (their bounding boxes against the view).
- Not drawn yet: effects. Characters: docs/character-rendering.md (not fogged yet).

### Placed scenery (props)

Static props ("prxb" v3, bundle tags 200 / 1200 / 1300) and where the level places them
(object records of type 7 "propObj": position, rotation, prop and texture by name hash), as
decoded by the formats session (docs/formats.md section 3c, props.py). `src/platform/xbox_props.c`
reads them; `props_gl.c` uploads each model once (its parts' 32-byte vertices unchanged:
position, normal, UV; one strip per part) and draws each placement with its matrix
(translate x Rz x Ry x Rx), after the level and before plants and water.

Props have no baked light: the game lights them at run time. **Prop lighting, decoded
2026-11-21** (Ghidra, read-only): the prop pass 0x518D3 picks vertex shader 30 / 31 / 32 (no fog
/ linear / exponential fog; 58-60 with a second texture), and per prop 0x3E410 -> 0x3DA80 fills
c110 = ambient (light object 0x1EE258), c111 / c112 = the sun's direction / colour (0x1EE230),
c113 / c114 and c115 / c116 = two point lights (position, range^2; colour), c117.x = 0. Vertex
shader 30 computes, with N the normal turned by the prop's matrix and P its world position:
**ambient + max(N . sun, 0) x sun colour + sum over the 2 lights of max(N . (L - P)/|L - P|, 0)
x colour x max(range^2 - |L - P|^2, 0)**. (Props attached to something, +0x11c, get no point light: 0x503d0.) So props get
**texture x (ambient + sun colour x max(N . sun direction, 0))** from the world header (the
interim rule was already the game's; the sun direction is now normalised as 0x23220 does),
plus point lights from `light_gl.h`. The game picks the two lights that reach a prop most; the
levels have almost no fixed lights (object type 8, loader 0xF2810: `{u32 type (0 / 3 / 4), float
position[3], u32 colour (R << 24 | G << 16 | B << 8), float range, ...}`; only 02GATE2 has two,
of types the loader skips) - torches and fires are made at run time by effects and scripts.
`world_view --light x y z r g b range` adds one by hand; the Vita test's part 7 puts a test
torch beside the courtyard barrels. The world header values:
+0xd0 sun colour, +0xe0 sun direction (a unit vector), +0xf0 ambient colour (e.g. Weathertop
dim and bluish, Rohan 1 white sun with 0.5 grey ambient). Eight props of 16ROHAN1 ("propObj16"
to "propObj23") sit at the origin: templates that scripts presumably move; they are drawn there
for now (props.py places them there too).


### Sky, clouds, plants, water (added the same day)

All as the formats session decoded them (docs/formats.md section 3; world.py), read by
`xbox_world.c` and drawn by `world_gl_render`, in this order:

1. **Sky box** (header +0x4c, `ClSkyDome`): 6 textured faces of a 20000 x 20000 x 10000 box
   placed by the game's scale / move / rotate tables, around the camera, behind everything (no depth).
   The Xbox images are stored upside down compared with the PS2's, so v = 1 - v.
2. **Cloud layers** (header +0x58, `ClCloud`; Weathertop and 17TOP1): a 17 x 17 dome per layer
   around the camera, sized by the mission's far plane (800 / 400 / 300), edge faded by vertex
   alpha, blended, scrolling with the wind: offset = -(sin d, cos d) x speed x t.
3. The level geometry (above).
4. **Plants** (leaf list 3): textured quads, alpha-tested, grouped by texture (one draw per texture).
5. **Water** (leaf list 1): each patch's **own mesh** (2026-11-25: the game draws these, 0x49810
   / 0x49640 / 0x49fd0 - a triangle strip of 24-byte vertices x y z, u v, wave number 0..31;
   the record's +0x1c is the vertex count, +0x34 the offset into the block at resource table
   +0x14; all 1,110 patches of the 14 Xbox levels have one, inside the record's bounds: grids
   of up to 3 x 3 squares that join into whole water surfaces - the record's parallelogram is
   only one square of it and is kept as a fallback), colour bytes / 128, alpha byte / 256,
   blended over the level without writing depth; UVs as stored (0..1 across the patch),
   scrolling frac(t x (-sin r, -cos r) x sWaterSpeeds[i]); kind 2 "procedural" water uses
   world x / 64, y / 64 and does not scroll.
   **Colour** (0x49810, 2026-11-26): c100 = (colour byte 0, 1, 2) / 128 x the world's sun
   colour (header +0xd0, 0x44010) - byte 0 is red - and alpha = record +0x8 / 128 (not / 256:
   the Gates of Moria's lake is opaque, Rohan's water 0.5, Fangorn's 0.8). The reflections'
   alpha is the record's +0xa (16 bits) / 256 (0x49fd0: 0.05-0.06 in the shipped levels, so
   the mirrored sky is faint). world.py's rgb / alpha fields are kept as they are (world_geom_check
   compares them); the raw bytes are XbWater.colour_raw / alpha_byte / refl_alpha_word.
   **Second texture** (record +0x16, 0x49d60, 2026-11-26): 0x4a420 lists a patch with a second
   texture again under that texture with the flag 1, and 0x49d60 draws those over the water
   (after 0x49810, before the reflections): vertex shader 52 (UV = (u, 1 - v) of the stored
   UVs, the wobble), pixel shader 1 (texture x colour), clamped, blended; colour = the colour
   bytes / 128 without the sun, alpha = record +0x9 / 128. Used by the Gates of Moria (5
   textures), Rohan 1 / 3 and Helm's Deep (a different one per patch): shore and edge layers.
   `world_gl.c` group kind 3, `water_second`. (0x49fd0 walks these entries too, so the game
   lays the faint reflection twice on such patches; not copied.)
   **Wobble**: every water vertex moves up by the record's +0xc (world.py's "uv scale"; the
   vertex shaders 42 / 45 / 49 use it as the wave height, c102.z: 0.3 at the Gates of Moria,
   0.08 or 0 elsewhere) x wave(vertex's wave number): 7 tables of 32 waves (one per speed
   number, 0x40e9c8 + speed x 0x200), each 0.5 (sin(2 pi phase) + 1); at the start phase =
   random 0..1 and speed = base x (0.8 + 0.4 random), base 0.125 / 0.25 / 0.5 / 1 / 2 /
   0.084 / 0.042 cycles a second (0x4b2c0, 0x1711c8); each frame phase += dt x speed, dt at
   most 0.1 s (0x495a0, from 0x4a340). `world_gl.c` `waves_update` / `water_upload`: the water's
   vertices sit first in the extras and have their own buffer, moved on the CPU and uploaded
   anew each frame. (The game's way - the wave table as a shader constant array - was tried
   first: glUniform1fv on a `float[32]` uniform corrupted memory under vitaGL / Vita3K, and
   the next large level load crashed, 2 runs of 2; all 14 levels pass with the CPU version.)
6. **Procedural water** (kind 2: Fangorn, the Gates of Moria, Rohan 1 / 3, Helm's Deep hole):
   the Xbox's ripple simulation as the formats session decoded it (docs/formats.md "Xbox
   procedural water"), run on the CPU: a 128 x 128 height map (0.5 world units a texel, tiling
   every 64 units), 30 steps a second; each step adds the four diagonal neighbours' differences
   (pixel shader 10) plus the 0.169 pull back to flat and integrates against the previous map
   (pixel shader 12); a slope map (pixel shader 11) is uploaded each step. **Drawing**
   (0x49810, vertex shader 49 / pixel shader 13; corrected 2026-11-25 - the slope map does not
   bend the texture): a lighting lookup. Per vertex the half vector H = normalize(normalize(
   camera - vertex) + sun) (c135 = camera position, c139 = the world's sun direction, header
   +0xe0, normalised; 0x43fd0 reads it); per pixel s = H . n with n the slope map's signed
   normal, t = c140 . n = 0 (c140 is zero); the patch texture is read at (s, t), clamped - in
   every Xbox level it is a 128 x 128 ramp, white at u = 0 to black at u = 1 (checked in
   16ROHAN1, 02GATE2, 14FANG2) - times the vertex colour, alpha = vertex alpha. So the water is
   dark where it faces the half vector (looking down with the sun high) and bright at glancing
   angles, and the ripples move that shading. Start: the game's
   four ripples of strength 0.26 at (0, 0), (32, 0), (0, 32), (32, 32). In the game, characters
   wading (`wade`, level_view.c), weapons and scripts add ripples (`world_gl_water_ripple`). (2026-12-03: the original's steps
   and drops; before, estimates and random drops.) Estimated, not read:
   gain 0.25, damping 0.985, the drop shape (a 4-texel cosine dent), and the slopes' scale
   (this CPU map holds 4 x the height differences, opposite sign: the shader takes -0.25).
   **Reflections** (ported 2026-11-25; labels "WORLD WATER/Reflections" / "Environment" /
   "Perturbation"). 0x4b570, while the level has procedural water (0x40e94c > 0) and
   reflections are on (0x40e910 = 0x3a31d4 && 0x40e950, both set at run time):
   1. 0x49250 makes a 256 x 256 picture the render target (surface 0x40e578, depth 0x40bc04,
      scissor 1..255), and 0x49640 marks the water patches in it (vertex shader 42, colour and
      alpha 0, depth LESS);
   2. 0x3d020(1) draws the sky into it **mirrored**: the camera matrix with z scaled by -1 and
      moved by 2 x the camera height (upside down about the camera's own height), blended by
      the picture's alpha (source 1 - dst alpha, destination dst alpha: only where the water was
      marked);
   3. 0x49fd0(0.5, 0, 1) draws every water patch again (vertex shader 45, pixel shader 14): the
      slope map at world xy / 64 (wrapping) bends the lookup into the picture (clamped) by
      texm3x2 dot products - s = 0.67 n.x + n.z x screen x / 640, t = 0.67 n.y + n.z x screen
      y / 480 (constants c135 / c136 / c137 set right there; 0.67 is 0x18d748) - colour = the
      picture, alpha = the patch's own (its word +0xa / 256), blended.
   So the water shows the sky mirrored in it, wobbling with the ripples. `world_gl.c`:
   `world_gl_reflections` draws the sky box and cloud layers mirrored into a 256 x 256
   off-screen picture (cleared, not marked: the pass only looks it up on the water), then
   `water_env` draws the water again with it (wobbling with it). Levels with a reflection set
   of sky faces (12 faces: 16ROHAN1, ...) draw that set into the picture (world.py: faces
   6..11 are the reflection set). With reflections off, the
   game still calls 0x49fd0 (0.5, alpha test > 0), but the picture then holds only the marked
   water (alpha 0), so that pass shows almost nothing; not drawn here.
   `world_view --no-env` turns the reflections off; `--water n` looks at the n-th procedural
   water patch from 30 units west.
   Vita3K (2026-11-25): all 14 levels of part 8 through twice, 59-60 frames per second (Gates of
   Moria part 58.6), GL error 0x0. **Off-screen targets are kept for the whole program** (the
   reflection picture and the lens drops' frame, `weather_gl.c`): freeing one with a level and
   loading the next level crashed Vita3K once two such targets were in use (after Helm's Deep,
   twice in a row; never with one, and not with the reflections off).

7. **Rain and snow** (world header +0x54: rain in 17TOP1, 18HOLE1, 20YARD1; snow in 02GATE2),
   after the scene: `src/platform/weather.c` simulates the game's ClRain as the formats session
   decoded it (docs/formats.md "Rain and snow"): falling drops spawned around the camera just
   above the top of the view, each falling until the level's impact-height grid (a walk along
   its path through the grid), rain splashes (128 around the camera, droplets sprayed by the
   VU1 microcode's rule and random generator), snow swaying sideways and moving with the camera.
   `weather_gl.c` draws rain as streaks (grey 0.8, alpha 0.15 top to 0.275 bottom), splash
   droplets as 2 x 2 pixel squares, snow as 0.3-unit sprites with the level's snow texture
   (world texture number at block +0x24). Estimated: the streak length (0.5 units).
   **Wind** (`ClWind`, cloth.py's Wind): blows towards the camera (base direction = minus the
   viewing direction), rises and falls over about 30 s with gusts; rain drops lean by the wind
   vector (factor 1: an estimate, the strength factor is not decoded); snow ignores it.
   **Lens drops** (`ClLenseWater`, lensdrops.py's Lens; rain levels): while the wind's strength
   is above 0.6 the rate is strength x 60 drops per 0.6 s, falling by 20 a second afterwards; up
   to 100 drops, each a circle in the game's 128 x 128 picture, shrinking from full size, fading
   (1 - t^2) and running down the lens when the camera looks level; inside each the screen
   shows blurred (9 taps one 128-texel apart; the game draws a 128 x 128 copy). While drops
   are possible the frame is drawn into an off-screen target and put on the screen afterwards,
   so the drops read it without copying the screen back (in Vita3K a copy back comes out
   black, as glReadPixels does; the copy stays only as a fallback). The Lua script factors (SetRainDropAlphaFactor and the others)
   change the running rain or snow through `level_state_weather_follow`; the alpha factor
   multiplies the decoded 0.15 / 0.275. Not yet: ToggleLenseWater.

7b. **Decals** (2026-11-26; the game's ClDecalManager, 0x4DF10..0x4E1F5): dark splat marks
   laid flat on the level. Made only by the Lua command `SetDecal(object, texture slot 0..3,
   size, hold, fade)` (0xB2520 -> 0x4E0D0; at most 16; the game data's ENEMY_DAMAGE_DECALS
   switch suggests hits use them too), centred on the object, and drawn in the level pass by
   0x48000: the level's nodes inside the box x, y +- size / 2, z +- 2 drawn again with vertex
   shader 2, uv = (world x, y - centre) / size + 0.5, colour (0, 0, 0, alpha) x the texture,
   clamped, alpha-tested, blended, depth EQUAL; alpha 1 for `hold`, then falling to 0 over
   `fade` (0x4E050 / 0x4DFB0; the tick taken as milliseconds). Textures: the bundle's tag-1400
   assets (64 x 64 A8 splats named 0..3; only 00ISUL1, 16ROHAN1 and 18HOLE1 carry them).
   `world_gl_decal_textures / world_gl_decal_add / world_gl_decals_tick`; drawn with depth
   LEQUAL and a small polygon offset. `world_view <bundle> --decal slot size [--decal-from
   <bundle with the textures>]` puts one 8 units ahead; part 7 of the Vita test has two
   (Rohan 1's textures), Vita3K 60 frames per second.

7c. **Dynamic lights on the level** (2026-11-26; 0x47950, the last of the level node passes
   0x48380 runs): the world registers each node a dynamic light reaches with up to three of
   its lights (0x47120; light records as the characters' - colour +0x8, range +0x14, position
   +0x18) and draws those nodes again, additive (ONE / ONE, depth EQUAL): vertex shader 8 makes
   per light (p - L) x 0.5 / range + 0.5, stages 0-2 read a 64 x 64 x 64 volume built at start-up
   (0x46EA0: 255 x max(0, 1 - |2 i / 63 - 1|) - a sphere falling off linearly, 0 outside), each
   times its light's colour, pixel shader 5 adds them and multiplies by the surface texture. So
   torches and fires light the ground and walls: + texture x colour x max(0, 1 - d / range).
   `world_gl.c` `lights_draw` (on by default, `world_gl_level_lights`): per leaf the lights of
   light_gl_list that reach it (at most three), falloff in the pixel shader, no fog on this
   pass. The shader is compiled once per run, the first time a light reaches a level (compiling
   it with every level load showed as ~4 frames per second lost in each level's first seconds
   in Vita3K). Seen on the PC: a warm pool on Helm's Deep's flagstones around a torch, barrels
   and crate lit too. Vita3K: 60 frames per second (the part where the shader is first compiled
   57.6).
7d. **See-through level batches** (2026-11-26; 0x47170 / 0x47E10): a batch whose texture word
   has bit 31 set is left out of the solid pass and drawn after it: vertex shader 1 (texture x
   vertex colour, no light map), alpha = the constant 0.675 (0x18d738) x the texture's,
   blended, alpha-tested. Only 21ORTH1 has them: 106 batches with its texture 8, a column 80
   units across and 600 high around the tower. `XbBatch.blended`, `world_gl.c` `blended_draw`.
   Vita3K: all 14 levels at 59-61 frames per second.

8. **Fog** (world header +0x50; `fog_gl.h`), on the level, props, plants and water, not the sky.
   Decoded from the Xbox code (2026-11-21, Ghidra, read-only): the world loader (0x437B5) reads
   the 16-byte block - u32 function (low 16 bits: 0 = "LIN", 1 / 2 = exponential; bit 17 a flag
   read by 0xE1C80, use not traced), float density, float start, R, G, B bytes - into the debug
   settings GRAPHICS/Fog/{Enable, Function, Density, Start, Red, Green, Blue} (0xE1880); fog is
   on when the block exists (Weathertop, Balin's Tomb and Orthanc have none). 0xE19E0 sends the
   colour and turns the start distance into depth units; 0xE1C20 builds vertex-shader constant
   c100 = (1 / start depth, LIN: 1 / density, EXP: density / ln 2, 0, 1), and the world draw
   picks vertex shader 56 (LIN) or 57 (EXP) instead of 55. Inferred (not read): the fog curve
   over distance d, taking the shaders' depth ratio as start / d - the only reading in which
   the fog grows with distance: LIN visibility = min(min(start / d, 1) / density, 1), EXP =
   exp(-(1 - min(start / d, 1)) x density); colour = mix(fog colour, colour, visibility). Levels:
   Fangorn LIN 0.8 / 20 (purple-grey mist), Isengard LIN 0.75 / 30 (grey), the Gates of Moria
   EXP 1 / 20 (blue-grey), Rohan 1 / 3 LIN 0.57 / 100, Helm's Deep courtyard EXP 0.85 / 40.
   To be compared with the original when a picture of the same view is available. Vita3K:
   fog shader builds; the Gates of Moria and Helm's Deep parts at 58-60 frames per second, GL error 0x0.

Plants and water are built once into one buffer, grouped by (texture, motion): Weathertop 637
plants in 6 draws; 02GATE2 (the Gates of Moria with its lake) 405 water patches + 835 plants in 6 draws.


| File | |
|---|---|
| `src/platform/xbox_world.h/.c` | the reader: header, sectors, node tree, leaves, batches, buffers, the world's textures |
| `src/platform/world_gl.h/.c` | upload + draw (GLSL ES 1.00 in the plain style vitaGL takes), view culling, a camera helper |
| `src/platform/gl_api.h/.c` | the OpenGL 2 functions under the same names on both (PC: loaded through SDL; Vita: vitaGL) |
| `tests/world_geom_check.c` | the reader over all Xbox levels, compared with world.py |
| `tests/world_view.c` | PC fly-through: W/S A/D or arrows, E/Q up/down, Shift faster; `--cam x y z yaw pitch --shot f.bmp --frames n` |
| `tests/vita/vita_test.c` part 4 | the same on the Vita: d-pad, R/L up/down, SQUARE faster; logs frames per second and draws |

## Checks

1. **Reader against world.py**: `world_geom_check <disc>/xbox` and the same counts from the
   formats session's `XboxWorld` give identical lines for **all 56 Xbox level bundles**: sectors,
   leaves, batches, vertex and strip-triangle sums, non-degenerate triangles, light-mapped
   vertices, and a CRC of every batch record. Also: vertex sum = header vertex count,
   strip-triangle sum = header triangle count, every index inside its batch's vertices, every
   buffer and texture present.
2. **Pictures (PC)**: Weathertop (ruins, steps, trees cut out, night vertex lighting), Balin's Tomb,
   Fangorn (tree cards cut out; its water patches are drawn since, see 6. above) look as expected.
   Weathertop from the middle: 320 draws, 17,400 triangles; Fangorn: up to ~2,200 draws.
3. **Water, plants, sky, clouds**: `world_geom_check` and world.py agree on all 56 Xbox level
   bundles: counts (equal to the header's +0x90 / +0x98), a CRC of every parsed water and plant
   value, the sky textures present (6 of 6, 12-face sets on 16ROHAN1 / 16ROHAN3, 5 of 6 where the
   bottom is missing) and the cloud layers. Pictures: Weathertop's storm sky and clouds; the sky
   walls' mountains sit on the horizon. Vita3K: the same scene (sky, clouds, 637 plants) at
   59.8 frames per second, 253 draws per frame on average, no GL error.
4. **Props**: `props_check <disc>/xbox` and the same counts from the formats session's props.py
   give identical lines for all 61 bundles with props (2,176 props, 1,372 placed: parts,
   vertices, indices, placed props with their textures, and a CRC of every placement). Every
   strip index lies inside its part. Pictures: Rohan 1's bomb carts with the Uruk-hai barrels
   stand on the village ground next to the houses (102 placed, 102 draws).
   Vita3K: Weathertop's props load without a GL error; the full scene still 60 frames per second.
5. **vitaGL (Vita3K)**: (2026-11-21, with culling and the water shader built: still 60 frames per second, GL error 0x0.) Weathertop uploaded in 0.07 s (102 textures, 91 compressed), no GL error,
   the picture is the same as the PC's. 300 frames turning in the middle: 60 frames per second,
   248 draws on average (353 most). Vita3K's speed says nothing about the console: the same log
   line from the real Vita will.

6. **Rain and snow against rainfx.py**: `weather_check <bundle> <dir> [--particles] --seconds 2`
   prints the same lines and writes the same OBJ files (every droplet and particle position at
   six moments, 3 decimals) as the formats session's `tools/formats/rainfx.py` for all four
   weather levels, rain drops, splashes and snow (2026-11-21). `world_view` on 20YARD1 / 02GATE2:
   rain streaks and splashes on the courtyard, snow flakes at the Gates, GL error 0x0.
   **Wind and lens drops against cloth.py / lensdrops.py**: `wind_lens_check` prints the wind
   vector and strength and the lens drops' quads for 600 ticks; the same printout from the
   reference classes (a few lines of Python importing `cloth.Wind` and `lensdrops.Lens`) is
   identical (600 wind steps, 3,573 drop quads). In world_view 17TOP1 / 20YARD1 the rain leans
   in gusts and blurred drops run down the lens. Vita3K (part 7 of the test app, Helm's Deep
   courtyard): 59 frames per second with about 1,150 rain drops, 510 splash droplets and 56
   lens drops, GL error 0x0; the lens drops show the blurred scene as on the PC.
   Vita3K (part 6 of the test app, the Gates of Moria with snow and the rippling lake): 57 frames
   per second, 263 draws, GL error 0x0.

7. **Every level on vitaGL (Vita3K, 2026-11-21)**: part 8 of the test app loads the 14 Xbox
   levels one at a time (world, props, water, weather, fog) from their "CameraStart" marker
   (world header +0x3c list: name[16], two corners, rows; the start is the box centre facing
   the first row) - all 14 upload and draw with GL error 0x0. Lesson for the port: vitaGL frees
   graphics memory after the GPU is done with it; making a new level's textures in the same
   moments as freeing the old one crashed Vita3K (also with everything else freed), so the app
   shows 15 black frames between freeing and loading, and frees each test part once passed.
   Each level logs its speed: 59-61 frames per second in Vita3K, 76-1,448 draws from the start
   position; heap in use 55-62 MB per level (no leak). **Fixed 2026-11-24: Vita3K stopped**
   a few level loads after 20YARD1 (read violation in its own code, or a silent exit). Cause,
   found by loading one level 14 times: 20YARD1's compressed (DXT1) textures with a side under
   16 pixels (8 x 32, 128 x 8, ... single-level) damage vitaGL's graphics memory; other levels
   (17TOP1, 16ROHAN2) load 14 times without trouble. `gfx_gl_texture_xbox` now unpacks such
   textures to RGBA on the Vita (they are tiny). Two full runs of the test app since: all 14
   levels, ALL DONE. Not the cause (each tried): Vita3K's texture cache, waiting for the GPU,
   deletion order, the lens drops' off-screen target, rain drawing, props, the test torch, the
   camera; vitaGL's garbage-collector priority and extra-memory settings made no difference.
   `tests/render_cycle.c` (PC, guarded heap blocks) and the step traces (`g_scene_trace`,
   `world_gl_verbose`) stay for similar hunts.

## Open questions

- Handedness: the coordinates are used as they are (Z up), as the formats session's exports do.
  Whether the original mirrors them (D3D is left-handed) is to be checked against a TooTawersRecomp
  screenshot from a known camera.
- Settled 2026-11-21: light-map scale (x1), render flags, back-face culling (above).
- Weathertop's one placed prop ("propObj", a 24-vertex box with a 32x32 texture at 0, 0, 2) shows
  as a pale square in the middle of the level: presumably a hidden template or marker like
  16ROHAN1's eight; which object flag hides it is not known yet.
- Draw calls: Fangorn reaches ~2,200 draws per frame from the middle of the level (the game uses
  a shorter far plane, 300 units). If the console is slow, merge batches that share a texture
  within a leaf (they share buffers already).

## The game's level state in the drawing (2026-11-28, `src/platform/level_state_gl.c`)

- **Rain, snow, wind.** The game side runs ClRain / ClWind::initialize at the level's start
  (`src/game/world/weather.c`, `level_weather`). The drawing now takes from it, instead of its
  own constants: the number of drops (rain 1536, snow 128), one drop every 0.0006 s, their speed
  (30 / 20 units a second), the spawn radius (60 / 45), the splashes (128, one every 0.0005 s;
  none in snow), the drops' two directions (straight down; every 4th (0.1, 0.1, -0.9899)), the
  rain colour (0.8 grey), the snow texture and whether the wind is on. The values are the same
  as the reference's, so `weather_check` prints and writes exactly what it did before (checked
  on 20yard1, 18hole1, 17top1, 02gate2); only the slanted drop's direction is the game's
  -0.9899 instead of -0.99 (normalised, a difference of 0.00005).
- **ShowSector.** Worlds without portals have one switch a sector (`src/game/world/sectors.c`);
  the level scripts turn sectors off with ShowSector. Each world leaf now knows its sector
  (`XbLeaf.sector`) and the world drawing (solid, see-through, lit and decal passes) skips the
  leaves of a switched-off sector, as ClWorld's draw 0x45430 does. 04balin1 turns sectors 3 and
  4 off at once; 16rohan3 turns 3 and 6 off after a few seconds (draw calls at its start view
  1977 -> 607: the far rocks on the left go). Worlds with portals have no table and are not
  affected.
- Programs that draw a level without running the game (`world_view` without `--play`, the Vita
  test) call `level_state_start` for the same values; with `--play` the game's level_start has
  made them and ShowSector changes show while the level runs. `world_view` logs the weather
  values it uses and the switched-off sectors.
