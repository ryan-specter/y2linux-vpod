/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit and end-to-end UI tests for wifi_model.c and wifi.c.
 *
 * Mocks rb_radio_trap() and the full Rockbox struct rb_plugin_api surface so
 * state parsing, scan/saved merging and sorting, WPA passphrase validation,
 * host error propagation, and complete plugin_start() user flows run natively
 * on the build host. */

#include "rb_api.h"
#include "rb_radio.h"
#include "wifi_model.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int fail_count;

/* Record a single assertion result; failures increment fail_count with diagnostics. */
static void check(int cond, const char *name)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fail_count++;
    }
}

/* ---------- Mock hypercall 0x101 radio bridge ---------- */

struct radio_call_rec {
    uint32_t op;
    char req[256];
};

static struct radio_call_rec radio_log[64];
static int radio_log_len;

/* Default per-op replies and return codes used by mock rb_radio_trap(). */
static const char *op_reply[32];
static int op_ret[32];

/* Optional callback invoked on every trap to simulate stateful host changes. */
typedef void (*radio_hook_fn)(uint32_t op, const char *req);
static radio_hook_fn radio_hook;

static void radio_mock_reset(void)
{
    int i;

    radio_log_len = 0;
    radio_hook = NULL;
    for (i = 0; i < 32; i++) {
        op_reply[i] = "";
        op_ret[i] = RB_RADIO_ANSWERED;
    }
}

/* Host mock for rb_radio_trap(): logs the op/request, writes the scripted
 * reply into the caller's buffer, and invokes any active stateful hook. */
int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char *dst = (char *)b->reply;
    const char *src = (const char *)b->request;
    char req_copy[256];
    size_t n;
    const char *rep = "";
    int rc = RB_RADIO_FAILED;

    req_copy[0] = 0;
    if (src && b->request_len) {
        n = b->request_len < sizeof req_copy - 1 ? b->request_len : sizeof req_copy - 1;
        memcpy(req_copy, src, n);
        req_copy[n] = 0;
    }
    if (radio_log_len < (int)(sizeof radio_log / sizeof radio_log[0])) {
        radio_log[radio_log_len].op = b->op;
        strcpy(radio_log[radio_log_len].req, req_copy);
        radio_log_len++;
    }
    if (b->op < 32u) {
        rep = op_reply[b->op] ? op_reply[b->op] : "";
        rc = op_ret[b->op];
    }
    if (dst && b->reply_size) {
        n = strlen(rep);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, rep, n);
        dst[n] = 0;
    }
    if (radio_hook)
        radio_hook(b->op, req_copy);
    return rc;
}

/* ---------- Mock Rockbox plugin API ---------- */

#define MOCK_MAX_ROWS    32
#define MOCK_MAX_SPLASH  32
#define MOCK_MAX_QUEUE   64

struct splash_rec {
    int ticks;
    char text[128];
};

static rb_list_get_name_fn list_cb;
static void *list_data;
static int list_nb_items;
static int list_sel;
static char list_title[64];
static enum rb_themable_icons list_icon;
static char drawn_rows[MOCK_MAX_ROWS][128];
static int drawn_count;

static int action_queue[MOCK_MAX_QUEUE];
static int action_head;
static int action_tail;

static int menu_queue[MOCK_MAX_QUEUE];
static int menu_head;
static int menu_tail;
static char last_menu_title[64];
static char last_menu_items[8][64];
static int last_menu_count;

struct kbd_script {
    int rc;
    const char *text;
};
static struct kbd_script kbd_queue[16];
static int kbd_head;
static int kbd_tail;
static int kbd_was_zeroed;
static char kbd_initials[16][80];
static int kbd_open_count;

static enum rb_yesno_res yesno_queue[16];
static int yesno_head;
static int yesno_tail;
static char last_yesno_lines[4][128];
static int last_yesno_nb;

static struct splash_rec splash_log[MOCK_MAX_SPLASH];
static int splash_len;

/* Synthetic action codes mapped to system events by mock_default_event_handler. */
#define MOCK_ACT_USB      9001
#define MOCK_ACT_POWEROFF 9002

static void ui_mock_reset(void)
{
    list_cb = NULL;
    list_data = NULL;
    list_nb_items = 0;
    list_sel = 0;
    list_title[0] = 0;
    list_icon = RB_ICON_NOICON;
    drawn_count = 0;
    action_head = action_tail = 0;
    menu_head = menu_tail = 0;
    last_menu_title[0] = 0;
    last_menu_count = 0;
    kbd_head = kbd_tail = 0;
    kbd_was_zeroed = 1;
    kbd_open_count = 0;
    yesno_head = yesno_tail = 0;
    last_yesno_nb = 0;
    splash_len = 0;
}

static void push_action(int act)
{
    if (action_tail < MOCK_MAX_QUEUE)
        action_queue[action_tail++] = act;
}

static void push_menu(int choice)
{
    if (menu_tail < MOCK_MAX_QUEUE)
        menu_queue[menu_tail++] = choice;
}

static void push_kbd(int rc, const char *text)
{
    if (kbd_tail < 16) {
        kbd_queue[kbd_tail].rc = rc;
        kbd_queue[kbd_tail].text = text;
        kbd_tail++;
    }
}

static void push_yesno(enum rb_yesno_res res)
{
    if (yesno_tail < 16)
        yesno_queue[yesno_tail++] = res;
}

static int splash_seen(int ticks, const char *needle)
{
    int i;

    for (i = 0; i < splash_len; i++) {
        if ((ticks < 0 || splash_log[i].ticks == ticks) &&
            strstr(splash_log[i].text, needle) != NULL)
            return 1;
    }
    return 0;
}

