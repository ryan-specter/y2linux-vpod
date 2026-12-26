/* SPDX-License-Identifier: GPL-3.0-only */

/* tall_list.h: every measure is one of the iPod's own Search page (osos 2.0.5). */

#include "tall_list.h"
#include "ipod_page.h"
#include "osos-2.0.5.h"
#include "rv_libc.h"

#define PIC_ARROW 0x0dad0125u      /* 10 x 15, white */
#define PIC_TICK_BLACK 0x0dad0c08u /* 14 x 12 */
#define PIC_TICK_WHITE 0x0dad0c09u

enum {
    ROW = 55,
    ROWS = 4,        /* as many as the canvas shows */
    PICTURE = 55,    /* the text's part of a row begins here */
    TEXT_X = 65,
    TITLE_Y = 10,
    LINE_Y = 29,
    TEXT_END = 5,    /* free at the end of a row */
    SIGN_END = 28,   /* and of one with an arrow or a tick */
    SLIDE_MS = 27,   /* a title moves every so often, */
    SLIDE_BY = 2,    /* so many pixels, */
    SLIDE_WAIT = 22, /* after so many of these turns, */
    SLIDE_GAP = 25,  /* and its start follows its end at this distance */
};

static const void *picture(uint32_t id)
{
    return ResourceService_GetBitmap(UI_GetResourceService(), id);
}

static int title_measure(const char *text)
{
    return page_measure(PAGE_TITLE, text);
}

static int line_measure(const char *text)
{
    return rv_gfx_measure(RV_FONT_TEXT, text);
}

/* `text` as far as it fits `room` pixels, then "...". */
static void fit(char *out, uint32_t capacity, const char *text, int (*measure)(const char *),
                int room)
{
    uint32_t n = rv_copy_utf8(out, capacity - 3, text);

    if (measure(out) <= room)
        return;
    do {
        do
            n--;
        while (n && ((out[n] & 0xc0) == 0x80 || out[n - 1] == ' '));
        rv_copy_utf8(out + n, capacity - n, "\xe2\x80\xa6");
    } while (n && measure(out) > room);
}

static void slide_turn(void *arg)
{
    struct tall_list *l = arg;

    if (l->wait) {
        l->wait--;
        return;
    }
    if (!l->wide || l->covered) { /* the title fits */
        rv_timer_cancel(l->self, &l->slide);
        return;
    }
    l->at += SLIDE_BY;
    if (l->at >= l->wide + SLIDE_GAP) {
        l->at = 0;
        l->wait = SLIDE_WAIT;
    }
    struct rv_rect title = {.x = PICTURE,
                            .y = (int16_t)((l->row - l->first) * ROW + TITLE_Y),
                            .width = 320 - PICTURE - SIGN_END, .height = LINE_Y - TITLE_Y};
    rv_ui_invalidate(l->self, &title);
}

void tall_open(struct tall_list *l, rv_extension_handle self)
{
    tall_close(l);
    *l = (struct tall_list){.self = self};
    tall_choose(l, 0);
}

void tall_close(struct tall_list *l)
{
    rv_timer_cancel(l->self, &l->slide);
}

void tall_choose(struct tall_list *l, uint32_t row)
{
    l->row = row;
    if (l->first > row)
        l->first = row;
    if (row >= l->first + ROWS)
        l->first = row - ROWS + 1;
    l->at = l->wide = 0;
    l->wait = SLIDE_WAIT;
    if (!l->slide)
        l->slide = rv_timer_start(l->self, SLIDE_MS, 1, slide_turn, l);
    rv_ui_invalidate(l->self, NULL);
}

int tall_wheel(struct tall_list *l, uint32_t count, const struct rv_input *input)
{
    if (input->kind != RV_INPUT_WHEEL)
        return 0;
    int32_t row = (int32_t)l->row + page_steps(input);
    if (row >= (int32_t)count)
        row = (int32_t)count - 1;
    if (row < 0)
        row = 0;
    if ((uint32_t)row != l->row)
        tall_choose(l, (uint32_t)row);
    return 1;
}

static void draw(struct tall_list *l, const struct tall_row *r, int y, int width, int chosen)
{
    rv_color ink = rv_gfx_color(chosen ? RV_COLOR_HIGHLIGHT_TEXT : RV_COLOR_TEXT);
    int end = width - (chosen || r->done ? SIGN_END : TEXT_END);
    struct rv_rect part = {.x = PICTURE, .y = (int16_t)y,
                           .width = (int16_t)(width - PICTURE), .height = ROW};
    char text[132];

    if (chosen) {
        rv_gfx_bar(&part);
        l->wide = (int16_t)page_measure(PAGE_TITLE, r->title);
        if (l->wide <= end - TEXT_X)
            l->wide = 0;
    } else {
        part.y += ROW - 1;
        part.height = 1;
        rv_gfx_fill(&part, rv_gfx_color(RV_COLOR_SEPARATOR));
    }
    if (chosen && l->wide) {
        /* What sticks out at the end goes under more of the blue, and at the start
         * under the picture. */
        page_text(PAGE_TITLE, TEXT_X - l->at, y + TITLE_Y, ink, r->title);
        page_text(PAGE_TITLE, TEXT_X - l->at + l->wide + SLIDE_GAP, y + TITLE_Y, ink, r->title);
        part.x = (int16_t)end;
        part.width = (int16_t)(width - end);
        rv_gfx_bar(&part);
    } else {
        fit(text, sizeof text, r->title, title_measure, end - TEXT_X);
        page_text(PAGE_TITLE, TEXT_X, y + TITLE_Y, ink, text);
    }
    if (r->line) {
        fit(text, sizeof text, r->line, line_measure, end - TEXT_X);
        rv_gfx_text(TEXT_X, y + LINE_Y, RV_FONT_TEXT,
                    chosen ? ink : rv_gfx_color(RV_COLOR_DIM), text);
    }
    if (r->done)
        rv_gfx_bmap(width - 20, y + 21, picture(chosen ? PIC_TICK_WHITE : PIC_TICK_BLACK));
    else if (chosen)
        rv_gfx_bmap(width - 16, y + 20, picture(PIC_ARROW));
    rv_gfx_bmap(0, y, picture(r->picture));
}

void tall_draw(struct tall_list *l, uint32_t count, tall_row_fn row, int width, int height)
{
    const struct rv_rect *again = rv_gfx_clip();
    struct rv_rect all = {.width = (int16_t)width, .height = (int16_t)height};

    rv_gfx_fill(&all, rv_gfx_color(RV_COLOR_BACKGROUND));
    for (uint32_t i = 0; i < ROWS && l->first + i < count; i++) {
        struct tall_row r = {0};
        int y = (int)i * ROW;

        if (y >= again->y + again->height || y + ROW <= again->y)
            continue;
        row(l->first + i, &r);
        draw(l, &r, y, width, !l->covered && l->first + i == l->row);
    }
}
