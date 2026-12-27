/*
 * iridium-youtube - YouTube Music in Iridium's menus on the Innioasis Y2: sign in,
 * search, playlists, and songs that end up on the iPod.
 *
 * Search, its results and a playlist look and work like the iPod's own music
 * search, and like the YouTube Music app for RepriseOS (repriseOS-extensions/
 * extensions/youtube-music): the same rows, words, keyboard and way through a
 * playlist. A change to one of the two belongs in the other as well.
 *
 * /usr/bin/iridium-youtube-ctl does everything on the network. A song comes to
 * the internal storage first; /usr/bin/iridium-library puts it on the card, and
 * adds all new ones to the iPod's library when the owner leaves. While an iPod
 * runs, the card is the iPod's own: the songs wait then, and leaving offers the
 * restart that adds them.
 *
 * Test hooks (for a computer, without the player's hardware):
 *   IRIDIUM_YT_TEST=dir     Draw off-screen and write NNN.ppm frames into dir
 *   IRIDIUM_YT_KEYS=str     Script keys: u/d/s/l/r/p/b/w (w steps wait timeout)
 *   IRIDIUM_YT_CTL=path     Override /usr/bin/iridium-youtube-ctl
 *   IRIDIUM_YT_LIB=path     Override /usr/bin/iridium-library
 *   IRIDIUM_YT_RADIO=path   Override /usr/bin/podium-radio-ctl (restarts the iPod)
 *   IRIDIUM_YT_STATE_DIR    Override /data/iridium, where new songs wait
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
#include <sys/stat.h>
#include <sys/statvfs.h>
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
#include "iridium-inputs.h"
#include "iridium-power.h"

#define PANEL_PATH      "/dev/fb0"
#define CTL             "/usr/bin/iridium-youtube-ctl"
#define LIB_CTL         "/usr/bin/iridium-library"
#define RADIO_CTL       "/usr/bin/podium-radio-ctl"
#define CTL_TIMEOUT_MS  90000           /* bounded wait; Menu cancels immediately */
#define MAX_INPUTS      32
#define SETTLE_MS       400             /* skip key release/bounce right on launch */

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

/* The buttons, by their evdev codes, as the keyboard takes them. */
enum key {
    K_NONE,
    K_UP = KEY_UP, K_DOWN = KEY_DOWN, K_SELECT = KEY_ENTER, K_BACK = KEY_BACK,
    K_LEFT = KEY_LEFT, K_RIGHT = KEY_RIGHT, K_PLAY = KEY_PLAYPAUSE,
    K_TIMEOUT = KEY_MAX + 1
};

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

/* The 320x240 page to draw on. */
static struct ir_canvas canvas(void)
{
    return (struct ir_canvas){ panel.back, panel.width, panel.height };
}

/* Start a page: the ground, and the title bar over the left list_w px. */
static void page(const char *title, int list_w)
{
    struct ir_canvas c = canvas();

    for (int i = 0; i < c.w * c.h; i++)
        c.px[i] = iridium_theme_current()->ground;
    ir_title_bar(&c, list_w, title);
}

/* Open evdev input devices and sample headphone jack state for hardware volume buttons. */
static void inputs_open(void)
{
    char path[64];

    click_init();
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
        /* This screen owns the keys while it is open: a grabbed node is not
         * also read as Next Track/Play by another player, so typing a space
         * or switching character sets cannot move the music. */
        if (!test_dir)
            ioctl(fd, EVIOCGRAB, 1);
        unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1];
        memset(sw, 0, sizeof(sw));
        if (ioctl(fd, EVIOCGSW(sizeof(sw)), sw) >= 0 &&
            ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
              (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1UL))
            headphones_cached = 1;
        input_fd[input_count++] = fd;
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
    case KEY_LEFT: case KEY_PREVIOUSSONG: key = ev->value == 1 ? K_LEFT : K_NONE; break;
    case KEY_RIGHT: case KEY_NEXTSONG: key = ev->value == 1 ? K_RIGHT : K_NONE; break;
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
        if (e->code == KEY_ENTER && e->value == 1)
            ir_pwr_host_activity();     /* Select wakes a locked page */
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

/* Milliseconds since start. */
static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - start->tv_sec) * 1000 +
           (now.tv_nsec - start->tv_nsec) / 1000000;
}

/* The tool on the screen and the page's title; doing is empty when there is none. */
static struct ir_progress progress;
static const char *progress_title;

/* Show how far the tools are that run from now on. stops: Menu ends them. */
static void progress_begin(const char *title, const char *doing, int stops)
{
    progress = (struct ir_progress){ .pct = -1 };
    snprintf(progress.doing, sizeof progress.doing, "%s", doing);
    if (stops)
        snprintf(progress.detail, sizeof progress.detail, "Press {BACK} to stop.");
    progress_title = title;
}

