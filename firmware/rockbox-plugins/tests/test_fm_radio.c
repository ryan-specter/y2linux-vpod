/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit tests for fm_radio.c: the themed FM GUI, tuning/seek/power
 * controls, RDS and signal display, old-host Alt fallback and unplug handling.
 * Mocks rb_radio_trap and rb_plugin_api so the exact guest code is exercised. */

#include "rb_api.h"
#include "rb_radio.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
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

/* ---- Host radio mock ---------------------------------------------------- */

static int h_available, h_jack, h_powered, h_stereo, h_has_signal, h_signal;
static unsigned h_khz;
static char h_mode[16];
static char h_psn[48], h_rt[96];
static int h_psn_set, h_rt_set;
static int h_new_ops;           /* 0: older host without FM tuning ops */
static int h_audio, h_open_called;
static int h_state_rc;          /* non-999 overrides the state transport result */
static int h_state_error, h_rds_error, h_seek_error, h_tune_error, h_power_error;
static int h_audio_error;
static const char *h_state_error_msg = "FM state failed";
static const char *h_seek_error_msg = "seek found no station";
static const char *h_tune_error_msg = "could not tune to that frequency";
static const char *h_power_error_msg = "FM tuner did not power on";
static const char *h_audio_error_msg = "Could not start FM audio";

struct call {
    uint32_t op;
    char req[64];
};

static struct call g_calls[128];
static int g_call_count;

static void record_call(uint32_t op, const char *req)
{
    if (g_call_count < (int)(sizeof g_calls / sizeof g_calls[0])) {
        g_calls[g_call_count].op = op;
        snprintf(g_calls[g_call_count].req, sizeof g_calls[g_call_count].req,
                 "%s", req ? req : "");
    }
    g_call_count++;
}

static int count_op(uint32_t op)
{
    int i, n = 0;

    for (i = 0; i < g_call_count && i < (int)(sizeof g_calls / sizeof g_calls[0]); i++)
        if (g_calls[i].op == op)
            n++;
    return n;
}

static const char *last_req(uint32_t op)
{
    int i;

    for (i = g_call_count - 1; i >= 0; i--)
        if (i < (int)(sizeof g_calls / sizeof g_calls[0]) && g_calls[i].op == op)
            return g_calls[i].req;
    return "";
}

static void reply_text(void *dst, uint32_t cap, const char *text)
{
    char *out = (char *)dst;
    size_t n;

    if (!out || !cap)
        return;
    n = text ? strlen(text) : 0;
    if (n >= cap)
        n = cap - 1;
    if (n)
        memcpy(out, text, n);
    out[n] = 0;
}

