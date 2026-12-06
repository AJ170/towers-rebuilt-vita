/* ClBard's statics: the four cinematic slots, starting and stopping cinematics, the per-frame
 * tick, the camera the game camera follows, the drawing state.
 *
 * Written from the PS2 functions (names) and checked against the Xbox (bard.h). Xbox:
 * isPlaying 0x17580, inExclusiveMode 0x175a0, drawPlayerHud 0x175b0, playerCanTrigger 0x175f0,
 * getCameraSector 0x17630, getCameraFov 0x17680, preloadCinematic 0x176d0 / AndWait 0x17730,
 * drawSubtitles 0x177c0, the dev slow-motion marks 0x18080 / 0x180f0 / 0x18120, initialize
 * 0x186b0, setBardViewHero 0x188c0, getCameraPosition 0x188f0 / Direction 0x18970, drawUI
 * 0x18b70, stopSpecificCinematic 0x1b540, start 0x1b740, tick 0x1bbd0.
 */
#include "bard/bard.h"
#include "bard/film.h"
#include "camera/camera.h"
#include "world/object.h"
#include "world/sound.h"

#include <stdio.h>
#include <string.h>

BardSlot bard_slot[BARD_SLOTS];
int bard_exclusive;
struct Obj *bard_view_hero;
int32_t bard_mem_left, bard_mem_used;

static uint32_t ru(const uint8_t *p, int off)
{
    uint32_t v;
    memcpy(&v, p + off, 4);
    return v;
}

static uint16_t ru16(const uint8_t *p, int off) { return (uint16_t)(p[off] | p[off + 1] << 8); }

/* the instruction stream (ClBrx +0x0c; the port keeps the bundle's offset, the Xbox's
 * correctOffsets 0x1c420 makes it a pointer) */
static const uint8_t *brx_code(const uint8_t *brx) { return brx + ru(brx, 0xc); }

/* sound.c's copy of the slots' states (ClBard::isPlaying for the damage code) */
static void sync_states(void)
{
    for (int i = 0; i < BARD_SLOTS; i++) bard_state[i] = bard_slot[i].state;
}

void bard_initialize(int camera_only)
{
    bard_mem_left = 0xa0000;
    bard_mem_used = 0;
    bard_exclusive = 0;
    for (int i = 0; i < BARD_SLOTS; i++) bard_slot_init(&bard_slot[i], camera_only);
    sync_states();
}

void bard_tick(float dt)
{
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *s = &bard_slot[i];
        if (s->state != 3) continue;
        s->time = (float)((double)dt + s->time);
        bard_interpret(s, dt);
    }
    sync_states();
}

/* ClBrx::getBrxInfo (0x1c430): a voice stream in it; camera and player cinematic (version 2:
 * both) */
static void brx_info(const uint8_t *brx, int *voice, int *camera, int *player)
{
    if (ru(brx, 4) == 2) {
        *camera = *player = 1;
    } else {
        *camera = brx[0x18] != 0;
        *player = brx[0x19] != 0;
    }
    *voice = 0;
    for (const uint8_t *p = brx_code(brx);; p += ru16(p, 0)) {
        uint16_t op = ru16(p, 2);
        if (op == 0x100) break;
        if (op == 0x107) *voice = 1;
    }
}

/* start (0x1b740): a free slot (none if this one plays already); the first of several running
 * resets the pool. A player cinematic holds the player; a camera one takes the camera (after
 * the first step); a full one (both) letterboxes, resets the clock and stops the rumble. Only
 * a full one (or one asked to keep the others running) runs its first step and pauses the
 * level's others here; the others start on their first tick (as on the Xbox). */
