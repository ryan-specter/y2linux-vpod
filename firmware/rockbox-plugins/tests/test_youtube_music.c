/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit and end-to-end UI tests for ytm_model.c and youtube_music.c.
 *
 * Mocks rb_radio_trap() and the Rockbox 4.0 struct rb_plugin_api table to test:
 *   1. All hypercall 0x101 ops 19..27 wire parsing, edge cases and error paths
 *      including 50+ track replies (~8 KiB) and YTM_MAX_ITEMS capping.
 *   2. Full plugin_start(NULL) user flows across Main, Account menu, Device
 *      Sign-in, Playlists (verifying playlist cache survives track view),
 *      Liked Music, Search via kbd_input, Download confirmation and system
 *      events (Cancel, USB attach, Poweroff) in synclist, do_menu and yes/no. */

#include "rb_api.h"
#include "rb_radio.h"
#include "ytm_model.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------
 * Minimal test assertion harness
 * ------------------------------------------------------------------------- */

static int g_failures;
static int g_checks;

/* Record a single assertion result; print diagnostics on failure. */
static void check_cond(int cond, const char *name)
{
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_failures++;
    }
}

/* Assert string equality with clear mismatch output on failure. */
static void check_str(const char *actual, const char *expected, const char *name)
{
    g_checks++;
    if (!actual || !expected || strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL: %s (got \"%s\", want \"%s\")\n",
                name, actual ? actual : "(null)", expected ? expected : "(null)");
        g_failures++;
    }
}

/* -------------------------------------------------------------------------
 * Mock hypercall 0x101 transport (scripted queue + call recorder)
 * ------------------------------------------------------------------------- */

#define MAX_SCRIPT 64

struct radio_reply_step {
    uint32_t expect_op; /* 0 = accept any op */
    int ret;
    const char *reply;
};

struct radio_call_rec {
    uint32_t op;
    char req[384];
};

static struct radio_reply_step g_radio_script[MAX_SCRIPT];
static int g_radio_script_len;
static int g_radio_script_pos;
static int g_radio_use_script;

static const char *g_single_reply = "";
static int g_single_ret = 0;

static struct radio_call_rec g_radio_calls[MAX_SCRIPT];
static int g_radio_call_count;

/* Reset hypercall recorder and switch to single-reply mode. */
static void radio_reset_single(const char *reply, int ret)
{
    g_radio_use_script = 0;
    g_radio_script_len = 0;
    g_radio_script_pos = 0;
    g_radio_call_count = 0;
    g_single_reply = reply ? reply : "";
    g_single_ret = ret;
}

/* Reset hypercall recorder and start a scripted multi-call sequence. */
static void radio_script_begin(void)
{
    g_radio_use_script = 1;
    g_radio_script_len = 0;
    g_radio_script_pos = 0;
    g_radio_call_count = 0;
}

/* Append one scripted hypercall response (`expect_op == 0` accepts any op). */
static void radio_script_push(uint32_t expect_op, int ret, const char *reply)
{
    if (g_radio_script_len >= MAX_SCRIPT) {
        fprintf(stderr, "FATAL: radio script overflow\n");
        exit(2);
    }
    g_radio_script[g_radio_script_len].expect_op = expect_op;
    g_radio_script[g_radio_script_len].ret = ret;
    g_radio_script[g_radio_script_len].reply = reply ? reply : "";
    g_radio_script_len++;
}

/* Host test implementation of rb_radio_trap() invoked by rb_radio_call(). */
int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char *dst = (char *)b->reply;
    const char *src = (const char *)b->request;
    const char *reply_str = g_single_reply;
    int ret = g_single_ret;
    size_t n;

    if (g_radio_call_count < MAX_SCRIPT) {
        struct radio_call_rec *rec = &g_radio_calls[g_radio_call_count++];
        rec->op = b->op;
        rec->req[0] = 0;
        if (src && b->request_len) {
            n = b->request_len < sizeof rec->req - 1 ? b->request_len : sizeof rec->req - 1;
            memcpy(rec->req, src, n);
            rec->req[n] = 0;
        }
    }

    if (b->op == RB_OP_JOB_READ) {      /* bytes of the fetched song, not text */
        unsigned long at = strtoul(strchr(src, '\t') + 1, NULL, 10);

        for (uint32_t i = 0; i < b->reply_size; i++)
            dst[i] = (char)((at + i) * 7u);
        return (int)b->reply_size;
    }
    if (g_radio_use_script) {
        if (g_radio_script_pos >= g_radio_script_len) {
            fprintf(stderr, "FAIL: unexpected extra radio op %u\n", b->op);
            g_failures++;
            return RB_RADIO_FAILED;
        }
        struct radio_reply_step *st = &g_radio_script[g_radio_script_pos++];
        if (st->expect_op && st->expect_op != b->op) {
            fprintf(stderr, "FAIL: radio op mismatch (got %u, want %u)\n",
                    b->op, st->expect_op);
            g_failures++;
        }
        reply_str = st->reply;
        ret = st->ret;
    }

    if (dst && b->reply_size && reply_str) {
        n = strlen(reply_str);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, reply_str, n);
        dst[n] = 0;
    }
    return ret;
}

/* -------------------------------------------------------------------------
 * Mock Rockbox 4.0 plugin API (gui_synclist, do_menu, kbd, yesno, splash)
 * ------------------------------------------------------------------------- */

/* Private synclist state stored inside struct rb_gui_synclist.opaque. */
struct mock_synclist {
    rb_list_get_name_fn get_name;
    rb_list_get_icon_fn get_icon;
    void *data;
    const char *title;
    enum rb_themable_icons icon;
    int nb_items;
    int sel_pos;
    int scroll_all;
};

_Static_assert(sizeof(struct mock_synclist) <= sizeof(struct rb_gui_synclist),
               "mock_synclist fits in opaque storage");

