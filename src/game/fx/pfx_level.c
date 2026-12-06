/* Particle effects in a level: where CYoGameData's loading and frame call into them.
 *
 * Replaces the particle parts of (PS2 / Xbox): CYoGameData::initAndLoad 0x11b730
 * (ClPfxMachine::setHeaderInvalid, then ClParticleManager::initialize with the other
 * managers), parseBFFEntries 0x10eff0 (the tag-700 asset -> ClPfxMachine::initialize; the
 * tag-0 world -> ClSceneRegistration::initialize, which the particle objects register in) and
 * CYoGameData::Update 0x11a0f0 (ClParticleManager::update after the boulder / projectile /
 * pickup managers, before the object walk that updates the particle objects).
 *
 * Hooks set here: the particle objects' world-tree registration (pfx_hook_obj_register /
 * unregister / scene_tick) goes to scene.c with the level's collision world. Left at their
 * defaults until the parts they stand for are ported: the sectors' active flags (all active;
 * ClWorld's visibility), wind (none; ClWind), dynamic lights (none; ClDynamicLightManager),
 * detaching from a bone / prop and the parent's sector (CAnimObj / ClProp).
 */
#include "pfx.h"
#include "world/scene.h"

#include <string.h>

#include "platform.h"

static const WorldColl *level_world;
static uint8_t *level_asset;   /* the tag-700 asset, copied: initialize fixes it up in place */

static void reg(PfxObj *o) { if (level_world) scene_register(level_world, &o->coll); }
static void unreg(PfxObj *o) { if (level_world) scene_unregister(level_world, &o->coll); }
static void tick(PfxObj *o)
{
    int checked = 0;
    if (level_world) scene_tick(level_world, &o->coll, &checked);
}

void pfx_level_reset(void)
{
    pfx_machine_init(NULL, 0);   /* setHeaderInvalid (and an empty pool) */
    if (level_asset) { plat_free(level_asset); level_asset = NULL; }
    level_world = NULL;
    pfx_hook_obj_register = reg;
    pfx_hook_obj_unregister = unreg;
    pfx_hook_obj_scene_tick = tick;
    pfx_manager_init();
}

int pfx_level_asset(const uint8_t *asset, uint32_t size)
{
    if (level_asset) plat_free(level_asset);
    level_asset = plat_alloc(size ? size : 1);
    memcpy(level_asset, asset, size);
    int ok = pfx_machine_init(level_asset, size);
    if (!ok) plat_log(PLAT_LOG_INFO, "particle effects: the level's asset is not the Xbox format the port follows (no effects)");
    return ok;
}

void pfx_level_world(const WorldColl *w) { level_world = w; }
