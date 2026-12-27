/* SPDX-License-Identifier: GPL-3.0-only */

/* Iridium Credits + Help: one Settings row after About, opening an About-style
 * three-page screen. Page one is Get Help with the Discord QR code, page two
 * is Report Issues with the issue tracker QR code, and page three is the
 * scrollable credits text. The wheel moves between pages, or scrolls the
 * credits; Center moves to the next page; Menu leaves. Nothing is sent from
 * the player and no Y2 call is made, so it works on a real iPod Classic. */

#include "ipod_page.h"
#include "qr_data.h"
#include "data.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

#define T(key) rv_text(self, RV_TEXT(key))
#define MODULE REPORT_BUG_QR_MODULE_PIXELS

#define LEFT 10
#define TOP 32
#define CREDIT_LINES 112
#define CREDIT_COLS 64

static rv_extension_handle self;
static uint8_t page;          /* 0: Get Help, 1: Report Issues, 2: Credits */
static int scroll;            /* first credit line shown */
static int wrapped_width;     /* width the lines were wrapped for, 0: not yet */
static int line_count;

/* The credits text, one NUL-terminated line per row, with blank rows between
 * paragraphs. Kept in static storage because extension stacks are small. */
static char raw[4096];
static char lines[CREDIT_LINES][CREDIT_COLS];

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

static int copy_text(char *dst, int at, int capacity, const char *src)
{
    while (src && *src && at + 1 < capacity)
        dst[at++] = *src++;
    dst[at] = 0;
    return at;
}

/* Join the nine translated credit paragraphs with a blank line between each. */
static void build_raw(void)
{
    int at = 0;

    for (unsigned i = 0; i < sizeof credits_paragraphs / sizeof credits_paragraphs[0]; i++) {
        if (i && at + 2 < (int)sizeof raw)
            raw[at++] = '\n', raw[at++] = '\n';
        at = copy_text(raw, at, (int)sizeof raw, rv_text(self, credits_paragraphs[i]));
    }
    raw[at] = 0;
}

static void add_line(const char *s)
{
    if (line_count >= CREDIT_LINES)
        return;
    copy_text(lines[line_count++], 0, CREDIT_COLS, s);
}

/* Wrap the raw credits text into lines for `width` pixels. */
static void wrap_lines(int width)
{
    const char *p = raw;
    char cur[CREDIT_COLS];
    int used = 0;

    if (wrapped_width == width)
        return;
    wrapped_width = width;
    line_count = 0;
    if (!raw[0])
        build_raw();
    while (*p && line_count < CREDIT_LINES) {
        if (*p == '\n') {
            if (used) {
                cur[used] = 0;
                add_line(cur);
                used = 0;
            }
            while (*p == '\n')
                p++;
            if (*p)
                add_line("");
            continue;
        }
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        char word[CREDIT_COLS];
        int wn = 0;
        while (*p && *p != ' ' && *p != '\n' && wn < CREDIT_COLS - 2)
            word[wn++] = *p++;
        word[wn] = 0;
        if (!used) {
            for (int i = 0; i < wn; i++)
                cur[i] = word[i];
            used = wn;
        } else {
            char trial[CREDIT_COLS * 2];
            int n = copy_text(trial, 0, (int)sizeof trial, cur);
            if (n + 1 + wn < (int)sizeof trial) {
                trial[n++] = ' ';
                copy_text(trial, n, (int)sizeof trial, word);
            }
            if (rv_gfx_measure(RV_FONT_TEXT, trial) > width) {
                cur[used] = 0;
                add_line(cur);
                for (int i = 0; i < wn; i++)
                    cur[i] = word[i];
                used = wn;
            } else {
                cur[used++] = ' ';
                for (int i = 0; i < wn; i++)
                    cur[used++] = word[i];
            }
        }
    }
    if (used) {
        cur[used] = 0;
        add_line(cur);
    }
}

static const char *page_title(const struct rv_context *ctx)
{
    (void)ctx;
    if (page == 0)
        return T(get_help);
    if (page == 1)
        return T(report_issues);
    return T(credits);
}

