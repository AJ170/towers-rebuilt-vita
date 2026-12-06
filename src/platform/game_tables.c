/* The game's data tables, read from the user's own disc at start-up (game_tables.h). */
#include "game_tables.h"
#include "platform.h"

#include <string.h>

/* ---- where they are ---------------------------------------------------------------------- */

static const struct { uint32_t va; int count; } TPL_AT[GT_TEMPLATES] = {
    { 0x1AC978, 8 }, { 0x1AD058, 4 }, { 0x1A4B90, 74 }, { 0x1A8B28, 8 }, { 0x1A98E8, 41 },
    { 0x1A0018, 29 }, { 0x1AD580, 45 }, { 0x1ABC30, 15 }, { 0x1AFC48, 15 }, { 0x1A1938, 44 },
    { 0x1B0948, 3 }, { 0x1B2110, 27 } };
#define TPL_MAX 74
#define TPL_STRIDE 0xDC
#define LS_PLACES 28
#define LS_STR_VA 0x1A46C4      /* 7 x 4 bytes a place */
#define LS_PIC_VA 0x1A49D4      /* 16 bytes a place, the first two */
#define BUY_PIC_VA 0x19FF54     /* 7 x 4 bytes, the first six */
#define BUY_COMBO_VA 0x19D278   /* 9 x 4 bytes, the first seven */
#define BUY_DEMO_VA 0x19D4B4    /* 8 x 4 bytes, the first seven */
#define PFX_VA 0x1B1668         /* 0x20 bytes an entry: index, effect, x, y, turn x, y, z, - */
#define PFX_LO 0x1B1660
#define PFX_HI 0x1B2110
/* the start-up code that fills it: two straight-line functions */
static const uint32_t PFX_CODE[2][2] = { { 0x111EB0, 0x1121B4 }, { 0x1121C0, 0x1122FD } };
#define LOAD_VA 0x1BB1D8        /* 6 x 4 bytes a screen: index, name, texts, pictures, bg x, y */
#define LOAD_PS2_VA 0x35F500
#define LOAD_MAP_VA 0x1BB250    /* 16 x 4 bytes: a mission file's loading screen (-1 none) */
#define HELP_PAGE_VA 0x1B151C   /* 12 x 5 x 4 bytes: up to four lines a page (-1 none), the next page's number */
#define HELP_LINE_VA 0x1B160C   /* 7 x 3 x 4 bytes: button picture, string, number */
#define PAD_MAP_VA 0x1B0C68     /* GT_PAD_CONFIGS x 0x100 bytes: (game button, pad button) pairs */

static FeTpl tpl[GT_TEMPLATES][TPL_MAX];
static int32_t ls_str[LS_PLACES][7], ls_pic[LS_PLACES][2];
static int32_t buy_pic[7][6], buy_combo[16][7], buy_demo[16][7];
static GtPfx pfx[GT_PFX];
static GtLoadScreen load_xbox[GT_LOAD_SCREENS], load_ps2[GT_LOAD_SCREENS];
static int32_t load_map[16];
static int32_t help_page[12][5], help_line[7][3];
static int32_t pad_map[GT_PAD_CONFIGS][64];
static int state, state_ps2;    /* 0 not tried, 1 read, -1 failed */

/* ---- reading an .xbe / a PS2 ELF by address ------------------------------------------------ */

typedef struct { const uint8_t *d; size_t len; int elf; } Image;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* the bytes at a virtual address (need of them inside the file), or NULL */
static const uint8_t *at(const Image *m, uint32_t va, uint32_t need)
{
    if (!m->elf) {   /* .xbe: base +0x104, sections: count +0x11C, headers +0x120 (56 bytes) */
        uint32_t base = rd32(m->d + 0x104), n = rd32(m->d + 0x11C), sh = rd32(m->d + 0x120);
        for (uint32_t i = 0; i < n; i++) {
            size_t h = (size_t)(sh - base) + 56u * i;
            if (sh < base || h + 20 > m->len) return NULL;
            uint32_t sva = rd32(m->d + h + 4), svs = rd32(m->d + h + 8), sra = rd32(m->d + h + 12),
                     srs = rd32(m->d + h + 16);
            if (va >= sva && va - sva < svs) {
                if (va - sva + need > srs || (size_t)sra + (va - sva) + need > m->len) return NULL;
                return m->d + sra + (va - sva);
            }
        }
        return NULL;
    }
    /* ELF: program headers (+0x1C offset, +0x2A size, +0x2C count): +4 offset, +8 address, +16 size */
    uint32_t ph = rd32(m->d + 0x1C), phs = m->d[0x2A] | m->d[0x2B] << 8, phn = m->d[0x2C] | m->d[0x2D] << 8;
    for (uint32_t i = 0; i < phn; i++) {
        size_t h = (size_t)ph + (size_t)phs * i;
        if (h + 20 > m->len) return NULL;
        uint32_t off = rd32(m->d + h + 4), pva = rd32(m->d + h + 8), fsz = rd32(m->d + h + 16);
        if (va >= pva && va - pva + need <= fsz && (size_t)off + (va - pva) + need <= m->len)
            return m->d + off + (va - pva);
    }
    return NULL;
}

