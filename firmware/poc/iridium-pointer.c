/*
 * iridium-pointer: the click wheel as mouse and keyboard for the desktop.
 *
 * The Y2 has no touch screen and no USB host port, so the desktop's only
 * local input is the wheel and its five buttons. This program reads them
 * and drives a virtual mouse and a virtual keyboard through uinput, which
 * the desktop's X server opens like any other evdev devices:
 *
 *   Menu / Play        move the pointer up / down     (the four buttons are a
 *   Left / Right       move it left / right            D-pad; holding speeds up)
 *   wheel              scroll (a fast turn scrolls three steps)
 *   Center, press      left click
 *   Center + D-pad     drag (the button stays down until Center is let go)
 *   Center, held       a small menu by the pointer: Secondary click (a right
 *                      click where the pointer is), Type here (the keyboard),
 *                      Leave desktop. The wheel chooses, Center takes, Menu
 *                      closes.
 *   Menu + Play, 2 s   leave the desktop (the program exits with status 0)
 *
 * It also routes the desktop's sound, as the iPod front end does for the
 * guests: the speaker, or the headphones while a plug is in the jack (or the
 * output chosen in Music plays on: "speaker" or "headphones" in
 * /data/podium/audio-route), at a level suited to each.
 *
 * Type here raises the keyboard dock over the bottom of the screen. It is
 * drawn natively at the screen's own 480x360, in the OSOS Search tray style
 * of the Iridium menu: a glossy black bar, a white field with the text so
 * far, a dark strip of keys and a blue lens on the chosen key. The wheel
 * moves the lens, Center types the key into the focused window, Left is
 * Backspace, Right a space and Play switches the set (abc, ABC, 123,
 * and a keys set: Enter, Tab, Esc, Del, Left, Right, Up, Down). Menu closes
 * the keyboard. The dock slides up from the bottom edge when it opens.
 *
 * The menu and the keyboard are drawn by this program as small X windows that
 * float above the others (override-redirect), in the Iridium menu's style,
 * through a minimal X11 client over the X server's socket: no toolkit is
 * needed in the desktop's root. Nothing else reads the buttons while the
 * desktop runs, so the devices are grabbed.
 *
 * Usage: iridium-pointer [--x-socket PATH]
 *   PATH  the X server's socket (default
 *         /data/iridium/desktop/tmp/.X11-unix/X0); the server may start after
 *         this program, the connection is made when it is first needed
 * On start it prints two lines on stdout, the mouse's and the keyboard's
 * event nodes (e.g. /dev/input/event6), and closes stdout, so the launcher
 * can point X at them.
 * Exit: 0 after Menu + Play held or SIGTERM, 1 on a setup error.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include "iridium-charset.h"
#include "iridium-click.h"
#include "iridium-volume.h"
#include "podium-ui-font.h"
#include "podium-button-glyphs.h"
#include "iridium-power.h"

#define MAX_INPUTS      16
#define LEAVE_MS        2000    /* Menu + Play held: leave the desktop */
#define MENU_HOLD_MS    600     /* Center held this long: the menu */
#define HUD_TIMEOUT_MS  1400    /* Auto-hide transient Volume / status HUD */
#define VOICE_HUD_MS    4000    /* Default auto-hide for transient voice banner */
#define TICK_MS         16      /* movement and holds run at ~60 Hz */
#define BIT(a, n)       ((a)[(n) / 8] & (1u << ((n) % 8)))
#define DEFAULT_SOCKET  "/data/iridium/desktop/tmp/.X11-unix/X0"
#define RUN_DIR         "/run/iridium"
#define TYPE_FIFO       RUN_DIR "/type.fifo"
#define HUD_FIFO        RUN_DIR "/hud.fifo"
#define VOICE_CMD_FIFO  RUN_DIR "/voice.cmd"

static volatile sig_atomic_t g_stop;

/* SIGTERM/SIGINT: leave the loop and remove the virtual devices. */
static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* Monotonic milliseconds. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- uinput: the virtual mouse and keyboard ---- */

/* Send one event to a virtual device. */
static void emit(int fd, int type, int code, int value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = (unsigned short)type;
    ev.code = (unsigned short)code;
    ev.value = value;
    if (write(fd, &ev, sizeof ev) < 0) { /* the X server reads it or it is lost */ }
}

/* End one batch of events. */
static void syn(int fd) { emit(fd, EV_SYN, SYN_REPORT, 0); }

/* The event node (/dev/input/eventN) of the uinput device fd, or "". */
static void node_of(int fd, char *node, size_t len)
{
    char sys[64] = "", dir[128];
    node[0] = 0;
    if (ioctl(fd, UI_GET_SYSNAME(sizeof sys), sys) < 0)
        return;
    snprintf(dir, sizeof dir, "/sys/devices/virtual/input/%s", sys);
    for (int tries = 0; tries < 50 && !node[0]; tries++) {
        DIR *d = opendir(dir);
        struct dirent *e;
        while (d && (e = readdir(d)))
            if (!strncmp(e->d_name, "event", 5)) snprintf(node, len, "/dev/input/%.200s", e->d_name);
        if (d) closedir(d);
        if (!node[0]) usleep(20000);
    }
}

/* Create a uinput device named name with the given setup; returns its fd. */
static int make_device(const char *name, int product, void (*setup)(int))
{
    struct uinput_setup us;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        /* uinput is Iridium's module on this kernel: load it once */
        if (system("insmod /data/podium/kmod/uinput.ko 2>/dev/null") != 0) { /* loaded or missing */ }
        fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    }
    if (fd < 0) return -1;
    setup(fd);
    memset(&us, 0, sizeof us);
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;          /* the Linux Foundation's id, as uinput devices use */
    us.id.product = (unsigned short)product;
    snprintf(us.name, sizeof us.name, "%s", name);
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* The mouse: three buttons, motion and both wheels. */
static void mouse_setup(int fd)
{
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
}

/* The keyboard: every key a US layout needs for printable ASCII, plus the
 * editing and arrow keys. */
static void keyboard_setup(int fd)
{
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (int k = KEY_ESC; k <= KEY_DELETE; k++)
        ioctl(fd, UI_SET_KEYBIT, k);
}

/* Printable ASCII on a US keyboard: the key and whether Shift is needed. */
static int ascii_key(int c, int *shift)
{
    static const char *lower = "abcdefghijklmnopqrstuvwxyz";
    static const int letters[26] = {
        KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
        KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z };
    static const int digits[10] = { KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9 };
    static const struct { char c; int key, shift; } sym[] = {
        { ' ', KEY_SPACE, 0 }, { '!', KEY_1, 1 }, { '@', KEY_2, 1 }, { '#', KEY_3, 1 },
        { '$', KEY_4, 1 }, { '%', KEY_5, 1 }, { '^', KEY_6, 1 }, { '&', KEY_7, 1 },
        { '*', KEY_8, 1 }, { '(', KEY_9, 1 }, { ')', KEY_0, 1 }, { '-', KEY_MINUS, 0 },
        { '_', KEY_MINUS, 1 }, { '=', KEY_EQUAL, 0 }, { '+', KEY_EQUAL, 1 },
        { '[', KEY_LEFTBRACE, 0 }, { '{', KEY_LEFTBRACE, 1 }, { ']', KEY_RIGHTBRACE, 0 },
        { '}', KEY_RIGHTBRACE, 1 }, { ';', KEY_SEMICOLON, 0 }, { ':', KEY_SEMICOLON, 1 },
        { '\'', KEY_APOSTROPHE, 0 }, { '"', KEY_APOSTROPHE, 1 }, { '`', KEY_GRAVE, 0 },
        { '~', KEY_GRAVE, 1 }, { '\\', KEY_BACKSLASH, 0 }, { '|', KEY_BACKSLASH, 1 },
        { ',', KEY_COMMA, 0 }, { '<', KEY_COMMA, 1 }, { '.', KEY_DOT, 0 }, { '>', KEY_DOT, 1 },
        { '/', KEY_SLASH, 0 }, { '?', KEY_SLASH, 1 },
    };
    *shift = 0;
    if (c >= 'a' && c <= 'z') return letters[strchr(lower, c) - lower];
    if (c >= 'A' && c <= 'Z') { *shift = 1; return letters[c - 'A']; }
    if (c >= '0' && c <= '9') return digits[c - '0'];
    for (size_t i = 0; i < sizeof sym / sizeof sym[0]; i++)
        if (sym[i].c == c) { *shift = sym[i].shift; return sym[i].key; }
    return -1;
}

