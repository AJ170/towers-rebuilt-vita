/* The game's HUD: see hud_gl.h. */
#include "hud_gl.h"
#include "lang.h"
#include <stdio.h>
#include "game_tables.h"
#include "screen2d_gl.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "xbox_texture.h"
#include "ps2_texture.h"
#include "platform.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    float u0, v0, u1, v1;           /* 0..1 */
    float advance;
    float width;                    /* the picture's width on the screen: the advance for the game's own letters */
    float advance0;                 /* the font's own advance (a language may change a letter's: hud_gl_language) */
    uint16_t x0, y0, x1;            /* the cell in the font's picture (texels) */
} HudGlyph;

typedef struct {
    unsigned tex;
    int height, first, count;
    HudGlyph *glyph;
    uint8_t *mask;                  /* the font's picture, a byte a texel (for a language's letters with marks) */
    int mw, mh;
    unsigned xtex;                  /* a language's own letters (hud_gl_language): codes from 0xE000 */
    int xcount;
    HudGlyph *xglyph;
    unsigned ntex;                  /* the languages' names as pictures (hud_gl_names): codes from NAME_CODE */
    int ncount;
    HudGlyph *nglyph;
} HudFont;
#define NAME_CODE 0xF700

static unsigned hud_tex[HUD_TEXTURES];
static int hud_tw[HUD_TEXTURES], hud_th[HUD_TEXTURES];
static HudFont hud_font[HUD_FONTS];
/* the front end's texture tables by asset name (HudTable: 1 front end, 2 startup's own, 3 shop,
   4 options, 5 load / save) */
#define HUD_TABLE_MAX 0x76
typedef struct { unsigned tex[HUD_TABLE_MAX]; int tw[HUD_TABLE_MAX], th[HUD_TABLE_MAX]; int size; } HudTex;
static HudTex tables[HUD_TABLES] = {
    { {0}, {0}, {0}, 0 }, { {0}, {0}, {0}, HUD_FE_TEXTURES }, { {0}, {0}, {0}, HUD_UI_TEXTURES },
    { {0}, {0}, {0}, HUD_SHOP_TEXTURES }, { {0}, {0}, {0}, HUD_OPT_TEXTURES }, { {0}, {0}, {0}, HUD_LS_TEXTURES },
    { {0}, {0}, {0}, HUD_RS_TEXTURES }, { {0}, {0}, {0}, HUD_ST_TEXTURES } };

/* The records' and texts' colours have red in the lowest byte (the health bar 0xff00c747: 47 c7 00, the four ratings gold-green,
   silver, bronze and red, the chosen line 0xff4ddaf4 yellow; pictures of the original): A, R, G, B for the drawing. */
static uint32_t shown_colour(uint32_t c) { return (c & 0xff00ff00u) | (c >> 16 & 0xffu) | (c & 0xffu) << 16; }

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static unsigned upload(const XbTexture *t)
{
    unsigned id = gfx_gl_texture_xbox(t, NULL);
    if (id) {
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    return id;
}

/* ---- a language's own letters -------------------------------------------------------------------
 * A language pack (tools/lang_files.py: lang/<code>.glyphs, made by The128ReBits' language tools for Gumpolas' TooTawersRecomp)
 * writes the letters the game's fonts do not have as codes from 0xE000 and brings their pictures, for each of the game's font
 * sizes: "TTG1", u32 sizes; for each u32 line height, u32 count, then for each glyph u16 code, u8 kind, u8 0 and
 *   kind 0, a drawn letter: u16 advance, u16 width, width x line height bytes (a byte a texel, rows from the top)
 *   kind 1, one of the font's letters with marks: u16 the letter, u8 marks; for each u8 place, s8 dx, s8 dy, u8 w, u8 h, w x h
 *           bytes. Places, from the letter's ink (texels over 96): 0 above it, centred, each above the one before; 1 below it,
 *           centred; 2 below it, at its right edge; 3 at its top left; 4 to its right, at its top (the letter becomes wider);
 *           5 no picture: the rows above dy are emptied (an i without its dot)
 *   kind 2, a letter's advance changed: u16 advance (Japanese, Chinese, Korean and Thai: a space of no width between the
 *           characters, so the lines can break there)
 * The letters of a font go into one more texture of that font, in rows (font_language). */
static const uint8_t *lang_glyphs;
static size_t lang_glyphs_size;
static int lang_rtl;

#define CELL_W 256
#define CELL_H 64
/* one of the font's letters with its marks, into cell (CELL_W x CELL_H, emptied); returns its width */
static int marked_letter(const HudFont *F, const HudGlyph *b, const uint8_t *m, int marks, const uint8_t *end, uint8_t *cell)
{
    int lh = F->height < CELL_H ? F->height : CELL_H, cw = b->x1 - b->x0 + 1;
    if (cw < 1) cw = lh / 2;
    if (cw > CELL_W) cw = CELL_W;
    int top = lh, foot = -1, left = cw, right = -1;
    for (int y = 0; y < lh; y++)
        for (int x = 0; x < cw; x++) {
            int sx = b->x0 + x, sy = b->y0 + y;
            uint8_t v = F->mask && sx < F->mw && sy < F->mh ? F->mask[(size_t)sy * F->mw + sx] : 0;
            cell[y * CELL_W + x] = v;
            if (v <= 96) continue;
            if (y < top) top = y;
            if (y > foot) foot = y;
            if (x < left) left = x;
            if (x > right) right = x;
        }
    if (right < 0) { left = 0; right = cw - 1; top = lh / 3; foot = lh * 3 / 4; }     /* (no ink: about where a letter is) */
    int above = top, mid = (left + right + 1) / 2;
    for (int k = 0; k < marks && m + 5 <= end; k++) {
        int place = m[0], dx = (int8_t)m[1], dy = (int8_t)m[2], w = m[3], h = m[4], x0, y0;
        const uint8_t *pic = m + 5;
        m += 5 + w * h;
        if (m > end) break;
        if (place == 5) {
            for (int y = 0; y < dy && y < lh; y++) memset(cell + y * CELL_W, 0, (size_t)cw);
            continue;
        }
        if (place == 0) { x0 = mid - w / 2 + dx; y0 = above - h + dy; if (y0 < 0) y0 = 0; above = y0; }
        else if (place == 1) { x0 = mid - w / 2 + dx; y0 = foot + 1 + dy; }
        else if (place == 2) { x0 = right + 1 - w + dx; y0 = foot + 1 + dy; }
        else if (place == 3) { x0 = left + dx; y0 = top + dy; }
        else { x0 = right + 1 + dx; y0 = top + dy; }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int px = x0 + x, py = y0 + y;
                if (px < 0 || py < 0 || px >= CELL_W || py >= lh) continue;
                if (pic[y * w + x] > cell[py * CELL_W + px]) cell[py * CELL_W + px] = pic[y * w + x];
            }
        if (place == 4 && x0 + w > cw) cw = x0 + w < CELL_W ? x0 + w : CELL_W;
    }
    return cw;
}

static void font_language_free(HudFont *F)
{
    if (F->xtex) glDeleteTextures(1, &F->xtex);
    free(F->xglyph);
    F->xtex = 0; F->xcount = 0; F->xglyph = NULL;
    for (int k = 0; k < F->count; k++) F->glyph[k].advance = F->glyph[k].width = F->glyph[k].advance0;
}

static void font_names_free(HudFont *F)
{
    if (F->ntex) glDeleteTextures(1, &F->ntex);
    free(F->nglyph);
    F->ntex = 0; F->ncount = 0; F->nglyph = NULL;
}

/* the font's part of a file of glyphs: two passes over it, the first for the sizes. The language's letters (codes from 0xE000,
   up to NAME_CODE) or, names set, the languages' names (from NAME_CODE) */