#define MAX_EVENTS   64
#define MAX_ROWS_LOG 16

struct draw_snapshot {
    char title[128];
    enum rb_themable_icons icon;
    int nb_items;
    int sel_pos;
    char rows[MAX_ROWS_LOG][160];
};

struct yesno_rec {
    int nb_lines;
    char line0[192];
    char line1[128];
};

struct menu_rec {
    char title[64];
    int count;
    char items[8][96];
};

static int g_actions[MAX_EVENTS];
static int g_action_len;
static int g_action_pos;

static int g_menu_results[MAX_EVENTS];
static int g_menu_res_len;
static int g_menu_res_pos;
static struct menu_rec g_menu_log[MAX_EVENTS];
static int g_menu_log_len;

static enum rb_yesno_res g_yesno_results[MAX_EVENTS];
static int g_yesno_res_len;
static int g_yesno_res_pos;
static struct yesno_rec g_yesno_log[MAX_EVENTS];
static int g_yesno_log_len;

static int g_kbd_ret[MAX_EVENTS];
static const char *g_kbd_text[MAX_EVENTS];
static int g_kbd_len;
static int g_kbd_pos;

static char g_splashes[MAX_EVENTS][200];
static int g_splash_ticks[MAX_EVENTS];
static int g_splash_len;

static struct draw_snapshot g_draws[MAX_EVENTS];
static int g_draw_len;

/* Reset all Rockbox UI mock queues and captured call logs. */
static void ui_reset(void)
{
    g_action_len = g_action_pos = 0;
    g_menu_res_len = g_menu_res_pos = g_menu_log_len = 0;
    g_yesno_res_len = g_yesno_res_pos = g_yesno_log_len = 0;
    g_kbd_len = g_kbd_pos = 0;
    g_splash_len = 0;
    g_draw_len = 0;
}

static void push_action(int act)
{
    g_actions[g_action_len++] = act;
}

static void push_menu_result(int rc)
{
    g_menu_results[g_menu_res_len++] = rc;
}

static void push_yesno_result(enum rb_yesno_res res)
{
    g_yesno_results[g_yesno_res_len++] = res;
}

static void push_kbd(int ret, const char *text)
{
    g_kbd_ret[g_kbd_len] = ret;
    g_kbd_text[g_kbd_len] = text;
    g_kbd_len++;
}

static void mock_splash(int ticks, const char *str)
{
    if (g_splash_len < MAX_EVENTS) {
        g_splash_ticks[g_splash_len] = ticks;
        snprintf(g_splashes[g_splash_len], sizeof g_splashes[0], "%s", str ? str : "");
        g_splash_len++;
    }
}

static void mock_splash_progress(int current, int total, const char *fmt, ...)
{
    va_list ap;
    char text[128];

    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (g_splash_len < MAX_EVENTS) {
        g_splash_ticks[g_splash_len] = 0;
        snprintf(g_splashes[g_splash_len], sizeof g_splashes[0], "%d/%d %s",
                 current, total, text);
        g_splash_len++;
    }
}

/* The drive: one open file, kept whole so its bytes can be checked. */
static char g_file_path[256], g_removed[256];
static uint8_t g_file[100000];
static size_t g_file_len;
static size_t g_drive_room;

static int mock_creat(const char *path, unsigned mode)
{
    (void)mode;
    snprintf(g_file_path, sizeof g_file_path, "%s", path);
    g_file_len = 0;
    return 3;
}

static long mock_write(int fd, const void *buf, size_t bytes)
{
    size_t part = g_file_len + bytes > g_drive_room ? g_drive_room - g_file_len : bytes;

    check_cond(fd == 3 && g_file_len + part <= sizeof g_file, "write to the open file");
    memcpy(g_file + g_file_len, buf, part);
    g_file_len += part;
    return (long)part;
}

static int mock_close(int fd) { return fd == 3 ? 0 : -1; }
static int mock_mkdir(const char *path) { (void)path; return 0; }
static void mock_reload_directory(void) { }

static int mock_remove(const char *path)
{
    snprintf(g_removed, sizeof g_removed, "%s", path);
    return 0;
}

static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;

    if (g_splash_len < MAX_EVENTS) {
        g_splash_ticks[g_splash_len] = ticks;
        va_start(ap, fmt);
        vsnprintf(g_splashes[g_splash_len], sizeof g_splashes[0], fmt, ap);
        va_end(ap);
        g_splash_len++;
    }
}

static void mock_synclist_init(struct rb_gui_synclist *lists,
                               rb_list_get_name_fn cb, void *data,
                               bool scroll_all, int selected_size, void *parent)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;

    (void)selected_size;
    (void)parent;
    memset(ms, 0, sizeof *ms);
    ms->get_name = cb;
    ms->data = data;
    ms->scroll_all = scroll_all ? 1 : 0;
    ms->icon = RB_ICON_NOICON;
}

static void mock_synclist_set_nb_items(struct rb_gui_synclist *lists, int nb)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    ms->nb_items = nb;
}

static void mock_synclist_set_icon_cb(struct rb_gui_synclist *lists,
                                      rb_list_get_icon_fn cb)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    ms->get_icon = cb;
}

static int mock_synclist_get_nb_items(struct rb_gui_synclist *lists)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    return ms->nb_items;
}

static int mock_synclist_get_sel_pos(struct rb_gui_synclist *lists)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    return ms->sel_pos;
}

static void mock_synclist_select_item(struct rb_gui_synclist *lists, int item)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    ms->sel_pos = item;
}

static void mock_synclist_set_title(struct rb_gui_synclist *lists,
                                    const char *title,
                                    enum rb_themable_icons icon)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    ms->title = title;
    ms->icon = icon;
}

