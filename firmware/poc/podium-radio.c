/*
 * podium-radio - the Quick Menu of the vPod: Bluetooth, Wi-Fi, wireless audio,
 * the USB connection presented to the guest, and the microphone and FM radio
 * accessories the layer feeds it.
 *
 * The iPod software has no radios, so these menus are Linux programs: the
 * guest asks for them with a hypercall (an injected Settings row in the iPod
 * software, a plugin in Rockbox), the front end starts this program, and the
 * guest keeps running underneath, so music goes on playing. This program
 * draws on the panel and reads the wheel and keys itself until the owner
 * leaves the menu; the front end ignores input and frames meanwhile, then
 * redraws the guest's screen.
 *
 * Every action goes through podium-radio-ctl (see that script for the verbs
 * and their output), so the radio layer can change without rebuilding this.
 *
 * Usage: podium-radio [bluetooth|wifi]   (the page to open; default: the top)
 *        podium-radio --usb ipod|rockbox (the USB disk mode screen, until a signal)
 * Exit status 0. The chosen audio output is left in /data/podium/audio-route.
 */
#define _GNU_SOURCE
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
#include "podium-ui-font.h"

#define PANEL_PATH "/dev/fb0"
#define CTL "/usr/bin/podium-radio-ctl"
/* The native YouTube Music screen. IRIDIUM_YOUTUBE_BIN overrides it only for
 * a host-side entry-point test; the production path is fixed. */
#define YOUTUBE_BIN "/usr/bin/iridium-youtube"
#define CTL_TIMEOUT_MS 30000            /* bounded wait; Menu cancels anytime */
#define MAX_INPUTS 32
#define MAX_ITEMS 64
#define TITLE_H 20                      /* the Iridium menu's title bar, px (240p) */
#define ROW_H 28                        /* its list rows */
#define MARGIN 12                       /* its left and right text inset */
#define SETTLE_MS 400                   /* keys still down from the press that opened the menu */

/* Colours (XRGB8888) from the active Light or Dark theme (iridium-theme.h),
 * matching the Iridium selector and Remote VNC panel palette. */
#define C_BACK      (iridium_theme_current()->ground)
#define C_TEXT      (iridium_theme_current()->ink)
#define C_DIM       (iridium_theme_current()->ink_soft)
#define C_OFF       (iridium_theme_current()->ink_off)
#define C_BAR_TOP   (iridium_theme_current()->bar_top)
#define C_BAR_BOT   (iridium_theme_current()->bar_bottom)
#define C_BAR_RULE  (iridium_theme_current()->bar_rule)
#define C_SEL_TOP   (iridium_theme_current()->sel_top)
#define C_SEL_BOT   (iridium_theme_current()->sel_bottom)
#define C_ONSEL     (iridium_theme_current()->on_sel)
#define C_FIELD     (iridium_theme_current()->field)
#define C_ACCENT    (iridium_theme_current()->accent)
#define C_BAR_INK   (iridium_theme_is_dark() ? 0xE8E8E8u : 0x000000u)
#define PANE_X      213          /* two-pane split: left 2/3, right OSOS sky */

/* The panel: the mapped framebuffer and an off-screen copy that is drawn
 * into and copied over in one go, so a menu never flickers. */
static struct {
    int fd, width, height;          /* logical 320x240 Iridium UI */
    int out_w, out_h, stride;       /* real / test output panel */
    uint8_t *mem;
    size_t size;
    uint32_t *back;
} panel = { .fd = -1 };

static int input_fd[MAX_INPUTS], input_count;
static long long menu_opened_ms;        /* used to skip keys held at menu open */

/* Test mode, for checking the layout on a computer: PODIUM_RADIO_TEST=dir
 * draws into memory and writes each presented picture to dir/NNN.ppm, and
 * PODIUM_RADIO_KEYS replays keys (u d s b l r p; w lets a timed wait end)
 * instead of reading evdev. PODIUM_RADIO_CTL names a stand-in helper. */
static const char *test_dir, *test_keys;

/* The keys of the menus, from the Y2's evdev codes. */
enum key { K_NONE, K_UP, K_DOWN, K_SELECT, K_BACK, K_LEFT, K_RIGHT, K_PLAY, K_TIMEOUT };

/* Milliseconds on the monotonic clock. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Open and map the framebuffer; only 32-bit pixels, as the Y2 has. */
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

/* Copy the off-screen picture to the panel and ask fbdev to show it. */
static struct surface radio_scale_surface;
static uint32_t radio_scale_out[480 * 360];

/* Present the 320x240 Iridium screen through the guest's own scaler,
 * sharpening, contrast and upscale setting. */
static void panel_present(void)
{
    struct fb_var_screeninfo var;
    int up = ir_upscale_setting(), enhance = ir_enhance_setting();
    struct ir_scale_out o = { radio_scale_out, 480, 360, 480 * 4 };

    ir_present_240p(&o, panel.back, &radio_scale_surface, up, enhance);
    if (test_dir) {
        static int seq;
        char path[512];
        snprintf(path, sizeof(path), "%s/%03d.ppm", test_dir, seq++);
        FILE *f = fopen(path, "wb");
        if (!f)
            return;
        fprintf(f, "P6 %d %d 255\n", 480, 360);
        for (int i = 0; i < 480 * 360; i++) {
            uint32_t v = radio_scale_out[i];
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
        memcpy(panel.mem + (size_t)y * panel.stride, radio_scale_out + (size_t)y * 480,
               (size_t)cw * 4);
    if (ioctl(panel.fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(panel.fd, FBIOPAN_DISPLAY, &var);
    }
}

/* Fill a rectangle of the off-screen picture, clipped to the panel. */
static void fill(int x, int y, int w, int h, uint32_t rgb)
{
    int x1 = x + w > panel.width ? panel.width : x + w;
    int y1 = y + h > panel.height ? panel.height : y + h;

    for (int r = y < 0 ? 0 : y; r < y1; r++)
        for (int c = x < 0 ? 0 : x; c < x1; c++)
            panel.back[(size_t)r * panel.width + c] = rgb;
}

/* Blend rgb into the pixel at (x, y) with coverage alpha (0-255). */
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

/* A vertical gradient from top to bottom colour over a rectangle. */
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

/* Width in pixels of s in font f (characters outside ASCII count as '?'). */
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

/* Draw s in font f with its baseline at y, anti-aliased. When it is wider
 * than max_w pixels it is cut and ends in "...". Returns the x after it. */
static int text_f(const struct ui_font *f, int x, int y, const char *s, uint32_t rgb, int max_w)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "%s", s);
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

/* The row text (the list rows' size) at baseline y; see text_f. */
static int text(int x, int y, const char *s, int max_w, uint32_t rgb)
{
    return text_f(&UI_ROW, x, y, s, rgb, max_w);
}

/* Clear the picture and draw the OSOS title bar: real StatusBarWhite
 * gradient, title left aligned, OSOS battery gauge at the right. */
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

/* Open every evdev node: the wheel and the keys are separate devices. */
static void inputs_open(void)
{
    char path[64];

    for (int i = 0; i < MAX_INPUTS && input_count < MAX_INPUTS; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0)
            input_fd[input_count++] = fd;
    }
    menu_opened_ms = now_ms();
}

/* Discard pending evdev events (e.g. after cancelling a long radio call). */
static void inputs_drain(void)
{
    struct input_event ev[16];

    for (int i = 0; i < input_count; i++) {
        while (read(input_fd[i], ev, sizeof(ev)) > 0)
            ;
    }
}

/* Both volume buttons together take a screenshot, even while this menu owns
 * the panel. The helper reads /dev/fb0 and queues the copy into Photos. */
static int radio_vol_up, radio_vol_down, radio_vol_fired;
static void radio_screenshot(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        pid_t g = fork();
        if (g == 0) {
            execl("/usr/bin/iridium-screenshot", "iridium-screenshot", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0)
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
}
static void radio_vol_event(const struct input_event *ev)
{
    if (ev->type != EV_KEY)
        return;
    if (ev->code == KEY_VOLUMEUP)
        radio_vol_up = ev->value != 0;
    else if (ev->code == KEY_VOLUMEDOWN)
        radio_vol_down = ev->value != 0;
    else
        return;
    if (ev->value == 0) {
        if (!radio_vol_up || !radio_vol_down)
            radio_vol_fired = 0;
        return;
    }
    if (ev->value == 1 && radio_vol_up && radio_vol_down && !radio_vol_fired) {
        radio_vol_fired = 1;
        radio_screenshot();
    }
}

/* Translate one evdev event into a menu key. The wheel's detents arrive as
 * up/down (and page up/down for a fast turn); buttons act on the press. */
static enum key translate(const struct input_event *ev)
{
    enum key key;
    static struct iridium_overlay_chord chord;

    if (ev->type == EV_KEY) {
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
    /* The radio overlay is an Iridium screen too: the same wheel click as
     * the selector, the guest and the desktop. */
    if (key != K_NONE && ev->code != KEY_POWER)
        click();
    return key;
}

/* Wait up to timeout_ms (-1: no limit) for the next menu key. */
static enum key key_wait(int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];
    long long end = timeout_ms < 0 ? 0 : now_ms() + timeout_ms;

    if (test_dir) {                     /* scripted keys; the end of the script is Back */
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
                radio_vol_event(&ev[k / (ssize_t)sizeof(*ev)]);
                enum key key = translate(&ev[k / (ssize_t)sizeof(*ev)]);
                if (key != K_NONE && now_ms() - menu_opened_ms >= SETTLE_MS)
                    return key;
            }
        }
    }
}