static void mock_splash(int ticks, const char *str)
{
    if (splash_len < MOCK_MAX_SPLASH) {
        splash_log[splash_len].ticks = ticks;
        snprintf(splash_log[splash_len].text, sizeof splash_log[splash_len].text,
                 "%s", str ? str : "");
        splash_len++;
    }
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;

    if (splash_len < MOCK_MAX_SPLASH) {
        splash_log[splash_len].ticks = ticks;
        va_start(ap, fmt);
        vsnprintf(splash_log[splash_len].text, sizeof splash_log[splash_len].text,
                  fmt, ap);
        va_end(ap);
        splash_len++;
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
    list_cb = cb;
    list_data = data;
    list_nb_items = 0;
    list_sel = 0;
}

static void mock_synclist_set_nb_items(struct rb_gui_synclist *lists, int nb)
{
    (void)lists;
    list_nb_items = nb;
}

static int mock_synclist_get_nb_items(struct rb_gui_synclist *lists)
{
    (void)lists;
    return list_nb_items;
}

static int mock_synclist_get_sel_pos(struct rb_gui_synclist *lists)
{
    (void)lists;
    return list_sel;
}

static void mock_synclist_select_item(struct rb_gui_synclist *lists, int item)
{
    (void)lists;
    list_sel = item;
}

static void mock_synclist_set_title(struct rb_gui_synclist *lists,
                                    const char *title,
                                    enum rb_themable_icons icon)
{
    (void)lists;
    snprintf(list_title, sizeof list_title, "%s", title ? title : "");
    list_icon = icon;
}

static void mock_synclist_draw(struct rb_gui_synclist *lists)
{
    int i;

    (void)lists;
    drawn_count = list_nb_items < MOCK_MAX_ROWS ? list_nb_items : MOCK_MAX_ROWS;
    for (i = 0; i < drawn_count; i++) {
        char tmp[128];
        const char *label;

        tmp[0] = 0;
        label = list_cb ? list_cb(i, list_data, tmp, sizeof tmp) : "";
        snprintf(drawn_rows[i], sizeof drawn_rows[i], "%s", label ? label : "");
    }
}

static bool mock_synclist_do_button(struct rb_gui_synclist *lists, int *action)
{
    (void)lists;
    if (*action == RB_ACTION_STD_NEXT) {
        if (list_nb_items > 0)
            list_sel = (list_sel + 1) % list_nb_items;
        return true;
    }
    if (*action == RB_ACTION_STD_PREV) {
        if (list_nb_items > 0)
            list_sel = (list_sel + list_nb_items - 1) % list_nb_items;
        return true;
    }
    return false;
}

static int mock_get_action(int context, int timeout)
{
    (void)context;
    (void)timeout;
    if (action_head < action_tail)
        return action_queue[action_head++];
    return RB_ACTION_STD_CANCEL;
}

static long mock_default_event_handler(long event)
{
    if (event == MOCK_ACT_USB)
        return RB_SYS_USB_CONNECTED;
    if (event == MOCK_ACT_POWEROFF)
        return RB_SYS_POWEROFF;
    return 0;
}

static int mock_do_menu(const struct rb_menu_item_ex *menu, int *start_selected,
                        void *parent, bool hide_theme)
{
    unsigned int count;
    unsigned int i;

    (void)start_selected;
    (void)parent;
    (void)hide_theme;
    count = (menu->flags >> RB_MENU_COUNT_SHIFT) & RB_MENU_COUNT_MASK;
    last_menu_count = (int)count;
    snprintf(last_menu_title, sizeof last_menu_title, "%s",
             (menu->callback_and_desc && menu->callback_and_desc->desc)
                 ? (const char *)menu->callback_and_desc->desc
                 : "");
    for (i = 0u; i < count && i < 8u; i++) {
        snprintf(last_menu_items[i], sizeof last_menu_items[i], "%s",
                 menu->strings[i] ? menu->strings[i] : "");
    }
    if (menu_head < menu_tail)
        return menu_queue[menu_head++];
    return RB_GO_TO_PREVIOUS;
}

/* wifi.c links Better Keyboard in the real plugin; the host test routes the
 * tray back to this scripted keyboard so the Wi-Fi flow stays isolated. */
static int mock_kbd_input(char *buffer, int buflen, unsigned short *kbd);

int bk_input(char *text, int size, const char *title)
{
    (void)title;
    return mock_kbd_input(text, size, NULL);
}

static int mock_kbd_input(char *buffer, int buflen, unsigned short *kbd)
{
    int i;

    (void)kbd;
    /* Confirm caller zeroed the passphrase buffer before opening the keyboard. */
    for (i = 0; i < buflen; i++) {
        if (buffer[i] != 0)
            kbd_was_zeroed = 0;
    }
    if (kbd_open_count < 16) {
        snprintf(kbd_initials[kbd_open_count], sizeof kbd_initials[kbd_open_count],
                 "%.79s", buffer);
        kbd_open_count++;
    }
    if (kbd_head < kbd_tail) {
        struct kbd_script s = kbd_queue[kbd_head++];
        if (s.text && buflen > 0) {
            snprintf(buffer, (size_t)buflen, "%s", s.text);
        }
        return s.rc;
    }
    return -1;
}

static enum rb_yesno_res mock_yesno_run(const struct rb_text_message *main_msg,
                                        const struct rb_text_message *yes_msg,
                                        const struct rb_text_message *no_msg)
{
    int i;

    (void)yes_msg;
    (void)no_msg;
    last_yesno_nb = main_msg ? main_msg->nb_lines : 0;
    for (i = 0; i < last_yesno_nb && i < 4; i++) {
        snprintf(last_yesno_lines[i], sizeof last_yesno_lines[i], "%s",
                 main_msg->message_lines[i] ? main_msg->message_lines[i] : "");
    }
    if (yesno_head < yesno_tail)
        return yesno_queue[yesno_head++];
    return RB_YESNO_NO;
}

static int mock_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}

