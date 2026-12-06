/* Animated characters on the GPU: see chars_gl.h. */
#include "chars_gl.h"
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "light_gl.h"
#include "fog_gl.h"

int char_gl_fog;
float char_gl_clip_z = -3.0e38f;

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* u_bones: per palette slot three vec4 = the first three columns of the row-vector skin matrix,
   so register r (= 3 x slot) + j is column j: p'_j = dot(vec4(p, 1), u_bones[r + j]). */
static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec3 a_nrm;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_bw;\n"                 /* register0, weight0, register1, weight1 */
    "uniform mat4 u_mvp;\n"
    "uniform vec4 u_bones[192];\n"
    "uniform vec3 u_sun_dir;\n"
    "uniform vec3 u_sun_col;\n"
    "uniform vec3 u_ambient;\n"
    "uniform vec3 u_fill_dir;\n"
    "uniform vec3 u_pl0_dir;\n"              /* the two nearest point lights (c10 / c14, c11 / c15) */
    "uniform vec3 u_pl0_col;\n"
    "uniform vec3 u_pl1_dir;\n"
    "uniform vec3 u_pl1_col;\n"
    "uniform vec3 u_spec_dir;\n"
    "uniform vec3 u_view_dir;\n"
    "uniform vec4 u_spec_col;\n"
    "uniform float u_spec_pow;\n"
    "uniform mat4 u_model;\n"
    FOG_VS_DECL
    "varying vec3 v_light;\n"
    "varying vec3 v_spec;\n"
    "varying vec2 v_uv;\n"
    "varying float v_wz;\n"
    "void main()\n"
    "{\n"
    /* floor first: the Vita's GPU rounds int() to the nearest even number (int(3.5) = 4) where
       GLSL truncates, which put every odd register one row off (the "spikes") */
    "  int r0 = int(floor(a_bw.x + 0.5));\n"
    "  int r1 = int(floor(a_bw.z + 0.5));\n"
    "  vec4 p = vec4(a_pos, 1.0);\n"
    "  vec4 n = vec4(a_nrm, 0.0);\n"
    "  vec3 q0 = vec3(dot(p, u_bones[r0]), dot(p, u_bones[r0 + 1]), dot(p, u_bones[r0 + 2]));\n"
    "  vec3 q1 = vec3(dot(p, u_bones[r1]), dot(p, u_bones[r1 + 1]), dot(p, u_bones[r1 + 2]));\n"
    "  vec3 m0 = vec3(dot(n, u_bones[r0]), dot(n, u_bones[r0 + 1]), dot(n, u_bones[r0 + 2]));\n"
    "  vec3 m1 = vec3(dot(n, u_bones[r1]), dot(n, u_bones[r1 + 1]), dot(n, u_bones[r1 + 2]));\n"
    "  vec3 pos = q0 * a_bw.y + q1 * a_bw.w;\n"
    "  vec3 nrm = normalize(m0 * a_bw.y + m1 * a_bw.w + vec3(0.0, 0.0, 0.0001));\n"
    "  gl_Position = u_mvp * vec4(pos, 1.0);\n"
    "  vec3 wp = (u_model * vec4(pos, 1.0)).xyz;\n"
    "  v_wz = wp.z;\n"
    FOG_VS_CALC("wp")
    "  float l1 = max(dot(nrm, u_sun_dir), 0.0);\n"
    "  float l2 = max(dot(nrm, u_fill_dir), 0.0) * 0.4;\n"
    "  vec3 lp = u_pl0_col * max(dot(nrm, u_pl0_dir), 0.0) + u_pl1_col * max(dot(nrm, u_pl1_dir), 0.0);\n"
    "  v_light = min(u_ambient + u_sun_col * (l1 + l2) + lp, vec3(1.0));\n"
    "  float sd = dot(nrm, u_spec_dir);\n"
    "  vec3 rf = nrm * (sd * 2.0) - u_spec_dir;\n"
    "  float sv = dot(rf, u_view_dir) * clamp(sd * 3.0, 0.0, 1.0);\n"
    "  float sp = sv > 0.0 ? pow(sv, u_spec_pow) : 0.0;\n"
    "  v_spec = u_spec_col.rgb * (sp * u_spec_col.w);\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_gloss;\n"
    "uniform float u_fade;\n"
    "uniform float u_clipz;\n"
    FOG_FS_DECL
    "varying vec3 v_light;\n"
    "varying vec3 v_spec;\n"
    "varying vec2 v_uv;\n"
    "varying float v_wz;\n"
    "void main()\n"
    "{\n"
    "  if (v_wz < u_clipz)\n"            /* (in the lake's mirror: what is under the water. The Xbox: the water's depth first, 0x49640) */
    "    discard;\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  if (c.a < 0.01)\n"
    "    discard;\n"
    "  float gm = texture2D(u_gloss, v_uv).a;\n"
    "  vec4 o = vec4(min(c.rgb * v_light + v_spec * (gm * 2.0), vec3(1.0)), 1.0);\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = vec4(o.rgb, u_fade < 1.0 ? c.a * u_fade : fv);\n"
    "}\n";

/* only the shine, for characters that shimmer (pixel shaders 24-26): shine x min(2 a, 1) x min(4 a, 1), a = the
   shimmer picture's alpha; the fog dims it (it is added to the picture) */