int bard_start(const BardParams *p)
{
    BardSlot *s = NULL;
    int others = 0;
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *t = &bard_slot[i];
        if (t->brx == p->brx) {
            if (t->state == 3) return 0;
            if (!s && t->state == 1) s = t;
        } else if (t->state == 3)
            others = 1;
        else if (!s && t->state == 1)
            s = t;
    }
    if (!s) return 0;
    if (!others) {
        bard_mem_left = 0xa0000;
        bard_mem_used = 0;
    }
    s->brx = p->brx;
    s->state = 3;
    s->cine_obj = p->cine_obj;
    s->subtitle = p->subtitle;
    int voice, camera, player;
    brx_info(s->brx, &voice, &camera, &player);
    s->flags = (uint32_t)(voice & 1) | (s->flags & 0xfffffdceu);
    s->assets = p->assets;
    s->asset_count = p->asset_count;
    s->memory = 0;
    s->time = 0.0f;
    s->wait = 0.0f;
    s->ip = brx_code(s->brx);
    bard_interp_init(&s->cam_pos);
    bard_interp_init_quat(&s->cam_rot);
    bard_interp_init(&s->cam_fov);
    s->cam_fov.v[0] = 45.0f;
    s->sector = -1;
    bard_interp_init(&s->fade);
    bard_interp_init(&s->blur);
    bard_interp_init(&s->slomo);
    s->slomo_state = 1;
    s->transition = p->transition;
    int take_camera = 0;
    s->flags &= ~(uint32_t)BS_PLAYER_HELD;
    if (!(s->flags & BS_CAMERA_ONLY)) {
        if (s->brx[0x19]) {
            struct Obj *pl = bard_hooks.player ? bard_hooks.player() : NULL;
            s->flags |= BS_PLAYER_HELD;
            if (pl) {
                s->saved_pos[0] = pl->pos.x;
                s->saved_pos[1] = pl->pos.y;
                s->saved_pos[2] = pl->pos.z;
                s->saved_pos[3] = 1.0f;
            }
            if (bard_hooks.hold_player) bard_hooks.hold_player(1, s->saved_pos);
        }
        if (s->brx[0x18]) take_camera = 1;
    } else if (bard_hooks.camera_on)
        bard_hooks.camera_on(NULL, 1);
    if (s->brx[0x19] && s->brx[0x18]) s->flags |= BS_LETTERBOX;
    else s->flags &= ~(uint32_t)BS_LETTERBOX;
    if (s->flags & BS_LETTERBOX) {
        if (bard_hooks.letterbox) bard_hooks.letterbox(1, -1.0f);
        if (bard_hooks.clock_normal && bard_hooks.clock_normal()) s->flags |= BS_DEV_SLOW;
        if (bard_hooks.rumble_stop) bard_hooks.rumble_stop();
        if (bard_hooks.subtitles_hold) bard_hooks.subtitles_hold(0);
    }
    if (!(p->flags & 2)) {
        if (!(s->flags & BS_LETTERBOX)) {
            sync_states();
            return 1;
        }
        int paused = 0;
        for (int i = 0; i < BARD_SLOTS; i++)
            if (&bard_slot[i] != s && bard_slot[i].state == 3 && !(bard_slot[i].flags & BS_KEEP_OTHERS)) paused = 1;
        if (paused) {
            sync_states();
            return 1;
        }
        if (bard_hooks.pause_others) bard_hooks.pause_others(1);
    }
    s->flags = (s->flags & ~(uint32_t)BS_KEEP_OTHERS) | ((uint32_t)p->flags << 5 & BS_KEEP_OTHERS);
    bard_interpret(s, 0.0f);
    s->flags = (s->flags & ~(uint32_t)BS_EXCLUSIVE) | ((uint32_t)p->flags << 3 & BS_EXCLUSIVE);
    bard_exclusive = p->flags & 1;
    if (take_camera && bard_hooks.camera_on) bard_hooks.camera_on(p->cine_obj, 0);
    if (p->flags & 4) {
        if (bard_hooks.hide_kind) bard_hooks.hide_kind(1);
        s->flags |= BS_HID;
    }
    sync_states();
    return 1;
}

void bard_stop_specific(const uint8_t *brx)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].brx == brx && bard_slot[i].state == 3) {
            bard_stop_slot(&bard_slot[i]);
            break;
        }
    sync_states();
}

/* stopCharacterCinematics (PS2 0x238280): the player cinematics */
void bard_stop_character(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3 && bard_slot[i].brx[0x19]) bard_stop_slot(&bard_slot[i]);
    sync_states();
}

/* preloadCinematic (0x176d0) finds the voice stream and does nothing with it (on the Xbox);
 * preloadCinematicAndWait (0x17730) loads it (the stream is always ready at once there) */
void bard_preload(const uint8_t *brx, int wait)
{
    for (const uint8_t *p = brx_code(brx);; p += ru16(p, 0)) {
        uint16_t op = ru16(p, 2);
        if (op == 0x100) return;
        if (op == 0x107) {
            if (wait && bard_hooks.load_stream) {
                char name[128];
                snprintf(name, sizeof name, "%s", (const char *)(p + 4));
                bard_hooks.load_stream(name);
            }
            return;
        }
    }
}

int bard_playing(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3) return 1;
    return 0;
}

int bard_exclusive_mode(void) { return bard_exclusive; }

