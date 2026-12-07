/* PS Vita backend, window part: vitaGL on the 960x544 screen + the buttons (platform.h,
   "window + OpenGL context"). Drawing goes through gfx_gl.c, the same code as on the PC.
   vitaGL builds its fixed-function shaders at run time with the system's shader compiler,
   so ur0:data/libshacccg.suprx must be installed (docs/vita-testing.md). */
#include "platform.h"

#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <vitaGL.h>
#include <vitashark.h>

#define SCREEN_W 960
#define SCREEN_H 544

/* The programs for the pixels in the graphics chip's lower precision, enough for colours and much quicker (vitaGL has one setting for all its
   programs, and the corners' places need the full one): vitaGL's call of the compiler goes through here (--wrap, CMakeLists.txt) */
int plat_full_precision;            /* game.txt "full-precision" (tests) */
SceGxmProgram *__real_shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t math, int32_t precision, int32_t ints);
SceGxmProgram *__wrap_shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t math, int32_t precision, int32_t ints)
{
    if (type == SHARK_FRAGMENT_SHADER && !plat_full_precision) { opt = SHARK_OPT_UNSAFE; math = precision = ints = 1; }
    return __real_shark_compile_shader_extended(src, size, type, opt, math, precision, ints);
}

int             plat_keep_awake = 1;    /* tell the system each frame that the game is in use (main.c: off in the menus) */
int             plat_msaa = 4;      /* samples a pixel when the video starts (4: smoothed edges; game.txt LOTR_MSAA=0: plain) */
static int      g_ready;
static uint32_t g_prev_buttons;

int plat_video_init(const char *title, int w, int h)
{
    (void)title; (void)w; (void)h;
    if (g_ready) return 0;
    /* 8 MB pool for vitaGL's immediate-mode / client-array copies; other memory on demand.
       vglInit* returns GL_FALSE also when it only fell back to smaller pools (seen in an earlier port),
       so the result is logged, not treated as failure. */
    /* the physically contiguous memory (26 MB) is left alone: vitaGL never used it, and the films' decoder needs it
       (movie_vita.c). The last size is the system dialogs' (as vglInitExtended). */
    /* smoothed edges: the screen's own samples (the last argument; the graphics chip keeps them in its tile memory and stores the
       mixed picture: no more colour memory, 4 or 2 times the depth's). game.txt: LOTR_MSAA=4 / 2 / 0 */
    const char *ms = getenv("LOTR_MSAA");
    int samples = ms ? atoi(ms) : plat_msaa;
    GLboolean full = vglInitWithCustomThreshold(0x800000, SCREEN_W, SCREEN_H, 0x1000000, 0, 0x10000000, 0x8C6000,
                                                samples >= 4 ? SCE_GXM_MULTISAMPLE_4X : samples >= 2 ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE);
    plat_log(PLAT_LOG_INFO, "vitaGL started%s, %d samples a pixel", full ? "" : " (with smaller memory pools)", samples >= 4 ? 4 : samples >= 2 ? 2 : 1);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);   /* the sticks too (plat_poll_pad) */
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    g_ready = 1;
    return 0;
}

/* vitaGL has no shut-down call: it stays up until the app exits (plat_video_init again
   is then a no-op). */
void plat_video_shutdown(void) {}

void plat_video_drawable_size(int *w, int *h) { *w = SCREEN_W; *h = SCREEN_H; }

void plat_poll_input(PlatInput *in)
{
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t pressed = pad.buttons & ~g_prev_buttons;
    g_prev_buttons = pad.buttons;
    in->confirm = (pressed & SCE_CTRL_CROSS) != 0;
    in->next = (pressed & SCE_CTRL_TRIANGLE) != 0;
    if (pressed & (SCE_CTRL_START | SCE_CTRL_CIRCLE)) in->quit = 1;
    in->left = (pad.buttons & SCE_CTRL_LEFT) != 0;
    in->right = (pad.buttons & SCE_CTRL_RIGHT) != 0;
    in->up = (pad.buttons & SCE_CTRL_UP) != 0;
    in->down = (pad.buttons & SCE_CTRL_DOWN) != 0;
    in->raise = (pad.buttons & SCE_CTRL_RTRIGGER) != 0;
    in->lower = (pad.buttons & SCE_CTRL_LTRIGGER) != 0;
    in->fast = (pad.buttons & SCE_CTRL_SQUARE) != 0;
}

