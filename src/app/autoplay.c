/* Automatic input for test runs: see autoplay.h (the choices follow tests/playthrough.c). */
#include "autoplay.h"

#include "platform.h"
#include "player/player.h"
#include "frontend/frontend.h"
#include "world/object.h"
#include "world/gamedata.h"
#include "world/encounter.h"

#include <math.h>
#include <string.h>

#define A FE_BIT(FE_BTN_A)
#define B FE_BIT(FE_BTN_B)
#define UP FE_BIT(FE_BTN_UP)
#define DOWN FE_BIT(FE_BTN_DOWN)
#define LEFT FE_BIT(FE_BTN_LEFT)
#define RIGHT FE_BIT(FE_BTN_RIGHT)
#define START FE_BIT(FE_BTN_START)

/* the map's next place: the one it opens on; after the courtyard (mission 11) Aragorn's Orthanc
   tower (item 22), which needs hero level 9 - the map's own cheat opens it */
static int map_target(int *cheat)
{
    *cheat = 0;
    if (gcfg_mission_complete(11, 1) == 1 && gcfg_mission_complete(12, 1) != 1) {
        if (!ls_item_unlocked(22)) *cheat = 1;
        return 22;
    }
    return ls_highest_unlocked();
}

/* the first step on the shortest way between two map places (ls_nav) */
static uint32_t map_step(int from, int to)
{
    int prev[LS_ITEMS], dir[LS_ITEMS], queue[LS_ITEMS], head = 0, tail = 0;
    for (int i = 0; i < LS_ITEMS; i++) prev[i] = -1;
    if (from < 0 || from >= LS_ITEMS || to < 0 || to >= LS_ITEMS) return 0;
    prev[from] = from;
    queue[tail++] = from;
    while (head < tail) {
        int c = queue[head++];
        int nb[4] = { ls_nav[c].left, ls_nav[c].right, ls_nav[c].up, ls_nav[c].down };
        int d[4] = { FE_BTN_LEFT, FE_BTN_RIGHT, FE_BTN_UP, FE_BTN_DOWN };
        for (int k = 0; k < 4; k++) {
            int n = nb[k];
            if (n < 0 || n >= LS_ITEMS || prev[n] >= 0) continue;
            prev[n] = c;
            dir[n] = c == from ? d[k] : dir[c];
            queue[tail++] = n;
        }
    }
    return prev[to] < 0 ? 0 : FE_BIT(dir[to]);
}

static uint32_t choice(void)
{
    FeGame *g = &fe_game;
    switch (g->screen) {
    case FE_STARTUP:
        return g->startup.step == SU_LANGUAGE ? A : 0;
    case FE_MAIN_MENU: {
        FeMainMenu *m = &g->main_menu;
        if (m->fade.state != 2) return 0;
        if (m->state == MM_PRESS_START) return START;
        if (m->state == MM_MENU) return m->item != MM_NEW_GAME ? UP : A;
        if (m->state == MM_DIFFICULTY) return m->difficulty < 1 ? RIGHT : m->difficulty > 1 ? LEFT : A;
        return A;
    }
    case FE_END_MISSION: {
        FeResults *r = &g->results;
        if (r->fade.state != 2) return 0;
        if (r->dialog == RS_DLG_NONE) return r->done && r->choice != RS_CONTINUE ? RIGHT : A;
        if (r->dialog == RS_DLG_SAVE) return r->yesno.current != 1 ? DOWN : A;
        return B;
    }
    case FE_BUY: {
        FeBuy *b = &g->buy;
        if (b->fade.state != 2 || b->level_up > 0 || b->level_up2 > 0) return 0;
        if (b->dialog == BUY_DLG_CONFIRM) return b->yesno.current != 0 ? UP : A;
        if (b->dialog == BUY_DLG_SAVE) return b->yesno.current != 1 ? DOWN : A;
        if (b->dialog != BUY_DLG_NONE) return B;
        if (b->in_list || b->focus != BUY_CONTINUE) return RIGHT;
        return A;
    }
    case FE_LEVEL_SELECT: {
        FeLevelSelect *s = &g->level_select;
        if (s->fade.state != 2) return 0;
        if (s->in_menu || s->step == LS_MENU || s->step == LS_CODES) return B;
        if (s->step == LS_CHARACTER) return s->character != 0 ? RIGHT : A;
        if (s->step == LS_CONFIRM_NO) return RIGHT;
        if (s->step == LS_MAP) {
            int cheat, target = map_target(&cheat);
            if (cheat)
                return FE_BIT(FE_BTN_LTRIG) | FE_BIT(FE_BTN_RTRIG) | FE_BIT(FE_BTN_WHITE) | FE_BIT(FE_BTN_BLACK) | B;
            if (s->item != target) { uint32_t d = map_step(s->item, target); if (d) return d; }
        }
        return A;
    }
    case FE_SAVE: case FE_LOAD: case FE_OPTIONS: case FE_STILLS: case FE_CREDITS:
        return B;
    }
    return 0;
}

uint32_t autoplay_menu(float dt)
{
    /* one press every 0.2 s (playthrough.c: every 6 frames at 30 a second; quicker presses keep
       restarting the results screen's 0.1 s hurry), held for one frame */
    static float t;
    t += dt;
    if (t < 0.2f) return 0;
    t = 0;
    return choice();
}

static float stuck_at[2];
static uint32_t stuck_since, turn_until;
static float turn_way = 1.0f;

void autoplay_hero(LevelPad *p, uint32_t f)
{
    p->axis[1] = 1.0f;
    p->axis[0] = 0.5f * sinf((float)f * 0.01f);
    Obj *h = world.player;
    if (f == 0) { stuck_since = 0; turn_until = 0; }
    if (h) {
        float dx = h->pos.x - stuck_at[0], dy = h->pos.y - stuck_at[1];
        if (f == 0 || dx * dx + dy * dy > 1.0f) {
            stuck_at[0] = h->pos.x; stuck_at[1] = h->pos.y;
            stuck_since = f;
        } else if (f - stuck_since > 90) {
            turn_until = f + 30;
            turn_way = -turn_way;
            stuck_since = f;
        }
    }
    if (f < turn_until) p->axis[0] = turn_way;
    if (enc.nenemies > 0 && f % 60 < 12 && f % 4 < 2) p->buttons |= 1u << PBTN_SPEED;
    if (level_play.dead && f % 2 == 0) p->pad_buttons |= FE_BIT(FE_BTN_A);
}