static void draw_credits(int width, int height)
{
    rv_color bg = rv_gfx_color(RV_COLOR_BACKGROUND);
    rv_color ink = rv_gfx_color(RV_COLOR_PARAGRAPH);
    int lh = rv_gfx_line_height(RV_FONT_TEXT);
    int row_h, top = TOP, bottom = height - 4, rows, y;

    fill(0, 28, width, height - 28, bg);
    if (lh <= 0)
        lh = 14;
    row_h = lh + 1;
    wrap_lines(width - 2 * LEFT);
    rows = (bottom - top) / row_h;
    if (rows < 1)
        rows = 1;
    int max_scroll = line_count > rows ? line_count - rows : 0;
    if (scroll > max_scroll)
        scroll = max_scroll;
    if (scroll < 0)
        scroll = 0;
    y = top;
    for (int i = 0; i < rows && scroll + i < line_count; i++, y += row_h)
        if (lines[scroll + i][0])
            rv_gfx_text(LEFT, y, RV_FONT_TEXT, ink, lines[scroll + i]);
}

static void draw(const struct rv_context *ctx, int width, int height)
{
    rv_color text = rv_gfx_color(RV_COLOR_TEXT), dim = rv_gfx_color(RV_COLOR_DIM);
    int lh = rv_gfx_line_height(RV_FONT_TEXT);
    int code_w, card, y;

    (void)ctx;
    if (page == 2) {
        draw_credits(width, height);
        return;
    }
    fill(0, 28, width, height - 28, rv_gfx_color(RV_COLOR_BACKGROUND));
    if (lh <= 0)
        lh = 14;
    code_w = page ? REPORT_BUG_QR_ISSUE_WIDTH : REPORT_BUG_QR_DISCORD_WIDTH;
    card = code_w * MODULE;
    y = (height - (card + 3 * lh + 12)) / 2 + 10;
    if (y < 38)
        y = 38;
    if (page)
        draw_code(width, y, code_w, report_bug_qr_issue);
    else
        draw_code(width, y, code_w, report_bug_qr_discord);
    y += card + 8;
    centred(width, y, lh, text, page ? T(issues_address) : T(help_address));
    y += lh + 2;
    centred(width, y, lh, dim, T(firmware_name));
    y += lh + 2;
    centred(width, y, lh, dim, T(firmware_os));
}

static void set_page(int next)
{
    if (next == page)
        return;
    page = (uint8_t)next;
    scroll = 0;
    rv_ui_invalidate(self, NULL);
    page_retitle();
}

static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    (void)ctx;
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_MENU)
        return 0; /* the core closes the page */
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_CENTER) {
        set_page((page + 1) % 3);
        return 1;
    }
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_NEXT) {
        set_page((page + 1) % 3);
        return 1;
    }
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_PREVIOUS) {
        set_page((page + 2) % 3);
        return 1;
    }
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_PLAY) {
        set_page((page + 1) % 3);
        return 1;
    }
    if (in->kind == RV_INPUT_WHEEL) {
        int steps = page_steps(in);
        if (page == 2) {
            int before = scroll;
            scroll += steps;
            rv_ui_invalidate(self, NULL);
            if (scroll == before)
                scroll = before;
        } else {
            set_page((page + (steps > 0 ? 1 : 2)) % 3);
        }
        return 1;
    }
    return 1;
}

static void opened(const struct rv_context *ctx)
{
    (void)ctx;
    page = 0;
    scroll = 0;
    wrapped_width = 0;
    line_count = 0;
    build_raw();
}

static void open_page(const struct rv_context *ctx)
{
    (void)ctx;
    page = 0;
    page_push(self, "credits-help");
}

static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("credits-help", RV_TEXT(iridium_credits_help), draw, input,
                     .title_text = page_title, .opened = opened),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_ABOUT,
                  RV_ROW_ACTION(RV_TEXT(iridium_credits_help), open_page),
                  .pane = RV_PANE(.caption = RV_TEXT(pane_caption))),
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
