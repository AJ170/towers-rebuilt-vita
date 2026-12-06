/* The game's characters one at a time: see cast_gl.h. */
#include "cast_gl.h"

#include "platform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* who: the level that has him, the object there that is him - or the cinematic that brings him, then which of its actors -, the
   attachment points of what he holds (a letter each, 'a' 0: the first weapon of the level that stands where he does, then
   those that follow it in the file; a cinematic says it itself) and how many that stand there are somebody else's */
typedef struct { const char *name, *level, *object; int actor; const char *points; int skip; } Who;
static const Who cast[] = {
#include "cast_list.inc"
};
#define CAST ((int)(sizeof cast / sizeof *cast))
#define HELD CAST_HELD

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

int cast_count(void) { return CAST; }
const char *cast_name(int who) { return who >= 0 && who < CAST ? cast[who].name : ""; }
int cast_find(const char *name)
{
    for (int i = 0; name && i < CAST; i++) if (!strcmp(cast[i].name, name)) return i;
    return -1;
}

/* ---- a level's file, read in pieces ---- */
typedef struct { PlatFile *f; uint32_t tab, n; uint8_t *e; } Level;

static int level_open(Level *L, const char *name)
{
    char path[64];
    uint8_t h[8];
    memset(L, 0, sizeof *L);
    snprintf(path, sizeof path, "xbox/Worlds/%s.bfa", name);
    L->f = plat_file_open(path);
    if (!L->f || plat_file_read(L->f, h, 8) != 8 || h[0] != 9) return -1;
    L->tab = rd32(h + 4);
    if (plat_file_seek(L->f, (long)L->tab) || plat_file_read(L->f, h, 4) != 4 || (L->n = rd32(h)) > 20000) return -1;
    L->e = malloc(L->n * 12u);
    return L->e && plat_file_read(L->f, L->e, L->n * 12u) == L->n * 12u ? 0 : -1;
}
static void level_close(Level *L) { if (L->f) plat_file_close(L->f); free(L->e); memset(L, 0, sizeof *L); }

static uint8_t *level_asset(Level *L, uint32_t i, uint32_t *size)
{
    uint32_t off = rd32(L->e + 12 * i + 4), end = L->tab;
    for (uint32_t j = 0; j < L->n; j++) { uint32_t o = rd32(L->e + 12 * j + 4); if (o > off && o < end) end = o; }
    uint8_t *a = end > off && end - off < 0x1000000 ? malloc(end - off) : NULL;
    if (a && (plat_file_seek(L->f, (long)off) || plat_file_read(L->f, a, end - off) != end - off)) { free(a); a = NULL; }
    *size = a ? end - off : 0;
    return a;
}

/* ---- the small bundle: 'asset's one after the other, the table behind them, as a level's file has them ---- */
typedef struct { uint8_t *d; size_t n, cap; uint32_t e[16][3]; int ne; } Pack;

static int pack_add(Pack *P, Level *L, uint32_t tag, uint32_t hash)
{
    if (!hash || P->ne >= 16) return -1;
    for (int k = 0; k < P->ne; k++) if (P->e[k][0] == tag && P->e[k][2] == hash) return 0;
    for (uint32_t i = 0; i < L->n; i++) {
        if (rd32(L->e + 12 * i) != tag || rd32(L->e + 12 * i + 8) != hash) continue;
        uint32_t size;
        uint8_t *a = level_asset(L, i, &size);
        if (!a) return -1;
        size_t at = (P->n + 63) & ~(size_t)63;
        if (at + size > P->cap) {
            size_t cap = at + size + 0x40000;
            uint8_t *d = realloc(P->d, cap);
            if (!d) { free(a); return -1; }
            P->d = d;
            P->cap = cap;
        }
        memset(P->d + P->n, 0, at - P->n);
        memcpy(P->d + at, a, size);
        free(a);
        P->e[P->ne][0] = tag; P->e[P->ne][1] = (uint32_t)at; P->e[P->ne][2] = hash;
        P->ne++;
        P->n = at + size;
        return 0;
    }
    return -1;
}
static int pack_end(Pack *P)
{
    size_t at = (P->n + 15) & ~(size_t)15;
    uint8_t *d = realloc(P->d, at + 4 + 12u * (unsigned)P->ne);
    if (!d) return -1;
    P->d = d;
    wr32(d, 9);
    wr32(d + 4, (uint32_t)at);
    wr32(d + at, (uint32_t)P->ne);
    memcpy(d + at + 4, P->e, 12u * (unsigned)P->ne);
    P->n = at + 4 + 12u * (unsigned)P->ne;
    return 0;
}

/* ---- who he is and what he holds, from the level's object records ---- */
typedef struct { uint32_t model, set, tex[2]; struct { uint32_t mesh, tex, gloss; int point; } held[HELD]; int nheld; } Spec;

