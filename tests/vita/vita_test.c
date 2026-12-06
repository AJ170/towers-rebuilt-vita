/* PS Vita test app (LOTR00001, "LOTR Test"): the Vita twin of tests/world_check.c, then
 * the GL test picture of tests/gl_demo.c.
 *
 * Part 1, text screen: every level bundle in ux0:data/lotr/WORLDS is loaded with the
 * ported core (bundle_open, world_load_level, OnInit through the message queue), headless,
 * like world_check. The screen shows one line per level (its 4 files, one per hero: .BFA/.BFG/.BFI/.BFL); the log
 * (ux0:data/lotr/log.txt) gets, per file, exactly world_check's two lines, so it can be
 * compared with the PC:  world_check <disc>/ps2/files WORLDS.
 * Part 2 (press X): vitaGL starts and draws the GL test picture with the shared gfx_gl.c
 * code; after 60 frames it reads pixels back and logs "GL selftest passed / FAILED".
 * Part 3 (X again): the textures of one Xbox level (ux0:data/lotr/xbox/Worlds/01weat1.bfa)
 * as a gallery, arrows = page. Part 4 (X again): that level drawn (world_gl.c): d-pad = move /
 * turn, R / L = up / down, SQUARE = faster; the log gets frames per second and draw calls.
 * Part 5 (X again): the level's characters animated (chars_gl.c); LEFT / RIGHT = animation.
 * Part 6 (X again): the Gates of Moria (02gate2.bfa): snow and the rippling lake; d-pad as part 4.
 * Part 7 (X again): the courtyard of Helm's Deep (20yard1.bfa): rain, wind, drops on the lens,
 *   characters, decals, a cut-scene fade, the player's HUD (fonts from xbox/UI/startup.BFF) and
 *   subtitles (Gandalf's lines of the level's cut-scene, from 48 s).
 * Part 8 (X again): every Xbox level copied to ux0:data/lotr/xbox/Worlds/, one at a time from its
 *   CameraStart; TRIANGLE = the next level, d-pad / R / L / SQUARE as in part 4.
 * START or CIRCLE quits at any time.
 * autotest.txt "play <options>": only the automatic play-through (tests/playthrough.c), see
 *   play_part. Automatic mode (for Vita3K, where posted key presses are unreliable): if the file
 * ux0:data/lotr/autotest.txt exists, part 2 starts by itself and the app quits after
 * 120 frames.
 *
 * check_file() repeats world_check.c's check_level (keep the two in step).
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_scene.h"
#include "tex_gallery.h"
#include "world_gl.h"
#include "props_gl.h"
#include "chars_gl.h"
#include "weather_gl.h"
#include "light_gl.h"
#include "pfxdraw_gl.h"
#include "shadow_gl.h"
#include "label_gl.h"
#include "full_scene.h"
#include "screen2d_gl.h"
#include "hud_gl.h"
#include "fe_gl.h"
#include "frontend/frontend.h"
#include "glow_gl.h"
#include "haze_gl.h"
#include "../haze_values.h"
#include "../test_swing.h"
#include "blur_gl.h"
#include "play2d_gl.h"
#include "level_state_gl.h"
#include "hud/hud.h"
#include "gl_api.h"
#include "sound_mix.h"
#include <math.h>
#include <vitaGL.h>
#include "plat_vita.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/machine.h"
#include "playthrough.h"

#include "debugScreen.h"
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>

#include <stdarg.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUILD_STAMP __DATE__ " " __TIME__

/* ---- output: screen + log ------------------------------------------------------------ */

static int g_screen;   /* debugScreen is up */

/* A line for the tester: on the screen and in the log. */
static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (g_screen) { psvDebugScreenPuts(buf); psvDebugScreenPuts("\n"); }
    plat_vita_write_line(buf);
}

/* A line only for the log (the long world_check lines). */
static void log_line(const char *fmt, ...);

/* the save files (plat_save_*): write, replace, read back, delete, refused names - in the
   app's own folder (ux0:data/LOTR00001), with the game's slot size (828 bytes) */
static void save_test(void)
{
    static uint8_t a[828], b[828];
    for (int i = 0; i < 828; i++) { a[i] = (uint8_t)(i * 7 + 1); b[i] = (uint8_t)(255 - i); }
    int checks = 0, failed = 0;
#define SAVE_CHECK(c) do { checks++; if (!(c)) { failed++; log_line("SAVE: check failed: %s", #c); } } while (0)
    size_t n = 0;
    SAVE_CHECK(plat_save_delete("TEST.SAV") == 0);
    SAVE_CHECK(plat_save_read("TEST.SAV", &n) == NULL);
    SAVE_CHECK(plat_save_write("TEST.SAV", a, sizeof a) == 0);
    uint8_t *r = plat_save_read("TEST.SAV", &n);
    SAVE_CHECK(r && n == sizeof a && memcmp(r, a, sizeof a) == 0);
    if (r) plat_free(r);
    SAVE_CHECK(plat_save_write("TEST.SAV", b, sizeof b) == 0);   /* replaces the old one */
    r = plat_save_read("TEST.SAV", &n);
    SAVE_CHECK(r && n == sizeof b && memcmp(r, b, sizeof b) == 0);
    if (r) plat_free(r);
    SAVE_CHECK(plat_save_delete("TEST.SAV") == 0);
    SAVE_CHECK(plat_save_read("TEST.SAV", &n) == NULL);
    SAVE_CHECK(plat_save_delete("TEST.SAV") == 0);                 /* not there: still 0 */
    SAVE_CHECK(plat_save_write("../x.sav", a, 4) != 0);
    SAVE_CHECK(plat_save_write("sub/x.sav", a, 4) != 0);
    SAVE_CHECK(plat_save_write("ux0:x.sav", a, 4) != 0);
#undef SAVE_CHECK
    log_line("SAVE: %d checks, %d failed (folder %s)", checks, failed, plat_save_root());
}

static void log_line(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    plat_vita_write_line(buf);
}

/* ---- part 1: levels (as world_check.c) ----------------------------------------------- */

static uint32_t lib_calls, lib_used[512];
static int stub_lib(vaddr L, int index)
{
    (void)L;
    lib_calls++;
    if (index >= 0 && index < 512) lib_used[index]++;
    return 0;
}

typedef struct { int scripts, with_handlers, events[25]; } Stats;

static void count_script(Obj *o, void *ctx)
{
    Stats *s = ctx;
    if (o->type != OBJT_SCRIPT && o->type != OBJT_SCRIPT2 && o->type != OBJT_SCRIPT3) return;
    s->scripts++;
    if (o->handlers) s->with_handlers++;
    for (int i = 0; i < 25; i++)
        if (o->handlers >> i & 1) s->events[i]++;
}

typedef struct { int objects, machines, script_errors; uint32_t load_us, run_us; } FileResult;

static int check_file(const char *rel, const char *shown, FileResult *res)
{
    uint64_t t0 = plat_ticks_us();
    size_t size;
    uint8_t *d = plat_file_load(rel, &size);
    Bundle b;
    if (!d || bundle_open(&b, d, size) != 0) { log_line("%s: cannot load", shown); plat_free(d); return 1; }
    memset(vm_base, 0, vm_size);
    lib_calls = 0;
    uint32_t err0 = lua_err.count, load_ops0 = lua_num_operations, rep0 = script_error_reports;
    uint32_t un0 = machine_uninit_args;
    uint64_t t1 = plat_ticks_us();
    /* (world_load_level leaves the last level first: world_unload_level frees all it held) */
    if (world_load_level(&b) != 0) { log_line("%s: load failed", shown); plat_free(d); return 1; }
    uint32_t ops0 = lua_num_operations;
    int states = 0, masks = 0, rules = 0, trans = 0;
    for (int i = 0; i < as_manager.count; i++) {
        AnimMachine *m = (AnimMachine *)as_manager.machines[i];
        states += m->nstates; masks += m->nmasks;
        for (StateRule *r = m->rules; r; r = r->next) rules++;
        for (int a = 0; a < 64; a++) for (int c = 0; c < 64; c++) trans += m->trans[a][c] != 0;
    }
    for (int i = 0; i < bs_manager.count; i++) {
        BrainMachine *m = (BrainMachine *)bs_manager.machines[i];
        states += m->nstates; masks += m->nmasks;
        for (StateRule *r = m->rules; r; r = r->next) rules++;
    }
    log_line("%s: %d anim + %d brain machines: %d states, %d masks, %d rules, %d transitions, "
             "%u load instructions, %u arg reports, %u uninit-arg cases", shown,
             as_manager.count, bs_manager.count, states, masks, rules, trans,
             ops0 - load_ops0, script_error_reports - rep0, machine_uninit_args - un0);
    msg_handle_deferred();
    Stats s;
    memset(&s, 0, sizeof s);
    world_foreach(0xFFFFFFFFu, count_script, &s);
    log_line("%s: %d objects (%d script, %d with handlers; OnInit %d), %u instructions, "
             "%u library calls, %u script errors, Lua stack top %+d",
             shown, world.count, s.scripts, s.with_handlers, s.events[0x15],
             lua_num_operations - ops0, lib_calls, lua_err.count - err0,
             (int)(vm_u32(script_state + LS_TOP) - vm_u32(script_state + LS_STACK)) / 8);
    res->objects = world.count;
    res->machines = as_manager.count + bs_manager.count;
    res->script_errors = (int)(lua_err.count - err0);
    res->load_us = (uint32_t)(t1 - t0);
    res->run_us = (uint32_t)(plat_ticks_us() - t1);
    plat_free(d);
    return 0;
}

static int names_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int is_bundle(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && n[l - 4] == '.' && (n[l - 3] | 32) == 'b' && (n[l - 2] | 32) == 'f';
}