int bard_player_can_trigger(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3 && bard_slot[i].brx[0x19]) return 0;
    return 1;
}

int bard_draw_player_hud(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3 && bard_slot[i].brx[0x18] && bard_slot[i].brx[0x19]) return 0;
    return 1;
}

/* the slot whose camera the game camera shows: the first playing camera cinematic */
static BardSlot *camera_slot(void)
{
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *s = &bard_slot[i];
        if (s->state == 3 && (s->brx[0x18] || (s->flags & BS_CAMERA_ONLY))) return s;
    }
    return NULL;
}

int bard_camera_sector(void)
{
    BardSlot *s = camera_slot();
    return s ? s->sector : -1;
}

float bard_camera_fov(void)
{
    BardSlot *s = camera_slot();
    return s ? s->cam_fov.v[0] : 45.0f;
}

void bard_camera_position(float out[4])
{
    BardSlot *s = camera_slot();
    if (s) memcpy(out, s->cam_pos.v, 16);
    else { out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f; }
}

void bard_camera_direction(float out[4])
{
    BardSlot *s = camera_slot();
    if (s) memcpy(out, s->cam_rot.v, 16);
    else { out[0] = 1.0f; out[1] = out[2] = out[3] = 0.0f; }
}

/* setBardViewHero (0x188c0): the hero a camera-only cinematic uses (the engine side - flags
 * +0x494 / +0x49c, vtable +0x00 and +0x30 - belongs to the actor) */
void bard_set_view_hero(struct Obj *hero) { bard_view_hero = hero; }

/* drawUI (0x18b70): a playing cinematic's fade (ClFader at +0xd0, kind 1) and its motion
 * blur (0 .. 0.95) */
void bard_draw_ui(void)
{
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *s = &bard_slot[i];
        if (s->state != 3) continue;
        if (0.0f < s->fade.v[0]) {
            if (1.0f < s->fade.v[0]) s->fade.v[0] = 1.0f;
            s->fader_alpha = 1.0f - s->fade.v[0];
            s->fader_kind = 1;
            if (bard_hooks.fader) bard_hooks.fader(s->fader_alpha);
        }
        float b = s->blur.v[0];
        if (!(b > 0.0f)) b = 0.0f;
        else if (!(b >= 0.0f)) b = 0.0f;
        else if (b > 0.949999988f) b = 0.949999988f;
        if (bard_hooks.motion_blur) bard_hooks.motion_blur(b);
    }
}

/* drawSubtitles (0x177c0): the subtitles at the cinematic's time in seconds */
void bard_draw_subtitles(void)
{
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *s = &bard_slot[i];
        if (s->state == 3 && s->subtitle && bard_hooks.subtitle) bard_hooks.subtitle(s->subtitle, s->time * 0.00100000005f);
    }
}

void bard_mark_dev_slow(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3 && (bard_slot[i].flags & BS_LETTERBOX)) bard_slot[i].flags |= BS_DEV_SLOW;
}

void bard_clear_dev_slow(void)
{
    for (int i = 0; i < BARD_SLOTS; i++) bard_slot[i].flags &= ~(uint32_t)BS_DEV_SLOW;
}

int bard_dev_slow_pending(void)
{
    for (int i = 0; i < BARD_SLOTS; i++)
        if (bard_slot[i].state == 3 && (bard_slot[i].flags & BS_LETTERBOX) && (bard_slot[i].flags & BS_DEV_SLOW)) return 1;
    return 0;
}

/* ---- the game camera's side -------------------------------------------------------------- */

static int hook_sector(void) { return bard_camera_sector(); }

/* BardCamera's view: the first playing slot's camera (special.c 0x640d0 reads the first slot
 * in state 3, whatever its kind) */
static int hook_view(float pos[4], float rot[4], float *fov)
{
    for (int i = 0; i < BARD_SLOTS; i++) {
        BardSlot *s = &bard_slot[i];
        if (s->state != 3) continue;
        memcpy(pos, s->cam_pos.v, 16);
        memcpy(rot, s->cam_rot.v, 16);
        *fov = s->cam_fov.v[0];
        return 1;
    }
    return 0;
}

static void hook_ended(void *cine) { if (cine) bard_cine_ended((BardCine *)cine); }

/* also ClCinematicObj::cinematicEnded for the slots' cinematic objects (BardCine) */
void bard_connect_hooks(void)
{
    camera_hooks.bard_sector = hook_sector;
    camera_hooks.bard_view = hook_view;
    bard_hooks.cinematic_ended = hook_ended;
}
