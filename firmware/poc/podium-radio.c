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
 *        podium-radio --usb ipod|rockbox (the USB disk mode screen, until a signal;
 *        it owns the panel light and keys, so any key wakes it and Power
 *        wakes it or toggles Hold)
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
#include "iridium-fm-art.h"
#include "iridium-scaler.h"
#include "iridium-overlay.h"
#include "podium-ui-font.h"
#include "iridium-list.h"
#include "iridium-sky.h"
#include "iridium-net.h"
#include "iridium-entry.h"
#include "iridium-inputs.h"
#include "iridium-power.h"

#define PANEL_PATH "/dev/fb0"
#define CTL "/usr/bin/podium-radio-ctl"
#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
#define FM_HAVE_ALSA_CAPTURE 0
#else
#define FM_HAVE_ALSA_CAPTURE 1
#endif
/* The native YouTube Music screen. IRIDIUM_YOUTUBE_BIN overrides it only for
 * a host-side entry-point test; the production path is fixed. */
#define YOUTUBE_BIN "/usr/bin/iridium-youtube"
#define CTL_TIMEOUT_MS 30000            /* bounded wait; Menu cancels anytime */
#define MAX_INPUTS 32
#define MAX_ITEMS 64
#define TITLE_H 20                      /* the Iridium menu's title bar, px (240p) */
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
#define C_FOOT      (iridium_theme_current()->foot)
#define C_BAR_INK   (iridium_theme_is_dark() ? 0xE8E8E8u : 0x000000u)

/* Set by the Quick Menu while FM mode is not Off and the jack has a plug, so
 * the title bar carries the FM status icon on every list page it opens. */
static int quick_fm_badge;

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
 * PODIUM_RADIO_KEYS replays keys (u d s b l r p; c long-press Select; w lets
 * a timed wait end) instead of reading evdev. PODIUM_RADIO_CTL names a stand-in helper. */
static const char *test_dir, *test_keys;

/* The keys of the menus, from the Y2's evdev codes. */
/* Named by what they do here; the values are evdev's, for iridium-entry.h. */
enum key { K_NONE, K_UP = KEY_UP, K_DOWN = KEY_DOWN, K_SELECT = KEY_ENTER, K_BACK = KEY_BACK, K_LEFT = KEY_LEFT,
           K_RIGHT = KEY_RIGHT, K_PLAY = KEY_PLAYPAUSE, K_TIMEOUT = KEY_MAX + 1, K_CONTEXT,
           K_HOLD_PREV, K_HOLD_NEXT };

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
    /* Unblank fbdev after a DRM handoff so the page is visible even when the
     * panel was left blanked. The light itself is set by the page or, for
     * the Alternative USB notice, by ir_pwr_host_enter(). */
    int bfd = open("/sys/class/graphics/fb0/blank", O_WRONLY | O_CLOEXEC);
    if (bfd >= 0) {
        if (write(bfd, "0\n", 2) < 0) { /* best effort */ }
        close(bfd);
    }
    panel.back = calloc((size_t)panel.width * panel.height, 4);
    return panel.back ? 0 : -1;
}

/* 1 while a page that must stay lit (the FM player and its questions) owns
 * the screen: the idle timer is reset on every pass instead of darkening it. */
static int host_keep_awake;

static void host_tick(void)
{
    if (host_keep_awake)
        ir_pwr_host_activity();
    else
        ir_pwr_host_tick();
}

/* Copy the off-screen picture to the panel and ask fbdev to show it. */
static struct surface radio_scale_surface;
static uint32_t radio_scale_out[480 * 360];
static uint32_t radio_lock_saved[IR_UI_W * IR_UI_H];

/* Present the 320x240 Iridium screen through the guest's own scaler,
 * sharpening, contrast and upscale setting. When Hold is on, the inherited
 * padlock is drawn over the page and the saved page is restored afterwards. */
static void panel_present(void)
{
    struct fb_var_screeninfo var;
    int up = ir_upscale_setting(), enhance = ir_enhance_setting();
    struct ir_scale_out o = { radio_scale_out, 480, 360, 480 * 4 };

    int locked = 0;
    if (!test_dir) {
        host_tick();
        locked = ir_pwr_locked();
        if (locked) {
            memcpy(radio_lock_saved, panel.back, sizeof radio_lock_saved);
            struct ir_canvas lock_canvas = { panel.back, panel.width, panel.height };
            ir_sky_padlock(&lock_canvas);
        }
    }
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
        if (locked)
            memcpy(panel.back, radio_lock_saved, sizeof radio_lock_saved);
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
    if (locked)
        memcpy(panel.back, radio_lock_saved, sizeof radio_lock_saved);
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

/* The picture as a canvas for the shared list code. */
static struct ir_canvas canvas(void)
{
    return (struct ir_canvas){ panel.back, panel.width, panel.height };
}

/* Clear the picture and draw the iPod's title bar across it. */
static void frame(const char *title)
{
    struct ir_canvas c = canvas();
    fill(0, 0, panel.width, panel.height, C_BACK);
    ir_title_bar(&c, panel.width, title);
}

/* Open every evdev node: the wheel and the keys are separate devices. */
static void inputs_open(void)
{
    char path[64];

    for (int i = 0; i < MAX_INPUTS && input_count < MAX_INPUTS; i++) {
        char name[64] = { 0 };
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        if (!iridium_input_is_own(fd, name)) {
            close(fd);
            continue;
        }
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
        int left = ev->code == KEY_LEFT || ev->code == KEY_PREVIOUSSONG;
        int right = ev->code == KEY_RIGHT || ev->code == KEY_NEXTSONG;
        int ck = left || right || ev->code == KEY_PLAYPAUSE;
        if (ck) {
            int act = iridium_overlay_chord_event(
                0, 0, 0, left, right,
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
    case KEY_LEFT: case KEY_PREVIOUSSONG: key = ev->value == 1 ? K_LEFT : K_NONE; break;
    case KEY_RIGHT: case KEY_NEXTSONG: key = ev->value == 1 ? K_RIGHT : K_NONE; break;
    case KEY_PLAYPAUSE: key = ev->value == 1 ? K_PLAY : K_NONE; break;
    default: key = K_NONE; break;
    }
    /* The radio overlay is an Iridium screen too: the same wheel click as
     * the selector, the guest and the desktop. */
    if (key != K_NONE && ev->code != KEY_POWER)
        click();
    return key;
}

/* Non-zero when Quick Menu was opened from a locked guest via 0.5 s Power
 * hold so navigation and the Unlock row remain usable until Power is tapped. */
static int g_overlay_from_locked;

/* Hold/Power and idle light for the radio and YouTube menus. Returns 1 when
 * the event is a real key for the page, 0 when the host consumed it: Power,
 * any key while locked (unless opened by Power hold), and the press that lights a dark page. */
static int radio_power_filter(const struct input_event *e)
{
    if (test_dir || e->type != EV_KEY)
        return 1;
    int locked = ir_pwr_locked() && !g_overlay_from_locked;
    if (e->value == 0)
        return !locked;
    if (e->value == 2) {
        if (locked)
            return 0;
        return !ir_pwr_host_activity();
    }
    if (e->code == KEY_POWER) {
        g_overlay_from_locked = 0;
        ir_pwr_host_power_press();
        return 0;
    }
    if (locked) {
        if (e->code == KEY_ENTER && e->value == 1)
            ir_pwr_host_activity();     /* Select wakes a locked page */
        return 0;
    }
    return !ir_pwr_host_activity();
}

/* One input event on the Alternative USB notice. Returns 1 when the page
 * needs a repaint: the event woke a dark panel, or Power changed Hold. Power
 * follows the rest of Iridium (a dark screen wakes without toggling; a lit
 * screen toggles Hold). Any other key or wheel step only wakes the light and
 * restarts the inherited idle timer; a locked page takes only Select. */
static int usb_input_event(const struct input_event *e)
{
    if (e->type == EV_KEY && e->code == KEY_POWER && e->value == 1) {
        int dark = ir_pwr_host_dark(), locked = ir_pwr_locked();
        ir_pwr_host_power_press();
        return dark != ir_pwr_host_dark() || locked != ir_pwr_locked();
    }
    if (e->type == EV_KEY && e->value == 0)
        return 0;
    if (e->type != EV_KEY && e->type != EV_REL)
        return 0;
    if (ir_pwr_locked() &&
        !(e->type == EV_KEY && e->value == 1 && e->code == KEY_ENTER))
        return 0;
    return ir_pwr_host_activity();
}

/* Poll the keys and wheel for up to timeout_ms and feed every event to
 * usb_input_event(). Returns 1 when the caller should repaint. */
static int usb_input_poll(int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];

    if (input_count <= 0) {
        poll(NULL, 0, timeout_ms);
        return 0;
    }
    for (int i = 0; i < input_count; i++) {
        fds[i].fd = input_fd[i];
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    int pr = poll(fds, (nfds_t)input_count, timeout_ms < 0 ? 0 : timeout_ms);
    if (pr <= 0)
        return 0;
    int repaint = 0;
    for (int i = 0; i < input_count; i++) {
        if (!(fds[i].revents & (POLLIN | POLLERR | POLLHUP)))
            continue;
        struct input_event ev[16];
        ssize_t n = read(input_fd[i], ev, sizeof ev);
        for (ssize_t k = 0; n > 0 && k + (ssize_t)sizeof(*ev) <= n;
             k += (ssize_t)sizeof(*ev)) {
            if (usb_input_event(&ev[k / (ssize_t)sizeof(*ev)]))
                repaint = 1;
        }
    }
    return repaint;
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
        case 'c': return K_CONTEXT;
        case 'l': return K_LEFT;
        case 'r': return K_RIGHT;
        case 'p': return K_PLAY;
        case 'L': return K_HOLD_PREV;
        case 'R': return K_HOLD_NEXT;
        case 'w': return K_TIMEOUT;
        default: return K_BACK;
        }
    }
    if (!menu_opened_ms)
        menu_opened_ms = now_ms();
    for (;;) {
        host_tick();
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
                if (!radio_power_filter(re))
                    continue;
                radio_vol_event(re);
                enum key key = translate(re);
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
        host_tick();
        int wait = left > 250 ? 250 : (int)left;
        int pr = poll(fds, nfds, wait);
        if (pr < 0 && errno == EINTR)
            continue;
        if (pr == 0) {
            if (test_cancel_ms >= 0 && elapsed_ms(&start) >= test_cancel_ms) {
                cancelled = 1;
                break;
            }
            if (left > 250)
                continue;               /* idle tick; the helper is still running */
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
                const struct input_event *re = &ev[k / (ssize_t)sizeof(*ev)];
                if (!radio_power_filter(re))
                    continue;
                radio_vol_event(re);
                enum key key = translate(re);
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
    /* A Select that arrived after the last poll would otherwise close the next
     * waiting page. Cancel already drains above. */
    if (cancellable && !test_dir)
        inputs_drain();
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
    line[strcspn(line, "\t\n")] = 0;
    return line;
}

/* A full-screen message in the iPod's style: text is a heading and, after an
 * empty line, what else there is to say. A short one goes away by itself after
 * wait_ms; one that is there to be read is a question with only OK. */
static void message(int symbol, const char *title, const char *text, int wait_ms)
{
    static const struct ui_hint ok[] = {{UG_OK, "OK"}};
    struct ir_canvas c = canvas();
    if (wait_ms >= 4000)
        ir_dialog(&c, title, text, ok, 1, 0);
    else
        ir_sky_message(&c, title, symbol, text);
    panel_present();
    if (wait_ms < 4000) {
        key_wait(wait_ms);
        return;
    }
    /* Leftover Select from the last page would close this wait at once. */
    if (!test_dir)
        inputs_drain();
    enum key k;
    do
        k = key_wait(test_dir ? wait_ms : -1);
    while (!test_dir && k != K_SELECT && k != K_BACK);
}

/* The iPod's "Synchronizing" page while something is being done. With cancel,
 * Menu stops it, and the page says so. */
static void busy_message(const char *title, const char *text, int cancel)
{
    char both[256];
    struct ir_canvas c = canvas();
    snprintf(both, sizeof both, "%s%s", text,
             !cancel ? "" : strchr(text, '\n') ? "\nPress {BACK} to cancel." : "\n\nPress {BACK} to cancel.");
    if (test_dir) {
        /* Keep the wording of every busy page for the host checks. */
        char path[512], flat[sizeof both];
        size_t i;
        for (i = 0; both[i] && i + 1 < sizeof flat; i++)
            flat[i] = both[i] == '\n' ? ' ' : both[i];
        flat[i] = 0;
        snprintf(path, sizeof path, "%s/busy.txt", test_dir);
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "%s\t%s\n", title, flat);
            fclose(f);
        }
    }
    ir_sky_message(&c, title, IR_SYM_SYNC, both);
    panel_present();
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
    char note[64];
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
    case 'e': return IR_ICON_EXTENSIONS;
    case 'f': return IR_ICON_RADIO;
    case 'a': case 's': return IR_ICON_SPEAKER;
    case 'x': return IR_ICON_MENU;
    case 'U': case 'S': return IR_ICON_IPOD;
    case 'R': return IR_ICON_RESET;
    case 'P': return IR_ICON_POWER;
    default: return IR_ICON_NONE;
    }
}

static const char *pane_hint_for(int tag)
{
    switch (tag) {
    case 'w': return "Choose a Network";
    case 'b': return "Headphones and Speakers";
    case 'y': return "Songs and Playlists";
    case 'e': return "Extensions, Apps and Games";
    case 'U': return "Finder and iTunes";
    case 'a': return "Speaker or Headphones";
    case 'x': return "Display and Development";
    case 's': return "AirPlay and DLNA";
    case 'f': return "Listen to FM Radio";
    default: return NULL;
    }
}

/* A small FM radio status icon for the title bar (13 x 9 px): body outline,
 * two dial knobs and an antenna. Drawn in the bar's ink colour. */
static void fm_badge_draw(int x, int y, uint32_t ink)
{
    fill(x, y + 3, 13, 1, ink);
    fill(x, y + 8, 13, 1, ink);
    fill(x, y + 3, 1, 6, ink);
    fill(x + 12, y + 3, 1, 6, ink);
    fill(x + 2, y + 5, 1, 2, ink);
    fill(x + 4, y + 5, 1, 2, ink);
    fill(x + 6, y + 6, 5, 1, ink);
    for (int i = 0; i < 4; i++)
        fill(x + 9 + i / 2, y + 2 - i, 1, 1, ink);
}

/* Is the Select button still down? Used for the RepriseOS long press that
 * opens a list's context menu. */
static int select_held(void)
{
    for (int i = 0; i < input_count; i++) {
        unsigned char keys[KEY_MAX / 8 + 1] = {0};
        if (ioctl(input_fd[i], EVIOCGKEY(sizeof keys), keys) >= 0 &&
            ((keys[KEY_ENTER / 8] >> (KEY_ENTER % 8)) & 1))
            return 1;
    }
    return 0;
}

/* Show a list and let the owner choose. Returns the chosen row's index,
 * -1 for Back, and with ctx set -3 for a long press of Select. *selected
 * keeps the cursor between calls. With pane set (an icon id) the list takes
 * the left half and the right half previews the selected row: its name, its
 * icon or else that one, and a caption, as the iPod's Settings do. */
static int choose_list(const char *title, const struct item *items, int n, int *selected,
                       int pane, int ctx)
{
    int top = 0;

    if (*selected >= n)
        *selected = n - 1;
    while (*selected > 0 && !items[*selected].selectable)
        (*selected)--;
    /* information rows at the top: start on the first row that can be chosen */
    for (int i = *selected; i < n && n > 0 && !items[*selected].selectable; i++)
        if (items[i].selectable)
            *selected = i;
    for (;;) {
        struct ir_canvas c = canvas();
        int list_w = pane ? IR_SPLIT_W : panel.width;
        ir_list_follow(&top, *selected, n);
        fill(0, 0, panel.width, panel.height, C_BACK);
        if (pane && n > 0 && *selected >= 0) {
            const struct item *it = &items[*selected];
            int icon = pane_icon_for(it->tag);
            const char *hint = it->note[0] ? it->note : pane_hint_for(it->tag);
            ir_pane(&c, icon ? icon : pane, it->label, hint);
        } else if (pane) {
            ir_pane(&c, IR_ICON_NONE, NULL, NULL);
        }
        ir_title_bar(&c, list_w, title);
        if (quick_fm_badge)
            fm_badge_draw(list_w - IR_VALUE_INSET - IR_OSOS_BATT_W - 17, 6, C_BAR_INK);
        for (int i = top; i < n && i < top + IR_LIST_ROWS; i++) {
            if (!items[i].selectable)           /* an information row: small print */
                text_f(&UI_SMALL, IR_LIST_INSET, ir_row_base(i - top), items[i].label, C_DIM,
                       list_w - 2 * IR_LIST_INSET);
            else
                /* Beside a pane a row has room for "On" or "Off"; the pane
                 * says anything longer when the row is chosen. */
                ir_list_row(&c, i - top, list_w, items[i].label,
                            pane && strlen(items[i].note) > 3 ? NULL : items[i].note,
                            (i == *selected ? IR_ROW_SELECTED : 0) | IR_ROW_PUSHES);
        }
        ir_list_scrollbar(&c, list_w, top, n);
        panel_present();
        enum key k = key_wait(-1);
        if (ctx && k == K_SELECT && !test_dir) {
            long long since = now_ms();
            while (select_held()) {
                if (now_ms() - since >= IR_ENTRY_HOLD) {
                    k = K_CONTEXT;
                    break;
                }
                host_tick();
                usleep(20000);
            }
        }
        switch (k) {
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
        case K_CONTEXT:
            if (ctx)
                return -3;
            break;
        case K_BACK: case K_LEFT:
            return -1;
        default:
            break;
        }
    }
}

static int choose_pane(const char *title, const struct item *items, int n, int *selected,
                       int pane)
{
    return choose_list(title, items, n, selected, pane, 0);
}

