/* The gameplay databases - see gamedb.h. Each record type has its defaults (the record's
 * initialize) and a field table in the original's order (a name looked up twice is listed
 * twice, like ENEMY_DAMAGE_SOUND_ID and ENEMY_DAMAGE_PARTICLE_ID in the enemy loader).
 * Quirks kept: a text field whose offset lies outside the asset is copied from wherever it
 * points in the original (the port stops at the asset's end); the blast database's five
 * immunity flags are read as flags and packed into +0x48; FROM_ANIM_ID ("-1", "34", ...) is
 * split at every character that is neither a digit nor '-', each piece read with atoi - so
 * "string" gives seven zeros (the letters and the end); more than 8 numbers run over the
 * record's later fields (and into the next record); a record without the field reads the
 * previous record's text again (the first one: whatever was on the stack - here, nothing).
 * Pieces longer than 3 characters would overrun the original's 4-byte buffer; none exist.
 */
#include "gamedb.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

GameDb gamedb[GDB_COUNT];

_Static_assert(sizeof(EnemyRecord) == 0x178, "ClEnemyRecord");
_Static_assert(sizeof(WeaponRecord) == 0xb0, "ClWeaponRecord");
_Static_assert(sizeof(BlastRecord) == 0x4c, "blast record");
_Static_assert(sizeof(LinkedAnimRecord) == 0x6c, "linked-animation record");
_Static_assert(sizeof(ProjectileRecord) == 0x40, "projectile record");
_Static_assert(sizeof(PickupRecord) == 0x40, "pickup record");
_Static_assert(sizeof(UpgradeRecord) == 0x34, "upgrade record");

enum { F_VAL, F_FLAG, F_NAME, F_ANIMS, F_IMMUNE };
typedef struct { const char *name; uint16_t off; uint8_t kind; } Field;

#define V(n, o) { n, o, F_VAL }
#define B(n, o) { n, o, F_FLAG }

