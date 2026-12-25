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
#include "iridium-list.h"
#include "iridium-net.h"
#include "iridium-sky.h"
#include "iridium-entry.h"
#include "iridium-power.h"

#define PANEL_PATH      "/dev/fb0"
#define CTL             "/usr/bin/iridium-youtube-ctl"
#define LIB_CTL         "/usr/bin/iridium-library"
#define CTL_TIMEOUT_MS  90000           /* bounded wait; Menu cancels immediately */
#define MAX_INPUTS      32
#define MAX_ITEMS       64
#define TITLE_H         20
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
static uint32_t youtube_lock_saved[IR_UI_W * IR_UI_H];

/* Present the 320x240 Iridium screen through the guest's own scaler,
 * sharpening, contrast and upscale setting. Hold draws the padlock over it. */
static void panel_present(void)
{
    struct fb_var_screeninfo var;
    int up = ir_upscale_setting(), enhance = ir_enhance_setting();
    struct ir_scale_out o = { youtube_scale_out, 480, 360, 480 * 4 };

    int locked = 0;
    if (!test_dir) {
        ir_pwr_host_tick();
        locked = ir_pwr_locked();
        if (locked) {
            memcpy(youtube_lock_saved, panel.back, sizeof youtube_lock_saved);
            struct ir_canvas lock_canvas = { panel.back, panel.width, panel.height };
            ir_sky_padlock(&lock_canvas);
        }
    }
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
        if (locked)
            memcpy(panel.back, youtube_lock_saved, sizeof youtube_lock_saved);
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
    if (locked)
        memcpy(panel.back, youtube_lock_saved, sizeof youtube_lock_saved);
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

/* Hold/Power and idle light for the YouTube menu. Returns 1 when the event
 * is a real key for the page, 0 when the host consumed it. */
static int youtube_power_filter(const struct input_event *e)
{
    if (test_dir || e->type != EV_KEY)
        return 1;
    if (e->value == 0)
        return !ir_pwr_locked();
    if (e->value == 2) {
        if (ir_pwr_locked())
            return 0;
        ir_pwr_host_activity();
        return 1;
    }
    if (e->code == KEY_POWER) {
        ir_pwr_host_power_press();
        return 0;
    }
    if (ir_pwr_locked()) {
        ir_pwr_host_activity();
        return 0;
    }
    ir_pwr_host_activity();
    return 1;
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
        if (*k == 'w') {
            k++;
            return K_TIMEOUT;
        }
        switch (*k ? *k++ : 'b') {
        case 'u': return K_UP;
        case 'd': return K_DOWN;
        case 's': return K_SELECT;
        case 'l': return K_LEFT;
        case 'r': return K_RIGHT;
        case 'p': return K_PLAY;
        default: return K_BACK;
        }
    }
    if (!menu_opened_ms)
        menu_opened_ms = now_ms();
    for (;;) {
        ir_pwr_host_tick();
        int wait = -1;
        if (end) {
            wait = (int)(end - now_ms());
            if (wait <= 0)
                return K_TIMEOUT;
        }
        if (wait < 0 || wait > 250)
            wait = 250;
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
                const struct input_event *re = &ev[k / (ssize_t)sizeof(*ev)];
                if (!youtube_power_filter(re))
                    continue;
                enum key key = translate(re);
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

/* The download on the screen; doing is empty when there is none. */
static struct ir_progress song_progress;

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
    size_t line_at = 0;             /* where the line being read starts in out */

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
        if (song_progress.doing[0]) {           /* a download: turn the arrows */
            struct ir_canvas c = { panel.back, panel.width, panel.height };
            ir_progress_draw(&c, "YouTube Music", &song_progress, now_ms());
            panel_present();
            if (left > 120)
                left = 120;
        }
        if (!test_dir)
            ir_pwr_host_tick();
        int wait = left > 250 ? 250 : (int)left;
        int pr = poll(fds, nfds, wait);
        if (pr < 0 && errno == EINTR) continue;
        if (pr == 0) {
            if (test_cancel_ms >= 0 && elapsed_ms(&start) >= test_cancel_ms) cancelled = 1;
            else if (elapsed_ms(&start) >= CTL_TIMEOUT_MS) timed_out = 1;
            else continue;
            break;
        }
        if (pr < 0) { timed_out = 1; break; }
        for (nfds_t i = 1; i < nfds; i++) {
            struct input_event ev[16];
            ssize_t kn;
            if (!(fds[i].revents & POLLIN)) continue;
            kn = read(fds[i].fd, ev, sizeof(ev));
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= kn; k += (ssize_t)sizeof(*ev)) {
                const struct input_event *re = &ev[k / (ssize_t)sizeof(*ev)];
                if (!youtube_power_filter(re))
                    continue;
                enum key key = translate(re);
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
            ssize_t n = read(o[0], scratch, sizeof(scratch));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            /* Lines about progress move the bar and prove the helper is
             * working, so they also restart its time limit; the rest is its
             * answer. */
            for (ssize_t i = 0; i < n; i++) {
                if (scratch[i] == '\n' && len > line_at && out[line_at] == '@') {
                    out[len] = 0;
                    if (ir_progress_line(&song_progress, out + line_at, now_ms()))
                        clock_gettime(CLOCK_MONOTONIC, &start);
                    len = line_at;
                    continue;
                }
                if (len + 1 < size)
                    out[len++] = scratch[i];
                if (scratch[i] == '\n')
                    line_at = len;
            }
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

/* Extract "error\tWHY" reason string if present; a field after it is for programs. */
static const char *ctl_error(char *out)
{
    char *line = strstr(out, "error\t");
    if (!line) return NULL;
    line += 6;
    line[strcspn(line, "\t\r\n")] = 0;
    return line;
}

/* A full-screen message in the iPod's style: text is a heading and, after an
 * empty line, what else there is to say. A short one goes away by itself after
 * wait_ms; one that is there to be read is a question with only OK. Its heading
 * is the first sentence when no line ends it. */
static void message(int symbol, const char *title, const char *text, int wait_ms)
{
    static const struct ui_hint ok[] = {{UG_OK, "OK"}};
    struct ir_canvas c = { panel.back, panel.width, panel.height };
    if (wait_ms >= 4000) {
        char both[256];
        snprintf(both, sizeof both, "%s", text);
        char *stop = strchr(both, '\n') ? NULL : strstr(both, ". ");
        if (stop)
            stop[1] = '\n';
        ir_dialog(&c, title, both, ok, 1, 0);
    } else
        ir_sky_message(&c, title, symbol, text);
    panel_present();
    key_wait(wait_ms);
}

/* The iPod's "Synchronizing" page while something is being done. Menu cancels
 * it, and the page says so. */
static void busy_message(const char *title, const char *text)
{
    char both[256];
    struct ir_canvas c = { panel.back, panel.width, panel.height };
    snprintf(both, sizeof both, "%s%s", text, strchr(text, '\n') ? "\nPress {BACK} to cancel."
                                                                 : "\n\nPress {BACK} to cancel.");
    ir_sky_message(&c, title, IR_SYM_SYNC, both);
    panel_present();
}

/* The player has no Wi-Fi: say what it is needed for and open the list of
 * networks. Returns 1 once the player is connected. */
static int connect_wifi(void)
{
    message(IR_SYM_WIFI, "YouTube Music", "Connect to Wi-Fi\n\nYou need it for YouTube Music. Choose a network to continue.", 3500);
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/podium-radio", "podium-radio", "wifi-setup", (char *)NULL);
        _exit(127);
    }
    while (pid > 0 && waitpid(pid, NULL, 0) < 0 && errno == EINTR)
        ;
    inputs_drain();
    return iridium_online();
}

/* Ask the YouTube Music tool. When it fails because the player went offline,
 * the owner connects and the same request goes out once more. */
static int yt_ctl(char *out, size_t size, int cancellable, const char *a,
                  const char *b, const char *c, const char *d, const char *e)
{
    const char *tool = getenv("IRIDIUM_YT_CTL");
    if (!tool || !tool[0])
        tool = CTL;
    int rc = ctl_exec(tool, out, size, cancellable, a, b, c, d, e);
    if (rc != 0 && rc != -2 && !test_dir && !iridium_online() && connect_wifi()) {
        busy_message("YouTube Music", "Loading");
        rc = ctl_exec(tool, out, size, cancellable, a, b, c, d, e);
    }
    return rc;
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

/* The caption under the home screen's icon for the selected row. */
static const char *items_hint(int tag)
{
    switch (tag) {
    case 'i': return "Use Your Google Account";
    case 's': return "Find a Song";
    case 'p': return "Your YouTube Playlists";
    case 'o': return "Remove Your Account";
    case 'y': return "Add New Songs to iPod";
    default: return NULL;
    }
}

/* Scrollable selector matching the Iridium list rows. Returns chosen index or -1. */
static int choose(const char *title, const struct item *items, int n, int *selected)
{
    int top = 0;

    if (*selected >= n) *selected = n - 1;
    if (*selected < 0) *selected = 0;
    while (*selected > 0 && !items[*selected].selectable)
        (*selected)--;
    for (int i = *selected; i < n && n > 0 && !items[*selected].selectable; i++)
        if (items[i].selectable)
            *selected = i;
    for (;;) {
        struct ir_canvas c = { panel.back, panel.width, panel.height };
        int home = !strcmp(title, "YouTube Music");
        int list_w = home ? IR_SPLIT_W : panel.width;
        ir_list_follow(&top, *selected, n);
        fill(0, 0, panel.width, panel.height, C_BACK);
        if (home)
            ir_pane(&c, IR_ICON_YTM, n > 0 ? items[*selected].label : NULL, items_hint(n > 0 ? items[*selected].tag : 0));
        ir_title_bar(&c, list_w, title);
        for (int i = top; i < n && i < top + IR_LIST_ROWS; i++) {
            if (!items[i].selectable)
                text_f(&UI_SMALL, IR_LIST_INSET, ir_row_base(i - top), items[i].label, C_DIM,
                       list_w - 2 * IR_LIST_INSET);
            else
                ir_list_row(&c, i - top, list_w, items[i].label, items[i].note,
                            (i == *selected ? IR_ROW_SELECTED : 0) | IR_ROW_PUSHES);
        }
        ir_list_scrollbar(&c, list_w, top, n);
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

struct track_row {
    char id[48];
    char dur[16];
    char title[128];
    char artist[96];
    char album[96];
    char thumb[256];
};

/* Parse TSV search/playlist output into tracks[]. Returns count parsed. */
static int parse_tracks(char *raw, struct track_row *tracks, int max_tracks)
{
    int nt = 0;

    for (char *p = raw; p && *p && nt < max_tracks; ) {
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
            nt++;
        }
        p = nl;
    }
    return nt;
}

static void download_track(const struct track_row *t)
{
    song_progress = (struct ir_progress){ .pct = -1, .doing = "Getting Ready" };
    char out[2048] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "download", t->id, t->title, t->artist, t->album);
    song_progress.doing[0] = 0;
    if (rc == -2)
        return;
    if (rc == 0 && strstr(out, "ok\t")) {
        message(IR_SYM_DONE, "YouTube Music", "The song is on your iPod", 2500);
    } else {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "YouTube Music", why ? why : "The song didn't download. Try again.", 5000);
    }
}

/* Parse TSV lines output by search/playlist into track_row array and show list + download UI. */
static void track_list_page(const char *heading, char *raw)
{
    struct track_row tracks[MAX_ITEMS];
    struct item items[MAX_ITEMS];
    int nt = parse_tracks(raw, tracks, MAX_ITEMS), ni = 0, sel = 0;

    for (int i = 0; i < nt; i++) {
        const struct track_row *t = &tracks[i];
        if (t->artist[0] && strcmp(t->artist, "YouTube") != 0)
            add_item(items, &ni, 1, i, t->dur, "%s - %s", t->title, t->artist);
        else
            add_item(items, &ni, 1, i, t->dur, "%s", t->title);
    }

    if (nt == 0) {
        message(IR_SYM_INFO, heading, "No songs found", 3500);
        return;
    }

    for (;;) {
        int k = choose(heading, items, ni, &sel);
        if (k < 0) return;
        download_track(&tracks[items[k].tag]);
    }
}

/* Unified iPod-Classic-style live YouTube Music search:
 * - While the keyboard tray is open, typing triggers a debounced (~450 ms)
 *   non-blocking search whose matching rows appear live above the tray.
 * - Pressing Menu dismisses the keyboard tray to browse the full results list
 *   (or exits Search if the query and results are empty).
 * - In results mode, Row 0 re-opens the keyboard tray; selecting a song
 *   downloads it; Menu exits back to YouTube Music home. */
static void search_page(void)
{
    char query[96] = "", searched[96] = "";
    struct track_row tracks[MAX_ITEMS];
    int nt = 0, set = 0, pick = 0;
    int tray_open = 1, sel = 0, top = 0;
    int searching = 0;
    long long debounce_at = 0;
    pid_t spid = -1;
    int sfd = -1;
    char sbuf[16384];
    size_t slen = 0;

    for (;;) {
        struct ir_canvas c = { panel.back, panel.width, panel.height };
        const struct iridium_palette *pal = iridium_theme_current();
        const char *tool = getenv("IRIDIUM_YT_CTL");
        if (!tool || !tool[0]) tool = CTL;

        /* Reap finished or readable async search output without blocking UI. */
        if (sfd >= 0) {
            char tmp[512];
            for (;;) {
                ssize_t r = read(sfd, tmp, sizeof tmp);
                if (r > 0) {
                    size_t take = (size_t)r < sizeof(sbuf) - 1 - slen ? (size_t)r : sizeof(sbuf) - 1 - slen;
                    if (take) { memcpy(sbuf + slen, tmp, take); slen += take; }
                } else if (r == 0) {
                    int st = 0;
                    sbuf[slen] = 0;
                    close(sfd); sfd = -1;
                    if (spid > 0) { waitpid(spid, &st, 0); spid = -1; }
                    searching = 0;
                    if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
                        nt = parse_tracks(sbuf, tracks, MAX_ITEMS);
                    else
                        nt = 0;
                    break;
                } else {
                    break;
                }
            }
        }

        /* Start debounced background search once the user pauses typing. */
        if (debounce_at && now_ms() >= debounce_at) {
            debounce_at = 0;
            if (spid > 0) {
                kill(-spid, SIGTERM);
                waitpid(spid, NULL, 0);
                spid = -1;
            }
            if (sfd >= 0) { close(sfd); sfd = -1; }
            if (query[0]) {
                snprintf(searched, sizeof searched, "%s", query);
                slen = 0; sbuf[0] = 0;
                int pfd[2];
                if (pipe2(pfd, O_CLOEXEC | O_NONBLOCK) == 0) {
                    pid_t pid = fork();
                    if (pid == 0) {
                        setpgid(0, 0);
                        int dn = open("/dev/null", O_RDONLY);
                        if (dn >= 0) { dup2(dn, STDIN_FILENO); if (dn > 2) close(dn); }
                        dup2(pfd[1], STDOUT_FILENO);
                        close(pfd[0]); close(pfd[1]);
                        execl(tool, tool, "search", query, (char *)NULL);
                        _exit(127);
                    }
                    close(pfd[1]);
                    if (pid > 0) {
                        setpgid(pid, pid);
                        spid = pid; sfd = pfd[0]; searching = 1;
                        if (test_dir) {
                            struct pollfd pf = { .fd = sfd, .events = POLLIN };
                            while (poll(&pf, 1, 2000) > 0) {
                                char t[512];
                                ssize_t r = read(sfd, t, sizeof t);
                                if (r > 0) {
                                    size_t take = (size_t)r < sizeof(sbuf) - 1 - slen ? (size_t)r : sizeof(sbuf) - 1 - slen;
                                    if (take) { memcpy(sbuf + slen, t, take); slen += take; }
                                } else if (r == 0) {
                                    break;
                                }
                            }
                            int st = 0;
                            sbuf[slen] = 0;
                            close(sfd); sfd = -1;
                            waitpid(spid, &st, 0); spid = -1;
                            searching = 0;
                            nt = (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? parse_tracks(sbuf, tracks, MAX_ITEMS) : 0;
                        }
                    } else {
                        close(pfd[0]);
                    }
                }
            } else {
                searched[0] = 0;
                nt = 0;
                searching = 0;
            }
        }

        /* Render screen. */
        fill(0, 0, panel.width, panel.height, C_BACK);
        ir_title_bar(&c, panel.width, "Search YouTube");
        if (tray_open) {
            const uint16_t *icon = iridium_theme_is_dark() ? IR_OSOS_SEARCH_DARK : IR_OSOS_SEARCH;
            for (int i = 0; i < IR_OSOS_SEARCH_W * IR_OSOS_SEARCH_H; i++)
                ir_osos_put(c.px, c.w, c.h, i % IR_OSOS_SEARCH_W, IR_LIST_TOP + i / IR_OSOS_SEARCH_W,
                            ir_osos_rgb565(icon[i]));
            ir_text(&c, &UI_ROW, 66, 43, query[0] ? query : "Search", pal->ink, c.w - 78);
            char status[64];
            if (searching) snprintf(status, sizeof status, "Searching...");
            else if (!query[0]) snprintf(status, sizeof status, "Type a song or artist");
            else if (nt > 0) snprintf(status, sizeof status, "%d result%s  (Menu: browse)", nt, nt == 1 ? "" : "s");
            else snprintf(status, sizeof status, "No songs found yet");
            ir_text(&c, &UI_SMALL, 66, 61, status, pal->ink_soft, c.w - 78);
            for (int k = 0; k < c.w; k++)
                ir_osos_put(c.px, c.w, c.h, k, IR_LIST_TOP + IR_OSOS_SEARCH_H, pal->row_div);
            /* Show up to 3 live matching tracks above the floating tray. */
            int show = nt < 3 ? nt : 3;
            for (int i = 0; i < show; i++) {
                char row[160];
                int ry = IR_LIST_TOP + IR_OSOS_SEARCH_H + 1 + i * 24;
                if (ry + 24 > c.h - IR_OSOS_OVERLAY_H + 4)
                    break;
                if (tracks[i].artist[0] && strcmp(tracks[i].artist, "YouTube") != 0)
                    snprintf(row, sizeof row, "%s - %s", tracks[i].title, tracks[i].artist);
                else
                    snprintf(row, sizeof row, "%s", tracks[i].title);
                ir_text(&c, &UI_SMALL, 12, ry + 16, row, pal->ink, c.w - 64);
                ir_text(&c, &UI_SMALL, c.w - 46, ry + 16, tracks[i].dur, pal->ink_soft, 38);
                for (int k = 0; k < c.w; k++)
                    ir_osos_put(c.px, c.w, c.h, k, ry + 24 - 1, pal->row_div);
            }
            ir_entry_tray(&c, query, set, pick, 0);
        } else {
            int total = 1 + nt;
            if (sel >= total) sel = total - 1;
            if (sel < 0) sel = 0;
            ir_list_follow(&top, sel, total);
            for (int i = top; i < total && i < top + IR_LIST_ROWS; i++) {
                if (i == 0) {
                    char head[128];
                    snprintf(head, sizeof head, "Search: %s", query[0] ? query : "(empty)");
                    ir_list_row(&c, i - top, panel.width, head, "Edit",
                                (sel == 0 ? IR_ROW_SELECTED : 0) | IR_ROW_PUSHES);
                } else {
                    const struct track_row *t = &tracks[i - 1];
                    char row[160];
                    if (t->artist[0] && strcmp(t->artist, "YouTube") != 0)
                        snprintf(row, sizeof row, "%s - %s", t->title, t->artist);
                    else
                        snprintf(row, sizeof row, "%s", t->title);
                    ir_list_row(&c, i - top, panel.width, row, t->dur,
                                (i == sel ? IR_ROW_SELECTED : 0) | IR_ROW_PUSHES);
                }
            }
            ir_list_scrollbar(&c, panel.width, top, total);
        }
        panel_present();

        int wait_ms = (searching || debounce_at) ? 80 : -1;
        enum key k = key_wait(wait_ms);
        if (k == K_TIMEOUT) {
            if (test_dir && debounce_at) debounce_at = now_ms() - 1;
            continue;
        }

        if (tray_open) {
            int del = ir_charset_delete_index(set);
            int enter = ir_charset_enter_index(set);
            int choices = enter + 1;
            size_t len = strlen(query);
            int changed = 0;
            switch (k) {
            case K_UP: pick = (pick + choices - 1) % choices; break;
            case K_DOWN: pick = (pick + 1) % choices; break;
            case K_SELECT:
                if (pick == del) {
                    if (len) { query[--len] = 0; changed = 1; }
                } else if (pick == enter) {
                    if (query[0] && strcmp(query, searched) != 0) {
                        if (spid > 0) { kill(-spid, SIGTERM); waitpid(spid, NULL, 0); spid = -1; }
                        if (sfd >= 0) { close(sfd); sfd = -1; }
                        searching = 0; debounce_at = 0;
                        busy_message("YouTube Music", "Searching");
                        char out[16384] = "";
                        int rc = yt_ctl(out, sizeof out, 1, "search", query, NULL, NULL, NULL);
                        if (rc == 0) {
                            snprintf(searched, sizeof searched, "%s", query);
                            nt = parse_tracks(out, tracks, MAX_ITEMS);
                        }
                    }
                    tray_open = 0;
                    sel = nt > 0 ? 1 : 0;
                } else if (len + 1 < sizeof query) {
                    char ch = ir_charset_pick(set, pick);
                    query[len++] = ch;
                    query[len] = 0;
                    set = ir_charset_after_char(set, ch);
                    changed = 1;
                }
                break;
            case K_LEFT:
                if (len) { query[--len] = 0; changed = 1; }
                break;
            case K_PLAY:
                set = (set + 1) % IR_CHARSET_COUNT;
                pick = 0;
                break;
            case K_RIGHT:
                if (query[0] && strcmp(query, searched) != 0) {
                    if (spid > 0) { kill(-spid, SIGTERM); waitpid(spid, NULL, 0); spid = -1; }
                    if (sfd >= 0) { close(sfd); sfd = -1; }
                    searching = 0; debounce_at = 0;
                    busy_message("YouTube Music", "Searching");
                    char out[16384] = "";
                    int rc = yt_ctl(out, sizeof out, 1, "search", query, NULL, NULL, NULL);
                    if (rc == 0) {
                        snprintf(searched, sizeof searched, "%s", query);
                        nt = parse_tracks(out, tracks, MAX_ITEMS);
                    }
                }
                tray_open = 0;
                sel = nt > 0 ? 1 : 0;
                break;
            case K_BACK:
                if (query[0] || nt > 0 || searching) {
                    tray_open = 0;
                    sel = nt > 0 ? 1 : 0;
                } else {
                    if (spid > 0) { kill(-spid, SIGTERM); waitpid(spid, NULL, 0); }
                    if (sfd >= 0) close(sfd);
                    return;
                }
                break;
            default: break;
            }
            if (changed) {
                if (spid > 0) { kill(-spid, SIGTERM); waitpid(spid, NULL, 0); spid = -1; }
                if (sfd >= 0) { close(sfd); sfd = -1; }
                searching = 0;
                debounce_at = query[0] ? now_ms() + (test_dir ? 0 : 450) : 0;
                if (!query[0]) { nt = 0; searched[0] = 0; }
            }
        } else {
            int total = 1 + nt;
            switch (k) {
            case K_UP: if (sel > 0) sel--; break;
            case K_DOWN: if (sel + 1 < total) sel++; break;
            case K_SELECT: case K_RIGHT:
                if (sel == 0) {
                    tray_open = 1;
                } else if (sel - 1 < nt) {
                    download_track(&tracks[sel - 1]);
                }
                break;
            case K_BACK: case K_LEFT:
                if (spid > 0) { kill(-spid, SIGTERM); waitpid(spid, NULL, 0); }
                if (sfd >= 0) close(sfd);
                return;
            default: break;
            }
        }
    }
}

/* Device-code sign-in screen: displays URL + user code and polls until approved or Menu. */
static void sign_in_page(void)
{
    busy_message("Sign In", "Getting Your Code");
    char out[1024] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "auth-begin", NULL, NULL, NULL, NULL);
    if (rc == -2)
        return;
    char *f[6] = { 0 };
    if (rc != 0 || split_tabs(out, f, 6) < 4 || strcmp(f[0], "code") != 0) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "Sign In", why ? why : "Couldn't reach Google. Try again.", 4500);
        return;
    }
    const char *user_code = f[1];
    const char *verify_url = f[2][0] ? f[2] : "google.com/device";
    int interval_s = atoi(f[3]);
    if (interval_s < 3) interval_s = 5;

    for (int attempt = 0; attempt < 180; attempt++) {
        char text[256];
        snprintf(text, sizeof text, "%s\n\nOn your phone or computer, go to %s and enter this code.",
                 user_code, verify_url);
        busy_message("Sign In", text);

        enum key k = key_wait(interval_s * 1000);
        if (k == K_BACK || k == K_LEFT)
            return;

        char pout[512] = "";
        int prc = yt_ctl(pout, sizeof(pout), 0, "auth-poll", NULL, NULL, NULL, NULL);
        if (prc == 0 && !strncmp(pout, "ok\t", 3)) {
            char *pf[3] = { 0 };
            split_tabs(pout, pf, 3);
            char msg[192];
            snprintf(msg, sizeof(msg), "You're signed in\n\n%s", pf[1] && pf[1][0] ? pf[1] : "YouTube");
            message(IR_SYM_DONE, "Sign In", msg, 2500);
            return;
        }
        if (strstr(pout, "slow_down"))
            interval_s += 5;
        else if (strstr(pout, "error\t")) {
            const char *why = ctl_error(pout);
            message(IR_SYM_ALERT, "Sign In", why ? why : "The code ran out. Try again.", 4500);
            return;
        }
    }
}

