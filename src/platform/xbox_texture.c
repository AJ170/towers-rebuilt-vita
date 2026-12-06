/* Xbox texture records: see xbox_texture.h. */
#include "xbox_texture.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* bytes per pixel of the uncompressed formats (0 = unknown / compressed) */
static int bpp_of(int f)
{
    switch (f) {
    case XBFMT_L8: case XBFMT_AL8: case XBFMT_LIN_L8: case XBFMT_A8: return 1;
    case XBFMT_A1R5G5B5: case XBFMT_X1R5G5B5: case XBFMT_A4R4G4B4: case XBFMT_R5G6B5:
    case XBFMT_LIN_A1R5G5B5: case XBFMT_LIN_R5G6B5: case XBFMT_A8L8: return 2;
    case XBFMT_A8R8G8B8: case XBFMT_X8R8G8B8: case XBFMT_LIN_A8R8G8B8: case XBFMT_LIN_X8R8G8B8: return 4;
    default: return 0;
    }
}

int xbtex_is_dxt(int f) { return f == XBFMT_DXT1 || f == XBFMT_DXT3 || f == XBFMT_DXT5; }

float xbtex_holes(const XbTexture *t)
{
    uint32_t n = (uint32_t)((t->w + 3) / 4) * (uint32_t)((t->h + 3) / 4), holes = 0;
    if (t->format != XBFMT_DXT1 || n * 8 > t->size) return 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *b = t->pixels + 8 * i;
        if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) continue;
        for (int k = 4; k < 8; k++)
            for (int s = 0; s < 8; s += 2) holes += (b[k] >> s & 3) == 3;
    }
    return (float)holes / (float)(n * 16);
}

int xbtex_has_holes(const XbTexture *t)
{
    return t->format == XBFMT_A1R5G5B5 || t->format == XBFMT_A4R4G4B4 || t->format == XBFMT_A8R8G8B8 || t->format == XBFMT_DXT3 ||
           t->format == XBFMT_DXT5 || xbtex_holes(t) * 12.0f >= 1.0f;
}

static int is_linear(int f)
{
    return f == XBFMT_LIN_A1R5G5B5 || f == XBFMT_LIN_R5G6B5 || f == XBFMT_LIN_A8R8G8B8 ||
           f == XBFMT_LIN_L8 || f == XBFMT_LIN_X8R8G8B8;
}

const char *xbtex_format_name(int f)
{
    switch (f) {
    case XBFMT_L8: return "L8"; case XBFMT_AL8: return "AL8"; case XBFMT_A1R5G5B5: return "A1R5G5B5";
    case XBFMT_X1R5G5B5: return "X1R5G5B5"; case XBFMT_A4R4G4B4: return "A4R4G4B4";
    case XBFMT_R5G6B5: return "R5G6B5"; case XBFMT_A8R8G8B8: return "A8R8G8B8";
    case XBFMT_X8R8G8B8: return "X8R8G8B8"; case XBFMT_DXT1: return "DXT1"; case XBFMT_DXT3: return "DXT3";
    case XBFMT_DXT5: return "DXT5"; case XBFMT_LIN_A1R5G5B5: return "LIN_A1R5G5B5";
    case XBFMT_LIN_R5G6B5: return "LIN_R5G6B5"; case XBFMT_LIN_A8R8G8B8: return "LIN_A8R8G8B8";
    case XBFMT_LIN_L8: return "LIN_L8"; case XBFMT_A8: return "A8"; case XBFMT_A8L8: return "A8L8";
    case XBFMT_LIN_X8R8G8B8: return "LIN_X8R8G8B8";
    default: return NULL;
    }
}

int xbtex_parse(const uint8_t *hdr, const uint8_t *data_base, const uint8_t *end, XbTexture *t)
{
    if (end - hdr < 0x80 || memcmp(hdr, "xb\x05\x00", 4) != 0) return -1;
    uint32_t w = rd32(hdr + 4), h = rd32(hdr + 8), word = rd32(hdr + 0x38), size = rd32(hdr + 0x40);
    int f = (int)(word >> 8) & 0xff;
    if (!w || !h || w > 4096 || h > 4096 || !xbtex_format_name(f)) return -1;
    if (!is_linear(f) && ((1u << ((word >> 20) & 15)) != w || (1u << ((word >> 24) & 15)) != h)) return -1;
    const uint8_t *pix = (data_base ? data_base : hdr) + rd32(hdr + 0x30);
    if (pix > end || (size_t)(end - pix) < size) return -1;
    t->w = (int)w;
    t->h = (int)h;
    t->format = f;
    t->mips = (int)(word >> 16) & 15;
    if (t->mips < 1) t->mips = 1;
    t->engine_format = rd32(hdr + 0xc);
    t->header = hdr;
    t->pixels = pix;
    t->size = size;
    return 0;
}

void xbtex_mip_size(const XbTexture *t, int mip, int *w, int *h)
{
    *w = t->w >> mip; if (*w < 1) *w = 1;
    *h = t->h >> mip; if (*h < 1) *h = 1;
}

