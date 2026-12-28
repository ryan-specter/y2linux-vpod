/*
 * iridium-entry.h - text entry with the wheel: the iPod's own keyboard, for Iridium.
 *
 * The guest's Search floats a glossy black tray over the bottom of the screen
 * with the text so far in a white field, a strip of letters and a blue lens on
 * the chosen one. This draws the same tray from the same bitmaps, at the same
 * places to the pixel, for every Iridium screen that asks for text (Wi-Fi
 * passwords, names, searches). Its sets of characters and its buttons are those
 * of the Better Keyboard extension for RepriseOS.
 *
 * The page keeps a struct ir_entry, draws it with ir_entry_screen() or
 * ir_entry_tray(), hands every key to ir_entry_key() and asks ir_entry_held()
 * when IR_ENTRY_WAIT ran out. Menu is the page's own. Next always types a space, as on the iPod's
 * own keyboard (Better Keyboard does the same); Center on the Done key
 * finishes the text. Holding OK never finishes it or changes what a press typed.
 *
 * Include linux/input.h, sys/ioctl.h, iridium-list.h and iridium-charset.h first.
 */
#ifndef IRIDIUM_ENTRY_H
#define IRIDIUM_ENTRY_H

#define IR_ENTRY_BLINK  280             /* ms the cursor is there, and then not */
#define IR_ENTRY_HOLD   700             /* ms after which a button counts as held */
#define IR_ENTRY_ANIM_FRAMES 8          /* the tray rises and falls in eight frames */
#define IR_ENTRY_ANIM_STEP   30         /* milliseconds between frames */

/* Whether the cursor is there now, and how long until that changes (ms). */
#define IR_ENTRY_CARET(now) ((now) / IR_ENTRY_BLINK % 2 == 0)
#define IR_ENTRY_WAIT(now)  ((int)(IR_ENTRY_BLINK - (now) % IR_ENTRY_BLINK))

/* Keys of a strip that are no characters. */
#define IR_KEY_DELETE   '\b'
#define IR_KEY_DONE     '\n'

/* A text that is being typed. */
struct ir_entry {
    char *text;                         /* the page's, always ended */
    int size, len;
    int set, pick;                      /* the set, and the key under the lens */
    int live;                           /* a search whose results follow every letter:
                                         * capitals that type small letters, no key to
                                         * delete or to finish */
    int down;                           /* Previous, the only button that acts when held */
    long long since;
};