/* Playlists list + drilldown into a chosen playlist. */
static void playlists_page(void)
{
    busy_message("Playlists", "Loading Your Playlists");
    char out[16384] = "";
    int rc = yt_ctl(out, sizeof(out), 1, "playlists", NULL, NULL, NULL, NULL);
    if (rc == -2)
        return;
    if (rc != 0) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "Playlists", why ? why : "Your playlists didn't load. Try again.", 4500);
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
        message(IR_SYM_INFO, "Playlists", "No playlists\n\nThis account has none saved.", 3500);
        return;
    }

    int sel = 0;
    for (;;) {
        int k = choose("My Playlists", items, n, &sel);
        if (k < 0) return;
        busy_message("Playlists", "Loading Songs");
        char tout[16384] = "";
        int trc = yt_ctl(tout, sizeof(tout), 1, "playlist", pids[k], NULL, NULL, NULL);
        if (trc == -2) continue;
        if (trc != 0) {
            const char *why = ctl_error(tout);
            message(IR_SYM_ALERT, "Playlists", why ? why : "The playlist didn't load. Try again.", 4000);
            continue;
        }
        track_list_page(titles[k], tout);
    }
}

/* Trigger an immediate library rescan so manual SD edits & new tracks sync cleanly. */
static void sync_library_page(void)
{
    busy_message("iPod Library", "Adding New Songs");
    char out[512] = "";
    const char *lib = getenv("IRIDIUM_YT_LIB");
    int rc = ctl_exec(lib && lib[0] ? lib : LIB_CTL, out, sizeof(out), 1, "sync",
                      NULL, NULL, NULL, NULL);
    if (rc == -2) return;
    if (rc == 0)
        message(IR_SYM_DONE, "iPod Library", "Your library is up to date", 2200);
    else
        message(IR_SYM_ALERT, "iPod Library", "That didn't work. Try again.", 3500);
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
        busy_message("YouTube Music", "Loading");
        int signed_in = check_signed_in(who, sizeof(who));
        struct item it[8];
        int n = 0;

        /* Signed out, sign-in is the first action: the owner asked for a
         * login flow before search/playlists, while public search remains
         * one row below for anyone who does not want an account. */
        if (!signed_in)
            add_item(it, &n, 1, 'i', NULL, "Sign In");
        add_item(it, &n, 1, 's', NULL, "Search");
        add_item(it, &n, 1, 'p', NULL, "Playlists");
        if (signed_in)
            add_item(it, &n, 1, 'o', NULL, "Sign Out");
        add_item(it, &n, 1, 'y', NULL, "Update Library");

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
            busy_message("YouTube Music", "Signing Out");
            yt_ctl(out, sizeof(out), 0, "auth-logout", NULL, NULL, NULL, NULL);
            message(IR_SYM_DONE, "YouTube Music", "You're signed out", 1800);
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
    if (!test_dir)
        ir_pwr_host_enter();
    home_page();
    return 0;
}
