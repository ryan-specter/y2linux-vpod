/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit tests for fm_radio.c: state parsing, jack/tuner/mode messages and
 * the fm-open handoff, with mocked rb_radio_trap and rb_plugin_api. */

#include "rb_api.h"
#include "rb_radio.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int g_failures;
static int g_checks;

static void check(int cond, const char *name)
{
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_failures++;
    }
}

static void check_str(const char *got, const char *want, const char *name)
{
    g_checks++;
    if (!got || !want || strcmp(got, want) != 0) {
        fprintf(stderr, "FAIL: %s (got \"%s\", want \"%s\")\n", name,
                got ? got : "(null)", want ? want : "(null)");
        g_failures++;
    }
}

/* ---- Rockbox API mocks -------------------------------------------------- */

static char g_splash[256];
static int g_splash_ticks;
static int g_splash_count;

static void mock_splash(int ticks, const char *str)
{
    g_splash_ticks = ticks;
    snprintf(g_splash, sizeof g_splash, "%s", str ? str : "");
    g_splash_count++;
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;

    g_splash_ticks = ticks;
    va_start(ap, fmt);
    vsnprintf(g_splash, sizeof g_splash, fmt ? fmt : "", ap);
    va_end(ap);
    g_splash_count++;
}

static void mock_splash_progress(int current, int total, const char *fmt, ...)
{
    (void)current;
    (void)total;
    (void)fmt;
}

static void *mock_zero(void *dst, int c, size_t n)
{
    return memset(dst, c, n);
}

static void *mock_copy(void *dst, const void *src, size_t n)
{
    return memcpy(dst, src, n);
}

static const struct rb_plugin_api mock_api = {
    .splash = mock_splash,
    .splashf = mock_splashf,
    .splash_progress = mock_splash_progress,
    .memset = mock_zero,
    .memcpy = mock_copy,
};

const struct rb_plugin_api *rb = &mock_api;

/* ---- Hypercall 0x101 scripted mock ------------------------------------- */

#define MAX_CALLS 8
struct call_step {
    uint32_t op;
    int ret;
    const char *reply;
};

static struct call_step g_steps[MAX_CALLS];
static int g_step_count;
static int g_step_index;
static uint32_t g_calls[MAX_CALLS];
static int g_call_count;

static void script_reset(void)
{
    memset(g_steps, 0, sizeof g_steps);
    memset(g_calls, 0, sizeof g_calls);
    g_step_count = 0;
    g_step_index = 0;
    g_call_count = 0;
    g_splash[0] = 0;
    g_splash_ticks = 0;
    g_splash_count = 0;
}

static void script_push(uint32_t op, int ret, const char *reply)
{
    if (g_step_count < MAX_CALLS) {
        g_steps[g_step_count].op = op;
        g_steps[g_step_count].ret = ret;
        g_steps[g_step_count].reply = reply;
        g_step_count++;
    }
}

int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    const struct call_step *step;
    char *dst = (char *)b->reply;
    size_t n;

    if (g_call_count < MAX_CALLS)
        g_calls[g_call_count] = b->op;
    g_call_count++;
    if (g_step_index >= g_step_count)
        return RB_RADIO_NO_CONTROL;
    step = &g_steps[g_step_index++];
    if (step->op && step->op != b->op) {
        fprintf(stderr, "FAIL: unexpected op %u (wanted %u)\n",
                (unsigned)b->op, (unsigned)step->op);
        g_failures++;
    }
    if (dst && b->reply_size && step->reply) {
        n = strlen(step->reply);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, step->reply, n);
        dst[n] = 0;
    }
    return step->ret;
}

static int saw_op(uint32_t op)
{
    int i;

    for (i = 0; i < g_call_count; i++)
        if (g_calls[i] == op)
            return 1;
    return 0;
}

static void run_case(const char *name, const char *state_reply, int state_ret,
                     const char *open_reply, int open_ret)
{
    enum rb_plugin_status rc;

    (void)name;
    script_reset();
    script_push(RB_OP_FM_STATE, state_ret, state_reply);
    if (open_reply || open_ret != RB_RADIO_ANSWERED)
        script_push(RB_OP_FM_OPEN, open_ret, open_reply);
    rc = plugin_start(NULL);
    check(rc == RB_PLUGIN_OK, "plugin always returns PLUGIN_OK");
}