static const Field enemy_fields[] = {
    { "ENEMY_NAME", 0, F_NAME }, V("ENEMY_ID", 0x20), V("ENEMY_MAX_HP", 0x24), V("ENEMY_MAX_ARMOR", 0x28),
    V("ENEMY_MAX_ARROWS", 0x2c), V("ENEMY_DAMAGE_PARTICLE_ID", 0x4c), V("ENEMY_DAMAGE_SOUND_ID", 0x60),
    V("ENEMY_ARROW_TYPE", 0xa0), V("ENEMY_EXPERIENCE", 0xa4), V("ENEMY_SPECIAL_POINTS", 0xa8),
    V("ENEMY_NUM_DAM_STATES", 0xac), V("ENEMY_DAMAGED_HP", 0x30), V("ENEMY_DAMAGEDMESH2_HP", 0x34),
    V("ENEMY_DAMAGEDMESH3_HP", 0x38), V("ENEMY_DAMAGEDTEXTURE1_HP", 0x3c), V("ENEMY_DAMAGEDTEXTURE2_HP", 0x40),
    V("ENEMY_DAMAGEDTEXTURE3_HP", 0x44), V("ENEMY_DAMAGEDTEXTURE4_HP", 0x48), V("ENEMY_DAMAGE_SOUND_ID", 0x60),
    V("ENEMY_DAMAGE_SOUND2_ID", 0x64), V("ENEMY_DAMAGE_SOUND3_ID", 0x68), V("ENEMY_DAMAGE_SOUND4_ID", 0x6c),
    V("ENEMY_DAMAGE_SOUND5_ID", 0x70), V("ENEMY_DAMAGE_SOUND_CHANCE", 0x74), V("ENEMY_DAMAGE_SOUND_CHANCE2", 0x78),
    V("ENEMY_DAMAGE_SOUND_CHANCE3", 0x7c), V("ENEMY_DAMAGE_SOUND_CHANCE4", 0x80), V("ENEMY_DAMAGE_SOUND_CHANCE5", 0x84),
    V("ENEMY_DAMAGE_SOUND_PITCH", 0x88), V("ENEMY_DAMAGE_SOUND_PITCH2", 0x8c), V("ENEMY_DAMAGE_SOUND_PITCH3", 0x90),
    V("ENEMY_DAMAGE_SOUND_PITCH4", 0x94), V("ENEMY_DAMAGE_SOUND_PITCH5", 0x98), V("ENEMY_DAMAGE_PARTICLE_ID", 0x4c),
    V("ENEMY_DAMAGE2_PARTICLE_ID", 0x50), V("ENEMY_DAMAGE3_PARTICLE_ID", 0x54), V("ENEMY_DAMAGE4_PARTICLE_ID", 0x58),
    V("ENEMY_DAMAGE5_PARTICLE_ID", 0x5c), V("ENEMY_COLLISION_RADIUS", 0x9c), V("ENEMY_KB_DIST", 0xc4),
    V("ENEMY_VISION_RANGE", 0xc8), V("ENEMY_HEARING_RANGE", 0xcc), V("ENEMY_MISSILE_RANGE", 0xd0),
    V("ENEMY_FAR_ENGAGE_RANGE", 0xd4), V("ENEMY_NEAR_ENGAGE_RANGE", 0xd8), V("ENEMY_ATTACKER_RANGE", 0xdc),
    V("ENEMY_MELEE_RANGE1", 0xe0), V("ENEMY_MELEE_RANGE2", 0xe4), V("ENEMY_MELEE_RANGE3", 0xe8),
    V("ENEMY_NEAREST_RANGE", 0xf4), V("LEADER_2FAR_RANGE", 0xf8), V("LEADER_GOOD_RANGE", 0xfc),
    V("LEADER_NEAREST_RANGE", 0x100), B("ENEMY_IGNORE_HEIGHT_DIFF", 0x104), B("ENEMY_IS_RIDER", 0x105),
    V("ENEMY_PERIPH_RANGE", 0x108), V("ENEMY_CENTRAL_CONE_RANGE", 0x10c), V("ENEMY_REACTION_SPEED", 0x110),
    V("ENEMY_TURN_RATE", 0xb8), V("ENEMY_ANIM_SPEED", 0xbc), V("ENEMY_ANIM_VARIANCE", 0xc0),
    V("ENEMY_ATTACKER_VALUE", 0x114), B("ENEMY_KNOCK_ARAGORN", 0x118), B("ENEMY_KNOCKED_DOWN", 0x119),
    B("ENEMY_GROUND_ATTACK", 0x11a), B("ENEMY_CAN_DEFEND", 0x11b), B("ENEMY_DAMAGE_DEBRIS", 0x11c),
    B("ENEMY_DAMAGE_DECALS", 0x11d), B("ENEMY_DAMAGE_ALLIES", 0x11e), B("ENEMY_TARGET_ALLIES", 0x11f),
    V("ENEMY_EXPLOSION_TYPE", 0x120), V("ENEMY_DESTROY_PARTICLE_ID", 0x124), V("ENEMY_BLOOD_PIERCE_PARTICLE_ID", 0x128),
    V("ENEMY_BLOOD_SLASH_PARTICLE_ID", 0x12c), V("ENEMY_DESTROY_SOUND_ID", 0x130), V("ENEMY_LINKATTACK_BLOCK_TIME", 0x138),
    V("ENEMY_SIZE_VARIANCE", 0x144), V("ENEMY_MAX_ATTACKERS", 0x134), V("ENEMY_BREATH_PARTICLE_ID", 0x148),
    V("ENEMY_BREATH_FREQUENCY", 0x14c), B("ENEMY_TARGETED_BY_GOOD", 0x150), B("ENEMY_TARGETED_BY_BAD", 0x151),
    B("ENEMY_TARGETED_BY_FELLOWSHIP", 0x152), B("ENEMY_TARGETED_BY_BOSS", 0x153), B("ENEMY_TARGETED_BY_PLAYER", 0x154),
    V("ENEMY_TARGET_VALUE", 0x158), V("ENEMY_ATTACK_VALUE", 0x15c), V("ENEMY_MASS", 0x160),
    V("ENEMY_FIRE_DAMAGE", 0x16c), V("ENEMY_FIRE_INTERVAL", 0x170), V("ENEMY_FIRE_DURATION", 0x174),
    V("ENEMY_MELEE_TARGETING_RANGE", 0xec), V("ENEMY_RANGED_TARGETING_RANGE", 0xf0),
    V("ENEMY_RANGED_TARGETING_MULT", 0x13c), V("ENEMY_PERFECT_MULT", 0x140), V("ENEMY_OPPONENT_TYPE", 0x164),
    B("ENEMY_IGNORE_KILLING_BLOW_MSG", 0x168),
};

