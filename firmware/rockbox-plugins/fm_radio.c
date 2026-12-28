/* SPDX-License-Identifier: GPL-2.0-or-later */

/* FM Radio: Plugins > Applications. A full-screen Rockbox radio panel drawn in
 * the owner's active theme (foreground/background colours and current font),
 * controlling the Y2's MT6627 tuner through the host radio bridge.
 *
 * Controls on the iPod click wheel:
 *   turn wheel    tune in 100 kHz steps (clamped to 87.5-108.0 MHz)
 *   Select/Right  toggle tuner power (and host FM audio)
 *   Left button   seek to the next station down
 *   hold Select   seek to the next station up
 *   Menu/Back     stop the radio and return to Plugins
 *
 * The host contract is hypercall 0x101: state 46 (fields by name), power 51,
 * tune 52, seek 53, audio 56, RDS 57, and open 48. When the host has no tuning ops
 * (older builds), the plugin falls back to the existing Alt handoff (48) so
 * the Iridium player still opens. The plugin never touches Linux files
 * directly and never stops the guest. */

#include "rb_api.h"
#include "rb_radio.h"

#define FM_SCREEN_W 320
#define FM_SCREEN_H 240
#define FM_MIN_KHZ 87500u
#define FM_MAX_KHZ 108000u
#define FM_STEP_KHZ 100u
#define FM_POLL_TICKS (RB_HZ * 2)
#define FM_POWER_SETTLE_TICKS 80
#define FM_SPLASH_TICKS (RB_HZ * 2)

struct fm_state {
    int available;          /* tuner device and capture exist */
    int jack;               /* 3.5 mm plug: the headphone cable is the antenna */
    int powered;            /* MT6627 tuner power */
    int stereo;             /* stereo pilot seen */
    int has_signal;         /* host reported a signal reading */
    int signal;             /* dBm */
    unsigned khz;           /* tuned frequency in kHz */
    char mode[12];          /* host FM mode: off, on or alt */
    char station[48];       /* optional RDS PS / station name */
    char rds[96];           /* optional RDS RadioText */
};

static struct fm_state g_state;
static char g_reply[1024];
static char g_err[128];
static char g_notice[96];
static int g_select_held;

/* ---- small freestanding helpers (no libc, no division) ------------------ */

static void fm_putc(char *dst, unsigned cap, char c)
{
    unsigned n = (unsigned)rb_str_len(dst);

    if (n + 1u < cap) {
        dst[n] = c;
        dst[n + 1u] = 0;
    }
}

/* Append an unsigned decimal number using subtraction only, so the plugin
 * links without libgcc division helpers on ARMv5TE. */
static void fm_add_uint(char *dst, unsigned cap, unsigned value)
{
    static const unsigned places[] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    unsigned i;
    int started = 0;

    for (i = 0; i < sizeof places / sizeof places[0]; i++) {
        unsigned d = 0;

        while (value >= places[i]) {
            value -= places[i];
            d++;
        }
        if (d || started || places[i] == 1u) {
            fm_putc(dst, cap, (char)('0' + d));
            started = 1;
        }
    }
}

static void fm_add_int(char *dst, unsigned cap, int value)
{
    if (value < 0) {
        fm_putc(dst, cap, '-');
        value = -value;
    }
    fm_add_uint(dst, cap, (unsigned)value);
}

static int fm_parse_int(const char *s, int *out)
{
    int neg = 0, value = 0, digits = 0;

    if (!s || !out)
        return 0;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        if (digits < 8)
            value = value * 10 + (*s - '0');
        digits++;
        s++;
    }
    if (!digits || *s)
        return 0;
    *out = neg ? -value : value;
    return 1;
}

static int fm_bool(const char *value)
{
    return rb_str_eq(value, "1") || rb_str_eq(value, "on") ||
           rb_str_eq(value, "yes") || rb_str_eq(value, "true");
}

/* "98.50 MHz" without division or modulo. */
static void fm_format_mhz(char *out, unsigned cap, unsigned khz)
{
    unsigned mhz = 0, rem, hundredths = 0, tens = 0;

    if (khz < FM_MIN_KHZ)
        khz = FM_MIN_KHZ;
    if (khz > FM_MAX_KHZ)
        khz = FM_MAX_KHZ;
    rem = khz;
    while (rem >= 1000u) {
        rem -= 1000u;
        mhz++;
    }
    while (rem >= 10u) {
        rem -= 10u;
        hundredths++;
    }
    if (hundredths > 99u)
        hundredths = 99u;
    while (hundredths >= 10u) {
        hundredths -= 10u;
        tens++;
    }
    out[0] = 0;
    fm_add_uint(out, cap, mhz);
    fm_putc(out, cap, '.');
    fm_putc(out, cap, (char)('0' + tens));
    fm_putc(out, cap, (char)('0' + hundredths));
    rb_str_add(out, cap, " MHz");
}