/* Press and release key (with Shift when shift) on the keyboard device. */
static void tap(int kfd, int key, int shift)
{
    if (shift) { emit(kfd, EV_KEY, KEY_LEFTSHIFT, 1); syn(kfd); }
    emit(kfd, EV_KEY, key, 1); syn(kfd);
    emit(kfd, EV_KEY, key, 0); syn(kfd);
    if (shift) { emit(kfd, EV_KEY, KEY_LEFTSHIFT, 0); syn(kfd); }
}

/* Open every input device that has the Y2's navigation keys or the wheel's
 * up/down keys (not our own); returns how many were opened. */
static int open_inputs(int *fds)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) && n < MAX_INPUTS) {
        char path[300];
        unsigned char keys[KEY_MAX / 8 + 1];
        if (strncmp(e->d_name, "event", 5)) continue;
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(keys, 0, sizeof keys);
        char name[128] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (strstr(name, "Iridium") || ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 ||
            !(BIT(keys, KEY_ENTER) || BIT(keys, KEY_UP) || BIT(keys, KEY_PLAYPAUSE) ||
              BIT(keys, KEY_VOLUMEUP) || BIT(keys, KEY_VOLUMEDOWN))) {
            close(fd);
            continue;
        }
        ioctl(fd, EVIOCGRAB, 1);
        fds[n++] = fd;
    }
    closedir(d);
    return n;
}

/* ---- sound: the speaker or the headphones ---- */

#define AUDIO_ROUTE "/data/podium/audio-route"
/* Master for each output, in dB: the speaker's comfortable top and a quiet
 * headphone level (the headphone amplifier is loud at full scale); apps set
 * their own volume below these. */
#define SPEAKER_DB    "-12dB"
#define HEADPHONE_DB  "-30dB"

/* Run amixer on card 0 with sset NAME VALUE (output discarded). */
static void amixer(const char *name, const char *value)
{
    char cmd[128];
    snprintf(cmd, sizeof cmd, "amixer -q -c 0 sset '%s' '%s' >/dev/null 2>&1", name, value);
    if (system(cmd) != 0) { /* a missing control is not fatal */ }
}

/* Route the sound: headphones when plugged is 1, else the speaker; a choice
 * in the route file wins over the jack. Track state in s.headphones and apply
 * the owner's persisted volume level (iridium-volume.h) safely per output. */
static int g_headphones;

static void audio_route(int plugged)
{
    char line[64] = "";
    FILE *f = fopen(AUDIO_ROUTE, "re");
    if (f) { if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); }
    if (!strncmp(line, "speaker", 7)) plugged = 0;
    else if (!strncmp(line, "headphones", 10)) plugged = 1;
    g_headphones = plugged ? 1 : 0;
    amixer("Speaker", g_headphones ? "off" : "on");
    amixer("Headphone", g_headphones ? "on" : "off");
    iridium_vol_apply(iridium_vol_load(), g_headphones);
}

/* The headphone jack's input device (a switch), or -1; the route is set
 * from its state now. */
static int open_jack(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int fd = -1;
    while (d && (e = readdir(d)) && fd < 0) {
        char path[300], name[128] = "";
        if (strncmp(e->d_name, "event", 5)) continue;
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int k = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (k < 0) continue;
        ioctl(k, EVIOCGNAME(sizeof name - 1), name);
        if (strstr(name, "Headphone")) fd = k; else close(k);
    }
    if (d) closedir(d);
    unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1];
    memset(sw, 0, sizeof sw);
    if (fd >= 0) ioctl(fd, EVIOCGSW(sizeof sw), sw);
    audio_route(fd >= 0 && ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
                             (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1));
    return fd;
}

/* ---- a minimal X11 client: one floating window drawn with PutImage ---- */

static struct {
    int fd;                     /* the connection, -1 when none */
    uint32_t root, base, win, gc;
    int width, height;          /* the screen */
    int maxreq;                 /* the largest request, in bytes */
    int shown, wx, wy, ww, wh;  /* the window's state */
} X = { .fd = -1 };
static const char *g_socket = DEFAULT_SOCKET;

/* Write all of len bytes. */
static int x_write(const void *b, size_t len)
{
    const uint8_t *p = b;
    while (len) {
        ssize_t n = write(X.fd, p, len);
        if (n <= 0) { if (errno == EINTR) continue; return -1; }
        p += n; len -= (size_t)n;
    }
    return 0;
}

/* Read exactly len bytes. */
static int x_read(void *b, size_t len)
{
    uint8_t *p = b;
    while (len) {
        ssize_t n = read(X.fd, p, len);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; return -1; }
        p += n; len -= (size_t)n;
    }
    return 0;
}

static void put16(uint8_t *b, int v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *b, uint32_t v) { put16(b, (int)(v & 0xffff)); put16(b + 2, (int)(v >> 16)); }
static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static int get16(const uint8_t *b) { return b[0] | b[1] << 8; }

/* Drop the connection (the server went away). */
static void x_drop(void)
{
    if (X.fd >= 0) close(X.fd);
    X.fd = -1;
    X.shown = 0;
}

