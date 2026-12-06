/* Oracle tests of what only changes the look: weapon trails, arrows that stay in bodies, gradual
 * burning, the rain / decal / floor commands. Included by oracle.c (it uses its helpers). */
#include "game/fx/trails.h"
#include "game/world/decals.h"
#include "game/world/look_bindings.h"

/* ---- trails: ClWeaponTrail (update 0x24500, updateProjectile 0x247f0, tick 0x24120, curve 0x24200) ---
 * Weapons of the level's weapon database swinging about at random, up to 20 of them at a time (more
 * than the 13 trails), held by heroes and others, with and without a colour and a length, shots in between,
 * ticks of 1/60 to 1/10 s. After every call all 13 trails are compared whole; after every tick also 4 points
 * of the curve (0x24200, the x87's long sums: to 1 / 100,000 of the distance). */
#define TR_N     20
#define TR_VA    0x03F50000u            /* the weapons, 0x400 apart */
#define TR_PAR   0x03F58000u            /* their holders, 0x200 apart */
#define X_TRAILS 0x001FE458u

static const char *tr_cmp(void)
{
    static char why[200];
    for (int i = 0; i < TRAIL_MAX; i++) {
        uint32_t x = X_TRAILS + 0x370u * (uint32_t)i;
        const WeaponTrail *t = &weapon_trail[i];
        const char *w = NULL;
        if (vm_base[x + 0x359] != t->live) w = "live";
        else if (!t->live) continue;
        else if (memcmp(vm_base + x, t, 16)) w = "colours";
        else if (vm_base[x + 0x358] != t->due || vm_base[x + 0x35a] != t->updated || vm_base[x + 0x35b] != t->dying) w = "flags";
        else if (vm_u32(x + 0x35c) != fb(t->time)) w = "time";
        else if (vm_u32(x + 0x360) != fb(t->acc)) w = "the clock";
        else if (vm_u32(x + 0x364) != t->owner) w = "owner";
        else if (vm_i32(x + 0x36c) != t->count) w = "count";
        else if (memcmp(vm_base + x + 0x10, t->s, (size_t)t->count * sizeof t->s[0])) w = "samples";
        if (w) {
            snprintf(why, sizeof why, "trail %d: %s (Xbox live %d count %d time %g clock %g, port %d %d %g %g)", i, w, vm_base[x + 0x359],
                     vm_i32(x + 0x36c), rd_f(x + 0x35c), rd_f(x + 0x360), t->live, t->count, t->time, t->acc);
            return why;
        }
    }
    return NULL;
}

