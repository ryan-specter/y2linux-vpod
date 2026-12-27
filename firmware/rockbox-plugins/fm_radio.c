/* SPDX-License-Identifier: GPL-2.0-or-later */

/* FM Radio: Plugins > Applications. Rockbox 4.0 for the 6G has no Radio app
 * of its own (the build has no tuner driver), so this plugin asks the host for
 * the FM state and opens Iridium's 1:1 Classic Radio screen when FM mode is
 * Alt and the 3.5 mm antenna plug is in. The host front end asks first, stops
 * the guest while the radio plays, and restarts it when the player exits. */

#include "rb_api.h"
#include "rb_radio.h"

#define FM_SPLASH_TICKS (RB_HZ * 3)

struct fm_state {
    int available;
    int jack;
    char mode[16];
};

static struct fm_state g_fm;
static char g_reply[512];
static char g_detail[128];

static void fm_parse_state(const char *reply)
{
    uint32_t i, n = rb_radio_line_count(reply);
    char key[24], val[24];

    g_fm.available = 0;
    g_fm.jack = 0;
    g_fm.mode[0] = 0;
    for (i = 0; i < n; i++) {
        const char *line = rb_radio_line(reply, i);

        if (!line || !rb_radio_field(line, 0, key, (uint32_t)sizeof key))
            continue;
        if (!rb_radio_field(line, 1, val, (uint32_t)sizeof val))
            val[0] = 0;
        if (rb_str_eq(key, "available"))
            g_fm.available = rb_str_eq(val, "1") || rb_str_eq(val, "on") ||
                             rb_str_eq(val, "yes");
        else if (rb_str_eq(key, "jack"))
            g_fm.jack = rb_str_eq(val, "1") || rb_str_eq(val, "on") ||
                        rb_str_eq(val, "yes");
        else if (rb_str_eq(key, "mode"))
            rb_str_copy(g_fm.mode, (uint32_t)sizeof g_fm.mode, val);
    }
}

static int fm_is_alt(const char *mode)
{
    return rb_str_eq(mode, "alt") || rb_str_eq(mode, "iridium");
}

static int fm_is_on(const char *mode)
{
    return rb_str_eq(mode, "on") || rb_str_eq(mode, "native");
}

static void fm_show_host_error(int rc)
{
    if (rb_radio_error_detail(g_reply, g_detail, (uint32_t)sizeof g_detail)) {
        rb->splashf(FM_SPLASH_TICKS, "%s", g_detail);
    } else {
        const char *text = rb_radio_status_text(rc);

        rb->splash(FM_SPLASH_TICKS, text ? text : "FM radio is not available");
    }
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    int rc;

    (void)parameter;
    g_reply[0] = 0;
    rc = rb_radio_call(RB_OP_FM_STATE, NULL, g_reply, (uint32_t)sizeof g_reply);
    if (rc != RB_RADIO_ANSWERED) {
        fm_show_host_error(rc);
        return RB_PLUGIN_OK;
    }
    if (rb_radio_error_detail(g_reply, g_detail, (uint32_t)sizeof g_detail)) {
        rb->splashf(FM_SPLASH_TICKS, "%s", g_detail);
        return RB_PLUGIN_OK;
    }
    fm_parse_state(g_reply);

    if (!g_fm.jack) {
        rb->splash(FM_SPLASH_TICKS, "FM radio needs 3.5 mm headphones");
        return RB_PLUGIN_OK;
    }
    if (!g_fm.available) {
        rb->splash(FM_SPLASH_TICKS, "No FM tuner was found");
        return RB_PLUGIN_OK;
    }
    if (rb_str_eq(g_fm.mode, "off")) {
        rb->splash(FM_SPLASH_TICKS,
                   "FM Radio is off. Set it to Alt in the Quick Menu.");
        return RB_PLUGIN_OK;
    }
    if (fm_is_on(g_fm.mode)) {
        rb->splash(FM_SPLASH_TICKS,
                   "Rockbox needs Alt mode. Set FM Radio to Alt in the Quick Menu.");
        return RB_PLUGIN_OK;
    }
    /* Alt mode, or an older host whose mode string is not recognised: the
     * host validates the mode, jack and tuner again and returns its reason. */
    if (g_fm.mode[0] && !fm_is_alt(g_fm.mode)) {
        rb->splash(FM_SPLASH_TICKS, "FM Radio is not ready");
        return RB_PLUGIN_OK;
    }

    g_reply[0] = 0;
    rc = rb_radio_call(RB_OP_FM_OPEN, NULL, g_reply, (uint32_t)sizeof g_reply);
    if (rc != RB_RADIO_ANSWERED) {
        fm_show_host_error(rc);
        return RB_PLUGIN_OK;
    }
    if (rb_radio_error_detail(g_reply, g_detail, (uint32_t)sizeof g_detail)) {
        rb->splashf(FM_SPLASH_TICKS, "%s", g_detail);
        return RB_PLUGIN_OK;
    }
    /* The front end now shows its confirmation, stops the guest and runs the
     * Classic Radio screen. Returning lets it take the screen. */
    return RB_PLUGIN_OK;
}
