/* SPDX-License-Identifier: GPL-3.0-only */

/* Help & Credits: one Settings row after About, opening a native About-style
 * screen with three pages. Page one is Get Help with the Discord QR code,
 * page two is Report Issues with the issue tracker QR code, and page three is
 * the scrollable credits and donors text. Next and Previous slide between
 * pages as stock About slides; the wheel scrolls only the credits page and
 * never changes pages. Center and Play also go to the next page. Menu leaves.
 * All text is white, as every label on the About background is; the band is
 * at the stock About position (RV_GFX_ABOUT_TOP_Y) and the page dots are at
 * the stock About rows, with the code, address, hint and dots each in their
 * own rows inside the body under the band. The QR modules are 2 px so the
 * code, its address, the hint and the dots all fit there without touching.
 * Nothing is sent from the player and no Y2 call is made, so it works on a
 * real iPod Classic. */

#include "ipod_page.h"
#include "qr_data.h"
#include "data.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

#define T(key) rv_text(self, RV_TEXT(key))
/* The 3 px codes of the Report a Bug pages do not fit between the stock band
 * (screen rows 61..100) and the stock page dots (screen row 220) together
 * with an address line, the hint and the dots: 2 px modules do. */
#define MODULE 2
#define QR_BORDER 3

#define LEFT 10
#define BAND_TOP RV_GFX_ABOUT_TOP_Y
#define BAND_HEIGHT 39
#define BODY_TOP (BAND_TOP + BAND_HEIGHT + 3) /* 3 px under the band */
#define DOTS_GAP 20                           /* stock dots at screen y 220 */
#define CREDIT_LINES 112
#define CREDIT_COLS 80
#define SLIDE_FRAMES 8
#define SLIDE_TICK_MS 31

/* The glibc ARM toolchain's libgcc calls raise on a 64-bit divide by zero;
 * the SDK's rv_libc may not define it yet. A weak stub lets the SDK's own win. */
__attribute__((weak)) int raise(int signal_number)
{
    (void)signal_number;
    return 0;
}

static rv_extension_handle self;
static uint8_t page;          /* 0: Get Help, 1: Report Issues, 2: Credits */
static uint8_t slide_from;    /* page shown before the current slide */
static int8_t slide_dir;      /* +1: next page enters from the right, -1: left */
static int slide_frame = SLIDE_FRAMES;
static struct rv_timer *slide_timer;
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

/* A grid of `width` modules, its 4-module quiet zone already white, on its
 * white square, whose top edge is at `top`. Returns the square's height.
 * Black and white stay fixed so a phone can read the code in any theme. */
static int draw_code(int canvas_w, int xoff, int top, int width, const unsigned char *modules)
{
    const rv_color black = 0xff000000u, white = 0xffffffffu;
    int grid = width * MODULE, card = grid + 2 * QR_BORDER;
    int x0 = (canvas_w - grid) / 2 + xoff, r, c;

    fill(x0 - QR_BORDER, top, card, card, white);
    for (r = 0; r < width; r++)
        for (c = 0; c < width; c++)
            if (modules[r * width + c])
                fill(x0 + c * MODULE, top + QR_BORDER + r * MODULE, MODULE, MODULE, black);
    return card;
}

static void centred(int canvas_w, int xoff, int y, int h, rv_color color, const char *text)
{
    const struct rv_rect r = {(int16_t)xoff, (int16_t)y, (int16_t)canvas_w, (int16_t)h};

    rv_gfx_text_in(&r, RV_FONT_TEXT, color, text, RV_ALIGN_CENTER);
}

static int copy_text(char *dst, int at, int capacity, const char *src)
{
    while (src && *src && at + 1 < capacity)
        dst[at++] = *src++;
    dst[at] = 0;
    return at;
}

/* Join the translated credit paragraphs with a blank line between each. */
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