static const char *SHIMMER_FS =
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_gloss;\n"
    FOG_FS_DECL
    "varying vec3 v_light;\n"
    "varying vec3 v_spec;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  float a = texture2D(u_gloss, v_uv).a;\n"
    "  if (a <= 0.0)\n"
    "    discard;\n"
    "  vec4 o = vec4(min(v_spec, vec3(1.0)) * (min(a * 2.0, 1.0) * min(a * 4.0, 1.0)), 1.0);\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = o;\n"
    "}\n";

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* a tag-300 texture of the bundle by name hash; found_holes: it is see-through in places (DXT1) */
static int found_holes;
static unsigned bundle_texture(const uint8_t *d, size_t size, uint32_t hash)
{
    if (!hash || size < 8) return 0;
    uint32_t tab = rd32(d + 4), n = rd32(d + tab);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = d + tab + 4 + 12 * i;
        if (rd32(e) != 300 || rd32(e + 8) != hash) continue;
        uint32_t off = rd32(e + 4), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = rd32(d + tab + 4 + 12 * j + 4);
            if (o > off && o < end) end = o;
        }
        XbTexture t;
        if (xbtex_parse(d + off, NULL, d + end, &t) == 0) {
            found_holes = t.format == XBFMT_DXT1 && xbtex_holes(&t) > 0.02f;
            return gfx_gl_texture_xbox(&t, NULL);
        }
    }
    return 0;
}

void char_gl_texture(CharGL *g, const uint8_t *bundle, size_t size, uint32_t hash)
{
    unsigned t = bundle_texture(bundle, size, hash);
    if (!t) return;
    if (g->tex[0]) gfx_gl_texture_free(g->tex[0]);
    g->tex[0] = t;
    g->holes = found_holes;
}

/* the fill light: the sun's direction turned 150 degrees about the vertical (0x2B680 builds the
   rotation into the matrix at 0x201230 with 150 x pi / 180; 0xFF1BB applies it) */
static void fill_from_sun(CharGL *g)
{
    const float c = cosf(150.0f * 3.14159265f / 180.0f), s = sinf(150.0f * 3.14159265f / 180.0f);
    g->fill_dir[0] = g->sun_dir[0] * c - g->sun_dir[1] * s;
    g->fill_dir[1] = g->sun_dir[0] * s + g->sun_dir[1] * c;
    g->fill_dir[2] = g->sun_dir[2];
}

static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* the shine light (c18): normalize(25 x the sun's (unnormalised) x and y, height) - the figure
   code normalises the world loader's (sun x 25, sun y 25, height) */
static void spec_from_sun(CharGL *g, float hgt)
{
    float v[3] = { g->sun_dir[0] * 25.0f, g->sun_dir[1] * 25.0f, hgt };
    for (int k = 0; k < 3; k++) g->light_pos[k] = v[k];
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int k = 0; k < 3; k++) g->spec_dir[k] = l > 0 ? v[k] / l : (k == 2);
}

/* SKIN_SPLIT: part p's strip as triangles, gathered in order into pieces whose vertices use at
   most CHAR_SPLIT_SLOTS palette entries; each piece gets its own vertices (registers renumbered to
   the piece's palette) and indices. Same triangles, same winding (a strip's odd ones swapped). */
int chars_gl_split_slots = CHAR_SPLIT_SLOTS;   /* SKIN_SPLIT: a piece's palette ("split<n>", 1-32) */

static int vertex_slot(float r, int slots)
{
    int s = (int)(r + 0.5f) / 3;
    return s >= 0 && s < slots ? s : 0;
}

static void split_part(CharGL *g, int p)
{
    const XbModelPart *P = &g->model->part[p];
    int slots = P->slots < XB_MAX_SLOTS ? P->slots : XB_MAX_SLOTS;
    if (P->ni < 3 || !P->vertices) return;
    uint32_t ntri = 0, maxtri = P->ni - 2;
    uint16_t (*tri)[3] = (uint16_t (*)[3])malloc((size_t)maxtri * sizeof *tri);
    int32_t *map = (int32_t *)malloc((size_t)P->nv * sizeof *map);
    float *vb = (float *)malloc((size_t)maxtri * 3 * 12 * sizeof(float));
    uint16_t *ib = (uint16_t *)malloc((size_t)maxtri * 3 * sizeof *ib);
    struct CharPiece *pc = (struct CharPiece *)calloc((size_t)maxtri, sizeof *pc);   /* (at most one a triangle) */
    if (!tri || !map || !vb || !ib || !pc) goto done;
    for (uint32_t i = 0; i + 2 < P->ni; i++) {
        uint16_t a = (uint16_t)(P->indices[2 * i] | P->indices[2 * i + 1] << 8);
        uint16_t b = (uint16_t)(P->indices[2 * i + 2] | P->indices[2 * i + 3] << 8);
        uint16_t c = (uint16_t)(P->indices[2 * i + 4] | P->indices[2 * i + 5] << 8);
        if (a == b || b == c || a == c || a >= P->nv || b >= P->nv || c >= P->nv) continue;
        if (i & 1) { uint16_t t = a; a = b; b = t; }
        tri[ntri][0] = a; tri[ntri][1] = b; tri[ntri][2] = c;
        ntri++;
    }
    int np = 0;
    uint32_t t = 0;
    while (t < ntri) {
        /* the piece's palette: old slot -> new slot (-1: not in it) */
        int8_t newslot[XB_MAX_SLOTS];
        memset(newslot, -1, sizeof newslot);
        struct CharPiece *K = &pc[np];
        K->slots = 0;
        uint32_t first = t;
        for (; t < ntri; t++) {
            int need[6], nn = 0;
            for (int k = 0; k < 3; k++) {
                float in[12];
                memcpy(in, P->vertices + (size_t)tri[t][k] * 48, 48);
                int s0 = vertex_slot(in[8], slots), s1 = vertex_slot(in[10], slots);
                need[nn++] = s0; need[nn++] = s1;
            }
            int add = 0;
            for (int k = 0; k < nn; k++) {
                if (newslot[need[k]] >= 0) continue;
                int dup = 0;
                for (int j = 0; j < k; j++) if (need[j] == need[k]) dup = 1;
                if (!dup) add++;
            }
            if (K->slots + add > chars_gl_split_slots) break;
            for (int k = 0; k < nn; k++)
                if (newslot[need[k]] < 0) {
                    newslot[need[k]] = (int8_t)K->slots;
                    K->slot_bone[K->slots++] = P->slot_bone[need[k]];
                }
        }
        if (t == first) break;   /* (a triangle that needs more than the limit by itself: cannot be) */
        /* the piece's vertices and indices */
        for (uint32_t v = 0; v < P->nv; v++) map[v] = -1;
        uint32_t nvb = 0, nib = 0;
        for (uint32_t q = first; q < t; q++)
            for (int k = 0; k < 3; k++) {
                uint16_t v = tri[q][k];
                if (map[v] < 0) {
                    float in[12];
                    memcpy(in, P->vertices + (size_t)v * 48, 48);
                    in[8] = (float)(3 * newslot[vertex_slot(in[8], slots)]);
                    in[10] = (float)(3 * newslot[vertex_slot(in[10], slots)]);
                    memcpy(vb + (size_t)nvb * 12, in, 48);
                    map[v] = (int32_t)nvb++;
                }
                ib[nib++] = (uint16_t)map[v];
            }
        glGenBuffers(1, &K->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, K->vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nvb * 48, vb, GL_STATIC_DRAW);
        glGenBuffers(1, &K->ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, K->ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)nib * 2, ib, GL_STATIC_DRAW);
        K->ni = nib;
        np++;
    }
    if (np > 0 && t == ntri) {
        /* (kept at its first size: one piece a triangle at most, a few kilobytes) */
        g->piece[p] = pc;
        g->npiece[p] = np;
        pc = NULL;
    } else {   /* not split after all: the part draws as it is */
        for (int k = 0; k < np; k++) { glDeleteBuffers(1, &pc[k].vbo); glDeleteBuffers(1, &pc[k].ibo); }
    }
