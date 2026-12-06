# Animated characters

Status 2026-11-21: **the Xbox character models play their animations on the GPU, on the PC and
with vitaGL, with the same code.** The reader matches the formats session's tools on every
bundle; the poses match to within 0.001 %. A viewer, not yet the game's figure code: characters
stand in a row (their place in a level comes from spawners and scripts, not from the actor
record), lit by their level's sun, fill light and ambient as the game lights them.

## What it does

The formats session decoded the models, skeletons and animations (docs/formats.md section 3b,
`tools/formats/chars.py` and `anims.py` on branch `claude/formats-d30f07`):

- **Model** (" XBG   7"): parts with 48-byte vertices (position, normal, UV, two bone registers and
  weights; register = 3 x palette slot) and a palette slot -> bone; one triangle strip per part.
- **Skeleton** ("hier"): per bone an inverse bind and a bind matrix (row vectors) and the parent.
- **Animation** ("anim" v3): per bone compressed rotation keys (x, y, z / 32768, w rebuilt) and
  translation keys (/ 128), 300 ticks per second, changes from the bind pose:
  `skin(bone) = InvBind * (R(q), t) * Bind * skin(parent)`.
- **Which set and textures** a model uses: the first actor record (tag 500) naming it
  (+0x44 model, +0x48 animation set, +0x4c / +0x50 textures of part 0 / 1).

