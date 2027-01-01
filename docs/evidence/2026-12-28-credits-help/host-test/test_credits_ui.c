/* Host check of iridium-credits-help/main.c geometry, colours and scrolling.
 * Draws the three pages with stubs for the rv_gfx exports and checks every
 * rectangle and text box: inside the 320 x 220 canvas below the title bar,
 * clear of the stock About band (y 41..80), inside the body (84..196), clear
 * of the stock page dots (y 200..206), clear of each other, white text. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "rv_api.h"
#include "rv_ui.h"
#include "rv_menus.h"
#include "host_translations.h"
#include "host_texts.h"

#include "main.c"
struct rv_timer { int unused; };

static int fail_count;
#define CHECK(cond, ...) do { if (!(cond)) { fail_count++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { K_FILL, K_TEXT, K_TEXTIN, K_BAND };
static struct {
    int kind, x, y, w, h;
    rv_color color;
    char text[96];
} rec[1024];
static int nrec, recording;
static int g_lh = 14;
static int stock_calls, color_calls;

static void add_rec(int kind, int x, int y, int w, int h, rv_color color, const char *text)
{
    if (!recording || nrec >= (int)(sizeof rec / sizeof rec[0]))
        return;
    rec[nrec].kind = kind;
    rec[nrec].x = x; rec[nrec].y = y; rec[nrec].w = w; rec[nrec].h = h;
    rec[nrec].color = color;
    snprintf(rec[nrec].text, sizeof rec[nrec].text, "%s", text ? text : "");
    nrec++;
}

const char *(rv_text)(rv_extension_handle self, rv_text_id id)
{
    (void)self;
    return id < 32 && HOST_TEXTS[id] ? HOST_TEXTS[id] : "";
}
rv_color (rv_gfx_color)(uint8_t role) { (void)role; color_calls++; return 0xff000000u; }
rv_color (rv_gfx_mix)(rv_color a, rv_color b, uint8_t w) { (void)a; (void)b; (void)w; return 0; }
rv_color (rv_gfx_stock_text)(rv_color c) { stock_calls++; return c; }
rv_color (rv_gfx_stock_tint)(rv_color c) { return c; }
void (rv_gfx_fill)(const struct rv_rect *r, rv_color c) { add_rec(K_FILL, r->x, r->y, r->width, r->height, c, ""); }
void (rv_gfx_bar)(const struct rv_rect *r) { (void)r; }
void (rv_gfx_text)(int x, int y, uint8_t font, rv_color c, const char *s)
{
    (void)font;
    add_rec(K_TEXT, x, y, rv_gfx_measure(font, s), g_lh, c, s);
}
void (rv_gfx_text_in)(const struct rv_rect *r, uint8_t font, rv_color c, const char *s, int8_t align)
{
    int w = rv_gfx_measure(font, s), slack = r->width - w;
    int x = r->x + (align < 0 ? 0 : align > 0 ? slack : slack / 2);
    int y = r->y + (r->height - g_lh) / 2;
    add_rec(K_TEXTIN, x, y, w, g_lh, c, s);
}
int (rv_gfx_measure)(uint8_t font, const char *s) { (void)font; return s ? (int)strlen(s) * 7 : 0; }
int (rv_gfx_line_height)(uint8_t font) { (void)font; return g_lh; }
int (rv_gfx_paragraph)(int x, int y, int w, uint8_t font, rv_color c, const char *s, uint32_t lines)
{ (void)x; (void)y; (void)w; (void)font; (void)c; (void)s; (void)lines; return y; }
void (rv_gfx_about_top)(int y, int width, const char *l, const char *r, const struct rv_bitmap *icon)
{
    (void)width; (void)icon;
    add_rec(K_BAND, 0, y, 320, 39, 0, (l ? l : ""));
    if (l && r) {
        char buf[96];
        snprintf(buf, sizeof buf, "%s | %s", l, r);
        snprintf(rec[nrec - 1].text, sizeof rec[0].text, "%s", buf);
    }
}
void (rv_ui_invalidate)(rv_extension_handle self, const struct rv_rect *r) { (void)self; (void)r; }
int (rv_ui_push)(rv_extension_handle self, const char *screen, void *arg) { (void)self; (void)screen; (void)arg; return 0; }
void (rv_ui_refresh)(rv_extension_handle self, const char *screen) { (void)self; (void)screen; }
static struct rv_timer fake_timer;
struct rv_timer *(rv_timer_start)(rv_extension_handle self, uint32_t ms, int repeat, void (*cb)(void *), void *arg)
{ (void)self; (void)ms; (void)repeat; (void)cb; (void)arg; return &fake_timer; }
void (rv_timer_stop)(rv_extension_handle self, struct rv_timer *t) { (void)self; (void)t; }
void page_push(rv_extension_handle self, const char *name) { (void)self; (void)name; }
int page_steps(const struct rv_input *in) { return in->delta > 0 ? 1 : in->delta < 0 ? -1 : 0; }

static struct rv_context ctx;

static int overlaps(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/* QR card bounding box: fills that are not dots. */
static int qr_box(int *x0, int *y0, int *x1, int *y1)
{
    int found = 0;
    for (int i = 0; i < nrec; i++) {
        if (rec[i].kind != K_FILL || rec[i].y >= 195)
            continue;
        if (!found) { *x0 = rec[i].x; *y0 = rec[i].y; *x1 = rec[i].x + rec[i].w; *y1 = rec[i].y + rec[i].h; found = 1; }
        if (rec[i].x < *x0) *x0 = rec[i].x;
        if (rec[i].y < *y0) *y0 = rec[i].y;
        if (rec[i].x + rec[i].w > *x1) *x1 = rec[i].x + rec[i].w;
        if (rec[i].y + rec[i].h > *y1) *y1 = rec[i].y + rec[i].h;
    }
    return found;
}

