/* Check the C texture decoder (src/platform/xbox_texture.c) over the Xbox disc: every texture of
 * every bundle is found and decoded (all mip levels); one line per texture with its full-size
 * picture's CRC-32, to compare with the formats session's Python decoder
 * (tools/formats/textures.py, branch claude/formats-d30f07):
 *
 *   tex_check <xbox disc root> > c.txt          (Worlds/ and UI/ bundles)
 *   line: <bundle> <tag> <asset> <offset> <w>x<h> <format> <mips> <crc32 of the RGBA of mip 0>
 */
#include "xbox_texture.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];

static uint32_t crc32_buf(const uint8_t *p, size_t n)
{
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

typedef struct { const char *name; int count, bad_mips; } Ctx;

static void one(const XbTexture *t, int asset, uint32_t tag, uint32_t offset, void *vctx)
{
    Ctx *c = vctx;
    uint8_t *rgba = malloc((size_t)t->w * t->h * 4);
    uint32_t crc = 0;
    if (xbtex_decode_rgba(t, 0, rgba) == 0) crc = crc32_buf(rgba, (size_t)t->w * t->h * 4);
    for (int m = 1; m < t->mips; m++)
        if (xbtex_decode_rgba(t, m, rgba) != 0) c->bad_mips++;
    printf("%s %u %d %06x %dx%d %s %d %08x\n", c->name, tag, asset, offset, t->w, t->h,
           xbtex_format_name(t->format), t->mips, crc);
    free(rgba);
    c->count++;
}

static int names_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: tex_check <xbox disc root>\n"); return 2; }
    const char *sub[] = { "Worlds", "UI" };
    int total = 0, bundles = 0, bad = 0;
    for (int s = 0; s < 2; s++) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s/%s", argv[1], sub[s]);
        DIR *d = opendir(dir);
        if (!d) continue;
        char *names[512];
        int n = 0;
        struct dirent *e;
        while ((e = readdir(d)) && n < 512) {
            size_t l = strlen(e->d_name);
            if (l > 4 && e->d_name[l - 4] == '.' && (e->d_name[l - 3] | 32) == 'b' && (e->d_name[l - 2] | 32) == 'f')
                names[n++] = strdup(e->d_name);
        }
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
            Ctx c = { names[i], 0, 0 };
            xbtex_list_bundle(buf, (size_t)size, one, &c);
            if (c.bad_mips) { fprintf(stderr, "%s: %d mip levels outside the data\n", names[i], c.bad_mips); bad++; }
            total += c.count;
            bundles++;
            free(buf);
            free(names[i]);
        }
    }
    fprintf(stderr, "%d bundles, %d textures, %d bundles with problems\n", bundles, total, bad);
    return bad ? 1 : 0;
}