int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char req[128] = "";
    char reply[1024] = "";
    int rc = RB_RADIO_ANSWERED;

    if (b->request && b->request_len) {
        size_t n = b->request_len < sizeof req - 1 ? b->request_len : sizeof req - 1;
        memcpy(req, (const char *)b->request, n);
        req[n] = 0;
    }
    record_call(b->op, req);

    switch (b->op) {
    case RB_OP_FM_STATE:
        if (h_state_rc != 999) {
            rc = h_state_rc;
            reply[0] = 0;
        } else if (h_state_error) {
            snprintf(reply, sizeof reply, "error\t%s\n", h_state_error_msg);
        } else {
            snprintf(reply, sizeof reply,
                     "available\t%d\njack\t%d\nmode\t%s\npowered\t%d\nkhz\t%u\n%s%d\nstereo\t%d\n",
                     h_available, h_jack, h_mode, h_powered, h_khz,
                     h_has_signal ? "signal\t" : "signal_missing\t", h_signal,
                     h_stereo);
        }
        break;
    case RB_OP_FM_RDS:
        if (!h_new_ops) {
            rc = RB_RADIO_FAILED;
        } else if (h_rds_error) {
            snprintf(reply, sizeof reply, "error\tRDS unavailable\n");
        } else {
            snprintf(reply, sizeof reply, "psn\t%s\nrt\t%s\n",
                     h_psn_set ? h_psn : "", h_rt_set ? h_rt : "");
        }
        break;
    case RB_OP_FM_POWER:
        if (!h_new_ops) {
            rc = RB_RADIO_FAILED;
        } else if (h_power_error) {
            snprintf(reply, sizeof reply, "error\t%s\n", h_power_error_msg);
        } else if (strcmp(req, "on") == 0) {
            h_powered = 1;
            strcpy(reply, "ok\n");
        } else if (strcmp(req, "off") == 0) {
            h_powered = 0;
            strcpy(reply, "ok\n");
        } else {
            strcpy(reply, "error\tusage\n");
        }
        break;
    case RB_OP_FM_TUNE:
        if (!h_new_ops) {
            rc = RB_RADIO_FAILED;
        } else if (h_tune_error) {
            snprintf(reply, sizeof reply, "error\t%s\n", h_tune_error_msg);
        } else {
            int khz = atoi(req);

            if (khz < 87500 || khz > 108000) {
                strcpy(reply, "error\tfrequency out of the FM band\n");
            } else {
                h_khz = (unsigned)khz;
                snprintf(reply, sizeof reply, "khz\t%d\nok\n", khz);
            }
        }
        break;
    case RB_OP_FM_SEEK:
        if (!h_new_ops) {
            rc = RB_RADIO_FAILED;
        } else if (h_seek_error) {
            snprintf(reply, sizeof reply, "error\t%s\n", h_seek_error_msg);
        } else if (!h_powered) {
            strcpy(reply, "error\tthe tuner is off\n");
        } else if (strcmp(req, "up") == 0) {
            h_khz = 99500;
            snprintf(reply, sizeof reply, "khz\t%u\nok\n", h_khz);
        } else if (strcmp(req, "down") == 0) {
            h_khz = 98500;
            snprintf(reply, sizeof reply, "khz\t%u\nok\n", h_khz);
        } else {
            strcpy(reply, "error\tusage\n");
        }
        break;
    case RB_OP_FM_AUDIO:
        if (!h_new_ops) {
            rc = RB_RADIO_FAILED;
        } else if (h_audio_error && strcmp(req, "on") == 0) {
            snprintf(reply, sizeof reply, "error\t%s\n", h_audio_error_msg);
        } else if (strcmp(req, "on") == 0) {
            h_audio = 1;
            strcpy(reply, "ok\n");
        } else if (strcmp(req, "off") == 0) {
            h_audio = 0;
            strcpy(reply, "ok\n");
        } else {
            strcpy(reply, "error\tusage\n");
        }
        break;
    case RB_OP_FM_OPEN:
        h_open_called = 1;
        if (h_jack && h_available && strcmp(h_mode, "alt") == 0)
            strcpy(reply, "ok\n");
        else
            strcpy(reply, "error\tFM Radio is not in Alt mode\n");
        break;
    default:
        rc = RB_RADIO_FAILED;
        break;
    }
    reply_text((void *)b->reply, b->reply_size, reply);
    return rc;
}

/* ---- Rockbox API mock --------------------------------------------------- */

#define MAX_TEXTS 96
#define MAX_FILLS 256

static unsigned g_theme_fg = 0x112233u;
static unsigned g_theme_bg = 0x445566u;
static unsigned g_cur_fg;
static unsigned g_char_w, g_font_h;
static int g_font_sets;
static int g_last_font;
static char g_texts[MAX_TEXTS][128];
static unsigned g_text_colors[MAX_TEXTS];
static int g_text_count;
static unsigned g_fill_colors[MAX_FILLS];
static int g_fill_count;
static int g_clear_count, g_update_count, g_splash_count;
static char g_splash[256];
static int g_sleep_ticks;

static int g_actions[64];
static int g_action_count, g_action_index;
static int g_flip_jack_on_none;

static void reset_draw(void)
{
    g_theme_fg = 0x112233u;
    g_theme_bg = 0x445566u;
    g_cur_fg = g_theme_fg;
    g_char_w = 7;
    g_font_h = 11;
    g_font_sets = 0;
    g_last_font = -2;
    g_text_count = 0;
    g_fill_count = 0;
    g_clear_count = 0;
    g_update_count = 0;
    g_splash_count = 0;
    g_splash[0] = 0;
    g_sleep_ticks = 0;
}

