/* The second hero: see second.h. */
#include "second.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "player.h"
#include "versus.h"
#include "coop.h"
#include "script/lua.h"
#include "anim/animstate.h"
#include "world/brain.h"
#include "world/level_heap.h"
#include "world/service.h"

int second_wanted;
Obj *second_hero;
Obj *second_heroes[SECOND_MAX];
int second_count, second_asking;
void (*second_think)(SecondPad *pad, float dt);

/* objects.c: a copy of a level object: the same record and name, another hash */
Obj *world_clone_object(Obj *o, uint32_t hash_xor);
extern int lua_call_index;          /* script/ldo.c: the library command being run */

/* the player's statics of each hero that is not the one in place (0: the first hero's, k: the k-th other's) */
static struct {
    PlayerStatics pl;
    PlayerState st;
    int32_t last_attack;
    Obj *attack_trigger;
} kept[SECOND_MAX + 1];
static PlayerHooks first_hooks;
static Obj *first;
static Obj *hero1;
static int cur, stack[16], sp, frames, repeating, repeat_k, for_twin;
#define SECOND_HASH 0x5ec0d2u
#define HASH_OF(k) (SECOND_HASH + (uint32_t)((k) - 1) * 0x01010101u)
static SecondPad pad[SECOND_MAX + 1];
static uint32_t was[SECOND_MAX + 1];

#define COPIES 48
static struct { Obj *of, *copy; int k; } copies[COPIES];
static int ncopies;

static int s_held(int p, int b) { (void)p; return b >= 0 && b < 32 && (pad[cur].held >> b & 1); }
static int s_pressed(int p, int b) { (void)p; return b >= 0 && b < 32 && (pad[cur].held & ~was[cur]) >> b & 1; }
static int s_released(int p, int b) { (void)p; return b >= 0 && b < 32 && (~pad[cur].held & was[cur]) >> b & 1; }
static int s_raw(int p, int b) { (void)p; (void)b; return 0; }
static int cam_mode[SECOND_MAX + 1];
static void s_cam_set_mode(int m) { cam_mode[cur] = m; }
static int s_cam_mode(void) { return cam_mode[cur]; }
static float s_axis(int p, int a) { (void)p; return a >= 0 && a < 4 ? pad[cur].axis[a] : 0.0f; }

int second_slot(const Obj *o)
{
    for (int k = 0; o && k < second_count; k++) if (second_heroes[k] == o) return k + 1;
    return 0;
}

/* the player's statics, the world's player and the pad become hero k's (0: the first's) */
static void turn_to(int k)
{
    if (k == cur) return;
    kept[cur].pl = player; kept[cur].st = player_state;
    kept[cur].last_attack = player_last_attack_type; kept[cur].attack_trigger = player_attack_trigger;
    if (!cur) { first = world.player; first_hooks = player_hooks; }
    cur = k;
    player = kept[k].pl; player_state = kept[k].st;
    player_last_attack_type = kept[k].last_attack; player_attack_trigger = kept[k].attack_trigger;
    if (!k) {
        player_hooks = first_hooks;
        world.player = first;
        return;
    }
    world.player = second_heroes[k - 1];
    /* his pad; the camera and the HUD stay the first hero's: he reads the camera's heading and points, but the mode ClPlayer asks
       of it (which its stick handling reads back) is kept for him apart */
    player_hooks.held = s_held;
    player_hooks.pressed = s_pressed;
    player_hooks.released = s_released;
    player_hooks.raw_pressed = player_hooks.raw_released = s_raw;
    player_hooks.axis = s_axis;
    player_hooks.set_config = NULL;
    player_hooks.rumble = NULL;
    player_hooks.cam_initialize = NULL;
    player_hooks.cam_update = NULL;
    player_hooks.cam_set_mode = s_cam_set_mode;
    player_hooks.cam_mode = player_hooks.cam_requested_mode = s_cam_mode;
    player_hooks.cam_set_stick = NULL;
    player_hooks.cam_set_2c = NULL;
    player_hooks.cam_set_user_angle = NULL;
    player_hooks.cam_kill_move = NULL;
    player_hooks.hud_used_ability = NULL;
    player_hooks.hud_kill = NULL;
    player_hooks.unfreeze = NULL;
    player_hooks.walk_sound = NULL;
}