uint32_t xbtex_mip_bytes(const XbTexture *t, int mip)
{
    int w, h;
    xbtex_mip_size(t, mip, &w, &h);
    if (xbtex_is_dxt(t->format)) {
        uint32_t bw = (uint32_t)(w + 3) / 4, bh = (uint32_t)(h + 3) / 4;
        return bw * bh * (t->format == XBFMT_DXT1 ? 8u : 16u);
    }
    return (uint32_t)(w * h * bpp_of(t->format));
}

const uint8_t *xbtex_mip_data(const XbTexture *t, int mip)
{
    const uint8_t *p = t->pixels;
    for (int m = 0; m < mip; m++) p += xbtex_mip_bytes(t, m);
    return p;
}

/* ---- decoding --------------------------------------------------------------------------- */

static void c565(uint16_t c, uint8_t *o)
{
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    o[0] = (uint8_t)(r << 3 | r >> 2); o[1] = (uint8_t)(g << 2 | g >> 4); o[2] = (uint8_t)(b << 3 | b >> 2);
}

static void dxt_decode(const uint8_t *p, int w, int h, int f, uint8_t *out)
{
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bs = f == XBFMT_DXT1 ? 8 : 16;
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            const uint8_t *q = p + (size_t)(by * bw + bx) * bs;
            uint8_t alpha[16];
            int has_alpha = 0;
            if (f == XBFMT_DXT5) {
                uint8_t a0 = q[0], a1 = q[1], ap[8];
                uint64_t bits = 0;
                for (int k = 0; k < 6; k++) bits |= (uint64_t)q[2 + k] << (8 * k);
                ap[0] = a0; ap[1] = a1;
                if (a0 > a1) for (int i = 1; i < 7; i++) ap[1 + i] = (uint8_t)(((7 - i) * a0 + i * a1) / 7);
                else {
                    for (int i = 1; i < 5; i++) ap[1 + i] = (uint8_t)(((5 - i) * a0 + i * a1) / 5);
                    ap[6] = 0; ap[7] = 255;
                }
                for (int i = 0; i < 16; i++) alpha[i] = ap[(bits >> (3 * i)) & 7];
                has_alpha = 1;
                q += 8;
            } else if (f == XBFMT_DXT3) {
                for (int i = 0; i < 16; i++) alpha[i] = (uint8_t)(((q[i / 2] >> (4 * (i & 1))) & 15) * 17);
                has_alpha = 1;
                q += 8;
            }
            uint16_t c0 = rd16(q), c1 = rd16(q + 2);
            uint32_t idx = rd32(q + 4);
            uint8_t pal[4][4], a[3], b[3];
            c565(c0, a); c565(c1, b);
            int four = !(f == XBFMT_DXT1 && c0 <= c1);
            for (int k = 0; k < 3; k++) {
                pal[0][k] = a[k]; pal[1][k] = b[k];
                if (four) {
                    pal[2][k] = (uint8_t)((2 * a[k] + b[k]) / 3);
                    pal[3][k] = (uint8_t)((a[k] + 2 * b[k]) / 3);
                } else {
                    pal[2][k] = (uint8_t)((a[k] + b[k]) / 2);
                    pal[3][k] = 0;
                }
            }
            pal[0][3] = pal[1][3] = pal[2][3] = 255;
            pal[3][3] = four ? 255 : 0;
            for (int i = 0; i < 16; i++) {
                int y = by * 4 + (i >> 2), x = bx * 4 + (i & 3);
                if (x >= w || y >= h) continue;
                const uint8_t *c = pal[(idx >> (2 * i)) & 3];
                uint8_t *o = out + 4 * ((size_t)y * w + x);
                o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
                o[3] = has_alpha ? alpha[i] : c[3];
            }
        }
}

/* NV2A swizzle: interleave x and y bits while both have bits left, then the rest of the larger */
static uint32_t spread(uint32_t v, uint32_t mask)
{
    uint32_t r = 0;
    for (uint32_t b = 1; mask; b <<= 1) {
        uint32_t low = mask & (~mask + 1);
        if (v & b) r |= low;
        mask &= mask - 1;
    }
    return r;
}

static void swizzle_masks(int w, int h, uint32_t *xm, uint32_t *ym)
{
    uint32_t bit = 1, mbit = 1;
    *xm = *ym = 0;
    while (bit < (uint32_t)w || bit < (uint32_t)h) {
        if (bit < (uint32_t)w) { *xm |= mbit; mbit <<= 1; }
        if (bit < (uint32_t)h) { *ym |= mbit; mbit <<= 1; }
        bit <<= 1;
    }
}

uint32_t xbtex_texel_at(const XbTexture *t, int x, int y)
{
    uint32_t xm, ym;
    if (t->format == XBFMT_LIN_L8) return (uint32_t)(y * t->w + x);
    swizzle_masks(t->w, t->h, &xm, &ym);
    return spread((uint32_t)x, xm) | spread((uint32_t)y, ym);
}