void plat_video_interval(int n) { eglSwapInterval(0, n); }
extern volatile int vita_common_dialog_on;    /* (trophy_vita.c) */
void plat_video_present(void)
{
    extern void plat_vita_events(void);
    plat_vita_events();
    /* the system's idle timer counts the buttons only: without this a film, or a level nobody touches, ends in the system
       dimming the screen and suspending the game (the "freeze" of the tests' own play: the picture stays, the game's clock stops) */
    if (plat_keep_awake) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    plat_crumb(vita_common_dialog_on ? "the swap (a system dialog up)" : "the swap");
    vglSwapBuffers(vita_common_dialog_on ? GL_TRUE : GL_FALSE);    /* (GL_TRUE: the system draws its dialog) */
    plat_crumb("the swap done");
}

void plat_video_memory_line(char *buf, size_t n)
{
    struct mallinfo mi = mallinfo();
    snprintf(buf, n, "C heap %.1f MB used (arena %.1f MB); vitaGL free: RAM %.1f MB, VRAM %.1f MB, phycont %.1f MB",
             mi.uordblks / 1048576.0, mi.arena / 1048576.0, vglMemFree(VGL_MEM_RAM) / 1048576.0,
             vglMemFree(VGL_MEM_VRAM) / 1048576.0, vglMemFree(VGL_MEM_PHYCONT) / 1048576.0);
}

/* ---- the game's pad (platform.h PlatPad) ---------------------------------------------- */

/* a stick byte (0..255, 128 = centre) to -1 .. 1 */
static float stick(unsigned char v) { float f = ((int)v - 128) / 127.0f; return f < -1.0f ? -1.0f : f > 1.0f ? 1.0f : f; }

/* a radial dead zone (about XInput's 0.24), the rest scaled back to 0 .. 1. Full from 0.85 on: the game runs from 0.9 (below it
   the hero walks), and many Vita sticks do not get to 1 all round */
static void dead_zone(float *x, float *y)
{
    float m = sqrtf(*x * *x + *y * *y);
    const float dz = 0.24f;
    if (m < dz) { *x = *y = 0.0f; return; }
    const float full = 0.85f;
    float s = (m > full ? full : m);
    s = (s - dz) / (full - dz) / m;
    *x *= s; *y *= s;
}

int plat_back_touch;

void plat_poll_pad(PlatPad *p)
{
    SceCtrlData pad, ext;
    memset(&pad, 0, sizeof pad);
    memset(&ext, 0, sizeof ext);
    sceCtrlPeekBufferPositive(0, &pad, 1);           /* the Vita's own buttons and sticks */
    /* a PS TV pad's L1 / R1 / L3 / R3. Only on a PS TV: on a Vita this call gives its own L / R as L1 / R1 as well, so L was the left
       trigger and White (the parry before the bow) and R the right trigger and Black (the jump back with the killing move) */
    static int tv = -1;
    if (tv < 0) tv = sceKernelIsPSVitaTV() > 0;
    if (tv && sceCtrlPeekBufferPositiveExt2(0, &ext, 1) >= 0)
        pad.buttons |= ext.buttons & (SCE_CTRL_L1 | SCE_CTRL_R1 | SCE_CTRL_L3 | SCE_CTRL_R3);
    static const struct { uint32_t sce; int bit; } B[] = {
        { SCE_CTRL_CROSS, PAD_A }, { SCE_CTRL_CIRCLE, PAD_B }, { SCE_CTRL_SQUARE, PAD_X },
        { SCE_CTRL_TRIANGLE, PAD_Y }, { SCE_CTRL_START, PAD_START }, { SCE_CTRL_SELECT, PAD_BACK },
        { SCE_CTRL_UP, PAD_UP }, { SCE_CTRL_DOWN, PAD_DOWN }, { SCE_CTRL_LEFT, PAD_LEFT },
        { SCE_CTRL_RIGHT, PAD_RIGHT },
        { SCE_CTRL_LTRIGGER, PAD_LTRIG }, { SCE_CTRL_RTRIGGER, PAD_RTRIG },   /* the Vita's L / R */
        { SCE_CTRL_L1, PAD_WHITE }, { SCE_CTRL_R1, PAD_BLACK },              /* a PS TV pad's L1 / R1 */
        { SCE_CTRL_L3, PAD_LTHUMB }, { SCE_CTRL_R3, PAD_RTHUMB } };
    uint32_t h = 0;
    for (size_t b = 0; b < sizeof B / sizeof B[0]; b++) if (pad.buttons & B[b].sce) h |= 1u << B[b].bit;
    /* the rear touch pad (1920 x 890 on the Vita): left half White, right half Black. Only when asked for (game.txt "back-touch"):
       the fingers rest there, and Black is the jump back */
    SceTouchData t;
    memset(&t, 0, sizeof t);
    if (plat_back_touch && sceTouchPeek(SCE_TOUCH_PORT_BACK, &t, 1) >= 0)
        for (unsigned i = 0; i < t.reportNum && i < 8; i++) h |= 1u << (t.report[i].x < 960 ? PAD_WHITE : PAD_BLACK);
    float lx = stick(pad.lx), ly = -stick(pad.ly), rx = stick(pad.rx), ry = -stick(pad.ry);
    dead_zone(&lx, &ly);
    dead_zone(&rx, &ry);
    p->held = h;
    p->axis[0] = lx; p->axis[1] = ly; p->axis[2] = rx; p->axis[3] = ry;
    p->connected = 1;
}

