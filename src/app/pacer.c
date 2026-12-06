/* see pacer.h. The way is an earlier port's, with a requested limit: not held at
   55 or more over five seconds -> an even 30 instead of an uneven 35 to 60. After a while 60 is tried again, later each time it is not held. */
#include "pacer.h"

#define GRACE_US 5000000u           /* a level's first seconds: loading, what is made ready on first sight */
#define WINDOW_US 5000000u
#define TOO_SLOW 18182u             /* 55 a second */
#define AGAIN_US 20000000u
#define AGAIN_MOST 120000000u

int pacer_sixty = 1;
static uint32_t grace = GRACE_US, sum, frames, wait, again = AGAIN_US;

void pacer_level(void)
{
    pacer_sixty = 1;
    grace = GRACE_US;
    sum = frames = wait = 0;
    again = AGAIN_US;
}

int pacer_frame(int choice, uint32_t us)
{
    if (choice) return pacer_sixty = choice == 1;
    if (us > 50000) us = 50000;     /* (one long stop is a few lost frames, not a slow second) */
    if (pacer_sixty) {
        if (grace) { grace = grace > us ? grace - us : 0; return 1; }
        sum += us;
        frames++;
        if (sum < WINDOW_US) return 1;
        if (sum / frames > TOO_SLOW) {
            pacer_sixty = 0;
            wait = again;
            again = again < AGAIN_MOST / 2 ? again * 2 : AGAIN_MOST;
        } else again = AGAIN_US;
        sum = frames = 0;
    } else {
        wait = wait > us ? wait - us : 0;
        if (!wait) { pacer_sixty = 1; sum = frames = 0; grace = 500000; }
    }
    return pacer_sixty;
}