static uint32_t table_asset(const uint8_t *d, uint32_t index)       /* (a cinematic's record: +0x38 pairs of number and name) */
{
    uint32_t n = rd32(d + 0x38);
    for (uint32_t i = 0; index && i < n; i++) if (rd32(d + 0x3c + 8 * i) == index) return rd32(d + 0x40 + 8 * i);
    return 0;
}

static int from_cinematic(Level *L, const uint8_t *d, int actor, Spec *S)
{
    uint32_t want = rd32(d + 0x28), size = 0, handle = 0;
    uint8_t *b = NULL;
    for (uint32_t i = 0; i < L->n && !b; i++) if (rd32(L->e + 12 * i) == 750 && rd32(L->e + 12 * i + 8) == want) b = level_asset(L, i, &size);
    if (!b) return -1;
    static const uint8_t points[4] = { 1, 0, 8, 12 };               /* (0x1b2a0) */
    for (const uint8_t *p = b + rd32(b + 12), *end = b + size; p + 4 <= end; ) {
        unsigned sz = p[0] | p[1] << 8, op = p[2] | p[3] << 8;
        if (op == 0x100 || sz < 4 || p + sz > end) break;
        if ((op == 0x300 || op == 0x311) && actor-- == 0) {
            S->model = table_asset(d, rd32(p + 4));
            S->set = table_asset(d, rd32(p + 8));
            S->tex[0] = table_asset(d, rd32(p + 12));
            S->tex[1] = table_asset(d, rd32(p + 16));
            handle = rd32(p + (op == 0x300 ? 0x1c : 0x24));
        } else if (op == 0x309 && handle && rd32(p + 4) == handle && rd32(p + 0x1c) && S->nheld < HELD) {
            int point = points[rd32(p + 0x18) & 3], k = 0;
            while (k < S->nheld && S->held[k].point != point) k++;
            if (k == S->nheld) {
                S->held[k].point = point;
                S->held[k].mesh = table_asset(d, rd32(p + 8));
                S->held[k].tex = table_asset(d, rd32(p + 12));
                S->held[k].gloss = table_asset(d, rd32(p + 16));
                S->nheld++;
            }
        }
        p += sz;
    }
    free(b);
    return S->model ? 0 : -1;
}

static int find_him(Level *L, const Who *w, Spec *S)
{
    memset(S, 0, sizeof *S);
    uint8_t pos[12] = { 0 };
    int found = 0, skip = w->skip;
    /* (the records are small and lie together: from the first to the last of them in one piece) */
    uint32_t lo = 0xffffffffu, hi = 0;
    for (uint32_t i = 0; i < L->n; i++) if (rd32(L->e + 12 * i) == 500) {
        uint32_t o = rd32(L->e + 12 * i + 4);
        if (o < lo) lo = o;
        if (o > hi) hi = o;
    }
    uint32_t end = L->tab;
    for (uint32_t i = 0; i < L->n; i++) { uint32_t o = rd32(L->e + 12 * i + 4); if (o > hi && o < end) end = o; }
    uint8_t *d = end > lo && end - lo < 0x1000000 ? malloc(end - lo + 0x200) : NULL;
    if (!d) return -1;
    memset(d + (end - lo), 0, 0x200);
    if (plat_file_seek(L->f, (long)lo) || plat_file_read(L->f, d, end - lo) != end - lo) { free(d); return -1; }
    size_t nl = strlen(w->object);
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; i < L->n; i++) {
            if (rd32(L->e + 12 * i) != 500) continue;
            const uint8_t *r = d + (rd32(L->e + 12 * i + 4) - lo), *q = r + 8 + rd32(r + 4);
            uint32_t type = rd32(r);
            if (rd32(r + 4) > 64) continue;
            if (pass == 0 && !found && rd32(r + 4) > nl && !memcmp(r + 8, w->object, nl + 1) && (type == 1 || type == 2 || type == 3 || type == 23 || type == 16)) {
                if (type == 16) { found = from_cinematic(L, q, w->actor, S) == 0; continue; }
                S->model = rd32(q + 0x1c);
                S->set = rd32(q + 0x20);
                S->tex[0] = rd32(q + 0x24);
                S->tex[1] = rd32(q + 0x28);
                memcpy(pos, q + 4, 12);
                found = 2;
            } else if (pass == 1 && found == 2 && type == 22 && (S->nheld || !memcmp(q, pos, 12)) && w->points && S->nheld < (int)strlen(w->points) && S->nheld < HELD) {
                if (skip-- > 0) continue;
                S->held[S->nheld].mesh = rd32(q + 0x18);
                S->held[S->nheld].tex = rd32(q + 0x28);
                S->held[S->nheld].gloss = rd32(q + 0x2c);
                S->held[S->nheld].point = w->points[S->nheld] - 'a';
                S->nheld++;
            }
        }
    free(d);
    return found ? 0 : -1;
}

/* the first bone of an attachment point (0x282e0), from the animation set's own data */
int cast_point_bone(const uint8_t *set, int point)
{
    const uint8_t *p = set + rd32(set + 8);
    p += rd32(p + 0x14);
    p += rd32(p + 0xc);
    uint32_t o = rd32(p + 4 * point);
    return o && rd32(p + o) ? (int)rd32(p + o + 4) : -1;
}