int main(void)
{
    static const char state_alt[] =
        "available\t1\njack\t1\nmode\talt\npowered\t0\nkhz\t98500\ncapture\tplughw:0,2\n";

    check(RB_OP_FM_STATE == 46, "FM state op is 46");
    check(RB_OP_FM_MODE == 47, "FM mode op is 47");
    check(RB_OP_FM_OPEN == 48, "FM open op is 48");

    /* Host missing or failed: no Radio control message, no fm-open. */
    run_case("no host", "", RB_RADIO_NO_CONTROL, NULL, RB_RADIO_ANSWERED);
    check(g_call_count == 1 && g_calls[0] == RB_OP_FM_STATE, "no host only queries state");
    check_str(g_splash, "No radio control", "no host splash");

    run_case("timeout", "", RB_RADIO_TIMED_OUT, NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "Radio control timed out", "timeout splash");

    /* An error line from podium-radio-ctl is shown as its detail. */
    run_case("state error", "error\tFM radio control failed\n", RB_RADIO_FAILED,
             NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "FM radio control failed", "state error detail");
    check(!saw_op(RB_OP_FM_OPEN), "state error does not open radio");

    run_case("blank state error", "error\t\n", RB_RADIO_FAILED,
             NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "Operation failed", "empty error detail fallback");

    /* Jack first: the cable is the antenna. */
    run_case("no jack", "available\t1\njack\t0\nmode\talt\n", RB_RADIO_ANSWERED,
             NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "FM radio needs 3.5 mm headphones", "no jack splash");
    check(g_splash_ticks == RB_HZ * 3, "no jack splash time");
    check(!saw_op(RB_OP_FM_OPEN), "no jack does not open radio");

    /* No tuner. */
    run_case("no tuner", "available\t0\njack\t1\nmode\talt\n", RB_RADIO_ANSWERED,
             NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "No FM tuner was found", "no tuner splash");
    check(!saw_op(RB_OP_FM_OPEN), "no tuner does not open radio");

    /* FM mode Off. */
    run_case("mode off", "available\t1\njack\t1\nmode\toff\n", RB_RADIO_ANSWERED,
             NULL, RB_RADIO_ANSWERED);
    check(strstr(g_splash, "off") != NULL && strstr(g_splash, "Alt") != NULL,
          "off splash names Alt");
    check(!saw_op(RB_OP_FM_OPEN), "off does not open radio");

    /* FM mode On/native: Rockbox 6G has no native Radio app, point to Alt. */
    run_case("mode on", "available\t1\njack\t1\nmode\ton\n", RB_RADIO_ANSWERED,
             NULL, RB_RADIO_ANSWERED);
    check(strstr(g_splash, "Alt") != NULL, "on splash names Alt");
    check(!saw_op(RB_OP_FM_OPEN), "on does not open radio");

    run_case("legacy native", "available\t1\njack\t1\nmode\tnative\n",
             RB_RADIO_ANSWERED, NULL, RB_RADIO_ANSWERED);
    check(strstr(g_splash, "Alt") != NULL, "native splash names Alt");
    check(!saw_op(RB_OP_FM_OPEN), "native does not open radio");

    /* Unknown non-empty mode is refused before opening. */
    run_case("unknown mode", "available\t1\njack\t1\nmode\tweird\n",
             RB_RADIO_ANSWERED, NULL, RB_RADIO_ANSWERED);
    check_str(g_splash, "FM Radio is not ready", "unknown mode splash");
    check(!saw_op(RB_OP_FM_OPEN), "unknown mode does not open radio");

    /* Alt mode with jack and tuner: open succeeds and leaves no splash. */
    run_case("alt open ok", state_alt, RB_RADIO_ANSWERED, "ok\n", RB_RADIO_ANSWERED);
    check(g_call_count == 2 && g_calls[0] == RB_OP_FM_STATE &&
          g_calls[1] == RB_OP_FM_OPEN, "alt calls state then open");
    check(g_splash_count == 0, "successful open shows no splash");

    /* Older ctl string "iridium" is treated as Alt too. */
    run_case("legacy iridium", "available\t1\njack\t1\nmode\tiridium\n",
             RB_RADIO_ANSWERED, "ok\n", RB_RADIO_ANSWERED);
    check(saw_op(RB_OP_FM_OPEN) && g_splash_count == 0, "legacy iridium opens");

    /* fm-open error line is shown verbatim. */
    run_case("open error", state_alt, RB_RADIO_ANSWERED,
             "error\tFM radio is off. Set it to Alt in the Quick Menu.\n",
             RB_RADIO_FAILED);
    check(saw_op(RB_OP_FM_OPEN), "open error was attempted");
    check_str(g_splash, "FM radio is off. Set it to Alt in the Quick Menu.",
              "open error detail");

    /* fm-open transport failure uses the status text. */
    run_case("open timeout", state_alt, RB_RADIO_ANSWERED, "", RB_RADIO_TIMED_OUT);
    check_str(g_splash, "Radio control timed out", "open timeout splash");

    /* Field order does not matter; blank lines and extra fields are ignored. */
    run_case("reordered fields",
             "\nmode\talt\nunknown\tx\njack\t1\navailable\t1\n",
             RB_RADIO_ANSWERED, "ok\n", RB_RADIO_ANSWERED);
    check(saw_op(RB_OP_FM_OPEN) && g_splash_count == 0, "field order independent");

    /* Boolean-friendly "on"/"yes" values are accepted for jack/available. */
    run_case("word booleans", "available\tyes\njack\ton\nmode\talt\n",
             RB_RADIO_ANSWERED, "ok\n", RB_RADIO_ANSWERED);
    check(saw_op(RB_OP_FM_OPEN) && g_splash_count == 0, "word booleans accepted");

    if (g_failures) {
        fprintf(stderr, "test_fm_radio: %d failed of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("test_fm_radio: ok (%d checks)\n", g_checks);
    return 0;
}
