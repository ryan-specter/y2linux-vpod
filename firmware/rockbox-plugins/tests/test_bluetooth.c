/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit tests for bt_model.c and bluetooth.c (Rockbox 4.0 Bluetooth plugin).
 * Mocks hypercall 0x101 (rb_radio_trap) and the Rockbox plugin API table (rb)
 * to exercise state parsing, device sorting/deduplication, audio route switching,
 * error handling, system events, and full plugin_start() UI flows. */

#include "bt_model.h"
#include "rb_api.h"
#include "rb_radio.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int fail_count;

static void check(int cond, const char *name)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fail_count++;
    }
}

/* --- Mock hypercall 0x101 transport --- */

#define MAX_RADIO_CALLS 64

struct radio_call_rec {
    uint32_t op;
    char req[128];
};

static struct {
    const char *state_reply;
    const char *list_reply;
    const char *scan_reply;
    const char *act_reply;
    const char *routes_reply;
    const char *route_set_reply;
    int state_ret;
    int list_ret;
    int scan_ret;
    int act_ret;
    int routes_ret;
    int route_set_ret;
    int force_all_ret;
    int clear_list_on_forget;
    int call_count;
    struct radio_call_rec calls[MAX_RADIO_CALLS];
} radio_mock;

static void radio_mock_reset(void)
{
    memset(&radio_mock, 0, sizeof radio_mock);
    radio_mock.state_reply = "power\ton\n";
    radio_mock.list_reply = "";
    radio_mock.scan_reply = "ok\n";
    radio_mock.act_reply = "ok\n";
    radio_mock.routes_reply = "";
    radio_mock.route_set_reply = "ok\n";
}

/* Mock hypercall trap matching rb_radio.h's host-test contract. */
int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char *dst = (char *)b->reply;
    const char *src = (const char *)b->request;
    const char *ans = "";
    int ret = 0;
    size_t n;

    if (radio_mock.call_count < MAX_RADIO_CALLS) {
        struct radio_call_rec *rec = &radio_mock.calls[radio_mock.call_count++];
        rec->op = b->op;
        rec->req[0] = 0;
        if (src && b->request_len) {
            n = b->request_len < sizeof rec->req - 1 ? b->request_len : sizeof rec->req - 1;
            memcpy(rec->req, src, n);
            rec->req[n] = 0;
        }
    }

    if (radio_mock.force_all_ret < 0)
        return radio_mock.force_all_ret;

    switch (b->op) {
    case RB_OP_BT_STATE:
        ans = radio_mock.state_reply;
        ret = radio_mock.state_ret;
        break;
    case RB_OP_BT_LIST:
        ans = radio_mock.list_reply;
        ret = radio_mock.list_ret;
        break;
    case RB_OP_BT_SCAN:
        ans = radio_mock.scan_reply;
        ret = radio_mock.scan_ret;
        break;
    case RB_OP_BT_POWER:
    case RB_OP_BT_PAIR:
    case RB_OP_BT_CONNECT:
    case RB_OP_BT_DISCONNECT:
    case RB_OP_BT_FORGET:
        if (radio_mock.clear_list_on_forget)
            radio_mock.list_reply = "";
        ans = radio_mock.act_reply;
        ret = radio_mock.act_ret;
        break;
    case RB_OP_AUDIO_ROUTES:
        ans = radio_mock.routes_reply;
        ret = radio_mock.routes_ret;
        break;
    case RB_OP_AUDIO_ROUTE:
        ans = radio_mock.route_set_reply;
        ret = radio_mock.route_set_ret;
        break;
    default:
        return RB_RADIO_NO_CONTROL;
    }

    if (dst && b->reply_size && ans) {
        n = strlen(ans);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, ans, n);
        dst[n] = 0;
    }
    return ret;
}

static int radio_called(enum rb_radio_op op, const char *req)
{
    int i;

    for (i = 0; i < radio_mock.call_count; i++) {
        if (radio_mock.calls[i].op == (uint32_t)op &&
            (!req || strcmp(radio_mock.calls[i].req, req) == 0)) {
            return 1;
        }
    }
    return 0;
}

/* --- Mock Rockbox plugin API --- */

#define MAX_ACTIONS  64
#define MAX_MENUS    16
#define MAX_YESNOS   16
#define MAX_SPLASHES 64
#define MAX_ROWS     32

struct splash_rec {
    int ticks;
    char text[128];
};

struct menu_rec {
    char title[64];
    unsigned int count;
    int start_sel;
    char items[16][80];
};

struct yesno_rec {
    int nb_lines;
    char lines[4][96];
};

static struct {
    /* synclist state */
    rb_list_get_name_fn get_name;
    rb_list_get_icon_fn get_icon;
    void *data;
    char title[64];
    enum rb_themable_icons title_icon;
    int nb_items;
    int sel;
    int draw_count;
    char rows[MAX_ROWS][128];
    enum rb_themable_icons icons[MAX_ROWS];

    /* scripted inputs */
    int actions[MAX_ACTIONS];
    int action_len;
    int action_pos;

