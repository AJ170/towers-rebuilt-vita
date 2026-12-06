/* The game's own particle effects (PC): an effect of an Xbox bundle run by the ported particle
 * code (src/game/fx: ClPfxSystem / ClPfxPattern) and drawn by src/platform/pfxdraw_gl.c through
 * the ported drawing (pfx_draw.c) - the same code the Vita test app runs.
 *
 *   pfx_game_view <xbox bundle> [--effect id] [--time s] [--shot file.bmp] [--frames n]
 *   LEFT / RIGHT: previous / next effect; UP / DOWN: closer / farther; Esc quits.
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "pfxdraw_gl.h"
#include "world_gl.h"
#include "fx/pfx.h"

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

static PfxSystem sys;
static PfxPattern pats[PFX_SLOTS];

static int start(uint32_t id)
{
    pfx_system_construct(&sys);
    for (int k = 0; k < PFX_SLOTS; k++) { pfx_pattern_construct(&pats[k]); sys.pattern[k] = &pats[k]; }
    if (!pfx_init_system(&sys, id)) return 0;
    float pos[4] = { 0, 0, 0, 1 }, m[4][4] = { {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1} };
    pfx_system_start_at(&sys, pos, m);
    return 1;
}

static int alive(void)
{
    int n = 0;
    for (int k = 0; k < PFX_SLOTS; k++) if (sys.pattern[k]) n += sys.pattern[k]->count;
    return n;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: pfx_game_view <xbox bundle> [--effect id] [--time s] [--shot f.bmp] [--frames n]\n"); return 2; }
    const char *shot = NULL;
    int frames = -1, want = -1, survey = 0;
    float tsim = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--effect") && i + 1 < argc) want = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) tsim = strtof(argv[++i], NULL);
        else if (!strcmp(argv[i], "--survey")) survey = 1;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size);
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    if (plat_video_init("LOTR - the game's particle effects", 960, 544) != 0) return 1;
    PfxDrawGL g;
    if (pfxdraw_gl_load(&g, buf, (size_t)size) != 0) { fprintf(stderr, "no particle effects\n"); return 1; }
    pfxdraw_gl_hook_lights();
    int neff = pfx_effect_count(), idx = 0;
    if (want >= 0) for (int i = 0; i < neff; i++) if (pfx_effect_id(i) == (uint32_t)want) idx = i;
    plat_log(PLAT_LOG_INFO, "%d effects, %d textures; GL error 0x%x", neff, g.ntex, glGetError());
    if (survey) {   /* every effect, 60 steps of 1/30 s, drawn; the most each drew */
        long tb = 0, tq = 0, ts = 0, tm = 0;
        int with_q = 0, with_s = 0, with_m = 0;
        for (int i = 0; i < neff; i++) {
            if (!start(pfx_effect_id(i))) continue;
            int mb = 0, mq = 0, ms = 0, mm = 0;
            for (int k = 0; k < 60; k++) {
                pfx_system_tick(&sys, 1.0f / 30.0f);
                int fw, fh;
                plat_video_drawable_size(&fw, &fh);
                gfx_gl_begin_frame(fw, fh, 0.06f, 0.06f, 0.09f);
                float eye[3] = { 0, -8.0f, 1.0f }, vp[16], fwd[3], r[3], u[3];
                world_gl_camera(vp, eye, 1.5708f, 0.0f, 60.0f, (float)fw / fh, 0.05f, 500.0f);
                world_gl_camera_basis(1.5708f, 0.0f, fwd, r, u);
                PfxSystem *list[1] = { &sys };
                pfxdraw_gl_frame(&g, list, 1, vp, eye, r, u, fwd);
                if (g.billboards > mb) mb = g.billboards;
                if (g.quads > mq) mq = g.quads;
                if (g.strip_verts > ms) ms = g.strip_verts;
                if (g.meshes > mm) mm = g.meshes;
                plat_video_present();
            }
            printf("effect %u: most billboards %d, quads %d, strip vertices %d, meshes %d\n", pfx_effect_id(i), mb, mq, ms, mm);
            tb += mb; tq += mq; ts += ms; tm += mm;
            with_q += mq > 0; with_s += ms > 0; with_m += mm > 0;
            pfx_system_release(&sys);
        }
        printf("survey: %d effects; the most per effect, added up: %ld billboards, %ld quads (%d effects), "
               "%ld strip vertices (%d), %ld meshes (%d); GL error 0x%x\n", neff, tb, tq, with_q, ts, with_s, tm, with_m,
               glGetError());
        pfxdraw_gl_free(&g);
        plat_video_shutdown();
        free(buf);
        return 0;
    }
    if (!neff || !start(pfx_effect_id(idx))) { fprintf(stderr, "effect not started\n"); return 1; }
    if (tsim > 0) for (float t = 0; t < tsim; t += 1.0f / 30.0f) pfx_system_tick(&sys, 1.0f / 30.0f);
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
            pfx_system_release(&sys);
            idx = (idx + step + neff) % neff;
            start(pfx_effect_id(idx));
            plat_log(PLAT_LOG_INFO, "effect %u (%d of %d)", pfx_effect_id(idx), idx + 1, neff);
        }
        if (ip.up) dist *= 0.98f;
        if (ip.down) dist *= 1.02f;
        uint64_t now = plat_ticks_us();
        float dt = (now - tl) / 1e6f;
        tl = now;
        if (dt > 0.1f) dt = 0.1f;
        if (frames > 0) dt = 1.0f / 30.0f;
        pfx_system_tick(&sys, dt);
        int fw, fh;
        plat_video_drawable_size(&fw, &fh);
        gfx_gl_begin_frame(fw, fh, 0.06f, 0.06f, 0.09f);
        float eye[3] = { 0, -dist, 1.0f }, vp[16], fwd[3], r[3], u[3];
        world_gl_camera(vp, eye, 1.5708f, 0.0f, 60.0f, (float)fw / fh, 0.05f, 500.0f);
        world_gl_camera_basis(1.5708f, 0.0f, fwd, r, u);
        PfxSystem *list[1] = { &sys };
        pfxdraw_gl_frame(&g, list, 1, vp, eye, r, u, fwd);
        if (shot && (frames < 0 || frame == frames - 1)) { save_bmp(shot, fw, fh); if (frames < 0) break; }
        plat_video_present();
    }
    plat_log(PLAT_LOG_INFO, "effect %u: %d particles alive; last frame %d billboards, %d quads, %d strip vertices, "
             "%d meshes in %d draws; GL error 0x%x", pfx_effect_id(idx), alive(), g.billboards, g.quads, g.strip_verts,
             g.meshes, g.draws, glGetError());
    pfx_system_release(&sys);
    pfxdraw_gl_free(&g);
    plat_video_shutdown();
    free(buf);
    return 0;
}
