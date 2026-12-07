/* The game program's picture of a level: see level_view.h. */
#include "level_view.h"

#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "world_gl.h"
#include "props_gl.h"
#include "weather_gl.h"
#include "light_gl.h"
#include "guest_gl.h"
#include "fx/trails.h"
#include "char_follow.h"
#include "chars_gl.h"
#include "ground_light.h"
#include "shadow_gl.h"
#include "jobs.h"
#include "pfxdraw_gl.h"
#include "glow_gl.h"
#include "haze_gl.h"
#include "frontend/cheats.h"
#include "screen2d_gl.h"
#include "blur_gl.h"
#include "fe_gl.h"
#include "hud_gl.h"
#include "play2d_gl.h"
#include "level_state_gl.h"
#include "trail_gl.h"

#include "level.h"
#include "hud/hud.h"
#include "fx/pfx.h"
#include "world/object.h"
#include "world/sectors.h"
#include "camera/camera.h"
#include "world/gamedata.h"
#include "world/projectile.h"
#include "world/heroes.h"
#include "player/second.h"
#include "player/versus.h"
#include "player/coop.h"
#include "world/prop.h"
#include "world/pickup.h"
#include "world/sound.h"
#include "world/music.h"
#include "world/spawner.h"
#include "world/levelobjs.h"
#include "bard/bard.h"
#include "bard/film.h"
#include "frontend/frontend.h"
#include "world/crowds.h"
#include "world/look_bindings.h"
#include "world/service.h"
#include "anim/controller.h"
#include "anim/figure.h"
#include "anim/pose.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* one character look: a model with an animation set (the object record's +0x1c / +0x20 hashes) */
#define VIEW_LOOKS 96
typedef struct { uint32_t model_hash, set_hash, tex_hash; int ok; CharGL cg; float centre_z, radius; int no_shimmer; } Look;

static struct {
    int live;
    const uint8_t *buf;
    size_t size;
    XbWorld world;
    int ready;                      /* the programs are made */
    WorldGL gl;
    int have_world;
    XbProps props;
    PropsGL pgl;
    int have_props;
    WeatherGL wx;
    int have_wx;
    XbChars chars;
    int have_chars;
    Look look[VIEW_LOOKS];
    int nlook;
    Guest gst[4];                   /* who is drawn in the hero's place, and in the second hero's (Versus, co-op) */
    int guest_shot[4];              /* what each shoots (heroes_shot's numbers) */
    const Look *hero_look;          /* whoever looks like the hero is drawn as the guest */
    int hero_hand[2];               /* the hero's bones that hold things */
    uint32_t hero_sword;            /* his own sword's model (what else he holds stays his: an arrow, a torch) */
    float guest_hold[4][2][4][4];   /* [guest]: his hands in the world, as last drawn; the hero's things are drawn there (guest_at) */
    int guest_at[4];
    int guest_left[4];              /* something of the hero's is in the left hand this frame */
    ShadowGL sh;
    int have_sh;
    PfxDrawGL pd;
    int have_pd;
    Obj **prop_obj;             /* per placed prop: the game's object of the same name (NULL none) */
    uint8_t *prop_follow;       /* 1: its matrix matched the file's at the start: drawn where the game moves it */
    int *prop_sector;           /* per placed prop: the sector of the floor under it (-2: not yet), and where it was then */
    float (*prop_sector_at)[3];
    int props_matched, props_follow, props_hidden;
    unsigned glow_tex[XBPROPS_GLOWS];
    int proj_model[PROJ_TYPES], proj_tex[PROJ_TYPES];   /* per projectile type: model and texture (-1 none) */
    float diag, t;
    int mirror_now;             /* the shiny floor is in view this frame */
    LevelViewStats st;
} V;
static const float (*guest_held(const Obj *w))[4];

/* AddToDisplayList's first tests (0x905d0): a prop of its own is on, in a sector that is, and near enough; one that hangs on
   something goes with that */
static int on_bone_of(const Obj *o, const Obj *by)
{
    const struct AnimController *c = by->anim_ctl;
    for (int i = 0; c && i < c->nattach && i < ANIM_ATTACH_MAX; i++) if (c->attach[i].obj == o) return 1;
    return 0;
}

static int prop_seen(const Obj *o)
{
    /* a cinematic holds whom it hangs on: only what the cinematic gave it shows */
    if (o->parent && (o->parent->flags114 & OBJ_IS_ANIM) && o->parent->script_controlled && !(((const Prop *)o)->flags & PROPF_BARD)) return 0;
    /* one held on a bone (AttachToBone) and taken off again (DetachFromBone) keeps its parent and is out of the scene: the Xbox
       draws it no more (16ROHAN2 / 13AMON1's archers' oil bags: Activate, SetAlpha 1 and the shot fired, the bag itself left
       floating where the hand had it) */
    if (o->parent && o->parent->anim_ctl && !(((const Prop *)o)->flags & PROPF_BARD) && !on_bone_of(o, o->parent)) return 0;
    return (o->flags102 & 2u) && (o->parent || (o->flags101 & 0x70u) == 0x70u);
}
/* whole: as the file has it. Not: its damaged model, the pieces it broke into, or its animation (draw_prop_state) */
static int prop_whole(const Prop *p)
{
    return prop_damage_state(p) == 0 && !((p->flags & PROPF_DAMAGED) && p->stage_data[p->mesh_stage]);
}

/* the game's say over a placed prop (props_gl placed_hook): hidden by FlipInvisBit or
   SetRenderable(0); moved with its object when the object started where the file puts it */
static void prop_light(const Prop *p, float whole[3])
{
    for (int i = 0; i < 3; i++) { props_gl_ground[i] = p->tint[i]; whole[i] = p->light_flag ? p->light[i] : 1.0f; }
}
static void no_ground(void) { props_gl_ground[0] = props_gl_ground[1] = props_gl_ground[2] = 1.0f; }

/* where an object is drawn: its matrix, and on top of it what SetRenderOffset gave it (the things put away on a hero's back) or a service that
   shakes, wobbles or jostles it (Xbox +0x20 x +0x60) */
