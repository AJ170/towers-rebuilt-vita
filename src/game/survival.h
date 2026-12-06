/* Survival (the port's own; the idea is the community's Definitive Mod's): waves of enemies without end on the ground floor of the
 * tower of Orthanc (21ORTH1). The level's own enemies and spawners are used; its floors' scripts are kept from going on. Each wave is
 * bigger and tougher; after one the hero gets some health and arrows back. The best result is kept. Options, "Extras". */
#ifndef LOTR_SURVIVAL_H
#define LOTR_SURVIVAL_H

#include "world/object.h"

typedef struct {
    int on;                     /* the level that runs (or is about to) is a survival */
    int wave, kills, left;      /* left: of this wave, in the level and to come */
    float pause;                /* seconds until the next wave */
    float shown;                /* seconds the wave's number still stands in the middle */
    int best_wave, best_kills;  /* the record */
    int record;                 /* this time is the record */
    int back_to;                /* the screen it was started from */
    int mission;                /* the mission file as it was */
} Survival;
extern Survival survival;
extern const char *survival_wave_word;      /* "Wave " */

void survival_begin(int from_screen);       /* from the options: mission file 12 */
int  survival_quit(void);                   /* quitting: the screen to go to (0: no survival) */
void survival_level_start(void);            /* the level is loaded */
void survival_tick(float dt);               /* each frame of the level */
int  survival_stops(const char *name);      /* a trigger of the level's own story that must not go off */

extern float survival_test;                 /* tests: enemies fall by themselves after so many seconds (0: no) */

/* the record's file (the platform's) */
extern void (*survival_load)(int32_t v[2]);
extern void (*survival_save)(const int32_t v[2]);

#endif