static int read32s(const Image *m, uint32_t va, int32_t *out, int n)
{
    const uint8_t *p = at(m, va, 4u * (uint32_t)n);
    if (!p) return 0;
    for (int i = 0; i < n; i++) out[i] = (int32_t)rd32(p + 4 * i);
    return 1;
}

/* ---- the front-end particle table: its data, then the start-up code's writes -------------- */

/* The start-up code (0x111EB0 - 0x1121B3, 0x1121C0 - 0x1122FC) is straight-line: moves of registers and immediates into
   the table, x87 loads / multiplies / divides / stores of floats, a zero fill (REP STOSD). It is
   run here over a copy of the table's data; anything else in it stops the reading (0). */
static int pfx_build(const Image *m)
{
    static uint8_t mem[PFX_HI - PFX_LO];
    const uint8_t *src = at(m, PFX_LO, PFX_HI - PFX_LO);
    if (!src) return 0;
    memcpy(mem, src, sizeof mem);
    uint32_t reg[8] = { 0 };
    float st[8];
    int sp = 0;
#define W32(a, v) do { uint32_t a_ = (a); if (a_ >= PFX_LO && a_ + 4 <= PFX_HI) { uint32_t v_ = (v); \
        memcpy(mem + (a_ - PFX_LO), &v_, 4); } } while (0)
    for (int r = 0; r < 2; r++) {
    uint32_t n = PFX_CODE[r][1] - PFX_CODE[r][0];
    const uint8_t *code = at(m, PFX_CODE[r][0], n);
    if (!code) return 0;
    for (uint32_t i = 0; i < n;) {
        const uint8_t *c = code + i;
        uint32_t left = n - i;
        if (c[0] >= 0xB8 && c[0] <= 0xBF && left >= 5) { reg[c[0] - 0xB8] = rd32(c + 1); i += 5; }        /* MOV r, imm */
        else if ((c[0] == 0x33 || c[0] == 0x31) && (c[1] & 0xC0) == 0xC0 && ((c[1] >> 3) & 7) == (c[1] & 7)) {
            reg[c[1] & 7] = 0; i += 2;                                                                     /* XOR r, r */
        } else if (c[0] == 0xC7 && c[1] == 0x05 && left >= 10) { W32(rd32(c + 2), rd32(c + 6)); i += 10; } /* MOV [a], imm */
        else if (c[0] == 0xA3 && left >= 5) { W32(rd32(c + 1), reg[0]); i += 5; }                          /* MOV [a], EAX */
        else if (c[0] == 0x89 && (c[1] & 0xC7) == 0x05 && left >= 6) { W32(rd32(c + 2), reg[(c[1] >> 3) & 7]); i += 6; }
        else if ((c[0] == 0xD9 || c[0] == 0xD8) && (c[1] & 0xC7) == 0x05 && left >= 6) {                    /* x87 [a] */
            uint32_t a = rd32(c + 2), raw;
            int op = (c[1] >> 3) & 7;
            float f = 0;
            if (a >= PFX_LO && a + 4 <= PFX_HI) memcpy(&raw, mem + (a - PFX_LO), 4);
            else { const uint8_t *p = at(m, a, 4); raw = p ? rd32(p) : 0; }
            memcpy(&f, &raw, 4);
            if (c[0] == 0xD9 && op == 0) { if (sp < 8) st[sp++] = f; }                        /* FLD */
            else if (c[0] == 0xD9 && (op == 2 || op == 3)) {                                   /* FST / FSTP */
                if (sp > 0) { memcpy(&raw, &st[sp - 1], 4); W32(a, raw); if (op == 3) sp--; }
            } else if (c[0] == 0xD8 && sp > 0) {
                if (op == 0) st[sp - 1] += f; else if (op == 1) st[sp - 1] *= f;
                else if (op == 4) st[sp - 1] -= f; else if (op == 6) st[sp - 1] /= f;
                else return 0;
            } else return 0;
            i += 6;
        } else if (c[0] == 0xD8 && c[1] == 0xC0) { if (sp > 0) st[sp - 1] += st[sp - 1]; i += 2; }          /* FADD ST0, ST0 */
        else if (c[0] == 0xF3 && c[1] == 0xAB) {                                                            /* REP STOSD */
            for (; reg[1]; reg[1]--, reg[7] += 4) W32(reg[7], reg[0]);
            i += 2;
        } else if (c[0] == 0xC3) i += 1;                                                                    /* RET */
        else return 0;
    }
    }