static void fm_uint_arg(char *out, unsigned cap, unsigned khz)
{
    out[0] = 0;
    fm_add_uint(out, cap, khz);
}

/* ---- host radio bridge -------------------------------------------------- */

static void fm_state_defaults(struct fm_state *s)
{
    rb_mem_zero(s, (uint32_t)sizeof *s);
    s->khz = FM_MIN_KHZ;
}

/* Parse the named lines of `fm-state`. Unknown keys are ignored so newer
 * host builds can add fields without breaking older plugins. */
static void fm_parse_state(const char *reply, struct fm_state *s)
{
    uint32_t i, n = rb_radio_line_count(reply);
    char key[24], value[128];

    fm_state_defaults(s);
    for (i = 0; i < n; i++) {
        const char *line = rb_radio_line(reply, i);
        int v;

        if (!rb_radio_field(line, 0, key, (uint32_t)sizeof key))
            continue;
        if (!rb_radio_field(line, 1, value, (uint32_t)sizeof value))
            value[0] = 0;
        if (rb_str_eq(key, "available"))
            s->available = fm_bool(value);
        else if (rb_str_eq(key, "jack"))
            s->jack = fm_bool(value);
        else if (rb_str_eq(key, "powered"))
            s->powered = fm_bool(value);
        else if (rb_str_eq(key, "stereo"))
            s->stereo = fm_bool(value);
        else if (rb_str_eq(key, "mode"))
            rb_str_copy(s->mode, (uint32_t)sizeof s->mode, value);
        else if (rb_str_eq(key, "khz") && fm_parse_int(value, &v) &&
                 v >= (int)FM_MIN_KHZ && v <= (int)FM_MAX_KHZ)
            s->khz = (unsigned)v;
        else if (rb_str_eq(key, "signal") && fm_parse_int(value, &v)) {
            s->has_signal = 1;
            s->signal = v;
        } else if (rb_str_eq(key, "station") || rb_str_eq(key, "rds_ps"))
            rb_str_copy(s->station, (uint32_t)sizeof s->station, value);
        else if (rb_str_eq(key, "rds_rt") || rb_str_eq(key, "rds"))
            rb_str_copy(s->rds, (uint32_t)sizeof s->rds, value);
    }
}

static int fm_state_same(const struct fm_state *a, const struct fm_state *b)
{
    return a->available == b->available && a->jack == b->jack &&
           a->powered == b->powered && a->stereo == b->stereo &&
           a->has_signal == b->has_signal && a->signal == b->signal &&
           a->khz == b->khz && rb_str_eq(a->mode, b->mode) &&
           rb_str_eq(a->station, b->station) && rb_str_eq(a->rds, b->rds);
}

static const char *fm_status_text(int status)
{
    const char *why = rb_radio_status_text(status);

    return why ? why : "Radio control failed";
}

/* Copy a negative transport status into g_err. */
static void fm_transport_error(int status)
{
    rb_str_copy(g_err, (uint32_t)sizeof g_err, fm_status_text(status));
}

/* Run a host radio command. Returns 0 on an ok answer, -1 on an error line or
 * transport failure with text in g_err, and -2 when the host returned no
 * text at all (an older bridge that does not know the operation). */
static int fm_command(enum rb_radio_op op, const char *request)
{
    int rc;

    g_reply[0] = 0;
    g_err[0] = 0;
    rc = rb_radio_call(op, request, g_reply, (uint32_t)sizeof g_reply);
    if (rc == RB_RADIO_ANSWERED) {
        if (rb_radio_error_detail(g_reply, g_err, (uint32_t)sizeof g_err))
            return -1;
        return 0;
    }
    if (g_reply[0] && rb_radio_error_detail(g_reply, g_err, (uint32_t)sizeof g_err))
        return -1;
    if (!g_reply[0] && rc < 0)
        return -2;
    fm_transport_error(rc);
    return -1;
}

/* RDS text answers `psn<TAB>name` and `rt<TAB>text` lines (op 57). Empty
 * values clear the old station name so stale text does not linger. */