static void font_glyphs(HudFont *F, const uint8_t *b, size_t size, int names)
{
    const int first = names ? NAME_CODE : 0xE000, room = names ? 0x200 : NAME_CODE - 0xE000;
    unsigned *xtex = names ? &F->ntex : &F->xtex;
    int *xcount = names ? &F->ncount : &F->xcount;
    HudGlyph **xglyph = names ? &F->nglyph : &F->xglyph;
    if (names) font_names_free(F); else font_language_free(F);
    const uint8_t *end = b + size;
    if (!b || size < 8 || memcmp(b, "TTG1", 4)) return;
    uint32_t sizes = rd32(b + 4), lh = 0, cnt = 0;
    const uint8_t *at = b + 8, *mine = NULL;
    for (uint32_t s = 0; s < sizes && !mine && at + 8 <= end; s++) {
        lh = rd32(at); cnt = rd32(at + 4); at += 8;
        if ((int)lh == F->height) { mine = at; break; }
        for (uint32_t k = 0; k < cnt && at + 4 <= end; k++) {       /* (over another size's) */
            int kind = at[2];
            at += 4;
            if (kind == 0) at += 4 + (size_t)rd16(at + 2) * lh;
            else if (kind == 1) { int n = at[2]; at += 3; for (int i = 0; i < n && at + 5 <= end; i++) at += 5 + at[3] * at[4]; }
            else at += 2;
        }
    }
    if (!mine || lh < 1 || lh > CELL_H) return;
    uint8_t *cell = (uint8_t *)malloc(CELL_W * CELL_H), *pix = NULL;
    int W = 512, H = 0, top = -1;
    for (int pass = 0; pass < 2 && cell; pass++) {
        int x = 0, y = 0;
        at = mine;
        for (uint32_t k = 0; k < cnt && at + 4 <= end; k++) {
            int code = rd16(at), kind = at[2], cw = 0, adv = 0;
            at += 4;
            memset(cell, 0, CELL_W * CELL_H);
            if (kind == 0) {
                if (at + 4 > end) break;
                adv = rd16(at);
                int w = rd16(at + 2);
                const uint8_t *pic = at + 4;
                at += 4 + (size_t)w * lh;
                if (at > end) break;
                cw = w < CELL_W ? w : CELL_W;
                if (pass) for (uint32_t r = 0; r < lh; r++) memcpy(cell + r * CELL_W, pic + (size_t)r * w, (size_t)cw);
            } else if (kind == 1) {
                if (at + 3 > end) break;
                int base = rd16(at), marks = at[2];
                const uint8_t *m = at + 3;
                at += 3;
                for (int i = 0; i < marks && at + 5 <= end; i++) at += 5 + at[3] * at[4];
                if (at > end) break;
                int bk = base - F->first;
                if (bk < 0 || bk >= F->count) continue;
                const HudGlyph *bg = &F->glyph[bk];
                if (bg->advance0 <= 0 && base >= 0xe0 && base <= 0xff && bk >= 0x20) bg = &F->glyph[bk - 0x20];   /* (the titles' font: the capital) */
                adv = cw = marked_letter(F, bg, m, marks, end, cell);
            } else {
                if (at + 2 > end) break;
                adv = rd16(at);
                at += 2;
                if (pass && !names && code >= F->first && code - F->first < F->count)
                    F->glyph[code - F->first].advance = F->glyph[code - F->first].width = (float)adv;
                continue;
            }
            if (code < first || code - first >= room) continue;
            if (code - first > top) top = code - first;
            if (x + cw + 1 > W) { x = 0; y += (int)lh + 1; }
            if (pass && pix && y + (int)lh <= H) {
                for (uint32_t r = 0; r < lh; r++) memcpy(pix + (size_t)(y + (int)r) * W + x, cell + r * CELL_W, (size_t)cw);
                HudGlyph *g = &(*xglyph)[code - first];
                g->u0 = (float)x / (float)W; g->v0 = (float)y / (float)H;
                g->u1 = (float)(x + cw) / (float)W; g->v1 = (float)(y + (int)lh) / (float)H;
                g->advance = g->advance0 = (float)adv; g->width = (float)cw;
            }
            x += cw + 1;
        }
        if (pass || top < 0) break;
        /* the texture: wider while it would be over 1024 high */
        int need = y + (int)lh + 1;
        if (need > 1024 && W < 2048) { W *= 2; pass = -1; top = -1; continue; }
        for (H = 32; H < need; H *= 2) ;
        if (H > 2048) H = 2048;
        pix = (uint8_t *)calloc((size_t)W, (size_t)H);
        *xglyph = (HudGlyph *)calloc((size_t)top + 1, sizeof **xglyph);
        if (!pix || !*xglyph) break;
        *xcount = top + 1;
    }
    free(cell);
    if (pix && *xglyph) {
        uint8_t *la = (uint8_t *)malloc((size_t)W * H * 2);
        if (la) {
            for (size_t i = 0; i < (size_t)W * H; i++) { la[2 * i] = 255; la[2 * i + 1] = pix[i]; }
            glGenTextures(1, xtex);
            glBindTexture(GL_TEXTURE_2D, *xtex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, W, H, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, la);
            glBindTexture(GL_TEXTURE_2D, 0);
            free(la);
        }
    }
    free(pix);
    if (!*xtex) { free(*xglyph); *xglyph = NULL; *xcount = 0; }
}
static void font_language(HudFont *F) { font_glyphs(F, lang_glyphs, lang_glyphs_size, 0); }

/* The languages' names as pictures (lang/names.glyphs, tools/lang_names.py) for one font, made now: the bytes are the caller's to
   free at once. NULL: given back. hud_gl_name: has that one a picture? */
void hud_gl_names(int font, const uint8_t *glyphs, size_t size)
{
    if (font < 0 || font >= HUD_FONTS || !hud_font[font].tex) return;
    if (glyphs) font_glyphs(&hud_font[font], glyphs, size, 1);
    else font_names_free(&hud_font[font]);
}
int hud_gl_name(int font, int k)
{
    return font >= 0 && font < HUD_FONTS && k >= 0 && k < hud_font[font].ncount && hud_font[font].nglyph[k].v1 > 0;
}

void hud_gl_language(const uint8_t *glyphs, size_t size, int rtl)
{
    lang_glyphs = glyphs;
    lang_glyphs_size = glyphs ? size : 0;
    lang_rtl = rtl;
    for (int i = 0; i < HUD_FONTS; i++) if (hud_font[i].tex) font_language(&hud_font[i]);
}

/* "XF" v1 (ClFontType::initialize 0x1B5A20): u16 magic, u16 1, u32 size, u16 range count, u16 line
   height, u32 range table, u32 texture; ranges {u32 count, u32 first character, u32 glyphs};
   glyphs 0x14 bytes {u32 u0, v0, u1, v1 (texels), u16 advance}. One range in every Xbox font. */