/* Capture the rendered list title, icon, selection and visible row strings. */
static void mock_synclist_draw(struct rb_gui_synclist *lists)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;
    int i, lim;

    if (g_draw_len >= MAX_EVENTS)
        return;
    struct draw_snapshot *snap = &g_draws[g_draw_len++];
    memset(snap, 0, sizeof *snap);
    snprintf(snap->title, sizeof snap->title, "%s", ms->title ? ms->title : "");
    snap->icon = ms->icon;
    snap->nb_items = ms->nb_items;
    snap->sel_pos = ms->sel_pos;

    lim = ms->nb_items < MAX_ROWS_LOG ? ms->nb_items : MAX_ROWS_LOG;
    for (i = 0; i < lim; i++) {
        char tmp[160];
        const char *s = ms->get_name ? ms->get_name(i, ms->data, tmp, sizeof tmp) : "";
        snprintf(snap->rows[i], sizeof snap->rows[i], "%s", s ? s : "");
        if (ms->get_icon)
            (void)ms->get_icon(i, ms->data);
    }
}

/* Handle navigation actions matching Rockbox's gui_synclist_do_button(). */
static bool mock_synclist_do_button(struct rb_gui_synclist *lists, int *action)
{
    struct mock_synclist *ms = (struct mock_synclist *)lists;

    if (!action)
        return false;
    if (*action == RB_ACTION_REDRAW) {
        mock_synclist_draw(lists);
        return true;
    }
    if (*action == RB_ACTION_STD_NEXT || *action == RB_ACTION_STD_NEXTREPEAT) {
        if (ms->nb_items > 0) {
            ms->sel_pos++;
            if (ms->sel_pos >= ms->nb_items)
                ms->sel_pos = 0;
        }
        mock_synclist_draw(lists);
        return true;
    }
    if (*action == RB_ACTION_STD_PREV || *action == RB_ACTION_STD_PREVREPEAT) {
        if (ms->nb_items > 0) {
            ms->sel_pos--;
            if (ms->sel_pos < 0)
                ms->sel_pos = ms->nb_items - 1;
        }
        mock_synclist_draw(lists);
        return true;
    }
    return false;
}

static enum rb_yesno_res mock_yesno_run(const struct rb_text_message *main_msg,
                                        const struct rb_text_message *yes_msg,
                                        const struct rb_text_message *no_msg)
{
    (void)yes_msg;
    (void)no_msg;
    if (g_yesno_log_len < MAX_EVENTS && main_msg) {
        struct yesno_rec *r = &g_yesno_log[g_yesno_log_len++];
        memset(r, 0, sizeof *r);
        r->nb_lines = main_msg->nb_lines;
        if (main_msg->nb_lines > 0 && main_msg->message_lines[0])
            snprintf(r->line0, sizeof r->line0, "%s", main_msg->message_lines[0]);
        if (main_msg->nb_lines > 1 && main_msg->message_lines[1])
            snprintf(r->line1, sizeof r->line1, "%s", main_msg->message_lines[1]);
    }
    if (g_yesno_res_pos >= g_yesno_res_len)
        return RB_YESNO_NO;
    return g_yesno_results[g_yesno_res_pos++];
}

static int mock_get_action(int context, int timeout)
{
    (void)context;
    (void)timeout;
    if (g_action_pos >= g_action_len)
        return RB_ACTION_STD_CANCEL;
    return g_actions[g_action_pos++];
}

/* Match Rockbox's 32-bit event IDs even on LP64 hosts where passing an `int`
 * with bit 31 set (0x90000000/0xA0000000) sign-extends into 64-bit `long`. */
static long mock_default_event_handler(long event)
{
    uint32_t code = (uint32_t)event;

    if (code == (uint32_t)RB_SYS_USB_CONNECTED)
        return RB_SYS_USB_CONNECTED;
    if (code == (uint32_t)RB_SYS_POWEROFF)
        return RB_SYS_POWEROFF;
    if (code == (uint32_t)RB_SYS_REBOOT)
        return RB_SYS_REBOOT;
    return 0;
}

static int mock_do_menu(const struct rb_menu_item_ex *menu, int *start_selected,
                        void *parent, bool hide_theme)
{
    unsigned int count;
    int rc;

    (void)parent;
    (void)hide_theme;
    count = (menu->flags >> RB_MENU_COUNT_SHIFT) & RB_MENU_COUNT_MASK;
    if (g_menu_log_len < MAX_EVENTS) {
        struct menu_rec *r = &g_menu_log[g_menu_log_len++];
        unsigned int i;

        memset(r, 0, sizeof *r);
        if (menu->callback_and_desc && menu->callback_and_desc->desc)
            snprintf(r->title, sizeof r->title, "%s",
                     (const char *)menu->callback_and_desc->desc);
        r->count = (int)count;
        for (i = 0; i < count && i < 8; i++)
            snprintf(r->items[i], sizeof r->items[i], "%s", menu->strings[i]);
    }
    rc = (g_menu_res_pos < g_menu_res_len) ? g_menu_results[g_menu_res_pos++]
                                           : RB_GO_TO_PREVIOUS;
    if (start_selected && rc >= 0)
        *start_selected = rc;
    return rc;
}

/* youtube_music.c links Better Keyboard in the real plugin; the host test
 * routes the tray back to this scripted keyboard. */
static int mock_kbd_input(char *buffer, int buflen, unsigned short *kbd);

int bk_input(char *text, int size, const char *title)
{
    (void)title;
    return mock_kbd_input(text, size, NULL);
}