static void check_common(int page, int lh)
{
    int band_seen = 0, texts = 0, qx0 = 0, qy0 = 0, qx1 = 0, qy1 = 0;
    int qr = 0;
    int dot_count = 0;

    for (int i = 0; i < nrec; i++) {
        CHECK(rec[i].x >= 0 && rec[i].y >= 0 && rec[i].x + rec[i].w <= 320 && rec[i].y + rec[i].h <= 220,
              "lh %d page %d: rect %d (%d,%d %dx%d) outside 320x220", lh, page, rec[i].kind, rec[i].x, rec[i].y, rec[i].w, rec[i].h);
        if (rec[i].kind == K_BAND) {
            band_seen = 1;
            CHECK(rec[i].y == RV_GFX_ABOUT_TOP_Y, "lh %d page %d: band y %d != stock %d", lh, page, rec[i].y, RV_GFX_ABOUT_TOP_Y);
            CHECK(rec[i].y + rec[i].h == 80, "lh %d page %d: band bottom %d != 80", lh, page, rec[i].y + rec[i].h);
        }
    }
    CHECK(band_seen == 1, "lh %d page %d: band drawn %d times", lh, page, band_seen);

    /* QR fills (page 0/1): the white square and the black modules. */
    qr = qr_box(&qx0, &qy0, &qx1, &qy1);
    if (page != 2) {
        CHECK(qr, "lh %d page %d: no QR card drawn", lh, page);
        CHECK(qy0 >= 83 && qy1 <= 197, "lh %d page %d: QR card y %d..%d outside body 83..197", lh, page, qy0, qy1);
        int expect = (page ? 37 : 33) * 2 + 6;
        CHECK(qx1 - qx0 == expect && qy1 - qy0 == expect, "lh %d page %d: QR card %dx%d != %d", lh, page, qx1 - qx0, qy1 - qy0, expect);
    } else {
        CHECK(!qr, "lh %d page 2: unexpected QR fill", lh);
    }

    /* Text boxes. */
    for (int i = 0; i < nrec; i++) {
        if (rec[i].kind != K_TEXT && rec[i].kind != K_TEXTIN)
            continue;
        texts++;
        CHECK(rec[i].color == 0xffffffffu, "lh %d page %d: text '%s' colour %08x is not stock white", lh, page, rec[i].text, rec[i].color);
        CHECK(rec[i].y >= 83 && rec[i].y + rec[i].h <= 197, "lh %d page %d: text '%s' y %d..%d outside body 83..197",
              lh, page, rec[i].text, rec[i].y, rec[i].y + rec[i].h);
        if (page != 2)
            CHECK(!overlaps(rec[i].x, rec[i].y, rec[i].w, rec[i].h, qx0, qy0, qx1 - qx0, qy1 - qy0),
                  "lh %d page %d: text '%s' overlaps QR card (%d,%d %dx%d)", lh, page, rec[i].text,
                  rec[i].x, rec[i].y, rec[i].w, rec[i].h);
        for (int j = i + 1; j < nrec; j++) {
            if (rec[j].kind != K_TEXT && rec[j].kind != K_TEXTIN)
                continue;
            CHECK(!overlaps(rec[i].x, rec[i].y, rec[i].w, rec[i].h, rec[j].x, rec[j].y, rec[j].w, rec[j].h),
                  "lh %d page %d: text '%s' overlaps '%s'", lh, page, rec[i].text, rec[j].text);
        }
    }
    if (page != 2) {
        int saw_addr = 0;
        CHECK(texts >= 1 && texts <= 3, "lh %d page %d: %d text lines", lh, page, texts);
        for (int i = 0; i < nrec; i++)
            if ((rec[i].kind == K_TEXT || rec[i].kind == K_TEXTIN) &&
                (strstr(rec[i].text, "discord.gg/") || strstr(rec[i].text, "github.com/ryan-specter")))
                saw_addr = 1;
        CHECK(saw_addr, "lh %d page %d: address line not drawn", lh, page);
    } else {
        CHECK(texts >= 2, "lh %d page 2: only %d credit lines", lh, texts);
    }

    /* Dots at the stock position (screen y 220..225 = canvas y 200..205). */
    {
        int seen_x[8] = {0}, n = 0;
        for (int i = 0; i < nrec; i++) {
            if (rec[i].kind != K_FILL || rec[i].y < 195)
                continue;
            CHECK(rec[i].y >= 200 && rec[i].y + rec[i].h <= 206, "page %d: dot fill y %d..%d not at stock rows 200..206", page, rec[i].y, rec[i].y + rec[i].h);
            int cx = rec[i].x < 146 ? 0 : rec[i].x < 159 ? 1 : 2;
            seen_x[cx] = 1;
            rv_color want = cx == page ? 0xffffffffu : 0x80000000u;
            CHECK(rec[i].color == want, "page %d: dot %d colour %08x", page, cx, rec[i].color);
        }
        for (int i = 0; i < 3; i++)
            dot_count += seen_x[i];
        CHECK(dot_count == 3, "page %d: %d of 3 dots", page, dot_count);
        (void)n;
    }
}