static int load_font(HudFont *F, const uint8_t *a, size_t n)
{
    if (n < 0x14 || a[0] != 'X' || a[1] != 'F') return -1;
    int ranges = rd16(a + 8), height = rd16(a + 10);
    uint32_t rt = rd32(a + 12), to = rd32(a + 16);
    if (ranges < 1 || (size_t)rt + 12 > n || (size_t)to + 0x80 > n) return -1;
    uint32_t cnt = rd32(a + rt), first = rd32(a + rt + 4), go = rd32(a + rt + 8);
    if (cnt == 0 || cnt > 4096 || (size_t)go + 0x14 * (size_t)cnt > n) return -1;
    XbTexture t;
    if (xbtex_parse(a + to, NULL, a + n, &t) != 0) return -1;
    F->glyph = (HudGlyph *)calloc(cnt, sizeof *F->glyph);
    if (!F->glyph) return -1;
    for (uint32_t k = 0; k < cnt; k++) {
        const uint8_t *g = a + go + 0x14 * k;
        F->glyph[k].u0 = (float)rd32(g) / (float)t.w;      F->glyph[k].v0 = (float)rd32(g + 4) / (float)t.h;
        F->glyph[k].u1 = (float)rd32(g + 8) / (float)t.w;  F->glyph[k].v1 = (float)rd32(g + 12) / (float)t.h;
        F->glyph[k].advance = F->glyph[k].width = F->glyph[k].advance0 = (float)rd16(g + 16);
        F->glyph[k].x0 = (uint16_t)rd32(g); F->glyph[k].y0 = (uint16_t)rd32(g + 4); F->glyph[k].x1 = (uint16_t)rd32(g + 8);
    }
    /* The font picture is an alpha mask (A8): kept as white + alpha, 2 bytes a pixel. As RGBA
       (4 bytes) the five fonts took 2.3 MB of graphics memory, and Vita3K went down during part 8's
       level loads every time they were loaded (never without them). */
    uint8_t *rgba = (uint8_t *)malloc((size_t)t.w * t.h * 4);
    if (rgba && xbtex_decode_rgba(&t, 0, rgba) == 0) {
        F->mask = (uint8_t *)malloc((size_t)t.w * t.h);
        F->mw = t.w; F->mh = t.h;
        for (size_t i = 0; i < (size_t)t.w * t.h; i++) {
            if (F->mask) F->mask[i] = rgba[4 * i + 3];
            rgba[2 * i] = 255; rgba[2 * i + 1] = rgba[4 * i + 3];
        }
        glGenTextures(1, &F->tex);
        glBindTexture(GL_TEXTURE_2D, F->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, t.w, t.h, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    free(rgba);
    F->height = height;
    F->first = (int)first;
    F->count = (int)cnt;
    if (F->tex) font_language(F);
    return F->tex ? 0 : -1;
}

int hud_gl_load(const uint8_t *d, size_t size)
{
    if (size < 8 || d[0] != 9) return 0;
    uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > size) return 0;
    uint32_t n = rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return 0;
    int added = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        uint32_t tag = rd32(e), off = rd32(e + 4), name = rd32(e + 8);
        if ((tag != 350 && tag != 800) || off >= size) continue;
        uint32_t end = tab;   /* the asset ends where the next one starts */
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        if (tag == 350) {
            if (name >= HUD_TEXTURES || hud_tex[name]) continue;
            XbTexture t;
            if (xbtex_parse(d + off, NULL, d + end, &t) != 0) continue;
            hud_tex[name] = upload(&t);
            hud_tw[name] = t.w;
            hud_th[name] = t.h;
            added += hud_tex[name] != 0;
        } else {
            if (name >= HUD_FONTS || hud_font[name].tex) continue;
            added += load_font(&hud_font[name], d + off, end - off) == 0;
        }
    }
    return added;
}

/* an asset of a bundle by its tag and name, read on its own (the bundles are big): the caller's to free */
static uint8_t *bundle_read(struct PlatFile *f, uint32_t tag, uint32_t want, size_t *bytes)
{
    uint8_t h[8], *table = NULL, *a = NULL;
    uint32_t n = 0;
    long size = plat_file_size(f);
    if (plat_file_seek(f, 0) || plat_file_read(f, h, 8) != 8 || h[0] != 9) return NULL;
    uint32_t tab = rd32(h + 4);
    if (plat_file_seek(f, (long)tab) || plat_file_read(f, h, 4) != 4 || (n = rd32(h)) > 20000) return NULL;
    table = malloc(n * 12u);
    if (!table || plat_file_read(f, table, n * 12u) != n * 12u) { free(table); return NULL; }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t off = rd32(table + 12 * i + 4), end = tab;
        if (rd32(table + 12 * i) != tag || rd32(table + 12 * i + 8) != want) continue;
        for (uint32_t j = 0; j < n; j++) { uint32_t o = rd32(table + 12 * j + 4); if (o > off && o < end) end = o; }
        if (end <= off || end - off > 0x100000 || (long)end > size) break;
        a = malloc(end - off);
        if (a && (plat_file_seek(f, (long)off) || plat_file_read(f, a, end - off) != end - off)) { free(a); a = NULL; }
        *bytes = end - off;
        break;
    }
    free(table);
    return a;
}

/* a texture (tag 350) of a PS2 bundle by its name: RGBA, the caller's to free */
static uint8_t *ps2_picture(struct PlatFile *f, uint32_t want, int *w, int *h)
{
    size_t n = 0;
    uint8_t *a = bundle_read(f, 350, want, &n), *rgba = NULL;
    Ps2Texture p;
    if (a && ps2tex_parse(a, a + n, &p) == 0 && (rgba = malloc((size_t)p.w * p.h * 4)) != NULL) {
        if (ps2tex_decode_rgba(&p, rgba) != 0) { free(rgba); rgba = NULL; }
        *w = p.w; *h = p.h;
    }
    free(a);
    return rgba;
}

int hud_gl_load_ps2_buttons(struct PlatFile *f)
{
    int got = 0;
    for (uint32_t k = 91; k <= 93; k++) {
        int w, h;
        uint8_t *p = hud_tex[k] ? NULL : ps2_picture(f, k, &w, &h);
        if (!p) continue;
        hud_tex[k] = gfx_gl_texture_rgba(w, h, p);
        hud_tw[k] = hud_th[k] = 64;         /* (the record takes 64 x 64 texels: the whole picture) */
        got += hud_tex[k] != 0;
        free(p);
    }
    return got;
}

/* cross, circle, square, triangle */
static uint8_t *round_button[4];
static int round_w[4], round_h[4];
int hud_gl_ps2_round_buttons(struct PlatFile *f)
{
    static const uint8_t name[4] = { 0x2e, 0x29, 0x2c, 0x2d };
    int got = 0;
    for (int k = 0; k < 4; k++) {
        if (!round_button[k]) round_button[k] = ps2_picture(f, name[k], &round_w[k], &round_h[k]);
        got += round_button[k] != NULL;
    }
    return got;
}

/* where the tables have the Xbox's A, B, X, Y (-1 nowhere) */
static void put_round_buttons(int id)
{
    static const struct { int id, at[4]; } T[] = {
        { HUD_T_UI, { 5, 6, -1, 8 } }, { HUD_T_FE, { 0x1a, 0x1c, 0x19, 0x1b } }, { HUD_T_SHOP, { 0x2e, 0x29, 0x2c, 0x2d } },
        { HUD_T_OPT, { -1, -1, 6, 7 } }, { HUD_T_LS, { -1, -1, 3, 4 } }, { HUD_T_RS, { 0x16, -1, 0x15, -1 } }, { HUD_T_ST, { -1, -1, 0xa, -1 } } };
    for (unsigned t = 0; t < sizeof T / sizeof *T; t++)
        for (int k = 0; T[t].id == id && k < 4; k++) {
            int n = T[t].at[k];
            if (n < 0 || !round_button[k] || !tables[id].tex[n]) continue;
            unsigned g = gfx_gl_texture_rgba(round_w[k], round_h[k], round_button[k]);
            if (!g) continue;
            gfx_gl_texture_free(tables[id].tex[n]);
            tables[id].tex[n] = g;
            tables[id].tw[n] = round_w[k];
            tables[id].th[n] = round_h[k];
        }
}

void hud_gl_free(void)
{
    for (int i = 0; i < HUD_TEXTURES; i++) if (hud_tex[i]) gfx_gl_texture_free(hud_tex[i]);
    for (int i = 0; i < HUD_FONTS; i++) {
        if (hud_font[i].tex) gfx_gl_texture_free(hud_font[i].tex);
        if (hud_font[i].xtex) glDeleteTextures(1, &hud_font[i].xtex);
        free(hud_font[i].xglyph);
        if (hud_font[i].ntex) glDeleteTextures(1, &hud_font[i].ntex);
        free(hud_font[i].nglyph);
        free(hud_font[i].mask);
        free(hud_font[i].glyph);
    }
    memset(hud_tex, 0, sizeof hud_tex);
    memset(hud_font, 0, sizeof hud_font);
}