static int choose(const char *title, const struct item *items, int n, int *selected)
{
    return choose_list(title, items, n, selected, 0, 0);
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

/* A full-width RepriseOS-style list with a long-press context menu: the scan
 * row (1) or the power row (0), then the system's Cancel row. Cancel goes back
 * to the list. Returns the chosen row index, or -1 for Back. */
static int choose_ctx(const char *title, const struct item *items, int n, int *selected,
                      const char *scan, const char *toggle)
{
    for (;;) {
        int k = choose_list(title, items, n, selected, 0, 1);
        if (k != -3)
            return k;
        struct item c[3];
        int cn = 0, csel = 0;
        add(c, &cn, 1, 1, NULL, "%s", scan);
        add(c, &cn, 1, 0, NULL, "%s", toggle);
        add(c, &cn, 1, -1, NULL, "Cancel");
        int pick = choose_list(title, c, cn, &csel, 0, 0);
        if (pick == 0)
            return 1;                   /* Scan */
        if (pick == 1)
            return 0;                   /* Toggle power */
    }
}

/* Draw the text page with the keyboard tray at the given slide offset. */
static void entry_show(const char *title, const char *heading, const char *hint,
                       const struct ir_entry *e, int secret, int search, int offset,
                       long long now)
{
    struct ir_canvas c = canvas();
    ir_entry_screen_at(&c, title, heading, hint, e, secret, search, now, offset);
    panel_present();
}

/* Slide the keyboard tray in or out over the page, like the iPod's Search
 * tray. Test runs skip the wait so their frames and key scripts stay quick. */
static void entry_anim(const char *title, const char *heading, const char *hint,
                       const struct ir_entry *e, int secret, int search, int opening)
{
    if (test_dir)
        return;
    for (int step = 0; step <= IR_ENTRY_ANIM_FRAMES; step++) {
        int off = opening ? ir_entry_anim_in(step, IR_ENTRY_ANIM_FRAMES)
                          : ir_entry_anim_out(step, IR_ENTRY_ANIM_FRAMES);
        entry_show(title, heading, hint, e, secret, search, off, now_ms());
        if (step < IR_ENTRY_ANIM_FRAMES)
            usleep(IR_ENTRY_ANIM_STEP * 1000);
    }
}

/* Enter text with the wheel (iridium-entry.h has the buttons). Returns 1 with
 * the text in out, 2 when Menu/Back asks for the toolbar (or to go back), 0
 * when cancelled. secret: show stars instead of the text. search: draw the
 * magnifier search screen the Search pages use. Start with what out already
 * holds, so reopening the keyboard keeps the text. Next types a space;
 * Select on the Done key finishes the entry. */
static int enter_text_mode(const char *title, const char *heading, const char *hint,
                           char *out, size_t size, int secret, int search)
{
    struct ir_entry e;

    ir_entry_open(&e, out, size, ir_charset_start_set(title));
    entry_anim(title, heading, hint, &e, secret, search, 1);
    for (;;) {
        long long now = now_ms();
        entry_show(title, heading, hint, &e, secret, search, 0, now);
        enum key k = key_wait(test_dir ? -1 : IR_ENTRY_WAIT(now));
        if (k == K_BACK) {
            entry_anim(title, heading, hint, &e, secret, search, 0);
            return 2;
        }
        if (k == K_TIMEOUT ? ir_entry_held(&e, input_fd, input_count, now_ms())
                           : ir_entry_key(&e, (int)k, now_ms())) {
            entry_anim(title, heading, hint, &e, secret, search, 0);
            return 1;
        }
    }
}

static int enter_text(const char *title, const char *heading, const char *hint,
                      char *out, size_t size, int secret)
{
    return enter_text_mode(title, heading, hint, out, size, secret, 0);
}

/* The same keyboard drawn as a Search screen (magnifier row). */
static int enter_search_text(const char *title, const char *heading, const char *hint,
                             char *out, size_t size)
{
    return enter_text_mode(title, heading, hint, out, size, 0, 1);
}

/* Run an action behind a message that says so, then show any failure. text is
 * a message's (heading, empty line, detail). cancel: Menu stops the helper and
 * the page says so. Returns 1 when it succeeded, 0 when cancelled or failed. */
static int act_run(const char *title, const char *text, const char *stdin_text,
                   const char *a, const char *b, const char *c, int cancel)
{
    char out[2048];
    busy_message(title, text, cancel);
    int rc = ctl_run(out, sizeof(out), stdin_text, a, b, c, cancel);
    if (rc == 0)
        return 1;
    if (rc == -2)                       /* user pressed Menu to cancel */
        return 0;
    const char *why = ctl_error(out);
    message(IR_SYM_ALERT, title, why ? why : "That didn't work. Try again.", 5000);
    return 0;
}

/* A cancellable action: the page offers Menu to stop it. */
static int act(const char *title, const char *text, const char *stdin_text,
               const char *a, const char *b, const char *c)
{
    return act_run(title, text, stdin_text, a, b, c, 1);
}

/* A power transition the owner has already confirmed: it cannot be cancelled,
 * so the page gives no cancel instruction and Menu is ignored while it runs. */
static int act_power(const char *title, const char *text, const char *a,
                     const char *b, const char *c)
{
    return act_run(title, text, NULL, a, b, c, 0);
}

/* The dialog style RepriseOS extensions use: title bar, a bold question,
 * smaller detail and up to three pill choices (first on the right). Returns
 * the chosen index, or -1 when the owner backs out. */
static int choice_dialog(const char *title, const char *heading, const char *detail,
                         const struct ui_hint *choice, int n)
{
    struct ir_canvas c = canvas();
    char text[256];
    long long shown = now_ms();
    int sel = 0, last_pos = 0;

    if (detail && detail[0])
        snprintf(text, sizeof text, "%s\n\n%s", heading, detail);
    else
        snprintf(text, sizeof text, "%s", heading);
    for (;;) {
        ir_dialog_at(&c, title, text, choice, n, sel, last_pos);
        panel_present();
        enum key k = key_wait(-1);
        if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) {
            int next = ir_dialog_turn(sel, n, k == K_DOWN || k == K_RIGHT);
            if (next != sel) {
                int from = last_pos, to = next << 8;
                sel = next;
                if (!test_dir) {
                    for (int step = 1; step <= 6; step++) {
                        int inv = 6 - step;
                        ir_dialog_at(&c, title, text, choice, n, sel,
                                     to + ((from - to) * inv * inv) / 36);
                        panel_present();
                        usleep(12000);
                    }
                }
                last_pos = to;
            }
        }
        if (k == K_SELECT && (test_dir || now_ms() - shown > 400))
            return sel;
        if (k == K_BACK)
            return -1;
    }
}

/* Show one RepriseOS-style result dialog: heading, detail and OK. */
static void result_dialog(const char *title, int symbol, const char *heading,
                          const char *detail)
{
    char text[256];
    if (detail && detail[0])
        snprintf(text, sizeof text, "%s\n\n%s", heading, detail);
    else
        snprintf(text, sizeof text, "%s", heading);
    message(symbol, title, text, 5000);
}

static int run_busy(const char *title, const char *text, const char *stdin_text,
                    const char *a, const char *b, const char *c, int cancel,
                    char *out, size_t size)
{
    busy_message(title, text, cancel);
    if (out && size)
        out[0] = 0;
    return ctl_run(out, size, stdin_text, a, b, c, cancel);
}

/* Join a network through podium-radio-ctl and show the RepriseOS result:
 * "Connected" with the SSID, or "Couldn't Join" with the reason. */
static int wifi_join_now(const char *ssid, const char *pass)
{
    char out[512];
    int rc = run_busy("Wi-Fi", "Joining network", pass, "wifi-join", ssid, NULL, 1,
                      out, sizeof out);
    if (rc == 0) {
        result_dialog("Wi-Fi", IR_SYM_WIFI, "Connected", ssid);
        return 1;
    }
    if (rc == -2)
        return 0;
    const char *why = ctl_error(out);
    result_dialog("Wi-Fi", IR_SYM_ALERT, "Couldn't Join",
                  why ? why : "That didn't work. Try again.");
    return 0;
}

/* A secured network with no saved entry: the password keyboard, then the
 * RepriseOS Connect / Change Password / Back to List choice. Returns 1 when
 * connected, 0 when cancelled or failed. */
static int wifi_password_join(const char *ssid)
{
    static const struct ui_hint choice[] = {
        { UG_OK, "Connect" },
        { -1, "Change Password" },
        { UG_BACK, "Back to List" },
    };
    char pass[64] = "";

    for (;;) {
        int how = enter_text("Wi-Fi", ssid, "Enter password, then press Menu for options",
                             pass, sizeof pass, 1);
        if (how == 0 || (how == 1 && !pass[0])) {
            memset(pass, 0, sizeof pass);
            return 0;
        }
        int pick = choice_dialog("Wi-Fi", "Connect to Wi-Fi?", ssid, choice, 3);
        if (pick == 1)
            continue;
        if (pick != 0) {
            memset(pass, 0, sizeof pass);
            return 0;
        }
        size_t len = strlen(pass);
        if (len < 8 || len > 63) {
            memset(pass, 0, sizeof pass);
            result_dialog("Wi-Fi", IR_SYM_ALERT, "Couldn't Join",
                          "Passwords are 8 to 63 characters");
            return 0;
        }
        int ok = wifi_join_now(ssid, pass);
        memset(pass, 0, sizeof pass);
        return ok;
    }
}

/* Forget one saved network by its saved id, with the RepriseOS result. */
static int wifi_forget_now(const char *id)
{
    char out[512];
    int rc = run_busy("Wi-Fi", "Forgetting network", NULL, "wifi-forget", id, NULL, 1,
                      out, sizeof out);
    if (rc == 0)
        return 1;
    if (rc == -2)
        return 0;
    const char *why = ctl_error(out);
    result_dialog("Wi-Fi", IR_SYM_ALERT, "Couldn't Forget",
                  why ? why : "That didn't work. Try again.");
    return 0;
}

/* Scan networks with the RepriseOS working page. Returns 0 on success, -2
 * when cancelled and -1 on failure (with the Couldn't Scan dialog shown). */
static int wifi_scan_now(char *found, size_t size)
{
    int rc = run_busy("Wi-Fi", "Scanning for networks", NULL, "wifi-scan", NULL, NULL, 1,
                      found, size);
    if (rc == 0)
        return 0;
    if (rc == -2)
        return -2;
    const char *why = ctl_error(found);
    result_dialog("Wi-Fi", IR_SYM_ALERT, "Couldn't Scan",
                  why ? why : "That didn't work. Try again.");
    return -1;
}

/* Read the saved network ids and names the way wifi-saved prints them. */
static int wifi_saved_parse(const char *reply, char ids[][12], char names[][96], int max)
{
    int n = 0;
    for (const char *line = reply; *line && n < max;
         line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
        char buf[160], *g[3] = { "", "", "" };
        snprintf(buf, sizeof buf, "%.*s", (int)strcspn(line, "\n"), line);
        if (fields(buf, g, 3) < 2)
            continue;
        snprintf(ids[n], 12, "%.11s", g[0]);
        snprintf(names[n], 96, "%.95s", g[1]);
        n++;
    }
    return n;
}

/* One Bluetooth device action with the RepriseOS working page and result. */
static int bt_action(const char *addr, const char *name, int action)
{
    const char *text, *op, *ok_heading, *fail_heading;
    if (action == 0) {
        op = "bt-connect";
        text = "Connecting";
        ok_heading = "Connected";
        fail_heading = "Couldn't Connect";
    } else if (action == 1) {
        op = "bt-disconnect";
        text = "Disconnecting";
        ok_heading = "Disconnected";
        fail_heading = "Couldn't Disconnect";
    } else {
        op = "bt-forget";
        text = "Forgetting device";
        ok_heading = NULL;
        fail_heading = "Couldn't Forget";
    }
    char out[512];
    int rc = run_busy("Bluetooth", text, NULL, op, addr, NULL, 1, out, sizeof out);
    if (rc == 0) {
        if (ok_heading)
            result_dialog("Bluetooth", IR_SYM_DONE, ok_heading, name);
        return 1;
    }
    if (rc == -2)
        return 0;
    const char *why = ctl_error(out);
    result_dialog("Bluetooth", IR_SYM_ALERT, fail_heading,
                  why ? why : "That didn't work. Try again.");
    return 0;
}

/* Refresh the Bluetooth list from podium-radio-ctl and draw it. */
static void bluetooth_page(void)
{
    static char addrs[MAX_ITEMS][18], flags[MAX_ITEMS][4];
    int sel = 0;

    for (int first = 1; ; first = 0) {
        char out[8192], state[64];
        int on;
        ctl(state, sizeof(state), NULL, "bt-state", NULL, NULL);
        on = strstr(state, "\ton") != NULL;
        if (first && on) {
            char scan[512];
            int rc = run_busy("Bluetooth", "Scanning for devices", NULL, "bt-scan", "8", NULL, 1,
                              scan, sizeof scan);
            if (rc < 0 && rc != -2) {
                const char *why = ctl_error(scan);
                result_dialog("Bluetooth", IR_SYM_ALERT, "Couldn't Scan",
                              why ? why : "That didn't work. Try again.");
            }
            ctl(state, sizeof(state), NULL, "bt-state", NULL, NULL);
            on = strstr(state, "\ton") != NULL;
        }

        struct item it[MAX_ITEMS];
        int n = 0;
        char detail[64] = "";
        if (!strncmp(state, "power\ton", 8)) {
            /* The connected device, when one is playing, is the status detail. */
            ctl(out, sizeof(out), NULL, "bt-state", NULL, NULL);
            char *cl = strstr(out, "connected ");
            if (cl) {
                cl += 10;
                char *sp = strchr(cl, ' ');
                if (sp && sp[1])
                    snprintf(detail, sizeof detail, "%.*s", (int)strcspn(sp + 1, "\r\n"), sp + 1);
            }
            if (!detail[0])
                snprintf(detail, sizeof detail, "On");
        } else {
            snprintf(detail, sizeof detail, "Off");
        }
        add(it, &n, 1, -1, detail, "Bluetooth");
        add(it, &n, 1, -2, "8s", "Scan for Devices");
        if (on) {
            ctl(out, sizeof(out), NULL, "bt-list", NULL, NULL);
            /* Connected first, then paired, then the other audio devices. */
            for (int pass = 0; pass < 3; pass++) {
                for (char *line = out; *line; line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
                    char buf[160], *f[4] = { "", "", "", "" };
                    snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
                    if (fields(buf, f, 4) != 4)
                        continue;
                    int group = strchr(f[1], 'C') ? 0 : strchr(f[1], 'P') ? 1 : 2;
                    if (group != pass)
                        continue;
                    char note[64];
                    if (group == 0)
                        snprintf(note, sizeof note, "Connected");
                    else if (group == 1)
                        snprintf(note, sizeof note, "%s", strcmp(f[2], "audio") == 0 ? "Paired (Audio)" : "Paired");
                    else
                        snprintf(note, sizeof note, "%.63s", strcmp(f[2], "audio") == 0 ? "Audio" : f[0]);
                    int i = add(it, &n, 1, n, note, "%s", f[3]);
                    if (i < 0)
                        break;
                    snprintf(addrs[i], sizeof(addrs[i]), "%.17s", f[0]);
                    snprintf(flags[i], sizeof(flags[i]), "%.3s", f[1]);
                }
            }
        }
        int k = choose_ctx("Bluetooth", it, n, &sel, "Scan for Devices", "Toggle Bluetooth");
        if (k < 0)
            return;
        if (it[k].tag == -1) {
            char out2[512];
            if (on) {
                ctl(out2, sizeof out2, NULL, "bt-power", "off", NULL);
            } else {
                int rc = run_busy("Bluetooth", "Turning On", NULL, "bt-power", "on", NULL, 0,
                                  out2, sizeof out2);
                if (rc == 0) {
                    char scan[512];
                    int sr = run_busy("Bluetooth", "Scanning for devices", NULL, "bt-scan", "8", NULL, 1,
                                      scan, sizeof scan);
                    if (sr < 0 && sr != -2) {
                        const char *why = ctl_error(scan);
                        result_dialog("Bluetooth", IR_SYM_ALERT, "Couldn't Scan",
                                      why ? why : "That didn't work. Try again.");
                    }
                }
            }
        } else if (it[k].tag == -2) {
            char scan[512];
            int rc = run_busy("Bluetooth", "Scanning for devices", NULL, "bt-scan", "8", NULL, 1,
                              scan, sizeof scan);
            if (rc < 0 && rc != -2) {
                const char *why = ctl_error(scan);
                result_dialog("Bluetooth", IR_SYM_ALERT, "Couldn't Scan",
                              why ? why : "That didn't work. Try again.");
            }
        } else if (it[k].tag >= 0 && it[k].selectable) {
            int idx = it[k].tag;
            int connected = strchr(flags[idx], 'C') != NULL;
            static const struct ui_hint connected_buttons[] = {
                { UG_OK, "Disconnect" }, { -1, "Forget" }, { UG_BACK, "Cancel" },
            };
            static const struct ui_hint device_buttons[] = {
                { UG_OK, "Connect" }, { -1, "Forget" }, { UG_BACK, "Cancel" },
            };
            int pick = choice_dialog("Bluetooth", it[k].label, addrs[idx],
                                     connected ? connected_buttons : device_buttons, 3);
            if (pick == 0) {
                bt_action(addrs[idx], it[k].label, connected ? 1 : 0);
            } else if (pick == 1) {
                bt_action(addrs[idx], it[k].label, 2);
            }
        }
    }
}

/* The Wi-Fi page: the switch, Scan Networks and the discovered/saved network
 * rows, matching the RepriseOS Wi-Fi extension's list, dialogs and results. */
