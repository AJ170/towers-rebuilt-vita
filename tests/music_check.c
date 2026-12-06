/* Self-check for the level music (src/game/world/music.c): NOT a comparison with the original
 * (the Xbox side needs XACT, see docs/verification.md) - it walks the deck through the cases
 * read from the Xbox code and checks what it should do then, on the real stream timing table.
 *
 *   music_check <path to the Xbox Default.xbe>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "world/music.h"
#include "world/sound.h"

/* a fake streaming bank with a clock: a stream plays for its timing length ("_L": for ever) */
#define NS 64
static struct { char name[96]; int on; int32_t level; int32_t until; } st[NS];
static int nst, bad;
static int32_t now;

static int f_play(const char *name)
{
    if (strstr(name, "NOSUCH")) return -1;
    if (nst >= NS) return -1;
    int h = nst++;
    snprintf(st[h].name, sizeof st[h].name, "%s", name);
    st[h].on = 1;
    st[h].level = 0;
    st[h].until = -1;
    for (int i = 0; i < music.ntiming; i++)
        if (!strncmp(music.timing[i].name, name, strlen(music.timing[i].name)) && !strstr(name, "_L"))
            st[h].until = now + music.timing[i].length;
    printf("  %6d ms  play %-22s -> %d\n", now, name, h);
    return h;
}
static void f_stop(int h) { if (h >= 0 && h < nst) { st[h].on = 0; printf("  %6d ms  stop %s\n", now, st[h].name); } }
static void f_level(int h, const int32_t l[5]) { if (h >= 0 && h < nst) st[h].level = l[0]; }
static int f_playing(int h) { return h >= 0 && h < nst && st[h].on && (st[h].until < 0 || now < st[h].until); }

static void run(int32_t ms)
{
    for (int32_t t = 0; t < ms; t += 16) {
        now += 16;
        sound.dt = 0.016f;
        sound.frame_ms = 16;
        sound_tick();
    }
}

static void run_until(int32_t t) { if (t > now) run(t - now); }

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) bad++;
}

