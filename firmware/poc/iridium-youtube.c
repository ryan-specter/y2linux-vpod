/*
 * iridium-youtube - native 480x360 YouTube & YouTube Music browser/downloader
 * for the Iridium selector menu on the Innioasis Y2.
 *
 * Designed to match podium-radio and podium-conduit pixel-for-pixel (480x360
 * light ground, Source Sans 3 anti-aliased type, clickwheel navigation and
 * haptic feedback, hardware volume buttons). All network APIs, OAuth TV
 * device-code auth, M4A packing, metadata enrichment, and ArtworkDB/iTunesDB
 * ingestion are delegated to /usr/bin/iridium-youtube-ctl and
 * /usr/bin/iridium-library so the UI remains responsive and cancellable at
 * any moment with the Menu/Back key.
 *
 * Test hooks (for host headless verification without hardware):
 *   IRIDIUM_YT_TEST=dir     Draw off-screen and write NNN.ppm frames into dir
 *   IRIDIUM_YT_KEYS=str     Script keys: u/d/s/l/r/p/b/w (w steps wait timeout)
 *   IRIDIUM_YT_CTL=path     Override /usr/bin/iridium-youtube-ctl helper path
 *   IRIDIUM_YT_CANCEL=1     Simulate Menu cancel 150 ms into a cancellable call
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
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "iridium-click.h"
#include "iridium-charset.h"
#include "iridium-theme.h"
#include "iridium-osos.h"
#include "iridium-scaler.h"
#include "iridium-overlay.h"
#include "iridium-volume.h"
#include "podium-ui-font.h"

#define PANEL_PATH      "/dev/fb0"
#define CTL             "/usr/bin/iridium-youtube-ctl"
#define LIB_CTL         "/usr/bin/iridium-library"
#define CTL_TIMEOUT_MS  90000           /* bounded wait; Menu cancels immediately */
#define MAX_INPUTS      32
#define MAX_ITEMS       64
#define TITLE_H         20
#define ROW_H           28
#define MARGIN          12
#define SETTLE_MS       400             /* skip key release/bounce right on launch */

#define C_BACK          (iridium_theme_current()->ground)
#define C_TEXT          (iridium_theme_current()->ink)
#define C_DIM           (iridium_theme_current()->ink_soft)
#define C_OFF           (iridium_theme_current()->ink_off)
#define C_BAR_TOP       (iridium_theme_current()->bar_top)
#define C_BAR_BOT       (iridium_theme_current()->bar_bottom)
#define C_BAR_RULE      (iridium_theme_current()->bar_rule)
#define C_SEL_TOP       (iridium_theme_current()->sel_top)
#define C_SEL_BOT       (iridium_theme_current()->sel_bottom)
#define C_ONSEL         (iridium_theme_current()->on_sel)
#define C_FIELD         (iridium_theme_current()->field)
#define C_ACCENT        (iridium_theme_current()->accent)
#define C_BAR_INK       (iridium_theme_is_dark() ? 0xE8E8E8u : 0x000000u)
#define PANE_X          213

static struct {
    int fd, width, height;          /* logical 320x240 Iridium UI */
    int out_w, out_h, stride;       /* real / test output panel */
    uint8_t *mem;
    size_t size;
    uint32_t *back;
} panel = { .fd = -1 };

static int input_fd[MAX_INPUTS], input_count;
static int headphones_cached;
static long long menu_opened_ms;
static const char *test_dir, *test_keys;

enum key { K_NONE, K_UP, K_DOWN, K_SELECT, K_BACK, K_LEFT, K_RIGHT, K_PLAY, K_TIMEOUT };

/* Monotonic clock in milliseconds. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Open the 32-bit framebuffer (or allocate off-screen memory in IRIDIUM_YT_TEST). */
static int panel_open(void)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;

    if (test_dir) {                     /* 320x240 UI presented to a 480x360 test frame */
        panel.width = IR_UI_W;
        panel.height = IR_UI_H;
        panel.out_w = 480;
        panel.out_h = 360;
        panel.stride = panel.out_w * 4;
        panel.size = (size_t)panel.stride * panel.out_h;
        panel.mem = malloc(panel.size);
        panel.back = calloc((size_t)panel.width * panel.height, 4);
        return panel.mem && panel.back ? 0 : -1;
    }
    panel.fd = open(PANEL_PATH, O_RDWR | O_CLOEXEC);
    if (panel.fd < 0)
        return -1;
    if (ioctl(panel.fd, FBIOGET_VSCREENINFO, &var) < 0 ||
        ioctl(panel.fd, FBIOGET_FSCREENINFO, &fix) < 0 || var.bits_per_pixel != 32)
        return -1;
    panel.out_w = (int)var.xres;
    panel.out_h = (int)var.yres;
    panel.stride = (int)fix.line_length;
    panel.size = (size_t)panel.stride * panel.out_h;
    panel.width = IR_UI_W;
    panel.height = IR_UI_H;
    panel.mem = mmap(NULL, panel.size, PROT_READ | PROT_WRITE, MAP_SHARED, panel.fd, 0);
    if (panel.mem == MAP_FAILED)
        return -1;
    panel.back = calloc((size_t)panel.width * panel.height, 4);
    return panel.back ? 0 : -1;
}