static void wifi_page(void)
{
    static char found[8192] = "";
    static char ssids[MAX_ITEMS][96];
    static char saved_ids[MAX_ITEMS][12], saved_names[MAX_ITEMS][96];
    static int secure[MAX_ITEMS], saved[MAX_ITEMS], connected[MAX_ITEMS];
    int sel = 0;
    int first = 1;

    for (;;) {
        char state[256], *f[3] = { "", "", "" };
        char saved_out[4096] = "";
        state[0] = 0;
        int state_rc = ctl(state, sizeof(state), NULL, "wifi-state", NULL, NULL);
        const char *err = ctl_error(state);
        if (state_rc != 0 && !err)
            err = "Wi-Fi is not available";
        fields(state, f, 3);
        const char *st = f[0], *cur_ssid = f[1], *ip = f[2];
        int on = !err && st[0] && strcmp(st, "OFF") != 0 && strcmp(st, "INTERFACE_DISABLED") != 0;
        int is_joined = !strcmp(st, "COMPLETED");

        if (first && on) {
            if (wifi_scan_now(found, sizeof found) == -2)
                return;
        }
        first = 0;

        ctl(saved_out, sizeof(saved_out), NULL, "wifi-saved", NULL, NULL);
        int nsaved = wifi_saved_parse(saved_out, saved_ids, saved_names, MAX_ITEMS);

        int count = 0;
        for (char *line = found; *line && count < MAX_ITEMS;
             line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
            char buf[160], *g[4] = { "", "", "", "" };
            snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
            if (fields(buf, g, 4) != 4)
                continue;
            snprintf(ssids[count], sizeof(ssids[count]), "%.95s", g[3]);
            secure[count] = g[2][0] == '1';
            saved[count] = 0;
            connected[count] = is_joined && !strcmp(ssids[count], cur_ssid);
            for (int j = 0; j < nsaved; j++) {
                if (!strcmp(saved_names[j], ssids[count])) {
                    saved[count] = 1;
                    break;
                }
            }
            count++;
        }
        for (int j = 0; j < nsaved && count < MAX_ITEMS; j++) {
            int at = -1;
            for (int i = 0; i < count; i++)
                if (!strcmp(ssids[i], saved_names[j])) { at = i; break; }
            if (at < 0) {
                at = count++;
                snprintf(ssids[at], sizeof(ssids[at]), "%.95s", saved_names[j]);
                secure[at] = 0;
                connected[at] = is_joined && !strcmp(ssids[at], cur_ssid);
            }
            saved[at] = 1;
        }
        /* Connected first, then saved, then the scanned order. */
        for (int i = 1; i < count; i++) {
            int key_rank = (connected[i] ? 4 : 0) + (saved[i] ? 2 : 0);
            int j = i;
            while (j > 0) {
                int prev_rank = (connected[j - 1] ? 4 : 0) + (saved[j - 1] ? 2 : 0);
                if (prev_rank >= key_rank)
                    break;
                char ts[96]; int ti;
                memcpy(ts, ssids[j], sizeof ts);
                memcpy(ssids[j], ssids[j - 1], sizeof ssids[j]);
                memcpy(ssids[j - 1], ts, sizeof ssids[j - 1]);
                ti = secure[j]; secure[j] = secure[j - 1]; secure[j - 1] = ti;
                ti = saved[j]; saved[j] = saved[j - 1]; saved[j - 1] = ti;
                ti = connected[j]; connected[j] = connected[j - 1]; connected[j - 1] = ti;
                j--;
            }
        }

        char status[64];
        if (err)
            snprintf(status, sizeof status, "%.63s", err);
        else if (cur_ssid[0] && ip[0])
            snprintf(status, sizeof status, "%s (%s)", cur_ssid, ip);
        else if (cur_ssid[0])
            snprintf(status, sizeof status, "%s", cur_ssid);
        else
            snprintf(status, sizeof status, "%s", on ? (st[0] ? st : "On") : "Off");

        struct item it[MAX_ITEMS];
        int n = 0;
        add(it, &n, 1, -1, status, "Wi-Fi");
        add(it, &n, 1, -2, on ? "Refresh" : "Adapter Off", "Scan Networks");
        static int row_net[MAX_ITEMS];
        for (int i = 0; i < count; i++) {
            char note[64];
            if (connected[i]) snprintf(note, sizeof note, "Connected");
            else if (saved[i]) snprintf(note, sizeof note, "Saved");
            else if (secure[i]) snprintf(note, sizeof note, "Password");
            else snprintf(note, sizeof note, "Open");
            int r = add(it, &n, 1, i, note, "%s", ssids[i]);
            if (r < 0) break;
            row_net[r] = i;
        }
        int k = choose_ctx("Wi-Fi", it, n, &sel, "Scan Networks", "Toggle Wi-Fi");
        if (k < 0)
            return;
        if (it[k].tag == -1) {
            char out[256] = "";
            if (on) {
                ctl(out, sizeof out, NULL, "wifi-power", "off", NULL);
                found[0] = 0;
            } else {
                int rc = run_busy("Wi-Fi", "Turning Wi-Fi On", NULL, "wifi-power", "on", NULL, 0,
                                  out, sizeof out);
                if (rc != 0) {
                    const char *why = ctl_error(out);
                    result_dialog("Wi-Fi", IR_SYM_ALERT, "Couldn't Turn Wi-Fi On",
                                  why ? why : "That didn't work. Try again.");
                } else {
                    wifi_scan_now(found, sizeof found);
                }
            }
            sel = 0;
        } else if (it[k].tag == -2) {
            int rc = wifi_scan_now(found, sizeof found);
            if (rc == -2)
                found[0] = 0;
            sel = 0;
        } else if (k < n && it[k].selectable) {
            int idx = row_net[k];
            if (idx < 0 || idx >= count)
                continue;
            if (secure[idx] && !saved[idx]) {
                wifi_password_join(ssids[idx]);
            } else if (saved[idx]) {
                static const struct ui_hint saved_buttons[] = {
                    { UG_OK, "Connect" }, { -1, "Forget" }, { UG_BACK, "Cancel" },
                };
                char detail[96];
                if (connected[idx] && ip[0])
                    snprintf(detail, sizeof detail, "%s", ip);
                else
                    snprintf(detail, sizeof detail, "%s", connected[idx] ? "Connected" :
                             saved[idx] ? "Saved" : secure[idx] ? "Password" : "Open");
                int pick = choice_dialog("Wi-Fi", ssids[idx], detail, saved_buttons, 3);
                if (pick == 0) {
                    wifi_join_now(ssids[idx], "");
                } else if (pick == 1) {
                    const char *id = "";
                    for (int j = 0; j < nsaved; j++)
                        if (!strcmp(saved_names[j], ssids[idx])) { id = saved_ids[j]; break; }
                    if (id[0] && wifi_forget_now(id)) {
                        /* next pass reloads saved networks */
                    }
                }
            } else {
                static const struct ui_hint join_buttons[] = {
                    { UG_OK, "Join" }, { UG_BACK, "Cancel" },
                };
                int pick = choice_dialog("Wi-Fi", ssids[idx], "Open", join_buttons, 2);
                if (pick == 0)
                    wifi_join_now(ssids[idx], "");
            }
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
    static char saved_ids[MAX_ITEMS][12], saved_names[MAX_ITEMS][96];
    static int secure[MAX_ITEMS];
    char found[8192] = "", name[96] = "";
    int sel = 0, joined = 0;

    if (!wifi_setup_state(&joined, name, sizeof(name))) {
        busy_message("Wi-Fi", "Turning Wi-Fi On", 0);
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
            result_dialog("Wi-Fi", IR_SYM_WIFI, "Connected",
                          name[0] ? name : "Your Y2 is on Wi-Fi.");
            return 0;
        }
        if (!found[0]) {
            busy_message("Wi-Fi", "Scanning for networks", 1);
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
            int i = add(it, &n, 1, n, g[2][0] == '1' ? "Password" : "Open", "%s", g[3]);
            if (i < 0)
                break;
            snprintf(ssids[i], sizeof(ssids[i]), "%s", g[3]);
            secure[i] = g[2][0] == '1';
        }
        if (!n)
            add(it, &n, 0, 0, NULL, "No networks found");
        add(it, &n, 1, -2, NULL, "Search again");
        add(it, &n, 1, -3, NULL, "Set up later");
        int k = choose("Choose a Network", it, n, &sel);
        if (k < 0 || it[k].tag == -3)
            return 1;
        if (it[k].tag == -2) {
            found[0] = 0;
            sel = 0;
            continue;
        }
        if (it[k].tag < 0 || !it[k].selectable)
            continue;
        char saved_reply[4096] = "";
        ctl(saved_reply, sizeof saved_reply, NULL, "wifi-saved", NULL, NULL);
        int nsaved = wifi_saved_parse(saved_reply, saved_ids, saved_names, MAX_ITEMS);
        int is_saved = 0;
        for (int j = 0; j < nsaved; j++)
            if (!strcmp(saved_names[j], ssids[k])) { is_saved = 1; break; }
        if (secure[k] && !is_saved) {
            if (wifi_password_join(ssids[k]))
                return 0;
        } else if (wifi_join_now(ssids[k], "")) {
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
    busy_message("Wireless Audio", "Looking for Receivers", 0);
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

        int k = choose("Wireless audio", it, n, &sel);
        if (k < 0 || it[k].tag == -4)
            return;
        if (it[k].tag == -2) {
            busy_message("Wireless Audio", "Looking for Speakers\n\nAirPlay, DLNA and Cast on your Wi-Fi network.", 1);
            ctl_run(list, sizeof(list), NULL, "wireless-list", NULL, NULL, 1);
            continue;
        }
        if (it[k].tag == -5) {
            char addr[128] = "";
            int how = enter_text("Wireless Audio", "Receiver address", NULL, addr, sizeof(addr), 0);
            if (how == 2 && addr[0]) {
                const struct ui_hint go[] = {{UG_OK, "Connect"}, {UG_BACK, "Cancel"}};
                how = choice_dialog("Wireless Audio", "Connect to receiver?", addr, go, 2) == 0 ? 1 : 0;
            }
            if (how == 1 && addr[0])
                act("Wireless Audio", "Connecting", NULL, "wireless-start", addr, NULL);
            continue;
        }
        if (it[k].tag == -3) {
            act("Wireless Audio", "Stopping", NULL, "wireless-stop", NULL, NULL);
            continue;
        }
        if (it[k].tag >= 0) {
            if (act("Wireless Audio", "Connecting", NULL, "wireless-start",
                    ids[it[k].tag], NULL))
                message(IR_SYM_DONE, "Wireless Audio", names[it[k].tag], 1500);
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

    busy_message("Wireless Audio", "Looking for Receivers", 0);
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
            char buf[160], *f[4] = { "", "", "", "" };
            snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
            if (fields(buf, f, 4) != 4 || strcmp(f[2], "audio") || !strpbrk(f[1], "PC"))
                continue;
            int on = !sending && strstr(route, f[0]) != NULL;
            i = add(it, &n, 1, 'B', on ? mark : "Bluetooth", "%s", f[3]);
            if (i < 0) break;
            snprintf(keys[i], sizeof(keys[i]), "%s", f[0]);
            snprintf(labels[i], sizeof(labels[i]), "%.63s", f[3]);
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

        int k = choose("Music plays on", it, n, &sel);
        if (k < 0 || it[k].tag == 'Q')
            return;
        if (it[k].tag == 'S') {
            busy_message("Wireless Audio", "Looking for Speakers\n\nAirPlay, DLNA and Cast on your Wi-Fi network.", 1);
            ctl_run(net, sizeof(net), NULL, "wireless-list", NULL, NULL, 1);
            continue;
        }
        if (it[k].tag == 'A' || it[k].tag == 'L') {
            if (sending)
                ctl(kick, sizeof(kick), NULL, "wireless-stop", NULL, NULL);
            act("Music", "Switching", NULL, "route", keys[k][0] ? keys[k] : "", NULL);
            continue;
        }
        if (it[k].tag == 'B') {
            if (sending)
                ctl(kick, sizeof(kick), NULL, "wireless-stop", NULL, NULL);
            if (act("Bluetooth", "Connecting\n\nKeep your headphones on and near your Y2.", NULL,
                    "bt-connect", keys[k], NULL))
                message(IR_SYM_DONE, "Music plays on", labels[k], 1500);
            continue;
        }
        if (it[k].tag == 'N' &&
            act("Wireless Audio", "Connecting", NULL, "wireless-start", keys[k], NULL))
            message(IR_SYM_DONE, "Music plays on", labels[k], 1500);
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
            char *f[4] = { "", "", "", "" };
            if (fields(line, f, 4) < 3)
                continue;
            int on = f[3] && strstr(f[3], "selected") != NULL;
            int i = add(it, &n, 1, 'I', on ? "Selected" : f[2], "%s", f[1]);
            if (i < 0)
                break;
            snprintf(ids[i], sizeof(ids[i]), "%.23s", f[0]);
        }
        int k = choose("iPod model identity", it, n, &sel);
        if (k < 0 || it[k].tag == 'Q')
            return;
        if (act("USB Identity", "Saving", NULL, "usb-identity", ids[k], NULL))
            message(IR_SYM_DONE, "USB Identity", it[k].label, 1500);
    }
}

/* The port's settings page shows its own connection-type row, and the
 * connection-type page is the one that owns the roles; each opens the other. */
static void present_page(void);

/* Quick Menu > USB: the two choices an owner makes about a computer, and
 * nothing else. Connect now presents the player to the computer on the cable
 * (after an eject, or a plug-in the port missed); Mode cycles Default (the
 * guest's own USB), Alternative (Linux's iPod disk) and MTP Sync (Charge or
 * Connect, then MTP with the vPod volume and Library view). The port's readouts,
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
        const char *mode_lbl = !strcmp(f[2], "mtp") ? "MTP Sync"
                             : !strcmp(f[2], "linux") ? "Alternative" : "Default";
        const char *mode_next = !strcmp(f[2], "linux") ? "mtp"
                               : !strcmp(f[2], "mtp") ? "guest" : "linux";
        const char *mode_msg = !strcmp(f[2], "mtp")
            ? "Default\n\nYour iPod keeps running and talks to the computer itself."
            : !strcmp(f[2], "linux")
            ? "MTP Sync\n\nChoose Connect when a computer asks: the iPod stops and the computer mounts the iPod volume with a library view over MTP."
            : "Alternative\n\nYour iPod stops while a computer is connected, and Iridium shows its disk instead.";

        add(it, &n, 1, 'c', NULL, "Connect now");
        add(it, &n, 1, 'm', mode_lbl, "Mode");

        int k = choose("USB", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'c') {
            if (act("USB", "Connecting", NULL, "usb-connect-now", NULL, NULL))
                message(IR_SYM_DONE, "USB",
                        "Your computer sees the iPod in a few seconds\n\n"
                        "Eject it there before you unplug it.", 3000);
        } else if (it[k].tag == 'm') {
            if (act("USB", "Switching", NULL, "usb-prefer", mode_next, NULL))
                message(IR_SYM_INFO, "USB", mode_msg, 3000);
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

        int k = choose("USB details", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'r')
            present_page();
        else if (it[k].tag == 'i')
            usb_identity_page();
        else if (it[k].tag == 'p')
            act("USB", "Connecting the iPod Disk", NULL, "usb-export", "ipod", NULL);
        else if (it[k].tag == 'd')
            act("USB", "Connecting the Disk", NULL, "usb-export", "disk", NULL);
        else if (it[k].tag == 'e')
            act("USB", "Disconnecting the Disk", NULL, "usb-export", "off", NULL);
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
        message(IR_SYM_ALERT, "YouTube Music", "YouTube Music isn't on this Y2.", 4500);
        return;
    }
    /* Everything on that screen needs the internet. */
    if (!test_dir && !iridium_online()) {
        message(IR_SYM_WIFI, "YouTube Music", "Connect to Wi-Fi\n\nYou need it for YouTube Music. Choose a network to continue.\n\nPress {OK} to continue.", 4000);
        if (wifi_setup_page() != 0)
            return;
    }
    pid = fork();
    if (pid == 0) {
        execl(bin, bin, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        message(IR_SYM_ALERT, "YouTube Music", "YouTube Music didn't open. Try again.\n\nPress {OK} to continue.", 4000);
        return;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    inputs_drain();
    if (!test_dir)
        ir_pwr_host_enter();
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        message(IR_SYM_ALERT, "YouTube Music", "YouTube Music closed. Try again.\n\nPress {OK} to continue.", 4000);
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

/* 1 when a ctl_field() value (which runs to the end of the output) is exactly
 * the word want. */
static int ctl_field_is(const char *v, const char *want)
{
    size_t n = strlen(want);
    return !strncmp(v, want, n) && (!v[n] || v[n] == '\n' || v[n] == '\r' || v[n] == '\t');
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
        if (ipod)
            add(it, &n, 1, 101, fm_on ? "On" : fm_ok ? "Off" : "No tuner",
                "FM radio accessory");

        k = choose("USB connection", it, n, &sel);
        if (k < 0 || it[k].tag == 103)
            return;
        int tag = it[k].tag;
        if (tag >= 0 && tag < 5) {
            const char *id = modes[tag].id;
            /* The guest is told why, not just refused: a dimmed row that does
             * nothing looks like a bug on a player. */
            if (!ipod && (strcmp(id, "dock") == 0 || strcmp(id, "serial") == 0)) {
                message(IR_SYM_ALERT, strcmp(id, "dock") == 0 ? "No iAP dock" : "No iAP cable",
                        "Rockbox has no iAP support. Choose Computer, Charger, "
                        "or run the iPod software for accessories.", 6000);
                continue;
            }
            if (strcmp(id, mode) == 0)
                continue;               /* already the active connection */
            act("USB", "Switching", NULL, "present-set", id, NULL);
        } else if (tag == 100) {
            act("Microphone", mic_on ? "Disconnecting" : "Connecting",
                NULL, "acc-mic", mic_on ? "off" : "on", NULL);
        } else if (tag == 101) {
            act("FM Radio", fm_on ? "Disconnecting" : "Connecting",
                NULL, "acc-fm", fm_on ? "off" : "on", NULL);
        }
    }
}

/* Set when "Shut down iPod" ran: the Quick Menu closes so the selector that the
 * emulator opens after it stops is the only owner of the panel. */
static int menu_leave;

/* Ask before something that stops the music or removes something, with the
 * iPod's own question. Returns 1 when the owner agrees. */
static int confirm(const char *title, const char *text, const char *yes)
{
    const struct ui_hint choice[] = {{UG_OK, yes}, {UG_BACK, "Cancel"}};
    struct ir_canvas c = canvas();
    long long shown = now_ms();
    int sel = 0, last_pos = 0;
    for (;;) {
        ir_dialog_at(&c, title, text, choice, 2, sel, last_pos);
        panel_present();
        enum key k = key_wait(-1);
        if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) {
            int next = ir_dialog_turn(sel, 2, k == K_DOWN || k == K_RIGHT);
            if (next != sel) {
                int from = last_pos, to = next << 8;
                sel = next;
                if (!test_dir) {
                    for (int step = 1; step <= 6; step++) {
                        int inv = 6 - step;
                        ir_dialog_at(&c, title, text, choice, 2, sel,
                                     to + ((from - to) * inv * inv) / 36);
                        panel_present();
                        usleep(12000);
                    }
                }
                last_pos = to;
            }
        }
        /* The press that opened this page may have been a double one. */
        if (k == K_SELECT && (test_dir || now_ms() - shown > 400))
            return sel == 0;
        if (k == K_BACK)
            return 0;
    }
}

/* A two-button question with its own labels: the right pill is Select/OK,
 * the left one is Back/Menu. Same motion as confirm(). */
static int fm_confirm_choice(const char *title, const char *text, const char *yes, const char *no)
{
    const struct ui_hint choice[] = {{UG_OK, yes}, {UG_BACK, no}};
    struct ir_canvas c = canvas();
    long long shown = now_ms();
    int sel = 0, last_pos = 0;
    for (;;) {
        ir_dialog_at(&c, title, text, choice, 2, sel, last_pos);
        panel_present();
        enum key k = key_wait(-1);
        if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) {
            int next = ir_dialog_turn(sel, 2, k == K_DOWN || k == K_RIGHT);
            if (next != sel) {
                int from = last_pos, to = next << 8;
                sel = next;
                if (!test_dir) {
                    for (int step = 1; step <= 6; step++) {
                        int inv = 6 - step;
                        ir_dialog_at(&c, title, text, choice, 2, sel,
                                     to + ((from - to) * inv * inv) / 36);
                        panel_present();
                        usleep(12000);
                    }
                }
                last_pos = to;
            }
        }
        if (k == K_SELECT && (test_dir || now_ms() - shown > 400))
            return sel == 0;
        if (k == K_BACK)
            return 0;
    }
}

/* ---- FM Radio ----
 *
 * The Y2's MT6627 tuner is driven through the kernel's fm sysfs by
 * podium-radio-ctl (fm-state, fm-power, fm-tune, fm-seek, fm-scan, fm-mode,
 * fm-open). The capture PCM ("Y2 FM Capture", card 0 device 2) feeds aplay on
 * the output "Music plays on" chose. The 3.5 mm plug is also the FM antenna,
 * so the radio is offered only while a plug is in.
 *
 * Three modes:
 *   off  no radio; the emulated remote is withdrawn and no row or icon shows
 *   on   the emulated Apple Radio Remote: the iPod software's own Radio screen
 *        drives the tuner
 *   alt  this player: the Classic Radio screen, the guest stops while the radio
 *        plays and starts again when it ends
 */
struct fm_state {
    int available, jack, powered, khz, stereo, dbm;
    char mode[16];
    char capture[64];
    char psn[48];
    char rts[96];
};

/* The RDS file the platform's radio daemon writes, when there is one. */
static void fm_read_rds(struct fm_state *s)
{
    const char *path = getenv("PODIUM_RDS_FILE");
    FILE *f = fopen(path && *path ? path : "/data/podium/accessory/rds", "r");
    char line[160];

    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "psn ", 4) || !strncmp(line, "psn\t", 4))
            snprintf(s->psn, sizeof s->psn, "%.*s", (int)sizeof s->psn - 1, line + 4);
        else if (!strncmp(line, "rt ", 3) || !strncmp(line, "rt\t", 3))
            snprintf(s->rts, sizeof s->rts, "%.*s", (int)sizeof s->rts - 1, line + 3);
    }
    fclose(f);
}

