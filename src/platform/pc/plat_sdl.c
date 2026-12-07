/* PC backend, window part: SDL2 window + OpenGL 1.x context and input (platform.h,
   "window + OpenGL context"). Replaces the Xbox's D3D8 device / present and XInput.
   Drawing goes through gfx_gl.c, the same code the Vita uses with vitaGL. */
#include "platform.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gl_api.h"
#include "sound_mix.h"

static SDL_Window   *g_win;
static SDL_GLContext g_gl;
static SDL_AudioDeviceID g_audio;

/* the sound mixer (sound_mix.c) fills SDL's buffer from SDL's audio thread */
static void audio_cb(void *user, Uint8 *stream, int len)
{
    (void)user;
    snd_mix((int16_t *)stream, len / 4);
}

/* The sound output: 48 kHz stereo 16-bit from the mixer. Not with LOTR_HIDDEN_WINDOW=1 or
   LOTR_NO_SOUND=1 (automated runs make no noise) - except SDL_AUDIODRIVER=disk, which writes
   to the file SDL_DISKAUDIOFILE instead of a device; silence until something plays. */
static void audio_open(int hidden)
{
    const char *no = getenv("LOTR_NO_SOUND"), *drv = getenv("SDL_AUDIODRIVER");
    int to_file = drv && !strcmp(drv, "disk");   /* SDL's file "device": silent, for tests */
    if ((hidden && !to_file) || (no && *no && *no != '0')) return;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { plat_log(PLAT_LOG_ERROR, "SDL audio: %s", SDL_GetError()); return; }
    SDL_AudioSpec want, got;
    SDL_zero(want);
    want.freq = SND_RATE; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
    want.callback = audio_cb;
    g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!g_audio) { plat_log(PLAT_LOG_ERROR, "SDL_OpenAudioDevice: %s", SDL_GetError()); return; }
    SDL_PauseAudioDevice(g_audio, 0);
}

int plat_video_init(const char *title, int w, int h)
{
    SDL_SetMainReady();   /* main() is our own, not SDL_main */
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        plat_log(PLAT_LOG_ERROR, "SDL_Init: %s", SDL_GetError());
        return -1;
    }
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);     /* (the fog's share, for the shadows) */
    /* LOTR_HIDDEN_WINDOW=1: no window on screen (automated runs that only save a picture) */
    const char *hide = getenv("LOTR_HIDDEN_WINDOW");
    Uint32 wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (hide && *hide && *hide != '0') wflags |= SDL_WINDOW_HIDDEN;
    g_win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, wflags);
    if (!g_win) { plat_log(PLAT_LOG_ERROR, "SDL_CreateWindow: %s", SDL_GetError()); return -1; }
    g_gl = SDL_GL_CreateContext(g_win);
    if (!g_gl) { plat_log(PLAT_LOG_ERROR, "SDL_GL_CreateContext: %s", SDL_GetError()); return -1; }
    SDL_GL_SetSwapInterval(1);
    if (gl_api_load(SDL_GL_GetProcAddress) != 0) return -1;   /* OpenGL 2 functions (gl_api.h) */
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) SDL_GameControllerOpen(i);
    audio_open(hide && *hide && *hide != '0');
    return 0;
}

void plat_video_shutdown(void)
{
    if (g_audio) SDL_CloseAudioDevice(g_audio);
    g_audio = 0;
    if (g_gl) SDL_GL_DeleteContext(g_gl);
    if (g_win) SDL_DestroyWindow(g_win);
    g_gl = NULL;
    g_win = NULL;
    SDL_Quit();
}

void plat_video_drawable_size(int *w, int *h) { SDL_GL_GetDrawableSize(g_win, w, h); }

void plat_poll_input(PlatInput *in)
{
    SDL_Event e;
    in->confirm = 0;
    in->next = 0;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: in->quit = 1; break;
        case SDL_KEYDOWN:
            if (e.key.repeat) break;
            if (e.key.keysym.sym == SDLK_ESCAPE) in->quit = 1;
            if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE) in->confirm = 1;
            if (e.key.keysym.sym == SDLK_TAB) in->next = 1;
            break;
        case SDL_MOUSEBUTTONDOWN: in->confirm = 1; break;
        case SDL_CONTROLLERBUTTONDOWN:
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_A) in->confirm = 1;
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_Y) in->next = 1;
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START) in->quit = 1;
            break;
        case SDL_CONTROLLERDEVICEADDED: SDL_GameControllerOpen(e.cdevice.which); break;
        }
    }
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    in->left = k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A];
    in->right = k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D];
    in->up = k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W];
    in->down = k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S];
    in->raise = k[SDL_SCANCODE_E] || k[SDL_SCANCODE_PAGEUP];
    in->lower = k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_PAGEDOWN];
    in->fast = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT];
}

void plat_video_interval(int n) { SDL_GL_SetSwapInterval(n); }
void plat_video_present(void) { SDL_GL_SwapWindow(g_win); }

void plat_video_memory_line(char *buf, size_t n) { if (n) buf[0] = 0; }

/* ---- the game's pad (platform.h PlatPad) ---------------------------------------------- */

static float pad_axis(Sint16 v, int flip)
{
    float f = v / 32767.0f;
    if (f < -1.0f) f = -1.0f;
    return flip ? -f : f;
}

/* a radial dead zone (XInput's suggested 7849 / 32767 for the left stick, about 0.24), the rest
   scaled back to 0 .. 1 */
static void dead_zone(float *x, float *y)
{
    float m = sqrtf(*x * *x + *y * *y);
    const float dz = 0.24f;
    if (m < dz) { *x = *y = 0.0f; return; }
    float s = (m > 1.0f ? 1.0f : m);
    s = (s - dz) / (1.0f - dz) / m;
    *x *= s; *y *= s;
}