done:
    free(tri); free(map); free(vb); free(ib); free(pc);
}

static void find_uniforms(CharGL *g)
{
    g->u_mvp = glGetUniformLocation(g->program, "u_mvp");
    g->u_bones = glGetUniformLocation(g->program, "u_bones");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    g->u_sun_dir = glGetUniformLocation(g->program, "u_sun_dir");
    g->u_sun_col = glGetUniformLocation(g->program, "u_sun_col");
    g->u_ambient = glGetUniformLocation(g->program, "u_ambient");
    g->u_fill_dir = glGetUniformLocation(g->program, "u_fill_dir");
    g->u_model = glGetUniformLocation(g->program, "u_model");
    g->u_clipz = glGetUniformLocation(g->program, "u_clipz");
    g->u_fog = glGetUniformLocation(g->program, "u_fog");
    g->u_fogcol = glGetUniformLocation(g->program, "u_fogcol");
    g->u_eye = glGetUniformLocation(g->program, "u_eye");
    g->u_pl_dir[0] = glGetUniformLocation(g->program, "u_pl0_dir");
    g->u_pl_col[0] = glGetUniformLocation(g->program, "u_pl0_col");
    g->u_pl_dir[1] = glGetUniformLocation(g->program, "u_pl1_dir");
    g->u_pl_col[1] = glGetUniformLocation(g->program, "u_pl1_col");
    g->u_spec_dir = glGetUniformLocation(g->program, "u_spec_dir");
    g->u_view_dir = glGetUniformLocation(g->program, "u_view_dir");
    g->u_spec_col = glGetUniformLocation(g->program, "u_spec_col");
    g->u_spec_pow = glGetUniformLocation(g->program, "u_spec_pow");
    g->u_fade = glGetUniformLocation(g->program, "u_fade");
    g->u_gloss = glGetUniformLocation(g->program, "u_gloss");
}

