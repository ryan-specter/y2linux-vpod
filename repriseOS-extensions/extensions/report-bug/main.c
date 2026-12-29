/* SPDX-License-Identifier: GPL-3.0-only */

/* Report a Bug: Settings > Report a Bug opens two pages under the iPod's silver
 * title bar. The first shows a QR code for the issue tracker with the short
 * address and the firmware's name and version below it; Center or the wheel
 * turns to a second page with the Discord invite code. Menu leaves. Nothing is
 * sent from the player and no Linux call is made, so the page also works on an
 * iPod Classic running its own firmware. */

#include "ipod_page.h"
#include "qr_data.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

#define T(key) rv_text(self, RV_TEXT(key))
#define MODULE REPORT_BUG_QR_MODULE_PIXELS

static rv_extension_handle self;
static uint8_t page; /* 0: the issue tracker, 1: Discord */

static void fill(int x, int y, int w, int h, rv_color color)
{
    const struct rv_rect r = {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h};

    rv_gfx_fill(&r, color);
}

/* A grid of `width` modules, its 4-module quiet zone already white, on a white
 * card. Black and white stay fixed so a phone can read the code in any theme. */
static void draw_code(int canvas_w, int y, int width, const unsigned char *modules)
{
    const rv_color black = 0xff000000u, white = 0xffffffffu;
    int card = width * MODULE, x0 = (canvas_w - card) / 2, r, c;

    fill(x0 - 3, y - 3, card + 6, card + 6, white);
    for (r = 0; r < width; r++)
        for (c = 0; c < width; c++)
            if (modules[r * width + c])
                fill(x0 + c * MODULE, y + r * MODULE, MODULE, MODULE, black);
}

static void centred(int canvas_w, int y, int h, rv_color color, const char *text)
{
    const struct rv_rect r = {0, (int16_t)y, (int16_t)canvas_w, (int16_t)h};

    rv_gfx_text_in(&r, RV_FONT_TEXT, color, text, RV_ALIGN_CENTER);
}

static void draw(const struct rv_context *ctx, int width, int height)
{
    const rv_color text = rv_gfx_color(RV_COLOR_TEXT), dim = rv_gfx_color(RV_COLOR_DIM);
    int lh = rv_gfx_line_height(RV_FONT_TEXT);
    int code_w = (page ? REPORT_BUG_QR_DISCORD_WIDTH : REPORT_BUG_QR_ISSUE_WIDTH);
    int card = code_w * MODULE;
    int y;

    (void)ctx;
    if (lh <= 0)
        lh = 14;
    y = (height - (card + 3 * lh + 12)) / 2;
    if (y < 4)
        y = 4;
    if (page)
        draw_code(width, y, code_w, report_bug_qr_discord);
    else
        draw_code(width, y, code_w, report_bug_qr_issue);
    y += card + 8;
    centred(width, y, lh, text, page ? T(discord_address) : T(issues_address));
    y += lh + 2;
    centred(width, y, lh, dim, T(firmware_name));
    y += lh + 2;
    centred(width, y, lh, dim, T(firmware_os));
}

static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    uint8_t next = page;

    (void)ctx;
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_MENU)
        return 0; /* the core closes the page */
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_CENTER)
        next = !page;
    else if (in->kind == RV_INPUT_WHEEL && in->delta > 0)
        next = 1;
    else if (in->kind == RV_INPUT_WHEEL && in->delta < 0)
        next = 0;
    if (next != page) {
        page = next;
        rv_ui_invalidate(self, NULL);
    }
    return 1;
}

static void opened(const struct rv_context *ctx)
{
    (void)ctx;
    page = 0;
}

static void open_page(const struct rv_context *ctx)
{
    (void)ctx;
    page = 0;
    page_push(self, "report-bug");
}

static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("report-bug", RV_TEXT(report_bug), draw, input, .opened = opened),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL,
                  RV_ROW_ACTION(RV_TEXT(report_bug), open_page),
                  .pane = RV_PANE(.caption = RV_TEXT(pane_caption), .bitmap = RV_BITMAP("report-bug"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return &extension;
}
