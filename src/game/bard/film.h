/* The films (FMV) and the scripts' cinematic objects.
 *
 * Films: ClFMV::playModal (Xbox 0xe8b70, Bink; PS2 0x26a740, MPEG-2) as a per-frame state
 * machine: the film's sound cues (setupSoundTrans 0xe8b30, the table at 0x17c730), skipping
 * (a press of Start or A, when the film may be skipped), the subtitles, and the game's sound
 * held while it plays. Which film: the front end picks the menu, attract and level films
 * (src/game/frontend: fe_level_intro_film / outro, the level select's films); the level's
 * scripts ask for mid-game films with PlayFMV (binding 216, 0xac900 -> playMidGameFmv 0x7c1a0),
 * which ClGameModePlay plays between frames (0x7c9f5). A film seen before may be skipped,
 * one seen for the first time not (gcfg_fmv_played). The decoding and the picture are the
 * platform's (plat_movie_*, the Vita's sceAvPlayer on the MP4s tools/formats/video.py makes).
 *
 * ClCinematicObj (record type 16, PS2 0x241eb0-0x242430): the cinematic, its assets and its
 * subtitles, started by the scripts' CinematicPlay (173), CinematicStop (300) and
 * CinematicPreload (301); when it ends the object gets message 0x10 (cinematicEnded).
 */
#ifndef LOTR_BARD_FILM_H
#define LOTR_BARD_FILM_H

#include <stdint.h>

struct Obj;

/* the platform's film player (src/platform/platform.h on the Vita branch; PC stubs in
 * src/platform/pc/movie_pc.c) */
int      plat_movie_open(const char *rel_path);   /* e.g. "video/wea1_2.mp4"; 0 = playing */
int      plat_movie_update(void);                 /* once a frame: 2 a new picture, 1 playing, 0 ended / none */
unsigned plat_movie_texture(int *w, int *h);      /* GL texture of the latest picture; 0 = none yet */
uint64_t plat_movie_time_ms(void);                /* where the video is */
void     plat_movie_close(void);

enum { FILM_SKIP_ANY = 0, FILM_NO_SKIP = 1, FILM_SKIP_START = 2 };

typedef struct BardFilm {
    int playing;
    int skip;               /* FILM_ */
    int cue;                /* the film's sound cues (index in the table, -1: none) */
    float time, last;       /* seconds into the film, at the last frame */
    int first;              /* no time passes on the first frame */
    void *subtitle;         /* ClSubtitleAsset (its +0x18 / +0x1c reset at the start) */
    int held_sound;         /* the game's sound was running and is held */
} BardFilm;

typedef struct FilmHooks {
    int (*sound_held)(void);                    /* 0xdffd0 */
    void (*hold_sound)(int hold);               /* 0xdffe0 */
    void (*sfx)(int id, float volume);          /* forceSfx 0xc3680 (volume x 0xc3170's) */
    void (*subtitle)(void *subtitle, float seconds);   /* 0xdb950 */
    /* ClGameModePlay around a mid-game film: 0xc3030 / 0xc3070 before, 0xc30a0 / 0xc35c0
     * after (the music and the level's sounds) */
    void (*level_sound)(int playing);
    /* afterwards, the object that asked: 0xc7100(object, 1) */
    void (*mid_game_done)(struct Obj *o);
} FilmHooks;

extern FilmHooks film_hooks;

/* the film's file for the platform: "video/<name lower case>.mp4" (Xbox "d:\FMV\<name>.bik") */
void bard_film_path(char *out, int size, const char *name);
int bard_film_open(BardFilm *f, const char *name, int skip, void *subtitle);   /* 0 = no film */
/* one frame: dt the frame's seconds, skip a press of Start / A this frame. Returns 1 while
 * the film plays, 0 when it ended or was skipped (closed then). */
int bard_film_frame(BardFilm *f, float dt, int skip_pressed);
void bard_film_close(BardFilm *f);

/* the level's mid-game film (ClGameModePlay +0x435f90 name, +0x435fb4 the object) */
extern char bard_mid_film[0x24];
extern struct Obj *bard_mid_film_obj;
void bard_film_request(const char *name, struct Obj *o);   /* playMidGameFmv 0x7c1a0 */
/* ClGameModePlay's part (0x7c9f5): when one is asked for, starts it (skippable when seen
 * before) on f; 1 when it started. bard_film_mid_game_end() after the last frame. */
int bard_film_mid_game_start(BardFilm *f);
void bard_film_mid_game_end(void);

/* ---- ClCinematicObj ---------------------------------------------------------------------- */
typedef struct BardCine {
    struct Obj *obj;            /* the script object */
    const uint8_t *brx;         /* +0x170 the cinematic (its asset +0x0c) */
    const uint8_t *assets;      /* +0x174 */
    int32_t asset_count;        /* +0x178 */
    void *subtitle[3];          /* +0x17c the subtitles (English / language 1 / 2) */
    struct Obj *linked;         /* +0x188 CinematicPlay's ninth argument */
    int32_t in_kind, out_kind;  /* +0x18c / +0x190: 0 "Cut", 1 "Lerp" (the camera blend) */
    float in_time, out_time;    /* +0x194 / +0x198 */
} BardCine;

typedef struct BardCineParams {
    uint8_t flags;              /* bit 0 exclusive, 1 the others keep running, 2 hide */
    struct Obj *linked;
    const char *in, *out;       /* "Cut" / "Lerp" (any case) */
    float in_time, out_time;
} BardCineParams;

extern int bard_language_level;     /* ClConfiguration::getLanguageLevel (the subtitles) */
void bard_cine_play(BardCine *c, const BardCineParams *p);   /* cinematicPlay */
void bard_cine_stop(BardCine *c);
void bard_cine_preload(BardCine *c, int wait);
void bard_cine_ended(BardCine *c);                           /* message 0x10 to itself */
/* the scripts' commands (lua_lib 173 CinematicPlay, 300 CinematicStop, 301 CinematicPreload,
 * 216 PlayFMV); cine_of gives a script object's cinematic (NULL: not one) */
extern BardCine *(*bard_cine_of)(struct Obj *o);
extern int (*bard_player_alive)(void);   /* the player actor's vtable +0xa4 */
void bard_bindings_install(void);

#endif