static void drawn_matrix(const Obj *o, float m[16])
{
    static const float one[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    const float *f = &o->offset_matrix[0][0];
    if (f[15] == 0.0f) { memcpy(m, o->matrix, 16 * sizeof *m); return; }      /* (never set: not a matrix - as the object's own) */
    for (int i = 0; i < 16; i++) if (f[i] != one[i]) {
        const float *a = &o->matrix[0][0];
        for (int r = 0; r < 16; r += 4) for (int c = 0; c < 4; c++)
            m[r + c] = f[r] * a[c] + f[r + 1] * a[4 + c] + f[r + 2] * a[8 + c] + f[r + 3] * a[12 + c];
        return;
    }
    memcpy(m, o->matrix, 16 * sizeof *m);
}

static int prop_hook(void *ctx, int k, float model[16], float whole[3])
{
    (void)ctx;
    Obj *o = V.prop_obj ? V.prop_obj[k] : NULL;
    no_ground();
    if (!o) return 1;
    if (is_prop(o)) prop_light((const Prop *)o, whole);
    if ((o->flags100 & 2u) || !(is_prop(o) ? prop_seen(o) : (o->flags102 & 2u) != 0)) { V.props_hidden++; return 0; }
    if (is_prop(o) && !prop_whole((const Prop *)o)) return 0;
    if (V.prop_follow[k]) drawn_matrix(o, model);
    /* a world drawn through its portals: the prop with the part of the level it stands in (the Xbox draws the objects with
       the nodes they are registered in) - not one in a sector the walk did not reach, or outside the openings it was seen
       through (16ROHAN2: the barn's roof pieces over the hill) */
    if (world_gl_view_sector >= 0 && V.prop_sector) {
        const float *at = model + 12;
        float *was = V.prop_sector_at[k];
        if (V.prop_sector[k] == -2 || fabsf(at[0] - was[0]) + fabsf(at[1] - was[1]) + fabsf(at[2] - was[2]) > 0.5f) {
            const float p[4] = { at[0], at[1], at[2] + 0.5f, 1.0f };
            V.prop_sector[k] = camera_floor_sector_at(p);
            memcpy(was, at, sizeof V.prop_sector_at[k]);
        }
        float r = V.pgl.radius[V.props.placed[k].prop];
        const float mn[3] = { at[0] - r, at[1] - r, at[2] - r }, mx[3] = { at[0] + r, at[1] + r, at[2] + r };
        if (!world_portal_box_seen(V.prop_sector[k], mn, mx)) return 0;
    }
    return 1;
}

static void props_link(void)
{
    int n = V.props.placed_count;
    V.prop_obj = calloc((size_t)(n > 0 ? n : 1), sizeof *V.prop_obj);
    V.prop_follow = calloc((size_t)(n > 0 ? n : 1), 1);
    V.prop_sector = malloc(sizeof *V.prop_sector * (size_t)(n > 0 ? n : 1));
    V.prop_sector_at = calloc((size_t)(n > 0 ? n : 1), sizeof *V.prop_sector_at);
    for (int k = 0; k < n; k++) V.prop_sector[k] = -2;
    for (int k = 0; k < n; k++) {
        const XbPlaced *pl = &V.props.placed[k];
        Obj *o = pl->name[0] ? get_obj(pl->name) : NULL;
        if (!o) continue;
        V.prop_obj[k] = o;
        V.props_matched++;
        float m[16], d = 0;
        xbprops_model_matrix(pl, m);
        const float *om = &o->matrix[0][0];
        for (int i = 0; i < 16; i++) d = fmaxf(d, fabsf(m[i] - om[i]));
        /* (a prop always: the level's opening cinematic may have moved it before this - 16ROHAN2's carts, thrown by the blast) */
        if (d < 0.01f || is_prop(o)) { V.prop_follow[k] = 1; V.props_follow++; }
    }
    V.pgl.placed_hook = prop_hook;
    V.props_hidden = 0;
}

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static Look *look_get(uint32_t mh, uint32_t sh, uint32_t th, const char *name);
static Look *look_for(const Obj *o);
static int is_guest(const Look *L);
static int guest_idx(const Obj *o, const Look *L);
/* the players' heroes: the first, the second ... (NULL: none), and which of them an object is (-1: none) */
static Obj *hero_n(int gi) { return gi ? (gi <= second_count ? second_heroes[gi - 1] : NULL) : world.player; }
static int hero_gi(const Obj *o) { return !o ? -1 : o == world.player ? 0 : second_slot(o) ? second_slot(o) : -1; }
static void prepare_char(Obj *o, void *ctx);
static void prepare_weapon(Obj *o, void *ctx);
static void prepare_cinematic(Obj *o, void *ctx);
static void cine_connect(void);
static void cine_reset(void);
static void death_picture_end(void);
static void prepare_prop(Obj *o, void *ctx);
static void add_texture(uint32_t hash);
static void prepare_projectiles(void);
static void draw_mirrored(void *ctx, const float vp[16]);
static void water_mirrored(void *ctx);
static float look_reach(const float from[3], const float to[3]);
static void water_droplet(float x, float y, float size);
static int nchar_slot;
int level_view_trace;
int level_view_haze = 1;
#define TRACE(...) do { load_mark(__VA_ARGS__); if (level_view_trace) plat_log(PLAT_LOG_INFO, "level view step: " __VA_ARGS__); } while (0)

int level_view_loaded(void) { return V.live; }
LevelViewStats level_view_stats(void) { return V.st; }

int level_view_load(const uint8_t *bundle, size_t size, const char *file)
{
    memset(&V, 0, sizeof V);
    V.buf = bundle;
    V.size = size;
    TRACE("world read %s", file);
    if (xbworld_load_bundle(&V.world, bundle, size) != 0) {
        plat_log(PLAT_LOG_ERROR, "level view: no Xbox world in %s", file);
        return -1;
    }
    while (glGetError() != GL_NO_ERROR) {}
    world_gl_cloud_far = world_gl_mission_far(file);
    TRACE("world upload (%d textures)", V.world.textures);
    if (world_gl_init(&V.gl, &V.world) != 0) {
        plat_log(PLAT_LOG_ERROR, "level view: the world renderer did not start for %s", file);
        xbworld_free(&V.world);
        return -1;
    }
    V.have_world = 1;
    V.live = 1;
    ground_light_level(&V.world);
    cine_connect();
    V.gl.before_blended = draw_mirrored;
    V.gl.reflect = water_mirrored;
    V.gl.water_after = 1;
    level_look_reach = look_reach;
    w2w_hooks.droplet = water_droplet;
    level_state_sectors(&V.gl);     /* (level_start filled the game's sector table) */
    V.diag = sqrtf((V.world.max[0] - V.world.min[0]) * (V.world.max[0] - V.world.min[0]) +
                   (V.world.max[1] - V.world.min[1]) * (V.world.max[1] - V.world.min[1]));
    TRACE("props");
    if (xbprops_load_bundle(&V.props, bundle, size) == 0) {
        if (props_gl_init(&V.pgl, &V.props, &V.world) == 0) {
            V.gl.after_level = (void (*)(void *, const float *))props_gl_draw;
            V.gl.after_ctx = &V.pgl;
            V.have_props = 1;
            props_link();
        } else xbprops_free(&V.props);
    }
    TRACE("weather");
    V.have_wx = level_state_weather_init(&V.wx, &V.world, 45.0f) == 0;
    world_gl_decal_textures(&V.gl, bundle, size);
    TRACE("characters");
    V.have_chars = xbchars_load_bundle(&V.chars, bundle, size) == 0;
    V.have_sh = V.have_chars && shadow_gl_init(&V.sh) == 0;
    TRACE("particles");
    V.have_pd = pfxdraw_gl_load_level(&V.pd, bundle, size) == 0;
    /* the level's HUD textures and its font 4 (the start-up bundle's pictures were freed when the
       level was chosen: they share names with the level's) */
    TRACE("weapon textures");
    if (V.have_props) world_foreach(1u << OBJT_PROP2, prepare_weapon, NULL);
    for (int t = 0; t < PROJ_TYPES; t++) { V.proj_model[t] = -1; V.proj_tex[t] = -1; }
    if (V.have_props) prepare_projectiles();
    if (V.have_props) {
        world_foreach(1u << OBJT_PROP | 1u << OBJT_SIEGE_LADDER, prepare_prop, NULL);
        for (int t = 0; t < PICKUP_TYPES; t++) add_texture(pickup_look[t][1]);
    }
    TRACE("character models");
    world_foreach(0x80000Eu | 1u << OBJT_FLOCKER, prepare_char, NULL);
    world_foreach(1u << OBJT_CINEMATIC, prepare_cinematic, NULL);
    int crowd_n = 0;
    for (int i = 0; i < crowd_manager.count; i++) {   /* the crowds' looks (crowds.c's groups) */
        const CrowdGroup *g = &crowd_manager.group[i];
        look_get(g->mesh_hash, g->set_hash, g->texture_hash, "crowd");
        crowd_n += g->count;
    }
    if (crowd_manager.count)
        plat_log(PLAT_LOG_INFO, "level view: %d crowd groups, %d instanced characters", crowd_manager.count, crowd_n);
    float grown = 1.0f;
    for (int gi = 0; gi < 4; gi++) {
        Obj *h = hero_n(gi);
        const char *name = gi ? (guest_forced[gi] ? guest_forced[gi] : gi >= 2 && guest_forced[gi - 2] ? guest_forced[gi - 2] : getenv("LOTR_GUEST2") ? getenv("LOTR_GUEST2") : guest_chosen()) : guest_chosen();   /* (the second: his own, or as the first; LOTR_GUEST2: tests) */
        if (!h || !h->anim_ctl || !h->anim_ctl->fig) continue;
        if (gi && guest_is_hero(name) == gcfg_hero()) name = "";      /* (the level's own hero: as he is) */
        Look *L = look_for(h);
        Guest *G = &V.gst[gi];
        if (L && guest_load_as(G, name, &V.world, L->cg.set, h->anim_ctl->fig->set) == 0) {
            V.guest_shot[gi] = guest_forced[gi] || (gi && getenv("LOTR_GUEST2")) || guest_forced[0] ? guest_shot(name) : heroes_shot(heroes_playing());
            if (gi) plat_log(PLAT_LOG_INFO, "level view: hero %d is drawn as %s", gi + 1, name);
            V.hero_look = L;
            weapon_trail_drawn = guest_held;
            for (int i = 0; i < 2; i++) V.hero_hand[i] = cast_point_bone(h->anim_ctl->fig->set, i);
            const struct AnimController *ac = h->anim_ctl;
            for (int i = 0; i < ac->nattach && !V.hero_sword; i++)
                if (ac->attach[i].bone == V.hero_hand[0] && ac->attach[i].obj->record)
                    V.hero_sword = rd32(ac->attach[i].obj->record + 8 + rd32(ac->attach[i].obj->record + 4) + 0x18);
            if (G->c.have_props && V.have_props)
                for (int k = 0; k < 3; k++) {
                    G->c.pgl.sun_col[k] = V.pgl.sun_col[k]; G->c.pgl.sun_dir[k] = V.pgl.sun_dir[k]; G->c.pgl.ambient[k] = V.pgl.ambient[k];
                }
            if (G->size > grown) grown = G->size;
        }
    }
    if (grown > 1.0f)                                   /* (the two share a look: the bigger one's room) */
        for (int k = 0; k < V.nlook; k++)
            if (is_guest(&V.look[k])) { V.look[k].radius *= grown; V.look[k].centre_z *= grown; }
    TRACE("HUD");
    int got = hud_gl_load(bundle, size);
    load_mark("(view done)");
    if (V.have_props)
        plat_log(PLAT_LOG_INFO, "level view: placed props: %d of %d are game objects, %d of them follow the game's "
                 "matrix", V.props_matched, V.props.placed_count, V.props_follow);
    plat_log(PLAT_LOG_INFO, "level view: %s: %d batches, %d placed props, weather %s, %d character models, "
             "particles %s, %d HUD textures / fonts; uploaded in %.2f s, GL error 0x%x", file, V.world.batch_count,
             V.have_props ? V.props.placed_count : 0, V.have_wx ? (V.wx.sim.snow ? "snow" : "rain") : "none",
             V.have_chars ? V.chars.models : 0, V.have_pd ? "on" : "off", got, V.gl.upload_s, (unsigned)glGetError());
    return 0;
}

void level_view_free(void)
{
    char_follow_reset();
    if (!V.live) return;
    nchar_slot = 0;
    for (int k = 0; k < V.nlook; k++) if (V.look[k].ok) char_gl_free(&V.look[k].cg);
    for (int gi = 0; gi < 4; gi++) guest_free(&V.gst[gi]);
    V.hero_look = NULL;
    if (V.have_sh) shadow_gl_free(&V.sh);
    if (V.have_chars) xbchars_free(&V.chars);
    if (V.have_pd) pfxdraw_gl_free(&V.pd);
    for (int k = 0; k < XBPROPS_GLOWS; k++) if (V.glow_tex[k]) gfx_gl_texture_free(V.glow_tex[k]);
    if (V.have_wx) weather_gl_free(&V.wx);
    if (V.have_props) { props_gl_free(&V.pgl); xbprops_free(&V.props); }
    free(V.prop_obj);
    free(V.prop_follow);
    free(V.prop_sector); free(V.prop_sector_at);
    V.prop_sector = NULL; V.prop_sector_at = NULL;
    ground_light_level(NULL);
    if (V.have_world) { world_gl_free(&V.gl); xbworld_free(&V.world); }
    light_gl_count = 0;
    cine_reset();
    death_picture_end();
    memset(&V, 0, sizeof V);
}

/* ---- the characters --------------------------------------------------------------------- */

/* the look of a model and animation set (the names' hashes) with the model's own texture (th 0)
   or the tag-300 texture th; `name` for the log */
static Look *look_get(uint32_t mh, uint32_t sh, uint32_t th, const char *name)
{
    if (!V.have_chars) return NULL;
    for (int k = 0; k < V.nlook; k++)
        if (V.look[k].model_hash == mh && V.look[k].set_hash == sh && V.look[k].tex_hash == th) return V.look[k].ok ? &V.look[k] : NULL;
    if (V.nlook >= VIEW_LOOKS) return NULL;
    Look *L = &V.look[V.nlook++];
    memset(L, 0, sizeof *L);
    L->model_hash = mh;
    L->set_hash = sh;
    L->tex_hash = th;
    int m = -1, s = -1;
    for (int i = 0; i < V.chars.models; i++) if (V.chars.model[i].hash == mh) { m = i; break; }
    for (int i = 0; i < V.chars.sets; i++) if (V.chars.set[i].hash == sh) { s = i; break; }
    TRACE("character model %d for %s", m, name);
    if (m < 0 || char_gl_init(&L->cg, &V.chars, m, V.buf, V.size) != 0) {
        plat_log(PLAT_LOG_WARN, "level view: %s: no model %08x in the bundle (not drawn)", name, mh);
        return NULL;
    }
    if (s >= 0 && L->cg.set != &V.chars.set[s]) {   /* the set the object's record names */
        /* (the bone matrices were sized for the model's own set, if it has one) */
        const XbAnimSet *was = L->cg.set;
        L->cg.set = &V.chars.set[s];
        if (!was || was->bones < L->cg.set->bones) {
            free(L->cg.skin);
            L->cg.skin = calloc((size_t)L->cg.set->bones, sizeof *L->cg.skin);
            if (!L->cg.skin) L->cg.set = NULL;
        }
    }
    if (th) char_gl_texture(&L->cg, V.buf, V.size, th);
    char_gl_level_light(&L->cg, &V.world);
    L->ok = L->cg.set != NULL;
    if (L->ok) {   /* a sphere round the bind pose's bones (feet at the origin), for the view test */
        const XbAnimSet *S = L->cg.set;
        float z0 = 1e30f, z1 = -1e30f, r = 0;
        for (int b = 0; b < S->bones; b++) {
            const float *p = &S->bind[b][12];
            if (p[2] < z0) z0 = p[2];
            if (p[2] > z1) z1 = p[2];
        }
        L->centre_z = S->bones ? (z0 + z1) * 0.5f : 3.5f;
        for (int b = 0; b < S->bones; b++) {
            const float *p = &S->bind[b][12];
            float dz = p[2] - L->centre_z, d = sqrtf(p[0] * p[0] + p[1] * p[1] + dz * dz);
            if (d > r) r = d;
        }
        L->radius = r + 3.0f;   /* (arms swing out, weapons, the mesh round the bones) */
    }
    if (!L->ok) { char_gl_free(&L->cg); plat_log(PLAT_LOG_WARN, "level view: %s: no animation set", name); }
    return L->ok ? L : NULL;
}

static Look *look_for(const Obj *o)
{
    if (!o->record) return NULL;
    const uint8_t *d = o->record + 8 + rd32(o->record + 4);
    Look *L = look_get(rd32(d + 0x1c), rd32(d + 0x20), o->type == OBJT_BARD_ACTOR ? rd32(d + 0x24) : 0, o->name ? o->name : "?");
    if (L && rd32(d + 0x2c) && !L->cg.shimmer_tex && !L->no_shimmer)     /* (only Frodo has one) */
        L->no_shimmer = char_gl_shimmer(&L->cg, V.buf, V.size, rd32(d + 0x2c)) != 0;
    return L;
}

/* every character's model made at the level's start: all the uploads happen while it loads */
static void prepare_char(Obj *o, void *ctx)
{
    (void)ctx;
    if (o->anim_ctl && o->anim_ctl->fig) look_for(o);
}

typedef struct { const float *vp, *fwd; int sh; float plane[6][4]; int mirror; } DrawCtx;

/* the view's six planes from the view-projection (column-major), inside where a.p + d >= 0 */
static void view_planes(DrawCtx *c)
{
    const float *m = c->vp;
    for (int i = 0; i < 6; i++) {
        int row = i / 2;
        float s = (i & 1) ? -1.0f : 1.0f;
        for (int k = 0; k < 4; k++) c->plane[i][k] = m[k * 4 + 3] + s * m[k * 4 + row];
        float l = sqrtf(c->plane[i][0] * c->plane[i][0] + c->plane[i][1] * c->plane[i][1] + c->plane[i][2] * c->plane[i][2]);
        if (l > 0) for (int k = 0; k < 4; k++) c->plane[i][k] /= l;
    }
}

static int sphere_seen(const DrawCtx *c, float x, float y, float z, float r)
{
    for (int i = 0; i < 6; i++)
        if (c->plane[i][0] * x + c->plane[i][1] * y + c->plane[i][2] * z + c->plane[i][3] < -r) return 0;
    return 1;
}

/* the weapons (ClProp objects of record type 0x16 "weaponObj"): not among the level file's
   placed props - each is drawn from the game's object, its model (the record's +0x18, a tag-200
   asset) with its texture (+0x28) at the object's matrix, so it goes where the game puts it (a
   hand - AttachToBone, moved with the bone each frame by draw_char - or the ground) */
/* a weapon's texture uploaded at the level's start (not one of the placed props') */
static int weapon_texture(const Obj *o)
{
    const uint8_t *d = o->record + 8 + rd32(o->record + 4);
    uint32_t th = rd32(d + 0x28);
    for (int i = 0; th && i < V.props.texture_count; i++) if (V.props.texture_hash[i] == th) return i;
    return -1;
}
/* where it shines (the record's +0x2c): the heroes' swords, axe, bow and knives have one */
static int weapon_gloss(const Obj *o)
{
    uint32_t th = rd32(o->record + 8 + rd32(o->record + 4) + 0x2c);
    for (int i = 0; th && i < V.props.texture_count; i++) if (V.props.texture_hash[i] == th) return i;
    return -1;
}
static int prop_index(uint32_t hash)
{
    for (int i = 0; hash && i < V.props.prop_count; i++) if (V.props.props[i].hash == hash) return i;
    return -1;
}
static int texture_index(uint32_t hash)
{
    for (int i = 0; hash && i < V.props.texture_count; i++) if (V.props.texture_hash[i] == hash) return i;
    return -1;
}
static void add_texture(uint32_t hash)
{
    int t = texture_index(hash);
    if (t >= 0) props_gl_add_texture(&V.pgl, t);
}

/* what props, ladders and pickups may be drawn with later: their textures, the models of the animated ones */
static void prepare_prop(Obj *o, void *ctx)
{
    (void)ctx;
    if (!o->record) return;
    const uint8_t *d = o->record + 8 + rd32(o->record + 4);
    if (o->type == OBJT_SIEGE_LADDER) { add_texture(o->spawner ? o->spawner->texture_hash : 0); return; }
    if (!is_prop(o)) return;
    add_texture(rd32(d + 0x28));
    for (int i = 0; i < 4; i++) add_texture(rd32(d + 0x40 + 8 * i));
    if (((Prop *)o)->ctl) look_get(rd32(d + 0x20), rd32(d + 0x24), rd32(d + 0x28), o->name ? o->name : "prop");
}

/* the models and textures of whom and what a cinematic brings itself, made while the level loads */
static void prepare_cinematic(Obj *o, void *ctx)
{
    (void)ctx;
    const CineObj *co = cine_obj_of(o);
    if (!co || !co->cine.brx) return;
    const uint8_t *brx = co->cine.brx, *end = brx + rd32(brx + 8), *p = brx + rd32(brx + 0xc);
    BardSlot s;                                 /* (bard_asset's table) */
    s.assets = co->cine.assets;
    s.asset_count = co->cine.asset_count;
    while (p + 4 <= end) {
        unsigned sz = p[0] | p[1] << 8, op = p[2] | p[3] << 8;
        if (op == 0x100 || sz < 4) break;
        if (op == 0x300 || (op == 0x311 && sz == 0x48 && rd32(p + 0x20))) {
            uint32_t mh = bard_asset(&s, rd32(p + 4)), sh = bard_asset(&s, rd32(p + 8)), th = bard_asset(&s, rd32(p + 12));
            if (mh && sh) look_get(mh, sh, th, "cinematic");
        } else if (op == 0x309) add_texture(bard_asset(&s, rd32(p + 12)));
        else if (op == 0x500) add_texture(bard_asset(&s, rd32(p + 8)));
        p += sz;
    }
}

/* a prop that is not whole (0x905d0) */
static void draw_prop_state(Obj *o, void *ctx)
{
    const DrawCtx *c = ctx;
    if (!o->record || !is_prop(o) || (o->flags100 & 2u) || !prop_seen(o)) return;
    Prop *p = (Prop *)o;
    const uint8_t *d = o->record + 8 + rd32(o->record + 4);
    float at[16];
    drawn_matrix(o, at);
    if (prop_whole(p)) {                        /* (the level's own are drawn with the scenery; here a cinematic's) */
        int m = o->type == OBJT_BARD_PROP ? prop_index(rd32(d + 0x18)) : -1;
        float white[4] = { 1, 1, 1, 1 };
        prop_light(p, white);
        props_gl_attached = o->parent != NULL;
        if (m >= 0 && sphere_seen(c, o->matrix[3][0], o->matrix[3][1], o->matrix[3][2], V.pgl.radius[m]))
            props_gl_draw_one(&V.pgl, m, texture_index(rd32(d + 0x28)), at, white, c->vp);
        props_gl_attached = 0;
        no_ground();
        return;
    }
    float seen[4] = { 1, 1, 1, p->alpha < 0 ? 0 : p->alpha > 1 ? 1 : p->alpha };
    if (seen[3] <= 0.0f) return;
    prop_light(p, seen);
    if (prop_damage_state(p) == 0) {            /* damaged: this stage's model with this stage's texture (-1, the first scratches: still its own) */
        int m = prop_index(rd32(p->mesh_stage < 0 ? d + 0x18 : d + 0x34 + 4 * p->mesh_stage));
        int t = p->tex_stage < 0 ? -1 : texture_index(rd32(d + 0x40 + 8 * p->tex_stage));
        if (m >= 0 && sphere_seen(c, o->matrix[3][0], o->matrix[3][1], o->matrix[3][2], V.pgl.radius[m]))
            props_gl_draw_one(&V.pgl, m, t >= 0 ? t : texture_index(rd32(d + 0x28)), at, seen, c->vp);
    } else if (p->ctl) {                        /* its animation: a gate that gives way, a door that swings */
        Look *L = p->ctl->fig ? look_get(rd32(d + 0x20), rd32(d + 0x24), rd32(d + 0x28), o->name ? o->name : "prop") : NULL;
        if (!L) { no_ground(); return; }
        CharPose q = char_pose_now(p->ctl->fig, L->cg.set);
        float model[16];
        anim_ctl_draw_matrix(p->ctl);
        memcpy(model, p->ctl->matrix, sizeof model);
        char_gl_view(&L->cg, c->fwd);
        for (int k = 0; k < 3; k++) char_gl_tint[k] = p->tint[k] * seen[k];
        char_gl_draw_many(&L->cg, q.a, q.ta, q.b, q.tb, q.w, c->vp, (const float (*)[16])model, 1);
        char_gl_tint[0] = char_gl_tint[1] = char_gl_tint[2] = 1.0f;
    } else if (p->destroyed_data && p->piece_matrix) {
        int m = prop_index(rd32(d + 0x1c)), t = texture_index(rd32(d + 0x28));
        for (int i = 0; m >= 0 && i < static_prop_parts(p->destroyed_data); i++) {
            float w[4][4];
            pfx_mat_mul((const float (*)[4])p->piece_matrix[i], (const float (*)[4])o->matrix, w);
            if (sphere_seen(c, w[3][0], w[3][1], w[3][2], V.pgl.radius[m]))
                props_gl_draw_part(&V.pgl, m, i, t, (const float *)w, seen, c->vp);
        }
    }
    no_ground();
    V.st.props_broken++;
}

/* Helm's Deep's ladders (0x925b0) */
static void draw_ladders(const DrawCtx *c)
{
    SiegeLadderView v[16];
    int n = siege_ladder_views(v, 16);
    for (int i = 0; i < n; i++) {
        int m = prop_index(v[i].prop_hash);
        if (m < 0 || !sphere_seen(c, v[i].matrix[12], v[i].matrix[13], v[i].matrix[14], V.pgl.radius[m])) continue;
        const float seen[4] = { 1, 1, 1, v[i].alpha < 0 ? 0 : v[i].alpha > 1 ? 1 : v[i].alpha };
        if (seen[3] <= 0.0f) continue;
        for (int k = 0; k < 3; k++) props_gl_ground[k] = v[i].tint[k];
        props_gl_draw_one(&V.pgl, m, texture_index(v[i].texture_hash), v[i].matrix, seen, c->vp);
        no_ground();
        V.st.ladders++;
    }
}

/* what lies about to be picked up (0x8f750) */
static void draw_pickup(Obj *o, void *ctx)
{
    const DrawCtx *c = ctx;
    const PickupObj *p = (const PickupObj *)o;
    if (o->cls != &pickup_class || !(p->flags & 2) || (p->flags & 1) || !(o->flags102 & 2u) || !p->static_data) return;
    if (p->type < 0 || p->type >= PICKUP_TYPES) return;
    int m = prop_index(pickup_look[p->type][0]);
    if (m < 0 || !sphere_seen(c, o->matrix[3][0], o->matrix[3][1], o->matrix[3][2], V.pgl.radius[m])) return;
    static const float white[4] = { 1, 1, 1, 1 };
    float at[16];
    drawn_matrix(o, at);
    props_gl_draw_one(&V.pgl, m, texture_index(pickup_look[p->type][1]), at, white, c->vp);
    V.st.pickups += !c->mirror;
}

static void prepare_weapon(Obj *o, void *ctx)
{
    (void)ctx;
    if (!o->record) return;
    props_gl_add_texture(&V.pgl, weapon_texture(o));
    if (weapon_gloss(o) >= 0) { props_gl_add_texture(&V.pgl, weapon_gloss(o)); props_gl_gloss_ready(&V.pgl); }
}

/* the projectiles' looks: ClProjectileManager's asset tables (filled from the level's projectile
   records, CreateProjectile 0xf4800; the port keeps the hashes): per type a tag-200 model (the
   first table) with a tag-300 texture (the last) - the arrows, axes, spears and rocks, drawn as
   the weapons are */
static void prepare_projectiles(void)
{
    for (int t = 0; t < PROJ_TYPES; t++) {
        uint32_t mh = (uint32_t)proj_manager.asset[0][t], th = (uint32_t)proj_manager.asset[3][t];
        V.proj_model[t] = V.proj_tex[t] = -1;
        for (int k = 0; mh && k < V.props.prop_count; k++) if (V.props.props[k].hash == mh) { V.proj_model[t] = k; break; }
        for (int k = 0; th && k < V.props.texture_count; k++) if (V.props.texture_hash[k] == th) { V.proj_tex[t] = k; break; }
        if (V.proj_tex[t] >= 0) props_gl_add_texture(&V.pgl, V.proj_tex[t]);
    }
}

/* the cheat "small enemies" (the figure's +0x53c, 0x2ed06, 0x25fe0): they, what they hold and who rides on them are drawn half
   as big about the feet of the one who stands on the ground; nothing else changes */
static void half_size(const Obj *o, float m[16])
{
    if (!cheat_mini_enemies) return;
    const Obj *r = o->type == OBJT_ACTOR3 ? o : NULL;
    for (const Obj *p = o->parent; p; p = p->parent) if (p->type == OBJT_ACTOR3) r = p;
    if (!r) return;
    for (int k = 0; k < 12; k++) m[k] *= 0.5f;
    if (r != o) for (int k = 0; k < 3; k++) m[12 + k] = r->matrix[3][k] + 0.5f * (m[12 + k] - r->matrix[3][k]);
}

/* the flying, falling and stuck projectiles (the manager's active list): in flight the model
   matrix the flight works out (+0x4e0: pitched along the path, turned to the heading; the rocks
   spin) at the position; once down, the model along tail -> tip */
/* an extra hero's bolt (Gandalf's, Sauron's): no arrow flies; as it leaves, a line of the game's blue glow (effect 0x135, as the
   mod has it) from where it left towards where it was aimed */
#define STONE_TYPE 10
#define BOLT_EFFECT 0x135
#define BOLT_STEP 4.0f
#define BOLT_MOST 15
#define BOLT_SECONDS 0.6f
static uint8_t bolt_known[PROJ_POOL];
static int hero_shot(const ProjectileObj *p)
{
    const Obj *by = p->obj.parent;
    const int gi = hero_gi(by);
    return gi >= 0 && V.gst[gi].on ? V.guest_shot[gi] : 0;
}
/* Sauron's is red: his glows get emitter settings of their own, the effect's with red and blue changed over (the colours a
   particle starts and ends with: the settings' first eight bytes, r g b a twice) */
#define BOLT_SETTINGS (0x30 + 4 * 64)
static void bolt_red(int32_t h)
{
    static uint8_t red[PFX_SLOTS][BOLT_SETTINGS];
    static const uint8_t *from[PFX_SLOTS];
    PfxElem *el = h ? pfx_get_element(h) : NULL;
    PfxObj *e = el ? el->obj : NULL;
    if (!e) return;
    for (int k = 0; k < PFX_SLOTS; k++) {
        PfxPattern *pt = e->system.pattern[k];
        if (!pt || !pt->settings || pt->settings == red[k]) continue;
        size_t n = 0x30 + 4 * (size_t)(pfx_u32(pt->settings, 0x28) & 0xff);
        if (n > BOLT_SETTINGS) continue;
        if (from[k] != pt->settings) {
            from[k] = pt->settings;
            memcpy(red[k], pt->settings, n);
            for (int c = 0; c < 8; c += 4) {
                uint8_t r = red[k][c], b = red[k][c + 2];
                red[k][c] = b > r ? b : r;
                red[k][c + 1] /= 4;
                red[k][c + 2] = (uint8_t)((b < r ? b : r) / 4);
            }
        }
        pt->settings = red[k];
    }
}
static void bolt_begin(const ProjectileObj *p)
{
    float d[4] = { p->vel[0], p->vel[1], p->vel[2], 0 };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-4f || !proj_hooks.particle_gen) return;
    for (int i = 0; i < 3; i++) d[i] /= l;
    float reach = p->range > 1.0f && p->range < BOLT_STEP * BOLT_MOST ? p->range : BOLT_STEP * BOLT_MOST;
    if (p->target_actor) {
        float t[3] = { p->target[0] - p->start[0], p->target[1] - p->start[1], p->target[2] - p->start[2] };
        float tl = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (tl > 1.0f && tl < reach) { reach = tl; for (int i = 0; i < 3; i++) d[i] = t[i] / tl; }
    }
    for (float at = 1.0f; at <= reach; at += BOLT_STEP) {
        float q[4] = { p->start[0] + d[0] * at, p->start[1] + d[1] * at, p->start[2] + d[2] * at, 1 };
        int32_t h = proj_hooks.particle_gen(BOLT_EFFECT, q, d, BOLT_SECONDS);
        if (heroes_playing() == 6) bolt_red(h);
    }
}

