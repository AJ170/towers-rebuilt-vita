/* Xbox character models, skeletons, animations: see xbox_chars.h. */
#include "xbox_chars.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static int16_t rds16(const uint8_t *p) { return (int16_t)rd16(p); }
static float rdf(const uint8_t *p) { float f; uint32_t u = rd32(p); memcpy(&f, &u, 4); return f; }

int xbmodel_load(XbModel *m, const uint8_t *b, size_t size)
{
    memset(m, 0, sizeof *m);
    if (size < 0x34 || memcmp(b, " XBG   7", 8) != 0) return -1;
    uint32_t vo = rd32(b + 0xc), n = rd32(b + 0x2c);
    if (n < 1 || n > 16) return -1;
    for (int k = 0; k < 3; k++) m->spec_col[k] = rdf(b + 0x18 + 4 * k);
    m->spec_bright = rdf(b + 0x24);
    m->spec_power = rdf(b + 0x28);
    /* the shadow-volume mesh at +0x5f8 (all indices checked; otherwise no shadow) */
    if (size >= 0x610) {
        uint32_t nv = rd32(b + 0x5f8), vo = rd32(b + 0x5fc), nt = rd32(b + 0x600), to = rd32(b + 0x604);
        uint32_t ne = rd32(b + 0x608), eo = rd32(b + 0x60c);
        size_t vb = 0x5fc + (size_t)vo, tb = 0x604 + (size_t)to, eb = 0x60c + (size_t)eo;
        int ok = nv > 0 && nv < 20000 && nt > 0 && nt < 40000 && ne > 0 && ne < 60000 &&
                 vb + 16u * nv <= size && tb + 6u * nt <= size && eb + 8u * ne <= size;
        for (uint32_t i = 0; ok && i < nv; i++) ok = rd32(b + vb + 16 * i + 12) < 256;
        for (uint32_t i = 0; ok && i < 3 * nt; i++) ok = (uint32_t)(b[tb + 2 * i] | b[tb + 2 * i + 1] << 8) < nv;
        for (uint32_t i = 0; ok && i < ne; i++) {
            const uint8_t *e = b + eb + 8 * i;
            ok = (uint32_t)(e[0] | e[1] << 8) < nt && (uint32_t)(e[2] | e[3] << 8) < nt &&
                 (uint32_t)(e[4] | e[5] << 8) < nv && (uint32_t)(e[6] | e[7] << 8) < nv;
        }
        if (ok) {
            m->shadow_verts = b + vb; m->shadow_tris = b + tb; m->shadow_edges = b + eb;
            m->shadow_nv = (int)nv; m->shadow_nt = (int)nt; m->shadow_ne = (int)ne;
        }
    }
    size_t p = 0x30;
    for (uint32_t i = 0; i < n; i++) {
        if (p + 0x24 > size) return -1;
        XbModelPart *pt = &m->part[i];
        uint32_t nv = rd32(b + p), ni = rd32(b + p + 0x18), irel = rd32(b + p + 0x1c), nb = rd32(b + p + 0x20);
        if (nb > XB_MAX_SLOTS * 4 || p + 0x24 + 2 * nb > size) return -1;
        memset(pt->slot_bone, 0xff, sizeof pt->slot_bone);
        for (uint32_t k = 0; k < nb; k++) {           /* {u8 bone, u8 slot} */
            uint8_t bone = b[p + 0x24 + 2 * k], slot = b[p + 0x24 + 2 * k + 1];
            if (slot < XB_MAX_SLOTS) { pt->slot_bone[slot] = bone; if (slot + 1 > pt->slots) pt->slots = slot + 1; }
        }
        size_t io = p + 0x1c + irel;
        if ((size_t)vo + 48u * nv > size || io + 2u * ni > size) return -1;
        pt->vertices = b + vo;
        pt->indices = b + io;
        pt->nv = nv;
        pt->ni = ni;
        vo += 48 * nv;
        p = (p + 0x24 + 2 * nb + 3) & ~(size_t)3;
    }
    m->parts = (int)n;
    return 0;
}

static XbAnim *anim_load(const uint8_t *b, size_t size, uint32_t o, int bones)
{
    if (o + 0x24 > size || memcmp(b + o, "anim", 4) != 0) return NULL;
    XbAnim *a = calloc(1, sizeof *a);
    a->end = rd32(b + o + 8);
    a->rate = rd16(b + o + 0x10);
    a->bone = calloc((size_t)bones, sizeof *a->bone);
    uint32_t tab = o + rd32(b + o + 0x20);
    for (int i = 0; i < bones; i++) {
        if (tab + 4u * (uint32_t)i + 4 > size) break;
        uint32_t h = rd32(b + tab + 4 * i);
        if (!h) continue;
        h += o;
        if (h + 4 > size) continue;
        int nq = b[h], nt = b[h + 1];
        if (h + 4 + 8u * (uint32_t)(nq + nt) > size) continue;
        a->bone[i].header = b + h;
        a->bone[i].rot_keys = nq;
        a->bone[i].trans_keys = nt;
    }
    return a;
}