static void reset_host(void)
{
    h_available = 1;
    h_jack = 1;
    h_powered = 0;
    h_stereo = 1;
    h_has_signal = 1;
    h_signal = -42;
    h_khz = 98500;
    strcpy(h_mode, "alt");
    strcpy(h_psn, "KISS FM");
    strcpy(h_rt, "Rock and roll");
    h_psn_set = 1;
    h_rt_set = 1;
    h_new_ops = 1;
    h_audio = 0;
    h_open_called = 0;
    h_state_rc = 999;
    h_state_error = 0;
    h_rds_error = 0;
    h_seek_error = 0;
    h_tune_error = 0;
    h_power_error = 0;
    h_audio_error = 0;
    g_call_count = 0;
    g_action_count = 0;
    g_action_index = 0;
    g_flip_jack_on_none = 0;
}

static void add_action(int action)
{
    if (g_action_count < (int)(sizeof g_actions / sizeof g_actions[0]))
        g_actions[g_action_count++] = action;
}

static void mock_splash(int ticks, const char *str)
{
    (void)ticks;
    snprintf(g_splash, sizeof g_splash, "%s", str ? str : "");
    g_splash_count++;
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;

    (void)ticks;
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

static int mock_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

static void mock_lcd_update(void) { g_update_count++; }
static void mock_lcd_clear_display(void)
{
    g_text_count = 0;
    g_fill_count = 0;
    g_clear_count++;
    g_cur_fg = g_theme_fg;
}
static int mock_lcd_getstringsize(const unsigned char *str, int *w, int *h)
{
    int n = str ? (int)strlen((const char *)str) : 0;

    if (w)
        *w = n * (int)g_char_w;
    if (h)
        *h = (int)g_font_h;
    return 0;
}
static void mock_lcd_putsxy(int x, int y, const unsigned char *string)
{
    (void)x;
    (void)y;
    if (g_text_count < MAX_TEXTS) {
        snprintf(g_texts[g_text_count], sizeof g_texts[g_text_count], "%s",
                 string ? (const char *)string : "");
        g_text_colors[g_text_count] = g_cur_fg;
    }
    g_text_count++;
}
static void mock_lcd_setfont(int font)
{
    g_font_sets++;
    g_last_font = font;
    if (font == RB_FONT_SYSFIXED) {
        g_char_w = 6;
        g_font_h = 8;
    }
}
static void mock_lcd_fillrect(int x, int y, int width, int height)
{
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    if (g_fill_count < MAX_FILLS)
        g_fill_colors[g_fill_count] = g_cur_fg;
    g_fill_count++;
}
static void mock_lcd_set_foreground(unsigned color) { g_cur_fg = color; }
static unsigned mock_lcd_get_foreground(void) { return g_theme_fg; }
static void mock_lcd_set_background(unsigned color) { (void)color; }
static unsigned mock_lcd_get_background(void) { return g_theme_bg; }

static int mock_get_action(int context, int timeout)
{
    int action;

    (void)context;
    (void)timeout;
    if (g_action_index < g_action_count)
        action = g_actions[g_action_index++];
    else
        action = RB_ACTION_STD_MENU;
    if (action == RB_ACTION_NONE && g_flip_jack_on_none) {
        h_jack = 0;
        g_flip_jack_on_none = 0;
    }
    return action;
}

static unsigned mock_sleep(unsigned ticks)
{
    g_sleep_ticks += (int)ticks;
    return 0;
}
static void mock_yield(void) {}
static long mock_default_event_handler(long event) { return event == RB_ACTION_NONE ? 0 : 0; }
static void mock_commit_dcache(void) {}
static void *mock_memset(void *dst, int c, size_t n) { return memset(dst, c, n); }
static void *mock_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }

static const struct rb_plugin_api mock_api = {
    .rbversion = "4.0",
    .splash = mock_splash,
    .splashf = mock_splashf,
    .splash_progress = mock_splash_progress,
    .lcd_update = mock_lcd_update,
    .lcd_clear_display = mock_lcd_clear_display,
    .lcd_getstringsize = mock_lcd_getstringsize,
    .lcd_putsxy = mock_lcd_putsxy,
    .lcd_setfont = mock_lcd_setfont,
    .lcd_fillrect = mock_lcd_fillrect,
    .lcd_set_foreground = mock_lcd_set_foreground,
    .lcd_get_foreground = mock_lcd_get_foreground,
    .lcd_set_background = mock_lcd_set_background,
    .lcd_get_background = mock_lcd_get_background,
    .get_action = mock_get_action,
    .sleep = mock_sleep,
    .yield = mock_yield,
    .default_event_handler = mock_default_event_handler,
    .commit_dcache = mock_commit_dcache,
    .snprintf = mock_snprintf,
    .memset = mock_memset,
    .memcpy = mock_memcpy,
};

const struct rb_plugin_api *rb = &mock_api;

/* ---- helpers ------------------------------------------------------------ */

static void reset_all(void)
{
    reset_host();
    reset_draw();
}

static int text_present(const char *needle)
{
    int i, limit = g_text_count < MAX_TEXTS ? g_text_count : MAX_TEXTS;

    for (i = 0; i < limit; i++)
        if (strstr(g_texts[i], needle) != NULL)
            return 1;
    return 0;
}

static unsigned text_color(const char *needle)
{
    int i, limit = g_text_count < MAX_TEXTS ? g_text_count : MAX_TEXTS;

    for (i = 0; i < limit; i++)
        if (strcmp(g_texts[i], needle) == 0)
            return g_text_colors[i];
    return 0;
}

static int uses_only_theme_colours(void)
{
    int i, limit = g_fill_count < MAX_FILLS ? g_fill_count : MAX_FILLS;

    for (i = 0; i < limit; i++)
        if (g_fill_colors[i] != g_theme_fg && g_fill_colors[i] != g_theme_bg)
            return 0;
    return 1;
}

static int all_text_fits(void)
{
    int i;

    for (i = 0; i < g_text_count && i < MAX_TEXTS; i++)
        if ((int)strlen(g_texts[i]) * (int)g_char_w > 320)
            return 0;
    return 1;
}

static enum rb_plugin_status run_plugin(void)
{
    return plugin_start(NULL);
}

/* Fill the screen call captures the first draw and each redraw. */
static int screen_was_drawn(void) { return g_update_count > 0 && g_clear_count > 0; }

/* ---- tests -------------------------------------------------------------- */

static void test_no_host_and_errors(void)
{
    reset_all();
    h_state_rc = RB_RADIO_NO_CONTROL;
    check(run_plugin() == RB_PLUGIN_OK, "no host returns OK");
    check_str(g_splash, "No radio control", "no host splash");
    check(g_call_count == 1 && g_calls[0].op == RB_OP_FM_STATE,
          "no host only queries state");
    check(!screen_was_drawn(), "no host draws no screen");

    reset_all();
    h_state_error = 1;
    check(run_plugin() == RB_PLUGIN_OK, "state error returns OK");
    check_str(g_splash, "FM state failed", "state error detail shown");
    check(count_op(RB_OP_FM_POWER) == 0, "state error does not power on");

    reset_all();
    h_available = 0;
    run_plugin();
    check_str(g_splash, "No FM tuner was found", "no tuner splash");
    check(screen_was_drawn() == 0, "no tuner draws no screen");

    reset_all();
    h_jack = 0;
    run_plugin();
    check_str(g_splash, "FM radio needs 3.5 mm headphones", "no jack splash");
    check(count_op(RB_OP_FM_POWER) == 0, "no jack does not start tuner");
}

static void test_legacy_alt_fallback(void)
{
    reset_all();
    h_new_ops = 0;
    h_mode[0] = 0;
    strcpy(h_mode, "alt");
    check(run_plugin() == RB_PLUGIN_OK, "legacy fallback returns OK");
    check(h_open_called == 1, "legacy host opens Alt");
    check(count_op(RB_OP_FM_OPEN) == 1, "legacy calls op 48 once");
    check(g_clear_count == 0, "legacy fallback leaves screen to Iridium");

    reset_all();
    h_new_ops = 0;
    strcpy(h_mode, "off");
    run_plugin();
    check(h_open_called == 0, "legacy mode off does not open Alt");
    check(strstr(g_splash, "no FM controls") != NULL, "legacy unsupported message");
}