void second_enter_as(int k)
{
    if (k < 1 || k > second_count || sp >= 16) return;
    stack[sp++] = cur;
    turn_to(k);
}
void second_enter(void) { second_enter_as(1); }
int second_enter_for(const Obj *o)
{
    int k = second_slot(o);
    if (k && sp < 16) second_enter_as(k);
    return k;
}

void second_leave(void)
{
    if (!second_count || !sp) return;
    turn_to(stack[--sp]);
}

int second_inside(void) { return cur > 0; }
Obj *second_first(void) { return cur ? first : world.player; }

void second_level_reset(void)
{
    second_hero = NULL;
    memset(second_heroes, 0, sizeof second_heroes);
    second_count = 0;
    first = NULL;
    cur = sp = frames = repeating = repeat_k = ncopies = 0;
    for_twin = 0;
    hero1 = NULL;
    for (int k = 0; k <= SECOND_MAX; k++) cam_mode[k] = 1;
    memset(pad, 0, sizeof pad);
    memset(was, 0, sizeof was);
    versus_level_reset();
    coop_level_reset();
}

Obj *second_build(const uint8_t *record, uint32_t size, Obj *hero)
{
    if (!second_wanted || second_count || !hero || size < 16) return NULL;
    uint32_t name_len;
    memcpy(&name_len, record + 4, 4);
    if (8 + name_len + 16 > size) return NULL;
    extern Obj *world_load_object(const uint8_t *record, uint32_t hash);
    hero1 = hero;
    for (int k = 1; k <= second_wanted && k <= SECOND_MAX; k++) {
        uint8_t *r = level_alloc(size);
        if (!r) break;
        memcpy(r, record, size);
        float x;
        memcpy(&x, r + 8 + name_len + 4, 4);        /* a few steps beside the first */
        x += 4.0f * (float)k;
        memcpy(r + 8 + name_len + 4, &x, 4);
        /* the first's name (the script's table of that name is his too, and its handlers), another hash: a look-up by the name finds
           the first, and second_lookup gives the twin where the script runs for him */
        Obj *o = world_load_object(r, hero->hash ^ HASH_OF(k));
        if (!o) break;
        second_heroes[second_count++] = o;
        plat_log(PLAT_LOG_INFO, "second hero: %s%s", o->name, k > 1 ? " (one more)" : "");
    }
    second_hero = second_heroes[0];
    if (!second_hero) plat_log(PLAT_LOG_INFO, "second hero: not built");
    return second_hero;
}

void second_after_init(void)
{
    if (!second_count) return;
    for (int k = 1; k <= second_count; k++) {
        kept[k].pl = player;                        /* (the first's, fresh from ClPlayer::initialize and initAfterLoad) */
        kept[k].st = player_state;
        kept[k].last_attack = player_last_attack_type;
        kept[k].attack_trigger = NULL;
    }
    for (int k = 1; k <= second_count; k++) {
        second_enter_as(k);
        player_init_after_load(second_heroes[k - 1]);
        player.pad = k;
        second_leave();
    }
}

void second_update_player(float dt)
{
    for (int k = 1; k <= second_count; k++) {
        was[k] = pad[k].held;
        memset(&pad[k], 0, sizeof pad[k]);
        second_asking = k;
        if (second_think) second_think(&pad[k], dt);
        if (versus_on && versus_frozen) memset(&pad[k], 0, sizeof pad[k]);
        if (versus_on) versus_pad_rules(k, &pad[k]);
        second_enter_as(k);
        player_state.use_last_camera_heading = 0;   /* (the camera's cuts are the first hero's: his stick always by the camera now) */
        player_state.camera_heading = kept[0].st.camera_heading;      /* (the one camera's, kept in the first hero's statics) */
        player_state.last_camera_heading = kept[0].st.last_camera_heading;
        player_update(dt);
        second_leave();
    }
    second_asking = 1;
    if (second_count) frames++;
}