static void fm_parse_rds(const char *reply, struct fm_state *s)
{
    uint32_t i, n = rb_radio_line_count(reply);
    char key[16], value[128];

    for (i = 0; i < n; i++) {
        const char *line = rb_radio_line(reply, i);

        if (!rb_radio_field(line, 0, key, (uint32_t)sizeof key))
            continue;
        if (!rb_radio_field(line, 1, value, (uint32_t)sizeof value))
            value[0] = 0;
        if (rb_str_eq(key, "psn"))
            rb_str_copy(s->station, (uint32_t)sizeof s->station, value);
        else if (rb_str_eq(key, "rt"))
            rb_str_copy(s->rds, (uint32_t)sizeof s->rds, value);
    }
}

/* The optional RDS platform file (op 57) is separate from fm-state. An older
 * host without the op keeps whatever fm-state itself reported. */
static void fm_query_rds(struct fm_state *s)
{
    int rc;

    g_reply[0] = 0;
    rc = rb_radio_call(RB_OP_FM_RDS, NULL, g_reply, (uint32_t)sizeof g_reply);
    if (rc != RB_RADIO_ANSWERED)
        return;
    if (rb_radio_error_detail(g_reply, NULL, 0))
        return;
    s->station[0] = 0;
    s->rds[0] = 0;
    fm_parse_rds(g_reply, s);
}

static int fm_read_state(struct fm_state *out)
{
    int rc;

    g_reply[0] = 0;
    g_err[0] = 0;
    rc = rb_radio_call(RB_OP_FM_STATE, NULL, g_reply, (uint32_t)sizeof g_reply);
    if (rc != RB_RADIO_ANSWERED) {
        fm_transport_error(rc);
        return 0;
    }
    if (rb_radio_error_detail(g_reply, g_err, (uint32_t)sizeof g_err))
        return 0;
    fm_parse_state(g_reply, out);
    fm_query_rds(out);
    return 1;
}

/* The `khz` field of a tune/seek answer, or 0 when absent or out of band. */
static unsigned fm_reply_khz(void)
{
    uint32_t i, n = rb_radio_line_count(g_reply);
    char key[16], value[24];
    int v;

    for (i = 0; i < n; i++) {
        const char *line = rb_radio_line(g_reply, i);

        if (rb_radio_field(line, 0, key, (uint32_t)sizeof key) &&
            rb_str_eq(key, "khz") &&
            rb_radio_field(line, 1, value, (uint32_t)sizeof value) &&
            fm_parse_int(value, &v) && v >= (int)FM_MIN_KHZ &&
            v <= (int)FM_MAX_KHZ)
            return (unsigned)v;
    }
    return 0;
}

static void fm_splash_error(void)
{
    if (g_err[0])
        rb->splash(FM_SPLASH_TICKS, g_err);
    else
        rb->splash(FM_SPLASH_TICKS, "Radio control failed");
}

static void fm_set_notice(const char *text)
{
    rb_str_copy(g_notice, (uint32_t)sizeof g_notice, text ? text : "");
}

/* Start or stop host-side tuning audio while the guest keeps running. An
 * older host without op 56 is not an error; the screen still works. */
static int fm_audio_set(int on)
{
    int rc = fm_command(RB_OP_FM_AUDIO, on ? "on" : "off");

    if (rc == -1 && on)
        fm_set_notice(g_err);
    return rc;
}

static int fm_tune_khz(unsigned khz)
{
    char arg[16];
    int rc;
    unsigned got;

    fm_uint_arg(arg, (uint32_t)sizeof arg, khz);
    rc = fm_command(RB_OP_FM_TUNE, arg);
    if (rc != 0)
        return rc;
    got = fm_reply_khz();
    g_state.khz = got ? got : khz;
    return 0;
}

static int fm_power_on(void)
{
    int rc;

    rc = fm_command(RB_OP_FM_POWER, "on");
    if (rc != 0)
        return rc;
    if (rb->sleep)
        rb->sleep(FM_POWER_SETTLE_TICKS);
    g_state.powered = 1;
    fm_set_notice("");
    if (fm_tune_khz(g_state.khz) != 0)
        fm_set_notice(g_err);
    fm_audio_set(1);
    return 0;
}

static int fm_power_off(void)
{
    int rc;

    fm_command(RB_OP_FM_AUDIO, "off");
    rc = fm_command(RB_OP_FM_POWER, "off");
    if (rc == 0)
        g_state.powered = 0;
    else if (rc == -1)
        fm_set_notice(g_err);
    return rc;
}