/* Returns the number of files that failed; -1 if there was nothing to check. */
static int check_levels(void)
{
    char dir[512];
    snprintf(dir, sizeof dir, "%s/WORLDS", plat_data_root());
    SceUID dp = sceIoDopen(dir);
    if (dp < 0) {
        say("No folder %s", dir);
        return -1;
    }
    static char *names[256];
    int n = 0;
    SceIoDirent e;
    memset(&e, 0, sizeof e);
    while (sceIoDread(dp, &e) > 0 && n < 256) {
        if (is_bundle(e.d_name)) names[n++] = strdup(e.d_name);
        memset(&e, 0, sizeof e);
    }
    sceIoDclose(dp);
    if (n == 0) { say("No level files (*.BF?) in %s", dir); return -1; }
    qsort(names, n, sizeof *names, names_cmp);
    say("%d level files in %s", n, dir);
    say("");
    say("level      files  objects  machines  script errors  load s  start-up ms");

    int bad = 0, total_files = 0;
    uint64_t t_all = plat_ticks_us();
    for (int i = 0; i < n;) {
        /* one screen line per level: the files that share the name before the dot */
        const char *dot = strchr(names[i], '.');
        size_t base = dot ? (size_t)(dot - names[i]) : strlen(names[i]);
        int start = i, failed = 0, objects = 0, machines = 0, errors = 0;
        uint32_t load_us = 0, run_us = 0;
        for (; i < n && strncmp(names[i], names[start], base) == 0 && names[i][base] == '.'; i++) {
            char rel[300];
            FileResult r;
            memset(&r, 0, sizeof r);
            snprintf(rel, sizeof rel, "WORLDS/%s", names[i]);
            if (check_file(rel, names[i], &r) != 0) { failed++; continue; }
            if (r.objects > objects) objects = r.objects;
            if (r.machines > machines) machines = r.machines;
            errors += r.script_errors;
            load_us += r.load_us;
            run_us += r.run_us;
        }
        if (i == start) i++;   /* cannot happen: names[start] itself always matches */
        int files = i - start;
        total_files += files;
        bad += failed;
        char label[32];
        snprintf(label, sizeof label, "%.*s", (int)base, names[start]);
        if (failed)
            say("%-10s %5d  %d of them FAILED to load (see log.txt)", label, files, failed);
        else
            say("%-10s %5d  %7d  %8d  %13d  %6.2f  %11.0f", label, files, objects, machines, errors,
                load_us / 1e6, run_us / 1e3 / files);
    }
    for (int i = 0; i < n; i++) free(names[i]);
    int used = 0;
    for (int i = 0; i < 512; i++) used += lib_used[i] != 0;
    log_line("bindings called during start-up (all levels): %d different", used);
    say("");
    say("%d files checked in %.1f s: %s", total_files, (plat_ticks_us() - t_all) / 1e6,
        bad ? "SOME FAILED" : "all loaded and started");
    {
        struct mallinfo hm = mallinfo();
        log_line("HEAP: after the level check %.1f MB in use", hm.uordblks / 1048576.0);
    }
    return bad;
}

/* ---- part 2: GL test picture ---------------------------------------------------------- */

/* The 28 translated Xbox pixel shaders (made by the build from Default.xbe, packed into the vpk as
   app0:shaders/): do they compile and link with vitaGL's shader compiler? Returns how many. */
static int pixel_shader_test(void)
{
    /* vitaGL's GLSL translator: one declaration per line, and a vertex shader must not read
       the varyings it writes (a test shader doing "v_tex1 = v_tex0" crashed the link in Vita3K) */
    static const char *vs_src =
        "attribute vec2 a_pos;\n"
        "varying vec4 v_col0;\n"
        "varying vec4 v_col1;\n"
        "varying vec4 v_tex0;\n"
        "varying vec4 v_tex1;\n"
        "varying vec4 v_tex2;\n"
        "varying vec4 v_tex3;\n"
        "varying float v_fog;\n"
        "void main()\n"
        "{\n"
        "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
        "  v_col0 = vec4(1.0);\n"
        "  v_col1 = vec4(0.0);\n"
        "  v_tex0 = vec4(0.5, 0.5, 0.0, 1.0);\n"
        "  v_tex1 = vec4(0.5, 0.5, 0.0, 1.0);\n"
        "  v_tex2 = vec4(0.5, 0.5, 0.0, 1.0);\n"
        "  v_tex3 = vec4(0.5, 0.5, 0.0, 1.0);\n"
        "  v_fog = 1.0;\n"
        "}\n";
    int ok_count = 0, n = 0;
    uint64_t t0 = plat_ticks_us();
    {   /* first a trivial fragment shader: tells a broken shader compiler from a broken shader */
        static const char *triv = "varying vec4 v_col0;\nvoid main()\n{\n  gl_FragColor = v_col0;\n}\n";
        GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        GLint st = 0;
        log_line("compiling a trivial fragment shader");
        glShaderSource(fs, 1, &triv, NULL);
        glCompileShader(fs);
        glGetShaderiv(fs, GL_COMPILE_STATUS, &st);
        log_line("trivial fragment shader: %s", st ? "compiles" : "does not compile");
        glDeleteShader(fs);
    }
    for (int i = 0; i < 64; i++) {
        char path[64];
        snprintf(path, sizeof path, "app0:shaders/xbox_ps_%02d.frag", i);
        FILE *f = fopen(path, "rb");
        if (!f) break;
        static char src[16384];
        size_t len = fread(src, 1, sizeof src - 1, f);
        fclose(f);
        src[len] = 0;
        n++;
        const GLchar *vsrc = vs_src, *fsrc = src;
        GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(vs, 1, &vsrc, NULL);
        glCompileShader(vs);
        glShaderSource(fs, 1, &fsrc, NULL);
        glCompileShader(fs);
        GLint st = 0;
        glGetShaderiv(fs, GL_COMPILE_STATUS, &st);
        if (!st) {
            char info[1024] = "";
            glGetShaderInfoLog(fs, sizeof info, NULL, info);
            log_line("pixel shader %02d does not compile: %s", i, info);
        } else {
            GLuint p = glCreateProgram();
            glAttachShader(p, vs);
            glAttachShader(p, fs);
            glBindAttribLocation(p, 0, "a_pos");
            glLinkProgram(p);
            glGetProgramiv(p, GL_LINK_STATUS, &st);
            if (st) ok_count++;
            else log_line("pixel shader %02d does not link", i);
            glDeleteProgram(p);
        }
        glDeleteShader(vs);
        glDeleteShader(fs);
    }
    log_line("PIXEL SHADERS: %d of %d compile and link with vitaGL (%.1f s)", ok_count, n,
             (plat_ticks_us() - t0) / 1e6);
    return ok_count == n && n > 0 ? 0 : -1;
}

static char *read_app_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) == (size_t)n) b[n] = 0;
    else { free(b); b = NULL; }
    fclose(f);
    return b;
}

/* The 67 translated Xbox vertex shaders (app0:shaders/xbox_vs_NN.vert), each compiled and linked
   with pixel shader 01 (texture x colour), as a draw would use them. Returns 0 if all work. */
static int vertex_shader_test(void)
{
    char *fs_src = read_app_file("app0:shaders/xbox_ps_01.frag");
    if (!fs_src) { log_line("VERTEX SHADERS: no pixel shader 01 to link with"); return -1; }
    const GLchar *fsrc = fs_src;
    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fs, 1, &fsrc, NULL);
    glCompileShader(fs);
    int ok_count = 0, n = 0;
    uint64_t t0 = plat_ticks_us();
    for (int i = 0; i < 128; i++) {
        char path[64];
        snprintf(path, sizeof path, "app0:shaders/xbox_vs_%02d.vert", i);
        char *src = read_app_file(path);
        if (!src) break;
        n++;
        const GLchar *vsrc = src;
        GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vs, 1, &vsrc, NULL);
        glCompileShader(vs);
        GLint st = 0;
        glGetShaderiv(vs, GL_COMPILE_STATUS, &st);
        if (!st) {
            char info[1024] = "";
            glGetShaderInfoLog(vs, sizeof info, NULL, info);
            log_line("vertex shader %02d does not compile: %s", i, info);
        } else {
            GLuint p = glCreateProgram();
            glAttachShader(p, vs);
            glAttachShader(p, fs);
            glLinkProgram(p);
            glGetProgramiv(p, GL_LINK_STATUS, &st);
            if (st) ok_count++;
            else log_line("vertex shader %02d does not link", i);
            glDeleteProgram(p);
        }
        glDeleteShader(vs);
        free(src);
    }
    glDeleteShader(fs);
    free(fs_src);
    log_line("VERTEX SHADERS: %d of %d compile and link with vitaGL (%.1f s)", ok_count, n,
             (plat_ticks_us() - t0) / 1e6);
    return ok_count == n && n > 0 ? 0 : -1;
}

/* ---- a whole level with its weather (parts 6 and 7) ----------------------------------- */

/* 1: the level tour draws the levels' heat haze (haze_gl.c). Off: with it Vita3K went down at
   some point of the tour in most runs (docs/renderer.md "Heat haze"); it is on in world_view. */
static int g_haze_on = 0;
/* 1: part 7 swings a made-up sword with its weapon trail (trail_gl.c, test_swing.h) */
#ifndef TRAIL_ON
#define TRAIL_ON 1
#endif
static int g_trail_on = TRAIL_ON;
/* 1: part 7 runs with the cut-scene motion blur (blur_gl.c, 0.3). Off: with it Vita3K went down
   later in the level tour in 4 runs out of 4 (as with the heat haze: both copy the screen into a
   texture and draw with it); on in world_view (--blur). */
static int g_blur_on = 0;
static int g_scene_trace;
static int g_menu_only;     /* autotest.txt starting "menu": only the front end's part */
static int g_sound_muted;   /* automatic runs mix the sound but play silence (no noise from Vita3K) */   /* 1: log each loading / freeing step (part 8 debugging) */
static LoadScreen lscr = { -1, { 0 }, { 0 }, { 0 }, 0, 0, 0 };   /* part 8: between levels */
static int lscr_logged;

typedef struct {
    const char *tag, *file;
    uint8_t *buf;
    size_t size;
    XbWorld world;
    WorldGL gl;
    XbProps props;
    PropsGL pgl;
    WeatherGL wx;
    int ok, have_props, have_wx, frames, lens_logged, refl_logged;
    char label[48];                 /* shown top-left (which part / level this is) */
    FullScene *full;                /* part 7: characters, shadows, a torch (full_scene.c); NULL = none */
    int cinema;                     /* 1: a fade from black and the letterbox: the game's in-game
                                       fader and letterbox (src/game/hud), drawn by play2d_gl.c */
    int fade_logged;
    int hud_on;                     /* 1: the player's HUD (hud_gl.c) over the picture */
    HudSprite hud[HUD_PLAYER_RECORDS];
    int subs_on;                    /* 1: a cut-scene's subtitles on its own clock */
    HudSubs subs;
    float subs_t;
    int no_turn;                    /* 1: the automatic mode does not turn the camera */
    unsigned glow_tex[XBPROPS_GLOWS];   /* the glow objects' textures (glow_gl.c) */
    int glow_best;                  /* the most coverage seen (0..255) */
    int haze_most;                  /* the most heat haze effects drawn in a frame */
    int trail_most;                 /* the most weapon trail vertices drawn in a frame */
    int sound_on, sound_peak;       /* part 7: the courtyard's music, ambience and effects (sound_mix.c) */
    int sound_music, sound_amb;
    float eye[3], yaw, pitch, diag;
    uint64_t t0;
} LevelScene;