/* Connect, read the setup, and make the window and its GC. 0 on success. */
static int x_connect(void)
{
    struct sockaddr_un a;
    uint8_t hdr[12] = { 'l', 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, rep[8];
    if (X.fd >= 0) return 0;
    X.fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (X.fd < 0) return -1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", g_socket);
    if (connect(X.fd, (struct sockaddr *)&a, sizeof a) < 0 || x_write(hdr, sizeof hdr) < 0 ||
        x_read(rep, sizeof rep) < 0 || rep[0] != 1) {
        x_drop();
        return -1;
    }
    size_t len = (size_t)get16(rep + 6) * 4;
    uint8_t *s = malloc(len);
    if (!s || x_read(s, len) < 0) { free(s); x_drop(); return -1; }
    X.base = get32(s + 4);
    X.maxreq = get16(s + 18) * 4;
    int vlen = get16(s + 16), nformats = s[21];
    const uint8_t *scr = s + 32 + ((vlen + 3) & ~3) + 8 * nformats;
    X.root = get32(scr);
    X.width = get16(scr + 20);
    X.height = get16(scr + 22);
    free(s);
    X.win = X.base | 1;
    X.gc = X.base | 2;
    /* CreateWindow: InputOutput, CopyFromParent visual, a black background
     * and override-redirect (no window manager frame, always on top). */
    uint8_t cw[40];
    memset(cw, 0, sizeof cw);
    cw[0] = 1; cw[1] = 0; put16(cw + 2, 10);
    put32(cw + 4, X.win); put32(cw + 8, X.root);
    put16(cw + 12, 0); put16(cw + 14, 0); put16(cw + 16, 16); put16(cw + 18, 16);
    put16(cw + 20, 0); put16(cw + 22, 1); put32(cw + 24, 0);
    put32(cw + 28, 0x0002 | 0x0200);    /* back-pixel, override-redirect */
    put32(cw + 32, 0); put32(cw + 36, 1);
    uint8_t gc[16] = { 55, 0, 4, 0 };
    put32(gc + 4, X.gc); put32(gc + 8, X.win); put32(gc + 12, 0);
    if (x_write(cw, sizeof cw) < 0 || x_write(gc, sizeof gc) < 0) { x_drop(); return -1; }
    return 0;
}

/* The pointer's position on the screen (QueryPointer); 0 on success. */
static int x_pointer(int *px, int *py)
{
    uint8_t q[8] = { 38, 0, 2, 0 }, r[32];
    put32(q + 4, X.root);
    if (x_write(q, sizeof q) < 0) { x_drop(); return -1; }
    for (;;) {                              /* skip events and errors until the reply */
        if (x_read(r, sizeof r) < 0) { x_drop(); return -1; }
        if (r[0] == 1) break;
    }
    if (get32(r + 4)) { uint8_t skip[256]; size_t n = get32(r + 4) * 4; while (n) { size_t k = n > 256 ? 256 : n; if (x_read(skip, k) < 0) { x_drop(); return -1; } n -= k; } }
    *px = (int16_t)get16(r + 16);
    *py = (int16_t)get16(r + 18);
    return 0;
}

/* Place the window at (x, y) with size w x h, on top, and show it. */
static void x_place(int x, int y, int w, int h)
{
    uint8_t c[32] = { 12, 0, 8, 0 };
    put32(c + 4, X.win);
    put16(c + 8, 0x01 | 0x02 | 0x04 | 0x08 | 0x40);  /* x, y, width, height, stack-mode */
    put32(c + 12, (uint32_t)x); put32(c + 16, (uint32_t)y);
    put32(c + 20, (uint32_t)w); put32(c + 24, (uint32_t)h);
    put32(c + 28, 0);                                 /* Above */
    uint8_t m[8] = { 8, 0, 2, 0 };
    put32(m + 4, X.win);
    if (x_write(c, sizeof c) < 0 || x_write(m, sizeof m) < 0) { x_drop(); return; }
    X.shown = 1; X.wx = x; X.wy = y; X.ww = w; X.wh = h;
}

/* Hide the window. */
static void x_hide(void)
{
    uint8_t m[8] = { 10, 0, 2, 0 };
    if (X.fd < 0 || !X.shown) return;
    put32(m + 4, X.win);
    if (x_write(m, sizeof m) < 0) x_drop();
    X.shown = 0;
}

/* Draw the w x h XRGB picture into the window (PutImage in bands that fit
 * the server's request limit). */
static void x_image(const uint32_t *px, int w, int h)
{
    int rows = (X.maxreq - 24) / (w * 4);
    if (rows < 1) rows = 1;
    for (int y = 0; y < h && X.fd >= 0; y += rows) {
        int n = h - y < rows ? h - y : rows;
        size_t bytes = (size_t)w * n * 4;
        uint8_t hd[24] = { 72, 2 };
        put16(hd + 2, (int)(6 + bytes / 4));
        put32(hd + 4, X.win); put32(hd + 8, X.gc);
        put16(hd + 12, w); put16(hd + 14, n); put16(hd + 16, 0); put16(hd + 18, y);
        hd[20] = 0; hd[21] = 24;
        if (x_write(hd, sizeof hd) < 0 || x_write(px + (size_t)y * w, bytes) < 0) x_drop();
    }
}

/* ---- drawing, in the Iridium menu's style ---- */

#define C_GROUND   0xF4F5F7u
#define C_INK      0x16181Cu
#define C_SOFT     0x5D636Cu
#define C_RULE     0x9EA3AAu
#define C_SEL_TOP  0x4C95FFu
#define C_SEL_BOT  0x1764DCu
#define C_ON_SEL   0xFFFFFFu

static uint32_t g_px[480 * 360];
static int g_w, g_h;

/* Fill a rectangle of the picture. */
static void fill(int x, int y, int w, int h, uint32_t c)
{
    for (int r = y < 0 ? 0 : y; r < y + h && r < g_h; r++)
        for (int k = x < 0 ? 0 : x; k < x + w && k < g_w; k++)
            g_px[r * g_w + k] = c;
}

/* Mix two colours, alpha 0-255 toward b. */
static uint32_t mix(uint32_t a, uint32_t b, unsigned t)
{
    uint32_t o = 0;
    for (int s = 0; s <= 16; s += 8)
        o |= ((((a >> s) & 255) * (255 - t) + ((b >> s) & 255) * t + 127) / 255) << s;
    return o;
}

/* A vertical gradient. */
static void vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bot)
{
    for (int r = 0; r < h; r++)
        fill(x, y + r, w, 1, mix(top, bot, h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0));
}

/* Text width in pixels. */
static int text_w(const struct ui_font *f, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        int c = (unsigned char)*s;
        w += f->glyphs[(c < 32 || c > 126 ? '?' : c) - 32].advance;
    }
    return w;
}

/* Draw text with its baseline at y. */
static void text(const struct ui_font *f, int x, int y, const char *s, uint32_t ink)
{
    for (; *s; s++) {
        int c = (unsigned char)*s;
        const struct ui_glyph *g = &f->glyphs[(c < 32 || c > 126 ? '?' : c) - 32];
        const uint8_t *cov = f->data + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int k = 0; k < g->w; k++) {
                int px = x + g->left + k, py = y + g->top + r;
                if (px >= 0 && py >= 0 && px < g_w && py < g_h && cov[r * g->w + k])
                    g_px[py * g_w + px] = mix(g_px[py * g_w + px], ink, cov[r * g->w + k]);
            }
        x += g->advance;
    }
}

/* Width and draw for one solar button glyph in UI_SMALL hints, baseline-aligned. */
static int btn_w(int which, int h)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    return (g->w * h + g->h / 2) / g->h;
}

static void btn_draw(int which, int x, int baseline, int h, uint32_t ink)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    int w = btn_w(which, h), top = baseline - 11;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            unsigned a = g->data[(dy * g->h / h) * g->w + dx * g->w / w];
            int px = x + dx, py = top + dy;
            if (a && px >= 0 && py >= 0 && px < g_w && py < g_h)
                g_px[py * g_w + px] = mix(g_px[py * g_w + px], ink, a);
        }
}

/* Show the picture at a place near the pointer (below-right when there is
 * room, else above or to the left), on screen. */
static void show_near_pointer(void)
{
    int px = X.width / 2, py = X.height / 2;
    if (x_pointer(&px, &py) < 0) return;
    int x = px + 14, y = py + 14;
    if (x + g_w > X.width) x = px - g_w - 6;
    if (y + g_h > X.height) y = py - g_h - 6;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (!X.shown || X.wx != x || X.wy != y || X.ww != g_w || X.wh != g_h)
        x_place(x, y, g_w, g_h);
    x_image(g_px, g_w, g_h);
}