/* Return milliseconds elapsed since start on CLOCK_MONOTONIC. */
static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - start->tv_sec) * 1000 +
           (now.tv_nsec - start->tv_nsec) / 1000000;
}

/* Run podium-radio-ctl with up to three arguments. stdin_text, if not NULL,
 * is written to its standard input (a Wi-Fi password: never in argv). Its
 * standard output goes to out (NUL-terminated, cut at size). When cancellable
 * is non-zero, pressing Menu/Back terminates the helper process group cleanly
 * and returns -2 so long Bluetooth/Wi-Fi operations never strand the user.
 * Returns the script's exit status, -2 on user cancel, or -1 on error/timeout. */
static int ctl_run(char *out, size_t size, const char *stdin_text, const char *a,
                   const char *b, const char *c, int cancellable)
{
    int o[2], in[2];
    pid_t pid;
    size_t len = 0;
    int status, timed_out = 0, cancelled = 0;
    struct timespec start;
    long test_cancel_ms = -1;

    if (cancellable && test_dir && getenv("PODIUM_RADIO_CANCEL"))
        test_cancel_ms = 150;
    if (pipe2(o, O_CLOEXEC) < 0)
        return -1;
    if (pipe2(in, O_CLOEXEC) < 0) {
        close(o[0]);
        close(o[1]);
        return -1;
    }
    pid = fork();
    if (pid == 0) {
        setpgid(0, 0);              /* the timeout/cancel kills the script and its tools */
        dup2(in[0], STDIN_FILENO);
        dup2(o[1], STDOUT_FILENO);
        const char *tool = getenv("PODIUM_RADIO_CTL");    /* test mode: a stand-in */
        execl(tool ? tool : CTL, CTL, a, b, c, (char *)NULL);
        _exit(127);
    }
    close(o[1]);
    close(in[0]);
    if (pid > 0)
        setpgid(pid, pid);
    if (pid > 0 && stdin_text) {
        ssize_t w = write(in[1], stdin_text, strlen(stdin_text));
        (void)w;
        w = write(in[1], "\n", 1);
        (void)w;
    }
    close(in[1]);
    if (cancellable && !test_dir)
        inputs_drain();
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        long elapsed = elapsed_ms(&start);
        long left = CTL_TIMEOUT_MS - elapsed;
        if (left <= 0) {
            timed_out = 1;
            break;
        }
        if (test_cancel_ms >= 0) {
            long cleft = test_cancel_ms - elapsed;
            if (cleft <= 0) {
                cancelled = 1;
                break;
            }
            if (cleft < left)
                left = cleft;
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
        if (pr < 0 && errno == EINTR)
            continue;
        if (pr == 0) {
            if (test_cancel_ms >= 0 && elapsed_ms(&start) >= test_cancel_ms) {
                cancelled = 1;
                break;
            }
            timed_out = 1;          /* timeout: kill, never block */
            break;
        }
        if (pr < 0) {
            timed_out = 1;
            break;
        }
        for (nfds_t i = 1; i < nfds; i++) {
            struct input_event ev[16];
            ssize_t kn;
            if (!(fds[i].revents & POLLIN))
                continue;
            kn = read(fds[i].fd, ev, sizeof(ev));
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= kn; k += (ssize_t)sizeof(*ev)) {
                radio_vol_event(&ev[k / (ssize_t)sizeof(*ev)]);
                enum key key = translate(&ev[k / (ssize_t)sizeof(*ev)]);
                if (key == K_BACK && now_ms() - menu_opened_ms >= SETTLE_MS) {
                    cancelled = 1;
                    break;
                }
            }
            if (cancelled)
                break;
        }
        if (cancelled)
            break;
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char scratch[256];
            ssize_t n = read(o[0], len + 1 < size ? out + len : scratch,
                             len + 1 < size ? size - len - 1 : sizeof(scratch));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            if (len + 1 < size)
                len += (size_t)n;
        }
    }
    if (size)
        out[len < size ? len : size - 1] = 0;
    if ((cancelled || timed_out) && pid > 0) {
        /* Try SIGTERM first so shell traps clean up bluetoothctl/FIFOs, then SIGKILL. */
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

static int ctl(char *out, size_t size, const char *stdin_text, const char *a,
               const char *b, const char *c)
{
    return ctl_run(out, size, stdin_text, a, b, c, 0);
}

/* The message an action ended with: "error<TAB>why" gives why, else NULL. */
static const char *ctl_error(char *out)
{
    char *line = strstr(out, "error\t");
    if (!line)
        return NULL;
    line += 6;
    line[strcspn(line, "\n")] = 0;
    return line;
}

/* Show lines of text centred under a title, word-wrapped. With wait_ms > 0
 * it waits that long or for a key; 0 only draws (a "please wait" screen). */
static void message(const char *title, const char *body, int wait_ms)
{
    int max = panel.width - 2 * MARGIN, y = TITLE_H + 22;
    const char *p = body;

    frame(title);
    while (*p && y < panel.height - 24) {
        /* take whole words while they fit; a new line always breaks */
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
        y += 32;
        p += len;
        while (*p == ' ' || *p == '\n')
            p++;
    }
    if (wait_ms > 0)
        text_f(&UI_SMALL, MARGIN, panel.height - 8, "Menu: back", C_DIM, max);
    else if (wait_ms < 0)
        text_f(&UI_SMALL, MARGIN, panel.height - 8, "Menu: cancel", C_DIM, max);
    panel_present();
    if (wait_ms > 0)
        key_wait(wait_ms);
}

/* Draw a cancellable "please wait" screen while a background radio action runs. */
static void busy_message(const char *title, const char *body)
{
    message(title, body, -1);
}

/* Split a tab-separated line in place into at most max fields (empty fields
 * kept, the trailing newline dropped). Returns the number of fields. */
static int fields(char *line, char **f, int max)
{
    int n = 0;
    line[strcspn(line, "\n")] = 0;
    while (n < max) {
        f[n++] = line;
        char *tab = strchr(line, '\t');
        if (!tab)
            break;
        *tab = 0;
        line = tab + 1;
    }
    return n;
}

/* One row of a list: what it says, a short note on the right, and whether
 * it can be chosen (an information row cannot). */
struct item {
    char label[96];
    char note[24];
    int selectable;
    int tag;                    /* what the caller needs to act on the row */
};

/* Right-pane icon and caption for the two-pane Quick Menu, matching the
 * RepriseOS Settings preview pane. */
static int pane_icon_for(int tag)
{
    switch (tag) {
    case 'w': return IR_ICON_WIFI;
    case 'b': return IR_ICON_BT;
    case 'y': return IR_ICON_YTM;
    default: return IR_ICON_RADIO;
    }
}

static const char *pane_hint_for(int tag)
{
    switch (tag) {
    case 'w': return "Wi-Fi networks";
    case 'b': return "Bluetooth audio";
    case 'y': return "YouTube Music";
    case 'U': return "Finder, iTunes sync";
    case 'a': return "Audio output";
    case 'x': return "Stop & display";
    case 's': return "Wireless audio";
    default: return "FM radio";
    }
}

/* Show a list and let the owner choose. Returns the chosen row's index,
 * -1 for Back. *selected keeps the cursor between calls. With pane set the
 * list is the left 2/3 and the right 1/3 is the OSOS sky with the selected
 * row's icon, heading and subtitle (RepriseOS two-pane settings layout). */
static int choose_pane(const char *title, const struct item *items, int n, int *selected,
                       int pane)
{
    int visible = (panel.height - TITLE_H) / ROW_H, top = 0;

    if (*selected >= n)
        *selected = n - 1;
    while (*selected > 0 && !items[*selected].selectable)
        (*selected)--;
    /* information rows at the top: start on the first row that can be chosen */
    for (int i = *selected; i < n && n > 0 && !items[*selected].selectable; i++)
        if (items[i].selectable)
            *selected = i;
    for (;;) {
        /* keep the selection near the middle, as the Iridium menu does */
        top = *selected - visible / 2;
        if (top > n - visible)
            top = n - visible;
        if (top < 0)
            top = 0;
        frame(title);
        int wifi_title = !strcmp(title, "Wi-Fi") || !strcmp(title, "Choose a network");
        int bt_title = !strcmp(title, "Bluetooth");
        int left_w = pane && panel.width >= PANE_X + 60 ? PANE_X : panel.width;
        if (left_w < panel.width) {
            int pw = panel.width - left_w;
            int cur = (n > 0 && *selected >= 0 && *selected < n) ? *selected : 0;
            int icon = n > 0 ? (wifi_title ? IR_ICON_WIFI
                             : bt_title ? IR_ICON_BT : pane_icon_for(items[cur].tag))
                            : IR_ICON_RADIO;
            ir_osos_pane(panel.back, panel.width, panel.height, left_w, TITLE_H, pw,
                         panel.height - TITLE_H, icon, iridium_theme_is_dark());
            if (n > 0) {
                const char *head = items[cur].label[0] ? items[cur].label : title;
                int toggle_note = !strcmp(items[cur].note, "On") || !strcmp(items[cur].note, "Off");
                const char *sub = items[cur].note[0] && !toggle_note ? items[cur].note
                                 : wifi_title ? "Wi-Fi networks"
                                 : bt_title ? "Bluetooth audio"
                                 : pane_hint_for(items[cur].tag);
                int hw = text_width(&UI_SMALL, head);
                if (hw > pw - 16)
                    hw = pw - 16;
                text_f(&UI_SMALL, left_w + (pw - hw) / 2, TITLE_H + 184, head,
                       0xFFFFFFu, pw - 16);
                int sw = text_width(&UI_SMALL, sub);
                if (sw > pw - 16)
                    sw = pw - 16;
                text_f(&UI_SMALL, left_w + (pw - sw) / 2, TITLE_H + 200, sub,
                       0xE4ECF3u, pw - 16);
            }
        }
        for (int i = top; i < n && i < top + visible; i++) {
            int y = TITLE_H + (i - top) * ROW_H;
            int sel = i == *selected && items[i].selectable;
            int right = left_w - MARGIN;
            if (sel)
                vgrad(0, y, left_w, ROW_H, C_SEL_TOP, C_SEL_BOT);
            if (items[i].note[0] && (!strcmp(items[i].note, "On") || !strcmp(items[i].note, "Off"))) {
                ir_osos_toggle(panel.back, panel.width, panel.height, right - 30,
                               y + (ROW_H - 16) / 2, !strcmp(items[i].note, "On"),
                               iridium_theme_is_dark());
                right -= 40;
            } else if (items[i].note[0]) {
                int w = text_width(&UI_SMALL, items[i].note);
                text_f(&UI_SMALL, right - w, y + 18, items[i].note, sel ? C_ONSEL : C_ACCENT, w + 1);
                right -= w + 10;
            } else if (items[i].selectable && strcmp(items[i].label, "Done") != 0 &&
                       strcmp(items[i].label, "Set up later") != 0 &&
                       strcmp(items[i].label, "Search again") != 0) {
                ir_osos_chevron(panel.back, panel.width, panel.height, right - 8,
                                y + ROW_H / 2, sel ? C_ONSEL : C_DIM);
                right -= 20;
            }
            uint32_t ink = sel ? C_ONSEL : items[i].selectable ? C_TEXT : C_DIM;
            if (items[i].selectable)
                text(MARGIN, y + 20, items[i].label, right - MARGIN, ink);
            else                        /* an information row: small print */
                text_f(&UI_SMALL, MARGIN, y + 18, items[i].label, ink, right - MARGIN);
        }
        if (top + visible < n)          /* more below: a fade at the list's foot */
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
        default:
            break;
        }
    }
}