| File | |
|---|---|
| `src/platform/xbox_chars.h/.c` | the reader; the samplers (the game's `SampleQuaternionStream` / `SampleTranslationStream` rules) and `xbanim_skin` |
| `src/platform/chars_gl.h/.c` | upload (vertices unchanged) and draw (lights and shine as below): skinning in the vertex shader with the vertex's two bones; the bone matrices go in as `u_bones[register + column]`, the same constant addressing the game's own vertex shaders 12-29 use |
| `tests/chars_check.c` | the reader over every Xbox bundle; `--poses` prints bone matrices |
| `tests/char_view.c` | PC viewer: every animated character of a bundle in a row; LEFT / RIGHT = animation, UP / DOWN = zoom; `--anim k --time s --shot f.bmp --frames n` |
| `tests/vita/vita_test.c` part 5 | the same on the Vita (Weathertop's Frodo, Ringwraith, Aragorn); LEFT / RIGHT = animation |

## Lighting (the game's figure lighting)

Decoded from the Xbox code (2026-11-21, Ghidra read-only; tools/ghidra/DumpCallers.java,
DumpAsm.java): 0x2D840 fills the constants of the character vertex shaders 12-29 before each
character is drawn (register numbers read from the machine code: the helper 0x116A40 takes the
NV2A constant index in ECX). Vertex shader 12 computes, per vertex, with N the skinned normal in
world space:

    light = min(c16 + sum_i max(N . c[8 + i], c17.x) x c[12 + i], c17.y)        i = 0..3

| constants | filled with |
|---|---|
| c8 / c12 | the **sun**: direction and colour of the light object 0x1EE230, set by the world loader (0x447E0) from world header **+0xe0** (direction, normalised by 0x23220) and **+0xd0** (colour) |
| c9 / c13 | a **fill light**: the sun's direction turned **150 degrees** about the vertical (matrix 0x201230 = 0x2B680(150 x pi / 180)), colour **0.4** x the sun's |
| c10, c11 / c14, c15 | the two nearest **point lights** (the character's list at +0x594, at most 2: position - character position) |
| c16 | **ambient**: light object 0x1EE258 = world header **+0xf0** |
| c18-c21 | specular (shaders 18-29) |

Every colour is multiplied by the character's tint (+0x574..+0x580, 1 normally). The same light
objects are set by a script command (0xCA6D0) as well. `chars_gl.c` implements lights 1 and 2
and the ambient (`char_gl_level_light`), and the point lights (2026-11-26).

**Point lights** (0x2D840, the loop over the character's list at +0x594, at most 2 - the count
at +0x5a0 is clamped to 2): per light record, colour at +0x8, range at +0x14, position at
+0x18; direction = light position - the character's position (its matrix's translation),
normalised (c10 / c11); colour = the light's colour x (1 - distance^2 / range^2), 0 beyond the
range (c14 / c15) - the character's tint is not applied to them; unused slots get zero.
`chars_gl.c` takes the two lights of `light_gl_list` that reach the character most
(`light_gl_pick`, the props' choice). `char_view --light x y z r g b range` adds one; part 5 of
the Vita test lights the characters from its two torches (warm, range 8: the outer characters,
4 units away, get 0.75 of the colour, the middle one none).

## Shine (specular)

Decoded 2026-11-25 (Ghidra read-only), drawn by `chars_gl.c`. The game registers every
character with a **pair of textures** (0x52090: colour texture = the actor's **+0x4c**, gloss
mask = **+0x50**, an **A8** alpha-only texture; earlier taken for "part 1's texture"). Characters
without a gloss mask go into a no-gloss list drawn with vertex shader 12 / pixel shader 18 (no
shine); the others (0x50CA7: stage 0 = colour, stage 2 = gloss mask) with vertex shader **24**
(diffuse lights as above plus the shine; table 0x18D2E8) and pixel shader **21** (table
0x18D328):

    d = N . c18;  R = 2 d N - c18;  s = (R . c19) x clamp(3 d, 0, 1)
    shine = min((s > 0 ? s^c21.x : 0) x c21.y x c20.rgb, 1)
    colour = texture x diffuse + 2 x shine x (gloss mask alpha)

| constants | filled with (0x2D840) |
|---|---|
| c18 | the shine light: normalize(25 x sun.x, 25 x sun.y, H) - the world loader (0x447E0) keeps (+0xe0 x 25, +0xe4 x 25, H) at 0x3C35D0, H = the first float of the level's specular block (world header +0x64; 25-75) or 30 when there is none; cut-scenes use a fixed (5, -5, 15) offset |
| c19 | minus the camera's viewing direction, turned into the character's space (column 1 of model x view) though the normals are the world's; `instance_uniforms` turns it twice for the same result |
| c20 | the model header's **+0x18 colour** (r, g, b) x tint, with +0x24 |
| c21 | (model header **+0x28 power**, +0x24 **brightness**, 0, 0) |
| c17 | (0, 1, 2, 3) - fits every use in shaders 12-29 (a table with these values sits at 0x18D42C; its upload was not found) |

Model values: most characters grey 0.5, brightness 1, power 3; Aragorn white, 1.2, 3; Frodo
white, 6, power 1 - but Frodo (like the Ringwraiths) has no gloss mask, so no shine. With a
mask (Aragorn, the cave troll, Rohan's captain, ...) the shine shows on armour and metal only.
Also fixed: every model part uses the colour texture (the second texture is the mask; the cave
troll's chain had been drawn with it).

## Shadows

Decoded 2026-11-25 (Ghidra read-only), drawn by `shadow_gl.c`: the game's **stencil shadow
volumes** (the shadow pass 0x2F5A0 -> 0x30360, darkening 0x30000 / 0x30182).

- Each model carries a **shadow mesh** at **+0x5f8**: `{u32 nv, offset, u32 nt, offset, u32 ne,
  offset}` - vertices `{float x, y, z, u32 bone}` at +0x5fc + offset, triangles 3 x u16 at
  +0x604 + offset, edges `{u16 triangle 0, triangle 1, vertex 0, vertex 1}` at +0x60c + offset
  (`XbModel.shadow_*`; 633 of 677 Xbox models, the others have zero counts and no shadow).
- Every frame (0x2FA10..0x2FED0): the vertices are moved by their bones; a triangle faces away
  from the light when (e1 x e2) . (p0 - L) >= 0, L = the shine light point (25 sun.x, 25 sun.y,
  H) of the character (0x2DEF0); the silhouette edges lie between a lit and an unlit triangle;
  every vertex is pushed away from L onto z = -1 of the character's own space (one unit below
  its feet). Drawn into the stencil buffer only: the lit triangles as they are, the unlit ones
  pushed out (the caps), a quad per silhouette edge; front faces add one, back faces take one
  (wrapping), where the depth test passes.
- Then a full-screen quad darkens the picture where the stencil is not 0 (0x2FFD0, called by the
  shadow pass 0x515A0): blend ADD, source factor ZERO, destination factor SRC_ALPHA, the quad's
  colour = texture factor (alpha byte = the argument) - so the picture keeps **argument / 255**
  of its light. The argument is the level's specular block (world header +0x64) field **+4 x 2**
  (0x44050; 45 x 2 without a block or in cut-scenes): 0.80 of the light kept in 00ISUL1,
  01WEAT1, 02GATE2, 04BALIN1, 17TOP1; 0.75 in 16ROHAN1, 21ORTH2; 0.70 in 13AMON1, 16ROHAN2 / 3;
  0.50 in 18HOLE1; 0.35 in 14FANG2, 20YARD1, 21ORTH1 (no block). `CharGL.shadow_keep` (char_gl_level_light). (Decoded 2026-11-26;
  before, 0.5 was an estimate.)
- `char_view` draws a flat ground under the characters (`--pitch -0.6` looks from above); part 5
  of the Vita test the same. Checked by eye: the shadows start at the feet and all point away
  from the level's light (Rohan 1 behind the characters, Weathertop to the side).
- vitaGL (Vita3K, 2026-11-25): stencil 8 bits; part 5 with shadows, torches and characters at
  60 frames per second, about 3,200 volume triangles, GL error 0x0. The volume pass blends
  (0, 1) as well as masking colour, so nothing is drawn should a driver ignore the colour mask.
  Seen in Vita3K (2026-11-25): shadows on the ground beside the characters, torches burning.
  Lesson: clearing the stencil buffer in every frame's first clear (gfx_gl_begin_frame) made
  vitaGL draw nothing at all in Vita3K (every screen black); `shadow_gl_begin` clears it on its
  own, once a frame, before the first volume.

## Checks

1. **Reader against chars.py / anims.py**: `chars_check <disc>/xbox` and the same counts from the
   formats session's tools give identical lines for **all 61 bundles with characters**: 697 models,
   parts, vertices, indices, palette entries, skeletons, bones, animations, rotation and
   translation keys, and which models link to an animation set. Every strip index lies inside its
   part and every palette bone inside its skeleton.
2. **Poses**: the bone matrices of the first two animations of every skeleton at half their length
   (62,598 matrices) against anims.py's `skin_matrices`: largest relative difference
   **9.6e-6** (C single precision against Python double).
3. **Pictures (PC)**: Weathertop's Frodo, Ringwraith and Aragorn and Rohan 1's nine characters,
   textured, animated, no tearing at any joint.
4. **vitaGL (Vita3K)**: Frodo, a Ringwraith and Aragorn animated, **60 frames per second**, GL error 0x0
   (2026-11-21; part 5 of the test app, screenshot taken by `run_vita3k.ps1 -ShotDir` as chars.png).

## Open

- Placing characters in a level needs the game code that spawns and moves them (actors, brains,
  paths) - the main port's work in `src/game/`.
- Weapons attached to bones (props), lip-sync and head tracking are not drawn.
- Fog: the game fogs characters too - its figure vertex shaders come in threes like the
  props' 30 / 31 / 32 (12 without fog: oFog = 1; 13 linear and 14 exponential, the same fog
  instructions as the level's shaders 03 / 04; likewise 18-20, 21-23, 24-26). `chars_gl.c`
  applies the level's fog (fog_gl.h, the same curve as the level) when `char_gl_fog` is 1; off
  by default, since the viewers draw characters without a level. `char_view --fog func density
  start grey` turns it on by hand. (2026-11-26)

## Shimmer (2026-12-02)

A character whose +0x110 bit 18 is set (Frodo with the Ring on) is drawn only as a shine: `char_gl_draw_shimmer`, after everything
solid, with the actor record's third texture (+0x2c) as the mask. Details in RECON.md, "Looks".
