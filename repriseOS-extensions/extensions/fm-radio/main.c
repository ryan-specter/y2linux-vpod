/* SPDX-License-Identifier: GPL-3.0-only */

/* Radio: the Main Menu row and Now Playing indicator for the Y2's FM tuner in
 * Alt mode. They appear only when the host answers fm-state with available=1,
 * jack=1 and mode=alt. Choosing Radio asks the host to open Iridium's 1:1
 * iPod Classic Radio screen (op 48, fm-open); the front end asks once, stops
 * the guest, runs the player and restarts the guest when radio closes.
 *
 * Mode on (the emulated Apple Radio Remote) leaves the native Apple Radio row
 * to the firmware, and mode off hides radio completely. A real iPod Classic
 * (no .y2 marker) gets neither the row nor the indicator and makes no host
 * call. The host is polled on a timer, never while a row or indicator draws. */

#include "fm_state.h"
#include "host.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

#define T(key) rv_text(self, RV_TEXT(key))
#define POLL_MS 2000
enum { KEY_SHOW_RADIO = 1 };

static rv_extension_handle self;
static struct rv_timer *poll;
static int active;         /* jack=1, available=1, mode=alt */
static char error_message[48];
static char error_detail[96];

static void set_active(int now)
{
    if (now == active && rv_setting_get_int(self, KEY_SHOW_RADIO) == active)
        return;
    active = now;
    /* The row is a Main Menu entry with .shown_by = KEY_SHOW_RADIO. */
    if (rv_setting_get_int(self, KEY_SHOW_RADIO) != active)
        rv_setting_set_int(self, KEY_SHOW_RADIO, active);
    /* Now Playing asks the indicator's availability again on refresh. */
    rv_ui_refresh(self, NULL);
}

static void poll_tick(void *arg)
{
    char reply[384], detail[96];
    int now = 0;

    (void)arg;
    if (!self || !host_here())
        return;
    reply[0] = 0;
    if (radio_call(RADIO_OP_FM_STATE, NULL, reply, sizeof reply) == RADIO_ANSWERED &&
        !radio_error_detail(reply, detail, sizeof detail))
        now = fm_state_is_alt(reply);
    set_active(now);
}

static void start_poll(void)
{
    if (poll || !self || !host_here())
        return;
    poll = rv_timer_start(self, POLL_MS, 1, poll_tick, NULL);
    rv_timer_start(self, 1, 0, poll_tick, NULL);
}

/* The Now Playing indicator (icon only). Called on the UI task; it must not
 * refresh, so it only reads the cached state. */
static int indicator_available(const struct rv_context *ctx)
{
    (void)ctx;
    start_poll();
    return active;
}

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return T(pane_caption);
}

static void open_radio(const struct rv_context *ctx)
{
    char reply[512], detail[96];
    int result;

    (void)ctx;
    reply[0] = 0;
    result = radio_call(RADIO_OP_FM_OPEN, NULL, reply, sizeof reply);
    if (result == RADIO_ANSWERED && !radio_error_detail(reply, detail, sizeof detail))
        return; /* The front end has the request: ask, stop, play, restart. */
    radio_copy(error_message, sizeof error_message, T(fm_error));
    error_detail[0] = 0;
    if (result == RADIO_ANSWERED) {
        radio_copy(error_detail, sizeof error_detail, detail);
    } else {
        const char *why = radio_status_text(result);

        if (why)
            radio_copy(error_detail, sizeof error_detail, why);
    }
    rv_ui_push(self, "fm-error", NULL);
}

static const char *error_text(const struct rv_context *ctx)
{
    (void)ctx;
    return error_message;
}

static const char *error_more(const struct rv_context *ctx)
{
    (void)ctx;
    return error_detail;
}

static const rv_text_id ok_only[] = {RV_TEXT(ok)};

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("fm-error", RV_TEXT(radio), 0, 0, ok_only, NULL,
                     .dialog.message_text = error_text,
                     .dialog.detail_text = error_more),
};

static const struct rv_menu_entry entries[] = {
    /* In the position of Apple's own Radio row. It is shown only in Alt mode
     * with a plug in the jack; mode on lets the native Radio row own it. */
    RV_MENU_ENTRY(RV_MENU_MAIN, RV_MAIN_RADIO, RV_ROW_ACTION(RV_TEXT(radio), open_radio),
                  .shown_by = KEY_SHOW_RADIO,
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-radio"))),
};

static const struct rv_indicator indicators[] = {
    {.text = NULL, .icon = RV_BITMAP("indicator-radio"), .available = indicator_available},
};

static const struct rv_setting settings[] = {
    /* Internal visibility flag for .shown_by; the extension sets it. */
    RV_SETTING_BOOL(KEY_SHOW_RADIO, 0, 0),
};

/* Runs on the UI task once the main module has loaded (and after settings
 * reset): start the state poll from the event loop. */
static void changed(uint16_t key)
{
    if (key == RV_SETTING_KEY_ALL) {
        /* Never show a stale row from the last session before the first poll. */
        if (rv_setting_get_int(self, KEY_SHOW_RADIO))
            rv_setting_set_int(self, KEY_SHOW_RADIO, 0);
        start_poll();
    }
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SETTINGS(settings),
    .setting_changed = changed,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
    RV_INDICATORS(indicators),
};

/* A real iPod Classic gets no Radio row and no indicator from this extension:
 * the radio it has is not the Y2's. */
static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off,
    RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    active = 0;
    poll = NULL;
    return host_init(handle) ? &extension : &extension_off;
}
