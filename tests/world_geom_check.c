/* Check the C reader of the Xbox level geometry (src/platform/xbox_world.c) over every level
 * bundle of the Xbox disc: one line per bundle to compare with the formats session's world.py
 * (tools/formats/world.py, branch claude/formats-d30f07), plus the checks the format allows:
 * vertex sum = header vertex count, strip triangle sum = header triangle count, every index inside
 * its batch's vertices, every texture / buffer present.
 *
 *   world_geom_check <xbox disc root>
 *   line: <bundle> sectors <n> leaves <n> batches <n> vertices <sum> (header <n>) strip-triangles
 *         <sum> (header <n>) triangles <non-degenerate> lightmapped-vertices <n> crc <crc32 of the batch records>
 */
#include "xbox_world.h"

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
    if (argc < 2) { fprintf(stderr, "usage: world_geom_check <xbox disc root>\n"); return 2; }
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/Worlds", argv[1]);
    DIR *d = opendir(dir);
    if (!d) { fprintf(stderr, "no %s\n", dir); return 1; }
    char *names[256];
    int n = 0, bad = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 256)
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
        XbWorld w;
        if (xbworld_load_bundle(&w, buf, (size_t)size) != 0) { free(buf); continue; }
        uint64_t vsum = 0, strip = 0, tris = 0, lit = 0;
        int problems = 0;
        uint32_t crc = 0;
        for (int b = 0; b < w.batch_count; b++) {
            const XbBatch *B = &w.batch[b];
            int32_t rec[7] = { B->texture, B->lightmap, (int32_t)B->flags, B->first_vertex, B->vertex_count,
                               (int32_t)B->first_index, (int32_t)B->index_count };
            crc = crc32_add(crc, rec, sizeof rec);
            vsum += B->vertex_count;
            if (B->index_count >= 2) strip += B->index_count - 2;
            if (B->lightmap >= 0) lit += B->vertex_count;
            uint32_t vb, ib;
            const uint8_t *v = xbworld_vertices(&w, B->texture, &vb);
            const uint8_t *ix = xbworld_indices(&w, B->texture, &ib);
            XbTexture t;
            if (!v || !ix || 32u * (B->first_vertex + B->vertex_count) > vb || 2u * (B->first_index + B->index_count) > ib) {
                problems++;
                continue;
            }
            if (B->texture < w.textures && xbworld_texture(&w, B->texture, &t) != 0) problems++;
            if (B->lightmap >= 0 && xbworld_texture(&w, B->lightmap, &t) != 0) problems++;
            for (uint32_t k = 0; k < B->index_count; k++) {
                uint16_t a = (uint16_t)(ix[2 * (B->first_index + k)] | ix[2 * (B->first_index + k) + 1] << 8);
                if (a < B->first_vertex || a >= B->first_vertex + B->vertex_count) { problems++; break; }
            }
            for (uint32_t k = 0; k + 2 < B->index_count; k++) {
                const uint8_t *q = ix + 2 * (B->first_index + k);
                uint16_t a = (uint16_t)(q[0] | q[1] << 8), c1 = (uint16_t)(q[2] | q[3] << 8), c2 = (uint16_t)(q[4] | q[5] << 8);
                if (a != c1 && c1 != c2 && a != c2) tris++;
            }
        }
        if (vsum != w.header_vertices || strip != w.header_triangles) problems++;
        /* water, plants, sky, clouds */
        uint32_t crc2 = 0;
        for (int k = 0; k < w.water_count; k++) {
            const XbWater *P = &w.water[k];
            int32_t iv[4] = { P->texture, P->texture2, P->kind, P->speed };
            float fv[15] = { P->rgb[0], P->rgb[1], P->rgb[2], P->alpha, P->uv_scale, P->rotation_deg,
                             P->origin[0], P->origin[1], P->origin[2], P->edge1[0], P->edge1[1], P->edge1[2],
                             P->edge2[0], P->edge2[1], P->edge2[2] };
            crc2 = crc32_add(crc2, iv, sizeof iv);
            crc2 = crc32_add(crc2, fv, sizeof fv);
        }
        for (int k = 0; k < w.plant_count; k++) {
            const XbPlant *P = &w.plant[k];
            int32_t iv[2] = { P->texture, P->kind };
            crc2 = crc32_add(crc2, iv, sizeof iv);
            for (int c = 0; c < 4; c++) {
                crc2 = crc32_add(crc2, P->pos[c], 12);
                crc2 = crc32_add(crc2, P->uv[c], 8);
                crc2 = crc32_add(crc2, P->rgba[c], 16);
            }
        }
        int sky_tex = 0;
        for (int k = 0; k < w.sky_count; k++) { XbTexture t; sky_tex += xbworld_texture_at(&w, w.sky[k], &t) == 0; }
        for (int k = 0; k < w.cloud_count; k++) {
            XbTexture t;
            if (xbworld_texture_at(&w, w.cloud[k].texture, &t) != 0) problems++;
        }
        if ((uint32_t)w.water_count != w.header_water || (uint32_t)w.plant_count != w.header_plants) problems++;
        printf("%s sectors %d leaves %d batches %d vertices %llu (header %u) strip-triangles %llu (header %u) "
               "triangles %llu lightmapped-vertices %llu crc %08x water %d plants %d crc %08x sky %d/%d clouds %d%s\n", names[i], w.sectors, w.leaf_count,
               w.batch_count, (unsigned long long)vsum, w.header_vertices, (unsigned long long)strip,
               w.header_triangles, (unsigned long long)tris, (unsigned long long)lit, crc,
               w.water_count, w.plant_count, crc2, sky_tex, w.sky_count, w.cloud_count,
               problems ? " PROBLEMS" : "");
        if (problems) bad++;
        xbworld_free(&w);
        free(buf);
    }
    fprintf(stderr, "%d level bundles with problems\n", bad);
    return bad ? 1 : 0;
}
