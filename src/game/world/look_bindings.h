/* The script commands that only change how the level looks (look_bindings.c), and the state they set
 * that has no other home. */
#ifndef LOTR_LOOK_BINDINGS_H
#define LOTR_LOOK_BINDINGS_H

#include "object.h"

/* the shiny floor (CYoGameData +0x480d / +0x4810, "GRAPHICS/Floor reflections"): while on, the level's
 * characters and what they carry are drawn upside down under the floor at this height, before the
 * level, whose floor is see-through there (the Xbox's 0xf12e0) */
typedef struct { int on; float height; } FloorReflection;
extern FloorReflection floor_reflection;

/* what the services ask the drawing for this frame: heat hazes (0x200b0: at most 10) and light glows (0x23820:
 * at most 10). Emptied when the next frame of the game begins; a paused game keeps its last ones. */
#define LOOK_LIST 10
typedef struct { float pos[3], v[5]; } LookHaze;            /* base width, top width, height, columns, rows */
typedef struct { const Obj *obj; float pos[3], size; int perspective; } LookGlow;
extern LookHaze look_haze[LOOK_LIST];
extern LookGlow look_glow[LOOK_LIST];
extern int look_hazes, look_glows;
void look_add_haze(const float pos[3], const uint32_t v[5]);                  /* fx_hooks.heat_haze */
void look_add_glow(const void *light, const uint32_t v[5], uint8_t flag);     /* fx_hooks.light_glow */
void look_frame_start(void);

void look_level_start(void);            /* nothing of it left from the last level */
void look_bindings_install(void);

#endif
