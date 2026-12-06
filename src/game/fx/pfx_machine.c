/* Particle effects: the machine (pool, effect table), systems and patterns. See pfx.h. */
#include "pfx.h"

#include <stdlib.h>
#include <string.h>
#ifdef __vita__
#define pfx_rand pfx_rand_single
#endif

typedef PFX_X87 x87;   /* a value the Xbox keeps in an x87 register */

PfxParticle pfx_pool[PFX_POOL_SIZE];
PfxParticle *pfx_free;
int32_t pfx_spawned, pfx_alive;

static uint8_t *pfx_data;          /* spHeader */
static uint32_t pfx_size;
static int pfx_valid;              /* sHeaderIsValid */
static uint32_t pfx_ptex;          /* offset of the "ptex" block */
static int pfx_neffects;
static uint32_t pfx_eff_id[PFX_MAX_EFFECTS];
static const uint8_t *pfx_eff_hdr[PFX_MAX_EFFECTS];

/* ---- default hooks ---------------------------------------------------------------------- */
static int32_t no_light_get(const PfxLightProps *props) { (void)props; return -1; }
static void no_light_free(int32_t light) { (void)light; }
static void no_light_pos(int32_t light, const float pos[4]) { (void)light; (void)pos; }
static void no_light_radius(int32_t light, float radius) { (void)light; (void)radius; }
static void no_light_colour(int32_t light, float r, float g, float b) { (void)light; (void)r; (void)g; (void)b; }
static void no_wind(float out[4]) { out[0] = out[1] = out[2] = out[3] = 0.0f; }
static int no_func(PfxPattern *p, const uint8_t *block, float dt, PfxParticle *e)
{
    (void)p; (void)block; (void)dt;
    return e != 0;   /* emit / tick: nothing; kill: dead */
}

int32_t (*pfx_hook_light_get)(const PfxLightProps *props) = no_light_get;
void (*pfx_hook_light_free)(int32_t light) = no_light_free;
void (*pfx_hook_light_pos)(int32_t light, const float pos[4]) = no_light_pos;
void (*pfx_hook_light_radius)(int32_t light, float radius) = no_light_radius;
void (*pfx_hook_light_colour)(int32_t light, float r, float g, float b) = no_light_colour;
void (*pfx_hook_wind)(float out[4]) = no_wind;
int (*pfx_hook_func)(PfxPattern *p, const uint8_t *block, float dt, PfxParticle *e) = no_func;

static const float FLT_BIG = 3.40282347e+38f;   /* 0x7f7fffff */

static void put_w32(uint8_t *b, uint32_t o, uint32_t v)
{
    b[o] = (uint8_t)v; b[o + 1] = (uint8_t)(v >> 8); b[o + 2] = (uint8_t)(v >> 16); b[o + 3] = (uint8_t)(v >> 24);
}

static void copy4(float *d, const float *s) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; }

/* ---- the machine ------------------------------------------------------------------------ */

static int known_func(uint16_t id)   /* ClPfxMachineFuncs::getFunction (0x36130) != 0 */
{
    return (id >= 1000 && id <= 1010) || (id >= 2000 && id <= 2012) || (id >= 3000 && id <= 3002);
}