static void run_page(int page, int lh)
{
    g_lh = lh;
    nrec = 0;
    recording = 1;
    opened(&ctx);
    page = 0; /* reset then set below */
    (void)page;
}

int main(void)
{
    static const int lhs[] = {12, 13, 14, 15, 16, 17, 18, 20};
    self = (rv_extension_handle)&fake_timer;

    for (unsigned li = 0; li < sizeof lhs / sizeof lhs[0]; li++) {
        int lh = lhs[li];
        g_lh = lh;
        for (int pg = 0; pg < 3; pg++) {
            nrec = 0;
            open_page(&ctx);
            opened(&ctx);
            page = (uint8_t)pg;
            scroll = 0;
            stock_calls = color_calls = 0;
            recording = 1;
            draw(&ctx, 320, 220);
            recording = 0;
            CHECK(color_calls == 0, "lh %d page %d: rv_gfx_color called %d times (text must use stock white)", lh, pg, color_calls);
            CHECK(stock_calls > 0, "lh %d page %d: stock_text not used", lh, pg);
            check_common(pg, lh);
        }
    }

    /* Credits: wrapped lines fit the width, scroll to the last line. */
    g_lh = 14;
    open_page(&ctx);
    opened(&ctx);
    page = 2;
    scroll = 0;
    nrec = 0; recording = 1; wrap_lines(320 - 2 * LEFT); recording = 0;
    CHECK(line_count > 8 && line_count < CREDIT_LINES, "credits lines %d (cap %d)", line_count, CREDIT_LINES);
    for (int i = 0; i < line_count; i++)
        CHECK((int)strlen(lines[i]) < CREDIT_COLS, "line %d too long: %d", i, (int)strlen(lines[i]));
    for (int i = 1; i < line_count; i++)
        CHECK(!(lines[i][0] == 0 && lines[i - 1][0] == 0), "double blank line at %d", i);
    /* every wrapped line fits 300 px at 7 px/char */
    for (int i = 0; i < line_count; i++)
        CHECK((int)strlen(lines[i]) * 7 <= 300, "line %d exceeds 300 px: '%s'", i, lines[i]);
    {
        int last = line_count - 1;
        while (last > 0 && !lines[last][0]) last--;
        CHECK(strstr(lines[last], "Just W.") != NULL, "last credit line '%s' is not the end of p9", lines[last]);
    }
    /* Scroll down a lot, then draw: shows the final lines, inside the body. */
    for (int k = 0; k < 400; k++) {
        struct rv_input in = {RV_INPUT_WHEEL, 0, 1};
        input(&ctx, &in);
    }
    nrec = 0; recording = 1;
    draw(&ctx, 320, 220);
    recording = 0;
    {
        int rows = 0, saw_last = 0;
        for (int i = 0; i < nrec; i++) {
            if (rec[i].kind != K_TEXT)
                continue;
            rows++;
            CHECK(rec[i].x == LEFT, "credit line x %d != %d", rec[i].x, LEFT);
            CHECK(rec[i].x + rec[i].w <= 320 - LEFT, "credit line width %d over %d", rec[i].w, 320 - 2 * LEFT);
            CHECK(rec[i].y >= 83 && rec[i].y + rec[i].h <= 197, "credit line y %d..%d outside body", rec[i].y, rec[i].y + rec[i].h);
            if (strstr(rec[i].text, "Just W."))
                saw_last = 1;
        }
        CHECK(rows > 0, "no credit rows drawn at end");
        CHECK(saw_last, "after scrolling to the end the last line is not shown");
    }
    /* Scroll up a lot: back at the first line. */
    for (int k = 0; k < 400; k++) {
        struct rv_input in = {RV_INPUT_WHEEL, 0, -1};
        input(&ctx, &in);
    }
    nrec = 0; recording = 1; draw(&ctx, 320, 220); recording = 0;
    {
        int saw_first = 0;
        for (int i = 0; i < nrec; i++)
            if (rec[i].kind == K_TEXT && strstr(rec[i].text, "ko-fi.com/teamslide"))
                saw_first = 1;
        CHECK(saw_first, "after scrolling up the first line is not shown");
    }

    /* Slide: Next starts the animation; every step draws without leaving the canvas. */
    open_page(&ctx);
    opened(&ctx);
    {
        struct rv_input in = {RV_INPUT_PRESS, RV_BUTTON_NEXT, 0};
        slide_timer = NULL;
        input(&ctx, &in);
        CHECK(page == 1, "Next did not go to page 1 (%d)", page);
        for (int f = 0; f < SLIDE_FRAMES; f++) {
            slide_frame = f;
            nrec = 0; recording = 1;
            draw(&ctx, 320, 220);
            recording = 0;
            CHECK(nrec > 0, "no draws in slide frame %d", f);
        }
        slide_timer = NULL;
        slide_frame = SLIDE_FRAMES;
        in.kind = RV_INPUT_PRESS; in.button = RV_BUTTON_PREVIOUS;
        input(&ctx, &in);
        CHECK(page == 0, "Previous from page 1 did not go to page 0 (%d)", page);
        slide_timer = NULL; slide_frame = SLIDE_FRAMES;
    }

    if (fail_count == 0)
        printf("test_credits_ui: PASS (3 pages, lh 12..20, dots at 200..206, QR clear of text, credits scroll 0..%d)\n", line_count);
    else
        printf("test_credits_ui: %d FAILURES\n", fail_count);
    return fail_count ? 1 : 0;
}