static void scene_load(LevelScene *S, const char *tag, const char *file, float x, float y, float z, float yaw)
{
    memset(S, 0, sizeof *S);
    S->tag = tag; S->file = file;
    S->eye[0] = x; S->eye[1] = y; S->eye[2] = z; S->yaw = yaw; S->pitch = -0.3f;
    char rel[96];
    snprintf(rel, sizeof rel, "xbox/Worlds/%s", file);
    S->buf = plat_file_load(rel, &S->size);
    if (g_scene_trace) log_line("%s: step file %s (%u bytes)", tag, S->buf ? "read" : "missing", (unsigned)S->size);
    if (!S->buf) { log_line("%s: no %s/%s (part skipped)", tag, plat_data_root(), rel); return; }
    if (xbworld_load_bundle(&S->world, S->buf, S->size) != 0) { log_line("%s: no world in %s", tag, file); return; }
    while (glGetError() != GL_NO_ERROR) {}
    world_gl_cloud_far = world_gl_mission_far(file);
    if (g_scene_trace) log_line("%s: step world read (%d batches, %d textures)", tag, S->world.batch_count, S->world.textures);
    if (world_gl_init(&S->gl, &S->world) != 0) {
        log_line("%s: the world renderer did not start", tag);
        xbworld_free(&S->world);
        return;
    }
    S->ok = 1;
    level_state_start(&S->world);   /* the game's rain / wind and sector table for this world */
    level_state_sectors(&S->gl);
    S->diag = sqrtf((S->world.max[0] - S->world.min[0]) * (S->world.max[0] - S->world.min[0]) +
                    (S->world.max[1] - S->world.min[1]) * (S->world.max[1] - S->world.min[1]));
    if (g_scene_trace) log_line("%s: step world uploaded", tag);
    if (xbprops_load_bundle(&S->props, S->buf, S->size) == 0 && props_gl_init(&S->pgl, &S->props, &S->world) == 0) {
        /* the haze objects' sizes: the level's own script tables (the snapshot into game memory) */
        if (g_haze_on && S->props.haze_count && haze_values_load(S->buf, S->size) != 0)
            log_line("%s: no script data for the heat haze", S->tag);
        S->gl.after_level = (void (*)(void *, const float *))props_gl_draw;
        S->gl.after_ctx = &S->pgl;
        S->have_props = 1;
    }
    if (g_scene_trace) log_line("%s: step props done", tag);
    S->have_wx = level_state_weather_init(&S->wx, &S->world, 60.0f) == 0;
    log_line("%s: %s %d batches, %d water (procedural water %s), %d placed props, weather %s%s; "
             "uploaded in %.2f s, GL error 0x%x", tag, file, S->world.batch_count, S->world.water_count,
             S->gl.water_sim ? "on" : "off", S->have_props ? S->props.placed_count : 0,
             S->have_wx ? (S->wx.sim.snow ? "snow" : "rain") : "none",
             S->have_wx && S->wx.lens_prog ? " (+ wind, lens drops)" : "", S->gl.upload_s, (unsigned)glGetError());
}

static void scene_start(LevelScene *S) { S->frames = 0; S->t0 = plat_ticks_us(); }

/* one frame: d-pad as part 4; automatic mode turns slowly */
/* the scene's HUD (stand-in records, the level's name, the subtitles on their own clock) */
static float scene_hud_dt;
static void scene_hud(void *ctx)
{
    LevelScene *S = ctx;
    hud_gl_draw(S->hud, HUD_PLAYER_RECORDS);
    hud_gl_text(1, "Helm's Deep", 0, 20, screen2d_width(), 30, 0, 0, 0xffd2d2d2u, 1);
    if (S->subs_on) {
        S->subs_t += scene_hud_dt;
        hud_subs_draw(hud_subs_tick(&S->subs, S->subs_t, scene_hud_dt), 0);
    }
}

static void scene_frame(LevelScene *S, const PlatInput *in, float dt, int w, int h, int automatic)
{
    float speed = S->diag * 0.08f * dt * (in->fast ? 4.0f : 1.0f);
    if (automatic && !S->no_turn) S->yaw += 0.2f * dt;
    if (in->left) S->yaw += 1.5f * dt;
    if (in->right) S->yaw -= 1.5f * dt;
    if (in->up) { S->eye[0] += cosf(S->yaw) * speed; S->eye[1] += sinf(S->yaw) * speed; }
    if (in->down) { S->eye[0] -= cosf(S->yaw) * speed; S->eye[1] -= sinf(S->yaw) * speed; }
    if (in->raise) S->eye[2] += speed;
    if (in->lower) S->eye[2] -= speed;
    float t = (plat_ticks_us() - S->t0) / 1e6f, zn = S->diag * 0.0005f, zf = S->diag * 2.0f;
    world_gl_reflections(&S->gl, S->yaw, S->pitch, 60.0f, (float)w / h, t);   /* before any off-screen target */
    if (S->have_wx) weather_gl_begin(&S->wx, w, h);
    gfx_gl_begin_frame(w, h, 0.45f, 0.55f, 0.7f);
    world_gl_decals_tick(&S->gl, (int)(dt * 1000.0f));
    world_gl_render(&S->gl, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf, t);
    if (S->full) {
        float vpf[16], ff[3], rf[3], uf[3];
        world_gl_camera(vpf, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf);
        world_gl_camera_basis(S->yaw, S->pitch, ff, rf, uf);
        full_scene_draw(S->full, vpf, S->eye, ff, rf, uf, t, dt);
        /* a weapon trail: a made-up sword swing 10 units ahead, 2 below the eye (test_swing.h) */
        float sh[3];
        for (int k = 0; k < 3; k++) sh[k] = S->eye[k] + ff[k] * 10.0f - uf[k] * 2.0f;
        if (g_trail_on) test_swing(t, sh, rf, uf);
        weapon_trails_tick(dt);
        int tv = trail_gl_draw(vpf, 0);
        if (tv > S->trail_most) S->trail_most = tv;
    }
    if (S->sound_on) {   /* an effect every second (the bank's waves in turn), the loudest sample */
        if (S->frames % 60 == 30) {
            static const int32_t fx[5] = { -300, -300, -300, -300, -10000 };
            plat_sfx_play((S->frames / 60) % SND_VOICES, (S->frames / 60) % 40, fx, 0.0f, 0);
        }
        int p = snd_peak();
        if (p > S->sound_peak) S->sound_peak = p;
    }
    if (g_haze_on && S->have_props && S->props.haze_count) {   /* heat haze: the objects active at the start */
        float vph[16];
        world_gl_camera(vph, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf);
        haze_gl_tick(dt);
        for (int k = 0; k < S->props.haze_count; k++) {
            const HazeValues *hv = haze_values(S->props.hazes[k].name);
            if (hv && hv->active) haze_gl_add(S->props.hazes[k].pos, hv->v, S->eye, vph, w, h);
        }
        int hn = haze_gl_draw(vph, w, h);
        if (hn > S->haze_most) S->haze_most = hn;
    }
    if (S->have_props && S->props.glow_count) {   /* light glows: LightGlow's OnInit (size 1, not perspective) */
        float vpg[16];
        world_gl_camera(vpg, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf);
        for (int k = 0; k < S->props.glow_count; k++) {
            const XbGlowObj *G = &S->props.glows[k];
            if (G->texture < 0) continue;
            if (!S->glow_tex[k]) S->glow_tex[k] = gfx_gl_texture_xbox(&S->props.textures[G->texture], NULL);
            glow_gl_add(S->glow_tex[k], G->pos, 1.0f, 0);
        }
        glow_gl_draw(vpg, 1.0f / tanf(30.0f * 3.14159265f / 180.0f), w, h);
        if (glow_gl_coverage(0) > S->glow_best) S->glow_best = glow_gl_coverage(0);
    }
    if (S->gl.env_drawn && !S->refl_logged) {
        S->refl_logged = 1;
        log_line("%s: water reflections on %d water groups, GL error 0x%x", S->tag, S->gl.env_drawn,
                 (unsigned)glGetError());
    }
    if (S->have_wx) {
        float f[3], r[3], u[3], vp[16];
        world_gl_camera_basis(S->yaw, S->pitch, f, r, u);
        world_gl_camera(vp, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf);
        weather_gl_update(&S->wx, dt, S->eye, f);
        weather_gl_draw(&S->wx, vp, S->eye, r, u, 2.0f * tanf(30.0f * 3.14159265f / 180.0f) / (float)h);
        weather_gl_draw_lens(&S->wx, w, h);
        if (S->wx.drawn_lens && !S->lens_logged) {
            S->lens_logged = 1;
            log_line("%s: wind gust %.2f, lens drops on (%d), GL error 0x%x", S->tag, S->wx.wind.m, S->wx.drawn_lens,
                     (unsigned)glGetError());
        }
    }
    blur_gl_apply(w, h);   /* cut-scene motion blur (part 7: 0.3), before the 2D layer */
    if (S->hud_on) {   /* the health bar runs down and back up (5 units a frame at most, as the game) */
        float t = (float)((plat_ticks_us() - S->t0) / 1e6);
        hud_player_health(S->hud, 55 + (int)(45.0f * cosf(t * 0.8f)), 100);
        S->hud[25].argb = (uint32_t)(int)(127.0f + 127.0f * sinf(t * 3.0f)) << 24 | 0xffffffu;   /* the emblem's glow */
    }
    scene_hud_dt = dt;
    if (S->cinema) {   /* the game's 2D layer in the Xbox order: letterbox, HUD, the in-game fader over all */
        hud_letterbox_tick(dt);
        hud_fader_tick(dt);
        if (!S->fade_logged && hud.fader_alpha >= 0.5f) {
            S->fade_logged = 1;
            log_line("%s: in-game fader half-way (state %d alpha %.2f), letterbox %d", S->tag, hud.fader_mode,
                     (double)hud.fader_alpha, hud.letterbox_state);
        }
        screen2d_begin(w, h);
        play2d_draw(NULL, 0, S->hud_on ? scene_hud : NULL, S);
        screen2d_end();
    } else if (S->hud_on) {
        screen2d_begin(w, h);
        scene_hud(S);
        screen2d_end();
    }
    if (S->label[0]) label_gl_draw(S->label, 16, 16, 3, w, h);
    plat_video_present();
    if (++S->frames % 300 == 0) {
        double secs = (plat_ticks_us() - S->t0) / 1e6;
        log_line("%s: %d frames in %.1f s = %.1f frames per second; %d draws, %d %s, %d splash droplets, "
                 "wind %.2f, %d lens drops, GL error 0x%x", S->tag, S->frames, secs, S->frames / secs, S->gl.draws,
                 S->have_wx ? S->wx.drawn_drops : 0, S->have_wx && S->wx.sim.snow ? "snow drops" : "rain drops",
                 S->have_wx ? S->wx.drawn_droplets : 0, S->have_wx ? S->wx.wind.m : 0.0, S->have_wx ? S->wx.drawn_lens : 0,
                 (unsigned)glGetError());
        if (S->full)
            log_line("%s: full scene: %d characters, %d shadow-volume triangles, %d particles, %d decals, "
                     "weapon trail up to %d vertices", S->tag, S->full->nch, S->full->shadow_tris,
                     S->full->particles, S->gl.decals_drawn, S->trail_most);
        if (S->sound_on)
            log_line("%s: sound: music %s, ambience %s, loudest sample %d of 32767%s", S->tag,
                     plat_stream_playing(S->sound_music) ? "playing" : "stopped",
                     plat_stream_playing(S->sound_amb) ? "playing" : "stopped", S->sound_peak,
                     g_sound_muted ? " (muted: automatic run)" : "");
    }
}

