/* Host test for the Keep screen on (USB) decision (firmware/poc/keep_awake.c).
 *
 * Drives the real decision with a fake clock, a fake setting file and a fake
 * key sink, and counts exactly what it sends: one nudge per period, only when
 * the setting is on and the platform reports a cable, and only while a guest
 * runs. Everything else must send nothing.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "keep_awake.h"

static int g_flag;                      /* the setting file is present */
static char g_sent[256];
static int g_n;

static int flag_present(void) { return g_flag; }
static int g_force;                     /* the testing override file is present */
static int force_present(void) { return g_force; }
static long g_last_input;               /* fake time of the last key a person pressed */
static long last_input_s(void) { return g_last_input; }
static void key(char ch)
{
    if (g_n < (int)sizeof g_sent)
        g_sent[g_n++] = ch;
}

/* One nudge is one detent forward and one back, in that order. */
static void expect_nudge(const char *where)
{
    assert(g_n == 2);
    assert(g_sent[0] == 'e' && g_sent[1] == 'q');
    if (!(g_n == 2 && g_sent[0] == 'e' && g_sent[1] == 'q'))
        fprintf(stderr, "keep-awake: wrong payload at %s\n", where);
}

int main(void)
{
    const struct keep_awake_io io = { flag_present, NULL, key, NULL };   /* no input recorded */
    long next = 0;

    /* 1. Cable power, setting on, guest running: exactly one nudge, and the
     * period moves on by KEEP_AWAKE_S. */
    g_flag = 1;
    assert(keep_awake_tick(&io, 'c', 1, 100, &next) == 1);
    expect_nudge("charging");
    assert(next == 100 + KEEP_AWAKE_S);

    /* 2. The next tick inside the period sends nothing: the interval is a
     * minimum, so 19 s later there is no second nudge. */
    g_n = 0;
    assert(keep_awake_tick(&io, 'c', 1, 100 + KEEP_AWAKE_S - 1, &next) == 0);
    assert(g_n == 0);

    /* 3. Full battery with a cable attached is still external power. */
    assert(keep_awake_tick(&io, 'f', 1, next, &next) == 1);
    expect_nudge("powered, full");

    /* 3b. External power resting (Not charging) is still a cable. */
    g_n = 0;
    assert(keep_awake_tick(&io, 'r', 1, next, &next) == 1);
    expect_nudge("external resting");

    /* 4. Battery only: nothing, ever. The loop bound is fixed before it runs,
     * because each due tick moves the period clock forward. */
    g_n = 0;
    for (long t = next, stop = next + 200; t < stop; t++)
        assert(keep_awake_tick(&io, 'u', 1, t, &next) == 0);
    assert(g_n == 0);

    /* 5. Setting off: nothing, even on a cable with a guest running. */
    g_flag = 0;
    g_n = 0;
    for (long t = next, stop = next + 200; t < stop; t++)
        assert(keep_awake_tick(&io, 'c', 1, t, &next) == 0);
    assert(g_n == 0);

    /* 6. No guest: nothing, even with the setting on and a cable. */
    g_flag = 1;
    g_n = 0;
    for (long t = next, stop = next + 200; t < stop; t++)
        assert(keep_awake_tick(&io, 'c', 0, t, &next) == 0);
    assert(g_n == 0);

    /* 7. An unknown power state is not a cable. */
    g_n = 0;
    for (long t = next, stop = next + 200; t < stop; t++)
        assert(keep_awake_tick(&io, 'x', 1, t, &next) == 0);
    assert(g_n == 0);

    /* 8. Over 200 s of cable power the count is exactly 200/KEEP_AWAKE_S
     * nudges (20 s period, 10 nudges) and nothing else: this is the cost
     * profile, two bytes per period. */
    g_n = 0;
    next = 1000;
    for (long t = 1000; t < 1200; t++)
        keep_awake_tick(&io, 'c', 1, t, &next);
    assert(g_n == 2 * (200 / KEEP_AWAKE_S));

    /* 9. A tick that does not send still moves the period, so a run that
     * starts on the battery does not burst when the cable arrives. */
    g_n = 0;
    next = 0;
    assert(keep_awake_tick(&io, 'u', 1, 500, &next) == 0);
    assert(next == 500 + KEEP_AWAKE_S);
    assert(keep_awake_tick(&io, 'c', 1, 500 + KEEP_AWAKE_S, &next) == 1);
    assert(g_n == 2);

    /* 10. A person's input inside the period suppresses the nudge; once they
     * have been idle for a whole period it resumes. */
    {
        const struct keep_awake_io io2 = { flag_present, NULL, key, last_input_s };
        g_n = 0;
        next = 0;
        g_last_input = 995;
        assert(keep_awake_tick(&io2, 'c', 1, 1000, &next) == 0);
        assert(g_n == 0);
        assert(next == 1000 + KEEP_AWAKE_S);
        assert(keep_awake_tick(&io2, 'c', 1, next, &next) == 1);
        expect_nudge("after a whole idle period");
        g_last_input = 0;
    }

    /* 11. The testing override sends on battery too, but still respects a
     * person's recent input and still needs a running guest. */
    {
        const struct keep_awake_io io3 = { flag_present, force_present, key, last_input_s };
        g_flag = 1;
        g_force = 1;
        g_n = 0;
        next = 0;
        g_last_input = 0;
        assert(keep_awake_tick(&io3, 'u', 1, 100, &next) == 1);
        expect_nudge("forced on battery");
        g_n = 0;
        assert(keep_awake_tick(&io3, 'u', 0, 100 + KEEP_AWAKE_S, &next) == 0);
        assert(g_n == 0);
        g_last_input = 100 + 2 * KEEP_AWAKE_S - 1;
        assert(keep_awake_tick(&io3, 'u', 1, 100 + 2 * KEEP_AWAKE_S, &next) == 0);
        assert(g_n == 0);
        g_last_input = 0;
        g_force = 0;
        g_n = 0;
        assert(keep_awake_tick(&io3, 'u', 1, 100 + 3 * KEEP_AWAKE_S, &next) == 0);
        assert(g_n == 0);
    }

    printf("keep-awake: PASS (one 'e','q' nudge per %d s, only on a cable with a running guest and no recent input; forced override works on battery)\n",
           KEEP_AWAKE_S);
    return 0;
}