/* Show the picture centred near the top edge (used by transient HUDs). */
static void show_top_centre(void)
{
    int x = (X.width - g_w) / 2, y = 12;
    if (x < 0) x = 0;
    if (!X.shown || X.wx != x || X.wy != y || X.ww != g_w || X.wh != g_h)
        x_place(x, y, g_w, g_h);
    x_image(g_px, g_w, g_h);
}

/* The Center-hold menu. */
static const char *const MENU_ITEMS[] = { "Secondary click", "Type here", "Voice input", "Leave desktop" };
#define N_MENU 4

/* Draw a floating top-center volume bar HUD (pct 0-100) without stealing focus. */
static void draw_vol_hud(int pct)
{
    char lbl[32];
    if (x_connect() < 0) return;
    g_w = 240; g_h = 56;
    fill(0, 0, g_w, g_h, C_RULE);
    fill(1, 1, g_w - 2, g_h - 2, C_GROUND);
    snprintf(lbl, sizeof lbl, "%s volume: %d%%", g_headphones ? "Headphone" : "Speaker", pct);
    text(&UI_SMALL, 12, 23, lbl, C_INK);
    fill(12, 34, g_w - 24, 10, 0xDCE0E6u);
    int fw = ((g_w - 24) * pct) / 100;
    if (fw > 0) vgrad(12, 34, fw, 10, C_SEL_TOP, C_SEL_BOT);
    show_top_centre();
}

/* A compact padlock drawn at (x, y), 28 x 34 pixels. */
static void draw_lock_icon(int x, int y, uint32_t ink)
{
    for (int yy = 0; yy <= 13; yy++) {
        for (int xx = 6; xx <= 30; xx++) {
            int dx = xx - 18, dy = yy - 13;
            int d2 = dx * dx + dy * dy;
            if (d2 <= 121 && d2 >= 64)
                fill(x + xx, y + yy, 1, 1, ink);
        }
    }
    fill(x + 6, y + 8, 3, 10, ink);
    fill(x + 27, y + 8, 3, 10, ink);
    fill(x + 4, y + 15, 28, 20, ink);
    fill(x + 15, y + 21, 5, 8, C_GROUND);
}

/* Persistent top-centre banner while the desktop is locked. */
static void draw_lock_hud(void)
{
    if (x_connect() < 0) return;
    g_w = 300; g_h = 64;
    fill(0, 0, g_w, g_h, C_RULE);
    fill(1, 1, g_w - 2, g_h - 2, C_GROUND);
    vgrad(1, 1, 5, g_h - 2, C_SEL_TOP, C_SEL_BOT);
    draw_lock_icon(14, 14, C_INK);
    text(&UI_SMALL, 52, 28, "Input locked", C_INK);
    text(&UI_SMALL, 52, 48, "Press Power to unlock", C_SOFT);
    show_top_centre();
}

/* Draw a two-line top-center voice/assistant notification HUD banner. */
static void draw_text_hud(const char *title, const char *sub)
{
    char tbuf[48], sbuf[64];
    if (x_connect() < 0) return;
    snprintf(tbuf, sizeof tbuf, "%s", title);
    snprintf(sbuf, sizeof sbuf, "%s", sub);
    while (*tbuf && text_w(&UI_SMALL, tbuf) > 336) tbuf[strlen(tbuf) - 1] = 0;
    while (*sbuf && text_w(&UI_SMALL, sbuf) > 336) sbuf[strlen(sbuf) - 1] = 0;
    g_w = 360; g_h = sbuf[0] ? 58 : 36;
    fill(0, 0, g_w, g_h, C_RULE);
    fill(1, 1, g_w - 2, g_h - 2, C_GROUND);
    vgrad(1, 1, 5, g_h - 2, C_SEL_TOP, C_SEL_BOT);
    text(&UI_SMALL, 14, 24, tbuf, C_INK);
    if (sbuf[0]) text(&UI_SMALL, 14, 46, sbuf, C_SOFT);
    show_top_centre();
}

/* Draw the menu with row sel selected and show it by the pointer. */
static void draw_menu(int sel)
{
    g_w = 210; g_h = N_MENU * 38 + 2;
    fill(0, 0, g_w, g_h, C_RULE);
    fill(1, 1, g_w - 2, g_h - 2, C_GROUND);
    for (int i = 0; i < N_MENU; i++) {
        int y = 1 + i * 38;
        if (i == sel) vgrad(1, y, g_w - 2, 38, C_SEL_TOP, C_SEL_BOT);
        text(&UI_SMALL, 14, y + 25, MENU_ITEMS[i], i == sel ? C_ON_SEL : C_INK);
    }
    show_near_pointer();
}

/* OSK_RENDER_BEGIN: the keyboard dock, native 480x360. Only the pixel
 * buffer and the text helpers are used, so this part can be built and
 * rendered on a host to check its look. */

#define OSK_W        480
#define OSK_H        156    /* the dock, bottom-anchored */
#define OSK_TRAY_X   24
#define OSK_TRAY_Y   52
#define OSK_TRAY_W   432
#define OSK_TRAY_H   84
#define OSK_FIELD_X  38     /* OSK_TRAY_X + 14 */
#define OSK_FIELD_Y  74     /* OSK_TRAY_Y + 22 */
#define OSK_FIELD_W  120
#define OSK_ROW_H    39     /* 1.5x the OSOS 26 px field and strip */
#define OSK_STRIP_X  170    /* OSK_FIELD_X + OSK_FIELD_W + 12 */
#define OSK_STRIP_W  272
#define OSK_KEY_H    33
#define OSK_KEY_W    24

/* The keys set, after the three character sets of Better Keyboard. */
static const struct { const char *label; int key; } KEYS[] = {
    { "Enter", KEY_ENTER }, { "Tab", KEY_TAB }, { "Esc", KEY_ESC }, { "Del", KEY_BACKSPACE },
    { "Left", KEY_LEFT }, { "Right", KEY_RIGHT }, { "Up", KEY_UP }, { "Down", KEY_DOWN },
};
#define N_KEYS (int)(sizeof KEYS / sizeof KEYS[0])
#define N_SETS (IR_CHARSET_COUNT + 1)
static const char *const SET_NAME[N_SETS] = { "abc", "ABC", "123", "keys" };

/* How many choices set has: characters, space, delete and the Enter glyph
 * (iridium-charset.h), or the keys of the extra keys set. */
static int osk_set_size(int set)
{
    return set == IR_CHARSET_COUNT ? N_KEYS : ir_charset_choices(set);
}

/* Width of one key: a letter is square; a word key fits its label. */
static int osk_key_w(int set, int idx)
{
    if (set == IR_CHARSET_COUNT) {
        int w = text_w(&UI_SMALL, KEYS[idx].label) + 16;
        return w < OSK_KEY_W ? OSK_KEY_W : w;
    }
    if (idx < (int)strlen(IR_CHARSET_SETS[set])) return OSK_KEY_W;
    if (idx == ir_charset_space_index(set)) return text_w(&UI_SMALL, "space") + 16;
    if (idx == ir_charset_delete_index(set)) return text_w(&UI_SMALL, "delete") + 16;
    return OSK_KEY_W;
}

/* Blend one pixel of the dock with coverage a (0-255). */
static void osk_blend(int x, int y, uint32_t c, unsigned a)
{
    if (x < 0 || y < 0 || x >= g_w || y >= g_h || !a) return;
    g_px[y * g_w + x] = a >= 255 ? c : mix(g_px[y * g_w + x], c, a);
}

/* A rounded rectangle with a vertical gradient and soft corners; a is the
 * shape's opacity (255 for solid). */
