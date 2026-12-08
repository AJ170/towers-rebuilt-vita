/* PS Vita backend, shared part: data root, logging, memory, files, time (VitaSDK).
   The same job as src/platform/pc/plat_pc.c, with the Vita's own system calls:
   files through sceIo* (paths like "ux0:data/lotr/WORLDS/00ISUL1.BFA"), the clock through
   sceKernelGetProcessTimeWide, the log to <data root>/log.txt and to sceClibPrintf (which
   Vita3K shows live in its own log, vita3k.log).
   The window / GL part lives in plat_vita_gl.c. */
#include "platform.h"
#include "plat_vita.h"

#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLAT_PATH_MAX 1024

/* The C library's heap. VitaSDK's default is small; levels are loaded whole (up to ~20 MB)
   next to 4 MB of game memory. 128 MB leaves the rest of the Vita's ~220 MB for vitaGL. */
int _newlib_heap_size_user = 128 * 1024 * 1024;

static char g_data_root[512] = PLAT_VITA_DATA_ROOT;
static SceUID g_log_fd = -1;
static uint64_t g_start_us;
static void (*g_log_hook)(const char *line);

void plat_set_data_root(const char *path)
{
    snprintf(g_data_root, sizeof g_data_root, "%s", path);
    size_t n = strlen(g_data_root);
    while (n > 1 && (g_data_root[n - 1] == '/' || g_data_root[n - 1] == '\\'))
        g_data_root[--n] = '\0';
}

const char *plat_data_root(void) { return g_data_root; }

/* ---- logging ------------------------------------------------------------------------ */

int plat_vita_log_open(void) { return plat_vita_log_open_as("log"); }

int plat_vita_log_open_as(const char *name)
{
    char path[PLAT_PATH_MAX], old[PLAT_PATH_MAX];
    g_start_us = plat_ticks_us();
    sceIoMkdir(g_data_root, 0777);   /* fails harmlessly if it exists */
#ifdef LOTR_RELEASE
    (void)path; (void)old; (void)name;   /* the release build (CMake LOTR_RELEASE) writes no log: no file, no console lines */
    return 0;
#endif
    snprintf(path, sizeof path, "%s/%s.txt", g_data_root, name);
    snprintf(old, sizeof old, "%s/%s-previous.txt", g_data_root, name);
    sceIoRemove(old);
    sceIoRename(path, old);
    g_log_fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    return g_log_fd >= 0 ? 0 : -1;
}

void plat_vita_log_close(void)
{
    if (g_log_fd >= 0) sceIoClose(g_log_fd);
    g_log_fd = -1;
}

void plat_vita_set_log_hook(void (*hook)(const char *line)) { g_log_hook = hook; }

/* newlib on the Vita prints %zu / %zd / %td literally and then misreads the following
   arguments (found in earlier ports): size_t and ptrdiff_t are 32-bit here,
   so the length letter is simply dropped; intmax_t ('j') is 64-bit and becomes "ll". */
static const char *fix_format(const char *fmt, char *buf, size_t cap)
{
    size_t o = 0;
    const char *p = fmt;
    while (*p) {
        if (o + 4 >= cap) return fmt;
        if (*p != '%') { buf[o++] = *p++; continue; }
        buf[o++] = *p++;
        if (*p == '%') { buf[o++] = *p++; continue; }
        while (*p && strchr("-+ #0123456789.*", *p)) {
            if (o + 4 >= cap) return fmt;
            buf[o++] = *p++;
        }
        if (*p == 'z' || *p == 't') { p++; continue; }
        if (*p == 'j') { p++; buf[o++] = 'l'; buf[o++] = 'l'; }
    }
    buf[o] = '\0';
    return buf;
}

void plat_vita_write_line(const char *text)
{
    char line[1200];
    uint64_t t = plat_ticks_us() - g_start_us;
    int n = snprintf(line, sizeof line, "[%u.%03u] %s\n", (unsigned)(t / 1000000u),
                     (unsigned)(t / 1000u % 1000u), text);
    if (n < 0) return;
    if (n >= (int)sizeof line) n = (int)sizeof line - 1;
    static int quiet = -1;                          /* (tests, LOTR_NO_TTY=1: nothing to the console, only the file) */
    if (quiet < 0) quiet = getenv("LOTR_NO_TTY") != NULL;
    if (!quiet) sceClibPrintf("%s", line);          /* (the console first: a line there and not in the file = the card's write stopped) */
    if (g_log_fd >= 0) sceIoWrite(g_log_fd, line, (SceSize)n);
    static int sync = -1;                           /* (tests, LOTR_LOG_SYNC=1: every line on the card at once, for a run that stops) */
    if (sync < 0) sync = getenv("LOTR_LOG_SYNC") != NULL;
    if (sync && g_log_fd >= 0) sceIoSyncByFd(g_log_fd, 0);
}

