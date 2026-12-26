/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Report a Bug: Plugins > Applications. Shows a QR code for the issue tracker
 * with the short address and the Rockbox version below it; Center or the wheel
 * turns to a second page with the Discord invite code. Menu leaves. Nothing is
 * sent from the player and no Linux call is made. The codes are drawn in the
 * theme's foreground and background colours and its font, so the page follows
 * the owner's Rockbox theme. */

#include "rb_api.h"
#include "report_bug_qr.h"

#define SCREEN_WIDTH 320
#define MODULE REPORT_BUG_QR_MODULE_PIXELS
#define QR_TOP 28

static int page; /* 0: the issue tracker, 1: Discord */

static void append(char *dst, int cap, const char *src)
{
    int n = 0;

    while (dst[n])
        n++;
    while (src && *src && n + 1 < cap)
        dst[n++] = *src++;
    dst[n] = 0;
}

static void draw_page(void)
{
    const int width = page ? REPORT_BUG_QR_DISCORD_WIDTH : REPORT_BUG_QR_ISSUE_WIDTH;
    const unsigned char *modules = page ? report_bug_qr_discord : report_bug_qr_issue;
    const char *title = "Report a Bug";
    const char *address = page ? "discord.gg/zHrT2zrcek" : "github.com/ryan-specter/y2linux-vpod/issues";
    unsigned fg = rb->lcd_get_foreground(), bg = rb->lcd_get_background();
    int card = width * MODULE, x0 = (SCREEN_WIDTH - card) / 2;
    int y = QR_TOP, r, c, tw = 0, th = 0;
    char line[80];

    rb->lcd_clear_display();
    rb->lcd_getstringsize((const unsigned char *)title, &tw, &th);
    rb->lcd_putsxy((SCREEN_WIDTH - tw) / 2, 4, (const unsigned char *)title);

    /* The QR card in the theme's background colour, modules in its foreground. */
    rb->lcd_set_foreground(bg);
    rb->lcd_fillrect(x0 - 2, y - 2, card + 4, card + 4);
    rb->lcd_set_foreground(fg);
    for (r = 0; r < width; r++)
        for (c = 0; c < width; c++)
            if (modules[r * width + c])
                rb->lcd_fillrect(x0 + c * MODULE, y + r * MODULE, MODULE, MODULE);

    y += card + 8;
    rb->lcd_getstringsize((const unsigned char *)address, &tw, &th);
    rb->lcd_putsxy((SCREEN_WIDTH - tw) / 2, y, (const unsigned char *)address);
    line[0] = 0;
    append(line, (int)sizeof line, "Rockbox ");
    append(line, (int)sizeof line, rb->rbversion ? rb->rbversion : "");
    rb->lcd_getstringsize((const unsigned char *)line, &tw, &th);
    rb->lcd_putsxy((SCREEN_WIDTH - tw) / 2, y + th + 4, (const unsigned char *)line);
    rb->lcd_update();

    rb->lcd_set_foreground(fg);
    rb->lcd_set_background(bg);
}

enum rb_plugin_status plugin_start(const void *parameter)
{
    (void)parameter;
    page = 0;
    draw_page();

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_STD, RB_TIMEOUT_BLOCK);
        int next = page;

        if (action == RB_ACTION_STD_CANCEL || action == RB_ACTION_STD_MENU)
            return RB_PLUGIN_OK;
        if (action == RB_ACTION_STD_OK)
            next = !page;
        else if (action == RB_ACTION_STD_PREV || action == RB_ACTION_STD_PREVREPEAT)
            next = 0;
        else if (action == RB_ACTION_STD_NEXT || action == RB_ACTION_STD_NEXTREPEAT)
            next = 1;
        else if (action == RB_ACTION_REDRAW) {
            draw_page();
            continue;
        } else {
            enum rb_plugin_status status = rb_check_sys_event(action);
            if (status != RB_PLUGIN_OK)
                return status;
            continue;
        }
        if (next != page) {
            page = next;
            draw_page();
        }
    }
}