static void draw_projectiles(const DrawCtx *c)
{
    uint8_t now[PROJ_POOL] = { 0 };
    for (int k = 0; k < proj_manager.nactive; k++) {
        int ei = proj_manager.active[k];
        if (ei < 0 || ei >= PROJ_POOL) continue;
        const ProjectileObj *p = proj_manager.elem[ei].obj;
        if (!p || hero_shot(p) != 1) continue;
        now[ei] = 1;
        if (!bolt_known[ei] && p->state == PROJ_LAUNCHED && !c->mirror) bolt_begin(p);
    }
    if (!c->mirror) memcpy(bolt_known, now, sizeof now);
    for (int k = 0; k < proj_manager.nactive; k++) {
        int ei = proj_manager.active[k];
        if (ei < 0 || ei >= PROJ_POOL) continue;
        const ProjectileObj *p = proj_manager.elem[ei].obj;
        if (!p || p->type < 0 || p->type >= PROJ_TYPES || V.proj_model[p->type] < 0 || p->alpha <= 0.0f) continue;
        const int shot = hero_shot(p);
        if (shot == 1) continue;
        /* (a stone thrower's: the level's thrown rock, type 10, where his arrow is; in a body nothing shows) */
        const int look = shot == 2 && V.proj_model[STONE_TYPE] >= 0 ? STONE_TYPE : p->type;
        if (look != p->type && p->state == PROJ_STUCK) continue;
        float m[16];
        if (p->state == PROJ_STUCK) {       /* in a body: moved with its bone (proj_stick.c) */
            const Obj *by = p->obj.parent;
            if (by && (!(by->flags102 & 2u) || (by->flags100 & 2u) || by->in_pool || !(by->flags101 & 0x10u))) continue;
            memcpy(m, p->obj.matrix, sizeof m);
            half_size(&p->obj, m);
        } else if (p->state == PROJ_LAUNCHED) {
            memcpy(m, p->orient, sizeof m);
            m[12] += p->pos[0]; m[13] += p->pos[1]; m[14] += p->pos[2];
        } else {
            float x[3] = { p->tip[0] - p->pos[0], p->tip[1] - p->pos[1], p->tip[2] - p->pos[2] };
            float l = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
            if (l < 1e-5f) continue;
            for (int i = 0; i < 3; i++) x[i] /= l;
            float up[3] = { 0, 0, 1 };
            if (fabsf(x[2]) > 0.95f) { up[1] = 1; up[2] = 0; }
            float y[3] = { up[1] * x[2] - up[2] * x[1], up[2] * x[0] - up[0] * x[2], up[0] * x[1] - up[1] * x[0] };
            float ly = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
            for (int i = 0; i < 3; i++) y[i] /= ly;
            float z[3] = { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] };
            float r[16] = { x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0, p->pos[0], p->pos[1], p->pos[2], 1 };
            memcpy(m, r, sizeof m);
        }
        if (!sphere_seen(c, m[12], m[13], m[14], p->length + 2.0f)) continue;
        const float seen[4] = { 1, 1, 1, p->alpha < 1.0f ? p->alpha : 1.0f };   /* (fading at its end) */
        props_gl_draw_one(&V.pgl, V.proj_model[look], V.proj_tex[look], m, seen, c->vp);
        V.st.projectiles++;
        V.st.stuck += p->state == PROJ_STUCK;
    }
}