/* Copy off-screen buffer to /dev/fb0 or emit sequential NNN.ppm in test mode. */
static struct surface youtube_scale_surface;
static uint32_t youtube_scale_out[480 * 360];

/* Present the 320x240 Iridium screen through the guest's own scaler,
 * sharpening, contrast and upscale setting. */
static void panel_present(void)
{
    struct fb_var_screeninfo var;
    int up = ir_upscale_setting(), enhance = ir_enhance_setting();
    struct ir_scale_out o = { youtube_scale_out, 480, 360, 480 * 4 };

    ir_present_240p(&o, panel.back, &youtube_scale_surface, up, enhance);
    if (test_dir) {
        static int seq;
        char path[512];
        snprintf(path, sizeof(path), "%s/%03d.ppm", test_dir, seq++);
        FILE *f = fopen(path, "wb");
        if (!f)
            return;
        fprintf(f, "P6 %d %d 255\n", 480, 360);
        for (int i = 0; i < 480 * 360; i++) {
            uint32_t v = youtube_scale_out[i];
            fputc((int)(v >> 16 & 0xff), f);
            fputc((int)(v >> 8 & 0xff), f);
            fputc((int)(v & 0xff), f);
        }
        fclose(f);
        return;
    }
    int cw = panel.out_w < 480 ? panel.out_w : 480;
    int ch = panel.out_h < 360 ? panel.out_h : 360;
    for (int y = 0; y < ch; y++)
        memcpy(panel.mem + (size_t)y * panel.stride, youtube_scale_out + (size_t)y * 480,
               (size_t)cw * 4);
    if (ioctl(panel.fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(panel.fd, FBIOPAN_DISPLAY, &var);
    }
}

/* Fill rectangle clipped to framebuffer bounds. */
static void fill(int x, int y, int w, int h, uint32_t rgb)
{
    int x1 = x + w > panel.width ? panel.width : x + w;
    int y1 = y + h > panel.height ? panel.height : y + h;

    for (int r = y < 0 ? 0 : y; r < y1; r++)
        for (int c = x < 0 ? 0 : x; c < x1; c++)
            panel.back[(size_t)r * panel.width + c] = rgb;
}

/* Alpha-blend rgb onto pixel (x, y) with 0-255 coverage. */
static void blend(int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= panel.width || y >= panel.height || !alpha)
        return;
    uint32_t *p = &panel.back[(size_t)y * panel.width + x], d = *p, o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        unsigned a = (d >> sh) & 0xff, b = (rgb >> sh) & 0xff;
        o |= ((a * (255 - alpha) + b * alpha + 127) / 255) << sh;
    }
    *p = o;
}

/* Draw a vertical linear gradient from top to bottom. */
static void vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int r = 0; r < h; r++) {
        unsigned t = h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0;
        uint32_t c = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            unsigned a = (top >> sh) & 0xff, b = (bottom >> sh) & 0xff;
            c |= ((a * (255 - t) + b * t + 127) / 255) << sh;
        }
        fill(x, y + r, w, 1, c);
    }
}

/* Compute pixel advance width of ASCII string s in font f. */
static int text_width(const struct ui_font *f, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        if (ch < 32 || ch > 126)
            ch = '?';
        w += f->glyphs[ch - 32].advance;
    }
    return w;
}

/* Draw anti-aliased string s at baseline y, eliding cleanly if wider than max_w. */
static int text_f(const struct ui_font *f, int x, int y, const char *s, uint32_t rgb, int max_w)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "%s", s ? s : "");
    if (max_w > 0 && text_width(f, buf) > max_w) {
        int n = (int)strlen(buf);
        while (n > 0) {
            buf[--n] = 0;
            char tmp[160];
            snprintf(tmp, sizeof(tmp), "%.150s...", buf);
            if (text_width(f, tmp) <= max_w) {
                snprintf(buf, sizeof(buf), "%s", tmp);
                break;
            }
        }
    }
    for (const char *c = buf; *c; c++) {
        int ch = (unsigned char)*c;
        if (ch < 32 || ch > 126)
            ch = '?';
        const struct ui_glyph *g = &f->glyphs[ch - 32];
        const uint8_t *cov = f->data + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int k = 0; k < g->w; k++)
                blend(x + g->left + k, y + g->top + r, rgb, cov[r * g->w + k]);
        x += g->advance;
    }
    return x;
}

static int text(int x, int y, const char *s, int max_w, uint32_t rgb)
{
    return text_f(&UI_ROW, x, y, s, rgb, max_w);
}

/* Clear backbuffer and paint the shared OSOS title bar (real
 * StatusBarWhite gradient, left title, battery gauge). */
