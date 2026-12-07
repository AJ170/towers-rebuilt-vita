/* The pictures that name hero 4, for an extra hero in his place: see guest_gl.h (guest_shop_picture).
 *
 * UI/upgbigi.BFF and UI/upgradei.BFF (the shop between levels and in play; picture 0) and UI/endlvl.BFF (the results; picture 3,
 * Isildur's of the four) are 512 x 256 DXT1 pictures with Isildur at the left and his name over him. As The128ReBits' Extra Heroes
 * mod does (heroes.c of Gumpolas' TooTawersRecomp: build_upg, upg_picture; MIT, docs/third-party.md), the left 280 columns become
 * a picture of the extra hero, faded into what was there, and his name is written where Isildur's was:
 *   - Gandalf, Frodo, Lurtz, the Berserker: a film still of the game's own (UI/stills1-3.BFF, 640 x 448, four bytes a point);
 *   - Boromir, Elrond, Sauron (no still of them): half the face of his model's texture, mirrored into a round cameo on black.
 * The names are the mod's drawings (guest_title.inc: the letters and their dark edge). Only the piece needed is read from a file. */
#include "guest_gl.h"

#include "platform.h"
#include "world/heroes.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "guest_title.inc"

#define PIC_W 280
#define PIC_FADE 80

/* (the order: world/heroes.h) */
static const struct { const char *file; uint32_t key; int tag, x0, y0, x1, y1; } src_of[EXTRA_HEROES] = {
    { "xbox/Worlds/04BALIN1.bfa", 0xFD8B0956u, 300, 0, 0, 46, 84 },     /* Boromir: his face */
    { "xbox/UI/stills2.BFF", 6, 350, 0, 30, 380, 448 },                 /* Gandalf at Saruman's table */
    { "xbox/UI/stills1.BFF", 2, 350, 40, 0, 520, 448 },                 /* Frodo */
    { "xbox/UI/stills2.BFF", 5, 350, 0, 0, 330, 448 },                  /* Lurtz */
    { "xbox/Worlds/00ISUL1.bfa", 0xDF80247Eu, 300, 0, 0, 40, 80 },      /* Elrond: his face */
    { "xbox/UI/stills3.BFF", 7, 350, 120, 0, 520, 448 },                /* the Uruk-hai host */
    { "xbox/Worlds/00ISUL1.bfa", 0x1748140Cu, 300, 0, 0, 70, 100 },     /* Sauron: his helm */
};
static const struct { const uint8_t *fill, *edge; int w, h; } name_of[EXTRA_HEROES] = {
    { s_name_boromir_fill, s_name_boromir_edge, NAME_BOROMIR_W, NAME_BOROMIR_H },
    { s_name_gandalf_fill, s_name_gandalf_edge, NAME_GANDALF_W, NAME_GANDALF_H },
    { s_name_frodo_fill, s_name_frodo_edge, NAME_FRODO_W, NAME_FRODO_H },
    { s_name_lurtz_fill, s_name_lurtz_edge, NAME_LURTZ_W, NAME_LURTZ_H },
    { s_name_elrond_fill, s_name_elrond_edge, NAME_ELROND_W, NAME_ELROND_H },
    { s_name_urukhai_fill, s_name_urukhai_edge, NAME_URUKHAI_W, NAME_URUKHAI_H },
    { s_name_sauron_fill, s_name_sauron_edge, NAME_SAURON_W, NAME_SAURON_H },
};

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* ---- DXT1 <-> 0xRRGGBB ---- */
static void c565(uint16_t c, int o[3]) { o[0] = ((c >> 11) & 31) * 255 / 31; o[1] = ((c >> 5) & 63) * 255 / 63; o[2] = (c & 31) * 255 / 31; }
static uint16_t to565(int r, int g, int b) { return (uint16_t)(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255)); }
static void dxt1_decode(const uint8_t *d, int w, int h, uint32_t *out)
{
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4, d += 8) {
            const uint16_t a = (uint16_t)(d[0] | d[1] << 8), b = (uint16_t)(d[2] | d[3] << 8);
            const uint32_t bits = rd32(d + 4);
            uint32_t pal[4];
            int ca[3], cb[3], c[3];
            c565(a, ca); c565(b, cb);
            for (int k = 0; k < 4; k++) {
                for (int i = 0; i < 3; i++) {
                    if (k < 2) c[i] = k ? cb[i] : ca[i];
                    else if (a > b) c[i] = k == 2 ? (2 * ca[i] + cb[i]) / 3 : (ca[i] + 2 * cb[i]) / 3;
                    else c[i] = k == 2 ? (ca[i] + cb[i]) / 2 : 0;
                }
                pal[k] = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | (uint32_t)c[2];
            }
            for (int i = 0; i < 16; i++) out[(by + i / 4) * w + bx + i % 4] = pal[(bits >> (2 * i)) & 3];
        }
}
/* (a block's lightest and darkest points as its two colours: enough for a picture drawn once) */
static void dxt1_encode(const uint32_t *in, int w, int h, uint8_t *d)
{
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4, d += 8) {
            uint32_t px[16], bits = 0;
            int lo = 0, hi = 0, lmin = 1 << 30, lmax = -1, ca[3], cb[3], pal[4][3];
            for (int i = 0; i < 16; i++) {
                const uint32_t c = px[i] = in[(by + i / 4) * w + bx + i % 4];
                const int l = (int)((c >> 16) & 255) * 3 + (int)((c >> 8) & 255) * 6 + (int)(c & 255);
                if (l < lmin) { lmin = l; lo = i; }
                if (l > lmax) { lmax = l; hi = i; }
            }
            uint16_t a = to565((int)((px[hi] >> 16) & 255), (int)((px[hi] >> 8) & 255), (int)(px[hi] & 255));
            uint16_t b = to565((int)((px[lo] >> 16) & 255), (int)((px[lo] >> 8) & 255), (int)(px[lo] & 255));
            if (a < b) { const uint16_t t = a; a = b; b = t; }
            if (a == b) { if (a) b = (uint16_t)(a - 1); else a = 1; }   /* (the four-colour kind kept) */
            c565(a, ca); c565(b, cb);
            for (int i = 0; i < 3; i++) { pal[0][i] = ca[i]; pal[1][i] = cb[i]; pal[2][i] = (2 * ca[i] + cb[i]) / 3; pal[3][i] = (ca[i] + 2 * cb[i]) / 3; }
            for (int i = 0; i < 16; i++) {
                int best = 0, bd = 1 << 30;
                for (int k = 0; k < 4; k++) {
                    const int dr = (int)((px[i] >> 16) & 255) - pal[k][0], dg = (int)((px[i] >> 8) & 255) - pal[k][1], db = (int)(px[i] & 255) - pal[k][2];
                    const int dd = dr * dr + dg * dg + db * db;
                    if (dd < bd) { bd = dd; best = k; }
                }
                bits |= (uint32_t)best << (2 * i);
            }
            d[0] = (uint8_t)a; d[1] = (uint8_t)(a >> 8); d[2] = (uint8_t)b; d[3] = (uint8_t)(b >> 8);
            d[4] = (uint8_t)bits; d[5] = (uint8_t)(bits >> 8); d[6] = (uint8_t)(bits >> 16); d[7] = (uint8_t)(bits >> 24);
        }
}