void hud_gl_free_textures(void)
{
    for (int i = 0; i < HUD_TEXTURES; i++) if (hud_tex[i]) gfx_gl_texture_free(hud_tex[i]);
    memset(hud_tex, 0, sizeof hud_tex);
}

int hud_gl_load_table(int id, const uint8_t *d, size_t size)
{
    if (id < 1 || id >= HUD_TABLES || size < 8 || d[0] != 9) return 0;
    HudTex *T = &tables[id];
    uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > size) return 0;
    uint32_t n = rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return 0;
    int added = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        uint32_t tag = rd32(e), off = rd32(e + 4), name = rd32(e + 8);
        if (tag != 350 || off >= size || name >= (uint32_t)T->size || T->tex[name]) continue;
        uint32_t end = tab;   /* the asset ends where the next one starts */
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        XbTexture t;
        if (xbtex_parse(d + off, NULL, d + end, &t) != 0) continue;
        T->tex[name] = upload(&t);
        T->tw[name] = t.w;
        T->th[name] = t.h;
        added += T->tex[name] != 0;
    }
    if (added) put_round_buttons(id);
    return added;
}

void hud_gl_free_table(int id)
{
    if (id < 1 || id >= HUD_TABLES) return;
    HudTex *T = &tables[id];
    for (int i = 0; i < HUD_TABLE_MAX; i++) if (T->tex[i]) gfx_gl_texture_free(T->tex[i]);
    memset(T->tex, 0, sizeof T->tex);
}

unsigned hud_gl_table_texture(int id, int n)
{
    return id >= 1 && id < HUD_TABLES && n >= 0 && n < tables[id].size ? tables[id].tex[n] : 0;
}

int  hud_gl_load_fe(const uint8_t *d, size_t size) { return hud_gl_load_table(HUD_T_FE, d, size); }
void hud_gl_free_fe(void) { for (int i = 1; i < HUD_TABLES; i++) if (i != HUD_T_UI) hud_gl_free_table(i); }   /* (the dialog's frame stays: the pause menu) */
int  hud_gl_load_ui(const uint8_t *d, size_t size) { return hud_gl_load_table(HUD_T_UI, d, size); }
int  hud_gl_load_shop(const uint8_t *d, size_t size) { return hud_gl_load_table(HUD_T_SHOP, d, size); }
void hud_gl_free_shop(void) { hud_gl_free_table(HUD_T_SHOP); }
unsigned hud_gl_ui_texture(int n) { return hud_gl_table_texture(HUD_T_UI, n); }

int hud_gl_has_font(int slot) { return slot >= 0 && slot < HUD_FONTS && hud_font[slot].tex; }

void hud_gl_texture_size(int n, int *w, int *h)
{
    int ok = n >= 0 && n < HUD_TEXTURES && hud_tex[n];
    *w = ok ? hud_tw[n] : 0;
    *h = ok ? hud_th[n] : 0;
}

/* ---- text: ClFont (PS2 names; Xbox data block 0x3A7820) ---------------------------------------
 * The game sets a box (0x7E500: x +0x20, y +0x24, w +0x28, h +0x2C), the alignment (+0 across:
 * 0 centred, 2 right, otherwise left; +4 up and down: 0 centred, 4 bottom, otherwise top), word
 * wrap (+0x2C0) and the colour (+0x1C), then clearText / addText / draw (0x3EDB0 / 0x3F1C0 /
 * 0x3F4A0). addText splits the text into lines (buildLineBufferWordWrap PS2 0x1B5D80: words end
 * at a space or a new line, a carriage return is skipped, a line keeps the width of its words and
 * the spaces after them, at most 50 lines, a word wider than the box ends the text); draw
 * (PS2 0x1B62E0) places the block of lines in the box and each line across it, and draws the lines
 * whose bottom is inside the box (drawLine 0x1B5C20: each character the texture box of its glyph
 * at (x, y)-(x + advance, y + line height), x += advance). */

/* The titles' font (2) has no small letters of its own and, of those with a mark, only some: for the others the capital's or, without one,
   the plain letter with the mark over it (*mark). */
static const HudGlyph *glyph_mark(const HudFont *F, unsigned c, unsigned *mark)
{
    static const char plain[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";        /* 0xc0 ... */
    static const uint8_t over[16] = { 0x60, 0x27, 0x27, 0, 0xa8, 0, 0, 0, 0x60, 0x27, 0x27, 0xa8, 0x60, 0x27, 0x27, 0xa8 };
    static const uint8_t over_d[16] = { 0, 0, 0x60, 0x27, 0x27, 0, 0xa8, 0, 0, 0x60, 0x27, 0x27, 0xa8, 0, 0, 0 };
    int k = (int)c - F->first;
    const HudGlyph *g = k >= 0 && k < F->count ? &F->glyph[k] : NULL;
    if (mark) *mark = 0;
    if (c >= NAME_CODE) {                               /* a language's name */
        k = (int)c - NAME_CODE;
        return k < F->ncount && F->nglyph[k].v1 > 0 ? &F->nglyph[k] : NULL;
    }
    if (c >= 0xE000) {                                  /* a language's own letter */
        k = (int)c - 0xE000;
        return k < F->xcount && F->xglyph[k].v1 > 0 ? &F->xglyph[k] : NULL;
    }
    if (!g || g->advance > 0 || c < 0xc0 || c > 0xff) return g;
    if (c >= 0xe0 && F->glyph[k - 0x20].advance > 0) return &F->glyph[k - 0x20];
    if (mark) *mark = (c & 0x10) ? over_d[c & 15] : over[c & 15];
    return &F->glyph[(uint8_t)plain[c - 0xc0] - F->first];
}
static const HudGlyph *glyph(const HudFont *F, unsigned c) { return glyph_mark(F, c, NULL); }

static float advance(const HudFont *F, unsigned c)
{
    const HudGlyph *g = c >= 0x20 ? glyph(F, c) : NULL;
    return g ? g->advance : 0;
}

#define HUD_LINES 50
typedef struct { float w; const uint16_t *s, *e; } HudLine;

static int split_lines(const HudFont *F, const uint16_t *p, float W, int wrap, HudLine *L)
{
    int n = 0;
    HudLine *cur = &L[0];
    cur->w = 0; cur->s = cur->e = p;
    const uint16_t *word = p;
    float ww = 0;
    for (;; p++) {
        unsigned c = *p;
        if (c == 0) break;
        if (c == 0x0d) continue;
        if (c >= 0x20 && !glyph(F, c)) continue;
        if (c == ' ' || c == '\n') {
            float sw = advance(F, c);
            if (wrap && cur->w + ww + sw > W) {   /* the word starts the next line */
                cur->e = word;
                if (++n == HUD_LINES) return n;
                cur = &L[n];
                cur->w = ww + sw; cur->s = cur->e = word;
            } else cur->w += ww + sw;
            word = p + 1;
            ww = 0;
            if (c == '\n') {
                cur->e = p;
                if (++n == HUD_LINES) return n;
                cur = &L[n];
                cur->w = 0; cur->s = cur->e = p + 1;
            }
        } else {
            ww += advance(F, c);
            if (wrap && ww > W) { ww = 0; break; }   /* a word wider than the box: the text ends */
        }
    }
    if (cur->w != 0 || ww != 0) {
        if (wrap && cur->w + ww > W) {
            cur->e = word;
            if (++n == HUD_LINES) return n;
            cur = &L[n];
            cur->w = ww; cur->s = word; cur->e = p;
            n++;
        } else {
            cur->e = p;
            cur->w += ww;
            n++;
        }
    }
    return n;
}

/* A line of a language written from right to left (Arabic, Hebrew: the pack's letters, codes from 0xE000), as it is seen: the
   line turned round and the runs of Latin letters and digits in it turned back, a simple form of the Unicode rules. A space or
   a sign between two Latin runs belongs to them, any other to the line; brackets in the line's own direction are mirrored. */
#define RTL_LINE 512
static void as_seen(const uint16_t *s, int n, uint16_t *o)
{
    uint8_t latin[RTL_LINE];
    for (int i = 0; i < n; i++) {
        unsigned c = s[i];
        latin[i] = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xc0 && c <= 0xff && c != 0xd7 && c != 0xf7) ? 1 :
                   c >= 0xE000 ? 0 : 2;
    }
    for (int i = 0; i < n; i++) {
        if (latin[i] != 2) continue;
        int j = i, before = i > 0 && latin[i - 1] == 1;
        while (j < n && latin[j] == 2) j++;
        int both = before && j < n && latin[j] == 1;
        for (; i < j; i++) latin[i] = both ? 1 : 0;
        i--;
    }
    for (int i = 0; i < n; i++) {
        unsigned c = s[n - 1 - i];
        if (!latin[n - 1 - i])
            c = c == '(' ? ')' : c == ')' ? '(' : c == '[' ? ']' : c == ']' ? '[' : c == '<' ? '>' : c == '>' ? '<' : c == 0xab ? 0xbb : c == 0xbb ? 0xab : c;
        o[i] = (uint16_t)c;
    }
    for (int i = 0; i < n; ) {
        if (!latin[n - 1 - i]) { i++; continue; }
        int j = i;
        while (j < n && latin[n - 1 - j]) j++;
        for (int a = i, b = j - 1; a < b; a++, b--) { uint16_t t = o[a]; o[a] = o[b]; o[b] = t; }
        i = j;
    }
}