    int menu_returns[MAX_MENUS];
    int menu_ret_len;
    int menu_ret_pos;

    enum rb_yesno_res yesno_returns[MAX_YESNOS];
    int yesno_ret_len;
    int yesno_ret_pos;

    /* captured outputs */
    struct menu_rec menus[MAX_MENUS];
    int menu_count;

    struct yesno_rec yesnos[MAX_YESNOS];
    int yesno_count;

    struct splash_rec splashes[MAX_SPLASHES];
    int splash_count;
} ui_mock;

static void ui_mock_reset(void)
{
    memset(&ui_mock, 0, sizeof ui_mock);
    ui_mock.title_icon = RB_ICON_NOICON;
}

static void ui_push_action(int act)
{
    if (ui_mock.action_len < MAX_ACTIONS)
        ui_mock.actions[ui_mock.action_len++] = act;
}

static void ui_push_menu_ret(int ret)
{
    if (ui_mock.menu_ret_len < MAX_MENUS)
        ui_mock.menu_returns[ui_mock.menu_ret_len++] = ret;
}

static void ui_push_yesno_ret(enum rb_yesno_res ret)
{
    if (ui_mock.yesno_ret_len < MAX_YESNOS)
        ui_mock.yesno_returns[ui_mock.yesno_ret_len++] = ret;
}

static int ui_has_splash(int ticks, const char *text)
{
    int i;

    for (i = 0; i < ui_mock.splash_count; i++) {
        if (ui_mock.splashes[i].ticks == ticks &&
            strcmp(ui_mock.splashes[i].text, text) == 0) {
            return 1;
        }
    }
    return 0;
}

static void mock_splash(int ticks, const char *str)
{
    if (ui_mock.splash_count < MAX_SPLASHES) {
        struct splash_rec *r = &ui_mock.splashes[ui_mock.splash_count++];
        r->ticks = ticks;
        snprintf(r->text, sizeof r->text, "%s", str ? str : "");
    }
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;

    if (ui_mock.splash_count < MAX_SPLASHES) {
        struct splash_rec *r = &ui_mock.splashes[ui_mock.splash_count++];
        r->ticks = ticks;
        va_start(ap, fmt);
        vsnprintf(r->text, sizeof r->text, fmt, ap);
        va_end(ap);
    }
}

static void mock_synclist_init(struct rb_gui_synclist *lists,
                               rb_list_get_name_fn cb, void *data,
                               bool scroll_all, int selected_size, void *parent)
{
    (void)lists;
    (void)scroll_all;
    (void)selected_size;
    (void)parent;
    ui_mock.get_name = cb;
    ui_mock.get_icon = NULL;
    ui_mock.data = data;
    ui_mock.nb_items = 0;
    ui_mock.sel = 0;
}

static void mock_synclist_set_nb_items(struct rb_gui_synclist *lists, int nb)
{
    (void)lists;
    ui_mock.nb_items = nb;
}

static void mock_synclist_set_icon_cb(struct rb_gui_synclist *lists,
                                      rb_list_get_icon_fn cb)
{
    (void)lists;
    ui_mock.get_icon = cb;
}

static int mock_synclist_get_nb_items(struct rb_gui_synclist *lists)
{
    (void)lists;
    return ui_mock.nb_items;
}

static int mock_synclist_get_sel_pos(struct rb_gui_synclist *lists)
{
    (void)lists;
    return ui_mock.sel;
}

static void mock_synclist_select_item(struct rb_gui_synclist *lists, int item)
{
    (void)lists;
    ui_mock.sel = item;
}

static void mock_synclist_draw(struct rb_gui_synclist *lists)
{
    int i;

    (void)lists;
    ui_mock.draw_count++;
    for (i = 0; i < ui_mock.nb_items && i < MAX_ROWS; i++) {
        char buf[128];
        const char *s;

        buf[0] = 0;
        s = ui_mock.get_name ? ui_mock.get_name(i, ui_mock.data, buf, sizeof buf) : "";
        snprintf(ui_mock.rows[i], sizeof ui_mock.rows[i], "%s", s ? s : "");
        ui_mock.icons[i] = ui_mock.get_icon ? ui_mock.get_icon(i, ui_mock.data)
                                            : RB_ICON_NOICON;
    }
}

static bool mock_synclist_do_button(struct rb_gui_synclist *lists, int *action)
{
    (void)lists;
    if (*action == RB_ACTION_STD_NEXT || *action == RB_ACTION_STD_NEXTREPEAT) {
        if (ui_mock.nb_items > 0)
            ui_mock.sel = (ui_mock.sel + 1) % ui_mock.nb_items;
        return true;
    }
    if (*action == RB_ACTION_STD_PREV || *action == RB_ACTION_STD_PREVREPEAT) {
        if (ui_mock.nb_items > 0)
            ui_mock.sel = (ui_mock.sel + ui_mock.nb_items - 1) % ui_mock.nb_items;
        return true;
    }
    return false;
}