static uint32_t bilerp(const uint32_t *p, int w, int h, float x, float y)
{
    const int x0 = (int)floorf(x), y0 = (int)floorf(y);
    const float fx = x - (float)x0, fy = y - (float)y0;
    float acc[3] = { 0, 0, 0 };
    for (int k = 0; k < 4; k++) {
        int xx = x0 + (k & 1), yy = y0 + (k >> 1);
        const float wt = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
        if (xx < 0) xx = 0;
        if (yy < 0) yy = 0;
        if (xx >= w) xx = w - 1;
        if (yy >= h) yy = h - 1;
        const uint32_t c = p[yy * w + xx];
        for (int i = 0; i < 3; i++) acc[i] += wt * (float)((c >> (16 - 8 * i)) & 255);
    }
    return (uint32_t)acc[0] << 16 | (uint32_t)acc[1] << 8 | (uint32_t)acc[2];
}

/* where a bundle's asset is (tag, name) in its bytes: its offset, or 0 */
static uint32_t find_in(const uint8_t *d, size_t n, uint32_t tag, uint32_t name)
{
    if (n < 12) return 0;
    const uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > n) return 0;
    const uint32_t cnt = rd32(d + tab);
    for (uint32_t i = 0; i < cnt && (size_t)tab + 4 + 12 * ((size_t)i + 1) <= n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (rd32(e) == tag && rd32(e + 8) == name) return rd32(e + 4);
    }
    return 0;
}