int hud_gl_font_height(int font) { return hud_gl_has_font(font) ? hud_font[font].height : 0; }

int hud_gl_text_lines(int font, const uint16_t *text, float w)
{
    if (!hud_gl_has_font(font) || !text || !*text) return 0;
    HudLine L[HUD_LINES];
    return split_lines(&hud_font[font], text, w, 1, L);
}

void hud_gl_text_box(int font, const uint16_t *text, float x, float y, float w, float h,
                     int halign, int valign, int wrap, uint32_t argb)
{
    if (!hud_gl_has_font(font) || !text || !*text) return;
    const HudFont *F = &hud_font[font];
    HudLine L[HUD_LINES];
    int n = split_lines(F, text, w, wrap, L);
    float lh = (float)F->height, total = lh * (float)n, top = 0;
    if (total < h) top = valign == 0 ? (float)(int)((h - total) / 2) : valign == 4 ? h - total : 0;
    float q[64 * 8];
    for (int i = 0; i < n; i++) {
        float ly = y + top + lh * (float)i;
        if (ly + lh - y > h) break;   /* only lines whose bottom is inside the box */
        float lx = x;
        if (L[i].w < w) lx += halign == 0 ? (float)(int)((w - L[i].w) / 2) : halign == 2 ? w - L[i].w : 0;
        int k = 0, len = (int)(L[i].e - L[i].s);
        unsigned tex = F->tex;
        uint16_t seen[RTL_LINE];
        const uint16_t *c = L[i].s, *e = L[i].e;
        if (lang_rtl && len > 0 && len <= RTL_LINE) { as_seen(c, len, seen); c = seen; e = seen + len; }
        for (; c < e; c++) {
            unsigned mark = 0;
            const HudGlyph *g = *c >= 0x20 ? glyph_mark(F, *c, &mark) : NULL, *m = mark ? glyph(F, mark) : NULL;
            if (!g) continue;
            unsigned t = *c >= NAME_CODE ? F->ntex : *c >= 0xE000 ? F->xtex : F->tex;      /* (the language's letters are in a texture of their own) */
            if (t != tex) {
                if (k) screen2d_quads(tex, q, k, shown_colour(argb));
                k = 0;
                tex = t;
            }
            if (m) {
                float *o = q + 8 * k, mx = lx + (g->advance - m->advance) * 0.5f;
                o[0] = mx; o[1] = ly; o[2] = mx + m->advance; o[3] = ly + lh;
                o[4] = m->u0; o[5] = m->v0; o[6] = m->u1; o[7] = m->v1;
                if (++k == 64) { screen2d_quads(tex, q, k, shown_colour(argb)); k = 0; }
            }
            float *o = q + 8 * k;
            o[0] = lx; o[1] = ly; o[2] = lx + g->width; o[3] = ly + lh;
            o[4] = g->u0; o[5] = g->v0; o[6] = g->u1; o[7] = g->v1;
            lx += g->advance;
            if (++k == 64) { screen2d_quads(tex, q, k, shown_colour(argb)); k = 0; }
        }
        if (k) screen2d_quads(tex, q, k, shown_colour(argb));
    }
}

static void to_u16(const char *s, uint16_t *o, int max)
{
    int i = 0;
    for (; s && s[i] && i < max - 1; i++) o[i] = (unsigned char)s[i];
    o[i] = 0;
}

float hud_gl_text_width_w(int font, const uint16_t *text)
{
    if (!hud_gl_has_font(font) || !text) return 0;
    float w = 0;
    for (; *text; text++) w += advance(&hud_font[font], *text);
    return w;
}

float hud_gl_text_width(int font, const char *text)
{
    if (!hud_gl_has_font(font) || !text) return 0;
    float w = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) w += advance(&hud_font[font], *p);
    return w;
}

void hud_gl_text(int font, const char *text, float x, float y, float w, float h, int halign, int valign,
                 uint32_t argb, int shadow)
{
    uint16_t t[256];
    to_u16(text, t, 256);
    if (shadow)   /* the HUD's text records: black at the colour's alpha, 1 unit right and down */
        hud_gl_text_box(font, t, x + 1, y + 1, w, h, halign, valign, 1, argb & 0xff000000u);
    hud_gl_text_box(font, t, x, y, w, h, halign, valign, 1, argb);
}

/* One of the port's own lines in the language chosen: `english` as a language pack has it among its "P:" words, {1} to {9}
   standing for the numbers given (a line no pack has stays English). */
void hud_gl_text_port(int font, const char *english, const int *num, int count, float x, float y, float w, float h, int halign,
                      int valign, uint32_t argb, int shadow)
{
    uint16_t e[128], t[256];
    const char *word = lang_word(english);
    to_u16(word, e, 128);
    const uint16_t *s = word == english ? lang_text(e) : e;
    int n = 0;
    for (; *s && n < 240; s++) {
        if (s[0] == '{' && s[1] >= '1' && s[1] <= '9' && s[2] == '}' && s[1] - '1' < count) {
            char d[16];
            snprintf(d, sizeof d, "%d", num[s[1] - '1']);
            for (const char *c = d; *c; c++) t[n++] = (uint16_t)(unsigned char)*c;
            s += 2;
        } else t[n++] = *s;
    }
    t[n] = 0;
    if (shadow) hud_gl_text_box(font, t, x + 1, y + 1, w, h, halign, valign, 1, argb & 0xff000000u);
    hud_gl_text_box(font, t, x, y, w, h, halign, valign, 1, argb);
}

/* ---- the records (0xC8940) --------------------------------------------------------------------- */