/* the instanced crowds (ClInstancedAnimationManager, src/game/world/crowds.c): per group one
   pose - its figure's - drawn at every instance's matrix in the view (the Xbox's render 0x8dac0
   tests each instance's box against the view, its 0x50fc0 draws the group's figure once per
   instance). Lit as the other characters (the tint from the ground under each instance,
   modulationColor: ground_light.c); no shadow volumes (the Xbox's
   instanced list has none). Not while SetInstancedCharactersEnabled has them off. */
#define CROWD_DRAW_MAX 64
static void draw_crowds(const DrawCtx *c)
{
    if (!instanced_characters_enabled) return;
    static float models[CROWD_DRAW_MAX][16];
    for (int i = 0; i < crowd_manager.count; i++) {
        const CrowdGroup *g = &crowd_manager.group[i];
        if (!g->ctl.fig) continue;
        Look *L = look_get(g->mesh_hash, g->set_hash, g->texture_hash, "crowd");
        if (!L) continue;
        int n = 0;
        float sum[3] = { 0, 0, 0 };
        for (const CrowdInstance *in = g->list; in && n < CROWD_DRAW_MAX; in = in->next) {
            const float *m = in->matrix;   /* rows with the position as row 3 = column-major */
            if (!sphere_seen(c, m[12], m[13], m[14] + L->centre_z, L->radius)) { V.st.crowd_culled++; continue; }
            for (int k = 0; k < 3; k++) sum[k] += in->color[k];
            memcpy(models[n++], m, sizeof models[0]);
        }
        if (!n) continue;
        for (int k = 0; k < 3; k++) char_gl_tint[k] = sum[k] / (float)n;     /* (the group's average: they are drawn in one go) */
        CharPose p = char_pose_now(g->ctl.fig, L->cg.set);
        char_gl_view(&L->cg, c->fwd);
        char_gl_draw_many(&L->cg, p.a, p.ta, p.b, p.tb, p.w, c->vp, (const float (*)[16])models, n);
        char_gl_tint[0] = char_gl_tint[1] = char_gl_tint[2] = 1.0f;
        V.st.crowd += n;
    }
}

/* The characters of the frame: gathered before the level is drawn (chars_start), their bone matrices
 * and shadow volumes worked out meanwhile by the other cores (jobs.h), drawn in the gathered order
 * (chars_draw). A character that hangs on another's bones or rides on an object takes its place from
 * what is drawn before it: it is worked out at its turn (late). */
typedef struct {
    Obj *o;
    Look *L;
    CharPose q;
    GuestPose own;                      /* (the guest's moves) */
    float model[16];
    float (*skin)[16], (*gskin)[16];    /* (gskin: the guest's, in the hero's place) */
    int cap, gcap, shadow, late, drawn;
    int gi;                             /* which guest is drawn for it: -1 none */
} CharSlot;
static CharSlot char_slot[JOBS_MAX];
static int nchar_slot;

/* (a cinematic brings the hero as a look of its own: his model and set with the scene's texture) */
static int is_guest(const Look *L)                  /* the hero's look, with a guest for either hero */
{
    return (V.gst[0].on || V.gst[1].on || V.gst[2].on || V.gst[3].on) && L && V.hero_look && L->model_hash == V.hero_look->model_hash && L->set_hash == V.hero_look->set_hash;
}
/* which guest is drawn for this object with this look: the second hero's for him, the first's for everybody else who looks like
   the hero (himself, a cinematic's copy of him); -1: none, drawn as it is */
static int guest_idx(const Obj *o, const Look *L)
{
    if (!is_guest(L)) return -1;
    const int gi = second_slot(o);
    return V.gst[gi].on ? gi : -1;
}
static const CharGL *slot_gl(const CharSlot *C) { return C->gi >= 0 ? &V.gst[C->gi].c.g : &C->L->cg; }
static const float (*slot_skin(const CharSlot *C))[16] { return (const float (*)[16])(C->gi >= 0 ? C->gskin : C->skin); }

/* its pose and the matrix it is drawn with; 0: out of the view */
static int slot_place(CharSlot *C, const DrawCtx *c)
{
    const Obj *o = C->o;
    const Look *L = C->L;
    /* out of the view: not posed or drawn - its shadow volume can still reach into the view, so a
       margin of the sphere's size again */
    if (!sphere_seen(c, o->matrix[3][0], o->matrix[3][1], o->matrix[3][2] + L->centre_z, L->radius * (c->sh ? 2.0f : 1.0f))) {
        V.st.chars_culled++;
        return 0;
    }
    C->q = char_pose_now(o->anim_ctl->fig, L->cg.set);
    if (C->gi >= 0) C->own = guest_step(&V.gst[C->gi], o->anim_ctl->fig, &C->q);
    anim_ctl_draw_matrix(o->anim_ctl);
    memcpy(C->model, o->anim_ctl->matrix, sizeof C->model);   /* rows with the position as row 3 = column-major */
    half_size(o, C->model);
    return 1;
}

static void slot_pose(CharSlot *C)
{
    /* (without the root bone's translation - the game has moved the object by it already) */
    xbanim_skin_blend(C->L->cg.set, C->q.a, C->q.ta, C->q.b, C->q.tb, C->q.w, C->skin);
    if (C->gi >= 0) guest_pose(&V.gst[C->gi], C->L->cg.set, &C->q, &C->own, (const float (*)[16])C->skin, C->gskin);
}
static void slot_shadow(CharSlot *C)
{
    if (C->shadow >= 0)
        shadow_gl_build(&V.sh, C->shadow, slot_gl(C)->model, slot_skin(C), slot_gl(C)->set->bones, C->model, C->L->cg.light_pos);
}

/* the running effects: those made in play and the level's own (its torches, fires, falling leaves: up to 98 in 16ROHAN2), of
   which only what is on the screen and in a sector that is on (0x8eb50 and the display list's walk) */
#define VIEW_SYSTEMS 192
typedef struct { PfxSystem **list; int n; } Systems;
static void level_system(Obj *o, void *ctx)
{
    Systems *s = ctx;
    PfxObj *p = pfx_level_of(o);
    if (p && s->n < VIEW_SYSTEMS && (o->flags102 & 2u) && (o->flags101 & 0xa0u) == 0xa0u) s->list[s->n++] = &p->system;
}
static int running_systems(PfxSystem **list)
{
    Systems s = { list, 0 };
    for (PfxElem *e = pfx_mgr.used.head; e && s.n < PFX_MGR_OBJS; e = e->next) if (e->obj) list[s.n++] = &e->obj->system;
    world_foreach(1u << OBJT_PARTICLE, level_system, &s);
    return s.n;
}

/* what the rain and the particles are worked out with (weather_job, pfx_job) */
static struct { float eye[3], fwd[3], right[3], up[3], vp[16], dt, pixel; PfxSystem *sys[VIEW_SYSTEMS]; int nsys; } view_job;
static void pfx_job(void *ctx, int i)
{
    (void)ctx; (void)i;
    pfxdraw_gl_collect(&V.pd, view_job.sys, view_job.nsys, view_job.vp, view_job.eye, view_job.right, view_job.up, view_job.fwd);
}

