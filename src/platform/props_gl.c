/* Placed scenery on the GPU: see props_gl.h. */
#include "props_gl.h"
#include "fog_gl.h"
#include "light_gl.h"

#include <math.h>
#include "gfx_gl.h"
#include "gl_api.h"

#include <stdlib.h>
#include <string.h>

static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec3 a_nrm;\n"
    "attribute vec2 a_uv;\n"
    "uniform mat4 u_mvp;\n"
    "uniform mat4 u_model;\n"
    "uniform vec3 u_sun_dir;\n"
    "uniform vec3 u_sun_col;\n"
    "uniform vec3 u_ambient;\n"
    "uniform vec4 u_pl[2];\n"
    "uniform vec3 u_plc[2];\n"
    FOG_VS_DECL
    "varying vec3 v_light;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "  vec3 wp = (u_model * vec4(a_pos, 1.0)).xyz;\n"
    FOG_VS_CALC("wp")
    "  vec3 n = normalize((u_model * vec4(a_nrm, 0.0)).xyz);\n"
    "  vec3 lt = u_ambient + u_sun_col * max(dot(n, u_sun_dir), 0.0);\n"
    "  vec3 l0 = u_pl[0].xyz - wp;\n"
    "  float d0 = dot(l0, l0);\n"
    "  lt = lt + u_plc[0] * max(dot(n, l0 * inversesqrt(max(d0, 0.000001))), 0.0) * max(u_pl[0].w - d0, 0.0);\n"
    "  vec3 l1 = u_pl[1].xyz - wp;\n"
    "  float d1 = dot(l1, l1);\n"
    "  lt = lt + u_plc[1] * max(dot(n, l1 * inversesqrt(max(d1, 0.000001))), 0.0) * max(u_pl[1].w - d1, 0.0);\n"
    "  v_light = min(lt, vec3(1.0));\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"            /* 1 = alpha test */
    "uniform vec4 u_tint;\n"
    FOG_FS_DECL
    "varying vec3 v_light;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  if (u_alpha > 0.5 && c.a < 0.01)\n"
    "    discard;\n"
    "  vec4 o = vec4(c.rgb * v_light, c.a) * u_tint;\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = vec4(o.rgb, u_tint.a < 0.999 ? o.a : fv);\n"
    "}\n";

/* with a shine (vertex shaders 58-60, pixel shaders 7-9; the heroes' weapons): + half the light x max(N . H, 0)^32 x the second
   picture's alpha, H half way between the sun and the eye, one for the whole prop (0x3E410) */
static const char *VS_GLOSS =
    "attribute vec3 a_pos;\n"
    "attribute vec3 a_nrm;\n"
    "attribute vec2 a_uv;\n"
    "uniform mat4 u_mvp;\n"
    "uniform mat4 u_model;\n"
    "uniform vec3 u_sun_dir;\n"
    "uniform vec3 u_sun_col;\n"
    "uniform vec3 u_ambient;\n"
    "uniform vec3 u_half;\n"
    "uniform vec4 u_pl[2];\n"
    "uniform vec3 u_plc[2];\n"
    FOG_VS_DECL
    "varying vec4 v_light;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "  vec3 wp = (u_model * vec4(a_pos, 1.0)).xyz;\n"
    FOG_VS_CALC("wp")
    "  vec3 n = normalize((u_model * vec4(a_nrm, 0.0)).xyz);\n"
    "  vec3 lt = u_ambient + u_sun_col * max(dot(n, u_sun_dir), 0.0);\n"
    "  vec3 l0 = u_pl[0].xyz - wp;\n"
    "  float d0 = dot(l0, l0);\n"
    "  lt = lt + u_plc[0] * max(dot(n, l0 * inversesqrt(max(d0, 0.000001))), 0.0) * max(u_pl[0].w - d0, 0.0);\n"
    "  vec3 l1 = u_pl[1].xyz - wp;\n"
    "  float d1 = dot(l1, l1);\n"
    "  lt = lt + u_plc[1] * max(dot(n, l1 * inversesqrt(max(d1, 0.000001))), 0.0) * max(u_pl[1].w - d1, 0.0);\n"
    "  float s = max(dot(n, u_half), 0.0);\n"
    "  s = s * s;\n"
    "  s = s * s;\n"
    "  s = s * s;\n"
    "  s = s * s;\n"
    "  v_light = vec4(min(lt, vec3(1.0)), min(s * s, 1.0));\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char *FS_GLOSS =
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_gloss;\n"
    "uniform float u_alpha;\n"
    "uniform vec4 u_tint;\n"
    FOG_FS_DECL
    "varying vec4 v_light;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  if (u_alpha > 0.5 && c.a < 0.01)\n"
    "    discard;\n"
    "  vec4 o = vec4(v_light.rgb * (c.rgb * u_tint.rgb + vec3(0.5 * v_light.a * texture2D(u_gloss, v_uv).a)), c.a * u_tint.a);\n"
    FOG_FS_APPLY("o")
    "  gl_FragColor = vec4(o.rgb, u_tint.a < 0.999 ? o.a : fv);\n"
    "}\n";

