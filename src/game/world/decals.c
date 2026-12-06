/* Marks on the ground: see decals.h. */
#include "decals.h"

Decal decal[DECAL_MAX];
int decal_count;

void decals_reset(void) { decal_count = 0; }

int decal_add(float size, const float pos[3], int hold, int fade, int slot)
{
    if (decal_count == DECAL_MAX) return 0;
    decal[decal_count++] = (Decal){ size, { pos[0], pos[1], pos[2] }, hold, fade, slot, 0 };
    return 1;
}

void decals_tick(int ms)
{
    for (int i = 0; i < decal_count;) {     /* one past its time: the last one moves into its place */
        decal[i].age += ms;
        if (decal[i].hold + decal[i].fade < decal[i].age) decal[i] = decal[--decal_count];
        else i++;
    }
}
