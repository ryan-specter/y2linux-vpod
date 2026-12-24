/*
 * iridium-x11.h - self-contained raw Unix-socket X11 toolkit and software 2D
 * renderer for compact Iridium desktop applications.
 *
 * Uses the X11 wire protocol over /tmp/.X11-unix/XN (no libX11, GTK, Qt, or
 * Python dependencies) and Source Sans 3 glyphs from podium-ui-font.h, keeping
 * static desktop binaries under ~150 KB and <1 MB RSS on Y2Linux/Alpine.
 * Also supports headless off-screen rendering for host PPM verification.
 */
#ifndef IRIDIUM_X11_H
#define IRIDIUM_X11_H

#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "podium-ui-font.h"

/* Iridium light theme palette (XRGB8888). */
#define IX_BG       0xF4F5F7u
#define IX_CARD     0xFFFFFFu
#define IX_TEXT     0x16181Cu
#define IX_DIM      0x5D636Cu
#define IX_BORDER   0xD0D5DDu
#define IX_RULE     0x9EA3AAu
#define IX_ACCENT   0x1764DCu
#define IX_ACC_TOP  0x4C95FFu
#define IX_BTN      0xE4E7ECu
#define IX_WHITE    0xFFFFFFu
#define IX_OK       0x157F3Bu
#define IX_WARN     0xB54708u
#define IX_ERR      0xB42318u

enum ix_ev_type {
    IX_EV_NONE = 0,
    IX_EV_EXPOSE,
    IX_EV_CLICK,
    IX_EV_WHEEL_UP,
    IX_EV_WHEEL_DOWN,
    IX_EV_KEY,
    IX_EV_CLOSE
};

enum ix_key {
    IXK_NONE = 0,
    IXK_CHAR,
    IXK_BACKSPACE,
    IXK_ENTER,
    IXK_ESC,
    IXK_UP,
    IXK_DOWN,
    IXK_LEFT,
    IXK_RIGHT,
    IXK_TAB
};

struct ix_event {
    enum ix_ev_type type;
    int x, y;
    enum ix_key key;
    char ch;
};

struct ix_app {
    int fd;
    int headless;
    uint32_t root, base, win, gc;
    uint32_t atom_wm_protocols, atom_wm_delete;
    int scr_w, scr_h, w, h, maxreq;
    int min_kc, max_kc, ks_per_kc;
    uint32_t *keymap;
    uint32_t *px;
};

static inline void ix_p16(uint8_t *b, int v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static inline void ix_p32(uint8_t *b, uint32_t v) { ix_p16(b, (int)(v & 0xffff)); ix_p16(b + 2, (int)(v >> 16)); }
static inline int ix_g16(const uint8_t *b) { return b[0] | (b[1] << 8); }
static inline uint32_t ix_g32(const uint8_t *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static inline int ix_write_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; return -1; }
        p += n; len -= (size_t)n;
    }
    return 0;
}

static inline int ix_read_all(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    while (len) {
        ssize_t n = read(fd, p, len);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; return -1; }
        p += n; len -= (size_t)n;
    }
    return 0;
}

static inline uint32_t ix_intern(struct ix_app *a, const char *name)
{
    size_t slen = strlen(name);
    size_t pad = (4 - (slen & 3)) & 3;
    uint8_t buf[128];
    if (8 + slen + pad > sizeof(buf)) return 0;
    memset(buf, 0, 8 + slen + pad);
    buf[0] = 16; /* InternAtom */
    buf[1] = 0;  /* only_if_exists = false */
    ix_p16(buf + 2, (int)(2 + (slen + pad) / 4));
    ix_p16(buf + 4, (int)slen);
    memcpy(buf + 8, name, slen);
    if (ix_write_all(a->fd, buf, 8 + slen + pad) < 0) return 0;
    for (;;) {
        uint8_t rep[32];
        if (ix_read_all(a->fd, rep, 32) < 0) return 0;
        if (rep[0] == 1) {
            uint32_t ex = ix_g32(rep + 4);
            while (ex--) { uint32_t d; ix_read_all(a->fd, &d, 4); }
            return ix_g32(rep + 8);
        }
    }
}

