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
void (*second_think)(SecondPad *pad, float dt);

/* objects.c: a copy of a level object: the same record and name, another hash */
Obj *world_clone_object(Obj *o, uint32_t hash_xor);
extern int lua_call_index;          /* script/ldo.c: the library command being run */

/* his side of the player's statics while the first hero's are in place, and the first's while his are */
static struct {
    PlayerStatics pl;
    PlayerState st;
    int32_t last_attack;
    Obj *attack_trigger;
} other;
static PlayerHooks first_hooks;
static Obj *first;
static Obj *hero1;
static int depth, frames, repeating, for_twin;
#define SECOND_HASH 0x5ec0d2u
static SecondPad pad;
static uint32_t was;

#define COPIES 16
static struct { Obj *of, *copy; } copies[COPIES];
static int ncopies;

static int s_held(int p, int b) { (void)p; return b >= 0 && b < 32 && (pad.held >> b & 1); }
static int s_pressed(int p, int b) { (void)p; return b >= 0 && b < 32 && (pad.held & ~was) >> b & 1; }
static int s_released(int p, int b) { (void)p; return b >= 0 && b < 32 && (~pad.held & was) >> b & 1; }
static int s_raw(int p, int b) { (void)p; (void)b; return 0; }
static int cam_mode = 1;
static void s_cam_set_mode(int m) { cam_mode = m; }
static int s_cam_mode(void) { return cam_mode; }
static float s_axis(int p, int a) { (void)p; return a >= 0 && a < 4 ? pad.axis[a] : 0.0f; }

static void exchange(void)
{
    PlayerStatics pl = player; player = other.pl; other.pl = pl;
    PlayerState st = player_state; player_state = other.st; other.st = st;
    int32_t la = player_last_attack_type; player_last_attack_type = other.last_attack; other.last_attack = la;
    Obj *at = player_attack_trigger; player_attack_trigger = other.attack_trigger; other.attack_trigger = at;
}