static int choose(const char *title, const struct item *items, int n, int *selected)
{
    return choose_pane(title, items, n, selected, 0);
}

/* Add a row to a list; returns its index, or -1 when the list is full. */
static int add(struct item *items, int *n, int selectable, int tag, const char *note,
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

/* Enter text with the wheel, as in the Iridium menu's password field: the
 * wheel picks a character from the strip, Select adds it, Left deletes the
 * last one, Play switches the set (abc, ABC, 123, symbols), Right finishes
 * and Menu cancels. Returns 1 with the text in out, 0 when cancelled.
 * secret: show the field as dots, because a Wi-Fi key is read over a shoulder;
 * the character being chosen stays visible in the strip either way. */
static int enter_text(const char *title, char *out, size_t size, int secret)
{
    int set = 0, pick = 0, max = panel.width - 2 * MARGIN;
    size_t len = 0;

    out[0] = 0;
    for (;;) {
        const char *chars = IR_CHARSET_SETS[set];
        int n = (int)strlen(chars), choices = ir_charset_choices(set);
        frame(title);
        /* the field, its end in view, with a caret */
        int fy = TITLE_H + 14;
        fill(MARGIN, fy, max, 28, C_BAR_RULE);
        fill(MARGIN + 1, fy + 1, max - 2, 26, C_FIELD);
        char mask[256];
        if (secret) {
            size_t m = strlen(out);
            if (m >= sizeof(mask))
                m = sizeof(mask) - 1;
            memset(mask, '*', m);
            mask[m] = 0;
        }
        const char *shown = secret ? mask : out;
        while (text_width(&UI_ROW, shown) > max - 30 && *shown)
            shown++;
        int x = text(MARGIN + 10, fy + 20, shown, max - 30, C_TEXT);
        fill(x + 1, fy + 6, 2, 16, C_SEL_BOT);
        /* the strip: the picked character large in the middle */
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
            if (pick == n)
                return 1;
            if (len + 1 < size) {
                out[len++] = chars[pick];
                out[len] = 0;
            }
            break;
        case K_LEFT:
            if (len)
                out[--len] = 0;
            break;
        case K_PLAY: set = (set + 1) % IR_CHARSET_COUNT; pick = 0; break;
        case K_RIGHT: return 1;
        case K_BACK: return 0;
        default: break;
        }
    }
}

/* Run an action with a cancellable "please wait" screen, then show any failure.
 * Returns 1 when it succeeded, 0 when cancelled or failed. */
static int act(const char *busy_title, const char *busy_text, const char *stdin_text,
               const char *a, const char *b, const char *c)
{
    char out[2048];
    busy_message(busy_title, busy_text);
    int rc = ctl_run(out, sizeof(out), stdin_text, a, b, c, 1);
    if (rc == 0)
        return 1;
    if (rc == -2)                       /* user pressed Menu to cancel */
        return 0;
    const char *why = ctl_error(out);
    message("Not done", why ? why : "The radio service did not answer.", 5000);
    return 0;
}

/* The device page of one Bluetooth device: connect, disconnect or forget. */
static void bt_device(const char *addr, const char *name, const char *flags)
{
    struct item it[4];
    int n = 0, sel = 0, connected = strchr(flags, 'C') != NULL, paired = strchr(flags, 'P') != NULL;

    if (connected)
        add(it, &n, 1, 'd', NULL, "Disconnect");
    else
        add(it, &n, 1, 'c', NULL, "Connect and play here");
    if (paired)
        add(it, &n, 1, 'f', NULL, "Forget this device");
    int k = choose(name, it, n, &sel);
    if (k < 0)
        return;
    if (it[k].tag == 'c' &&
        act("Connecting",
            paired ? "Keep the headphones on and near the player. This can take a few seconds."
                   : "Put the headphones in pairing mode now.",
            NULL, "bt-connect", addr, NULL))
        message("Connected", "Music now plays through this device.", 2500);
    if (it[k].tag == 'd')
        act("Bluetooth", "Disconnecting...", NULL, "bt-disconnect", addr, NULL);
    if (it[k].tag == 'f')
        act("Bluetooth", "Forgetting the device...", NULL, "bt-forget", addr, NULL);
}

/* The Bluetooth page: the switch, a search, and the known and found devices. */
static void bluetooth_page(void)
{
    static char addrs[MAX_ITEMS][18], flags[MAX_ITEMS][4];
    int sel = 0;

    for (;;) {
        char out[8192], state[64];
        struct item it[MAX_ITEMS];
        int n = 0, on;

        message("Bluetooth", "Looking...", 0);
        ctl(state, sizeof(state), NULL, "bt-state", NULL, NULL);
        on = strstr(state, "\ton") != NULL;
        add(it, &n, 1, -1, on ? "On" : "Off", "Bluetooth");
        if (on) {
            char *f[4];
            add(it, &n, 1, -2, NULL, "Search for headphones");
            ctl(out, sizeof(out), NULL, "bt-list", NULL, NULL);
            /* Connected first, then paired, then found: one pass per group
             * over the same output (fields() leaves the lines intact). */
            for (int pass = 0; pass < 3; pass++) {
                for (char *line = out; *line; line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
                    char buf[160];
                    snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
                    if (fields(buf, f, 4) != 4)
                        continue;
                    int group = strchr(f[1], 'C') ? 0 : strchr(f[1], 'P') ? 1 : 2;
                    /* found devices: only those that play audio, or the list fills with phones and TVs */
                    if (group != pass || (group == 2 && strcmp(f[2], "audio")))
                        continue;
                    int i = add(it, &n, 1, n, group == 0 ? "Playing" : group == 1 ? "Paired" : NULL,
                                "%s", f[3]);
                    if (i < 0)
                        break;
                    snprintf(addrs[i], sizeof(addrs[i]), "%s", f[0]);
                    snprintf(flags[i], sizeof(flags[i]), "%.3s", f[1]);
                }
            }
        }
        int k = choose_pane("Bluetooth", it, n, &sel, 1);
        if (k < 0)
            return;
        if (it[k].tag == -1)
            act("Bluetooth", on ? "Turning off..." : "Turning on...", NULL, "bt-power",
                on ? "off" : "on", NULL);
        else if (it[k].tag == -2)
            act("Searching", "Searching for 8 seconds. Put the headphones in pairing mode.",
                NULL, "bt-scan", "8", NULL);
        else
            bt_device(addrs[k], it[k].label, flags[k]);
    }
}