static void slot_job(void *ctx, int i)   /* (on any core) */
{
    if (i == nchar_slot + 1) { world_gl_water_work(&V.gl, V.t); return; }       /* the last pieces: the water, */
    if (i == nchar_slot) {               /* and the rain or snow */
        if (!V.have_wx) return;
        weather_gl_update(&V.wx, view_job.dt, view_job.eye, view_job.fwd);
        weather_gl_build(&V.wx, view_job.eye, view_job.right, view_job.up, view_job.pixel);
        return;
    }
    CharSlot *C = (CharSlot *)ctx + i;
    if (C->late) return;
    slot_pose(C);
    slot_shadow(C);
}

static void gather_char(Obj *o, void *ctx)
{
    const DrawCtx *c = ctx;
    /* not drawn: no figure, waiting in a spawner's pool, invisible (FlipInvisBit), not active
       (CEngineObj::SetActive's +0x101 bit 4: the game neither updates nor shows it) or not
       renderable (SetRenderable's +0x102 bit 1) */
    if (!o->anim_ctl || !o->anim_ctl->fig || o->in_pool || (o->flags100 & 2u) || !(o->flags101 & 0x10u) ||
        !(o->flags102 & 2u))
        return;
    Look *L = look_for(o);
    if (!L || nchar_slot >= JOBS_MAX - 2) { V.st.chars_skipped++; return; }
    CharSlot *C = &char_slot[nchar_slot];
    C->o = o;
    C->L = L;
    C->gi = guest_idx(o, L);
    C->drawn = 0;
    C->late = o->parent != NULL;
    for (int k = 0; k < nchar_slot && !C->late; k++) {
        const struct AnimController *ac = char_slot[k].o->anim_ctl;
        for (int a = 0; a < ac->nattach && a < ANIM_ATTACH_MAX; a++) if (ac->attach[a].obj == o) C->late = 1;
    }
    if (!C->late && !slot_place(C, c)) return;
    if (C->cap < L->cg.set->bones) {
        free(C->skin);
        C->skin = malloc((size_t)L->cg.set->bones * sizeof *C->skin);
        C->cap = C->skin ? L->cg.set->bones : 0;
        if (!C->skin) { V.st.chars_skipped++; return; }
    }
    if (C->gi >= 0 && C->gcap < V.gst[C->gi].c.c.set[0].bones) {
        free(C->gskin);
        C->gcap = V.gst[C->gi].c.c.set[0].bones;
        C->gskin = malloc((size_t)C->gcap * sizeof *C->gskin);
        if (!C->gskin) { C->gcap = 0; V.st.chars_skipped++; return; }
    }
    C->shadow = c->sh && !obj_shimmers(o) && o->faded < 0.3f ? shadow_gl_reserve(&V.sh, slot_gl(C)->model, c->vp) : -1;
    nchar_slot++;
}

static void chars_start(DrawCtx *c)
{
    nchar_slot = 0;
    world_foreach(0x80000Eu | 1u << OBJT_BARD_ACTOR | 1u << OBJT_FLOCKER, gather_char, c);   /* types 1, 2, 3, 0x17: heroes, enemies, allies; the cinematics' own */
    jobs_start(slot_job, char_slot, nchar_slot + 2);
}

/* what the hero has in his hands is drawn in the guest's. It stays where the hero has it for the game (the blows hit as ever, whoever
   is drawn) as long as he is played; what a cinematic's copy of him holds is really moved */
static void guest_hand(const CharSlot *C, int hand, float m[4][4])
{
    const Guest *G = &V.gst[C->gi];
    const XbAnimSet *S = &G->c.c.set[0];
    float g[4][4];
    pfx_mat_mul((const float (*)[4])S->bind[G->hand[hand]], (const float (*)[4])C->gskin[G->hand[hand]], g);
    pfx_mat_mul((const float (*)[4])g, (const float (*)[4])C->model, m);
}
static const float (*guest_held(const Obj *w))[4]
{
    for (int gi = 0; gi < 4; gi++) {
        const Obj *who = hero_n(gi);
        const struct AnimController *ac = V.gst[gi].on && V.guest_at[gi] && who ? who->anim_ctl : NULL;
        for (int i = 0; ac && i < ac->nattach && i < ANIM_ATTACH_MAX; i++)
            if (ac->attach[i].obj == w)
                for (int h = 0; h < 2; h++) if (ac->attach[i].bone == V.hero_hand[h] && V.gst[gi].hand[h] >= 0) return (const float (*)[4])V.guest_hold[gi][h];
    }
    return NULL;
}
static void guest_attachments(const CharSlot *C)
{
    const int gi = C->gi;
    if (hero_gi(C->o) >= 0) {
        V.guest_at[gi] = !C->o->script_controlled;
        for (int h = 0; h < 2; h++) if (V.gst[gi].hand[h] >= 0) guest_hand(C, h, V.guest_hold[gi][h]);
        if (V.guest_at[gi]) return;
    }
    struct AnimController *ac = C->o->anim_ctl;
    for (int i = 0; i < ac->nattach && i < ANIM_ATTACH_MAX; i++)
        for (int h = 0; h < 2; h++)
            if (ac->attach[i].bone == V.hero_hand[h] && V.gst[gi].hand[h] >= 0) {
                float m[4][4];
                guest_hand(C, h, m);
                anim_ctl_handle_attachment(ac, i, (const float *)m);
            }
}
/* his own sword, shield or staff in place of the hero's sword; 0: the hero's thing is drawn */
static int guest_weapon(const Obj *by, const Obj *o, uint32_t mesh, const float model[16], const float rgba[4], const float vp[16])
{
    int hand = -1;
    for (int i = 0; i < by->anim_ctl->nattach; i++) if (by->anim_ctl->attach[i].obj == o)
        hand = by->anim_ctl->attach[i].bone == V.hero_hand[0] ? 0 : by->anim_ctl->attach[i].bone == V.hero_hand[1] ? 1 : -1;
    if (hand < 0) return 1;                         /* (his sheath: the guest has none) */
    const int gi = second_slot(by);
    Guest *G = &V.gst[gi];
    const int shot = V.guest_shot[gi];
    if (hand == 1 && (shot == 1 || shot == 2)) return 1;    /* (no bow: he shoots from his staff or throws; what he has there stays) */
    if (hand == 1 && shot == 3) {                   /* (his own bow where the hero's is) */
        for (int k = 0; k < G->c.nheld; k++) if (G->c.held[k].point == 1) {
            props_gl_attached = 1;
            props_gl_gloss = G->c.held[k].gloss;
            props_gl_draw_one(&G->c.pgl, G->c.held[k].prop, G->c.held[k].tex, model, rgba, vp);
            props_gl_gloss = -1;
            props_gl_attached = 0;
        }
        return 1;
    }
    if (hand == 1) { V.guest_left[gi] = 1; return !G->c.nheld; }
    if (mesh != V.hero_sword) {
        for (int t = 0; (shot == 1 || shot == 2) && t < PROJ_TYPES; t++) if (mesh && (uint32_t)proj_manager.asset[0][t] == mesh) return 1;   /* (nor an arrow in his fingers) */
        return 0;
    }
    for (int k = 0; k < G->c.nheld; k++) if (G->c.held[k].point == 0) {
        props_gl_attached = 1;
        props_gl_gloss = G->c.held[k].gloss;
        props_gl_draw_one(&G->c.pgl, G->c.held[k].prop, G->c.held[k].tex, model, rgba, vp);
        props_gl_gloss = -1;
        props_gl_attached = 0;
    }
    return 1;
}
/* the shield or the staff on his left arm, when nothing of the hero's is there */
static void guest_left_hand(const DrawCtx *c)
{
    for (int i = 0; i < nchar_slot; i++) {
        const CharSlot *C = &char_slot[i];
        const int gi = C->gi;
        if (gi < 0 || V.guest_left[gi] || V.guest_shot[gi] == 3) continue;     /* (a bow of his own: only while he shoots) */
        if (versus_shield_gone(gi)) continue;           /* (a match's shield orc: his shield is broken) */
        Guest *G = &V.gst[gi];
        if (!C->drawn || C->o->faded > 0.9f || G->hand[1] < 0) continue;
        for (int k = 0; k < G->c.nheld; k++) if (G->c.held[k].point == 1) {
            float m[4][4];
            const float rgba[4] = { 1, 1, 1, 1.0f - C->o->faded };
            guest_hand(C, 1, m);
            for (int j = 0; j < 3; j++) props_gl_ground[j] = 1.0f - C->o->dim[j];
            props_gl_attached = 1;
            props_gl_gloss = G->c.held[k].gloss;
            props_gl_draw_one(&G->c.pgl, G->c.held[k].prop, G->c.held[k].tex, (const float *)m, rgba, c->vp);
            props_gl_gloss = -1;
            props_gl_attached = 0;
            no_ground();
        }
    }
    memset(V.guest_left, 0, sizeof V.guest_left);
}

static void chars_draw(const DrawCtx *c)
{
    for (int i = 0; i < nchar_slot; i++) {
        CharSlot *C = &char_slot[i];
        Look *L = C->L;
        uint64_t t0 = plat_ticks_us();
        if (C->late) {
            if (!slot_place(C, c)) continue;
            slot_pose(C);
        } else jobs_wait(i);
        chars_gl_pose_us += plat_ticks_us() - t0;
        char_gl_view((CharGL *)slot_gl(C), c->fwd);
        char_gl_alpha = 1.0f - C->o->faded;
        for (int k = 0; k < 3; k++) char_gl_tint[k] = 1.0f - C->o->dim[k];
        if (!obj_shimmers(C->o) && char_gl_alpha > 0.004f)      /* (those that shimmer: chars_shimmer) */
            char_gl_draw_skin((CharGL *)slot_gl(C), slot_skin(C), c->vp, (const float (*)[16])C->model, 1);
        char_gl_alpha = char_gl_tint[0] = char_gl_tint[1] = char_gl_tint[2] = 1.0f;
        V.st.chars++;
        V.st.burning += C->o->burn_started && C->o->burn_lit > 0;
        C->drawn = 1;
        /* what the scripts hung on its bones (the weapons) follows them, as the Xbox's figure drawing does it */
        char_attachments_follow(C->o, L->cg.set, (const float (*)[16])C->skin);
        if (C->gi >= 0) guest_attachments(C);
        if (C->late) slot_shadow(C);
    }
}

/* the shimmering ones (Frodo with the Ring on): only a shine, after everything solid (0x51340); one without a
   shimmer picture is not seen at all */
static void chars_shimmer(const DrawCtx *c)
{
    for (int i = 0; i < nchar_slot; i++) {
        CharSlot *C = &char_slot[i];
        if (!C->drawn || !obj_shimmers(C->o)) continue;
        char_gl_draw_shimmer(&C->L->cg, (const float (*)[16])C->skin, c->vp, C->model);
        V.st.shimmers++;
    }
}