static const struct rb_plugin_api mock_rb = {
    .splash                  = mock_splash,
    .splashf                 = mock_splashf,
    .gui_synclist_init       = mock_synclist_init,
    .gui_synclist_set_nb_items = mock_synclist_set_nb_items,
    .gui_synclist_get_nb_items = mock_synclist_get_nb_items,
    .gui_synclist_get_sel_pos  = mock_synclist_get_sel_pos,
    .gui_synclist_draw       = mock_synclist_draw,
    .gui_synclist_select_item  = mock_synclist_select_item,
    .gui_synclist_do_button  = mock_synclist_do_button,
    .gui_synclist_set_title  = mock_synclist_set_title,
    .gui_syncyesno_run       = mock_yesno_run,
    .get_action              = mock_get_action,
    .default_event_handler   = mock_default_event_handler,
    .snprintf                = mock_snprintf,
    .strcpy                  = strcpy,
    .strlen                  = strlen,
    .strcmp                  = strcmp,
    .memset                  = memset,
    .memcpy                  = memcpy,
    .strchr                  = strchr,
    .do_menu                 = mock_do_menu,
    .kbd_input               = mock_kbd_input,
};

const struct rb_plugin_api *rb = &mock_rb;

/* ---------- Model unit tests ---------- */

static void test_state_parsing(void)
{
    struct wifi_model m;

    /* Format A: COMPLETED\tSSID\tIP */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "COMPLETED\tHomeNet\t192.168.1.42\n";
    wifi_model_init(&m);
    check(wifi_model_refresh(&m) == 1, "state A connected ok");
    check(m.powered == 1, "state A powered");
    check(strcmp(m.wpa_state, "COMPLETED") == 0, "state A wpa_state");
    check(strcmp(m.ssid, "HomeNet") == 0, "state A ssid");
    check(strcmp(m.ip_addr, "192.168.1.42") == 0, "state A ip");
    check(strcmp(m.status_detail, "HomeNet (192.168.1.42)") == 0, "state A detail");

    /* Format A: COMPLETED with SSID but no IP yet */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "COMPLETED\tHomeNet\t\n";
    check(wifi_model_refresh(&m) == 1, "state A no-ip ok");
    check(strcmp(m.status_detail, "HomeNet") == 0, "state A no-ip detail");

    /* Format A: DISCONNECTED (powered on, idle) */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    check(wifi_model_refresh(&m) == 1, "state A disconnected ok");
    check(m.powered == 1, "state A disconnected powered");
    check(strcmp(m.wpa_state, "DISCONNECTED") == 0, "state A disconnected wpa");
    check(strcmp(m.status_detail, "On") == 0, "state A disconnected detail On");

    /* Format A: OFF with tabs and bare OFF */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    check(wifi_model_refresh(&m) == 1, "state A off tabs ok");
    check(m.powered == 0, "state A off powered=0");
    check(strcmp(m.status_detail, "Off") == 0, "state A off detail");

    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\n";
    check(wifi_model_refresh(&m) == 1, "state A bare off ok");
    check(m.powered == 0, "state A bare off powered=0");
    check(strcmp(m.status_detail, "Off") == 0, "state A bare off detail");

    /* Format B: ssid ... / ip ... key-value lines */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "ssid OfficeNet\nip 10.0.0.15\n";
    check(wifi_model_refresh(&m) == 1, "state B kv ok");
    check(m.powered == 1, "state B kv powered");
    check(strcmp(m.ssid, "OfficeNet") == 0, "state B ssid exact without newline");
    check(strcmp(m.ip_addr, "10.0.0.15") == 0, "state B ip exact");
    check(strcmp(m.status_detail, "OfficeNet (10.0.0.15)") == 0, "state B detail");

    /* RB_RADIO_NO_CONTROL */
    radio_mock_reset();
    op_ret[RB_OP_WIFI_STATE] = RB_RADIO_NO_CONTROL;
    check(wifi_model_refresh(&m) == 0, "no control returns 0");
    check(m.status_err == 1, "no control sets status_err");
    check(m.powered == 0, "no control sets powered=0");
    check(m.net_count == 0u, "no control clears net_count");
    check(strcmp(m.status_detail, "No radio control") == 0, "no control detail");
}

