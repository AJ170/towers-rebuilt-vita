/* The level screen's own decisions: which level a mission file is and its films (ClGameConfig
 * 0xd1a70 / 0xd1bd0 / 0xd1be0, tables 0x17b7a4 / 0x17b8d8), and the game-data side of
 * ClGameModePlay's enter (0x7cad0) and exit (0x7b6b0). See frontend.h.
 *
 * The rest of enter - loading the mission (ClMissionLoader 0xcfe40), the world, camera, sound,
 * HUD, the balancing statistics (0xd2d60) - and of exit (the streams, the display) belong to
 * the parts of the port that own them. The developers' LEVEL / RESPAWNID / SKIPFMV switches
 * are compiled out of the Xbox.
 */
#include "frontend.h"
#include "world/gamedata.h"

#include <stdio.h>

const char *const fe_level_names[FE_MISSION_FILES] = {
    "00ISUL1", "01WEAT1", "02GATE2", "04BALIN1", "13AMON1", "14FANG2", "16ROHAN2", "16ROHAN1",
    "16ROHAN3", "17TOP1", "18HOLE1", "20YARD1", "21ORTH1", "21ORTH2", "20YARD1",
};
static const char *const intro[16] = {
    "mont", "wea1_2", "gat1_1", "bal1_1", "hal2_1", "fan1_1", "roh2_1", "roh1_1", "roh3_1",
    "top1_1", "hol1_1", "yar1_1", 0, 0, 0, 0,
};
static const char *const outro[16] = {
    "isi0_1", "wea1_3", "gat1_2", "bal1_4", "amo1_3", "fan2_1", 0, 0, "roh3_2", "top1_3",
    "hol1_2", "yar1_2", 0, 0, 0, 0,
};

const char *fe_level_intro_film(int mf) { return mf >= 0 && mf < 16 ? intro[mf] : NULL; }
const char *fe_level_outro_film(int mf) { return mf >= 0 && mf < 16 ? outro[mf] : NULL; }

const char *fe_level_bundle(int mf)                                         /* 0xd1a70 */
{
    static char name[64];
    snprintf(name, sizeof name, "worlds\\%s", mf >= 0 && mf < FE_MISSION_FILES ? fe_level_names[mf] : "");
    return name;
}

void fe_level_begin(FePlay *p, FeLevelStart *s)
{
    PlayerStats *st = gcfg_stats(gcfg_hero());
    st->meter.value = 0.0f;         /* (the hero's +4 / +0x5c) */
    st->meter.perfect_time = 0.0f;
    p->restart = 1;
    s->from_checkpoint = gcfg_respawn_data.v[0] >= 1;
    if (!s->from_checkpoint) gcfg_clear_respawn();
    s->intro = s->from_checkpoint ? NULL : fe_level_intro_film(gcfg_mission_file);
    s->outro = fe_level_outro_film(gcfg_mission_file);
    p->dead = 0;
    p->start_delay = 20;
}

void fe_level_restore(void)
{
    const RespawnData *r = &gcfg_respawn_data;
    if (r->v[0] < 1) return;
    if (fe_hooks.player_restore) fe_hooks.player_restore(r->v[1] > 0 ? r->v[1] : 0, r->v[2] > 0 ? r->v[2] : 0);
    PlayerStats *st = gcfg_stats(gcfg_hero());
    stats_increment_experience(st, (float)r->v[3]);
    st->mission_max_experience = r->v[4];
    st->enemies_killed = r->v[5];
    st->enemies_spawned = r->v[6];
    for (int g = 0; g < 5; g++) st->grade_count[g] = r->v[7 + g];
}

void fe_level_end(FePlay *p, const FeLevelStart *s)
{
    if (p->next == FE_LEVEL_SELECT) {
        gcfg_commit(gcfg_hero(), 0);
        if (gcfg_mission_file == 0) gcfg_restore_aragorn();
    } else if (p->next == FE_END_MISSION && s->outro) {
        if (fe_hooks.play_fmv) fe_hooks.play_fmv(s->outro);
        gcfg_set_fmv_played(s->outro);
    }
    if (p->next != FE_BUY && p->next != FE_OPTIONS && p->restart) gcfg_clear_respawn();
}
