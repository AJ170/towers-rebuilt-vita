/* .BF? bundles (level / front-end data files).
 *
 * Replaces (PS2): ClMissionLoader::load 0x179a00 (file name), loadBFFFile 0x179850 (check +
 * table), getNumEntries 0x1799a0, getAssetTag 0x179750, getAssetData 0x1796b0,
 * getAssetName 0x1797d0, getBFFSize 0x179950.
 *
 * File: u32 version (first byte 9), u32 table offset T, asset data..., at T: u32 count +
 * count x {u32 tag, u32 offset from file start, u32 name hash}. Assets are used in place.
 */
#ifndef LOTR_BUNDLE_H
#define LOTR_BUNDLE_H

#include <stddef.h>
#include <stdint.h>

/* Asset tags seen in CYoGameData::parseBFFEntries (0x10eff0) */
enum {
    BFF_TAG_SCRIPT = 400,       /* ClScriptVM::SetScriptData */
    BFF_TAG_FONT = 800,
    BFF_TAG_TEXTURE = 0x578,    /* 1400 */
    BFF_TAG_ENEMY_DB = 0x38e,
    BFF_TAG_WEAPON_DB = 0x398,
    BFF_TAG_LINKED_ANIM_DB = 0x3a2,
    BFF_TAG_BLAST_DB = 0x3ac,
    BFF_TAG_PATH_MAP = 0x3b6,
    BFF_TAG_PICKUP_DB = 0x3c0,
    BFF_TAG_PROJECTILE_DB = 0x3ca,
    BFF_TAG_UPGRADE_DB = 0x3d4,
};

/* ClGameConfig::getHero() values -> bundle letter (format strings @946..@949). */
enum { HERO_1 = 1, HERO_2, HERO_3, HERO_4 };

typedef struct {
    uint8_t *data;      /* whole file, owned by the caller */
    size_t size;
    uint32_t count;     /* entries */
    const uint8_t *table;
} Bundle;

/* Name of a level's bundle for a hero ("WORLDS/01WEAT1" + hero -> "WORLDS/01WEAT1.bfa");
 * hero 0 = front-end bundle (".bff"). Returns 0 for an unknown hero (the original asserts). */
int bundle_file_name(char *out, size_t out_size, const char *base, int hero);

/* Check a loaded file and find its table. Returns 0 on success, -1 if it is not a bundle
 * (the original only checks the first byte == 9; we also check the table bounds). */
int bundle_open(Bundle *b, uint8_t *data, size_t size);

uint32_t bundle_tag(const Bundle *b, uint32_t i);
uint32_t bundle_name(const Bundle *b, uint32_t i);
uint32_t bundle_offset(const Bundle *b, uint32_t i);
uint8_t *bundle_data(const Bundle *b, uint32_t i);
/* Size of an asset: up to the next asset (or the table). The original's getAssetSize returns 0. */
uint32_t bundle_asset_size(const Bundle *b, uint32_t i);
/* First entry with this tag, or -1. */
int bundle_find(const Bundle *b, uint32_t tag);

#endif