float props_gl_ground[3] = { 1, 1, 1 };
int props_gl_gloss = -1;

static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

void props_gl_add_texture(PropsGL *g, int t)
{
    const XbProps *p = g->props;
    if (!p || !g->tex || t < 0 || t >= p->texture_count || g->tex[t]) return;
    const XbTexture *x = &p->textures[t];
    g->tex[t] = gfx_gl_texture_xbox(x, NULL);
    g->cutout[t] = (unsigned char)xbtex_has_holes(x);
}

static void places(struct PropsGLPlaces *u, unsigned program)
{
    u->mvp = glGetUniformLocation(program, "u_mvp");
    u->model = glGetUniformLocation(program, "u_model");
    u->tex = glGetUniformLocation(program, "u_tex");
    u->sun_dir = glGetUniformLocation(program, "u_sun_dir");
    u->sun_col = glGetUniformLocation(program, "u_sun_col");
    u->ambient = glGetUniformLocation(program, "u_ambient");
    u->alpha = glGetUniformLocation(program, "u_alpha");
    u->fog = glGetUniformLocation(program, "u_fog");
    u->fogcol = glGetUniformLocation(program, "u_fogcol");
    u->eye = glGetUniformLocation(program, "u_eye");
    u->pl = glGetUniformLocation(program, "u_pl");
    u->plc = glGetUniformLocation(program, "u_plc");
    u->tint = glGetUniformLocation(program, "u_tint");
}

void props_gl_gloss_ready(PropsGL *g)
{
    static const char *const attribs[] = { "a_pos", "a_nrm", "a_uv", NULL };
    if (g->gloss_program) return;
    g->gloss_program = gl_api_program_shared(VS_GLOSS, FS_GLOSS, attribs, "props with a shine");
    if (!g->gloss_program) return;
    places(&g->gu, g->gloss_program);
    g->gu_gloss = glGetUniformLocation(g->gloss_program, "u_gloss");
    g->gu_half = glGetUniformLocation(g->gloss_program, "u_half");
}

/* the sun and the ambient light x the ground's colour under the prop (0x3DA80; the point lights are not) */
static void ground(const PropsGL *g, const struct PropsGLPlaces *u)
{
    const float *c = props_gl_ground;
    glUniform3f(u->sun_col, g->sun_col[0] * c[0], g->sun_col[1] * c[1], g->sun_col[2] * c[2]);
    glUniform3f(u->ambient, g->ambient[0] * c[0], g->ambient[1] * c[1], g->ambient[2] * c[2]);
}