static void test_gui_and_controls(void)
{
    reset_all();
    h_powered = 0;
    h_khz = 98500;
    strcpy(h_mode, "off");          /* the GUI works in every mode */
    add_action(RB_ACTION_STD_NEXT);
    add_action(RB_ACTION_STD_PREV);
    add_action(RB_ACTION_STD_CONTEXT);   /* hold Select: seek up */
    add_action(RB_ACTION_STD_OK);        /* release after hold: no power toggle */
    add_action(RB_ACTION_STD_OK);        /* short Select: power off */
    add_action(RB_ACTION_STD_OK);        /* short Select: power on */
    add_action(RB_ACTION_STD_CANCEL);    /* Left: seek down */
    add_action(RB_ACTION_NONE);          /* idle refresh */
    add_action(RB_ACTION_STD_MENU);      /* exit */

    check(run_plugin() == RB_PLUGIN_OK, "GUI flow returns OK");
    check(screen_was_drawn(), "GUI draws a screen");
    check(h_powered == 0 && h_audio == 0, "exit stops tuner and audio");
    check(g_sleep_ticks == 160, "each power on waits for the tuner");

    /* Startup powered the tuner, tuned the saved station and started audio. */
    check(count_op(RB_OP_FM_POWER) >= 2, "power was toggled");
    check(count_op(RB_OP_FM_TUNE) >= 2, "tune was sent");
    check(count_op(RB_OP_FM_AUDIO) >= 2, "audio was started and stopped");
    check(count_op(RB_OP_FM_SEEK) == 2, "two seeks were requested");
    check(strcmp(last_req(RB_OP_FM_TUNE), "99500") == 0,
          "power back on tunes the last frequency");
    check(strstr(g_splash, "Headphones") == NULL,
          "normal exit shows no unplug splash");
}

static void test_theme_and_screen_content(void)
{
    reset_all();
    h_powered = 1;
    h_khz = 98500;
    h_signal = -42;
    h_stereo = 1;
    strcpy(h_psn, "KISS FM");
    strcpy(h_rt, "Rock and roll");
    add_action(RB_ACTION_STD_MENU);
    run_plugin();

    check(text_present("FM Radio"), "title is drawn");
    check(text_present("98.50 MHz"), "formatted frequency is drawn");
    check(text_present("ON"), "power pill is drawn");
    check(text_present("KISS FM"), "RDS station name is drawn");
    check(text_present("Rock and roll"), "RDS RadioText is drawn");
    check(text_present("Signal -42 dBm   Stereo"), "signal and stereo line");
    check(text_present("Turn: tune   Select: power"), "tuning hint is drawn");
    check(text_present("Left: seek down  Hold Select: seek up"),
          "seek hints are drawn");
    check(text_present("Menu: exit"), "exit hint is drawn");
    check(uses_only_theme_colours(), "fills use only theme fg/bg");
    check(text_color("ON") == 0x445566u, "ON pill uses theme background ink");
    check(g_fill_count > 0, "signal bars/divider were filled");
    check(all_text_fits(), "every drawn line fits the 320 px screen");
    check(g_font_sets == 0, "normal theme font is kept");
    check(rb->lcd_get_foreground() == 0x112233u &&
          rb->lcd_get_background() == 0x445566u,
          "theme colours are unchanged after drawing");
}

static void test_missing_rds_and_signal(void)
{
    reset_all();
    h_powered = 1;
    h_psn_set = 0;
    h_rt_set = 0;
    h_has_signal = 0;
    h_stereo = 0;
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(text_present("No RDS data"), "missing RDS placeholder is drawn");
    check(text_present("Signal --   Mono"), "missing signal and mono line");
    check(!text_present("KISS FM"), "no stale station text");
}

