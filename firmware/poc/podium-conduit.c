/*
 * podium-conduit — temporary Y2 user interface.
 *
 * This program replaces the music-player GUI on the player while the Apple
 * firmware runtime is being brought up. It owns the panel, reads the wheel and
 * buttons, and shows what the device sees, so the display and input paths can
 * be exercised over SSH before the runtime exists.
 *
 * If /usr/bin/podium-emulator is present it is started instead of the
 * self-test screen. The conduit then only supervises it: the emulator receives
 * the framebuffer device as its first argument and is expected to draw the
 * panel itself. That is the seam where the real runtime will land.
 *
 * The program deliberately does not touch audio, power management, storage or
 * the network. Y2Linux starts those services before this one, and keeping the
 * conduit out of them means a failure here cannot take the platform down.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PANEL_PATH "/dev/fb0"
#define EMULATOR_PATH "/usr/bin/podium-emulator"
#define LOG_PATH "/data/podium/logs/conduit.log"
/* The selector writes the chosen guest here; the emulator reads it. */
#define MODE_FILE "/data/podium/mode"
#define POWER_STATE_PATH "/run/y2/power.json"
/* With a remembered mode and no input, the selector continues after this. */
#define SELECT_TIMEOUT_MS 3000
/* Present (empty file): continue into the remembered system by itself at
 * power-on. Absent (the default): the selector waits for a choice. The
 * Play/Pause on the selector turns it on and off. */
#define AUTOBOOT_FILE "/data/podium/autoboot"
/* Present: the next start goes straight into the remembered system, once
 * (written by podium-usbd when USB disk mode ends). */
#define RESUME_FILE "/run/podium-resume"
#define SELECT_FAILSAFE_MS 15000   /* start anyway this long after the selector appeared */
#define SELECT_SETTLE_MS   600     /* ignore keys this long: devices report a press on open */
#define MAX_INPUTS 32

/* One 5x7 glyph: seven rows, five pixels each, bit 4 is the leftmost pixel. */
struct glyph {
    char ch;
    uint8_t rows[7];
};

/*
 * Only the characters the status screen needs are included. Keeping the table
 * small avoids pulling a font library into a static binary whose only job is
 * to prove that pixels and key events reach the panel.
 */
static const struct glyph FONT[] = {
    {' ', {0, 0, 0, 0, 0, 0, 0}},
    {'-', {0, 0, 0, 0x1F, 0, 0, 0}},
    {'%', {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03}},
    {'.', {0, 0, 0, 0, 0, 0x0C, 0x0C}},
    {':', {0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0}},
    {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0F, 0x10, 0x10, 0x10, 0x10, 0x10, 0x0F}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0F, 0x10, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
};

/* Framebuffer state shared by the drawing helpers. */
struct panel {
    int fd;
    uint8_t *mem;
    size_t size;
    int width;
    int height;
    int bpp;
    int stride;
};

/* Input devices discovered under /dev/input, plus the last event seen. */
struct inputs {
    int fd[MAX_INPUTS];
    char name[MAX_INPUTS][64];
    int count;
    unsigned long events;
    char last[48];
    int marker_x;
    int marker_y;
};

/* Set when SIGTERM/SIGINT arrives; the main loop checks it at safe points. */
static volatile sig_atomic_t stop_requested;

/* Record a stop request without doing work in the signal handler. */
static void on_stop(int signo)
{
    (void)signo;
    stop_requested = 1;
}

