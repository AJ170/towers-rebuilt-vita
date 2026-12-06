/* Guarded heap for PC debug builds (cmake -DLOTR_GUARD_HEAP=ON; Windows only).

   Linked with -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free: every malloc / calloc /
   realloc / free made by the port's own code (game, platform, tests) comes here.
   - each allocation gets its own pages, its end against an inaccessible page (overruns fault);
   - free makes the pages inaccessible and they are never handed out again (any use after a free
     faults at once, at the instruction that does it);
   - a fault inside the guarded range is reported with the block's size and the code addresses
     that allocated and freed it (addr2line -e <exe> -f <address>).
   Memory from elsewhere (the C library's own strdup, SDL, drivers) goes to the real functions. */
#ifdef _WIN32
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void  __real_free(void *);

#define PAGE 4096u
#define ARENA_BYTES ((uint64_t)512 << 30)    /* 512 GB of address space, never reused */
#define META_MAX (64u << 20)                 /* 64 M allocations */

typedef struct { uintptr_t start; uint32_t pages; uint32_t size; void *alloc_ra; void *free_ra; uint32_t seq; uint32_t freed; } Meta;

static uint8_t *arena;
static volatile LONG64 arena_next;            /* bytes used */
static Meta *meta;
static volatile LONG meta_count;
static SRWLOCK lock = SRWLOCK_INIT;
static uintptr_t image_base;
static int ready;

/* the allocation whose pages hold address a (blocks are in address order) */
static Meta *meta_find(uintptr_t a)
{
    LONG n = meta_count, lo = 0, hi = n - 1;
    while (lo <= hi) {
        LONG mid = (lo + hi) / 2;
        Meta *m = &meta[mid];
        if (a < m->start) hi = mid - 1;
        else if (a >= m->start + (uintptr_t)m->pages * PAGE) lo = mid + 1;
        else return m;
    }
    return NULL;
}

