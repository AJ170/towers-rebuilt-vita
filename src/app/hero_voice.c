/* The extra heroes' voices (the port's own code; which sounds, pitches and lengths: the "more characters" mod of TooTawersRecomp,
 * github.com/Gumpolas/TooTawersRecomp, its heroes.c "the guests' voices").
 *
 * The game plays the hero's voice by sound id: Aragorn's (and so Isildur's and an extra hero's, who plays on his moves) 1, 3, 4, 6
 * (efforts), 7, 8, 10 (struck), 11 (the death cry) and 12 (the last breath); Gimli's 265 .. 273 (Frodo plays on his moves). For an
 * extra hero each of those starts another wave instead: one of the level's own bank where it holds the voice wanted (Gimli's for
 * Gandalf, Legolas's for Frodo and Elrond), else one borrowed from the bank of a level that does (Lurtz's from Amon Hen, the
 * Uruk-hai's from the Deeping Wall), at a pitch of his own. On the character select the same: his line is one of the three
 * heroes', pitched, or a borrowed growl. */
#include "hero_voice.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../game/world/heroes.h"
#include "../game/world/sound.h"
#include "../platform/platform.h"

#define VOX_N 9
static const int ara_ids[VOX_N] = { 1, 3, 4, 6, 7, 8, 10, 11, 12 };
static const int gim_ids[VOX_N] = { 265, 266, 267, 271, 268, 269, 273, 272, -1 };   /* (the same places; he has no last breath) */

typedef struct { const char *bank; int id; float pitch, longest; } Src;    /* bank NULL: the bank loaded; pitch: the rate's factor */
typedef struct { Src v[VOX_N]; Src select; } Voice;
#define TOP "17TOP1"
#define AMON "13AMON1"
#define LEGOLAS { { TOP, 278, 1.0f, 1.5f }, { TOP, 279, 1.0f, 1.5f }, { TOP, 280, 1.0f, 1.5f }, { TOP, 284, 1.0f, 1.5f }, \
                  { TOP, 281, 1.0f, 1.5f }, { TOP, 282, 1.0f, 1.5f }, { TOP, 283, 1.0f, 1.5f }, { TOP, 285, 1.0f, 1.5f }, \
                  { TOP, 282, 0.92f, 1.5f } }
static const Voice voices[EXTRA_HEROES] = {
    /* Boromir: Aragorn's, deeper */
    { { { NULL, 1, 0.90f, 0 }, { NULL, 3, 0.90f, 0 }, { NULL, 4, 0.90f, 0 }, { NULL, 6, 0.90f, 0 }, { NULL, 7, 0.90f, 0 },
        { NULL, 8, 0.90f, 0 }, { NULL, 10, 0.90f, 0 }, { NULL, 11, 0.90f, 0 }, { NULL, 12, 0.90f, 0 } },
      { NULL, 2729, 0.90f, 0 } },
    /* Gandalf: Gimli's, a little deeper */
    { { { TOP, 265, 0.93f, 1.5f }, { TOP, 266, 0.93f, 1.5f }, { TOP, 267, 0.93f, 1.5f }, { TOP, 271, 0.93f, 1.5f },
        { TOP, 268, 0.93f, 1.5f }, { TOP, 269, 0.93f, 1.5f }, { TOP, 273, 0.93f, 1.5f }, { TOP, 272, 0.93f, 1.5f },
        { TOP, 269, 0.86f, 1.5f } },
      { NULL, 2731, 0.93f, 0 } },
    /* Frodo: Legolas's */
    { LEGOLAS, { NULL, 2733, 1.0f, 0 } },
    /* Lurtz: his own (Amon Hen) */
    { { { AMON, 1606, 1.0f, 1.3f }, { AMON, 1607, 1.0f, 1.3f }, { AMON, 1608, 1.0f, 1.3f }, { AMON, 1609, 1.0f, 1.3f },
        { AMON, 1610, 1.0f, 1.2f }, { AMON, 1611, 1.0f, 1.2f }, { AMON, 1612, 1.0f, 1.2f }, { AMON, 1614, 1.0f, 1.6f },
        { AMON, 1613, 1.0f, 1.6f } },
      { AMON, 1606, 1.0f, 1.8f } },
    /* Elrond: Legolas's */
    { LEGOLAS, { NULL, 2733, 1.0f, 0 } },
    /* the Uruk-hai berserker: the Uruk-hai's (the Deeping Wall's) */
    { { { TOP, 826, 1.0f, 1.3f }, { TOP, 827, 1.0f, 1.3f }, { TOP, 826, 1.08f, 1.3f }, { TOP, 827, 1.08f, 1.3f },
        { TOP, 811, 1.0f, 1.0f }, { TOP, 812, 1.0f, 1.0f }, { TOP, 834, 1.0f, 1.0f }, { TOP, 814, 1.0f, 1.6f },
        { TOP, 817, 1.0f, 1.8f } },
      { TOP, 826, 1.0f, 2.2f } },
    /* Sauron: Lurtz's, far deeper */
    { { { AMON, 1606, 0.78f, 1.4f }, { AMON, 1607, 0.78f, 1.4f }, { AMON, 1608, 0.78f, 1.4f }, { AMON, 1609, 0.78f, 1.4f },
        { AMON, 1610, 0.78f, 1.3f }, { AMON, 1611, 0.78f, 1.3f }, { AMON, 1612, 0.78f, 1.3f }, { AMON, 1614, 0.75f, 1.8f },
        { AMON, 1613, 0.72f, 1.8f } },
      { AMON, 1608, 0.72f, 2.2f } },
};

