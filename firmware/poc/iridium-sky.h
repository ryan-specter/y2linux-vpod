/* The iPod's full-screen pages on its sky, at 320x240: work in progress in
 * the look of "Synchronizing", a message in the look of "Connected", and an
 * About page in the look of Settings > About. The bitmaps are the firmware's
 * own (iridium-sky-art.h), except the symbols a message puts on the disc,
 * which are drawn like its dock plug; positions were measured on guest frames
 * (docs/evidence/2026-12-15-dual-final/panels/wake-and-about-about.png and
 * docs/evidence/2026-12-16-battery-signals/native-connected-charging.png). */
#ifndef IRIDIUM_SKY_H
#define IRIDIUM_SKY_H

#include "iridium-boot-render.h"
#include "iridium-sky-art.h"
#include "podium-button-glyphs.h"

#define IR_SKY_FN static __attribute__((unused))

/* Blend a w x h bitmap at (x, y). */
IR_SKY_FN void ir_sky_image(const struct ir_canvas *c, int x, int y, int w, int h,
                            const uint16_t *px, const uint8_t *a)
{
    for (int i = 0; i < w * h; i++)
        if (a[i])
            ir_osos_blend(c->px, c->w, c->h, x + i % w, y + i / w, ir_osos_rgb565(px[i]), a[i]);
}
#define IR_SKY_IMAGE(c, left, top, ART) \
    ir_sky_image(c, left, top, IR_SKY_##ART##_W, IR_SKY_##ART##_H, IR_SKY_##ART, IR_SKY_##ART##_A)

/* A bar of three pieces, w wide from x: left cap, fill, right cap. */
IR_SKY_FN void ir_sky_bar(const struct ir_canvas *c, int x, int y, int w, int cap, int h,
                          const uint16_t *l, const uint8_t *la, const uint16_t *m, const uint8_t *ma,
                          const uint16_t *r, const uint8_t *ra)
{
    if (w < 2 * cap)
        w = 2 * cap;
    ir_sky_image(c, x, y, cap, h, l, la);
    for (int i = cap; i < w - cap; i++)
        ir_sky_image(c, x + i, y, 1, h, m, ma);
    ir_sky_image(c, x + w - cap, y, cap, h, r, ra);
}
#define IR_SKY_BAR3(c, left, top, width, ART) \
    ir_sky_bar(c, left, top, width, IR_SKY_##ART##_L_W, IR_SKY_##ART##_L_H, \
               IR_SKY_##ART##_L, IR_SKY_##ART##_L_A, IR_SKY_##ART##_M, IR_SKY_##ART##_M_A, \
               IR_SKY_##ART##_R, IR_SKY_##ART##_R_A)

/* The sky under the iPod's black status bar: centred title, white battery. */
IR_SKY_FN void ir_sky_page(const struct ir_canvas *c, const char *title)
{
    int pct, mark;
    ir_boot_sky(c->px, c->w, c->h, c->w);
    for (int y = 0; y < IR_SKY_BAR_H; y++)
        for (int x = 0; x < c->w; x++)
            ir_osos_blend(c->px, c->w, c->h, x, y, ir_osos_rgb565(IR_SKY_BAR[y]), IR_SKY_BAR_A[y]);
    ir_text_centred(c, &UI_TITLE, c->w / 2, 15, title, 0xD8D8D8u, c->w - 90);
    ir_osos_battery_state(&pct, &mark);
    int n = IR_OSOS_BATT_W * IR_OSOS_BATT_H, level = pct < 0 ? 18 : pct * 22 / 100;
    if (mark == IR_BATT_PLUG && pct >= 95)
        level = 22;
    level = level < 0 ? 0 : level > 22 ? 22 : level;
    ir_sky_image(c, c->w - 31, 4, IR_OSOS_BATT_W, IR_OSOS_BATT_H, IR_SKY_BATT + level * n,
                 IR_SKY_BATT_A + level * n);
    if (mark != IR_BATT_NONE)
        ir_sky_image(c, c->w - 31, 4, IR_OSOS_BATT_W, IR_OSOS_BATT_H,
                     IR_SKY_BATT + (mark == IR_BATT_PLUG ? 23 : 24) * n,
                     IR_SKY_BATT_A + (mark == IR_BATT_PLUG ? 23 : 24) * n);
}

/* Work in progress: the orange disc with its turning arrows, what is being
 * done, a line of detail (may be NULL) and, when pct is 0 to 100, the
 * progress bar. step turns the arrows by 20 degrees per count. */
IR_SKY_FN void ir_sky_working(const struct ir_canvas *c, const char *title, const char *doing,
                              const char *detail, int pct, int step)
{
    int bar = pct >= 0, cy = bar ? 90 : 100, x0 = c->w / 2 - IR_SKY_ARROW_W / 2;
    const uint8_t *arrow = IR_SKY_ARROW[(unsigned)step % IR_SKY_ARROWS];
    ir_sky_page(c, title);
    IR_SKY_IMAGE(c, c->w / 2 - IR_SKY_DISC_W / 2, cy - IR_SKY_DISC_H / 2, DISC);
    for (int i = 0; i < IR_SKY_ARROW_W * IR_SKY_ARROW_H; i++)
        if (arrow[i])
            ir_osos_blend(c->px, c->w, c->h, x0 + i % IR_SKY_ARROW_W,
                          cy - IR_SKY_ARROW_H / 2 + i / IR_SKY_ARROW_W, 0x000000u, arrow[i]);
    ir_text_centred(c, &UI_HEAD, c->w / 2, IR_STATUS_BASE - (bar ? 17 : 0), doing, 0xFFFFFFu, c->w - 24);
    if (detail)
        ir_text_centred(c, &UI_SMALL, c->w / 2, IR_STATUS_BASE + (bar ? 2 : 19), detail, 0xF0F0F0u,
                        c->w - 16);
    if (bar) {
        int w = 220, x = (c->w - w) / 2;
        IR_SKY_BAR3(c, x, 208, w, EMPTY);
        if (pct > 0)
            IR_SKY_BAR3(c, x, 208, w * (pct > 100 ? 100 : pct) / 100, FULL);
    }
}

/* A button and what it does. */
struct ui_hint { int glyph; const char *label; };

/* One centred line of button prompts, its top at y. */
IR_SKY_FN void ir_hint_row(const struct ir_canvas *c, const struct ui_hint *h, int n, int y, uint32_t rgb)
{
    int gap = 16, w = 0;
    for (int i = 0; i < n; i++)
        w += UI_BTN[h[i].glyph].w + 5 + ir_text_width(&UI_SMALL, h[i].label);
    if (w + gap * (n - 1) > c->w - 24)
        gap = 8;
    int x = (c->w - w - gap * (n - 1)) / 2;
    if (x < 12)
        x = 12;
    for (int i = 0; i < n; i++) {
        const struct ui_btn_glyph *g = &UI_BTN[h[i].glyph];
        for (int k = 0; k < g->w * g->h; k++)
            if (g->data[k])
                ir_osos_blend(c->px, c->w, c->h, x + k % g->w, y + k / g->w, rgb, g->data[k]);
        x += g->w + 5;
        w = ir_text_width(&UI_SMALL, h[i].label);
        ir_text(c, &UI_SMALL, x, y + 13, h[i].label, rgb, w + 1);
        x += w + gap;
    }
}

/* The strip at the foot of a page that says what its buttons do: the status
 * bar's black, a little of the sky showing through. */
#define IR_SKY_FOOT_H 26
IR_SKY_FN void ir_sky_foot(const struct ir_canvas *c, const struct ui_hint *hints, int n)
{
    int y = c->h - IR_SKY_FOOT_H;
    for (int i = y * c->w; i < c->w * c->h; i++)
        ir_osos_blend(c->px, c->w, c->h, i % c->w, i / c->w, 0x000000u, 110);
    ir_hint_row(c, hints, n, y + 4, 0xF0F0F0u);
}

/* What a message shows on the disc; the first is the sync arrows, at rest. */
enum ir_sky_symbol { IR_SYM_SYNC, IR_SYM_ALERT, IR_SYM_CARD, IR_SYM_DONE, IR_SYM_WIFI, IR_SYM_INFO };

/* Break s, up to end, into lines no wider than max_w in f, at a space where
 * there is one. A newline ends a line and an empty line stays empty. Returns
 * the number of lines; cap + 1 means the text needs more than cap. */
#define IR_LINE_MAX 96
IR_SKY_FN int ir_wrap(const struct ui_font *f, const char *s, const char *end, int max_w,
                      char (*line)[IR_LINE_MAX], int cap)
{
    int n = 0;
    while (s < end) {
        if (n == cap)
            return cap + 1;
        int len = 0, space = 0;
        line[n][0] = 0;
        while (s + len < end && s[len] != '\n' && len < IR_LINE_MAX - 1) {
            line[n][len] = s[len];
            line[n][len + 1] = 0;
            if (ir_text_width(f, line[n]) > max_w)
                break;
            if (s[len] == ' ')
                space = len;
            len++;
        }
        int whole = s + len >= end || s[len] == '\n';
        if (!whole && space)
            len = space;
        else if (!whole && !len)
            len = 1;
        line[n++][len] = 0;
        s += len;
        if (s < end && *s == '\n')
            s++;
        else
            while (s < end && *s == ' ')
                s++;
    }
    return n;
}

/* A message, or a question with its button prompts (n of them, or none). The
 * first paragraph of text is the heading and the rest goes under it, smaller.
 * What fits the iPod's own "Connected" page is drawn exactly as that is; more
 * text, or prompts, take the smaller disc, and a long text takes its place. */
IR_SKY_FN void ir_sky_message(const struct ir_canvas *c, const char *title, int symbol, const char *text,
                              const struct ui_hint *hints, int n)
{
    static char head[2][IR_LINE_MAX], body[11][IR_LINE_MAX];
    const char *end = text + strlen(text), *stop = strchr(text, '\n');
    if (!stop)
        stop = end;
    int nh = ir_wrap(&UI_HEAD, text, stop, c->w - 28, head, 2), nb, h = 0;
    if (nh > 2) {                   /* too long to be a heading */
        nh = 0;
        stop = text;
    }
    while (*stop == '\n')
        stop++;
    nb = ir_wrap(&UI_SMALL, stop, end, c->w - 28, body, 11);
    int room = c->h - (n > 0 ? IR_SKY_FOOT_H : 0) - IR_SKY_BAR_H;
    int words = nh * 20 + 4, mid = c->w / 2, fits = 0, y;
    /* A tool's own words can be any length: show what there is room for. */
    while (fits < nb && fits < 11 && words + h + (body[fits][0] ? 16 : 7) <= room - 8)
        h += body[fits++][0] ? 16 : 7;
    if (fits < nb && fits > 0) {
        char *last = body[fits - 1];
        size_t len = strlen(last);
        snprintf(last + (len > IR_LINE_MAX - 4 ? IR_LINE_MAX - 4 : len), 4, "...");
    }
    nb = fits;
    words = nh * 20 + (nh && nb ? 4 : 0) + h;

    ir_sky_page(c, title);
    if (n == 0 && nh == 1 && nb <= 1) {
        IR_SKY_IMAGE(c, mid - IR_SKY_DISC_W / 2, 100 - IR_SKY_DISC_H / 2, DISC);
        const uint8_t *a = symbol == IR_SYM_SYNC ? IR_SKY_ARROW[0] : IR_SKY_SYMBOL_BIG[symbol - 1];
        int s = symbol == IR_SYM_SYNC ? IR_SKY_ARROW_W : IR_SKY_BIG;
        for (int i = 0; i < s * s; i++)
            if (a[i])
                ir_osos_blend(c->px, c->w, c->h, mid - s / 2 + i % s, 100 - s / 2 + i / s, 0x000000u, a[i]);
        ir_text_centred(c, &UI_HEAD, mid, IR_STATUS_BASE, head[0], 0xFFFFFFu, c->w - 24);
        if (nb)
            ir_text_centred(c, &UI_SMALL, mid, IR_STATUS_BASE + 19, body[0], 0xF0F0F0u, c->w - 16);
        return;
    }
    if (IR_SKY_SMALL_H + 12 + words <= room - 14) {
        /* A question keeps its disc in one place, so a page after another
         * does not make it jump; a page without prompts is centred. */
        int top = n > 0 ? IR_SKY_BAR_H + 8 : IR_SKY_BAR_H + (room - IR_SKY_SMALL_H - 12 - words) / 2;
        const uint8_t *a = symbol == IR_SYM_SYNC ? IR_SKY_ARROW_LITTLE : IR_SKY_SYMBOL_LITTLE[symbol - 1];
        IR_SKY_IMAGE(c, mid - IR_SKY_SMALL_W / 2, top, SMALL);
        for (int i = 0; i < IR_SKY_LITTLE * IR_SKY_LITTLE; i++)
            if (a[i])
                ir_osos_blend(c->px, c->w, c->h, mid - IR_SKY_LITTLE / 2 + i % IR_SKY_LITTLE,
                              top + (IR_SKY_SMALL_H - IR_SKY_LITTLE) / 2 + i / IR_SKY_LITTLE, 0x000000u, a[i]);
        y = top + IR_SKY_SMALL_H + 12;
    } else
        y = IR_SKY_BAR_H + (room - words) / 2;
    for (int i = 0; i < nh; i++, y += 20)
        ir_text_centred(c, &UI_HEAD, mid, y + 14, head[i], 0xFFFFFFu, c->w - 24);
    if (nh && nb)
        y += 4;
    for (int i = 0; i < nb; y += body[i++][0] ? 16 : 7)
        ir_text_centred(c, &UI_SMALL, mid, y + 11, body[i], 0xF0F0F0u, c->w - 24);
    if (n > 0)
        ir_sky_foot(c, hints, n);
}

/* The dots that say which page of n is showing. */
IR_SKY_FN void ir_sky_dots(const struct ir_canvas *c, int page, int n)
{
    int x = c->w / 2 - (n * 13 - 7) / 2;
    for (int i = 0; i < n; i++, x += 13) {
        if (i == page)
            IR_SKY_IMAGE(c, x, 220, DOT_ON);
        else
            IR_SKY_IMAGE(c, x, 220, DOT_OFF);
    }
}

/* About, first page: the logo on its band with the used and free space, and
 * the capacity bar. */
IR_SKY_FN void ir_sky_capacity(const struct ir_canvas *c, const char *title, const char *used,
                               const char *free_text, int used_pct)
{
    ir_sky_page(c, title);
    IR_SKY_IMAGE(c, 0, 61, BAND);
    ir_boot_logo(c->px, c->w, c->h, c->w, c->w / 2 - IR_BOOT_LOGO_W / 2, 40);
    ir_text_centred(c, &UI_TITLE, 68, 84, used, 0xFFFFFFu, 110);
    ir_text_centred(c, &UI_TITLE, 252, 84, free_text, 0xFFFFFFu, 110);
    IR_SKY_BAR3(c, 13, 136, 294, CAP);
    if (used_pct > 0)
        IR_SKY_BAR3(c, 13, 136, 294 * (used_pct > 100 ? 100 : used_pct) / 100, USED);
}

/* About, a page of label and value lines. */
IR_SKY_FN void ir_sky_facts(const struct ir_canvas *c, const char *title,
                            const char *const label[], const char *const value[], int n)
{
    ir_sky_page(c, title);
    for (int i = 0; i < n; i++) {
        int base = 58 + i * 26, w = ir_text_width(&UI_TITLE, value[i]);
        if (w > 190)
            w = 190;
        ir_text(c, &UI_TITLE, 20, base, label[i], 0xFFFFFFu, 100);
        ir_text(c, &UI_TITLE, 300 - w, base, value[i], 0xFFFFFFu, w);
    }
}

/* The login podium-ssh prints: "Name: value" lines as an About page, and any
 * other line as a note under them. */
IR_SKY_FN void ir_sky_login(const struct ir_canvas *c, const char *title, const char *text)
{
    static char name[6][IR_LINE_MAX], val[6][IR_LINE_MAX], line[3][IR_LINE_MAX];
    const char *label[6], *value[6];
    char note[200] = "";
    int n = 0;
    for (const char *s = text; *s; s += *s == '\n') {
        int len = (int)strcspn(s, "\n");
        const char *colon = memchr(s, ':', (size_t)len);
        if (colon && colon - s < 14 && colon[1] == ' ' && n < 6) {
            snprintf(name[n], sizeof name[n], "%.*s", (int)(colon - s), s);
            snprintf(val[n], sizeof val[n], "%.*s", len - (int)(colon - s) - 2, colon + 2);
            label[n] = name[n];
            value[n] = val[n];
            n++;
        } else if (len) {
            size_t at = strlen(note);
            snprintf(note + at, sizeof note - at, "%s%.*s", at ? " " : "", len, s);
        }
        s += len;
    }
    if (!n) {
        ir_sky_message(c, title, IR_SYM_ALERT, note, NULL, 0);
        return;
    }
    ir_sky_facts(c, title, label, value, n);
    int lines = ir_wrap(&UI_SMALL, note, note + strlen(note), c->w - 40, line, 3);
    for (int i = 0; i < lines && i < 3; i++)
        ir_text(c, &UI_SMALL, 20, 58 + n * 26 + 6 + i * 16, line[i], 0xF0F0F0u, c->w - 40);
}

/* What a running tool has said about its progress. Tools print
 *   @download DONE TOTAL NAME    bytes so far, bytes in all (0: not known)
 *   @progress PERCENT TEXT       any other step
 * and everything else is their answer. */
struct ir_progress {
    int pct;                    /* 0 to 100, or -1 while there is no measure */
    char doing[96], detail[96];
    long long mark_ms, mark_bytes;  /* where the current speed sample started */
    double speed;               /* bytes a second, smoothed; 0: not known yet */
};

/* The unit that suits total bytes, and how many bytes it is. */
IR_SKY_FN const char *ir_size_unit(long long total, double *per)
{
    *per = total >= 1000000000LL ? 1e9 : total >= 1000000LL ? 1e6 : 1e3;
    return total >= 1000000000LL ? "GB" : total >= 1000000LL ? "MB" : "KB";
}

/* Take one line of a tool's output; returns 1 when it was about progress. */
IR_SKY_FN int ir_progress_line(struct ir_progress *g, const char *line, long long now_ms)
{
    int pct, at = 0;
    long long got, total;
    if (sscanf(line, "@progress %d %n", &pct, &at) >= 1) {
        g->pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
        if (at && line[at])
            snprintf(g->doing, sizeof g->doing, "%s", line + at);
        g->detail[0] = 0;
        g->mark_ms = 0;
        return 1;
    }
    if (sscanf(line, "@download %lld %lld %n", &got, &total, &at) < 2 || !at)
        return strncmp(line, "@", 1) == 0;
    snprintf(g->doing, sizeof g->doing, "Downloading %s", line + at);
    if (!g->mark_ms || got < g->mark_bytes) {       /* a new file */
        g->mark_ms = now_ms;
        g->mark_bytes = got;
        g->speed = 0;
    } else if (now_ms - g->mark_ms >= 1000) {
        double s = (double)(got - g->mark_bytes) * 1000.0 / (double)(now_ms - g->mark_ms);
        g->speed = g->speed > 0 ? g->speed * 0.7 + s * 0.3 : s;
        g->mark_ms = now_ms;
        g->mark_bytes = got;
    }
    double per, sper;
    const char *unit = ir_size_unit(total > 0 ? total : got, &per);
    const char *sunit = ir_size_unit((long long)g->speed, &sper);
    char size[40], left[32] = "";
    if (total > 0) {
        g->pct = got >= total ? 100 : (int)(got * 100 / total);
        snprintf(size, sizeof size, "%.1f of %.1f %s", got / per, total / per, unit);
    } else {
        g->pct = -1;
        snprintf(size, sizeof size, "%.1f %s", got / per, unit);
    }
    if (g->speed < 1) {
        snprintf(g->detail, sizeof g->detail, "%s", size);
        return 1;
    }
    if (total > got) {
        long s = (long)((double)(total - got) / g->speed + 0.5);
        if (s < 60)
            snprintf(left, sizeof left, ", %ld second%s left", s < 1 ? 1 : s, s <= 1 ? "" : "s");
        else if (s < 3600)
            snprintf(left, sizeof left, ", %ld minute%s left", (s + 30) / 60, (s + 30) / 60 == 1 ? "" : "s");
        else
            snprintf(left, sizeof left, ", over an hour left");
    }
    snprintf(g->detail, sizeof g->detail, "%s, %.1f %s/s%s", size, g->speed / sper, sunit, left);
    return 1;
}

/* Draw it: the working page with the bar when there is a measure. */
IR_SKY_FN void ir_progress_draw(const struct ir_canvas *c, const char *title,
                                const struct ir_progress *g, long long now_ms)
{
    ir_sky_working(c, title, g->doing, g->detail[0] ? g->detail : NULL, g->pct, (int)(now_ms / 120));
}

#endif
