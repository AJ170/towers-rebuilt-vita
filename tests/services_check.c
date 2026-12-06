/* Headless scenarios for the service framework (src/game/world/service.c) and the frame loop.
 * Expected results follow the PS2 decompile (docs/actors.md); not yet an oracle comparison.
 */
#include "world/object.h"
#include "world/service.h"

#include <stdio.h>
#include <string.h>

typedef struct { int frame, type, n; } Hit;
static Hit hits[256];
static int nhits, frame;

static void record(Obj *o, int type, Msg *m)
{
    (void)o;
    if (nhits < 256) hits[nhits++] = (Hit){ frame, type, m->i0c };
}

static const ObjClass probe_class = { "probe", NULL, NULL, record, NULL, NULL, NULL, NULL };

static Obj make_obj(void)
{
    Obj o;
    memset(&o, 0, sizeof o);
    o.cls = &probe_class;
    o.flags101 = 0x70;   /* active: CEngineObj defaults */
    return o;
}

static int fails;
static void expect(int ok, const char *what)
{
    printf("  %-60s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) fails++;
}

static void run(int frames, float dt)
{
    for (int f = 0; f < frames; f++, frame++) world_update(dt * 1000.0f);   /* (milliseconds) */
}

int main(void)
{
    services_init();
    msg_reset();
    Obj a = make_obj(), b = make_obj();

    /* 1: a timer of 0.45 s at 0.1 s frames fires OnTrigger(7) once, in frame 4 (0.45 - 5 x 0.1 < 0) */
    nhits = frame = 0;
    timer_create(&a, 7, 0.45f, 0);
    run(10, 0.1f);
    expect(nhits == 1 && hits[0].type == 0 && hits[0].n == 7 && hits[0].frame == 4,
           "timer fires once, in the right frame");
    expect(services.services[SVC_TIMER]->count == 0, "dead timer removed from its list");

    /* 2: countdown "once" = 0: fires every period (after being unpaused) */
    nhits = frame = 0;
    countdown_create(&a, &b, 0.25f, 0);
    run(5, 0.1f);
    expect(nhits == 0, "countdown starts paused");
    countdown_pause(&a, 0);
    run(10, 0.1f);
    expect(nhits == 3, "countdown with flag 0 fires every period (3 times in 1 s)");

    /* 3: countdown "once" = 1: fires only the first time */
    services_reset();
    nhits = frame = 0;
    countdown_create(&b, &a, 0.25f, 1);
    countdown_pause(&b, 0);
    run(10, 0.1f);
    expect(nhits == 1, "countdown with flag 1 fires only the first time");

    /* 4: requests of an inactive master are not handled */
    services_reset();
    nhits = frame = 0;
    Obj c = make_obj();
    c.flags101 = 0x30;   /* bit 6 missing */
    timer_create(&c, 1, 0.05f, 0);
    run(5, 0.1f);
    expect(nhits == 0, "inactive master: request skipped");

    /* 5: kill by owner: timers survive unless 'even timers' */
    services_reset();
    nhits = frame = 0;
    timer_create(&a, 2, 0.35f, 0);
    countdown_create(&a, &b, 0.1f, 0);
    countdown_pause(&a, 0);
    services_kill_owned_by(&a, 0);
    run(6, 0.1f);
    expect(nhits == 1 && hits[0].n == 2, "kill without timers: the countdown dies, the timer fires");
    timer_create(&a, 3, 0.35f, 0);
    services_kill_owned_by(&a, 1);
    run(6, 0.1f);
    expect(nhits == 1, "kill with timers: nothing fires");

    /* 6: MotionManager - Move keeps the old movement request, Bump ends it, Stop zeroes */
    services_reset();
    MotionManager mm;
    memset(&mm, 0, sizeof mm);
    Obj m = make_obj();
    motion_set_master(&mm, &m);
    static const float v1[4] = { 3, 0, 0, 1 }, a0[4] = { 0, 0, 0, 1 };
    Request *r1 = motion_move(&mm, v1, a0, 10.0f, 0);
    Request *r2 = motion_move(&mm, v1, a0, 10.0f, 0);
    expect(mm.move == r2 && !REQ_DEAD(r1), "Move: the previous request keeps running");
    Request *r3 = motion_bump(&mm, v1, 10.0f);
    expect(mm.move == r3 && REQ_DEAD(r2) && !REQ_DEAD(r1), "Bump: ends the current request only");
    services_reset();
    memset(&mm, 0, sizeof mm);
    m = make_obj();
    motion_set_master(&mm, &m);
    motion_move(&mm, v1, a0, 10.0f, 0);
    run(10, 0.1f);
    expect(m.pos.x > 2.99f && m.pos.x < 3.01f, "Move: 3 units/s for 1 s");
    motion_stop_movement(&mm);
    run(5, 0.1f);
    expect(m.pos.x > 2.99f && m.pos.x < 3.01f && !REQ_DEAD(mm.move) &&
           mm.move->u.comp_motion.vel[0] == 0.0f, "Stop: no more motion, request kept");
    Obj other = make_obj();
    mm.move->master = &other;
    motion_update(&mm);
    expect(mm.move == NULL, "Update: a request now owned by another object is forgotten");

    printf("services_check: %d failed\n", fails);
    return fails != 0;
}