int pfx_machine_init(uint8_t *data, uint32_t size)
{
    pfx_spawned = pfx_alive = 0;
    pfx_valid = 0;
    pfx_free = &pfx_pool[0];
    pfx_pool[0].next = 0;
    for (int i = 1; i < PFX_POOL_SIZE; i++) {
        pfx_pool[i].next = 0;
        pfx_pool[i - 1].next = &pfx_pool[i];
    }
    pfx_data = data;
    pfx_size = size;
    pfx_neffects = 0;
    if (!data || size < 0x20 || memcmp(data, "arxb", 4) || pfx_u32(data, 4) != 13) return 0;
    pfx_ptex = pfx_u32(data, 0x10);
    const uint8_t *ptex = data + pfx_ptex;
    int ntex = (int)pfx_u32(ptex, 8);
    uint32_t n = pfx_u32(data, 0xc), etab = pfx_u32(data, 0x1c);
    for (uint32_t e = 0; e < n; e++) {
        uint32_t slots = pfx_u32(data, etab + 8 * e + 4);
        if (pfx_neffects < PFX_MAX_EFFECTS) {
            pfx_eff_id[pfx_neffects] = pfx_u32(data, etab + 8 * e);
            pfx_eff_hdr[pfx_neffects++] = data + slots;
        }
        for (int k = 0; k < PFX_SLOTS; k++) {
            uint32_t rec = pfx_u32(data, slots + 4u * (uint32_t)k);
            if (!rec) continue;
            uint32_t st = pfx_u32(data, rec + 0x10);
            for (int f = 1; f <= 2; f++) {   /* the optional ticks, then emit and kill */
                uint32_t blk = pfx_u32(data, rec + 4u * (uint32_t)f);
                if (blk && !known_func(pfx_u16(data, blk))) return 0;
            }
            if (!known_func(pfx_u16(data, pfx_u32(data, rec)))) return 0;
            if (!known_func(pfx_u16(data, pfx_u32(data, rec + 0xc)))) return 0;
            /* frame numbers -> index of the texture standing for that frame */
            uint32_t nfr = pfx_u32(data, st + 0x28) & 0xff;
            for (uint32_t fr = 0; fr < nfr; fr++) {
                uint32_t v = pfx_u32(data, st + 0x30 + 4 * fr);
                for (int i = 0; i < ntex; i++)
                    if (v == pfx_u32(ptex, 0x54 + 0x80u * (uint32_t)i)) {
                        put_w32(data, st + 0x30 + 4 * fr, (uint32_t)i);
                        break;
                    }
            }
        }
    }
    if (memcmp(ptex, "ptex", 4)) return 0;
    pfx_valid = 1;
    return 1;
}

static struct PutBy {
    PfxParticle pool[PFX_POOL_SIZE], *free;
    int32_t spawned, alive;
    uint8_t *data;
    uint32_t size, ptex;
    int valid, neffects;
    uint32_t eff_id[PFX_MAX_EFFECTS];
    const uint8_t *eff_hdr[PFX_MAX_EFFECTS];
} *put_by;

void pfx_machine_put_by(void)
{
    if (!put_by) put_by = malloc(sizeof *put_by);
    if (!put_by) return;
    memcpy(put_by->pool, pfx_pool, sizeof pfx_pool);
    memcpy(put_by->eff_id, pfx_eff_id, sizeof pfx_eff_id);
    memcpy(put_by->eff_hdr, pfx_eff_hdr, sizeof pfx_eff_hdr);
    put_by->free = pfx_free; put_by->spawned = pfx_spawned; put_by->alive = pfx_alive;
    put_by->data = pfx_data; put_by->size = pfx_size; put_by->ptex = pfx_ptex;
    put_by->valid = pfx_valid; put_by->neffects = pfx_neffects;
}

int pfx_machine_take_back(void)
{
    if (!put_by) return 0;
    memcpy(pfx_pool, put_by->pool, sizeof pfx_pool);
    memcpy(pfx_eff_id, put_by->eff_id, sizeof pfx_eff_id);
    memcpy(pfx_eff_hdr, put_by->eff_hdr, sizeof pfx_eff_hdr);
    pfx_free = put_by->free; pfx_spawned = put_by->spawned; pfx_alive = put_by->alive;
    pfx_data = put_by->data; pfx_size = put_by->size; pfx_ptex = put_by->ptex;
    pfx_valid = put_by->valid; pfx_neffects = put_by->neffects;
    pfx_machine_drop();
    return 1;
}

void pfx_machine_drop(void) { free(put_by); put_by = NULL; }