static void mock_synclist_set_title(struct rb_gui_synclist *lists, const char *title,
                                    enum rb_themable_icons icon)
{
    (void)lists;
    snprintf(ui_mock.title, sizeof ui_mock.title, "%s", title ? title : "");
    ui_mock.title_icon = icon;
}

static enum rb_yesno_res mock_yesno_run(const struct rb_text_message *main_msg,
                                        const struct rb_text_message *yes_msg,
                                        const struct rb_text_message *no_msg)
{
    int i;

    (void)yes_msg;
    (void)no_msg;
    if (ui_mock.yesno_count < MAX_YESNOS && main_msg) {
        struct yesno_rec *r = &ui_mock.yesnos[ui_mock.yesno_count++];
        r->nb_lines = main_msg->nb_lines;
        for (i = 0; i < main_msg->nb_lines && i < 4; i++)
            snprintf(r->lines[i], sizeof r->lines[i], "%s", main_msg->message_lines[i]);
    }
    if (ui_mock.yesno_ret_pos < ui_mock.yesno_ret_len)
        return ui_mock.yesno_returns[ui_mock.yesno_ret_pos++];
    return RB_YESNO_NO;
}

static int mock_get_action(int context, int timeout)
{
    (void)context;
    (void)timeout;
    if (ui_mock.action_pos < ui_mock.action_len)
        return ui_mock.actions[ui_mock.action_pos++];
    return RB_ACTION_STD_CANCEL;
}

static long mock_default_event_handler(long event)
{
    uint32_t ev = (uint32_t)event;

    /* On 32-bit ARM, int action and long event are both 32-bit; on 64-bit
     * hosts, int sign-extends bit 31 when widened to long. Match the low
     * 32 bits and return the canonical RB_SYS_* constant. */
    if (ev == (uint32_t)RB_SYS_USB_CONNECTED)
        return RB_SYS_USB_CONNECTED;
    if (ev == (uint32_t)RB_SYS_POWEROFF)
        return RB_SYS_POWEROFF;
    if (ev == (uint32_t)RB_SYS_REBOOT)
        return RB_SYS_REBOOT;
    return 0;
}

static int mock_do_menu(const struct rb_menu_item_ex *menu, int *start_selected,
                        void *parent, bool hide_theme)
{
    unsigned int i, count;

    (void)parent;
    (void)hide_theme;
    count = (menu->flags >> RB_MENU_COUNT_SHIFT) & RB_MENU_COUNT_MASK;
    if (ui_mock.menu_count < MAX_MENUS) {
        struct menu_rec *r = &ui_mock.menus[ui_mock.menu_count++];
        r->count = count;
        r->start_sel = start_selected ? *start_selected : 0;
        snprintf(r->title, sizeof r->title, "%s",
                 menu->callback_and_desc && menu->callback_and_desc->desc
                     ? (const char *)menu->callback_and_desc->desc
                     : "");
        for (i = 0; i < count && i < 16u; i++)
            snprintf(r->items[i], sizeof r->items[i], "%s", menu->strings[i]);
    }
    if (ui_mock.menu_ret_pos < ui_mock.menu_ret_len)
        return ui_mock.menu_returns[ui_mock.menu_ret_pos++];
    return RB_GO_TO_PREVIOUS;
}

static size_t mock_strlcpy(char *dst, const char *src, size_t siz)
{
    size_t len = strlen(src);

    if (siz > 0) {
        size_t cp = len < siz - 1 ? len : siz - 1;
        memcpy(dst, src, cp);
        dst[cp] = 0;
    }
    return len;
}

static const struct rb_plugin_api mock_rb = {
    .splash                         = mock_splash,
    .splashf                        = mock_splashf,
    .gui_synclist_init              = mock_synclist_init,
    .gui_synclist_set_nb_items      = mock_synclist_set_nb_items,
    .gui_synclist_set_icon_callback = mock_synclist_set_icon_cb,
    .gui_synclist_get_nb_items      = mock_synclist_get_nb_items,
    .gui_synclist_get_sel_pos       = mock_synclist_get_sel_pos,
    .gui_synclist_draw              = mock_synclist_draw,
    .gui_synclist_select_item       = mock_synclist_select_item,
    .gui_synclist_do_button         = mock_synclist_do_button,
    .gui_synclist_set_title         = mock_synclist_set_title,
    .gui_syncyesno_run              = mock_yesno_run,
    .get_action                     = mock_get_action,
    .default_event_handler          = mock_default_event_handler,
    .snprintf                       = snprintf,
    .strcpy                         = strcpy,
    .strlcpy                        = mock_strlcpy,
    .strlen                         = strlen,
    .strcmp                         = strcmp,
    .memset                         = memset,
    .memcpy                         = memcpy,
    .strchr                         = strchr,
    .do_menu                        = mock_do_menu,
};

const struct rb_plugin_api *rb = &mock_rb;

/* --- Unit Tests --- */