static void frame(const char *title)
{
    fill(0, 0, panel.width, panel.height, C_BACK);
    ir_osos_titlebar(panel.back, panel.width, TITLE_H, iridium_theme_is_dark());
    text_f(&UI_TITLE, MARGIN, 14, title, C_BAR_INK, panel.width - 2 * MARGIN - 40);
    int pct, charging;
    ir_osos_battery_state(&pct, &charging);
    ir_osos_battery(panel.back, panel.width, TITLE_H, panel.width - MARGIN,
                    iridium_theme_is_dark(), pct, charging);
}

/* Open evdev input devices and sample headphone jack state for hardware volume buttons. */
static void inputs_open(void)
{
    char path[64];

    click_init();
    for (int i = 0; i < MAX_INPUTS && input_count < MAX_INPUTS; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1];
            memset(sw, 0, sizeof(sw));
            if (ioctl(fd, EVIOCGSW(sizeof(sw)), sw) >= 0 &&
                ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
                  (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1UL))
                headphones_cached = 1;
            input_fd[input_count++] = fd;
        }
    }
    menu_opened_ms = now_ms();
}

/* Flush queued evdev events after a blocking or cancelled operation. */
static void inputs_drain(void)
{
    struct input_event ev[16];
    for (int i = 0; i < input_count; i++) {
        while (read(input_fd[i], ev, sizeof(ev)) > 0)
            ;
    }
}

/* Translate one evdev event; hardware volume adjusts card 0 Master directly. */
static enum key translate(const struct input_event *ev)
{
    enum key key;

    if (ev->type == EV_SW && ev->code == SW_HEADPHONE_INSERT) {
        headphones_cached = ev->value ? 1 : 0;
        return K_NONE;
    }
    if (ev->type == EV_KEY) {
        static struct iridium_overlay_chord chord;
        int ck = ev->code == KEY_LEFT || ev->code == KEY_RIGHT || ev->code == KEY_PLAYPAUSE;
        if (ck) {
            int act = iridium_overlay_chord_event(
                0, 0, 0, ev->code == KEY_LEFT, ev->code == KEY_RIGHT,
                ev->code == KEY_PLAYPAUSE, ev->value, &chord);
            if (act == IRIDIUM_OVERLAY_UPSCALE) {
                ir_upscale_save(!ir_upscale_setting());
                return K_NONE;
            }
            if (chord.fired)
                return K_NONE;
        }
    }
    if (ev->type != EV_KEY || ev->value == 0)
        return K_NONE;
    if (ev->code == KEY_VOLUMEUP || ev->code == KEY_VOLUMEDOWN) {
        if (ev->value == 1 || ev->value == 2)
            iridium_vol_step(ev->code == KEY_VOLUMEUP ? 1 : -1, headphones_cached);
        return K_NONE;
    }
    switch (ev->code) {
    case KEY_UP: case KEY_PAGEUP: key = K_UP; break;
    case KEY_DOWN: case KEY_PAGEDOWN: key = K_DOWN; break;
    case KEY_ENTER: key = ev->value == 1 ? K_SELECT : K_NONE; break;
    case KEY_BACK: key = ev->value == 1 ? K_BACK : K_NONE; break;
    case KEY_LEFT: key = K_LEFT; break;
    case KEY_RIGHT: case KEY_NEXTSONG: key = K_RIGHT; break;
    case KEY_PLAYPAUSE: key = ev->value == 1 ? K_PLAY : K_NONE; break;
    default: key = K_NONE; break;
    }
    if (key != K_NONE && ev->code != KEY_POWER)
        click();
    return key;
}

/* Wait up to timeout_ms (-1: infinite) for the next menu key or timeout. */
static enum key key_wait(int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];
    long long end = timeout_ms < 0 ? 0 : now_ms() + timeout_ms;

    if (test_dir) {
        static const char *k;
        if (!k)
            k = test_keys ? test_keys : "";
        if (timeout_ms >= 0 && *k != 'w')
            return K_TIMEOUT;
        switch (*k ? *k++ : 'b') {
        case 'u': return K_UP;
        case 'd': return K_DOWN;
        case 's': return K_SELECT;
        case 'l': return K_LEFT;
        case 'r': return K_RIGHT;
        case 'p': return K_PLAY;
        case 'w': return K_TIMEOUT;
        default: return K_BACK;
        }
    }
    if (!menu_opened_ms)
        menu_opened_ms = now_ms();
    for (;;) {
        int wait = -1;
        if (end) {
            wait = (int)(end - now_ms());
            if (wait <= 0)
                return K_TIMEOUT;
        }
        for (int i = 0; i < input_count; i++) {
            fds[i].fd = input_fd[i];
            fds[i].events = POLLIN;
        }
        if (poll(fds, (nfds_t)input_count, wait) <= 0)
            continue;
        for (int i = 0; i < input_count; i++) {
            struct input_event ev[16];
            ssize_t n;
            if (!(fds[i].revents & POLLIN))
                continue;
            n = read(input_fd[i], ev, sizeof(ev));
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= n; k += (ssize_t)sizeof(*ev)) {
                enum key key = translate(&ev[k / (ssize_t)sizeof(*ev)]);
                if (key != K_NONE && now_ms() - menu_opened_ms >= SETTLE_MS)
                    return key;
            }
        }
    }
}

