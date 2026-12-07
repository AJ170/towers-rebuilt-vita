/* Guests in the hero's place: see guest_gl.h. */
#include "guest_gl.h"

#include "platform.h"
#include "anim/figure.h"
#include "world/heroes.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "guest_maps.inc"

#define HERO_BONES 51           /* Aragorn's and Isildur's skeleton */
#define GIMLI_BONES 43          /* (Frodo plays Gimli's variant of a level: heroes_variant) */
#define TALLEST 9.6f            /* (Aragorn: 7) */
#define PELVIS (G->pelvis)       /* 2; Gimli's 3 */
#define THIGH_R 4               /* (x < 0) */
#define THIGH_L 5
#define M(m) m, (int)sizeof m
/* (the last: his own blows, guest_moves.h) */
/* Beside Legolas and Gimli (Versus' and co-op's other players, who move on the first hero's bones): the bone of theirs that
   stands where each of Aragorn's does (the port's own tables, from the three skeletons as they are built: the same body, without
   Aragorn's scabbard, forearm twists and face). A guest's map onto Aragorn goes through one of these. */
#define LEGOLAS_BONES 36
static const uint8_t aragorn_on_legolas[HERO_BONES] = {
    0, 1, 2, 3, 4, 5, 3, 3, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 12, 13, 18, 19, 19, 20, 21, 22, 23, 24, 25,
    26, 27, 27, 28, 29, 30, 31, 32, 33, 34, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35, 35,
};
static const uint8_t aragorn_on_gimli[HERO_BONES] = {
    0, 1, 2, 3, 4, 5, 6, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 13, 14, 17, 18, 18, 19, 20, 21, 22, 23, 24,
    25, 26, 26, 27, 30, 29, 28, 32, 31, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33,
};
/* The four heroes as guests (the other players of a match or of co-op, each his own figure): the game's own models of them
   have the heroes' skeletons, so Aragorn and Isildur follow bone for bone, Legolas and Gimli by the tables above turned round. */
static const uint8_t map_hero[HERO_BONES] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
    30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50,
};
static const uint8_t map_legolas[LEGOLAS_BONES] = {
    0, 1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 15, 15, 21, 22, 24, 25, 26, 27, 28, 29, 30, 31, 33, 34,
    35, 36, 37, 38, 39, 40,
};
static const uint8_t map_gimli[GIMLI_BONES] = {
    0, 1, 2, 3, 4, 5, 6, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 22, 24, 25, 26, 27, 28, 29, 30, 31, 33, 36, 35,
    34, 38, 37, 39, 39, 39, 39, 39, 39, 39, 39, 39, 39,
};
static const struct { const char *name; const uint8_t *map; int bones; const char *blows; } can[] = {
    { "Aragorn", M(map_hero), NULL }, { "Legolas", M(map_legolas), NULL }, { "Gimli", M(map_gimli), NULL }, { "Isildur", M(map_hero), NULL },      /* (the first four: guest_is_hero) */
    { "Boromir", M(map_boromir), "41 43|43 41|" },
    { "Gandalf the Grey", M(map_gandalf), "41 43 55|57 55|27" }, { "Gandalf the White", M(map_gandalf), "41 43 55|57 55|27" },
    { "Frodo", M(map_frodo), "43 41 41.1|41.1 43|27" },
    { "Elrond", M(map_elrond), "66 66.1|66.1 66|24" }, { "Elf of the Last Alliance", M(map_elrond), "66|66|24" }, { "Elf of Lorien", M(map_elrond), "66 66.1|66.1 66|24" },
    { "Captain of Rohan", M(map_eomer), "41 43 43.1|43 41|24" }, { "Treebeard", M(map_ent), NULL },
    { "Sauron", M(map_sauron), "43 41|41 43|" }, { "Saruman", M(map_saruman), NULL }, { "Ringwraith", M(map_nazgul), "41 43|43 45|" },
    { "Orc with shield", M(map_orc), "41 45 45.1|43 40|24" }, { "Cave troll", M(map_troll), "45 43|41 113|24" },
    { "Lurtz", M(map_lurtz), "45 41 41.1|43 69|" }, { "Uruk-hai berserker", M(map_uruk), "69 41 41.1|43 41.2|24" },
    { "Uruk-hai captain", M(map_urukcap), "41 41.1 172|43 172|24" },
};
#define CAN ((int)(sizeof can / sizeof *can))



static int find(const char *name)
{
    for (int i = 0; name && i < CAN; i++) if (!strcmp(can[i].name, name)) return i;
    return -1;
}
int guest_can(const char *name) { return find(name) >= 0; }
int guest_is_hero(const char *name) { const int k = find(name); return k >= 0 && k < 4 ? k + 1 : 0; }