static void test_state_parsing(void)
{
    struct bt_model m;

    bt_model_init(&m);
    check(m.loaded == 0 && m.powered == 0, "init zeroes state");
    check(strcmp(m.power_detail, "Off") == 0, "init power_detail is Off");

    /* power\ton */
    radio_mock_reset();
    radio_mock.state_reply = "power\ton\n";
    check(bt_model_refresh(&m) == 1, "refresh power on succeeds");
    check(m.loaded == 1 && m.powered == 1 && m.status_err == 0, "power on parsed");
    check(strcmp(m.power_detail, "On") == 0, "power_detail On");

    /* power\toff */
    radio_mock_reset();
    radio_mock.state_reply = "power\toff\n";
    check(bt_model_refresh(&m) == 1, "refresh power off succeeds");
    check(m.powered == 0 && m.status_err == 0, "power off parsed");
    check(strcmp(m.power_detail, "Off") == 0, "power_detail Off");

    /* connected <addr> <name> on first line followed by power\ton (no newline leak) */
    radio_mock_reset();
    radio_mock.state_reply = "connected AA:BB:CC:DD:EE:02 AirPods Pro\npower\ton\n";
    check(bt_model_refresh(&m) == 1, "refresh connected line succeeds");
    check(m.powered == 1, "power on after connected line");
    check(strcmp(m.connected_name, "AirPods Pro") == 0, "connected name stops at newline");
    check(strcmp(m.power_detail, "AirPods Pro") == 0, "power_detail shows connected name");

    /* RB_RADIO_NO_CONTROL */
    radio_mock_reset();
    radio_mock.force_all_ret = RB_RADIO_NO_CONTROL;
    check(bt_model_refresh(&m) == 0, "refresh fails on NO_CONTROL");
    check(m.status_err == 1 && m.powered == 0 && m.dev_count == 0, "NO_CONTROL clears state");
    check(strcmp(m.notice, "No radio control") == 0, "NO_CONTROL notice");
    check(strcmp(m.power_detail, "No radio control") == 0, "NO_CONTROL power_detail");
}

static void test_list_scan_dedup_sort(void)
{
    struct bt_model m;

    bt_model_init(&m);
    radio_mock_reset();
    radio_mock.state_reply = "power\ton\n";
    radio_mock.list_reply =
        "AA:BB:CC:DD:EE:04\t-\tother\tPhone\n"
        "AA:BB:CC:DD:EE:01\tP\tother\tKeyboard\n"
        "AA:BB:CC:DD:EE:03\t-\taudio\tJBL Flip\n"
        "AA:BB:CC:DD:EE:02\tPCT\taudio\tSony WH-1000XM5\n"
        "AA:BB:CC:DD:EE:05\tPT\taudio\tBose QC\n";

    check(bt_model_refresh(&m) == 1, "refresh with bt-list succeeds");
    check(m.dev_count == 5, "five bt-list devices parsed");
    /* Order: Connected (Sony) > Paired Audio (Bose) > Paired Other (Keyboard) >
     * Audio (JBL) > Other (Phone). */
    check(strcmp(m.devs[0].name, "Sony WH-1000XM5") == 0 && m.devs[0].connected, "idx 0 connected");
    check(strcmp(m.devs[1].name, "Bose QC") == 0 && m.devs[1].paired && m.devs[1].audio, "idx 1 paired audio");
    check(strcmp(m.devs[2].name, "Keyboard") == 0 && m.devs[2].paired && !m.devs[2].audio, "idx 2 paired other");
    check(strcmp(m.devs[3].name, "JBL Flip") == 0 && !m.devs[3].paired && m.devs[3].audio, "idx 3 audio");
    check(strcmp(m.devs[4].name, "Phone") == 0 && !m.devs[4].paired && !m.devs[4].audio, "idx 4 other");
    check(strcmp(m.power_detail, "Sony WH-1000XM5") == 0, "connected device updates power_detail");

    /* bt-scan returns a duplicate of Connected Sony plus two new rows (one paired,
     * one unnamed unpaired). Duplicate must NOT clear connected/audio flags! */
    radio_mock.scan_reply =
        "AA:BB:CC:DD:EE:02\tSony WH-1000XM5\t1\t-41\n"
        "AA:BB:CC:DD:EE:06\tAirPods Max\t1\t-48\n"
        "AA:BB:CC:DD:EE:07\t\t0\t-72\n";
    check(bt_model_scan(&m) == 1, "bt_model_scan succeeds");
    check(radio_called(RB_OP_BT_SCAN, "8"), "bt-scan sent 8s duration");
    check(m.dev_count == 7, "scan deduplicated Sony and added 2 new devices");
    check(strcmp(m.devs[0].addr, "AA:BB:CC:DD:EE:02") == 0 &&
          m.devs[0].connected && m.devs[0].paired && m.devs[0].audio,
          "duplicate scan row preserves bt-list connected/audio flags");
    check(strcmp(m.devs[3].name, "AirPods Max") == 0 && m.devs[3].paired,
          "paired scan row sorts in Paired tier");
    check(strcmp(m.devs[6].name, "AA:BB:CC:DD:EE:07") == 0 && !m.devs[6].paired,
          "unnamed scan row falls back to MAC");
}

