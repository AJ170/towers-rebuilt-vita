/* Marks burnt into the ground (ClDecalManager): at most 16, dark pictures laid flat on the level where
 * a script puts them (SetDecal: what the catapults' stones and the bombs leave behind), there for a
 * while and then faded out.
 *
 * Replaces (Xbox; PS2 in brackets): initialize 0x4df10 [0x29eb50], addDecal 0x4e0d0 [0x29e970], tick
 * 0x4dfb0 [0x29e880], the alpha of 0x4e050. The drawing (world_gl.c) finds the ground under each. */
#ifndef LOTR_DECALS_H
#define LOTR_DECALS_H

#include <stdint.h>

#define DECAL_MAX 16

typedef struct {
    float size;                 /* +0x00: its side */
    float pos[3];               /* +0x04 */
    int32_t hold, fade;         /* +0x14, +0x18: ms as it is, ms of fading */
    int32_t slot;               /* +0x1c: which of the level's four pictures (0-3) */
    int32_t age;                /* +0x20: ms */
} Decal;

extern Decal decal[DECAL_MAX];
extern int decal_count;         /* 0x410490 */

void decals_reset(void);
int decal_add(float size, const float pos[3], int hold, int fade, int slot);   /* 0 = all 16 in use */
void decals_tick(int ms);

#endif