/* Write a line to the conduit log and to stderr; never blocks the panel. */
static void logline(const char *fmt, ...)
{
    va_list ap;
    FILE *file = fopen(LOG_PATH, "ae");

    va_start(ap, fmt);
    if (file) {
        vfprintf(file, fmt, ap);
        fputc('\n', file);
    }
    va_end(ap);
    if (file)
        fclose(file);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* Pack one pixel in the panel's native format. */
static uint32_t pixel_value(const struct panel *p, uint32_t rgb)
{
    uint8_t r = (rgb >> 16) & 0xff;
    uint8_t g = (rgb >> 8) & 0xff;
    uint8_t b = rgb & 0xff;

    if (p->bpp == 16)
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    return rgb;
}

/* Store one pixel, clipping anything outside the panel. */
static void put_pixel(const struct panel *p, int x, int y, uint32_t rgb)
{
    if (x < 0 || y < 0 || x >= p->width || y >= p->height)
        return;
    if (p->bpp == 16) {
        uint16_t *row = (uint16_t *)(p->mem + (size_t)y * p->stride);
        row[x] = (uint16_t)pixel_value(p, rgb);
    } else if (p->bpp == 32) {
        uint32_t *row = (uint32_t *)(p->mem + (size_t)y * p->stride);
        row[x] = pixel_value(p, rgb);
    }
}

/* Fill an axis-aligned rectangle; used for the background and status bars. */
static void fill_rect(const struct panel *p, int x, int y, int w, int h, uint32_t rgb)
{
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            put_pixel(p, col, row, rgb);
}

/* Return the glyph for a character, or the '?' shape for unsupported input. */
static const struct glyph *glyph_for(char ch)
{
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    for (size_t i = 0; i < sizeof(FONT) / sizeof(FONT[0]); i++)
        if (FONT[i].ch == ch)
            return &FONT[i];
    return NULL;
}

/* Draw one character at an integer scale; scale keeps the screen legible. */
static void draw_char(const struct panel *p, int x, int y, char ch, int scale, uint32_t rgb)
{
    const struct glyph *g = glyph_for(ch);

    if (!g)
        return;
    for (int row = 0; row < 7; row++)
        for (int col = 0; col < 5; col++)
            if (g->rows[row] & (1 << (4 - col)))
                fill_rect(p, x + col * scale, y + row * scale, scale, scale, rgb);
}

/* Draw a NUL-terminated string and return the x position after it. */
static int draw_text(const struct panel *p, int x, int y, const char *text,
                     int scale, uint32_t rgb)
{
    for (const char *c = text; *c; c++) {
        draw_char(p, x, y, *c, scale, rgb);
        x += 6 * scale;
    }
    return x;
}

/* Open the framebuffer, mapping one screen worth of pixels. */
static int panel_open(struct panel *p)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;

    memset(p, 0, sizeof(*p));
    p->fd = open(PANEL_PATH, O_RDWR | O_CLOEXEC);
    if (p->fd < 0)
        return -1;
    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &var) < 0 ||
        ioctl(p->fd, FBIOGET_FSCREENINFO, &fix) < 0) {
        close(p->fd);
        p->fd = -1;
        return -1;
    }
    p->width = (int)var.xres;
    p->height = (int)var.yres;
    p->bpp = (int)var.bits_per_pixel;
    p->stride = (int)fix.line_length;
    p->size = (size_t)fix.smem_len;
    p->mem = mmap(NULL, p->size, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
    if (p->mem == MAP_FAILED) {
        close(p->fd);
        p->fd = -1;
        p->mem = NULL;
        return -1;
    }
    return 0;
}