static void scene_free(LevelScene *S)
{
    if (g_scene_trace && S->buf) log_line("%s: freeing %s", S->tag, S->file);
    if (S->have_wx) weather_gl_free(&S->wx);
    if (g_scene_trace && S->buf) log_line("%s: free step weather done", S->tag);
    for (int k = 0; k < XBPROPS_GLOWS; k++) if (S->glow_tex[k]) gfx_gl_texture_free(S->glow_tex[k]);
    if (g_haze_on && S->have_props && S->props.haze_count) haze_gl_free();   /* its screen copy goes with the level */
    if (S->have_props) { props_gl_free(&S->pgl); xbprops_free(&S->props); }
    if (g_scene_trace && S->buf) log_line("%s: free step props done", S->tag);
    if (S->ok) {
        world_gl_free(&S->gl);
        if (g_scene_trace && S->buf) log_line("%s: free step world_gl done", S->tag);
        xbworld_free(&S->world);
    }
    if (g_scene_trace && S->buf) log_line("%s: free step world done", S->tag);
    plat_free(S->buf);
    memset(S, 0, sizeof *S);
}

/* The front end's main menu (src/game/frontend runs it, fe_gl.c draws it from the Xbox's
   UI/mainmenu.BFF and the fonts of xbox/UI/startup.BFF, the PS2 strings): the title with "press
   start", the menu, the difficulty; then the map (the level select). By hand: CROSS = A, TRIANGLE =
   Start, the d-pad; O or START goes on to the map, the shop, the options, the save screen, the
   results, a gallery, the credits, the start-up, then leaves. Automatic: scripted presses (Start, down, down, up, up, A, right; on the map left, right,
   A, B, B; in the shop down, down, A, B; options down, down, right; save down, A; the results
   counting a made-up level; a gallery, right; the credits; the start-up's legal text), 2820 frames.
   Then its textures are freed and 15 black frames pass before anything else loads. Automatic
   runs show it after the level tour: before it, Vita3K went down loading the tour's level 2
   (as with the video). */