static void fm_tune_step(int dir)
{
    unsigned next = g_state.khz;

    if (dir < 0) {
        if (next >= FM_MIN_KHZ + FM_STEP_KHZ)
            next -= FM_STEP_KHZ;
        else
            next = FM_MIN_KHZ;
    } else {
        if (next + FM_STEP_KHZ <= FM_MAX_KHZ)
            next += FM_STEP_KHZ;
        else
            next = FM_MAX_KHZ;
    }
    if (next == g_state.khz)
        return;
    if (fm_tune_khz(next) != 0)
        fm_splash_error();
}

static void fm_seek(const char *dir)
{
    int rc;
    unsigned got;

    if (!g_state.powered) {
        rb->splash(FM_SPLASH_TICKS, "Turn the radio on first");
        return;
    }
    rc = fm_command(RB_OP_FM_SEEK, dir);
    if (rc != 0) {
        fm_splash_error();
        return;
    }
    got = fm_reply_khz();
    if (got)
        g_state.khz = got;
    fm_set_notice("");
}

static void fm_power_toggle(void)
{
    int rc;

    if (g_state.powered) {
        if (fm_power_off() == -1)
            fm_splash_error();
    } else {
        rc = fm_power_on();
        if (rc == -1)
            fm_splash_error();
        else if (rc == -2)
            rb->splash(FM_SPLASH_TICKS, "This host has no FM controls");
    }
}

/* ---- rendering ---------------------------------------------------------- */

/* Current theme metrics and, only when the theme font cannot fit the radio
 * layout, Rockbox's own built-in fixed font. The theme foreground and
 * background colours are always kept. */
static int fm_fit_font(void)
{
    int w = 0, h = 0;

    rb->lcd_getstringsize((const unsigned char *)"M", &w, &h);
    if (h <= 0)
        h = 8;
    rb->lcd_getstringsize((const unsigned char *)"108.00 MHz", &w, &h);
    if (h > 18 || w > FM_SCREEN_W - 24 || h * 12 > FM_SCREEN_H) {
        rb->lcd_setfont(RB_FONT_SYSFIXED);
        rb->lcd_getstringsize((const unsigned char *)"M", &w, &h);
        if (h <= 0)
            h = 8;
    }
    return h;
}

/* Draw a single line truncated to max_w pixels, centred when align is 1. */
static void fm_draw_fit(const char *text, int y, int max_w, int align)
{
    char buf[128], trial[132];
    unsigned len, keep, i;
    int w = 0, h = 0;

    if (!text || !text[0])
        return;
    rb_str_copy(buf, (uint32_t)sizeof buf, text);
    len = (unsigned)rb_str_len(buf);
    rb->lcd_getstringsize((const unsigned char *)buf, &w, &h);
    if (w > max_w && len > 3u) {
        for (keep = len; keep > 0; keep--) {
            unsigned n = keep > 3u ? keep - 3u : keep;

            for (i = 0; i < n; i++)
                trial[i] = buf[i];
            trial[n] = 0;
            if (keep > 3u)
                rb_str_add(trial, (uint32_t)sizeof trial, "...");
            rb->lcd_getstringsize((const unsigned char *)trial, &w, &h);
            if (w <= max_w)
                break;
        }
        rb_str_copy(buf, (uint32_t)sizeof buf, trial);
        rb->lcd_getstringsize((const unsigned char *)buf, &w, &h);
    }
    if (align) {
        int x = (FM_SCREEN_W - w) >> 1;

        if (x < 0)
            x = 0;
        rb->lcd_putsxy(x, y, (const unsigned char *)buf);
    } else {
        rb->lcd_putsxy(8, y, (const unsigned char *)buf);
    }
}

/* Signal bars: 1 bar per 10 dB above -100 dBm, capped at 8. */
static int fm_bars(const struct fm_state *s)
{
    int dbm;

    if (!s->powered || !s->has_signal)
        return 0;
    dbm = s->signal;
    if (dbm >= -30)
        return 8;
    if (dbm >= -40)
        return 7;
    if (dbm >= -50)
        return 6;
    if (dbm >= -60)
        return 5;
    if (dbm >= -70)
        return 4;
    if (dbm >= -80)
        return 3;
    if (dbm >= -90)
        return 2;
    if (dbm >= -100)
        return 1;
    return 0;
}