static void test_scan_saved_merge_and_sort(void)
{
    struct wifi_model m;

    /* Format A scan (BSSID\tSIGNAL\tSECURE\tSSID) + saved merge & dedup */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "COMPLETED\tHomeNet\t192.168.1.42\n";
    op_reply[RB_OP_WIFI_SAVED] =
        "0\tHomeNet\t[CURRENT]\n"
        "1\tSavedAway\t\n"
        "2\tSavedNear\t\n";
    op_reply[RB_OP_WIFI_SCAN] =
        "aa:bb:cc:dd:ee:01\t-82\t0\tWeakOpen\n"
        "aa:bb:cc:dd:ee:02\t-78\t1\tStrongLock\n"
        "aa:bb:cc:dd:ee:03\t-48\t1\tStrongLock\n"
        "aa:bb:cc:dd:ee:04\t-60\t1\tHomeNet\n"
        "aa:bb:cc:dd:ee:05\t-55\t1\tSavedNear\n"
        "aa:bb:cc:dd:ee:06\t-64\t0\tMidOpen\n";

    wifi_model_init(&m);
    check(wifi_model_scan(&m) == 1, "format A scan ok");
    check(m.net_count == 6u, "format A merged count == 6");
    /* Expected order: HomeNet (connected) -> SavedNear (-55) -> SavedAway (no sig)
     * -> StrongLock (-48) -> MidOpen (-64) -> WeakOpen (-82) */
    check(strcmp(m.nets[0].ssid, "HomeNet") == 0 && m.nets[0].connected && m.nets[0].saved,
          "sort[0] connected HomeNet");
    check(strcmp(m.nets[1].ssid, "SavedNear") == 0 && m.nets[1].saved &&
              strcmp(m.nets[1].saved_id, "2") == 0 && strcmp(m.nets[1].signal, "-55") == 0,
          "sort[1] SavedNear in range");
    check(strcmp(m.nets[2].ssid, "SavedAway") == 0 && m.nets[2].saved &&
              m.nets[2].signal[0] == 0,
          "sort[2] SavedAway out of range");
    check(strcmp(m.nets[3].ssid, "StrongLock") == 0 && m.nets[3].secure && !m.nets[3].saved &&
              strcmp(m.nets[3].signal, "-48") == 0,
          "sort[3] StrongLock kept stronger -48 BSSID");
    check(strcmp(m.nets[4].ssid, "MidOpen") == 0 && !m.nets[4].secure &&
              strcmp(m.nets[4].signal, "-64") == 0,
          "sort[4] MidOpen -64");
    check(strcmp(m.nets[5].ssid, "WeakOpen") == 0 && !m.nets[5].secure &&
              strcmp(m.nets[5].signal, "-82") == 0,
          "sort[5] WeakOpen -82");

    /* Format B scan (SSID\tSECURITY\tSIGNAL\tKNOWN) */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "ssid CafeNet\nip 192.168.4.10\n";
    op_reply[RB_OP_WIFI_SCAN] =
        "GuestOpen\topen\t-70\t0\n"
        "OfficeWPA\twpa2\t-52\t1\n"
        "Hotspot5G\twpa3\t-45\t0\n"
        "CafeNet\tnone\t-60\t1\n";

    wifi_model_init(&m);
    check(wifi_model_scan(&m) == 1, "format B scan ok");
    check(m.net_count == 4u, "format B count == 4");
    check(strcmp(m.nets[0].ssid, "CafeNet") == 0 && m.nets[0].connected &&
              !m.nets[0].secure && m.nets[0].saved,
          "format B sort[0] CafeNet connected");
    check(strcmp(m.nets[1].ssid, "OfficeWPA") == 0 && m.nets[1].saved &&
              m.nets[1].secure,
          "format B sort[1] OfficeWPA known=1");
    check(strcmp(m.nets[2].ssid, "Hotspot5G") == 0 && !m.nets[2].saved &&
              m.nets[2].secure && strcmp(m.nets[2].signal, "-45") == 0,
          "format B sort[2] Hotspot5G strongest unsaved");
    check(strcmp(m.nets[3].ssid, "GuestOpen") == 0 && !m.nets[3].secure &&
              !m.nets[3].saved,
          "format B sort[3] GuestOpen");

    /* Scan fails when Wi-Fi is off, but adapter Off state and saved list remain */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t\n";
    op_reply[RB_OP_WIFI_SCAN] = "error\tWi-Fi is off\n";
    op_ret[RB_OP_WIFI_SCAN] = RB_RADIO_FAILED;
    check(wifi_model_scan(&m) == 0, "scan while off returns 0");
    check(m.status_err == 0, "scan fail keeps status_err=0");
    check(strcmp(m.status_detail, "Off") == 0, "scan fail keeps status Off");
    check(strcmp(m.notice, "Wi-Fi is off") == 0, "scan fail records notice");
    check(m.net_count == 1u && strcmp(m.nets[0].ssid, "HomeNet") == 0,
          "scan fail keeps saved list");
}

static void test_wpa_validation_and_join(void)
{
    struct wifi_model m;
    char pass63[64];
    char pass64[65];
    char expected_req[128];

    memset(pass63, 'a', 63);
    pass63[63] = 0;
    memset(pass64, 'b', 64);
    pass64[64] = 0;

    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SCAN] =
        "aa:bb:cc:dd:ee:01\t-55\t1\tNeighbor5G\n"
        "aa:bb:cc:dd:ee:02\t-66\t0\tCoffeeShop\n";
    wifi_model_init(&m);
    check(wifi_model_scan(&m) == 1, "prep scan ok");
    check(wifi_model_needs_password(&m, 0u) == 1, "secured unsaved needs password");
    check(wifi_model_needs_password(&m, 1u) == 0, "open unsaved needs no password");

    /* Invalid passphrases are refused before any RB_OP_WIFI_JOIN call. */
    radio_log_len = 0;
    check(wifi_model_connect(&m, 0u, "") == 0, "empty password refused");
    check(strcmp(m.notice, "Password needed") == 0, "empty password notice");
    check(wifi_model_connect(&m, 0u, NULL) == 0, "NULL password refused");
    check(wifi_model_connect(&m, 0u, "1234567") == 0, "7-char password refused");
    check(strcmp(m.notice, "Passwords are 8 to 63 characters") == 0, "short notice");
    check(wifi_model_connect(&m, 0u, pass64) == 0, "64-char password refused");
    check(strcmp(m.notice, "Passwords are 8 to 63 characters") == 0, "long notice");
    check(wifi_model_connect(&m, 0u, "bad\tpass1") == 0, "tab in password refused");
    check(wifi_model_connect(&m, 0u, "bad\npass1") == 0, "newline in password refused");
    check(radio_log_len == 0, "no host call made for invalid passwords");

    /* Valid 8-char password sends exact "ssid\tpassword" request. */
    op_reply[RB_OP_WIFI_JOIN] = "ok\n";
    op_reply[RB_OP_WIFI_STATE] = "COMPLETED\tNeighbor5G\t192.168.1.99\n";
    radio_log_len = 0;
    check(wifi_model_connect(&m, 0u, "12345678") == 1, "8-char join ok");
    check(radio_log_len >= 1 && radio_log[0].op == RB_OP_WIFI_JOIN, "join op issued");
    check(strcmp(radio_log[0].req, "Neighbor5G\t12345678") == 0, "join req ssid\\tpass");

    /* Valid 63-char password sends exact "ssid\t<63 chars>" request. */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SCAN] = "aa:bb:cc:dd:ee:01\t-55\t1\tNeighbor5G\n";
    wifi_model_scan(&m);
    op_reply[RB_OP_WIFI_JOIN] = "ok\n";
    radio_log_len = 0;
    check(wifi_model_connect(&m, 0u, pass63) == 1, "63-char join ok");
    snprintf(expected_req, sizeof expected_req, "Neighbor5G\t%s", pass63);
    check(strcmp(radio_log[0].req, expected_req) == 0, "63-char join req exact");

    /* Host rejection propagates error detail and preserves scanned list. */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SCAN] = "aa:bb:cc:dd:ee:01\t-55\t1\tNeighbor5G\n";
    wifi_model_scan(&m);
    op_reply[RB_OP_WIFI_JOIN] = "error\tcould not join: check the password\n";
    op_ret[RB_OP_WIFI_JOIN] = RB_RADIO_FAILED;
    check(wifi_model_connect(&m, 0u, "wrongpass") == 0, "wrong password returns 0");
    check(strcmp(m.notice, "could not join: check the password") == 0,
          "wrong password detail propagated");
    check(m.net_count == 1u && strcmp(m.nets[0].ssid, "Neighbor5G") == 0,
          "failed join preserves scanned networks");
}