static void draw_weapon(Obj *o, void *ctx)
{
    const DrawCtx *c = ctx;
    if (obj_shimmers(o)) return;        /* (in a shimmering hand) */
    if (!o->record || (o->flags100 & 2u) || !(o->flags101 & 0x10u) || !(o->flags102 & 2u)) return;
    /* in a character's hands: only when the character is drawn this frame (the ones waiting in a spawner's
       pool have theirs already: 270 in 18HOLE1; out of view the weapon's matrix is not kept up) */
    const Obj *by = o->parent;
    if (by && by->anim_ctl && (by->type == OBJT_ACTOR1 || by->type == OBJT_ACTOR2 || by->type == OBJT_ACTOR3 || by->type == OBJT_ACTOR4 || by->type == OBJT_BARD_ACTOR)) {
        int k = 0;
        while (k < nchar_slot && (char_slot[k].o != by || !(char_slot[k].drawn || c->mirror))) k++;   /* (the mirror comes first) */
        if (k == nchar_slot) return;
        /* held by a cinematic: only what the cinematic put there (0x905d0's first test) */
        if (by->script_controlled && is_prop(o) && !(((const Prop *)o)->flags & PROPF_BARD)) return;
    }
    const float *at = o->matrix[3];      /* (first with the biggest prop's size: most are nowhere near) */
    if (!sphere_seen(c, at[0], at[1], at[2], V.pgl.max_radius * 1.01f + 0.1f)) return;
    const uint8_t *d = o->record + 8 + rd32(o->record + 4);
    uint32_t mh = rd32(d + 0x18);
    int prop = -1;
    for (int i = 0; i < V.props.prop_count; i++) if (V.props.props[i].hash == mh) { prop = i; break; }
    if (prop < 0 || !sphere_seen(c, at[0], at[1], at[2], V.pgl.radius[prop] * 1.01f + 0.1f)) return;
    int tex = weapon_texture(o);
    const float a = is_prop(o) ? ((const Prop *)o)->alpha : 1.0f;
    float white[4] = { 1, 1, 1, a < 1.0f ? a : 1.0f };
    if (a <= 0.004f) return;            /* (faded with who holds it) */
    float model[16];
    const float (*gm)[4] = hero_gi(by) >= 0 ? guest_held(o) : NULL;
    if (gm) memcpy(model, gm, sizeof model);
    else drawn_matrix(o, model);
    half_size(o, model);
    if (by) for (int k = 0; k < 3; k++) props_gl_ground[k] = 1.0f - by->dim[k];      /* (the figure's goes on to what it holds) */
    else if (is_prop(o)) prop_light((const Prop *)o, white);
    if (by && by->anim_ctl && guest_idx(by, look_for(by)) >= 0 && guest_weapon(by, o, mh, model, white, c->vp)) { no_ground(); return; }
    props_gl_gloss = weapon_gloss(o);
    props_gl_attached = by != NULL;
    props_gl_draw_one(&V.pgl, prop, tex, model, white, c->vp);
    props_gl_attached = 0;
    props_gl_gloss = -1;
    no_ground();
    if (!c->mirror) V.st.weapons++;
}

/* a character in the shiny floor: half as bright (0x50b40's reflected case), nothing else. Its bones from its
   slot when it has one; one that is seen only in the floor, or is worked out late, is posed here */
static void draw_char_mirrored(Obj *o, void *ctx)
{
    const DrawCtx *c = ctx;
    if (!o->anim_ctl || !o->anim_ctl->fig || o->in_pool || (o->flags100 & 2u) || !(o->flags101 & 0x10u) ||
        !(o->flags102 & 2u) || obj_shimmers(o))
        return;
    Look *L = look_for(o);
    if (!L || !sphere_seen(c, o->matrix[3][0], o->matrix[3][1], o->matrix[3][2] + L->centre_z, L->radius)) return;
    char_gl_view(&L->cg, c->fwd);
    const int gi = guest_idx(o, L), guest = gi >= 0;
    CharGL dim = guest ? V.gst[gi].c.g : L->cg;
    if (guest) char_gl_view(&dim, c->fwd);
    for (int k = 0; k < 3; k++) { dim.sun_col[k] *= 0.5f; dim.ambient[k] *= 0.5f; dim.spec_col[k] *= 0.5f; }
    int i = 0;
    while (i < nchar_slot && char_slot[i].o != o) i++;
    if (i < nchar_slot && !char_slot[i].late) {
        jobs_wait(i);
        char_gl_draw_skin(&dim, slot_skin(&char_slot[i]), c->vp, (const float (*)[16])char_slot[i].model, 1);
    } else if (!guest) {
        CharPose q = char_pose_now(o->anim_ctl->fig, L->cg.set);
        float model[16];
        anim_ctl_draw_matrix(o->anim_ctl);
        memcpy(model, o->anim_ctl->matrix, sizeof model);
        half_size(o, model);
        char_gl_draw_many(&dim, q.a, q.ta, q.b, q.tb, q.w, c->vp, (const float (*)[16])model, 1);
    }
    V.st.mirrored++;
}

/* view-projection x (z -> 2 height - z) */
static void mirror_matrix(const float vp[16], float height, float m[16])
{
    memcpy(m, vp, 16 * sizeof *m);
    for (int k = 0; k < 4; k++) {
        m[12 + k] = vp[12 + k] + 2.0f * height * vp[8 + k];
        m[8 + k] = -vp[8 + k];
    }
}

/* the characters and their weapons with a mirrored view-projection */
static void mirrored_characters(const float m[16])
{
    static const float down[3] = { 0, 0, -1 };
    DrawCtx c = { m, down, 0, { { 0 } }, 1 };
    view_planes(&c);
    char_gl_fog = 1;
    world_foreach(0x80000Eu | 1u << OBJT_BARD_ACTOR, draw_char_mirrored, &c);
    char_gl_fog = 0;
    if (V.have_props) world_foreach(1u << OBJT_PROP2, draw_weapon, &c);
}

/* what shows in the shiny floor (SetReflectionParams; the Xbox's 0xf12e0 -> 0x52370): the characters and their
   weapons upside down about the floor's height, before the floor, which is drawn see-through over them (world_gl
   before_blended). The trails and particles come after the level (mirrored_effects). */
static void draw_mirrored(void *ctx, const float vp[16])
{
    (void)ctx;
    if (!floor_reflection.on) return;
    V.mirror_now = 1;
    float m[16];
    mirror_matrix(vp, floor_reflection.height, m);
    mirrored_characters(m);
}

/* what the lake mirrors besides the sky (0x52370 into the picture of 0x4b570): the characters near it and what they hold,
   upside down about the water's height. Drawn before the frame: in last frame's poses */
static const float *water_vp;
/* as the Xbox's character drawing (0x50b40): each one again, upside down about its own water's height, when it stands over water
   (its render item's +0x5c and +0x58: here wade's in_water / water_height); the weapons with who holds them. Not the others: the Watcher's
   body behind the lake was mirrored whole when all near the hero were (a reference picture: only the tentacles in the water are) */
static const float down_dir[3] = { 0, 0, -1 };
static int in_water_view(const Obj *o, DrawCtx *c, float m[16])
{
    if (!o || !o->in_water || !(o->water_height < FLT_MAX) || o->pos.z > o->water_height + 25.0f) return 0;
    mirror_matrix(water_vp, o->water_height, m);
    *c = (DrawCtx){ m, down_dir, 0, { { 0 } }, 1 };
    view_planes(c);
    return 1;
}
static void char_in_water(Obj *o, void *ctx)
{
    (void)ctx;
    float m[16];
    DrawCtx c;
    if (!in_water_view(o, &c, m)) return;
    char_gl_clip_z = o->water_height;   /* (only what is above the water: the Watcher stands half in the lake) */
    draw_char_mirrored(o, &c);
    char_gl_clip_z = -3.0e38f;
}
static void weapon_in_water(Obj *o, void *ctx)
{
    (void)ctx;
    float m[16];
    DrawCtx c;
    if (in_water_view(o->parent, &c, m)) draw_weapon(o, &c);
}
static void water_mirrored(void *ctx)
{
    (void)ctx;
    float z, m[16];
    const Obj *h = world.player;
    if (!h || !water_vp) return;
    char_gl_fog = 1;
    world_foreach(0x80000Eu | 1u << OBJT_BARD_ACTOR, char_in_water, NULL);
    char_gl_fog = 0;
    if (V.have_props) world_foreach(1u << OBJT_PROP2, weapon_in_water, NULL);
    if (!world_gl_water_near(&V.gl, h->pos.x, h->pos.y, 40.0f, &z) || h->pos.z > z + 25.0f) return;
    mirror_matrix(water_vp, z, m);
    if (V.have_props) {                 /* and the pick-ups (pictures of the original: the potions in 18HOLE1's puddle) */
        static const float down[3] = { 0, 0, -1 };
        DrawCtx c = { m, down, 0, { { 0 } }, 1 };
        view_planes(&c);
        world_foreach(1u << OBJT_PICKUP, draw_pickup, &c);
    }
    const float at[3] = { h->pos.x, h->pos.y, z };
    if (V.have_sh) shadow_gl_wipe_above(&V.sh, water_vp, at, 100.0f);      /* (what is under water shows no mirror image) */
}

/* the turned camera (level.c): to the place and to four points round it, so that a wall beside it does not cut into the picture;
   a little off the wall; above the water */
static float look_reach(const float from[3], const float to[3])
{
    if (!V.live) return 1.0f;
    float d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] }, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), z;
    float flat = sqrtf(d[0] * d[0] + d[1] * d[1]);
    if (l < 0.1f || flat < 0.01f) return 1.0f;
    const float r[2] = { -d[1] / flat * 0.8f, d[0] / flat * 0.8f };
    float p[5][3];
    for (int i = 0; i < 5; i++) {
        float a = i == 0 ? 0.0f : i & 1 ? 1.0f : -1.0f, b = i == 0 ? 0.0f : i < 3 ? 0.5f : -0.5f;
        p[i][0] = to[0] + r[0] * a; p[i][1] = to[1] + r[1] * a; p[i][2] = to[2] + b;
    }
    float t = world_gl_reach(&V.gl, from, (const float (*)[3])p, 5);
    if (t < 1.0f) t -= 0.6f / l;
    if (world_gl_water_near(&V.gl, to[0], to[1], 12.0f, &z) && to[2] < z + 0.6f && from[2] > z + 0.6f && (from[2] - z - 0.6f) / (from[2] - to[2]) < t)
        t = (from[2] - z - 0.6f) / (from[2] - to[2]);
    return t < 0.0f ? 0.0f : t;
}

static void water_droplet(float x, float y, float size) { if (V.live) world_gl_water_ripple(&V.gl, x, y, size); }

/* The water under each character (0x500f0, as it is drawn): up to once a second which patch it stands in, whose height the game goes by
   (the splashes and sounds of the feet, wading: actor_water_check); who has moved in one makes ripples, at the Xbox's 30 a second */
static void wade(Obj *o, void *ctx)
{
    const float dt = *(const float *)ctx;
    if (!(o->flags114 & OBJ_IS_ACTOR) || o->in_pool || (o->flags100 & 2u) || !(o->flags101 & 0x10u)) return;
    if ((o->water_wait -= dt) < 0.0f) {
        o->water_height = FLT_MAX;
        o->in_water = (uint8_t)world_gl_water_over(&V.gl, o->pos.x, o->pos.y, 1.0f, &o->water_height);
        o->water_wait = (float)(rand() & 1023) / 1024.0f;
    }
    if (o->in_water && o->pos.z <= o->water_height && (fabsf(o->water_at[0] - o->pos.x) > 0.01f || fabsf(o->water_at[1] - o->pos.y) > 0.01f))
        world_gl_water_ripple(&V.gl, o->pos.x, o->pos.y, 0.26f);
    o->water_at[0] = o->pos.x;
    o->water_at[1] = o->pos.y;
}

/* the trails and particles in the floor, after the level and before the characters (0x252b0, 0x3a940) */
static void mirrored_effects(const float vp[16], const float eye[3], const float right[3], const float up[3], const float fwd[3])
{
    if (!V.mirror_now) return;
    float m[16];
    mirror_matrix(vp, floor_reflection.height, m);
    trail_gl_draw(m, 1);
    if (!V.have_pd) return;
    PfxSystem *list[VIEW_SYSTEMS];
    int n = running_systems(list);
    pfxdraw_gl_mirrored(&V.pd, list, n, m, floor_reflection.height, eye, right, up, fwd);
}

/* ---- what the cinematics ask of the drawing: their lights (places 0 - 15 of the light list; the effects have the rest),
   the motion blur, the subtitles ---- */
#define CINE_LIGHTS 16
static unsigned char cine_light[CINE_LIGHTS];
static void cine_light_set(int32_t id, const float pos[4], const float col[3], float range)
{
    if (id < 0 || id >= CINE_LIGHTS || !cine_light[id]) return;
    PointLightGL *L = &light_gl_list[id];
    for (int k = 0; k < 3; k++) { L->pos[k] = pos[k]; L->col[k] = col[k]; }
    L->range = range;
}
static int32_t cine_light_on(const float pos[4], const float col[3], float range)
{
    for (int i = 0; i < CINE_LIGHTS; i++) {
        if (cine_light[i]) continue;
        cine_light[i] = 1;
        if (light_gl_count < CINE_LIGHTS) {
            for (int k = light_gl_count; k < CINE_LIGHTS; k++) light_gl_list[k].range = 0;
            light_gl_count = CINE_LIGHTS;
        }
        cine_light_set(i, pos, col, range);
        return i;
    }
    return -1;
}
static void cine_light_off(int32_t id)
{
    if (id < 0 || id >= CINE_LIGHTS) return;
    cine_light[id] = 0;
    light_gl_list[id].range = 0;
}