static void fm_draw_screen(void)
{
    unsigned fg = rb->lcd_get_foreground();
    unsigned bg = rb->lcd_get_background();
    int fh = fm_fit_font();
    int w = 0, h = 0, x, px, py, pw;
    char text[96], status[72];
    const char *state_word = g_state.powered ? "ON" : "OFF";
    const char *hint2 = "Left: seek down  Hold Select: seek up";
    const char *hint2_short = "Left: seek -  Hold: seek +";
    int hints_y, y_div, y_text, y_freq, y_bars, bars_h, y_status;
    int bars = fm_bars(&g_state);
    int i;

    rb->lcd_clear_display();
    rb->lcd_set_foreground(fg);

    /* Header: title left, inverse pill right in the theme's own colours. */
    rb->lcd_putsxy(8, 4, (const unsigned char *)"FM Radio");
    rb->lcd_getstringsize((const unsigned char *)state_word, &w, &h);
    pw = w + 12;
    px = FM_SCREEN_W - 8 - pw;
    py = 2;
    rb->lcd_fillrect(px, py, pw, fh + 4);
    rb->lcd_set_foreground(bg);
    rb->lcd_putsxy(px + 6, py + 2, (const unsigned char *)state_word);
    rb->lcd_set_foreground(fg);

    y_div = 4 + fh + 4;
    rb->lcd_fillrect(8, y_div, FM_SCREEN_W - 16, 1);

    /* Station / RDS lines, or a calm placeholder when the tuner gives none. */
    y_text = y_div + 7;
    if (g_state.station[0]) {
        fm_draw_fit(g_state.station, y_text, FM_SCREEN_W - 16, 1);
        y_text += fh + 2;
    }
    if (g_state.rds[0]) {
        fm_draw_fit(g_state.rds, y_text, FM_SCREEN_W - 16, 1);
        y_text += fh + 2;
    }
    if (!g_state.station[0] && !g_state.rds[0]) {
        fm_draw_fit("No RDS data", y_text, FM_SCREEN_W - 16, 1);
        y_text += fh + 2;
    }

    /* Frequency. */
    fm_format_mhz(text, (uint32_t)sizeof text, g_state.khz);
    y_freq = y_text + 10;
    fm_draw_fit(text, y_freq, FM_SCREEN_W - 16, 1);

    /* Signal bars. */
    y_bars = y_freq + fh + 14;
    bars_h = 26;
    hints_y = FM_SCREEN_H - (fh * 3 + 10);
    if (y_bars + bars_h + 4 > hints_y - 6)
        y_bars = hints_y - 6 - bars_h;
    x = (FM_SCREEN_W - 77) >> 1;
    for (i = 0; i < 8; i++) {
        int bh = (i + 1) * 3;

        if (i < bars)
            rb->lcd_fillrect(x + i * 10, y_bars + bars_h - bh, 7, bh);
        else
            rb->lcd_fillrect(x + i * 10, y_bars + bars_h - 1, 7, 1);
    }

    /* Signal and stereo state. */
    status[0] = 0;
    rb_str_add(status, (uint32_t)sizeof status, "Signal ");
    if (g_state.has_signal) {
        fm_add_int(status, (uint32_t)sizeof status, g_state.signal);
        rb_str_add(status, (uint32_t)sizeof status, " dBm");
    } else {
        rb_str_add(status, (uint32_t)sizeof status, "--");
    }
    rb_str_add(status, (uint32_t)sizeof status, g_state.stereo ? "   Stereo" : "   Mono");
    y_status = y_bars + bars_h + 6;
    rb->lcd_getstringsize((const unsigned char *)status, &w, &h);
    x = (FM_SCREEN_W - w) >> 1;
    if (x < 8)
        x = 8;
    rb->lcd_putsxy(x, y_status, (const unsigned char *)status);

    if (g_notice[0] && y_status + fh + 2 < hints_y - 6)
        fm_draw_fit(g_notice, y_status + fh + 2, FM_SCREEN_W - 16, 1);

    /* Bottom hints: keep the complete text when the theme font allows it. */
    rb->lcd_fillrect(8, hints_y - 5, FM_SCREEN_W - 16, 1);
    rb->lcd_getstringsize((const unsigned char *)hint2, &w, &h);
    if (w > FM_SCREEN_W - 16)
        hint2 = hint2_short;
    fm_draw_fit("Turn: tune   Select: power", hints_y, FM_SCREEN_W - 16, 1);
    fm_draw_fit(hint2, hints_y + fh + 2, FM_SCREEN_W - 16, 1);
    fm_draw_fit("Menu: exit", hints_y + (fh + 2) * 2, FM_SCREEN_W - 16, 1);

    rb->lcd_set_foreground(fg);
    rb->lcd_update();
}