void second_enter(void)
{
    if (!second_hero || depth++) return;
    exchange();
    first = world.player;
    world.player = second_hero;
    first_hooks = player_hooks;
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

void second_leave(void)
{
    if (!second_hero || !depth || --depth) return;
    player_hooks = first_hooks;
    world.player = first;
    exchange();
}

int second_inside(void) { return depth > 0; }
Obj *second_first(void) { return depth ? first : world.player; }

void second_level_reset(void)
{
    second_hero = NULL;
    first = NULL;
    depth = frames = repeating = ncopies = 0;
    for_twin = 0;
    hero1 = NULL;
    cam_mode = 1;
    memset(&pad, 0, sizeof pad);
    was = 0;
    versus_level_reset();
    coop_level_reset();
}

Obj *second_build(const uint8_t *record, uint32_t size, Obj *hero)
{
    if (!second_wanted || second_hero || !hero || size < 16) return NULL;
    uint32_t name_len;
    memcpy(&name_len, record + 4, 4);
    if (8 + name_len + 16 > size) return NULL;
    uint8_t *r = level_alloc(size);
    if (!r) return NULL;
    memcpy(r, record, size);
    float x;
    memcpy(&x, r + 8 + name_len + 4, 4);        /* a few steps beside the first */
    x += 4.0f;
    memcpy(r + 8 + name_len + 4, &x, 4);
    extern Obj *world_load_object(const uint8_t *record, uint32_t hash);
    /* the first's name (the script's table of that name is his too, and its handlers), another hash: a look-up by the name finds
       the first, and second_lookup gives the twin where the script runs for him */
    hero1 = hero;
    second_hero = world_load_object(r, hero->hash ^ SECOND_HASH);
    plat_log(PLAT_LOG_INFO, "second hero: %s", second_hero ? second_hero->name : "not built");
    return second_hero;
}

void second_after_init(void)
{
    if (!second_hero) return;
    other.pl = player;                          /* (the first's, fresh from ClPlayer::initialize and initAfterLoad) */
    other.st = player_state;
    other.last_attack = player_last_attack_type;
    other.attack_trigger = NULL;
    second_enter();
    player_init_after_load(second_hero);
    player.pad = 1;
    second_leave();
}

void second_update_player(float dt)
{
    if (!second_hero) return;
    was = pad.held;
    memset(&pad, 0, sizeof pad);
    if (second_think) second_think(&pad, dt);
    if (versus_on && versus_frozen) memset(&pad, 0, sizeof pad);
    second_enter();
    player_state.use_last_camera_heading = 0;   /* (the camera's cuts are the first hero's: his stick always by the camera now) */
    player_state.camera_heading = other.st.camera_heading;      /* (the one camera's, kept in the first hero's statics) */
    player_state.last_camera_heading = other.st.last_camera_heading;
    player_update(dt);
    second_leave();
    frames++;
}

/* script/ldo.c, after a library call that asked for the first hero: 1 = call it once more, for the twin (the level's set-up of
   its hero: his machines, his database record, his weapons); -1: that call is done */
int second_repeat(int index)
{
    if (index < 0) { repeating = 0; return 0; }
    if (!second_hero || depth || frames > 60) return 0;
    if (index != 96 && index != 152 && index != 155 && index != 170) return 0;   /* AttachToBone, Set*Machine, SetEnemyID */
    repeating = index;
    return 1;
}

static Obj *copy_of(Obj *o, int make)
{
    if (o->flags114 & OBJ_IS_ACTOR) return o;
    for (int i = 0; i < ncopies; i++) {
        if (copies[i].of == o) return copies[i].copy;
        if (copies[i].copy == o) return o;
    }
    if (!make || ncopies >= COPIES) return o;
    Obj *c = world_clone_object(o, SECOND_HASH);
    if (!c) return o;
    copies[ncopies].of = o;
    copies[ncopies++].copy = c;
    plat_log(PLAT_LOG_INFO, "second hero: his own %s (%s)", o->name ? o->name : "?", c->name ? c->name : "?");
    return c;
}

Obj *second_lookup(Obj *o)
{
    if (!second_hero || !o) return o;
    if (repeating) return o == (depth ? first : world.player) ? second_hero : o == second_hero || repeating != 96 ? o : copy_of(o, 1);   /* (his weapons are copies; the machines he shares) */
    if (for_twin) return o == hero1 ? second_hero : copy_of(o, lua_call_index == 96);   /* (AttachToBone: his own weapon made) */
    return o;
}

/* a script handler is about to run for object o (sent by `sender`): for the second hero - his own handlers, or a machine's for
   him - the player's statics are his and the script's look-ups find him and his weapons. Returns what second_script_end takes. */
int second_script_begin(Obj *o, Obj *sender)
{
    int was_for = for_twin;
    if (!second_hero) return was_for;
    int his = o == second_hero || sender == second_hero;
    for (int i = 0; !his && i < ncopies; i++) his = copies[i].copy == o;
    if (his) second_enter();
    for_twin = his;
    return was_for | (his ? 2 : 0);
}

void second_script_end(int token)
{
    if (!second_hero) return;
    if (token & 2) second_leave();
    for_twin = token & 1;
}

void second_debug(char *out, int size)       /* (tests) his side of the player's statics */
{
    snprintf(out, (size_t)size, "state %d paused %d/%d handled %d stick %.2f %.2f angle %.2f mag %.2f held %x cam mode %d run %.2f facing %.2f goto %.1f %.1f lock %d bard %d",
             (int)other.pl.state, (int)other.pl.paused, (int)other.st.paused, (int)other.pl.handled, (double)other.pl.stick[0], (double)other.pl.stick[1],
             (double)other.st.stick_angle, (double)other.st.stick_magnitude, (unsigned)pad.held, cam_mode, (double)other.pl.run_time,
             second_hero ? (double)second_hero->rot.z : 0.0, second_hero && second_hero->brain ? (double)second_hero->brain->goto_pos[0] : 0.0,
             second_hero && second_hero->brain ? (double)second_hero->brain->goto_pos[1] : 0.0, (int)other.st.ranged_lock, (int)other.st.bard_blocks);
}