int xbanimset_load(XbAnimSet *s, const uint8_t *b, size_t size)
{
    memset(s, 0, sizeof *s);
    if (size < 0x14 || memcmp(b, "aniz", 4) != 0 || rd16(b + 4) != 2) return -1;
    s->slots = rd16(b + 6);
    uint32_t sk = rd32(b + 8);
    if (sk + 0x14 > size || memcmp(b + sk, "hier", 4) != 0) return -1;
    s->bones = (int)rd32(b + sk + 8);
    uint32_t bl = sk + rd32(b + sk + 0xc), pl = sk + rd32(b + sk + 0x10);
    if (s->bones < 1 || s->bones > 255 || bl + 0x80u * (uint32_t)s->bones > size || pl + (uint32_t)s->bones > size) return -1;
    s->inv_bind = calloc((size_t)s->bones, sizeof *s->inv_bind);
    s->bind = calloc((size_t)s->bones, sizeof *s->bind);
    s->parent = calloc((size_t)s->bones, sizeof *s->parent);
    for (int i = 0; i < s->bones; i++) {
        for (int k = 0; k < 16; k++) {
            s->inv_bind[i][k] = rdf(b + bl + 0x80 * i + 4 * k);
            s->bind[i][k] = rdf(b + bl + 0x80 * i + 0x40 + 4 * k);
        }
        s->parent[i] = b[pl + i] - 1;
        if (s->parent[i] >= i) return -1;           /* parents come first */
    }
    uint32_t t = rd32(b + 0x10);
    s->anim = calloc((size_t)s->slots + 1, sizeof *s->anim);
    for (int k = 0; k < s->slots; k++) {
        if (t + 4u * (uint32_t)k + 4 > size) break;
        uint32_t o = rd32(b + t + 4 * k);
        if (o) s->anim[k] = anim_load(b, size, o, s->bones);
    }
    return 0;
}

int xbanimset_load_anims(XbAnimSet *s, const uint8_t *b, size_t size)
{
    memset(s, 0, sizeof *s);
    if (size < 0x14 || memcmp(b, "aniz", 4) != 0 || rd16(b + 4) != 2) return -1;
    s->slots = rd16(b + 6);
    uint32_t sk = rd32(b + 8), t = rd32(b + 0x10);
    if (sk + 0x14 > size || memcmp(b + sk, "hier", 4) != 0) return -1;
    s->bones = (int)rd32(b + sk + 8);
    if (s->bones < 1 || s->bones > 255) return -1;
    s->anim = calloc((size_t)s->slots + 1, sizeof *s->anim);
    for (int k = 0; s->anim && k < s->slots && t + 4u * (uint32_t)k + 4 <= size; k++) {
        uint32_t o = rd32(b + t + 4 * k);
        if (o) s->anim[k] = anim_load(b, size, o, s->bones);
    }
    return s->anim ? 0 : -1;
}

void xbanimset_free(XbAnimSet *s)
{
    for (int k = 0; s->anim && k < s->slots; k++)
        if (s->anim[k]) { free(s->anim[k]->bone); free(s->anim[k]); }
    free(s->anim); free(s->inv_bind); free(s->bind); free(s->parent);
    memset(s, 0, sizeof *s);
}

/* key i of a stream: time and value (anims.py Anim) */
static int rot_key(const XbAnimBone *b, int i, float q[4])
{
    const uint8_t *k = b->header + 4 + 8 * i;
    uint16_t tm = rd16(k);
    float x = rds16(k + 2) / 32768.0f, y = rds16(k + 4) / 32768.0f, z = rds16(k + 6) / 32768.0f;
    float ww = 1 - x * x - y * y - z * z;
    /* the top bit turns the whole quaternion round, x, y and z as well (the game's decode_quat, src/game/anim/keys.c): the same
       rotation. With w alone the joint bent the other way (the hero's elbow with the bow drawn). */
    float sg = (tm & 0x8000) ? -1.0f : 1.0f;
    q[0] = x * sg; q[1] = y * sg; q[2] = z * sg; q[3] = sqrtf(ww > 0 ? ww : 0) * sg;
    return tm & 0x7fff;
}

static int trans_key(const XbAnimBone *b, int i, float t[3])
{
    const uint8_t *k = b->header + 4 + 8 * b->rot_keys + 8 * i;
    t[0] = rds16(k + 2) / 128.0f; t[1] = rds16(k + 4) / 128.0f; t[2] = rds16(k + 6) / 128.0f;
    return rd16(k);
}