/* the fans' corners are all moved by this (0xE1370 / 0xE14E0: 0x17BF48): the ring lies round its portrait */
#define ARC_AT 24.0f
static void arc(const HudSprite *s, unsigned tex)
{
    float r = (float)s->w, step = 0.2f, sweep = s->sweep, a = s->start;
    if (s->h == 1) { step = -0.2f; sweep = -sweep; }
    int steps = (int)(fabsf(sweep) / 0.2f);
    if (steps < 1) steps = 1;
    if (steps > 120) steps = 120;
    float v[4 * 130];
    int n = 0;
    float cx = (float)s->x + ARC_AT, cy = (float)s->y + ARC_AT;
    /* the texture covers the square (x - r, y - r)-(x + r, y + r) (0xC88F0) */
#define ARC_PUT(px, py) do { v[4 * n] = (px); v[4 * n + 1] = (py); \
        v[4 * n + 2] = ((px) - (cx - r)) / (2 * r); v[4 * n + 3] = ((py) - (cy - r)) / (2 * r); n++; } while (0)
    ARC_PUT(cx, cy);
    for (int i = 0; i <= steps; i++) {
        float t = i == steps ? s->start + sweep : a;
        ARC_PUT(cx + cosf(t) * r, cy - sinf(t) * r);
        a += step;
    }
#undef ARC_PUT
    screen2d_fan(tex, v, n, shown_colour(s->argb));
}

static int centre_all;
void hud_gl_centre_all(int on) { centre_all = on; }
static float shift_all = -10000.0f;
void hud_gl_shift_all(float dx) { shift_all = dx; }

static int fill_sides;
static float fill_dark;
static int fill_bottom;
void hud_gl_fill_sides(int on, float dark, int bottom) { fill_sides = on; fill_dark = dark; fill_bottom = bottom; }

/* one side of a wide screen: the picture's first (way -1) or last (1) units again, mirrored, in slices that get darker */
static void side_strip(unsigned tex, const HudSprite *s, float side, int way, float du, float v1)
{
    enum { SLICES = 12 };
    float w = side / SLICES, edge = way < 0 ? (float)s->x : (float)(s->x + s->w), u0 = way < 0 ? 0.0f : du * (float)s->w;
    for (int i = 0; i < SLICES; i++) {
        float a = edge + (float)way * w * (float)i, b = a + (float)way * w;
        float ua = u0 - (float)way * du * w * (float)i, ub = ua - (float)way * du * w;
        float k = 1.0f - fill_dark * ((float)i + 0.5f) / SLICES;
        uint32_t c = s->argb & 0xff000000u;
        for (int sh = 0; sh < 24; sh += 8) c |= (uint32_t)((float)(s->argb >> sh & 255) * k) << sh;
        if (way < 0) screen2d_quad(tex, b, (float)s->y, a, (float)(s->y + s->h), ub, 0, ua, v1, c, 1);
        else screen2d_quad(tex, a, (float)s->y, b, (float)(s->y + s->h), ua, 0, ub, v1, c, 1);
    }
}

void hud_gl_draw(const HudSprite *s, int n)
{
    float extra = screen2d_width() - 640.0f;
    for (int i = 0; i < n; i++, s++) {
        if (!s->shown) continue;
        HudSprite up;
        if (fill_sides && s->y >= 426 && s->x >= 280 && s->x < 340 && s->h <= 40 && fill_bottom < 462) {   /* the "help" button */
            up = *s;
            up.y -= 462 - fill_bottom;
            int b = fill_bottom;
            fill_bottom = 480;
            hud_gl_draw(&up, 1);
            fill_bottom = b;
            continue;
        }
        /* the port on a wide screen: a piece in the left third of the 640-unit layout stays at
           the left edge, the right third moves to the right edge, the middle to the middle */
        float mid = s->type == HUD_ARC || s->type == HUD_ARC_TEX ? (float)s->x : (float)s->x + (float)s->w * 0.5f;
        screen2d_shift(shift_all > -9000.0f ? shift_all : centre_all ? extra * 0.5f : mid < 640.0f / 3 ? 0 : mid > 1280.0f / 3 ? extra : extra * 0.5f);
        unsigned tex = 0;
        float tw = 1, th = 1;
        if (s->fe >= 1 && s->fe < HUD_TABLES && s->tex >= 0 && s->tex < tables[s->fe].size &&
            tables[s->fe].tex[s->tex]) {
            const HudTex *T = &tables[s->fe];
            tex = T->tex[s->tex]; tw = (float)T->tw[s->tex]; th = (float)T->th[s->tex];
        } else if (!s->fe && s->tex >= 0 && s->tex < HUD_TEXTURES && hud_tex[s->tex]) {
            tex = hud_tex[s->tex]; tw = (float)hud_tw[s->tex]; th = (float)hud_th[s->tex];
        }
        switch (s->type) {
        case HUD_TEXT:
            /* 0xC8940 type 0: the box (x, y, w, h), across by +0x28, centred up and down, wrapped */
            if (s->wtext) {
                if (s->shadow)
                    hud_gl_text_box(s->font, s->wtext, (float)s->x + 1, (float)s->y + 1, (float)s->w, (float)s->h,
                                    s->align, 0, 1, s->argb & 0xff000000u);
                hud_gl_text_box(s->font, s->wtext, (float)s->x, (float)s->y, (float)s->w, (float)s->h, s->align, 0,
                                1, s->argb);
            } else
                hud_gl_text(s->font, s->text, (float)s->x, (float)s->y, (float)s->w, (float)s->h, s->align, 0,
                            s->argb, s->shadow);
            break;
        case HUD_BOX: case HUD_BOX3: case HUD_BOX8:
            if (!tex) break;   /* 0xC8940: no texture, nothing drawn */
            screen2d_quad(tex, (float)s->x, (float)s->y, (float)(s->x + s->w), (float)(s->y + s->h),
                          0, 0, (float)s->tu / tw, (float)s->tv / th, shown_colour(s->argb), 1);
            if (fill_sides && extra > 1.0f && s->h >= 400 && s->w > 0) {
                float du = (float)s->tu / tw / (float)s->w;
                float left = shift_all > -9000.0f ? shift_all : extra * 0.5f;
                if (s->x <= 0 && left > 0.5f) side_strip(tex, s, left, -1, du, (float)s->tv / th);
                if (s->x + s->w >= 640) side_strip(tex, s, extra - left, 1, du, (float)s->tv / th);
            }
            break;
        case HUD_CROP: {
            if (!tex || s->crop[0] == s->crop[2] || s->crop[1] == s->crop[3]) break;
            /* the box clipped to the crop rectangle, its texture coordinates cut to match */
            float x0 = (float)s->x, y0 = (float)s->y, x1 = (float)(s->x + s->w), y1 = (float)(s->y + s->h);
            float u1 = (float)s->tu / tw, v1 = (float)s->tv / th;
            float cx0 = fmaxf(x0, (float)s->crop[0]), cy0 = fmaxf(y0, (float)s->crop[1]);
            float cx1 = fminf(x1, (float)s->crop[2]), cy1 = fminf(y1, (float)s->crop[3]);
            if (cx1 <= cx0 || cy1 <= cy0) break;
            screen2d_quad(tex, cx0, cy0, cx1, cy1, (cx0 - x0) / (x1 - x0) * u1, (cy0 - y0) / (y1 - y0) * v1,
                          (cx1 - x0) / (x1 - x0) * u1, (cy1 - y0) / (y1 - y0) * v1, shown_colour(s->argb), 1);
            break;
        }
        case HUD_RECT:
            screen2d_quad(0, (float)s->x, (float)s->y, (float)(s->x + s->w), (float)(s->y + s->h), 0, 0, 1, 1,
                          s->argb, (s->argb >> 24) < 255);     /* (0xE11B0 takes A, R, G, B) */
            break;
        case HUD_ARC:
            if (s->sweep > 0) arc(s, 0);
            break;
        case HUD_ARC_TEX:
            if (s->sweep > 0 && tex) arc(s, tex);
            break;
        default:
            break;
        }
    }
    screen2d_shift(0);
}

