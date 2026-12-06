/* Check the rain / snow simulation (src/platform/weather.c) against the formats session's
 * reference, tools/formats/rainfx.py: the same printed lines and the same OBJ files (droplets or
 * particles at a few moments, 3 decimals), apart from the first comment line.
 *
 *   weather_check <xbox bundle> <out dir> [--particles] [--seconds 2]
 *   -> <out dir>/rain_splashes.obj or rain_particles.obj / snow_particles.obj
 */
#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *obj;
static int base = 1;
static int nd;
static void put_droplet(void *ctx, double x, double y, double z, double a)
{
    (void)ctx; (void)a;
    double q = 0.08;
    fprintf(obj, "v %.3f %.3f %.3f\nv %.3f %.3f %.3f\nv %.3f %.3f %.3f\n", x - q, y, z, x + q, y, z, x, y, z + 2 * q);
    fprintf(obj, "f %d %d %d\n", base, base + 1, base + 2);
    base += 3;
    nd++;
}
static void count_droplet(void *ctx, double x, double y, double z, double a) { (void)ctx; (void)x; (void)y; (void)z; (void)a; nd++; }

static Weather W;

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: weather_check <xbox bundle> <out dir> [--particles] [--seconds s]\n"); return 2; }
    int particles = 0;
    double seconds = 1.0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--particles")) particles = 1;
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size);
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    XbWorld world;
    if (xbworld_load_bundle(&world, buf, (size_t)size) != 0) { fprintf(stderr, "no world\n"); return 1; }
    const XbRain *g = &world.rain;
    if (!g->present) { printf("%s has no rain / snow\n", argv[1]); return 0; }
    double axis[3] = { 1, 0, 0 };
    weather_init(&W, g, 0.6, axis);
    double sc = g->cells_per_unit;
    double cx = g->x0 + g->nx / sc / 2, cy = g->y0 + g->ny / sc / 2;
    double cam[3] = { cx, cy, weather_impact(g, cx, cy) + 2 }, zero[3] = { 0, 0, 0 };
    char path[1024];
    if (particles) {
        int snow = g->type == 1;
        snprintf(path, sizeof path, "%s/%s", argv[2], snow ? "snow_particles.obj" : "rain_particles.obj");
        obj = fopen(path, "w");
        if (!obj) return 1;
        fprintf(obj, "# %s particles\n", snow ? "snow" : "rain");
        for (int s = 1; s <= (int)(seconds * 30); s++) {
            weather_tick_drops(&W, 1 / 30.0, cam, cam, zero);
            if (s % 15) continue;
            fprintf(obj, "o t%.2f\n", s / 30.0);
            double zmin = 1e30, zmax = -1e30, lmin = 1e30, lmax = -1e30;
            for (int i = 0; i < W.drop_count; i++) {
                double p[3];
                weather_drop_pos(&W, i, p);
                double q = 0.15;
                fprintf(obj, "v %.3f %.3f %.3f\nv %.3f %.3f %.3f\nv %.3f %.3f %.3f\n",
                        p[0] - q, p[1], p[2], p[0] + q, p[1], p[2], p[0], p[1], p[2] + 2 * q);
                fprintf(obj, "f %d %d %d\n", base, base + 1, base + 2);
                base += 3;
                if (p[2] < zmin) zmin = p[2];
                if (p[2] > zmax) zmax = p[2];
                if (W.drop[i].life < lmin) lmin = W.drop[i].life;
                if (W.drop[i].life > lmax) lmax = W.drop[i].life;
            }
            printf("t=%.2f s: %d %s, height above camera %.1f..%.1f, lifetime %.2f..%.2f s\n", s / 30.0, W.drop_count,
                   snow ? "snow drops" : "rain drops", zmin - cam[2], zmax - cam[2], lmin, lmax);
        }
        fclose(obj);
    } else {
        snprintf(path, sizeof path, "%s/rain_splashes.obj", argv[2]);
        obj = fopen(path, "w");
        if (!obj) return 1;
        fprintf(obj, "# rain splash droplets\n");
        for (int s = 1; s <= (int)(seconds * 30); s++) {
            weather_tick_splashes(&W, 1 / 30.0, cam);
            if (s % 10) continue;
            fprintf(obj, "o t%.2f\n", s / 30.0);
            nd = 0;
            weather_droplets(&W, put_droplet, NULL);
            double travel = 0, rise = 0;
            for (int i = 0; i < W.splash_count; i++) {
                double t = W.splash[i].phase * W.splash[i].age;
                if (t * 2.83 > travel) travel = t * 2.83;
                if (t > rise) rise = t;
            }
            printf("t=%.2f s: %d splashes, %d droplets, largest droplet travel %.2f (rise %.2f)\n", s / 30.0,
                   W.splash_count, nd, travel, rise);
        }
        fclose(obj);
        (void)count_droplet;
    }
    xbworld_free(&world);
    free(buf);
    return 0;
}