int pfx_machine_valid(void) { return pfx_valid; }
int pfx_effect_count(void) { return pfx_neffects; }
uint32_t pfx_effect_id(int i) { return pfx_eff_id[i]; }
int pfx_texture_count(void) { return pfx_valid ? (int)pfx_u32(pfx_data + pfx_ptex, 8) : 0; }
uint32_t pfx_texture_frame(int i) { return pfx_u32(pfx_data + pfx_ptex, 0x54 + 0x80u * (uint32_t)i); }

PfxParticle *pfx_emit_element(void)
{
    PfxParticle *e = pfx_free;
    if (!e) return 0;
    pfx_free = e->next;
    pfx_spawned++;
    pfx_alive++;
    return e;
}

void pfx_kill_element(PfxParticle *e, uint32_t mode)
{
    e->next = pfx_free;
    pfx_free = e;
    if (mode == 1 || mode == 3) {   /* a trail head: its trail goes back too */
        PfxParticle *t = e->trail_next;
        for (int n = e->trail_count; n > 0; n--)
            if (t) {
                t->next = pfx_free;
                pfx_free = t;
                t = t->trail_next;
                pfx_alive--;
            }
    }
    pfx_alive--;
}

int pfx_init_system(PfxSystem *s, uint32_t id)
{
    if (!s || !pfx_data || !pfx_valid) return 0;
    for (int i = 0; i < pfx_neffects; i++) {
        if (pfx_eff_id[i] != id) continue;
        const uint8_t *hdr = pfx_eff_hdr[i];
        pfx_system_initialize(s, hdr);
        for (int k = 0; k < PFX_SLOTS; k++) {
            uint32_t rec = pfx_u32(hdr, 4u * (uint32_t)k);
            if (!rec) continue;
            const uint8_t *r = pfx_data + rec;
            uint32_t t1 = pfx_u32(r, 4), t2 = pfx_u32(r, 8);
            pfx_pattern_initialize(s->pattern[k], pfx_data + pfx_u32(r, 0x10), pfx_data + pfx_u32(r, 0),
                                   t1 ? pfx_data + t1 : 0, t2 ? pfx_data + t2 : 0, pfx_data + pfx_u32(r, 0xc));
        }
        return 1;
    }
    return 0;
}

/* ---- systems ------------------------------------------------------------------------------ */

static void identity(float m[4][4])
{
    memset(m, 0, 16 * sizeof(float));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}

static void bbox_to_pos(PfxSystem *s)
{
    copy4(s->bbox_min, s->pos);
    copy4(s->bbox_max, s->pos);
}

void pfx_system_construct(PfxSystem *s)
{
    for (int k = 0; k < PFX_SLOTS; k++) s->pattern[k] = 0;
    s->pos[0] = s->pos[1] = s->pos[2] = 0.0f;
    s->pos[3] = 1.0f;
    s->paused = 0;
    s->time = 0.0f;
    s->light_time = 0.0f;
    s->light_state = 0;
    s->light = -1;
    copy4(s->prev_pos, s->pos);
    identity(s->matrix);
    s->header = 0;
    for (int k = 0; k < 3; k++) { s->bbox_min[k] = FLT_BIG; s->bbox_max[k] = -FLT_BIG; }
    s->bbox_min[3] = s->bbox_max[3] = 1.0f;
    s->soft_killed = 0;
    s->light_level = 0.0f;
}

void pfx_system_initialize(PfxSystem *s, const uint8_t *header)
{
    s->soft_killed = 0;
    s->paused = 0;
    s->time = 0.0f;
    bbox_to_pos(s);
    s->light_state = 0;
    s->light_time = 0.0f;
    s->light = -1;
    s->header = header;
}

static int pattern_live(const PfxPattern *p) { return p && p->emit; }

void pfx_system_start(PfxSystem *s)
{
    s->soft_killed = 0;
    s->time = 0.0f;
    bbox_to_pos(s);
    s->light_state = 0;
    s->light_time = 0.0f;
    s->light = -1;
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_set(s->pattern[k], s->pos, s->matrix);
}

