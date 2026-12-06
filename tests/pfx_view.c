/* The particle effects of an Xbox bundle (PC): one effect at a time at the origin, seen from the
 * side; drawn by src/platform/pfx_gl.c (the same code the Vita test app runs).
 *
 *   pfx_view <xbox bundle> [--effect id] [--time s] [--shot file.bmp] [--frames n] [--counts]
 *   LEFT / RIGHT: previous / next effect; UP / DOWN: closer / farther; Esc quits.
 *   --counts: no window; the particle count at 1/5 .. 5/5 of --time (default 2 s), stepping
 *   1/30 s like tools/formats/pfxsim.py.
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "pfx_gl.h"
#include "world_gl.h"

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

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: pfx_view <xbox bundle> [--effect id] [--time s] [--shot f.bmp] [--frames n] [--counts]\n"); return 2; }
    const char *shot = NULL;
    int frames = -1, counts = 0;
    long want = -1;
    float tsim = -1;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--effect") && i + 1 < argc) want = atol(argv[++i]);
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) tsim = strtof(argv[++i], NULL);
        else if (!strcmp(argv[i], "--counts")) counts = 1;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size);
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    XbPfx p;
    if (xbpfx_load_bundle(&p, buf, (size_t)size) != 0) { fprintf(stderr, "no particle effects\n"); return 1; }
    int idx = 0;
    if (want >= 0) for (int i = 0; i < p.effect_count; i++) if (p.effect[i].id == (uint32_t)want) idx = i;
    if (counts) {
        PfxInstance in;
        float secs = tsim > 0 ? tsim : 2.0f, t = 0;
        pfx_start(&in, &p, p.effect[idx].id, NULL, 1);
        int sup = 0;
        for (int e = 0; e < in.emitters; e++) sup += pfx_emitter_supported(in.em[e].em);
        printf("effect %u: %d emitters (%d run here), counts:", p.effect[idx].id, in.emitters, sup);
        int k = 1;
        while (t < secs + 1e-6f) {
            pfx_tick(&in, 1.0f / 30.0f);
            t += 1.0f / 30.0f;
            if (k <= 5 && t >= secs * k / 5) { printf(" %d", pfx_count(&in)); k++; }
        }
        printf("\n");
        pfx_stop(&in);
        return 0;
    }
    if (plat_video_init("LOTR - particle effects", 960, 544) != 0) return 1;
    PfxGL g;
    if (pfx_gl_init(&g, &p) != 0) return 1;
    plat_log(PLAT_LOG_INFO, "%d effects, %d emitters, %d frame textures; GL error 0x%x", p.effect_count, p.emitter_count,
             p.frame_count, glGetError());
    PfxInstance in;
    pfx_start(&in, &p, p.effect[idx].id, NULL, 1);
    if (tsim > 0) for (float t = 0; t < tsim; t += 1.0f / 30.0f) pfx_tick(&in, 1.0f / 30.0f);
    float dist = 6.0f;
    PlatInput ip = { 0 };
    int was_l = 0, was_r = 0;
    uint64_t tl = plat_ticks_us();
    for (int frame = 0; frames < 0 || frame < frames; frame++) {
        plat_poll_input(&ip);
        if (ip.quit) break;
        int step = (ip.right && !was_r) - (ip.left && !was_l);
        was_l = ip.left; was_r = ip.right;
        if (step) {
            idx = (idx + step + p.effect_count) % p.effect_count;
            pfx_stop(&in);
            pfx_start(&in, &p, p.effect[idx].id, NULL, 1);
            int sup = 0;
            for (int e = 0; e < in.emitters; e++) sup += pfx_emitter_supported(in.em[e].em);
            plat_log(PLAT_LOG_INFO, "effect %u (%d of %d): %d emitters, %d run", p.effect[idx].id, idx + 1, p.effect_count,
                     in.emitters, sup);
        }
        if (ip.up) dist *= 0.98f;
        if (ip.down) dist *= 1.02f;
        uint64_t now = plat_ticks_us();
        float dt = (now - tl) / 1e6f;
        tl = now;
        if (dt > 0.1f) dt = 0.1f;
        if (frames > 0) dt = 1.0f / 30.0f;
        pfx_tick(&in, dt);
        int fw, fh;
        plat_video_drawable_size(&fw, &fh);
        gfx_gl_begin_frame(fw, fh, 0.06f, 0.06f, 0.09f);
        float eye[3] = { 0, -dist, 1.0f }, vp[16], fwd[3], r[3], u[3];
        world_gl_camera(vp, eye, 1.5708f, 0.0f, 60.0f, (float)fw / fh, 0.05f, 500.0f);
        world_gl_camera_basis(1.5708f, 0.0f, fwd, r, u);
        const PfxInstance *list[1] = { &in };
        pfx_gl_draw(&g, list, 1, vp, r, u);
        if (shot && (frames < 0 || frame == frames - 1)) { save_bmp(shot, fw, fh); if (frames < 0) break; }
        plat_video_present();
    }
    plat_log(PLAT_LOG_INFO, "effect %u: %d particles drawn, GL error 0x%x", p.effect[idx].id, g.drawn, glGetError());
    pfx_stop(&in);
    pfx_gl_free(&g);
    plat_video_shutdown();
    xbpfx_free(&p);
    free(buf);
    return 0;
}