int char_gl_init(CharGL *g, const XbChars *c, int m, const uint8_t *bundle, size_t size)
{
    static const char *const attribs[] = { "a_pos", "a_nrm", "a_uv", "a_bw", NULL };
    memset(g, 0, sizeof *g);
    chars_gl_skin_decide();
    if (chars_gl_skin_mode == SKIN_GPU96 || chars_gl_skin_mode == SKIN_SPLIT) {   /* a smaller table (chars_gl_gpu_rows) */
        static char *vsn;
        if (!vsn) {
            const char *at = strstr(VS, "u_bones[192]");
            size_t n = strlen(VS);
            vsn = at ? (char *)malloc(n + 1) : NULL;
            if (vsn) {
                char num[40];
                snprintf(num, sizeof num, "u_bones[%d]            ", chars_gl_gpu_rows);
                memcpy(vsn, VS, n + 1);
                memcpy(vsn + (at - VS), num, 12);   /* "u_bones[192]" is 12 characters: padded with spaces */
            }
        }
        g->program = vsn ? gl_api_program_shared(vsn, FS, attribs, "characters_rows") : 0;
    } else {
        g->program = gl_api_program_shared(VS, FS, attribs, "characters");   /* compiled once for the run (vitaGL / Vita3K) */
    }
    if (!g->program) return -1;
    find_uniforms(g);
    g->model = &c->model[m];
    g->set = c->model_set[m] >= 0 ? &c->set[c->model_set[m]] : NULL;
    if (g->set) g->skin = calloc((size_t)g->set->bones, sizeof *g->skin);
    for (int p = 0; p < g->model->parts; p++) {
        const XbModelPart *P = &g->model->part[p];
        glGenBuffers(1, &g->vbo[p]);
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo[p]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)P->nv * 48, P->vertices, GL_STATIC_DRAW);
        glGenBuffers(1, &g->ibo[p]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[p]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)P->ni * 2, P->indices, GL_STATIC_DRAW);
        if (chars_gl_skin_mode == SKIN_SPLIT && P->slots > chars_gl_split_slots) {
            split_part(g, p);
            plat_log(PLAT_LOG_INFO, "characters: model %d part %d (%d palette entries, %u vertices, %u indices) -> %d pieces",
                     m, p, P->slots, P->nv, P->ni, g->npiece[p]);
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    found_holes = 0;
    g->tex[0] = bundle_texture(bundle, size, c->model_tex[m][0]);
    g->holes = found_holes;
    g->tex[1] = bundle_texture(bundle, size, c->model_tex[m][1]);
    static const uint8_t grey[4] = { 180, 180, 180, 255 };
    g->grey = gfx_gl_texture_rgba(1, 1, grey);
    static const uint8_t black[4] = { 0, 0, 0, 0 };   /* "no gloss mask": alpha 0, no shine */
    g->black = gfx_gl_texture_rgba(1, 1, black);
    /* a neutral light: from the upper front, soft ambient */
    float sd[3] = { 0.3f, -0.5f, 0.8f }, sc[3] = { 0.75f, 0.75f, 0.75f }, am[3] = { 0.4f, 0.4f, 0.42f };
    memcpy(g->sun_dir, sd, sizeof sd); memcpy(g->sun_col, sc, sizeof sc); memcpy(g->ambient, am, sizeof am);
    fill_from_sun(g);
    /* the shine: the model's settings; the shine light from the neutral sun, height 30 */
    const XbModel *M = &c->model[m];
    for (int k = 0; k < 3; k++) g->spec_col[k] = M->spec_col[k];
    g->spec_bright = M->spec_bright;
    g->spec_power = M->spec_power > 0 ? M->spec_power : 1.0f;
    spec_from_sun(g, 30.0f);
    g->shadow_keep = 90.0f / 255.0f;
    static const float fwd[3] = { 0, 1, 0 };
    char_gl_view(g, fwd);
    return 0;
}

void char_gl_sun(CharGL *g, const float dir[3])
{
    memcpy(g->sun_dir, dir, sizeof g->sun_dir);
    fill_from_sun(g);
    spec_from_sun(g, 30.0f);
}

void char_gl_view(CharGL *g, const float fwd[3])
{
    for (int k = 0; k < 3; k++) g->view_dir[k] = -fwd[k];   /* towards the camera */
}

void char_gl_level_light(CharGL *g, const XbWorld *w)
{
    if (!w || !w->data || w->size < 0x100) return;
    float d[3];
    for (int k = 0; k < 3; k++) {
        g->sun_col[k] = rdf(w->data + 0xd0 + 4 * k);
        d[k] = rdf(w->data + 0xe0 + 4 * k);
        g->ambient[k] = rdf(w->data + 0xf0 + 4 * k);
    }
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);   /* the game normalises it (0x23220) */
    if (l > 0) for (int k = 0; k < 3; k++) g->sun_dir[k] = d[k] / l;
    fill_from_sun(g);
    /* the shine light's height: the level's specular block (+0x64) first float, else 30
       (world loader 0x447E0: 0x3C35D0.. = sun x 25, sun y 25, height) */
    float hgt = 30.0f;
    uint32_t sb = (uint32_t)(w->data[0x64] | w->data[0x65] << 8 | w->data[0x66] << 16 | (uint32_t)w->data[0x67] << 24);
    if (sb && sb + 4 <= w->size) hgt = rdf(w->data + sb);
    spec_from_sun(g, hgt);
    /* the shadows' darkness: 0x515A0 passes the block's +4 (an integer; 45 without a block)
       x 2 to 0x2FFD0 as the alpha of the full-screen quad, blended dst x src alpha */
    int sv = 45;
    if (sb && sb + 8 <= w->size) sv = (int)(w->data[sb + 4] | w->data[sb + 5] << 8 | w->data[sb + 6] << 16 | (uint32_t)w->data[sb + 7] << 24);
    g->shadow_keep = (float)((sv * 2) & 255) / 255.0f;
}

static void mul(float o[16], const float a[16], const float b[16])
{
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            o[c * 4 + r] = s;
        }
}

static void draw_posed(CharGL *g, const float vp[16], const float (*models)[16], int n);

int chars_gl_skin_mode = -1;   /* -1: decided at the first use (chars_gl_skin_decide) */
uint64_t chars_gl_skin_us, chars_gl_pose_us;

static const char *const skin_names[] = { "gpu", "cpu", "client", "gpuN", "split" };
int chars_gl_gpu_rows = 96;   /* SKIN_GPU96: the table's rows (skin.txt / LOTR_SKIN "gpu<rows>") */

const char *chars_gl_skin_mode_name(void)
{
    return chars_gl_skin_mode >= 0 && chars_gl_skin_mode < 5 ? skin_names[chars_gl_skin_mode] : "?";
}

/* the mode: skin.txt in the Vita's data folder, or LOTR_SKIN on the PC ("gpu", "cpu", "client",
   "gpu96"); without one, the platform's default */
