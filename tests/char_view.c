/* The characters of an Xbox bundle, animated (PC): every model with a skeleton stands in a row,
 * each playing an animation of its set; drawn by src/platform/chars_gl.c (the same code the Vita
 * test app runs).
 *
 *   char_view <xbox bundle> [--anim k] [--time s] [--shot file.bmp] [--frames n]
 *   LEFT / RIGHT: previous / next animation (the k-th of each model's set); UP / DOWN: closer /
 *   farther; Esc quits.
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "chars_gl.h"
#include "world_gl.h"
#include "shadow_gl.h"
#include "light_gl.h"
#include "fog_gl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save_bmp(const char *path, int w, int h)
{
    uint8_t *px = malloc((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return; }
    uint32_t row = (uint32_t)w * 3 + (4 - (w * 3) % 4) % 4, size = 54 + row * h;
    uint8_t hd[54] = { 'B', 'M' };
    memcpy(hd + 2, &size, 4);
    hd[10] = 54; hd[14] = 40;
    memcpy(hd + 18, &w, 4); memcpy(hd + 22, &h, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    uint8_t *line = calloc(1, row);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + 4 * ((size_t)y * w + x);
            line[3 * x] = p[2]; line[3 * x + 1] = p[1]; line[3 * x + 2] = p[0];
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
    free(px);
}

/* the k-th animation of a set (wrapping), NULL if it has none */
static const XbAnim *nth_anim(const XbAnimSet *s, int k, int *slot)
{
    int n = 0;
    for (int a = 0; a < s->slots; a++) n += s->anim[a] != NULL;
    if (!n) return NULL;
    k = ((k % n) + n) % n;
    for (int a = 0; a < s->slots; a++)
        if (s->anim[a] && k-- == 0) { *slot = a; return s->anim[a]; }
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: char_view <xbox bundle> [--anim k] [--time s] [--shot f.bmp] [--frames n]\n"); return 2; }
    const char *shot = NULL;
    int frames = -1, anim_k = 0;
    float fixed_time = -1, pitch = 0.0f;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--anim") && i + 1 < argc) anim_k = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) fixed_time = strtof(argv[++i], NULL);
        else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) pitch = strtof(argv[++i], NULL);   /* look down (radians) */
        else if (!strcmp(argv[i], "--fog") && i + 4 < argc) {
            /* fog by hand: function (0 linear, 1 exponential), density, start, grey level */
            fog_gl.on = 1; fog_gl.func = atoi(argv[i + 1]); fog_gl.density = strtof(argv[i + 2], NULL);
            fog_gl.start = strtof(argv[i + 3], NULL);
            fog_gl.col[0] = fog_gl.col[1] = fog_gl.col[2] = strtof(argv[i + 4], NULL);
            char_gl_fog = 1;
            i += 4;
        }
        else if (!strcmp(argv[i], "--light") && i + 7 < argc && light_gl_count < LIGHT_GL_MAX) {
            /* a point light by hand: x y z r g b range (light_gl.h; the characters take the two
               nearest, 0x2D840) */
            PointLightGL *L = &light_gl_list[light_gl_count++];
            for (int k = 0; k < 3; k++) L->pos[k] = strtof(argv[i + 1 + k], NULL);
            for (int k = 0; k < 3; k++) L->col[k] = strtof(argv[i + 4 + k], NULL);
            L->range = strtof(argv[i + 7], NULL);
            i += 7;
        }
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size);
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    XbChars c;
    xbchars_load_bundle(&c, buf, (size_t)size);
    if (plat_video_init("LOTR - characters", 960, 544) != 0) return 1;
    CharGL g[32];
    int idx[32], n = 0;
    for (int m = 0; m < c.models && n < 32; m++) {
        if (c.model_set[m] < 0) continue;
        if (char_gl_init(&g[n], &c, m, buf, (size_t)size) != 0) return 1;
        idx[n++] = m;
        plat_log(PLAT_LOG_INFO, "%s: %d parts, skeleton of %d bones", c.model_name[m], c.model[m].parts,
                 c.set[c.model_set[m]].bones);
    }
    XbWorld lw;
    if (xbworld_load_bundle(&lw, buf, (size_t)size) == 0) {
        for (int k = 0; k < n; k++) char_gl_level_light(&g[k], &lw);
        plat_log(PLAT_LOG_INFO, "lit by the level: sun %.2f %.2f %.2f from %.2f %.2f %.2f, ambient %.2f %.2f %.2f",
                 g[0].sun_col[0], g[0].sun_col[1], g[0].sun_col[2], g[0].sun_dir[0], g[0].sun_dir[1], g[0].sun_dir[2],
                 g[0].ambient[0], g[0].ambient[1], g[0].ambient[2]);
        xbworld_free(&lw);
    }
    plat_log(PLAT_LOG_INFO, "%d animated characters, GL error 0x%x", n, glGetError());
    if (!n) return 1;
    float spacing = 4.0f, dist = 7.0f + n * 2.5f;
    ShadowGL sh;
    int have_sh = shadow_gl_init(&sh) == 0, shadow_tris = 0;
    PlatInput in = { 0 };
    int was_l = 0, was_r = 0;
    uint64_t t0 = plat_ticks_us();
    for (int frame = 0; frames < 0 || frame < frames; frame++) {
        plat_poll_input(&in);
        if (in.quit) break;
        if (in.right && !was_r) anim_k++;
        if (in.left && !was_l) anim_k--;
        was_l = in.left; was_r = in.right;
        if (in.up) dist *= 0.98f;
        if (in.down) dist *= 1.02f;
        float t = fixed_time >= 0 ? fixed_time : (plat_ticks_us() - t0) / 1e6f;
        int fw, fh;
        plat_video_drawable_size(&fw, &fh);
        gfx_gl_begin_frame(fw, fh, 0.32f, 0.36f, 0.42f);
        float eye[3] = { 0, -dist * cosf(pitch), 3.2f - dist * sinf(pitch) }, vp[16];
        static const float fwd[3] = { 0, 1, 0 };   /* the camera looks along +Y */
        for (int k = 0; k < n; k++) char_gl_view(&g[k], fwd);
        world_gl_camera(vp, eye, 1.5708f, pitch, 60.0f, (float)fw / fh, 0.1f, 500.0f);
        for (int k = 0; k < 3; k++) fog_gl.eye[k] = eye[k];
        static const float gc[3] = { 0, 0, 0 }, grey[3] = { 0.42f, 0.42f, 0.40f };
        if (have_sh) shadow_gl_ground(&sh, vp, gc, n * spacing, grey);   /* ground for the shadows */
        if (have_sh) shadow_gl_begin(&sh);
        for (int k = 0; k < n; k++) {
            const XbAnimSet *s = &c.set[c.model_set[idx[k]]];
            int slot = -1;
            const XbAnim *a = nth_anim(s, anim_k, &slot);
            float tick = 0;
            if (a && a->end) tick = fmodf(t * (a->rate ? a->rate : 300), (float)a->end);
            float x = (k - (n - 1) / 2.0f) * spacing;
            float model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1 };
            char_gl_draw(&g[k], a, tick, vp, model);
            if (have_sh && g[k].set) {
                shadow_gl_volume(&sh, g[k].model, (const float (*)[16])g[k].skin, g[k].set->bones, model,
                                 g[k].light_pos, vp);
                if (k == 0) shadow_tris = 0;
                shadow_tris += sh.triangles;
            }
            if (frame == 0) plat_log(PLAT_LOG_INFO, "  %s plays animation slot %d", c.model_name[idx[k]], slot);
        }
        if (have_sh) shadow_gl_darken(&sh, g[0].shadow_keep);
        if (shot && (frames < 0 || frame == frames - 1)) { save_bmp(shot, fw, fh); if (frames < 0) break; }
        plat_video_present();
    }
    plat_log(PLAT_LOG_INFO, "shadow volumes: %d triangles in the last frame; GL error 0x%x", shadow_tris, glGetError());
    if (have_sh) shadow_gl_free(&sh);
    for (int k = 0; k < n; k++) char_gl_free(&g[k]);
    plat_video_shutdown();
    xbchars_free(&c);
    free(buf);
    return 0;
}
