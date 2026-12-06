/* The gameplay databases ("DBDB" assets, bundle tags 910-980): enemies, weapons, linked
 * animations, blasts, pickups, projectiles, upgrades.
 *
 * Replaces (PS2 / Xbox): ClEnemyDB::initialize / load / getEnemyRecord 0x22f3d0 / 0x22c440 /
 * 0x22c3d0 (Xbox 0x6c1f0 / 0x6c270), ClEnemyRecord::initialize 0x22c1c0 / 0x6cb00; ClWeaponDB
 * 0x243be0 / 0x2428f0 / 0x242880 (Xbox 0x6d970 / 0x6d9f0), ClWeaponRecord::initialize 0x2427c0
 * / 0x6ddc0; the Xbox loaders of the blast (0x6be20 / 0x6bf00, record init 0x6c1c0), linked-
 * animation (0x6cd50 / 0x6ce30, 0x6d1c0), projectile (0x6d480 / 0x6d490, 0x6d6d0), pickup
 * (0x6d220 / 0x6d2a0, 0x6d460) and upgrade (0x6d730 / 0x6d7b0, 0x6d950) databases, and their
 * field look-ups (0x6be30 value, 0x6cdd0 flag, 0x6c200 & co. name, 0x6cd60 text).
 *
 * File: 'DBDB', u32 version 1, ..., +0x0c u32 record count, +0x10 u32 offset of the records;
 * each record = u32 n, then n x {u32 field-name hash, u32 value (or text offset from the file
 * start)}. A field is found by hashing its name (h = h + (h << (c & 7)) + c over the bytes,
 * signed); fields not in a record keep the record's defaults. Records are kept in the game's
 * own layout (the same on PS2 and Xbox).
 */
#ifndef LOTR_GAMEDB_H
#define LOTR_GAMEDB_H

#include <stdint.h>

typedef struct {                /* ClEnemyRecord, 0x178 bytes */
    char name[0x20];            /* +0x00 ENEMY_NAME */
    int32_t id;                 /* +0x20 ENEMY_ID */
    int32_t max_hp;             /* +0x24 */
    int32_t max_armor;          /* +0x28 */
    int32_t max_arrows;         /* +0x2c */
    int32_t damaged_hp[7];      /* +0x30: DAMAGED_HP, DAMAGEDMESH2/3_HP, DAMAGEDTEXTURE1-4_HP */
    int32_t damage_particle[5]; /* +0x4c: ENEMY_DAMAGE(2-5)_PARTICLE_ID */
    int32_t damage_sound[5];    /* +0x60 */
    float damage_sound_chance[5]; /* +0x74 */
    float damage_sound_pitch[5];  /* +0x88 */
    float collision_radius;     /* +0x9c */
    int32_t arrow_type;         /* +0xa0 */
    int32_t experience;         /* +0xa4 */
    int32_t special_points;     /* +0xa8 */
    int32_t num_dam_states;     /* +0xac */
    uint32_t b0, b4;            /* +0xb0, +0xb4 (defaults only) */
    float turn_rate;            /* +0xb8 */
    float anim_speed;           /* +0xbc */
    float anim_variance;        /* +0xc0 */
    float kb_dist;              /* +0xc4 */
    float vision_range;         /* +0xc8 */
    float hearing_range;        /* +0xcc */
    float missile_range;        /* +0xd0 */
    float far_engage_range;     /* +0xd4 */
    float near_engage_range;    /* +0xd8 */
    float attacker_range;       /* +0xdc */
    float melee_range[3];       /* +0xe0 */
    float melee_targeting_range;  /* +0xec */
    float ranged_targeting_range; /* +0xf0 */
    float nearest_range;        /* +0xf4 */
    float leader_too_far;       /* +0xf8 LEADER_2FAR_RANGE */
    float leader_good;          /* +0xfc */
    float leader_nearest;       /* +0x100 */
    uint8_t ignore_height_diff; /* +0x104 */
    uint8_t is_rider;           /* +0x105 */
    uint8_t pad106[2];
    float periph_range;         /* +0x108 */
    float central_cone_range;   /* +0x10c */
    float reaction_speed;       /* +0x110 */
    float attacker_value;       /* +0x114 */
    uint8_t knock_aragorn;      /* +0x118 */
    uint8_t knocked_down;       /* +0x119 */
    uint8_t ground_attack;      /* +0x11a */
    uint8_t can_defend;         /* +0x11b */
    uint8_t damage_debris;      /* +0x11c */
    uint8_t damage_decals;      /* +0x11d */
    uint8_t damage_allies;      /* +0x11e */
    uint8_t target_allies;      /* +0x11f (ClTargetDetector: "checks annoying allies") */
    int32_t explosion_type;     /* +0x120 */
    int32_t destroy_particle;   /* +0x124 */
    int32_t blood_pierce_particle; /* +0x128 */
    int32_t blood_slash_particle;  /* +0x12c */
    int32_t destroy_sound;      /* +0x130 */
    int32_t max_attackers;      /* +0x134 */
    float linkattack_block_time;  /* +0x138 */
    float ranged_targeting_mult;  /* +0x13c */
    float perfect_mult;         /* +0x140 */
    float size_variance;        /* +0x144 */
    int32_t breath_particle;    /* +0x148 */
    float breath_frequency;     /* +0x14c */
    uint8_t targeted_by[5];     /* +0x150: GOOD, BAD, FELLOWSHIP, BOSS, PLAYER */
    uint8_t pad155[3];
    float target_value;         /* +0x158 */
    float attack_value;         /* +0x15c */
    float mass;                 /* +0x160 */
    int32_t opponent_type;      /* +0x164 */
    uint8_t ignore_killing_blow_msg; /* +0x168 */
    uint8_t pad169[3];
    int32_t fire_damage;        /* +0x16c */
    float fire_interval;        /* +0x170 */
    float fire_duration;        /* +0x174 */
} EnemyRecord;