static const Field weapon_fields[] = {
    { "WEAPON_NAME", 0, F_NAME }, V("WEAPON_ID", 0x20), V("WEAPON_DAMAGE", 0x24), V("WEAPON_HIT_POINTS", 0x28),
    V("WEAPON_RUMBLE_TYPE", 0x2c), V("WEAPON_RUMBLE_INTENSITY", 0x30), V("WEAPON_RUMBLE_DURATION", 0x34),
    V("WEAPON_BLOCK_RUMBLE_TYPE", 0x38), V("WEAPON_BLOCK_RUMBLE_INTENSITY", 0x3c), V("WEAPON_BLOCK_RUMBLE_DURATION", 0x40),
    V("WEAPON_MIN_EXTENTS", 0x44), V("WEAPON_MAX_EXTENTS", 0x48), V("WEAPON_NUM_SAMPLES", 0x4c),
    V("WEAPON_TRAIL_DURATION", 0x50), V("WEAPON_TRAIL_MIN_EXTENTS", 0x54), V("WEAPON_TRAIL_MAX_EXTENTS", 0x58),
    V("WEAPON_TRAIL_TOP_LEFT_RED", 0x5c), V("WEAPON_TRAIL_TOP_LEFT_GREEN", 0x60), V("WEAPON_TRAIL_TOP_LEFT_BLUE", 0x64),
    V("WEAPON_TRAIL_TOP_LEFT_ALPHA", 0x68), V("WEAPON_TRAIL_BOTTOM_LEFT_RED", 0x6c), V("WEAPON_TRAIL_BOTTOM_LEFT_GREEN", 0x70),
    V("WEAPON_TRAIL_BOTTOM_LEFT_BLUE", 0x74), V("WEAPON_TRAIL_BOTTOM_LEFT_ALPHA", 0x78), V("WEAPON_TRAIL_TOP_RIGHT_RED", 0x7c),
    V("WEAPON_TRAIL_TOP_RIGHT_GREEN", 0x80), V("WEAPON_TRAIL_TOP_RIGHT_BLUE", 0x84), V("WEAPON_TRAIL_TOP_RIGHT_ALPHA", 0x88),
    V("WEAPON_TRAIL_BOTTOM_RIGHT_RED", 0x8c), V("WEAPON_TRAIL_BOTTOM_RIGHT_GREEN", 0x90),
    V("WEAPON_TRAIL_BOTTOM_RIGHT_BLUE", 0x94), V("WEAPON_TRAIL_BOTTOM_RIGHT_ALPHA", 0x98),
    V("WEAPON_BLOCK_SOUND_ID", 0x9c), V("WEAPON_BLOCK_SOUND_FALLOFF", 0xa0), V("WEAPON_BLOCK_SPEED_PARTICLE_ID", 0xa4),
    V("WEAPON_BLOCK_DAMAGE_PARTICLE_ID", 0xa8), V("WEAPON_BLOCK_PROJECTILE_PARTICLE_ID", 0xac),
};

static const Field blast_fields[] = {
    { "BLAST_NAME", 0, F_NAME }, V("BLAST_ID", 0x20), V("BLAST_MAX_DAMAGE", 0x24), V("BLAST_AMB_PRESSURE", 0x28),
    V("BLAST_PEAK_PRESSURE", 0x2c), V("BLAST_PRESSURE_DECAY", 0x30), V("BLAST_SPEED", 0x34),
    V("BLAST_SURFACE_AREA", 0x38), V("BLAST_INFLECT_TIME", 0x3c), V("BLAST_TERMINATE_TIME", 0x40),
    V("BLAST_MAX_RADIUS", 0x44),
    { "BLAST_OWNER_IMMUNE", 0, F_IMMUNE }, { "BLAST_HERO_IMMUNE", 1, F_IMMUNE },
    { "BLAST_FELLOWSHIP_IMMUNE", 2, F_IMMUNE }, { "BLAST_NPC_IMMUNE", 3, F_IMMUNE },
    { "BLAST_ENEMY_IMMUNE", 4, F_IMMUNE },
};