#undef W32
    for (int e = 0; e < GT_PFX; e++) {
        const uint8_t *r = mem + (PFX_VA + 0x20u * (uint32_t)e - PFX_LO);
        pfx[e].effect = (int32_t)rd32(r + 4);
        pfx[e].x = (int32_t)rd32(r + 8);
        pfx[e].y = (int32_t)rd32(r + 12);
        pfx[e].turned = rd32(r + 16) != 0;
    }
    return 1;
}

/* ---- the loading screens ------------------------------------------------------------------- */

static int load_read(const Image *m, uint32_t va, GtLoadScreen out[GT_LOAD_SCREENS], int upper)
{
    for (int s = 0; s < GT_LOAD_SCREENS; s++) {
        int32_t e[6];
        if (!read32s(m, va + 24u * (uint32_t)s, e, 6)) return 0;
        GtLoadScreen *L = &out[s];
        memset(L, 0, sizeof *L);
        const uint8_t *name = at(m, (uint32_t)e[1], 1);
        for (int k = 0; name && k < 15 && (size_t)(name - m->d) + (size_t)k < m->len && name[k]; k++)
            L->file[k] = (char)(upper && name[k] >= 'a' && name[k] <= 'z' ? name[k] - 32 : name[k]);   /* (the PS2 disc's names) */
        L->bg_x = e[4];
        L->bg_y = e[5];
        for (int t = 0; e[2] && t < 10; t++) {   /* 8 numbers each, up to an empty one */
            int32_t v[8];
            if (!read32s(m, (uint32_t)e[2] + 32u * (uint32_t)t, v, 8) || !v[6]) break;
            GtLoadText *T = &L->text[L->ntext++];
            T->x = v[0]; T->y = v[1]; T->w = v[2]; T->h = v[3]; T->halign = v[4]; T->valign = v[5];
            T->str[0] = v[6]; T->str[1] = v[7];
        }
        for (int p = 0; e[3] && p < 3; p++) {   /* 3 numbers each, up to texture 0 */
            int32_t v[3];
            if (!read32s(m, (uint32_t)e[3] + 12u * (uint32_t)p, v, 3) || !v[0]) break;
            GtLoadPic *P = &L->pic[L->npic++];
            P->tex = v[0]; P->x = v[1]; P->y = v[2];
        }
    }
    return 1;
}

/* ---- reading them all ---------------------------------------------------------------------- */

static int read_xbox(const Image *m)
{
    for (int t = 0; t < GT_TEMPLATES; t++)
        for (int i = 0; i < TPL_AT[t].count; i++) {
            int32_t v[12];
            if (!read32s(m, TPL_AT[t].va + TPL_STRIDE * (uint32_t)i + 4, v, 12)) return 0;
            FeTpl *f = &tpl[t][i];
            f->type = v[0]; f->x = v[1]; f->y = v[2]; f->w = v[3]; f->h = v[4]; f->tu = v[5]; f->tv = v[6];
            f->argb = (uint32_t)v[7]; f->shown = v[8]; f->align = v[9]; f->font = v[10]; f->shadow = v[11];
        }
    for (int p = 0; p < LS_PLACES; p++) {
        int32_t v[4];
        if (!read32s(m, LS_STR_VA + 28u * (uint32_t)p, ls_str[p], 7)) return 0;
        if (!read32s(m, LS_PIC_VA + 16u * (uint32_t)p, v, 2)) return 0;
        ls_pic[p][0] = v[0]; ls_pic[p][1] = v[1];
    }
    for (int k = 0; k < 7; k++) if (!read32s(m, BUY_PIC_VA + 28u * (uint32_t)k, buy_pic[k], 6)) return 0;
    for (int k = 0; k < 16; k++) {
        if (!read32s(m, BUY_COMBO_VA + 36u * (uint32_t)k, buy_combo[k], 7)) return 0;
        if (!read32s(m, BUY_DEMO_VA + 32u * (uint32_t)k, buy_demo[k], 7)) return 0;
    }
    if (!read32s(m, LOAD_MAP_VA, load_map, 16)) return 0;
    if (!read32s(m, HELP_PAGE_VA, help_page[0], 60) || !read32s(m, HELP_LINE_VA, help_line[0], 21)) return 0;
    for (int c = 0; c < GT_PAD_CONFIGS; c++)
        if (!read32s(m, PAD_MAP_VA + 0x100u * (uint32_t)c, pad_map[c], 64)) return 0;
    return pfx_build(m) && load_read(m, LOAD_VA, load_xbox, 0);
}

