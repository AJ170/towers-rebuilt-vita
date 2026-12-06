/* Save games on disk: the slots written to files and read back (src/game/world/gamedata.c).
 *
 *   save_check <empty folder>
 *
 * Plays a little game data (new game, missions, grades, moves, experience), saves it into slots,
 * writes the slots to files, clears everything, reads them back and loads them: the game data
 * must come back as it was. Then: a missing file, a damaged byte, a cut-short file, a wrong
 * version, deleting, and the platform's own checks on names. Prints one line per check and
 * "N failed" at the end; exit 1 if any failed.
 */
#include "platform.h"
#include "world/gamedata.h"
#include "world/gamedb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed, checks;
static void check(int ok, const char *what)
{
    checks++;
    if (!ok) failed++;
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
}

static uint32_t seed = 12345;
static uint32_t rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }

/* what a slot keeps of a hero: missions, grades, projectiles, moves, experience, skill, level */
static int same_saved(const GameConfig *a, const GameConfig *b)
{
    if (memcmp(a->mission_complete, b->mission_complete, sizeof a->mission_complete)) return 0;
    if (memcmp(a->mission, b->mission, sizeof a->mission)) return 0;
    if (memcmp(a->num_projectiles, b->num_projectiles, sizeof a->num_projectiles)) return 0;
    if (memcmp(a->fmv_played, b->fmv_played, sizeof a->fmv_played)) return 0;
    for (int h = 0; h < 4; h++) {
        if (memcmp(a->abilities[h].has, b->abilities[h].has, ABILITY_COUNT)) return 0;
        const PlayerStats *x = &a->stats[h], *y = &b->stats[h];
        if (x->experience != y->experience || x->skill_points != y->skill_points ||
            x->pre_mission_level != y->pre_mission_level || x->f70 != y->f70) return 0;
    }
    return 1;
}

static void play_a_bit(void)
{
    for (int i = 0; i < 40; i++) {
        int h = 1 + (int)(rnd() % 4);
        gcfg_set_mission_complete((uint8_t)(rnd() % 15), 1, h);
        game_config.mission[h - 1][rnd() % 15].grade = (int32_t)(rnd() % 4);
        game_config.mission[h - 1][rnd() % 15].points = (int32_t)(rnd() % 100000);
        game_config.num_projectiles[h - 1] = (int32_t)(rnd() % 99);
        if (rnd() % 2) abil_give(&game_config.abilities[h - 1], (int)(rnd() % ABILITY_COUNT));
        else abil_remove(&game_config.abilities[h - 1], (int)(rnd() % ABILITY_COUNT));
        PlayerStats *s = &game_config.stats[h - 1];
        s->experience = (int32_t)(rnd() % 200000);
        s->skill_points = (int32_t)(rnd() % 50000);
        s->pre_mission_level = (int32_t)(rnd() % 10);
        s->f70 = (int32_t)(rnd() % 200000);
    }
    gcfg_set_fmv_played("roh1_1");
    gcfg_set_fmv_played("wea1_3");
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: save_check <empty folder>\n"); return 2; }
    plat_set_save_root(argv[1]);

    /* 1. a game saved into three slots, written, everything cleared, read back and loaded */
    static GameConfig games[3];
    for (int g = 0; g < 3; g++) {
        gcfg_init_curr_game_data();
        play_a_bit();
        games[g] = game_config;
        gcfg_save_slot(g * 4);                      /* slots 0, 4, 8 */
        gcfg_set_save_game_time(g * 4, 0x11223344u + (uint32_t)g, 0x55667788u);
    }
    static uint8_t before[SAVE_SLOTS][SAVE_SLOT_SIZE];
    memcpy(before, save_slots, sizeof before);
    int wrote = 1;
    for (int g = 0; g < 3; g++) wrote &= savegame_write(g * 4) == SAVE_OK;
    check(wrote, "three slots written");
    memset(save_slots, 0xEE, sizeof save_slots);
    check(savegame_read_all() == 3, "read_all finds exactly the three");
    check(!memcmp(save_slots, before, sizeof before), "every slot byte comes back (empty slots read as zero)");
    int all_same = 1;
    for (int g = 0; g < 3; g++) {
        gcfg_init_curr_game_data();
        gcfg_load_slot(g * 4);
        all_same &= same_saved(&game_config, &games[g]);
    }
    check(all_same, "each loaded game has its missions, grades, moves, experience, skill and level");
    check(save_slots[4][0x314] == 1 && save_slots[1][0x314] == 0, "valid flags (slot 4 used, slot 1 not)");

    /* 2. the file itself */
    size_t size = 0;
    uint8_t *f = plat_save_read("SLOT4.SAV", &size);
    check(f && size == 16 + SAVE_SLOT_SIZE + 4 && !memcmp(f, "LTTSAVE", 8), "SLOT4.SAV: header and size");
    check(savegame_read(1) == SAVE_NONE, "a slot with no file: none");

    /* 3. damage: one byte changed, cut short, a wrong version */
    if (f) {
        uint8_t *bad = malloc(size);
        memcpy(bad, f, size);
        bad[16 + 0x100] ^= 0x01;
        plat_save_write("SLOT4.SAV", bad, size);
        check(savegame_read(4) == SAVE_DAMAGED, "a changed byte: damaged");
        int zero = 1;
        for (int i = 0; i < SAVE_SLOT_SIZE; i++) zero &= save_slots[4][i] == 0;
        check(zero, "a damaged file leaves the slot empty");
        plat_save_write("SLOT4.SAV", f, size - 10);
        check(savegame_read(4) == SAVE_DAMAGED, "cut short: damaged");
        memcpy(bad, f, size);
        bad[8] = 2;
        plat_save_write("SLOT4.SAV", bad, size);
        check(savegame_read(4) == SAVE_DAMAGED, "another version: damaged");
        plat_save_write("SLOT4.SAV", f, size);
        check(savegame_read(4) == SAVE_OK && !memcmp(save_slots[4], before[4], SAVE_SLOT_SIZE),
              "the good file again: read");
        free(bad);
    }
    plat_free(f);

    /* 4. writing over a file, deleting */
    gcfg_init_curr_game_data();
    gcfg_save_slot(4);
    check(savegame_write(4) == SAVE_OK, "slot 4 written over");
    memcpy(before[4], save_slots[4], SAVE_SLOT_SIZE);
    check(savegame_read(4) == SAVE_OK && !memcmp(save_slots[4], before[4], SAVE_SLOT_SIZE), "the new one is read");
    size_t tsz;
    void *tmp = plat_save_read("SLOT4.SAV.tmp", &tsz);
    check(tmp == NULL, "no .tmp left behind");
    plat_free(tmp);
    check(savegame_delete(4) == SAVE_OK && savegame_read(4) == SAVE_NONE, "deleted: none");
    check(savegame_delete(4) == SAVE_OK, "deleting again is fine");
    check(savegame_write(10) == SAVE_FAILED && savegame_read(-1) == SAVE_FAILED, "slots outside 0-9 refused");
    check(plat_save_write("../x.sav", "x", 1) != 0 && plat_save_write("a/b", "x", 1) != 0 &&
          plat_save_write("", "x", 1) != 0, "names with folders refused");
    for (int s = 0; s < SAVE_SLOTS; s++) savegame_delete(s);

    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