static const Field linked_fields[] = {
    V("MY_ENEMY_ID", 0x00), V("VICTIM_ENEMY_ID", 0x04), V("ATTACKER_ENEMY_ID", 0x08), V("LINKED_ANIM_TYPE", 0x0c),
    V("LINKED_ANIM_ID", 0x10), V("IDEAL_DIST", 0x14), V("MIN_DIST_THRESH", 0x18), V("MAX_DIST_THRESH", 0x1c),
    V("IDEAL_FACING", 0x20), V("MIN_FACING_THRESH", 0x24), V("MAX_FACING_THRESH", 0x28), V("TRANSITION_TIME", 0x2c),
    V("TIME_FACTOR", 0x30), V("CYCLELOCK_TYPE", 0x34), V("MIN_ANIM_WINDOW", 0x5c), V("MAX_ANIM_WINDOW", 0x60),
    B("SNAP_POSITION", 0x64), V("HEIGHT_THRESHOLD", 0x68), { "FROM_ANIM_ID", 0x38, F_ANIMS },
};

static const Field projectile_fields[] = {
    V("PROJECTILE_ID", 0x00), V("PROJECTILE_TYPE", 0x04), V("PROJECTILE_GRAVITY", 0x08), V("PROJECTILE_LENGTH", 0x0c),
    V("PROJECTILE_RANGE", 0x10), V("PROJECTILE_MAX_LIFETIME", 0x14), V("PROJECTILE_INITIAL_DAMPEN", 0x18),
    V("PROJECTILE_TIP_DAMPEN", 0x1c), V("PROJECTILE_TAIL_DAMPEN", 0x20), V("PROJECTILE_FLY_TYPE", 0x24),
    V("PROJECTILE_DAMAGE", 0x28), V("PROJECTILE_FLYPARTICLEID", 0x2c), V("PROJECTILE_IMPACTEXPLOSIONID", 0x30),
    V("PROJECTILE_IMPACTPARTICLEID", 0x34), V("PROJECTILE_IMPACTSOUNDID", 0x38), V("PROJECTILE_PERCENTFIRECHANCE", 0x3c),
};

static const Field pickup_fields[] = {
    { "PICKUP_NAME", 0, F_NAME }, V("HEALING_HEAL", 0x24), V("ORC_DRAUGHT", 0x28), V("CAKE_HEAL", 0x2c),
    V("CAKE", 0x30), V("SMALL_ARROWS", 0x34), V("LARGE_ARROWS", 0x38), V("ELF_STONE", 0x3c),
};

static const Field upgrade_fields[] = {
    { "UPGRADE_NAME", 0, F_NAME }, V("UPGRADE_ID", 0x20), V("UPGRADE_PRICE", 0x24), V("UPGRADE_HITVALUE", 0x28),
    V("UPGRADE_HITMULT", 0x2c), V("UPGRADE_HITMULT2", 0x30),
};

#undef V
#undef B

typedef struct {
    int tag, size;
    const Field *fields;
    int nfields;
    void (*init)(uint8_t *r);
} DbDesc;

static void w32(uint8_t *r, int off, uint32_t v) { memcpy(r + off, &v, 4); }
static void wf(uint8_t *r, int off, float v) { memcpy(r + off, &v, 4); }