/* script/ldo.c, after a library call that asked for the first hero: 1 = call it once more, for a twin (the level's set-up of
   its hero: his machines, his database record, his weapons) - asked again after each such call until it says 0 */
int second_repeat(int index)
{
    if (repeating) {
        if (repeat_k < second_count) { repeat_k++; return 1; }
        repeating = repeat_k = 0;
        return 0;
    }
    if (!second_count || cur || frames > 60) return 0;
    if (index != 96 && index != 152 && index != 155 && index != 170) return 0;   /* AttachToBone, Set*Machine, SetEnemyID */
    repeating = index;
    repeat_k = 1;
    return 1;
}

static Obj *copy_of(Obj *o, int make, int k)
{
    if (o->flags114 & OBJ_IS_ACTOR) return o;
    for (int i = 0; i < ncopies; i++) {
        if (copies[i].of == o && copies[i].k == k) return copies[i].copy;
        if (copies[i].copy == o) return o;
    }
    if (!make || ncopies >= COPIES) return o;
    Obj *c = world_clone_object(o, HASH_OF(k));
    if (!c) return o;
    copies[ncopies].of = o;
    copies[ncopies].k = k;
    copies[ncopies++].copy = c;
    plat_log(PLAT_LOG_INFO, "second hero: his own %s (%s)", o->name ? o->name : "?", c->name ? c->name : "?");
    return c;
}

Obj *second_lookup(Obj *o)
{
    if (!second_count || !o) return o;
    if (repeating) return o == (cur ? first : world.player) ? second_heroes[repeat_k - 1] : second_slot(o) || repeating != 96 ? o : copy_of(o, 1, repeat_k);   /* (his weapons are copies; the machines he shares) */
    if (for_twin) return o == hero1 ? second_heroes[for_twin - 1] : copy_of(o, lua_call_index == 96, for_twin);   /* (AttachToBone: his own weapon made) */
    return o;
}

/* a script handler is about to run for object o (sent by `sender`): for another hero - his own handlers, or a machine's for
   him - the player's statics are his and the script's look-ups find him and his weapons. Returns what second_script_end takes. */
int second_script_begin(Obj *o, Obj *sender)
{
    int was_for = for_twin;
    if (!second_count) return was_for;
    int his = second_slot(o);
    if (!his) his = second_slot(sender);
    for (int i = 0; !his && i < ncopies; i++) if (copies[i].copy == o) his = copies[i].k;
    if (his) second_enter_as(his);
    for_twin = his;
    return was_for | (his ? 8 : 0);
}

void second_script_end(int token)
{
    if (!second_count) return;
    if (token & 8) second_leave();
    for_twin = token & 7;
}

void second_debug(char *out, int size)       /* (tests) the second hero's side of the player's statics */
{
    snprintf(out, (size_t)size, "state %d paused %d/%d handled %d stick %.2f %.2f angle %.2f mag %.2f held %x cam mode %d run %.2f facing %.2f goto %.1f %.1f lock %d bard %d",
             (int)kept[1].pl.state, (int)kept[1].pl.paused, (int)kept[1].st.paused, (int)kept[1].pl.handled, (double)kept[1].pl.stick[0], (double)kept[1].pl.stick[1],
             (double)kept[1].st.stick_angle, (double)kept[1].st.stick_magnitude, (unsigned)pad[1].held, cam_mode[1], (double)kept[1].pl.run_time,
             second_hero ? (double)second_hero->rot.z : 0.0, second_hero && second_hero->brain ? (double)second_hero->brain->goto_pos[0] : 0.0,
             second_hero && second_hero->brain ? (double)second_hero->brain->goto_pos[1] : 0.0, (int)kept[1].st.ranged_lock, (int)kept[1].st.bard_blocks);
}
