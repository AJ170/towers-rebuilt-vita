/* Fly through an Xbox level (PC): the level geometry with its textures, light maps and vertex
 * colours, drawn by src/platform/world_gl.c (the same code the Vita test app runs).
 *
 *   world_view <xbox bundle> [--cam x y z yaw pitch] [--shot file.bmp] [--frames n]
 *   W / S or arrows up / down: forward / back; A / D or arrows left / right: turn;
 *   E / Q: up / down; Shift: faster; Esc: quit.
 *   --play runs the level's game code too (level_start / level_frame, the scripts and the HUD's
 *   state) and draws its 2D layer from it (play2d_gl.c: the faders, the letterbox, the HUD in
 *   the Xbox order); --trigger F NAME N sends the object NAME OnTrigger(N) at frame F, e.g. a
 *   level's ScreenFaderObj to see its scripted fade.
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "world_gl.h"
#include "props_gl.h"
#include "weather_gl.h"
#include "light_gl.h"
#include "full_scene.h"
#include "screen2d_gl.h"
#include "hud_gl.h"
#include "glow_gl.h"
#include "haze_gl.h"
#include "haze_values.h"
#include "test_swing.h"
#include "blur_gl.h"
#include "play2d_gl.h"
#include "level_state_gl.h"
#include "game_tables.h"
#include "level.h"
#include "hud/hud.h"
#include "world/gamedata.h"
#include "world/object.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the stand-in HUD records (--hud), drawn by play2d_draw where the Xbox draws the HUD */
static HudSprite *view_hud;
static void draw_view_hud(void *ctx)
{
    (void)ctx;
    hud_gl_draw(view_hud, HUD_PLAYER_RECORDS);
    hud_gl_text(1, "Helm's Deep", 0, 440, screen2d_width(), 30, 0, 0, 0xffd2d2d2u, 1);
}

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
    if (argc < 2) { fprintf(stderr, "usage: world_view <xbox bundle> [--cam x y z yaw pitch] [--shot f.bmp] [--frames n]\n"); return 2; }
    const char *shot = NULL;
    int frames = -1, have_cam = 0, look_water = -1, full = 0, decal_slot = -1, cinema = 0;
    ScreenFader fade;
    Letterbox lb;
    memset(&fade, 0, sizeof fade);
    memset(&lb, 0, sizeof lb);
    lb.state = 3;
    float decal_size = 0;
    const char *decal_from = NULL, *hud_from = NULL;
    const char *sound_disc = NULL, *sound_level = NULL, *sound_streams[4];
    int nsound_streams = 0;
    static HudSprite view_rec[HUD_PLAYER_RECORDS];
    int hud_on = 0, subs_on = 0, glows = 0, haze = 0, swing = 0, load_scr = -1;
    float turn = 0;
    const char *load_from = NULL, *strings_from = NULL;
    static LoadScreen ls;
    ls.screen = -1;   /* none unless --loading opens one */
    unsigned glow_tex[XBPROPS_GLOWS] = { 0 };
    uint32_t subs_name = 0;
    float subs_t = 0;
    HudSubs subs;
    static FullScene fs;
    int have_full = 0;
    float eye[3] = { 0 }, yaw = 0, pitch = -0.2f;
    int play = 0, trig_f = -1, trig_n = 0;
    const char *trig_name = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-env")) world_gl_water_env = 0;
        else if (!strcmp(argv[i], "--full")) full = 1;
        else if (!strcmp(argv[i], "--cinema")) cinema = 1;   /* fade in from black + letterbox */
        else if (!strcmp(argv[i], "--play")) play = 1;       /* the level's game code and its 2D layer */
        else if (!strcmp(argv[i], "--trigger") && i + 3 < argc) {   /* frame, object, number (with --play) */
            trig_f = atoi(argv[i + 1]); trig_name = argv[i + 2]; trig_n = atoi(argv[i + 3]); i += 3;
        }
        else if (!strcmp(argv[i], "--glows")) glows = 1;     /* the level's glow objects (Rohan 1's sun) */
        else if (!strcmp(argv[i], "--haze")) haze = 1;       /* the level's heat haze objects (active at start) */
        else if (!strcmp(argv[i], "--swing")) swing = 1;     /* a made-up sword swing with its weapon trail */
        else if (!strcmp(argv[i], "--blur") && i + 1 < argc) blur_gl_set(strtof(argv[++i], NULL));   /* motion blur */
        else if (!strcmp(argv[i], "--turn") && i + 1 < argc) turn = strtof(argv[++i], NULL);   /* yaw speed, rad/s */
        else if (!strcmp(argv[i], "--strings") && i + 1 < argc) strings_from = argv[++i];   /* a STARTUP.BFF's strings */
        else if (!strcmp(argv[i], "--loadscreen") && i + 2 < argc) {   /* UI/loadlN.BFF and its screen 0-4 (needs --hud) */
            load_from = argv[i + 1]; load_scr = atoi(argv[i + 2]); i += 2;
        }
        else if (!strcmp(argv[i], "--hud") && i + 1 < argc) hud_from = argv[++i];   /* UI/startup.BFF (fonts) */
        else if (!strcmp(argv[i], "--sound") && i + 2 < argc) {   /* disc folder, level: its sounds (sound_mix.c) */
            sound_disc = argv[++i]; sound_level = argv[++i];
        } else if (!strcmp(argv[i], "--stream") && i + 1 < argc && nsound_streams < 4)   /* a stream to play (with --sound) */
            sound_streams[nsound_streams++] = argv[++i];
        else if (!strcmp(argv[i], "--subs") && i + 2 < argc) {   /* subtitle asset (hex name), start time */
            subs_name = (uint32_t)strtoul(argv[i + 1], NULL, 16); subs_t = strtof(argv[i + 2], NULL); subs_on = 1; i += 2;
        }
        else if (!strcmp(argv[i], "--decal") && i + 2 < argc) {   /* slot size: a decal 8 units ahead */
            decal_slot = atoi(argv[i + 1]); decal_size = strtof(argv[i + 2], NULL); i += 2;
        }
        else if (!strcmp(argv[i], "--decal-from") && i + 1 < argc) decal_from = argv[++i];   /* their textures */
        else if (!strcmp(argv[i], "--water") && i + 1 < argc) look_water = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--light") && i + 7 < argc && light_gl_count < LIGHT_GL_MAX) {
            PointLightGL *L = &light_gl_list[light_gl_count++];
            for (int k = 0; k < 3; k++) L->pos[k] = strtof(argv[i + 1 + k], NULL);
            for (int k = 0; k < 3; k++) L->col[k] = strtof(argv[i + 4 + k], NULL);
            L->range = strtof(argv[i + 7], NULL);
            i += 7;
        }
        else if (!strcmp(argv[i], "--cam") && i + 5 < argc) {
            eye[0] = strtof(argv[i + 1], NULL); eye[1] = strtof(argv[i + 2], NULL); eye[2] = strtof(argv[i + 3], NULL);
            yaw = strtof(argv[i + 4], NULL); pitch = strtof(argv[i + 5], NULL);
            have_cam = 1; i += 5;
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
    XbWorld w;
    if (xbworld_load_bundle(&w, buf, (size_t)size) != 0) { fprintf(stderr, "no Xbox world in %s\n", argv[1]); return 1; }
    plat_log(PLAT_LOG_INFO, "world: %d sectors, %d leaves, %d batches, %u vertices, %d textures; bounds "
             "%.0f %.0f %.0f .. %.0f %.0f %.0f", w.sectors, w.leaf_count, w.batch_count, w.header_vertices,
             w.textures, w.min[0], w.min[1], w.min[2], w.max[0], w.max[1], w.max[2]);

    if (plat_video_init("LOTR - world", 960, 544) != 0) return 1;
    {   /* the data root: the disc folder above xbox/Worlds/<level> (game_tables.c reads xbox/default.xbe there) */
        static char root[1024];
        snprintf(root, sizeof root, "%s/../../..", argv[1]);
        plat_set_data_root(root);
    }
    if (sound_disc) {   /* the level's sounds, its streams at -6 dB (heard unless LOTR_HIDDEN_WINDOW / LOTR_NO_SOUND) */
        plat_set_data_root(sound_disc);
        if (plat_sound_level(sound_level) == 0) {
            static const int32_t lv[5] = { -600, -600, -600, -600, -10000 };
            for (int k = 0; k < nsound_streams; k++) {
                int hnd = plat_stream_play(sound_streams[k]);
                printf("sound: stream %s -> %d\n", sound_streams[k], hnd);
                if (hnd >= 0) plat_stream_set_level(hnd, lv);
            }
        } else printf("sound: no sound bank for %s under %s\n", sound_level, sound_disc);
    }
    if (play) {   /* the game side (as level_run): the bundle, the hero, level_start */
        static char xroot[1100];
        snprintf(xroot, sizeof xroot, "%s/xbox", plat_data_root());
        const char *root = plat_data_root();
        if (!vm_base) vm_init(0x400000);
        gt_load();                   /* (the platform's tables first: they are found from the disc folder) */
        plat_set_data_root(xroot);   /* (the game code reads Default.xbe and the level's files there) */
        static Bundle pb;
        uint8_t *pdata = malloc((size_t)size);
        memcpy(pdata, buf, (size_t)size);
        const char *dot = strrchr(argv[1], '.');
        char l = dot && strlen(dot) == 4 ? (char)(dot[3] | 0x20) : 'a';
        gcfg_init_curr_game_data();
        gcfg_set_hero(l == 'l' ? 2 : l == 'g' ? 3 : l == 'i' ? 4 : 1);
        gcfg_clear_respawn();
        level_connect();
        if (bundle_open(&pb, pdata, (size_t)size) != 0 || level_start(&pb) != 0) {
            plat_log(PLAT_LOG_ERROR, "--play: the level did not start");
            play = 0;
        } else plat_log(PLAT_LOG_INFO, "--play: %d objects, hero %s", world.count, world.player ? world.player->name : "(none)");
        plat_set_data_root(root);
    }
    WorldGL g;
    world_gl_cloud_far = world_gl_mission_far(argv[1]);
    if (world_gl_init(&g, &w) != 0) return 1;
    if (!play) level_state_start(&w);   /* (--play: level_start did it) the game's rain / wind, sectors */
    level_state_sectors(&g);
    if (g.sector_on) {
        int off = 0;
        for (int k = 0; k < g.sector_on_count; k++) off += !g.sector_on[k];
        plat_log(PLAT_LOG_INFO, "sectors: %d of %d switched off by the level's ShowSector", off, g.sector_on_count);
    }
    plat_log(PLAT_LOG_INFO, "extras: %d water patches, %d plants (%d draw groups), sky %d faces, %d cloud layers",
             w.water_count, w.plant_count, g.group_count, w.sky_count, w.cloud_count);
    XbProps props;
    PropsGL pg;
    xbprops_load_bundle(&props, buf, (size_t)size);
    if (haze && props.haze_count) {   /* the haze objects' sizes: the level's own script tables */
        if (!vm_base) vm_init(0x400000);
        if (haze_values_load(buf, (size_t)size) != 0) plat_log(PLAT_LOG_WARN, "heat haze: no script data in %s", argv[1]);
        for (int k = 0; k < props.haze_count; k++) {
            const HazeValues *hv = haze_values(props.hazes[k].name);
            plat_log(PLAT_LOG_INFO, "heat haze %s at %.1f %.1f %.1f: %s", props.hazes[k].name, props.hazes[k].pos[0],
                     props.hazes[k].pos[1], props.hazes[k].pos[2], hv ? (hv->active ? "on" : "off at start") : "no values");
        }
    }
    if (props_gl_init(&pg, &props, &w) == 0) {
        g.after_level = (void (*)(void *, const float *))props_gl_draw;
        g.after_ctx = &pg;
    }
    plat_log(PLAT_LOG_INFO, "props: %d models, %d placed", props.prop_count, props.placed_count);
    WeatherGL wx;
    int have_wx = level_state_weather_init(&wx, &w, 60.0f) == 0;
    if (have_wx)
        plat_log(PLAT_LOG_INFO, "weather from the game (ClRain::initialize): %s, %d drops, one every %.4f s, %.0f units/s, "
                 "radius %.0f, %d splashes, colour %d %d %d, wind %s", wx.sim.snow ? "snow" : "rain", wx.sim.max_drops,
                 wx.sim.drop_interval, wx.sim.V, wx.sim.R, wx.sim.splashes_on ? wx.sim.max_splashes : 0, wx.grey[0],
                 wx.grey[1], wx.grey[2], wx.wind_on ? "on" : "off");
    if (have_wx) {
        double cx = w.rain.x0 + w.rain.nx / (double)w.rain.cells_per_unit / 2;
        double cy = w.rain.y0 + w.rain.ny / (double)w.rain.cells_per_unit / 2;
        plat_log(PLAT_LOG_INFO, "weather: %s, impact grid %d x %d; ground at the grid centre: %.1f %.1f %.1f",
                 wx.sim.snow ? "snow" : "rain", w.rain.nx, w.rain.ny, cx, cy, weather_impact(&w.rain, cx, cy));
    }
    plat_log(PLAT_LOG_INFO, "uploaded in %.2f s (%d textures, %d compressed), GL error 0x%x", g.upload_s,
             g.textures, g.compressed, glGetError());

    world_gl_decal_textures(&g, buf, (size_t)size);
    if (hud_from) {   /* the player's HUD: the level's HUD textures, the fonts of startup */
        FILE *hf = fopen(hud_from, "rb");
        int got = hud_gl_load(buf, (size_t)size);
        if (hf) {
            fseek(hf, 0, SEEK_END);
            long hs = ftell(hf);
            fseek(hf, 0, SEEK_SET);
            uint8_t *hb = malloc((size_t)hs);
            if (hb && fread(hb, 1, (size_t)hs, hf) == (size_t)hs) {
                got += hud_gl_load(hb, (size_t)hs);
                hud_strings_find(hb, (size_t)hs);   /* the strings stay in it: hb is kept */
            }
            fclose(hf);
        }
        hud_player_init(view_rec);
        view_rec[8].w = 0;   /* the bar fills up from empty */
        snprintf(view_rec[26].text, sizeof view_rec[26].text, "3");
        view_rec[25].argb = 0x00ffffffu;   /* the emblem's glow: the game fades it in and out */
        hud_on = 1;
        if (strings_from) {   /* e.g. the PS2 STARTUP.BFF: its strings name the DualShock's buttons */
            FILE *sf = fopen(strings_from, "rb");
            if (sf) {
                fseek(sf, 0, SEEK_END);
                long ssz = ftell(sf);
                fseek(sf, 0, SEEK_SET);
                uint8_t *sbuf = malloc((size_t)ssz);   /* kept: the strings stay in it */
                if (sbuf && fread(sbuf, 1, (size_t)ssz, sf) == (size_t)ssz) hud_strings_find(sbuf, (size_t)ssz);
                fclose(sf);
            }
        }
        if (load_from) {
            FILE *lf = fopen(load_from, "rb");
            if (lf) {
                fseek(lf, 0, SEEK_END);
                long lsz = ftell(lf);
                fseek(lf, 0, SEEK_SET);
                uint8_t *lb = malloc((size_t)lsz);
                if (lb && fread(lb, 1, (size_t)lsz, lf) == (size_t)lsz) load_screen_open(&ls, load_scr, lb, (size_t)lsz);
                free(lb);
                fclose(lf);
            }
            plat_log(PLAT_LOG_INFO, "loading screen %d: %d textures", ls.screen, ls.ntex);
        }
        if (subs_on) {
            subs_on = hud_subs_find(buf, (size_t)size, subs_name, &subs) == 0;
            plat_log(PLAT_LOG_INFO, "subtitles %x: %s, %d lines", subs_name, subs_on ? "found" : "missing", subs.count);
        }
        plat_log(PLAT_LOG_INFO, "HUD: %d textures and fonts loaded (fonts 0-4: %d%d%d%d%d)", got,
                 hud_gl_has_font(0), hud_gl_has_font(1), hud_gl_has_font(2), hud_gl_has_font(3), hud_gl_has_font(4));
    }
    if (decal_from) {   /* the decal textures of another level (only three carry them) */
        size_t dsz = 0;
        FILE *df = fopen(decal_from, "rb");
        if (df) {
            fseek(df, 0, SEEK_END); dsz = (size_t)ftell(df); fseek(df, 0, SEEK_SET);
            uint8_t *db = malloc(dsz);
            if (db && fread(db, 1, dsz, df) == dsz) world_gl_decal_textures(&g, db, dsz);
            free(db);
            fclose(df);
        }
    }
    float diag = sqrtf((w.max[0] - w.min[0]) * (w.max[0] - w.min[0]) + (w.max[1] - w.min[1]) * (w.max[1] - w.min[1]));
    /* --water n: 30 units west of the n-th procedural water patch, 12 up, looking at its middle */
    for (int k = 0, n = 0; !have_cam && look_water >= 0 && k < w.water_count; k++) {
        const XbWater *P = &w.water[k];
        if (P->kind != 2 || n++ != look_water) continue;
        float c[3];
        for (int j = 0; j < 3; j++) c[j] = P->origin[j] + (P->edge1[j] + P->edge2[j]) / 2;
        eye[0] = c[0] - 30; eye[1] = c[1]; eye[2] = c[2] + 12;
        yaw = 0; pitch = -atanf(12.0f / 30.0f);
        have_cam = 1;
        plat_log(PLAT_LOG_INFO, "water patch %d (procedural %d): middle %.1f %.1f %.1f", k, look_water, c[0], c[1], c[2]);
    }
    if (!have_cam && w.has_start) {   /* where the player starts (the CameraStart marker) */
        for (int k = 0; k < 3; k++) eye[k] = w.start_pos[k];
        eye[2] += 1.5f;
        yaw = w.start_yaw;
        pitch = -0.15f;
        have_cam = 1;
    }
    if (!have_cam) {   /* above the middle, looking along +X and a little down */
        eye[0] = (w.min[0] + w.max[0]) / 2; eye[1] = (w.min[1] + w.max[1]) / 2;
        eye[2] = w.min[2] + (w.max[2] - w.min[2]) * 0.6f;
    }
    PlatInput in = { 0 };
    uint64_t t0 = plat_ticks_us(), tlast = t0;
    int n = 0, max_draws = 0;
    for (; frames < 0 || n < frames; n++) {
        plat_poll_input(&in);
        if (in.quit) break;
        uint64_t now = plat_ticks_us();
        float dt = (now - tlast) / 1e6f;
        tlast = now;
        if (dt > 0.1f) dt = 0.1f;
        float speed = diag * 0.08f * dt * (in.fast ? 4.0f : 1.0f);
        if (in.left) yaw += 1.5f * dt;
        if (in.right) yaw -= 1.5f * dt;
        yaw += turn * (frames > 0 ? 1.0f / 30.0f : dt);   /* --turn: a steady turn (the motion blur test) */
        if (in.up) { eye[0] += cosf(yaw) * speed; eye[1] += sinf(yaw) * speed; }
        if (in.down) { eye[0] -= cosf(yaw) * speed; eye[1] -= sinf(yaw) * speed; }
        if (in.raise) eye[2] += speed;
        if (in.lower) eye[2] -= speed;
        int fw, fh;
        plat_video_drawable_size(&fw, &fh);
        world_gl_reflections(&g, yaw, pitch, 60.0f, (float)fw / fh, (now - t0) / 1e6f);
        if (have_wx) weather_gl_begin(&wx, fw, fh);
        gfx_gl_begin_frame(fw, fh, 0.45f, 0.55f, 0.7f);
        world_gl_render(&g, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f,
                        (now - t0) / 1e6f);
        if (decal_slot >= 0) {   /* on the ground (the start marker's height) 8 units ahead */
            float p[3] = { eye[0] + cosf(yaw) * 8.0f, eye[1] + sinf(yaw) * 8.0f, w.has_start ? w.start_pos[2] : eye[2] - 1.5f };
            if (w.rain.nx) p[2] = (float)weather_impact(&w.rain, p[0], p[1]);   /* the ground, where the rain grid knows it */
            int r = world_gl_decal_add(&g, decal_slot, decal_size, p, 600000, 2000);
            plat_log(PLAT_LOG_INFO, "decal slot %d size %.1f at %.1f %.1f %.1f: %s (texture %s)", decal_slot, decal_size,
                     p[0], p[1], p[2], r == 0 ? "added" : "refused", g.decal_tex[decal_slot & 3] ? "loaded" : "missing");
            decal_slot = -1;
        }
        world_gl_decals_tick(&g, (int)(dt * 1000.0f));
        if (full && !have_full) {   /* the full scene in front of the first camera (full_scene.c) */
            float dir[2] = { cosf(yaw), sinf(yaw) };
            have_full = full_scene_load(&fs, buf, (size_t)size, &w, eye, dir, 1) == 0;
            plat_log(PLAT_LOG_INFO, "full scene: %d characters, shadows %s, torch %s, GL error 0x%x", fs.nch,
                     fs.have_sh ? "on" : "off", fs.have_pd ? "on" : "off", glGetError());
            full = have_full;
        }
        if (have_full) {
            float vpf[16], ff[3], rf[3], uf[3];
            world_gl_camera(vpf, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f);
            world_gl_camera_basis(yaw, pitch, ff, rf, uf);
            full_scene_draw(&fs, vpf, eye, ff, rf, uf, (now - t0) / 1e6f, frames > 0 ? 1.0f / 30.0f : dt);
        }
        if (swing) {   /* weapon trail: a test swing 10 units ahead, 2 below the eye */
            float vps[16], fs[3], rs[3], us[3], sh[3];
            float d2 = frames > 0 ? 1.0f / 30.0f : dt, ts = frames > 0 ? (float)n / 30.0f : (now - t0) / 1e6f;
            world_gl_camera(vps, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f);
            world_gl_camera_basis(yaw, pitch, fs, rs, us);
            for (int k = 0; k < 3; k++) sh[k] = eye[k] + fs[k] * 10.0f - us[k] * 2.0f;
            test_swing(ts, sh, rs, us);
            weapon_trails_tick(d2);
            int tv = trail_gl_draw(vps, 0);
            if (n == frames - 1) plat_log(PLAT_LOG_INFO, "weapon trails: %d live, %d vertices", weapon_trail_live, tv);
        }
        if (haze && props.haze_count) {   /* heat haze: the objects active at the start */
            float vph[16];
            world_gl_camera(vph, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f);
            haze_gl_tick(frames > 0 ? 1.0f / 30.0f : dt);
            for (int k = 0; k < props.haze_count; k++) {
                const HazeValues *hv = haze_values(props.hazes[k].name);
                if (hv && hv->active) haze_gl_add(props.hazes[k].pos, hv->v, eye, vph, fw, fh);
            }
            int hn = haze_gl_draw(vph, fw, fh);
            if (n == frames - 1) plat_log(PLAT_LOG_INFO, "heat haze: %d objects, %d drawn", props.haze_count, hn);
        }
        if (glows && props.glow_count) {   /* light glows: LightGlow's OnInit values, size 1, not perspective */
            float vpg[16];
            world_gl_camera(vpg, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f);
            for (int k = 0; k < props.glow_count; k++) {
                if (props.glows[k].texture < 0) continue;
                if (!glow_tex[k]) glow_tex[k] = gfx_gl_texture_xbox(&props.textures[props.glows[k].texture], NULL);
                glow_gl_add(glow_tex[k], props.glows[k].pos, 1.0f, 0);
            }
            glow_gl_draw(vpg, 1.0f / tanf(30.0f * 3.14159265f / 180.0f), fw, fh);
            if (n == frames - 1)
                plat_log(PLAT_LOG_INFO, "glows: %d, first coverage %d of 255", props.glow_count, glow_gl_coverage(0));
        }
        if (have_wx) {
            float f[3], r[3], u[3], vp[16];
            world_gl_camera_basis(yaw, pitch, f, r, u);
            world_gl_camera(vp, eye, yaw, pitch, 60.0f, (float)fw / fh, diag * 0.0005f, diag * 2.0f);
            weather_gl_update(&wx, frames > 0 ? 1.0f / 30.0f : dt, eye, f);
            weather_gl_draw(&wx, vp, eye, r, u, 2.0f * tanf(30.0f * 3.14159265f / 180.0f) / (float)fh);
            weather_gl_draw_lens(&wx, fw, fh);
        }
        blur_gl_apply(fw, fh);   /* cut-scene motion blur: after the 3D picture, before the 2D layer */
        if (play) {   /* the game's frame, then its 2D layer in the Xbox order */
            if (n + 1 == trig_f) {
                Obj *t = get_obj(trig_name);
                plat_log(PLAT_LOG_INFO, "frame %d: trigger %d to %s%s", n + 1, trig_n, trig_name, t ? "" : " (no such object)");
                if (t) msg_trigger(t, trig_n);
            }
            LevelPad pad;
            memset(&pad, 0, sizeof pad);
            pad.connected = 1;
            level_frame(&pad, frames > 0 ? 1000.0f / 30.0f : dt * 1000.0f);
            if (hud_on) hud_player_health(view_rec, 70, 100);
            view_hud = view_rec;
            screen2d_begin(fw, fh);
            play2d_draw(&level_camera, level_play.paused || level_play.dead, hud_on && ls.screen < 0 ? draw_view_hud : NULL, NULL);
            screen2d_end();
            if (n + 1 == frames || (trig_f > 0 && (n + 1 - trig_f) % 5 == 0 && n + 1 - trig_f <= 40))
                plat_log(PLAT_LOG_INFO, "frame %d: in-game fader state %d alpha %.3f, letterbox %d", n + 1, hud.fader_mode,
                         (double)hud.fader_alpha, hud.letterbox_state);
        }
        if (cinema) {
            if (cinema == 1) { fader_fade_in(&fade, 1.0f / 1.5f, 0, 0, 0); letterbox_on(&lb, 1.0f); cinema = 2; }
            float d2 = frames > 0 ? 1.0f / 30.0f : dt;
            fader_tick(&fade, d2);
            letterbox_tick(&lb, d2);
            screen2d_begin(fw, fh);
            letterbox_draw(&lb);
            fader_draw(&fade);
            screen2d_end();
        }
        if (hud_on && ls.screen >= 0) {   /* the loading screen over black instead of the HUD */
            screen2d_begin(fw, fh);
            screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 255);
            load_screen_draw(&ls);
            screen2d_end();
        } else if (hud_on && !play) {
            hud_player_health(view_rec, 70, 100);
            screen2d_begin(fw, fh);
            hud_gl_draw(view_rec, HUD_PLAYER_RECORDS);
            if (subs_on) {   /* the cut-scene clock runs from the given time */
                float d2 = frames > 0 ? 1.0f / 30.0f : dt;
                subs_t += d2;
                hud_subs_draw(hud_subs_tick(&subs, subs_t, d2), 0);
            }
            hud_gl_text(1, "Helm's Deep", 0, 440, screen2d_width(), 30, 0, 0, 0xffd2d2d2u, 1);
            screen2d_end();
        }
        if (g.draws > max_draws) max_draws = g.draws;
        if (shot && (frames < 0 || n == frames - 1)) { save_bmp(shot, fw, fh); if (frames < 0) break; }
        plat_video_present();
    }
    double secs = (plat_ticks_us() - t0) / 1e6;
    plat_log(PLAT_LOG_INFO, "%d frames in %.2f s; last frame: %d draws, %d leaves, %d strip triangles (most draws %d); "
             "camera %.1f %.1f %.1f yaw %.2f pitch %.2f", n, secs, g.draws, g.leaves_drawn, g.triangles, max_draws,
             eye[0], eye[1], eye[2], yaw, pitch);
    plat_log(PLAT_LOG_INFO, "last frame: %d prop draws", pg.draws);
    if (g.sector_on) {
        char list[256] = "";
        for (int k = 0; k < g.sector_on_count; k++)
            if (!g.sector_on[k]) snprintf(list + strlen(list), sizeof list - strlen(list), " %d", k);
        plat_log(PLAT_LOG_INFO, "last frame: sectors switched off:%s", list[0] ? list : " none");
    }
    if (have_wx) {
        plat_log(PLAT_LOG_INFO, "last frame: %d %s, %d splash droplets, wind %.2f, %d lens drops, GL error 0x%x",
                 wx.drawn_drops, wx.sim.snow ? "snow drops" : "rain drops", wx.drawn_droplets, wx.wind.m,
                 wx.drawn_lens, glGetError());
        weather_gl_free(&wx);
    }
    if (g.water_sim) plat_log(PLAT_LOG_INFO, "last frame: reflections on %d water groups", g.env_drawn);
    if (g.decal_count) plat_log(PLAT_LOG_INFO, "last frame: %d decals drawn", g.decals_drawn);
    plat_log(PLAT_LOG_INFO, "last frame: level lights: %d lit leaves, %d draws (%d point lights listed)", g.lit_leaves, g.lit_draws, light_gl_count);
    if (have_full) {
        plat_log(PLAT_LOG_INFO, "last frame: full scene %d characters, %d shadow triangles, %d particles, GL error 0x%x",
                 fs.nch, fs.shadow_tris, fs.particles, glGetError());
        full_scene_free(&fs);
    }
    props_gl_free(&pg);
    xbprops_free(&props);
    world_gl_free(&g);
    plat_video_shutdown();
    xbworld_free(&w);
    free(buf);
    return 0;
}