static void test_actions_and_errors(void)
{
    struct bt_model m;

    bt_model_init(&m);
    radio_mock_reset();
    radio_mock.state_reply = "power\ton\n";
    radio_mock.list_reply =
        "AA:BB:CC:DD:EE:02\tPCT\taudio\tSony WH-1000XM5\n"
        "AA:BB:CC:DD:EE:03\t-\taudio\tJBL Flip\n";
    bt_model_refresh(&m);

    /* Disconnect */
    radio_mock.call_count = 0;
    check(bt_model_disconnect(&m, 0) == 1, "disconnect ok");
    check(radio_called(RB_OP_BT_DISCONNECT, "AA:BB:CC:DD:EE:02"), "disconnect op+addr");

    /* Connect */
    radio_mock.call_count = 0;
    check(bt_model_connect(&m, 1) == 1, "connect ok");
    check(radio_called(RB_OP_BT_CONNECT, "AA:BB:CC:DD:EE:03"), "connect op+addr");

    /* Forget */
    radio_mock.call_count = 0;
    check(bt_model_forget(&m, 0) == 1, "forget ok");
    check(radio_called(RB_OP_BT_FORGET, "AA:BB:CC:DD:EE:02"), "forget op+addr");

    /* Toggle power off then on */
    radio_mock.call_count = 0;
    radio_mock.state_reply = "power\toff\n";
    check(bt_model_toggle_power(&m) == 1, "toggle power off ok");
    check(radio_called(RB_OP_BT_POWER, "off"), "power off request");
    check(m.powered == 0, "powered now 0");

    radio_mock.call_count = 0;
    radio_mock.state_reply = "power\ton\n";
    check(bt_model_toggle_power(&m) == 1, "toggle power on ok");
    check(radio_called(RB_OP_BT_POWER, "on"), "power on request");
    check(m.powered == 1, "powered now 1");

    /* Host error propagation preserves detail across refresh */
    radio_mock.act_reply = "error\tpairing failed\n";
    radio_mock.act_ret = RB_RADIO_FAILED;
    check(bt_model_connect(&m, 1) == 0, "connect returns 0 on host error");
    check(strcmp(m.notice, "pairing failed") == 0, "host error detail propagated");
    check(m.status_err == 0, "healthy refresh clears status_err while keeping notice");

    /* Timeout error propagation */
    radio_mock.act_reply = "";
    radio_mock.act_ret = RB_RADIO_TIMED_OUT;
    check(bt_model_connect(&m, 1) == 0, "connect returns 0 on timeout");
    check(strcmp(m.notice, "Radio control timed out") == 0, "timeout text propagated");

    /* Out of range index is a safe no-op */
    radio_mock.call_count = 0;
    check(bt_model_connect(&m, 99) == 0 && radio_mock.call_count == 0, "oob connect no-op");
    check(bt_model_disconnect(&m, 99) == 0 && radio_mock.call_count == 0, "oob disconnect no-op");
    check(bt_model_forget(&m, 99) == 0 && radio_mock.call_count == 0, "oob forget no-op");
}

static void test_audio_routes(void)
{
    struct bt_model m;

    bt_model_init(&m);
    radio_mock_reset();
    radio_mock.routes_reply =
        "speaker\tSpeaker\t0\n"
        "headphones\tHeadphones\t1\n"
        "bluealsa:DEV=AA:BB:CC:DD:EE:02,PROFILE=a2dp\tSony WH-1000XM5\t0\n";

    check(bt_model_load_routes(&m) == 1, "load_routes parses 3 routes");
    check(m.route_count == 3, "route_count == 3");
    check(strcmp(m.routes[0].id, "speaker") == 0 && m.routes[0].active == 0, "route 0 speaker");
    check(strcmp(m.routes[1].label, "Headphones") == 0 && m.routes[1].active == 1, "route 1 active");
    check(strcmp(m.routes[2].label, "Sony WH-1000XM5") == 0 && m.routes[2].active == 0, "route 2 bt");

    /* Switch active route */
    radio_mock.call_count = 0;
    check(bt_model_set_route(&m, 2) == 1, "set_route succeeds");
    check(radio_called(RB_OP_AUDIO_ROUTE, "bluealsa:DEV=AA:BB:CC:DD:EE:02,PROFILE=a2dp"),
          "set_route sent route id");
    check(m.routes[1].active == 0 && m.routes[2].active == 1, "active flag moved to route 2");

    /* Route switch failure preserves old active route and sets notice */
    radio_mock.route_set_reply = "error\tsink busy\n";
    radio_mock.route_set_ret = RB_RADIO_FAILED;
    check(bt_model_set_route(&m, 0) == 0, "set_route error returns 0");
    check(strcmp(m.notice, "sink busy") == 0, "route error detail set");
    check(m.routes[2].active == 1 && m.routes[0].active == 0, "active unchanged on error");

    /* Unsupported / malformed reply returns 0 cleanly */
    radio_mock.routes_reply = "Usage: podium-radio-ctl <verb>\n";
    radio_mock.routes_ret = RB_RADIO_FAILED;
    check(bt_model_load_routes(&m) == 0 && m.route_count == 0, "unsupported routes returns 0");
    check(m.status_err == 0, "unsupported routes does not break bt status_err");
}