void pfx_system_start_at(PfxSystem *s, const float pos[4], const float m[4][4])
{
    float v[4];
    copy4(v, pos);
    s->soft_killed = 0;
    copy4(s->prev_pos, v);
    copy4(s->pos, v);
    memcpy(s->matrix, m, sizeof s->matrix);
    s->time = 0.0f;
    copy4(s->bbox_min, v);
    copy4(s->bbox_max, v);
    s->light_state = 0;
    s->light_time = 0.0f;
    s->light = -1;
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_set(s->pattern[k], v, m);
}

void pfx_system_set_position(PfxSystem *s, const float pos[4])
{
    float v[4];
    copy4(v, pos);
    copy4(s->prev_pos, s->pos);
    copy4(s->pos, v);
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_set_position(s->pattern[k], v);
}

void pfx_system_set_rotation(PfxSystem *s, const float m[4][4])
{
    float c[4][4];
    memcpy(c, m, sizeof c);
    memcpy(s->matrix, c, sizeof c);
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) memcpy(s->pattern[k]->matrix, c, sizeof c);
}

int pfx_system_is_dead(const PfxSystem *s)
{
    for (int k = 0; k < PFX_SLOTS; k++) {
        const PfxPattern *p = s->pattern[k];
        if (p && p->emit && p->state != 3) return 0;
    }
    return 1;
}

static void free_light(PfxSystem *s)
{
    if (s->light >= 0) {
        pfx_hook_light_free(s->light);
        s->light = -1;
    }
}

void pfx_system_release(PfxSystem *s)
{
    s->pos[3] = 1.0f;
    s->pos[1] = s->pos[2] = s->pos[0] = 0.0f;
    s->soft_killed = 0;
    s->paused = 0;
    copy4(s->prev_pos, s->pos);
    identity(s->matrix);
    s->time = 0.0f;
    bbox_to_pos(s);
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_release(s->pattern[k]);
    free_light(s);
    s->light_state = PFX_LIGHT_OFF;
}

void pfx_system_hard_kill(PfxSystem *s)
{
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_hard_kill(s->pattern[k]);
    free_light(s);
    s->light_state = PFX_LIGHT_OFF;
}

void pfx_system_soft_kill(PfxSystem *s)
{
    s->soft_killed = 1;
    for (int k = 0; k < PFX_SLOTS; k++)
        if (pattern_live(s->pattern[k])) pfx_pattern_soft_kill(s->pattern[k]);
    if (s->light >= 0 && s->light_state != PFX_LIGHT_FADE_OUT) {
        s->light_state = PFX_LIGHT_FADE_OUT;
        s->light_level = 1.0f;
        s->light_time = 0.0f;
        return;
    }
    s->light_state = PFX_LIGHT_OFF;
}

/* pattern [index - 1] of the system (start / stop rules 4-6); the Xbox reads
 * system + 0x7c + 4 * index, which for index 0 is the time field: treated as none here */
static const PfxPattern *rule_pattern(const PfxSystem *s, int32_t index)
{
    return index >= 1 && index <= PFX_SLOTS ? s->pattern[index - 1] : 0;
}

int pfx_recomp_quirks;

/* does start / stop rule `rule` (with its parameter) fire? Rule 3 compares the time: the
 * patterns' start rule with >=, the light's rules with >. `affected`: one of the three
 * places where the recompiled PC build tests a stale flag (pfx_recomp_quirks) */
static int rule_fires(const PfxSystem *s, int rule, const uint8_t *param, float time, int strict, int affected)
{
    int quirk = affected && pfx_recomp_quirks;
    if (rule == 1) return 1;
    if (rule == 3) {
        if (quirk) return 1;
        return strict ? time > pfx_f32(param, 0) : time >= pfx_f32(param, 0);
    }
    if (rule >= 4 && rule <= 6) {
        const PfxPattern *q = rule_pattern(s, (int32_t)pfx_u32(param, 0));
        if (!q) return 0;
        if (rule == 4) return q->list != 0;
        if (quirk) return 1;
        return rule == 5 ? q->state == 2 : q->state == 3;
    }
    return 0;
}