/* Wrap the raw credits text into lines for `width` pixels. `cur` is kept
 * NUL-terminated: the trial line copies it with copy_text. */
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
            cur[used] = 0;
        } else {
            char trial[CREDIT_COLS * 2];
            int n = copy_text(trial, 0, (int)sizeof trial, cur);
            if (n + 1 + wn < (int)sizeof trial) {
                trial[n++] = ' ';
                copy_text(trial, n, (int)sizeof trial, word);
            }
            if (rv_gfx_measure(RV_FONT_TEXT, trial) > width || used + 1 + wn >= CREDIT_COLS) {
                cur[used] = 0;
                add_line(cur);
                for (int i = 0; i < wn; i++)
                    cur[i] = word[i];
                used = wn;
                cur[used] = 0;
            } else {
                cur[used++] = ' ';
                for (int i = 0; i < wn; i++)
                    cur[used++] = word[i];
                cur[used] = 0;
            }
        }
    }
    if (used) {
        cur[used] = 0;
        add_line(cur);
    }
}

static const char *page_name(int which)
{
    if (which == 0)
        return T(get_help);
    if (which == 1)
        return T(report_issues);
    return T(credits);
}

static const char *page_of(int which)
{
    if (which == 0)
        return "1 of 3";
    if (which == 1)
        return "2 of 3";
    return "3 of 3";
}

/* The page content below the About band, shifted by `xoff` during a slide.
 * `height` is the canvas height below the 20 px title bar (220), so the stock
 * About band is at y 41..80 and the stock page dots at y 200..205. */
static void draw_body(int width, int height, int which, int xoff)
{
    /* White, as every text on the About background is. */
    rv_color text = rv_gfx_stock_text(0xffffffffu);
    int lh = rv_gfx_line_height(RV_FONT_TEXT);
    int top = BODY_TOP, bottom = height - DOTS_GAP - 3;

    if (lh <= 0)
        lh = 14;
    if (which == 2) {
        int row_h = lh + 2, rows, y;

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
                rv_gfx_text(LEFT + xoff, y, RV_FONT_TEXT, text, lines[scroll + i]);
        return;
    }

    int code_w = which ? REPORT_BUG_QR_ISSUE_WIDTH : REPORT_BUG_QR_DISCORD_WIDTH;
    int card = code_w * MODULE + 2 * QR_BORDER;
    int area = bottom - top;
    int gap = 3, lgap = 2, show_hint = 1;
    int total = card + gap + lh + lgap + lh;

    if (total > area) {                 /* tight: close the gaps before losing a line */
        gap = 1;
        lgap = 1;
        total = card + gap + lh + lgap + lh;
    }
    if (total > area) {                 /* a larger font: keep the code and address */
        show_hint = 0;
        gap = 3;
        total = card + gap + lh;
    }
    int y = top + (area - total) / 2;
    if (which)
        draw_code(width, xoff, y, code_w, report_bug_qr_issue);
    else
        draw_code(width, xoff, y, code_w, report_bug_qr_discord);
    y += card + gap;
    centred(width, xoff, y, lh, text, which ? T(issues_address) : T(help_address));
    if (show_hint)
        centred(width, xoff, y + lh + lgap, lh, text, T(more_pages));
}

/* Three 6 x 6 page dots at the stock About position and spacing: screen rows
 * 220..225, 13 px apart, centred. The current page is white; the others are
 * the stock 50 % black. */
static void draw_dots(int width, int height)
{
    int x = width / 2 - (3 * 13 - 7) / 2, y = height - DOTS_GAP;
    rv_color on = rv_gfx_stock_text(0xffffffffu);
    const rv_color off = 0x80000000u;

    for (int i = 0; i < 3; i++, x += 13) {
        rv_color color = i == page ? on : off;
        fill(x + 1, y, 4, 1, color);
        fill(x, y + 1, 6, 4, color);
        fill(x + 1, y + 5, 4, 1, color);
    }
}