static void test_plugin_ui_flows(void)
{
    enum rb_plugin_status st;

    /* Flow A: initial list rendering, toggle power, scan, audio route switch,
     * device menus (connected disconnect, paired forget cancel+confirm, unpaired
     * pair & connect), context menu refresh, and clean cancel exit. */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.state_reply = "power\ton\n";
    radio_mock.list_reply =
        "AA:BB:CC:DD:EE:02\tPCT\taudio\tSony WH-1000XM5\n"
        "AA:BB:CC:DD:EE:01\tP\tother\tKeyboard\n"
        "AA:BB:CC:DD:EE:03\t-\taudio\tJBL Flip\n"
        "AA:BB:CC:DD:EE:04\t-\tother\tPhone\n";
    radio_mock.scan_reply = "AA:BB:CC:DD:EE:05\tAirPods Max\t0\t-50\n";
    radio_mock.routes_reply =
        "speaker\tSpeaker\t0\n"
        "headphones\tHeadphones\t1\n"
        "bt:02\tSony WH-1000XM5\t0\n";

    /* Scripted sequence:
     * 1. Row 0 (Power): OK -> toggles power (still reports power on in mock -> "Bluetooth on")
     * 2. NEXT -> Row 1 (Scan): OK -> scans and merges AirPods Max (total 8 rows: 3 + 5)
     * 3. NEXT -> Row 2 (Audio Output): OK -> menu picks route 2 ("bt:02")
     * 4. NEXT -> Row 3 (Sony [Connected]): OK -> menu picks 0 ("Disconnect")
     * 5. NEXT -> Row 4 (Keyboard [Paired]): OK -> menu picks 1 ("Forget") -> YESNO_NO (aborted)
     * 6. Row 4 (Keyboard [Paired]): OK -> menu picks 1 ("Forget") -> YESNO_YES (confirmed)
     * 7. NEXT -> Row 5 (JBL Flip [Audio], unpaired): OK -> menu picks 0 ("Pair & Connect")
     * 8. CONTEXT -> context menu picks 3 ("Refresh")
     * 9. CANCEL -> exits with RB_PLUGIN_OK */
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_action(RB_ACTION_STD_CONTEXT);
    ui_push_action(RB_ACTION_STD_CANCEL);

    ui_push_menu_ret(2); /* Audio Output -> Sony */
    ui_push_menu_ret(0); /* Sony (Connected) -> Disconnect */
    ui_push_menu_ret(1); /* Keyboard (Paired) -> Forget (will answer NO) */
    ui_push_menu_ret(1); /* Keyboard (Paired) -> Forget (will answer YES) */
    ui_push_menu_ret(0); /* JBL Flip (Unpaired) -> Pair & Connect */
    ui_push_menu_ret(3); /* Context menu -> Refresh */

    ui_push_yesno_ret(RB_YESNO_NO);
    ui_push_yesno_ret(RB_YESNO_YES);

    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "UI flow A exits RB_PLUGIN_OK");
    check(strcmp(ui_mock.title, "Bluetooth") == 0, "list title is Bluetooth");
    check(ui_mock.title_icon == RB_ICON_CONFIG, "list title icon is RB_ICON_CONFIG");

    /* Verify rendered rows on final draw (after Refresh with 4 bt-list devices). */
    check(ui_mock.nb_items == 7, "final list has 3 header + 4 device rows");
    check(strcmp(ui_mock.rows[0], "Bluetooth: Sony WH-1000XM5") == 0, "row 0 connected label");
    check(strcmp(ui_mock.rows[1], "Scan for Devices") == 0, "row 1 scan");
    check(strcmp(ui_mock.rows[2], "Audio Output") == 0, "row 2 audio output");
    check(strcmp(ui_mock.rows[3], "Sony WH-1000XM5  [Connected]") == 0, "row 3 connected suffix");
    check(strcmp(ui_mock.rows[4], "Keyboard  [Paired]") == 0, "row 4 paired suffix");
    check(strcmp(ui_mock.rows[5], "JBL Flip  [Audio]") == 0, "row 5 audio suffix");
    check(strcmp(ui_mock.rows[6], "Phone") == 0, "row 6 other plain name");

    /* Verify all 6 menus opened with exact options and titles. */
    check(ui_mock.menu_count == 6, "6 menus shown in flow A");
    check(strcmp(ui_mock.menus[0].title, "Audio Output") == 0 &&
          ui_mock.menus[0].count == 3 && ui_mock.menus[0].start_sel == 1 &&
          strcmp(ui_mock.menus[0].items[1], "* Headphones") == 0 &&
          strcmp(ui_mock.menus[0].items[2], "  Sony WH-1000XM5") == 0,
          "Audio Output menu shows active marker and selects active route");
    check(ui_mock.menus[1].count == 3 &&
          strcmp(ui_mock.menus[1].items[0], "Disconnect") == 0 &&
          strcmp(ui_mock.menus[1].items[1], "Forget") == 0 &&
          strcmp(ui_mock.menus[1].items[2], "Cancel") == 0,
          "Connected device menu items");
    check(ui_mock.menus[2].count == 3 &&
          strcmp(ui_mock.menus[2].items[0], "Connect") == 0 &&
          strcmp(ui_mock.menus[2].items[1], "Forget") == 0 &&
          strcmp(ui_mock.menus[2].items[2], "Cancel") == 0,
          "Paired device menu items");
    check(ui_mock.menus[4].count == 2 &&
          strcmp(ui_mock.menus[4].items[0], "Pair & Connect") == 0 &&
          strcmp(ui_mock.menus[4].items[1], "Cancel") == 0,
          "Unpaired device menu items");
    check(ui_mock.menus[5].count == 4 &&
          strcmp(ui_mock.menus[5].items[0], "Scan for Devices") == 0 &&
          strcmp(ui_mock.menus[5].items[1], "Toggle Bluetooth") == 0 &&
          strcmp(ui_mock.menus[5].items[2], "Audio Output") == 0 &&
          strcmp(ui_mock.menus[5].items[3], "Refresh") == 0,
          "Context menu items");

    /* Verify forget confirmation dialog copy and behavior. */
    check(ui_mock.yesno_count == 2, "two forget confirmation prompts shown");
    check(ui_mock.yesnos[0].nb_lines == 2 &&
          strcmp(ui_mock.yesnos[0].lines[0], "Forget Keyboard?") == 0 &&
          strcmp(ui_mock.yesnos[0].lines[1], "You will need to pair it again.") == 0,
          "forget confirmation lines match");

    /* Verify progress & result splashes. */
    check(ui_has_splash(0, "Y2 is scanning for Bluetooth devices..."),
          "scan progress splash");
    check(ui_has_splash(RB_HZ * 2, "Found 5 devices"), "scan result splash");
    check(ui_has_splash(RB_HZ * 2, "Audio: Sony WH-1000XM5"), "audio route result splash");
    check(ui_has_splash(RB_HZ * 2, "Disconnected"), "disconnect result splash");
    check(ui_has_splash(RB_HZ * 2, "Forgot Keyboard"), "forget result splash");
    check(ui_has_splash(0, "Y2 is connecting..."), "connect progress splash");
    check(ui_has_splash(RB_HZ * 2, "Connected to JBL Flip"), "connect result splash");

    /* Verify exact hypercalls dispatched. */
    check(radio_called(RB_OP_BT_SCAN, "8"), "UI triggered bt-scan 8");
    check(radio_called(RB_OP_AUDIO_ROUTE, "bt:02"), "UI triggered audio-route");
    check(radio_called(RB_OP_BT_DISCONNECT, "AA:BB:CC:DD:EE:02"), "UI triggered bt-disconnect");
    check(radio_called(RB_OP_BT_FORGET, "AA:BB:CC:DD:EE:01"), "UI triggered bt-forget");
    check(radio_called(RB_OP_BT_CONNECT, "AA:BB:CC:DD:EE:03"), "UI triggered bt-connect");
}