void plat_log(PlatLogLevel level, const char *fmt, ...)
{
#ifdef LOTR_RELEASE
    if (!g_log_hook) return;
#endif
    static const char *names[] = { "debug", "info", "warn", "error" };
    char fixed[512], msg[1024], line[1100];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fix_format(fmt, fixed, sizeof fixed), ap);
    va_end(ap);
    snprintf(line, sizeof line, "[%s] %s", names[level], msg);
#ifndef LOTR_RELEASE
    plat_vita_write_line(line);
#endif
    if (g_log_hook) g_log_hook(line);
}

/* ---- tests: where a run stops (LOTR_WATCH=1) -----------------------------------------
 * The main thread leaves a mark at each stage of its frame (plat_crumb: a word in memory, no system call), the port's other
 * threads give their names (plat_watch_me) and may leave marks of their own (plat_crumb_of). A thread above them all writes
 *   [beat]  every 2 s: the main thread's step count and mark, each on the card at once - a run that stops whole (the beats
 *           too) is dated by its last beat, and that line says where the main thread was;
 *   [watch] when the main thread's mark has not moved for 2, 5 and 15 s: every thread's mark and what the kernel says it
 *           waits on;
 *   [event] the system's events for the application (plat_vita_events, each frame): a suspend or resume the game was sent. */
#include <psp2/kernel/threadmgr.h>
#include <psp2/appmgr.h>
#define CRUMB_THREADS 16
static struct { SceUID id; const char *name; const char *volatile what; volatile unsigned n; } crumb[CRUMB_THREADS];
static volatile int crumb_on, crumbs = 1;
/* (the main thread's only, and no system call in it: a mark must not change what it watches) */
void plat_crumb(const char *what)
{
    if (!crumb_on) return;
    crumb[0].what = what;
    crumb[0].n++;
}
int plat_watch_me(const char *name)
{
    if (!crumb_on) return -1;
    int k = __atomic_fetch_add(&crumbs, 1, __ATOMIC_ACQ_REL);
    if (k >= CRUMB_THREADS) return -1;
    crumb[k].name = name;
    crumb[k].what = "begun";
    crumb[k].id = sceKernelGetThreadId();
    return k;
}
void plat_crumb_of(int k, const char *what)
{
    if (k <= 0 || k >= CRUMB_THREADS) return;
    crumb[k].what = what;
    crumb[k].n++;
}
static void watch_threads(unsigned still)
{
    int n = crumbs < CRUMB_THREADS ? crumbs : CRUMB_THREADS;
    for (int i = 0; i < n; i++) {
        char line[240];
        SceKernelThreadInfo ti;
        memset(&ti, 0, sizeof ti);
        ti.size = sizeof ti;
        int r = crumb[i].id > 0 ? sceKernelGetThreadInfo(crumb[i].id, &ti) : -1;
        snprintf(line, sizeof line, "[watch] nothing moved for %u s: thread %d %s (%s) at \"%s\" (step %u), status 0x%x, waits on kind %d id 0x%x, priority 0x%x, run %u ms",
                 still, i, crumb[i].name ? crumb[i].name : "main", r >= 0 ? ti.name : "gone", crumb[i].what ? crumb[i].what : "?", crumb[i].n,
                 r >= 0 ? (unsigned)ti.status : 0u, r >= 0 ? (int)ti.waitType : -1, r >= 0 ? (unsigned)ti.waitId : 0u,
                 r >= 0 ? (unsigned)ti.currentPriority : 0u, r >= 0 ? (unsigned)(ti.runClocks / 1000u) : 0u);
        sceClibPrintf("%s (said before the log is written)\n", line);   /* (the console first: the card may be what stopped) */
        plat_vita_write_line(line);
    }
}
static int watch_main(SceSize args, void *argp)
{
    (void)args; (void)argp;
    unsigned was = 0, still = 0, secs = 0;
    plat_vita_write_line("[watch] begun");
    for (;;) {
        sceKernelDelayThread(1000000);
        unsigned sum = crumb[0].n;                  /* (the main thread: the first place is its) */
        still = sum == was ? still + 1 : 0;
        if (++secs % 2 == 0) {
            char line[200];
            snprintf(line, sizeof line, "[beat] step %u (%u more), at \"%s\"%s", sum, sum - was, crumb[0].what ? crumb[0].what : "?", still ? ", NOT MOVING" : "");
            plat_vita_write_line(line);
            if (g_log_fd >= 0) sceIoSyncByFd(g_log_fd, 0);
        }
        was = sum;
        if (still != 2 && still != 5 && still != 15) continue;
        watch_threads(still);
        if (g_log_fd >= 0) sceIoSyncByFd(g_log_fd, 0);
    }
    return 0;
}
void plat_vita_watch(void)
{
    if (!getenv("LOTR_WATCH") || crumb_on) return;
    crumb[0].id = sceKernelGetThreadId();
    crumb[0].what = "the watch begun";
    crumb_on = 1;
    SceUID t = sceKernelCreateThread("lotr_watch", watch_main, 0x40, 0x4000, 0, 0, NULL);
    if (t >= 0) sceKernelStartThread(t, 0, NULL);
}
/* each frame (plat_video_present): what the system sent the application */
void plat_vita_events(void)
{
    if (!crumb_on) return;
    SceAppMgrSystemEvent ev;
    memset(&ev, 0, sizeof ev);
    if (sceAppMgrReceiveSystemEvent(&ev) < 0 || !ev.systemEvent) return;
    char line[120];
    snprintf(line, sizeof line, "[event] the system's event 0x%08x (0x10000001 on, 0x10000002 off, 0x10000003 resumed, 0x10000004 game card)", (unsigned)ev.systemEvent);
    plat_vita_write_line(line);
    if (g_log_fd >= 0) sceIoSyncByFd(g_log_fd, 0);
}