static void osk_rrect(int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned a)
{
    for (int j = 0; j < h; j++) {
        uint32_t c = mix(top, bot, h > 1 ? (unsigned)(j * 255 / (h - 1)) : 0);
        for (int i = 0; i < w; i++) {
            double dx = 0, dy = 0;
            unsigned cov = 255;
            if (i < r) dx = r - i - 0.5; else if (i >= w - r) dx = i - (w - r) + 0.5;
            if (j < r) dy = r - j - 0.5; else if (j >= h - r) dy = j - (h - r) + 0.5;
            if (dx > 0 && dy > 0) {
                double d = dx * dx + dy * dy, edge;
                if (d > (double)(r + 0.5) * (r + 0.5)) continue;
                edge = (double)r - sqrt(d) + 0.5;
                if (edge < 1) cov = edge <= 0 ? 0 : (unsigned)(edge * 255);
            }
            if (cov) osk_blend(x + i, y + j, c, a * cov / 255);
        }
    }
}

/* The Delete key's arrow: 10 x 10, drawn 15 x 11 and centred in its key. */
static int osk_delete_pixel(int sx, int sy)
{
    if (sx < 4) return sy >= 4 - sx && sy <= 4 + sx;
    if (sy == 4) return sx <= 9;
    return sx == 9 && sy >= 1 && sy <= 6;
}

static void osk_draw_delete(int cx, int top, uint32_t ink)
{
    for (int dy = 0; dy < 11; dy++)
        for (int dx = 0; dx < 15; dx++)
            if (osk_delete_pixel(dx * 10 / 15, dy * 10 / 11))
                osk_blend(cx - 8 + dx, top + 11 + dy, ink, 255);
}

/* The Return arrow of iridium-charset.h, 16 x 16 scaled to 24 x 24. */
static void osk_draw_enter(int x, int y, uint32_t ink)
{
    for (int dy = 0; dy < 24; dy++)
        for (int dx = 0; dx < 24; dx++) {
            unsigned a = IR_ENTER_GLYPH[(dy * 2 / 3) * IR_ENTER_GLYPH_W + dx * 2 / 3];
            if (a) osk_blend(x + dx, y + dy, ink, a);
        }
}

/* Draw the dock: two hint lines, then the OSOS Search tray: a glossy black
 * bar, the white field with the text so far, the dark strip of keys and the
 * blue lens over the chosen key. `first` is the strip's scroll position.
 * The dock is drawn native to the 480x360 screen, not scaled from 240p. */
static void osk_render(int set, int pos, const char *typed, int *first)
{
    const uint32_t white = 0xFFFFFFu, soft = 0x9CA3ADu;
    int y = OSK_TRAY_Y, n = osk_set_size(set), x, w, i;
    char hint[80];
    const char *shown = typed;

    g_w = OSK_W; g_h = OSK_H;
    fill(0, 0, g_w, g_h, 0x14161Au);
    fill(0, 0, g_w, 2, 0x363A42u);
    fill(0, 2, g_w, 1, 0x0B0C0Eu);

    {
        const int gh = 12;
        const char *s;
        x = 14;
        btn_draw(UG_OK, x, 21, gh, soft); x += btn_w(UG_OK, gh) + 2;
        s = ": type   "; text(&UI_SMALL, x, 21, s, soft); x += text_w(&UI_SMALL, s);
        btn_draw(UG_PREV, x, 21, gh, soft); x += btn_w(UG_PREV, gh) + 2;
        s = ": delete   "; text(&UI_SMALL, x, 21, s, soft); x += text_w(&UI_SMALL, s);
        btn_draw(UG_NEXT, x, 21, gh, soft); x += btn_w(UG_NEXT, gh) + 2;
        text(&UI_SMALL, x, 21, ": space", soft);

        x = 14;
        btn_draw(UG_PLAY, x, 39, gh, soft); x += btn_w(UG_PLAY, gh) + 2;
        snprintf(hint, sizeof hint, ": next set (%s > %s)   ",
                 SET_NAME[set], SET_NAME[(set + 1) % N_SETS]);
        text(&UI_SMALL, x, 39, hint, soft); x += text_w(&UI_SMALL, hint);
        btn_draw(UG_BACK, x, 39, gh, soft); x += btn_w(UG_BACK, gh) + 2;
        text(&UI_SMALL, x, 39, ": close", soft);
    }

    /* the tray: drop shadow, glossy body, rim light */
    osk_rrect(OSK_TRAY_X, y + 4, OSK_TRAY_W, OSK_TRAY_H, 13, 0x000000u, 0x000000u, 120);
    osk_rrect(OSK_TRAY_X, y, OSK_TRAY_W, OSK_TRAY_H, 12, 0x3D4147u, 0x0D0E10u, 255);
    osk_rrect(OSK_TRAY_X + 10, y + 1, OSK_TRAY_W - 20, 2, 1, 0xC6C8CAu, 0xA9ABAEu, 205);
    osk_rrect(OSK_TRAY_X + 10, y + OSK_TRAY_H - 3, OSK_TRAY_W - 20, 1, 0, 0x4B4D50u, 0x4B4D50u, 200);

    /* the field: white, soft inner shadow on the top edge, black text and
     * the blue caret after it; a long entry keeps its end in view */
    {
        int fy = OSK_FIELD_Y;
        osk_rrect(OSK_FIELD_X - 1, fy - 1, OSK_FIELD_W + 2, OSK_ROW_H + 2, 8, 0xA9ACB1u, 0x8F9298u, 255);
        osk_rrect(OSK_FIELD_X, fy, OSK_FIELD_W, OSK_ROW_H, 7, 0xFFFFFFu, 0xF3F4F6u, 255);
        osk_rrect(OSK_FIELD_X + 7, fy + 1, OSK_FIELD_W - 14, 2, 1, 0xC4C1C4u, 0xDAD8DAu, 190);
        while (*shown && text_w(&UI_ROW, shown) > OSK_FIELD_W - 14) shown++;
        text(&UI_ROW, OSK_FIELD_X + 7, fy + 27, shown, 0x101214u);
        fill(OSK_FIELD_X + 8 + text_w(&UI_ROW, shown), fy + 8, 2, 23, 0x2A7FD6u);
    }

    /* the strip: dark gradient with thin light edges; the strip moves only
     * when the chosen key would leave it, as the Search page does */
    {
        int sx = OSK_STRIP_X, sy = OSK_FIELD_Y, ky = sy + 3;
        osk_rrect(sx - 1, sy - 1, OSK_STRIP_W + 2, OSK_ROW_H + 2, 8, 0x2B2E2Du, 0x151716u, 255);
        osk_rrect(sx, sy, OSK_STRIP_W, OSK_ROW_H, 7, 0x313029u, 0x080C08u, 255);
        osk_rrect(sx + 6, sy, OSK_STRIP_W - 12, 1, 0, white, white, 28);
        osk_rrect(sx + 6, sy + OSK_ROW_H - 1, OSK_STRIP_W - 12, 1, 0, white, white, 28);

        if (*first > pos || *first >= n || *first < 0) *first = pos;
        for (;;) {
            int sum = 0;
            for (i = *first; i <= pos; i++) sum += osk_key_w(set, i);
            if (sum <= OSK_STRIP_W - 4 || *first >= pos) break;
            (*first)++;
        }
        for (x = sx + 2, i = *first; i < n; i++) {
            w = osk_key_w(set, i);
            if (x + w > sx + OSK_STRIP_W - 2) break;
            if (i == pos) {                         /* the blue lens */
                osk_rrect(x, ky, w, OSK_KEY_H, 6, 0x56B4DBu, 0x0A5AA8u, 255);
                osk_rrect(x + 2, ky + 1, w - 4, 2, 1, 0xDDEEF8u, 0x9FD0EAu, 120);
                osk_rrect(x + 2, ky + OSK_KEY_H - 3, w - 4, 1, 0, 0x063B6Eu, 0x063B6Eu, 160);
            }
            if (set == IR_CHARSET_COUNT) {
                const char *l = KEYS[i].label;
                text(&UI_SMALL, x + (w - text_w(&UI_SMALL, l)) / 2, ky + 22, l, white);
            } else if (i < ir_charset_space_index(set)) {
                char one[2] = { IR_CHARSET_SETS[set][i], 0 };
                text(&UI_HEAD, x + (w - text_w(&UI_HEAD, one)) / 2, ky + 25, one, white);
            } else if (i == ir_charset_space_index(set)) {
                const char *l = "space";
                text(&UI_SMALL, x + (w - text_w(&UI_SMALL, l)) / 2, ky + 22, l, white);
            } else if (i == ir_charset_delete_index(set)) {
                osk_draw_delete(x + w / 2, ky, white);
            } else {
                osk_draw_enter(x + (w - 24) / 2, ky + 4, white);
            }
            x += w;
        }
    }
}
/* OSK_RENDER_END */