static LONG CALLBACK on_fault(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t a = (uintptr_t)e->ExceptionRecord->ExceptionInformation[1];
    uintptr_t ip = (uintptr_t)e->ExceptionRecord->ExceptionAddress;
    int wr = (int)e->ExceptionRecord->ExceptionInformation[0];
    fprintf(stderr, "GUARD HEAP: %s fault at %p, code %p (exe offset 0x%llx, addr2line address 0x%llx)\n",
            wr == 1 ? "write" : wr == 8 ? "execute" : "read", (void *)a, (void *)ip,
            (unsigned long long)(ip - image_base), (unsigned long long)(ip - image_base + 0x140000000ull));
    if (arena && a >= (uintptr_t)arena && a < (uintptr_t)arena + ARENA_BYTES) {
        Meta *m = meta_find(a);
        if (m) {
            uintptr_t data = m->start + (uintptr_t)m->pages * PAGE - PAGE - ((m->size + 15u) & ~15u);
            fprintf(stderr, "GUARD HEAP: block #%u of %u bytes at %p (offset %lld), %s; allocated by 0x%llx, freed by 0x%llx "
                    "(addr2line addresses)\n", m->seq, m->size, (void *)data, (long long)(a - data),
                    m->freed ? "FREED (use after free)" : a >= data + m->size ? "past its end (overrun)" : "before its start",
                    (unsigned long long)((uintptr_t)m->alloc_ra - image_base + 0x140000000ull),
                    (unsigned long long)(m->free_ra ? (uintptr_t)m->free_ra - image_base + 0x140000000ull : 0));
        } else fprintf(stderr, "GUARD HEAP: inside the guarded range, no block (between blocks)\n");
    }
    void *fr[48];
    USHORT nf = RtlCaptureStackBackTrace(0, 48, fr, NULL);
    fprintf(stderr, "GUARD HEAP: stack (addr2line addresses):");
    for (USHORT i = 0; i < nf; i++) {
        uintptr_t f = (uintptr_t)fr[i];
        if (f >= image_base && f < image_base + 0x4000000) fprintf(stderr, " 0x%llx", (unsigned long long)(f - image_base + 0x140000000ull));
    }
    fprintf(stderr, "\n");
    fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void init(void)
{
    if (ready) return;
    AcquireSRWLockExclusive(&lock);
    if (!ready) {
        arena = VirtualAlloc(NULL, ARENA_BYTES, MEM_RESERVE, PAGE_NOACCESS);
        meta = VirtualAlloc(NULL, (SIZE_T)META_MAX * sizeof(Meta), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        image_base = (uintptr_t)GetModuleHandleA(NULL);
        if (!arena || !meta) { fprintf(stderr, "GUARD HEAP: cannot reserve the arena\n"); abort(); }
        AddVectoredExceptionHandler(1, on_fault);
        ready = 1;
        fprintf(stderr, "GUARD HEAP: on (every allocation on its own pages, freed pages never reused)\n");
    }
    ReleaseSRWLockExclusive(&lock);
}

static int ours(const void *p)
{
    return arena && (const uint8_t *)p >= arena && (const uint8_t *)p < arena + ARENA_BYTES;
}

static void *guard_alloc(size_t n, void *ra)
{
    init();
    if (n > 0xF0000000u) return NULL;
    size_t body = (n + 15u) & ~(size_t)15u;
    uint32_t pages = (uint32_t)((body + PAGE - 1) / PAGE) + 1;   /* + the guard page after it */
    AcquireSRWLockExclusive(&lock);
    LONG64 off = arena_next;
    arena_next += (LONG64)pages * PAGE;
    LONG k = meta_count;
    if ((uint64_t)arena_next > ARENA_BYTES || (uint32_t)k >= META_MAX) {
        ReleaseSRWLockExclusive(&lock);
        fprintf(stderr, "GUARD HEAP: arena full\n");
        abort();
    }
    Meta *m = &meta[k];
    m->start = (uintptr_t)arena + (uintptr_t)off;
    m->pages = pages;
    m->size = (uint32_t)n;
    m->alloc_ra = ra;
    m->free_ra = NULL;
    m->seq = (uint32_t)k;
    m->freed = 0;
    meta_count = k + 1;
    ReleaseSRWLockExclusive(&lock);
    uint8_t *base = arena + off;
    if (!VirtualAlloc(base, (SIZE_T)(pages - 1) * PAGE, MEM_COMMIT, PAGE_READWRITE)) {
        fprintf(stderr, "GUARD HEAP: out of memory (%zu bytes)\n", n);
        return NULL;
    }
    uint8_t *data = base + (size_t)(pages - 1) * PAGE - body;
    if (body > n) memset(data + n, 0xAB, body - n);   /* fresh pages are zero; the pad is checked at free */
    return data;
}

static Meta *meta_of(void *p)
{
    AcquireSRWLockShared(&lock);
    Meta *m = meta_find((uintptr_t)p);
    ReleaseSRWLockShared(&lock);
    return m;
}

static void guard_free(void *p, void *ra)
{
    Meta *m = meta_of(p);
    if (!m) { fprintf(stderr, "GUARD HEAP: free of %p: not a block start\n", p); abort(); }
    if (m->freed) {
        fprintf(stderr, "GUARD HEAP: double free of block #%u (%u bytes), freed again by 0x%llx, first by 0x%llx\n", m->seq,
                m->size, (unsigned long long)((uintptr_t)ra - image_base + 0x140000000ull),
                (unsigned long long)((uintptr_t)m->free_ra - image_base + 0x140000000ull));
        abort();
    }
    size_t body = (m->size + 15u) & ~(size_t)15u;
    uint8_t *data = (uint8_t *)m->start + (size_t)(m->pages - 1) * PAGE - body;
    for (size_t i = m->size; i < body; i++)
        if (data[i] != 0xAB) {
            fprintf(stderr, "GUARD HEAP: block #%u (%u bytes, allocated by 0x%llx) was written past its end\n", m->seq,
                    m->size, (unsigned long long)((uintptr_t)m->alloc_ra - image_base + 0x140000000ull));
            break;
        }
    m->free_ra = ra;
    m->freed = 1;
    VirtualFree((void *)m->start, (SIZE_T)(m->pages - 1) * PAGE, MEM_DECOMMIT);
}

void *__wrap_malloc(size_t n) { return guard_alloc(n, __builtin_return_address(0)); }

void *__wrap_calloc(size_t a, size_t b)
{
    if (b && a > (size_t)-1 / b) return NULL;
    return guard_alloc(a * b, __builtin_return_address(0));   /* fresh pages are zero */
}

void __wrap_free(void *p)
{
    if (!p) return;
    if (!ours(p)) { __real_free(p); return; }
    guard_free(p, __builtin_return_address(0));
}

void *__wrap_realloc(void *p, size_t n)
{
    void *ra = __builtin_return_address(0);
    if (!p) return guard_alloc(n, ra);
    if (!ours(p)) return __real_realloc(p, n);
    Meta *m = meta_of(p);
    if (!m || m->freed) { fprintf(stderr, "GUARD HEAP: realloc of a freed / unknown block %p\n", p); abort(); }
    void *q = guard_alloc(n, ra);
    if (!q) return NULL;
    memcpy(q, p, m->size < n ? m->size : n);
    guard_free(p, ra);
    return q;
}
#endif