/* the first key from 1 on whose time (its low bits: mask) is not before the tick, or n; the
   times are in order (checked over every animation of every bundle, 2026-12-02) */
static int key_after(const uint8_t *k, int n, int mask, float tick)
{
    int lo = 1, hi = n;
    while (lo < hi) {
        int m = (lo + hi) >> 1;
        if (tick <= (float)(rd16(k + 8 * m) & mask)) hi = m; else lo = m + 1;
    }
    return lo;
}

void xbanim_sample(const XbAnim *a, int bone, float tick, float q[4], float t[3])
{
    const XbAnimBone *b = &a->bone[bone];
    q[0] = q[1] = q[2] = 0; q[3] = 1;
    t[0] = t[1] = t[2] = 0;
    if (!b->header) return;
    if (b->rot_keys) {
        float qa[4], qb[4], f = 0;
        int t0 = rot_key(b, 0, qa);
        memcpy(qb, qa, sizeof qb);
        if (b->rot_keys > 1 && tick > (float)t0) {
            int k = key_after(b->header + 4, b->rot_keys, 0x7fff, tick);
            if (k < b->rot_keys) {
                int tk = rot_key(b, k, qb), tp = rot_key(b, k - 1, qa);
                f = (tick - tp) / (float)((tk - tp) ? (tk - tp) : 1);
            } else { rot_key(b, b->rot_keys - 1, qa); memcpy(qb, qa, sizeof qb); f = 0; }
        }
        if (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3] < 0)
            for (int n = 0; n < 4; n++) qb[n] = -qb[n];
        float l = 0;
        for (int n = 0; n < 4; n++) { q[n] = qa[n] + f * (qb[n] - qa[n]); l += q[n] * q[n]; }
        l = sqrtf(l);
        if (l == 0) l = 1;
        for (int n = 0; n < 4; n++) q[n] /= l;
    }
    if (b->trans_keys) {
        float ta[3], tb[3], f = 0;
        int t0 = trans_key(b, 0, ta);
        memcpy(tb, ta, sizeof tb);
        if (b->trans_keys > 1 && tick > (float)t0) {
            int k = key_after(b->header + 4 + 8 * b->rot_keys, b->trans_keys, 0xffff, tick);
            if (k < b->trans_keys) {
                int tk = trans_key(b, k, tb), tp = trans_key(b, k - 1, ta);
                f = (tick - tp) / (float)((tk - tp) ? (tk - tp) : 1);
            } else { trans_key(b, b->trans_keys - 1, ta); memcpy(tb, ta, sizeof tb); f = 0; }
        }
        for (int n = 0; n < 3; n++) t[n] = ta[n] + f * (tb[n] - ta[n]);
    }
}

static void mat_mul(const float a[16], const float b[16], float o[16])   /* row-major a * b */
{
#ifdef __ARM_NEON
    float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8), b3 = vld1q_f32(b + 12), n[4];
    for (int i = 0; i < 4; i++) {
        float32x4_t v = vmulq_n_f32(b0, a[i * 4]);
        v = vmlaq_n_f32(v, b1, a[i * 4 + 1]);
        v = vmlaq_n_f32(v, b2, a[i * 4 + 2]);
        n[i] = vmlaq_n_f32(v, b3, a[i * 4 + 3]);
    }
    for (int i = 0; i < 4; i++) vst1q_f32(o + i * 4, n[i]);   /* (o may be a or b) */
#else
    float r[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    memcpy(o, r, sizeof r);
#endif
}

int xbanim_root_moves;

void xbanim_skin(const XbAnimSet *s, const XbAnim *a, float tick, float (*out)[16])
{
    xbanim_skin_blend(s, a, tick, NULL, 0, 0, out);
}

/* ClQuaternion::fastSlerp (the game's anim_quat_nlerp): normalised lerp the shorter way */
static void quat_nlerp(float out[4], const float a[4], const float b[4], float w)
{
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    if (a[3] * bw + a[2] * bz + a[0] * bx + a[1] * by < 0.0f) { bx = -bx; by = -by; bz = -bz; bw = -bw; }
    float v = 1.0f - w;
    float x = w * bx + v * a[0], y = w * by + v * a[1], z = w * bz + v * a[2], s = w * bw + v * a[3];
    float inv = 1.0f / sqrtf(s * s + z * z + y * y + x * x);
    out[0] = x * inv; out[1] = y * inv; out[2] = z * inv; out[3] = s * inv;
}