static int test_trails(const char *bundle, int rounds)
{
    size_t len;
    uint8_t *d = read_file(bundle, &len);
    Bundle b;
    if (!d || bundle_open(&b, d, len) != 0) { printf("bad bundle\n"); free(d); return 2; }
    for (const char *s = bundle; *s; s++) rng = rng * 31u + (uint8_t)*s;
    int di = bundle_find(&b, (uint32_t)gamedb_tag(GDB_WEAPON));
    if (di < 0) { printf("trails: no weapon database\n"); free(d); return 2; }
    vm_base[X_ALLOC_FLAG] = 0;
    vm_w32(X_ALLOC_PTR, ARENA_VA);
    vm_w32(X_ALLOC_LEFT, ARENA_SIZE);
    gamedb_initialize(GDB_WEAPON);
    call_cdecl(recomp_lookup(0x0006D970u), 0, NULL);
    uint32_t sz = bundle_asset_size(&b, (uint32_t)di), at = PR_DB_VA;
    memcpy(vm_base + at, bundle_data(&b, (uint32_t)di), sz);
    call_cdecl(recomp_lookup(0x0006D9F0u), 1, &at);
    gamedb_load(GDB_WEAPON, bundle_data(&b, (uint32_t)di), sz);
    call_cdecl(recomp_lookup(0x00109570u), 0, NULL);    /* 1/300 s */
    call_cdecl(recomp_lookup(0x00109590u), 0, NULL);    /* the curve's weights */
    memset(vm_base + X_TRAILS, 0, 0x370u * TRAIL_MAX);
    memset(vm_base + TR_VA, 0, 0x400u * TR_N);
    memset(vm_base + TR_PAR, 0, 0x200u * TR_N);
    vm_base[0x0018D289u] = 1;
    weapon_trails_reset();
    weapon_trails_on = 1;
    static Obj w[TR_N], par[TR_N];
    memset(w, 0, sizeof w);
    memset(par, 0, sizeof par);
    long n[4] = { 0 }, curves = 0;
    int bad = 0, most = 0;
    double worst = 0;
    for (int i = 0; i < TR_N; i++) {
        static const int types[] = { 1, 2, 3, 0x17, 3 };
        w[i].hash = 0x1000u + rnd() % 64;       /* (now and then the same name) */
        par[i].type = types[rnd() % 5];
        if (rnd() % 5) w[i].parent = &par[i];
        uint32_t x = TR_VA + 0x400u * (uint32_t)i, p = TR_PAR + 0x200u * (uint32_t)i;
        vm_w32(x + 0x14, w[i].hash);
        vm_w32(x + 0x11c, w[i].parent ? p : 0);
        vm_w32(p + 0x114, (uint32_t)par[i].type);
    }
    for (int r = 0; r < rounds && bad < 10; r++) {
        int op = (int)(rnd() % 8), i = (int)(rnd() % TR_N);
        uint32_t x = TR_VA + 0x400u * (uint32_t)i;
        if (op < 7) {
            float q[4];
            for (int k = 0; k < 4; k++) q[k] = rnd_range(-1, 1);
            anim_quat_normalize(q);
            anim_quat_to_matrix(&w[i].matrix[0][0], q);
            for (int k = 0; k < 3; k++) w[i].matrix[3][k] = rnd_range(-300, 300);
            w[i].matrix[3][3] = 1.0f;
            memcpy(vm_base + x + 0x60, w[i].matrix, 64);
            w[i].weapon_id = rnd() % 12 ? ((const WeaponRecord *)gamedb[GDB_WEAPON].records)[rnd() % (uint32_t)gamedb[GDB_WEAPON].count].id : -1;
            vm_w32(x + 0x2f4, (uint32_t)w[i].weapon_id);
        }
        if (op < 5) {
            uint32_t c = rnd() % 3 ? 0 : rnd();
            float s = rnd() % 3 ? 0.0f : rnd_range(0, 0.5f), l = rnd() % 4 ? -1.0f : rnd_range(0.1f, 5);
            uint32_t a[4] = { x, c, fb(s), fb(l) };
            call_cdecl(recomp_lookup(0x00024500u), 4, a);
            weapon_trail_update(&w[i], c, s, l);
            n[0]++;
        } else if (op < 7) {
            uint32_t c = rnd();
            float s = rnd_range(0.02f, 0.4f), f = rnd_range(-1, 0), t = rnd_range(0, 1), tw = rnd_range(0, 6.28f);
            uint32_t a[6] = { x, c, fb(s), fb(f), fb(t), fb(tw) };
            call_cdecl(recomp_lookup(0x000247F0u), 6, a);
            weapon_trail_shot(&w[i], c, s, f, t, tw);
            n[1]++;
        } else {
            float dt = rnd() % 4 ? 1.0f / 60 : rnd_range(0.001f, 0.1f);
            wr_f(0x004B8BA0u, dt);
            call_cdecl(recomp_lookup(0x00024120u), 0, NULL);
            weapon_trails_tick(dt);
            n[2]++;
            if (vm_i32(0x001EE440u) != weapon_trail_live) { printf("  round %d: %d live, port %d\n", r, vm_i32(0x001EE440u), weapon_trail_live); bad++; }
            if (weapon_trail_live > most) most = weapon_trail_live;
            for (int k = 0; k < 4; k++) {
                int j = (int)(rnd() % TRAIL_MAX);
                const WeaponTrail *t = &weapon_trail[j];
                if (!t->live || t->count < 2) continue;
                int idx = 1 + (int)(rnd() % (uint32_t)(t->count - 1));
                float u = rnd_range(0, 0.34f), tip[3], base[3];
                uint32_t out = TR_PAR + 0x7000u, a[3] = { out, (uint32_t)idx, fb(u) };
                call_this(0x00024200u, X_TRAILS + 0x370u * (uint32_t)j, 3, a);
                weapon_trail_curve(t, idx, u, tip, base);
                for (int c = 0; c < 3; c++) {
                    double e = fmax(fabs((double)tip[c] - rd_f(out + 0x10 + 4u * (uint32_t)c)), fabs((double)base[c] - rd_f(out + 4 + 4u * (uint32_t)c)));
                    e /= 300.0;
                    if (e > worst) worst = e;
                    if (e > 1e-5) { printf("  round %d: the curve, trail %d sample %d u %g: %g off\n", r, j, idx, u, e * 300); bad++; break; }
                }
                curves++;
            }
        }
        const char *why = tr_cmp();
        if (why) { printf("  MISMATCH trails round %d op %d: %s\n", r, op, why); bad++; }
    }
    printf("trails: %d calls (%ld swings, %ld shots, %ld ticks, at most %d trails alive), %ld points of the curve (worst %.2g of the size); "
           "%d different\n", rounds, n[0], n[1], n[2], most, curves, worst, bad);
    weapon_trails_reset();
    gamedb_free();
    free(d);
    return bad != 0;
}