static void test_wheel_clamp_and_power_controls(void)
{
    reset_all();
    h_powered = 1;
    h_khz = 87500;
    add_action(RB_ACTION_STD_PREV);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(count_op(RB_OP_FM_TUNE) == 0, "lower band edge does not tune below 87.5");

    reset_all();
    h_powered = 1;
    h_khz = 108000;
    add_action(RB_ACTION_STD_NEXTREPEAT);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(count_op(RB_OP_FM_TUNE) == 0, "upper band edge does not tune above 108.0");

    reset_all();
    h_powered = 1;
    h_khz = 100000;
    add_action(RB_ACTION_STD_NEXT);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(strcmp(last_req(RB_OP_FM_TUNE), "100100") == 0,
          "one wheel notch tunes 100 kHz up");
    check(count_op(RB_OP_FM_POWER) == 1 &&
          strcmp(last_req(RB_OP_FM_POWER), "off") == 0,
          "exit powers the already-on tuner off");

    reset_all();
    h_powered = 1;
    add_action(RB_ACTION_STD_OK);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(count_op(RB_OP_FM_POWER) == 2,
          "short Select turns the tuner off and exit is a no-op");
}

static void test_seek_error_and_unplug(void)
{
    reset_all();
    h_powered = 1;
    h_khz = 98500;
    h_seek_error = 1;
    add_action(RB_ACTION_STD_CANCEL);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check_str(g_splash, "seek found no station", "seek error detail shown");
    check(strcmp(last_req(RB_OP_FM_SEEK), "down") == 0, "Left seeks down");
    check(h_khz == 98500, "failed seek keeps frequency");

    reset_all();
    h_powered = 1;
    h_khz = 98500;
    g_flip_jack_on_none = 1;
    add_action(RB_ACTION_NONE);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check_str(g_splash, "Headphones were unplugged", "unplug splash");
    check(h_powered == 0 && h_audio == 0, "unplug stops tuner and audio");

    reset_all();
    h_powered = 1;
    add_action(RB_ACTION_STD_CONTEXT);
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(strcmp(last_req(RB_OP_FM_SEEK), "up") == 0, "hold Select seeks up");
}

static void test_audio_notice_and_font_fallback(void)
{
    reset_all();
    h_powered = 0;
    h_audio_error = 1;
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(text_present("Could not start FM audio"),
          "audio start error becomes a visible notice");
    check(h_powered == 0, "exit still stops tuner");

    reset_all();
    h_powered = 1;
    g_char_w = 22;
    g_font_h = 26;
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(g_font_sets == 1 && g_last_font == RB_FONT_SYSFIXED,
          "oversized theme font falls back to fixed font");
    check(text_present("98.50 MHz"), "frequency still drawn after fallback");
    check(all_text_fits(), "fallback font keeps text on screen");

    reset_all();
    h_powered = 1;
    g_char_w = 11;
    g_font_h = 12;
    add_action(RB_ACTION_STD_MENU);
    run_plugin();
    check(text_present("Left: seek -  Hold: seek +"),
          "compact seek hint is used when the long hint does not fit");
}

int main(void)
{
    check(RB_OP_FM_STATE == 46, "FM state op is 46");
    check(RB_OP_FM_MODE == 47, "FM mode op is 47");
    check(RB_OP_FM_OPEN == 48, "FM open op is 48");
    check(RB_OP_FM_POWER == 51, "FM power op is 51");
    check(RB_OP_FM_TUNE == 52, "FM tune op is 52");
    check(RB_OP_FM_SEEK == 53, "FM seek op is 53");
    check(RB_OP_FM_AUDIO == 56, "FM audio op is 56");
    check(RB_OP_FM_RDS == 57, "FM RDS op is 57");

    test_no_host_and_errors();
    test_legacy_alt_fallback();
    test_gui_and_controls();
    test_theme_and_screen_content();
    test_missing_rds_and_signal();
    test_wheel_clamp_and_power_controls();
    test_seek_error_and_unplug();
    test_audio_notice_and_font_fallback();

    if (g_failures) {
        fprintf(stderr, "test_fm_radio: %d failed of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("test_fm_radio: ok (%d checks)\n", g_checks);
    return 0;
}