void chars_gl_skin_decide(void)
{
    if (chars_gl_skin_mode >= 0) return;
    char word[16] = { 0 };
#ifdef __vita__
    chars_gl_skin_mode = SKIN_GPU;   /* (all on the GPU since the shader floors before int(): 44 fps in 00ISUL1) */
    size_t n = 0;
    char *f = (char *)plat_file_load("skin.txt", &n);
    if (f) { memcpy(word, f, n < 15 ? n : 15); plat_free(f); }
#else
    chars_gl_skin_mode = SKIN_GPU;
    const char *e = getenv("LOTR_SKIN");
    if (!e && getenv("LOTR_CPU_SKIN") && getenv("LOTR_CPU_SKIN")[0] == '1') e = "cpu";
    if (e) snprintf(word, sizeof word, "%s", e);
#endif
    if (!strncmp(word, "gpu", 3) && word[3] >= '1' && word[3] <= '9') {   /* "gpu<rows>": 3 to 189 */
        int r = atoi(word + 3);
        if (r >= 3 && r <= 189) { chars_gl_skin_mode = SKIN_GPU96; chars_gl_gpu_rows = r - r % 3; }
    }
    else if (!strcmp(word, "gpu") || !strncmp(word, "gpu\n", 4) || !strncmp(word, "gpu\r", 4)) chars_gl_skin_mode = SKIN_GPU;
    else if (!strncmp(word, "cpu", 3)) chars_gl_skin_mode = SKIN_CPU;
    else if (!strncmp(word, "client", 6)) chars_gl_skin_mode = SKIN_CLIENT;
    else if (!strncmp(word, "split", 5)) {
        chars_gl_skin_mode = SKIN_SPLIT;
        int n = atoi(word + 5);
        if (n >= 1 && n <= CHAR_SPLIT_SLOTS) chars_gl_split_slots = n;
    }
    if (chars_gl_skin_mode == SKIN_SPLIT) chars_gl_gpu_rows = 3 * chars_gl_split_slots;
    plat_log(PLAT_LOG_INFO, "characters: skinning mode %s (table rows %d)", skin_names[chars_gl_skin_mode],
             chars_gl_skin_mode == SKIN_GPU96 || chars_gl_skin_mode == SKIN_SPLIT ? chars_gl_gpu_rows :
             chars_gl_skin_mode == SKIN_GPU ? 192 : 3);
}

/* The vertex shader's skinning, on the CPU: part p's vertices (pos 3, normal 3, uv 2, then
   register0, weight0, register1, weight1) through the two palette entries' columns (cols[r + j]
   is column j of the bone's matrix), written as finished vertices with register 0, weight 1 (the
   shader then multiplies by the identity table) into the part's stream buffer. 0: not done (the
   caller draws with the shader's table). */
/* ---- the CPU skinning's sums, spread over the other cores -------------------------------- */

/* vertices v0..v1 of a part: through the two palette entries' columns, into out (12 floats a
   vertex: position, normal, uv, then register 0 / weight 1) */
static void skin_range(const uint8_t *verts, const float (*cols)[4], int rows, float *outv,
                       uint32_t v0, uint32_t v1)
{
    for (uint32_t v = v0; v < v1; v++) {
        float in[12];
        memcpy(in, verts + (size_t)v * 48, 48);
        int r0 = (int)(in[8] + 0.5f), r1 = (int)(in[10] + 0.5f);
        if (r0 < 0 || r0 + 2 >= rows) r0 = 0;
        if (r1 < 0 || r1 + 2 >= rows) r1 = 0;
        const float w0 = in[9], w1 = in[11];
        float *out = outv + (size_t)v * 12;
        for (int j = 0; j < 3; j++) {
            const float *a = cols[r0 + j], *b = cols[r1 + j];
            float q0 = in[0] * a[0] + in[1] * a[1] + in[2] * a[2] + a[3];
            float q1 = in[0] * b[0] + in[1] * b[1] + in[2] * b[2] + b[3];
            float m0 = in[3] * a[0] + in[4] * a[1] + in[5] * a[2];
            float m1 = in[3] * b[0] + in[4] * b[1] + in[5] * b[2];
            out[j] = q0 * w0 + q1 * w1;
            out[3 + j] = m0 * w0 + m1 * w1;
        }
        out[6] = in[6]; out[7] = in[7];
        out[8] = 0.0f; out[9] = 1.0f; out[10] = 0.0f; out[11] = 0.0f;
    }
}

int chars_gl_skin_workers;   /* helper threads running (0: the main thread alone) */

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>

#define SKIN_WORKERS_MAX 3
typedef struct {
    SceUID thread, go, done;
    const uint8_t *verts;
    const float (*cols)[4];
    int rows;
    float *out;
    uint32_t v0, v1;
} SkinWorker;
static SkinWorker skin_w[SKIN_WORKERS_MAX];

static int skin_worker_main(SceSize args, void *argp)
{
    SkinWorker *w = *(SkinWorker **)argp;
    (void)args;
    for (;;) {
        sceKernelWaitSema(w->go, 1, NULL);
        skin_range(w->verts, w->cols, w->rows, w->out, w->v0, w->v1);
        sceKernelSignalSema(w->done, 1);
    }
    return 0;
}

/* one helper on each of the user cores 1 and 2, and on core 3 when the system lets an
   application use it (a plugin); a core that refuses the thread is left out */