/* ---- proj_stick: the body-part test and attachment 0xd7790 -------------------------------------------
 * Every animation set of the level with hit boxes, posed at random places (rigid box-to-world matrices); a
 * projectile of a random type flies at one of the boxes (or past), modes 0 (body), 1 (shield), 2 (charged),
 * the target a hero, a companion, an enemy or an ally. Compared: the box returned, where and which way, the
 * place kept on the bone (+0x570), the lifetime, the parent, the controller's list, the projectile's position,
 * SfRandf's seed. */
#define PS_P_VA   0x03F50000u           /* the projectile */
#define PS_T_VA   0x03F51000u           /* the target */
#define PS_CTL_VA 0x03F52000u
#define PS_ARG_VA 0x03F53000u
#define PS_BOX_VA 0x03EB0000u

static int test_proj_stick(const char *bundle, int rounds)
{
    size_t len;
    uint8_t *d = read_file(bundle, &len);
    Bundle b;
    if (!d || bundle_open(&b, d, len) != 0) { printf("bad bundle\n"); free(d); return 2; }
    for (const char *s = bundle; *s; s++) rng = rng * 31u + (uint8_t)*s;
    ProjHooks old_hooks = proj_hooks;
    memset(&proj_hooks, 0, sizeof proj_hooks);
    const uint32_t fig = AP_FIG_VA;
    int bad = 0, sets = 0, full = 0;
    long hits = 0, miss = 0, modes[3] = { 0 }, kept = 0, words = 0, near = 0, last = 0;
    float worst = 0;
    static ProjectileObj p;
    static Obj t;
    static struct AnimController ctl;
    static struct AnimFigure f;
    static struct AnimBoxPose pose[64];
    static Obj other[ANIM_ATTACH_MAX];
    for (uint32_t ai = 0; ai < b.count && bad < 10; ai++) {
        if (bundle_tag(&b, ai) != 150) continue;
        uint32_t size = bundle_asset_size(&b, ai);
        const uint8_t *set = bundle_data(&b, ai);
        if (size > AP_SET_MAX || memcmp(set, "aniz", 4)) continue;
        unsigned nbox;
        const uint8_t *bx = anim_set_boxes(set, &nbox);
        uint32_t n1, n8;
        if (!bx || nbox < 2 || nbox > 64 || !anim_set_bone_index(set, 1, &n1) || !anim_set_bone_index(set, 8, &n8)) continue;
        sets++;
        memcpy(vm_base + AP_SET_VA, set, size);
        memset(vm_base + fig, 0, 0x600);
        vm_w32(fig + 0x58, AP_SET_VA);
        vm_w32(fig + 0x5dc, PS_BOX_VA);
        memset(&f, 0, sizeof f);
        f.set = set;
        f.boxes = pose;
        f.nboxes = nbox;
        for (int r = 0; r < rounds && bad < 10; r++) {
            for (unsigned i = 0; i < nbox; i++) {
                float q[4], *m = pose[i].to_world, *v = pose[i].to_box;
                for (int k = 0; k < 4; k++) q[k] = rnd_range(-1, 1);
                anim_quat_normalize(q);
                anim_quat_to_matrix(m, q);
                for (int k = 0; k < 3; k++) m[12 + k] = 100.0f + rnd_range(-2, 2);
                m[15] = 1.0f;
                memset(v, 0, 64);
                for (int a = 0; a < 3; a++) {
                    for (int c = 0; c < 3; c++) v[4 * a + c] = m[4 * c + a];
                    v[12 + a] = -(m[12] * m[4 * a] + m[13] * m[4 * a + 1] + m[14] * m[4 * a + 2]);
                }
                v[15] = 1.0f;
            }
            memcpy(vm_base + PS_BOX_VA, pose, nbox * sizeof pose[0]);
            /* the target */
            static const int types[] = { 3, 3, 3, 0x17, 1, 2 };
            memset(&t, 0, sizeof t);
            memset(&ctl, 0, sizeof ctl);
            t.type = types[rnd() % 6];
            t.pos = (Vec3){ 100 + rnd_range(-1, 1), 100, 97 };
            t.sector_index = (uint16_t)(rnd() % 30);
            t.anim_ctl = &ctl;
            ctl.fig = &f;
            ctl.client = &t;
            ctl.nattach = rnd() % 12 == 0 ? ANIM_ATTACH_MAX : (int)(rnd() % 3);
            memset(vm_base + PS_T_VA, 0, 0x600);
            memset(vm_base + PS_CTL_VA, 0, 0x200);
            vm_w32(PS_T_VA, 0x001741C0u);
            vm_w32(PS_T_VA + 0x114, (uint32_t)t.type);
            vm_w32(PS_T_VA + 0x118, (uint32_t)t.sector_index << 16);
            wr_f(PS_T_VA + 0xf0, t.pos.x); wr_f(PS_T_VA + 0xf4, t.pos.y); wr_f(PS_T_VA + 0xf8, t.pos.z); wr_f(PS_T_VA + 0xfc, 1);
            vm_w32(PS_T_VA + 0x3d0, PS_CTL_VA);
            vm_w32(PS_CTL_VA + 4, fig);
            vm_w32(PS_CTL_VA + 0x174, (uint32_t)ctl.nattach);
            for (int k = 0; k < ctl.nattach; k++) {
                ctl.attach[k].obj = &other[k];
                vm_w32(PS_CTL_VA + 0x74 + 8u * (uint32_t)k, 0x1000u + 16u * (uint32_t)k);
            }
            /* the projectile: from outside through a box's middle, or past */
            proj_construct(&p);
            memset(&p.obj, 0, sizeof p.obj);
            p.type = (int32_t)(rnd() % PROJ_TYPES);
            p.length = rnd_range(1, 6);
            p.age = rnd_range(0, 3);
            p.lifetime = 5;
            unsigned aim = rnd() % nbox;
            float c[3] = { 0, 0, 0 }, dir[3], l = 0;
            for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) { float v; memcpy(&v, bx + 0xac * aim + 4 + 12 * i + 4 * k, 4); c[k] += v / 8; }
            const float *M = pose[aim].to_world;
            float to[3];
            for (int k = 0; k < 3; k++) to[k] = c[0] * M[k] + c[1] * M[4 + k] + c[2] * M[8 + k] + M[12 + k] + (rnd() % 4 ? 0 : rnd_range(-3, 3));
            for (int k = 0; k < 3; k++) { dir[k] = rnd_range(-1, 1); l += dir[k] * dir[k]; }
            l = sqrtf(l) + 1e-3f;
            float back = rnd_range(0.5f, 6), step = rnd_range(0.5f, 4);
            for (int k = 0; k < 3; k++) {
                p.prev[k] = to[k] - dir[k] / l * back;
                p.pos[k] = p.prev[k] + dir[k] / l * step;
            }
            p.prev[3] = p.pos[3] = 1.0f;
            memset(vm_base + PS_P_VA, 0, 0x600);
            vm_w32(PS_P_VA, 0x0017BCB8u);
            vm_w32(PS_P_VA + 0x3d0, (uint32_t)p.type);
            wr_f(PS_P_VA + 0x49c, p.length); wr_f(PS_P_VA + 0x5b8, p.age); wr_f(PS_P_VA + 0x4c8, p.lifetime);
            for (int k = 0; k < 4; k++) { wr_f(PS_P_VA + 0x408 + 4u * (uint32_t)k, p.pos[k]); wr_f(PS_P_VA + 0x418 + 4u * (uint32_t)k, p.prev[k]); }
            memset(p.local, 0, sizeof p.local);
            int mode = (int)(rnd() % 3);
            float reach = rnd_range(2, 10), pos[4] = { 0 }, dr[4] = { 0 };
            memset(vm_base + PS_ARG_VA, 0, 0x40);
            uint32_t a[5] = { PS_T_VA, PS_ARG_VA, PS_ARG_VA + 0x10, (uint32_t)mode, fb(reach) };
            sf_rand_seed = vm_u32(X_SF_SEED);
            int xr = (int)call_this(0x000D7790u, PS_P_VA, 5, a);
            int pr = proj_body_hit(&p, &t, pos, dr, mode, reach);
            const char *why = NULL;
            if (xr != pr) why = "the box";
            else if (vm_u32(X_SF_SEED) != sf_rand_seed) why = "the seed";
            for (int k = 0; k < 4 && !why; k++) {
                float x1 = rd_f(PS_ARG_VA + 4u * (uint32_t)k), x2 = rd_f(PS_ARG_VA + 0x10 + 4u * (uint32_t)k);
                if (fb(x1) != fb(pos[k])) { if (fabsf(x1 - pos[k]) > 1e-5f) why = "where"; else last++; }
                if (fb(x2) != fb(dr[k]) && fabsf(x2 - dr[k]) > 1e-6f) why = "which way";
            }
            if (!why && vm_i32(PS_CTL_VA + 0x174) != ctl.nattach) why = "the list's length";
            if (!why && (vm_u32(PS_P_VA + 0x11c) != 0) != (p.obj.parent != NULL)) why = "the parent";
            if (!why && vm_u32(PS_P_VA + 0x4c8) != fb(p.lifetime)) why = "the lifetime";
            if (!why && p.obj.parent) {
                modes[mode]++;
                kept++;
                if (vm_base[PS_P_VA + 0x11a] != (uint8_t)p.obj.sector_index) why = "the sector";
                else if (vm_base[PS_P_VA + 0x112] != (p.obj.flags102 & 1)) why = "the parent flag";
                else if (ctl.nattach < ANIM_ATTACH_MAX || ctl.attach[ctl.nattach - 1].obj == &p.obj) {
                    uint32_t e = PS_CTL_VA + 0x74 + 8u * (uint32_t)(ctl.nattach - 1);
                    if (vm_u32(e) != PS_P_VA || (vm_u32(e + 4) & 0xffff) != ctl.attach[ctl.nattach - 1].bone) why = "the bone";
                } else full++;
                for (int k = 0; k < 16 && !why; k++) {
                    float x = rd_f(PS_P_VA + 0x570 + 4u * (uint32_t)k), y = ((const float *)p.local)[k];
                    words++;
                    if (fb(x) == fb(y) || (x == 0 && y == 0)) continue;
                    near++;
                    float e = fabsf(x - y);
                    if (e > worst) worst = e;
                    if (e > 1e-4f) why = "the place on the bone";
                }
                if (!why && (fb(rd_f(PS_P_VA + 0xf0)) != fb(p.obj.pos.x) || fb(rd_f(PS_P_VA + 0xf8)) != fb(p.obj.pos.z))) why = "the position";
            }
            if (pr >= 0) hits++; else miss++;
            if (why) {
                bad++;
                printf("  MISMATCH proj_stick set %u round %d type %d mode %d target %d: %s (box %d / %d)\n", ai, r, p.type, mode, t.type, why, xr, pr);
                for (int k = 0; k < 4; k++) printf("    where %.9g / %.9g, which way %.9g / %.9g\n", rd_f(PS_ARG_VA + 4u * (uint32_t)k), pos[k], rd_f(PS_ARG_VA + 0x10 + 4u * (uint32_t)k), dr[k]);
                for (int k = 0; k < 16; k++) printf("%s%9.5f/%9.5f", k % 4 ? " " : "\n    ", rd_f(PS_P_VA + 0x570 + 4u * (uint32_t)k), ((const float *)p.local)[k]);
                printf("\n");
            }
        }
    }
    printf("proj_stick: %d sets, %ld shots hit, %ld missed; %ld hung on a bone (body %ld, shield %ld, charged %ld), %d on a full list; %ld of %ld "
           "matrix words not bit for bit (worst %g), %ld hit points one step of the last digit off; %d different\n", sets, hits, miss, kept, modes[0], modes[1], modes[2], full, near, words, worst, last, bad);
    proj_hooks = old_hooks;
    free(d);
    return bad != 0;
}