/* Show the dock at the bottom of the screen. */
static void show_dock(void)
{
    int y = (X.height ? X.height : 360) - g_h;
    if (!X.shown || X.wx != 0 || X.wy != y || X.ww != g_w || X.wh != g_h)
        x_place(0, y, g_w, g_h);
    x_image(g_px, g_w, g_h);
}

/* Draw the keyboard dock as it is now. */
static void draw_osk(int set, int pos, const char *typed, int *first)
{
    if (x_connect() < 0) return;
    osk_render(set, pos, typed, first);
    show_dock();
}

/* Open the keyboard: draw it and slide the dock up from the bottom edge in
 * eight frames (240 ms), eased out, as the iPod's Search tray opens. */
static void osk_open(int set, int pos, const char *typed, int *first)
{
    int y0;
    if (x_connect() < 0) return;
    osk_render(set, pos, typed, first);
    y0 = (X.height ? X.height : 360) - g_h;
    for (int i = 1; i <= 8 && X.fd >= 0; i++) {
        int e = 64 - (8 - i) * (8 - i);            /* quad-out, times 64 */
        int dy = (g_h * (64 - e) + 32) / 64;
        x_place(0, y0 + dy, g_w, g_h);
        x_image(g_px, g_w, g_h);
        usleep(30000);
    }
    x_place(0, y0, g_w, g_h);
    x_image(g_px, g_w, g_h);
}

/* Close the keyboard: slide the dock back down below the bottom edge in
 * eight frames (240 ms), the reverse of osk_open. */
static void osk_close(int set, int pos, const char *typed, int *first)
{
    int y0;
    if (x_connect() < 0) return;
    osk_render(set, pos, typed, first);
    y0 = (X.height ? X.height : 360) - g_h;
    for (int i = 1; i <= 8 && X.fd >= 0; i++) {
        int dy = (g_h * i * i + 32) / 64;
        x_place(0, y0 + dy, g_w, g_h);
        x_image(g_px, g_w, g_h);
        usleep(30000);
    }
}

/* ---- the input state machine ---- */

enum mode { POINT, MENU, OSK };

static struct {
    enum mode mode;
    int up, down, left, right;      /* D-pad keys held */
    long long dpad_since;           /* when the current movement began */
    long long last_tick;
    double carry_x, carry_y;
    long long center_at;            /* Center down time, 0 when up */
    int dragging;                   /* the left button is down for a drag */
    int menu_shown;                 /* Center's hold opened the menu */
    int sel;                        /* menu row */
    int set, pos, first;            /* keyboard set, choice, strip start */
    char typed[96];                 /* typed since the keyboard opened */
    long long leave_since;          /* Menu + Play down since */
    long long hud_until;            /* monotonic ms when transient HUD auto-hides */
    int lock_shown;                 /* the Hold padlock window is up */
} s;

/* Move the pointer while D-pad keys are held: 80 px/s at first, rising to
 * 480 px/s after 1.5 s; computed from elapsed time (the kernel's 100 Hz
 * timer wakes the loop less often than it asks). */
static void move_tick(int mfd)
{
    long long t = now_ms();
    int dx = s.right - s.left, dy = s.down - s.up;
    if (!dx && !dy) { s.last_tick = 0; s.carry_x = s.carry_y = 0; return; }
    if (!s.last_tick) { s.last_tick = t; return; }
    long long held = t - s.dpad_since;
    double speed = 80.0 + (held > 1500 ? 400.0 : 400.0 * (double)held / 1500.0);
    double step = speed * (double)(t - s.last_tick) / 1000.0;
    s.last_tick = t;
    s.carry_x += dx * step;
    s.carry_y += dy * step;
    int mx = (int)s.carry_x, my = (int)s.carry_y;
    if (!mx && !my) return;
    s.carry_x -= mx; s.carry_y -= my;
    if (s.center_at && !s.dragging) {           /* Center held and moving: a drag */
        s.dragging = 1;
        emit(mfd, EV_KEY, BTN_LEFT, 1); syn(mfd);
    }
    if (mx) emit(mfd, EV_REL, REL_X, mx);
    if (my) emit(mfd, EV_REL, REL_Y, my);
    syn(mfd);
}

/* Type choice pos of set set. */
static void osk_type(int kfd)
{
    char c;
    int shift, key;
    size_t n;

    if (s.set == IR_CHARSET_COUNT) {
        key = KEYS[s.pos].key;
        tap(kfd, key, 0);
        if (key == KEY_BACKSPACE && s.typed[0]) s.typed[strlen(s.typed) - 1] = 0;
        return;
    }
    if (s.pos == ir_charset_enter_index(s.set)) {   /* the Return glyph */
        tap(kfd, KEY_ENTER, 0);
        return;
    }
    if (s.pos == ir_charset_delete_index(s.set)) {
        tap(kfd, KEY_BACKSPACE, 0);
        if (s.typed[0]) s.typed[strlen(s.typed) - 1] = 0;
        return;
    }
    c = ir_charset_pick(s.set, s.pos);
    if (!c) return;
    key = ascii_key((unsigned char)c, &shift);
    if (key < 0) return;
    tap(kfd, key, shift);
    n = strlen(s.typed);
    if (n + 1 < sizeof s.typed) { s.typed[n] = c; s.typed[n + 1] = 0; }
}

/* Send a control command ("toggle\n") to iridium-voice via VOICE_CMD_FIFO.
 * Non-blocking: if iridium-voice is not open on the FIFO, nothing blocks. */
static void trigger_voice_toggle(void)
{
    int fd = open(VOICE_CMD_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        if (write(fd, "toggle\n", 7) < 0) { /* daemon not ready */ }
        close(fd);
    }
}

/* Type a string received from TYPE_FIFO through the virtual uinput keyboard.
 * Translates '\n'->Enter, '\t'->Tab, '\b'->Backspace, and normalizes common
 * UTF-8 smart quotes/dashes to ASCII so X11/LXTerminal receives clean input. */