int plat_pad2_port;

int plat_poll_pad2(PlatPad *p) { return plat_poll_pad_nth(2, p); }

int plat_poll_pad_nth(int n, PlatPad *p)
{
    memset(p, 0, sizeof *p);
    int port = n == 2 ? plat_pad2_port : 0;
    if (port < 1 || port > 4) {
        SceCtrlPortInfo info;
        memset(&info, 0, sizeof info);
        if (sceCtrlGetControllerPortInfo(&info) < 0) return 0;
        int seen = 0;
        port = 0;
        for (int i = 1; i <= 4 && !port; i++)
            if (info.port[i] != SCE_CTRL_TYPE_UNPAIRED && ++seen == n) port = i;
        if (!port) return 0;
    }
    SceCtrlData pad;
    memset(&pad, 0, sizeof pad);
    if (sceCtrlPeekBufferPositiveExt2(port, &pad, 1) < 0) return 0;
    static const struct { uint32_t sce; int bit; } B[] = {
        { SCE_CTRL_CROSS, PAD_A }, { SCE_CTRL_CIRCLE, PAD_B }, { SCE_CTRL_SQUARE, PAD_X },
        { SCE_CTRL_TRIANGLE, PAD_Y }, { SCE_CTRL_START, PAD_START }, { SCE_CTRL_SELECT, PAD_BACK },
        { SCE_CTRL_UP, PAD_UP }, { SCE_CTRL_DOWN, PAD_DOWN }, { SCE_CTRL_LEFT, PAD_LEFT },
        { SCE_CTRL_RIGHT, PAD_RIGHT },
        { SCE_CTRL_LTRIGGER, PAD_LTRIG }, { SCE_CTRL_RTRIGGER, PAD_RTRIG },   /* (a controller's L2 / R2) */
        { SCE_CTRL_L1, PAD_WHITE }, { SCE_CTRL_R1, PAD_BLACK },
        { SCE_CTRL_L3, PAD_LTHUMB }, { SCE_CTRL_R3, PAD_RTHUMB } };
    uint32_t h = 0;
    for (size_t b = 0; b < sizeof B / sizeof B[0]; b++) if (pad.buttons & B[b].sce) h |= 1u << B[b].bit;
    float lx = stick(pad.lx), ly = -stick(pad.ly), rx = stick(pad.rx), ry = -stick(pad.ry);
    dead_zone(&lx, &ly);
    dead_zone(&rx, &ry);
    p->held = h;
    p->axis[0] = lx; p->axis[1] = ly; p->axis[2] = rx; p->axis[3] = ry;
    p->connected = 1;
    return 1;
}