static void light_update(PfxSystem *s, float dt)
{
    const uint8_t *h = s->header;
    uint32_t lf = pfx_u32(h, 0x20);
    if (!(lf & 0xf00)) return;
    float t = (float)((x87)dt + (x87)s->light_time);
    s->light_time = t;
    switch (s->light_state) {
    case PFX_LIGHT_WAIT: {
        if (!rule_fires(s, h[0x22], h + 0x44, t, 1, 1)) break;
        s->light_state = PFX_LIGHT_FADE_IN;
        s->light_time = 0.0f;
        PfxLightProps lp;
        static const int32_t kinds[4] = { 0, 3, 5, 6 };
        uint32_t kind = (lf >> 8) & 0xf;
        lp.kind = kind >= 1 && kind <= 4 ? kinds[kind - 1] : -1;
        lp.pos[0] = pfx_f32(h, 0x38) + s->pos[0];
        lp.pos[3] = 1.0f + s->pos[3];
        lp.pos[1] = pfx_f32(h, 0x3c) + s->pos[1];
        lp.pos[2] = pfx_f32(h, 0x40) + s->pos[2];
        lp.rgb[0] = (float)((x87)h[0x27] * (x87)(1.0f / 255.0f));
        lp.rgb[1] = (float)((x87)h[0x26] * (x87)(1.0f / 255.0f));
        lp.rgb[2] = (float)((x87)h[0x25] * (x87)(1.0f / 255.0f));
        lp.radius = pfx_f32(h, 0x28);
        lp.value2 = pfx_f32(h, 0x2c);
        s->light = pfx_hook_light_get(&lp);
        s->light_level = 0.0f;
        break;
    }
    case PFX_LIGHT_FADE_IN:
        if (t > pfx_f32(h, 0x30)) {
            s->light_level = 1.0f;
            s->light_state = PFX_LIGHT_ON;
        } else s->light_level = (float)((x87)t / (x87)pfx_f32(h, 0x30));
        break;
    case PFX_LIGHT_ON: {
        if (rule_fires(s, h[0x23], h + 0x48, t, 1, 1)) {
            s->light_state = PFX_LIGHT_FADE_OUT;
            s->light_time = 0.0f;
        }
        break;
    }
    case PFX_LIGHT_FADE_OUT:
        if (t > pfx_f32(h, 0x34)) {
            s->light_level = 0.0f;
            s->light_state = PFX_LIGHT_OFF;
            free_light(s);
        } else s->light_level = (float)(1.0 - (x87)t / (x87)pfx_f32(h, 0x34));
        break;
    default:
        break;
    }
    if (s->light_state == PFX_LIGHT_ON) {
        if (s->light >= 0) pfx_hook_light_pos(s->light, s->pos);
        return;
    }
    if (s->light_state != PFX_LIGHT_FADE_IN && s->light_state != PFX_LIGHT_FADE_OUT) return;
    if (s->light < 0) return;
    float radius = pfx_f32(h, 0x28), lv = s->light_level;
    float r = (float)((x87)h[0x27] * (x87)(1.0f / 255.0f));
    float g = (float)((x87)h[0x26] * (x87)(1.0f / 255.0f));
    float b = (float)((x87)h[0x25] * (x87)(1.0f / 255.0f));
    uint32_t how = (lf >> 12) & 0xf;
    if (how == 0 || how == 2) radius = (float)((x87)lv * (x87)radius);
    else if (how == 1) {
        r = (float)((x87)r * (x87)lv);
        g = (float)((x87)g * (x87)lv);
        b = (float)((x87)lv * (x87)b);
    }
    pfx_hook_light_pos(s->light, s->pos);
    pfx_hook_light_radius(s->light, radius);
    pfx_hook_light_colour(s->light, r, g, b);
}