typedef struct {                /* ClWeaponRecord, 0xb0 bytes */
    char name[0x20];            /* +0x00 */
    int32_t id;                 /* +0x20 */
    int32_t damage;             /* +0x24 */
    int32_t hit_points;         /* +0x28 */
    int32_t rumble[6];          /* +0x2c: RUMBLE_TYPE / INTENSITY / DURATION, BLOCK_ the same */
    float min_extents;          /* +0x44 (along the blade: ClSparks, Weapon2World) */
    float max_extents;          /* +0x48 */
    int32_t num_samples;        /* +0x4c */
    float trail_duration;       /* +0x50 */
    float trail_min_extents;    /* +0x54 */
    float trail_max_extents;    /* +0x58 */
    float trail_rgba[4][4];     /* +0x5c: top left, bottom left, top right, bottom right */
    int32_t block_sound;        /* +0x9c */
    float block_sound_falloff;  /* +0xa0 */
    int32_t block_speed_particle;      /* +0xa4 */
    int32_t block_damage_particle;     /* +0xa8 */
    int32_t block_projectile_particle; /* +0xac */
} WeaponRecord;

typedef struct {                /* blast record, 0x4c bytes */
    char name[0x20];            /* +0x00 */
    int32_t id;                 /* +0x20 */
    float max_damage, amb_pressure, peak_pressure, pressure_decay, speed, surface_area,
          inflect_time, terminate_time, max_radius;   /* +0x24 .. +0x44 */
    uint32_t immune;            /* +0x48: bits 0-4 OWNER, HERO, FELLOWSHIP, NPC, ENEMY */
} BlastRecord;

typedef struct {                /* linked-animation record, 0x6c bytes */
    int32_t my_enemy, victim_enemy, attacker_enemy;   /* +0x00 */
    int32_t type, anim;                               /* +0x0c LINKED_ANIM_TYPE / _ID */
    float ideal_dist, min_dist, max_dist;             /* +0x14 */
    float ideal_facing, min_facing, max_facing;       /* +0x20 */
    float transition_time, time_factor;               /* +0x2c */
    int32_t cyclelock_type;                           /* +0x34 */
    int32_t from_anim[8];       /* +0x38: FROM_ANIM_ID, a text list of numbers */
    int32_t from_anims;         /* +0x58 */
    float min_window, max_window;                     /* +0x5c */
    uint8_t snap_position;      /* +0x64 */
    uint8_t pad65[3];
    float height_threshold;     /* +0x68 */
} LinkedAnimRecord;

typedef struct {                /* projectile record, 0x40 bytes */
    int32_t id, type;           /* +0x00 */
    float gravity, length, range, max_lifetime, initial_dampen, tip_dampen, tail_dampen; /* +0x08 */
    int32_t fly_type, damage, fly_particle, impact_explosion, impact_particle, impact_sound,
            fire_chance;        /* +0x24 .. +0x3c */
} ProjectileRecord;

typedef struct {                /* pickup record, 0x40 bytes */
    char name[0x20];            /* +0x00 */
    int32_t i20;                /* +0x20 */
    int32_t healing_heal, orc_draught, cake_heal, cake, small_arrows, large_arrows, elf_stone; /* +0x24 */
} PickupRecord;

typedef struct {                /* upgrade record, 0x34 bytes */
    char name[0x20];            /* +0x00 */
    int32_t id, price;          /* +0x20 */
    int32_t hit_value;          /* +0x28 */
    float hit_mult, hit_mult2;  /* +0x2c */
} UpgradeRecord;

enum { GDB_ENEMY, GDB_WEAPON, GDB_LINKED_ANIM, GDB_BLAST, GDB_PICKUP, GDB_PROJECTILE, GDB_UPGRADE,
       GDB_COUNT };

typedef struct {
    const uint8_t *header;      /* the asset (texts are offsets from it) */
    void *records;              /* count x the record size */
    int32_t count;
} GameDb;

extern GameDb gamedb[GDB_COUNT];

/* the bundle tag of each database (910 ... 980) and its record size */
int gamedb_tag(int db);
int gamedb_record_size(int db);
void gamedb_initialize(int db);                    /* initialize: nothing loaded */
/* load: 1 = loaded; 0 = not a DBDB version 1 asset (the old records stay). `data` must stay
 * valid: the database keeps pointing into it */
int gamedb_load(int db, const uint8_t *data, uint32_t size);
void gamedb_free(void);
uint32_t gamedb_hash(const char *name);           /* the field-name hash */

const EnemyRecord *enemy_db_record(int id);        /* ClEnemyDB::getEnemyRecord (NULL = none) */
const WeaponRecord *weapon_db_record(int id);      /* ClWeaponDB::getWeaponRecord */
const UpgradeRecord *upgrade_db_record(int id);    /* ClUpgradeDB::getUpgradeRecord (Xbox 0x6d910) */
const PickupRecord *pickup_db_record(int id);        /* ClPickupDB::getPickupRecord (Xbox 0x6d420) */
const BlastRecord *blast_db_record(int id);          /* ClBlastDB::getBlastRecord (Xbox 0x6c180) */
const ProjectileRecord *projectile_db_record(int type); /* ClProjectileDB::getRecordFromType (0x6d690) */
const uint8_t *enemy_db_bytes(int id);             /* the same record as bytes (target.c's hook) */
/* the first pass of CYoGameData::parseBFFEntries for these tags: each database asset in the
 * bundle (tags 910-940, 960-980) initialized and loaded; 950 (the path map) is not one */
void gamedb_load_bundle(const uint8_t *const *data, const uint32_t *size, const int *tag, int n);

#endif
