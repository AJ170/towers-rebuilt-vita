/* PS2 texture records ("pb" version 4, ClPbi) for the renderer: parse and decode to RGBA. The
 * format as the formats session decoded it (docs/formats.md section 2, tools/formats/textures.py):
 * header 0x80 bytes: 'pb' u16 4 | +4 u32 data size | +8 u16 width | +10 u16 height | +0xc u32
 * PixFmt | +0x1c u8 mip count | +0x1d u8 palette count | +0x20 u32 mip offsets[7] | +0x58 u32
 * upload PixFmt; then (PixFmt 4) 256-colour RGBA32 palettes in the GS CSM1 order; then the
 * pixels: linear, except PixFmt 4 with upload PixFmt 0, whose 8-bit pixels are pre-arranged in
 * the GS PSMCT32 page layout. PixFmt: 0 CT32, 1 CT24, 2 CT16, 3/4/7/10 T8 (5/6/8 T4 not
 * handled). Alpha is GS style: 0x80 = opaque. */
#ifndef LOTR_PS2_TEXTURE_H
#define LOTR_PS2_TEXTURE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h, fmt, upfmt, mips, npal;
    const uint8_t *pal;             /* the first palette (PixFmt 4), else NULL */
    const uint8_t *pixels;          /* mip 0 */
} Ps2Texture;

/* Parse a header at hdr (end: the end of the buffer). 0 = a texture this file can decode. */
int ps2tex_parse(const uint8_t *hdr, const uint8_t *end, Ps2Texture *t);
/* Decode mip 0 to RGBA8 (w * h * 4 bytes, rows top to bottom). 0 = ok. */
int ps2tex_decode_rgba(const Ps2Texture *t, uint8_t *out);

#endif
