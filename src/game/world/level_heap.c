/* The level heap - see level_heap.h. */
#include "level_heap.h"

#include <stdint.h>

#include "platform.h"

/* each allocation's header: the list links and its size, padded so that what follows keeps the
 * strictest alignment malloc gives */
typedef union LevelBlock {
    struct { union LevelBlock *next, *prev; size_t size; } h;
    long double align_ld;
    void *align_p;
    uint64_t align_u64;
} LevelBlock;

static LevelBlock *head;
static LevelHeapStats stats;

void *level_alloc(size_t bytes)
{
    LevelBlock *b = plat_alloc(sizeof *b + (bytes ? bytes : 1));   /* zero-filled */
    b->h.size = bytes;
    b->h.next = head;
    if (head) head->h.prev = b;
    head = b;
    stats.bytes += bytes;
    stats.blocks++;
    if (stats.bytes > stats.peak_bytes) stats.peak_bytes = stats.bytes;
    return b + 1;
}

void level_heap_free(void *p)
{
    if (!p) return;
    LevelBlock *b = (LevelBlock *)p - 1;
    if (b->h.prev) b->h.prev->h.next = b->h.next;
    else head = b->h.next;
    if (b->h.next) b->h.next->h.prev = b->h.prev;
    stats.bytes -= b->h.size;
    stats.blocks--;
    plat_free(b);
}

void level_heap_reset(void)
{
    for (LevelBlock *b = head, *n; b; b = n) {
        n = b->h.next;
        plat_free(b);
    }
    head = NULL;
    stats.bytes = 0;
    stats.blocks = 0;
    stats.resets++;
}

LevelHeapStats level_heap_stats(void) { return stats; }