static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - start->tv_sec) * 1000 +
           (now.tv_nsec - start->tv_nsec) / 1000000;
}

/* Execute iridium-youtube-ctl (or override binary tool_path) with up to 5 args,
 * optionally cancellable via Menu/Back (killing its entire process group).
 * Returns exit status, -2 if user cancelled, or -1 on error/timeout. */
static int ctl_exec(const char *tool_path, char *out, size_t size, int cancellable,
                    const char *a, const char *b, const char *c, const char *d, const char *e)
{
    int o[2];
    pid_t pid;
    size_t len = 0;
    int status, timed_out = 0, cancelled = 0;
    struct timespec start;
    long test_cancel_ms = -1;

    if (cancellable && test_dir && getenv("IRIDIUM_YT_CANCEL"))
        test_cancel_ms = 150;
    if (pipe2(o, O_CLOEXEC) < 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            if (dn > 2) close(dn);
        }
        dup2(o[1], STDOUT_FILENO);
        execl(tool_path, tool_path, a, b, c, d, e, (char *)NULL);
        _exit(127);
    }
    close(o[1]);
    if (pid > 0)
        setpgid(pid, pid);
    if (cancellable && !test_dir)
        inputs_drain();
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        long elapsed = elapsed_ms(&start);
        long left = CTL_TIMEOUT_MS - elapsed;
        if (left <= 0) { timed_out = 1; break; }
        if (test_cancel_ms >= 0) {
            long cleft = test_cancel_ms - elapsed;
            if (cleft <= 0) { cancelled = 1; break; }
            if (cleft < left) left = cleft;
        }
        struct pollfd fds[1 + MAX_INPUTS];
        nfds_t nfds = 1;
        fds[0].fd = o[0];
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        if (cancellable && !test_dir) {
            for (int i = 0; i < input_count; i++) {
                fds[nfds].fd = input_fd[i];
                fds[nfds].events = POLLIN;
                fds[nfds].revents = 0;
                nfds++;
            }
        }
        int pr = poll(fds, nfds, (int)left);
        if (pr < 0 && errno == EINTR) continue;
        if (pr == 0) {
            if (test_cancel_ms >= 0 && elapsed_ms(&start) >= test_cancel_ms) cancelled = 1;
            else timed_out = 1;
            break;
        }
        if (pr < 0) { timed_out = 1; break; }
        for (nfds_t i = 1; i < nfds; i++) {
            struct input_event ev[16];
            ssize_t kn;
            if (!(fds[i].revents & POLLIN)) continue;
            kn = read(fds[i].fd, ev, sizeof(ev));
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= kn; k += (ssize_t)sizeof(*ev)) {
                enum key key = translate(&ev[k / (ssize_t)sizeof(*ev)]);
                if (key == K_BACK && now_ms() - menu_opened_ms >= SETTLE_MS) {
                    cancelled = 1;
                    break;
                }
            }
            if (cancelled) break;
        }
        if (cancelled) break;
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char scratch[256];
            ssize_t n = read(o[0], len + 1 < size ? out + len : scratch,
                             len + 1 < size ? size - len - 1 : sizeof(scratch));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            if (len + 1 < size) len += (size_t)n;
        }
    }
    if (size)
        out[len < size ? len : size - 1] = 0;
    if ((cancelled || timed_out) && pid > 0) {
        kill(-pid, SIGTERM);
        struct pollfd pfd = { .fd = o[0], .events = POLLIN };
        if (poll(&pfd, 1, 200) <= 0)
            kill(-pid, SIGKILL);
        close(o[0]);
        waitpid(pid, &status, 0);
        if (cancelled && !test_dir)
            inputs_drain();
        return cancelled ? -2 : -1;
    }
    close(o[0]);
    if (pid < 0 || waitpid(pid, &status, 0) < 0)
        return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int yt_ctl(char *out, size_t size, int cancellable, const char *a,
                  const char *b, const char *c, const char *d, const char *e)
{
    const char *tool = getenv("IRIDIUM_YT_CTL");
    return ctl_exec(tool && tool[0] ? tool : CTL, out, size, cancellable, a, b, c, d, e);
}

/* Extract "error\tWHY" reason string if present. */
static const char *ctl_error(char *out)
{
    char *line = strstr(out, "error\t");
    if (!line) return NULL;
    line += 6;
    line[strcspn(line, "\r\n")] = 0;
    return line;
}