/* Read what the tuner and the jack say now. */
static void fm_read(struct fm_state *s)
{
    char out[512];
    const char *p;

    memset(s, 0, sizeof *s);
    snprintf(s->mode, sizeof s->mode, "off");
    snprintf(s->capture, sizeof s->capture, "plughw:0,2");
    fm_read_rds(s);
    ctl(out, sizeof out, NULL, "fm-state", NULL, NULL);
    s->available = atoi(ctl_field(out, "available", "0")) != 0;
    s->jack = atoi(ctl_field(out, "jack", "0")) != 0;
    s->powered = atoi(ctl_field(out, "powered", "0")) != 0;
    s->khz = atoi(ctl_field(out, "khz", "0"));
    s->dbm = atoi(ctl_field(out, "signal", "0"));
    s->stereo = atoi(ctl_field(out, "stereo", "0")) != 0;
    p = ctl_field(out, "mode", "off");
    if (ctl_field_is(p, "alt") || !strncmp(p, "iridium", 7))
        snprintf(s->mode, sizeof s->mode, "alt");
    else if (ctl_field_is(p, "on") || !strncmp(p, "native", 6))
        snprintf(s->mode, sizeof s->mode, "on");
    p = ctl_field(out, "psn", "");
    if (*p)
        snprintf(s->psn, sizeof s->psn, "%.*s", (int)strcspn(p, "\r\n"), p);
    p = ctl_field(out, "rt", "");
    if (*p)
        snprintf(s->rts, sizeof s->rts, "%.*s", (int)strcspn(p, "\r\n"), p);
    p = ctl_field(out, "capture", "plughw:0,2");
    if (*p)
        snprintf(s->capture, sizeof s->capture, "%.*s", (int)strcspn(p, "\r\n"), p);
}

#define FM_ALT_PROMPT_TEXT \
    "Switch to Alt mode?\n\nMedia playback on your iPod stops and the iPod " \
    "sleeps briefly while you listen to the radio."

/* True when the tuner is already in Alt mode with the antenna jack in.
 * Opening the FM player then needs no "Switch to Alt mode?" question. */
static int fm_state_alt_ready(const struct fm_state *s)
{
    return s->available && s->jack && !strcmp(s->mode, "alt");
}

/* The question before FM radio takes the screen and stops the guest's
 * playback. Returns 1 when the owner agrees, or when Alt mode is already
 * active with the tuner and jack ready (the Y2 Radio extension goes straight
 * to the player). */
static int fm_confirm(void)
{
    struct fm_state s;

    host_keep_awake = 1;
    fm_read(&s);
    if (fm_state_alt_ready(&s))
        return 1;
    return fm_confirm_choice("FM Radio", FM_ALT_PROMPT_TEXT, "Continue", "Back");
}

/* Search for a place by name, then pick one from the matching list as the Wi-Fi
 * chooser does (keyboard, results, "Search Again" to retry). Saves the pick
 * with fm-location. Returns 1 when a place was saved. */
static int fm_location_pick(void)
{
    char query[96] = "";
    int sel = 0;

    for (;;) {
        int how = enter_search_text("Search Location", "Location",
                                    "Type a city or country name", query, sizeof query);
        if (how != 1 || !query[0])
            return 0;
        char out[4096];
        int rc = run_busy("Station Info", "Searching", NULL, "fm-location-search",
                          query, NULL, 1, out, sizeof out);
        if (rc == -2)
            return 0;
        if (rc != 0) {
            const char *why = ctl_error(out);
            result_dialog("Station Info", IR_SYM_ALERT, "Couldn't Search",
                          why ? why : "Check the Wi-Fi connection and try again.");
            continue;
        }
        struct item it[10];
        char values[9][160];
        int n = 0;
        for (char *line = out; *line;
             line += strcspn(line, "\n") + (line[strcspn(line, "\n")] != 0)) {
            char buf[256], *g[4];
            snprintf(buf, sizeof(buf), "%.*s", (int)strcspn(line, "\n"), line);
            if (n >= 8)
                break;
            if (fields(buf, g, 4) < 3 || !g[0][0] || !g[2][0])
                continue;
            int i = add(it, &n, 1, n, g[1], "%s", g[0]);
            if (i < 0)
                break;
            snprintf(values[i], sizeof(values[i]), "%s", g[2]);
        }
        if (!n) {
            result_dialog("Station Info", IR_SYM_ALERT, "No Places Found",
                          "Check the spelling or try a nearby city.");
            continue;
        }
        add(it, &n, 1, -2, NULL, "Search Again");
        for (;;) {
            int k = choose("Choose Location", it, n, &sel);
            if (k < 0)
                return 0;
            if (it[k].tag == -2) {
                sel = 0;
                break;
            }
            if (it[k].tag >= 0 && it[k].tag < n) {
                if (act("Station Info", "Saving", NULL, "fm-location",
                        values[it[k].tag], NULL))
                    return 1;
                /* Save failed: the alert is gone, show the places again. */
            }
        }
    }
}

/* Online RDS station lookup settings: auto (IP geolocation), manual city/country, or off. */
static void fm_location_page(void)
{
    int sel = 0;
    for (;;) {
        char cur[128], note[128];
        struct item it[5];
        int n = 0, k;

        cur[0] = 0;
        ctl(cur, sizeof cur, NULL, "fm-location", NULL, NULL);
        cur[strcspn(cur, "\r\n")] = 0;
        if (!cur[0])
            snprintf(cur, sizeof cur, "auto");
        if (!strcasecmp(cur, "auto"))
            snprintf(note, sizeof note, "Active");
        else
            snprintf(note, sizeof note, "Detect from Internet");
        add(it, &n, 1, 'a', note, "Auto (Internet)");
        add(it, &n, 1, 'm', (!strcasecmp(cur, "auto") || !strcasecmp(cur, "off")) ? "City or country" : cur,
            "Set Location...");
        add(it, &n, 1, 'r', "Look up current station", "Refresh Now");
        add(it, &n, 1, 'o', !strcasecmp(cur, "off") ? "Active" : "Hardware RDS only", "Off");
        k = choose("Radio Settings", it, n, &sel);
        if (k < 0)
            return;
        if (it[k].tag == 'a') {
            act("Station Info", "Saving", NULL, "fm-location", "auto", NULL);
        } else if (it[k].tag == 'o') {
            act("Station Info", "Turning Off", NULL, "fm-location", "off", NULL);
        } else if (it[k].tag == 'r') {
            char out[128];
            ctl(out, sizeof out, NULL, "fm-rds-lookup", NULL, NULL);
            message(IR_SYM_DONE, "Station Info", "Station lookup finished", 1500);
        } else if (it[k].tag == 'm') {
            fm_location_pick();
        }
    }
}

/* Quick Menu > FM Radio: Off / On / Alt mode plus Online Station Info. */
static void fm_mode_page(void)
{
    int sel = -1;
    for (;;) {
        struct fm_state s;
        char loc[128], loc_lbl[64], out[256];
        struct item it[4];
        int n = 0, k;
        const char *want;

        fm_read(&s);
        if (sel < 0)
            sel = !strcmp(s.mode, "alt") ? 2 : !strcmp(s.mode, "on") ? 1 : 0;
        loc[0] = 0;
        ctl(loc, sizeof loc, NULL, "fm-location", NULL, NULL);
        loc[strcspn(loc, "\r\n")] = 0;
        if (!loc[0] || !strcasecmp(loc, "auto"))
            snprintf(loc_lbl, sizeof loc_lbl, "Auto");
        else if (!strcasecmp(loc, "off"))
            snprintf(loc_lbl, sizeof loc_lbl, "Off");
        else
            snprintf(loc_lbl, sizeof loc_lbl, "%.40s", loc);

        add(it, &n, 1, 'o', "No radio", "Off");
        add(it, &n, 1, 'n', "iPod Radio", "On");
        add(it, &n, 1, 'a', "Iridium FM", "Alt");
        add(it, &n, 1, 'l', loc_lbl, "Online Station Info");
        k = choose("FM Radio", it, n, &sel);
        if (k < 0)
            return;
        if (it[k].tag == 'l') {
            fm_location_page();
            continue;
        }
        if (it[k].tag == 'a') {
            /* Already Alt needs no switch question; any other mode does, because
             * the guest stops while the tuner is handed over. */
            if (strcmp(s.mode, "alt") != 0 &&
                !fm_confirm_choice("FM Radio", FM_ALT_PROMPT_TEXT, "Continue", "Back"))
                return;
            out[0] = 0;
            if (ctl(out, sizeof out, NULL, "fm-mode", "alt", NULL) != 0 || ctl_error(out)) {
                message(IR_SYM_ALERT, "FM Radio",
                        ctl_error(out) ? ctl_error(out) : "Could not switch to Alt mode.", 5000);
                return;
            }
            out[0] = 0;
            if (ctl(out, sizeof out, NULL, "fm-open", NULL, NULL) != 0 || ctl_error(out)) {
                message(IR_SYM_ALERT, "FM Radio",
                        ctl_error(out) ? ctl_error(out) : "Could not start FM radio.", 5000);
                return;
            }
            menu_leave = 1;
            return;
        }
        want = it[k].tag == 'n' ? "on" : "off";
        if (!strcmp(s.mode, want))
            return;
        out[0] = 0;
        if (ctl(out, sizeof out, NULL, "fm-mode", want, NULL) != 0 || ctl_error(out)) {
            message(IR_SYM_ALERT, "FM Radio",
                    ctl_error(out) ? ctl_error(out) : "Could not change the FM radio mode.", 5000);
            return;
        }
        if (!strcmp(want, "on"))
            message(IR_SYM_DONE, "FM Radio", "FM Radio is on\n\nOpen Radio in your iPod's menu.", 2500);
        else
            message(IR_SYM_DONE, "FM Radio", "FM Radio is off", 2500);
        return;
    }
}

/* The Y2's own output: the route file, or the jack when it says automatic.
 * Bluetooth routes name their BlueALSA PCM; every local route plays on
 * "default" with the matching pin switch set. */
static void fm_route(char *dev, size_t dev_size, int *force, char *label, size_t label_size,
                     int jack)
{
    char route[256];

    ctl(route, sizeof route, NULL, "route", NULL, NULL);
    route[strcspn(route, "\r\n")] = 0;
    *force = 0;
    if (!strncmp(route, "bluealsa", 8)) {
        snprintf(dev, dev_size, "%.*s", (int)(dev_size ? dev_size - 1 : 0), route);
        snprintf(label, label_size, "Bluetooth");
        return;
    }
    if (!strcmp(route, "speaker"))
        *force = 1;
    else if (!strcmp(route, "headphones"))
        *force = 2;
    if (!*force)
        *force = jack ? 2 : 1;
    snprintf(dev, dev_size, "default");
    snprintf(label, label_size, "%s", *force == 2 ? "Wired headphones" : "Speaker");
}

#define FM_AMIXER "/usr/bin/amixer"
#define FM_ARECORD "/usr/bin/arecord"
#define FM_APLAY "/usr/bin/aplay"

/* Set one card 0 mixer control, waiting for amixer to finish. */
static void fm_amixer(const char *a, const char *b, const char *c)
{
    pid_t pid = fork();
    int st;

    if (pid != 0) {
        if (pid > 0)
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
                ;
        return;
    }
    if (c)
        execl(FM_AMIXER, "amixer", "-q", "-c", "0", "sset", a, b, c, (char *)NULL);
    else
        execl(FM_AMIXER, "amixer", "-q", "-c", "0", "sset", a, b, (char *)NULL);
    _exit(127);
}

/* Set one card 0 mixer control by its raw name (cset). The two pin switches
 * are BOOLEAN controls named "Speaker Switch" and "Headphone Switch"; amixer
 * sset cannot find them on the Y2 card, and changing one fails with EBUSY
 * while a stream is open, so fm_audio_start stops the players first. */
static int fm_amixer_cset(const char *name, const char *value)
{
    pid_t pid = fork();
    int st;
    char sel[64];

    snprintf(sel, sizeof sel, "name=%s", name);
    if (pid != 0) {
        if (pid < 0)
            return -1;
        while (waitpid(pid, &st, 0) < 0)
            if (errno != EINTR)
                return -1;
        return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
    }
    execl(FM_AMIXER, "amixer", "-q", "-c", "0", "cset", sel, value, (char *)NULL);
    _exit(127);
}

/* The output pin fm_mixer last enabled: 1 speaker, 2 headphones. */
static int fm_pin;

/* Set the pin switches the front end uses (podium-emulator hal_poll). The
 * card changes one output pin at a time and refuses a change while a stream
 * still holds the PCM (the guest's sink can take a moment to close after the
 * guest stops), so retry briefly. Returns the pin actually enabled.
 *
 * The Y2 driver (y2-cs43131.c y2_output_put) refuses "Speaker Switch on"
 * with EBUSY while the headphone plug is in, and the plug is the FM antenna,
 * so the local output stays on the wired headphones when Speaker was asked
 * for. Bluetooth routes do not use these pins. */
static int fm_mixer(int force)
{
    if (force == 2) {
        for (int i = 0; i < 10; i++) {
            fm_amixer_cset("Speaker Switch", "off");
            if (fm_amixer_cset("Headphone Switch", "on") == 0)
                break;
            usleep(100000);
        }
        fm_pin = 2;
    } else {
        int ok = 0;

        for (int i = 0; i < 10; i++) {
            fm_amixer_cset("Headphone Switch", "off");
            if (fm_amixer_cset("Speaker Switch", "on") == 0) {
                ok = 1;
                break;
            }
            usleep(100000);
        }
        if (!ok) {
            /* Plug in (the antenna): fall back to the wired headphones. */
            fm_amixer_cset("Speaker Switch", "off");
            fm_amixer_cset("Headphone Switch", "on");
            fm_pin = 2;
        } else {
            fm_pin = 1;
        }
    }
    fm_amixer("HP Output Level", "High", NULL);
    fm_amixer("Master", "0dB", NULL);
    return fm_pin;
}

struct fm_audio {
    pid_t cap, play;
    char dev[160];
    int force;
};

/* SIGTERM from the front end or a closing terminal must stop the FM capture
 * and playback children and power the tuner down, not orphan them and leave
 * the radio audible over the output. */
static volatile sig_atomic_t fm_quit;
static void fm_signal_quit(int signal_number)
{
    (void)signal_number;
    fm_quit = 1;
}

static void fm_audio_stop(struct fm_audio *a)
{
    if (a->cap > 0)
        kill(a->cap, SIGTERM);
    if (a->play > 0)
        kill(a->play, SIGTERM);
    for (int i = 0; i < 10 && (a->cap > 0 || a->play > 0); i++) {
        if (a->cap > 0 && waitpid(a->cap, NULL, WNOHANG) == a->cap)
            a->cap = 0;
        if (a->play > 0 && waitpid(a->play, NULL, WNOHANG) == a->play)
            a->play = 0;
        if (a->cap > 0 || a->play > 0)
            usleep(30000);
    }
    if (a->cap > 0) {
        kill(a->cap, SIGKILL);
        waitpid(a->cap, NULL, 0);
        a->cap = 0;
    }
    if (a->play > 0) {
        kill(a->play, SIGKILL);
        waitpid(a->play, NULL, 0);
        a->play = 0;
    }
}