static void cine_reset(void)
{
    memset(cine_light, 0, sizeof cine_light);
    blur_gl_set(0);
}

static float subs_dt;
static void cine_subtitle(void *asset, float seconds)
{
    static HudSubs S;
    static const void *of;
    const uint8_t *a = asset;
    if (!a || a < V.buf || a >= V.buf + V.size) return;
    if (of != a || seconds < 0.05f) { of = hud_subs_open(&S, a, (size_t)(V.buf + V.size - a)) == 0 ? a : NULL; }
    if (!of) return;
    const uint16_t *t = hud_subs_tick(&S, seconds, subs_dt);
    if (t) hud_subs_draw(t, 0);
}

/* the lines spoken in the game (ClSubtitleAsset's statics 0x4acf94.. / 0x1bb388): a line is found by its recording's
   name, shows once that is heard and stays its own length; none while a cinematic has the screen */
static HudSubs vo_subs;
static int vo_line = -1, vo_heard, vo_show = 1;
static float vo_left = -1.0f;
static void vo_clear(void) { vo_line = -1; vo_heard = 0; vo_left = -1.0f; }
static void vo_start(const char *stream)
{
    uint32_t want = hud_subs_key(stream), key;
    for (int i = 0; i < vo_subs.count; i++) {
        float a, b;
        hud_subs_line(&vo_subs, i, &key, &a, &b, NULL);
        if (key != want) continue;
        vo_line = i;
        vo_heard = 0;
        vo_left = b - a;
        return;
    }
}
static void vo_hold(int show) { vo_show = show; if (!show) vo_clear(); }      /* displayCurrentVOSubtitle */
static void vo_tick(float dt)
{
    if (vo_left <= 0) return;
    if (!vo_heard && !(vo_heard = music_oneshot_playing())) return;
    if ((vo_left -= dt) <= 0) vo_clear();
}
static void vo_draw(void)                                                   /* 0xdbc50 */
{
    const uint16_t *t = NULL;
    if (vo_line < 0 || !vo_show || !vo_heard) return;
    hud_subs_line(&vo_subs, vo_line, NULL, NULL, NULL, &t);
    hud_subs_draw(t, 2);
}

static void cine_connect(void)
{
    if (hud_subs_find(V.buf, V.size, 0xF, &vo_subs) != 0) vo_subs.count = 0;
    vo_clear();
    vo_show = 1;
    sound_hooks.voice_line = vo_start;
    world_hooks.subtitles_tick = vo_tick;
    bard_hooks.subtitles_hold = vo_hold;
    bard_hooks.light_on = cine_light_on;
    bard_hooks.light_off = cine_light_off;
    bard_hooks.light_set = cine_light_set;
    bard_hooks.motion_blur = blur_gl_set;
    bard_hooks.subtitle = cine_subtitle;
}

/* ---- the 2D layer ------------------------------------------------------------------------- */

/* Versus and co-op: the other players' health swords, the first's again with their health, as TooTawersRecomp's: the second's
   mirrored at the right edge, the third's and the fourth's smaller under the first's and the second's */
#define SWORD_SMALL 0.72f
#define SWORD_DOWN 44.0f
static void versus_sword(const HudSprite *s, int n, int who)
{
    const Obj *him = second_heroes[who - 1];
    const int right = who & 1, small = who >= 2;
    int most = actor_get_max_health(him), hp = him->health, up = hud_num_hp_upgrades();
    if (versus_on) hp = versus_health(who, &most);
    int len = 181 + (up ? 0x1c + (up - 1) * 0x1b : 0), w = most > 0 ? (int)((float)len * (float)hp / (float)most) : 0;
    if (w < 0) w = 0;
    if (w > len) w = len;
    HudSprite m[48];
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (s[i].type == HUD_TEXT || (i >= 17 && i <= 23)) continue;    /* (17 - 23: the first's flash when he is hurt or healed) */
        HudSprite *o = &m[k++];
        *o = s[i];
        if (i == 7 || i == 8) o->w = w > 181 ? 181 : w;
        if (i == 16 || (i >= 10 && i <= 15)) o->argb |= 0xff000000u;   /* (they fade under that flash) */
        if (i == 8) o->argb = 0xff00c747u;
        if (i == 7) o->argb = 0xff00048bu;
        if (i == 9) o->w = w > 181 ? w - 181 : 0;
        if (small) {
            o->x = (int)((float)o->x * SWORD_SMALL); o->w = (int)((float)o->w * SWORD_SMALL + 0.5f);
            o->y = (int)((float)o->y * SWORD_SMALL + SWORD_DOWN); o->h = (int)((float)o->h * SWORD_SMALL + 0.5f);
        }
        if (right) {
            o->x = 640 - o->x;                                  /* (a box of negative width: the picture turned round) */
            o->w = -o->w;
        }
    }
    hud_gl_shift_all(right ? screen2d_width() - 640.0f : 0.0f);
    hud_gl_draw(m, k);
}

/* The other players' experience gauges, the first's again (they share what it shows), as TooTawersRecomp's screen has them: the
   second's mirrored at the bottom right, beside the arrows; the third's and the fourth's small, beside their swords */
#define GAUGE_SMALL 0.38f
static void hero_gauge(const HudSprite *s, int n, int who)
{
    const int right = who & 1, small = who >= 2;
    int x0 = 10000, x1 = -10000, y0 = 10000;
    for (int i = 0; i < n; i++) {
        if (s[i].type == HUD_TEXT || !s[i].shown || !(s[i].argb >> 24) || s[i].w <= 0) continue;
        if (s[i].x < x0) x0 = s[i].x;
        if (s[i].x + s[i].w > x1) x1 = s[i].x + s[i].w;
        if (s[i].y < y0) y0 = s[i].y;
    }
    if (x1 <= x0) return;
    const float mid = (float)(x0 + x1) * 0.5f, k = small ? GAUGE_SMALL : 1.0f;
    const float to_x = small ? 262.0f : mid + 52.0f, to_y = small ? 86.0f : (float)y0;      /* (its middle, its top; the big one: clear of the arrows) */
    HudSprite m[48];
    int c = 0;
    for (int i = 0; i < n && c < 48; i++) {
        if (s[i].type == HUD_TEXT) continue;
        HudSprite *o = &m[c++];
        *o = s[i];
        const float fx = ((float)o->x - mid) * k + to_x, fy = ((float)o->y - (float)y0) * k + to_y;
        o->x = (int)(fx + (fx < 0.0f ? -0.5f : 0.5f)); o->y = (int)(fy + 0.5f);
        o->w = (int)((float)o->w * k + 0.5f); o->h = (int)((float)o->h * k + 0.5f);
        if (right) { o->x = 640 - o->x; o->w = -o->w; }
    }
    hud_gl_shift_all(right ? screen2d_width() - 640.0f : 0.0f);
    hud_gl_draw(m, c);
}

/* Versus (co-op too): "P1", "P2" ... over the heroes' heads; with more than two, each one's health under his */
static void hero_marks(void)
{
    const float *vp = view_job.vp;
    float lies[3];
    if (versus_shield_lies(lies)) {                     /* Find the Shield: the word over where it lies */
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = vp[k] * lies[0] + vp[4 + k] * lies[1] + vp[8 + k] * (lies[2] + 3.5f) + vp[12 + k];
        if (c[3] >= 0.5f) {
            const float sx = (c[0] / c[3] * 0.5f + 0.5f) * screen2d_width(), sy = (0.5f - c[1] / c[3] * 0.5f) * 480.0f;
            hud_gl_text_port(1, "SHIELD", NULL, 0, sx - 60.0f, sy - 28.0f, 120.0f, 28.0f, 0, 4, 0xffe8e8c0u, 1);
        }
    }
    static const char *const mark[4] = { "P1", "P2", "P3", "P4" };
    static const uint32_t colour[4] = { 0xfff0b040u, 0xff5050f0u, 0xff40d0f0u, 0xff60e060u };
    const int teams = versus_on && versus_kind == VERSUS_TEAMS;
    for (int i = 0; i <= second_count; i++) {
        const Obj *o = i ? second_heroes[i - 1] : second_first();
        if (!o) continue;
        const float tall = 6.0f * (V.gst[i].on ? V.gst[i].size * V.gst[i].shrunk : 1.0f);      /* (a man's height, as drawn) */
        const float x = o->pos.x, y = o->pos.y, z = o->pos.z + tall;
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = vp[k] * x + vp[4 + k] * y + vp[8 + k] * z + vp[12 + k];
        if (c[3] < 0.5f) continue;
        float sx = (c[0] / c[3] * 0.5f + 0.5f) * screen2d_width(), sy = (0.5f - c[1] / c[3] * 0.5f) * 480.0f;
        if (sy < 34.0f) sy = 34.0f;
        const uint32_t col = teams ? (i & 1 ? 0xff5050f0u : 0xff40a0f0u) : colour[i];       /* (teams: orange and red) */
        hud_gl_text(1, mark[i], sx - 30.0f, sy - 32.0f, 60.0f, 32.0f, 0, 4, col, 1);
        if (versus_carrier() == i) hud_gl_text_port(1, "SHIELD", NULL, 0, sx - 60.0f, sy - 56.0f, 120.0f, 28.0f, 0, 4, 0xffe8e8c0u, 1);
        if (second_count > 1 && versus_on) {
            int most = 1, hp = versus_health(i, &most);
            float part = most > 0 && hp > 0 ? (float)hp / (float)most : 0.0f;
            screen2d_rect(sx - 21.0f, sy + 1.0f, 42.0f, 5.0f, 0, 0, 0, 200);
            screen2d_rect(sx - 20.0f, sy + 2.0f, 40.0f * (part > 1.0f ? 1.0f : part), 3.0f, 60, 220, 60, 255);
        }
    }
}

/* 0xCF450: the records of the elements that are on, in order (ClHud keeps them, src/game/hud) */
static void hud_records(void *ctx)
{
    (void)ctx;
    for (int e = 0; e < HUD_ELEMENTS; e++) {
        int n = 0;
        const HudControl *r = hud_enabled(e) ? hud_element(e, &n) : NULL;
        HudSprite s[48];
        if (n > 48) n = 48;
        for (int i = 0; r && i < n; i++) {
            HudSprite *o = &s[i];
            memset(o, 0, sizeof *o);
            o->type = r[i].type;
            o->x = r[i].x; o->y = r[i].y; o->w = r[i].w; o->h = r[i].h;
            o->tu = r[i].tu; o->tv = r[i].tv;
            o->argb = r[i].argb;
            o->shown = r[i].shown;
            o->align = r[i].align; o->font = r[i].font; o->shadow = r[i].shadow;
            o->tex = hud_texture_slot(r[i].tex);
            o->wtext = r[i].text ? hud_string(HUD_TEXT_ID(r[i].text)) : r[i].buf;
            memcpy(o->crop, r[i].crop, sizeof o->crop);
            o->sweep = r[i].sweep; o->start = r[i].start;
        }
        for (int i = 0; r && i < n; i++)
            if (s[i].shown && (s[i].argb >> 24) && s[i].tex >= 0) V.st.hud |= 1u << e;
        if (!r) continue;
        /* a wide screen: a part goes by its first record (the arrows, the last three of the first part, are at the
           right); experience past the level's end (the prologue's hero has all of it before his first kill): a full bar */
        float extra = screen2d_width() - 640.0f, mid = (float)s[0].x + (float)s[0].w * 0.5f;
        if (e == HUD_EXPERIENCE)
            for (int i = 1; i <= 2; i++) if (s[i].h > 87) { s[i].y = 0x195 - 87; s[i].h = 87; }
        hud_gl_shift_all(mid < 640.0f / 3 ? 0 : mid > 1280.0f / 3 ? extra : extra * 0.5f);
        hud_gl_draw(s, e == HUD_PLAYER ? n - 3 : n);
        if (e == HUD_PLAYER) { hud_gl_shift_all(extra); hud_gl_draw(s + n - 3, 3); }
        for (int k = 1; e == HUD_PLAYER && k <= second_count; k++) if (second_heroes[k - 1]) versus_sword(s, n - 3, k);
        for (int k = 1; e == HUD_EXPERIENCE && k <= second_count; k++) if (second_heroes[k - 1]) hero_gauge(s, n, k);
        hud_gl_shift_all(-10000.0f);
    }
    if (second_hero && !(versus_on && versus_results()) && (versus_on || coop_icons)) hero_marks();
}