static void test_plugin_no_control_and_sys_events(void)
{
    enum rb_plugin_status st;

    /* RB_RADIO_NO_CONTROL: plugin stays alive, displays status, handles audio fallback. */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.force_all_ret = RB_RADIO_NO_CONTROL;
    ui_push_action(RB_ACTION_STD_OK);    /* Row 0: toggle power -> splash "No radio control" */
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);    /* Row 2: Audio Output -> splash "No audio routes" */
    ui_push_action(RB_ACTION_STD_CANCEL);

    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "NO_CONTROL exits cleanly on Cancel");
    check(strcmp(ui_mock.rows[0], "Bluetooth: No radio control") == 0, "NO_CONTROL row 0 text");
    check(ui_has_splash(RB_HZ * 2, "No radio control"), "NO_CONTROL action splash");
    check(ui_has_splash(RB_HZ * 2, "No audio routes"), "no audio routes splash");

    /* System USB event in main loop */
    radio_mock_reset();
    ui_mock_reset();
    ui_push_action((int)RB_SYS_USB_CONNECTED);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_USB_CONNECTED, "main loop handles SYS_USB_CONNECTED");

    /* System Poweroff event in main loop */
    radio_mock_reset();
    ui_mock_reset();
    ui_push_action((int)RB_SYS_POWEROFF);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_POWEROFF, "main loop handles SYS_POWEROFF");

    /* USB attach inside do_menu (context menu via RB_ACTION_STD_MENU) */
    radio_mock_reset();
    ui_mock_reset();
    ui_push_action(RB_ACTION_STD_MENU);
    ui_push_menu_ret(RB_MENU_ATTACHED_USB);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_USB_CONNECTED, "do_menu RB_MENU_ATTACHED_USB returns USB_CONNECTED");

    /* USB attach inside gui_syncyesno_run (Forget confirmation) */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.list_reply = "AA:BB:CC:DD:EE:01\tP\taudio\tHeadset\n";
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK);
    ui_push_menu_ret(1); /* Forget */
    ui_push_yesno_ret(RB_YESNO_USB);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_USB_CONNECTED, "yesno RB_YESNO_USB returns USB_CONNECTED");
}