/* The saved-networks page: choose one to forget it. */
static void wifi_saved_page(void)
{
    int sel = 0;
    for (;;) {
        char out[4096], ids[MAX_ITEMS][8];
        struct item it[MAX_ITEMS];
        int n = 0;

        out[0] = 0;
        ctl(out, sizeof(out), NULL, "wifi-saved", NULL, NULL);
        for (char *line = strtok(out, "\n"); line; line = strtok(NULL, "\n")) {
            char *g[3] = { "", "", "" };
            if (fields(line, g, 3) < 2)
                continue;
            int i = add(it, &n, 1, 0, strstr(g[2], "CURRENT") ? "In use" : NULL, "%s", g[1]);
            if (i < 0)
                break;
            snprintf(ids[i], sizeof(ids[i]), "%.7s", g[0]);
        }
        if (!n)
            add(it, &n, 0, 0, NULL, "No saved networks");
        int k = choose("Saved networks", it, n, &sel);
        if (k < 0)
            return;
        struct item yes[2];
        int m = 0, s = 1;
        add(yes, &m, 1, 1, NULL, "Forget %s", it[k].label);
        add(yes, &m, 1, 0, NULL, "Keep it");
        if (choose("Forget?", yes, m, &s) == 0)
            act("Wi-Fi", "Forgetting...", NULL, "wifi-forget", ids[k], NULL);
    }
}

/* The Wi-Fi page: the switch, the connection, a search, and saved networks. */
static void wifi_page(void)
{
    static char ssids[MAX_ITEMS][96];
    static int secure[MAX_ITEMS];
    char found[8192] = "";
    int sel = 0;

    for (;;) {
        char state[256], *f[3] = { "", "", "" };
        struct item it[MAX_ITEMS];
        int n = 0;

        state[0] = 0;
        ctl(state, sizeof(state), NULL, "wifi-state", NULL, NULL);
        fields(state, f, 3);
        const char *st = f[0], *ssid = f[1], *ip = f[2];
        int on = st[0] && strcmp(st, "OFF") != 0 && strcmp(st, "INTERFACE_DISABLED") != 0;
        add(it, &n, 1, -1, on ? "On" : "Off", "Wi-Fi");
        if (on) {
            if (!strcmp(st, "COMPLETED"))
                add(it, &n, 0, 0, ip[0] ? ip : "No address", "%s", ssid);
            else
                add(it, &n, 0, 0, NULL, "Not connected");
            add(it, &n, 1, -2, NULL, "Search for networks");
            add(it, &n, 1, -3, NULL, "Saved networks");
            for (char *line = found; *line; line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
                char buf[160], *g[4];
                snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
                if (fields(buf, g, 4) != 4)
                    continue;
                int i = add(it, &n, 1, n, g[2][0] == '1' ? "Locked" : "Open", "%s", g[3]);
                if (i < 0)
                    break;
                snprintf(ssids[i], sizeof(ssids[i]), "%s", g[3]);
                secure[i] = g[2][0] == '1';
            }
        }
        int k = choose_pane("Wi-Fi", it, n, &sel, 1);
        if (k < 0)
            return;
        if (it[k].tag == -1) {
            act("Wi-Fi", on ? "Turning off..." : "Turning on...", NULL, "wifi-power",
                on ? "off" : "on", NULL);
            found[0] = 0;
        } else if (it[k].tag == -2) {
            busy_message("Searching", "Searching for networks...");
            if (ctl_run(found, sizeof(found), NULL, "wifi-scan", NULL, NULL, 1) == -2) {
                found[0] = 0;
                continue;
            }
            if (!found[0])
                message("Wi-Fi", "No networks found.", 2500);
        } else if (it[k].tag == -3) {
            wifi_saved_page();
        } else if (it[k].tag >= 0 && it[k].selectable) {
            char pass[64] = "";
            char title[48];
            snprintf(title, sizeof(title), "Password");
            if (secure[k] && !enter_text(title, pass, sizeof(pass), 1))
                continue;
            if (act("Joining", ssids[k], pass, "wifi-join", ssids[k], NULL))
                message("Wi-Fi", "Connected.", 2000);
            memset(pass, 0, sizeof(pass));
        }
    }
}

/* Read the Wi-Fi state. Returns 1 when the radio is on; *joined is set when
 * the player holds a connection, and ssid (when not NULL) gets its name. */
static int wifi_setup_state(int *joined, char *ssid, size_t size)
{
    char state[256], *f[3] = { "", "", "" };
    state[0] = 0;
    ctl(state, sizeof(state), NULL, "wifi-state", NULL, NULL);
    fields(state, f, 3);
    *joined = !strcmp(f[0], "COMPLETED");
    if (ssid)
        snprintf(ssid, size, "%s", f[1]);
    return f[0][0] && strcmp(f[0], "OFF") != 0 && strcmp(f[0], "INTERFACE_DISABLED") != 0;
}

/* Onboarding's Wi-Fi step. The owner pressed OK to set up Wi-Fi, so the radio
 * is switched on without asking, the networks are listed at once, and the page
 * ends by itself as soon as a network connects: setup then moves to its next
 * step. A saved network that rejoins on its own also ends it. Returns 0 when
 * the player is connected, 1 when the owner chose to set it up later (Menu or
 * the "Set up later" row). The full Wi-Fi page (saved networks, the switch)
 * stays in Settings; this page never turns the radio off. */
static int wifi_setup_page(void)
{
    static char ssids[MAX_ITEMS][96];
    static int secure[MAX_ITEMS];
    char found[8192] = "", name[96] = "", text[160];
    int sel = 0, joined = 0;

    if (!wifi_setup_state(&joined, name, sizeof(name))) {
        message("Wi-Fi", "Turning on Wi-Fi...", 0);      /* not cancellable: no hint */
        char out[256];
        ctl(out, sizeof(out), NULL, "wifi-power", "on", NULL);
        /* The supplicant needs a moment after power-on before it accepts a
         * scan; 16 polls of 500 ms is the wait before the scan is tried. */
        for (int i = 0; i < 16 && !wifi_setup_state(&joined, name, sizeof(name)); i++)
            usleep(500000);
        /* A network saved earlier (a reset player keeps none, a restored card
         * profile may) rejoins within a few seconds: give it 6 s. */
        char saved[1024] = "";
        ctl(saved, sizeof(saved), NULL, "wifi-saved", NULL, NULL);
        for (int i = 0; saved[0] && !joined && i < 12; i++) {
            usleep(500000);
            wifi_setup_state(&joined, name, sizeof(name));
        }
    }
    for (;;) {
        if (wifi_setup_state(&joined, name, sizeof(name)) && joined) {
            snprintf(text, sizeof(text), "Connected to %s.", name[0] ? name : "Wi-Fi");
            message("Wi-Fi", text, 1500);
            return 0;
        }
        if (!found[0]) {
            busy_message("Wi-Fi", "Looking for networks...");
            int rc = ctl_run(found, sizeof(found), NULL, "wifi-scan", NULL, NULL, 1);
            if (rc == -2)
                return 1;
            if (rc != 0) {
                /* The interface came up late: one more try after 2 s. */
                found[0] = 0;
                usleep(2000000);
                ctl_run(found, sizeof(found), NULL, "wifi-scan", NULL, NULL, 1);
            }
        }
        struct item it[MAX_ITEMS];
        int n = 0;
        for (char *line = found; *line; line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
            char buf[160], *g[4];
            snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
            if (fields(buf, g, 4) != 4)
                continue;
            int i = add(it, &n, 1, n, g[2][0] == '1' ? "Locked" : "Open", "%s", g[3]);
            if (i < 0)
                break;
            snprintf(ssids[i], sizeof(ssids[i]), "%s", g[3]);
            secure[i] = g[2][0] == '1';
        }
        if (!n)
            add(it, &n, 0, 0, NULL, "No networks found");
        add(it, &n, 1, -2, NULL, "Search again");
        add(it, &n, 1, -3, NULL, "Set up later");
        int k = choose_pane("Choose a network", it, n, &sel, 1);
        if (k < 0 || it[k].tag == -3)
            return 1;
        if (it[k].tag == -2) {
            found[0] = 0;
            sel = 0;
            continue;
        }
        if (it[k].tag < 0 || !it[k].selectable)
            continue;
        char pass[64] = "";
        if (secure[k] && !enter_text("Password", pass, sizeof(pass), 1))
            continue;
        int ok = act("Joining", ssids[k], pass, "wifi-join", ssids[k], NULL);
        memset(pass, 0, sizeof(pass));
        if (ok) {
            snprintf(text, sizeof(text), "Connected to %s.", ssids[k]);
            message("Wi-Fi", text, 1500);
            return 0;
        }
    }
}