static int find(const char *name)
{
    for (int i = nst - 1; i >= 0; i--) if (!strcmp(st[i].name, name)) return i;
    return -1;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: music_check <Default.xbe>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *x = malloc((size_t)len);
    if (!x || fread(x, 1, (size_t)len, f) != (size_t)len) { printf("read failed\n"); return 2; }
    fclose(f);
    sound_init();
    check(music_load_timing_xbe(x, (size_t)len) && music.ntiming == 61, "61 stream timings read");
    const SndTiming *w1 = NULL;
    for (int i = 0; i < music.ntiming; i++) if (!strcmp(music.timing[i].name, "01WEALT1")) w1 = &music.timing[i];
    check(w1 && w1->length == 77519 - 700 && w1->count == 1 && w1->times[0] == 71424 - 700 && w1->fades[0] == 4000,
          "01WEALT1: start 700 taken off (76819 ms, cue at 70724, 4000 ms crossfade)");
    music_out = (MusicOut){ f_play, f_stop, f_level, f_playing };

    /* track volumes wait for the bank */
    music_set_track_volume(0, 0.5f, 2.0f);
    check(music.track_target[0] == 1.0f && music.nqueue == 1, "a track volume before the bank is kept");
    music_bank_ready(1);
    check(music.track_target[0] == 0.5f && music.track_rate[0] == 2.0f && music.nqueue == 0, "...and applied when it is ready");
    run(400);
    check(music.track[0] == 0.5f, "the music track faded to 0.5");
    music_set_track_volume(3, 1.0f, 10.0f);
    run(200);

    /* nothing plays: at once, full volume */
    music_play("01 WEALT1", 1, 0, 1000);
    int32_t t0 = now;
    int m1 = find("01WEALT1"), a1 = find("01WEALT1_AMBIENT");
    check(m1 >= 0 && a1 >= 0 && music.deck[0].cur.volume == 1.0f && music.deck[0].cur.timing == w1,
          "01WEALT1 and its ambience start at once, full volume, with its timing");
    run(16);
    check(st[m1].level == -390, "level at full volume (from the next frame): 0 dB less the stream cut (530 - 140)");
    run_until(t0 + 2000);

    /* at the next cue: waits */
    music_play("01WEALT2", 2, 0, 0);
    check(music.deck[0].cur.queued && find("01WEALT2") < 0, "01WEALT2 waits for 01WEALT1's cue");
    run_until(t0 + 70724 - 32);
    check(find("01WEALT2") < 0, "...not yet just before the cue (70.724 s)");
    run_until(t0 + 70724 + 16);
    int m2 = find("01WEALT2");
    check(m2 >= 0 && music.deck[0].promote && music.deck[0].cur.fade_ms == 4000, "...starts at the cue, 01WEALT1 fades out over 4 s");
    run(2000);
    check(music.deck[0].cur.volume > 0.4f && music.deck[0].cur.volume < 0.6f, "half way through the crossfade, the old one is at half volume");
    run(2200);
    check(!st[m1].on && !st[a1].on && !strcmp(music.deck[0].cur.name, "01WEALT2") && music.deck[0].next.music_off,
          "after 4 s the old one has stopped and 01WEALT2 is the current stream");

    /* the same stream again: its next part */
    music_play("01wealt2", 1, 0, 500);
    check(find("01WEALT2_1") >= 0 && music.deck[0].next.part == 1, "asking for 01WEALT2 again plays 01WEALT2_1");
    /* both busy: the request waits and the fades hurry */
    music_play("01WEALT3", 1, 1, 3000);
    check(music.deck[0].pending && !strcmp(music.deck[0].pending_name, "01WEALT3"), "a third request waits");
    run(600);
    check(find("01WEALT3_L") >= 0 && find("01WEALT3_AMBIENT_L") >= 0, "...and starts (the _L forms) once the crossfade is done");
    run(4000);

    /* a stream that is not in the bank */
    music_play("NOSUCH", 1, 0, 100);
    run(1000);
    check(!strcmp(music.deck[0].cur.name, "NOSUCH") && music.deck[0].cur.music_off, "a missing stream: nothing plays, the deck is free");

    /* the end */
    music_end();
    int on = 0;
    for (int i = 0; i < nst; i++) on += st[i].on;
    check(on == 0, "endStreams stops everything");

    /* one-shots on the second deck (the death music below turns them off) */
    music_init();
    music_bank_ready(1);
    music_oneshot("vo_test", NULL, 0.0f, 1, NULL, 0);
    int v1 = find("VO_TEST");
    check(v1 >= 0 && find("VO_TEST_AMBIENT") < 0 && music_oneshot_playing(), "a voice one-shot: its stream only, the voice-over flag set");
    run(16);
    check(st[v1].level == 0, "...its level left to the bank (the Xbox sets none for flat speech)");
    music_oneshot("vo_second", NULL, 0.0f, 1, NULL, 0);
    check(find("VO_SECOND") < 0, "a second voice one-shot waits its turn (not played)");
    st[v1].until = now;                    /* it ends */
    run(16);
    check(!music_oneshot_playing() && music.deck[1].cur.music_off, "when it ends the flag goes and the deck is free");
    float at[4] = { sound.player_pos[0] + 30.0f, sound.player_pos[1], sound.player_pos[2], 1.0f };
    music_oneshot("thud", at, 10.0f, 0, NULL, 0);
    int p1 = find("THUD");
    check(p1 >= 0 && find("THUD_AMBIENT") >= 0, "a placed effect one-shot (and its ambience, if the bank has one)");
    run(16);
    check(st[p1].level < -390 && st[p1].level > -6400, "...quieter by its distance (30 units, dropoff 10)");
    music_init();                          /* before the bank: the play waits */
    music_oneshot("early", NULL, 0.0f, 0, NULL, 0);
    check(find("EARLY") < 0 && music.nwaiting == 1, "a one-shot before the bank is loaded waits");
    music_bank_ready(1);
    check(find("EARLY") >= 0 && music.deck[1].cur.music == find("EARLY"), "...and starts with the bank; the deck knows it (the Xbox's handle is the cue's number)");
    music_end();
    music_init();
    music_play("early two", 1, 1, 250);    /* the level's first music, asked for by its first scripts */
    music_play("early three", 1, 1, 250);
    music_bank_ready(1);
    int e2 = find("EARLYTWO_L"), e3 = find("EARLYTHREE_L");
    check(e2 >= 0 && e3 >= 0 && st[e2].on && st[e3].on && st[e3].level <= -6400 + 140 - 530, "two asked for before the bank: both start, the second at nothing");
    run(1000);
    check(!st[e2].on && st[e3].on && st[e3].level == -390, "...and they cross over");
    music_end();
    music_init();
    music_play("early four", 1, 1, 250);
    music_end();
    music_bank_ready(1);
    check(find("EARLYFOUR_L") < 0, "stopped while it waited: it does not start");

    /* the death music */
    music_play_death();
    check(find("EYE_L") >= 0 && sound.game_off, "playDeathStream: EYE_L, the game's sounds off");
    music_play("01WEALT1", 1, 0, 100);
    check(strcmp(st[nst - 1].name, "01WEALT1") != 0, "...and nothing else starts after it");
    printf("music_check: %d failed\n", bad);
    free(x);
    return bad != 0;
}