/* Draw one of the bar's 3-slices at its own height. */
#define IR_ENTRY_SLICE(cv, left, top, width, ART) \
    ir_osos_slice3((cv)->px, (cv)->w, (cv)->h, left, top, width, IR_OSOS_##ART##_H, IR_OSOS_##ART##_CAP, \
                   IR_OSOS_##ART##_H, IR_OSOS_##ART##_L, IR_OSOS_##ART##_L_A, IR_OSOS_##ART##_M, \
                   IR_OSOS_##ART##_M_A, IR_OSOS_##ART##_R, IR_OSOS_##ART##_R_A)

/* The end of s that fits in max px, so the newest letter stays in view. */
IR_LIST_FN const char *ir_text_tail(const struct ui_font *f, const char *s, int max)
{
    while (*s && ir_text_width(f, s) > max)
        s++;
    return s;
}

/* Start with what text holds, in one of the sets. */
IR_LIST_FN void ir_entry_open(struct ir_entry *e, char *text, size_t size, int set)
{
    *e = (struct ir_entry){ .text = text, .size = (int)size, .len = (int)strlen(text), .set = set };
}

/* The keys of the strip: a character each, and the two above. */
IR_LIST_FN const char *ir_entry_keys(const struct ir_entry *e)
{
    static char keys[48];
    snprintf(keys, sizeof keys, e->live ? "%s " : "%s %c%c", IR_CHARSET_SETS[e->set],
             IR_KEY_DELETE, IR_KEY_DONE);
    return keys;
}

/* What stands on a key. */
IR_LIST_FN const char *ir_entry_label(char key)
{
    static char one[2];
    one[0] = key;
    return key == ' ' ? "space" : key == IR_KEY_DELETE ? "delete" : key == IR_KEY_DONE ? "Done" : one;
}

/* A key's width, from its own left to the next one's. */
IR_LIST_FN int ir_entry_key_w(char key)
{
    return ir_text_width(&UI_KEY, ir_entry_label(key)) + 4;
}

IR_LIST_FN void ir_entry_type(struct ir_entry *e, char c)
{
    if (e->len + 1 >= e->size)
        return;
    e->text[e->len++] = c;
    e->text[e->len] = 0;
}

/* Take the last letter away, which may be more than one byte long. */
IR_LIST_FN void ir_entry_delete(struct ir_entry *e)
{
    while (e->len && (e->text[--e->len] & 0xC0) == 0x80) { }
    e->text[e->len] = 0;
}

/* A key was pressed (its evdev code). The wheel moves the lens and stops at
 * both ends, Center types, Next finishes a text field (or types a space in a
 * live search), Previous deletes and Play/Pause brings the next set. Returns 1
 * when the text is finished. */
IR_LIST_FN int ir_entry_key(struct ir_entry *e, int code, long long now)
{
    const char *keys = ir_entry_keys(e);
    char key = keys[e->pick];
    int last = (int)strlen(keys) - 1;

    e->down = code == KEY_LEFT ? code : 0;
    e->since = now;
    switch (code) {
    case KEY_UP: e->pick--; break;
    case KEY_DOWN: e->pick++; break;
    case KEY_PAGEUP: e->pick -= 4; break;
    case KEY_PAGEDOWN: e->pick += 4; break;
    case KEY_ENTER:
        if (key == IR_KEY_DONE)
            return 1;
        if (key == IR_KEY_DELETE) {
            ir_entry_delete(e);
        } else if (e->live) {
            ir_entry_type(e, key >= 'A' && key <= 'Z' ? (char)(key + 'a' - 'A') : key);
        } else {
            ir_entry_type(e, key);
            e->set = ir_charset_after_char(e->set, key);
        }
        break;
    case KEY_RIGHT: case KEY_NEXTSONG:
        ir_entry_type(e, ' ');
        break;
    case KEY_LEFT: ir_entry_delete(e); break;
    case KEY_PLAYPAUSE:
        e->set = (e->set + 1) % IR_CHARSET_COUNT;
        if (e->live && !e->set)
            e->set = 1;
        e->pick = 0;
        break;
    default: break;
    }
    if (e->pick < 0)
        e->pick = 0;
    if (e->pick > last)
        e->pick = last;
    return 0;
}

/* Is Previous, the only button that acts when held, still down? A long press
 * empties the text. Center and Next never act on a hold: their press is the
 * only event that types a character or finishes the entry. fd: the page's n
 * input devices. */
IR_LIST_FN int ir_entry_held(struct ir_entry *e, const int *fd, int n, long long now)
{
    int down = 0, code = e->down;

    if (!code)
        return 0;
    for (int i = 0; i < n && !down; i++) {
        unsigned char keys[KEY_MAX / 8 + 1] = { 0 };
        down = ioctl(fd[i], EVIOCGKEY(sizeof keys), keys) >= 0 && (keys[code / 8] >> code % 8 & 1);
    }
    if (down && now - e->since < IR_ENTRY_HOLD)
        return 0;
    e->down = 0;
    if (!down)
        return 0;
    e->len = 0;
    e->text[0] = 0;
    return 0;
}

/* The tray's offset for an opening step: 0 is at rest, frames is fully below the
 * bottom edge. Eased out as the iPod's Search tray opens. */
IR_LIST_FN int ir_entry_anim_in(int step, int frames)
{
    if (step <= 0)
        return IR_OSOS_OVERLAY_H;
    if (step >= frames)
        return 0;
    int p = 64 - ((frames - step) * (frames - step) * 64) / (frames * frames);
    return IR_OSOS_OVERLAY_H - (IR_OSOS_OVERLAY_H * p) / 64;
}

/* The tray's offset for a closing step, the reverse of ir_entry_anim_in. */
IR_LIST_FN int ir_entry_anim_out(int step, int frames)
{
    return IR_OSOS_OVERLAY_H - ir_entry_anim_in(step, frames);
}

/* Draw the tray over the page: the end of shown (the text, or stars for it), the
 * cursor, and the strip. The strip stands still while the lens walks over it and
 * moves only when the lens would leave it. */
IR_LIST_FN void ir_entry_tray_at(const struct ir_canvas *c, const struct ir_entry *e, const char *shown,
                                 long long now, int offset)
{
    enum { TRAY_W = 280, INSET = 21, FIELD_X = 7, FIELD_W = 67, STRIP_X = 84, STRIP_W = 189, H = 26 };
    static int scroll;
    uint32_t well[STRIP_W * H];
    const struct ir_canvas strip = { well, STRIP_W, H };
    const char *keys = ir_entry_keys(e);
    int left = (c->w - TRAY_W) / 2, top = c->h - IR_OSOS_OVERLAY_H + offset, x, w;

    IR_ENTRY_SLICE(c, left, top, TRAY_W, OVERLAY);
    top += INSET;
    IR_ENTRY_SLICE(c, left + FIELD_X, top, FIELD_W, FIELD);
    x = ir_text(c, &UI_KEY, left + FIELD_X + 4, top + 19,
                ir_text_tail(&UI_KEY, shown, FIELD_W - 10), 0x000000u, FIELD_W - 10);
    for (int r = 4; IR_ENTRY_CARET(now) && r < 21; r++)
        ir_osos_put(c->px, c->w, c->h, x, top + r, 0x424142u);

    left += STRIP_X;
    ir_osos_option_themed(c->px, c->w, c->h, left, top, STRIP_W, 0, 1);
    x = 0;
    for (int i = 0; i < e->pick; i++)
        x += ir_entry_key_w(keys[i]);
    w = ir_entry_key_w(keys[e->pick]) + 4;
    if (scroll > x)
        scroll = x;
    if (scroll < x + w - STRIP_W)
        scroll = x + w - STRIP_W;
    /* On a canvas of its own, whose edges cut the letters at both ends. */
    int r0 = top < 0 ? -top : 0;
    int r1 = top + H > c->h ? c->h - top : H;
    if (r0 < 0) r0 = 0;
    if (r1 > H) r1 = H;
    for (int r = r0; r < r1; r++)
        memcpy(well + r * STRIP_W, c->px + (top + r) * c->w + left, STRIP_W * sizeof *well);
    x = -scroll;
    for (int i = 0; keys[i] && x < STRIP_W; i++, x += w) {
        w = ir_entry_key_w(keys[i]);
        if (i == e->pick)
            ir_osos_option_themed(well, STRIP_W, H, x, 0, w + 4, 1, 1);
        ir_text(&strip, &UI_KEY, x + 4, 19, ir_entry_label(keys[i]), 0xFFFFFFu, w);
    }
    for (int r = r0; r < r1; r++)
        memcpy(c->px + (top + r) * c->w + left, well + r * STRIP_W, STRIP_W * sizeof *well);
}

IR_LIST_FN void ir_entry_tray(const struct ir_canvas *c, const struct ir_entry *e, const char *shown,
                              long long now)
{
    ir_entry_tray_at(c, e, shown, now, 0);
}

/* Draw the whole screen. title names what is asked for, hint explains it while
 * nothing is typed (may be NULL). secret shows stars, because a password is read
 * over a shoulder; the lens still shows the letter being chosen. search puts the
 * magnifying glass of the guest's Search row there. */
IR_LIST_FN void ir_entry_screen_at(const struct ir_canvas *c, const char *title, const char *heading,
                                   const char *hint, const struct ir_entry *e, int secret, int search,
                                   long long now, int offset)
{
    const struct iridium_palette *pal = iridium_theme_current();
    int x = search ? IR_TALL_TEXT : 12, room = c->w - x - 12;
    const char *shown = e->text;
    char stars[80], next[24];

    if (secret) {
        int n = e->len < (int)sizeof stars - 1 ? e->len : (int)sizeof stars - 1;
        memset(stars, '*', (size_t)n);
        stars[n] = 0;
        shown = stars;
    }
    for (int i = 0; i < c->w * c->h; i++)
        c->px[i] = pal->ground;
    ir_title_bar(c, c->w, title);

    /* the row: what is asked for, and the text in full */
    if (search) {
        const uint16_t *icon = iridium_theme_is_dark() ? IR_OSOS_SEARCH_DARK : IR_OSOS_SEARCH;
        for (int i = 0; i < IR_OSOS_TILE * IR_OSOS_TILE; i++)
            ir_osos_put(c->px, c->w, c->h, i % IR_OSOS_TILE, IR_LIST_TOP + i / IR_OSOS_TILE,
                        ir_osos_rgb565(icon[i]));
    }
    ir_text(c, &UI_ROW, x, 43, heading ? heading : title, pal->ink, room);
    if (shown[0])
        ir_text(c, &UI_SMALL, x, 60, ir_text_tail(&UI_SMALL, shown, room), pal->ink_soft, room);
    else if (hint)
        ir_text(c, &UI_SMALL, x, 60, hint, pal->ink_soft, room);
    for (int k = search ? IR_OSOS_TILE : 0; k < c->w; k++)
        ir_osos_put(c->px, c->w, c->h, k, IR_LIST_TOP + IR_OSOS_TILE - 1, pal->row_div);

    /* what the buttons do */
    snprintf(next, sizeof next, "{PLAY}: %s", IR_CHARSET_NAMES[(e->set + 1) % IR_CHARSET_COUNT]);
    ir_text(c, &UI_SMALL, 60, 118, next, pal->ink_soft, 100);
    ir_text(c, &UI_SMALL, 172, 118, "{NEXT}: space", pal->ink_soft, 140);
    ir_text(c, &UI_SMALL, 60, 138, "{PREV}: delete", pal->ink_soft, 100);
    ir_text(c, &UI_SMALL, 172, 138, e->live ? "{OK}: type" : "{BACK}: options", pal->ink_soft, 140);

    ir_entry_tray_at(c, e, shown, now, offset);
}

IR_LIST_FN void ir_entry_screen(const struct ir_canvas *c, const char *title, const char *heading,
                                const char *hint, const struct ir_entry *e, int secret, int search,
                                long long now)
{
    ir_entry_screen_at(c, title, heading, hint, e, secret, search, now, 0);
}

#endif
