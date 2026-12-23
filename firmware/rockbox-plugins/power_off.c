/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Power Off: Plugins > Applications, the same folder as Wi-Fi and Bluetooth.
 * Rockbox Settings is a compiled list of setting screens and cannot list a
 * plugin. Asks with Rockbox's own yes/no, shows Powering Off, then asks the
 * host to stop this guest, unmount, and turn the Y2 off. */

#include "rb_api.h"
#include "rb_radio.h"

enum rb_plugin_status plugin_start(const void *parameter)
{
    const char *lines[2];
    struct rb_text_message msg;
    enum rb_yesno_res yn;
    char reply[32];
    int rc;

    (void)parameter;
    lines[0] = "Turn off your Y2?";
    lines[1] = "Music stops. Select turns it off.";
    msg.message_lines = lines;
    msg.nb_lines = 2;
    yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
    if (yn == RB_YESNO_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (yn != RB_YESNO_YES)
        return RB_PLUGIN_OK;

    rb->splash(0, "Powering Off");
    rc = rb_radio_call(RB_OP_SYSTEM_POWEROFF, NULL, reply, (uint32_t)sizeof reply);
    if (rc != RB_RADIO_ANSWERED || !rb_radio_is_ok(reply)) {
        rb->splash(3 * RB_HZ, "The Y2 did not turn off");
        return RB_PLUGIN_OK;
    }
    for (;;)
        rb->sleep(RB_HZ);
}