static void menu_part(int max_frames)
{
    size_t n = 0;
    uint8_t *mb = plat_file_load("xbox/UI/mainmenu.BFF", &n);
    if (!mb) { log_line("MENU: no xbox/UI/mainmenu.BFF (part skipped)"); return; }
    int fe_ok = fe_gl_load(mb, n) == 0;
    plat_free(mb);
    static uint8_t *sb;   /* the Xbox startup: fonts, its own textures, and its strings for load / save (kept) */
    if (!sb) sb = plat_file_load("xbox/UI/startup.BFF", &n);
    else n = 0;
    int fonts = sb && n ? hud_gl_load(sb, n) + hud_gl_load_ui(sb, n) : 0;
    if (sb && n && hud_strings_find_xbox(sb, n) != 0) log_line("MENU: no Xbox strings in xbox/UI/startup.BFF");
    static uint8_t *strings;   /* the PS2 strings (they name the DualShock's buttons), kept */
    if (!strings) {
        strings = plat_file_load("UI/STARTUP.BFF", &n);
        if (strings && hud_strings_find(strings, n) != 0) { plat_free(strings); strings = NULL; }
    }
    log_line("MENU: showing the main menu: textures %s, %d fonts / textures, strings %s, GL error 0x%x",
             fe_ok ? "loaded" : "MISSING", fonts, strings ? "found" : "missing", (unsigned)glGetError());
    fe_hooks.draw = fe_gl_hook;
    fe_hooks.credits_scroll = fe_gl_credits_scroll;
    fe_hooks.anim = fe_gl_anim;
    fe_hooks.particle = fe_gl_particle;
    fe_hooks.particle_on = fe_gl_particle_on;
    fe_start(FE_MAIN_MENU);
    fe_mainmenu_enter(&fe_game.main_menu, FE_STARTUP);   /* as after the start-up: "press start" */
    static const struct { int frame, button; } script[] = {
        { 90, FE_BTN_START }, { 150, FE_BTN_DOWN }, { 180, FE_BTN_DOWN }, { 210, FE_BTN_UP },
        { 240, FE_BTN_UP }, { 290, FE_BTN_A }, { 360, FE_BTN_RIGHT },
        /* the map (from frame 420, at the Gates of Moria): left (Weathertop), right, A (the hero
           choice; on Weathertop A would start the level: Aragorn only), B (back), B (the dialog) */
        { 480, FE_BTN_LEFT }, { 520, FE_BTN_RIGHT }, { 560, FE_BTN_A }, { 640, FE_BTN_B },
        { 680, FE_BTN_B },
        /* the shop (from frame 780, Aragorn's): down, down, A (the purchase question), B */
        { 840, FE_BTN_DOWN }, { 880, FE_BTN_DOWN }, { 920, FE_BTN_A }, { 990, FE_BTN_B },
        /* options (from 1080): down, down, right (the sound mode); save (from 1260): down, A */
        { 1140, FE_BTN_DOWN }, { 1170, FE_BTN_DOWN }, { 1200, FE_BTN_RIGHT },
        { 1320, FE_BTN_DOWN }, { 1350, FE_BTN_A },
        /* the gallery (from 2040): right */
        { 2130, FE_BTN_RIGHT } };
    PlatInput in = { 0 };
    uint32_t was = 0;
    int seen[4] = { 0 }, map_seen[6] = { 0 }, shop_seen[2] = { 0 }, frame = 0, on_map = 0, on_shop = 0;
    int opt_frames = 0, save_seen[2] = { 0 };
    uint64_t t0 = plat_ticks_us(), tlast = t0;
    for (;; frame++) {
        plat_poll_input(&in);
        /* the map after the main menu: automatic at frame 420, by hand on O */
        if (!on_map && (in.quit || (max_frames > 0 && frame == 420))) {
            log_line("MENU: showing the map (level select)");
            fe_start(FE_LEVEL_SELECT);
            on_map = 1;
            in.quit = 0;
        }
        /* then the shop: automatic at frame 780, by hand on O */
        if (on_map && !on_shop && (in.quit || (max_frames > 0 && frame == 780))) {
            log_line("MENU: showing the shop (upgrades)");
            fe_start(FE_BUY);
            on_shop = 1;
            in.quit = 0;
        }
        /* then options and the save screen: automatic at 1080 / 1260, by hand on O */
        if (on_shop == 1 && (in.quit || (max_frames > 0 && frame == 1080))) {
            log_line("MENU: showing the options");
            fe_start(FE_OPTIONS);
            on_shop = 2;
            in.quit = 0;
        }
        if (on_shop == 2 && (in.quit || (max_frames > 0 && frame == 1260))) {
            log_line("MENU: showing the save screen");
            fe_start(FE_SAVE);
            on_shop = 3;
            in.quit = 0;
        }
        if (on_shop == 3 && (in.quit || (max_frames > 0 && frame == 1440))) {
            /* the results, with a made-up level's outcome to count (3 / 5 / 8 / 12 kills of grades
               A .. D, 1500 experience) */
            log_line("MENU: showing the results");
            fe_start(FE_END_MISSION);
            static const int32_t kills[4] = { 3, 5, 8, 12 };
            for (int k = 0; k < 4; k++) fe_game.results.count[k] = kills[k];
            fe_game.results.most = 12; fe_game.results.killed = 28;
            fe_game.results.mission_xp = 1500; fe_game.results.mission_max = 2000;
            on_shop = 4;
            in.quit = 0;
        }
        /* then a gallery (right: the next picture), the credits, the start-up's legal text */
        if (on_shop == 4 && (in.quit || (max_frames > 0 && frame == 2040))) {
            log_line("MENU: showing a gallery");
            fe_start(FE_STILLS); on_shop = 5; in.quit = 0;
        }
        if (on_shop == 5 && (in.quit || (max_frames > 0 && frame == 2220))) {
            log_line("MENU: showing the credits");
            fe_start(FE_CREDITS); on_shop = 6; in.quit = 0;
        }
        if (on_shop == 6 && (in.quit || (max_frames > 0 && frame == 2520))) {
            log_line("MENU: showing the start-up");
            fe_start(FE_STARTUP); on_shop = 7; in.quit = 0;
        }
        if (in.quit || (max_frames > 0 && frame >= 2820)) break;
        uint32_t held = 0;
        if (max_frames > 0) {
            for (size_t k = 0; k < sizeof script / sizeof script[0]; k++)
                if (script[k].frame == frame) held |= FE_BIT(script[k].button);
        } else {
            if (in.up) held |= FE_BIT(FE_BTN_UP);
            if (in.down) held |= FE_BIT(FE_BTN_DOWN);
            if (in.left) held |= FE_BIT(FE_BTN_LEFT);
            if (in.right) held |= FE_BIT(FE_BTN_RIGHT);
            if (in.confirm) held |= FE_BIT(FE_BTN_A);
            if (in.next) held |= FE_BIT(FE_BTN_START);
        }
        FeInput fi;
        memset(&fi, 0, sizeof fi);
        fi.held = held;
        fi.pressed = held & ~was;
        fi.repeat = fi.pressed;
        fi.released = was & ~held;
        was = held;
        fi.accept = (fi.pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
        fi.back = (fi.pressed & FE_BIT(FE_BTN_B)) != 0;
        fi.any = fi.pressed != 0;
        fi.connected = 1;
        uint64_t now = plat_ticks_us();
        fi.dt = (float)(now - tlast) / 1e6f;
        if (fi.dt > 0.1f) fi.dt = 0.1f;
        tlast = now;
        int scr = fe_tick(&fi);
        if (scr == FE_MAIN_MENU && fe_game.main_menu.state >= 0 && fe_game.main_menu.state < 4)
            seen[fe_game.main_menu.state]++;
        if (scr == FE_LEVEL_SELECT && fe_game.level_select.step >= 0 && fe_game.level_select.step < 6)
            map_seen[fe_game.level_select.step]++;
        if (scr == FE_BUY) shop_seen[fe_game.buy.dialog != BUY_DLG_NONE]++;
        int w, h;
        plat_video_drawable_size(&w, &h);
        gfx_gl_begin_frame(w, h, 0, 0, 0);
        if (scr == FE_MAIN_MENU || scr == FE_LEVEL_SELECT || scr == FE_BUY || scr == FE_OPTIONS || scr == FE_SAVE ||
            scr == FE_END_MISSION || scr == FE_STILLS || scr == FE_CREDITS || scr == FE_STARTUP)
            fe_gl_render(w, h, fi.dt);
        if (scr == FE_OPTIONS) opt_frames++;
        if (scr == FE_SAVE) save_seen[fe_game.save.step == SL_CONFIRM]++;
        plat_video_present();
    }
    double secs = (plat_ticks_us() - t0) / 1e6;
    log_line("MENU: %d frames in %.1f s = %.1f frames per second; frames in the menu %d, press start %d, "
             "difficulty %d; last choice %d, difficulty %d; GL error 0x%x", frame, secs, frame / secs, seen[MM_MENU],
             seen[MM_PRESS_START], seen[MM_DIFFICULTY], fe_game.main_menu.item, fe_game.main_menu.difficulty,
             (unsigned)glGetError());
    log_line("MENU: the map: frames on the map %d, in its menu %d, choosing a hero %d; place %d, dialog %d",
             map_seen[LS_MAP], map_seen[LS_MENU], map_seen[LS_CHARACTER] + map_seen[LS_CONFIRM_YES] + map_seen[LS_CONFIRM_NO],
             fe_game.level_select.item, fe_game.level_select.in_menu);
    log_line("MENU: the shop: frames %d, with its question up %d; tab %d, row %d", shop_seen[0], shop_seen[1],
             fe_game.buy.tab, (int)fe_game.buy.list.current);
    log_line("MENU: options %d frames (row %d, sound mode %d); save %d frames, its question %d (row %d)", opt_frames,
             fe_game.options.row, fe_settings.sound_mode, save_seen[0], save_seen[1], fe_game.save.row);
    log_line("MENU: last: gallery picture %d, the start-up's step %d", fe_game.stills.picture, fe_game.startup.step);
    log_line("MENU: results: step %d, counted %d / %d / %d / %d, experience %d, grade %d", fe_game.results.step,
             (int)fe_game.results.shown[0], (int)fe_game.results.shown[1], (int)fe_game.results.shown[2],
             (int)fe_game.results.shown[3], (int)fe_game.results.xp_given, fe_game.results.grade);
    fe_hooks.draw = NULL;
    fe_gl_free();
    for (int k = 0; k < 15; k++) {
        int w, h;
        plat_video_drawable_size(&w, &h);
        gfx_gl_begin_frame(w, h, 0, 0, 0);
        plat_video_present();
    }
}

/* Part 0: a video, the game's Weathertop cut-scene (video/wea1_2.mp4, made from the Xbox Bink
   file by tools/formats/video.py): to its end or X; automatic runs 300 frames, muted. Then 15
   black frames. By hand it comes first; automatic runs play it after the levels, at the end:
   Vita3K gives the player's decoder a made-up address for its working memory
   (sceCodecEngineAllocMemoryFromUnmapMemBlock "fake vaddr"), and after a video the level tour
   went down in Vita3K in every run (5 runs, at levels 2-12). */
static void video_part(int max_frames)
{
    const char *vid = "video/wea1_2.mp4";
    plat_sound_mute(max_frames > 0);
    if (plat_movie_open(vid) == 0) {
        log_line("VIDEO: %s playing", vid);
        PlatInput vi = { 0 };
        int vf = 0, pics = 0, vw = 0, vh = 0, vpeak = 0;
        uint64_t tv0 = plat_ticks_us();
        snd_peak();
        for (;; vf++) {
            plat_poll_input(&vi);
            if (vi.quit || vi.confirm || (max_frames > 0 && vf >= 300)) break;
            int r = plat_movie_update();
            if (r == 0 && vf > 30) break;   /* played to the end */
            if (r == 2) pics++;
            int w, h;
            plat_video_drawable_size(&w, &h);
            gfx_gl_begin_frame(w, h, 0, 0, 0);
            unsigned mt = plat_movie_texture(&vw, &vh);
            if (mt) {   /* the 4:3 picture at full height in the middle */
                screen2d_begin(w, h);
                float x0 = (screen2d_width() - 640.0f) * 0.5f;
                screen2d_quad(mt, x0, 0, x0 + 640.0f, 480.0f, 0, 0, 1, 1, 0xffffffffu, 0);
                screen2d_end();
            }
            plat_video_present();
            int p = snd_peak();
            if (p > vpeak) vpeak = p;
        }
        double vs = (plat_ticks_us() - tv0) / 1e6;
        log_line("VIDEO: %d frames in %.1f s, %d pictures of %d x %d, at %.1f s of the video; loudest sound %d of 32767%s; GL error 0x%x",
                 vf, vs, pics, vw, vh, plat_movie_time_ms() / 1000.0, vpeak,
                 max_frames > 0 ? " (muted: automatic run)" : "", (unsigned)glGetError());
        plat_movie_close();
        for (int k = 0; k < 15; k++) {
            int w, h;
            plat_video_drawable_size(&w, &h);
            gfx_gl_begin_frame(w, h, 0, 0, 0);
            plat_video_present();
        }
    } else log_line("VIDEO: no %s (part 0 skipped)", vid);
}

static int gl_test(int max_frames)
{
    if (plat_video_init("LOTR", 960, 544) != 0) { log_line("GL: vitaGL did not start"); return 1; }
    log_line("GL: %s", gfx_gl_describe());
    if (g_menu_only) {   /* autotest.txt "menu": the front end only */
        log_line("GL: the front end only (autotest.txt)");
        menu_part(max_frames);
        for (int k = 0; k < 15; k++) { gfx_gl_begin_frame(960, 544, 0, 0, 0); plat_video_present(); }
        plat_video_shutdown();
        return 1;
    }
    pixel_shader_test();
    vertex_shader_test();
    if (gl_scene_init() != 0) { log_line("GL: texture upload failed"); return 1; }
    /* Part 3: the textures of one Xbox level (ux0:data/lotr/xbox/Worlds/01weat1.bfa, if copied),
       uploaded with gfx_gl_texture_xbox: DXT stays compressed (the Vita's GPU reads it). */
    size_t xb_size = 0;
    uint8_t *xb = plat_file_load("xbox/Worlds/01weat1.bfa", &xb_size);
    TexGallery gal;
    int have_gallery = 0, page = 0, was_l = 0, was_r = 0;
    if (xb && tex_gallery_load(&gal, xb, xb_size) == 0) {
        log_line("TEXTURES: %d Xbox textures of 01weat1.bfa uploaded (%d compressed DXT) in %.2f s, %s",
                 gal.count, gal.compressed, gal.upload_s, gal.error_tex < 0 ? "no GL error" : "GL ERROR");
        if (gal.error_tex >= 0) {
            const XbTexture *t = &gal.tex[gal.error_tex];
            log_line("GL error 0x%x at texture %d (%dx%d %s, %d mips)", gal.gl_error, gal.error_tex,
                     t->w, t->h, xbtex_format_name(t->format), t->mips);
        }
        have_gallery = 1;
    } else {
        log_line("TEXTURES: no Xbox level file at %s/xbox/Worlds/01weat1.bfa (texture test skipped)", plat_data_root());
    }
    /* Part 4: the level itself (the same file), drawn by world_gl.c */
    XbWorld world;
    WorldGL wgl;
    XbProps props;
    PropsGL pgl;
    int have_world = 0, have_props = 0;
    float eye[3] = { 0 }, yaw = 0, pitch = -0.2f, diag = 1;
    if (xb && xbworld_load_bundle(&world, xb, xb_size) == 0) {
        while (glGetError() != GL_NO_ERROR) {}
        world_gl_cloud_far = world_gl_mission_far("01weat1.bfa");
        if (world_gl_init(&wgl, &world) == 0) {
            GLenum err = glGetError();
            log_line("WORLD: 01weat1 %d leaves, %d batches, %u vertices, %d plants, %d water, sky %d, clouds %d; "
                     "uploaded in %.2f s (%d textures, %d compressed), GL error 0x%x",
                     world.leaf_count, world.batch_count, world.header_vertices, world.plant_count, world.water_count,
                     world.sky_count, world.cloud_count, wgl.upload_s, wgl.textures, wgl.compressed, (unsigned)err);
            have_world = 1;
            if (xbprops_load_bundle(&props, xb, xb_size) == 0 && props_gl_init(&pgl, &props, &world) == 0) {
                wgl.after_level = (void (*)(void *, const float *))props_gl_draw;
                wgl.after_ctx = &pgl;
                have_props = 1;
                log_line("PROPS: %d models, %d placed, GL error 0x%x", props.prop_count, props.placed_count,
                         (unsigned)glGetError());
            }
            diag = sqrtf((world.max[0] - world.min[0]) * (world.max[0] - world.min[0]) +
                         (world.max[1] - world.min[1]) * (world.max[1] - world.min[1]));
            eye[0] = (world.min[0] + world.max[0]) / 2;
            eye[1] = (world.min[1] + world.max[1]) / 2;
            eye[2] = world.min[2] + (world.max[2] - world.min[2]) * 0.6f;
        } else {
            log_line("WORLD: the world renderer did not start");
            xbworld_free(&world);
        }
    }
    /* Part 5: the level's characters, animated (chars_gl.c) */
    XbChars chars;
    int chars_live = 0;                 /* chars holds a loaded bundle (freed after part 5) */
    CharGL cgl[8];
    int cidx[8], nchars = 0;
    if (xb && xbchars_load_bundle(&chars, xb, xb_size) == 0) {
        chars_live = 1;
        while (glGetError() != GL_NO_ERROR) {}
        for (int m = 0; m < chars.models && nchars < 8; m++) {
            if (chars.model_set[m] < 0) continue;
            if (char_gl_init(&cgl[nchars], &chars, m, xb, xb_size) != 0) break;
            if (have_world) char_gl_level_light(&cgl[nchars], &world);
            cidx[nchars++] = m;
        }
        log_line("CHARACTERS: %d animated models of 01weat1, GL error 0x%x", nchars, (unsigned)glGetError());
    }
    /* part 5's two torches: Weathertop's particle effect 6 (a flame with rising smoke) either side
       of the characters - run by the game's own particle code (src/game/fx, the particles
       session's port) and drawn through its drawing (pfx_draw.c) by pfxdraw_gl.c */
    static PfxDrawGL pfxd;
    int have_pfx = 0;
    double us_pfx_tick = 0;
    int debris = -1, most_meshes = 0;   /* part 5: effect 352 again every 4 s */
    float debris_t = 0;
    static ShadowGL shadows;
    int have_shadows = nchars && shadow_gl_init(&shadows) == 0, shadow_tris = 0;
    if (have_shadows) log_line("SHADOWS: stencil bits %d", shadows.stencil_bits);
    if (xb && nchars) {
        while (glGetError() != GL_NO_ERROR) {}
        if (pfxdraw_gl_load(&pfxd, xb, xb_size) == 0) {
            pfxdraw_gl_hook_lights();
            float side = (nchars + 1) * 2.0f;
            float o0[3] = { -side, 0.0f, 1.6f }, o1[3] = { side, 0.0f, 1.6f };
            have_pfx = pfxdraw_effect_start(6, o0) >= 0 && pfxdraw_effect_start(6, o1) >= 0;
            float o2[3] = { 0.0f, -3.0f, 0.5f };
            debris = pfxdraw_effect_start(352, o2);   /* flying debris: mesh particles (props) */
        }
        log_line("PARTICLES (game code): %d textures of 01weat1; torches %s, effect lights %d, GL error 0x%x",
                 pfxd.ntex, have_pfx ? "on" : "off", pfxdraw_effects_lights(), (unsigned)glGetError());
    }
    int char_k = 0, char_frames = 0;
    uint64_t tc = 0;
    /* Part 6: the Gates of Moria (02gate2.bfa): snow and the rippling lake. Part 7: the courtyard of
       Helm's Deep (20yard1.bfa): rain leaning with the wind, splashes, drops on the lens in gusts.
       Both from ux0:data/lotr/xbox/Worlds/ if copied. */
    static LevelScene gates, yard, browse;
    static const char *const LEVELS[] = { "00isul1.bfa", "01weat1.bfa", "02gate2.bfa", "04balin1.bfa",
        "13amon1.bfa", "14fang2.bfa", "16rohan1.bfa", "16rohan2.bfa", "16rohan3.bfa", "17top1.bfa",
        "18hole1.bfa", "20yard1.bfa", "21orth1.bfa", "21orth2.bfa" };
    int nlevels = (int)(sizeof LEVELS / sizeof LEVELS[0]), level = -1, browse_ok = 1, browse_frames = 0, browse_wait = 0;
    int tour_done = 0;
    scene_load(&gates, "GATES", "02gate2.bfa", -60.0f, -230.0f, 75.0f, 2.0f);
    snprintf(gates.label, sizeof gates.label, "PART 6: 02GATE2");
    /* part 7, the full scene: the courtyard from 8 units above the ground looking north, the
       level's own characters 12 units ahead (full_scene.c, loaded when the part starts) */
    scene_load(&yard, "RAIN", "20yard1.bfa", 31.1f, -96.0f, 20.0f, 1.5708f);
    static FullScene full;
    snprintf(yard.label, sizeof yard.label, "PART 7: 20YARD1");
    yard.pitch = -0.3f;
    yard.no_turn = 1;
    /* a test torch beside the barrels (the levels hold no fixed lights; the game makes them at
       run time): props within 4 units are lit by it (light_gl.h) */
    if (yard.ok) {
        PointLightGL *L = &light_gl_list[0];
        L->pos[0] = 19.5f; L->pos[1] = -75.5f; L->pos[2] = 14.5f;
        L->col[0] = 0.12f; L->col[1] = 0.06f; L->col[2] = 0.015f;
        L->range = 4.0f;
        light_gl_count = 1;
    }
    if (max_frames <= 0) video_part(max_frames);   /* by hand: the video first */
    if (max_frames <= 0) menu_part(max_frames);    /* then the main menu */
    /* phases: 0 the square, 1 the texture gallery, 2 the world; X goes to the next one.
       Automatic mode: max_frames each for 0 and 1, then 300 frames of the world turning. */
    PlatInput in = { 0 };
    int result = -1, phase = 0;
    int world_frames = 0, draws_max = 0;
    long long draws_sum = 0;
    uint64_t t0 = plat_ticks_us(), tw = 0, tlast = t0;
    /* the automatic schedule, fixed at the start (parts are freed as the test moves on) */
    const int a_world = max_frames * 2 + (have_world ? 300 : 0), a_chars = a_world + (nchars ? 300 : 0);
    const int a_gates = a_chars + (gates.ok ? 300 : 0), a_yard = a_gates + (yard.ok ? 480 : 0);
    const int a_end = a_yard + nlevels * 320;     /* part 8: 75 waiting (60 of them the loading screen) + 240 a level */
    for (int frame = 0;; frame++) {
        plat_poll_input(&in);
        /* automatic: square, gallery max_frames each; world, characters, gates 300 frames each; rain 480
           (its first wind gust, with lens drops, comes after about 3 s) */
        int auto_end = max_frames > 0 && frame >= a_end;
        if (in.quit || auto_end || tour_done) break;
        int next = in.confirm || (max_frames > 0 && (frame == max_frames || frame == max_frames * 2 ||
                                                     (have_world && frame == a_world) || (nchars && frame == a_chars) ||
                                                     (gates.ok && frame == a_gates) || frame == a_yard));
        if (next) {
            do phase = (phase + 1) % 7;
            while ((phase == 1 && !have_gallery) || (phase == 2 && !have_world) || (phase == 3 && !nchars) ||
                   (phase == 4 && !gates.ok) || (phase == 5 && !yard.ok) || (phase == 6 && !browse_ok));
            {   /* the heap at each part's start (where the memory goes) */
                struct mallinfo hm = mallinfo();
                log_line("HEAP: part %d starts with %.1f MB in use", phase + 1, hm.uordblks / 1048576.0);
            }
            if (phase == 1) log_line("showing the texture gallery (%d pages)", gal.pages);
            if (phase == 4) { log_line("showing the gates of Moria"); scene_start(&gates); }
            if (phase == 5) {
                log_line("showing the rain at Helm's Deep: the full scene");
                if (yard.ok && !yard.full) {
                    float dir[2] = { cosf(yard.yaw), sinf(yard.yaw) };
                    while (glGetError() != GL_NO_ERROR) {}
                    if (full_scene_load(&full, yard.buf, yard.size, &yard.world, yard.eye, dir, 1) == 0) yard.full = &full;
                    /* two decals (SetDecal's dark splats) on the flagstones: the courtyard has no
                       decal textures, Rohan 1's are borrowed */
                    size_t dsz = 0;
                    uint8_t *db = plat_file_load("xbox/Worlds/16rohan1.bfa", &dsz);
                    if (db) { world_gl_decal_textures(&yard.gl, db, dsz); plat_free(db); }
                    for (int k = 0; k < 2; k++) {
                        float p[3] = { yard.eye[0] + dir[0] * (8.0f + 6.0f * k) - dir[1] * (k ? -5.0f : 4.0f),
                                       yard.eye[1] + dir[1] * (8.0f + 6.0f * k) + dir[0] * (k ? -5.0f : 4.0f), 0 };
                        p[2] = yard.world.rain.nx ? (float)weather_impact(&yard.world.rain, p[0], p[1]) : yard.eye[2] - 8.0f;
                        world_gl_decal_add(&yard.gl, k ? 2 : 0, 7.0f, p, 600000, 2000);
                    }
                    log_line("RAIN: decal textures %s, %d decals", yard.gl.decal_tex[0] ? "loaded" : "missing", yard.gl.decal_count);
                    log_line("RAIN: full scene %d characters, shadows %s, torch %s, GL error 0x%x", full.nch,
                             full.have_sh ? "on" : "off", full.have_pd ? "on" : "off", (unsigned)glGetError());
                }
                /* the player's HUD: the level's HUD textures, the fonts of startup */
                if (!yard.hud_on) {
                    int got = hud_gl_load(yard.buf, yard.size);
                    size_t ssz = 0;
                    uint8_t *sb = plat_file_load("xbox/UI/startup.BFF", &ssz);
                    if (sb) { got += hud_gl_load(sb, ssz); plat_free(sb); }
                    /* the strings: the PS2 startup's (they name the DualShock's buttons, as the
                       Vita's); the buffer is kept */
                    size_t psz = 0;
                    uint8_t *pb = plat_file_load("UI/STARTUP.BFF", &psz);
                    if (pb && hud_strings_find(pb, psz) != 0) plat_free(pb);
                    hud_player_init(yard.hud);
                    yard.hud[8].w = 0;
                    snprintf(yard.hud[26].text, sizeof yard.hud[26].text, "3");
                    yard.hud_on = 1;
                    /* subtitles: the level's cut-scene asset 0xB (Gandalf), from 48 s on its clock */
                    yard.subs_on = hud_subs_find(yard.buf, yard.size, 0xb, &yard.subs) == 0;
                    yard.subs_t = 48.0f;
                    log_line("SUBTITLES: asset 0xb %s, %d lines", yard.subs_on ? "found" : "missing", yard.subs.count);
                    /* the courtyard's sounds: its looping music and ambience, effects in the frame */
                    g_sound_muted = max_frames > 0;
                    plat_sound_mute(g_sound_muted);
                    if (plat_sound_level("20YARD1") == 0) {
                        static const int32_t mus[5] = { -600, -600, -600, -600, -10000 };
                        yard.sound_music = plat_stream_play("20Y1ALT1_L");
                        yard.sound_amb = plat_stream_play("20Y1ALT1_AMBIENT_L");
                        if (yard.sound_music >= 0) plat_stream_set_level(yard.sound_music, mus);
                        if (yard.sound_amb >= 0) plat_stream_set_level(yard.sound_amb, mus);
                        yard.sound_on = 1;
                        int nw, ns, nn;
                        snd_bank_info(&nw, &ns, &nn);
                        log_line("SOUND: 20YARD1: %d effect waves, %d stream waves (%d names); music %d, ambience %d",
                                 nw, ns, nn, yard.sound_music, yard.sound_amb);
                    } else log_line("SOUND: no xbox/SOUND/WB_20YARD1.xwb (sound skipped)");
                    log_line("HUD: %d textures and fonts (fonts 0-4: %d%d%d%d%d%s), GL error 0x%x", got,
                             hud_gl_has_font(0), hud_gl_has_font(1), hud_gl_has_font(2), hud_gl_has_font(3),
                             hud_gl_has_font(4), sb ? "" : "; no xbox/UI/startup.BFF", (unsigned)glGetError());
                }
                /* a cut-scene opening: fade in from black over 4 s (slow enough for run_vita3k.ps1's
                   screenshot half-way), bars sliding in over 1 s */
                yard.cinema = 1;
                if (g_blur_on) blur_gl_set(0.3f);   /* as the cut-scenes' screenMotionBlur (0.2 - 0.4 mostly) */
                hud_set_in_game_fader(4.0f, 1);   /* SetInGameFader(4, "fade in") */
                hud_letterbox_on(1.0f);
                scene_start(&yard);
            }
            if (phase == 6) { log_line("showing every level (TRIANGLE: next)"); level = -1; in.next = 1;
                blur_gl_set(0); blur_gl_free(); }
            if (phase != 6 && browse.buf) scene_free(&browse);
            /* a part's level is freed once the test moves on (graphics memory: vitaGL has what the
               app's 128 MB heap leaves; four levels at once crashed Vita3K in part 8) */
            if ((phase == 5 || phase == 6) && gates.buf) scene_free(&gates);
            if (phase == 6 && yard.full) { full_scene_free(&full); yard.full = NULL; }
            /* the HUD's textures and fonts stay loaded, as in the game */
            if (phase == 6 && yard.hud_on) yard.hud_on = 0;
            if (phase == 6 && yard.sound_on) {   /* the courtyard's sound stops with part 7 */
                plat_stream_stop(yard.sound_music);
                plat_stream_stop(yard.sound_amb);
                for (int k = 0; k < SND_VOICES; k++) plat_sfx_stop(k);
                yard.sound_on = 0;
            }
            if (phase == 6 && yard.buf) scene_free(&yard);
            /* the same for parts 3-5 once passed: part 8 needs the memory for whole levels */
            if (phase >= 2 && have_gallery) { tex_gallery_free(&gal); have_gallery = 0; }
            if (phase >= 3 && have_world) {
                if (have_props) { props_gl_free(&pgl); xbprops_free(&props); have_props = 0; }
                world_gl_free(&wgl); xbworld_free(&world); have_world = 0;
            }
            if (phase >= 4 && chars_live) {
                for (int k = 0; k < nchars; k++) char_gl_free(&cgl[k]);
                xbchars_free(&chars); chars_live = 0; nchars = 0;
                if (have_pfx) { pfxdraw_effects_stop(); pfxdraw_gl_free(&pfxd); have_pfx = 0; }
                if (have_shadows) { shadow_gl_free(&shadows); have_shadows = 0; }
            }
            if (phase >= 4 && xb && !have_gallery && !have_world && !chars_live) { plat_free(xb); xb = NULL; }
            if (phase == 3) { log_line("showing the characters"); char_frames = 0; tc = plat_ticks_us(); }
            if (phase == 2) { log_line("showing the world"); world_frames = 0; draws_sum = 0; draws_max = 0; tw = plat_ticks_us(); }
        }
        uint64_t now = plat_ticks_us();
        float dt = (now - tlast) / 1e6f;
        tlast = now;
        if (dt > 0.1f) dt = 0.1f;
        int w, h;
        plat_video_drawable_size(&w, &h);
        if (phase == 1) {
            if (in.right && !was_r && page + 1 < gal.pages) page++;
            if (in.left && !was_l && page > 0) page--;
            was_l = in.left; was_r = in.right;
            tex_gallery_draw(&gal, page, w, h);
            plat_video_present();
            continue;
        }
        was_l = in.left; was_r = in.right;
        if (phase == 6) {
            /* the next level on TRIANGLE (automatic: every 240 frames): free the old one, show 15
               black frames while vitaGL releases its memory (loading at once crashed Vita3K), then
               load - only one level is in memory */
            if ((in.next || (max_frames > 0 && browse_frames >= 240)) && !browse_wait) {
                if (browse.ok && browse.frames > 0) {
                    double secs = (plat_ticks_us() - browse.t0) / 1e6;
                    log_line("LEVEL: %s %d frames in %.1f s = %.1f frames per second; %d draws, GL error 0x%x",
                             browse.file, browse.frames, secs, browse.frames / secs, browse.gl.draws,
                             (unsigned)glGetError());
                    if (g_haze_on && browse.have_props && browse.props.haze_count)
                        log_line("LEVEL: %s %d heat haze objects, most drawn in a frame %d", browse.file,
                                 browse.props.haze_count, browse.haze_most);
                    if (browse.have_props && browse.props.glow_count)
                        log_line("LEVEL: %s %d light glow (%s), most coverage seen %d of 255", browse.file,
                                 browse.props.glow_count, browse.props.glows[0].name, browse.glow_best);
                }
                /* the automatic tour ends after its last level, without a level change after it
                   (half-made, cut off by the frame limit, it was followed by Vita3K going down
                   in 3 runs out of 7); the clean-up frees the level */
                if (max_frames > 0 && level == nlevels - 1) { tour_done = 1; continue; }
                scene_free(&browse);
                browse_wait = 75;   /* 60 frames of the loading screen, then 15 black */
                /* the game's loading screen meanwhile (screens 0-4 in turn; UI/loadl2..6.BFF) */
                char lf[64];
                int scr = (level + 1) % 5;
                snprintf(lf, sizeof lf, "UI/%s.BFF", load_screen_file(scr, 1));   /* the PS2 screens */
                size_t lsz = 0;
                uint8_t *lb = plat_file_load(lf, &lsz);
                if (lb) { load_screen_open(&lscr, scr, lb, lsz); plat_free(lb); }
                if (!lscr_logged) {
                    lscr_logged = 1;
                    log_line("LOADING: screen %d (%s): %d textures, strings %s, GL error 0x%x", scr, lf, lscr.ntex,
                             hud_string(800) ? "found" : "missing", (unsigned)glGetError());
                }
            }
            if (browse_wait > 0) {
                if (g_scene_trace && browse_wait == 75) log_line("LEVEL: waiting");
                gfx_gl_begin_frame(w, h, 0, 0, 0);
                /* the screen's textures go 15 frames before the level loads, so that vitaGL has
                   released them: freed right before the load, or kept during it, Vita3K went down
                   loading 21ORTH1 after 20YARD1, every time (4 runs) */
                if (browse_wait == 15) load_screen_free(&lscr);
                if (lscr.screen >= 0) {
                    screen2d_begin(w, h);
                    load_screen_draw(&lscr);
                    screen2d_end();
                }
                plat_video_present();
                if (g_scene_trace && browse_wait == 1) log_line("LEVEL: waited");
                if (--browse_wait > 0) continue;
                int tries = 0;
                do { level = (level + 1) % nlevels; scene_load(&browse, "LEVEL", LEVELS[level], 0, 0, 0, 0); }
                while (!browse.ok && ++tries < nlevels && (scene_free(&browse), 1));
                if (!browse.ok) { browse_ok = 0; log_line("LEVEL: no Xbox level files (part 8 skipped)"); continue; }
                if (browse.world.has_start) {
                    for (int k = 0; k < 3; k++) browse.eye[k] = browse.world.start_pos[k];
                    browse.eye[2] += 1.5f;
                    browse.yaw = browse.world.start_yaw;
                } else {
                    browse.eye[0] = (browse.world.min[0] + browse.world.max[0]) / 2;
                    browse.eye[1] = (browse.world.min[1] + browse.world.max[1]) / 2;
                    browse.eye[2] = browse.world.min[2] + (browse.world.max[2] - browse.world.min[2]) * 0.6f;
                }
                browse.pitch = -0.15f;
                if (browse.have_props && browse.props.glow_count) {
                    /* a light glow: from above CameraStart (Rohan 1's sun is behind a hill from the
                       ground), facing it, without turning */
                    const float *gp = browse.props.glows[0].pos;
                    browse.eye[2] = gp[2] + 12.0f;
                    float dx = gp[0] - browse.eye[0], dy = gp[1] - browse.eye[1];
                    browse.yaw = atan2f(dy, dx);
                    browse.pitch = atan2f(gp[2] - browse.eye[2], sqrtf(dx * dx + dy * dy)) + 0.05f;
                    browse.no_turn = 1;
                }
                struct mallinfo mi = mallinfo();
                log_line("LEVEL: showing %s (%d of %d)%s; heap in use %.1f MB", LEVELS[level], level + 1, nlevels,
                         browse.world.has_start ? " from CameraStart" : "", mi.uordblks / 1048576.0);
                snprintf(browse.label, sizeof browse.label, "LEVEL %d OF %d: %.20s", level + 1, nlevels, LEVELS[level]);
                scene_start(&browse);
                browse_frames = 0;
            }
            browse_frames++;
            scene_frame(&browse, &in, dt, w, h, max_frames > 0);
            continue;
        }
        if (phase == 4 || phase == 5) {
            scene_frame(phase == 4 ? &gates : &yard, &in, dt, w, h, max_frames > 0);
            continue;
        }
        if (phase == 3) {
            /* LEFT / RIGHT: previous / next animation of every character (automatic: every 2 s) */
            if (in.right && !was_r) char_k++;
            if (in.left && !was_l) char_k--;
            was_l = in.left; was_r = in.right;
            float t = (plat_ticks_us() - tc) / 1e6f;
            if (max_frames > 0) char_k = (int)(t / 2.0f);
            gfx_gl_begin_frame(w, h, 0.32f, 0.36f, 0.42f);
            /* a little from above, onto a ground for the shadows */
            float cd = 7.0f + nchars * 2.5f, cpitch = -0.35f;
            float ceye[3] = { 0, -cd * cosf(cpitch), 3.2f - cd * sinf(cpitch) }, cvp[16];
            world_gl_camera(cvp, ceye, 1.5708f, cpitch, 60.0f, (float)w / h, 0.1f, 500.0f);
            static const float gc[3] = { 0, 0, 0 }, grey[3] = { 0.30f, 0.30f, 0.32f };
            if (have_shadows) shadow_gl_ground(&shadows, cvp, gc, (nchars + 2) * 4.0f, grey);
            shadow_tris = 0;
            if (have_shadows) shadow_gl_begin(&shadows);
            /* the two torches light the characters as the game's point lights do (0x2D840):
               warm, range 8 - the outer characters (4 units away) get 0.75 of it, the middle
               one none; the list is swapped in for this part only */
            PointLightGL keep_l[2];
            int keep_n = light_gl_count;
            memcpy(keep_l, light_gl_list, sizeof keep_l);
            if (have_pfx) {
                float side = (nchars + 1) * 2.0f;
                for (int i = 0; i < 2; i++) {
                    PointLightGL *L = &light_gl_list[i];
                    L->pos[0] = i ? side : -side; L->pos[1] = 0.0f; L->pos[2] = 1.6f;
                    L->col[0] = 0.9f; L->col[1] = 0.5f; L->col[2] = 0.15f;
                    L->range = 8.0f;
                }
                light_gl_count = 2;
            }
            for (int k = 0; k < nchars; k++) {
                const XbAnimSet *S = &chars.set[chars.model_set[cidx[k]]];
                int navail = 0;
                for (int a2 = 0; a2 < S->slots; a2++) navail += S->anim[a2] != NULL;
                const XbAnim *A = NULL;
                if (navail) {
                    int want = ((char_k % navail) + navail) % navail;
                    for (int a2 = 0; a2 < S->slots && !A; a2++) if (S->anim[a2] && want-- == 0) A = S->anim[a2];
                }
                float tick = A && A->end ? fmodf(t * (A->rate ? A->rate : 300), (float)A->end) : 0;
                float model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, (k - (nchars - 1) / 2.0f) * 4.0f, 0, 0, 1 };
                char_gl_draw(&cgl[k], A, tick, cvp, model);
                if (have_shadows && cgl[k].set) {
                    shadow_gl_volume(&shadows, cgl[k].model, (const float (*)[16])cgl[k].skin, cgl[k].set->bones,
                                     model, cgl[k].light_pos, cvp);
                    shadow_tris += shadows.triangles;
                }
            }
            memcpy(light_gl_list, keep_l, sizeof keep_l);
            light_gl_count = keep_n;
            if (have_shadows) shadow_gl_darken(&shadows, cgl[0].shadow_keep);
            if (have_pfx) {
                float fwd[3], r[3], u[3];
                world_gl_camera_basis(1.5708f, cpitch, fwd, r, u);
                uint64_t tp = plat_ticks_us();
                debris_t += dt;
                if (debris_t > 4.0f) {
                    debris_t = 0;
                    pfxdraw_effect_stop(debris);
                    float o2[3] = { 0.0f, -3.0f, 0.5f };
                    debris = pfxdraw_effect_start(352, o2);
                }
                pfxdraw_effects_tick(dt);
                us_pfx_tick += (double)(plat_ticks_us() - tp);
                pfxdraw_effects_draw(&pfxd, cvp, ceye, r, u, fwd);
                if (pfxd.meshes > most_meshes) most_meshes = pfxd.meshes;
            }
            plat_video_present();
            if (char_frames % 300 == 299 && have_pfx) {
                log_line("PARTICLES: per frame %.2f ms running the effects, %.2f ms the drawing walk (meshes included), "
                         "%.2f ms GL (%d draws); most mesh particles %d", us_pfx_tick / 300000.0, pfxd.us_collect / 300000.0,
                         pfxd.us_gl / 300000.0, pfxd.draws, most_meshes);
                us_pfx_tick = 0; pfxd.us_collect = 0; pfxd.us_gl = 0;
            }
            if (++char_frames % 300 == 0)
                log_line("CHARACTERS: %d frames in %.1f s = %.1f frames per second (%d skinned models, %d particles, "
                         "%d shadow-volume triangles), GL error 0x%x", char_frames, (plat_ticks_us() - tc) / 1e6,
                         char_frames / ((plat_ticks_us() - tc) / 1e6), nchars, have_pfx ? pfxdraw_effects_alive() : 0, shadow_tris,
                         (unsigned)glGetError());
            continue;
        }
        if (phase == 2) {
            float speed = diag * 0.08f * dt * (in.fast ? 4.0f : 1.0f);
            if (max_frames > 0) yaw += 0.5f * dt;          /* automatic: turn slowly */
            if (in.left) yaw += 1.5f * dt;
            if (in.right) yaw -= 1.5f * dt;
            if (in.up) { eye[0] += cosf(yaw) * speed; eye[1] += sinf(yaw) * speed; }
            if (in.down) { eye[0] -= cosf(yaw) * speed; eye[1] -= sinf(yaw) * speed; }
            if (in.raise) eye[2] += speed;
            if (in.lower) eye[2] -= speed;
            gfx_gl_begin_frame(w, h, 0.45f, 0.55f, 0.7f);
            world_gl_render(&wgl, eye, yaw, pitch, 60.0f, (float)w / h, diag * 0.0005f, diag * 2.0f,
                            (plat_ticks_us() - tw) / 1e6f);
            plat_video_present();
            world_frames++;
            draws_sum += wgl.draws;
            if (wgl.draws > draws_max) draws_max = wgl.draws;
            if (world_frames % 300 == 0) {
                double secs = (plat_ticks_us() - tw) / 1e6;
                log_line("WORLD: %d frames in %.1f s = %.1f frames per second; draws per frame %lld average, %d most; "
                         "last frame %d leaves, %d strip triangles", world_frames, secs, world_frames / secs,
                         draws_sum / world_frames, draws_max, wgl.leaves_drawn, wgl.triangles);
            }
            continue;
        }
        gl_scene_draw(frame, w, h);
        if (frame == 60) {
            char msg[256];
            result = gl_scene_check(w, h, msg, sizeof msg);
            log_line("GL selftest %s: %s", result == 0 ? "passed" : result > 0 ? "unknown" : "FAILED", msg);
            log_line("GL: 60 frames in %.2f s", (plat_ticks_us() - t0) / 1e6);
        }
        plat_video_present();
    }
    log_line("GL: test over, freeing");
    g_scene_trace = 1;
    scene_free(&browse);
    load_screen_free(&lscr);
    if (yard.full) { full_scene_free(&full); yard.full = NULL; }
    scene_free(&yard);
    scene_free(&gates);
    for (int k = 0; k < nchars; k++) char_gl_free(&cgl[k]);
    if (chars_live) xbchars_free(&chars);
    if (have_pfx) { pfxdraw_effects_stop(); pfxdraw_gl_free(&pfxd); }
    if (have_shadows) shadow_gl_free(&shadows);
    if (have_props) { props_gl_free(&pgl); xbprops_free(&props); }
    if (have_world) { world_gl_free(&wgl); xbworld_free(&world); }
    if (have_gallery) tex_gallery_free(&gal);
    plat_free(xb);
    gl_scene_free();
    /* the shared water texture last, then 15 black frames for vitaGL to release it before it is
       shut down (kept to the end, Vita3K went down here in 2 runs out of 5) */
    world_gl_free_shared();
    weather_gl_free_shared();
    gl_api_free_shared();
    for (int k = 0; k < 15; k++) { gfx_gl_begin_frame(960, 544, 0, 0, 0); plat_video_present(); }
    if (max_frames > 0) menu_part(max_frames);     /* automatic: the menu and the video last: */
    if (max_frames > 0) video_part(max_frames);    /* before the tour, Vita3K went down loading level 2 */
    log_line("GL: freed, shutting vitaGL down");
    plat_video_shutdown();
    return result;
}

