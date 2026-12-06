/* The level heap: ClMemory's per-level part (PS2 0x170890 reset / 0x1705a0 allocate, Xbox
 * 0xe6ae0 "INFO: {vHeap reset}").
 *
 * The original never frees a level's objects one by one: operator delete (PS2 __dl__FPv
 * 0x1703a0) is an empty function, and new takes from one bump heap. Leaving a level
 * (ClGameModePlay::exit, PS2 0x165c40 / Xbox 0x7b6b0) clears the managers' tables
 * (CYoGameData::ResetAll 0x1104b0 / 0xf2a60) and then resets that heap (ClMemory::reset), which
 * drops everything the level allocated at once: the objects, the anim / brain machines and their
 * states, rules and transitions, the characters' blocks and brains, the controllers and figures.
 *
 * The port does the same with a list instead of one block (so the Vita does not have to set
 * aside the largest level's memory up front): level_alloc records every allocation, and
 * level_heap_reset frees them all. Nothing a level holds may be freed any other way (there is
 * level_heap_free for the tests that tear one object down early).
 */
#ifndef LOTR_LEVEL_HEAP_H
#define LOTR_LEVEL_HEAP_H

#include <stddef.h>

void *level_alloc(size_t bytes);            /* zero-filled, recorded; aborts on failure */
void  level_heap_free(void *p);             /* one allocation back early (NULL is ignored) */
void  level_heap_reset(void);               /* ClMemory::reset: every allocation freed */

typedef struct {
    size_t bytes;       /* in use now (what the level asked for, without the list's headers) */
    size_t blocks;      /* allocations in use now */
    size_t peak_bytes;  /* the most in use since the program started */
    size_t resets;      /* level_heap_reset calls */
} LevelHeapStats;
LevelHeapStats level_heap_stats(void);

#endif
