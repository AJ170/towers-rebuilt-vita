# Xbox textures in the port

Status 2026-11-21: the renderer's texture loader exists and is checked. **The C decoder matches the
formats session's decoder on all 11,679 Xbox textures. On the PC GPU all 11,679 draw back as
decoded. With vitaGL in Vita3K one level's 166 textures upload (113 as compressed DXT) without a
GL error and look the same as on the PC.**

## Why Xbox textures

The format itself was decoded by the formats session (docs/formats.md section 2 and
`tools/formats/textures.py` on branch `claude/formats-d30f07`). The textures come in "xb" v5
records: a 0x80-byte header, with the NV2A format word at +0x38. They are the better source for
the Vita: same resolution as the PS2's, and most are **DXT1 / DXT5, which the Vita's GPU reads
natively**. They upload as they are (4 bits per pixel, mips included), with no conversion and a
quarter of the memory of RGBA.

Formats on the Xbox disc (79 bundles, 11,679 textures): DXT1 7,771, A8R8G8B8 (swizzled) 2,069,
DXT5 924, A1R5G5B5 624, A8 230, LIN_A8R8G8B8 45, R5G6B5 16.

## The code

| File | |
|---|---|
| `src/platform/xbox_texture.h/.c` | parse a record, size and data of each mip level, decode any mip to RGBA8 (DXT1/3/5, NV2A Morton unswizzle, the 8 / 16 / 32-bit formats), list every texture of a bundle (texture assets of tags 300, 350-352, 1150, 1151, 1250, 1350, 1400, and the world's own textures) |
| `src/platform/gfx_gl.c` `gfx_gl_texture_xbox` | GL texture with all mips: DXT via `glCompressedTexImage2D` (PC: when the driver has S3TC; Vita: always), the rest decoded |
| `tests/tex_check.c` | every texture of the disc decoded; lines to diff with the Python tool |
| `tests/tex_view.c` (+ `tex_gallery.c`) | PC gallery, `--check` (GPU read-back against the CPU decode), `--shot` |
| `tests/vita/vita_test.c` | part 3: the textures of `ux0:data/lotr/xbox/Worlds/01weat1.bfa` as a gallery |

UV convention: textures go up top row first, and the game's D3D texture coordinates (v = 0 at the
top) are used unchanged, so they match.

## Checks

1. **Decoder against the reference**: `tex_check <disc>/xbox` and the formats session's
   `textures.py` list the same 11,679 textures (bundle, asset, offset, size, format, mips) with the
   same CRC-32 of the decoded picture: **identical, line for line**. All mip levels decode inside
   their data.
2. **GPU path (PC)**: `tex_view <bundle> --check` for all 79 bundles. Each texture is drawn at 1:1
   and read back. **All 11,679 match** the CPU decode: non-DXT exactly, DXT within 2/255 (GPU
   rounding of the 1/3 and 2/3 colours).
3. **vitaGL (Vita3K)**: 166 textures of 01weat1.bfa, 113 compressed, uploaded in 0.25 s, no GL
   error. The gallery screenshot looks the same as the PC's. (vitaGL does not know
   `GL_UNPACK_ALIGNMENT`; `gfx_gl.c` skips it on the Vita, which removed a stray GL error.)

## Next

The level geometry: the formats session decoded the Xbox world (octree nodes -> XBDD batches ->
per-texture vertex / index buffers, 32-byte vertices with two UV sets, triangle strips) and the
lighting rule (texture x light map, or x vertex colour). With the shaders and textures done, a
first world draw on the PC and the Vita is the next step (docs/renderer.md section 6).