static void enemy_init(uint8_t *r)                                           /* 0x6cb00 */
{
    static const struct { uint16_t off; uint32_t v; } I[] = {
        { 0x24, 1 }, { 0x28, 0 }, { 0x2c, 0 }, { 0xac, 0 }, { 0x74, 0x3f800000 }, { 0x124, ~0u }, { 0x130, ~0u },
        { 0x9c, 0x40000000 }, { 0xa0, 0 }, { 0xb0, 0 }, { 0xb4, 0 }, { 0xb8, 0x42a00000 }, { 0xbc, 0x3f800000 },
        { 0xc0, 0 }, { 0xc8, 0x42000000 }, { 0xcc, 0x42000000 }, { 0xd0, 0x42000000 }, { 0xd4, 0x42000000 },
        { 0xd8, 0x42000000 }, { 0xdc, 0x42000000 }, { 0xe0, 0x41000000 }, { 0xe4, 0 }, { 0xe8, 0 },
        { 0xec, 0x41a00000 }, { 0xf0, 0x42c80000 }, { 0xf4, 0x42000000 }, { 0xf8, 0x42000000 },
        { 0xfc, 0x41200000 }, { 0x100, 0x40800000 }, { 0x134, 10 }, { 0x114, 0x3f800000 },
        { 0x108, 0x42000000 }, { 0x10c, 0x42000000 }, { 0x110, 0x42000000 }, { 0x120, ~0u }, { 0x128, 0x42 },
        { 0x12c, 0x41 }, { 0x158, 0x3f800000 }, { 0x14c, 0x3f800000 }, { 0x170, 0x3f800000 },
        { 0x13c, 0x3f800000 }, { 0x140, 0x3f800000 }, { 0x164, 1 }, { 0x138, 0x40a00000 },
        { 0x15c, 0x3f666666 }, { 0x160, 0xbf800000 }, { 0x144, 0 }, { 0x148, 0xb0 }, { 0x16c, 0x14 },
        { 0x174, 0x41700000 }, { 0xa4, 0 },
    };
    for (int o = 0x30; o <= 0x48; o += 4) w32(r, o, ~0u);          /* the damage-state HPs */
    for (int o = 0x4c; o <= 0x70; o += 4) w32(r, o, ~0u);          /* particles, sounds */
    for (int o = 0x78; o <= 0x98; o += 4) w32(r, o, 0);            /* chances 2-5, pitches */
    for (unsigned i = 0; i < sizeof I / sizeof *I; i++) w32(r, I[i].off, I[i].v);
    memset(r + 0x118, 0, 8);
    r[0x104] = r[0x105] = 0;
    memset(r + 0x150, 1, 5);
    r[0x168] = 0;
}

static void weapon_init(uint8_t *r)                                          /* 0x6ddc0 */
{
    for (int o = 0x24; o <= 0xac; o += 4) w32(r, o, 0);
    w32(r, 0x24, 0x14);
    w32(r, 0x28, 1);
    wf(r, 0x48, 5.0f);
    w32(r, 0x4c, 5);
    w32(r, 0x9c, 0xac);
    wf(r, 0xa0, -1.0f);
    w32(r, 0xa4, 0x5a);
    w32(r, 0xa8, 0x55);
    w32(r, 0xac, 0x48);
}

static void blast_init(uint8_t *r)                                           /* 0x6c1c0 */
{
    r[0] = 0;
    for (int o = 0x20; o <= 0x44; o += 4) w32(r, o, 0);
    r[0x48] = 0;   /* (the low byte; the flags are packed in after the fields) */
}

static void linked_init(uint8_t *r)                                          /* 0x6d1c0 */
{
    static const uint32_t I[14] = { ~0u, ~0u, ~0u, 0, ~0u, 0, 0, 0, 0, 0, 0, 0, 0x3f800000, 0 };
    for (int i = 0; i < 14; i++) w32(r, 4 * i, I[i]);
    w32(r, 0x5c, 0);
    wf(r, 0x60, -1.0f);
    r[0x64] = 0;
    wf(r, 0x68, 1.0f);
    for (int o = 0x38; o < 0x58; o += 4) w32(r, o, ~0u);
}

static void projectile_init(uint8_t *r)                                      /* 0x6d6d0 */
{
    static const uint32_t I[16] = { ~0u, 0, 0x42000000, 0x40000000, 0x42960000, 0x40a00000, 0x40066666,
                                    0x3fe66666, 0x40066666, 0, 0, ~0u, ~0u, ~0u, ~0u, 0 };
    for (int i = 0; i < 16; i++) w32(r, 4 * i, I[i]);
}

static void pickup_init(uint8_t *r)                                          /* 0x6d460 */
{
    r[0] = 0;
    for (int o = 0x20; o <= 0x3c; o += 4) w32(r, o, 0);
}