/* what is swapped now: the ids listened for, the wave each starts (-1: the bank's own of `as`) and the pitch added, in octaves */
#define SWAP_N (VOX_N + 1)
static struct { int id, as, wave; float pitch; } swap[SWAP_N];
static int nswap;
#define LINE_ID 0x7f000000      /* the id the select's borrowed line is asked by (no bank has it) */
static int line_wave[EXTRA_HEROES];

/* a sound id's place in a level's table (xbox/SOUND/<bank>.tbl: 0xdeadbeef, n, n x {id, ..}); -1 none */
static void bank_places(const char *bank, const int *id, int n, int *place)
{
    char p[64];
    size_t len = 0;
    for (int i = 0; i < n; i++) place[i] = -1;
    snprintf(p, sizeof p, "xbox/SOUND/%s.tbl", bank);
    uint8_t *t = plat_file_load(p, &len);
    uint32_t magic = 0, count = 0;
    if (t && len >= 8) { memcpy(&magic, t, 4); memcpy(&count, t + 4, 4); }
    if (magic == 0xdeadbeefu && 8 + 8ull * count <= len)
        for (uint32_t k = 0; k < count; k++) {
            int32_t v;
            memcpy(&v, t + 8 + 8 * k, 4);
            for (int i = 0; i < n; i++) if (id[i] == v && place[i] < 0) place[i] = (int)k;
        }
    plat_free(t);
}

static int swapped(int id, float *pitch)
{
    if (id >= LINE_ID) return id - LINE_ID;
    for (int i = 0; i < nswap; i++)
        if (swap[i].id == id) {
            *pitch += swap[i].pitch;
            return swap[i].wave >= 0 ? swap[i].wave : sound_bank_find(swap[i].as);
        }
    return -1;
}

static float octaves(float factor) { return factor > 0.0f ? log2f(factor) : 0.0f; }

void hero_voice_bank(int level)
{
    int k = level ? heroes_playing() : -1;
    nswap = 0;
    for (int i = 0; i < EXTRA_HEROES; i++) line_wave[i] = -1;
    sound_swap = swapped;
    if (k < 0 || k >= EXTRA_HEROES) return;
    const int *ids = heroes_variant() == 3 ? gim_ids : ara_ids;
    const Voice *v = &voices[k];
    int want[VOX_N], at[VOX_N], nwant = 0;
    float longest[VOX_N];
    const char *bank = NULL;
    for (int i = 0; i < VOX_N; i++) {
        if (ids[i] < 0) continue;
        swap[nswap].id = ids[i];
        swap[nswap].as = v->v[i].id;
        swap[nswap].wave = -1;
        swap[nswap].pitch = octaves(v->v[i].pitch);
        if (v->v[i].bank && sound_bank_find(v->v[i].id) < 0) {      /* not in this level's bank: borrowed */
            bank = v->v[i].bank;
            want[nwant] = v->v[i].id; longest[nwant] = v->v[i].longest; at[nwant++] = nswap;
        }
        nswap++;
    }
    if (nwant) {
        int place[VOX_N], wave[VOX_N];
        bank_places(bank, want, nwant, place);
        int got = plat_sfx_borrow(bank, place, longest, nwant, wave);
        for (int i = 0; i < nwant; i++) {
            swap[at[i]].wave = wave[i];
            if (wave[i] < 0) swap[at[i]].id = -2;                     /* not to be had: the hero's own sound stays */
        }
        plat_log(PLAT_LOG_INFO, "hero voice: %d of %d waves from %s", got, nwant, bank);
    }
}

int hero_voice_line(int k, int chosen, float *pitch)
{
    if (k < 0 || k >= EXTRA_HEROES) return -1;
    const Src *s = &voices[k].select;
    *pitch = octaves(s->pitch);
    if (!s->bank) return chosen ? s->id : s->id - 1;                  /* one of the three heroes' two lines (2728 .. 2733) */
    if (!chosen) return -1;                                           /* (a growl: once, as he is chosen) */
    if (line_wave[k] < 0) {
        int place = -1;
        bank_places(s->bank, &s->id, 1, &place);
        plat_sfx_borrow(s->bank, &place, &s->longest, 1, &line_wave[k]);
        if (line_wave[k] < 0) line_wave[k] = -2;
    }
    return line_wave[k] >= 0 ? LINE_ID + line_wave[k] : -1;
}