/* ---- state refresh ------------------------------------------------------ */

enum fm_refresh {
    FM_REFRESH_ERROR = 0,
    FM_REFRESH_SAME,
    FM_REFRESH_CHANGED,
    FM_REFRESH_LOST
};

static int fm_refresh(void)
{
    struct fm_state next;

    if (!fm_read_state(&next))
        return FM_REFRESH_ERROR;
    if (!next.available || !next.jack) {
        int changed = !fm_state_same(&g_state, &next);

        g_state.available = next.available;
        g_state.jack = next.jack;
        return changed || g_state.powered ? FM_REFRESH_LOST : FM_REFRESH_SAME;
    }
    if (!fm_state_same(&g_state, &next)) {
        g_state = next;
        return FM_REFRESH_CHANGED;
    }
    return FM_REFRESH_SAME;
}

static int fm_legacy_open(void)
{
    int rc;

    if (!rb_str_eq(g_state.mode, "alt") && !rb_str_eq(g_state.mode, "iridium"))
        return 0;
    rc = fm_command(RB_OP_FM_OPEN, NULL);
    return rc == 0;
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    int rc, status;

    (void)parameter;
    g_select_held = 0;
    g_notice[0] = 0;
    fm_state_defaults(&g_state);

    if (!fm_read_state(&g_state)) {
        fm_splash_error();
        return RB_PLUGIN_OK;
    }
    if (!g_state.available) {
        rb->splash(FM_SPLASH_TICKS, "No FM tuner was found");
        return RB_PLUGIN_OK;
    }
    if (!g_state.jack) {
        rb->splash(FM_SPLASH_TICKS, "FM radio needs 3.5 mm headphones");
        return RB_PLUGIN_OK;
    }

    if (!g_state.powered) {
        rc = fm_power_on();
        if (rc != 0) {
            if (rc == -2 && fm_legacy_open())
                return RB_PLUGIN_OK;       /* older host: hand off to Alt */
            if (rc == -2)
                rb->splash(FM_SPLASH_TICKS, "This host has no FM controls");
            else
                fm_splash_error();
            return RB_PLUGIN_OK;
        }
    } else {
        fm_audio_set(1);
    }

    fm_draw_screen();

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_STD, FM_POLL_TICKS);

        if (action == RB_ACTION_NONE || action == RB_ACTION_UNKNOWN) {
            g_select_held = 0;
            status = fm_refresh();
            if (status == FM_REFRESH_LOST) {
                fm_power_off();
                rb->splash(FM_SPLASH_TICKS,
                           !g_state.available ? "No FM tuner was found"
                                              : "Headphones were unplugged");
                break;
            }
            if (status == FM_REFRESH_CHANGED)
                fm_draw_screen();
            continue;
        }
        if (action == RB_ACTION_REDRAW) {
            fm_draw_screen();
            continue;
        }
        if (action == RB_ACTION_STD_MENU)
            break;
        if (action == RB_ACTION_STD_OK) {
            if (g_select_held) {
                g_select_held = 0;         /* release after hold = seek up */
            } else {
                fm_power_toggle();
                fm_draw_screen();
            }
            continue;
        }
        if (action == RB_ACTION_STD_CONTEXT) {
            if (!g_select_held) {
                g_select_held = 1;
                fm_seek("up");
                fm_refresh();
                fm_draw_screen();
            }
            continue;
        }
        if (action == RB_ACTION_STD_CANCEL) {
            g_select_held = 0;
            fm_seek("down");
            fm_refresh();
            fm_draw_screen();
            continue;
        }
        if (action == RB_ACTION_STD_PREV || action == RB_ACTION_STD_PREVREPEAT) {
            g_select_held = 0;
            fm_tune_step(-1);
            fm_refresh();
            fm_draw_screen();
            continue;
        }
        if (action == RB_ACTION_STD_NEXT || action == RB_ACTION_STD_NEXTREPEAT) {
            g_select_held = 0;
            fm_tune_step(1);
            fm_refresh();
            fm_draw_screen();
            continue;
        }
        status = (int)rb_check_sys_event(action);
        if (status != (int)RB_PLUGIN_OK) {
            fm_power_off();
            return (enum rb_plugin_status)status;
        }
    }

    fm_power_off();
    return RB_PLUGIN_OK;
}