/* Ask fbdev to present the pixels; some DRM emulations need this nudge. */
static void panel_present(struct panel *p)
{
    struct fb_var_screeninfo var;

    if (p->fd < 0)
        return;
    if (ioctl(p->fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(p->fd, FBIOPAN_DISPLAY, &var);
    }
}

/* Draw the complete self-test screen from current state. */
static void render(struct panel *p, struct inputs *in)
{
    char line[64];
    int x;

    if (p->fd < 0 || !p->mem)
        return;

    fill_rect(p, 0, 0, p->width, p->height, 0x0B1020);

    /* Three vertical bars prove the full width and the RGB order at a glance. */
    fill_rect(p, 0, 0, p->width / 3, 40, 0xD03030);
    fill_rect(p, p->width / 3, 0, p->width / 3, 40, 0x30B050);
    fill_rect(p, (p->width / 3) * 2, 0, p->width - (p->width / 3) * 2, 40, 0x3060D0);

    draw_text(p, 16, 16, "PODIUM CONDUIT", 2, 0xFFFFFF);
    draw_text(p, 16, 64, "Y2LINUX BASE", 3, 0xFFFFFF);
    draw_text(p, 16, 100, "STOCK UI DISABLED", 2, 0x9FB3C8);

    x = draw_text(p, 16, 140, "SSH 10.42.0.1", 2, 0x7EE787);
    (void)x;

    snprintf(line, sizeof(line), "INPUTS %d EVENTS %lu", in->count, in->events);
    draw_text(p, 16, 176, line, 2, 0xFFFFFF);

    snprintf(line, sizeof(line), "LAST %s", in->last[0] ? in->last : "NONE");
    draw_text(p, 16, 200, line, 2, 0x9FB3C8);

    draw_text(p, 16, 240, "WHEEL AND KEYS MOVE THE MARKER", 2, 0x9FB3C8);
    fill_rect(p, in->marker_x, in->marker_y, 24, 24, 0xFFFFFF);

    if (access(EMULATOR_PATH, X_OK) == 0)
        draw_text(p, 16, 320, "EMULATOR PRESENT", 2, 0x7EE787);
    else
        draw_text(p, 16, 320, "WAITING FOR EMULATOR", 2, 0xF0B429);

    panel_present(p);
}

/* Record one evdev event in the on-screen status and move the marker. */
static void note_event(struct inputs *in, const struct input_event *ev)
{
    const char *type = "EV";

    if (ev->type == EV_KEY)
        type = "KEY";
    else if (ev->type == EV_REL)
        type = "REL";
    else if (ev->type == EV_ABS)
        type = "ABS";
    else if (ev->type == EV_SYN)
        return;

    in->events++;
    snprintf(in->last, sizeof(in->last), "%s %u %d", type, ev->code, ev->value);

    /* Any wheel step or key press nudges the marker, which is enough to prove
     * that the event reached userspace and that the redraw is visible. */
    if (ev->type == EV_KEY && ev->value)
        in->marker_x = (in->marker_x + 24) % (480 - 24);
    if (ev->type == EV_REL)
        in->marker_x = (in->marker_x + (ev->value > 0 ? 12 : -12) + 480) % (480 - 24);
    if (in->marker_x < 0)
        in->marker_x = 0;
}

/* Open every evdev node so the conduit does not depend on a fixed event number. */
static void inputs_open(struct inputs *in)
{
    char path[64];
    char name[64];

    memset(in->fd, -1, sizeof(in->fd));
    in->count = 0;
    in->marker_x = 228;
    in->marker_y = 280;

    for (int i = 0; i < MAX_INPUTS; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        memset(name, 0, sizeof(name));
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        in->fd[in->count] = fd;
        snprintf(in->name[in->count], sizeof(in->name[in->count]), "%s", name);
        logline("input %s: %s", path, name);
        in->count++;
    }
    logline("conduit: %d input device(s)", in->count);
}

/* ---- Boot selector ----
 *
 * The first screen after Y2Linux is up. It lists the systems the device can
 * run in the foreground and remembers the last choice in MODE_FILE. With a
 * remembered choice it continues by itself after SELECT_TIMEOUT_MS unless a
 * key is touched; holding Menu while it appears, or returning from a guest,
 * keeps it on screen. A guest returns here when it exits (Menu + Center held
 * for two seconds in the emulator). */

/* One selectable system: its label, a one-line description, and the word
 * written to MODE_FILE ("linux" stays in the conduit). */
static const struct { const char *label, *detail, *mode; } SYSTEMS[] = {
    { "IPOD", "APPLE IPOD SOFTWARE", "ipod" },
    { "ROCKBOX", "ROCKBOX 4.0", "rockbox" },
    { "LINUX", "Y2LINUX - SSH 10.42.0.1", "linux" },
};
#define N_SYSTEMS (int)(sizeof(SYSTEMS) / sizeof(SYSTEMS[0]))

/* Milliseconds on the monotonic clock. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Index of the remembered system, or -1 when none is stored. */
static int mode_remembered(void)
{
    char text[16] = {0};
    int fd = open(MODE_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    for (int i = 0; n > 0 && i < N_SYSTEMS; i++)
        if (strncmp(text, SYSTEMS[i].mode, strlen(SYSTEMS[i].mode)) == 0)
            return i;
    return -1;
}

/* Store the chosen system so the emulator and the next start use it. */
static void mode_store(int index)
{
    int fd = open(MODE_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    if (write(fd, SYSTEMS[index].mode, strlen(SYSTEMS[index].mode)) < 0)
        logline("conduit: cannot store mode: %s", strerror(errno));
    close(fd);
}

/* The battery line from the platform's power service, e.g. "BATTERY 91% CHARGING".
 * Empty when the service has not published a state yet. */
static void battery_text(char *out, size_t len)
{
    char text[4096];
    int fd = open(POWER_STATE_PATH, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, text, sizeof(text) - 1) : -1;
    out[0] = 0;
    if (fd >= 0)
        close(fd);
    if (n <= 0)
        return;
    text[n] = 0;
    char *b = strstr(text, "\"battery\":{");
    char *pct = b ? strstr(b, "\"percent\":") : NULL;
    if (!pct)
        return;
    snprintf(out, len, "BATTERY %d%%%s", atoi(pct + strlen("\"percent\":")),
             strstr(b, "\"charging\":true") ? " CHARGING" : "");
}

/* Draw the selector: title, status line, the list with the highlighted row,
 * and the countdown when one is running (seconds_left < 0: none). */
static void selector_render(struct panel *p, int selected, int seconds_left)
{
    char line[64];

    if (p->fd < 0 || !p->mem)
        return;
    fill_rect(p, 0, 0, p->width, p->height, 0x0B1020);
    draw_text(p, 24, 22, "PODIUM", 3, 0xFFFFFF);
    battery_text(line, sizeof(line));
    draw_text(p, 24, 58, access("/media/sd", R_OK) == 0 && line[0] ? line : "STARTING SERVICES",
              2, 0x9FB3C8);
    fill_rect(p, 24, 84, p->width - 48, 2, 0x2A3550);

    for (int i = 0; i < N_SYSTEMS; i++) {
        int y = 104 + i * 64;
        if (i == selected)
            fill_rect(p, 16, y - 8, p->width - 32, 56, 0x2F6FDE);
        draw_text(p, 32, y, SYSTEMS[i].label, 3, 0xFFFFFF);
        draw_text(p, 32, y + 28, SYSTEMS[i].detail, 2, i == selected ? 0xDCE8FF : 0x7D8AA6);
    }
    if (seconds_left >= 0)
        snprintf(line, sizeof(line), "STARTING %s IN %d", SYSTEMS[selected].label, seconds_left);
    else
        snprintf(line, sizeof(line), "WHEEL TO CHOOSE - CENTER TO START");
    draw_text(p, 24, p->height - 52, line, 2, 0x7D8AA6);
    /* The power-on behaviour is always visible, so it never surprises. */
    draw_text(p, 24, p->height - 28,
              access(AUTOBOOT_FILE, F_OK) == 0 ? "PLAY: AUTO-START ON" : "PLAY: AUTO-START OFF",
              2, 0x7D8AA6);
    panel_present(p);
}

/* Discard queued events: keys pressed in a guest must not drive the selector. */
static void inputs_drain(struct inputs *in)
{
    struct input_event events[16];
    for (int i = 0; i < in->count; i++)
        while (read(in->fd[i], events, sizeof(events)) > 0)
            ;
}

/* 1 if Menu (KEY_BACK) is held on any input device right now. */
static int menu_held(struct inputs *in)
{
    for (int i = 0; i < in->count; i++) {
        unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1] = {0};
        if (ioctl(in->fd[i], EVIOCGKEY(sizeof(keys)), keys) >= 0 &&
            (keys[KEY_BACK / (8 * sizeof(long))] >> (KEY_BACK % (8 * sizeof(long)))) & 1)
            return 1;
    }
    return 0;
}

/* Turn power-on auto-start on or off: create or remove AUTOBOOT_FILE. */
static void autoboot_toggle(void)
{
    if (access(AUTOBOOT_FILE, F_OK) == 0) {
        unlink(AUTOBOOT_FILE);
        logline("conduit: auto-start off");
    } else {
        int fd = open(AUTOBOOT_FILE, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
        if (fd >= 0)
            close(fd);
        logline("conduit: auto-start on");
    }
}

/* Run the selector until a system is chosen; returns its index, or -1 when a
 * stop was requested. allow_timeout: continue into the remembered system by
 * itself (only at power-on, never after returning from a guest). */
static int selector(struct panel *p, struct inputs *in, int allow_timeout)
{
    struct pollfd fds[MAX_INPUTS];
    int selected = mode_remembered();
    /* Menu held while the selector appears keeps it up, so the user can
     * choose. That suppression must never be able to wedge the boot: an
     * input device that reports Menu stuck (a latched or injected key) would
     * otherwise leave the device sitting on this screen forever. The
     * failsafe below continues into the remembered system regardless. */
    long long started_ms = now_ms();
    int touched = 0;                    /* a key was pressed on this screen */
    /* Keys the user is holding: a press counts only after the same key was
     * seen released. The click-wheel controller reports a press when its
     * device is opened, without a release before or after it, and that lone
     * press used to move the selection on every boot. */
    static unsigned char released[KEY_MAX / 8 + 1];
    allow_timeout = allow_timeout && access(AUTOBOOT_FILE, F_OK) == 0;
    int counting = allow_timeout && selected >= 0 && !menu_held(in);
    long long deadline = started_ms + SELECT_TIMEOUT_MS;

    if (selected < 0)
        selected = 0;
    inputs_drain(in);
    for (;;) {
        long long left = deadline - now_ms();
        if (counting && left <= 0)
            return selected;
        /* With auto-start on, a key that reports stuck (no press was ever
         * seen) must not stop the boot; once the user touches anything,
         * the screen waits for them. */
        if (!counting && !touched && allow_timeout && now_ms() - started_ms >= SELECT_FAILSAFE_MS)
            return selected;
        selector_render(p, selected, counting ? (int)((left + 999) / 1000) : -1);
        for (int i = 0; i < in->count; i++) {
            fds[i].fd = in->fd[i];
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }
        if (poll(fds, (nfds_t)in->count, 200) < 0 && stop_requested)
            return -1;
        if (stop_requested)
            return -1;
        for (int i = 0; i < in->count; i++) {
            struct input_event ev[16];
            ssize_t bytes;
            if (!(fds[i].revents & POLLIN))
                continue;
            bytes = read(in->fd[i], ev, sizeof(ev));
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= bytes; k += (ssize_t)sizeof(*ev)) {
                const struct input_event *e = &ev[k / (ssize_t)sizeof(*ev)];
                if (e->type != EV_KEY)
                    continue;
                if (e->code < KEY_MAX && e->value == 0) {
                    released[e->code / 8] |= (unsigned char)(1u << (e->code % 8));
                    continue;
                }
                if (e->value != 1 || e->code >= KEY_MAX)
                    continue;
                if (!(released[e->code / 8] & (1u << (e->code % 8))))
                    continue;               /* a press with no release before it */
                counting = 0;               /* any key stops the countdown */
                touched = 1;
                if (e->code == KEY_UP || e->code == KEY_PAGEUP)
                    selected = (selected + N_SYSTEMS - 1) % N_SYSTEMS;
                else if (e->code == KEY_DOWN || e->code == KEY_PAGEDOWN)
                    selected = (selected + 1) % N_SYSTEMS;
                else if (e->code == KEY_ENTER)
                    return selected;
                else if (e->code == KEY_PLAYPAUSE)
                    autoboot_toggle();
            }
        }
    }
}

/* Start the emulator if it is installed; the conduit stays as supervisor. */
static int run_emulator(void)
{
    pid_t pid;
    int status;

    if (access(EMULATOR_PATH, X_OK) != 0)
        return 0;

    logline("conduit: starting %s", EMULATOR_PATH);
    pid = fork();
    if (pid < 0) {
        logline("conduit: fork failed: %s", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        execl(EMULATOR_PATH, EMULATOR_PATH, PANEL_PATH, (char *)NULL);
        _exit(127);
    }
    if (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR && stop_requested) {
            kill(pid, SIGTERM);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            logline("conduit: emulator stopped on request");
        } else {
            logline("conduit: wait failed: %s", strerror(errno));
        }
    } else {
        logline("conduit: emulator exited status 0x%x", status);
    }
    return 0;
}

/* Entry point: prepare state, draw, then serve input until terminated. */
int main(void)
{
    struct panel panel;
    struct inputs in;
    struct pollfd fds[MAX_INPUTS];
    struct sigaction action;

    mkdir("/data/podium", 0700);
    mkdir("/data/podium/logs", 0700);
    signal(SIGPIPE, SIG_IGN);

    /* Install a flag-only handler. poll() returns EINTR and the loop stops at
     * a safe point; run_emulator forwards the request to its child. */
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);

    memset(&in, 0, sizeof(in));
    logline("conduit: starting on %s", PANEL_PATH);

    if (panel_open(&panel) < 0)
        logline("conduit: %s unavailable: %s", PANEL_PATH, strerror(errno));
    else
        logline("conduit: panel %dx%d %dbpp stride %d", panel.width, panel.height,
                panel.bpp, panel.stride);

    inputs_open(&in);

    /* Selector, then the chosen guest; a guest that exits returns here. */
    for (int first = 1; !stop_requested; first = 0) {
        /* Auto-start on and a remembered system: go straight there. The
         * selector is for choosing; with a choice already stored there is
         * nothing to ask. A key the hardware reports on its own, without a
         * press, would otherwise pick a different system on every boot. */
        int remembered = mode_remembered();
        /* Only at power-on: after leaving a guest the user wants the
         * selector, not the same guest again. */
        /* RESUME_FILE (one start only): the guest stopped for USB disk mode
         * and comes back as a real iPod does after a sync, without the
         * selector. */
        int resume = first && unlink(RESUME_FILE) == 0;
        int choice = (first && (resume || access(AUTOBOOT_FILE, F_OK) == 0) && remembered >= 0)
                         ? remembered
                         : selector(&panel, &in, first);
        if (choice < 0)
            break;
        mode_store(choice);
        logline("conduit: selected %s", SYSTEMS[choice].mode);
        if (strcmp(SYSTEMS[choice].mode, "linux") == 0)
            break;                      /* stay in the Linux status screen below */
        if (run_emulator() < 0) {
            logline("conduit: emulator handoff failed; staying in self-test");
            break;
        }
        inputs_drain(&in);
    }
    if (stop_requested)
        goto out;

    render(&panel, &in);

    for (;;) {
        int ready;

        if (panel.fd < 0 && panel_open(&panel) == 0) {
            logline("conduit: panel appeared %dx%d %dbpp", panel.width,
                    panel.height, panel.bpp);
            render(&panel, &in);
        }

        for (int i = 0; i < in.count; i++) {
            fds[i].fd = in.fd[i];
            fds[i].events = POLLIN;
            fds[i].revents = 0;
        }

        if (stop_requested) {
            logline("conduit: stop requested");
            break;
        }
        ready = poll(fds, (nfds_t)in.count, 2000);

        if (ready < 0 && errno != EINTR) {
            logline("conduit: poll failed: %s", strerror(errno));
            break;
        }
        if (ready < 0) {
            if (stop_requested) {
                logline("conduit: stop requested");
                break;
            }
            continue;
        }

        for (int i = 0; i < in.count; i++) {
            struct input_event events[16];
            ssize_t bytes;

            if (!(fds[i].revents & POLLIN))
                continue;
            bytes = read(in.fd[i], events, sizeof(events));
            for (ssize_t n = 0; n + (ssize_t)sizeof(*events) <= bytes;
                 n += (ssize_t)sizeof(*events)) {
                note_event(&in, &events[n / sizeof(*events)]);
            }
        }
        render(&panel, &in);
    }

out:
    for (int i = 0; i < in.count; i++)
        close(in.fd[i]);
    if (panel.mem)
        munmap(panel.mem, panel.size);
    if (panel.fd >= 0)
        close(panel.fd);
    logline("conduit: stopped");
    return 0;
}
