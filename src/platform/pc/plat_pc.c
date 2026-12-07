/* PC backend, shared part: data root, logging, memory, files, time.
   C library + POSIX directory scanning (MinGW provides dirent.h).
   Window/input/drawing live in plat_sdl.c (game) or plat_headless.c (tests). */
#include "platform.h"

#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define PLAT_PATH_MAX 1024

static char g_data_root[PLAT_PATH_MAX] = ".";

void plat_set_data_root(const char *path)
{
    snprintf(g_data_root, sizeof g_data_root, "%s", path);
    size_t n = strlen(g_data_root);
    while (n > 1 && (g_data_root[n - 1] == '/' || g_data_root[n - 1] == '\\'))
        g_data_root[--n] = '\0';
}

const char *plat_data_root(void) { return g_data_root; }

/* ---- logging ------------------------------------------------------------------------ */

void plat_log(PlatLogLevel level, const char *fmt, ...)
{
    static const char *names[] = { "debug", "info", "warn", "error" };
    FILE *out = level >= PLAT_LOG_WARN ? stderr : stdout;
    va_list ap;
    fprintf(out, "[%s] ", names[level]);
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
    fputc('\n', out);
}

/* ---- memory ------------------------------------------------------------------------- */

void *plat_alloc(size_t bytes)
{
    void *p = calloc(1, bytes ? bytes : 1);
    if (!p) {
        plat_log(PLAT_LOG_ERROR, "out of memory (%zu bytes)", bytes);
        abort();
    }
    return p;
}

void plat_free(void *p) { free(p); }

/* ---- files -------------------------------------------------------------------------- */

struct PlatFile { FILE *fp; long size; };

static int ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

/* Resolve rel_path below the data root one component at a time, matching each
   component case-insensitively. Writes the real path to out. Returns 0 on success. */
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
        DIR *d = opendir(cur);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (strcmp(e->d_name, part) == 0) { snprintf(found, sizeof found, "%s", e->d_name); break; }
                if (!found[0] && ieq(e->d_name, part)) snprintf(found, sizeof found, "%s", e->d_name);
            }
            closedir(d);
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
    if (resolve_path(rel_path, real, sizeof real) != 0) return NULL;
    FILE *fp = fopen(real, "rb");
    if (!fp) return NULL;
    PlatFile *f = plat_alloc(sizeof *f);
    f->fp = fp;
    fseek(fp, 0, SEEK_END);
    f->size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    return f;
}

long   plat_file_size(PlatFile *f) { return f->size; }
size_t plat_file_read(PlatFile *f, void *dst, size_t bytes) { return fread(dst, 1, bytes, f->fp); }
int    plat_file_seek(PlatFile *f, long offset) { return fseek(f->fp, offset, SEEK_SET); }

void plat_file_close(PlatFile *f)
{
    if (!f) return;
    fclose(f->fp);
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

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define make_dir(p) mkdir(p, 0755)
#endif

static char g_save_root[PLAT_PATH_MAX] = "saves";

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
    if (!name || !*name || strchr(name, '/') || strchr(name, '\\') || strstr(name, "..")) return -1;
    int n = snprintf(out, size, "%s/%s%s", g_save_root, name, suffix);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

int plat_save_write(const char *name, const void *data, size_t bytes)
{
    char path[PLAT_PATH_MAX], tmp[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path) || save_path(name, ".tmp", tmp, sizeof tmp)) return -1;
    make_dir(g_save_root);                          /* (fails harmlessly when it is there) */
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;
    int bad = fwrite(data, 1, bytes, fp) != bytes;
    bad |= fflush(fp) != 0;
    bad |= fclose(fp) != 0;
    if (bad) { remove(tmp); return -1; }
#ifdef _WIN32
    if (!MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { remove(tmp); return -1; }
#else
    if (rename(tmp, path) != 0) { remove(tmp); return -1; }
#endif
    return 0;
}

void plat_trophy_unlock(int id) { plat_log(PLAT_LOG_INFO, "TROPHY %d earned", id); }

void *plat_save_read(const char *name, size_t *size_out)
{
    char path[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path)) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 0) { fclose(fp); return NULL; }
    void *buf = plat_alloc((size_t)size + 1);
    size_t got = fread(buf, 1, (size_t)size, fp);
    fclose(fp);
    if (got != (size_t)size) { plat_free(buf); return NULL; }
    if (size_out) *size_out = (size_t)size;
    return buf;
}

int plat_save_delete(const char *name)
{
    char path[PLAT_PATH_MAX];
    if (save_path(name, "", path, sizeof path)) return -1;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    fclose(fp);
    return remove(path) == 0 ? 0 : -1;
}

/* ---- time --------------------------------------------------------------------------- */

uint64_t plat_ticks_us(void)
{
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (uint64_t)(now.QuadPart * 1000000.0 / (double)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

/* ---- silent sound stand-ins: only where sound_mix.c (the real output, PC and Vita) is not
   built in - the recomp oracle builds compile this file alone. The project's build defines
   LOTR_HAVE_SOUND_MIX. ------------------------------------------------------------------ */
#ifndef LOTR_HAVE_SOUND_MIX

void plat_sfx_play(int voice, int wave, const int32_t level[5], float pitch, int loop)
{
    (void)voice; (void)wave; (void)level; (void)pitch; (void)loop;
}
void plat_sfx_set_level(int voice, const int32_t level[5]) { (void)voice; (void)level; }
int plat_sfx_borrow(const char *bank, const int *index, const float *longest, int count, int *wave)
{
    (void)bank; (void)index; (void)longest;
    for (int i = 0; i < count; i++) wave[i] = -1;
    return 0;
}
void plat_sfx_stop(int voice) { (void)voice; }
int plat_sfx_status(int voice) { (void)voice; return 0; }
void plat_sfx_pause(int voice, int paused) { (void)voice; (void)paused; }

/* ---- music streams (none on the PC build yet) ------------------------------------------- */

int plat_stream_play(const char *name) { (void)name; return -1; }
void plat_stream_language(const char *prefix) { (void)prefix; }
void plat_stream_stop(int handle) { (void)handle; }
void plat_stream_set_level(int handle, const int32_t level[5]) { (void)handle; (void)level; }
int plat_stream_playing(int handle) { (void)handle; return 0; }
void plat_sound_echo(const PlatEcho *e) { (void)e; }
#endif

void plat_crumb(const char *what) { (void)what; }
int  plat_watch_me(const char *name) { (void)name; return -1; }
void plat_crumb_of(int place, const char *what) { (void)place; (void)what; }