/* Capture the tuner and play it on outdev. Returns 0 when both children run. */
static int fm_audio_start(struct fm_audio *a, const char *capdev, const char *outdev,
                          int force, int mixer)
{
    int pfd[2];

    fm_audio_stop(a);
    if (mixer)
        fm_mixer(force);
    if (pipe(pfd) < 0)
        return -1;
    a->cap = fork();
    if (a->cap == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        signal(SIGPIPE, SIG_DFL);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execl(FM_ARECORD, "arecord", "-q", "-t", "raw", "-f", "S16_LE", "-r", "48000",
              "-c", "2", "-D", capdev, (char *)NULL);
        _exit(127);
    }
    a->play = fork();
    if (a->play == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        signal(SIGPIPE, SIG_DFL);
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execl(FM_APLAY, "aplay", "-q", "-t", "raw", "-f", "S16_LE", "-r", "48000",
              "-c", "2", "-D", outdev, (char *)NULL);
        _exit(127);
    }
    close(pfd[0]);
    close(pfd[1]);
    if (a->cap <= 0 || a->play <= 0) {
        fm_audio_stop(a);
        return -1;
    }
    snprintf(a->dev, sizeof a->dev, "%s", outdev);
    a->force = force;
    return 0;
}

/* 1 while both the capture and the playback child still run. */
static int fm_audio_alive(struct fm_audio *a)
{
    if (a->cap > 0 && waitpid(a->cap, NULL, WNOHANG) == a->cap)
        a->cap = 0;
    if (a->play > 0 && waitpid(a->play, NULL, WNOHANG) == a->play)
        a->play = 0;
    return a->cap > 0 && a->play > 0;
}

/* The station list from fm-scan/fm-stations: lines of "khz<TAB>dbm". */
static int fm_pick_strongest(const char *list)
{
    char buf[4096];
    int best = 0, best_dbm = -1000;

    snprintf(buf, sizeof buf, "%s", list);
    for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
        char *f[2] = { "", "" };
        int k, dbm;
        if (fields(line, f, 2) < 1)
            continue;
        k = atoi(f[0]);
        dbm = f[1][0] ? atoi(f[1]) : -100;
        if (k >= 87500 && k <= 108000 && (best == 0 || dbm > best_dbm)) {
            best = k;
            best_dbm = dbm;
        }
    }
    return best;
}

/* Scan the band and pick the strongest station; returns 1 on success. */
static int fm_scan_band(int *strongest)
{
    char out[4096];
    int rc = ctl_run(out, sizeof out, NULL, "fm-scan", "100", NULL, 0);

    if (strongest)
        *strongest = fm_pick_strongest(out);
    return rc == 0 ? 1 : 0;
}

/* Tune the tuner and remember the frequency. Returns 1 on success. */
static int fm_tune_khz(int khz, int *now_khz)
{
    char out[128], buf[16];

    snprintf(buf, sizeof buf, "%d", khz);
    if (ctl(out, sizeof out, NULL, "fm-tune", buf, NULL) != 0) {
        message(IR_SYM_ALERT, "FM Radio",
                ctl_error(out) ? ctl_error(out) : "Could not tune to that station.", 2500);
        return 0;
    }
    if (now_khz) {
        int k = atoi(ctl_field(out, "khz", buf));
        *now_khz = (k >= 87500 && k <= 108000) ? k : khz;
    }
    return 1;
}

/* ---- Classic Radio screen art (OSOS 2.0.5, see iridium-fm-art.h) ----
 *
 * The Alt-mode player is a 1:1 redraw of Apple's OSOS 2.0.5 Radio screen from
 * the extracted bitmaps at their exact 320x240 coordinates, with the shipped
 * screen's layouts, animations and button map:
 *
 *   Default (Radio_Screen_Default 0x0dad0abf): status bar centred title (the
 *     RDS station name, or "Radio" without one), antenna or pause glyph,
 *     battery; the big white frequency digits with their reflection and MHz;
 *     the bottom strip with the RadioText centred, empty without RDS.
 *   Tuning (Radio_Screen_Tuning_Default/Japan 0x0dad0ac0/c1): the bottom strip
 *     is the 88..108 scale (Radio_Ticks_Image) with the saved favorite
 *     stations (Radio_Preset_Image) and the 2x36 yellow dial
 *     (Radio_Current_Image); the 7 scanning frames blink at (50,30) while a
 *     seek runs. Center toggles the dial; it also returns to Default.
 *   Volume (Radio_Screen_Volume 0x0dad0ac2): temporary overlay shown while the
 *     wheel moves the volume: the speaker icons (System_Overlay_VolumeLeft /
 *     Right) and the 182x7 progress bar (NowPlaying_ProgressBar/Fill pieces).
 *
 * Buttons (SEVT 0x0dad0abf/0x0dad0ac0/0x0dad0ac2): wheel = volume in Default
 * (opening the Volume layout), +100 kHz in Tuning; Next/Prev tap = next or
 * previous favorite (TuneToNextPreset/Previous), held = seek up/down
 * (SeekUpWithTimer/SeekDownWithTimer), with the scanning glyph; Center tap =
 * HandleTuning (toggle the dial), Center hold in Tuning = TogglePreset (mark
 * or unmark the current station as a favorite); Play/Pause = TogglePlayPause,
 * radio standby (pause glyph, tuner off, same station on wake); Menu exits. */

enum fm_layout { FM_LAY_DEFAULT, FM_LAY_TUNING, FM_LAY_VOLUME };

#define FM_VOLUME_STEP   8      /* wheel detent, of 256 (32 steps) */
#define FM_VOLUME_DEFAULT 176   /* about -3.3 dB until the listener moves it */
#define FM_TUNING_MS     3000   /* the tuning dial returns to Default */
#define FM_VOLUME_MS     1500   /* the volume overlay returns to Default */
#define FM_SCAN_MS       100    /* one scanning frame (7 frames) */
#define FM_SEEK_MS       1200   /* the scanning glyph stays after a seek */
#define FM_PRESET_MAX    16

static void fm_art_mask(int x0, int y0, int w, int h, int stride, const uint8_t *mask, uint32_t rgb)
{
    for (int y = 0; y < h; y++) {
        const uint8_t *row = mask + (size_t)y * stride;
        for (int x = 0; x < w; x++)
            if (row[x])
                blend(x0 + x, y0 + y, rgb, row[x]);
    }
}

static void fm_art_rgba(int x0, int y0, int w, int h, const uint16_t *px, const uint8_t *alpha)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            if (alpha[i])
                blend(x0 + x, y0 + y, ir_osos_rgb565(px[i]), alpha[i]);
        }
}

/* First clip_w columns of a w-wide RGBA bitmap at (x0, y0). */
static void fm_art_rgba_clip(int x0, int y0, int w, int clip_w, int h, const uint16_t *px,
                             const uint8_t *alpha)
{
    if (clip_w > w)
        clip_w = w;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < clip_w; x++) {
            int i = y * w + x;
            if (alpha[i])
                blend(x0 + x, y0 + y, ir_osos_rgb565(px[i]), alpha[i]);
        }
}

/* tile_w-wide RGBA strip tiled across count columns at (x0, y0). */
static void fm_art_tile(int x0, int y0, int tile_w, int count, int h, const uint16_t *px,
                        const uint8_t *alpha)
{
    for (int x = 0; x < count; x++) {
        int sx = x % tile_w;
        for (int y = 0; y < h; y++) {
            int i = y * tile_w + sx;
            if (alpha[i])
                blend(x0 + x, y0 + y, ir_osos_rgb565(px[i]), alpha[i]);
        }
    }
}

/* One-decimal MHz text, as the OSOS Radio screen labels its band. */
static int fm_art_format_khz(int khz, char *out, size_t size)
{
    if (khz < 87500 || khz > 108000)
        return 0;
    int tenths = (khz + 50) / 100;
    snprintf(out, size, "%d.%d", tenths / 10, tenths % 10);
    return 1;
}

static void fm_art_frequency(int khz)
{
    char freq[16];
    int ids[8], ws[8], n = 0, total = 0;

    if (!fm_art_format_khz(khz, freq, sizeof freq))
        return;
    for (const char *p = freq; *p; p++) {
        int id = *p == '.' ? 10 : (*p >= '0' && *p <= '9' ? *p - '0' : -1);
        if (id < 0 || n >= 8)
            continue;
        ids[n] = id;
        ws[n] = IR_FM_DIGIT_W[id];
        total += ws[n];
        n++;
    }
    int x = (IR_FM_SCREEN_W - (total + 2 + IR_FM_MHZ_W)) / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *mask = IR_FM_DIGIT_A + (size_t)ids[i] * IR_FM_DIGIT_H * IR_FM_DIGIT_STRIDE;
        fm_art_mask(x, IR_FM_DIGITS_Y, ws[i], IR_FM_DIGIT_H, IR_FM_DIGIT_STRIDE, mask, 0xFFFFFFu);
        x += ws[i];
    }
    /* Solid digit baseline is row 52, solid MHz baseline is row 21 (52 - 21 = 31). */
    fm_art_mask(x + 2, IR_FM_DIGITS_Y + 31, IR_FM_MHZ_W, IR_FM_MHZ_H, IR_FM_MHZ_W, IR_FM_MHZ_A, 0xFFFFFFu);
}

/* The ticks image spans 88.0 MHz at x=20 to 108.0 MHz at x=300 (14 px/MHz). */
static int fm_art_scale_x(int khz)
{
    int x = 20 + (khz - 88000) * 14 / 1000;
    if (x < 0)
        x = 0;
    if (x > IR_FM_SCREEN_W - IR_FM_DIAL_W)
        x = IR_FM_SCREEN_W - IR_FM_DIAL_W;
    return x;
}

static void fm_art_bottom(void)
{
    fm_art_rgba(0, IR_FM_BOTTOM_BAR_Y, IR_FM_BOTTOM_BAR_W, IR_FM_BOTTOM_BAR_H,
                IR_FM_BOTTOM_BAR, IR_FM_BOTTOM_BAR_A);
    fm_art_tile(0, IR_FM_BOTTOM_Y, IR_FM_BOTTOM_BG_W, IR_FM_SCREEN_W, IR_FM_BOTTOM_H,
                IR_FM_BOTTOM_BG, IR_FM_BOTTOM_BG_A);
}

/* Truncate with "..." to max_w pixels in font f. */
static void fm_fit_text(const struct ui_font *f, const char *in, int max_w, char *out, size_t size)
{
    snprintf(out, size, "%s", in);
    if (text_width(f, out) <= max_w)
        return;
    int n = (int)strlen(out);
    while (n > 0) {
        out[--n] = 0;
        char tmp[200];
        snprintf(tmp, sizeof tmp, "%.180s...", out);
        if (text_width(f, tmp) <= max_w) {
            snprintf(out, size, "%s", tmp);
            return;
        }
    }
}

/* The text Apple's Radio screen shows: the status bar title is the RDS
 * station name (Program Service) when there is one, else "Radio"; the bottom
 * strip is the RadioText and stays empty without RDS. The frequency appears
 * only in the big digits and on the tuning dial. */
static void fm_station_line(const struct fm_state *s, int title, char *out, size_t size)
{
    if (title)
        snprintf(out, size, "%s", s->psn[0] ? s->psn : IR_FM_TITLE_STRING);
    else
        snprintf(out, size, "%s", s->rts);
}

static void fm_art_centred(const struct ui_font *f, int baseline, const char *text, int max_w)
{
    char buf[200];
    fm_fit_text(f, text, max_w, buf, sizeof buf);
    int w = text_width(f, buf);
    text_f(f, IR_FM_SCREEN_W / 2 - w / 2, baseline, buf, 0xFFFFFFu, max_w);
}

/* The temporary Volume layout's 182x7 bar: dark track and white fill. */
static void fm_art_volume_bar(int level)
{
    const int X = IR_FM_VOLUME_X, Y = IR_FM_VOLUME_Y, W = IR_FM_VOLUME_W, H = IR_FM_VOLUME_H;
    const int le = IR_FM_PB_TRACK_L_W, re = IR_FM_PB_TRACK_R_W, gw = IR_FM_PB_TRACK_G_W;
    const int fle = IR_FM_PB_FILL_L_W, fre = IR_FM_PB_FILL_R_W, fgw = IR_FM_PB_FILL_G_W;
    int fw;

    if (level < 0)
        level = 0;
    if (level > 256)
        level = 256;
    fm_art_rgba(X, Y, le, H, IR_FM_PB_TRACK_L, IR_FM_PB_TRACK_L_A);
    if (W > le + re)
        fm_art_tile(X + le, Y, gw, W - le - re, H, IR_FM_PB_TRACK_G, IR_FM_PB_TRACK_G_A);
    fm_art_rgba(X + W - re, Y, re, H, IR_FM_PB_TRACK_R, IR_FM_PB_TRACK_R_A);

    fw = level * W / 256;
    if (fw <= 0)
        return;
    if (fw <= fle) {
        fm_art_rgba_clip(X, Y, fle, fw, H, IR_FM_PB_FILL_L, IR_FM_PB_FILL_L_A);
    } else if (fw <= fle + fre) {
        fm_art_rgba(X, Y, fle, H, IR_FM_PB_FILL_L, IR_FM_PB_FILL_L_A);
        fm_art_rgba_clip(X + fw - fre, Y, fre, fw - fle, H, IR_FM_PB_FILL_R, IR_FM_PB_FILL_R_A);
    } else {
        fm_art_rgba(X, Y, fle, H, IR_FM_PB_FILL_L, IR_FM_PB_FILL_L_A);
        fm_art_tile(X + fle, Y, fgw, fw - fle - fre, H, IR_FM_PB_FILL_G, IR_FM_PB_FILL_G_A);
        fm_art_rgba(X + fw - fre, Y, fre, H, IR_FM_PB_FILL_R, IR_FM_PB_FILL_R_A);
    }
}

/* Saved favorite stations (the Radio screen's presets). */
static const char *fm_presets_path(void)
{
    const char *p = getenv("PODIUM_FM_PRESETS_FILE");
    if (p && *p)
        return p;
    return "/data/podium/accessory/fm-presets";
}

static int fm_presets_load(int *out, int max)
{
    char path[512], line[64];
    const char *env = getenv("PODIUM_FM_PRESETS_FILE");
    int n = 0;
    FILE *f;

    if (!env || !*env) {
        if (!test_dir)
            snprintf(path, sizeof path, "%s", fm_presets_path());
        else
            snprintf(path, sizeof path, "%s/fm-presets", test_dir);
    } else {
        snprintf(path, sizeof path, "%s", env);
    }
    f = fopen(path, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f) && n < max) {
        int k = atoi(line);
        if (k >= 87500 && k <= 108000) {
            int dup = 0;
            for (int i = 0; i < n; i++)
                if (out[i] == k)
                    dup = 1;
            if (!dup)
                out[n++] = k;
        }
    }
    fclose(f);
    for (int i = 1; i < n; i++) {          /* sorted ascending */
        int v = out[i], j = i - 1;
        while (j >= 0 && out[j] > v) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = v;
    }
    return n;
}

static void fm_presets_save(const int *in, int n)
{
    char path[512], tmp[520];
    const char *env = getenv("PODIUM_FM_PRESETS_FILE");
    FILE *f;

    if (!env || !*env) {
        if (!test_dir)
            snprintf(path, sizeof path, "%s", fm_presets_path());
        else
            snprintf(path, sizeof path, "%s/fm-presets", test_dir);
    } else {
        snprintf(path, sizeof path, "%s", env);
    }
    snprintf(tmp, sizeof tmp, "%s.new", path);
    f = fopen(tmp, "w");
    if (!f)
        return;
    for (int i = 0; i < n; i++)
        fprintf(f, "%d\n", in[i]);
    if (fclose(f) == 0)
        rename(tmp, path);
    else
        remove(tmp);
}

static int fm_presets_toggle(int *list, int *n, int khz)
{
    if (khz < 87500 || khz > 108000)
        return 0;
    for (int i = 0; i < *n; i++) {
        if (list[i] == khz) {              /* remove */
            for (int j = i + 1; j < *n; j++)
                list[j - 1] = list[j];
            (*n)--;
            fm_presets_save(list, *n);
            return 1;
        }
    }
    if (*n >= FM_PRESET_MAX)
        return 0;
    list[(*n)++] = khz;
    fm_presets_save(list, *n);
    return 1;
}

/* The next (dir=+1) or previous (dir=-1) favorite from khz, wrapping once.
 * Returns 0 when there is none. */
static int fm_presets_neighbour(const int *list, int n, int khz, int dir)
{
    int best = 0;
    if (n <= 0)
        return 0;
    if (dir > 0) {
        for (int i = 0; i < n; i++)
            if (list[i] > khz && (!best || list[i] < best))
                best = list[i];
        if (!best)
            best = list[0];                /* wrap to the lowest */
    } else {
        for (int i = 0; i < n; i++)
            if (list[i] < khz && list[i] > best)
                best = list[i];
        if (!best)
            best = list[n - 1];            /* wrap to the highest */
    }
    return best == khz ? 0 : best;
}

/* Volume: 0..256 like the OSOS mixer, mapped to -20*log10(level/256) dB of
 * attenuation on the card's Master control (muted below -57 dB). */
static int fm_volume_path(char *path, size_t size)
{
    const char *env = getenv("PODIUM_FM_VOLUME_FILE");
    if (env && *env) {
        snprintf(path, size, "%s", env);
        return 1;
    }
    if (test_dir) {
        snprintf(path, size, "%s/fm-volume", test_dir);
        return 1;
    }
    snprintf(path, size, "%s", "/data/podium/accessory/fm-volume");
    return 1;
}

static int fm_volume_load(void)
{
    char path[512], buf[32];
    FILE *f;

    if (!fm_volume_path(path, sizeof path))
        return FM_VOLUME_DEFAULT;
    f = fopen(path, "r");
    if (!f)
        return FM_VOLUME_DEFAULT;
    if (!fgets(buf, sizeof buf, f)) {
        fclose(f);
        return FM_VOLUME_DEFAULT;
    }
    fclose(f);
    int v = atoi(buf);
    if (v < 0 || v > 256)
        v = FM_VOLUME_DEFAULT;
    return v;
}

static void fm_volume_save(int level)
{
    char path[512], tmp[520];
    FILE *f;

    if (!fm_volume_path(path, sizeof path))
        return;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "%d\n", level);
    if (fclose(f) == 0)
        rename(tmp, path);
    else
        remove(tmp);
}

