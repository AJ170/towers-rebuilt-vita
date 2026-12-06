/* .BF? bundles - see bundle.h. */
#include "bundle.h"

#include <stdio.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int bundle_file_name(char *out, size_t out_size, const char *base, int hero)
{
    /* ClMissionLoader::load: @946 "%s.bfa", @947 "%s.bfl", @948 "%s.bfg", @949 "%s.bfi",
     * front end (mission kinds 1 and 2) @953 "%s.bff" */
    static const char *ext[] = { "bff", "bfa", "bfl", "bfg", "bfi" };
    if (hero < 0 || hero > HERO_4) return 0;
    snprintf(out, out_size, "%s.%s", base, ext[hero]);
    return 1;
}

int bundle_open(Bundle *b, uint8_t *data, size_t size)
{
    memset(b, 0, sizeof *b);
    if (size < 12 || data[0] != 9) return -1;      /* loadBFFFile: *file == '\t' */
    uint32_t t = rd32(data + 4);
    if ((size_t)t + 4 > size) return -1;
    uint32_t n = rd32(data + t);
    if ((size_t)t + 4 + (size_t)n * 12 > size) return -1;
    b->data = data;
    b->size = size;
    b->count = n;                                    /* *(file + file[4]) */
    b->table = data + t + 4;                         /* file + file[4] + 4 */
    for (uint32_t i = 0; i < n; i++)
        if (bundle_offset(b, i) > t) return -1;
    return 0;
}

uint32_t bundle_tag(const Bundle *b, uint32_t i)    { return rd32(b->table + 12 * i); }
uint32_t bundle_offset(const Bundle *b, uint32_t i) { return rd32(b->table + 12 * i + 4); }
uint32_t bundle_name(const Bundle *b, uint32_t i)   { return rd32(b->table + 12 * i + 8); }
uint8_t *bundle_data(const Bundle *b, uint32_t i)   { return b->data + bundle_offset(b, i); }

uint32_t bundle_asset_size(const Bundle *b, uint32_t i)
{
    uint32_t off = bundle_offset(b, i), end = rd32(b->data + 4);
    for (uint32_t j = 0; j < b->count; j++) {
        uint32_t o = bundle_offset(b, j);
        if (o > off && o < end) end = o;
    }
    return end - off;
}

int bundle_find(const Bundle *b, uint32_t tag)
{
    for (uint32_t i = 0; i < b->count; i++)
        if (bundle_tag(b, i) == tag) return (int)i;
    return -1;
}