static inline void ix_set_prop_str(struct ix_app *a, uint32_t prop, uint32_t type,
                                   const char *data, size_t len)
{
    size_t pad = (4 - (len & 3)) & 3;
    uint8_t *buf = calloc(1, 24 + len + pad);
    if (!buf) return;
    buf[0] = 18; /* ChangeProperty */
    buf[1] = 0;  /* Replace */
    ix_p16(buf + 2, (int)(6 + (len + pad) / 4));
    ix_p32(buf + 4, a->win);
    ix_p32(buf + 8, prop);
    ix_p32(buf + 12, type);
    buf[16] = 8;
    ix_p32(buf + 20, (uint32_t)len);
    memcpy(buf + 24, data, len);
    ix_write_all(a->fd, buf, 24 + len + pad);
    free(buf);
}

static inline void ix_load_keymap(struct ix_app *a)
{
    int count = a->max_kc - a->min_kc + 1;
    if (count <= 0 || count > 256) return;
    uint8_t req[8] = { 101, 0, 2, 0 }; /* GetKeyboardMapping */
    req[4] = (uint8_t)a->min_kc;
    req[5] = (uint8_t)count;
    if (ix_write_all(a->fd, req, 8) < 0) return;
    for (;;) {
        uint8_t rep[32];
        if (ix_read_all(a->fd, rep, 32) < 0) return;
        if (rep[0] == 1) {
            a->ks_per_kc = rep[1];
            size_t words = ix_g32(rep + 4);
            a->keymap = calloc(words ? words : 1, 4);
            if (words && ix_read_all(a->fd, a->keymap, words * 4) < 0) {
                free(a->keymap); a->keymap = NULL;
            } else if (a->keymap) {
                for (size_t i = 0; i < words; i++)
                    a->keymap[i] = ix_g32((uint8_t *)&a->keymap[i]);
            }
            return;
        }
    }
}