static void fm_volume_apply(int level, int mixer)
{
    char val[24];

    if (!mixer)
        return;
#if !FM_HAVE_ALSA_CAPTURE
    {
        char out[128];
        snprintf(val, sizeof val, "%d", level);
        ctl(out, sizeof out, NULL, "fm-volume", val, NULL);
        return;
    }
#endif
    if (level <= 0)
        snprintf(val, sizeof val, "mute");
    else {
        double db = 20.0 * log10((double)level / 256.0);
        if (db <= -57.0)
            snprintf(val, sizeof val, "mute");
        else if (db >= -0.05)
            snprintf(val, sizeof val, "0dB");
        else
            snprintf(val, sizeof val, "%.2fdB", db);
    }
    fm_amixer("Master", val, NULL);
}

/* Preset dots and their frequency labels on the tuning scale. */
static void fm_art_presets(const int *presets, int npresets)
{
    for (int i = 0; i < npresets; i++) {
        char label[16];
        if (!fm_art_format_khz(presets[i], label, sizeof label))
            continue;
        int px = fm_art_scale_x(presets[i]);
        int ix = px - IR_FM_PRESET_W / 2, iy = IR_FM_TICKS_Y + 14;
        if (ix < 0) ix = 0;
        if (ix > IR_FM_SCREEN_W - IR_FM_PRESET_W) ix = IR_FM_SCREEN_W - IR_FM_PRESET_W;
        fm_art_rgba(ix, iy, IR_FM_PRESET_W, IR_FM_PRESET_H, IR_FM_PRESET, IR_FM_PRESET_A);
        int tw = text_width(&UI_SMALL, label);
        int tx = px - tw / 2;
        if (tx < 0) tx = 0;
        if (tx > IR_FM_SCREEN_W - tw) tx = IR_FM_SCREEN_W - tw;
        text_f(&UI_SMALL, tx, IR_FM_TICKS_Y + 10, label, 0xFFFFFFu, IR_FM_SCREEN_W);
    }
}

static void fm_draw(const struct fm_state *s, int khz, int layout, int playing, int volume,
                    int scan_frame, const int *presets, int npresets)
{
    char line[200];

    for (int y = 0; y < IR_FM_SCREEN_H && y < panel.height; y++)
        for (int x = 0; x < IR_FM_SCREEN_W && x < panel.width; x++)
            panel.back[(size_t)y * panel.width + x] = ir_osos_rgb565(IR_FM_BG[y * IR_FM_SCREEN_W + x]);
    fm_art_rgba(0, 0, IR_FM_STATUS_W, IR_FM_STATUS_H, IR_FM_STATUS, IR_FM_STATUS_A);

    /* Status bar: centred station title, antenna (playing) or pause glyph,
     * and the OSOS battery gauge at the right edge. */
    fm_station_line(s, 1, line, sizeof line);
    fm_art_centred(&UI_TITLE, 16, line, IR_FM_SCREEN_W - 2 * 64);
    if (playing)
        /* The status bar draws the antenna glyph white, not the blue of the
         * Radio_Signal_Indicator_Light_Image pixels. */
        fm_art_mask(IR_FM_STATUS_SIGNAL_X, IR_FM_STATUS_SIGNAL_Y,
                    IR_FM_SIGNAL_LIGHT_W, IR_FM_SIGNAL_LIGHT_H, IR_FM_SIGNAL_LIGHT_W,
                    IR_FM_SIGNAL_LIGHT_A, 0xFFFFFFu);
    else
        fm_art_mask(IR_FM_PAUSE_X, IR_FM_PAUSE_Y, IR_FM_PAUSE_W, IR_FM_PAUSE_H, IR_FM_PAUSE_W,
                    IR_FM_PAUSE_A, 0xFFFFFFu);
    {
        int pct, mark, n = IR_OSOS_BATT_W * IR_OSOS_BATT_H;
        ir_osos_battery_state(&pct, &mark);
        int level = pct < 0 ? 18 : pct * 22 / 100;
        level = level < 0 ? 0 : level > 22 ? 22 : level;
        /* Monochrome white-outline battery (StatusBarBlack_Battery_Image) on NowPlaying_StatusBar_Image. */
        fm_art_rgba(IR_FM_SCREEN_W - 31, 5, IR_OSOS_BATT_W, IR_OSOS_BATT_H,
                    IR_SKY_BATT + level * n, IR_SKY_BATT_A + level * n);
        if (mark != IR_BATT_NONE)
            fm_art_rgba(IR_FM_SCREEN_W - 31, 5, IR_OSOS_BATT_W, IR_OSOS_BATT_H,
                        IR_SKY_BATT + (mark == IR_BATT_PLUG ? 23 : 24) * n,
                        IR_SKY_BATT_A + (mark == IR_BATT_PLUG ? 23 : 24) * n);
    }

    fm_art_bottom();
    fm_art_frequency(khz);

    if (scan_frame >= 0) {
        const int n = IR_FM_SCAN_W * IR_FM_SCAN_H;
        fm_art_rgba(IR_FM_SCAN_X, IR_FM_SCAN_Y, IR_FM_SCAN_W, IR_FM_SCAN_H,
                    IR_FM_SCAN + (scan_frame % IR_FM_SCAN_FRAMES) * n,
                    IR_FM_SCAN_A + (scan_frame % IR_FM_SCAN_FRAMES) * n);
    }

    if (layout == FM_LAY_TUNING) {
        fm_art_mask(0, IR_FM_TICKS_Y, IR_FM_TICKS_W, IR_FM_TICKS_H, IR_FM_TICKS_W,
                    IR_FM_TICKS_A, IR_FM_TICKS_RGB);
        fm_art_presets(presets, npresets);
        if (khz >= 87500 && khz <= 108000)
            fm_art_rgba(fm_art_scale_x(khz), IR_FM_DIAL_Y, IR_FM_CURRENT_W, IR_FM_CURRENT_H,
                        IR_FM_CURRENT, IR_FM_CURRENT_A);
    } else if (layout == FM_LAY_VOLUME) {
        fm_art_volume_bar(volume);
        fm_art_rgba(IR_FM_VOL_LEFT_X, IR_FM_VOL_LEFT_Y, IR_FM_VOL_LEFT_W, IR_FM_VOL_LEFT_H,
                    IR_FM_VOL_LEFT, IR_FM_VOL_LEFT_A);
        fm_art_rgba(IR_FM_VOL_RIGHT_X, IR_FM_VOL_RIGHT_Y, IR_FM_VOL_RIGHT_W, IR_FM_VOL_RIGHT_H,
                    IR_FM_VOL_RIGHT, IR_FM_VOL_RIGHT_A);
    } else {
        /* Default layout: RadioText centred in the bottom strip; blank
         * without RDS (the frequency is never repeated here). */
        fm_station_line(s, 0, line, sizeof line);
        if (line[0])
            fm_art_centred(&UI_ROW, 226, line, IR_FM_SCREEN_W - 24);
    }
}

/* Is the key still down? Used for the Center and Next/Prev long presses. */
static int fm_key_held(int code)
{
    for (int i = 0; i < input_count; i++) {
        unsigned char keys[KEY_MAX / 8 + 1] = {0};
        if (ioctl(input_fd[i], EVIOCGKEY(sizeof keys), keys) >= 0 &&
            ((keys[code / 8] >> (code % 8)) & 1))
            return 1;
    }
    return 0;
}

/* Convert a just-pressed Center/Next/Prev into its long-press key when the
 * button stays down for IR_ENTRY_HOLD. */
static enum key fm_long_press(enum key k)
{
    int code;
    enum key held_key;

    if (test_dir)
        return k;
    if (k == K_SELECT) {
        held_key = K_CONTEXT;
        code = KEY_ENTER;
    } else if (k == K_RIGHT) {
        held_key = K_HOLD_NEXT;
        code = fm_key_held(KEY_RIGHT) ? KEY_RIGHT : KEY_NEXTSONG;
    } else if (k == K_LEFT) {
        held_key = K_HOLD_PREV;
        code = fm_key_held(KEY_LEFT) ? KEY_LEFT : KEY_PREVIOUSSONG;
    } else {
        return k;
    }
    long long since = now_ms();
    while (fm_key_held(code)) {
        if (now_ms() - since >= IR_ENTRY_HOLD)
            return held_key;
        host_tick();
        usleep(20000);
    }
    return k;
}

/* Rockbox guests have no light/dark theme of their own: the Classic Radio
 * screen uses the standard light Iridium theme and accent while one runs. */
static void fm_apply_guest_theme(void)
{
    char out[128];
    const char *guest;

    out[0] = 0;
    ctl(out, sizeof out, NULL, "present", NULL, NULL);
    guest = strchr(out, '\t');
    if (guest && !strncmp(guest + 1, "rockbox", 7)) {
        setenv("IRIDIUM_THEME", "light", 1);
        iridium_theme_invalidate();
    }
}

/* The Iridium FM player (--fm). A redraw of the OSOS 2.0.5 Radio screen:
 * powers the tuner, captures it, plays it on the chosen output, and returns
 * after the owner confirms stopping it. */
static void fm_player(void)
{
    struct fm_state s;
    struct fm_audio a;
    const char *secs_env = getenv("PODIUM_FM_SECONDS");
    const char *start_env = getenv("PODIUM_FM_START_KHZ");
    long long end_ms = secs_env && atoi(secs_env) > 0
        ? now_ms() + (long long)atoi(secs_env) * 1000 : 0;
    int khz, last_khz = -1, last_draw = 0, last_layout = -1, last_scan = -1;
    int last_playing = -1, last_volume = -1;
    int layout = FM_LAY_DEFAULT;
    long long layout_until = 0;
    long long seek_until = 0;
    int playing = 1;
    int volume = FM_VOLUME_DEFAULT;
    int presets[FM_PRESET_MAX], npresets;
    char out_label[32] = "";
    int mixer = !test_dir;

    host_keep_awake = 1;
    memset(&s, 0, sizeof s);
    memset(&a, 0, sizeof a);
    fm_quit = 0;
    signal(SIGTERM, fm_signal_quit);
    signal(SIGINT, fm_signal_quit);
    signal(SIGHUP, fm_signal_quit);
    fm_apply_guest_theme();
    fm_read(&s);
    if (!s.available) {
        message(IR_SYM_ALERT, "FM Radio", "No FM tuner was found on this player.", 6000);
        return;
    }
    if (!s.jack) {
        message(IR_SYM_ALERT, "FM Radio",
                "Plug in headphones\n\nThe headphone cable is also the FM antenna.", 6000);
        return;
    }
    {
        char out[256];
        out[0] = 0;
        if (ctl(out, sizeof out, NULL, "fm-power", "on", NULL) != 0 || ctl_error(out)) {
            message(IR_SYM_ALERT, "FM Radio",
                    ctl_error(out) ? ctl_error(out) : "Could not start the radio.", 5000);
            return;
        }
    }
    /* The tuner needs a moment after power=1 before it accepts a frequency. */
    if (FM_HAVE_ALSA_CAPTURE && !test_dir)
        usleep(800000);
    fm_read(&s);
    khz = s.khz;
    if (start_env && atoi(start_env) >= 87500 && atoi(start_env) <= 108000)
        khz = atoi(start_env);
    {
        char stations[4096];
        stations[0] = 0;
        ctl(stations, sizeof stations, NULL, "fm-stations", NULL, NULL);
        if (!strpbrk(stations, "0123456789")) {
            int strongest = 0;
            busy_message("FM Radio", "Scanning Stations", 0);
            if (fm_scan_band(&strongest) && !start_env)
                khz = strongest;
        } else if (khz < 87500 || khz > 108000) {
            khz = fm_pick_strongest(stations);
        }
    }
    if (khz < 87500 || khz > 108000)
        khz = 95100;
    if (start_env || khz != s.khz)
        fm_tune_khz(khz, &khz);
    fm_read(&s);
    volume = fm_volume_load();
#if !FM_HAVE_ALSA_CAPTURE
    fm_volume_apply(volume, mixer);
#endif
    npresets = fm_presets_load(presets, FM_PRESET_MAX);
    if (npresets == 0) {
        /* The stock World tuning layout starts with its two factory presets. */
        presets[0] = 88500;
        presets[1] = 106400;
        npresets = 2;
    }

    for (;;) {
        char dev[160];
        int force;
        long long now = now_ms();

        fm_read(&s);
        if (!s.jack) {
            message(IR_SYM_ALERT, "FM Radio",
                    "Headphones were unplugged\n\nPlug them in to hear the radio. "
                    "The cable is the antenna.", 5000);
            break;
        }
        if (playing && !s.powered) {     /* the tuner powered down: bring it back once */
            char tmp[128];
            ctl(tmp, sizeof tmp, NULL, "fm-power", "on", NULL);
            fm_read(&s);
        }
        if (playing) {
            if (FM_HAVE_ALSA_CAPTURE) {
                fm_route(dev, sizeof dev, &force, out_label, sizeof out_label, s.jack);
                if (!test_dir &&
                    (!fm_audio_alive(&a) || strcmp(a.dev, dev) || a.force != force)) {
                    if (fm_audio_start(&a, s.capture, dev, force, mixer) == 0) {
                        /* fm_mixer reset Master to 0 dB: put the listener's level back. */
                        fm_volume_apply(volume, mixer);
                        last_volume = volume;
                    }
                }
                if (force == 1 && fm_pin == 2)
                    snprintf(out_label, sizeof out_label, "Wired headphones");
            } else {
                snprintf(out_label, sizeof out_label, "Wired headphones");
            }
        }
        host_keep_awake = playing ? 1 : 0;

        /* Timed layouts return to the Default listening layout. */
        if (layout != FM_LAY_DEFAULT && layout_until && now >= layout_until) {
            layout = FM_LAY_DEFAULT;
            layout_until = 0;
        }
        if (seek_until && now >= seek_until)
            seek_until = 0;
        int scan_frame = -1;
        if (seek_until) {
            long long started = seek_until - FM_SEEK_MS;
            int frame = (int)(((now - started) / FM_SCAN_MS) % IR_FM_SCAN_FRAMES);
            if (frame < 0)
                frame = 0;
            scan_frame = frame;
        }

        int frame_interval = scan_frame >= 0 ? FM_SCAN_MS : 250;
        if (khz != last_khz || layout != last_layout || playing != last_playing ||
            volume != last_volume || scan_frame != last_scan || now - last_draw >= frame_interval) {
            fm_draw(&s, khz, layout, playing, volume, scan_frame, presets, npresets);
            panel_present();
            last_khz = khz;
            last_layout = layout;
            last_playing = playing;
            last_volume = volume;
            last_scan = scan_frame;
            last_draw = now;
        }
        if (fm_quit || (end_ms && now_ms() >= end_ms))
            break;

        enum key k = key_wait(test_dir ? -1 : (scan_frame >= 0 ? FM_SCAN_MS : 250));
        if (fm_quit)
            break;
        if (k == K_NONE)
            continue;
        if (k == K_TIMEOUT) {
            /* Scripted 'w': let the timed layout expire as it would by itself. */
            if (test_dir && layout != FM_LAY_DEFAULT) {
                layout = FM_LAY_DEFAULT;
                layout_until = 0;
            }
            continue;
        }
        last_draw = 0;
        k = fm_long_press(k);

        if (k == K_UP || k == K_DOWN) {
            if (layout == FM_LAY_TUNING) {
                int nk = khz + (k == K_DOWN ? 100 : -100);
                if (nk < 87500)
                    nk = 87500;
                if (nk > 108000)
                    nk = 108000;
                if (nk != khz && fm_tune_khz(nk, &khz)) {
                    fm_read(&s);
                    layout_until = now_ms() + FM_TUNING_MS;
                }
            } else {
                int nv = volume + (k == K_DOWN ? FM_VOLUME_STEP : -FM_VOLUME_STEP);
                if (nv < 0)
                    nv = 0;
                if (nv > 256)
                    nv = 256;
                if (nv != volume) {
                    volume = nv;
                    fm_volume_apply(volume, mixer);
                    fm_volume_save(volume);
                }
                layout = FM_LAY_VOLUME;
                layout_until = now_ms() + FM_VOLUME_MS;
            }
        } else if (k == K_SELECT) {
            if (layout == FM_LAY_TUNING) {
                layout = FM_LAY_DEFAULT;
                layout_until = 0;
            } else {
                layout = FM_LAY_TUNING;
                layout_until = now_ms() + FM_TUNING_MS;
            }
        } else if (k == K_CONTEXT) {
            if (layout == FM_LAY_TUNING && fm_presets_toggle(presets, &npresets, khz))
                layout_until = now_ms() + FM_TUNING_MS;
        } else if (k == K_RIGHT || k == K_LEFT) {
            int nk = fm_presets_neighbour(presets, npresets, khz, k == K_RIGHT ? 1 : -1);
            if (nk && fm_tune_khz(nk, &khz)) {
                fm_read(&s);
                if (layout == FM_LAY_TUNING)
                    layout_until = now_ms() + FM_TUNING_MS;
            }
        } else if (k == K_HOLD_NEXT || k == K_HOLD_PREV) {
            char out[256];
            if (ctl(out, sizeof out, NULL, "fm-seek", k == K_HOLD_NEXT ? "up" : "down", NULL) == 0) {
                int nk = atoi(ctl_field(out, "khz", "0"));
                if (nk >= 87500 && nk <= 108000)
                    khz = nk;
                fm_read(&s);
                seek_until = now_ms() + FM_SEEK_MS;
                if (layout == FM_LAY_TUNING)
                    layout_until = now_ms() + FM_TUNING_MS;
            } else {
                message(IR_SYM_ALERT, "FM Radio",
                        ctl_error(out) ? ctl_error(out) : "No station was found.", 2500);
            }
        } else if (k == K_PLAY) {
            if (playing) {
                /* TogglePlayPause: radio standby, the tuner turns itself off
                 * and the pause glyph replaces the antenna. */
                if (FM_HAVE_ALSA_CAPTURE && !test_dir)
                    fm_audio_stop(&a);
                {
                    char tmp[128];
                    ctl(tmp, sizeof tmp, NULL, "fm-power", "off", NULL);
                }
                playing = 0;
                layout = FM_LAY_DEFAULT;
                layout_until = 0;
                seek_until = 0;
                host_keep_awake = 0;
            } else {
                char tmp[128];
                if (ctl(tmp, sizeof tmp, NULL, "fm-power", "on", NULL) == 0 &&
                    FM_HAVE_ALSA_CAPTURE && !test_dir)
                    usleep(800000);
                int nk = khz;
                if (fm_tune_khz(khz, &nk))
                    khz = nk;
                fm_read(&s);
                playing = 1;
                layout = FM_LAY_DEFAULT;
                layout_until = 0;
                host_keep_awake = 1;
            }
        } else if (k == K_BACK) {
            if (!confirm("FM Radio", "Stop FM radio?\n\nPlayback returns to your iPod.",
                         "Stop Radio"))
                continue;
            break;
        }
    }
    if (FM_HAVE_ALSA_CAPTURE && !test_dir)
        fm_audio_stop(&a);
    {
        char tmp[128];
        ctl(tmp, sizeof tmp, NULL, "fm-power", "off", NULL);
    }
}