static void progress_end(void)
{
    progress.doing[0] = 0;
}

/* Start the tool at path with up to five arguments, the last ones NULL, in a
 * process group of its own. Its answer comes on *fd. Returns its process id, or
 * -1 with *fd closed. */
static pid_t tool_start(const char *path, const char *const arg[5], int *fd)
{
    int o[2];
    pid_t pid;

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
        execl(path, path, arg[0], arg[1], arg[2], arg[3], arg[4], (char *)NULL);
        _exit(127);
    }
    close(o[1]);
    if (pid > 0)
        setpgid(pid, pid);
    else
        close(o[0]);
    *fd = o[0];
    return pid;
}

/* Execute iridium-youtube-ctl (or override binary tool_path) with up to 5 args,
 * optionally cancellable via Menu/Back (killing its entire process group).
 * Returns exit status, -2 if user cancelled, or -1 on error/timeout. */
static int ctl_exec(const char *tool_path, char *out, size_t size, int cancellable,
                    const char *a, const char *b, const char *c, const char *d, const char *e)
{
    const char *const arg[5] = { a, b, c, d, e };
    pid_t pid;
    size_t len = 0;
    int from, status, timed_out = 0, cancelled = 0;
    struct timespec start;
    long test_cancel_ms = -1;
    size_t line_at = 0;             /* where the line being read starts in out */

    if (cancellable && test_dir && getenv("IRIDIUM_YT_CANCEL"))
        test_cancel_ms = 150;
    pid = tool_start(tool_path, arg, &from);
    if (pid < 0)
        return -1;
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
        fds[0].fd = from;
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
        if (progress.doing[0]) {           /* turn the arrows */
            struct ir_canvas c = canvas();
            ir_progress_draw(&c, progress_title, &progress, now_ms());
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
            ssize_t n = read(from, scratch, sizeof(scratch));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            /* Lines about progress move the bar and prove the helper is
             * working, so they also restart its time limit; the rest is its
             * answer. */
            for (ssize_t i = 0; i < n; i++) {
                if (scratch[i] == '\n' && len > line_at && out[line_at] == '@') {
                    out[len] = 0;
                    if (ir_progress_line(&progress, out + line_at, now_ms()))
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
    if (cancelled || timed_out) {
        kill(-pid, SIGTERM);
        struct pollfd pfd = { .fd = from, .events = POLLIN };
        if (poll(&pfd, 1, 200) <= 0)
            kill(-pid, SIGKILL);
        close(from);
        waitpid(pid, &status, 0);
        if (cancelled && !test_dir)
            inputs_drain();
        return cancelled ? -2 : -1;
    }
    close(from);
    if (waitpid(pid, &status, 0) < 0)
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
    struct ir_canvas c = canvas();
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
    struct ir_canvas c = canvas();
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

/* Ask a tool of ours; envname names the tool a test puts in its place. */
static const char *tool_path(const char *envname, const char *path)
{
    const char *test = getenv(envname);
    return test && test[0] ? test : path;
}

/* Ask the YouTube Music tool. When it fails because the player went offline,
 * the owner connects and the same request goes out once more. */
static int yt_ctl(char *out, size_t size, int cancellable, const char *a,
                  const char *b, const char *c, const char *d, const char *e)
{
    const char *tool = tool_path("IRIDIUM_YT_CTL", CTL);
    int rc = ctl_exec(tool, out, size, cancellable, a, b, c, d, e);

    if (rc != 0 && rc != -2 && !test_dir && !iridium_online() && connect_wifi()) {
        if (!progress.doing[0])
            busy_message("YouTube Music", "Loading");
        rc = ctl_exec(tool, out, size, cancellable, a, b, c, d, e);
    }
    return rc;
}

/* Ask the library service. */
static int library(char *out, size_t size, const char *verb, const char *arg)
{
    return ctl_exec(tool_path("IRIDIUM_YT_LIB", LIB_CTL), out, size, 0, verb, arg, NULL, NULL, NULL);
}

/* The YouTube Music tool at work while the page goes on, and its answer. */
struct job {
    pid_t pid;                          /* 0: none */
    int fd;
    size_t len;
    char text[16384];
};

static void job_stop(struct job *j)
{
    if (!j->pid)
        return;
    kill(-j->pid, SIGTERM);
    close(j->fd);
    waitpid(j->pid, NULL, 0);
    j->pid = 0;
}

/* Start it with up to four arguments, in place of the one that still runs. */
static void job_start(struct job *j, const char *a, const char *b, const char *c, const char *d)
{
    const char *const arg[5] = { a, b, c, d, NULL };

    job_stop(j);
    j->len = 0;
    j->pid = tool_start(tool_path("IRIDIUM_YT_CTL", CTL), arg, &j->fd);
    if (j->pid < 0)
        j->pid = 0;
    else
        fcntl(j->fd, F_SETFL, O_NONBLOCK);
}

/* Take what it has said by now. -1 while it works, else its exit status. */
static int job_look(struct job *j)
{
    int status = 0;

    for (;;) {
        char spill[512];
        size_t room = sizeof j->text - 1 - j->len;
        ssize_t n = read(j->fd, room ? j->text + j->len : spill, room ? room : sizeof spill);

        if (n > 0) {
            j->len += room ? (size_t)n : 0;
        } else if (n < 0 && errno == EAGAIN) {
            struct pollfd more = { .fd = j->fd, .events = POLLIN };
            if (!test_dir)
                return -1;
            poll(&more, 1, 2000);       /* a test's pictures show the whole answer */
        } else if (!n || errno != EINTR) {
            break;
        }
    }
    j->text[j->len] = 0;
    close(j->fd);
    waitpid(j->pid, &status, 0);
    j->pid = 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

/* Split a tab-separated line in place into at most max fields. */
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

/* End the line at text and return the next one, NULL after the last. */
static char *cut_line(char *text)
{
    char *end = strchr(text, '\n');
    if (!end)
        return NULL;
    *end = 0;
    return end + 1;
}

/* ---- Menus and questions -------------------------------------------------- */

struct item {
    char label[160], note[32];
    int tag;
};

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

/* A menu, beside the picture pane when hints is set. Returns the chosen row, or
 * -1 for Menu. */
static int choose(const char *title, const struct item *items, int n, int *sel, int hints)
{
    struct ir_canvas c = canvas();
    int top = 0, list_w = hints ? IR_SPLIT_W : c.w;

    if (*sel >= n)
        *sel = n - 1;
    for (;;) {
        ir_list_follow(&top, *sel, n);
        page(title, list_w);
        if (hints)
            ir_pane(&c, IR_ICON_YTM, items[*sel].label, items_hint(items[*sel].tag));
        for (int i = top; i < n && i < top + IR_LIST_ROWS; i++)
            ir_list_row(&c, i - top, list_w, items[i].label, items[i].note,
                        (i == *sel ? IR_ROW_SELECTED : 0) | IR_ROW_PUSHES);
        ir_list_scrollbar(&c, list_w, top, n);
        panel_present();
        switch (key_wait(-1)) {
        case K_UP: *sel -= *sel > 0; break;
        case K_DOWN: *sel += *sel + 1 < n; break;
        case K_SELECT: case K_RIGHT: return *sel;
        case K_BACK: case K_LEFT: return -1;
        default: break;
        }
    }
}

/* Ask with the iPod's own question. Returns 1 for yes. */
static int ask(const char *title, const char *text, const char *yes, const char *no)
{
    const struct ui_hint choice[] = {{UG_OK, yes}, {UG_BACK, no}};
    struct ir_canvas c = canvas();
    int sel = 0, at = 0;

    for (;;) {
        ir_dialog_at(&c, title, text, choice, 2, sel, at);
        panel_present();
        enum key k = key_wait(-1);
        if (k == K_SELECT)
            return !sel;
        if (k == K_BACK)
            return 0;
        if (k == K_NONE || k == K_PLAY || k == K_TIMEOUT)
            continue;
        int from = at, to;
        sel = ir_dialog_turn(sel, 2, k == K_DOWN || k == K_RIGHT);
        at = to = sel << 8;
        for (int step = 1; from != to && !test_dir && step < 6; step++) {   /* the blue glides over */
            ir_dialog_at(&c, title, text, choice, 2, sel, to + (from - to) * (6 - step) * (6 - step) / 36);
            panel_present();
            usleep(12000);
        }
    }
}

/* ---- Songs on the page ---------------------------------------------------- */

struct song {
    char id[24], title[128], artist[96], album[96];
    int seconds;
    int here;                           /* on the iPod since this page is open */
};

/* What the page on the screen lists. */
static struct song *songs;
static int song_count;

/* Read one line of an answer. 0 when it is no song. */
static int song_read(char *line, struct song *s)
{
    char *f[6] = { 0 };
    int n = split_tabs(line, f, 6), part = 0;

    if (n < 3 || !f[0][0] || !strcmp(f[0], "error"))
        return 0;
    *s = (struct song){ 0 };
    snprintf(s->id, sizeof s->id, "%s", f[0]);
    snprintf(s->title, sizeof s->title, "%s", f[2]);
    snprintf(s->artist, sizeof s->artist, "%s", n > 3 ? f[3] : "");
    snprintf(s->album, sizeof s->album, "%s", n > 4 ? f[4] : "");
    for (const char *t = f[1]; *t; t++) {       /* 3:45 or 1:02:03 */
        if (*t == ':') {
            s->seconds = (s->seconds + part) * 60;
            part = 0;
        } else if (*t >= '0' && *t <= '9') {
            part = part * 10 + *t - '0';
        }
    }
    s->seconds += part;
    return 1;
}

/* Add the songs of an answer to the page. Returns how many there were. */
static int songs_add(char *text)
{
    int had = song_count;

    for (char *line = text, *next; line; line = next) {
        struct song s;
        next = cut_line(line);
        if (!song_read(line, &s))
            continue;
        if (song_count % 64 == 0) {
            struct song *more = realloc(songs, (size_t)(song_count + 64) * sizeof *songs);
            if (!more)
                break;
            songs = more;
        }
        songs[song_count++] = s;
    }
    return song_count - had;
}

static void song_row(const struct song *s, struct ir_tall_row *row)
{
    row->tile = IR_TILE_SONG;
    row->title = s->title;
    row->line = s->artist;
    row->done = s->here;
}

/* Tells what row index of a page shows. */
typedef void row_fn(int index, struct ir_tall_row *row);

/* Draw a page of n tall rows. */
static void rows_draw(const char *title, const struct ir_tall *rows, int n, row_fn *what, long long now)
{
    struct ir_canvas c = canvas();

    page(title, c.w);
    for (int i = rows->first; i < n && i < rows->first + IR_TALL_ROWS; i++) {
        struct ir_tall_row row = { 0 };
        what(i, &row);
        ir_tall_draw(&c, i - rows->first, &row, i == rows->row ? now - rows->since : -1);
    }
}

/* How long the page may wait for a button (ms, -1: for ever) before it is drawn
 * again: the chosen title may slide, and a tool may be at work. */
static int rows_wait(const struct ir_tall *rows, row_fn *what, const struct job *j)
{
    struct ir_canvas c = canvas();
    struct ir_tall_row row = { 0 };

    if (test_dir)
        return -1;
    if (rows->row >= 0 && !ir_pwr_host_dark()) {
        what(rows->row, &row);
        if (ir_tall_slides(&c, row.title))
            return IR_SLIDE_TICK;
    }
    return j->pid ? 80 : -1;
}

/* Turn the wheel by one row of n. */
static void rows_turn(struct ir_tall *rows, int n, enum key k)
{
    int to = rows->row + (k == K_DOWN ? 1 : k == K_UP ? -1 : 0);
    if (to != rows->row && to >= 0 && to < n)
        ir_tall_choose(rows, to, now_ms());
}

/* ---- Songs that come to the iPod ------------------------------------------ */

#define SONGS_FOLDER    "/Music/YTMusic/"
#define LIST_BYTES      (1 << 20)       /* the longest playlist file */
#define QUEUE_SPARE     (32 << 20)      /* bytes the internal storage keeps free */

static char state_dir[256], queue_dir[300];     /* where songs wait for the card */
static int new_songs;           /* some came that the iPod's library doesn't list yet */
static int fetch_over;          /* what stopped the last song stops the next one too */

/* The file name of the playlist called title: the letters a card in Windows
 * format refuses become "-", as in the RepriseOS app, which writes the same file. */
static void list_name(const char *title, char *out, size_t size)
{
    size_t n = 0;

    for (; title[n] && n + 6 < size; n++)
        out[n] = (unsigned char)title[n] < ' ' || strchr("\"*/:<>?\\|", title[n]) ||
                 (!n && title[n] == '.') ? '-' : title[n];
    snprintf(out + n, size - n, ".m3u8");
}

/* Whether the playlist file has the song. */
static int list_has(const char *list, const char *id)
{
    static const char mark[] = "#IRIDIUM-ID:";
    size_t n = strlen(id);

    while ((list = strstr(list, mark))) {
        list += sizeof mark - 1;
        if (!strncmp(list, id, n) && (!list[n] || list[n] == '\r' || list[n] == '\n'))
            return 1;
    }
    return 0;
}

/* Add the song, whose file is called name. */
static void list_add(char *list, const struct song *s, const char *name)
{
    size_t n = strlen(list);
    snprintf(list + n, LIST_BYTES - n, "#EXTINF:%d,%s%s%s\n#IRIDIUM-ID:%s\n" SONGS_FOLDER "%s\n",
             s->seconds, s->artist, s->artist[0] ? " - " : "", s->title, s->id, name);
}

/* Write the playlist file to where the new songs wait, or take it away from there
 * when list is NULL. Its own songs come with it, so half a file would lose some. */
static void list_write(const char *file, const char *list)
{
    char path[600], part[610];

    snprintf(path, sizeof path, "%s/%s", queue_dir, file);
    snprintf(part, sizeof part, "%s.part", path);
    if (!list) {
        unlink(path);
        return;
    }
    mkdir(queue_dir, 0755);
    FILE *f = fopen(part, "w");
    int ok = f && fputs(list, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(part, path) != 0)
        unlink(part);
}

/* Fetch one song and put it on the card, with the page called title up. list,
 * when there is one, is the text of the playlist file named file, which grows by
 * the song. Returns NULL when it came, "" when Menu stopped it, else why not. */
static const char *fetch(const char *title, const struct song *s, char *list, const char *file)
{
    static char why[256];
    char out[2048], *name, *slash;
    const char *said;
    struct statvfs fs;
    size_t had = list ? strlen(list) : 0;
    int rc;

    fetch_over = 1;
    if (statvfs(state_dir, &fs) == 0 &&
        (unsigned long long)fs.f_bavail * fs.f_frsize < QUEUE_SPARE)
        return "Add the new songs first. Leave YouTube Music, then choose Add.";
    progress_begin(title, "Getting Ready", 1);
    out[0] = 0;
    rc = yt_ctl(out, sizeof out, 1, "download", s->id, s->title, s->artist, s->album);
    progress_end();
    if (rc == -2)
        return "";
    fetch_over = 0;
    name = rc ? NULL : strstr(out, "ok\t");
    if (!name) {
        said = ctl_error(out);
        snprintf(why, sizeof why, "%s", said ? said : "The song didn't download. Try again.");
        return why;
    }
    name += 3;
    name[strcspn(name, "\t\r\n")] = 0;
    slash = strrchr(name, '/');
    if (list) {
        list_add(list, s, slash ? slash + 1 : name);
        list_write(file, list);
    }
    new_songs = 1;
    progress_begin(title, "Adding to Your iPod", 0);
    out[0] = 0;
    rc = library(out, sizeof out, "put", NULL);
    progress_end();
    said = ctl_error(out);
    if (!said && rc != 1 && rc > 0)     /* it waits: an iPod runs, or the card is busy */
        rc = 0;
    if (!rc)
        return NULL;
    fetch_over = 1;
    if (list && rc == 1) {              /* the card has the list as it was before */
        list[had] = 0;
        list_write(file, NULL);
    }
    snprintf(why, sizeof why, "%s", said ? said : "Your iPod didn't take the song. Try again.");
    return why;
}

/* Fetch a song that was chosen from a list. A tick on its row says that it came. */
static void fetch_one(struct song *s)
{
    const char *why = fetch("YouTube Music", s, NULL, NULL);
    if (!why)
        s->here = 1;
    else if (why[0])
        message(IR_SYM_ALERT, "YouTube Music", why, 5000);
}

/* Have the new songs added to the iPod's library. asked: its owner chose this
 * row, so say how it went. An iPod that runs has to be started again for it. */
static void library_update(int asked)
{
    char out[1024];
    int rc = 5;

    for (int i = 0; rc == 5 && i < 120; i++) {  /* 5: another job is at the card */
        if (i)
            usleep(500000);
        out[0] = 0;
        progress_begin("YouTube Music", "Updating Library", 0);
        rc = library(out, sizeof out, "add", NULL);
        progress_end();
    }
    if (rc == 4 && !ctl_error(out)) {
        if (!ask("YouTube Music", new_songs ? "Add the new songs to Music now?\n\nYour iPod restarts."
                                            : "Update your library now?\n\nYour iPod restarts.",
                 new_songs ? "Add" : "Update", "Later"))
            return;
        char mark[600];                         /* the front end looks for it at the start */
        snprintf(mark, sizeof mark, "%s/ytmusic/update", state_dir);
        int fd = open(mark, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (fd >= 0)
            close(fd);
        out[0] = 0;
        rc = ctl_exec(tool_path("IRIDIUM_YT_RADIO", RADIO_CTL), out, sizeof out, 0, "guest-restart",
                      NULL, NULL, NULL, NULL);
        if (!rc)
            exit(0);
    }
    if (rc) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "YouTube Music", why ? why : "Your library wasn't updated. Try again.", 4500);
        return;
    }
    new_songs = 0;
    if (asked)
        message(IR_SYM_DONE, "YouTube Music", "Your library is up to date", 2200);
}

/* ---- Search --------------------------------------------------------------- */

static struct {
    char query[96], problem[256];
    struct job job;
    long long due;                      /* when to search for what is typed, 0: not */
} find;

static void search_row(int index, struct ir_tall_row *row)
{
    static char line[128];

    if (index) {
        song_row(&songs[index - 1], row);
        return;
    }
    snprintf(line, sizeof line, find.job.pid || find.due ? "Searching" :
             song_count ? "Results for: %s" : "No Search Results", find.query);
    row->tile = IR_TILE_SEARCH;
    row->title = "Search";
    row->line = line;
}

/* The search is over. */
static void search_came(int status)
{
    find.problem[0] = 0;
    if (!status) {
        song_count = 0;
        songs_add(find.job.text);
        return;
    }
    if (!test_dir && !iridium_online() && connect_wifi()) {
        find.due = now_ms();
        return;
    }
    const char *why = ctl_error(find.job.text);
    song_count = 0;
    snprintf(find.problem, sizeof find.problem, "%s", why ? why : "The search didn't work. Try again.");
}

/* The letters changed: search for them once the owner pauses. What was found
 * stays until then, and goes with the last letter. */
static void search_typed(void)
{
    job_stop(&find.job);
    find.due = find.query[0] ? now_ms() + (test_dir ? 0 : 450) : 0;
    if (!find.query[0])
        song_count = find.problem[0] = 0;
}

/* Search as you type. The keyboard lies over the results until Menu takes it
 * away; the first row brings it back, and a song comes to the iPod. */
static void search_page(void)
{
    struct ir_canvas c = canvas();
    struct ir_tall rows = { .row = -1 };        /* -1: the keyboard is up */
    struct ir_entry e;

    song_count = find.query[0] = find.problem[0] = 0;
    find.due = 0;
    ir_entry_open(&e, find.query, sizeof find.query, 1);
    e.live = 1;
    for (;;) {
        char title[48] = "Search", line[4][IR_LINE_MAX];
        long long now = now_ms();
        int ended;

        if (find.due && now >= find.due) {
            find.due = 0;
            job_start(&find.job, "search", find.query, "brief", NULL);
        }
        if (find.job.pid && (ended = job_look(&find.job)) >= 0)
            search_came(ended);
        if (rows.row > song_count)
            ir_tall_choose(&rows, song_count, now);
        if (song_count)
            snprintf(title, sizeof title, "Search Results: %d", song_count);
        rows_draw(title, &rows, 1 + song_count, search_row, now);
        int lines = ir_wrap(&UI_SMALL, find.problem, find.problem + strlen(find.problem),
                            c.w - IR_TALL_TEXT - 10, line, 4);
        for (int i = 0; i < lines && i < 4; i++)
            ir_text(&c, &UI_SMALL, IR_TALL_TEXT, 97 + i * 15, line[i],
                    iridium_theme_current()->ink_soft, c.w - IR_TALL_TEXT);
        if (rows.row < 0)
            ir_entry_tray(&c, &e, find.query, now);
        panel_present();

        int wait = rows_wait(&rows, search_row, &find.job);
        if (rows.row < 0 && !test_dir && !ir_pwr_host_dark() && (wait < 0 || wait > IR_ENTRY_WAIT(now)))
            wait = IR_ENTRY_WAIT(now);
        if (find.due && !test_dir && (wait < 0 || wait > find.due - now))
            wait = find.due > now ? (int)(find.due - now) : 0;
        enum key k = key_wait(wait);
        now = now_ms();

        if (rows.row < 0) {
            int len = e.len;
            if (k == K_BACK && !len)
                break;
            if (k == K_BACK)
                ir_tall_choose(&rows, 0, now);
            else if (k == K_TIMEOUT)
                ir_entry_held(&e, input_fd, input_count, now);
            else
                ir_entry_key(&e, (int)k, now);
            if (e.len != len)
                search_typed();
        } else if (k == K_BACK) {
            break;
        } else if (k == K_SELECT && !rows.row) {
            rows = (struct ir_tall){ .row = -1 };
        } else if (k == K_SELECT) {
            fetch_one(&songs[rows.row - 1]);
            rows.since = now_ms();
        } else {
            rows_turn(&rows, 1 + song_count, k);
        }
    }
    job_stop(&find.job);
}

/* ---- Playlists ------------------------------------------------------------ */

#define PLAYLISTS_MAX   200
#define LOOK_AHEAD      12              /* rows before the end at which the next songs are fetched */
#define REFUSED_MAX     3               /* songs refused in a row that end a download */

struct playlist {
    char id[96], name[128], songs[32];
    int count;                          /* how many songs it has; 0: not known */
};

static struct {
    const struct playlist *from;
    char problem[256];
    struct job job;                     /* fetches the next songs of a long one */
    int more;                           /* there are some */
} list;

static void playlist_row(int index, struct ir_tall_row *row)
{
    static char line[32];

    if (index && index <= song_count) {
        song_row(&songs[index - 1], row);
        return;
    }
    row->tile = index ? IR_TILE_SONG : IR_TILE_PLAYLIST;
    row->title = index ? "Loading Songs" : "Download Playlist";
    row->line = index ? list.problem : line;
    if (list.from->count > song_count)
        snprintf(line, sizeof line, "%d songs", list.from->count);
    else
        snprintf(line, sizeof line, list.more ? "" : song_count == 1 ? "1 song" : "%d songs", song_count);
}

/* Ask for the songs after those on the page. */
static void playlist_more(void)
{
    char from[16];

    list.problem[0] = 0;
    snprintf(from, sizeof from, "%d", song_count);
    job_start(&list.job, "playlist", list.from->id, "brief", from);
}

/* They are here, or not. */
static void playlist_came(int status)
{
    if (!status) {
        list.more = songs_add(list.job.text) > 0 && song_count != list.from->count;
        return;
    }
    const char *why = ctl_error(list.job.text);
    snprintf(list.problem, sizeof list.problem, "%s", why ? why : "Try again.");
}

/* Say how the download of a playlist ended, unless all of it is there now. */
static void playlist_ended(int all, int here, int added, const char *why)
{
    char text[400];

    if (all > here && here)
        snprintf(text, sizeof text, "%d of %d songs are on your iPod. %s", here, all, why);
    else if (why[0] || !added)
        snprintf(text, sizeof text, "%s", why[0] ? why : "This playlist has no new songs.");
    else
        return;
    message(IR_SYM_ALERT, list.from->name, text, 5000);
}

/* Fetch every song of the playlist that isn't on the iPod, one after the other.
 * The playlist's own file grows with each song, for Music and for Rockbox. Menu
 * stops it, and so do REFUSED_MAX songs refused in a row; what came stays. */
static void playlist_fetch(void)
{
    static char rows[16384];
    char file[200], title[48], from[16], why[256] = "", refusal[256] = "";
    char *text = malloc(LIST_BYTES);
    int all = list.from->count, seen = 0, here = 0, added = 0, refused = 0, got = 1;

    if (!text)
        return;
    text[0] = 0;
    list_name(list.from->name, file, sizeof file);
    if (library(text, LIST_BYTES, "saved", file) != 0 || !text[0])
        snprintf(text, LIST_BYTES, "#EXTM3U\n#PLAYLIST:%s\n", list.from->name);
    fetch_over = 0;
    while (got) {
        progress_begin(list.from->name, "Loading Songs", 1);
        snprintf(from, sizeof from, "%d", seen);
        rows[0] = 0;
        int rc = yt_ctl(rows, sizeof rows, 1, "playlist", list.from->id, "brief", from, NULL);
        progress_end();
        if (rc == -2)
            goto stopped;
        if (rc) {
            const char *said = ctl_error(rows);
            snprintf(why, sizeof why, "%s", said ? said : "The playlist didn't load. Try again.");
            break;
        }
        got = 0;
        for (char *line = rows, *next; line; line = next) {
            struct song s;
            const char *no = NULL;

            next = cut_line(line);
            if (!song_read(line, &s))
                continue;
            got = 1;
            seen++;
            if (!list_has(text, s.id)) {
                snprintf(title, sizeof title, seen > all ? "Song %d" : "Song %d of %d", seen, all);
                no = fetch(title, &s, text, file);
                if (no && !no[0])
                    goto stopped;
                added += !no;
            }
            if (no) {
                snprintf(why, sizeof why, "%s", no);
                if (fetch_over || ++refused == REFUSED_MAX)
                    break;
                continue;
            }
            here++;
            refused = 0;
            for (int i = 0; i < song_count; i++)
                if (!strcmp(songs[i].id, s.id))
                    songs[i].here = 1;
        }
        if (fetch_over || refused == REFUSED_MAX)
            break;
        if (why[0])                     /* some were refused, and the rest goes on */
            snprintf(refusal, sizeof refusal, "%s", why);
        why[0] = 0;
        if (seen > all)
            all = seen;
    }
    if (!got) {
        all = seen;
        snprintf(why, sizeof why, "%s", refusal);
    }
    playlist_ended(all, here, added, why);
stopped:
    free(text);
}

/* The songs of a playlist, with a row that fetches them all. A long one grows
 * while its owner scrolls. */
static void playlist_page(const struct playlist *from)
{
    static char out[16384];
    struct ir_tall rows = { .row = 0 };

    list.from = from;
    list.problem[0] = 0;
    song_count = 0;
    busy_message(from->name, "Loading Songs");
    out[0] = 0;
    int rc = yt_ctl(out, sizeof out, 1, "playlist", from->id, "brief", NULL, NULL);
    if (rc == -2)
        return;
    if (rc) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, from->name, why ? why : "The playlist didn't load. Try again.", 4000);
        return;
    }
    if (!songs_add(out)) {
        message(IR_SYM_INFO, from->name, "This playlist has no songs.", 3500);
        return;
    }
    list.more = song_count != from->count;
    rows.since = now_ms();
    for (;;) {
        long long now = now_ms();
        int ended;

        if (list.job.pid && (ended = job_look(&list.job)) >= 0)
            playlist_came(ended);
        int n = 1 + song_count + list.more;
        if (rows.row >= n)
            ir_tall_choose(&rows, n - 1, now);
        if (list.more && !list.job.pid && !list.problem[0] && rows.row > song_count - LOOK_AHEAD) {
            playlist_more();
            if (test_dir)
                continue;
        }
        rows_draw(from->name, &rows, n, playlist_row, now);
        panel_present();
        enum key k = key_wait(rows_wait(&rows, playlist_row, &list.job));
        if (k == K_BACK)
            break;
        if (k != K_SELECT) {
            rows_turn(&rows, n, k);
            continue;
        }
        if (!rows.row) {
            job_stop(&list.job);
            playlist_fetch();
        } else if (rows.row > song_count) {
            list.problem[0] = 0;        /* asks again */
        } else {
            fetch_one(&songs[rows.row - 1]);
        }
        rows.since = now_ms();
    }
    job_stop(&list.job);
}

/* The owner's playlists. */
static void playlists_page(void)
{
    static struct playlist pl[PLAYLISTS_MAX];
    static struct item items[PLAYLISTS_MAX];
    static char out[32768];
    int n = 0, sel = 0, k;

    busy_message("Playlists", "Loading Your Playlists");
    out[0] = 0;
    int rc = yt_ctl(out, sizeof out, 1, "playlists", NULL, NULL, NULL, NULL);
    if (rc == -2)
        return;
    if (rc) {
        const char *why = ctl_error(out);
        message(IR_SYM_ALERT, "Playlists", why ? why : "Your playlists didn't load. Try again.", 4500);
        return;
    }
    for (char *line = out, *next; line && n < PLAYLISTS_MAX; line = next) {
        char *f[3] = { 0 };
        next = cut_line(line);
        if (split_tabs(line, f, 3) < 3 || !f[0][0] || !strcmp(f[0], "error"))
            continue;
        struct playlist *p = &pl[n];
        snprintf(p->id, sizeof p->id, "%s", f[0]);
        snprintf(p->songs, sizeof p->songs, "%s", f[1]);
        snprintf(p->name, sizeof p->name, "%s", f[2]);
        p->count = 0;
        for (const char *t = f[1]; (*t >= '0' && *t <= '9') || *t == ',' || *t == '.'; t++)
            if (*t >= '0')
                p->count = p->count * 10 + *t - '0';
        snprintf(items[n].label, sizeof items[n].label, "%s", p->name);
        items[n].note[0] = 0;
        if (p->count)
            snprintf(items[n].note, sizeof items[n].note, "%d", p->count);
        n++;
    }
    if (!n) {
        message(IR_SYM_INFO, "Playlists", "No playlists\n\nThis account has none saved.", 3500);
        return;
    }
    while ((k = choose("Playlists", items, n, &sel, 0)) >= 0)
        playlist_page(&pl[k]);
}

/* ---- Home ----------------------------------------------------------------- */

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
    int sel = 0, k;

    for (;;) {
        char who[64];
        int signed_in = check_signed_in(who, sizeof who), n = 0;
        struct item it[4];

        /* Signed out, sign-in is the first action: the owner asked for a
         * login flow before search and playlists, while public search remains
         * one row below for anyone who does not want an account. */
        if (!signed_in)
            it[n++] = (struct item){ "Sign In", "", 'i' };
        it[n++] = (struct item){ "Search", "", 's' };
        it[n++] = (struct item){ "Playlists", "", 'p' };
        if (signed_in)
            it[n++] = (struct item){ "Sign Out", "", 'o' };
        it[n++] = (struct item){ "Update Library", "", 'y' };

        k = choose("YouTube Music", it, n, &sel, 1);
        if (k < 0) {
            if (new_songs)
                library_update(0);
            return;
        }
        switch (it[k].tag) {
        case 'i': sign_in_page(); break;
        case 's': search_page(); break;
        case 'p':
            if (!signed_in)
                sign_in_page();
            if (check_signed_in(who, sizeof who))
                playlists_page();
            break;
        case 'o':
            if (!ask("YouTube Music", "Sign out of YouTube Music?\n\nThe songs you downloaded stay on your iPod.",
                     "Sign Out", "Cancel"))
                break;
            char out[256] = "";
            yt_ctl(out, sizeof out, 0, "auth-logout", NULL, NULL, NULL, NULL);
            break;
        default: library_update(1); break;
        }
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    iridium_tz_apply();
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    test_dir = getenv("IRIDIUM_YT_TEST");
    test_keys = getenv("IRIDIUM_YT_KEYS");
    snprintf(state_dir, sizeof state_dir, "%s", tool_path("IRIDIUM_YT_STATE_DIR", "/data/iridium"));
    snprintf(queue_dir, sizeof queue_dir, "%s/ytmusic/song.page", state_dir);
    setenv("IRIDIUM_YT_OUTDIR", queue_dir, 1);      /* where the tool puts a song */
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
