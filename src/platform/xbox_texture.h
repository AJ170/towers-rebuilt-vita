/* Xbox texture records ("xb" version 5) for the renderer: parse, decode to RGBA, list the
 * textures of a bundle. Format as decoded by the formats session (docs/formats.md section 2,
 * tools/formats/textures.py on branch claude/formats-d30f07); this is the C version the port
 * runs, checked against that tool by tests/tex_check.c.
 *
 * Header (0x80 bytes): "xb" u16 5 | +4 u32 width | +8 u32 height | +0xc u32 engine format |
 * +0x30 u32 data offset (from the header; for the world's own textures from the world's pixel
 * data base) | +0x38 u32 NV2A Format word (bits 8-15 X_D3DFMT, 16-19 mip levels, 20-23 / 24-27
 * log2 width / height) | +0x40 u32 data size (all mips).
 * DXT1 / DXT3 / DXT5 are 4x4 blocks; the other formats are swizzled (NV2A Morton order) except
 * the LIN_ ones; every mip level follows the previous one.
 */
#ifndef LOTR_XBOX_TEXTURE_H
#define LOTR_XBOX_TEXTURE_H

#include <stddef.h>
#include <stdint.h>

/* X_D3DFMT values (= NV2A colour formats) */
enum {
    XBFMT_L8 = 0x00, XBFMT_AL8 = 0x01, XBFMT_A1R5G5B5 = 0x02, XBFMT_X1R5G5B5 = 0x03,
    XBFMT_A4R4G4B4 = 0x04, XBFMT_R5G6B5 = 0x05, XBFMT_A8R8G8B8 = 0x06, XBFMT_X8R8G8B8 = 0x07,
    XBFMT_DXT1 = 0x0c, XBFMT_DXT3 = 0x0e, XBFMT_DXT5 = 0x0f, XBFMT_LIN_A1R5G5B5 = 0x10,
    XBFMT_LIN_R5G6B5 = 0x11, XBFMT_LIN_A8R8G8B8 = 0x12, XBFMT_LIN_L8 = 0x13, XBFMT_A8 = 0x19,
    XBFMT_A8L8 = 0x1a, XBFMT_LIN_X8R8G8B8 = 0x1e,
};

typedef struct {
    int w, h, format, mips;         /* format: XBFMT_*; mips >= 1 */
    uint32_t engine_format;
    const uint8_t *header;          /* the 0x80-byte record */
    const uint8_t *pixels;          /* first byte of mip 0 */
    uint32_t size;                  /* bytes of pixel data (all mips) */
} XbTexture;

/* Parse a header at hdr (avail bytes from hdr to the end of the buffer). data_base: what the
   +0x30 offset counts from (NULL = the header itself); end: end of the buffer the pixels must
   lie in. Returns 0 if it is a valid texture of a known format. */
int xbtex_parse(const uint8_t *hdr, const uint8_t *data_base, const uint8_t *end, XbTexture *t);

const char *xbtex_format_name(int format);
int xbtex_is_dxt(int format);
/* Has the picture holes (drawn with the alpha test)? A format with alpha bits, or a DXT1 picture with see-through texels in
   at least 1 of 12 (its blocks can have them: Fangorn's hanging moss, Amon Hen's leaves; a few dark texels of solid pictures
   are stored as see-through too: 2 - 5 %). */
int xbtex_has_holes(const XbTexture *t);
float xbtex_holes(const XbTexture *t);      /* a DXT1 picture's share of see-through texels (other formats 0) */

/* Size and start of mip level `mip` (0 = full size). */
/* Where texel (x, y) of the full size lies in `pixels` (one-byte formats). */
uint32_t xbtex_texel_at(const XbTexture *t, int x, int y);
void xbtex_mip_size(const XbTexture *t, int mip, int *w, int *h);
uint32_t xbtex_mip_bytes(const XbTexture *t, int mip);
const uint8_t *xbtex_mip_data(const XbTexture *t, int mip);

/* Decode a mip level to RGBA8 (rows top to bottom, w * h * 4 bytes) into out. 0 = ok. */
int xbtex_decode_rgba(const XbTexture *t, int mip, uint8_t *out);

/* Every texture of a bundle: the texture assets (tags 300, 350-352, 1150, 1151, 1250, 1350,
   1400) and the textures inside the world asset (tag 0, "XBWB"). Calls fn for each with the
   asset index, its tag and the header's offset inside the asset. Returns how many. */
typedef void (*XbTexFn)(const XbTexture *t, int asset, uint32_t tag, uint32_t offset, void *ctx);
int xbtex_list_bundle(const uint8_t *data, size_t size, XbTexFn fn, void *ctx);

#endif