/* Network audio receivers: pick one discovered AirPlay, DLNA or Cast
 * renderer and stream the player's PCM to it. The sender keeps running after
 * this menu closes, so the guest or Reborn can keep playing unchanged. */
static void wireless_page(void)
{
    int sel = 0;
    char ids[16][64], names[16][64], protos[16][16];
    char kick[64];

    /* The page shows the last discovery's receivers at once and starts a
     * new discovery in the background; returning to the list (after an
     * action) reads the refreshed cache. "Search for receivers" waits for a
     * full discovery. */
    ctl(kick, sizeof(kick), NULL, "wireless-refresh", NULL, NULL);

    for (;;) {
        char list[8192], state[512], pretty[512];
        struct item it[MAX_ITEMS];
        int n = 0, devices = 0;

        ctl(state, sizeof(state), NULL, "wireless-state", NULL, NULL);
        state[strcspn(state, "\r\n")] = 0;
        snprintf(pretty, sizeof(pretty), "%.*s", (int)sizeof(pretty) - 1, state[0] ? state : "idle");
        for (char *p = pretty; *p; p++)
            if (*p == '\t')
                *p = ' ';
        add(it, &n, 0, 0, NULL, "Status: %s", pretty);

        ctl(list, sizeof(list), NULL, "wireless-cached", NULL, NULL);
        for (char *line = strtok(list, "\n"); line && devices < 16;
             line = strtok(NULL, "\n")) {
            char *f[5];
            if (fields(line, f, 5) < 3 || !f[0][0])
                continue;
            snprintf(ids[devices], sizeof(ids[devices]), "%s", f[0]);
            snprintf(protos[devices], sizeof(protos[devices]), "%s", f[1]);
            snprintf(names[devices], sizeof(names[devices]), "%s", f[2]);
            add(it, &n, 1, devices, protos[devices], "%s", names[devices]);
            devices++;
        }
        if (!devices)
            add(it, &n, 0, 0, NULL, "No receivers found");
        add(it, &n, 1, -2, NULL, "Search for receivers");
        add(it, &n, 1, -5, NULL, "Add by address");
        add(it, &n, 1, -3, NULL, "Stop sending");
        add(it, &n, 1, -4, NULL, "Done");

        int k = choose("Wireless audio", it, n, &sel);
        if (k < 0 || it[k].tag == -4)
            return;
        if (it[k].tag == -2) {
            busy_message("Searching", "Looking for AirPlay, DLNA and Cast receivers...");
            ctl_run(list, sizeof(list), NULL, "wireless-list", NULL, NULL, 1);
            continue;
        }
        if (it[k].tag == -5) {
            char addr[128] = "";
            if (enter_text("Receiver address", addr, sizeof(addr), 0) && addr[0])
                act("Wireless", "Connecting...", NULL, "wireless-start", addr, NULL);
            continue;
        }
        if (it[k].tag == -3) {
            act("Wireless", "Stopping...", NULL, "wireless-stop", NULL, NULL);
            continue;
        }
        if (it[k].tag >= 0) {
            if (act("Wireless", "Connecting...", NULL, "wireless-start",
                    ids[it[k].tag], NULL))
                message("Wireless", names[it[k].tag], 1500);
        }
    }
}

/* What the route file and the wireless sender say about where music plays:
 * a short name for the top page ("Speaker", "JVC HA-S36W", "Living Room").
 * Network receivers win (the sender takes the player's PCM wherever the
 * local route points). */
static void output_now(char *out, size_t size)
{
    char route[256], state[512];
    ctl(state, sizeof(state), NULL, "wireless-state", NULL, NULL);
    if (!strncmp(state, "sending", 7)) {
        state[strcspn(state, "\r\n")] = 0;
        char *name = strrchr(state, '\t') ? strrchr(state, '\t') + 1 : state + 7;   /* sending<TAB>protocol<TAB>name */
        while (*name == ' ') name++;
        snprintf(out, size, "%.*s", (int)(size - 1), *name ? name : "Network");
        return;
    }
    ctl(route, sizeof(route), NULL, "route", NULL, NULL);
    route[strcspn(route, "\r\n")] = 0;
    if (!strncmp(route, "bluealsa", 8))
        snprintf(out, size, "Bluetooth");
    else if (!strcmp(route, "speaker"))
        snprintf(out, size, "Speaker");
    else if (!strcmp(route, "headphones"))
        snprintf(out, size, "Wired headphones");
    else
        snprintf(out, size, "This player");
}

/* Music plays on: every output in one list, the current one marked.
 *   Automatic        the Y2: headphones when plugged in, else the speaker
 *   Speaker          the Y2's speaker, even with headphones plugged in
 *   Wired headphones the headphone jack, even with nothing plugged in
 *   Bluetooth        paired and connected audio devices (choosing one
 *                    connects it and sends the music there)
 *   Network          AirPlay, DLNA and Cast receivers from the last search
 *                    (shown at once; a new search runs in the background)
 * Choosing a local output stops a network sender; choosing a receiver
 * starts one. */
static void output_page(void)
{
    static char keys[MAX_ITEMS][64], labels[MAX_ITEMS][64];
    int sel = 0;
    char kick[64];

    ctl(kick, sizeof(kick), NULL, "wireless-refresh", NULL, NULL);
    for (;;) {
        char route[256], state[512], bt[8192], net[8192];
        struct item it[MAX_ITEMS];
        int n = 0, sending;

        ctl(route, sizeof(route), NULL, "route", NULL, NULL);
        route[strcspn(route, "\r\n")] = 0;
        ctl(state, sizeof(state), NULL, "wireless-state", NULL, NULL);
        sending = !strncmp(state, "sending", 7);
        int automatic = !route[0] || !strcmp(route, "default");
        const char *mark = "Playing";

        int i = add(it, &n, 1, 'A', !sending && automatic ? mark : NULL, "Automatic");
        if (i >= 0) snprintf(keys[i], sizeof(keys[i]), "%s", "");
        i = add(it, &n, 1, 'L', !sending && !strcmp(route, "speaker") ? mark : NULL, "Speaker");
        if (i >= 0) snprintf(keys[i], sizeof(keys[i]), "speaker");
        i = add(it, &n, 1, 'L', !sending && !strcmp(route, "headphones") ? mark : NULL, "Wired headphones");
        if (i >= 0) snprintf(keys[i], sizeof(keys[i]), "headphones");

        /* Bluetooth: connected and paired audio devices */
        ctl(bt, sizeof(bt), NULL, "bt-list", NULL, NULL);
        for (char *line = bt; *line; line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
            char buf[160], *f[4];
            snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
            if (fields(buf, f, 4) != 4 || strcmp(f[2], "audio") || !strpbrk(f[1], "PC"))
                continue;
            int on = !sending && strstr(route, f[0]) != NULL;
            i = add(it, &n, 1, 'B', on ? mark : "Bluetooth", "%s", f[3]);
            if (i < 0) break;
            snprintf(keys[i], sizeof(keys[i]), "%s", f[0]);
            snprintf(labels[i], sizeof(labels[i]), "%s", f[3]);
        }

        /* Network receivers from the last discovery */
        ctl(net, sizeof(net), NULL, "wireless-cached", NULL, NULL);
        for (char *line = strtok(net, "\n"); line; line = strtok(NULL, "\n")) {
            char *f[5];
            if (fields(line, f, 5) < 3 || !f[0][0])
                continue;
            int on = sending && strstr(state, f[2]) != NULL;
            char proto[24];
            snprintf(proto, sizeof(proto), "%s", !strcmp(f[1], "airplay") ? "AirPlay" :
                     !strcmp(f[1], "dlna") ? "DLNA" : !strcmp(f[1], "cast") ? "Cast" : f[1]);
            i = add(it, &n, 1, 'N', on ? mark : proto, "%s", f[2]);
            if (i < 0) break;
            snprintf(keys[i], sizeof(keys[i]), "%s", f[0]);
            snprintf(labels[i], sizeof(labels[i]), "%s", f[2]);
        }
        add(it, &n, 1, 'S', NULL, "Search for receivers");
        add(it, &n, 1, 'Q', NULL, "Done");

        int k = choose("Music plays on", it, n, &sel);
        if (k < 0 || it[k].tag == 'Q')
            return;
        if (it[k].tag == 'S') {
            busy_message("Searching", "Looking for AirPlay, DLNA and Cast receivers...");
            ctl_run(net, sizeof(net), NULL, "wireless-list", NULL, NULL, 1);
            continue;
        }
        if (it[k].tag == 'A' || it[k].tag == 'L') {
            if (sending)
                ctl(kick, sizeof(kick), NULL, "wireless-stop", NULL, NULL);
            act("Music", "Switching...", NULL, "route", keys[k][0] ? keys[k] : "", NULL);
            continue;
        }
        if (it[k].tag == 'B') {
            if (sending)
                ctl(kick, sizeof(kick), NULL, "wireless-stop", NULL, NULL);
            if (act("Connecting", "Keep the headphones on and near the player.", NULL,
                    "bt-connect", keys[k], NULL))
                message("Music plays on", labels[k], 1500);
            continue;
        }
        if (it[k].tag == 'N' &&
            act("Wireless", "Connecting...", NULL, "wireless-start", keys[k], NULL))
            message("Music plays on", labels[k], 1500);
    }
}