static void texel(int f, const uint8_t *s, uint8_t *o)
{
    uint16_t v;
    switch (f) {
    case XBFMT_A8R8G8B8: case XBFMT_LIN_A8R8G8B8:
        o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3]; return;
    case XBFMT_X8R8G8B8: case XBFMT_LIN_X8R8G8B8:
        o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255; return;
    case XBFMT_A8: o[0] = o[1] = o[2] = 255; o[3] = s[0]; return;
    case XBFMT_L8: case XBFMT_LIN_L8: o[0] = o[1] = o[2] = s[0]; o[3] = 255; return;
    case XBFMT_AL8: o[0] = o[1] = o[2] = o[3] = s[0]; return;
    case XBFMT_A8L8: o[0] = o[1] = o[2] = s[0]; o[3] = s[1]; return;
    case XBFMT_R5G6B5: case XBFMT_LIN_R5G6B5:
        c565(rd16(s), o); o[3] = 255; return;
    case XBFMT_A4R4G4B4:
        v = rd16(s);
        o[0] = (uint8_t)(((v >> 8) & 15) * 17); o[1] = (uint8_t)(((v >> 4) & 15) * 17);
        o[2] = (uint8_t)((v & 15) * 17); o[3] = (uint8_t)((v >> 12) * 17); return;
    default: {   /* 1555 */
        v = rd16(s);
        int r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
        o[0] = (uint8_t)(r << 3 | r >> 2); o[1] = (uint8_t)(g << 3 | g >> 2); o[2] = (uint8_t)(b << 3 | b >> 2);
        o[3] = (v & 0x8000) || f == XBFMT_X1R5G5B5 ? 255 : 0;
        return;
    }
    }
}

int xbtex_decode_rgba(const XbTexture *t, int mip, uint8_t *out)
{
    int w, h;
    if (mip < 0 || mip >= t->mips) return -1;
    xbtex_mip_size(t, mip, &w, &h);
    const uint8_t *p = xbtex_mip_data(t, mip);
    if (p + xbtex_mip_bytes(t, mip) > t->pixels + t->size) return -1;
    if (xbtex_is_dxt(t->format)) { dxt_decode(p, w, h, t->format, out); return 0; }
    int bpp = bpp_of(t->format);
    if (!bpp) return -1;
    if (is_linear(t->format)) {
        for (int i = 0; i < w * h; i++) texel(t->format, p + (size_t)i * bpp, out + 4 * (size_t)i);
        return 0;
    }
    uint32_t xm, ym;
    swizzle_masks(w, h, &xm, &ym);
    for (int y = 0; y < h; y++) {
        uint32_t sy = spread((uint32_t)y, ym);
        for (int x = 0; x < w; x++)
            texel(t->format, p + (size_t)(sy | spread((uint32_t)x, xm)) * bpp, out + 4 * ((size_t)y * w + x));
    }
    return 0;
}

/* ---- the textures of a bundle ----------------------------------------------------------- */

static int is_texture_tag(uint32_t tag)
{
    return tag == 300 || tag == 350 || tag == 351 || tag == 352 || tag == 1150 || tag == 1151 ||
           tag == 1250 || tag == 1350 || tag == 1400;
}

int xbtex_list_bundle(const uint8_t *data, size_t size, XbTexFn fn, void *ctx)
{
    if (size < 8 || data[0] != 9) return 0;
    uint32_t tab = rd32(data + 4);
    if (tab + 4 > size) return 0;
    uint32_t n = rd32(data + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return 0;
    int found = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = data + tab + 4 + i * 12;
        uint32_t tag = rd32(e), off = rd32(e + 4);
        uint32_t next = tab;          /* the asset ends where the next one (by offset) starts */
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(data + tab + 4 + j * 12 + 4);
            if (o > off && o < next) next = o;
        }
        if (off >= size || next > size || next < off) continue;
        const uint8_t *a = data + off, *end = data + next;
        XbTexture t;
        if (is_texture_tag(tag)) {
            if (xbtex_parse(a, NULL, end, &t) == 0) { fn(&t, (int)i, tag, 0, ctx); found++; }
        } else if (tag == 0 && end - a >= 0x44 && memcmp(a, "XBWB", 4) == 0) {
            /* the world: its texture table (+0x40) gives where the shared-base headers lie
               (+0x10 .. +0x18) and the pixel base (+0x20); others count from themselves */
            uint32_t tt = rd32(a + 0x40), lo = 0, hi = 0, base = 0;
            int have = tt && (size_t)tt + 0x24 <= (size_t)(end - a);
            if (have) { lo = rd32(a + tt + 0x10); hi = rd32(a + tt + 0x18); base = rd32(a + tt + 0x20); }
            for (uint32_t p = 0; p + 0x80 <= (uint32_t)(end - a);) {
                const uint8_t *q = memchr(a + p, 'x', (size_t)(end - a) - p);
                if (!q) break;
                p = (uint32_t)(q - a);
                if (p % 4 == 0 && p + 4 <= (uint32_t)(end - a) && memcmp(q, "xb\x05\x00", 4) == 0) {
                    const uint8_t *b = have && lo <= p && p < hi ? a + base : NULL;
                    if (xbtex_parse(q, b, end, &t) == 0) { fn(&t, (int)i, tag, p, ctx); found++; p += 4; continue; }
                }
                p++;
            }
        }
    }
    return found;
}