void pfx_system_tick(PfxSystem *s, float dt)
{
    if (s->paused || pfx_system_is_dead(s)) return;
    s->time = (float)((x87)dt + (x87)s->time);
    for (int k = 0; k < 3; k++) { s->bbox_min[k] = FLT_BIG; s->bbox_max[k] = -FLT_BIG; }
    s->bbox_min[3] = s->bbox_max[3] = 1.0f;
    for (int k = 0; k < PFX_SLOTS; k++) {
        PfxPattern *p = s->pattern[k];
        if (!p || !p->emit) continue;
        const uint8_t *st = p->settings;
        if (p->state == 0 && rule_fires(s, (int)(pfx_u32(st, 0x1c) >> 8 & 0xf), st + 0x20, s->time, 0, 1))
            pfx_pattern_start(p);
        if (p->state == 1) {   /* stop rule (3 = time: in the pattern's own tick) */
            int rule = (int)(pfx_u32(st, 0x1c) >> 12 & 0xf);
            if (rule != 3 && rule_fires(s, rule, st + 0x24, 0.0f, 0, 0)) pfx_pattern_soft_kill(p);
        }
        pfx_pattern_tick(p, dt);
        for (int c = 0; c < 3; c++) {
            if (!(s->bbox_min[c] < p->bbox_min[c])) s->bbox_min[c] = p->bbox_min[c];
            if (!(s->bbox_max[c] > p->bbox_max[c])) s->bbox_max[c] = p->bbox_max[c];
        }
    }
    if (s->bbox_min[0] == FLT_BIG || s->bbox_min[1] == FLT_BIG || s->bbox_min[2] == FLT_BIG ||
        s->bbox_max[0] == FLT_BIG || s->bbox_max[1] == FLT_BIG || s->bbox_max[2] == FLT_BIG)
        bbox_to_pos(s);
    light_update(s, dt);
}

/* ---- patterns ------------------------------------------------------------------------------ */

static void pattern_bbox_reset(PfxPattern *p)
{
    p->bbox_min[0] = p->bbox_min[1] = p->bbox_min[2] = FLT_BIG;
    p->bbox_min[3] = 1.0f;
    p->bbox_max[3] = 1.0f;
    p->bbox_max[0] = p->bbox_max[1] = p->bbox_max[2] = -FLT_BIG;
    p->bbox_pad = 0.0f;
}

void pfx_pattern_construct(PfxPattern *p)   /* ClPfxPattern's constructor (0x3aa20) */
{
    p->id_kill = p->id_tick2 = p->id_tick = p->id_emit = 0xbbb;
    p->kill = p->tick2 = p->tick = p->emit = 0;
    p->list = 0;
    p->settings = 0;
    p->count = 0;
    p->state = 0;
    p->time = 0.0f;
    pattern_bbox_reset(p);
}

void pfx_pattern_initialize(PfxPattern *p, const uint8_t *settings, const uint8_t *emit,
                            const uint8_t *tick, const uint8_t *tick2, const uint8_t *kill)
{
    p->settings = settings;
    p->id_emit = pfx_u16(emit, 0);
    p->emit = emit;
    p->id_tick = tick ? pfx_u16(tick, 0) : 0xbbb;
    p->tick = tick;
    p->id_tick2 = tick2 ? pfx_u16(tick2, 0) : 0xbbb;
    p->tick2 = tick2;
    p->kill = kill;
    p->id_kill = pfx_u16(kill, 0);
    p->list = 0;
    p->circle_angle = 0.0f;
    p->unk90[0] = p->unk90[1] = p->unk90[2] = 0;
    p->stopped = 1;
    p->emit_acc = 0.0f;
    p->state = 0;
    p->time = 0.0f;
    pattern_bbox_reset(p);
}

void pfx_pattern_set(PfxPattern *p, const float pos[4], const float m[4][4])
{
    copy4(p->prev_pos, pos);
    copy4(p->pos, pos);
    memcpy(p->matrix, m, sizeof p->matrix);
    p->state = 0;
}