/* USB role, model identity and shared-library sync menu. */
static void usb_identity_page(void)
{
    int sel = 0;
    for (;;) {
        char list[2048], ids[16][24];
        struct item it[MAX_ITEMS];
        int n = 0;

        list[0] = 0;
        ctl(list, sizeof(list), NULL, "usb-identity-list", NULL, NULL);
        for (char *line = strtok(list, "\n"); line; line = strtok(NULL, "\n")) {
            char *f[4];
            if (fields(line, f, 4) < 3)
                continue;
            int on = f[3] && strstr(f[3], "selected") != NULL;
            int i = add(it, &n, 1, 'I', on ? "Selected" : f[2], "%s", f[1]);
            if (i < 0)
                break;
            snprintf(ids[i], sizeof(ids[i]), "%.23s", f[0]);
        }
        add(it, &n, 1, 'Q', NULL, "Done");
        int k = choose("iPod model identity", it, n, &sel);
        if (k < 0 || it[k].tag == 'Q')
            return;
        if (act("USB Identity", "Saving model...", NULL, "usb-identity", ids[k], NULL))
            message("USB Identity", it[k].label, 1500);
    }
}

/* The port's settings page shows its own connection-type row, and the
 * connection-type page is the one that owns the roles; each opens the other. */
static void present_page(void);

/* Quick Menu > USB: the two choices an owner makes about a computer, and
 * nothing else. Connect now presents the player to the computer on the cable
 * (after an eject, or a plug-in the port missed); Mode picks who answers it.
 * Default: the iPod software's own USB, while it keeps running. Alternative:
 * the iPod stops and Iridium presents the same iPod (serial, iTunesDB and
 * disk), its disk mounted whatever iTunes' Disk Use says. The port's readouts,
 * the accessory roles, the model identity and the raw disk exports are for
 * developers and live in Advanced > Development > USB details. */
static void usb_page(void)
{
    int sel = 0;
    for (;;) {
        char out[1024], *f[5] = { "", "", "", "", "" };
        struct item it[4];
        int n = 0;

        out[0] = 0;
        ctl(out, sizeof(out), NULL, "usb-state", NULL, NULL);
        fields(out, f, 5);
        int alt = strcmp(f[2], "linux") == 0;

        add(it, &n, 1, 'c', NULL, "Connect now");
        add(it, &n, 1, 'm', alt ? "Alternative" : "Default", "Mode");
        add(it, &n, 1, 'q', NULL, "Done");

        int k = choose("USB", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'c') {
            if (act("Connect now", "Presenting the player to the computer...",
                    NULL, "usb-connect-now", NULL, NULL))
                message("Connect now",
                        "A computer on the cable sees the iPod in a few "
                        "seconds. Eject it there before unplugging.", 3000);
        } else if (it[k].tag == 'm') {
            if (act("USB Mode", "Switching mode...", NULL, "usb-prefer",
                    alt ? "guest" : "linux", NULL))
                message(alt ? "Default mode" : "Alternative mode",
                        alt ? "The iPod keeps running and talks to the "
                              "computer itself."
                            : "The iPod stops while a computer is connected; "
                              "Iridium presents the same iPod and its disk.",
                        3000);
        }
    }
}

/* Advanced > Development > USB details: what the port is doing (owner,
 * Apple serial), the accessory role a cable presents (Connection type), the
 * iPod model the guest is told it is, and the raw disk exports. None of these
 * is needed to sync; each is a way to test or diagnose a host. */
static void usb_details_page(void)
{
    int sel = 0;
    for (;;) {
        char out[1024], *f[5] = { "", "", "", "", "" };
        struct item it[10];
        int n = 0;

        out[0] = 0;
        ctl(out, sizeof(out), NULL, "usb-state", NULL, NULL);
        fields(out, f, 5);
        const char *port = f[0][0] ? f[0] : "Linux (MTP/SSH)";
        const char *disk = f[1][0] ? f[1] : "off";
        const char *ident = f[3][0] ? f[3] : "video";
        const char *serial = f[4][0] ? f[4] : "-";

        add(it, &n, 0, 0, port, "USB port");
        add(it, &n, 0, 0, serial, "Apple serial");
        add(it, &n, 1, 'r', NULL, "Connection type");
        add(it, &n, 1, 'i', ident, "iPod model");
        if (strcmp(disk, "off") == 0) {
            add(it, &n, 1, 'p', NULL, "Export iPod Sync disk");
            add(it, &n, 1, 'd', NULL, "Export Mass Storage");
        } else {
            add(it, &n, 1, 'e', NULL, "Stop USB disk mode");
        }
        add(it, &n, 1, 'q', NULL, "Done");

        int k = choose("USB details", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'r')
            present_page();
        else if (it[k].tag == 'i')
            usb_identity_page();
        else if (it[k].tag == 'p')
            act("USB Sync", "Presenting iPod disk...", NULL, "usb-export", "ipod", NULL);
        else if (it[k].tag == 'd')
            act("USB Storage", "Presenting mass storage...", NULL, "usb-export", "disk", NULL);
        else if (it[k].tag == 'e')
            act("USB Disk", "Detaching disk...", NULL, "usb-export", "off", NULL);
    }
}

/* Open the native YouTube Music screen. A missing binary is an explicit
 * error: the Quick Menu must not silently substitute the old download menu,
 * because that produced a different login/search/playlist flow from the one
 * the owner selected. The child owns the panel while it runs; this program
 * keeps its mapping but does not draw until it returns. */
