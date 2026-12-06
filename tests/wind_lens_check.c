/* Check the wind and the lens drops (src/platform/weather.c) against the formats session's
 * tools/formats/cloth.py Wind and tools/formats/lensdrops.py Lens: prints the wind vector and
 * strength, and the lens drops' quads, every tick of 1/30 s for 20 s (rate 60, forward z 0.3),
 * in a format a short Python driver prints from the reference classes; the outputs must match.
 *
 *   wind_lens_check > c.txt
 */
#include "weather.h"

#include <stdio.h>

static void put_quad(void *ctx, int x, int y, int w, int h, double a)
{
    (void)ctx;
    printf("  q %d %d %d %d %.6f\n", x, y, w, h, a);
}

int main(void)
{
    WxWind w;
    WxLens l;
    wind_init(&w);
    lens_init(&l, 60.0, 0.3);
    for (int s = 1; s <= 600; s++) {
        wind_tick(&w, 1 / 30.0);
        printf("w %d %.6f %.6f %.6f %.6f\n", s, w.m, w.vec[0], w.vec[1], w.vec[2]);
        lens_tick(&l, 1 / 30.0);
        printf("l %d %d\n", s, l.n);
        if (s % 10 == 0) lens_quads(&l, put_quad, NULL);
    }
    return 0;
}