static void test_forget_and_errors(void)
{
    struct wifi_model m;

    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "3\tOldHotel\t\n";
    op_reply[RB_OP_WIFI_FORGET] = "ok\n";
    wifi_model_init(&m);
    wifi_model_refresh(&m);
    radio_log_len = 0;
    check(wifi_model_forget(&m, 0u) == 1, "forget by saved_id ok");
    check(radio_log_len >= 1 && radio_log[0].op == RB_OP_WIFI_FORGET, "forget op issued");
    check(strcmp(radio_log[0].req, "3") == 0, "forget sent saved_id 3");

    /* Forget error propagation */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "3\tOldHotel\t\n";
    op_reply[RB_OP_WIFI_FORGET] = "error\tno such network\n";
    op_ret[RB_OP_WIFI_FORGET] = RB_RADIO_FAILED;
    wifi_model_refresh(&m);
    check(wifi_model_forget(&m, 0u) == 0, "forget error returns 0");
    check(strcmp(m.notice, "no such network") == 0, "forget error detail propagated");

    /* Forget fallback to SSID when saved_id is empty (Format B KNOWN=1) */
    radio_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SCAN] = "LabNet\twpa2\t-50\t1\n";
    op_reply[RB_OP_WIFI_FORGET] = "ok\n";
    wifi_model_scan(&m);
    radio_log_len = 0;
    check(wifi_model_forget(&m, 0u) == 1, "forget by ssid fallback ok");
    check(strcmp(radio_log[0].req, "LabNet") == 0, "forget sent ssid fallback");
}

/* ---------- End-to-end plugin_start() UI tests ---------- */

static int e2e_power_on;
static int e2e_forgot_oldcafe;
static char e2e_connected_ssid[64];
static char e2e_state_buf[128];

static void e2e_update_host_replies(void)
{
    if (!e2e_power_on) {
        op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    } else if (e2e_connected_ssid[0]) {
        snprintf(e2e_state_buf, sizeof e2e_state_buf,
                 "COMPLETED\t%s\t192.168.1.42\n", e2e_connected_ssid);
        op_reply[RB_OP_WIFI_STATE] = e2e_state_buf;
    } else {
        op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    }

    if (e2e_forgot_oldcafe)
        op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t[CURRENT]\n";
    else
        op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t[CURRENT]\n1\tOldCafe\t\n";
}

static void e2e_host_hook(uint32_t op, const char *req)
{
    if (op == RB_OP_WIFI_POWER) {
        e2e_power_on = (strcmp(req, "on") == 0);
        if (!e2e_power_on)
            e2e_connected_ssid[0] = 0;
        e2e_update_host_replies();
    } else if (op == RB_OP_WIFI_JOIN) {
        const char *tab = strchr(req, '\t');
        size_t len = tab ? (size_t)(tab - req) : strlen(req);
        if (len >= sizeof e2e_connected_ssid)
            len = sizeof e2e_connected_ssid - 1;
        memcpy(e2e_connected_ssid, req, len);
        e2e_connected_ssid[len] = 0;
        e2e_update_host_replies();
    } else if (op == RB_OP_WIFI_FORGET) {
        if (strcmp(req, "1") == 0)
            e2e_forgot_oldcafe = 1;
        e2e_update_host_replies();
    }
}