/* ---- memory ------------------------------------------------------------------------- */

void *plat_alloc(size_t bytes)
{
    void *p = calloc(1, bytes ? bytes : 1);
    if (!p) {
        plat_log(PLAT_LOG_ERROR, "out of memory (%u bytes)", (unsigned)bytes);
        abort();
    }
    return p;
}

void plat_free(void *p) { free(p); }

/* ---- files -------------------------------------------------------------------------- */

struct PlatFile { SceUID fd; long size; };

static int ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

/* Resolve rel_path below the data root one component at a time, matching each component
   case-insensitively (as plat_pc.c). The Vita's memory card (exFAT) already ignores case,
   so this only matters if a name differs in more than case; it is kept for the same
   behaviour on every platform. Returns 0 on success. */
static int resolve_path(const char *rel_path, char *out, size_t out_size)
{
    char cur[PLAT_PATH_MAX];
    snprintf(cur, sizeof cur, "%s", g_data_root);
    const char *p = rel_path;
    while (*p == '/' || *p == '\\') p++;
    while (*p) {
        char part[256];
        size_t n = 0;
        while (*p && *p != '/' && *p != '\\' && n < sizeof part - 1) part[n++] = *p++;
        part[n] = '\0';
        while (*p == '/' || *p == '\\') p++;
        if (n == 0 || strcmp(part, ".") == 0) continue;

        char found[300] = "";
        SceUID d = sceIoDopen(cur);
        if (d >= 0) {
            SceIoDirent e;
            memset(&e, 0, sizeof e);
            while (sceIoDread(d, &e) > 0) {
                if (strcmp(e.d_name, part) == 0) { snprintf(found, sizeof found, "%s", e.d_name); break; }
                if (!found[0] && ieq(e.d_name, part)) snprintf(found, sizeof found, "%s", e.d_name);
                memset(&e, 0, sizeof e);
            }
            sceIoDclose(d);
        }
        if (!found[0]) return -1;
        size_t len = strlen(cur);
        snprintf(cur + len, sizeof cur - len, "/%s", found);
    }
    snprintf(out, out_size, "%s", cur);
    return 0;
}

PlatFile *plat_file_open(const char *rel_path)
{
    char real[PLAT_PATH_MAX];
    const char *p = rel_path;
    while (*p == '/' || *p == '\\') p++;
    /* fast path: the name as given (the memory card ignores case); else search */
    snprintf(real, sizeof real, "%s/%s", g_data_root, p);
    SceUID fd = sceIoOpen(real, SCE_O_RDONLY, 0);
    if (fd < 0) {
        if (resolve_path(rel_path, real, sizeof real) != 0) return NULL;
        fd = sceIoOpen(real, SCE_O_RDONLY, 0);
        if (fd < 0) return NULL;
    }
    PlatFile *f = plat_alloc(sizeof *f);
    f->fd = fd;
    f->size = (long)sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    return f;
}

long plat_file_size(PlatFile *f) { return f->size; }

size_t plat_file_read(PlatFile *f, void *dst, size_t bytes)
{
    size_t done = 0;
    while (done < bytes) {   /* sceIoRead may return less than asked */
        int got = sceIoRead(f->fd, (char *)dst + done, (SceSize)(bytes - done));
        if (got <= 0) break;
        done += (size_t)got;
    }
    return done;
}