/* Horizontal slide offset in the range 0..width (quadratic ease-out, the same
 * 8-step About curve the stock page slide uses). */
static int slide_offset(int width)
{
    int f = slide_frame;

    if (f >= SLIDE_FRAMES)
        return width;
    if (f < 0)
        f = 0;
    int t = f * 256 / SLIDE_FRAMES;
    int ease = t * (512 - t) / 256;
    return width * ease / 256;
}

static void slide_tick(void *arg)
{
    (void)arg;
    if (slide_frame < SLIDE_FRAMES)
        slide_frame++;
    if (slide_frame >= SLIDE_FRAMES)
        rv_timer_cancel(self, &slide_timer);
    rv_ui_invalidate(self, NULL);
}

static void draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    rv_gfx_about_top(BAND_TOP, width, page_name(page), page_of(page), NULL);
    if (slide_timer && slide_frame < SLIDE_FRAMES) {
        int offset = slide_offset(width);
        draw_body(width, height, slide_from, -slide_dir * offset);
        draw_body(width, height, page, slide_dir * (width - offset));
    } else {
        draw_body(width, height, page, 0);
    }
    draw_dots(width, height);
}

static void start_slide(int next, int dir)
{
    if (slide_timer && slide_frame < SLIDE_FRAMES) {
        rv_timer_cancel(self, &slide_timer);
        slide_frame = SLIDE_FRAMES;
    }
    slide_from = page;
    slide_dir = (int8_t)dir;
    page = (uint8_t)next;
    scroll = 0;
    slide_frame = 0;
    slide_timer = rv_timer_start(self, SLIDE_TICK_MS, 1, slide_tick, NULL);
    if (!slide_timer)
        slide_frame = SLIDE_FRAMES;
    rv_ui_invalidate(self, NULL);
}

static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    (void)ctx;
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_MENU) {
        rv_timer_cancel(self, &slide_timer);
        slide_frame = SLIDE_FRAMES;
        return 0; /* the core closes the page */
    }
    if (slide_timer && slide_frame < SLIDE_FRAMES)
        return 1; /* a slide is running; let it finish */
    if (in->kind == RV_INPUT_PRESS &&
        (in->button == RV_BUTTON_NEXT || in->button == RV_BUTTON_CENTER ||
         in->button == RV_BUTTON_PLAY)) {
        start_slide((page + 1) % 3, 1);
        return 1;
    }
    if (in->kind == RV_INPUT_PRESS && in->button == RV_BUTTON_PREVIOUS) {
        start_slide((page + 2) % 3, -1);
        return 1;
    }
    if (in->kind == RV_INPUT_WHEEL && page == 2) {
        int steps = page_steps(in);
        if (steps) {
            scroll += steps;
            rv_ui_invalidate(self, NULL);
        }
        return 1;
    }
    return 1;
}

static void opened(const struct rv_context *ctx)
{
    (void)ctx;
    rv_timer_cancel(self, &slide_timer);
    page = 0;
    slide_from = 0;
    slide_dir = 1;
    slide_frame = SLIDE_FRAMES;
    scroll = 0;
    wrapped_width = 0;
    line_count = 0;
    build_raw();
}

static void closed(const struct rv_context *ctx)
{
    (void)ctx;
    rv_timer_cancel(self, &slide_timer);
    slide_frame = SLIDE_FRAMES;
}

static void open_page(const struct rv_context *ctx)
{
    (void)ctx;
    page = 0;
    page_push(self, "credits-help");
}

static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("credits-help", RV_TEXT(iridium_credits_help), draw, input,
                     .canvas.background = RV_BACKGROUND_ABOUT,
                     .transition = RV_TRANSITION_SLIDE, .opened = opened, .closed = closed),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_ABOUT,
                  RV_ROW_ACTION(RV_TEXT(iridium_credits_help), open_page),
                  .pane = RV_PANE(.caption = RV_TEXT(pane_caption), .bitmap = RV_BITMAP("credits-help"))),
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