/* ---- gradual_burn: CActor 0x81e50 / 0x81eb0 / 0x82180 ---------------------------------------------------
 * A character on each of the level's animation sets, its health going up and down, the last-stand object there or
 * not, begin / update / end in random order. The Xbox's particle manager has no particles to give (its count of
 * requests is compared with the flames the port asks for). */
static int gb_asked;
static int gb_flame(Obj *o, int particle, int bone) { (void)o; (void)particle; (void)bone; gb_asked++; return 0; }

static int test_gradual_burn(const char *bundle, int rounds)
{
    size_t len;
    uint8_t *d = read_file(bundle, &len);
    Bundle b;
    if (!d || bundle_open(&b, d, len) != 0) { printf("bad bundle\n"); free(d); return 2; }
    for (const char *s = bundle; *s; s++) rng = rng * 31u + (uint8_t)*s;
    vm_base[X_ALLOC_FLAG] = 0;
    vm_w32(X_ALLOC_PTR, ARENA_VA);
    vm_w32(X_ALLOC_LEFT, ARENA_SIZE);
    memset(vm_base + ARENA_VA, 0, 0x40000);
    if (!xmgr_build()) { free(d); return 1; }
    services_init();
    ActorHooks old = actor_hooks;
    memset(&actor_hooks, 0, sizeof actor_hooks);
    actor_hooks.flame_start = gb_flame;
    uint32_t old_player = vm_u32(X_PLAYER_ACTOR);
    world.player = NULL;
    vm_w32(X_PLAYER_ACTOR, 0);
    static Obj o, last;
    static struct AnimController ctl;
    static struct AnimFigure f;
    int bad = 0, sets = 0, begun = 0, flames = 0, all = 0;
    for (uint32_t ai = 0; ai < b.count && bad < 10; ai++) {
        if (bundle_tag(&b, ai) != 150) continue;
        uint32_t size = bundle_asset_size(&b, ai);
        const uint8_t *set = bundle_data(&b, ai);
        if (size > 0x400000u || memcmp(set, "aniz", 4)) continue;
        const uint32_t setva = 0x02800000u;
        memcpy(vm_base + setva, set, size);
        uint32_t nb = 0;
        if (anim_set_bone_index(set, 11, &nb)) sets++;
        for (int r = 0; r < rounds && bad < 10; r++) {
            both_svc_reset();
            memset(&o, 0, sizeof o);
            memset(&ctl, 0, sizeof ctl);
            memset(&f, 0, sizeof f);
            o.type = 3;
            o.anim_ctl = &ctl;
            ctl.fig = &f;
            f.set = set;
            o.max_health = 1 + (int32_t)(rnd() % 400);
            o.last_stand = rnd() % 2 ? &last : NULL;
            memset(vm_base + PS_T_VA, 0, 0x600);
            memset(vm_base + PS_CTL_VA, 0, 0x200);
            memset(vm_base + AP_FIG_VA, 0, 0x600);
            vm_w32(PS_T_VA, 0x001741C0u);
            vm_w32(PS_T_VA + 0x114, 3);
            vm_w32(PS_T_VA + 0x300, (uint32_t)o.max_health);
            vm_w32(PS_T_VA + 0x3c0, o.last_stand ? PS_P_VA : 0);
            vm_w32(PS_T_VA + 0x3d0, PS_CTL_VA);
            vm_w32(PS_CTL_VA + 4, AP_FIG_VA);
            vm_w32(AP_FIG_VA + 0x58, setva);
            o.burn_bones = NULL;
            for (int s = 0; s < 12 && bad < 10; s++) {
                o.health = rnd() % 5 ? (int32_t)(rnd() % (uint32_t)(o.max_health + 1)) : (int32_t)(rnd() % 3);
                vm_w32(PS_T_VA + 0x2fc, (uint32_t)o.health);
                memset(vm_base + 0x0043AD1Cu, 0, 0x18);
                vm_w32(0x0043AC00u, 0);
                gb_asked = 0;
                int op = s == 0 ? 0 : (int)(rnd() % 8);
                if (op == 0) { call_this(0x00081E50u, PS_T_VA, 0, NULL); actor_begin_gradual_burn(&o); }
                else if (op == 1) { call_this(0x00082180u, PS_T_VA, 0, NULL); actor_end_gradual_burn(&o); }
                else { call_this(0x00081EB0u, PS_T_VA, 0, NULL); actor_update_gradual_burn(&o); }
                const char *why = NULL;
                if (vm_base[PS_T_VA + 0x4f0] != o.burn_started) why = "burning";
                else if ((int8_t)vm_base[PS_T_VA + 0x4f8] != o.burn_lit) why = "how many burn";
                else if (vm_base[PS_T_VA + 0x4f9] != o.burn_count) why = "how many can";
                else if (vm_base[PS_T_VA + 0x4fa] != o.burn_all) why = "all burn";
                else if (vm_i32(0x0043AC00u) != gb_asked && o.burn_count > 3) why = "flames asked for";
                else if ((int16_t)vm_u32(xsvc(SVC_GRADUAL_BURN) + 0xc) != (int16_t)damage_services[SVC_GRADUAL_BURN].count) why = "requests";
                begun += op == 0 && o.burn_started;
                flames += gb_asked;
                all += o.burn_all;
                if (why) {
                    bad++;
                    printf("  MISMATCH gradual_burn set %u round %d step %d op %d: %s (health %d of %d; Xbox %d %d %d %d asked %d, port %d %d %d %d %d)\n",
                           ai, r, s, op, why, o.health, o.max_health, vm_base[PS_T_VA + 0x4f0], vm_base[PS_T_VA + 0x4f8], vm_base[PS_T_VA + 0x4f9],
                           vm_base[PS_T_VA + 0x4fa], vm_i32(0x0043AC00u), o.burn_started, o.burn_lit, o.burn_count, o.burn_all, gb_asked);
                }
            }
        }
    }
    printf("gradual_burn: %d sets with bones to burn, %d begun, %d flames, %d steps with all alight; %d different\n", sets, begun, flames, all, bad);
    actor_hooks = old;
    vm_w32(X_PLAYER_ACTOR, old_player);
    both_svc_reset();
    free(d);
    return bad != 0;
}