static void inject_fifo_bytes(int kfd, const uint8_t *buf, ssize_t len)
{
    for (ssize_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        if (b == '\r') continue;
        if (b == '\n') { tap(kfd, KEY_ENTER, 0); usleep(1500); continue; }
        if (b == '\t') { tap(kfd, KEY_TAB, 0); usleep(1500); continue; }
        if (b == '\b' || b == 0x7f) { tap(kfd, KEY_BACKSPACE, 0); usleep(1500); continue; }
        /* Map common UTF-8 typographic punctuation (E2 80 98..9D, 93..94) to ASCII. */
        if (b == 0xe2 && i + 2 < len && buf[i + 1] == 0x80) {
            uint8_t c2 = buf[i + 2];
            char mapped = (c2 == 0x98 || c2 == 0x99) ? '\'' :
                          (c2 == 0x9c || c2 == 0x9d) ? '"' :
                          (c2 == 0x93 || c2 == 0x94) ? '-' : 0;
            i += 2;
            if (mapped) {
                int sh = 0, k = ascii_key((unsigned char)mapped, &sh);
                if (k >= 0) { tap(kfd, k, sh); usleep(1500); }
            }
            continue;
        }
        if (b >= 32 && b <= 126) {
            int sh = 0, k = ascii_key((int)b, &sh);
            if (k >= 0) { tap(kfd, k, sh); usleep(1500); }
        }
    }
}

/* Parse a HUD control line ("HIDE" or "SHOW title|subtitle") from HUD_FIFO. */
static void handle_hud_line(const char *line)
{
    if (ir_pwr_locked())
        return;
    if (!strncmp(line, "HIDE", 4)) {
        if (s.mode == POINT && s.hud_until) { x_hide(); s.hud_until = 0; }
        return;
    }
    if (!strncmp(line, "SHOW ", 5)) {
        const char *p = line + 5;
        const char *sep = strchr(p, '|');
        char title[48] = "", sub[64] = "";
        int stay = 0;
        if (sep) {
            size_t tl = (size_t)(sep - p);
            if (tl >= sizeof title) tl = sizeof title - 1;
            memcpy(title, p, tl); title[tl] = 0;
            snprintf(sub, sizeof sub, "%s", sep + 1);
        } else {
            snprintf(title, sizeof title, "%s", p);
        }
        if (strstr(title, "Listening") || strstr(title, "Thinking")) stay = 1;
        if (s.mode == POINT) {
            draw_text_hud(title, sub);
            s.hud_until = now_ms() + (stay ? 20000 : VOICE_HUD_MS);
        }
    }
}

/* A key event in the menu or keyboard mode. */
static void key_popup(int mfd, int kfd, const struct input_event *ev)
{
    int press = ev->value == 1, rep = ev->value == 2;
    if (!press && !(rep && (ev->code == KEY_UP || ev->code == KEY_DOWN))) return;
    if (s.mode == MENU) {
        if (ev->code == KEY_UP || ev->code == KEY_PAGEUP) s.sel = (s.sel + N_MENU - 1) % N_MENU;
        else if (ev->code == KEY_DOWN || ev->code == KEY_PAGEDOWN) s.sel = (s.sel + 1) % N_MENU;
        else if (ev->code == KEY_BACK) { x_hide(); s.mode = POINT; return; }
        else if (ev->code == KEY_ENTER) {
            x_hide();
            s.mode = POINT;
            if (s.sel == 0) {                   /* Secondary click where the pointer is */
                emit(mfd, EV_KEY, BTN_RIGHT, 1); syn(mfd);
                emit(mfd, EV_KEY, BTN_RIGHT, 0); syn(mfd);
            } else if (s.sel == 1) {            /* Type here */
                s.mode = OSK; s.set = 0; s.pos = 0; s.first = 0; s.typed[0] = 0;
                osk_open(s.set, s.pos, s.typed, &s.first);
            } else if (s.sel == 2) {            /* Voice input (iridium-voice) */
                trigger_voice_toggle();
            } else {
                g_stop = 2;                     /* Leave desktop */
            }
            return;
        }
        draw_menu(s.sel);
        return;
    }
    /* the keyboard */
    int n = osk_set_size(s.set);
    switch (ev->code) {
    case KEY_UP: s.pos = (s.pos + n - 1) % n; break;
    case KEY_DOWN: s.pos = (s.pos + 1) % n; break;
    case KEY_PAGEUP: s.pos = (s.pos + n - 4 % n) % n; break;
    case KEY_PAGEDOWN: s.pos = (s.pos + 4) % n; break;
    case KEY_ENTER: osk_type(kfd); break;
    case KEY_LEFT:
        tap(kfd, KEY_BACKSPACE, 0);
        if (s.typed[0]) s.typed[strlen(s.typed) - 1] = 0;
        break;
    case KEY_RIGHT: {
        tap(kfd, KEY_SPACE, 0);
        size_t k = strlen(s.typed);
        if (k + 1 < sizeof s.typed) { s.typed[k] = ' '; s.typed[k + 1] = 0; }
        break;
    }
    case KEY_PLAYPAUSE: s.set = (s.set + 1) % N_SETS; s.pos = 0; s.first = 0; break;
    case KEY_BACK: osk_close(s.set, s.pos, s.typed, &s.first); x_hide(); s.mode = POINT; return;
    default: return;
    }
    draw_osk(s.set, s.pos, s.typed, &s.first);
}

/* A key event from the Y2 in pointer mode. */
static void key_point(int mfd, const struct input_event *ev)
{
    int down = ev->value != 0, press = ev->value == 1;
    if (ev->value == 2 && ev->code != KEY_UP && ev->code != KEY_DOWN) return;
    switch (ev->code) {
    case KEY_UP: case KEY_DOWN:                 /* the wheel scrolls */
        emit(mfd, EV_REL, REL_WHEEL, ev->code == KEY_UP ? 1 : -1); syn(mfd);
        break;
    case KEY_PAGEUP: case KEY_PAGEDOWN:
        emit(mfd, EV_REL, REL_WHEEL, ev->code == KEY_PAGEUP ? 3 : -3); syn(mfd);
        break;
    case KEY_BACK: case KEY_PLAYPAUSE: case KEY_LEFT: case KEY_RIGHT: {
        int *k = ev->code == KEY_BACK ? &s.up : ev->code == KEY_PLAYPAUSE ? &s.down :
                 ev->code == KEY_LEFT ? &s.left : &s.right;
        if (down && !(s.up || s.down || s.left || s.right)) s.dpad_since = now_ms();
        *k = down;
        if (s.up && s.down) { if (!s.leave_since) s.leave_since = now_ms(); }
        else s.leave_since = 0;
        break;
    }
    case KEY_ENTER:
        if (press) { s.center_at = now_ms(); s.dragging = 0; s.menu_shown = 0; }
        else if (!down && s.center_at) {
            if (s.dragging) { emit(mfd, EV_KEY, BTN_LEFT, 0); syn(mfd); }
            else if (!s.menu_shown) {           /* a click */
                emit(mfd, EV_KEY, BTN_LEFT, 1); syn(mfd);
                emit(mfd, EV_KEY, BTN_LEFT, 0); syn(mfd);
            }
            s.center_at = 0; s.dragging = 0;
        }
        break;
    }
}