int plat_back_touch;

void plat_poll_pad(PlatPad *p)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) p->quit = 1;
        else if (e.type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(e.cdevice.which);
    }
    uint32_t h = 0;
    float ax[4] = { 0, 0, 0, 0 };
    /* the keyboard, as Vita3K lays out the Vita's buttons */
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_SPACE]) h |= 1u << PAD_A;
    if (k[SDL_SCANCODE_C]) h |= 1u << PAD_B;
    if (k[SDL_SCANCODE_Z]) h |= 1u << PAD_X;
    if (k[SDL_SCANCODE_V]) h |= 1u << PAD_Y;
    if (k[SDL_SCANCODE_Q]) h |= 1u << PAD_LTRIG;
    if (k[SDL_SCANCODE_E]) h |= 1u << PAD_RTRIG;
    if (k[SDL_SCANCODE_U]) h |= 1u << PAD_WHITE;
    if (k[SDL_SCANCODE_O]) h |= 1u << PAD_BLACK;
    if (k[SDL_SCANCODE_F]) h |= 1u << PAD_LTHUMB;
    if (k[SDL_SCANCODE_H]) h |= 1u << PAD_RTHUMB;
    if (k[SDL_SCANCODE_RETURN]) h |= 1u << PAD_START;
    if (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_BACKSPACE]) h |= 1u << PAD_BACK;
    if (k[SDL_SCANCODE_UP]) h |= 1u << PAD_UP;
    if (k[SDL_SCANCODE_DOWN]) h |= 1u << PAD_DOWN;
    if (k[SDL_SCANCODE_LEFT]) h |= 1u << PAD_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) h |= 1u << PAD_RIGHT;
    ax[0] = (float)(k[SDL_SCANCODE_D] - k[SDL_SCANCODE_A]);
    ax[1] = (float)(k[SDL_SCANCODE_W] - k[SDL_SCANCODE_S]);
    ax[2] = (float)(k[SDL_SCANCODE_L] - k[SDL_SCANCODE_J]);
    ax[3] = (float)(k[SDL_SCANCODE_I] - k[SDL_SCANCODE_K]);
    /* the first game controller (Xbox layout) */
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_GameController *gc = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (!gc) gc = SDL_GameControllerOpen(i);
        if (!gc) continue;
        static const struct { int sdl, pad; } B[] = {
            { SDL_CONTROLLER_BUTTON_A, PAD_A }, { SDL_CONTROLLER_BUTTON_B, PAD_B },
            { SDL_CONTROLLER_BUTTON_X, PAD_X }, { SDL_CONTROLLER_BUTTON_Y, PAD_Y },
            { SDL_CONTROLLER_BUTTON_BACK, PAD_BACK }, { SDL_CONTROLLER_BUTTON_START, PAD_START },
            { SDL_CONTROLLER_BUTTON_LEFTSTICK, PAD_LTHUMB }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PAD_RTHUMB },
            { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_WHITE }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_BLACK },
            { SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },
            { SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT } };
        for (size_t b = 0; b < sizeof B / sizeof B[0]; b++)
            if (SDL_GameControllerGetButton(gc, (SDL_GameControllerButton)B[b].sdl)) h |= 1u << B[b].pad;
        if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000) h |= 1u << PAD_LTRIG;
        if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000) h |= 1u << PAD_RTRIG;
        float lx = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX), 0);
        float ly = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY), 1);
        float rx = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTX), 0);
        float ry = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTY), 1);
        dead_zone(&lx, &ly);
        dead_zone(&rx, &ry);
        if (lx || ly) { ax[0] = lx; ax[1] = ly; }
        if (rx || ry) { ax[2] = rx; ax[3] = ry; }
        break;
    }
    p->held = h;
    memcpy(p->axis, ax, sizeof ax);
    p->connected = 1;
}

int plat_pad2_port;

int plat_poll_pad2(PlatPad *p) { return plat_poll_pad_nth(2, p); }

int plat_poll_pad_nth(int n, PlatPad *p)
{
    memset(p, 0, sizeof *p);
    int seen = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!SDL_IsGameController(i) || ++seen < n) continue;
        SDL_GameController *gc = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (!gc) gc = SDL_GameControllerOpen(i);
        if (!gc) return 0;
        static const struct { int sdl, pad; } B[] = {
            { SDL_CONTROLLER_BUTTON_A, PAD_A }, { SDL_CONTROLLER_BUTTON_B, PAD_B },
            { SDL_CONTROLLER_BUTTON_X, PAD_X }, { SDL_CONTROLLER_BUTTON_Y, PAD_Y },
            { SDL_CONTROLLER_BUTTON_BACK, PAD_BACK }, { SDL_CONTROLLER_BUTTON_START, PAD_START },
            { SDL_CONTROLLER_BUTTON_LEFTSTICK, PAD_LTHUMB }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PAD_RTHUMB },
            { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_WHITE }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_BLACK },
            { SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },
            { SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT } };
        uint32_t h = 0;
        for (size_t b = 0; b < sizeof B / sizeof B[0]; b++)
            if (SDL_GameControllerGetButton(gc, (SDL_GameControllerButton)B[b].sdl)) h |= 1u << B[b].pad;
        if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000) h |= 1u << PAD_LTRIG;
        if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000) h |= 1u << PAD_RTRIG;
        p->axis[0] = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX), 0);
        p->axis[1] = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY), 1);
        p->axis[2] = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTX), 0);
        p->axis[3] = pad_axis(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTY), 1);
        dead_zone(&p->axis[0], &p->axis[1]);
        dead_zone(&p->axis[2], &p->axis[3]);
        p->held = h;
        p->connected = 1;
        return 1;
    }
    return 0;
}