/* `bytes` of a file's asset from 0x80 on (a texture's points), read alone; the caller's to free */
static uint8_t *piece(const char *file, uint32_t tag, uint32_t name, size_t bytes)
{
    PlatFile *f = plat_file_open(file);
    if (!f) return NULL;
    uint8_t head[8], *out = NULL, *table = NULL;
    const long size = plat_file_size(f);
    if (plat_file_read(f, head, 8) == 8) {
        const uint32_t tab = rd32(head + 4);
        uint8_t c4[4];
        if ((long)tab + 4 <= size && !plat_file_seek(f, (long)tab) && plat_file_read(f, c4, 4) == 4) {
            const uint32_t cnt = rd32(c4);
            if (cnt < 100000u && (long)tab + 4 + 12 * (long)cnt <= size && (table = malloc(12 * (size_t)cnt + 1)) != NULL
                && plat_file_read(f, table, 12 * (size_t)cnt) == 12 * (size_t)cnt)
                for (uint32_t i = 0; i < cnt && !out; i++) {
                    const uint8_t *e = table + 12 * i;
                    const uint32_t off = rd32(e + 4);
                    if (rd32(e) != tag || rd32(e + 8) != name || (long)off + 0x80 + (long)bytes > size) continue;
                    out = malloc(bytes);
                    if (out && (plat_file_seek(f, (long)off + 0x80) || plat_file_read(f, out, bytes) != bytes)) { free(out); out = NULL; }
                    break;
                }
        }
    }
    free(table);
    plat_file_close(f);
    return out;
}

/* extra hero k's picture, PIC_W x 256 */
static int picture(int k, uint32_t *pic)
{
    const int x0 = src_of[k].x0, y0 = src_of[k].y0, x1 = src_of[k].x1, y1 = src_of[k].y1;
    if (src_of[k].tag == 350) {             /* a still: the part of it, filling the place, centred across */
        uint8_t *raw = piece(src_of[k].file, 350, src_of[k].key, 640 * 448 * 4);
        if (!raw) return 0;
        uint32_t *src = (uint32_t *)(void *)raw;
        for (int i = 0; i < 640 * 448; i++) src[i] = rd32(raw + 4 * i) & 0xFFFFFFu;
        const float sw = (float)(x1 - x0), sh = (float)(y1 - y0), r = PIC_W / sw > 256.0f / sh ? PIC_W / sw : 256.0f / sh, ox = (sw * r - PIC_W) * 0.5f;
        for (int y = 0; y < 256; y++)
            for (int x = 0; x < PIC_W; x++) pic[y * PIC_W + x] = bilerp(src, 640, 448, (float)x0 + ((float)x + ox) / r, (float)y0 + (float)y / r);
        free(raw);
        return 1;
    }
    uint8_t *dxt = piece(src_of[k].file, 300, src_of[k].key, 0x8000);      /* his model's texture, 256 x 256 */
    uint32_t *tex = dxt ? malloc(256 * 256 * 4) : NULL;
    if (!tex) { free(dxt); return 0; }
    dxt1_decode(dxt, 256, 256, tex);
    free(dxt);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < PIC_W; x++) {
            const float cx = 135.0f, cy = 141.0f, R = 82.0f, dx = (float)x - cx, dy = (float)y - cy, d = sqrtf(dx * dx + dy * dy);
            float a = (R - d) / 14.0f;
            if (a <= 0) { pic[y * PIC_W + x] = 0x0C0A09u; continue; }
            if (a > 1) a = 1;
            const uint32_t c = bilerp(tex, 256, 256, fabsf(dx) / R * (float)x1, (float)y0 + (dy / R * 0.5f + 0.5f) * (float)(y1 - y0));
            pic[y * PIC_W + x] = (uint32_t)((float)((c >> 16) & 255) * a + 12 * (1 - a)) << 16 | (uint32_t)((float)((c >> 8) & 255) * a + 10 * (1 - a)) << 8
                                 | (uint32_t)((float)(c & 255) * a + 9 * (1 - a));
        }
    free(tex);
    return 1;
}