const char *guest_forced[4];
int guest_count(void) { return CAN; }
const char *guest_name(int i) { return i >= 0 && i < CAN ? can[i].name : ""; }
int guest_shot(const char *name)
{
    if (guest_is_hero(name)) return 0;              /* (the hero's own) */
    for (int k = 0; name && k < EXTRA_HEROES; k++) if (!strcmp(heroes_cast(k), name)) return heroes_shot(k);
    return name && !strcmp(name, "Saruman") ? 1 : 2;      /* (the others throw stones, as the Uruk-hai do) */
}

const char *guest_chosen(void)
{
    if (guest_forced[0]) return find(guest_forced[0]) >= 0 ? guest_forced[0] : "";
    const char *e = getenv("LOTR_GUEST");           /* (tests: anybody of the list, in any hero's place) */
    if (e && find(e) >= 0) return e;
    const int k = heroes_playing();
    return k >= 0 && find(heroes_cast(k)) >= 0 ? heroes_cast(k) : "";
}

/* ---- 3 x 3, row vectors: v' = v * M ---- */
static void mul3(float o[9], const float a[9], const float b[9])
{
    float r[9];
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) r[3 * i + k] = a[3 * i] * b[k] + a[3 * i + 1] * b[3 + k] + a[3 * i + 2] * b[6 + k];
    memcpy(o, r, sizeof r);
}
static void turn3(const float v[3], const float m[9], float o[3])
{
    float r[3];
    for (int k = 0; k < 3; k++) r[k] = v[0] * m[k] + v[1] * m[3 + k] + v[2] * m[6 + k];
    memcpy(o, r, sizeof r);
}

/* the shortest turn from direction a to direction b */
static void onto(const float a[3], const float b[3], float m[9])
{
    static const float one[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    memcpy(m, one, sizeof one);
    float la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    if (la < 0.2f || lb < 0.2f) return;
    float x[3], y[3];
    for (int k = 0; k < 3; k++) { x[k] = a[k] / la; y[k] = b[k] / lb; }
    float c = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
    if (c > 0.9999f || c < 0.2f) return;            /* (already so; or not the same limb after all) */
    float v[3] = { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] }, f = 1.0f / (1.0f + c);
    const float r[9] = { c + v[0] * v[0] * f, v[0] * v[1] * f + v[2], v[0] * v[2] * f - v[1],
                         v[0] * v[1] * f - v[2], c + v[1] * v[1] * f, v[1] * v[2] * f + v[0],
                         v[0] * v[2] * f + v[1], v[1] * v[2] * f - v[0], c + v[2] * v[2] * f };
    memcpy(m, r, sizeof r);
}

/* a mixed turn made a turn again */
static void upright(float m[9])
{
    float l = 1.0f / sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + 1e-12f);
    for (int k = 0; k < 3; k++) m[k] *= l;
    float d = m[0] * m[3] + m[1] * m[4] + m[2] * m[5];
    for (int k = 0; k < 3; k++) m[3 + k] -= d * m[k];
    l = 1.0f / sqrtf(m[3] * m[3] + m[4] * m[4] + m[5] * m[5] + 1e-12f);
    for (int k = 0; k < 3; k++) m[3 + k] *= l;
    m[6] = m[1] * m[5] - m[2] * m[4];
    m[7] = m[2] * m[3] - m[0] * m[5];
    m[8] = m[0] * m[4] - m[1] * m[3];
}

static int under(const XbAnimSet *S, int b, int above)      /* is b below `above` in the skeleton? */
{
    for (b = S->parent[b]; b >= 0; b = S->parent[b]) if (b == above) return 1;
    return 0;
}

void guest_free(Guest *G)
{
    free(G->turn);
    free(G->made);
    free(G->cloth);
    free(G->skin);
    cast_free(&G->c);
    memset(G, 0, sizeof *G);
}

int guest_load(Guest *G, const XbWorld *w, const XbAnimSet *hero, const uint8_t *hero_set)
{
    return guest_load_as(G, guest_chosen(), w, hero, hero_set);
}

