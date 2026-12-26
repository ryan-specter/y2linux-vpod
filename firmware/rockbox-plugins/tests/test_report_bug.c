/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host check: Report a Bug draws the issue QR code with its address and
 * "Rockbox <version>" first, turns to Discord with Next, Center or the wheel,
 * stops at both ends, leaves on Menu, and draws its modules in the theme's
 * foreground on the theme's background. */

#include "rb_api.h"
#include "report_bug_qr.h"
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

const struct rb_plugin_api *rb;

/* What the plugin drew. */
static unsigned cur_fg = 0x00112233u, cur_bg = 0x00445566u;
static unsigned fg_seen, bg_seen;
static int bg_rects, fg_rects;
static char texts[8][80];
static int text_count;

static void mock_clear(void) { text_count = 0; bg_rects = fg_rects = 0; }
static void mock_update(void) {}

static int mock_getstringsize(const unsigned char *s, int *w, int *h)
{
    *w = (int)strlen((const char *)s) * 6;
    *h = 8;
    return 0;
}

static void mock_putsxy(int x, int y, const unsigned char *s)
{
    (void)x;
    (void)y;
    if (text_count < 8) {
        strncpy(texts[text_count], (const char *)s, sizeof texts[0] - 1);
        texts[text_count][sizeof texts[0] - 1] = 0;
        text_count++;
    }
}

static void mock_fillrect(int x, int y, int w, int h)
{
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    /* The card is drawn with the foreground set to the background colour; the
     * modules are drawn with the theme's foreground. */
    if (cur_fg == cur_bg)
        bg_rects++;
    else
        fg_rects++;
}

static void mock_set_fg(unsigned c) { fg_seen = c; cur_fg = c; }
static unsigned mock_get_fg(void) { return cur_fg; }
static void mock_set_bg(unsigned c) { bg_seen = c; cur_bg = c; }
static unsigned mock_get_bg(void) { return cur_bg; }

static long mock_default_event_handler(long event) { (void)event; return 0; }

static const int actions[] = {
    RB_ACTION_STD_NEXT, RB_ACTION_STD_NEXT, /* to Discord, then stay */
    RB_ACTION_STD_OK,                       /* back to the issue tracker */
    RB_ACTION_STD_PREV,                     /* stays at the first page */
    RB_ACTION_STD_OK,                       /* Discord again */
    RB_ACTION_STD_PREV,                     /* the issue tracker */
    RB_ACTION_STD_MENU,                     /* Menu leaves (CONTEXT_STD: BUTTON_MENU) */
};
static unsigned action_at;

static int mock_get_action(int context, int timeout)
{
    (void)context;
    (void)timeout;
    if (action_at >= (int)(sizeof actions / sizeof actions[0]))
        return RB_ACTION_STD_CANCEL;
    return actions[action_at++];
}

static int ones(const unsigned char *g, int w)
{
    int n = 0;
    for (int i = 0; i < w * w; i++)
        n += g[i] != 0;
    return n;
}

static int has_text(const char *s)
{
    for (int i = 0; i < text_count; i++)
        if (!strcmp(texts[i], s))
            return 1;
    return 0;
}

const struct rb_plugin_api api = {
    .rbversion = "4.0",
    .lcd_update = mock_update,
    .lcd_clear_display = mock_clear,
    .lcd_getstringsize = mock_getstringsize,
    .lcd_putsxy = mock_putsxy,
    .lcd_fillrect = mock_fillrect,
    .lcd_set_foreground = mock_set_fg,
    .lcd_get_foreground = mock_get_fg,
    .lcd_set_background = mock_set_bg,
    .lcd_get_background = mock_get_bg,
    .default_event_handler = mock_default_event_handler,
    .get_action = mock_get_action,
};

#include "../report_bug.c"

static void expect_page(int discord, const char *tag)
{
    const unsigned char *g = discord ? report_bug_qr_discord : report_bug_qr_issue;
    int w = discord ? REPORT_BUG_QR_DISCORD_WIDTH : REPORT_BUG_QR_ISSUE_WIDTH;
    char name[80];

    snprintf(name, sizeof name, "%s: draw count", tag);
    check(fg_rects == ones(g, w), name);
    snprintf(name, sizeof name, "%s: one card", tag);
    check(bg_rects == 1, name);
    snprintf(name, sizeof name, "%s: title", tag);
    check(has_text("Report a Bug"), name);
    snprintf(name, sizeof name, "%s: short address", tag);
    check(has_text(discord ? "discord.gg/zHrT2zrcek"
                           : "github.com/ryan-specter/y2linux-vpod/issues"), name);
    snprintf(name, sizeof name, "%s: firmware", tag);
    check(has_text("Rockbox 4.0"), name);
}

int main(void)
{
    enum rb_plugin_status status;
    int starts[16], count = 0;

    rb = &api;
    cur_fg = 0x00112233u;
    cur_bg = 0x00445566u;

    /* Take a picture after every action: draw_page overwrites the text list. */
    status = plugin_start(NULL);
    check(status == RB_PLUGIN_OK, "Menu leaves the plugin");
    check(action_at == sizeof actions / sizeof actions[0], "every action was read");
    action_at = sizeof actions / sizeof actions[0]; /* mock then gives CANCEL */
    status = plugin_start(NULL);
    check(status == RB_PLUGIN_OK, "Cancel (Left) also leaves the plugin");

    /* Replay the actions one at a time and look after each draw. */
    action_at = 0;
    rb = &api;
    page = 0;
    draw_page();
    expect_page(0, "open");
    check(fg_seen == cur_fg && bg_seen == cur_bg, "theme foreground and background restored");
    for (int i = 0; i < (int)(sizeof actions / sizeof actions[0]) - 1; i++) {
        int action = actions[i];
        int next = page;
        if (action == RB_ACTION_STD_OK)
            next = !page;
        else if (action == RB_ACTION_STD_PREV || action == RB_ACTION_STD_PREVREPEAT)
            next = 0;
        else if (action == RB_ACTION_STD_NEXT || action == RB_ACTION_STD_NEXTREPEAT)
            next = 1;
        if (next != page) {
            page = next;
            draw_page();
        }
        if (i == 0)
            expect_page(1, "Next - Discord");
        if (i == 1)
            expect_page(1, "Next at the end stays");
        if (i == 2)
            expect_page(0, "Center - issue tracker");
        if (i == 3)
            expect_page(0, "Previous at the start stays");
        if (i == 4)
            expect_page(1, "Center - Discord");
        if (i == 5)
            expect_page(0, "Previous - issue tracker");
    }
    (void)starts;
    (void)count;

    if (fail_count) {
        fprintf(stderr, "test_report_bug: %d failed\n", fail_count);
        return 1;
    }
    puts("test_report_bug: ok");
    return 0;
}