/* ---- the player's own HUD (element 1) ---------------------------------------------------------- */

void hud_player_init(HudSprite s[HUD_PLAYER_RECORDS])
{
    /* template 0x1B2110 (game_tables.c, from the user's Default.xbe): x, y, w, h, texture extent,
       colour, shown. The textures (0xCCC10): the blade backdrop 1, the health under-layer, health and
       the third bar 7, the sword 0, the emblem 6 and its glow 13; the combo pieces, the sword's glow
       (set by the game) and the number (text, font 0) none */
    static const signed char TEX[HUD_PLAYER_RECORDS] = { 1, -1, -1, -1, -1, -1, -1, 7, 7, 7, -1, -1, -1, -1,
                                                         -1, -1, 0, -1, -1, -1, -1, -1, -1, -1, 6, 13, -1 };
    const FeTpl *T = gt_template(GT_HUD_PLAYER);
    memset(s, 0, sizeof(HudSprite) * HUD_PLAYER_RECORDS);
    for (int i = 0; i < HUD_PLAYER_RECORDS; i++) {
        s[i].type = i == 26 ? HUD_TEXT : HUD_BOX;
        s[i].x = T[i].x; s[i].y = T[i].y; s[i].w = T[i].w; s[i].h = T[i].h;
        s[i].tu = T[i].tu; s[i].tv = T[i].tv;
        s[i].argb = T[i].argb;
        s[i].shown = T[i].shown;
        s[i].tex = TEX[i];
    }
    s[26].shadow = 1;
}

void hud_player_health(HudSprite s[HUD_PLAYER_RECORDS], int health, int max)
{
    if (max < 1) return;
    if (health < 0) health = 0;
    if (health > max) health = max;
    int target = 181 * health / max, w = s[8].w;
    if (w < target) w = w + 5 > target ? target : w + 5;
    else if (w > target) w = w - 5 < target ? target : w - 5;
    if (w == 0 && health > 0) w = 1;   /* 0xCBA90: never empty while there is health left */
    s[8].w = w;
}

/* ---- subtitles: ClSubtitleAsset ------------------------------------------------------------ */

static uint32_t sub_rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int hud_subs_open(HudSubs *S, const uint8_t *asset, size_t size)
{
    memset(S, 0, sizeof *S);
    if (size < 16 || memcmp(asset, "OBST", 4) != 0) return -1;
    uint32_t n = sub_rd32(asset + 8);
    if (n == 0 || n > 100000 || 16 + (size_t)n * 16 > size) return -1;
    S->data = asset;
    S->size = size;
    S->count = (int)n;
    return 0;
}

int hud_subs_find(const uint8_t *bundle, size_t size, uint32_t name, HudSubs *S)
{
    if (size < 8 || bundle[0] != 9) return -1;
    uint32_t tab = sub_rd32(bundle + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = sub_rd32(bundle + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = bundle + tab + 4 + 12 * i;
        if (sub_rd32(e) != 905 || sub_rd32(e + 8) != name) continue;
        uint32_t off = sub_rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = sub_rd32(bundle + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        if (off < end) return hud_subs_open(S, bundle + off, end - off);
    }
    return -1;
}

uint8_t *hud_subs_read(struct PlatFile *f, uint32_t name, HudSubs *S)
{
    size_t n = 0;
    uint8_t *a = bundle_read(f, 905, name, &n);
    if (a && hud_subs_open(S, a, n) != 0) { free(a); a = NULL; }
    return a;
}

static float sub_f(const uint8_t *p) { uint32_t u = sub_rd32(p); float f; memcpy(&f, &u, 4); return f; }

void hud_subs_line(const HudSubs *S, int i, uint32_t *key, float *start, float *end, const uint16_t **text)
{
    const uint8_t *L = S->data + 16 + 16 * (size_t)i;
    if (key) *key = sub_rd32(L);
    if (start) *start = sub_f(L + 8);
    if (end) *end = sub_f(L + 12);
    if (text) {
        uint32_t o = sub_rd32(L + 4);
        *text = o + 2 <= S->size && !(o & 1) ? lang_text((const uint16_t *)(const void *)(S->data + o)) : NULL;
    }
}

uint32_t hud_subs_key(const char *stream)
{
    uint32_t h = 0;   /* displayVOSubtitle (PS2 0x29CBC0, Xbox 0xDBB50) */
    for (const unsigned char *p = (const unsigned char *)stream; *p; p++) {
        int c = (signed char)*p;
        h = h + (uint32_t)c + (h << (c & 7));
    }
    return h;
}

/* displaySubtitles (PS2 0x29CD40): the line being shown counts down its own length; when it is
   over, the next line starts once the cut-scene's time t is inside it. */
const uint16_t *hud_subs_tick(HudSubs *S, float t, float dt)
{
    const uint16_t *txt = NULL;
    float s0, s1;
    if (S->left > 0) {
        S->left -= dt;
        if (S->left > 0) { hud_subs_line(S, S->index, NULL, NULL, NULL, &txt); return txt; }
        S->index++;
    }
    if (S->index < S->count) {
        hud_subs_line(S, S->index, NULL, &s0, &s1, NULL);
        if (s0 <= t) {
            if (t <= s0 || s1 <= t) {
                S->index++;
                if (S->index != S->count) {
                    hud_subs_line(S, S->index, NULL, &s0, &s1, &txt);
                    if (s0 < t && t < s1) { S->left = s1 - s0; return txt; }
                    txt = NULL;
                }
            } else {
                S->left = s1 - s0;
                hud_subs_line(S, S->index, NULL, NULL, NULL, &txt);
                return txt;
            }
        }
    }
    return NULL;
}

void hud_subs_draw(const uint16_t *text, int type)
{
    if (!text || !*text) return;
    /* drawSubtitleText (Xbox 0xDB830): font 4, centred across, at the bottom of the box
       (margin, 55)-(640 - margin, 425), margin 32 (types 0, 1) or 96; black 2 units right and
       down first, then white. On a wide screen the box keeps its margins from the edges. */
    float m = type == 0 || type == 1 ? 32.0f : 96.0f, W = screen2d_width() - 2 * m;
    int font = hud_gl_has_font(4) ? 4 : 1;      /* (the same letters: no level or menu is loaded while a film plays) */
    hud_gl_text_box(font, text, m + 2, 57, W, 370, 0, 4, 1, 0xff000000u);
    hud_gl_text_box(font, text, m, 55, W, 370, 0, 4, 1, 0xffffffffu);
}

/* ---- the game's strings (tag 900 "OBSS", startup's database 0) ------------------------------ */

typedef struct { const uint8_t *asset; size_t size; } HudStrings;
static HudStrings strs[3];   /* 0 the strings in use, 1 the Xbox's (load / save), 2 the credits' */

static int strings_find(HudStrings *S, const uint8_t *d, size_t size, uint32_t want)
{
    if (size < 8 || d[0] != 9) return -1;
    uint32_t tab = sub_rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = sub_rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (sub_rd32(e) != 900 || sub_rd32(e + 8) != want) continue;
        uint32_t off = sub_rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = sub_rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        if (end - off < 16 || memcmp(d + off, "OBSS", 4) != 0) return -1;
        S->asset = d + off;
        S->size = end - off;
        return 0;
    }
    return -1;
}

/* a text of the game's by another name (an extra hero's moves: guest_gl.c); the language's of the new name where it has one,
   otherwise the game's own text in the language */
const uint16_t *(*hud_string_rename)(uint32_t id, const uint16_t *english);
static const uint16_t *string_text(uint32_t id, const uint16_t *english)
{
    const uint16_t *r = hud_string_rename ? hud_string_rename(id, english) : NULL;
    if (!r) return lang_text(english);
    const uint16_t *t = lang_text(r);
    if (t != r || !lang_chosen()) return t;
    t = lang_text(english);
    return t != english ? t : r;
}
static const uint16_t *string_in(const HudStrings *S, uint32_t id)
{
    if (!S->asset) return NULL;
    uint32_t n = sub_rd32(S->asset + 12);
    for (uint32_t i = 0; i < n && 16 + 8 * (size_t)i + 8 <= S->size; i++) {
        const uint8_t *e = S->asset + 16 + 8 * i;
        if (sub_rd32(e) != id) continue;
        uint32_t o = sub_rd32(e + 4);
        return o + 2 <= S->size && !(o & 1) ? string_text(id, (const uint16_t *)(const void *)(S->asset + o)) : NULL;
    }
    return NULL;
}

int hud_strings_find(const uint8_t *d, size_t size) { return strings_find(&strs[0], d, size, 0); }
/* (without the PS2 disc's UI/STARTUP.BFF: the Xbox's, the same numbers - its words name the Xbox pad's buttons) */
const uint16_t *hud_string(uint32_t id) { return strs[0].asset || !strs[1].asset ? string_in(&strs[0], id) : string_in(&strs[1], id); }
int hud_strings_find_xbox(const uint8_t *d, size_t size) { return strings_find(&strs[1], d, size, 0); }
int hud_strings_find_credits(const uint8_t *d, size_t size) { return strings_find(&strs[2], d, size, 1); }
const uint16_t *hud_string_credits(uint32_t id) { return string_in(&strs[2], id); }
/* (the Xbox's own words name its A button: with the PS2 pad's buttons that is X, as the translations have it) */
const uint16_t *hud_string_xbox(uint32_t id)
{
    static uint16_t b[4][256];
    static int at;
    const uint16_t *t = strs[1].asset ? string_in(&strs[1], id) : hud_string(id);
    int n = 0, a = -1;
    while (t && t[n] && n < 255) { if (n && t[n] == 'A' && t[n - 1] == ' ' && (t[n + 1] == ' ' || t[n + 1] == '-')) a = n; n++; }
    if (a < 0 || !round_button[0] || t[n]) return t;
    uint16_t *o = b[at++ & 3];
    memcpy(o, t, (size_t)(n + 1) * 2);
    o[a] = 'X';
    return o;
}

/* ---- the loading screens (Xbox 0xCFE40 open, 0xD0100 draw; table 0x1BB1D8) ------------------- */

/* the layouts: the Xbox's (0x1BB1D8: its pictures show the Xbox controller) and the PS2 game's
   (SLUS_205.78 0x35F500, the same layout: its pictures show the DualShock - the Vita's buttons - and
   its strings name them, "Hold the L1 button"), read from the user's discs (game_tables.c) */
typedef GtLoadText LoadText;
typedef GtLoadPic LoadPic;
typedef GtLoadScreen LoadLayout;

int load_screen_for_mission(int mission)
{
    return gt_load_screen_for_mission(mission);   /* 0x1BB250 */
}

const char *load_screen_file(int screen, int ps2)
{
    if (screen < 0 || screen > 4) return NULL;
    return gt_load_screen(screen, ps2)->file;
}

static const LoadLayout *layout(const LoadScreen *L)
{
    return gt_load_screen(L->screen, L->ps2);
}

int load_screen_open(LoadScreen *L, int screen, const uint8_t *d, size_t size)
{
    memset(L, 0, sizeof *L);
    L->screen = -1;
    if (screen < 0 || screen > 4 || size < 8 || d[0] != 9) return -1;
    uint32_t tab = sub_rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = sub_rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n && L->ntex < LOAD_SCREEN_TEX; i++) {   /* every tag-350 texture, in order */
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (sub_rd32(e) != 350) continue;
        uint32_t off = sub_rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = sub_rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        if (off >= size) continue;
        Ps2Texture p;
        if (ps2tex_parse(d + off, d + end, &p) == 0) {   /* a PS2 bundle: the PS2 pictures and table */
            uint8_t *rgba = (uint8_t *)malloc((size_t)p.w * p.h * 4);
            if (rgba && ps2tex_decode_rgba(&p, rgba) == 0) {
                L->tex[L->ntex] = gfx_gl_texture_rgba(p.w, p.h, rgba);
                if (L->tex[L->ntex]) {   /* clamped: repeating, the picture's top showed at its bottom */
                    glBindTexture(GL_TEXTURE_2D, L->tex[L->ntex]);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glBindTexture(GL_TEXTURE_2D, 0);
                }
                L->tw[L->ntex] = p.w;
                L->th[L->ntex] = p.h;
                L->ntex++;
                L->ps2 = 1;
            }
            free(rgba);
            continue;
        }
        XbTexture t;
        if (xbtex_parse(d + off, NULL, d + end, &t) != 0) continue;
        L->tex[L->ntex] = upload(&t);
        L->tw[L->ntex] = t.w;
        L->th[L->ntex] = t.h;
        L->ntex++;
    }
    L->screen = screen;
    return L->ntex ? 0 : -1;
}