void cast_free(CastChar *C)
{
    if (C->have) char_gl_free(&C->g);
    xbchars_free(&C->c);
    if (C->have_props) { props_gl_free(&C->pgl); xbprops_free(&C->props); }
    free(C->pack);
    memset(C, 0, sizeof *C);
}

static void measure(CastChar *C)
{
    float lo = 1e9f, hi = -1e9f, r = 0;
    for (int p = 0; p < C->c.model[0].parts; p++) {
        const XbModelPart *P = &C->c.model[0].part[p];
        for (uint32_t i = 0; i < P->nv; i++) {
            float v[3];
            memcpy(v, P->vertices + 48 * i, 12);
            if (v[2] < lo) lo = v[2];
            if (v[2] > hi) hi = v[2];
            float d = v[0] * v[0] + v[1] * v[1];
            if (d > r) r = d;
        }
    }
    C->low = lo;
    C->height = hi > lo ? hi - lo : 1;
    C->width = sqrtf(r);
}

int cast_load(CastChar *C, int who)
{
    memset(C, 0, sizeof *C);
    if (who < 0 || who >= CAST) return -1;
    const Who *w = &cast[who];
    uint64_t t0 = plat_ticks_us();
    Level L;
    Spec S;
    Pack P;
    memset(&P, 0, sizeof P);
    P.n = 8;
    P.d = malloc(P.cap = 0x100000);
    int ok = P.d && level_open(&L, w->level) == 0 && find_him(&L, w, &S) == 0 && pack_add(&P, &L, 100, S.model) == 0 && pack_add(&P, &L, 150, S.set) == 0;
    if (ok) {
        memset(P.d, 0, 8);
        for (int k = 0; k < 2; k++) pack_add(&P, &L, 300, S.tex[k]);
        Spec T;
        int o = !strcmp(w->name, "Lurtz") ? cast_find("Lurtz with bow") : -1;     /* (what that one holds is his too: his bow) */
        if (o >= 0 && !strcmp(cast[o].level, w->level) && find_him(&L, &cast[o], &T) == 0)
            for (int k = 0; k < T.nheld && S.nheld < HELD; k++) S.held[S.nheld++] = T.held[k];
        for (int k = 0; k < S.nheld; k++) if (pack_add(&P, &L, 200, S.held[k].mesh) == 0) {
            pack_add(&P, &L, 300, S.held[k].tex);
            pack_add(&P, &L, 300, S.held[k].gloss);
        }
        ok = pack_end(&P) == 0;
    }
    if (P.d || ok) level_close(&L);
    if (!ok) { free(P.d); plat_log(PLAT_LOG_WARN, "cast: %s (%s in %s) cannot be read", w->name, w->object, w->level); return -1; }
    C->pack = P.d;
    C->size = P.n;
    if (xbchars_load_bundle(&C->c, C->pack, C->size) != 0 || !C->c.models || !C->c.sets) { cast_free(C); return -1; }
    C->c.model_set[0] = 0;
    C->c.model_tex[0][0] = S.tex[0];
    C->c.model_tex[0][1] = S.tex[1];
    if (char_gl_init(&C->g, &C->c, 0, C->pack, C->size) != 0) { cast_free(C); return -1; }
    C->have = 1;
    for (int k = 0; k < P.ne; k++) if (P.e[k][0] == 150) C->set = C->pack + P.e[k][1];
    measure(C);
    if (S.nheld && xbprops_load_bundle(&C->props, C->pack, C->size) == 0 && props_gl_init(&C->pgl, &C->props, NULL) == 0) {
        C->have_props = 1;
        for (int k = 0; k < S.nheld; k++) {
            int prop = xbprops_find(&C->props, S.held[k].mesh), bone = cast_point_bone(C->set, S.held[k].point), tex = -1, gloss = -1;
            for (int t = 0; t < C->props.texture_count; t++) {
                if (C->props.texture_hash[t] == S.held[k].tex) tex = t;
                if (S.held[k].gloss && C->props.texture_hash[t] == S.held[k].gloss) gloss = t;
            }
            if (prop < 0 || bone < 0 || bone >= C->c.set[0].bones) continue;
            if (tex >= 0) props_gl_add_texture(&C->pgl, tex);
            if (gloss >= 0) { props_gl_add_texture(&C->pgl, gloss); props_gl_gloss_ready(&C->pgl); }
            C->held[C->nheld].prop = prop; C->held[C->nheld].tex = tex; C->held[C->nheld].gloss = gloss; C->held[C->nheld].bone = bone;
            C->held[C->nheld].point = S.held[k].point;
            C->nheld++;
        }
    }
    plat_log(PLAT_LOG_INFO, "cast: %s: holds %d; %.1f high; %.2f MB read in %.2f s", w->name, C->nheld, C->height,
             (double)C->size / 1048576.0, (double)(plat_ticks_us() - t0) / 1e6);
    return 0;
}
