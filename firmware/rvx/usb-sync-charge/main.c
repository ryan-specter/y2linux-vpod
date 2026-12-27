/* SPDX-License-Identifier: GPL-3.0-only */

/* USB Sync or Charge: the same Charge/Sync option-bar dialog Iridium shows
 * when a computer connects, inside the running RepriseOS guest, when
 * Alternative USB mode is preferred. A one-second timer asks Linux (bridge
 * operations 49 and 50) whether a prompt is waiting. The dialog uses the
 * stock OSOS dialog template and option bar, so its buttons, glyphs and
 * sliding highlight are the firmware's own.
 *
 * Charge (the first button, as on the host screen) tells the host to keep the
 * guest running on a charger. Sync tells it to stop the guest and present the
 * iPod disk. Closing the dialog with Menu answers Charge: a stray press never
 * exports the disk. */

#include "host.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_ui.h"
#include <stddef.h>

#define POLL_MS 1000

static rv_extension_handle self;
static struct rv_timer *poll;
static int dialog_open;     /* our dialog is up */
static int asked;           /* this ask was already shown (or answered) */
static int answered;        /* chosen() sent the answer; closed() must not */
static int answer_on_close; /* Menu without a choice answers Charge */

static const rv_text_id cable_buttons[] = {RV_TEXT(charge), RV_TEXT(sync)};

/* True when `a` and `b` are the same word. */
static int same(const char *a, const char *b)
{
    while (a && b && *a && *b) {
        if (*a++ != *b++)
            return 0;
    }
    return a && b && *a == *b;
}

/* True when reply has a line "name<TAB>value". */
static int state_is(const char *reply, const char *name, const char *value)
{
    char field[32];
    uint32_t n = radio_line_count(reply);

    for (uint32_t i = 0; i < n; i++) {
        const char *line = radio_line(reply, i);

        if (line && radio_field(line, 0, field, sizeof field) && same(field, name) &&
            radio_field(line, 1, field, sizeof field) && same(field, value))
            return 1;
    }
    return 0;
}

static void send_answer(const char *choice)
{
    char reply[32] = "";

    radio_call(RADIO_OP_USB_CABLE_ANSWER, choice, reply, sizeof reply);
}

static int cable_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    answered = 1;
    send_answer(button ? "sync" : "charge");
    return 1;
}

static void cable_closed(const struct rv_context *ctx)
{
    (void)ctx;
    dialog_open = 0;
    if (!answered && answer_on_close)
        send_answer("charge");
    answered = 0;
    answer_on_close = 1;
}

static void poll_ask(void *arg)
{
    char reply[160] = "";
    int ask, preferred, done;

    (void)arg;
    if (!host_here())
        return;
    if (radio_call(RADIO_OP_USB_CABLE_STATE, NULL, reply, sizeof reply) != RADIO_ANSWERED)
        return;
    ask = state_is(reply, "ask", "1");
    preferred = state_is(reply, "pref", "linux");
    done = state_is(reply, "answer", "sync") || state_is(reply, "answer", "charge");
    if (!ask || !preferred || done) {
        if (dialog_open) {
            answer_on_close = 0;
            rv_ui_pop(self);        /* the cable left, or the host moved on */
        }
        if (!ask)
            asked = 0;
        return;
    }
    if (dialog_open || asked)
        return;
    if (rv_ui_push(self, "usb-cable", NULL) == RV_OK) {
        asked = 1;
        dialog_open = 1;
        answered = 0;
        answer_on_close = 1;
        send_answer("shown");       /* hold the host's fallback timer */
    }
}

/* Once the main module has loaded, on the UI task, start looking for a cable
 * prompt. The core stops the timer when the extension unloads. */
static void setting_changed(uint16_t key)
{
    if (key != RV_SETTING_KEY_ALL || !host_here() || poll)
        return;
    dialog_open = asked = answered = 0;
    answer_on_close = 1;
    poll = rv_timer_start(self, POLL_MS, 1, poll_ask, NULL);
}

static void unload(void)
{
    poll = NULL;
}

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("usb-cable", RV_TEXT(usb), RV_TEXT(question), 0,
                     cable_buttons, cable_chosen, .dialog.initial = 0,
                     .closed = cable_closed),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens),
    .unload = unload, .setting_changed = setting_changed,
};

static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off, RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return host_init(handle) ? &extension : &extension_off;
}
