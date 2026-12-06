/* PS2 textures: see ps2_texture.h (a C copy of tools/formats/textures.py's PS2 part). */
#include "ps2_texture.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static uint8_t ps2_alpha(uint8_t a) { return a >= 0x80 ? 255 : (uint8_t)((a * 255 + 64) >> 7); }

int ps2tex_parse(const uint8_t *p, const uint8_t *end, Ps2Texture *t)
{
    memset(t, 0, sizeof *t);
    if (end - p < 0x80 || memcmp(p, "pb\x04\x00", 4) != 0) return -1;
    t->w = rd16(p + 8);
    t->h = rd16(p + 10);
    t->fmt = (int)rd32(p + 0xc);
    t->mips = p[0x1c];
    int haspal = p[0x1d];
    if (!t->w || !t->h || t->w > 2048 || t->h > 2048 || t->mips < 1 || t->mips > 7) return -1;
    int bpp2;   /* half-bytes per pixel */
    switch (t->fmt) {
    case 0: bpp2 = 8; break;
    case 1: bpp2 = 6; break;
    case 2: bpp2 = 4; break;
    case 3: case 4: case 7: case 10: bpp2 = 2; break;
    default: return -1;   /* 4-bit formats: not needed yet */
    }
    size_t pal = t->fmt == 4 ? 0x400u * (size_t)haspal : 0;
    const uint8_t *pix = p + 0x80 + pal + rd32(p + 0x20);
    if (pix + (size_t)t->w * t->h * bpp2 / 2 > end) return -1;
    t->upfmt = (int)rd32(p + 0x58);
    t->pal = pal ? p + 0x80 : NULL;
    t->npal = pal ? haspal : 0;
    t->pixels = pix;
    return 0;
}

/* GS memory addresses (PSMCT32 / PSMT8 pages) to undo the 8-bit pixels' 32-bit upload layout */
static const int BLOCK[4][8] = { { 0, 1, 4, 5, 16, 17, 20, 21 }, { 2, 3, 6, 7, 18, 19, 22, 23 },
                                 { 8, 9, 12, 13, 24, 25, 28, 29 }, { 10, 11, 14, 15, 26, 27, 30, 31 } };
static const int COLW32[16] = { 0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15 };
static const int COLW8[2][64] = {
    { 0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15,
      8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7 },
    { 8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7,
      0, 1, 4, 5, 8, 9, 12, 13, 0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15, 2, 3, 6, 7, 10, 11, 14, 15 } };

static int addr32(int x, int y, int ppr)
{
    int page = (y >> 5) * ppr + (x >> 6), px = x & 63, py = y & 31;
    return page * 2048 + BLOCK[py >> 3][px >> 3] * 64 + ((py & 7) >> 1) * 16 + COLW32[(py & 1) * 8 + (px & 7)];
}

static int addr8(int x, int y, int ppr)
{
    int page = (y >> 6) * ppr + (x >> 7), px = x & 127, py = y & 63;
    int by = py & 15, bx = px & 15, col = by >> 2, i = (by & 3) * 16 + bx;
    int word = page * 2048 + BLOCK[py >> 4][px >> 4] * 64 + col * 16 + COLW8[col & 1][i];
    int colb = ((i >> 3) & 1) * 2 + ((i >> 5) & 1);   /* ([0]*8 + [2]*8)*2 + ([1]*8 + [3]*8)*2 */
    return word * 4 + colb;
}

int ps2tex_decode_rgba(const Ps2Texture *t, uint8_t *out)
{
    size_t n = (size_t)t->w * t->h;
    const uint8_t *s = t->pixels;
    switch (t->fmt) {
    case 0:
        for (size_t i = 0; i < n; i++) {
            out[4 * i] = s[4 * i]; out[4 * i + 1] = s[4 * i + 1]; out[4 * i + 2] = s[4 * i + 2];
            out[4 * i + 3] = ps2_alpha(s[4 * i + 3]);
        }
        return 0;
    case 1:
        for (size_t i = 0; i < n; i++) {
            out[4 * i] = s[3 * i]; out[4 * i + 1] = s[3 * i + 1]; out[4 * i + 2] = s[3 * i + 2]; out[4 * i + 3] = 255;
        }
        return 0;
    case 2:
        for (size_t i = 0; i < n; i++) {
            uint16_t v = rd16(s + 2 * i);
            int r = v & 31, g = (v >> 5) & 31, b = (v >> 10) & 31;
            out[4 * i] = (uint8_t)(r << 3 | r >> 2); out[4 * i + 1] = (uint8_t)(g << 3 | g >> 2);
            out[4 * i + 2] = (uint8_t)(b << 3 | b >> 2); out[4 * i + 3] = v & 0x8000 ? 255 : 0;
        }
        return 0;
    default:
        break;
    }
    /* 8-bit: the palette (CSM1 order: in each 32 entries, 8-15 and 16-23 swapped) */
    uint8_t pal[256][4];
    for (int i = 0; i < 256; i++) {
        int k = (i & 31) >= 8 && (i & 31) < 16 ? i + 8 : (i & 31) >= 16 && (i & 31) < 24 ? i - 8 : i;
        if (t->pal) {
            memcpy(pal[i], t->pal + 4 * k, 3);
            pal[i][3] = ps2_alpha(t->pal[4 * k + 3]);
        } else {   /* no palette of its own: the indices as grey */
            pal[i][0] = pal[i][1] = pal[i][2] = (uint8_t)i;
            pal[i][3] = 255;
        }
    }
    int swz = t->upfmt == 0 && t->w >= 16 && t->h >= 4 && t->pal;
    int *w2l = NULL, ppr = t->w / 128 > 1 ? t->w / 128 : 1, w32 = t->w / 2, h32 = t->h / 2;
    if (swz) {   /* the GS memory: words of the 32-bit image -> its linear words */
        int pages = ((h32 + 31) / 32 + 1) * ppr * 2048 * 2 + 4096;
        w2l = (int *)malloc(sizeof(int) * (size_t)pages);
        if (!w2l) return -1;
        for (int i = 0; i < pages; i++) w2l[i] = 0;
        for (int y = 0; y < h32; y++)
            for (int x = 0; x < w32; x++) {
                int a = addr32(x, y, ppr);
                if (a < pages) w2l[a] = y * w32 + x;
            }
        for (int y = 0; y < t->h; y++)
            for (int x = 0; x < t->w; x++) {
                int a = addr8(x, y, ppr), wd = a >> 2;
                size_t src = wd < pages ? (size_t)w2l[wd] * 4 + (size_t)(a & 3) : 0;
                uint8_t idx = src < n ? s[src] : 0;
                memcpy(out + 4 * ((size_t)y * t->w + x), pal[idx], 4);
            }
        free(w2l);
        return 0;
    }
    for (size_t i = 0; i < n; i++) memcpy(out + 4 * i, pal[s[i]], 4);
    return 0;
}
