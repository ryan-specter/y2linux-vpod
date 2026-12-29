/*
 * iridium-video-osd.h: the iPod Classic video player's OSD, drawn on Linux.
 *
 * The Linux-side video player (iridium-video.c) draws the same overlay the
 * OSOS 2.0.5 / RepriseOS player draws while a film plays: the dark title bar
 * with the film's name, the play or pause mark and the battery gauge, and the
 * scrubber strip with elapsed and remaining time. Subtitles and the Alternate
 * Audio banner use the firmware's own Helvetica faces (podium-ui-font.h).
 *
 * Sources, not guesses:
 *   - Marks: OSOS 2.0.5 NowPlaying_White_Play_Image and
 *     NowPlaying_White_Pause_Image, decoded by make-iridium-video-art.py.
 *   - Title bar and battery: OSOS 2.0.5 title bar and StatusBar battery art
 *     already in iridium-osos-art.h (ir_osos_titlebar, ir_osos_battery).
 *   - Geometry and colours: measured on the real OSOS player captures
 *     docs/evidence/2026-12-24-video-swarm/repriseos-y2/y2-scrub-osd.png and
 *     y2-paused.png (480x360 panel frames of the 320x240 guest, so the
 *     numbers below are those frame positions divided by 1.5):
 *       top bar 0..16, title centred, play mark x 270..280, battery x 289..312;
 *       scrubber x 55..264, y 211..224, elapsed right-aligned at x 44,
 *       remaining left-aligned at x 281, white bar 250..217, blue thumb 12 px.
 */
#ifndef IRIDIUM_VIDEO_OSD_H
#define IRIDIUM_VIDEO_OSD_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "podium-ui-font.h"
#include "iridium-osos.h"
#include "iridium-theme.h"
#include "iridium-list.h"
#include "iridium-video-art.h"

#define IR_VIDEO_W 320
#define IR_VIDEO_H 240
#define IR_VIDEO_BAR_H 20

/* Scrubber strip, measured from the real player frames (see the header). */
#define IR_VIDEO_SCRUB_X 55
#define IR_VIDEO_SCRUB_Y 211
#define IR_VIDEO_SCRUB_W 210
#define IR_VIDEO_SCRUB_H 14
#define IR_VIDEO_TIME_L 44          /* elapsed time ends here */
#define IR_VIDEO_TIME_R 281         /* remaining time starts here */
#define IR_VIDEO_TIME_Y 223         /* text baseline in the strip */
#define IR_VIDEO_MARK_X 268
#define IR_VIDEO_MARK_Y 2
#define IR_VIDEO_BATT_RIGHT 313

struct ir_video_osd_state {
    const char *title;
    int paused;
    long long pos_ms;               /* playhead shown in the scrubber */
    long long dur_ms;               /* 0 when the film's length is unknown */
    int bar;                        /* title bar visible */
    int scrub;                      /* scrubber strip visible */
    const long long *chapters;      /* chapter starts in ms, or NULL */
    int nchapters;
    const char *banner;             /* short HUD line, or NULL */
    const char *subtitle;           /* up to two lines separated by '\n' */
};

static __attribute__((unused)) void ir_video_fill(struct ir_canvas *c, uint32_t rgb)
{
    for (int i = 0; i < c->w * c->h; i++)
        c->px[i] = rgb;
}

/* A tintable OSOS mark: its alpha coverage in the player's white ink. */
static __attribute__((unused)) void ir_video_mark(const struct ir_canvas *c, int x, int y,
                                                  int w, int h, const uint8_t *a)
{
    for (int i = 0; i < w * h; i++) {
        if (!a[i])
            continue;
        int dx = x + i % w, dy = y + i / w;
        if (dx < 0 || dy < 0 || dx >= c->w || dy >= c->h)
            continue;
        ir_osos_blend(c->px, c->w, c->h, dx, dy, 0xF0F0F0u, a[i]);
    }
}

/* Text with a one-pixel black shadow, as the guest draws over film frames. */
static __attribute__((unused)) void ir_video_text_shadow(const struct ir_canvas *c,
                                                          const struct ui_font *f, int x, int y,
                                                          const char *s, uint32_t rgb, int max_w)
{
    ir_text(c, f, x + 1, y + 1, s, 0x000000u, max_w);
    ir_text(c, f, x, y, s, rgb, max_w);
}

static __attribute__((unused)) void ir_video_text_centred_shadow(const struct ir_canvas *c,
                                                                  const struct ui_font *f, int cx,
                                                                  int y, const char *s, uint32_t rgb,
                                                                  int max_w)
{
    int w = ir_text_width(f, s);
    if (w > max_w)
        w = max_w;
    ir_video_text_shadow(c, f, cx - w / 2, y, s, rgb, max_w);
}

/* One rounded rectangle, radius 2, in the given vertical gradient colours. */
static __attribute__((unused)) void ir_video_round_rect(const struct ir_canvas *c, int x, int y,
                                                         int w, int h, uint32_t top, uint32_t bot)
{
    for (int r = 0; r < h; r++) {
        int t = h > 1 ? r * 255 / (h - 1) : 0;
        uint32_t rgb = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            unsigned a = (top >> sh) & 255, b = (bot >> sh) & 255;
            rgb |= ((a * (255 - t) + b * t) / 255) << sh;
        }
        int inset = (r == 0 || r == h - 1) ? 1 : 0;
        for (int col = inset; col < w - inset; col++)
            ir_osos_put(c->px, c->w, c->h, x + col, y + r, rgb);
    }
}

