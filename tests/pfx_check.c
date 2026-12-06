/* Check the particle reader (src/platform/xbox_pfx.c) against the formats session's
 * tools/formats/pfx.py: prints every effect, emitter, function, the settings and the decoded
 * parameters the renderer uses, one line per emitter, in the format tools/xbox/pfx_lines.py
 * prints from pfx.py's JSON; the two outputs must be identical.
 *
 *   pfx_check <xbox bundle> [...]
 */
#include "xbox_pfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void params(const XbPfxFunc *f)
{
    static const struct { int id; int offs[20]; } P[] = {
        { PFX_EMIT_FOUNTAIN, { 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, -1 } },
        { PFX_EMIT_FOUNTAIN_QUAD, { 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, -1 } },
        { PFX_EMIT_FOUNTAIN_NOPOS, { 8, 12, 16, 20, 24, 28, -1 } },
        { PFX_EMIT_ELLIPSOID, { 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68, -1 } },
        { PFX_TICK_GENERAL, { 8, 12, 16, 20, -1 } },
        { PFX_TICK_GENERAL_GRAVITY_NOCHANGE, { 8, 12, 16, 20, -1 } },
        { PFX_TICK_GENERAL_GRAVITY_ZGRAV, { 8, 12, 16, 20, 24, -1 } },
        { PFX_TICK_GENERAL_GRAVITY, { 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, -1 } },
        { PFX_TICK_GRAVITY_QUAD, { 8, 12, 16, -1 } },
        { PFX_KILL_AGE, { 8, -1 } },
        { PFX_KILL_ALPHA, { 8, -1 } },
    };
    printf(" %s", f->id ? xbpfx_func_name(f->id) : "-");
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
        if (P[i].id != f->id) continue;
        for (int k = 0; P[i].offs[k] >= 0; k++) {
            /* emitEllipsoid +0x48 centre is 3 floats: offsets 72, 76, 80 */
            printf(" %.5f", xbpfx_param(f, P[i].offs[k]));
        }
        if (f->id == PFX_EMIT_ELLIPSOID) printf(" %.5f %.5f %.5f", xbpfx_param(f, 72), xbpfx_param(f, 76), xbpfx_param(f, 80));
    }
}

int main(int argc, char **argv)
{
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { fprintf(stderr, "no %s\n", argv[a]); return 1; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t *b = malloc((size_t)n);
        if (fread(b, 1, (size_t)n, f) != (size_t)n) return 1;
        fclose(f);
        XbPfx p;
        if (xbpfx_load_bundle(&p, b, (size_t)n) != 0) { printf("%s: no particle effects\n", argv[a]); free(b); continue; }
        printf("file effects %d emitters %d frames", p.effect_count, p.emitter_count);
        for (int i = 0; i < p.frame_count; i++) printf(" %u:%dx%d", p.frame_id[i], p.frame_tex[i].w, p.frame_tex[i].h);
        printf("\n");
        for (int e = 0; e < p.effect_count; e++) {
            const XbPfxEffect *E = &p.effect[e];
            for (int k = 0; k < E->count; k++) {
                const XbPfxEmitter *M = &p.emitter[E->first + k];
                const XbPfxSettings *S = &M->s;
                printf("%u %d", E->id, M->slot);
                params(&M->emit); params(&M->tick); params(&M->extra); params(&M->kill);
                printf(" | %d %d %d %d %d %d %d %d | %.5f %.5f %.5f %.5f | %d %d %d %d %d |", S->colour_start[0],
                       S->colour_start[1], S->colour_start[2], S->colour_start[3], S->colour_end[0], S->colour_end[1],
                       S->colour_end[2], S->colour_end[3], S->size[0], S->size[1], S->lifetime[0], S->lifetime[1],
                       S->rate, S->max_particles, S->blend, S->props, S->flags);
                for (int fr = 0; fr < S->frame_count && fr < 8; fr++) printf(" %u", S->frames[fr]);
                printf(" | %d\n", S->frame_flags);
            }
        }
        xbpfx_free(&p);
        free(b);
    }
    return 0;
}
