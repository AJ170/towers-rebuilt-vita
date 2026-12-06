/* Check the C reader of the Xbox props and placed scenery (src/platform/xbox_props.c) over every
 * bundle of the Xbox disc: one line per bundle with props, to compare with the formats session's
 * props.py (branch claude/formats-d30f07); every strip index must lie inside its part.
 *
 *   props_check <xbox disc root>
 *   line: <bundle> props <n> parts <n> vertices <sum> indices <sum> placed <n> textured <n> crc <crc32>
 */
#include "xbox_props.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];
static uint32_t crc32_add(uint32_t c, const void *data, size_t n)
{
    const uint8_t *p = data;
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t k = i;
            for (int j = 0; j < 8; j++) k = k & 1 ? 0xEDB88320u ^ (k >> 1) : k >> 1;
            crc_table[i] = k;
        }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}

static int names_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: props_check <xbox disc root>\n"); return 2; }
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
            XbProps P;
            int r = xbprops_load_bundle(&P, buf, (size_t)size);
            if (P.prop_count) {
                uint64_t nv = 0, ni = 0;
                int problems = r != 0, textured = 0;
                for (int k = 0; k < P.part_count; k++) {
                    const XbPropPart *pt = &P.parts[k];
                    nv += pt->nv; ni += pt->ni;
                    for (uint32_t j = 0; j < pt->ni; j++)
                        if ((uint32_t)(pt->indices[2 * j] | pt->indices[2 * j + 1] << 8) >= pt->nv) { problems++; break; }
                }
                uint32_t crc = 0;
                for (int k = 0; k < P.placed_count; k++) {
                    const XbPlaced *pl = &P.placed[k];
                    uint32_t h[2] = { pl->prop_hash, pl->texture_hash };
                    crc = crc32_add(crc, h, 8);
                    crc = crc32_add(crc, pl->pos, 12);
                    crc = crc32_add(crc, pl->rot, 12);
                    textured += pl->texture >= 0;
                }
                printf("%s props %d parts %d vertices %llu indices %llu placed %d textured %d crc %08x%s\n", names[i],
                       P.prop_count, P.part_count, (unsigned long long)nv, (unsigned long long)ni, P.placed_count,
                       textured, crc, problems ? " PROBLEMS" : "");
                if (problems) bad++;
            }
            xbprops_free(&P);
            free(buf);
            free(names[i]);
        }
    }
    fprintf(stderr, "%d bundles with problems\n", bad);
    return bad ? 1 : 0;
}