/* "m:ss" elapsed, or "-m:ss" remaining. */
static __attribute__((unused)) void ir_video_time_text(long long ms, int remaining,
                                                        char *out, size_t n)
{
    if (ms < 0)
        ms = 0;
    long long secs = remaining ? (ms + 999) / 1000 : ms / 1000;
    snprintf(out, n, "%s%lld:%02lld", remaining ? "-" : "", secs / 60, secs % 60);
}

static __attribute__((unused)) void ir_video_osd_draw(const struct ir_canvas *c,
                                                       const struct ir_video_osd_state *s)
{
    if (s->subtitle && s->subtitle[0]) {
        char line[2][128];
        const char *p = s->subtitle;
        int n = 0;
        while (n < 2 && *p) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p) : strlen(p);
            if (len >= sizeof line[n])
                len = sizeof line[n] - 1;
            memcpy(line[n], p, len);
            line[n][len] = 0;
            n++;
            if (!e)
                break;
            p = e + 1;
        }
        int top = s->scrub ? 156 : 178;
        for (int i = 0; i < n; i++)
            ir_video_text_centred_shadow(c, &UI_ROW, c->w / 2, top + 16 + i * 17, line[i],
                                         0xFFFFFFu, c->w - 16);
    }
    if (s->bar) {
        ir_osos_titlebar(c->px, c->w, IR_VIDEO_BAR_H, 1);
        ir_text_centred(c, &UI_TITLE, 158, 15, s->title ? s->title : "", 0xD8D8D8u, 196);
        if (s->paused)
            ir_video_mark(c, IR_VIDEO_MARK_X, IR_VIDEO_MARK_Y, IR_VIDEO_PAUSE_W,
                          IR_VIDEO_PAUSE_H, IR_VIDEO_PAUSE_A);
        else
            ir_video_mark(c, IR_VIDEO_MARK_X, IR_VIDEO_MARK_Y, IR_VIDEO_PLAY_W,
                          IR_VIDEO_PLAY_H, IR_VIDEO_PLAY_A);
        int pct, mark;
        ir_osos_battery_state(&pct, &mark);
        ir_osos_battery(c->px, c->w, IR_VIDEO_BAR_H, IR_VIDEO_BATT_RIGHT, 1, pct, mark);
    }
    if (s->scrub) {
        char t[24];
        int x = IR_VIDEO_SCRUB_X, y = IR_VIDEO_SCRUB_Y;
        int w = IR_VIDEO_SCRUB_W, h = IR_VIDEO_SCRUB_H;
        long long pos = s->pos_ms < 0 ? 0 : s->pos_ms;
        long long dur = s->dur_ms > 0 ? s->dur_ms : 0;
        if (dur > 0 && pos > dur)
            pos = dur;
        int thumb_x = dur > 0 ? x + (int)(pos * w / dur) : x;
        if (thumb_x < x + 6)
            thumb_x = x + 6;
        if (thumb_x > x + w - 6)
            thumb_x = x + w - 6;
        ir_video_round_rect(c, x, y, w, h, 0xFAF7FAu, 0xD9D9D9u);
        int fill_w = thumb_x - x;
        if (fill_w > 1)
            ir_video_round_rect(c, x, y, fill_w, h, 0x4A8EFFu, 0x0566FFu);
        for (int i = 0; i < s->nchapters && dur > 0; i++) {
            if (s->chapters[i] <= 0 || s->chapters[i] >= dur)
                continue;
            int cx = x + (int)(s->chapters[i] * w / dur);
            for (int r = 1; r < h - 1; r++)
                ir_osos_put(c->px, c->w, c->h, cx, y + r, 0x555555u);
        }
        ir_video_round_rect(c, thumb_x - 6, y, 12, h, 0x4C8DFFu, 0x0062FFu);
        ir_video_time_text(pos, 0, t, sizeof t);
        int tw = ir_text_width(&UI_SMALL, t);
        ir_video_text_shadow(c, &UI_SMALL, IR_VIDEO_TIME_L - tw, IR_VIDEO_TIME_Y, t, 0xFFFFFFu, tw + 4);
        if (dur > 0) {
            long long rem = dur - pos;
            ir_video_time_text(rem, 1, t, sizeof t);
            tw = ir_text_width(&UI_SMALL, t);
            ir_video_text_shadow(c, &UI_SMALL, IR_VIDEO_TIME_R, IR_VIDEO_TIME_Y, t, 0xFFFFFFu,
                                 tw + 4);
        }
    }
    if (s->banner && s->banner[0]) {
        int tw = ir_text_width(&UI_SMALL, s->banner);
        int bw = tw + 18, bh = 20, bx = (c->w - bw) / 2;
        int by = (s->subtitle && s->subtitle[0]) ? 30 : 184;
        for (int r = 0; r < bh; r++)
            for (int col = 0; col < bw; col++)
                ir_osos_blend(c->px, c->w, c->h, bx + col, by + r, 0x000000u, 190);
        ir_text(c, &UI_SMALL, bx + 9, by + 14, s->banner, 0xFFFFFFu, tw + 2);
    }
}

#endif