int props_gl_init(PropsGL *g, const XbProps *p, const XbWorld *w)
{
    static const char *const attribs[] = { "a_pos", "a_nrm", "a_uv", NULL };
    memset(g, 0, sizeof *g);
    g->props = p;
    g->program = gl_api_program_shared(VS, FS, attribs, "props");
    if (!g->program) return -1;
    places(&g->u, g->program);
    g->gloss_program = 0;                   /* (made when first asked for: props_gl_gloss_ready) */
    /* the light: world header +0xd0 sun colour, +0xe0 sun direction, +0xf0 ambient */
    float def_dir[3] = { 0, 0, 1 }, def_col[3] = { 0.8f, 0.8f, 0.8f }, def_amb[3] = { 0.4f, 0.4f, 0.4f };
    for (int k = 0; k < 3; k++) {
        g->sun_col[k] = w ? rdf(w->data + 0xd0 + 4 * k) : def_col[k];
        g->sun_dir[k] = w ? rdf(w->data + 0xe0 + 4 * k) : def_dir[k];
        g->ambient[k] = w ? rdf(w->data + 0xf0 + 4 * k) : def_amb[k];
    }
    /* the game normalises the sun direction when it sets the light (0x23220) */
    float sl = sqrtf(g->sun_dir[0] * g->sun_dir[0] + g->sun_dir[1] * g->sun_dir[1] + g->sun_dir[2] * g->sun_dir[2]);
    if (sl > 0) for (int k = 0; k < 3; k++) g->sun_dir[k] /= sl;
    g->vbo = calloc((size_t)p->prop_count + 1, sizeof *g->vbo);
    g->ibo = calloc((size_t)p->prop_count + 1, sizeof *g->ibo);
    g->part_first = calloc((size_t)p->part_count + 1, sizeof *g->part_first);
    g->radius = calloc((size_t)p->prop_count + 1, sizeof *g->radius);
    for (int i = 0; i < p->prop_count; i++) {
        const XbProp *pr = &p->props[i];
        if (!pr->vertices || pr->vertices > 65535) continue;
        uint8_t *v = malloc((size_t)pr->vertices * 32);
        uint16_t *ix = malloc((size_t)pr->indices * 2 + 2);
        uint32_t vb = 0, ib = 0;
        for (int k = pr->first_part; k < pr->first_part + pr->part_count; k++) {
            const XbPropPart *pt = &p->parts[k];
            memcpy(v + 32u * vb, pt->vertices, 32u * pt->nv);
            g->part_first[k] = ib;
            for (uint32_t j = 0; j < pt->ni; j++)          /* strips are relative to the part */
                ix[ib++] = (uint16_t)(vb + (pt->indices[2 * j] | pt->indices[2 * j + 1] << 8));
            vb += pt->nv;
        }
        float r2 = 0;
        for (uint32_t k = 0; k < vb; k++) {
            float x = rdf(v + 32u * k), y = rdf(v + 32u * k + 4), z = rdf(v + 32u * k + 8), d = x * x + y * y + z * z;
            if (d > r2) r2 = d;
        }
        g->radius[i] = sqrtf(r2);
        if (g->radius[i] > g->max_radius) g->max_radius = g->radius[i];
        glGenBuffers(1, &g->vbo[i]);
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo[i]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)vb * 32, v, GL_STATIC_DRAW);
        glGenBuffers(1, &g->ibo[i]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[i]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)ib * 2, ix, GL_STATIC_DRAW);
        free(v);
        free(ix);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    /* only the textures the placed props use (others: props_gl_add_texture) */
    g->tex = calloc((size_t)p->texture_count + 1, sizeof *g->tex);
    g->cutout = calloc((size_t)p->texture_count + 1, 1);
    for (int k = 0; k < p->placed_count; k++) props_gl_add_texture(g, p->placed[k].texture);
    static const uint8_t white[4] = { 200, 200, 200, 255 };
    g->white = gfx_gl_texture_rgba(1, 1, white);
    return 0;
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

PointLightGL light_gl_list[LIGHT_GL_MAX];
int light_gl_count;
int props_gl_attached;

void light_gl_pick(const float p[3], float pos_r2[2][4], float col[2][3])
{
    float best[2] = { 0, 0 };
    int idx[2] = { -1, -1 };
    for (int i = 0; i < light_gl_count && i < LIGHT_GL_MAX; i++) {
        const PointLightGL *L = &light_gl_list[i];
        float dx = L->pos[0] - p[0], dy = L->pos[1] - p[1], dz = L->pos[2] - p[2];
        float reach = L->range * L->range - (dx * dx + dy * dy + dz * dz);
        if (reach <= 0) continue;
        if (reach > best[0]) { best[1] = best[0]; idx[1] = idx[0]; best[0] = reach; idx[0] = i; }
        else if (reach > best[1]) { best[1] = reach; idx[1] = i; }
    }
    for (int k = 0; k < 2; k++) {
        const PointLightGL *L = idx[k] >= 0 ? &light_gl_list[idx[k]] : NULL;
        for (int c = 0; c < 3; c++) { pos_r2[k][c] = L ? L->pos[c] : 0.0f; col[k][c] = L ? L->col[c] : 0.0f; }
        pos_r2[k][3] = L ? L->range * L->range : 0.0f;
    }
}