void pfx_pattern_set_position(PfxPattern *p, const float pos[4])
{
    copy4(p->prev_pos, p->pos);
    copy4(p->pos, pos);
}

void pfx_pattern_start(PfxPattern *p) { p->stopped = 0; p->state = 1; p->time = 0.0f; }
void pfx_pattern_soft_kill(PfxPattern *p) { p->stopped = 1; p->state = 2; }

static void free_all(PfxPattern *p)
{
    while (p->list) {
        PfxParticle *n = p->list->next;
        pfx_kill_element(p->list, pfx_u32(p->settings, 0x1c) & 0xf);
        p->list = n;
    }
    p->list = 0;
}

void pfx_pattern_hard_kill(PfxPattern *p)
{
    free_all(p);
    p->count = 0;
    p->stopped = 1;
    p->state = 3;
}

void pfx_pattern_release(PfxPattern *p)
{
    p->time = 0.0f;
    free_all(p);
    p->kill = p->tick2 = p->tick = 0;
    p->emit = 0;
    p->list = 0;
    p->count = 0;
    p->settings = 0;
    p->id_kill = p->id_tick2 = p->id_tick = p->id_emit = 0xbbb;
}

void pfx_pattern_tick(PfxPattern *p, float dt)
{
    pattern_bbox_reset(p);
    p->time = (float)((x87)dt + (x87)p->time);
    const uint8_t *st = p->settings;
    if (p->state == 1 && (pfx_u32(st, 0x1c) & PFX_F_STOP_RULE) == 0x3000 && p->time >= pfx_f32(st, 0x24)) {
        p->stopped = 1;
        p->state = 2;
    }
    pfx_func_emit(p, p->emit, dt);
    if (p->tick) pfx_func_tick(p, p->tick, dt);
    if (p->tick2) pfx_func_tick(p, p->tick2, dt);
    uint32_t info = pfx_u32(st, 0x28);
    int nfr = (int)(info & 0xff);
    int animate = nfr > 1 && !(info & PFX_FR_STILL);
    float nfr_f = (float)nfr;
    PfxParticle *e = p->list, *prev = 0;
    while (e) {
        PFX_AHEAD(e);
        e->age = (float)((x87)dt + (x87)e->age);
        if (pfx_func_kill(p, p->kill, e)) {
            p->count--;
            if (prev) prev->next = e->next;
            else p->list = e->next;
            PfxParticle *n = e->next;
            pfx_kill_element(e, pfx_u32(p->settings, 0x1c) & 0xf);
            e = n;
            continue;
        }
        if (animate) {
            float t = (float)((x87)e->age / (x87)pfx_f32(p->settings, 0x2c) * (x87)nfr_f);
            int i = (int)t;
            e->blend = (uint8_t)(int64_t)(((x87)t - (x87)i) * 255.0);
            info = pfx_u32(p->settings, 0x28);
            int j = i;
            if (info & PFX_FR_RANDOM) j = e->frame_base + i;
            if (j >= nfr) j = (info & PFX_FR_CLAMP) ? nfr - 1 : j % nfr;
            e->frame = p->settings[0x30 + 4 * j];
            j++;
            if (j >= nfr) j = (pfx_u32(p->settings, 0x28) & PFX_FR_CLAMP) ? nfr - 1 : j % nfr;
            e->frame_next = p->settings[0x30 + 4 * j];
        }
        prev = e;
        e = e->next;
    }
    if (p->state == 2 && (pfx_u32(p->settings, 0x1c) & PFX_F_FADE_OUT)) {
        e = p->list;
        prev = 0;
        while (e) {
            x87 a = (x87)e->alpha - (x87)dt * 0.25;
            e->alpha = (float)a;
            if (a < 0.0) {
                p->count--;
                if (prev) prev->next = e->next;
                else p->list = e->next;
                PfxParticle *n = e->next;
                pfx_kill_element(e, pfx_u32(p->settings, 0x1c) & 0xf);
                e = n;
            } else {
                prev = e;
                e = e->next;
            }
        }
    }
    if (p->state == 2 && p->count == 0) p->state = 3;
    for (int c = 0; c < 3; c++) {
        p->bbox_min[c] = (float)((x87)p->bbox_min[c] - (x87)p->bbox_pad);
    }
    for (int c = 0; c < 3; c++) {
        p->bbox_max[c] = (float)((x87)p->bbox_pad + (x87)p->bbox_max[c]);
    }
}