/* Word-wrapped message card; wait_ms < 0 draws "Menu: cancel", > 0 waits for key/timeout. */
static void message(const char *title, const char *body, int wait_ms)
{
    int max = panel.width - 2 * MARGIN, y = TITLE_H + 22;
    const char *p = body;

    frame(title);
    while (*p && y < panel.height - 24) {
        char line[160];
        int len = 0, last_space = 0;
        while (p[len] && p[len] != '\n' && len < (int)sizeof(line) - 1) {
            memcpy(line, p, (size_t)len + 1);
            line[len + 1] = 0;
            if (text_width(&UI_ROW, line) > max)
                break;
            if (p[len] == ' ')
                last_space = len;
            len++;
        }
        if (p[len] && p[len] != '\n' && last_space)
            len = last_space;
        if (len == 0 && *p && *p != '\n')
            len = 1;
        memcpy(line, p, (size_t)len);
        line[len] = 0;
        text(MARGIN, y, line, max, C_TEXT);
        y += 30;
        p += len;
        while (*p == ' ' || *p == '\n') {
            if (*p == '\n') {
                p++;
                while (*p == '\n') { y += 16; p++; }
                break;
            }
            p++;
        }
    }
    if (wait_ms > 0)
        text_f(&UI_SMALL, MARGIN, panel.height - 8, "Menu: back", C_DIM, max);
    else if (wait_ms < 0)
        text_f(&UI_SMALL, MARGIN, panel.height - 8, "Menu: cancel", C_DIM, max);
    panel_present();
    if (wait_ms > 0)
        key_wait(wait_ms);
}

/* Split tab-separated line in place into at most max pointers. */
static int split_tabs(char *line, char **f, int max)
{
    int n = 0;
    line[strcspn(line, "\r\n")] = 0;
    while (n < max) {
        f[n++] = line;
        char *tab = strchr(line, '\t');
        if (!tab) break;
        *tab = 0;
        line = tab + 1;
    }
    return n;
}

struct item {
    char label[160];
    char note[32];
    int selectable;
    int tag;
};

static int add_item(struct item *items, int *n, int selectable, int tag, const char *note,
                    const char *fmt, ...)
{
    va_list ap;
    if (*n >= MAX_ITEMS)
        return -1;
    struct item *it = &items[*n];
    va_start(ap, fmt);
    vsnprintf(it->label, sizeof(it->label), fmt, ap);
    va_end(ap);
    snprintf(it->note, sizeof(it->note), "%s", note ? note : "");
    it->selectable = selectable;
    it->tag = tag;
    return (*n)++;
}

/* Scrollable selector matching the Iridium list rows. Returns chosen index or -1. */
static int choose(const char *title, const struct item *items, int n, int *selected)
{
    int visible = (panel.height - TITLE_H) / ROW_H, top = 0;

    if (*selected >= n) *selected = n - 1;
    if (*selected < 0) *selected = 0;
    while (*selected > 0 && !items[*selected].selectable)
        (*selected)--;
    for (int i = *selected; i < n && n > 0 && !items[*selected].selectable; i++)
        if (items[i].selectable)
            *selected = i;
    for (;;) {
        top = *selected - visible / 2;
        if (top > n - visible) top = n - visible;
        if (top < 0) top = 0;
        frame(title);
        int home = !strcmp(title, "YouTube Music") && panel.width >= PANE_X + 60;
        int left_w = home ? PANE_X : panel.width;
        if (home) {
            int pw = panel.width - left_w;
            ir_osos_pane(panel.back, panel.width, panel.height, left_w, TITLE_H, pw,
                         panel.height - TITLE_H, IR_ICON_YTM, iridium_theme_is_dark());
            const char *head = "YouTube Music";
            const char *sub = "Search & sync";
            int hw = text_width(&UI_SMALL, head), sw = text_width(&UI_SMALL, sub);
            if (hw > pw - 16) hw = pw - 16;
            if (sw > pw - 16) sw = pw - 16;
            text_f(&UI_SMALL, left_w + (pw - hw) / 2, TITLE_H + 184, head, 0xFFFFFFu, pw - 16);
            text_f(&UI_SMALL, left_w + (pw - sw) / 2, TITLE_H + 200, sub, 0xE4ECF3u, pw - 16);
        }
        for (int i = top; i < n && i < top + visible; i++) {
            int y = TITLE_H + (i - top) * ROW_H;
            int sel = i == *selected && items[i].selectable;
            int right = left_w - MARGIN;
            if (sel)
                vgrad(0, y, left_w, ROW_H, C_SEL_TOP, C_SEL_BOT);
            if (items[i].note[0]) {
                int w = text_width(&UI_SMALL, items[i].note);
                text_f(&UI_SMALL, right - w, y + 18, items[i].note, sel ? C_ONSEL : C_ACCENT, w + 1);
                right -= w + 10;
            } else if (items[i].selectable && strcmp(items[i].label, "Done") != 0) {
                ir_osos_chevron(panel.back, panel.width, panel.height, right - 10,
                                y + ROW_H / 2, sel ? C_ONSEL : C_DIM);
                right -= 18;
            }
            uint32_t ink = sel ? C_ONSEL : items[i].selectable ? C_TEXT : C_DIM;
            if (items[i].selectable)
                text(MARGIN, y + 20, items[i].label, right - MARGIN, ink);
            else
                text_f(&UI_SMALL, MARGIN, y + 18, items[i].label, ink, right - MARGIN);
        }
        if (top + visible < n)
            for (int k = 0; k < 6; k++)
                for (int x = 0; x < left_w; x++)
                    blend(x, TITLE_H + visible * ROW_H - 6 + k, C_BACK, (unsigned)(k * 34));
        panel_present();
        switch (key_wait(-1)) {
        case K_UP:
            for (int i = *selected - 1; i >= 0; i--)
                if (items[i].selectable) { *selected = i; break; }
            break;
        case K_DOWN:
            for (int i = *selected + 1; i < n; i++)
                if (items[i].selectable) { *selected = i; break; }
            break;
        case K_SELECT: case K_RIGHT:
            if (n > 0 && items[*selected].selectable)
                return *selected;
            break;
        case K_BACK: case K_LEFT:
            return -1;
        default: break;
        }
    }
}

