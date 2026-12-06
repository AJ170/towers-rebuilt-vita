# Particle effects

Status 2026-11-25: **the Xbox particle effects (fire, smoke, sparks, glows, dust...) are read,
run and drawn on the PC and with vitaGL, with the same code.** The format and the rules are the
formats session's (docs/formats.md section 3d, `tools/formats/pfx.py`, `pfxsim.py`). Effects are
started by the game's objects at run time (`generateParticle` with an effect id); the viewers
start them by hand.

| File | |
|---|---|
| `src/platform/xbox_pfx.h/.c` | reader of tag 700 ("arxb" v13): effects -> up to 8 emitters -> function blocks (emit, tick, second tick, kill) + settings; the frame textures ("ptex") |
| `src/platform/pfx.h/.c` | the simulation: pfxsim.py's rules (see below) |
| `src/platform/pfx_gl.h/.c` | drawing: camera-facing squares, frame texture x colour x alpha, normal or additive blending per emitter, depth-tested, not written, unsorted like the game |
| `tests/pfx_check.c` + `tools/xbox/pfx_lines.py` | the reader against pfx.py's JSON |
| `tests/pfx_view.c` | PC viewer: one effect at a time; LEFT / RIGHT = effect; `--effect id --time s --shot f.bmp --frames n`; `--counts` prints the particle count at five moments |
| `tests/vita/vita_test.c` part 5 | two torches (Weathertop effect 6) either side of the characters |

## The game's own particle code (2026-11-26)

The particles session ported the game's particle code itself (src/game/fx: ClPfxMachine /
ClPfxSystem / ClPfxPattern and their drawing, pfx_draw.c - checked against the Xbox code on all
14 levels; merged into this branch). `src/platform/pfxdraw_gl.c` is its renderer side, a
PfxDrawSink:

| what the game code hands over | drawn as |
|---|---|
| billboards (vertex shader 0x22) | the static quad (Xbox 0x18d510: (-1, 1), (-1, -1), (1, -1), (1, 1), uv 0..1) x the size in view space around the particle, uv x the flips |
| quads (vertex shader 0x35) | corner x half size -> the pattern's pivot -> the quad's rotation -> + position -> the pattern's matrix |
| strips: trails, lightning (vertex shader 0x28) | the given world-space vertices (position, ARGB, uv) |
| blend / render states | source SRC_ALPHA; destination INV_SRC_ALPHA or ONE; ADD or REVERSE_SUBTRACT; colour masks; no depth writes |
| meshes (props as particles) | the asset's own props (2026-11-26): its prop table (+0x14 count, +0x18 {hash, prop offset, texture offset}, offsets from the asset's start - and in these props the data block offset +0x11c counts from the asset's start too, unlike a bundle's props), drawn at once by the props renderer (`props_gl_draw_one`) with the particle's matrix (row vectors, position in row 3) and colour x alpha (blended below 1); the emitter's +0x6c / +0x6d flags are not used yet |

A frame is collected on the CPU and drawn with one buffer upload. Not yet: the 256 x 256
low-resolution pass of the normal billboards (0x18d561; switched off, they go straight to the
screen), the reflected pass. The effects' lights (pfx_hook_light_*) go into
light_gl_list slots 16..31 (props and characters lit by them; Weathertop's torch effect 6 makes
none).

- `tests/pfx_game_view` (PC): one effect (`--effect id --frames n --shot f.bmp`) or `--survey`:
  every effect of a bundle, 60 steps each. Weathertop: 108 effects, the most per effect added
  up 2,807 billboards, 1,209 quads (45 effects), 660 strip vertices (9), 32 meshes (3: effects
  130, 252, 352 - small grey debris chunks), GL error 0x0. Torch (6) and fire (12) look fuller than the stand-in below.