/* is the prop (its sphere) outside one of the view's planes? The matrix may stretch it. */
static int out_of_view(const float vp[16], const float m[16], float radius)
{
    float s2 = 0;
    for (int c = 0; c < 3; c++) {
        float l = m[4 * c] * m[4 * c] + m[4 * c + 1] * m[4 * c + 1] + m[4 * c + 2] * m[4 * c + 2];
        if (l > s2) s2 = l;
    }
    float r = radius * sqrtf(s2) * 1.01f + 0.1f;
    for (int i = 0; i < 6; i++) {
        float p[4], s = (i & 1) ? -1.0f : 1.0f;
        for (int k = 0; k < 4; k++) p[k] = vp[k * 4 + 3] + s * vp[k * 4 + i / 2];
        float d = p[0] * m[12] + p[1] * m[13] + p[2] * m[14] + p[3];
        if (d < 0 && d * d > r * r * (p[0] * p[0] + p[1] * p[1] + p[2] * p[2])) return 1;
    }
    return 0;
}

void props_gl_draw(PropsGL *g, const float vp[16])
{
    const XbProps *p = g->props;
    g->draws = 0;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(g->program);
    fog_gl_uniforms(g->u.fog, g->u.fogcol, g->u.eye, 1);
    glUniform1i(g->u.tex, 0);
    glUniform3f(g->u.sun_dir, g->sun_dir[0], g->sun_dir[1], g->sun_dir[2]);
    glActiveTexture(GL_TEXTURE0);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    for (int k = 0; k < p->placed_count; k++) {
        const XbPlaced *pl = &p->placed[k];
        const XbProp *pr = &p->props[pl->prop];
        if (!g->vbo[pl->prop]) continue;
        float model[16], mvp[16];
        xbprops_model_matrix(pl, model);
        float whole[3] = { 1, 1, 1 };
        if (g->placed_hook && !g->placed_hook(g->hook_ctx, k, model, whole)) continue;
        if (out_of_view(vp, model, g->radius[pl->prop])) continue;
        mul(mvp, vp, model);
        glUniformMatrix4fv(g->u.mvp, 1, GL_FALSE, mvp);
        ground(g, &g->u);
        glUniform4f(g->u.tint, whole[0], whole[1], whole[2], 1);
        glUniformMatrix4fv(g->u.model, 1, GL_FALSE, model);
        float plp[2][4], plc[2][3];
        light_gl_pick(pl->pos, plp, plc);
        glUniform4fv(g->u.pl, 2, plp[0]);
        glUniform3fv(g->u.plc, 2, plc[0]);
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo[pl->prop]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[pl->prop]);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 32, (const void *)12);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
        unsigned t = pl->texture >= 0 && g->tex[pl->texture] ? g->tex[pl->texture] : g->white;
        glBindTexture(GL_TEXTURE_2D, t);
        int holes = pl->texture >= 0 && g->cutout[pl->texture];
        glUniform1f(g->u.alpha, holes ? 1.0f : 0.0f);
        for (int q = pr->first_part; q < pr->first_part + pr->part_count; q++) {
            if (p->parts[q].ni < 3) continue;
            glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)p->parts[q].ni, GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)(2u * g->part_first[q]));
            g->draws++;
        }
    }
    props_gl_ground[0] = props_gl_ground[1] = props_gl_ground[2] = 1.0f;
    glDisable(GL_BLEND);
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

static int only_part = -1; /* props_gl_draw_part: the part (-1 all) */
static unsigned own_tex;   /* props_gl_draw_tex: the caller's texture for this draw (0 = none) */

void props_gl_draw_tex(PropsGL *g, int prop, unsigned tex, const float model[16], const float rgba[4],
                       const float vp[16])
{
    own_tex = tex ? tex : g->white;
    props_gl_draw_one(g, prop, -1, model, rgba, vp);
    own_tex = 0;
}