/* Open a managed X11 window of size w x h (centered on screen). */
static inline int ix_open(struct ix_app *a, const char *title, const char *wclass, int w, int h)
{
    memset(a, 0, sizeof(*a));
    a->fd = -1;
    a->w = w;
    a->h = h;
    a->px = calloc((size_t)w * h, 4);
    if (!a->px) return -1;

    const char *disp = getenv("DISPLAY");
    int dnum = (disp && disp[0] == ':') ? atoi(disp + 1) : 0;
    char sock[108];
    snprintf(sock, sizeof(sock), "/tmp/.X11-unix/X%d", dnum);

    a->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (a->fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock);
    uint8_t hello[12] = { 'l', 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, rep[8];
    if (connect(a->fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        ix_write_all(a->fd, hello, sizeof(hello)) < 0 ||
        ix_read_all(a->fd, rep, sizeof(rep)) < 0 || rep[0] != 1) {
        close(a->fd); a->fd = -1;
        return -1;
    }

    size_t slen = (size_t)ix_g16(rep + 6) * 4;
    uint8_t *s = malloc(slen);
    if (!s || ix_read_all(a->fd, s, slen) < 0) {
        free(s); close(a->fd); a->fd = -1; return -1;
    }
    a->base = ix_g32(s + 4);
    a->maxreq = ix_g16(s + 18) * 4;
    a->min_kc = s[20];
    a->max_kc = s[21 + 0]; /* note byte 20 min, byte 21? check std setup layout */
    /* Standard X11 ConnSetup: offset 4=rid_base, 16=vlen, 18=maxreq/4, 20=nscreens,
     * 21=nformats, 24=min-keycode, 25=max-keycode! */
    a->min_kc = s[24];
    a->max_kc = s[25];
    int vlen = ix_g16(s + 16), nformats = s[21];
    const uint8_t *scr = s + 32 + ((vlen + 3) & ~3) + 8 * nformats;
    a->root = ix_g32(scr);
    a->scr_w = ix_g16(scr + 20);
    a->scr_h = ix_g16(scr + 22);
    free(s);

    a->win = a->base | 1;
    a->gc = a->base | 2;
    int wx = (a->scr_w > w) ? (a->scr_w - w) / 2 : 0;
    int wy = (a->scr_h > h + 36) ? (a->scr_h - 36 - h) / 2 : 0;

    /* CreateWindow: CWBackPixel (0x2) | CWEventMask (0x800). */
    uint8_t cw[40];
    memset(cw, 0, sizeof(cw));
    cw[0] = 1; ix_p16(cw + 2, 10);
    ix_p32(cw + 4, a->win); ix_p32(cw + 8, a->root);
    ix_p16(cw + 12, wx); ix_p16(cw + 14, wy);
    ix_p16(cw + 16, w); ix_p16(cw + 18, h);
    ix_p16(cw + 20, 0); ix_p16(cw + 22, 1); /* InputOutput */
    ix_p32(cw + 24, 0);                     /* CopyFromParent */
    ix_p32(cw + 28, 0x0002u | 0x0800u);
    ix_p32(cw + 32, IX_BG);
    ix_p32(cw + 36, 0x00000001u /* KeyPress */ | 0x00000004u /* ButtonPress */ |
                    0x00008000u /* Exposure */ | 0x00020000u /* StructureNotify */);
    uint8_t gc[16] = { 55, 0, 4, 0 };
    ix_p32(gc + 4, a->gc); ix_p32(gc + 8, a->win); ix_p32(gc + 12, 0);
    if (ix_write_all(a->fd, cw, sizeof(cw)) < 0 || ix_write_all(a->fd, gc, sizeof(gc)) < 0) {
        close(a->fd); a->fd = -1; return -1;
    }

    a->atom_wm_protocols = ix_intern(a, "WM_PROTOCOLS");
    a->atom_wm_delete = ix_intern(a, "WM_DELETE_WINDOW");
    if (a->atom_wm_protocols && a->atom_wm_delete) {
        uint8_t cp[28];
        memset(cp, 0, sizeof(cp));
        cp[0] = 18; cp[1] = 0; ix_p16(cp + 2, 7);
        ix_p32(cp + 4, a->win); ix_p32(cp + 8, a->atom_wm_protocols);
        ix_p32(cp + 12, 4 /* ATOM */); cp[16] = 32;
        ix_p32(cp + 20, 1); ix_p32(cp + 24, a->atom_wm_delete);
        ix_write_all(a->fd, cp, sizeof(cp));
    }
    if (title) ix_set_prop_str(a, 39 /* WM_NAME */, 31 /* STRING */, title, strlen(title));
    if (wclass) {
        char cls[96];
        size_t cl = strlen(wclass);
        if (cl + cl + 2 <= sizeof(cls)) {
            memcpy(cls, wclass, cl + 1);
            memcpy(cls + cl + 1, wclass, cl + 1);
            ix_set_prop_str(a, 67 /* WM_CLASS */, 31, cls, (cl + 1) * 2);
        }
    }

    ix_load_keymap(a);

    uint8_t map[8] = { 8, 0, 2, 0 };
    ix_p32(map + 4, a->win);
    ix_write_all(a->fd, map, sizeof(map));
    return 0;
}

static inline int ix_open_headless(struct ix_app *a, int w, int h)
{
    memset(a, 0, sizeof(*a));
    a->fd = -1;
    a->headless = 1;
    a->w = w;
    a->h = h;
    a->px = calloc((size_t)w * h, 4);
    return a->px ? 0 : -1;
}

static inline void ix_close(struct ix_app *a)
{
    if (a->fd >= 0) close(a->fd);
    a->fd = -1;
    free(a->keymap); a->keymap = NULL;
    free(a->px); a->px = NULL;
}

/* Flush backbuffer px[0..w*h) to the X11 window via chunked ZPixmap PutImage. */
static inline void ix_present(struct ix_app *a)
{
    if (a->headless || a->fd < 0) return;
    int rows = (a->maxreq > 64) ? (a->maxreq - 24) / (a->w * 4) : 16;
    if (rows < 1) rows = 1;
    for (int y = 0; y < a->h && a->fd >= 0; y += rows) {
        int n = a->h - y < rows ? a->h - y : rows;
        size_t bytes = (size_t)a->w * n * 4;
        uint8_t hd[24] = { 72, 2 }; /* PutImage ZPixmap */
        ix_p16(hd + 2, (int)(6 + bytes / 4));
        ix_p32(hd + 4, a->win); ix_p32(hd + 8, a->gc);
        ix_p16(hd + 12, a->w); ix_p16(hd + 14, n);
        ix_p16(hd + 16, 0); ix_p16(hd + 18, y);
        hd[20] = 0; hd[21] = 24;
        if (ix_write_all(a->fd, hd, sizeof(hd)) < 0 ||
            ix_write_all(a->fd, a->px + (size_t)y * a->w, bytes) < 0) {
            close(a->fd); a->fd = -1;
        }
    }
}

static inline int ix_save_ppm(const struct ix_app *a, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6 %d %d 255\n", a->w, a->h);
    for (int i = 0; i < a->w * a->h; i++) {
        uint32_t v = a->px[i];
        fputc((int)((v >> 16) & 0xff), f);
        fputc((int)((v >> 8) & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* Poll up to timeout_ms for next X11 event. Returns 1 with ev, 0 on timeout, -1 on EOF. */
static inline int ix_poll_event(struct ix_app *a, int timeout_ms, struct ix_event *ev)
{
    memset(ev, 0, sizeof(*ev));
    if (a->headless || a->fd < 0) return -1;
    for (;;) {
        struct pollfd pfd = { .fd = a->fd, .events = POLLIN };
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr < 0 && errno == EINTR) continue;
        if (pr < 0) return -1;
        if (pr == 0) return 0;

        uint8_t msg[32];
        if (ix_read_all(a->fd, msg, 32) < 0) return -1;
        uint8_t code = msg[0] & 0x7fu;
        if (code == 12 /* Expose */ && msg[16] == 0) {
            ev->type = IX_EV_EXPOSE;
            return 1;
        }
        if (code == 33 /* ClientMessage */) {
            uint32_t atom = ix_g32(msg + 8);
            uint32_t d0 = ix_g32(msg + 12);
            if (atom == a->atom_wm_protocols && d0 == a->atom_wm_delete) {
                ev->type = IX_EV_CLOSE;
                return 1;
            }
        }
        if (code == 4 /* ButtonPress */) {
            uint8_t btn = msg[1];
            ev->x = (int16_t)ix_g16(msg + 24);
            ev->y = (int16_t)ix_g16(msg + 26);
            if (btn == 1) { ev->type = IX_EV_CLICK; return 1; }
            if (btn == 4) { ev->type = IX_EV_WHEEL_UP; return 1; }
            if (btn == 5) { ev->type = IX_EV_WHEEL_DOWN; return 1; }
        }
        if (code == 2 /* KeyPress */) {
            int kc = msg[1];
            uint16_t state = (uint16_t)ix_g16(msg + 28);
            ev->type = IX_EV_KEY;
            if (a->keymap && kc >= a->min_kc && kc <= a->max_kc && a->ks_per_kc >= 2) {
                int idx = (kc - a->min_kc) * a->ks_per_kc;
                int shift = (state & 1) ? 1 : 0;
                uint32_t ks = a->keymap[idx + shift];
                if (!ks) ks = a->keymap[idx];
                if (ks >= 0x20 && ks <= 0x7e) {
                    ev->key = IXK_CHAR;
                    ev->ch = (char)ks;
                } else if (ks == 0xff08) ev->key = IXK_BACKSPACE;
                else if (ks == 0xff0d || ks == 0xff8d) ev->key = IXK_ENTER;
                else if (ks == 0xff1b) ev->key = IXK_ESC;
                else if (ks == 0xff51) ev->key = IXK_LEFT;
                else if (ks == 0xff52 || ks == 0xff55) ev->key = IXK_UP;
                else if (ks == 0xff53) ev->key = IXK_RIGHT;
                else if (ks == 0xff54 || ks == 0xff56) ev->key = IXK_DOWN;
                else if (ks == 0xff09) ev->key = IXK_TAB;
                else ev->type = IX_EV_NONE;
                if (ev->type == IX_EV_KEY) return 1;
            }
        }
        /* Continue draining non-handled events until timeout=0 or next event. */
        timeout_ms = 0;
    }
}

/* ---- 2D drawing primitives ---- */

static inline void ix_fill(struct ix_app *a, int x, int y, int w, int h, uint32_t c)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > a->w ? a->w : x + w;
    int y1 = y + h > a->h ? a->h : y + h;
    for (int r = y0; r < y1; r++)
        for (int k = x0; k < x1; k++)
            a->px[(size_t)r * a->w + k] = c;
}

static inline void ix_box(struct ix_app *a, int x, int y, int w, int h, uint32_t fillc, uint32_t borderc)
{
    ix_fill(a, x, y, w, h, borderc);
    if (w > 2 && h > 2) ix_fill(a, x + 1, y + 1, w - 2, h - 2, fillc);
}

static inline void ix_vgrad(struct ix_app *a, int x, int y, int w, int h, uint32_t top, uint32_t bot)
{
    for (int r = 0; r < h; r++) {
        unsigned t = h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0;
        uint32_t c = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            unsigned ca = (top >> sh) & 0xff, cb = (bot >> sh) & 0xff;
            c |= ((ca * (255 - t) + cb * t + 127) / 255) << sh;
        }
        ix_fill(a, x, y + r, w, 1, c);
    }
}

static inline void ix_blend(struct ix_app *a, int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= a->w || y >= a->h || !alpha) return;
    uint32_t *p = &a->px[(size_t)y * a->w + x], d = *p, o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        unsigned ca = (d >> sh) & 0xff, cb = (rgb >> sh) & 0xff;
        o |= ((ca * (255 - alpha) + cb * alpha + 127) / 255) << sh;
    }
    *p = o;
}

static inline int ix_text_w(const struct ui_font *f, const char *s)
{
    int w = 0;
    for (; s && *s; s++) {
        int ch = (unsigned char)*s;
        if (ch < 32 || ch > 126) ch = '?';
        w += f->glyphs[ch - 32].advance;
    }
    return w;
}

static inline int ix_text(struct ix_app *a, const struct ui_font *f, int x, int y,
                          const char *s, uint32_t rgb, int max_w)
{
    char buf[192];
    snprintf(buf, sizeof(buf), "%s", s ? s : "");
    if (max_w > 0 && ix_text_w(f, buf) > max_w) {
        int n = (int)strlen(buf);
        while (n > 0) {
            buf[--n] = 0;
            char tmp[192];
            snprintf(tmp, sizeof(tmp), "%.180s...", buf);
            if (ix_text_w(f, tmp) <= max_w) {
                snprintf(buf, sizeof(buf), "%s", tmp);
                break;
            }
        }
    }
    for (const char *c = buf; *c; c++) {
        int ch = (unsigned char)*c;
        if (ch < 32 || ch > 126) ch = '?';
        const struct ui_glyph *g = &f->glyphs[ch - 32];
        const uint8_t *cov = f->data + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int k = 0; k < g->w; k++)
                ix_blend(a, x + g->left + k, y + g->top + r, rgb, cov[r * g->w + k]);
        x += g->advance;
    }
    return x;
}

struct ix_rect { int x, y, w, h; };

static inline int ix_hit(struct ix_rect r, int px, int py)
{
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

static inline void ix_btn(struct ix_app *a, struct ix_rect r, const char *lbl, int primary, int active)
{
    if (primary) {
        ix_vgrad(a, r.x, r.y, r.w, r.h, IX_ACC_TOP, IX_ACCENT);
    } else if (active) {
        ix_box(a, r.x, r.y, r.w, r.h, IX_ACCENT, IX_ACCENT);
    } else {
        ix_box(a, r.x, r.y, r.w, r.h, IX_CARD, IX_BORDER);
    }
    uint32_t ink = (primary || active) ? IX_WHITE : IX_TEXT;
    int tw = ix_text_w(&UI_SMALL, lbl);
    ix_text(a, &UI_SMALL, r.x + (r.w - tw) / 2, r.y + r.h / 2 + 5, lbl, ink, r.w - 8);
}

#endif /* IRIDIUM_X11_H */