void load_screen_draw(LoadScreen *L)
{
    if (L->screen < 0 || !L->ntex) return;
    L->fade += 0.025f;   /* 0x17B6B8 a frame */
    if (L->fade > 1.0f) L->fade = 1.0f;
    uint32_t a = (uint32_t)(L->fade * 255.0f);
    /* the 640 x 480 picture in the middle of a wider screen */
    screen2d_shift((screen2d_width() - 640.0f) * 0.5f);
    const LoadLayout *Y = layout(L);
    float bx = (float)Y->bg_x, by = (float)Y->bg_y;
    screen2d_quad(L->tex[0], bx, by, bx + (float)L->tw[0], by + (float)L->th[0], 0, 0, 1, 1,
                  a << 24 | 0xffffffu, 1);
    for (int i = 0; i < Y->npic; i++) {   /* 0xD0040: each at its own size */
        const LoadPic *p = &Y->pic[i];
        if (p->tex >= L->ntex) continue;
        screen2d_quad(L->tex[p->tex], (float)p->x, (float)p->y, (float)(p->x + L->tw[p->tex]),
                      (float)(p->y + L->th[p->tex]), 0, 0, 1, 1, a << 24 | 0xffffffu, 1);
    }
    int lh = hud_gl_has_font(1) ? hud_font[1].height : 0;
    for (int i = 0; i < Y->ntext; i++) {
        const LoadText *t = &Y->text[i];
        /* the first text white, the labels light blue (0x35D8F6) and half a line up */
        int dy = i == 0 ? 0 : -1 - (lh >> 1);
        uint32_t rgb = i == 0 ? 0xffffffu : 0x35d8f6u;
        uint16_t buf[512];
        int k = 0;
        for (int s = 0; s < 2; s++) {
            const uint16_t *src = t->str[s] ? hud_string((uint32_t)t->str[s]) : NULL;
            if (!src || !*src) continue;
            if (k && k < 510) buf[k++] = '\n';
            while (*src && k < 510) buf[k++] = *src++;
        }
        buf[k] = 0;
        hud_gl_text_box(1, buf, (float)(t->x + 11), (float)(t->y + dy + 1), (float)t->w, (float)t->h,
                        t->halign, t->valign, 1, a << 24);
        hud_gl_text_box(1, buf, (float)(t->x + 10), (float)(t->y + dy), (float)t->w, (float)t->h,
                        t->halign, t->valign, 1, a << 24 | rgb);
    }
    screen2d_shift(0);
}

void load_screen_free(LoadScreen *L)
{
    for (int i = 0; i < L->ntex; i++) if (L->tex[i]) gfx_gl_texture_free(L->tex[i]);
    memset(L, 0, sizeof *L);
    L->screen = -1;
}