int guest_shop_picture(uint8_t *bff, size_t n, uint32_t key)
{
    const int k = heroes_playing();
    if (k < 0 || k >= EXTRA_HEROES || !bff) return 0;
    const uint32_t off = find_in(bff, n, 350, key);
    if (!off || (size_t)off + 0x80 + 0x10000 > n || rd32(bff + off + 4) != 512 || rd32(bff + off + 8) != 256) return 0;
    uint32_t *img = malloc(512 * 256 * 4), *pic = malloc(PIC_W * 256 * 4);
    int ok = 0;
    if (img && pic && picture(k, pic)) {
        dxt1_decode(bff + off + 0x80, 512, 256, img);
        for (int y = 0; y < 256; y++)
            for (int x = 0; x < PIC_W; x++) {
                float a = x < PIC_W - PIC_FADE ? 1.0f : (float)(PIC_W - x) / PIC_FADE;
                a = a * a * (3 - 2 * a);
                const float dk = 0.25f + 0.75f * (1 - a);       /* (Isildur behind the fade: darkened) */
                const uint32_t b = img[y * 512 + x], c = pic[y * PIC_W + x];
                uint32_t o = 0;
                for (int i = 0; i < 3; i++) {
                    const float v = (float)((c >> (16 - 8 * i)) & 255) * a + (float)((b >> (16 - 8 * i)) & 255) * dk * (1 - a);
                    o |= (uint32_t)(v > 255 ? 255 : v) << (16 - 8 * i);
                }
                img[y * 512 + x] = o;
            }
        /* the name: cream letters with a dark edge, where Isildur's was */
        const int nw = name_of[k].w, nh = name_of[k].h, X0 = 32, Y0 = 0;
        for (int y = 0; y < nh && Y0 + y < 256; y++)
            for (int x = 0; x < nw && X0 + x < 512; x++) {
                uint32_t *p = &img[(Y0 + y) * 512 + X0 + x], o = 0;
                const float e = (float)name_of[k].edge[y * nw + x] / 255.0f, fl = (float)name_of[k].fill[y * nw + x] / 255.0f;
                static const int dark[3] = { 20, 12, 6 }, cream[3] = { 238, 228, 200 };
                for (int i = 0; i < 3; i++) {
                    float v = (float)((*p >> (16 - 8 * i)) & 255);
                    v = v * (1 - e) + (float)dark[i] * e;
                    v = v * (1 - fl) + (float)cream[i] * fl;
                    o |= (uint32_t)v << (16 - 8 * i);
                }
                *p = o;
            }
        dxt1_encode(img, 512, 256, bff + off + 0x80);
        ok = 1;
    }
    free(img);
    free(pic);
    if (!ok) plat_log(PLAT_LOG_WARN, "guest: no picture of %s for the shop", heroes_title(k));
    return ok;
}