static void skin_workers_start(void)
{
    static int tried;
    if (tried) return;
    tried = 1;
    static const int mask[SKIN_WORKERS_MAX] = { 0x20000 /* core 1 */, 0x40000 /* core 2 */, 0x80000 /* core 3 */ };
    for (int k = 0; k < SKIN_WORKERS_MAX; k++) {
        SkinWorker *w = &skin_w[chars_gl_skin_workers];
        char name[24];
        snprintf(name, sizeof name, "lotr_skin%d", k);
        w->go = sceKernelCreateSema(name, 0, 0, 1, NULL);
        w->done = sceKernelCreateSema(name, 0, 0, 1, NULL);
        w->thread = w->go >= 0 && w->done >= 0 ? sceKernelCreateThread(name, skin_worker_main, 0x10000100, 0x4000, 0, mask[k], NULL) : -1;
        SkinWorker *arg = w;
        if (w->thread >= 0 && sceKernelStartThread(w->thread, sizeof arg, &arg) >= 0) {
            chars_gl_skin_workers++;
            plat_log(PLAT_LOG_INFO, "characters: a skinning helper on core %d", k + 1);
        } else {
            plat_log(PLAT_LOG_INFO, "characters: no skinning helper on core %d (0x%x)", k + 1, (unsigned)w->thread);
            if (w->thread >= 0) sceKernelDeleteThread(w->thread);
            if (w->go >= 0) sceKernelDeleteSema(w->go);
            if (w->done >= 0) sceKernelDeleteSema(w->done);
        }
    }
}
#endif

/* a part's vertices: in equal slices over the helpers and the main thread (small parts on the
   main thread alone) */
static void skin_parallel(const uint8_t *verts, const float (*cols)[4], int rows, float *out, uint32_t nv)
{
#ifdef __vita__
    skin_workers_start();
    int n = chars_gl_skin_workers;
    if (n > 0 && nv >= 256) {
        uint32_t slice = nv / (uint32_t)(n + 1);
        for (int k = 0; k < n; k++) {
            SkinWorker *w = &skin_w[k];
            w->verts = verts; w->cols = cols; w->rows = rows; w->out = out;
            w->v0 = slice * (uint32_t)k; w->v1 = slice * (uint32_t)(k + 1);
            sceKernelSignalSema(w->go, 1);
        }
        skin_range(verts, cols, rows, out, slice * (uint32_t)n, nv);
        for (int k = 0; k < n; k++) sceKernelWaitSema(skin_w[k].done, 1, NULL);
        return;
    }
#endif
    skin_range(verts, cols, rows, out, 0, nv);
}

static int skin_part_cpu(CharGL *g, int p, const float (*cols)[4], int rows, int upload)
{
    const XbModelPart *P = &g->model->part[p];
    if (!P->vertices || P->nv == 0) return 0;
    if (g->cpu_cap < (int)P->nv) {
        float *nb = (float *)realloc(g->cpu_verts, (size_t)P->nv * 12 * sizeof(float));
        if (!nb) return 0;
        g->cpu_verts = nb;
        g->cpu_cap = (int)P->nv;
    }
    if (upload && !g->svbo[p]) glGenBuffers(1, &g->svbo[p]);
    if (upload && !g->svbo[p]) return 0;
    skin_parallel(P->vertices, cols, rows, g->cpu_verts, P->nv);
    if (upload) {   /* a new buffer store every frame (vitaGL keeps the old one until the GPU is done with it) */
        glBindBuffer(GL_ARRAY_BUFFER, g->svbo[p]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)P->nv * 48, g->cpu_verts, GL_STREAM_DRAW);
    }
    return 1;
}

void char_gl_draw(CharGL *g, const XbAnim *a, float tick, const float vp[16], const float model[16])
{
    uint64_t t0 = plat_ticks_us();
    if (g->set) xbanim_skin(g->set, a, tick, g->skin);
    chars_gl_pose_us += plat_ticks_us() - t0;
    draw_posed(g, vp, (const float (*)[16])model, 1);
}

void char_gl_draw_blend(CharGL *g, const XbAnim *a, float tick, const XbAnim *b, float tick_b, float w,
                        const float vp[16], const float model[16])
{
    uint64_t t0 = plat_ticks_us();
    if (g->set) xbanim_skin_blend(g->set, a, tick, b, tick_b, w, g->skin);
    chars_gl_pose_us += plat_ticks_us() - t0;
    draw_posed(g, vp, (const float (*)[16])model, 1);
}

void char_gl_draw_many(CharGL *g, const XbAnim *a, float tick, const XbAnim *b, float tick_b, float w,
                       const float vp[16], const float (*models)[16], int n)
{
    if (n <= 0) return;
    uint64_t t0 = plat_ticks_us();
    if (g->set) {
        if (b) xbanim_skin_blend(g->set, a, tick, b, tick_b, w, g->skin);
        else xbanim_skin(g->set, a, tick, g->skin);
    }
    chars_gl_pose_us += plat_ticks_us() - t0;
    draw_posed(g, vp, models, n);
}

void char_gl_draw_skin(CharGL *g, const float (*skin)[16], const float vp[16], const float (*models)[16], int n)
{
    float (*own)[16] = g->skin;
    g->skin = (float (*)[16])skin;
    draw_posed(g, vp, models, n);
    g->skin = own;
}

/* what changes from one copy of a posed character to the next: its matrices and its two nearest
   point lights (0x2D840): direction = light - character position, normalised; colour = the
   light's x (1 - distance^2 / range^2), 0 beyond the range (the character's tint does not apply
   to them) */
/* a direction of the world in the character's own space, where the shaders' normals are (the Xbox's bones turn them into the
   world; the light stays where it is when he turns round) */
static void turn_uniform(int at, const float model[16], float x, float y, float z)
{
    float o[3];
    for (int k = 0; k < 3; k++) {
        const float *c = model + 4 * k;
        float n = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        o[k] = (x * c[0] + y * c[1] + z * c[2]) * (n > 0 ? 1.0f / sqrtf(n) : 0.0f);
    }
    glUniform3f(at, o[0], o[1], o[2]);
}