- Vita test part 5: the two torches from the game code, and debris (effect 352, mesh particles)
  in front of the characters every 4 s (up to 7 mesh particles); Vita3K 2026-11-26: about 320
  particles, **60 frames per second**, GL error 0x0, all 14 levels after. The particles cost
  about 0.4 ms a frame (0.18 ms running the effects, 0.10 ms the drawing walk, 0.12 ms GL, about
  47 draws; the test logs it as "PARTICLES: per frame ..."). A first run had shown 54 frames
  per second: Vita3K was compiling shader pipelines in those seconds (its overlay said so);
  two runs after measured 60.

**Decoded, deliberately not ported** (2026-11-26):
- **The low-resolution pass** (0x18d561 on; 0x365b0 / 0x38400 twice / 0x362b0): the normal
  billboards are drawn into a 256 x 256 picture (surface 0x2aaea0, A8R8G8B8, with its own
  depth / stencil 0x2a96a8): cleared, the screen's depth drawn into it at low resolution
  (vertex shader 0x25, vertices 0x18d568) so walls still hide particles, then the sorted
  particles twice - alpha only (destination alpha x (1 - particle alpha)), then colour with the
  normal blend - and 0x362b0 lays it over the screen: screen = picture colour + screen x picture
  alpha (blend ONE / SRC_ALPHA, alpha test >= 0). A fill-rate saving of the Xbox that softens
  particles; on the Vita it would need the scene's depth copied every frame (awkward in
  vitaGL) and would cost more than it saves, so they are drawn straight to the screen.
- **The mirrored pass** (0x3a940, `reflected` = 1): the frame code (ClGameModePlay::tick
  0x7c340) calls it only while its mirror camera is on (+0x481d, camera at +0x4820), between
  0xf12e0 / 0xf1310 and together with a mirrored character pass (0x252b0): part of the game's
  frame orchestration (the main port's), not of the effects.

The stand-in below (`pfx.c` / `pfx_gl.c`, pfxsim.py's rules) stays for `pfx_view` only.

## What runs (the stand-in)

- emit: rate x accumulated time new particles a frame, at most the emitter's maximum;
  emitFountain / emitFountainQuad position and velocity uniform in their boxes,
  emitFountainNoPos velocity only, emitFountainNoPosVel neither, emitEllipsoid radius / yaw /
  pitch in spherical coordinates around a centre;
- each particle: colour a random mix of the start and end colour, size and lifetime random in
  range, a random one of the emitter's frames;
- tick: the tickGeneral* ramps (fade in / out, grow / shrink over the particle's life),
  tickGeneralGravity drag and random acceleration, ...ZGrav gravity, tickGravityQuad gravity;
- kill: lifetime, killAge, killAlpha.

These cover 93 % of the emitters (Xbox levels: 21,491). Not yet: trails (170 emitters),
lightning (88), mesh particles (198), circles and line sequences (35), wind, emitters that
move; the free-turning cards of emitFountainQuad are drawn facing the camera.

## Checks

1. **Reader against pfx.py**: `pfx_check <bundle>` and `pfx_lines.py <bundle>_pfx.json` print
   identical lines for **all 63 Xbox files** - 8,894 effects, 21,491 emitters: functions, every
   parameter the renderer uses, settings (colours, sizes, lifetimes, rate, maximum, blend,
   flags, frames) and the frame textures' numbers and sizes.
2. **Simulation against pfxsim.py** (same 1/30 s steps, different random numbers): particle
   counts at 0.4 / 0.8 / 1.2 / 1.6 / 2.0 s - Weathertop effect 6 (torch): 123 137 143 141 159
   against pfxsim's 120 134 143 142 160; effect 12 (fire): 68 103 99 106 108 against 73 98 104
   100 104; effect 265 (glow): 8 11 11 10 11 against 8 12 10 11 11. The pictures match
   pfxsim's (flame with rising smoke, a cloud of burning puffs, a small glow).
3. **vitaGL (Vita3K)**: 108 effects, 34 frame textures of Weathertop uploaded, GL error 0x0;
   part 5 with two torches (310 particles) and all 14 levels of part 8 run through. (That run's
   speeds were low everywhere - other builds were running on the PC.)