/* Clickwheel text picker (abc / ABC / 123 / symbols). Returns 1 when submitted. */
static int enter_text(const char *title, char *out, size_t size)
{
    int set = 0, pick = 0, max = panel.width - 2 * MARGIN;
    size_t len = strlen(out);

    for (;;) {
        const char *chars = IR_CHARSET_SETS[set];
        int n = (int)strlen(chars), choices = ir_charset_choices(set);
        frame(title);
        int fy = TITLE_H + 14;
        fill(MARGIN, fy, max, 28, C_BAR_RULE);
        fill(MARGIN + 1, fy + 1, max - 2, 26, C_FIELD);
        const char *shown = out;
        while (text_width(&UI_ROW, shown) > max - 30 && *shown)
            shown++;
        int x = text(MARGIN + 10, fy + 20, shown, max - 30, C_TEXT);
        fill(x + 1, fy + 6, 2, 16, C_SEL_BOT);

        int sy = fy + 56, cell = 28;
        vgrad(panel.width / 2 - cell / 2, sy, cell, 36, C_SEL_TOP, C_SEL_BOT);
        for (int d = -5; d <= 5; d++) {
            int idx = ((pick + d) % choices + choices) % choices;
            uint32_t ink = d == 0 ? C_ONSEL : (d == -1 || d == 1) ? C_TEXT : C_DIM;
            if (idx == n) {
                int gx = panel.width / 2 + d * cell - IR_ENTER_GLYPH_W / 2;
                int gy = sy + (36 - IR_ENTER_GLYPH_H) / 2;
                for (int r = 0; r < IR_ENTER_GLYPH_H; r++)
                    for (int k = 0; k < IR_ENTER_GLYPH_W; k++)
                        blend(gx + k, gy + r, ink, IR_ENTER_GLYPH[r * IR_ENTER_GLYPH_W + k]);
            } else {
                char ch[2] = { chars[idx], 0 };
                const char *label = ch[0] == ' ' ? "_" : ch;
                int w = text_width(&UI_ROW, label);
                text(panel.width / 2 + d * cell - w / 2, sy + 25, label, cell, ink);
            }
        }
        char hint[32];
        snprintf(hint, sizeof(hint), "Play: %s", IR_CHARSET_NAMES[(set + 1) % IR_CHARSET_COUNT]);
        text_f(&UI_SMALL, MARGIN, panel.height - 34, "Select: add   Prev: delete   Enter: confirm", C_DIM, max);
        text_f(&UI_SMALL, MARGIN, panel.height - 14, hint, C_DIM, max / 2);
        int mw = text_width(&UI_SMALL, "Menu: cancel");
        text_f(&UI_SMALL, panel.width - MARGIN - mw, panel.height - 14, "Menu: cancel", C_DIM, mw + 1);
        panel_present();
        switch (key_wait(-1)) {
        case K_UP: pick = (pick + choices - 1) % choices; break;
        case K_DOWN: pick = (pick + 1) % choices; break;
        case K_SELECT:
            if (pick == n) return 1;
            if (len + 1 < size) { out[len++] = chars[pick]; out[len] = 0; }
            break;
        case K_LEFT:
            if (len) out[--len] = 0;
            break;
        case K_PLAY: set = (set + 1) % IR_CHARSET_COUNT; pick = 0; break;
        case K_RIGHT: return 1;
        case K_BACK: return 0;
        default: break;
        }
    }
}

struct track_row {
    char id[48];
    char dur[16];
    char title[128];
    char artist[96];
    char album[96];
    char thumb[256];
};