/* the pause and death menus: the game's dialog (0xC9B60), over the darkened picture (0x7C340: black, half) or over the
   burning eye (its film, looped; the PC plays no films: black) */
static void draw_menu(int w, int h, const FeMenu *m, uint32_t title)
{
    const uint16_t *t = hud_string(title);
    if (!t) t = hud_string_xbox(title);
    fe_gl_dialog(w, h, t, m);
}

static int eye;         /* the death film: 0 not started, 1 running, -1 not there */
static void death_picture(void)
{
    float sw = screen2d_width();
    screen2d_rect(0, 0, sw, 480, 0, 0, 0, 255);
    if (!eye) {
        eye = plat_movie_open("video/death.mp4") == 0 ? 1 : -1;
        if (eye > 0) plat_movie_loop(1);
    }
    int vw, vh;
    if (eye > 0) plat_movie_update();
    unsigned t = eye > 0 ? plat_movie_texture(&vw, &vh) : 0;
    float z = sw / 640.0f;
    if (t) screen2d_quad(t, 0, 240.0f - 240.0f * z, sw, 240.0f + 240.0f * z, 0, 0, 1, 1, 0xffffffffu, 0);
}
static void death_picture_end(void)
{
    if (eye > 0) plat_movie_close();
    eye = 0;
}

/* ---- the frame ------------------------------------------------------------------------------ */

void level_view_draw(int w, int h, float dt)
{
    if (!V.live) return;
    level_view_aspect = (float)w / (float)h;   /* what is on screen (level.c) goes by this */
    memset(&V.st, 0, sizeof V.st);
    V.t += dt;
    uint64_t t0 = plat_ticks_us();
    /* the player camera: its position and the point it looks at */
    const GameCamera *cam = &level_shown;
    ground_light_time = V.t;
    pfxdraw_gl_lights_step(level_play.paused ? 0.0f : dt);
    float eye[3] = { cam->pos[0], cam->pos[1], cam->pos[2] };
    float d[3] = { cam->target[0] - eye[0], cam->target[1] - eye[1], cam->target[2] - eye[2] };
    float flat = sqrtf(d[0] * d[0] + d[1] * d[1]);
    float yaw = flat > 1e-4f ? atan2f(d[1], d[0]) : 0.0f, pitch = atan2f(d[2], flat > 1e-4f ? flat : 1e-4f);
    float fov = cam->fov > 5.0f && cam->fov < 150.0f ? cam->fov : 45.0f;
    V.st.fov = fov;
    float aspect = (float)w / (float)h, zn = V.diag * 0.0005f, zf = V.diag * 2.0f;
    if (zn < 0.05f) zn = 0.05f;
    float vp[16], f[3], r[3], u[3];
    world_gl_camera(vp, eye, yaw, pitch, fov, aspect, zn, zf);
    world_gl_camera_basis(yaw, pitch, f, r, u);

    static float wading;
    if ((wading += dt) >= 1.0f / 31.0f) { if (V.world.water_count) world_foreach(0x80000Eu | 1u << OBJT_BARD_ACTOR, wade, &wading); wading = 0; }
    water_vp = vp;
    world_gl_reflections(&V.gl, yaw, pitch, fov, aspect, V.t);   /* before any off-screen target */
    water_vp = NULL;
    if (V.have_wx) weather_gl_begin(&V.wx, w, h);
    gfx_gl_begin_frame(w, h, 0.45f, 0.55f, 0.7f);
    GLint sbits = 0;
    glGetIntegerv(GL_STENCIL_BITS, &sbits);
    static const char *leave;          /* (tests: LOTR_LEAVE, letters of what is left out - what costs how much) */
    if (!leave) { leave = getenv("LOTR_LEAVE"); if (!leave) leave = ""; }
    DrawCtx c = { vp, f, V.have_sh && sbits > 0 && !strchr(leave, 's'), { { 0 } }, 0 };
    view_planes(&c);
    if (c.sh) shadow_gl_begin(&V.sh);
    uint64_t tc = plat_ticks_us();
    memcpy(view_job.eye, eye, sizeof eye);
    memcpy(view_job.fwd, f, sizeof f);
    memcpy(view_job.right, r, sizeof r);
    memcpy(view_job.up, u, sizeof u);
    memcpy(view_job.vp, vp, sizeof vp);
    view_job.dt = dt;
    view_job.pixel = 2.0f * tanf(fov * 0.5f * 3.14159265f / 180.0f) / (float)h;
    if (V.have_wx) level_state_weather_follow(&V.wx);   /* (before the rain's job) */
    chars_start(&c);
    tc = plat_ticks_us() - tc;
    V.mirror_now = 0;
    level_state_decals(&V.gl);          /* (aged by the game's frame, decals_tick) */
    static int no_portals = -1;        /* (tests: LOTR_NO_PORTALS, everything in view as before) */
    if (no_portals < 0) no_portals = getenv("LOTR_NO_PORTALS") != NULL;
    world_gl_view_sector = no_portals ? -1 : cam->sector;
    world_gl_render(&V.gl, eye, yaw, pitch, fov, aspect, zn, zf, V.t);
    V.st.draws = V.gl.draws;
    V.st.decals = V.gl.decals_drawn;
    mirrored_effects(vp, eye, r, u, f);
    uint64_t t1 = plat_ticks_us();
    V.st.props = V.have_props ? V.pgl.draws : 0;
    V.st.props_hidden = V.props_hidden;
    V.props_hidden = 0;

    /* the characters and their shadows */
    uint64_t pose0 = chars_gl_pose_us;
    char_gl_fog = 1;
    if (c.sh) shadow_gl_spare(1);       /* (a shadow in hard facets over the one who throws it: an arm in shards) */
    if (!strchr(leave, 'c')) chars_draw(&c);
    {   /* all the characters' work done (a wait only when the main core was quicker), then the game's
           particle effects (ClParticleManager's running systems): those on bones have just been moved */
        uint64_t s0 = plat_ticks_us();
        jobs_finish();
        V.st.ms_shadows += (float)(plat_ticks_us() - s0) / 1000.0f;
        view_job.nsys = V.have_pd ? running_systems(view_job.sys) : 0;
        jobs_start(pfx_job, NULL, V.have_pd ? 1 : 0);
    }
    draw_crowds(&c);
    char_gl_fog = 0;
    if (V.have_props) world_foreach(1u << OBJT_PROP2, draw_weapon, &c);
    guest_left_hand(&c);
    if (c.sh) shadow_gl_spare(0);
    if (V.have_props) draw_projectiles(&c);
    if (V.have_props) {
        world_foreach(1u << OBJT_PROP | 1u << OBJT_BARD_PROP, draw_prop_state, &c);
        draw_ladders(&c);
        world_foreach(1u << OBJT_PICKUP, draw_pickup, &c);
    }
    if (c.sh && V.nlook) {   /* the volumes collected above, then the darkening */
        uint64_t s0 = plat_ticks_us();
        float keep = 0.35f;
        for (int k = 0; k < V.nlook; k++) if (V.look[k].ok) { keep = V.look[k].cg.shadow_keep; break; }
        shadow_gl_darken(&V.sh, keep);
        V.st.shadow_tris = V.sh.triangles;
        V.st.ms_shadows += (float)(plat_ticks_us() - s0) / 1000.0f;
    }
    V.st.ms_pose = (float)(chars_gl_pose_us - pose0) / 1000.0f;
    uint64_t t2 = plat_ticks_us();

    char_gl_fog = 1;
    chars_shimmer(&c);
    char_gl_fog = 0;
    if (!strchr(leave, 'a')) world_gl_water(&V.gl);
    V.st.trail_verts = trail_gl_draw(vp, 0);               /* the streaks behind swings and the hero's arrows */

    /* the game's particle effects (ClParticleManager's running systems) */
    if (V.have_pd) {
        uint64_t f0 = plat_ticks_us();
        jobs_finish();
        uint64_t f1 = plat_ticks_us();
        V.pd.us_gl = 0;
        if (!strchr(leave, 'p')) pfxdraw_gl_draw(&V.pd);
        V.st.ms_fx[0] = (float)V.pd.us_collect / 1000.0f;
        V.st.ms_fx[1] = (float)(f1 - f0) / 1000.0f;
        V.st.ms_fx[2] = (float)V.pd.us_gl / 1000.0f;
        V.pd.us_collect = 0;
        V.st.fx_draws = V.pd.draws;
        V.st.fx_unseen = V.pd.unseen;
        V.st.fx_systems = view_job.nsys;
        V.st.particles = V.pd.billboards + V.pd.quads;
    }
    uint64_t t3 = plat_ticks_us();

    /* the heat over fires (HeatHaze): the picture so far, wobbling */
    if (level_view_haze && look_hazes) {
        haze_gl_tick(dt);
        for (int k = 0; k < look_hazes; k++) haze_gl_add(look_haze[k].pos, look_haze[k].v, eye, vp, w, h);
        V.st.hazes = haze_gl_draw(vp, w, h);
    }
    haze_gl_seen(vp);

    /* rain / snow and the drops on the lens */
    if (V.have_wx) {
        if (!strchr(leave, 'w')) weather_gl_submit(&V.wx, vp);       /* (worked out by slot_job) */
    }

    /* the light glows the scripts ask for (LightGlowEffect: 16ROHAN1's sun), each with its object's picture */
    for (int k = 0; V.have_props && k < look_glows; k++) {
        const LookGlow *L = &look_glow[k];
        int b = -1;
        float best = 1.0f;
        for (int i = 0; i < V.props.glow_count; i++) {
            const float *q = V.props.glows[i].pos;
            float e = fabsf(q[0] - L->obj->pos.x) + fabsf(q[1] - L->obj->pos.y) + fabsf(q[2] - L->obj->pos.z);
            if (V.props.glows[i].texture >= 0 && e < best) { best = e; b = i; }
        }
        if (b < 0) continue;
        if (!V.glow_tex[b]) V.glow_tex[b] = gfx_gl_texture_xbox(&V.props.textures[V.props.glows[b].texture], NULL);
        glow_gl_add(V.glow_tex[b], L->pos, L->size, L->perspective);
        V.st.glows++;
    }
    if (V.st.glows) glow_gl_draw(vp, 1.0f / tanf(fov * 0.5f * 3.14159265f / 180.0f), w, h);
    if (V.have_wx) {
        weather_gl_draw_lens(&V.wx, w, h);
    }
    V.st.lights = light_gl_count;

    blur_gl_apply(w, h);
    if (!V.ready) { V.ready = 1; world_gl_ready(&V.gl); glow_gl_ready(); trail_gl_ready(); }     /* (a level's first frame) */
    /* the 2D layer in the Xbox order, then the menus over it */
    screen2d_begin(w, h);
    play2d_draw(&level_shown, level_play.paused || level_play.dead, hud_records, NULL);
    subs_dt = dt;
    if (fe_settings.subtitles && !level_play.paused) { bard_draw_subtitles(); vo_draw(); }
    if (level_play.dead) {
        death_picture();
        draw_menu(w, h, &level_play.death, (uint32_t)level_play.death_title);
    } else {
        death_picture_end();
        if (level_play.paused) {
            screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 128);
            if (level_play.confirm) draw_menu(w, h, &level_play.quit, (uint32_t)level_play.quit_title);
            else if (level_play.menu_up) draw_menu(w, h, &level_play.menu, (uint32_t)level_play.menu_title);
        }
    }
    /* the level's own fade (ClGameModePlay's ClFader: out when the level is left) */
    {
        float fv = level_play.fade.value < 0 ? 0 : level_play.fade.value > 1 ? 1 : level_play.fade.value;
        int a = (int)((1.0f - fv) * 255.0f);
        if (level_play.fade.state != 2 && a > 0)
            screen2d_rect(0, 0, screen2d_width(), 480, level_play.fade.r, level_play.fade.g, level_play.fade.b, a);
    }
    screen2d_end();
    uint64_t t4 = plat_ticks_us();
    V.st.ms_world = (float)(t1 - t0 - tc) / 1000.0f;
    for (int k = 0; k < 5; k++) V.st.ms_level[k] = (float)V.gl.us[k] / 1000.0f;
    V.st.leaves = V.gl.leaves_drawn;
    V.st.ms_chars = (float)(t2 - t1 + tc) / 1000.0f;
    V.st.ms_particles = (float)(t3 - t2) / 1000.0f;
    V.st.ms_rest = (float)(t4 - t3) / 1000.0f;
}