static void upgrade_init(uint8_t *r)                                         /* 0x6d950 */
{
    r[0] = 0;
    for (int o = 0x20; o <= 0x30; o += 4) w32(r, o, 0);
}

#define N(a) (int)(sizeof a / sizeof *a)
static const DbDesc dbs[GDB_COUNT] = {
    [GDB_ENEMY]       = { 910, 0x178, enemy_fields, N(enemy_fields), enemy_init },
    [GDB_WEAPON]      = { 920, 0xb0, weapon_fields, N(weapon_fields), weapon_init },
    [GDB_LINKED_ANIM] = { 930, 0x6c, linked_fields, N(linked_fields), linked_init },
    [GDB_BLAST]       = { 940, 0x4c, blast_fields, N(blast_fields), blast_init },
    [GDB_PICKUP]      = { 960, 0x40, pickup_fields, N(pickup_fields), pickup_init },
    [GDB_PROJECTILE]  = { 970, 0x40, projectile_fields, N(projectile_fields), projectile_init },
    [GDB_UPGRADE]     = { 980, 0x34, upgrade_fields, N(upgrade_fields), upgrade_init },
};
#undef N

int gamedb_tag(int db) { return db >= 0 && db < GDB_COUNT ? dbs[db].tag : -1; }
int gamedb_record_size(int db) { return db >= 0 && db < GDB_COUNT ? dbs[db].size : 0; }