static void test_plugin_e2e_full_flow(void)
{
    enum rb_plugin_status st;
    int saw_join_neighbor = 0;
    int saw_join_free = 0;
    int saw_forget_oldcafe = 0;
    int saw_power_off = 0;
    int saw_power_on = 0;
    int i;

    radio_mock_reset();
    ui_mock_reset();
    e2e_power_on = 1;
    e2e_forgot_oldcafe = 0;
    strcpy(e2e_connected_ssid, "HomeNet");
    e2e_update_host_replies();
    op_reply[RB_OP_WIFI_SCAN] =
        "aa:bb:cc:dd:ee:01\t-58\t1\tNeighbor5G\n"
        "aa:bb:cc:dd:ee:02\t-64\t0\tFreeWiFi\n"
        "aa:bb:cc:dd:ee:03\t-70\t1\tOldCafe\n"
        "aa:bb:cc:dd:ee:04\t-50\t1\tHomeNet\n";
    op_reply[RB_OP_WIFI_JOIN] = "ok\n";
    op_reply[RB_OP_WIFI_FORGET] = "ok\n";
    op_reply[RB_OP_WIFI_POWER] = "ok\n";
    radio_hook = e2e_host_hook;

    /* 1. Move to Row 1 ("Scan Networks") and scan.
     *    After scan, rows are:
     *      0: Wi-Fi: HomeNet (192.168.1.42)
     *      1: Scan Networks
     *      2: HomeNet  [Connected]
     *      3: OldCafe  [Saved -70 dBm]
     *      4: Neighbor5G  [Lock -58 dBm]
     *      5: FreeWiFi  [Open -64 dBm] */
    push_action(RB_ACTION_STD_NEXT); /* sel = 1 */
    push_action(RB_ACTION_STD_OK);   /* scan */

    /* 2. Move to Row 4 (Neighbor5G), enter invalid short pass, then valid pass. */
    push_action(RB_ACTION_STD_NEXT); /* sel = 2 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 3 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 4 (Neighbor5G) */
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "short");            /* rejected locally */
    push_menu(0);                    /* tray: Connect */
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "supersecret1");     /* accepted -> joins Neighbor5G */
    push_menu(0);                    /* tray: Connect */

    /* 3. After join refresh, nb=4 so sel clamped from 4 to 3 (OldCafe).
     *    Move two rows up to Row 1 ("Scan Networks") and rescan so FreeWiFi
     *    returns to the list:
     *      0: Wi-Fi: Neighbor5G (192.168.1.42)
     *      1: Scan Networks
     *      2: Neighbor5G  [Connected]
     *      3: HomeNet  [Saved -50 dBm]
     *      4: OldCafe  [Saved -70 dBm]
     *      5: FreeWiFi  [Open -64 dBm] */
    push_action(RB_ACTION_STD_PREV); /* sel = 2 */
    push_action(RB_ACTION_STD_PREV); /* sel = 1 */
    push_action(RB_ACTION_STD_OK);   /* scan -> 6 rows, sel stays 1 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 2 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 3 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 4 */
    push_action(RB_ACTION_STD_NEXT); /* sel = 5 (FreeWiFi) */
    push_action(RB_ACTION_STD_OK);
    push_yesno(RB_YESNO_YES);        /* confirm Join FreeWiFi? */

    /* 4. After join refresh: rows are 0 status, 1 scan, 2 HomeNet [Saved], 3 OldCafe [Saved].
     *    sel clamped to 3 (OldCafe). Open saved menu -> Forget -> confirm YES. */
    push_action(RB_ACTION_STD_OK);
    push_menu(1);                    /* Forget */
    push_yesno(RB_YESNO_YES);        /* confirm Forget OldCafe? */

    /* 5. After forget refresh: rows are 0 status, 1 scan, 2 HomeNet [Saved].
     *    sel clamped to 2. Move to Row 0 -> toggle power OFF. */
    push_action(RB_ACTION_STD_PREV); /* sel = 1 */
    push_action(RB_ACTION_STD_PREV); /* sel = 0 */
    push_action(RB_ACTION_STD_OK);   /* turn Wi-Fi off */

    /* 6. Context menu -> item 1 ("Turn Wi-Fi On") -> exit with Cancel. */
    push_action(RB_ACTION_STD_CONTEXT);
    push_menu(1);                    /* Turn Wi-Fi On */
    push_action(RB_ACTION_STD_CANCEL);

    st = plugin_start(NULL);
    check(st == RB_PLUGIN_OK, "e2e returns RB_PLUGIN_OK");
    check(strcmp(list_title, "Wi-Fi") == 0, "e2e title is Wi-Fi");
    check(list_icon == RB_ICON_CONFIG, "e2e icon is RB_ICON_CONFIG");
    check(kbd_was_zeroed == 1, "passphrase buffer zeroed before every kbd_input");

    /* Verify rendered splashes across the entire session */
    check(splash_seen(0, "Y2 is scanning for Wi-Fi networks..."),
          "e2e splash scanning");
    check(splash_seen(RB_HZ * 2, "Passwords are 8 to 63 characters"),
          "e2e splash short password error");
    check(splash_seen(0, "Y2 is connecting to Neighbor5G..."),
          "e2e splash connecting");
    check(splash_seen(RB_HZ * 2, "Connected to Neighbor5G"),
          "e2e splash Connected to Neighbor5G");
    check(splash_seen(RB_HZ * 2, "Connected to FreeWiFi"),
          "e2e splash Connected to FreeWiFi");
    check(splash_seen(RB_HZ * 2, "Forgot OldCafe"),
          "e2e splash Forgot OldCafe");
    check(splash_seen(RB_HZ * 2, "Wi-Fi turned off"),
          "e2e splash Wi-Fi turned off");
    check(splash_seen(RB_HZ * 2, "Wi-Fi turned on"),
          "e2e splash Wi-Fi turned on");

    /* Verify final context menu labels when Wi-Fi was Off */
    check(last_menu_count == 3, "context menu has 3 items");
    check(strcmp(last_menu_items[0], "Scan Networks") == 0, "ctx[0] Scan Networks");
    check(strcmp(last_menu_items[1], "Turn Wi-Fi On") == 0, "ctx[1] Turn Wi-Fi On");
    check(strcmp(last_menu_items[2], "Refresh") == 0, "ctx[2] Refresh");

    /* Verify Forget confirmation text */
    check(last_yesno_nb == 2, "yesno has 2 lines");
    check(strcmp(last_yesno_lines[0], "Forget OldCafe?") == 0, "yesno Forget prompt");
    check(strcmp(last_yesno_lines[1], "You will need the password to join again.") == 0,
          "yesno Forget detail");

    /* Verify exact hypercall requests sent */
    for (i = 0; i < radio_log_len; i++) {
        if (radio_log[i].op == RB_OP_WIFI_JOIN &&
            strcmp(radio_log[i].req, "Neighbor5G\tsupersecret1") == 0)
            saw_join_neighbor = 1;
        if (radio_log[i].op == RB_OP_WIFI_JOIN &&
            strcmp(radio_log[i].req, "FreeWiFi\t") == 0)
            saw_join_free = 1;
        if (radio_log[i].op == RB_OP_WIFI_FORGET &&
            strcmp(radio_log[i].req, "1") == 0)
            saw_forget_oldcafe = 1;
        if (radio_log[i].op == RB_OP_WIFI_POWER &&
            strcmp(radio_log[i].req, "off") == 0)
            saw_power_off = 1;
        if (radio_log[i].op == RB_OP_WIFI_POWER &&
            strcmp(radio_log[i].req, "on") == 0)
            saw_power_on = 1;
    }
    check(saw_join_neighbor, "e2e sent WIFI_JOIN Neighbor5G\\tsupersecret1");
    check(saw_join_free, "e2e sent WIFI_JOIN FreeWiFi\\t");
    check(saw_forget_oldcafe, "e2e sent WIFI_FORGET 1");
    check(saw_power_off, "e2e sent WIFI_POWER off");
    check(saw_power_on, "e2e sent WIFI_POWER on");

    /* Verify final rendered rows after turning Wi-Fi back on */
    check(drawn_count == 3, "final row count == 3");
    check(strcmp(drawn_rows[0], "Wi-Fi: On") == 0, "final row 0 Wi-Fi: On");
    check(strcmp(drawn_rows[1], "Scan Networks") == 0, "final row 1 Scan Networks");
    check(strcmp(drawn_rows[2], "HomeNet  [Saved]") == 0, "final row 2 HomeNet [Saved]");
}

