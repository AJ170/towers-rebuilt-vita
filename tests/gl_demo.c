/* GL window test (PC): SDL2 window + OpenGL context, the shared gfx_gl drawing path,
 * the same picture the Vita test app draws (tests/gl_scene.c).
 *
 *   gl_demo                 window until Esc / close
 *   gl_demo --frames N      quit after N frames
 *   gl_demo --selftest      draw 3 frames, read pixels back, exit 0 if the picture is right
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    int frames = -1, selftest = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--selftest") == 0) { selftest = 1; frames = 3; }
    }
    if (plat_video_init("LOTR - GL test", 960, 544) != 0) return 1;
    plat_log(PLAT_LOG_INFO, "OpenGL: %s", gfx_gl_describe());
    if (gl_scene_init() != 0) { plat_log(PLAT_LOG_ERROR, "texture upload failed"); return 1; }

    PlatInput in = { 0 };
    int result = 0;
    uint64_t t0 = plat_ticks_us();
    int n = 0;
    for (; frames < 0 || n < frames; n++) {
        plat_poll_input(&in);
        if (in.quit) break;
        int w, h;
        plat_video_drawable_size(&w, &h);
        gl_scene_draw(n, w, h);
        if (selftest && n == frames - 1) {
            char msg[256];
            result = gl_scene_check(w, h, msg, sizeof msg);
            plat_log(result ? PLAT_LOG_ERROR : PLAT_LOG_INFO, "selftest %dx%d: %s", w, h, msg);
        }
        plat_video_present();
    }
    double secs = (plat_ticks_us() - t0) / 1e6;
    plat_log(PLAT_LOG_INFO, "%d frames in %.2f s", n, secs);
    gl_scene_free();
    plat_video_shutdown();
    if (selftest) printf("gl_demo selftest: %s\n", result ? "FAILED" : "passed");
    return result ? 1 : 0;
}