int gt_load(void)
{
    if (state) return state > 0;
    size_t len = 0;
    uint8_t *d = plat_file_load("xbox/default.xbe", &len);
    int ok = 0;
    if (d && len > 0x200 && memcmp(d, "XBEH", 4) == 0) {
        Image m = { d, len, 0 };
        ok = read_xbox(&m);
    }
    if (!ok) {
        plat_log(PLAT_LOG_ERROR, "game tables: %s in the data folder (%s): the menus' and HUD's layouts are "
                 "read from the Xbox disc's Default.xbe (copy it to xbox/default.xbe there)",
                 d ? "xbox/default.xbe is not the Xbox game's" : "no xbox/default.xbe",
                 plat_data_root() ? plat_data_root() : "?");
        memset(tpl, 0, sizeof tpl);
        for (int k = 0; k < 16; k++) load_map[k] = -1;
        for (int c = 0; c < GT_PAD_CONFIGS; c++) pad_map[c][0] = -1;
    }
    plat_free(d);
    state = ok ? 1 : -1;
    return ok;
}

int gt_load_ps2(void)
{
    if (state_ps2) return state_ps2 > 0;
    size_t len = 0;
    uint8_t *d = plat_file_load("SLUS_205.78", &len);
    int ok = 0;
    if (d && len > 0x40 && memcmp(d, "\x7f" "ELF", 4) == 0) {
        Image m = { d, len, 1 };
        ok = load_read(&m, LOAD_PS2_VA, load_ps2, 1);
    }
    if (!ok) {
        plat_log(PLAT_LOG_WARN, "game tables: %s in the data folder (%s): the PS2 loading screens' layout is "
                 "read from the PS2 disc's SLUS_205.78 - the Xbox's are shown", d ? "SLUS_205.78 is not the PS2 game's" : "no SLUS_205.78",
                 plat_data_root() ? plat_data_root() : "?");
        memset(load_ps2, 0, sizeof load_ps2);
    }
    plat_free(d);
    state_ps2 = ok ? 1 : -1;
    return ok;
}

const FeTpl *gt_template(int which)
{
    gt_load();
    return which >= 0 && which < GT_TEMPLATES ? tpl[which] : tpl[0];
}
int gt_template_count(int which) { return which >= 0 && which < GT_TEMPLATES ? TPL_AT[which].count : 0; }

const int32_t *gt_help_page(int p) { gt_load(); return p >= 0 && p < 12 ? help_page[p] : NULL; }
const int32_t *gt_help_line(int i) { gt_load(); return i >= 0 && i < 7 ? help_line[i] : NULL; }
const int32_t *gt_ls_strings(int p) { gt_load(); return ls_str[p >= 0 && p < LS_PLACES ? p : 0]; }
const int32_t *gt_ls_pictures(int p) { gt_load(); return ls_pic[p >= 0 && p < LS_PLACES ? p : 0]; }
const int32_t *gt_buy_picture(int c) { gt_load(); return buy_pic[c >= 0 && c < 7 ? c : 0]; }
const int32_t *gt_buy_combo(int c) { gt_load(); return buy_combo[c >= 0 && c < 16 ? c : 0]; }
const int32_t *gt_buy_demo(int c) { gt_load(); return buy_demo[c >= 0 && c < 16 ? c : 0]; }
const GtPfx *gt_pfx(int e) { gt_load(); return &pfx[e >= 0 && e < GT_PFX ? e : 0]; }

const GtLoadScreen *gt_load_screen(int screen, int ps2)
{
    if (screen < 0 || screen >= GT_LOAD_SCREENS) screen = 0;
    if (ps2) { gt_load_ps2(); return &load_ps2[screen]; }
    gt_load();
    return &load_xbox[screen];
}

int gt_load_screen_for_mission(int mission)
{
    gt_load();
    if (mission < 0 || mission > 15) mission = 0;
    return load_map[mission];
}

int gt_pad_button(int config, int game_button)
{
    gt_load();
    if (config < 0 || config >= GT_PAD_CONFIGS) config = 1;
    /* 0xD3DD0 counts the pairs up to the first -1 game button (at most 32); 0xD3E80 finds one */
    for (int i = 0; i < 32 && pad_map[config][2 * i] != -1; i++)
        if (pad_map[config][2 * i] == game_button) return pad_map[config][2 * i + 1];
    return -1;
}