void props_gl_draw_one(PropsGL *g, int prop, int texture, const float model[16], const float rgba[4],
                       const float vp[16])
{
    const XbProps *p = g->props;
    if (!p || prop < 0 || prop >= p->prop_count || !g->vbo[prop]) return;
    const XbProp *pr = &p->props[prop];
    int blend = rgba[3] < 0.999f;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(blend ? GL_FALSE : GL_TRUE);
    int holes = own_tex || (texture >= 0 && texture < p->texture_count && g->cutout[texture]);
    if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    const int shine = props_gl_gloss >= 0 && props_gl_gloss < p->texture_count && g->tex[props_gl_gloss] && g->gloss_program;
    const struct PropsGLPlaces *u = shine ? &g->gu : &g->u;
    glUseProgram(shine ? g->gloss_program : g->program);
    if (shine) {
        float e[3], l = 0;
        for (int k = 0; k < 3; k++) { e[k] = fog_gl.eye[k] - model[12 + k]; l += e[k] * e[k]; }
        l = l > 0 ? 1.0f / sqrtf(l) : 0;
        for (int k = 0; k < 3; k++) e[k] = e[k] * l + g->sun_dir[k];
        l = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
        l = l > 0 ? 1.0f / l : 0;
        glUniform3f(g->gu_half, e[0] * l, e[1] * l, e[2] * l);
        glUniform1i(g->gu_gloss, 1);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g->tex[props_gl_gloss]);
    }
    fog_gl_uniforms(u->fog, u->fogcol, u->eye, 1);
    glUniform1i(u->tex, 0);
    glUniform3f(u->sun_dir, g->sun_dir[0], g->sun_dir[1], g->sun_dir[2]);
    ground(g, u);
    glUniform4f(u->tint, rgba[0], rgba[1], rgba[2], rgba[3]);
    float mvp[16];
    mul(mvp, vp, model);
    glUniformMatrix4fv(u->mvp, 1, GL_FALSE, mvp);
    glUniformMatrix4fv(u->model, 1, GL_FALSE, model);
    float at[3] = { model[12], model[13], model[14] }, plp[2][4], plc[2][3];
    light_gl_pick(at, plp, plc);
    if (props_gl_attached) plp[0][3] = plp[1][3] = 0.0f;
    glUniform4fv(u->pl, 2, plp[0]);
    glUniform3fv(u->plc, 2, plc[0]);
    glActiveTexture(GL_TEXTURE0);
    unsigned t = own_tex ? own_tex : texture >= 0 && texture < p->texture_count && g->tex[texture] ? g->tex[texture] : g->white;
    glBindTexture(GL_TEXTURE_2D, t);
    glUniform1f(u->alpha, holes ? 1.0f : 0.0f);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo[prop]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo[prop]);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 32, (const void *)12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
    for (int q = pr->first_part; q < pr->first_part + pr->part_count; q++) {
        if (p->parts[q].ni < 3 || (only_part >= 0 && q - pr->first_part != only_part)) continue;
        glDrawElements(GL_TRIANGLE_STRIP, (GLsizei)p->parts[q].ni, GL_UNSIGNED_SHORT,
                       (const void *)(uintptr_t)(2u * g->part_first[q]));
        g->draws++;
    }
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

void props_gl_draw_part(PropsGL *g, int prop, int part, int texture, const float model[16], const float rgba[4],
                        const float vp[16])
{
    only_part = part;
    props_gl_draw_one(g, prop, texture, model, rgba, vp);
    only_part = -1;
}

void props_gl_free(PropsGL *g)
{
    const XbProps *p = g->props;
    if (p) {
        for (int i = 0; i < p->prop_count; i++) {
            if (g->vbo[i]) glDeleteBuffers(1, &g->vbo[i]);
            if (g->ibo[i]) glDeleteBuffers(1, &g->ibo[i]);
        }
        for (int i = 0; i < p->texture_count; i++) if (g->tex[i]) gfx_gl_texture_free(g->tex[i]);
    }
    if (g->white) gfx_gl_texture_free(g->white);
    g->program = 0;   /* shared, kept for the whole run */
    free(g->vbo); free(g->ibo); free(g->part_first); free(g->radius); free(g->tex); free(g->cutout);
    memset(g, 0, sizeof *g);
}