PfxParticle *pfx_pattern_new_particle(PfxPattern *p, float age)
{
    PfxParticle *e = pfx_emit_element();
    if (!e) return 0;
    e->next = p->list;
    p->count++;
    p->list = e;
    const uint8_t *st = p->settings;
    float d = (float)((x87)pfx_f32(st, 0xc) - (x87)pfx_f32(st, 8));
    x87 s = pfx_rand() * (x87)d + (x87)pfx_f32(st, 8);
    e->size0 = (float)s;
    e->size = (float)s;
    x87 r = pfx_rand();
    const float k = 1.0f / 255.0f;   /* 0x170a60 */
    float c0 = (float)((x87)st[0] * k), c1 = (float)((x87)st[1] * k);
    float c2 = (float)((x87)st[2] * k), c3 = (float)((x87)st[3] * k);
    x87 c4 = (x87)st[4] * k, c5 = (x87)st[5] * k;
    float c6 = (float)((x87)st[6] * k), c7 = (float)((x87)st[7] * k);
    float d0 = (float)(c4 - (x87)c0);
    x87 d1 = c5 - (x87)c1;
    x87 d2 = (x87)c6 - (x87)c2;
    float d3 = (float)((x87)c7 - (x87)c3);
    float m0 = (float)((x87)d0 * r), m1 = (float)(d1 * r), m2 = (float)(d2 * r);
    x87 m3 = r * (x87)d3;
    e->rgb[2] = (float)((x87)m2 + (x87)c2);
    e->alpha = (float)(m3 + (x87)c3);
    e->rgb[0] = (float)((x87)m0 + (x87)c0);
    e->rgb[1] = (float)((x87)m1 + (x87)c1);
    e->age = age;
    e->alpha0 = e->alpha;
    float dl = (float)((x87)pfx_f32(st, 0x14) - (x87)pfx_f32(st, 0x10));
    e->life = (float)(pfx_rand() * (x87)dl + (x87)pfx_f32(st, 0x10));
    return e;
}

PfxParticle *pfx_pattern_new_billboard(PfxPattern *p, float age)
{
    PfxParticle *e = pfx_pattern_new_particle(p, age);
    if (!e) return 0;
    e->frame_base = 0;
    const uint8_t *st = p->settings;
    uint32_t info = pfx_u32(st, 0x28);
    if ((info & 0xff) == 1 || !(info & 0x500)) e->frame = st[0x30];
    else {
        x87 r = pfx_rand() * (x87)(int32_t)(info & 0xff);
        int i = (int)r;
        e->frame = st[0x30 + 4 * i];
        e->frame_base = (uint8_t)i;
    }
    e->flip_u = (pfx_u32(st, 0x1c) & PFX_F_FLIP_U) && pfx_rand() > 0.5;
    e->flip_v = !((pfx_u32(st, 0x1c) & PFX_F_FLIP_V) && pfx_rand() > 0.5);
    return e;
}

PfxParticle *pfx_pattern_new_trail_head(PfxPattern *p, float age)
{
    PfxParticle *e = pfx_pattern_new_particle(p, age);
    if (!e) return 0;
    const uint8_t *f = p->settings + 0x30;   /* +0x48 <- the first frame word */
    e->flip_u = f[0];
    e->flip_v = f[1];
    e->frame = f[2];
    e->frame_next = f[3];
    return e;
}
