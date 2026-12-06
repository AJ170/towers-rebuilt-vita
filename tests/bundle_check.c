/* Headless check of the bundle reader (src/game/bundle.c) over whole folders.
 * Prints the same summary lines as tools/formats/bff.py, so the outputs can be diffed:
 *
 *   bundle_check <data root> <folder> [<folder> ...]      e.g. disc/ps2/files WORLDS UI
 *   bundle_check --level <data root> <base> <hero>         one level by the game's naming
 */
#include "bundle.h"
#include "platform.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];

static uint32_t crc32_update(uint32_t crc, const void *buf, size_t n)
{
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    const uint8_t *p = buf;
    crc = ~crc;
    while (n--) crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static int check_file(const char *rel, const char *shown)
{
    size_t size;
    uint8_t *d = plat_file_load(rel, &size);
    if (!d) { printf("%s missing\n", shown); return 1; }
    Bundle b;
    if (bundle_open(&b, d, size) != 0) { printf("%s not-a-bundle\n", shown); plat_free(d); return 1; }
    /* tag histogram, sorted by tag */
    uint32_t *tags = plat_alloc(sizeof(uint32_t) * (b.count + 1));
    for (uint32_t i = 0; i < b.count; i++) tags[i] = bundle_tag(&b, i);
    qsort(tags, b.count, sizeof *tags, cmp_u32);
    uint32_t crc = 0;
    for (uint32_t i = 0; i < b.count; i++) {
        uint8_t t[12];
        uint32_t v[3] = { bundle_tag(&b, i), bundle_offset(&b, i), bundle_asset_size(&b, i) };
        for (int k = 0; k < 3; k++)
            for (int j = 0; j < 4; j++) t[4 * k + j] = (uint8_t)(v[k] >> (8 * j));
        crc = crc32_update(crc, t, 12);
    }
    printf("%s %zu %u ", shown, size, b.count);
    for (uint32_t i = 0; i < b.count;) {
        uint32_t j = i;
        while (j < b.count && tags[j] == tags[i]) j++;
        printf("%s%u:%u", i ? "," : "", tags[i], j - i);
        i = j;
    }
    printf(" %08x\n", crc);
    plat_free(tags);
    plat_free(d);
    return 0;
}

static int names_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
    if (argc >= 5 && !strcmp(argv[1], "--level")) {
        char name[256];
        plat_set_data_root(argv[2]);
        if (!bundle_file_name(name, sizeof name, argv[3], atoi(argv[4]))) {
            printf("unknown hero\n");
            return 1;
        }
        return check_file(name, name);
    }
    if (argc < 3) {
        fprintf(stderr, "usage: bundle_check <data root> <folder> ...\n");
        return 2;
    }
    plat_set_data_root(argv[1]);
    int bad = 0;
    for (int a = 2; a < argc; a++) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s/%s", argv[1], argv[a]);
        DIR *d = opendir(dir);
        if (!d) { printf("%s: no folder\n", dir); bad++; continue; }
        char *names[1024];
        int n = 0;
        struct dirent *e;
        while ((e = readdir(d)) && n < 1024) {
            size_t l = strlen(e->d_name);
            if (l > 4 && e->d_name[l - 4] == '.' && (e->d_name[l - 3] | 32) == 'b' &&
                (e->d_name[l - 2] | 32) == 'f')
                names[n++] = strdup(e->d_name);
        }
        closedir(d);
        qsort(names, n, sizeof *names, names_cmp);
        for (int i = 0; i < n; i++) {
            char rel[1024];
            snprintf(rel, sizeof rel, "%s/%s", argv[a], names[i]);
            bad += check_file(rel, names[i]);
            free(names[i]);
        }
    }
    return bad != 0;
}