static int mock_kbd_input(char *buffer, int buflen, unsigned short *kbd)
{
    int ret;
    const char *txt;

    (void)kbd;
    if (g_kbd_pos >= g_kbd_len)
        return -1;
    ret = g_kbd_ret[g_kbd_pos];
    txt = g_kbd_text[g_kbd_pos];
    g_kbd_pos++;
    if (ret == 0 && buffer && buflen > 0 && txt)
        snprintf(buffer, (size_t)buflen, "%s", txt);
    return ret;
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

static struct rb_plugin_api mock_rb = {
    .splash                         = mock_splash,
    .splashf                        = mock_splashf,
    .splash_progress                = mock_splash_progress,
    .creat                          = mock_creat,
    .write                          = mock_write,
    .close                          = mock_close,
    .remove                         = mock_remove,
    .mkdir                          = mock_mkdir,
    .reload_directory               = mock_reload_directory,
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
    .snprintf                       = mock_snprintf,
    .memset                         = memset,
    .memcpy                         = memcpy,
    .do_menu                        = mock_do_menu,
    .kbd_input                      = mock_kbd_input,
};

/* Global API pointer referenced by youtube_music.c. */
const struct rb_plugin_api *rb = &mock_rb;

/* Return 1 if any captured splash matches `text` verbatim. */
static int has_splash(const char *text)
{
    int i;

    for (i = 0; i < g_splash_len; i++) {
        if (strcmp(g_splashes[i], text) == 0)
            return 1;
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Model unit tests (ytm_model.c)
 * ------------------------------------------------------------------------- */

/* Test RB_OP_YTM_STATE signed in, fallback name, signed out, and NO_CONTROL. */
static void test_model_auth_state(void)
{
    static struct ytm_model m;

    ytm_init(&m);
    check_str(m.verify_url, "google.com/device", "init default verify_url");

    radio_reset_single("signed_in\t1\tRyan\t@ryan\n", 0);
    check_cond(ytm_refresh_account(&m) == 1, "state signed in ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_STATE, "state op");
    check_cond(m.signed_in == 1, "signed_in=1");
    check_str(m.who, "Ryan", "who parsed");
    check_str(m.notice, "", "signed in notice empty");

    /* Signed in with blank display name falls back to YouTube Music. */
    radio_reset_single("signed_in\t1\t\t@noname\n", 0);
    check_cond(ytm_refresh_account(&m) == 1, "state signed in empty name ok");
    check_cond(m.signed_in == 1, "signed_in=1 fallback");
    check_str(m.who, "YouTube Music", "empty name fallback");

    /* Signed out clears who and signed_in. */
    radio_reset_single("signed_in\t0\t\t\n", 0);
    check_cond(ytm_refresh_account(&m) == 1, "state signed out ok");
    check_cond(m.signed_in == 0, "signed_in=0");
    check_str(m.who, "", "who cleared");

    /* No radio control sets transport error notice. */
    radio_reset_single("", RB_RADIO_NO_CONTROL);
    check_cond(ytm_refresh_account(&m) == 0, "state NO_CONTROL returns 0");
    check_cond(m.signed_in == 0, "signed_in=0 on NO_CONTROL");
    check_str(m.notice, "No radio control", "NO_CONTROL notice");
}

/* Test RB_OP_YTM_AUTH_BEGIN, RB_OP_YTM_AUTH_POLL (pending/slow_down/ok/err),
 * and RB_OP_YTM_LOGOUT. */
static void test_model_auth_flow(void)
{
    static struct ytm_model m;

    ytm_init(&m);

    /* auth-begin with explicit URL */
    radio_reset_single("code\tABCD-EFGH\thttps://www.google.com/device\t5\t1800\n", 0);
    check_cond(ytm_auth_begin(&m) == 1, "auth_begin ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_AUTH_BEGIN, "auth_begin op");
    check_str(m.code, "ABCD-EFGH", "auth code parsed");
    check_str(m.verify_url, "https://www.google.com/device", "auth url parsed");
    check_str(m.notice, "", "auth_begin clears notice");

    /* auth-begin with missing URL falls back to google.com/device */
    radio_reset_single("code\tWXYZ-1234\n", 0);
    check_cond(ytm_auth_begin(&m) == 1, "auth_begin default url ok");
    check_str(m.code, "WXYZ-1234", "auth code 2");
    check_str(m.verify_url, "google.com/device", "auth default url");

    /* auth-begin host error */
    radio_reset_single("error\tCouldn't reach YouTube.\n", RB_RADIO_FAILED);
    check_cond(ytm_auth_begin(&m) == 0, "auth_begin error returns 0");
    check_str(m.code, "", "auth code cleared on error");
    check_str(m.notice, "Couldn't reach YouTube.", "auth_begin error detail");

    /* auth-poll pending -> slow_down -> ok */
    radio_reset_single("pending\n", 0);
    check_cond(ytm_auth_poll(&m) == 0, "poll pending returns 0");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_AUTH_POLL, "auth_poll op");
    check_cond(m.signed_in == 0, "still signed out while pending");
    check_str(m.notice, "Waiting for sign-in", "pending notice");

    radio_reset_single("slow_down\n", 0);
    check_cond(ytm_auth_poll(&m) == 0, "poll slow_down returns 0");
    check_str(m.notice, "Wait a moment, try again", "slow_down notice");

    radio_reset_single("error\tThe sign-in code expired.\n", RB_RADIO_FAILED);
    check_cond(ytm_auth_poll(&m) == 0, "poll expired returns 0");
    check_str(m.notice, "The sign-in code expired.", "expired notice");

    radio_reset_single("ok\tRyan\t@ryan\n", 0);
    check_cond(ytm_auth_poll(&m) == 1, "poll ok returns 1");
    check_cond(m.signed_in == 1, "signed_in after poll ok");
    check_str(m.who, "Ryan", "who after poll ok");
    check_str(m.code, "", "code cleared after poll ok");
    check_str(m.notice, "", "notice cleared after poll ok");

    /* auth-logout */
    radio_reset_single("ok\n", 0);
    check_cond(ytm_logout(&m) == 1, "logout ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_LOGOUT, "logout op");
    check_cond(m.signed_in == 0, "signed_in cleared on logout");
    check_str(m.who, "", "who cleared on logout");
}

/* Test playlists (signed-out, empty, populated + formatting), playlist tracks,
 * and 50 tracks in an ~8 KiB reply plus >64 item capping. */
static void test_model_lists_and_large_reply(void)
{
    static struct ytm_model m;
    static char big_reply[8192];
    char fmt[200];
    size_t pos = 0;
    int i;

    ytm_init(&m);

    /* Empty playlists while signed out -> Sign in first */
    radio_reset_single("ok\n", 0);
    check_cond(ytm_load_playlists(&m) == 1, "playlists empty signed out");
    check_cond(m.count == 0, "playlists count 0");
    check_str(m.notice, "Sign in first", "playlists signed-out notice");

    /* Host error on playlists */
    radio_reset_single("error\tSign in with YouTube code first.\n", RB_RADIO_FAILED);
    check_cond(ytm_load_playlists(&m) == 0, "playlists error returns 0");
    check_str(m.notice, "Sign in with YouTube code first.", "playlists host error");

    /* Empty playlists while signed in -> No playlists */
    m.signed_in = 1;
    radio_reset_single("ok\n", 0);
    check_cond(ytm_load_playlists(&m) == 1, "playlists empty signed in");
    check_str(m.notice, "No playlists", "playlists signed-in empty notice");

    /* Populated playlists with count and without count */
    radio_reset_single("PL_ROAD\t14 songs\tRoad Trip\nLM\t\tLiked Music\nok\n", 0);
    check_cond(ytm_load_playlists(&m) == 1, "playlists populated");
    check_cond(m.count == 2, "2 playlists parsed");
    check_str(m.items[0].id, "PL_ROAD", "playlist 0 id");
    check_str(m.items[0].title, "Road Trip", "playlist 0 title");
    check_str(m.items[0].detail, "14 songs", "playlist 0 count");
    ytm_format_playlist(&m.items[0], fmt, sizeof fmt);
    check_str(fmt, "Road Trip (14 songs)", "playlist formatted with count");
    ytm_format_playlist(&m.items[1], fmt, sizeof fmt);
    check_str(fmt, "Liked Music", "playlist formatted without count");

    /* Build a ~7.9 KiB reply containing 50 full tracks (~157 bytes each) */
    big_reply[0] = 0;
    for (i = 0; i < 50; i++) {
        int wrote = snprintf(
            big_reply + pos, sizeof big_reply - pos,
            "vid_%07d\t3:45\tTrack Number %02d Extended Stereo Mix\t"
            "Artist Band %02d\tDeluxe Album Edition %02d\t"
            "https://i.ytimg.com/vi/vid_%07d/hqdefault.jpg\n",
            i, i + 1, i + 1, i + 1, i);
        pos += (size_t)wrote;
    }
    pos += (size_t)snprintf(big_reply + pos, sizeof big_reply - pos, "ok\n");
    check_cond(pos > 7000 && pos < sizeof big_reply, "50-track reply is ~7-8 KiB");

    radio_reset_single(big_reply, 0);
    check_cond(ytm_load_liked(&m) == 1, "liked 50 tracks ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_LIKED, "liked op");
    check_cond(m.count == 50, "all 50 tracks parsed from ~8 KiB reply");
    check_str(m.items[0].id, "vid_0000000", "track 0 id");
    check_str(m.items[0].title, "Track Number 01 Extended Stereo Mix", "track 0 title");
    check_str(m.items[0].detail, "Artist Band 01", "track 0 artist");
    check_str(m.items[49].id, "vid_0000049", "track 49 id");
    check_str(m.items[49].title, "Track Number 50 Extended Stereo Mix", "track 49 title");
    check_str(m.items[49].detail, "Artist Band 50", "track 49 artist");

    /* Playlist fetch passes id and handles track with empty artist */
    radio_reset_single("id_a\t4:01\tWith Artist\tThe Band\tAlb\turl\n"
                       "id_b\t2:15\tNo Artist Track\t\t\turl\nok\n", 0);
    check_cond(ytm_load_playlist(&m, "PL_ROAD") == 1, "load_playlist ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_PLAYLIST, "playlist op");
    check_str(g_radio_calls[0].req, "PL_ROAD", "playlist id forwarded");
    check_cond(m.count == 2, "2 playlist tracks");
    ytm_format_track(&m.items[0], fmt, sizeof fmt);
    check_str(fmt, "With Artist - The Band", "track formatted with artist");
    ytm_format_track(&m.items[1], fmt, sizeof fmt);
    check_str(fmt, "No Artist Track", "track formatted without artist");
    check_str(m.items[1].detail, "", "empty artist not replaced by duration");

    /* Verify >YTM_MAX_ITEMS (70 lines) caps safely at YTM_MAX_ITEMS (64) */
    pos = 0;
    for (i = 0; i < 70; i++) {
        pos += (size_t)snprintf(big_reply + pos, sizeof big_reply - pos,
                                "v%02d\t1:00\tSong %02d\tArt %02d\t\t\n", i, i, i);
    }
    snprintf(big_reply + pos, sizeof big_reply - pos, "ok\n");
    radio_reset_single(big_reply, 0);
    check_cond(ytm_load_playlist(&m, "PL_BIG") == 1, "70-track reply succeeds");
    check_cond(m.count == YTM_MAX_ITEMS, "tracks capped at YTM_MAX_ITEMS");
    check_str(m.items[YTM_MAX_ITEMS - 1u].id, "v63", "last retained track is index 63");
}

static int keep_going(const struct rb_radio_job *job, void *ctx)
{
    check_cond(job->percent == 30 && job->left == 7, "progress numbers");
    ++*(int *)ctx;
    return 1;
}

static int stop_now(const struct rb_radio_job *job, void *ctx)
{
    (void)job;
    (void)ctx;
    return 0;
}

/* Test search and download wire formats and error reporting. */
static void test_model_search_and_download(void)
{
    static struct ytm_model m;
    static struct ytm_song song;
    struct ytm_item item;
    int looks = 0;

    ytm_init(&m);

    /* Empty query refused before trap */
    radio_reset_single("ok\n", 0);
    check_cond(ytm_search(&m, "") == 0, "empty query rejected");
    check_cond(g_radio_call_count == 0, "empty query makes no hypercall");

    /* Normal search */
    radio_reset_single("abc123\t3:30\tAround the World\tDaft Punk\tHomework\turl\nok\n", 0);
    check_cond(ytm_search(&m, "Daft Punk") == 1, "search ok");
    check_cond(g_radio_calls[0].op == RB_OP_YTM_SEARCH, "search op");
    check_str(g_radio_calls[0].req, "Daft Punk", "search query forwarded");
    check_cond(m.count == 1, "1 search result");
    check_str(m.items[0].title, "Around the World", "search title");

    /* A download is a job: started with id\ttitle\tartist, looked at until it
     * ends, and answered with the file's name and size. */
    item = m.items[0];
    radio_script_begin();
    radio_script_push(RB_OP_JOB_START, 0, "ok\t4\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "run\t30\t300\t1000\t100\t7\tDownloading\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "ok\tDaft Punk - Around the World.m4a\t70000\n");
    looks = 0;
    check_cond(ytm_download(&m, &item, &song, keep_going, &looks) == 1, "download done");
    check_str(g_radio_calls[0].req, "26\tabc123\tAround the World\tDaft Punk",
              "download wire format 26\\tid\\ttitle\\tartist");
    check_cond(looks == 1, "progress shown while it runs");
    check_str(song.name, "Daft Punk - Around the World.m4a", "file name");
    check_cond(song.bytes == 70000, "file size");
    check_str(m.notice, "", "no notice on success");

    /* The host's own reason, at the start and at the end. */
    radio_script_begin();
    radio_script_push(RB_OP_JOB_START, 0, "error\tToo much at once.\n");
    check_cond(ytm_download(&m, &item, &song, keep_going, &looks) == 1 - 1, "refused start");
    check_str(m.notice, "Too much at once.", "refused start detail");
    radio_script_begin();
    radio_script_push(RB_OP_JOB_START, 0, "ok\t5\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "error\tThis song can't be downloaded.\n");
    radio_script_push(RB_OP_JOB_STOP, 0, "ok\n");
    check_cond(ytm_download(&m, &item, &song, keep_going, &looks) == 0, "failed download");
    check_str(m.notice, "This song can't be downloaded.", "failed download detail");

    /* An Iridium from before jobs answers with nothing. */
    radio_script_begin();
    radio_script_push(RB_OP_JOB_START, RB_RADIO_FAILED, "");
    check_cond(ytm_download(&m, &item, &song, keep_going, &looks) == 0, "old Iridium");
    check_str(m.notice, "Update Iridium on your Y2, then try again.", "old Iridium detail");

    /* Menu ends the job and says nothing. */
    radio_script_begin();
    radio_script_push(RB_OP_JOB_START, 0, "ok\t6\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "run\t-1\t0\t0\t0\t-1\t\n");
    radio_script_push(RB_OP_JOB_STOP, 0, "ok\n");
    check_cond(ytm_download(&m, &item, &song, stop_now, NULL) == 0, "stopped");
    check_str(m.notice, "", "stopped without a notice");
}

/* -------------------------------------------------------------------------
 * End-to-end UI tests driving plugin_start(NULL)
 * ------------------------------------------------------------------------- */

/* Flow 1: Signed-out entry -> Auth screen -> Poll pending -> New code ->
 * Poll ok -> Main screen updates -> Cancel exits RB_PLUGIN_OK. */
static void test_ui_auth_flow(void)
{
    enum rb_plugin_status st;

    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t0\t\t\n");
    radio_script_push(RB_OP_YTM_AUTH_BEGIN, 0,
                      "code\tABCD-EFGH\thttps://www.google.com/device\t5\t1800\n");
    radio_script_push(RB_OP_YTM_AUTH_POLL, 0, "pending\n");
    radio_script_push(RB_OP_YTM_AUTH_BEGIN, 0, "code\tWXYZ-9999\t\t5\t1800\n");
    radio_script_push(RB_OP_YTM_AUTH_POLL, 0, "ok\tRyan\t@ryan\n");

    /* Main row 0 (Account) -> OK opens Sign in (starts on row 2: Check sign-in)
     * -> OK polls pending -> NEXT to row 3 (New code) -> OK gets new code
     * (resets to row 2) -> OK polls ok -> back on Main -> CANCEL exits. */
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_CANCEL);

    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_OK, "ui auth flow returns OK");
    check_cond(g_radio_script_pos == g_radio_script_len, "all auth radio ops consumed");

    /* Initial main draw shows signed-out rows */
    check_str(g_draws[0].title, "YouTube Music", "main title");
    check_cond(g_draws[0].icon == RB_ICON_AUDIO, "main icon");
    check_str(g_draws[0].rows[0], "Account: Sign in", "main row 0 signed out");
    check_str(g_draws[0].rows[1], "Liked Music (Sign in first)", "main row 1 signed out");
    check_str(g_draws[0].rows[2], "Playlists (Sign in first)", "main row 2 signed out");
    check_str(g_draws[0].rows[3], "Search", "main row 3");

    /* Sign-in initial draw */
    check_str(g_draws[1].title, "Sign in", "auth title");
    check_str(g_draws[1].rows[0], "Code: ABCD-EFGH", "auth code row");
    check_str(g_draws[1].rows[1], "Go to: https://www.google.com/device", "auth url row");
    check_str(g_draws[1].rows[2], "Check sign-in", "auth check row");
    check_str(g_draws[1].rows[3], "New code", "auth new code row");
    check_cond(g_draws[1].sel_pos == 2, "auth starts on Check sign-in");

    /* After pending poll, row 2 shows status notice */
    check_str(g_draws[2].rows[2], "Check sign-in (Waiting for sign-in)",
              "auth pending status shown");

    /* After New code with blank URL, shows new code and default google.com/device */
    check_str(g_draws[4].rows[0], "Code: WXYZ-9999", "new code rendered");
    check_str(g_draws[4].rows[1], "Go to: google.com/device", "default url rendered");

    /* Final main draw after sign-in reflects signed-in account */
    check_str(g_draws[g_draw_len - 1].rows[0], "Account: Ryan", "main updated to Ryan");
    check_str(g_draws[g_draw_len - 1].rows[1], "Liked Music", "liked unlocked");
    check_str(g_draws[g_draw_len - 1].rows[2], "Playlists", "playlists unlocked");
    check_cond(has_splash("Starting sign-in..."), "starting sign-in splash");
    check_cond(has_splash("Signed in as Ryan"), "signed in splash");
}

/* Flow 2: Signed-in -> Playlists -> Playlist tracks -> Download declined,
 * confirmed ok, confirmed error -> Back preserves Playlists -> Liked -> Search
 * via kbd_input -> Account do_menu refresh + sign out confirm -> Exit. */
static void test_ui_full_signed_in_flows(void)
{
    enum rb_plugin_status st;
    int i, saw_playlists_preserved = 0;

    ui_reset();
    radio_script_begin();
    /* 0: entry state */
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan\t@ryan\n");
    /* 1: load playlists */
    radio_script_push(RB_OP_YTM_PLAYLISTS, 0,
                      "PL_ROAD\t12 songs\tRoad Trip\nLM\t\tLiked Music\nok\n");
    /* 2: load PL_ROAD tracks */
    radio_script_push(RB_OP_YTM_PLAYLIST, 0,
                      "vid1\t3:59\tStarlight\tMuse\tBH&R\turl\n"
                      "vid2\t2:10\tSolo Instrumental\t\t\turl\nok\n");
    /* 3-6: download Starlight -> 70000 bytes, read in three parts, job ended */
    radio_script_push(RB_OP_JOB_START, 0, "ok\t1\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "run\t40\t400\t1000\t100\t6\tDownloading\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "ok\tMuse - Starlight.m4a\t70000\n");
    radio_script_push(RB_OP_JOB_STOP, 0, "ok\n");
    /* 7: download Solo Instrumental -> host error */
    radio_script_push(RB_OP_JOB_START, 0, "error\tYour Y2 is out of space.\n");
    /* 5: load Liked Music */
    radio_script_push(RB_OP_YTM_LIKED, 0,
                      "vid9\t4:10\tTime\tPink Floyd\tDSOTM\turl\nok\n");
    /* 6: search Daft Punk */
    radio_script_push(RB_OP_YTM_SEARCH, 0,
                      "vid7\t7:09\tAround the World\tDaft Punk\tHomework\turl\nok\n");
    /* download the search result: the drive is full after 40000 bytes */
    radio_script_push(RB_OP_JOB_START, 0, "ok\t2\n");
    radio_script_push(RB_OP_JOB_LOOK, 0, "ok\tDaft Punk - Around the World.m4a\t90000\n");
    radio_script_push(RB_OP_JOB_STOP, 0, "ok\n");
    /* 8: account menu refresh */
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan S\t@ryan\n");
    /* 9: logout */
    radio_script_push(RB_OP_YTM_LOGOUT, 0, "ok\n");

    /* Navigate Main: row 0 -> 1 -> 2 (Playlists), select OK */
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    /* Playlists: select row 0 (Road Trip) */
    push_action(RB_ACTION_STD_OK);
    /* Track list: select Starlight (NO), select Starlight (YES), NEXT -> Solo
     * Instrumental (YES -> error), CANCEL back to Playlists, CANCEL to Main */
    push_action(RB_ACTION_STD_OK);
    push_yesno_result(RB_YESNO_NO);
    push_action(RB_ACTION_STD_OK);
    push_yesno_result(RB_YESNO_YES);
    push_action(RB_ACTION_NONE);        /* while it downloads */
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_yesno_result(RB_YESNO_YES);
    push_action(RB_ACTION_STD_CANCEL);
    push_action(RB_ACTION_STD_CANCEL);

    /* Main (on row 2): PREV -> row 1 (Liked Music), OK -> CANCEL back to Main */
    push_action(RB_ACTION_STD_PREV);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_CANCEL);

    /* Main (on row 1): NEXT -> 2 -> NEXT -> 3 (Search): first kbd cancelled,
     * second kbd enters "Daft Punk", download track 0, CANCEL back to Main */
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_kbd(-1, NULL);
    push_action(RB_ACTION_STD_OK);
    push_kbd(0, "Daft Punk");
    push_action(RB_ACTION_STD_OK);
    push_yesno_result(RB_YESNO_YES);
    push_action(RB_ACTION_STD_CANCEL);

    /* Main (on row 3): NEXT wraps to row 0 (Account), OK -> do_menu:
     * 0 (refresh), 1 (sign out -> NO), 1 (sign out -> YES), then CANCEL Main */
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_menu_result(0);
    push_menu_result(1);
    push_yesno_result(RB_YESNO_NO);
    push_menu_result(1);
    push_yesno_result(RB_YESNO_YES);
    push_action(RB_ACTION_STD_CANCEL);

    g_drive_room = 75000;               /* enough for the first song only */
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_OK, "full signed-in flow returns OK");
    check_cond(g_radio_script_pos == g_radio_script_len, "all radio ops ran");

    /* Verify download requests and yes/no prompts */
    check_str(g_radio_calls[3].req, "26\tvid1\tStarlight\tMuse", "playlist track download req");
    check_str(g_radio_calls[6].req, "1\t0", "first part of the song");
    check_str(g_radio_calls[8].req, "1\t65536", "last part of the song");
    check_str(g_radio_calls[9].req, "1", "the job is ended");
    check_str(g_radio_calls[10].req, "26\tvid2\tSolo Instrumental\t", "no-artist download req");
    check_str(g_radio_calls[12].req, "Daft Punk", "search query req");
    check_str(g_radio_calls[13].req, "26\tvid7\tAround the World\tDaft Punk",
              "search track download req");

    check_str(g_yesno_log[0].line0, "Download Starlight?", "download prompt line 0");
    check_str(g_yesno_log[0].line1, "It goes to Music/YTMusic.", "download prompt line 1");
    check_str(g_yesno_log[4].line0, "Sign out of YouTube Music?", "sign out prompt");

    /* Verify splashes */
    check_cond(has_splash("Loading playlists..."), "loading playlists splash");
    check_cond(has_splash("40/100 Downloading: 6 s left"), "download progress");
    check_cond(has_splash("0/68 Adding to your iPod"), "saving progress");
    check_cond(has_splash("Starlight is in Music/YTMusic."), "download feedback splash");
    check_cond(has_splash("Your Y2 is out of space."), "download error detail splash");
    check_cond(has_splash("Loading Liked Music..."), "loading liked splash");
    check_cond(has_splash("Searching..."), "searching splash");
    check_cond(has_splash("There is not enough space for this song."), "drive full splash");
    check_str(g_removed, "/Music/YTMusic/Daft Punk - Around the World.m4a",
              "a song that is not whole is removed");
    check_cond(has_splash("Signed out"), "signed out splash");

    /* Verify account do_menu items before and after refresh */
    check_cond(g_menu_log_len == 3, "account do_menu opened 3 times");
    check_str(g_menu_log[0].items[0], "Signed in: Ryan", "menu 0 header");
    check_str(g_menu_log[0].items[1], "Sign out", "menu 0 sign out");
    check_str(g_menu_log[0].items[2], "Back", "menu 0 back");
    check_str(g_menu_log[1].items[0], "Signed in: Ryan S", "menu 1 refreshed header");

    /* Verify Playlists screen still showed playlists after returning from Track List */
    for (i = 1; i < g_draw_len; i++) {
        if (strcmp(g_draws[i].title, "Playlists") == 0 &&
            strcmp(g_draws[i - 1].title, "Road Trip") == 0 &&
            strcmp(g_draws[i].rows[0], "Road Trip (12 songs)") == 0 &&
            strcmp(g_draws[i].rows[1], "Liked Music") == 0) {
            saw_playlists_preserved = 1;
            break;
        }
    }
    check_cond(saw_playlists_preserved, "playlists list preserved on Back from tracks");
}

/* Flow 3: Verify USB and Poweroff system events unwind cleanly from synclist,
 * do_menu, and gui_syncyesno_run without performing aborted mutations. */
static void test_ui_system_events(void)
{
    enum rb_plugin_status st;

    /* 1. USB attach on main synclist */
    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t0\t\t\n");
    push_action((int)RB_SYS_USB_CONNECTED);
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_USB_CONNECTED, "USB event in main synclist");

    /* 2. Poweroff inside nested track list */
    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan\t@ryan\n");
    radio_script_push(RB_OP_YTM_LIKED, 0, "v1\t3:00\tSong\tArtist\t\t\nok\n");
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_action((int)RB_SYS_POWEROFF);
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_POWEROFF, "Poweroff unwinds nested track list");

    /* 3. RB_MENU_ATTACHED_USB from Account do_menu */
    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan\t@ryan\n");
    push_action(RB_ACTION_STD_OK);
    push_menu_result(RB_MENU_ATTACHED_USB);
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_USB_CONNECTED, "USB event in do_menu");

    /* 4. RB_YESNO_USB during download confirmation makes no download call */
    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan\t@ryan\n");
    radio_script_push(RB_OP_YTM_LIKED, 0, "v1\t3:00\tSong\tArtist\t\t\nok\n");
    push_action(RB_ACTION_STD_NEXT);
    push_action(RB_ACTION_STD_OK);
    push_action(RB_ACTION_STD_OK);
    push_yesno_result(RB_YESNO_USB);
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_USB_CONNECTED, "USB event in download yes/no");
    check_cond(g_radio_call_count == 2, "no download op after RB_YESNO_USB");

    /* 5. RB_YESNO_USB during logout confirmation makes no logout call */
    ui_reset();
    radio_script_begin();
    radio_script_push(RB_OP_YTM_STATE, 0, "signed_in\t1\tRyan\t@ryan\n");
    push_action(RB_ACTION_STD_OK);
    push_menu_result(1);
    push_yesno_result(RB_YESNO_USB);
    st = plugin_start(NULL);
    check_cond(st == RB_PLUGIN_USB_CONNECTED, "USB event in logout yes/no");
    check_cond(g_radio_call_count == 1, "no logout op after RB_YESNO_USB");
}

int main(void)
{
    test_model_auth_state();
    test_model_auth_flow();
    test_model_lists_and_large_reply();
    test_model_search_and_download();
    test_ui_auth_flow();
    test_ui_full_signed_in_flows();
    test_ui_system_events();

    if (g_failures) {
        fprintf(stderr, "test_youtube_music: %d failure(s) out of %d checks\n",
                g_failures, g_checks);
        return 1;
    }
    printf("test_youtube_music: PASS (%d checks)\n", g_checks);
    return 0;
}