void xbanim_skin_blend(const XbAnimSet *s, const XbAnim *a, float tick, const XbAnim *b, float tick_b,
                       float w, float (*out)[16])
{
    for (int i = 0; i < s->bones; i++) {
        float d[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (a) {
            float q[4], t[3];
            xbanim_sample(a, i, tick, q, t);
            if (b) {   /* the figure's two states (the game's anim_bone_rotation / _translation) */
                float qb[4], tb[3];
                xbanim_sample(b, i, tick_b, qb, tb);
                quat_nlerp(q, q, qb, w);
                for (int k = 0; k < 3; k++) t[k] = (tb[k] - t[k]) * w + t[k];
            }
            if (i == 0 && !xbanim_root_moves) t[0] = t[1] = t[2] = 0.0f;   /* (see xbox_chars.h) */
            /* the game's rotation matrix (anim_bone_matrix, Xbox 0x2ca60 / quaternion 0xf8080):
               row 0 = (1 - 2(yy + zz), 2(xy - zw), 2(xz + yw)) - the transpose of the usual
               row-vector form, so each bone turns the way the game turns it */
            float x = q[0], y = q[1], z = q[2], w = q[3];
            float m[16] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0,
                            2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0,
                            2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0,
                            t[0], t[1], t[2], 1 };
            memcpy(d, m, sizeof d);
        }
        mat_mul(s->inv_bind[i], d, out[i]);
        mat_mul(out[i], s->bind[i], out[i]);
        if (s->parent[i] >= 0) mat_mul(out[i], out[s->parent[i]], out[i]);
    }
}

/* ---- the characters of a bundle -------------------------------------------------------- */

int xbchars_load_bundle(XbChars *c, const uint8_t *d, size_t size)
{
    memset(c, 0, sizeof *c);
    if (size < 8 || d[0] != 9) return -1;
    uint32_t tab = rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    uint32_t *off = calloc(n + 1, 4), *end = calloc(n + 1, 4), *tag = calloc(n + 1, 4), *hash = calloc(n + 1, 4);
    for (uint32_t i = 0; i < n; i++) {
        tag[i] = rd32(d + tab + 4 + 12 * i); off[i] = rd32(d + tab + 8 + 12 * i); hash[i] = rd32(d + tab + 12 + 12 * i);
        end[i] = tab;
    }
    for (uint32_t i = 0; i < n; i++)
        for (uint32_t j = 0; j < n; j++) if (off[j] > off[i] && off[j] < end[i]) end[i] = off[j];
    int nm = 0, ns = 0, bad = 0;
    for (uint32_t i = 0; i < n; i++) { nm += tag[i] == 100 || tag[i] == 1050; ns += tag[i] == 150 || tag[i] == 1100; }
    c->model = calloc((size_t)nm + 1, sizeof *c->model);
    c->set = calloc((size_t)ns + 1, sizeof *c->set);
    c->model_set = calloc((size_t)nm + 1, sizeof *c->model_set);
    c->model_tex = calloc((size_t)nm + 1, sizeof *c->model_tex);
    c->model_name = calloc((size_t)nm + 1, sizeof *c->model_name);
    for (uint32_t i = 0; i < n; i++) {
        if (off[i] >= size || end[i] > size || end[i] < off[i]) continue;
        if (tag[i] == 100 || tag[i] == 1050) {
            if (xbmodel_load(&c->model[c->models], d + off[i], end[i] - off[i]) == 0) c->model[c->models++].hash = hash[i];
            else bad++;
        } else if (tag[i] == 150 || tag[i] == 1100) {
            if (xbanimset_load(&c->set[c->sets], d + off[i], end[i] - off[i]) == 0) c->set[c->sets++].hash = hash[i];
            else bad++;
        }
    }
    for (int m = 0; m < c->models; m++) c->model_set[m] = -1;
    /* actor records: the first record naming a model gives its set and textures (chars.py) */
    char *linked = calloc((size_t)c->models + 1, 1);
    for (uint32_t i = 0; i < n; i++) {
        if (tag[i] != 500 || end[i] - off[i] < 0x58) continue;
        const uint8_t *b = d + off[i];
        uint32_t mh = rd32(b + 0x44);
        for (int m = 0; m < c->models; m++) {
            if (c->model[m].hash != mh || linked[m]) continue;
            linked[m] = 1;
            uint32_t nl = rd32(b + 4);
            memcpy(c->model_name[m], b + 8, nl < 32 ? nl : 32);
            c->model_tex[m][0] = rd32(b + 0x4c);
            c->model_tex[m][1] = rd32(b + 0x50);
            uint32_t ah = rd32(b + 0x48);
            for (int s = 0; s < c->sets; s++) if (c->set[s].hash == ah) c->model_set[m] = s;
        }
    }
    free(linked); free(off); free(end); free(tag); free(hash);
    return bad ? -1 : 0;
}

void xbchars_free(XbChars *c)
{
    for (int s = 0; s < c->sets; s++) xbanimset_free(&c->set[s]);
    free(c->model); free(c->set); free(c->model_set); free(c->model_tex); free(c->model_name);
    memset(c, 0, sizeof *c);
}