/* Parse TSV lines output by search/playlist into track_row array and show list + download UI. */
static void track_list_page(const char *heading, char *raw)
{
    struct track_row tracks[MAX_ITEMS];
    struct item items[MAX_ITEMS];
    int nt = 0, ni = 0, sel = 0;

    for (char *p = raw; p && *p && nt < MAX_ITEMS; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        if (!p[0] || !strcmp(p, "ok")) { p = nl; continue; }
        char *f[6] = { 0 };
        int nf = split_tabs(p, f, 6);
        if (nf >= 3 && f[0][0] && strcmp(f[0], "error") != 0) {
            struct track_row *t = &tracks[nt];
            snprintf(t->id, sizeof(t->id), "%s", f[0]);
            snprintf(t->dur, sizeof(t->dur), "%s", nf > 1 ? f[1] : "--:--");
            snprintf(t->title, sizeof(t->title), "%s", f[2]);
            snprintf(t->artist, sizeof(t->artist), "%s", nf > 3 ? f[3] : "");
            snprintf(t->album, sizeof(t->album), "%s", nf > 4 ? f[4] : "");
            snprintf(t->thumb, sizeof(t->thumb), "%s", nf > 5 ? f[5] : "");
            if (t->artist[0] && strcmp(t->artist, "YouTube") != 0)
                add_item(items, &ni, 1, nt, t->dur, "%s - %s", t->title, t->artist);
            else
                add_item(items, &ni, 1, nt, t->dur, "%s", t->title);
            nt++;
        }
        p = nl;
    }

    if (nt == 0) {
        message(heading, "No matching songs were returned.", 3500);
        return;
    }

    for (;;) {
        int k = choose(heading, items, ni, &sel);
        if (k < 0) return;
        struct track_row *t = &tracks[items[k].tag];
        char busy[320];
        snprintf(busy, sizeof(busy), "Downloading:\n%s\n%s\n\nThis fetches artwork and updates the iPod library.",
                 t->title, t->artist);
        message("Downloading", busy, -1);

        char out[2048] = "";
        int rc = yt_ctl(out, sizeof(out), 1, "download", t->id, t->title, t->artist, t->album);
        if (rc == -2)
            continue;
        if (rc == 0 && strstr(out, "ok\t")) {
            message("Added to library",
                    "Ready to play in iPod software, Rockbox, and Desktop.", 2500);
        } else {
            const char *why = ctl_error(out);
            message("Download failed", why ? why : "Could not download this song.", 5000);
        }
    }
}

/* Search flow using the clickwheel picker. */
static void search_page(void)
{
    char query[96] = "";
    if (!enter_text("Search YouTube", query, sizeof(query)) || !query[0])
        return;

    message("Searching", "Looking up songs on YouTube Music...", -1);
    char out[16384] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "search", query, NULL, NULL, NULL);
    if (rc == -2)
        return;
    if (rc != 0) {
        const char *why = ctl_error(out);
        message("Search failed", why ? why : "Check the Wi-Fi connection and try again.", 4500);
        return;
    }
    track_list_page(query, out);
}

/* Device-code sign-in screen: displays URL + user code and polls until approved or Menu. */
static void sign_in_page(void)
{
    message("YouTube Sign-In", "Requesting a Google device sign-in code...", -1);
    char out[1024] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "auth-begin", NULL, NULL, NULL, NULL);
    if (rc == -2)
        return;
    char *f[6] = { 0 };
    if (rc != 0 || split_tabs(out, f, 6) < 4 || strcmp(f[0], "code") != 0) {
        const char *why = ctl_error(out);
        message("Sign-In Failed", why ? why : "Could not start Google device sign-in.", 4500);
        return;
    }
    const char *user_code = f[1];
    const char *verify_url = f[2][0] ? f[2] : "google.com/device";
    int interval_s = atoi(f[3]);
    if (interval_s < 3) interval_s = 5;

    for (int attempt = 0; attempt < 180; attempt++) {
        frame("Sign in with Google");
        int max = panel.width - 2 * MARGIN;
        text_f(&UI_SMALL, MARGIN, TITLE_H + 24, "On a phone or computer, visit:", C_DIM, max);
        int uw = text_width(&UI_ROW, verify_url);
        text((panel.width - uw) / 2, TITLE_H + 50, verify_url, max, C_TEXT);

        int box_w = 290, box_h = 64;
        int bx = (panel.width - box_w) / 2, by = TITLE_H + 70;
        fill(bx, by, box_w, box_h, C_SEL_BOT);
        fill(bx + 2, by + 2, box_w - 4, box_h - 4, C_FIELD);
        int cw = text_width(&UI_TITLE, user_code);
        text_f(&UI_TITLE, (panel.width - cw) / 2, by + 28, user_code, C_SEL_BOT, box_w - 16);

        text_f(&UI_SMALL, MARGIN, panel.height - 32, "Waiting for approval in browser...", C_DIM, max);
        text_f(&UI_SMALL, MARGIN, panel.height - 10, "Menu: cancel", C_DIM, max);
        panel_present();

        enum key k = key_wait(interval_s * 1000);
        if (k == K_BACK || k == K_LEFT)
            return;

        char pout[512] = "";
        int prc = yt_ctl(pout, sizeof(pout), 0, "auth-poll", NULL, NULL, NULL, NULL);
        if (prc == 0 && !strncmp(pout, "ok\t", 3)) {
            char *pf[3] = { 0 };
            split_tabs(pout, pf, 3);
            char msg[192];
            snprintf(msg, sizeof(msg), "Account connected: %s", pf[1] && pf[1][0] ? pf[1] : "YouTube");
            message("Signed in", msg, 2500);
            return;
        }
        if (strstr(pout, "slow_down"))
            interval_s += 5;
        else if (strstr(pout, "error\t")) {
            const char *why = ctl_error(pout);
            message("Sign-In Ended", why ? why : "Code expired or was denied.", 4500);
            return;
        }
    }
}