int main(int argc, char **argv)
{
    int fds[MAX_INPUTS], n, mfd, kfd;
    char mnode[300], knode[300];

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf("Usage: iridium-pointer [--x-socket PATH]\n");
            return 0;
        }
        if (!strcmp(argv[i], "--x-socket") && i + 1 < argc) {
            g_socket = argv[++i];
            continue;
        }
        fprintf(stderr, "iridium-pointer: usage: iridium-pointer [--x-socket PATH]\n");
        return 2;
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);

    mfd = make_device("Iridium pointer", 0x0104, mouse_setup);
    kfd = make_device("Iridium keyboard", 0x0106, keyboard_setup);
    if (mfd < 0 || kfd < 0) { fprintf(stderr, "iridium-pointer: no uinput (%s)\n", strerror(errno)); return 1; }
    node_of(mfd, mnode, sizeof mnode);
    node_of(kfd, knode, sizeof knode);
    n = open_inputs(fds);
    if (!n) { fprintf(stderr, "iridium-pointer: no Y2 buttons found\n"); return 1; }
    printf("%s\n%s\n", mnode, knode);
    fflush(stdout);
    fclose(stdout);

    memset(&s, 0, sizeof s);
    ir_pwr_host_enter();
    mkdir(RUN_DIR, 0755);
    chmod(RUN_DIR, 0755);
    mkfifo(TYPE_FIFO, 0660); chmod(TYPE_FIFO, 0660);
    mkfifo(HUD_FIFO, 0660);  chmod(HUD_FIFO, 0660);
    int type_fd = open(TYPE_FIFO, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    int hud_fd  = open(HUD_FIFO,  O_RDWR | O_NONBLOCK | O_CLOEXEC);

    int jack = open_jack();
    while (!g_stop) {
        struct pollfd p[MAX_INPUTS + 3];
        int nf = n;
        for (int i = 0; i < n; i++) { p[i].fd = fds[i]; p[i].events = POLLIN; p[i].revents = 0; }
        int jack_idx = nf++; p[jack_idx].fd = jack;    p[jack_idx].events = POLLIN; p[jack_idx].revents = 0;
        int type_idx = nf++; p[type_idx].fd = type_fd; p[type_idx].events = POLLIN; p[type_idx].revents = 0;
        int hud_idx  = nf++; p[hud_idx].fd  = hud_fd;  p[hud_idx].events  = POLLIN; p[hud_idx].revents  = 0;
        if (poll(p, (nfds_t)nf, TICK_MS) < 0 && errno != EINTR) break;
        ir_pwr_host_tick();
        if (jack >= 0 && (p[jack_idx].revents & POLLIN)) { /* a plug went in or out */
            struct input_event je[16];
            ssize_t got = read(jack, je, sizeof je);
            for (ssize_t k = 0; k + (ssize_t)sizeof *je <= got; k += (ssize_t)sizeof *je) {
                const struct input_event *e = &je[k / (ssize_t)sizeof *je];
                if (e->type == EV_SW && e->code == SW_HEADPHONE_INSERT) audio_route(e->value != 0);
            }
        }
        if (type_fd >= 0 && (p[type_idx].revents & POLLIN)) {
            uint8_t tbuf[256];
            ssize_t got;
            while ((got = read(type_fd, tbuf, sizeof tbuf)) > 0)
                inject_fifo_bytes(kfd, tbuf, got);
        }
        if (hud_fd >= 0 && (p[hud_idx].revents & POLLIN)) {
            char hbuf[256];
            ssize_t got = read(hud_fd, hbuf, sizeof hbuf - 1);
            if (got > 0) {
                hbuf[got] = 0;
                char *sp = NULL, *ln = strtok_r(hbuf, "\r\n", &sp);
                while (ln) { handle_hud_line(ln); ln = strtok_r(NULL, "\r\n", &sp); }
            }
        }
        for (int i = 0; i < n; i++) {
            struct input_event ev[32];
            ssize_t got;
            if (!(p[i].revents & POLLIN)) continue;
            got = read(fds[i], ev, sizeof ev);
            for (ssize_t k = 0; k + (ssize_t)sizeof *ev <= got; k += (ssize_t)sizeof *ev) {
                const struct input_event *e = &ev[k / (ssize_t)sizeof *ev];
                if (e->type != EV_KEY) continue;
                /* Hold swallows every key except the Power press that unlocks
                 * it; any key on a dark locked screen wakes it. */
                if (ir_pwr_locked()) {
                    if (e->value == 1) {
                        if (e->code == KEY_POWER) {
                            ir_pwr_host_power_press();
                            if (!ir_pwr_locked()) {
                                s.lock_shown = 0;
                                x_hide();
                                s.hud_until = 0;
                            }
                        } else {
                            ir_pwr_host_activity();
                        }
                    }
                    continue;
                }
                if (e->code == KEY_POWER) {
                    if (e->value == 1) {
                        ir_pwr_host_power_press();
                        if (ir_pwr_locked()) {
                            if (s.dragging) {
                                emit(mfd, EV_KEY, BTN_LEFT, 0);
                                syn(mfd);
                            }
                            s.mode = POINT;
                            s.up = s.down = s.left = s.right = 0;
                            s.center_at = 0; s.dragging = 0; s.menu_shown = 0;
                            s.leave_since = 0; s.hud_until = 0;
                            x_hide();
                            if (x_connect() == 0) {
                                draw_lock_hud();
                                s.lock_shown = 1;
                            }
                        }
                    }
                    continue;
                }
                /* The press that lights a dark desktop does nothing else; a
                 * release still goes through, so no direction stays held. */
                if (ir_pwr_host_activity() && e->value != 0)
                    continue;
                if (e->value == 1) click();   /* the wheel's click */
                /* Hardware volume buttons control device Master volume across all
                 * desktop modes and show a transient HUD when in pointer mode. */
                if (e->code == KEY_VOLUMEUP || e->code == KEY_VOLUMEDOWN) {
                    if (e->value != 0) {
                        int pct = iridium_vol_step(e->code == KEY_VOLUMEUP ? +1 : -1, g_headphones);
                        if (s.mode == POINT) {
                            draw_vol_hud(pct);
                            s.hud_until = now_ms() + HUD_TIMEOUT_MS;
                        }
                    }
                    continue;
                }
                if (s.mode == POINT) key_point(mfd, e);
                else key_popup(mfd, kfd, e);
            }
        }
        if (ir_pwr_locked()) {
            if (!s.lock_shown || !X.shown) {
                if (x_connect() == 0) {
                    draw_lock_hud();
                    s.lock_shown = 1;
                }
            }
            continue;
        }
        if (s.lock_shown) {
            s.lock_shown = 0;
            x_hide();
        }
        if (s.mode == POINT) {
            if (s.hud_until && now_ms() >= s.hud_until) { x_hide(); s.hud_until = 0; }
            move_tick(mfd);
            /* Center held still: the menu */
            if (s.center_at && !s.dragging && !s.menu_shown && now_ms() - s.center_at >= MENU_HOLD_MS) {
                s.menu_shown = 1;
                s.hud_until = 0;
                /* Center's release comes while the menu is open: forget the
                 * press now, or the next move would start a drag. */
                s.center_at = 0;
                if (x_connect() == 0) { s.mode = MENU; s.sel = 0; draw_menu(s.sel); }
            }
            if (s.leave_since && now_ms() - s.leave_since >= LEAVE_MS) break;
        }
    }
    x_hide();
    if (type_fd >= 0) close(type_fd);
    if (hud_fd >= 0) close(hud_fd);
    if (jack >= 0) close(jack);
    for (int i = 0; i < n; i++) { ioctl(fds[i], EVIOCGRAB, 0); close(fds[i]); }
    ioctl(mfd, UI_DEV_DESTROY); close(mfd);
    ioctl(kfd, UI_DEV_DESTROY); close(kfd);
    return 0;
}