static void youtube_page(void)
{
    const char *bin = getenv("IRIDIUM_YOUTUBE_BIN");
    pid_t pid;
    int status = 0;

    if (!bin || !bin[0])
        bin = YOUTUBE_BIN;
    if (access(bin, X_OK) != 0) {
        message("YouTube Music",
                "The YouTube Music screen is not installed. Install the player package.",
                4500);
        return;
    }
    pid = fork();
    if (pid == 0) {
        execl(bin, bin, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        message("YouTube Music", "Could not start the YouTube Music screen.", 3500);
        return;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    inputs_drain();
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        message("YouTube Music", "The YouTube Music screen closed unexpectedly.", 3500);
}

/* A setting verb prints on/off (or 1/0): true when on. */
static int setting_is_on(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return *s == '1' ||
           ((*s == 'o' || *s == 'O') && (s[1] == 'n' || s[1] == 'N'));
}

/* The value of one "name<TAB>value" line in a verb's output, or def. The
 * value runs to the end of its line, so the caller copies it with a width. */
static const char *ctl_field(const char *out, const char *name, const char *def)
{
    size_t len = strlen(name);

    for (const char *p = out; *p; ) {
        if (!strncmp(p, name, len) && p[len] == '\t')
            return p + len + 1;
        p += strcspn(p, "\n");
        if (*p)
            p++;
    }
    return def;
}

/* The USB connection and accessory page of the Quick Menu.
 *
 * What the port looks like from outside is the layer's choice, not the guest's:
 * a computer that mounts the iPod disk, a charger that only powers the player,
 * an iAP dock accessory (over the guest's own USB, 1:1), an iAP accessory on
 * the adapted serial cable, or a USB sound card for a computer. The foreground
 * system has to be able to drive what it is given, so Rockbox — which speaks
 * mass storage and HID only — is refused every iAP role here instead of being
 * handed a port it cannot use. The choice is written by podium-radio-ctl and
 * read by the runtime and the USB daemon, which is why this page never touches
 * the port itself. The two accessory rows present or withdraw the microphone
 * and FM radio the layer feeds into the guest's own audio input. */
static void present_page(void)
{
    static const struct { const char *id; const char *label; const char *note; } modes[] = {
        { "computer", "Computer",    "disk or sync" },
        { "charge",   "Charger",     "power only" },
        { "dock",     "iAP dock",    "iPod USB 1:1" },
        { "serial",   "iAP cable",   "adapted serial" },
        { "audio",    "USB audio",   "sound card" },
    };
    int sel = 0;

    for (;;) {
        char out[256], acc[256];
        char *f[3];
        struct item it[12];
        int n = 0, k, mic_on, fm_on, fm_ok;
        const char *mode, *guest;
        int ipod;

        out[0] = 0;
        ctl(out, sizeof(out), NULL, "present", NULL, NULL);
        f[0] = f[1] = "";
        fields(out, f, 2);
        mode = f[0][0] ? f[0] : "computer";
        guest = f[1][0] ? f[1] : "ipod";
        /* The Classic guest is the iPod experience under a second mode name. */
        ipod = strcmp(guest, "ipod") == 0 || strcmp(guest, "reprise") == 0 ||
               strcmp(guest, "classic") == 0;

        acc[0] = 0;
        ctl(acc, sizeof(acc), NULL, "acc-state", NULL, NULL);
        mic_on = !strncmp(ctl_field(acc, "mic", "off"), "on", 2);
        fm_on = !strncmp(ctl_field(acc, "fm", "off"), "on", 2);
        fm_ok = !strncmp(ctl_field(acc, "fm_available", "0"), "1", 1);

        for (int i = 0; i < 5; i++)
            add(it, &n, 1, i, !strcmp(modes[i].id, mode) ? "Active" : modes[i].note,
                "%s", modes[i].label);
        add(it, &n, 1, 100, mic_on ? "On" : "Off",
            "Microphone accessory");
        add(it, &n, 1, 101, fm_on ? "On" : fm_ok ? "Off" : "No tuner",
            "FM radio accessory");
        add(it, &n, 1, 103, NULL, "Done");

        k = choose("USB connection", it, n, &sel);
        if (k < 0 || it[k].tag == 103)
            return;
        int tag = it[k].tag;
        if (tag >= 0 && tag < 5) {
            const char *id = modes[tag].id;
            /* The guest is told why, not just refused: a dimmed row that does
             * nothing looks like a bug on a player. */
            if (!ipod && (strcmp(id, "dock") == 0 || strcmp(id, "serial") == 0)) {
                message(strcmp(id, "dock") == 0 ? "No iAP dock" : "No iAP cable",
                        "Rockbox has no iAP support. Choose Computer, Charger, "
                        "or run the iPod software for accessories.", 6000);
                continue;
            }
            if (strcmp(id, mode) == 0)
                continue;               /* already the active connection */
            act("USB connection", "Switching the port...", NULL, "present-set", id, NULL);
        } else if (tag == 100) {
            act("Microphone", mic_on ? "Withdrawing the microphone..."
                                     : "Presenting the microphone...",
                NULL, "acc-mic", mic_on ? "off" : "on", NULL);
        } else if (tag == 101) {
            act("FM radio", fm_on ? "Withdrawing the radio..." : "Presenting the radio...",
                NULL, "acc-fm", fm_on ? "off" : "on", NULL);
        }
    }
}

/* Set when "Shut down iPod" ran: the Quick Menu closes so the selector that the
 * emulator opens after it stops is the only owner of the panel. */
static int menu_leave;

/* A two-row Yes/Cancel question; Cancel is selected first. */
static int ask_yes_no(const char *title, const char *yes, const char *no)
{
    struct item it[2];
    int n = 0, sel = 1;
    add(it, &n, 1, 1, NULL, "%s", yes);
    add(it, &n, 1, 0, NULL, "%s", no);
    int k = choose(title, it, n, &sel);
    return k >= 0 && it[k].tag == 1;
}

/* Read the login or make a new password through the same tool the desktop
 * Settings page uses, and show its output on the panel. */
static void ssh_details(int rotate)
{
    char text[512] = "";
    FILE *tool = NULL;

    if (access("/usr/bin/podium-ssh", X_OK) != 0) {
        message("SSH", "The SSH tool is not installed on this player.", 4500);
        return;
    }
    tool = popen(rotate ? "/usr/bin/podium-ssh randomise 2>&1"
                        : "/usr/bin/podium-ssh menu 2>&1", "r");
    if (tool) {
        size_t n = fread(text, 1, sizeof(text) - 1, tool);
        text[n] = 0;
        pclose(tool);
    }
    if (text[0] == 0)
        snprintf(text, sizeof(text),
                 "The SSH tool did not answer. See /data/podium/logs/ssh.log.");
    message(rotate ? "New SSH password" : "SSH login", text, 8000);
}

/* The Wi-Fi and USB SSH switches live in podium-flags, which the Iridium
 * Settings page uses too, so both menus show and change the same state. */
#define FLAGS_TOOL "/usr/bin/podium-flags"

/* Run `podium-flags ARGS`; out (may be NULL) receives its output. Returns the
 * exit status, -1 when the tool did not run. */
static int flags_run(const char *args, char *out, size_t size)
{
    char cmd[128], buf[256];
    snprintf(cmd, sizeof cmd, FLAGS_TOOL " %s 2>&1", args);
    FILE *tool = popen(cmd, "r");
    if (!tool)
        return -1;
    size_t n = fread(buf, 1, sizeof buf - 1, tool);
    buf[n] = 0;
    int st = pclose(tool);
    if (out && size)
        snprintf(out, size, "%s", buf);
    return st != -1 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Rare and destructive actions: wiring USB as an iPod, the port's other
 * roles, and stopping, restarting or powering off the player itself. Kept off
 * the top page so one wrong step there cannot cut the owner off from Iridium. */
static int ssh_menu_available(void)
{
    return access("/usr/bin/podium-ssh", X_OK) == 0;
}

/* Choose whether the guest microphone comes from the Y2's internal
 * microphone or a connected Bluetooth headset. Either setting falls back to
 * the other source when the preferred one is unavailable. */
static void mic_source_page(void)
{
    int sel = 0;
    for (;;) {
        char acc[256] = "";
        ctl(acc, sizeof(acc), NULL, "acc-state", NULL, NULL);
        int bt = strcmp(ctl_field(acc, "mic_source", "internal"), "bluetooth") == 0;
        struct item it[3];
        int n = 0;
        add(it, &n, 1, 0, bt ? NULL : "Active", "Internal microphone");
        add(it, &n, 1, 1, bt ? "Active" : NULL, "Bluetooth microphone");
        add(it, &n, 1, 2, NULL, "Done");
        int k = choose("Microphone", it, n, &sel);
        if (k < 0 || it[k].tag == 2)
            return;
        int want_bt = it[k].tag == 1;
        if (want_bt != bt &&
            act("Microphone", "Saving microphone choice...", NULL,
                "mic-source", want_bt ? "bluetooth" : "internal", NULL))
            message("Microphone", want_bt ?
                    "Bluetooth microphone chosen. The internal microphone is the fallback." :
                    "Internal microphone chosen. Bluetooth is the fallback.", 2200);
    }
}

/* Developer tools: the microphone source and, when the SSH tool is installed,
 * the login details and password reset. Kept in one page so Advanced stays a
 * short list of the actions that can affect the whole player. */
static void development_page(void)
{
    int sel = 0;
    int ssh_ok = ssh_menu_available();
    int flags_ok = access(FLAGS_TOOL, X_OK) == 0;
    for (;;) {
        char acc[256] = "";
        ctl(acc, sizeof(acc), NULL, "acc-state", NULL, NULL);
        int bt = strcmp(ctl_field(acc, "mic_source", "internal"), "bluetooth") == 0;
        struct item it[8];
        int n = 0, wifi = 0, usb = 0;
        add(it, &n, 1, 'm', bt ? "Bluetooth" : "Internal", "Microphone source");
        add(it, &n, 1, 'u', "Port, roles, model", "USB details");
        if (flags_ok) {
            char sw[96] = "";
            if (flags_run("switches", sw, sizeof sw) == 0) {
                /* The iPod is running while this menu shows, so Wi-Fi SSH is
                 * reachable now only with the keep-during-firmware switch. */
                wifi = strstr(sw, "wifi=on") && strstr(sw, "wifi_guest=on");
                usb = strstr(sw, "usb=on") != NULL;
            }
            add(it, &n, 1, 'w', wifi ? "On" : "Off", "Wi-Fi SSH");
            add(it, &n, 1, 's', usb ? "On" : "Off", "USB SSH");
        }
        if (ssh_ok) {
            add(it, &n, 1, 'h', "User, password, address", "SSH login");
            add(it, &n, 1, 'p', "Make a new password", "New SSH password");
        }
        add(it, &n, 1, 'q', NULL, "Done");
        int k = choose("Development", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'm') {
            mic_source_page();
        } else if (it[k].tag == 'u') {
            usb_details_page();
        } else if (it[k].tag == 'w') {
            int ok = wifi ? flags_run("set wifi off", NULL, 0) == 0
                          : flags_run("set wifi on", NULL, 0) == 0 &&
                            flags_run("set wifi-guest on", NULL, 0) == 0;
            message("Wi-Fi SSH",
                    !ok ? "Wi-Fi SSH could not be changed. See /data/podium/logs/flags.log."
                    : wifi ? "Wi-Fi SSH is off."
                           : "Wi-Fi SSH is on, also while the iPod runs. SSH login shows "
                             "the address, user and password.", 4500);
        } else if (it[k].tag == 's') {
            int ok = flags_run(usb ? "set usb off" : "set usb on", NULL, 0) == 0;
            message("USB SSH",
                    !ok ? "USB SSH could not be changed. See /data/podium/logs/flags.log."
                    : usb ? "USB SSH is off."
                          : "USB SSH is on. It starts when you go back to Iridium: while the "
                            "iPod runs, the USB port belongs to the iPod.", 4500);
        } else if (it[k].tag == 'h') {
            ssh_details(0);
        } else if (it[k].tag == 'p') {
            ssh_details(1);
        }
    }
}

static void advanced_page(void)
{
    int sel = 0;
    for (;;) {
        char up[32], enh[32];
        struct item it[12];
        int n = 0;
        ctl(up, sizeof(up), NULL, "upscale", NULL, NULL);
        ctl(enh, sizeof(enh), NULL, "enhance", NULL, NULL);
        int up_on = setting_is_on(up), enh_on = setting_is_on(enh);
        add(it, &n, 1, 'd', "Microphone, USB, SSH", "Development");
        add(it, &n, 1, 'R', "iPod restarts now", "Restart iPod");
        add(it, &n, 1, 'S', "Back to Iridium", "Shut down iPod");
        add(it, &n, 1, 'P', "Y2", "Power Off Y2");
        add(it, &n, 1, 'U', up_on ? "On" : "Off", "Upscaling");
        add(it, &n, 1, 'E', enh_on ? "On" : "Off", "Image enhancement");
        add(it, &n, 1, 'q', NULL, "Done");
        int k = choose("Advanced", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'd') {
            development_page();
        } else if (it[k].tag == 'R') {
            if (ask_yes_no("Restart iPod", "Restart", "Cancel") &&
                act("Restart iPod", "Restarting the iPod...", NULL,
                    "guest-restart", NULL, NULL))
                message("Restart iPod", "The iPod is restarting.", 1200);
        } else if (it[k].tag == 'S') {
            if (ask_yes_no("Shut down iPod", "Shut down", "Cancel") &&
                act("Shut down iPod", "Shutting down the iPod...", NULL,
                    "guest-stop", NULL, NULL)) {
                menu_leave = 1;
                return;
            }
        } else if (it[k].tag == 'P') {
            if (ask_yes_no("Power Off Y2", "Power Off Y2", "Cancel"))
                act("Power Off Y2", "Powering off the Y2...", NULL,
                    "system-poweroff", NULL, NULL);
        } else if (it[k].tag == 'U') {
            act("Upscaling", up_on ? "Turning upscaling off..." : "Turning upscaling on...",
                NULL, "upscale", up_on ? "off" : "on", NULL);
        } else if (it[k].tag == 'E') {
            act("Image enhancement",
                enh_on ? "Turning enhancement off..." : "Turning enhancement on...",
                NULL, "enhance", enh_on ? "off" : "on", NULL);
        }
    }
}

/* The top page: the Quick Menu over the radios, audio output and the
 * accessories the layer presents to the guest. */
static void top_page(void)
{
    int sel = 0;
    for (;;) {
        char route[256], acc[256];
        struct item it[12];
        int n = 0;
        int fm_on;

        output_now(route, sizeof(route));
        acc[0] = 0;
        ctl(acc, sizeof(acc), NULL, "acc-state", NULL, NULL);
        fm_on = !strncmp(ctl_field(acc, "fm", "off"), "on", 2);
        /* The iPod software's own Radio menu is the radio once the virtual
         * remote is attached: a second entry here would be a competing radio
         * that plays the same tuner, from a menu the owner did not ask for.
         * The row exists only while there is no Radio to open, and when the
         * remote is on it says where the radio went instead of acting. The
         * wireless page keeps the switch that withdraws the remote. */
        if (fm_on)
            add(it, &n, 1, 0, "Open it there", "Radio");
        else
            add(it, &n, 1, 'f', "Off", "Connect FM");
        /* One press is the sync workflow: a page of choices in front of a
         * cable is what made the old menu feel like a control panel. The
         * other roles and the disk exports live behind "USB settings", which
         * is the single page about the port (2026-12-06: three rows here -
         * USB roles, Connect to computer, USB & Sync - were three doors into
         * the same subject, and the owner could not tell which one to use).
         * 2026-12-20: the owner asked for that one page at the top, named
         * USB, showing the mode it is in; Advanced keeps the rest. */
        char usb[1024], *uf[5] = { "", "", "", "", "" };
        usb[0] = 0;
        ctl(usb, sizeof(usb), NULL, "usb-state", NULL, NULL);
        fields(usb, uf, 5);
        add(it, &n, 1, 'U', strcmp(uf[2], "linux") == 0 ? "Alternative" : "Default", "USB");
        add(it, &n, 1, 'x', "Stop, display", "Advanced");
        add(it, &n, 1, 'b', NULL, "Bluetooth");
        add(it, &n, 1, 'w', NULL, "Wi-Fi");
        add(it, &n, 1, 's', NULL, "Wireless audio");
        add(it, &n, 1, 'y', NULL, "YouTube Music");
        add(it, &n, 1, 'a', route, "Music plays on");
        add(it, &n, 1, 'q', NULL, "Done");
        int k = choose_pane("Quick Menu", it, n, &sel, 1);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'f') {
            /* One row for the whole radio-remote experience: the virtual iAP
             * accessory is what makes the retail firmware show its native FM
             * menu, so the action is more than an audio source. */
            if (act("Connect FM", fm_on ? "Disconnecting the radio remote..."
                                         : "Attaching the virtual iPod Radio Remote...",
                    NULL, "acc-fm", fm_on ? "off" : "on", NULL))
                message(fm_on ? "Disconnect FM" : "Connect FM",
                        fm_on ? "The radio remote is disconnected."
                              : "The radio remote is connected. Open Radio in the "
                                "iPod menus; this menu hands the radio over to it.",
                        2500);
        }
        if (it[k].tag == 'U')
            usb_page();
        if (it[k].tag == 'x') {
            advanced_page();
            if (menu_leave)
                return;
        }
        if (it[k].tag == 'c')
            present_page();
        if (it[k].tag == 'b')
            bluetooth_page();
        if (it[k].tag == 'w')
            wifi_page();
        if (it[k].tag == 's')
            wireless_page();
        if (it[k].tag == 'y')
            youtube_page();
        if (it[k].tag == 'a')
            output_page();
    }
}

/* The screen of USB disk mode (podium-usbd starts it and ends it with a
 * signal): what a real iPod shows while a computer has its disk. */
static void usb_screen(const char *guest)
{
    int rockbox = guest && !strncmp(guest, "rockbox", 7);
    const char *title = rockbox ? "USB mode" : "Connected";
    const char *big = rockbox ? "Drive on computer" : "Do not disconnect.";
    const char *hint = rockbox ? "Eject it to go back." : "Eject before disconnecting.";
    frame(title);
    int w = text_width(&UI_ROW, big);
    text((panel.width - w) / 2, panel.height / 2, big, panel.width, C_TEXT);
    w = text_width(&UI_SMALL, hint);
    text_f(&UI_SMALL, (panel.width - w) / 2, panel.height / 2 + 24, hint, C_DIM, panel.width);
    panel_present();
    if (!test_dir)
        for (;;)
            pause();                    /* until podium-usbd ends it */
}

/* Open the panel and the keys, show the requested page, and leave. */
int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    iridium_tz_apply();
    /* End with the front end: a menu left behind would hold the keys. */
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    test_dir = getenv("PODIUM_RADIO_TEST");
    test_keys = getenv("PODIUM_RADIO_KEYS");
    if (panel_open() < 0) {
        fprintf(stderr, "podium-radio: no usable panel at %s\n", PANEL_PATH);
        return 1;
    }
    if (argc > 1 && !strcmp(argv[1], "--usb")) {
        usb_screen(argc > 2 ? argv[2] : "ipod");
        return 0;
    }
    inputs_open();
    if (argc > 1 && !strcmp(argv[1], "bluetooth"))
        bluetooth_page();
    else if (argc > 1 && !strcmp(argv[1], "wifi-setup"))
        return wifi_setup_page();
    else if (argc > 1 && !strcmp(argv[1], "wifi"))
        wifi_page();
    else if (argc > 1 && !strcmp(argv[1], "wireless"))
        wireless_page();
    else if (argc > 1 && !strcmp(argv[1], "usb"))
        usb_page();
    else if (argc > 1 && !strcmp(argv[1], "present"))
        present_page();
    else if (argc > 1 && !strcmp(argv[1], "youtube"))
        youtube_page();
    else
        top_page();
    return 0;
}