static void instance_uniforms(CharGL *g, const float vp[16], const float model[16])
{
    turn_uniform(g->u_sun_dir, model, g->sun_dir[0], g->sun_dir[1], g->sun_dir[2]);
    turn_uniform(g->u_fill_dir, model, g->fill_dir[0], g->fill_dir[1], g->fill_dir[2]);
    turn_uniform(g->u_spec_dir, model, g->spec_dir[0], g->spec_dir[1], g->spec_dir[2]);
    /* the shine: the game turns the viewing direction into the character's space (0x2d840, c19) though the normals it meets are the
       world's, so here it is turned twice */
    float v[3];
    for (int k = 0; k < 3; k++) {
        const float *c = model + 4 * k;
        float n = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        v[k] = (g->view_dir[0] * c[0] + g->view_dir[1] * c[1] + g->view_dir[2] * c[2]) * (n > 0 ? 1.0f / sqrtf(n) : 0.0f);
    }
    turn_uniform(g->u_view_dir, model, v[0], v[1], v[2]);
    float mvp[16];
    mul(mvp, vp, model);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, mvp);
    glUniformMatrix4fv(g->u_model, 1, GL_FALSE, model);
    float at[3] = { model[12], model[13], model[14] }, pr[2][4], pc[2][3];
    light_gl_pick(at, pr, pc);
    for (int i = 0; i < 2; i++) {
        float d[3] = { pr[i][0] - at[0], pr[i][1] - at[1], pr[i][2] - at[2] };
        float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], r2 = pr[i][3];
        float k = r2 > 0 && d2 <= r2 ? 1.0f - d2 / r2 : 0.0f;
        float l = d2 > 0 ? 1.0f / sqrtf(d2) : 0.0f;
        turn_uniform(g->u_pl_dir[i], model, d[0] * l, d[1] * l, d[2] * l);
        glUniform3f(g->u_pl_col[i], pc[i][0] * k, pc[i][1] * k, pc[i][2] * k);
    }
}

/* the posed character (g->skin) drawn n times, at each model matrix: every part's bone table is
   set (or skinned on the CPU) once, then drawn once per copy */
float char_gl_alpha = 1.0f, char_gl_tint[3] = { 1, 1, 1 };
static int posed_add;       /* added to the picture (char_gl_draw_shimmer) */
static void draw_posed(CharGL *g, const float vp[16], const float (*models)[16], int n)
{
    static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    if (posed_add) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); }
    else if (char_gl_alpha < 1.0f) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
    else glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(g->program);
    /* fog as the level's (vertex shaders 13 / 14 are 12 with linear / exponential fog, the same
       choice as the props' 30 / 31 / 32); off when char_gl_fog is 0 (viewers without a level) */
    fog_gl_uniforms(g->u_fog, g->u_fogcol, g->u_eye, char_gl_fog);
    if (g->u_clipz >= 0) glUniform1f(g->u_clipz, char_gl_clip_z);
    glUniform1i(g->u_tex, 0);
    const float *ti = char_gl_tint;
    glUniform3f(g->u_sun_col, g->sun_col[0] * ti[0], g->sun_col[1] * ti[1], g->sun_col[2] * ti[2]);
    glUniform3f(g->u_ambient, g->ambient[0] * ti[0], g->ambient[1] * ti[1], g->ambient[2] * ti[2]);
    if (n == 1) instance_uniforms(g, vp, models[0]);
    glUniform4f(g->u_spec_col, g->spec_col[0] * ti[0], g->spec_col[1] * ti[1], g->spec_col[2] * ti[2], g->spec_bright);
    glUniform1f(g->u_spec_pow, g->spec_power);
    if (g->u_fade >= 0) glUniform1f(g->u_fade, char_gl_alpha);
    /* the gloss mask on unit 1; without one, no shine (the game draws those characters in its
       no-gloss list with vertex shader 12 / pixel shader 18) */
    glUniform1i(g->u_gloss, 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g->tex[1] ? g->tex[1] : g->black);
    glActiveTexture(GL_TEXTURE0);
    chars_gl_skin_decide();
    const int mode = chars_gl_skin_mode;
    static const float id_cols[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    for (int k = 0; k < 4; k++) glEnableVertexAttribArray((GLuint)k);
    static float cols[192][4];
    for (int p = 0; p < g->model->parts; p++) {
        const XbModelPart *P = &g->model->part[p];
        uint64_t t0 = plat_ticks_us();
        if (g->npiece[p] > 0) {   /* SKIN_SPLIT: the pieces, each with its own palette */
            unsigned tx = g->tex[0] ? g->tex[0] : g->grey;
            glBindTexture(GL_TEXTURE_2D, tx);
            for (int k = 0; k < g->npiece[p]; k++) {
                const struct CharPiece *K = &g->piece[p][k];
                for (int s = 0; s < K->slots; s++) {
                    int b = K->slot_bone[s];
                    const float *M = g->set && b != 0xff && b < g->set->bones ? g->skin[b] : ident;
                    for (int j = 0; j < 3; j++)
                        for (int i = 0; i < 4; i++) cols[3 * s + j][i] = M[i * 4 + j];
                }
                glUniform4fv(g->u_bones, 3 * (K->slots ? K->slots : 1), &cols[0][0]);
                glBindBuffer(GL_ARRAY_BUFFER, K->vbo);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, K->ibo);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 48, (const void *)0);
                glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 48, (const void *)12);
                glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 48, (const void *)24);
                glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, 48, (const void *)32);
                for (int c = 0; c < n; c++) {
                    if (n > 1) instance_uniforms(g, vp, models[c]);
                    glDrawElements(GL_TRIANGLES, (GLsizei)K->ni, GL_UNSIGNED_SHORT, (const void *)0);
                }
            }
            chars_gl_skin_us += plat_ticks_us() - t0;
            continue;
        }
        int slots = P->slots < 64 ? P->slots : 64;
        for (int s = 0; s < slots; s++) {
            int b = P->slot_bone[s];
            const float *M = g->set && b != 0xff && b < g->set->bones ? g->skin[b] : ident;
            for (int j = 0; j < 3; j++)
                for (int i = 0; i < 4; i++) cols[3 * s + j][i] = M[i * 4 + j];   /* column j of M */
        }
        int rows = 3 * (slots ? slots : 1);
        /* on the CPU: always in the CPU modes; in gpu96 for a part whose palette does not fit */
        int cpu = mode == SKIN_CPU || mode == SKIN_CLIENT || (mode == SKIN_GPU96 && rows > chars_gl_gpu_rows);
        const char *client = NULL;
        const int from_memory = mode == SKIN_CLIENT || mode == SKIN_GPU96;   /* (cheaper than a buffer a frame) */
        if (cpu && skin_part_cpu(g, p, (const float (*)[4])cols, rows, !from_memory)) {
            glUniform4fv(g->u_bones, 3, &id_cols[0][0]);   /* register 0, weight 1: the identity */
            if (from_memory) {   /* the vertices straight from memory (vitaGL copies them) */
                glBindBuffer(GL_ARRAY_BUFFER, 0);
                client = (const char *)g->cpu_verts;
            } else {
                glBindBuffer(GL_ARRAY_BUFFER, g->svbo[p]);
            }
        } else {
            glUniform4fv(g->u_bones, rows, &cols[0][0]);
            glBindBuffer(GL_ARRAY_BUFFER, g->vbo[p]);
        }
        chars_gl_skin_us += plat_ticks_us() - t0;
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[p]);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 48, client ? (const void *)(client + 0) : (const void *)0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 48, client ? (const void *)(client + 12) : (const void *)12);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 48, client ? (const void *)(client + 24) : (const void *)24);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, 48, client ? (const void *)(client + 32) : (const void *)32);
        unsigned t = g->tex[0] ? g->tex[0] : g->grey;   /* every part: the colour texture */
        glBindTexture(GL_TEXTURE_2D, t);
        for (int c = 0; c < n; c++) {
            if (n > 1) instance_uniforms(g, vp, models[c]);
            glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)P->ni, GL_UNSIGNED_SHORT, (const void *)0);
        }
    }
    for (int k = 0; k < 4; k++) glDisableVertexAttribArray((GLuint)k);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    if (!posed_add) glDisable(GL_BLEND);
    glUseProgram(0);
}