int guest_load_as(Guest *G, const char *name, const XbWorld *w, const XbAnimSet *hero, const uint8_t *hero_set)
{
    memset(G, 0, sizeof *G);
    int k = find(name);
    int gimli = hero && hero->bones == GIMLI_BONES && k >= 0 && !strcmp(can[k].name, "Frodo");
    const uint8_t *via = hero && !gimli ? (hero->bones == LEGOLAS_BONES ? aragorn_on_legolas : hero->bones == GIMLI_BONES ? aragorn_on_gimli : NULL) : NULL;
    if (k < 0 || !hero || (hero->bones != HERO_BONES && !gimli && !via) || cast_load(&G->c, cast_find(k ? can[k].name : "Aragorn (Rohan)")) != 0) return -1;
    const XbAnimSet *S = &G->c.c.set[0];
    if (S->bones != can[k].bones) {
        plat_log(PLAT_LOG_WARN, "guest: %s has %d bones, not %d", can[k].name, S->bones, can[k].bones);
        guest_free(G);
        return -1;
    }
    G->map = gimli ? map_frodo_gimli : can[k].map;
    if (via) {                                  /* (his map onto Aragorn, taken on to this hero's bones) */
        G->made = malloc((size_t)S->bones);
        if (!G->made) { guest_free(G); return -1; }
        for (int b = 0; b < S->bones; b++) G->made[b] = via[can[k].map[b] < HERO_BONES ? can[k].map[b] : 0];
        G->map = G->made;
    }
    G->pelvis = gimli ? 3 : 2;
    G->turn = calloc((size_t)S->bones, sizeof *G->turn);
    G->skin = calloc((size_t)S->bones, sizeof *G->skin);
    G->cloth = calloc((size_t)S->bones, 1);
    if (!G->turn || !G->skin || !G->cloth) { guest_free(G); return -1; }
    G->size = S->bind[0][14] / hero->bind[0][14];
    G->shrunk = G->c.height > TALLEST ? TALLEST / G->c.height : 1.0f;
    for (int b = 0; b < S->bones; b++) {
        /* his limb: to the nearest bone further out that follows one further out on the hero's; none: as the bone it hangs on */
        int next = -1;
        for (int c = b + 1; c < S->bones && next < 0; c++)
            if (under(S, c, b) && G->map[c] != G->map[b] && under(hero, G->map[c], G->map[b])) next = c;
        static const float one[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        memcpy(G->turn[b], S->parent[b] >= 0 ? G->turn[S->parent[b]] : one, sizeof one);
        if (G->map[b] == PELVIS && next < 0 && S->bind[b][14] < S->bind[0][14] * 0.97f)
            G->cloth[b] = S->bind[b][12] < -0.15f * G->size ? 1 : S->bind[b][12] > 0.15f * G->size ? 2 : 3;
        if (next < 0) continue;
        float a[3], h[3];
        for (int i = 0; i < 3; i++) {
            a[i] = S->bind[next][12 + i] - S->bind[b][12 + i];
            h[i] = hero->bind[G->map[next]][12 + i] - hero->bind[G->map[b]][12 + i];
        }
        onto(a, h, G->turn[b]);
    }
    for (int i = 0; i < 2; i++) G->hand[i] = cast_point_bone(G->c.set, i);
    if (!getenv("LOTR_GUEST_AS_HERO") && !gimli) guest_moves_plan(G->plan, hero, hero_set, S, G->c.set, can[k].blows, G->shrunk);    /* (tests: without his own moves) */
    char own[400] = "";
    for (int i = 0, n = 0; i < GUEST_SLOTS && n < 380; i++) if (G->plan[i].kind) n += snprintf(own + n, sizeof own - (size_t)n, " %d:%d", i, G->plan[i].slot);
    if (w) char_gl_level_light(&G->c.g, w);
    G->on = 1;
    plat_log(PLAT_LOG_INFO, "guest: own moves (the hero's:his)%s", own);
    plat_log(PLAT_LOG_INFO, "guest: %s in the hero's place, %.2f of his size (drawn %.2f), hands %d %d", can[k].name, G->size, G->shrunk, G->hand[0], G->hand[1]);
    return 0;
}

/* each of his bones turns as the hero's does (after his limb was laid along the hero's) about where it hangs on the one before; the
   first goes where the hero's hips go, as much further or less as he is bigger or smaller */
static void as_hero(const Guest *G, const XbAnimSet *hero, const float (*hs)[16], float (*out)[16])
{
    const XbAnimSet *S = &G->c.c.set[0];
    float at[256][3], rot[256][9];
    for (int b = 0; b < S->bones && b < 256; b++) {
        const float *K = hs[G->map[b]], *j = &S->bind[b][12];
        float R[9] = { K[0], K[1], K[2], K[4], K[5], K[6], K[8], K[9], K[10] };
        if (G->cloth[b]) {                          /* half with the hips, half with the leg (or both) */
            for (int i = 0; i < 9; i++) {
                int e = i / 3 * 4 + i % 3;
                float r = hs[THIGH_R][e], l = hs[THIGH_L][e], leg = G->cloth[b] == 1 ? r : G->cloth[b] == 2 ? l : (r + l) * 0.5f;
                R[i] = R[i] * 0.45f + leg * 0.55f;
            }
            upright(R);
        }
        mul3(rot[b], G->turn[b], R);
        int p = S->parent[b];
        if (p < 0) {
            const float *h = &hero->bind[0][12], *H = hs[0];
            for (int k = 0; k < 3; k++) at[b][k] = j[k] + (h[0] * H[k] + h[1] * H[4 + k] + h[2] * H[8 + k] + H[12 + k] - h[k]) * G->size;
        } else {
            float d[3] = { j[0] - S->bind[p][12], j[1] - S->bind[p][13], j[2] - S->bind[p][14] };
            turn3(d, rot[p], d);
            for (int k = 0; k < 3; k++) at[b][k] = at[p][k] + d[k];
        }
        float o[3], *m = out[b];
        turn3(j, rot[b], o);
        for (int r = 0; r < 3; r++) { for (int k = 0; k < 3; k++) m[4 * r + k] = rot[b][3 * r + k]; m[4 * r + 3] = 0.0f; }
        for (int k = 0; k < 3; k++) m[12 + k] = at[b][k] - o[k];
        m[15] = 1.0f;
    }
}

GuestPose guest_step(Guest *G, const struct AnimFigure *f, const CharPose *q)
{
    GuestPose p = { 0 };
    const XbAnimSet *S = &G->c.c.set[0];
    const XbAnim *of[2] = { q->a, q->b };
    const float tick[2] = { q->ta, q->tb };
    int slot[2];
    float on[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        slot[i] = of[i] ? f->st[i].anim : -1;
        for (int k = 0; k < 2 && slot[i] >= 0; k++) if (G->was[k].slot == slot[i]) {
            on[i] = tick[i] - G->was[k].tick;
            if (on[i] < 0) on[i] = of[i]->end && on[i] < -0.5f * (float)of[i]->end ? on[i] + (float)of[i]->end : 0;   /* (round again; or begun anew) */
            break;
        }
    }
    int main = slot[1] >= 0;
    G->stood += on[main];
    for (int i = main; i >= 0; i--)                 /* (walking into a run: one step, at the new one's pace) */
        if (slot[i] >= 0 && slot[i] < GUEST_SLOTS && G->plan[slot[i]].kind == MOVE_GAIT) {
            G->phase += on[i] / (float)of[i]->end * G->plan[slot[i]].gait;
            G->phase -= floorf(G->phase);
            break;
        }
    for (int i = 0; i < 2; i++) {
        G->was[i].slot = slot[i];
        G->was[i].tick = tick[i];
        if (slot[i] < 0 || slot[i] >= GUEST_SLOTS || !G->plan[slot[i]].kind) continue;
        const GuestMove *m = &G->plan[slot[i]];
        const XbAnim *a = S->anim[m->slot];
        float end = (float)a->end, t = m->kind == MOVE_GAIT ? G->phase * end : m->kind == MOVE_STAND ? fmodf(G->stood, end) : guest_move_tick(m, S, tick[i]);
        if (i) { p.b = a; p.tb = t; } else { p.a = a; p.ta = t; }
    }
    return p;
}

/* pose b mixed into a, both as skinning matrices: each bone's turn, and where it hangs on the one before */
static void mix(const XbAnimSet *S, float (*a)[16], const float (*b)[16], float w)
{
    const float (*P[2])[16] = { (const float (*)[16])a, b };
    float at[2][256][3], rot[256][9], pos[256][3];
    for (int i = 0; i < S->bones; i++) {
        const float *j = &S->bind[i][12];
        int p = S->parent[i];
        float d[2][3], r[9];
        for (int s = 0; s < 2; s++) {
            const float *m = P[s][i];
            for (int k = 0; k < 3; k++) at[s][i][k] = j[0] * m[k] + j[1] * m[4 + k] + j[2] * m[8 + k] + m[12 + k];
        }
        for (int k = 0; k < 9; k++) { int e = k / 3 * 4 + k % 3; r[k] = a[i][e] * (1.0f - w) + b[i][e] * w; }
        upright(r);
        for (int s = 0; s < 2; s++) {
            if (p < 0) { memcpy(d[s], at[s][i], sizeof d[s]); continue; }
            float v[3];
            for (int k = 0; k < 3; k++) v[k] = at[s][i][k] - at[s][p][k];
            /* (into the parent's own directions: a turn's inverse is it turned over) */
            const float *m = P[s][p];
            for (int k = 0; k < 3; k++) d[s][k] = v[0] * m[4 * k] + v[1] * m[4 * k + 1] + v[2] * m[4 * k + 2];
        }
        float o[3];
        for (int k = 0; k < 3; k++) o[k] = d[0][k] * (1.0f - w) + d[1][k] * w;
        if (p >= 0) { turn3(o, rot[p], o); for (int k = 0; k < 3; k++) o[k] += pos[p][k]; }
        memcpy(pos[i], o, sizeof o);
        memcpy(rot[i], r, sizeof r);
        /* (a is read for the bones after this one only through at[] and its parent's matrix: written at the end) */
    }
    for (int i = 0; i < S->bones; i++) {
        float o[3], *m = a[i];
        turn3(&S->bind[i][12], rot[i], o);
        for (int r = 0; r < 3; r++) { for (int k = 0; k < 3; k++) m[4 * r + k] = rot[i][3 * r + k]; m[4 * r + 3] = 0.0f; }
        for (int k = 0; k < 3; k++) m[12 + k] = pos[i][k] - o[k];
        m[15] = 1.0f;
    }
}

void guest_pose(const Guest *G, const XbAnimSet *hero, const CharPose *q, const GuestPose *p, const float (*hs)[16], float (*out)[16])
{
    const XbAnimSet *S = &G->c.c.set[0];
    if (p->a && (p->b || !q->b)) xbanim_skin_blend(S, p->a, p->ta, p->b, p->tb, q->w, out);
    else if (!p->a && !p->b) as_hero(G, hero, hs, out);
    else {                                          /* one his own, the other the hero's */
        float h[HERO_BONES][16], o[256][16];   /* (Gimli has fewer) */
        xbanim_skin(hero, p->a ? q->b : q->a, p->a ? q->tb : q->ta, h);
        if (p->a) { xbanim_skin(S, p->a, p->ta, out); as_hero(G, hero, (const float (*)[16])h, o); }
        else { as_hero(G, hero, (const float (*)[16])h, out); xbanim_skin(S, p->b, p->tb, o); }
        mix(S, out, (const float (*)[16])o, q->w);
    }
    if (G->shrunk < 1.0f)
        for (int b = 0; b < S->bones; b++) for (int k = 0; k < 15; k++) out[b][k] *= G->shrunk;
}

/* ---- the extra hero's names for hero 4's moves ------------------------------------------------ */
#include "frontend/frontend.h"
#include "guest_names.inc"

/* is it one of hero 4's shop texts (a move's name or its description)? */
static int shop_text(uint32_t id)
{
    /* (and the names the game shows as a move is done, hero 4's being Aragorn's: hud_ability_string's first column) */
    static const uint16_t done[9] = { 610, 611, 616, 617, 622, 627, 612, 618, 626 };
    for (int i = 0; i < 9; i++) if (id == done[i]) return 1;
    for (int t = 0; t < SHOP_TABS; t++)
        for (int r = 0; r < SHOP_ROWS; r++) {
            const ShopEntry *e = &shop_table[3][t][r];
            if (e->ability == 40) break;
            if ((uint32_t)e->name == id || (uint32_t)e->text == id) return 1;
        }
    return 0;
}

const uint16_t *guest_rename(uint32_t id, const uint16_t *english)
{
    static uint16_t out[8][512];
    static int at;
    int who = heroes_playing();
    if (who < 0 || who >= EXTRA_HEROES || !english || !shop_text(id)) return NULL;
    char a[512];
    int n = 0;
    for (; english[n] && n < 511; n++) { if (english[n] > 126) return NULL; a[n] = (char)english[n]; }
    if (english[n]) return NULL;
    a[n] = 0;
    const Rename *list = names_of[who];
    int changed = 0;
    for (const Rename *r = list; r->from && !changed; r++)          /* the whole text */
        if (!strcmp(a, r->from)) { snprintf(a, sizeof a, "%s", r->to); changed = 2; }
    for (const Rename *r = list; r->from && changed != 2; r++) {    /* words in it */
        size_t lf = strlen(r->from), lt = strlen(r->to);
        for (char *p = strstr(a, r->from); p; p = strstr(p + lt, r->from)) {
            if (strlen(a) - lf + lt >= sizeof a) break;
            memmove(p + lt, p + lf, strlen(p + lf) + 1);
            memcpy(p, r->to, lt);
            changed = 1;
        }
    }
    if (!changed) return NULL;
    uint16_t *o = out[at++ & 7];
    for (n = 0; a[n]; n++) o[n] = (uint8_t)a[n];
    o[n] = 0;
    return o;
}