int plat_file_seek(PlatFile *f, long offset)
{
    return sceIoLseek(f->fd, offset, SCE_SEEK_SET) == offset ? 0 : -1;
}

void plat_file_close(PlatFile *f)
{
    if (!f) return;
    sceIoClose(f->fd);
    plat_free(f);
}

void *plat_file_load(const char *rel_path, size_t *size_out)
{
    PlatFile *f = plat_file_open(rel_path);
    if (!f) return NULL;
    size_t size = (size_t)plat_file_size(f);
    void *buf = plat_alloc(size);
    size_t got = plat_file_read(f, buf, size);
    plat_file_close(f);
    if (got != size) { plat_free(buf); return NULL; }
    if (size_out) *size_out = size;
    return buf;
}

/* ---- save data ---------------------------------------------------------------------- */

/* the app's own folder (the title id), apart from the read-only game data in ux0:data/lotr */
static char g_save_root[512] = PLAT_VITA_SAVE_ROOT;

void plat_set_save_root(const char *path)
{
    snprintf(g_save_root, sizeof g_save_root, "%s", path);
    size_t n = strlen(g_save_root);
    while (n > 1 && (g_save_root[n - 1] == '/' || g_save_root[n - 1] == '\\'))
        g_save_root[--n] = '\0';
}
const char *plat_save_root(void) { return g_save_root; }

static int save_path(const char *name, const char *suffix, char *out, size_t size)
{
    if (!name || !*name || strchr(name, '/') || strchr(name, '\\') || strchr(name, ':') || strstr(name, ".."))
        return -1;
    int n = snprintf(out, size, "%s/%s%s", g_save_root, name, suffix);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

int plat_save_write(const char *name, const void *data, size_t bytes)
{
    char path[PLAT_PATH_MAX], tmp[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path) || save_path(name, ".tmp", tmp, sizeof tmp)) return -1;
    sceIoMkdir(g_save_root, 0777);                  /* fails harmlessly when it is there */
    SceUID fd = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return -1;
    const uint8_t *p = data;
    size_t left = bytes;
    int bad = 0;
    while (left && !bad) {
        int n = sceIoWrite(fd, p, (SceSize)(left > 0x100000 ? 0x100000 : left));
        if (n <= 0) bad = 1; else { p += n; left -= (size_t)n; }
    }
    if (sceIoClose(fd) < 0) bad = 1;
    if (bad) { sceIoRemove(tmp); return -1; }
    /* sceIoRename does not replace an existing file: the old one goes first. A power cut in
       between leaves the complete .tmp (plat_save_read falls back to it). */
    sceIoRemove(path);
    if (sceIoRename(tmp, path) < 0) { sceIoRemove(tmp); return -1; }
    return 0;
}

static void *read_whole(const char *path, size_t *size_out)
{
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;
    SceOff size = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (size < 0 || size > 0x7fffffff) { sceIoClose(fd); return NULL; }
    uint8_t *buf = plat_alloc((size_t)size + 1);
    size_t got = 0;
    while (got < (size_t)size) {
        int n = sceIoRead(fd, buf + got, (SceSize)((size_t)size - got));
        if (n <= 0) break;
        got += (size_t)n;
    }
    sceIoClose(fd);
    if (got != (size_t)size) { plat_free(buf); return NULL; }
    if (size_out) *size_out = (size_t)size;
    return buf;
}

void *plat_save_read(const char *name, size_t *size_out)
{
    char path[PLAT_PATH_MAX], tmp[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path) || save_path(name, ".tmp", tmp, sizeof tmp)) return NULL;
    void *buf = read_whole(path, size_out);
    if (buf) return buf;
    /* the file is missing but a .tmp is there: the power went between removing the old file
       and renaming the new one (the .tmp is complete - it is only renamed once closed) */
    buf = read_whole(tmp, size_out);
    if (buf && sceIoRename(tmp, path) < 0) {}   /* put it in place for next time */
    return buf;
}

int plat_save_delete(const char *name)
{
    char path[PLAT_PATH_MAX], tmp[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path) || save_path(name, ".tmp", tmp, sizeof tmp)) return -1;
    sceIoRemove(tmp);
    SceIoStat st;
    if (sceIoGetstat(path, &st) < 0) return 0;      /* was never there */
    return sceIoRemove(path) < 0 ? -1 : 0;
}

/* ---- time --------------------------------------------------------------------------- */

uint64_t plat_ticks_us(void) { return (uint64_t)sceKernelGetProcessTimeWide(); }