uint32_t gamedb_hash(const char *name)
{
    uint32_t h = 0;
    for (const uint8_t *p = (const uint8_t *)name; *p; p++)
        h = h + (h << (*p & 7)) + (uint32_t)(int32_t)(int8_t)*p;
    return h;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* the field's value in a record of n {hash, value} pairs: 1 = found */
static int find(const uint8_t *pairs, int n, uint32_t hash, uint32_t *value)
{
    for (int i = 0; i < n; i++)
        if (rd32(pairs + 8u * (uint32_t)i) == hash) {
            *value = rd32(pairs + 8u * (uint32_t)i + 4);
            return 1;
        }
    return 0;
}

static int atoi_game(const char *s)                                          /* (0x100231) */
{
    int neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    int v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

/* FROM_ANIM_ID: the numbers go to +0x38, +0x3c, ... with no limit - past 8 they run over the
 * record's later fields and on into the next record (cut here at the end of the array) */
static void parse_anims(uint8_t *r, const uint8_t *end, int off, const char *text)
{
    int n = 0, k = 0;
    char acc[16] = { 0 };
    size_t len = strlen(text) + 1;   /* the end counts as a separator */
    if (len == 1) len = 0;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (!(c >= '0' && c <= '9') && c != '-') {
            int32_t v = atoi_game(acc);
            if (r + off + 4 * n + 4 <= end) memcpy(r + off + 4 * n, &v, 4);
            n++;
            k = 0;
            memset(acc, 0, sizeof acc);
        } else if (k < (int)sizeof acc - 1) {
            acc[k++] = c;
        }
    }
    int32_t cnt = n;
    memcpy(r + 0x58, &cnt, 4);
}

int gamedb_load(int db, const uint8_t *data, uint32_t size)
{
    if (db < 0 || db >= GDB_COUNT || !data || size < 0x14) return 0;
    const DbDesc *d = &dbs[db];
    GameDb *g = &gamedb[db];
    g->header = data;
    if (memcmp(data, "DBDB", 4) != 0 || rd32(data + 4) != 1) return 0;
    int32_t count = (int32_t)rd32(data + 0xc);
    free(g->records);
    g->records = calloc(count > 0 ? (size_t)count : 1, (size_t)d->size);
    g->count = count;
    if (!g->records) { g->count = 0; return 0; }
    uint32_t at = rd32(data + 0x10);
    const uint8_t *end = (const uint8_t *)g->records + (size_t)count * (size_t)d->size;
    char anims[0x40] = { 0 };   /* FROM_ANIM_ID's text: kept from the record before when missing */
    for (int32_t i = 0; i < count; i++) {
        uint8_t *r = (uint8_t *)g->records + (size_t)i * (size_t)d->size;
        d->init(r);
        if (at + 4 > size) break;
        int n = (int)rd32(data + at);
        const uint8_t *pairs = data + at + 4;
        if (n < 0 || at + 4 + 8u * (uint32_t)n > size) break;
        uint8_t immune = 0;
        for (int f = 0; f < d->nfields; f++) {
            const Field *fd = &d->fields[f];
            uint32_t v;
            if (!find(pairs, n, gamedb_hash(fd->name), &v)) continue;
            switch (fd->kind) {
            case F_VAL: w32(r, fd->off, v); break;
            case F_FLAG: r[fd->off] = v != 0; break;
            case F_IMMUNE: if (v) immune |= (uint8_t)(1u << fd->off); break;
            case F_NAME:
            case F_ANIMS: {
                char text[0x40] = { 0 };
                for (uint32_t k = 0; k + 1 < sizeof text && v + k < size && data[v + k]; k++) text[k] = (char)data[v + k];
                if (fd->kind == F_NAME) {   /* (no bound in the original: a long name runs on) */
                    size_t len = strlen(text) + 1;
                    memcpy(r, text, len < (size_t)d->size ? len : (size_t)d->size);
                } else {
                    memcpy(anims, text, sizeof anims);
                }
                break;
            }
            }
        }
        if (db == GDB_BLAST) r[0x48] = (uint8_t)((r[0x48] & 0xe0) | immune);
        if (db == GDB_LINKED_ANIM) parse_anims(r, end, 0x38, anims);   /* (every record, found or not) */
        at += 4 + 8u * (uint32_t)n;
    }
    return 1;
}

void gamedb_initialize(int db)
{
    if (db < 0 || db >= GDB_COUNT) return;
    free(gamedb[db].records);
    gamedb[db] = (GameDb){ 0 };
}

void gamedb_free(void)
{
    for (int i = 0; i < GDB_COUNT; i++) gamedb_initialize(i);
}

static const void *find_record(int db, int id, int id_off)
{
    if (id == -1) return NULL;
    const GameDb *g = &gamedb[db];
    for (int32_t i = 0; i < g->count; i++) {
        const uint8_t *r = (const uint8_t *)g->records + (size_t)i * (size_t)dbs[db].size;
        if ((int32_t)rd32(r + id_off) == id) return r;
    }
    return NULL;
}

const EnemyRecord *enemy_db_record(int id)                                   /* 0x22c3d0 */
{
    return (const EnemyRecord *)find_record(GDB_ENEMY, id, 0x20);
}

const WeaponRecord *weapon_db_record(int id)                                 /* 0x242880 */
{
    return (const WeaponRecord *)find_record(GDB_WEAPON, id, 0x20);
}

const UpgradeRecord *upgrade_db_record(int id)                               /* 0x6d910 */
{
    return (const UpgradeRecord *)find_record(GDB_UPGRADE, id, 0x20);
}

const PickupRecord *pickup_db_record(int id)                                 /* 0x6d420 */
{
    return (const PickupRecord *)find_record(GDB_PICKUP, id, 0x20);
}

const BlastRecord *blast_db_record(int id)                                   /* 0x6c180 */
{
    return (const BlastRecord *)find_record(GDB_BLAST, id, 0x20);
}

const ProjectileRecord *projectile_db_record(int type)                      /* 0x6d690 */
{
    const GameDb *g = &gamedb[GDB_PROJECTILE];   /* by PROJECTILE_TYPE (+0x04), -1 included */
    for (int32_t i = 0; i < g->count; i++) {
        const ProjectileRecord *r = (const ProjectileRecord *)g->records + i;
        if (r->type == type) return r;
    }
    return NULL;
}

const uint8_t *enemy_db_bytes(int id) { return (const uint8_t *)enemy_db_record(id); }

void gamedb_load_bundle(const uint8_t *const *data, const uint32_t *size, const int *tag, int n)
{
    for (int i = 0; i < n; i++)
        for (int db = 0; db < GDB_COUNT; db++)
            if (tag[i] == dbs[db].tag) {
                gamedb_initialize(db);
                gamedb_load(db, data[i], size[i]);
            }
}