/* ---- Extras (Quick Menu): games, apps and extensions through
 * iridium-install, the one backend the guest's Get More... and Iridium's
 * Extras use. RepriseOS keeps running while an item downloads: --list, --info
 * and --stage never write the guest's volume (iridium-install sees runner-y2
 * and uses the cached installed state). Leaving with something staged offers
 * one restart, at which the front end applies it. */
#define EXTRAS_INSTALL "/usr/bin/iridium-install"

/* Run iridium-install with verb, kind and id (id may be NULL). With a title,
 * draw the working page and follow @progress lines like Iridium's Extras do;
 * out receives the other lines. Returns the exit status, or -1. */
static int extras_install(char *out, size_t size, const char *title,
                          const char *verb, const char *kind, const char *id)
{
    struct ir_progress g = { .pct = -1, .doing = "Getting Ready" };
    struct ir_canvas c = canvas();
    char buf[1024], chunk[512];
    size_t outn = 0, blen = 0;
    long long drawn = 0;
    int fds[2], status = 0;
    pid_t pid;

    if (size)
        out[0] = 0;
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        const char *tool = getenv("PODIUM_INSTALL_CTL"); /* test mode: a stand-in */
        if (!tool || !tool[0])
            tool = EXTRAS_INSTALL;
        setpgid(0, 0);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[0]);
        close(fds[1]);
        if (!kind)
            execl(tool, tool, verb, (char *)NULL);
        else if (id)
            execl(tool, tool, verb, kind, id, (char *)NULL);
        else
            execl(tool, tool, verb, kind, (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return -1;
    }
    for (;;) {
        struct pollfd pfd = { .fd = fds[0], .events = POLLIN };
        if (title) {
            long long t = now_ms();
            if (t - drawn >= 120) {         /* the arrows turn eight times a second */
                drawn = t;
                ir_progress_draw(&c, title, &g, t);
                if (!test_dir)
                    ir_pwr_host_activity();     /* no key is read here: keep the page lit */
                panel_present();
            }
        }
        int pr = poll(&pfd, 1, title ? 120 : -1);
        if (pr < 0 && errno == EINTR)
            continue;
        if (pr == 0)
            continue;
        if (pr < 0)
            break;
        ssize_t r = read(fds[0], chunk, sizeof chunk);
        if (r <= 0)
            break;
        for (ssize_t i = 0; i < r; i++) {
            if (chunk[i] == '\n') {
                buf[blen] = 0;
                if (!ir_progress_line(&g, buf, now_ms())) {
                    if (out && size && outn + 1 < size) {
                        size_t n = blen;
                        if (outn + n >= size)
                            n = size - 1 - outn;
                        memcpy(out + outn, buf, n);
                        outn += n;
                        out[outn] = 0;
                        if (outn + 1 < size) {
                            out[outn++] = '\n';
                            out[outn] = 0;
                        }
                    }
                }
                blen = 0;
            } else if (chunk[i] != '\r' && blen + 1 < sizeof buf) {
                buf[blen++] = chunk[i];
            }
        }
    }
    close(fds[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (out && outn)
        while (outn && (out[outn - 1] == '\n' || out[outn - 1] == ' '))
            out[--outn] = 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Render a white/theme-background item info screen matching RepriseOS
 * extension-info and Iridium's Extras: version/author header with rounded
 * status pill, full description, bottom metadata rows (size, optional needs),
 * and a bottom action bar with the Center/OK button prompt glyph. */
static void extras_info_render(const struct ir_canvas *c, const char *title,
                               const char *version, const char *author,
                               const char *size_bytes, const char *needs,
                               const char *state, const char *desc)
{
    const struct iridium_palette *pal = iridium_theme_current();
    const int left = 10, row_h = 25;
    int across = c->w - 2 * left;
    int show_needs = needs && needs[0] && strcmp(needs, "None") != 0;
    int meta_rows = 1 + (show_needs ? 1 : 0);
    int top_rows = c->h - (meta_rows + 1) * row_h;
    int has_ver = version && version[0] && strcmp(version, "-") != 0;
    char header[160], size_str[32];
    static char hlines[2][IR_LINE_MAX], dlines[8][IR_LINE_MAX];

    for (int i = 0; i < c->w * c->h; i++)
        c->px[i] = pal->ground;
    ir_title_bar(c, c->w, title);

    int pill_left = c->w - left;
    const char *pill = !strcmp(state, "installed") ? "Installed" :
                       !strcmp(state, "update") ? "Update" :
                       !strcmp(state, "staged") ? "Staged" : NULL;
    uint32_t pill_rgb = !strcmp(state, "installed") ? 0x2e8b57u :
                        !strcmp(state, "update") ? 0xde894eu : 0x0084dcu;
    if (pill) {
        int pw = ir_text_width(&UI_SMALL, pill) + 12, ph = 15;
        int px = c->w - left - pw, py = IR_LIST_TOP + 8;
        for (int yy = 0; yy < ph; yy++)
            for (int xx = 0; xx < pw; xx++) {
                int corner = (yy == 0 || yy == ph - 1) && (xx == 0 || xx == pw - 1);
                ir_osos_blend(c->px, c->w, c->h, px + xx, py + yy, pill_rgb, corner ? 0x8bu : 0xffu);
            }
        ir_text_centred(c, &UI_SMALL, px + pw / 2, py + 11, pill, 0xFFFFFFu, pw - 4);
        pill_left = px - 6;
    }

    if (has_ver && author && author[0])
        snprintf(header, sizeof header, "Version %s by %s", version, author);
    else if (has_ver)
        snprintf(header, sizeof header, "Version %s", version);
    else if (author && author[0])
        snprintf(header, sizeof header, "By %s", author);
    else
        snprintf(header, sizeof header, "%s", title);

    int nh = ir_wrap(&UI_ROW, header, header + strlen(header), pill_left - left, hlines, 2);
    int y = IR_LIST_TOP + 22;
    for (int i = 0; i < nh && i < 2; i++, y += 17)
        ir_text(c, &UI_ROW, left, y, hlines[i], pal->ink, pill_left - left);
    y += 4;

    if (desc && desc[0] && top_rows - y > 16) {
        int max_lines = (top_rows - y - 6) / 16;
        if (max_lines > 8)
            max_lines = 8;
        int nd = ir_wrap(&UI_SMALL, desc, desc + strlen(desc), across, dlines, max_lines);
        for (int i = 0; i < nd && i < max_lines; i++, y += 16)
            ir_text(c, &UI_SMALL, left, y + 8, dlines[i], pal->ink_soft, across);
    }

    long long bytes = size_bytes ? strtoll(size_bytes, NULL, 10) : 0;
    if (bytes > 0) {
        double per = 1.0;
        const char *unit = ir_size_unit(bytes, &per);
        if (bytes >= 1000LL)
            snprintf(size_str, sizeof size_str, "%.1f %s", (double)bytes / per, unit);
        else
            snprintf(size_str, sizeof size_str, "%lld B", bytes);
    } else {
        snprintf(size_str, sizeof size_str, "-");
    }

    int row = top_rows;
    for (int x = 0; x < c->w; x++)
        ir_osos_put(c->px, c->w, c->h, x, row, pal->row_div);
    ir_text(c, &UI_ROW, 8, row + 17, "Size", pal->ink, 120);
    int sw = ir_text_width(&UI_ROW, size_str);
    ir_text(c, &UI_ROW, c->w - 8 - sw, row + 17, size_str, pal->ink_soft, sw + 4);
    row += row_h;

    if (show_needs) {
        for (int x = 0; x < c->w; x++)
            ir_osos_put(c->px, c->w, c->h, x, row, pal->row_div);
        ir_text(c, &UI_ROW, 8, row + 17, "Needs", pal->ink, 100);
        int nw = ir_text_width(&UI_ROW, needs);
        if (nw > c->w - 110)
            nw = c->w - 110;
        ir_text(c, &UI_ROW, c->w - 8 - nw, row + 17, needs, pal->ink_soft, nw + 4);
        row += row_h;
    }

    for (int x = 0; x < c->w; x++)
        ir_osos_put(c->px, c->w, c->h, x, row, pal->row_div);
    const char *act = !strcmp(state, "installed") ? "Remove" :
                      !strcmp(state, "update") ? "Update" :
                      !strcmp(state, "staged") ? "Restart to Finish" : "Install";
    int baseline = row + (row_h - UI_ROW.height) / 2 + UI_ROW.ascent;
    int gw = ir_glyph_w(UG_OK, &UI_ROW);
    int aw = ir_text_width(&UI_ROW, act);
    int ax = (c->w - (gw + aw)) / 2;
    ir_glyph_draw(c, UG_OK, ax, baseline, &UI_ROW, pal->ink);
    ir_text(c, &UI_ROW, ax + gw, baseline, act, pal->ink, aw + 4);
}

/* Show iridium-install --info as the info screen. Returns 1 on Center/OK,
 * 0 on Back or a failure; name and state carry what the caller needs. */
static int extras_info_page(const char *kind, const char *id, const char *title,
                            char *name, size_t name_sz, char *state, size_t state_sz)
{
    char out[2048], version[48] = "-", author[80] = "", desc[512] = "";
    char size[24] = "0", needs[120] = "None";

    busy_message(title, "Loading Details", 0);
    if (extras_install(out, sizeof out, NULL, "--info", kind, id) != 0) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, title, why ? why : "That didn't load. Try again.", 5000);
        return 0;
    }
    state[0] = 0;
    for (char *p = out; *p; ) {
        char *line = p, *nl = strchr(p, '\n');
        if (nl) {
            *nl = 0;
            p = nl + 1;
        } else {
            p += strlen(p);
        }
        char *f[2];
        if (fields(line, f, 2) != 2)
            continue;
        if (!strcmp(f[0], "name"))
            snprintf(name, name_sz, "%s", f[1]);
        else if (!strcmp(f[0], "version"))
            snprintf(version, sizeof version, "%s", f[1]);
        else if (!strcmp(f[0], "author"))
            snprintf(author, sizeof author, "%s", f[1]);
        else if (!strcmp(f[0], "description"))
            snprintf(desc, sizeof desc, "%s", f[1]);
        else if (!strcmp(f[0], "size"))
            snprintf(size, sizeof size, "%s", f[1]);
        else if (!strcmp(f[0], "needs"))
            snprintf(needs, sizeof needs, "%s", f[1]);
        else if (!strcmp(f[0], "state"))
            snprintf(state, state_sz, "%s", f[1]);
    }
    if (!state[0])
        snprintf(state, state_sz, "-");
    for (;;) {
        struct ir_canvas c = canvas();
        extras_info_render(&c, name[0] ? name : title, version, author, size, needs, state, desc);
        panel_present();
        enum key k = key_wait(-1);
        if (k == K_BACK || k == K_LEFT)
            return 0;
        if (k == K_SELECT || k == K_RIGHT)
            return 1;
    }
}

/* One Extras list (clickwheel, game, app or extension). */
static void extras_catalog_page(const char *kind, const char *title)
{
    int sel = 0;

    for (;;) {
        char out[4096] = "";
        struct item it[MAX_ITEMS];
        char ids[MAX_ITEMS][48];
        int n = 0;

        busy_message(title, "Loading List", 0);
        if (extras_install(out, sizeof out, NULL, "--list", kind, NULL) != 0) {
            const char *why = ctl_error(out);
            message(IR_SYM_ALERT, title, why ? why : "Get More isn't available on this Y2.", 5000);
            return;
        }
        for (char *p = out; *p && n < MAX_ITEMS; ) {
            char *line = p, *nl = strchr(p, '\n');
            char *f[6];
            if (nl) {
                *nl = 0;
                p = nl + 1;
            } else {
                p += strlen(p);
            }
            if (fields(line, f, 6) != 6 || strcmp(f[0], kind) != 0)
                continue;
            int safe = f[1][0] && strlen(f[1]) < sizeof ids[0];
            for (const char *q = f[1]; safe && *q; q++)
                safe = (*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') ||
                       (*q >= '0' && *q <= '9') || *q == '.' || *q == '_' || *q == '-';
            if (!safe)
                continue;
            snprintf(ids[n], sizeof ids[0], "%s", f[1]);
            const char *detail = !strcmp(f[5], "installed") ? "Installed" :
                                 !strcmp(f[5], "update") ? "Update" :
                                 !strcmp(f[5], "staged") ? "Staged" : f[3];
            add(it, &n, 1, n, detail, "%s", f[2]);
        }
        if (!n) {
            message(IR_SYM_INFO, title, "Nothing to install\n\nConnect to Wi-Fi, then try again.\n\nPress {OK} to continue.", 4000);
            return;
        }
        if (sel >= n)
            sel = n - 1;
        int k = choose_pane(title, it, n, &sel, IR_ICON_EXTENSIONS);
        if (k < 0)
            return;
        const char *id = ids[k];
        char name[96] = "", state[16] = "-";
        if (!extras_info_page(kind, id, title, name, sizeof name, state, sizeof state))
            continue;
        const char *label = name[0] ? name : it[k].label;
        if (!strcmp(state, "staged")) {
            char done[180];
            snprintf(done, sizeof done, "%s is ready to install.\n\nRestart your iPod to finish.", label);
            message(IR_SYM_DONE, title, done, 5000);
            continue;
        }
        int remove = !strcmp(state, "installed");
        int update = !strcmp(state, "update");
        char text[200];
        snprintf(text, sizeof text, "%s %s?\n\n%s",
                 remove ? "Remove" : update ? "Update" : "Install", label,
                 remove ? "It is removed after a restart."
                        : "It downloads now and installs after a restart.");
        if (!confirm("Get More", text, remove ? "Remove" : update ? "Update" : "Install"))
            continue;
        if (!remove && !test_dir && !iridium_online()) {
            message(IR_SYM_WIFI, "Get More", "Connect to Wi-Fi\n\nYou need it to download from Get More.\n\nPress {OK} to continue.", 4000);
            if (wifi_setup_page() != 0)
                continue;
        }
        out[0] = 0;
        if (extras_install(out, sizeof out, title, remove ? "--remove" : "--stage", kind, id) == 0) {
            char done[200];
            snprintf(done, sizeof done, "%s %s\n\nRestart your iPod to finish.", label,
                     remove ? "is ready to be removed." : "is downloaded.");
            message(IR_SYM_DONE, title, done, 5000);
        } else {
            const char *why = ctl_error(out);
            message(IR_SYM_ALERT, title, why ? why : "That didn't finish. Try again.", 5000);
        }
    }
}

/* True when any kind has an item waiting in /data/iridium/staged. */
static int extras_any_staged(void)
{
    static const char *const kinds[] = { "clickwheel", "game", "app", "extension", "rockbox" };

    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        char out[4096] = "";
        if (extras_install(out, sizeof out, NULL, "--list", kinds[i], NULL) != 0)
            continue;
        for (char *p = out; *p; ) {
            char *line = p, *nl = strchr(p, '\n');
            char *f[6];
            if (nl) {
                *nl = 0;
                p = nl + 1;
            } else {
                p += strlen(p);
            }
            if (fields(line, f, 6) == 6 && !strcmp(f[0], kinds[i]) && !strcmp(f[5], "staged"))
                return 1;
        }
    }
    return 0;
}

/* Quick Menu > Get More > Update Extensions: stage the latest installed
 * extensions, our own extensions and all Rockbox add-ons. Restarting the iPod
 * applies them (or Iridium Get More applies them directly). */
static void extras_update_all(void)
{
    char out[1024] = "";
    if (!test_dir && !iridium_online()) {
        message(IR_SYM_WIFI, "Get More", "Connect to Wi-Fi\n\nYou need it to get updates.\n\nPress {OK} to continue.", 4000);
        if (wifi_setup_page() != 0)
            return;
    }
    if (extras_install(out, sizeof out, "Get More", "--update-all", NULL, NULL) == 0) {
        if (extras_any_staged())
            message(IR_SYM_DONE, "Get More", "Updates are downloaded.\n\nRestart your iPod to finish.", 5000);
        else
            message(IR_SYM_DONE, "Get More", "Everything is up to date.", 5000);
    } else {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "Get More", why ? why : "That didn't finish. Try again.", 5000);
    }
}

/* Quick Menu > Get More: confirm temporarily shutting down the iPod, then
 * open Iridium's Get More immediately while the guest stops cleanly in the
 * background. */
static void extras_page(void)
{
    if (!test_dir) {
        if (!confirm("Get More",
                     "Shut down your iPod temporarily?\n\n"
                     "Opens Iridium Get More now while your iPod shuts down cleanly. "
                     "Restart your iPod from Iridium's main menu when finished.",
                     "Open Get More"))
            return;
        mkdir("/run/podium", 0755);
        FILE *f = fopen("/run/podium/extras-open", "w");
        if (f) fclose(f);
        f = fopen("/run/podium/extras-handoff", "w");
        if (f) fclose(f);
        menu_leave = 1;
        return;
    }
    for (;;) {
        struct item it[6];
        int n = 0, sel = 0;
        add(it, &n, 1, 'c', NULL, "Click-wheel Games");
        add(it, &n, 1, 'g', NULL, "RepriseOS Games");
        add(it, &n, 1, 'a', NULL, "Apps");
        add(it, &n, 1, 'e', NULL, "Extensions");
        add(it, &n, 1, 'u', NULL, "Update Extensions");
        int k = choose_pane("Get More", it, n, &sel, IR_ICON_EXTENSIONS);
        if (k < 0)
            break;
        if (it[k].tag == 'c')
            extras_catalog_page("clickwheel", "Click-wheel Games");
        else if (it[k].tag == 'g')
            extras_catalog_page("game", "RepriseOS Games");
        else if (it[k].tag == 'a')
            extras_catalog_page("app", "Apps");
        else if (it[k].tag == 'e')
            extras_catalog_page("extension", "Extensions");
        else if (it[k].tag == 'u')
            extras_update_all();
    }
    if (extras_any_staged() &&
        confirm("Get More", "Restart your iPod to finish?\n\nThe music stops for a moment.", "Restart") &&
        act_power("iPod", "Restarting Your iPod", "guest-restart", NULL, NULL)) {
        usleep(1200000);                /* until the front end draws its own screen */
        menu_leave = 1;
    }
}

