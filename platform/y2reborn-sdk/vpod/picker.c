/* Drawing for vPod and vPod Play on the 480x360 Reborn app surface.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vpod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COL_BG          0x111317u
#define COL_SURFACE     0x1B1E24u
#define COL_SURFACE_SEL 0x262B34u
#define COL_HAIRLINE    0x2B3038u
#define COL_TEXT        0xF2EFE9u
#define COL_TEXT_SOFT   0xE3E0DAu
#define COL_DIM         0x9AA1ACu
#define COL_FAINT       0x6B7280u

static const uint32_t monogram_colours[] = {
    0x2E3A4Au, 0x35402Fu, 0x4A382Fu, 0x3E3247u, 0x2D4343u, 0x4A3E2Bu,
};

static uint32_t hash_text(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

static void fill_rect(y2_program *p, int x, int y, int w, int h, uint32_t colour) {
    y2_fill(p, x, y, w, h, colour);
}

static void stroke_rect(y2_program *p, int x, int y, int w, int h, int t, uint32_t colour) {
    y2_fill(p, x, y, w, t, colour);
    y2_fill(p, x, y + h - t, w, t, colour);
    y2_fill(p, x, y, t, h, colour);
    y2_fill(p, x + w - t, y, t, h, colour);
}

static void dashed_rect(y2_program *p, int x, int y, int w, int h, uint32_t colour) {
    const int dash = 7, gap = 5;
    for (int i = 0; i < w; i += dash + gap) {
        int run = (i + dash <= w) ? dash : w - i;
        y2_fill(p, x + i, y, run, 1, colour);
        y2_fill(p, x + i, y + h - 1, run, 1, colour);
    }
    for (int i = 0; i < h; i += dash + gap) {
        int run = (i + dash <= h) ? dash : h - i;
        y2_fill(p, x, y + i, 1, run, colour);
        y2_fill(p, x + w - 1, y + i, 1, run, colour);
    }
}

static void draw_fit(y2_program *p, int x, int y, const char *text, int width, uint32_t colour, y2_size size) {
    if (!text || !*text) return;
    size_t length = strlen(text);
    size_t fit = y2_text_fit(text, width, size);
    if (fit >= length) {
        y2_text_sized(p, x, y, text, colour, size);
        return;
    }
    int dots = y2_text_width("...", size);
    size_t room = y2_text_fit(text, width > dots ? width - dots : width, size);
    char buf[256];
    if (room >= sizeof buf - 4) room = sizeof buf - 4;
    memcpy(buf, text, room);
    buf[room] = 0;
    while (room > 0 && (buf[room - 1] == ' ' || buf[room - 1] == 0xC2 || buf[room - 1] == 0xB7)) {
        if (buf[room - 1] == 0xB7 && room >= 2 && buf[room - 2] == 0xC2) room -= 2;
        else room--;
        buf[room] = 0;
    }
    while (room > 0 && buf[room - 1] == ' ') buf[--room] = 0;
    if (width > dots) strcat(buf, "...");
    y2_text_sized(p, x, y, buf, colour, size);
}

static void draw_centered(y2_program *p, int cx, int y, const char *text, uint32_t colour, y2_size size) {
    int w = y2_text_width(text, size);
    y2_text_sized(p, cx - w / 2, y, text, colour, size);
}

static void format_bytes(int64_t bytes, char *out, size_t size) {
    if (bytes <= 0) { out[0] = 0; return; }
    if (bytes >= (1 << 20)) snprintf(out, size, "%.1f MB", (double)bytes / (double)(1 << 20));
    else snprintf(out, size, "%d KB", (int)((bytes + 1023) / 1024));
}

static void initials_of(const char *name, char *out, size_t size) {
    size_t used = 0;
    bool new_word = true;
    for (const char *s = name; *s && used + 1 < size && used < 2; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == ' ' || c == '-' || c == '_' || c == ':' || c == '.') { new_word = true; continue; }
        if (!new_word) continue;
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        out[used++] = (char)c;
        new_word = false;
    }
    if (!used) { out[used++] = '?'; }
    out[used] = 0;
}

static void draw_monogram(y2_program *p, int x, int y, int w, int h, const char *name, y2_size size) {
    uint32_t colour = monogram_colours[hash_text(name) % (sizeof monogram_colours / sizeof monogram_colours[0])];
    y2_fill(p, x, y, w, h, colour);
    char ini[8];
    initials_of(name, ini, sizeof ini);
    int tw = y2_text_width(ini, size);
    int th = y2_line_height(size);
    y2_text_sized(p, x + (w - tw) / 2, y + (h - th) / 2, ini, COL_TEXT, size);
}

static void draw_game_tile(y2_program *p, int x, int y, const vpod_game *g, bool selected) {
    const int w = 140, h = 126;
    fill_rect(p, x, y, w, h, selected ? COL_SURFACE_SEL : COL_SURFACE);
    stroke_rect(p, x, y, w, h, selected ? 2 : 1, selected ? COL_TEXT : COL_HAIRLINE);
    int ix = x + 8, iy = y + 8, iw = 124, ih = 64;
    if (g->icon_px) {
        fill_rect(p, ix, iy, iw, ih, 0x0E1013u);
        int px = ix + (iw - g->icon_w) / 2, py = iy + (ih - g->icon_h) / 2;
        y2_image(p, px, py, g->icon_w, g->icon_h, g->icon_px);
    } else {
        draw_monogram(p, ix, iy, iw, ih, g->name, Y2_NORMAL);
    }
    draw_fit(p, x + 8, y + 75, g->name, w - 16, selected ? COL_TEXT : COL_TEXT_SOFT, Y2_SMALL);
    draw_fit(p, x + 8, y + 96, g->source, w - 16, COL_DIM, Y2_SMALL);
}

static void draw_add_tile(y2_program *p, int x, int y, bool selected) {
    const int w = 140, h = 126;
    fill_rect(p, x, y, w, h, selected ? COL_SURFACE_SEL : COL_SURFACE);
    if (selected) stroke_rect(p, x, y, w, h, 2, COL_TEXT);
    else dashed_rect(p, x, y, w, h, COL_HAIRLINE);
    int cx = x + w / 2, cy = y + 8 + 32;
    uint32_t plus = selected ? COL_TEXT : COL_DIM;
    y2_fill(p, cx - 14, cy - 2, 28, 4, plus);
    y2_fill(p, cx - 2, cy - 14, 4, 28, plus);
    draw_fit(p, x + 8, y + 75, "Add more", w - 16, selected ? COL_TEXT : COL_TEXT_SOFT, Y2_SMALL);
    draw_fit(p, x + 8, y + 96, "Open catalog", w - 16, COL_DIM, Y2_SMALL);
}

void draw_play_picker(y2_program *p, const vpod_picker_view *v) {
    int W = y2_width(p), H = y2_height(p);
    y2_fill(p, 0, 0, W, H, COL_BG);
    y2_text_sized(p, 20, 8, "vPod Play", COL_TEXT, Y2_NORMAL);
    char right[64];
    snprintf(right, sizeof right, "%d %s", v->count, v->count == 1 ? "game" : "games");
    int rw = y2_text_width(right, Y2_SMALL);
    y2_text_sized(p, W - 20 - rw, 16, right, COL_DIM, Y2_SMALL);

    char detail[320];
    int tiles = v->count + 1;
    if (v->selected >= 0 && v->selected < v->count) {
        const vpod_game *g = &v->games[v->selected];
        char size[24] = "";
        format_bytes(g->bytes, size, sizeof size);
        char parts[320];
        int n = snprintf(parts, sizeof parts, "%s", g->name);
        if (g->author[0] && n < (int)sizeof parts)
            n += snprintf(parts + n, sizeof parts - (size_t)n, " · %s", g->author);
        if (g->version[0] && n < (int)sizeof parts)
            n += snprintf(parts + n, sizeof parts - (size_t)n, " · v%s", g->version);
        if (size[0] && n < (int)sizeof parts)
            n += snprintf(parts + n, sizeof parts - (size_t)n, " · %s", size);
        if (n < (int)sizeof parts) snprintf(parts + n, sizeof parts - (size_t)n, " · %s", g->source);
        snprintf(detail, sizeof detail, "%s", parts);
    } else {
        snprintf(detail, sizeof detail, "Add more — RepriseOS homebrew and click-wheel games");
    }
    if (v->status && *v->status) draw_fit(p, 20, 44, v->status, W - 40, COL_TEXT, Y2_SMALL);
    else draw_fit(p, 20, 44, detail, W - 40, COL_DIM, Y2_SMALL);
    y2_fill(p, 20, 64, W - 40, 1, COL_HAIRLINE);

    int page = v->page;
    for (int slot = 0; slot < 6; slot++) {
        int idx = page * 6 + slot;
        if (idx >= tiles) break;
        int col = slot % 3, row = slot / 3;
        int x = 16 + col * 152, y = 70 + row * 132;
        bool selected = idx == v->selected;
        if (idx == v->count) draw_add_tile(p, x, y, selected);
        else draw_game_tile(p, x, y, &v->games[idx], selected);
    }
    if (v->count == 0 && !(v->status && *v->status))
        draw_centered(p, W / 2, 232, "No games yet — Select Add more", COL_DIM, Y2_SMALL);

    y2_text_sized(p, 20, 338, "Wheel: move · Select: open", COL_FAINT, Y2_SMALL);
    int pages = (tiles + 5) / 6;
    if (pages > 1) {
        char pg[24];
        snprintf(pg, sizeof pg, "%d / %d", page + 1, pages);
        int pw = y2_text_width(pg, Y2_SMALL);
        y2_text_sized(p, W - 20 - pw, 338, pg, COL_FAINT, Y2_SMALL);
    }
}

void draw_play_catalog(y2_program *p, const vpod_catalog_view *v) {
    int W = y2_width(p), H = y2_height(p);
    y2_fill(p, 0, 0, W, H, COL_BG);
    y2_text_sized(p, 20, 8, "Add games", COL_TEXT, Y2_NORMAL);
    char right[64];
    if (v->count > 7) {
        int page = v->top / 7 + 1, pages = (v->count + 6) / 7;
        snprintf(right, sizeof right, "%d games · %d/%d", v->count, page, pages);
    } else {
        snprintf(right, sizeof right, "%d games", v->count);
    }
    int rw = y2_text_width(right, Y2_SMALL);
    y2_text_sized(p, W - 20 - rw, 16, right, COL_DIM, Y2_SMALL);
    if (v->status && *v->status) {
        draw_fit(p, 20, 44, v->status, W - 40, COL_TEXT, Y2_SMALL);
    } else if (v->count > 0 && v->selected >= 0 && v->selected < v->count) {
        const vpod_catalog_item *sel = &v->items[v->selected];
        char detail[320], size[24] = "";
        format_bytes(sel->bytes, size, sizeof size);
        snprintf(detail, sizeof detail, "%s · %s%s%s", sel->name,
                 strcmp(sel->kind, "clickwheel") ? "RepriseOS" : "Click-wheel",
                 size[0] ? " · " : "", size);
        draw_fit(p, 20, 44, detail, W - 40, COL_DIM, Y2_SMALL);
    } else {
        draw_fit(p, 20, 44, "RepriseOS homebrew and click-wheel games", W - 40, COL_DIM, Y2_SMALL);
    }
    y2_fill(p, 20, 64, W - 40, 1, COL_HAIRLINE);

    if (v->count == 0) {
        draw_centered(p, W / 2, 170, "The catalog is empty", COL_TEXT, Y2_NORMAL);
        draw_centered(p, W / 2, 212, "Connect Wi-Fi and open Add games again", COL_DIM, Y2_SMALL);
    }
    const int row_h = 38, rows = 7;
    for (int r = 0; r < rows; r++) {
        int idx = v->top + r;
        if (idx >= v->count) break;
        const vpod_catalog_item *it = &v->items[idx];
        int y = 68 + r * row_h;
        bool selected = idx == v->selected;
        if (selected) {
            fill_rect(p, 10, y, W - 20, row_h - 2, COL_SURFACE_SEL);
            fill_rect(p, 10, y, 3, row_h - 2, COL_TEXT);
        }
        draw_monogram(p, 22, y + 6, 26, 26, it->name, Y2_SMALL);
        int text_w = W - 56 - 96;
        draw_fit(p, 56, y + 1, it->name, text_w, selected ? COL_TEXT : COL_TEXT_SOFT, Y2_SMALL);
        char sub[256], size[24] = "";
        format_bytes(it->bytes, size, sizeof size);
        int n = snprintf(sub, sizeof sub, "%s", it->author[0] ? it->author : "RepriseOS homebrew");
        if (size[0] && n < (int)sizeof sub)
            snprintf(sub + n, sizeof sub - (size_t)n, " · %s", size);
        draw_fit(p, 56, y + 19, sub, text_w, COL_DIM, Y2_SMALL);
        const char *state = it->installed ? "Installed" : "Add";
        int sw = y2_text_width(state, Y2_SMALL);
        y2_text_sized(p, W - 22 - sw, y + 11, state, it->installed ? COL_FAINT : (selected ? COL_TEXT : COL_DIM), Y2_SMALL);
    }
    y2_text_sized(p, 20, 338, "Wheel: move · Select: add · Back: return", COL_FAINT, Y2_SMALL);
}

void draw_full_guest(y2_program *p, const uint32_t *pixels, bool has_frame, const char *status) {
    int W = y2_width(p), H = y2_height(p);
    y2_fill(p, 0, 0, W, H, 0x0E0F11u);
    int gx = (W - VPOD_GUEST_W) / 2, gy = (H - VPOD_GUEST_H) / 2;
    if (has_frame && pixels) {
        y2_image(p, gx, gy, VPOD_GUEST_W, VPOD_GUEST_H, pixels);
    } else {
        fill_rect(p, gx, gy, VPOD_GUEST_W, VPOD_GUEST_H, 0x000000u);
        draw_centered(p, gx + VPOD_GUEST_W / 2, gy + VPOD_GUEST_H / 2 - 10, "Starting vPod…", COL_DIM, Y2_NORMAL);
    }
    stroke_rect(p, gx - 1, gy - 1, VPOD_GUEST_W + 2, VPOD_GUEST_H + 2, 1, COL_HAIRLINE);
    y2_text_sized(p, 20, 12, "vPod", COL_DIM, Y2_NORMAL);
    int rw = y2_text_width("RepriseOS", Y2_SMALL);
    y2_text_sized(p, W - 20 - rw, 18, "RepriseOS", COL_FAINT, Y2_SMALL);
    if (status && *status) draw_centered(p, W / 2, 334, status, COL_TEXT, Y2_SMALL);
    else draw_centered(p, W / 2, 334, "Hold Back to leave", COL_FAINT, Y2_SMALL);
}

void draw_play_guest(y2_program *p, const uint32_t *pixels, bool has_frame, bool in_game, const char *status) {
    int W = y2_width(p), H = y2_height(p);
    if (!has_frame || !pixels) {
        y2_fill(p, 0, 0, W, H, COL_BG);
        draw_centered(p, W / 2, H / 2 - 28, "Starting RepriseOS…", COL_TEXT, Y2_NORMAL);
        if (status && *status) draw_centered(p, W / 2, H / 2 + 10, status, COL_DIM, Y2_SMALL);
        return;
    }
    /* Sharp 1.5x fill: 320x240 -> 480x360, no smoothing, no iPod chrome. */
    uint32_t *dst = y2_pixels(p);
    int sw = VPOD_GUEST_W, sh = VPOD_GUEST_H;
    for (int sy = 0; sy < sh; sy++) {
        int dy0 = (sy * 3) / 2, dy1 = (sy * 3 + 2) / 2;
        const uint32_t *src = pixels + sy * sw;
        uint32_t *row0 = dst + dy0 * W;
        uint32_t *row1 = dst + dy1 * W;
        for (int sx = 0; sx < sw; sx++) {
            int dx0 = (sx * 3) / 2, dx1 = (sx * 3 + 2) / 2;
            uint32_t c = src[sx] | 0xFF000000u;
            row0[dx0] = c; row0[dx1] = c;
            row1[dx0] = c; row1[dx1] = c;
        }
    }
    if (!in_game) {
        const char *hint = "Back: game picker";
        int tw = y2_text_width(hint, Y2_SMALL);
        int bx = (W - tw) / 2 - 12, by = H - 34;
        y2_shade(p, bx, by, tw + 24, 27, 0xC0000000u);
        y2_text_sized(p, bx + 12, by + 4, hint, COL_TEXT, Y2_SMALL);
    }
    if (status && *status) {
        int tw = y2_text_width(status, Y2_SMALL);
        int bx = (W - tw) / 2 - 12, by = 8;
        y2_shade(p, bx, by, tw + 24, 27, 0xC0000000u);
        y2_text_sized(p, bx + 12, by + 4, status, COL_TEXT, Y2_SMALL);
    }
}

void draw_message(y2_program *p, const char *title, const char *text) {
    int W = y2_width(p), H = y2_height(p);
    y2_fill(p, 0, 0, W, H, COL_BG);
    y2_text_sized(p, 24, 20, title, COL_TEXT, Y2_NORMAL);
    int y = 68, line_h = y2_line_height(Y2_SMALL) + 6;
    const char *s = text;
    while (*s && y + line_h < H - 40) {
        while (*s == '\n') { s++; y += line_h; }
        if (!*s) break;
        size_t fit = y2_text_fit(s, W - 48, Y2_SMALL);
        const char *end = s + fit;
        if (fit < strlen(s)) {
            const char *space = end;
            while (space > s && *space != ' ') space--;
            if (space > s) end = space;
        }
        char line[256];
        size_t n = (size_t)(end - s);
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, s, n);
        line[n] = 0;
        y2_text_sized(p, 24, y, line, COL_DIM, Y2_SMALL);
        y += line_h;
        s = end;
        while (*s == ' ') s++;
    }
    draw_centered(p, W / 2, 334, "Hold Back to leave", COL_FAINT, Y2_SMALL);
}