static void test_plugin_edge_cases(void)
{
    enum rb_plugin_status st;

    /* Format-string safety ("%s" inside device name and error detail),
     * Paired Connect error splash, RB_ACTION_REDRAW, and selection clamping
     * when forgetting the sole device. */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.state_reply = "power\ton\n";
    radio_mock.list_reply = "AA:BB:CC:DD:EE:99\tP\taudio\t100% Beats %n\n";
    radio_mock.act_reply = "error\t100% busy %s\n";
    radio_mock.act_ret = RB_RADIO_FAILED;

    ui_push_action(RB_ACTION_REDRAW);
    ui_push_action(RB_ACTION_STD_NEXT); /* Row 1 */
    ui_push_action(RB_ACTION_STD_NEXT); /* Row 2 */
    ui_push_action(RB_ACTION_STD_NEXT); /* Row 3: 100% Beats %n */
    ui_push_action(RB_ACTION_STD_OK);   /* Paired menu -> Connect (fails with error) */
    ui_push_action(RB_ACTION_STD_CANCEL);
    ui_push_menu_ret(0); /* Connect */

    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "format-char error flow exits cleanly");
    check(strcmp(ui_mock.rows[3], "100% Beats %n  [Paired]") == 0,
          "percent signs in device name preserved safely");
    check(ui_has_splash(RB_HZ * 2, "100% busy %s"),
          "percent signs in host error splashed safely");

    /* USB attach inside Audio Output menu */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.routes_reply = "speaker\tSpeaker\t1\n";
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK); /* Row 2: Audio Output */
    ui_push_menu_ret(RB_MENU_ATTACHED_USB);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_USB_CONNECTED, "audio menu USB attach exits USB_CONNECTED");

    /* USB attach inside Device menu */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.list_reply = "AA:BB:CC:DD:EE:01\tC\taudio\tBuds\n";
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_OK); /* Row 3: Buds */
    ui_push_menu_ret(RB_MENU_ATTACHED_USB);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_USB_CONNECTED, "device menu USB attach exits USB_CONNECTED");

    /* System reboot maps to RB_PLUGIN_POWEROFF */
    radio_mock_reset();
    ui_mock_reset();
    ui_push_action((int)RB_SYS_REBOOT);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_POWEROFF, "SYS_REBOOT returns RB_PLUGIN_POWEROFF");

    /* Selection clamping when last device disappears after forget */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.list_reply = "AA:BB:CC:DD:EE:01\tPCT\taudio\tBuds\n";
    radio_mock.clear_list_on_forget = 1;
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT);
    ui_push_action(RB_ACTION_STD_NEXT); /* sel == 3 (Buds) */
    ui_push_action(RB_ACTION_STD_OK);   /* Connected menu -> Forget -> YES */
    ui_push_action(RB_ACTION_STD_CANCEL);
    ui_push_menu_ret(1); /* Forget */
    ui_push_yesno_ret(RB_YESNO_YES);
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "connected forget flow ok");
    check(ui_has_splash(RB_HZ * 2, "Forgot Buds"), "connected forget splash");
    check(ui_mock.nb_items == 3 && ui_mock.sel == 2,
          "selection clamped to last valid row after device removed");

    /* Context menu -> Toggle Bluetooth, Audio Output (empty), Scan */
    radio_mock_reset();
    ui_mock_reset();
    radio_mock.state_reply = "power\toff\n";
    radio_mock.routes_reply = "ok\n";
    ui_push_action(RB_ACTION_STD_MENU); /* Toggle Bluetooth */
    ui_push_action(RB_ACTION_STD_MENU); /* Audio Output -> No audio routes */
    ui_push_action(RB_ACTION_STD_MENU); /* Scan for Devices -> No devices found */
    ui_push_action(RB_ACTION_STD_CANCEL);
    ui_push_menu_ret(1); /* Toggle Bluetooth */
    ui_push_menu_ret(2); /* Audio Output */
    ui_push_menu_ret(0); /* Scan for Devices */
    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "context menu actions exit ok");
    check(ui_has_splash(RB_HZ * 2, "Bluetooth off"), "context toggle power splash");
    check(ui_has_splash(RB_HZ * 2, "No audio routes"), "empty ok-only routes splash");
    check(ui_has_splash(RB_HZ * 2, "No devices found"), "empty scan splash");
}

int main(void)
{
    test_state_parsing();
    test_list_scan_dedup_sort();
    test_actions_and_errors();
    test_audio_routes();
    test_plugin_ui_flows();
    test_plugin_no_control_and_sys_events();
    test_plugin_edge_cases();

    if (fail_count) {
        fprintf(stderr, "test_bluetooth: %d failure(s)\n", fail_count);
        return 1;
    }
    printf("test_bluetooth: PASS\n");
    return 0;
}
