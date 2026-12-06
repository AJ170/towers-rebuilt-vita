/* Check the C reader of the Xbox characters (src/platform/xbox_chars.c) over every bundle of the
 * Xbox disc, against the formats session's chars.py / anims.py (branch claude/formats-d30f07):
 *   counts: <bundle> models <n> parts <n> vertices <sum> indices <sum> palette <sum> sets <n>
 *           bones <sum> anims <n> rotkeys <sum> transkeys <sum> linked <n>
 *   poses:  skin <bundle> <set index> <slot> <bone> 16 floats   (the first two animations of every
 *           set at half their length) - compared numerically by the reference script
 * Every strip index must lie inside its part and every palette bone inside the model's skeleton.
 *
 *   chars_check <xbox disc root> [--poses]
 */
#include "xbox_chars.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int names_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
    xbanim_root_moves = 1;
    if (argc < 2) { fprintf(stderr, "usage: chars_check <xbox disc root> [--poses]\n"); return 2; }
    int poses = argc > 2 && !strcmp(argv[2], "--poses");
    const char *sub[] = { "Worlds", "UI" };
    int bad = 0;
    for (int s = 0; s < 2; s++) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s/%s", argv[1], sub[s]);
        DIR *d = opendir(dir);
        if (!d) continue;
        char *names[512];
        int n = 0;
        struct dirent *e;
        while ((e = readdir(d)) && n < 512)
            if (strlen(e->d_name) > 4 && strchr(e->d_name, '.')) names[n++] = strdup(e->d_name);
        closedir(d);
        qsort(names, n, sizeof *names, names_cmp);
        for (int i = 0; i < n; i++) {
            char path[2048];
            snprintf(path, sizeof path, "%s/%s", dir, names[i]);
            FILE *f = fopen(path, "rb");
            if (!f) continue;
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            fseek(f, 0, SEEK_SET);
            uint8_t *buf = malloc((size_t)size);
            if (fread(buf, 1, (size_t)size, f) != (size_t)size) { fclose(f); free(buf); continue; }
            fclose(f);
            XbChars c;
            int r = xbchars_load_bundle(&c, buf, (size_t)size);
            if (c.models || c.sets) {
                long long parts = 0, nv = 0, ni = 0, pal = 0, bones = 0, anims = 0, rk = 0, tk = 0;
                int problems = r != 0, linked = 0;
                for (int m = 0; m < c.models; m++) {
                    const XbModel *M = &c.model[m];
                    parts += M->parts;
                    for (int p = 0; p < M->parts; p++) {
                        const XbModelPart *P = &M->part[p];
                        nv += P->nv; ni += P->ni;
                        for (int k = 0; k < XB_MAX_SLOTS; k++) if (P->slot_bone[k] != 0xff) pal++;
                        for (uint32_t j = 0; j < P->ni; j++)
                            if ((uint32_t)(P->indices[2 * j] | P->indices[2 * j + 1] << 8) >= P->nv) { problems++; break; }
                        if (c.model_set[m] >= 0)
                            for (int k = 0; k < XB_MAX_SLOTS; k++)
                                if (P->slot_bone[k] != 0xff && P->slot_bone[k] >= c.set[c.model_set[m]].bones) problems++;
                    }
                    linked += c.model_set[m] >= 0;
                }
                for (int k = 0; k < c.sets; k++) {
                    const XbAnimSet *S = &c.set[k];
                    bones += S->bones;
                    for (int a = 0; a < S->slots; a++) {
                        if (!S->anim[a]) continue;
                        anims++;
                        for (int b = 0; b < S->bones; b++) { rk += S->anim[a]->bone[b].rot_keys; tk += S->anim[a]->bone[b].trans_keys; }
                    }
                }
                if (!poses)
                    printf("%s models %d parts %lld vertices %lld indices %lld palette %lld sets %d bones %lld anims %lld "
                           "rotkeys %lld transkeys %lld linked %d%s\n", names[i], c.models, parts, nv, ni, pal, c.sets,
                           bones, anims, rk, tk, linked, problems ? " PROBLEMS" : "");
                else
                    for (int k = 0; k < c.sets; k++) {
                        const XbAnimSet *S = &c.set[k];
                        float (*mats)[16] = malloc((size_t)S->bones * sizeof *mats);
                        int done = 0;
                        for (int a = 0; a < S->slots && done < 2; a++) {
                            if (!S->anim[a]) continue;
                            done++;
                            float tick = S->anim[a]->end * 0.5f;
                            xbanim_skin(S, S->anim[a], tick, mats);
                            for (int b = 0; b < S->bones; b++) {
                                printf("skin %s %d %d %d", names[i], k, a, b);
                                for (int q = 0; q < 16; q++) printf(" %.6g", mats[b][q]);
                                printf("\n");
                            }
                        }
                        free(mats);
                    }
                if (problems) bad++;
            }
            xbchars_free(&c);
            free(buf);
            free(names[i]);
        }
    }
    fprintf(stderr, "%d bundles with problems\n", bad);
    return bad ? 1 : 0;
}