/* ---- main ---------------------------------------------------------------------------- */

static uint32_t wait_buttons(uint32_t mask)
{
    SceCtrlData pad, prev;
    memset(&prev, 0, sizeof prev);
    sceCtrlPeekBufferPositive(0, &prev, 1);
    for (;;) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~prev.buttons & mask;
        if (pressed) return pressed;
        prev = pad;
        sceKernelDelayThread(16 * 1000);
    }
}

/* autotest.txt "play <options>": the automatic play-through of tests/playthrough.c (start-up,
 * main menu, all levels, results, shop, map; headless) on the Xbox data in ux0:data/lotr/xbox,
 * saves in ux0:data/lotr/ptsaves; its lines go to the log as "PT: ...". */
static void play_line(const char *line) { log_line("PT: %s", line); }
static int play_part(char *args)
{
    char *argv[32] = { "playthrough", "ux0:data/lotr/xbox", "ux0:data/lotr/ptsaves" };
    int argc = 3;
    for (char *t = strtok(args, " \t\r\n"); t && argc < 32; t = strtok(NULL, " \t\r\n")) argv[argc++] = t;
    playthrough_out = play_line;
    return playthrough_run(argc, argv);
}

int main(void)
{
    scePowerSetArmClockFrequency(444);
    plat_set_data_root(PLAT_VITA_DATA_ROOT);
    plat_vita_log_open();
    psvDebugScreenInit();
    g_screen = 1;
    say("LOTR Two Towers - Vita test, built " BUILD_STAMP);
    say("data folder: %s", plat_data_root());
    save_test();
    say("");

    if (vm_init(0x400000) != 0) { say("not enough memory for game memory"); goto end; }
    {   /* autotest.txt "play ...": only the play-through */
        char head[256] = { 0 };
        PlatFile *f = plat_file_open("autotest.txt");
        if (f) { plat_file_read(f, head, sizeof head - 1); plat_file_close(f); }
        if (memcmp(head, "play", 4) == 0) {
            say("autotest.txt: the play-through (log lines PT: ...)");
            int r = play_part(head + 4);
            log_line("ALL DONE (play-through, exit %d)", r);
            plat_vita_log_close();
            sceKernelExitProcess(0);
            return 0;
        }
    }
    for (int i = 0; i < 512; i++) lua_lib[i] = stub_lib;
    machine_bindings_install();
    int bad = check_levels();
    log_line("LEVELS DONE: %s", bad == 0 ? "ok" : bad < 0 ? "no data" : "some failed");

    say("");
    say("Press X for the graphics test (O or START quits there). Press O or START to quit now.");
    PlatFile *auto_file = plat_file_open("autotest.txt");
    int automatic = auto_file != NULL;
    if (auto_file) {   /* "menu ...": only the front end's part (a quick check of the menus) */
        char head[8] = { 0 };
        plat_file_read(auto_file, head, 4);
        g_menu_only = memcmp(head, "menu", 4) == 0;
    }
    plat_file_close(auto_file);
    if (automatic) say("autotest.txt found: graphics test starts by itself");
    if (automatic || (wait_buttons(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START) & SCE_CTRL_CROSS)) {
        log_line("starting the graphics test");
        int r = gl_test(automatic ? 120 : 0);
        log_line("ALL DONE (levels %s, graphics %s)", bad == 0 ? "ok" : "not ok",
                 r == 0 ? "ok" : r > 0 ? "not checked" : "not ok");
        plat_vita_log_close();
        sceKernelExitProcess(0);
        return 0;
    }
end:
    log_line("ALL DONE (levels only)");
    plat_vita_log_close();
    sceKernelExitProcess(0);
    return 0;
}