/* Playlists list + drilldown into a chosen playlist. */
static void playlists_page(void)
{
    message("Playlists", "Loading your YouTube playlists...", -1);
    char out[16384] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "playlists", NULL, NULL, NULL, NULL);
    if (rc == -2)
        return;
    if (rc != 0) {
        const char *why = ctl_error(out);
        message("Playlists", why ? why : "Could not load playlists.", 4500);
        return;
    }

    char pids[MAX_ITEMS][96];
    char titles[MAX_ITEMS][128];
    struct item items[MAX_ITEMS];
    int n = 0;

    for (char *p = out; p && *p && n < MAX_ITEMS; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl++ = 0;
        if (!p[0] || !strcmp(p, "ok")) { p = nl; continue; }
        char *f[3] = { 0 };
        if (split_tabs(p, f, 3) >= 3 && f[0][0] && strcmp(f[0], "error") != 0) {
            snprintf(pids[n], sizeof(pids[n]), "%s", f[0]);
            snprintf(titles[n], sizeof(titles[n]), "%s", f[2]);
            add_item(items, &n, 1, n, f[1], "%s", f[2]);
        }
        p = nl;
    }
    if (n == 0) {
        message("Playlists", "No saved playlists were found on this account.", 3500);
        return;
    }

    int sel = 0;
    for (;;) {
        int k = choose("My Playlists", items, n, &sel);
        if (k < 0) return;
        message(titles[k], "Loading playlist tracks...", -1);
        char tout[16384] = "";
        int trc = yt_ctl(tout, sizeof(tout), 1, "playlist", pids[k], NULL, NULL, NULL);
        if (trc == -2) continue;
        if (trc != 0) {
            const char *why = ctl_error(tout);
            message("Playlists", why ? why : "Could not read playlist.", 4000);
            continue;
        }
        track_list_page(titles[k], tout);
    }
}

/* Trigger an immediate library rescan so manual SD edits & new tracks sync cleanly. */
static void sync_library_page(void)
{
    message("Sync Library", "Scanning Music and iPod_Control...", -1);
    char out[512] = "";
    const char *lib = getenv("IRIDIUM_YT_LIB");
    int rc = ctl_exec(lib && lib[0] ? lib : LIB_CTL, out, sizeof(out), 1, "sync",
                      NULL, NULL, NULL, NULL);
    if (rc == -2) return;
    if (rc == 0)
        message("Library Synced", "iTunesDB and album artwork are up to date.", 2200);
    else
        message("Sync Library", "Could not sync the vPod drive right now.", 3500);
}

/* Query current auth status from helper. Returns 1 if signed in. */
static int check_signed_in(char *label, size_t label_sz)
{
    char out[512] = "";
    label[0] = 0;
    if (yt_ctl(out, sizeof(out), 0, "auth-state", NULL, NULL, NULL, NULL) != 0)
        return 0;
    char *f[4] = { 0 };
    if (split_tabs(out, f, 4) >= 2 && !strcmp(f[0], "signed_in") && !strcmp(f[1], "1")) {
        const char *who = (f[3] && f[3][0]) ? f[3] : (f[2] && f[2][0] ? f[2] : "Signed in");
        snprintf(label, label_sz, "%s", who);
        return 1;
    }
    return 0;
}

static void home_page(void)
{
    int sel = 0;
    for (;;) {
        char who[64];
        int signed_in = check_signed_in(who, sizeof(who));
        struct item it[8];
        int n = 0;

        /* Signed out, sign-in is the first action: the owner asked for a
         * login flow before search/playlists, while public search remains
         * one row below for anyone who does not want an account. */
        if (!signed_in)
            add_item(it, &n, 1, 'i', "Sign in", "Connect YouTube Music");
        add_item(it, &n, 1, 's', "Music", "Search music");
        add_item(it, &n, 1, 'p', signed_in ? "Account" : "My Playlists",
                 signed_in ? "My Playlists" : "Sign in first");
        if (signed_in)
            add_item(it, &n, 1, 'o', who, "Sign out");
        add_item(it, &n, 1, 'y', "iTunesDB", "Sync music library");
        add_item(it, &n, 1, 'q', NULL, "Done");

        int k = choose("YouTube Music", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 's')
            search_page();
        else if (it[k].tag == 'p') {
            if (!signed_in)
                sign_in_page();
            if (check_signed_in(who, sizeof(who)))
                playlists_page();
        } else if (it[k].tag == 'i')
            sign_in_page();
        else if (it[k].tag == 'o') {
            char out[256] = "";
            yt_ctl(out, sizeof(out), 0, "auth-logout", NULL, NULL, NULL, NULL);
            message("Signed out", "Removed stored YouTube account token.", 1800);
        } else if (it[k].tag == 'y')
            sync_library_page();
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    iridium_tz_apply();
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    test_dir = getenv("IRIDIUM_YT_TEST");
    test_keys = getenv("IRIDIUM_YT_KEYS");
    if (panel_open() < 0) {
        fprintf(stderr, "iridium-youtube: no usable panel at %s\n", PANEL_PATH);
        return 1;
    }
    inputs_open();
    home_page();
    return 0;
}