static void test_plugin_row_formatting(void)
{
    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "COMPLETED\tHomeNet\t192.168.1.42\n";
    op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t[CURRENT]\n1\tAwayNet\t\n";
    op_reply[RB_OP_WIFI_SCAN] =
        "aa:bb:cc:dd:ee:01\t-58\t1\tSecureAP\n"
        "aa:bb:cc:dd:ee:02\t-64\t0\tOpenAP\n"
        "PlainOpen\topen\t\t0\n";

    /* Run scan then exit so drawn_rows holds all formatted variants. */
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_CANCEL);

    check(plugin_start(NULL) == RB_PLUGIN_OK, "row format run ok");
    check(drawn_count == 7, "row format count == 7");
    check(strcmp(drawn_rows[0], "Wi-Fi: HomeNet (192.168.1.42)") == 0, "row 0 connected IP");
    check(strcmp(drawn_rows[1], "Scan Networks") == 0, "row 1 scan");
    check(strcmp(drawn_rows[2], "HomeNet  [Connected]") == 0, "row 2 [Connected]");
    check(strcmp(drawn_rows[3], "AwayNet  [Saved]") == 0, "row 3 [Saved]");
    check(strcmp(drawn_rows[4], "SecureAP  [Lock -58 dBm]") == 0, "row 4 [Lock -58 dBm]");
    check(strcmp(drawn_rows[5], "OpenAP  [Open -64 dBm]") == 0, "row 5 [Open -64 dBm]");
    check(strcmp(drawn_rows[6], "PlainOpen  [Open]") == 0, "row 6 [Open]");
}

static void test_plugin_no_control_and_sys_events(void)
{
    /* RB_RADIO_NO_CONTROL renders cleanly and survives user interaction. */
    radio_mock_reset();
    ui_mock_reset();
    op_ret[RB_OP_WIFI_STATE] = RB_RADIO_NO_CONTROL;
    op_ret[RB_OP_WIFI_POWER] = RB_RADIO_NO_CONTROL;
    push_action(RB_ACTION_STD_OK); /* select row 0 -> power toggle fails cleanly */
    push_action(RB_ACTION_STD_CANCEL);
    check(plugin_start(NULL) == RB_PLUGIN_OK, "no control exits cleanly");
    check(drawn_count == 2, "no control shows 2 base rows");
    check(strcmp(drawn_rows[0], "Wi-Fi: No radio control") == 0,
          "no control row 0 text");
    check(splash_seen(RB_HZ * 2, "No radio control"),
          "no control action splash");

    /* USB event in main loop */
    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    push_action(MOCK_ACT_USB);
    check(plugin_start(NULL) == RB_PLUGIN_USB_CONNECTED,
          "main loop USB returns RB_PLUGIN_USB_CONNECTED");

    /* Power-off event in main loop */
    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    push_action(MOCK_ACT_POWEROFF);
    check(plugin_start(NULL) == RB_PLUGIN_POWEROFF,
          "main loop poweroff returns RB_PLUGIN_POWEROFF");

    /* USB attach inside do_menu */
    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "OFF\t\t\n";
    push_action(RB_ACTION_STD_MENU);
    push_menu(RB_MENU_ATTACHED_USB);
    check(plugin_start(NULL) == RB_PLUGIN_USB_CONNECTED,
          "do_menu USB returns RB_PLUGIN_USB_CONNECTED");

    /* USB attach inside gui_syncyesno_run */
    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t\n";
    push_action(RB_ACTION_STD_NEXT); /* 1 */
    push_action(RB_ACTION_STD_NEXT); /* 2 (HomeNet saved) */
    push_action(RB_ACTION_STD_OK);
    push_menu(1);                    /* Forget */
    push_yesno(RB_YESNO_USB);
    check(plugin_start(NULL) == RB_PLUGIN_USB_CONNECTED,
          "yesno USB returns RB_PLUGIN_USB_CONNECTED");
}