/* Read the login or make a new password through the same tool the desktop
 * Settings page uses, and show its output on the panel. */
static void ssh_details(int rotate)
{
    char text[512] = "";
    FILE *tool = NULL;

    if (access("/usr/bin/podium-ssh", X_OK) != 0) {
        message(IR_SYM_ALERT, "Remote Access", "Remote Access isn't on this Y2.", 4500);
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
        snprintf(text, sizeof(text), "That didn't work. Try again.");
    struct ir_canvas c = canvas();
    ir_sky_login(&c, rotate ? "New Password" : "Login", text);
    panel_present();
    key_wait(30000);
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
        snprintf(out, size, "%.*s", (int)size - 1, buf);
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
        int k = choose("Microphone", it, n, &sel);
        if (k < 0 || it[k].tag == 2)
            return;
        int want_bt = it[k].tag == 1;
        if (want_bt != bt &&
            act("Microphone", "Saving", NULL,
                "mic-source", want_bt ? "bluetooth" : "internal", NULL))
            message(IR_SYM_DONE, "Microphone", want_bt ?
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
            add(it, &n, 1, 'w', wifi ? "On" : "Off", "SSH over Wi-Fi");
            add(it, &n, 1, 's', usb ? "On" : "Off", "USB SSH");
        }
        if (ssh_ok) {
            add(it, &n, 1, 'h', "User, password, address", "SSH login");
            add(it, &n, 1, 'p', "Make a new password", "New SSH password");
        }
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
            message(ok ? IR_SYM_WIFI : IR_SYM_ALERT, "Remote Access",
                    !ok ? "That didn't work. Try again."
                    : wifi ? "SSH over Wi-Fi is off"
                           : "SSH over Wi-Fi is on\n\nIt stays on while your iPod runs. Your address, "
                             "user name and password are under SSH login.", 4500);
        } else if (it[k].tag == 's') {
            int ok = flags_run(usb ? "set usb off" : "set usb on", NULL, 0) == 0;
            message(ok ? IR_SYM_INFO : IR_SYM_ALERT, "Remote Access",
                    !ok ? "That didn't work. Try again."
                    : usb ? "SSH over USB is off"
                          : "SSH over USB is on\n\nIt starts when you go back to Iridium, because "
                            "your iPod uses the USB port while it runs.", 4500);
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
        char up[32], enh[32], vdo[32], pqm[32], rbg[32], loc[64], loc_note[64];
        struct item it[12];
        int n = 0;
        ctl(up, sizeof(up), NULL, "upscale", NULL, NULL);
        ctl(enh, sizeof(enh), NULL, "enhance", NULL, NULL);
        ctl(vdo, sizeof(vdo), NULL, "video-alt", NULL, NULL);
        ctl(pqm, sizeof(pqm), NULL, "power-quick-menu", NULL, NULL);
        ctl(rbg, sizeof(rbg), NULL, "reborn-gui", NULL, NULL);
        ctl(loc, sizeof(loc), NULL, "fm-location", NULL, NULL);
        loc[strcspn(loc, "\r\n")] = 0;
        if (!loc[0] || !strcasecmp(loc, "auto"))
            snprintf(loc_note, sizeof loc_note, "Auto");
        else if (!strcasecmp(loc, "off"))
            snprintf(loc_note, sizeof loc_note, "Off");
        else
            snprintf(loc_note, sizeof loc_note, "%.40s", loc);
        int up_on = setting_is_on(up), enh_on = setting_is_on(enh);
        int va_on = setting_is_on(vdo);
        int pqm_on = pqm[0] ? setting_is_on(pqm) : 1;
        int rbg_on = setting_is_on(rbg);
        add(it, &n, 1, 'd', "Microphone, USB, SSH", "Development");
        add(it, &n, 1, 'U', up_on ? "On" : "Off", "Upscaling");
        add(it, &n, 1, 'E', enh_on ? "On" : "Off", "Image enhancement");
        add(it, &n, 1, 'V', va_on ? "On" : "Off", "Video playback on Linux");
        add(it, &n, 1, 'Q', pqm_on ? "On" : "Off", "Hold Power for Quick Menu");
        add(it, &n, 1, 'G', rbg_on ? "On" : "Off", "Reborn GUI");
        add(it, &n, 1, 'r', loc_note, "Radio Settings");
        int k = choose("Advanced", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'd') {
            development_page();
        } else if (it[k].tag == 'U') {
            act("Upscaling", up_on ? "Turning Off" : "Turning On",
                NULL, "upscale", up_on ? "off" : "on", NULL);
        } else if (it[k].tag == 'E') {
            act("Image enhancement",
                enh_on ? "Turning Off" : "Turning On",
                NULL, "enhance", enh_on ? "off" : "on", NULL);
        } else if (it[k].tag == 'V') {
            act("Video playback on Linux",
                va_on ? "Turning Off" : "Turning On",
                NULL, "video-alt", va_on ? "off" : "on", NULL);
        } else if (it[k].tag == 'Q') {
            act("Quick Menu Trigger",
                pqm_on ? "Turning Off" : "Turning On",
                NULL, "power-quick-menu", pqm_on ? "off" : "on", NULL);
        } else if (it[k].tag == 'G') {
            if (rbg_on) {
                act("Reborn GUI", "Turning Off", NULL, "reborn-gui", "off", NULL);
            } else if (confirm("Reborn GUI",
                               "Reborn GUI uses MTP/USB differently from iPod mode. "
                               "Your library media stays available on the player.\n\n"
                               "Hold Menu+Select or Power for 3 s to open Iridium's "
                               "Quick Menu; Reborn's own power menu keeps working.",
                               "Enable")) {
                act("Reborn GUI", "Turning On", NULL, "reborn-gui", "on", NULL);
            }
        } else if (it[k].tag == 'r') {
            fm_location_page();
        }
    }
}

/* The rows of the top page that restart or turn something off. Each asks
 * first. Shutting the iPod down also closes this menu, so Iridium's own can
 * take the screen. */
static void power_row(int tag)
{
    if (tag == 'R' &&
        confirm("iPod", "Restart your iPod?\n\nThe music stops. Nothing is erased.", "Restart") &&
        act_power("iPod", "Restarting Your iPod", "guest-restart", NULL, NULL)) {
        usleep(1200000);                /* until the front end draws its own screen */
    } else if (tag == 'S' &&
               confirm("iPod", "Shut down your iPod?\n\nIridium's menu opens.", "Shut Down") &&
               act_power("iPod", "Shutting Down Your iPod", "guest-stop", NULL, NULL)) {
        menu_leave = 1;
    } else if (tag == 'P' && confirm("Y2", "Turn off your Y2?", "Turn Off") &&
               act_power("Y2", "Turning Off Your Y2", "system-poweroff", NULL, NULL) && !test_dir) {
        for (int i = 0; i < 120; i++)
            usleep(250000);
    }
}

/* Iridium Settings > Guest Modes: the three guest-mode switches that also
 * live in the Quick Menu and on the USB and Advanced pages, on one list.
 * Each row shows the current mode and opens the same control, so the screens
 * cannot disagree:
 *   FM Radio       Off / On / Alt                 fm-mode (then fm-open on Alt)
 *   USB            Default / Alternative / MTP Sync   usb-prefer
 *   Video Playback Off / On (Linux)               video-alt */
static void guest_modes_page(void)
{
    int sel = 0;
    for (;;) {
        char usb[1024], vdo[32];
        char *uf[5] = { "", "", "", "", "" };
        struct fm_state fs;
        struct item it[4];
        int n = 0, k;
        const char *fm_lbl, *usb_lbl;
        int va_on;

        fm_read(&fs);
        fm_lbl = !strcmp(fs.mode, "alt") ? "Alt"
               : !strcmp(fs.mode, "on") ? "On" : "Off";
        usb[0] = 0;
        ctl(usb, sizeof(usb), NULL, "usb-state", NULL, NULL);
        fields(usb, uf, 5);
        usb_lbl = !strcmp(uf[2], "mtp") ? "MTP Sync"
                : !strcmp(uf[2], "linux") ? "Alternative" : "Default";
        vdo[0] = 0;
        ctl(vdo, sizeof(vdo), NULL, "video-alt", NULL, NULL);
        va_on = setting_is_on(vdo);

        add(it, &n, 1, 'f', fm_lbl, "FM Radio");
        add(it, &n, 1, 'u', usb_lbl, "USB");
        add(it, &n, 1, 'v', va_on ? "On" : "Off", "Video Playback");

        k = choose("Guest Modes", it, n, &sel);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'f') {
            fm_mode_page();
            if (menu_leave)
                return;
        } else if (it[k].tag == 'u') {
            usb_page();
        } else if (it[k].tag == 'v') {
            act("Video Playback", va_on ? "Turning Off" : "Turning On",
                NULL, "video-alt", va_on ? "off" : "on", NULL);
        }
    }
}

/* The top page: the Quick Menu over the radios, audio output and the
 * accessories the layer presents to the guest. */
static int guest_hold_is_on(void)
{
    const char *p = getenv("PODIUM_GUEST_HOLD_FILE");
    char c = 0;
    FILE *f = fopen(p && *p ? p : "/run/podium/guest-hold", "r");
    if (!f)
        return 0;
    if (fread(&c, 1, 1, f) != 1)
        c = 0;
    fclose(f);
    return c == '1';
}

static void guest_unlock_request(void)
{
    const char *p = getenv("PODIUM_GUEST_UNLOCK_FILE");
    FILE *f = fopen(p && *p ? p : "/run/podium/guest-unlock", "w");
    if (f) {
        fputs("1\n", f);
        fclose(f);
    }
}

static void top_page(void)
{
    int sel = 0;
    const char *fl = getenv("PODIUM_OVERLAY_FROM_LOCKED");
    if (fl && fl[0] == '1')
        g_overlay_from_locked = 1;
    for (;;) {
        char route[256], acc[256];
        char fm_mode[16] = "off";
        int fm_ok = 0, fm_jack = 0, fm_badge;
        struct item it[16];
        int n = 0;

        if (guest_hold_is_on())
            add(it, &n, 1, 'L', "Hold is On", "Unlock");

        output_now(route, sizeof(route));
        acc[0] = 0;
        ctl(acc, sizeof(acc), NULL, "acc-state", NULL, NULL);
        /* FM Radio shows only while a plug is in the 3.5 mm jack: the cable
         * is the antenna. Off shows no radio; On attaches the emulated Apple
         * Radio Remote for the iPod's own Radio screen; Alt hands the front
         * end a request for the Iridium Classic Radio player (--fm). */
        {
            char fs[256];
            const char *m;

            fs[0] = 0;
            ctl(fs, sizeof(fs), NULL, "fm-state", NULL, NULL);
            fm_jack = atoi(ctl_field(fs, "jack", "0")) != 0;
            fm_ok = atoi(ctl_field(fs, "available", "0")) != 0;
            m = ctl_field(fs, "mode", "off");
            snprintf(fm_mode, sizeof(fm_mode), "%s",
                     ctl_field_is(m, "alt") || !strncmp(m, "iridium", 7) ? "alt"
                     : ctl_field_is(m, "on") || !strncmp(m, "native", 6) ? "on" : "off");
        }
        if (fm_jack) {
            const char *note = !fm_ok ? "No tuner"
                             : !strcmp(fm_mode, "off") ? "Off"
                             : !strcmp(fm_mode, "alt") ? "Alt" : "On";
            add(it, &n, 1, 'f', note, "FM Radio");
        }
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
        add(it, &n, 1, 'U', strcmp(uf[2], "linux") == 0 ? "Alternative"
                        : strcmp(uf[2], "mtp") == 0 ? "MTP Sync" : "Default", "USB");
        add(it, &n, 1, 'w', NULL, "Wi-Fi");
        add(it, &n, 1, 'b', NULL, "Bluetooth");
        add(it, &n, 1, 'a', route, "Output");
        add(it, &n, 1, 's', NULL, "Wireless Audio");
        add(it, &n, 1, 'y', NULL, "YouTube Music");
        add(it, &n, 1, 'e', NULL, "Get More");
        add(it, &n, 1, 'R', "The Music Stops", "Restart iPod");
        add(it, &n, 1, 'S', "Back to Iridium", "Shut Down iPod");
        add(it, &n, 1, 'P', "Turn Everything Off", "Power Off Y2");
        add(it, &n, 1, 'x', NULL, "Advanced");
        fm_badge = fm_jack && fm_ok && strcmp(fm_mode, "off") != 0;
        quick_fm_badge = fm_badge;
        int k = choose_pane("Quick Menu", it, n, &sel, IR_ICON_MENU);
        if (k < 0 || it[k].tag == 'q')
            return;
        if (it[k].tag == 'L') {
            guest_unlock_request();
            menu_leave = 1;
            return;
        }
        if (it[k].tag == 'f') {
            if (!fm_ok) {
                message(IR_SYM_ALERT, "FM Radio", "No FM tuner was found on this player.", 5000);
            } else {
                fm_mode_page();
                if (menu_leave)
                    return;
            }
        }
        if (it[k].tag == 'U')
            usb_page();
        power_row(it[k].tag);
        if (menu_leave)
            return;
        if (it[k].tag == 'x')
            advanced_page();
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
        if (it[k].tag == 'e') {
            extras_page();
            if (menu_leave)
                return;
        }
    }
}

/* Sectors written to the card since the start, or -1 without one: how the page
 * below knows that a computer is copying. */
static long long card_written(void)
{
    static const char *const at[] = {"/sys/class/block/mmcblk1/stat", "/sys/class/block/mmcblk2/stat"};
    long long n = -1;
    for (int i = 0; i < 2 && n < 0; i++) {
        FILE *f = fopen(at[i], "re");
        if (!f)
            continue;
        if (fscanf(f, "%*s %*s %*s %*s %*s %*s %lld", &n) != 1)
            n = -1;
        fclose(f);
    }
    return n;
}

/* The page while Linux lends the card to a computer (Alternative USB mode):
 * podium-usbd starts it and ends it with a signal. An iPod's says what the
 * iPod's own does: "Connected", "Synchronizing" with turning arrows while the
 * computer writes, and "OK to Disconnect" once it has let go of the disk.
 * Nothing is drawn while nothing changes. */
static void usb_screen(const char *guest)
{
    enum { NONE, CONNECTED, SYNCING, EJECTED } shown = NONE, now;
    long long last = card_written(), quiet_at = 0;
    long long started = now_ms(), run_ms = -1;
    struct ir_canvas c = canvas();

    if (test_dir) {
        const char *v = getenv("PODIUM_RADIO_USB_RUN_MS");
        run_ms = v && *v ? atoll(v) : 0;
    }
    /* The guest and the selector are stopped while podium-usbd owns the card.
     * This notice is the only owner of the panel: light it at the guest's
     * stored level, read the keys, and run the inherited idle timer so the
     * screen can sleep and be woken again. */
    ir_pwr_host_enter();
    if (!test_dir)
        inputs_open();

    if (guest && !strncmp(guest, "rockbox", 7)) {
        const char *big = "Drive on computer", *hint = "Eject it to go back.";
        frame("USB mode");
        text((panel.width - text_width(&UI_ROW, big)) / 2, panel.height / 2, big, panel.width, C_TEXT);
        text_f(&UI_SMALL, (panel.width - text_width(&UI_SMALL, hint)) / 2, panel.height / 2 + 24, hint, C_DIM,
               panel.width);
        panel_present();
        for (;;) {
            host_tick();
            long long t = now_ms();
            if (test_dir && run_ms >= 0 && t - started >= run_ms)
                break;
            int wait = 200;
            if (test_dir && run_ms >= 0 && run_ms - (t - started) < wait)
                wait = (int)(run_ms - (t - started));
            if (wait < 0)
                break;
            if (usb_input_poll(wait))
                panel_present();
        }
        return;
    }
    for (;;) {
        long long t = now_ms();
        int was_dark = ir_pwr_host_dark();
        host_tick();
        if (!ir_pwr_host_dark()) {
            long long written = card_written();
            if (written != last)
                quiet_at = t + 3000;    /* a sync pauses between two songs */
            last = written;
            now = access("/run/podium-msc/ejected-lun0", F_OK) == 0 ? EJECTED : t < quiet_at ? SYNCING : CONNECTED;
            if (was_dark)
                shown = NONE;           /* repaint the notice after waking */
            if (now == SYNCING)
                ir_sky_working(&c, "iPod", "Synchronizing", "Do not disconnect.", -1, (int)(t / 120));
            else if (now != shown)
                ir_sky_disk(&c, "iPod", now == EJECTED);
            if (now == SYNCING || now != shown) {
                panel_present();
                shown = now;
            }
        }
        if (test_dir && run_ms >= 0 && t - started >= run_ms)
            break;
        int wait = !ir_pwr_host_dark() && shown == SYNCING ? 120 : 250;
        if (test_dir && run_ms >= 0 && run_ms - (t - started) < wait)
            wait = (int)(run_ms - (t - started));
        if (wait < 0)
            wait = 0;
        if (usb_input_poll(wait))
            shown = NONE;               /* woke the light or changed Hold */
    }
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
    if (!test_dir)
        ir_pwr_host_enter();
    if (argc > 1 && !strcmp(argv[1], "--fm-confirm")) {
        fm_apply_guest_theme();
        return fm_confirm() ? 0 : 1;
    } else if (argc > 1 && !strcmp(argv[1], "--fm")) {
        fm_player();
        return 0;
    } else if (argc > 1 && !strcmp(argv[1], "bluetooth"))
        bluetooth_page();
    else if (argc > 1 && !strcmp(argv[1], "wifi-setup"))
        return wifi_setup_page();
    else if (argc > 1 && !strcmp(argv[1], "wifi"))
        wifi_page();
    else if (argc > 1 && !strcmp(argv[1], "wireless"))
        wireless_page();
    else if (argc > 1 && !strcmp(argv[1], "usb"))
        usb_page();
    else if (argc > 1 && !strcmp(argv[1], "guest-modes"))
        guest_modes_page();
    else if (argc > 1 && !strcmp(argv[1], "present"))
        present_page();
    else if (argc > 1 && (!strcmp(argv[1], "output") || !strcmp(argv[1], "audio")))
        output_page();
    else if (argc > 1 && !strcmp(argv[1], "youtube"))
        youtube_page();
    else
        top_page();
    return 0;
}