int char_gl_shimmer(CharGL *g, const uint8_t *bundle, size_t size, uint32_t hash)
{
    static const char *const attribs[] = { "a_pos", "a_nrm", "a_uv", "a_bw", NULL };
    if (g->shimmer_tex) return 0;
    g->shimmer_tex = bundle_texture(bundle, size, hash);
    if (g->shimmer_tex) g->shimmer_program = gl_api_program_shared(VS, SHIMMER_FS, attribs, "characters_shimmer");
    return g->shimmer_tex && g->shimmer_program ? 0 : -1;
}

void char_gl_draw_shimmer(CharGL *g, const float (*skin)[16], const float vp[16], const float model[16])
{
    if (!g->shimmer_tex || !g->shimmer_program) return;
    CharGL s = *g;                          /* the same buffers with the other shader and picture */
    s.program = g->shimmer_program;
    s.tex[1] = g->shimmer_tex;
    s.skin = (float (*)[16])skin;
    find_uniforms(&s);
    float fog[3];
    for (int k = 0; k < 3; k++) { fog[k] = fog_gl.col[k]; fog_gl.col[k] = 0.0f; }
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);    /* its depth, then its nearest shine (0x2eff0) */
    draw_posed(&s, vp, (const float (*)[16])model, 1);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    posed_add = 1;
    draw_posed(&s, vp, (const float (*)[16])model, 1);
    posed_add = 0;
    glDisable(GL_BLEND);
    for (int k = 0; k < 3; k++) fog_gl.col[k] = fog[k];
    g->cpu_verts = s.cpu_verts;             /* (what the skinning on the CPU may have made) */
    g->cpu_cap = s.cpu_cap;
    memcpy(g->svbo, s.svbo, sizeof g->svbo);
}

void char_gl_free(CharGL *g)
{
    if (g->shimmer_tex) gfx_gl_texture_free(g->shimmer_tex);
    for (int p = 0; p < 16; p++) {
        if (g->vbo[p]) glDeleteBuffers(1, &g->vbo[p]);
        if (g->ibo[p]) glDeleteBuffers(1, &g->ibo[p]);
        if (g->svbo[p]) glDeleteBuffers(1, &g->svbo[p]);
        for (int k = 0; k < g->npiece[p]; k++) {
            glDeleteBuffers(1, &g->piece[p][k].vbo);
            glDeleteBuffers(1, &g->piece[p][k].ibo);
        }
        free(g->piece[p]);
    }
    free(g->cpu_verts);
    for (int k = 0; k < 2; k++) if (g->tex[k]) gfx_gl_texture_free(g->tex[k]);
    if (g->grey) gfx_gl_texture_free(g->grey);
    if (g->black) gfx_gl_texture_free(g->black);
    /* (the program is shared for the run: gl_api_free_shared) */
    free(g->skin);
    memset(g, 0, sizeof *g);
}