static void test_plugin_modals_and_cancellations(void)
{
    int i;
    int joins_seen = 0;
    int saw_saved_connect = 0;
    int saw_refresh_splash = 0;

    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "0\tHomeNet\t\n";
    op_reply[RB_OP_WIFI_SCAN] =
        "aa:bb:cc:dd:ee:01\t-55\t1\tSecNet\n"
        "aa:bb:cc:dd:ee:02\t-65\t0\tOpenNet\n";
    op_reply[RB_OP_WIFI_JOIN] = "ok\n";

    /* Scan -> rows: 0 status, 1 scan, 2 HomeNet [Saved], 3 SecNet [Lock], 4 OpenNet [Open]. */
    push_action(RB_ACTION_STD_NEXT); /* 1 */
    push_action(RB_ACTION_STD_OK);   /* scan */

    /* Cancel kbd_input on SecNet (row 3) after typing sensitive text -> must wipe & not join. */
    push_action(RB_ACTION_STD_NEXT); /* 2 */
    push_action(RB_ACTION_STD_NEXT); /* 3 (SecNet) */
    push_action(RB_ACTION_STD_OK);
    push_kbd(-1, "abortedsecret");   /* user cancelled keyboard */
    push_action(RB_ACTION_STD_OK);
    push_kbd(-1, "");                /* second open confirms buffer was zeroed */

    /* Decline open join on OpenNet (row 4). */
    push_action(RB_ACTION_STD_NEXT); /* 4 (OpenNet) */
    push_action(RB_ACTION_STD_OK);
    push_yesno(RB_YESNO_NO);

    /* Saved HomeNet (row 2): Cancel menu, then Connect (choice 0). */
    push_action(RB_ACTION_STD_PREV); /* 3 */
    push_action(RB_ACTION_STD_PREV); /* 2 (HomeNet) */
    push_action(RB_ACTION_STD_OK);
    push_menu(2);                    /* Cancel */
    push_action(RB_ACTION_STD_OK);
    push_menu(0);                    /* Connect */

    /* Context menu -> Refresh (choice 2), then Cancel plugin. */
    push_action(RB_ACTION_STD_CONTEXT);
    push_menu(2);                    /* Refresh */
    push_action(RB_ACTION_STD_CANCEL);

    check(plugin_start(NULL) == RB_PLUGIN_OK, "modals test returns OK");
    check(kbd_was_zeroed == 1, "aborted kbd_input still zeroes passphrase buffer");
    for (i = 0; i < radio_log_len; i++) {
        if (radio_log[i].op == RB_OP_WIFI_JOIN) {
            joins_seen++;
            if (strcmp(radio_log[i].req, "HomeNet\t") == 0)
                saw_saved_connect = 1;
        }
    }
    check(joins_seen == 1, "only saved Connect issued WIFI_JOIN");
    check(saw_saved_connect == 1, "saved Connect sent HomeNet\\t");
    check(splash_seen(RB_HZ * 2, "Connected to HomeNet"), "saved Connect splash");
    saw_refresh_splash = splash_seen(0, "Refreshing...");
    check(saw_refresh_splash == 1, "context Refresh splash");
}

/* The password confirm tray: Change Password keeps the text, Back to List
 * and an empty entry join nothing and wipe the buffer. */
static void test_plugin_password_tray(void)
{
    int i, joins = 0;

    radio_mock_reset();
    ui_mock_reset();
    op_reply[RB_OP_WIFI_STATE] = "DISCONNECTED\t\t\n";
    op_reply[RB_OP_WIFI_SAVED] = "";
    op_reply[RB_OP_WIFI_SCAN] = "aa:bb:cc:dd:ee:01\t-55\t1\tSecNet\n";
    op_reply[RB_OP_WIFI_JOIN] = "ok\n";

    push_action(RB_ACTION_STD_NEXT); /* Scan Networks */
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_NEXT); /* SecNet */
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "preserved1");
    push_menu(1);                    /* Change Password */
    push_kbd(0, "changed123");
    push_menu(0);                    /* Connect */

    /* After the join refresh the list is back to the status and scan rows
     * (sel clamped to 1), so scan and open SecNet again: Back to List, then an
     * empty entry, then exit. */
    push_action(RB_ACTION_STD_OK);   /* row 1 Scan Networks */
    push_action(RB_ACTION_STD_NEXT); /* row 2 SecNet */
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "backpass1");
    push_menu(2);                    /* Back to List */
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "");                /* empty password: straight back, no tray */

    check(plugin_start(NULL) == RB_PLUGIN_OK, "password tray flow exits OK");
    check(kbd_open_count == 4, "four keyboard opens (first, change, back, empty)");
    check(kbd_initials[0][0] == 0, "first password field starts empty");
    check(strcmp(kbd_initials[1], "preserved1") == 0,
          "Change Password reopens with the text kept");
    check(kbd_initials[2][0] == 0, "Back to List wipes the password");
    check(kbd_initials[3][0] == 0, "failed connection wipes the password");
    check(strcmp(last_menu_title, "Connect to SecNet?") == 0, "tray asks to connect");
    check(last_menu_count == 3, "tray has three choices");
    check(strcmp(last_menu_items[0], "Connect") == 0, "tray[0] Connect");
    check(strcmp(last_menu_items[1], "Change Password") == 0, "tray[1] Change Password");
    check(strcmp(last_menu_items[2], "Back to List") == 0, "tray[2] Back to List");
    for (i = 0; i < radio_log_len; i++)
        if (radio_log[i].op == RB_OP_WIFI_JOIN) {
            joins++;
            check(strcmp(radio_log[i].req, "SecNet\tchanged123") == 0,
                  "Connect joins with the changed password");
        }
    check(joins == 1, "only Connect joined");
}

int main(void)
{
    test_state_parsing();
    test_scan_saved_merge_and_sort();
    test_wpa_validation_and_join();
    test_forget_and_errors();
    test_plugin_e2e_full_flow();
    test_plugin_password_tray();
    test_plugin_row_formatting();
    test_plugin_modals_and_cancellations();
    test_plugin_no_control_and_sys_events();

    if (fail_count) {
        fprintf(stderr, "test_wifi: %d failure(s)\n", fail_count);
        return 1;
    }
    printf("test_wifi: PASS\n");
    return 0;
}