/* ---- look_cmds: the script commands 249, 326-329, 379, 447, 476 -------------------------------------------------
 * Both sides on the same Lua stack with random arguments (wrong types and too few now and then); SetDecal on the
 * level's named objects, with ticks of the marks in between. */
static int test_look_cmds(const char *bundle, int rounds)
{
    uint32_t L = load_snapshot(bundle);
    if (!L) return 1;
    uint8_t *d;
    int start_bad, n = motion_objects(bundle, &d, &start_bad);
    if (n <= 0) return 1;
    look_bindings_install();
    script_state = L;
    world_reset();
    vm_w32(X_GAMEDATA_PTR, GD_FAKE_VA);
    memset(vm_base + GD_FAKE_VA, 0, 0x84 + 0x800 * 4);
    for (int i = 0; i < n; i++) {
        world_register(pobj[i]);
        uint32_t h = vm_u32(xobj[i] + 0x14);
        for (uint32_t k = 0, s = h & 0x7FF; k < 0x800; k++, s = (s + 1) & 0x7FF)
            if (!vm_u32(GD_FAKE_VA + 0x84 + s * 4)) { vm_w32(GD_FAKE_VA + 0x84 + s * 4, xobj[i]); break; }
    }
    static int named[256];
    static char nm[256][64];
    int nn = 0;
    for (int i = 0; i < n && i < 256; i++) {
        snprintf(nm[i], sizeof nm[i], "%s", pobj[i]->name);
        if (nm[i][0] && get_obj(nm[i]) == pobj[i]) named[nn++] = i;
    }
    uint32_t old_world = vm_u32(X_WORLD_DATA);
    vm_w32(X_WORLD_DATA, WC_HEADER_VA);                 /* (a world without nodes: the marks' lists stay empty) */
    memset(vm_base + WC_HEADER_VA, 0, 0x100);
    call_cdecl(recomp_lookup(0x0004DF10u), 0, NULL);
    decals_reset();
    rain_scale_radius(1); rain_set_rate(1); rain_scale_speed(1); rain_scale_alpha(1);
    for (int id = 326; id <= 329; id++) {               /* both start from the factor 1 */
        lua_settop(L, 0);
        lua_pushnumber(L, 1.0f);
        uint32_t a1[1] = { L };
        call_cdecl(recomp_lookup(vm_u32(0x1755E0u + (uint32_t)id * 40 + 36)), 1, a1);
    }
    static const int ids[] = { 326, 327, 328, 329, 379, 447, 476, 476, 476, 249 };
    int bad = 0, marks = 0, ticks = 0;
    long calls[512] = { 0 };
    for (int r = 0; r < rounds && bad < 12; r++) {
        if (rnd() % 4 == 0) {
            uint32_t ms = rnd() % 400;
            call_cdecl(recomp_lookup(0x0004DFB0u), 1, &ms);
            decals_tick((int)ms);
            ticks++;
        }
        int id = ids[rnd() % 10], na = id == 476 ? 5 : id == 447 || id == 249 ? 2 : 1, wrong = rnd() % 25 == 0 ? (int)(rnd() % (uint32_t)na) : -1;
        int give = rnd() % 25 == 0 ? na - 1 : na;
        float v[5] = { rnd() % 6 ? rnd_range(-1, 4) : 0.0f, (float)(rnd() % 4), rnd_range(1, 12), rnd_range(0, 3), rnd_range(0, 3) };
        if (id == 447 || id == 249) v[1] = rnd() % 2 ? 1.0f : 0.0f;
        int who = nn ? named[rnd() % (uint32_t)nn] : 0, nres[2], top[2];
        for (int side = 0; side < 2; side++) {
            lua_settop(L, 0);
            for (int k = 0; k < give; k++) {
                int str = ((id == 476 || id == 249) && k == 0) != (k == wrong);
                if (str) lua_pushstring(L, nn ? nm[who] : "x"); else lua_pushnumber(L, v[k]);
            }
            uint32_t a1[1] = { L };
            if (side == 0) nres[0] = lua_lib[id](L, id);
            else nres[1] = (int)call_cdecl(recomp_lookup(vm_u32(0x1755E0u + (uint32_t)id * 40 + 36)), 1, a1);
            top[side] = lua_gettop(L);
        }
        lua_settop(L, 0);
        calls[id]++;
        const RainData *rd = &level_weather.rain;
        const char *why = NULL;
        if (nres[0] != nres[1] || top[0] != top[1]) why = "the result";
        else if (vm_u32(0x0040F888u) != fb(rd->spawn_radius)) why = "the rain's radius";
        else if (vm_u32(0x0040F838u) != fb(rd->drop_interval)) why = "the rain's rate";
        else if (vm_u32(0x0040F83Cu) != fb(rd->drop_speed)) why = "the rain's speed";
        else if (vm_u32(0x0040F840u) != fb(rd->drop_alpha_top) || vm_u32(0x0040F844u) != fb(rd->drop_alpha_bottom)) why = "the rain's alpha";
        else if (vm_base[0x0018D289u] != weapon_trails_on) why = "the trails' switch";
        else if (vm_base[GD_FAKE_VA + 0x480d] != floor_reflection.on || vm_u32(GD_FAKE_VA + 0x4810) != fb(floor_reflection.height)) why = "the floor";
        else if (nn && (vm_base[xobj[who] + 0x112] & 4) != (pobj[who]->flags102 & 4)) why = "the shimmer";
        else if (vm_i32(0x00410490u) != decal_count) why = "how many marks";
        for (int k = 0; k < decal_count && !why; k++) {
            uint32_t x = 0x0040FA08u + 0xa8u * (uint32_t)k;
            const Decal *m = &decal[k];
            if (vm_u32(x) != fb(m->size) || vm_u32(x + 4) != fb(m->pos[0]) || vm_u32(x + 8) != fb(m->pos[1]) || vm_u32(x + 12) != fb(m->pos[2]) ||
                vm_i32(x + 0x14) != m->hold || vm_i32(x + 0x18) != m->fade || vm_i32(x + 0x1c) != m->slot || vm_i32(x + 0x20) != m->age) why = "a mark";
            marks++;
        }
        if (why) {
            bad++;
            printf("  MISMATCH look_cmds round %d command %d (%g %g %g %g %g): %s (Xbox rate %.9g radius %.9g marks %d, port %.9g %.9g %d)\n", r, id, v[0],
                   v[1], v[2], v[3], v[4], why, rd_f(0x0040F838u), rd_f(0x0040F888u), vm_i32(0x00410490u), rd->drop_interval, rd->spawn_radius, decal_count);
        }
    }
    printf("look_cmds: %d calls (326: %ld, 327: %ld, 328: %ld, 329: %ld, 379: %ld, 447: %ld, 476: %ld, 249: %ld), %d ticks, %d marks compared; %d different\n", rounds,
           calls[326], calls[327], calls[328], calls[329], calls[379], calls[447], calls[476], calls[249], ticks, marks, bad);
    vm_w32(X_WORLD_DATA, old_world);
    weapon_trails_on = 1;
    decals_reset();
    free(d);
    return bad != 0;
}
