/* SPDX-License-Identifier: GPL-3.0-only */

/* The radio data channel: what a guest menu asks the host for, and how the
 * tab-separated answer is read (docs/GUEST-MENUS.md holds the contract).
 *
 * A call goes out as one trap word the host's runner answers; the answer is
 * the control tool's own tab-separated lines, so the guest menus and the
 * host menu read one implementation. The call is synchronous: it returns when
 * the answer is complete, the tool failed, or the host's deadline passed, and
 * it can hold the UI for that long (a scan asks for its seconds and the host
 * allows four more). Menus therefore call it when a screen opens or a row is
 * chosen, never while a row is drawn.
 *
 * On an iPod that runs without the host, the trap word is an undefined
 * instruction. Nothing here can probe for that safely, so the channel is used
 * only where the caller knows it runs under the host. */

#ifndef RADIO_H
#define RADIO_H
#include <stdint.h>

/* The operations the host answers. The numbers are the wire values. */
enum radio_op {
    RADIO_OP_FEATURES = 1,
    RADIO_OP_BT_STATE = 2,
    RADIO_OP_BT_SCAN = 3,
    RADIO_OP_BT_PAIR = 4,
    RADIO_OP_BT_CONNECT = 5,
    RADIO_OP_BT_FORGET = 6,
    RADIO_OP_WIFI_STATE = 7,
    RADIO_OP_WIFI_SCAN = 8,
    RADIO_OP_WIFI_JOIN = 9,
    RADIO_OP_AUDIO_ROUTES = 10,
    RADIO_OP_AUDIO_ROUTE = 11,
    RADIO_OP_ASK_TEXT = 12,
    RADIO_OP_BT_LIST = 13,
    RADIO_OP_BT_DISCONNECT = 14,
    RADIO_OP_BT_POWER = 15,
    RADIO_OP_WIFI_POWER = 16,
    RADIO_OP_WIFI_SAVED = 17,
    RADIO_OP_WIFI_FORGET = 18,
    /* YouTube Music, answered by iridium-youtube-ctl. Download queues the
     * track on the host and returns; ingest shows it after the next start. */
    RADIO_OP_YTM_STATE = 19,
    RADIO_OP_YTM_AUTH_BEGIN = 20,
    RADIO_OP_YTM_AUTH_POLL = 21,
    RADIO_OP_YTM_LOGOUT = 22,
    RADIO_OP_YTM_LIKED = 23,
    RADIO_OP_YTM_PLAYLISTS = 24,
    RADIO_OP_YTM_PLAYLIST = 25,
    RADIO_OP_YTM_DOWNLOAD = 26,
    RADIO_OP_YTM_SEARCH = 27,
    /* Hands the wheel to Iridium's own Wi-Fi page (its password screen joins
     * the network); the host answers as soon as the menu has started. */
    RADIO_OP_WIFI_MENU = 28,
    /* Switches Wi-Fi on and waits for a network it knows; an error when none
     * is in reach. Only as a job (job.h). */
    RADIO_OP_WIFI_ONLINE = 38,
    /* Asks the host to stop the guest cleanly, unmount, and power the Y2 off. */
    RADIO_OP_SYSTEM_POWEROFF = 39,
    /* FM radio broker (podium-radio-ctl): state (available, jack, mode, ...),
     * mode (off|on|alt) and asking Iridium to open its Classic Radio screen
     * (fm-open writes /run/podium/fm-request; the front end asks, stops the
     * guest, runs the player, then restarts the guest). */
    RADIO_OP_FM_STATE = 46,
    RADIO_OP_FM_MODE = 47,
    RADIO_OP_FM_OPEN = 48,
    /* USB cable prompt (usb-sync-charge extension): whether a Charge/Sync ask
     * is waiting in Alternative mode (ask, pref, answer lines), and the
     * guest's answer: shown, charge or sync. */
    RADIO_OP_USB_CABLE_STATE = 49,
    RADIO_OP_USB_CABLE_ANSWER = 50,
};

/* What a call returned: RADIO_ANSWERED and `reply` holds the lines, or one of
 * the host's own failures, which a menu shows as its own state rather than as
 * an empty list. The values are the host's return values. */
enum radio_status {
    RADIO_ANSWERED = 0,
    RADIO_NO_CONTROL = -1, /* no control tool on the host: no radios here */
    RADIO_FAILED = -2,     /* the tool ran and failed with nothing to say */
    RADIO_TIMED_OUT = -3,  /* the tool outlasted its deadline and was killed */
};

/* Asks the host for `op`, with `request` as the request text (NULL for none),
 * and copies up to `capacity` bytes of the answer into `reply`, NUL-terminated.
 * Returns RADIO_ANSWERED or the failure. `reply` and its capacity are also
 * what tells the host how much room it has; a capacity under two bytes is
 * refused as RADIO_FAILED without a call. */
int radio_call(enum radio_op op, const char *request, char *reply, uint32_t capacity);

/* Asks the host to open its radio menu at `page` (0 top, 1 Bluetooth,
 * 2 Wi-Fi) and returns once the menu is started. The menu draws and reads the
 * wheel itself, so the guest keeps running underneath. */
int radio_menu(uint32_t page);

/* The words a menu shows for a failed call ("No radio control", "Radio
 * control failed", "Radio control timed out"), or NULL when it answered. */
const char *radio_status_text(int result);

/* The line at `index` in `reply` (0 the first), without its newline, or NULL
 * past the last line. The pointer stays valid while `reply` is unchanged. */
const char *radio_line(const char *reply, uint32_t index);

/* Field `index` of `line` (tab separated) copied into `out`, NUL-terminated
 * within `capacity`. 1 when the field exists, 0 when the line ends first. */
int radio_field(const char *line, uint32_t index, char *out, uint32_t capacity);

/* How many non-empty lines `reply` holds. */
uint32_t radio_line_count(const char *reply);

/* String/reply helpers a freestanding module needs; the SDK's libc does
 * not bring in <string.h>. `radio_add` appends at most what fits and always
 * leaves `dst` terminated. */
uint32_t radio_strlen(const char *text);
void radio_copy(char *dst, uint32_t capacity, const char *src);
void radio_add(char *dst, uint32_t capacity, const char *src);
int radio_is_ok(const char *reply);
int radio_error_detail(const char *reply, char *out, uint32_t capacity);
/* 1 when the program failed because there is no internet: it says so with
 * "offline" after the sentence of its error line. */
int radio_is_offline(const char *reply);

#endif
