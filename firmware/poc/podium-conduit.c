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
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/i2c-dev.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "podium-ui-font.h"
#include "podium-button-glyphs.h"
#include "iridium-charset.h"
#include "iridium-click.h"
#include "iridium-inputs.h"
#include "iridium-volume.h"
#include "iridium-theme.h"
#include "iridium-osos.h"
#include "iridium-scaler.h"
#include "iridium-overlay.h"

#define PANEL_PATH "/dev/fb0"
#define EMULATOR_PATH "/usr/bin/podium-emulator"
/* The stock player and the watcher that brings the panel back on a Menu hold. */
#define REBORN_BIN "/usr/bin/reborn"
#define REBORN_HELPER "/usr/bin/podium-reborn"
#define DESKTOP_TOOL "/usr/bin/iridium-desktop"     /* the desktop's launcher */
#define DESKTOP_STORAGE_TOOL "/usr/bin/iridium-desktop-storage"
#define DESKTOP_ROOT "/data/iridium/desktop"        /* its own Alpine root */
#define MERGED_PKG_ROOT "/run/iridium/desktop-root" /* MicroSD overlayfs desktop root */
#define PKG_APK DESKTOP_ROOT "/sbin/apk"            /* Alpine's package keeper */
#define PKG_DB DESKTOP_ROOT "/lib/apk/db/installed" /* the installed-package database */
#define MERGED_PKG_DB MERGED_PKG_ROOT "/lib/apk/db/installed"
#define APK_DB_CACHE "/data/iridium/apk-installed.db"
#define DESKTOP_STORAGE_IMG "/media/sd/.iridium/desktop-storage.img"
#define PKG_MAX 32768                              /* cached repository packages */
#define PKG_INSTALLED_MAX 2048
#define IRIDIUM_STATE "/data/iridium"               /* Iridium's settings */
#define BACKLIGHT_PATH "/sys/class/backlight/y2-backlight/brightness"
/* The Wi-Fi and USB SSH switches. podium-flags owns the flag files and the
 * rules between them (ssh_no, ssh_wifi_no, ssh_usb_no and the ssh_on recovery
 * file), and the Quick Menu changes them through the same commands, so the two
 * menus cannot disagree. The flags watcher applies a change within two
 * seconds. Defined beside the toggles, after run_capture(). */
#define FLAGS_TOOL "/usr/bin/podium-flags"
static void ssh_switches(int *wifi, int *usb);

/* Wi-Fi SSH while a vPod guest owns the USB port. A guest session has no USB
 * SSH (the guest's own USB stack is on that port), so this is the route a
 * developer uses to watch a sync or debug a firmware; it is off by default,
 * because a regular player should not stay reachable over Wi-Fi while a
 * firmware runs. podium-flags applies the file within two seconds. */
#define WIFI_GUEST_FLAG "/data/podium/flags/manual/wifi_ssh_guest"
static int wifi_guest_on(void)
{
    return access(WIFI_GUEST_FLAG, F_OK) == 0;
}

/* Keep the guest awake while the player is on USB or charger power. A Classic
 * guest sleeps on its own idle timer, which leaves a test or a capture looking
 * at a dark panel; the flag makes the front end send one still wheel touch per
 * period, so the guest stays up with no menu movement and no extra SoC work.
 * Off by default: a real iPod sleeps, and the setting exists for testing. */
#define KEEP_AWAKE_FLAG "/data/podium/flags/manual/keep_awake_usb"
static int keep_awake_on(void)
{
    return access(KEEP_AWAKE_FLAG, F_OK) == 0;
}

/* Persistent performance flags shared with the front end and iridium-ctld.
 * A missing file uses the given default (extra Classic RAM on, GPU presenter
 * off, matching podium-emulator); an explicit 0/off/no/false turns the flag
 * off and an explicit 1/on/yes/true turns it on. */
static int file_flag_on(const char *path, int on_by_default)
{
    char buf[16] = "";
    FILE *f = fopen(path, "re");
    if (!f)
        return on_by_default;
    if (!fgets(buf, sizeof buf, f))
        buf[0] = 0;
    fclose(f);
    char *p = buf;
    while (*p == ' ' || *p == '\t')
        p++;
    int c0 = tolower((unsigned char)p[0]);
    int c1 = tolower((unsigned char)p[1]);
    if (c0 == '0' || c0 == 'n' || c0 == 'f' || (c0 == 'o' && c1 == 'f'))
        return 0;
    return 1;
}
static int click_enabled(void);
/* The vPod's name, as iTunes sees it. Read from the card at selector start
 * and cached in /data/iridium/vpod-name while a guest owns the drive. */
static char vpod_name_cache[128];
static int vpod_name_known;
static int onboarding_offered;
/* What the last onboarding page asked for: a system index to start now,
 * ONBOARDING_MENU to open the Iridium menu instead of auto-starting once,
 * or -1 for nothing. Read and cleared by onboarding_take(). */
#define ONBOARDING_MENU (-3)
static int onboarding_next = -1;
/* Set by Settings > Reset > Set up again: onboarding asks every question
 * even though the card already names the iPod. */
static int onboarding_force;
static int card_profile_at_boot;
static int card_setup_announced;
static int network_online(void);
static void profile_save_host(void);
static void profile_save_guest(void);
static void profile_forget_guest(void);
static int write_text_atomic(const char *path, const char *text);
static const char *sd_block_name(char *buf, size_t size);
static void trim_name(char *s);
#define LOG_PATH "/data/podium/logs/conduit.log"
/* The selector writes the chosen guest here; the emulator reads it. */
#define MODE_FILE "/data/podium/mode"

/* The Classic guest's image. Its presence is what puts the RepriseOS row in
 * the list: the front end boots that file with the Classic SoC model. */
#define CLASSIC_REPRISE "/data/podium/guest/classic/reprise.bin"
/* Apple's unmodified 2.0.5 image: the third guest row on a triple-boot image. */
#define CLASSIC_OSOS "/data/podium/guest/classic/osos-2.0.5.body"
#define POWER_STATE_PATH "/run/y2/power.json"
/* With a remembered mode and no input, the selector continues after this. */
#define SELECT_TIMEOUT_MS 3000
/* Present (empty file): continue into the remembered system by itself at
 * power-on. Absent (the default): the selector waits for a choice. The
 * Play/Pause on the selector turns it on and off. */
#define AUTOBOOT_FILE "/data/podium/autoboot"
/* Written by the desktop (its menu, its panel launchers, iridium-switch) to
 * ask for another experience when the session ends. One start only. */
#define NEXT_MODE_FILE "/data/podium/next-mode"
/* Present: the desktop starts at power-on with its first account instead of
 * asking for a password. The player is a personal device and the desktop is
 * its own account database; the Settings row that turns this off is the
 * same one that sets the desktop password. */
#define AUTOLOGIN_FILE IRIDIUM_STATE "/autologin"
/* The storage split's files: the request the next start applies (the vPod
 * share in percent) and the result it leaves (one line, shown once). */
#define SPLIT_TOOL "/usr/bin/iridium-split"
#define SPLIT_REQUEST "/data/podium/split-request"
#define SPLIT_RESULT "/data/podium/split-result"
/* Setup in progress: the answers and the player chosen before the restart
 * that stages the card. Removed only when onboarding finishes. */
#define ONBOARDING_FILE "/data/podium/onboarding"

/* RepriseOS extension install. The online updater is a python3 script and
 * this image ships no python3 (measured 2026-12-15); iridium-reprise-update.sh
 * is the shell updater that downloads, verifies and installs the release
 * without python3, and iridium-reprise-sync installs the seeded set. */
static int have_python3(void) { return access("/usr/bin/python3", X_OK) == 0; }
static int reprise_shell_update(void) { return access("/usr/bin/iridium-reprise-update.sh", X_OK) == 0; }
static int reprise_online_update(void) {
    return reprise_shell_update() ||
           (have_python3() && access("/usr/bin/iridium-reprise-update", X_OK) == 0);
}
static const char *reprise_update_cmd(void) {
    return reprise_shell_update() ? "/usr/bin/iridium-reprise-update.sh --update 2>&1"
                                  : "/usr/bin/iridium-reprise-update --update 2>&1";
}
static int reprise_sync_tool(void) { return access("/usr/bin/iridium-reprise-sync", X_OK) == 0; }
static int reprise_update_available(void) { return reprise_online_update() || reprise_sync_tool(); }

/* Present: the next start goes straight into the remembered system, once
 * (written by podium-usbd when USB disk mode ends). */
#define RESUME_FILE "/run/podium-resume"
#define USB_RESTORE_REQ "/run/podium/usb-restore-request"
#define USB_UPDATE_REQ "/run/podium/usb-update-request"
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
    long long opened_us;   /* wall clock at open, in evdev's time base */
};

/* Set when SIGTERM/SIGINT arrives; the main loop checks it at safe points. */
static volatile sig_atomic_t stop_requested;
/* Set when SIGUSR1 arrives (e.g. from iridium-vncd for on-demand desktop). */
static volatile sig_atomic_t wake_next_mode;

/* Record a stop request without doing work in the signal handler. */
static void on_stop(int signo)
{
    (void)signo;
    stop_requested = 1;
}

/* Interrupt selector polling cleanly so main() re-checks NEXT_MODE_FILE. */
static void on_wake(int signo)
{
    (void)signo;
    wake_next_mode = 1;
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
    /* Ensure fbdev scanout is unblanked and active after DRM splash teardown. */
    int bfd = open("/sys/class/graphics/fb0/blank", O_WRONLY | O_CLOEXEC);
    if (bfd >= 0) {
        if (write(bfd, "0\n", 2) < 0) { /* best effort */ }
        close(bfd);
    }
    /* Restore panel backlight if a exiting guest/DRM handoff left it at 0. */
    int blfd = open(BACKLIGHT_PATH, O_RDWR | O_CLOEXEC);
    if (blfd >= 0) {
        char bbuf[16] = {0};
        ssize_t bn = read(blfd, bbuf, sizeof(bbuf) - 1);
        if (bn <= 0 || atoi(bbuf) <= 0) {
            char lvl[16];
            int ln = snprintf(lvl, sizeof(lvl), "32\n");
            lseek(blfd, 0, SEEK_SET);
            if (write(blfd, lvl, (size_t)ln) < 0) { /* best effort */ }
        }
        close(blfd);
    }
    var.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    ioctl(p->fd, FBIOPUT_VSCREENINFO, &var);
    return 0;
}

/* Release the framebuffer mapping. The next panel_open takes a fresh one,
 * which is what makes the handoff back from Reborn's DRM modeset safe. */
static void panel_close(struct panel *p)
{
    if (p->mem)
        munmap(p->mem, p->size);
    if (p->fd >= 0)
        close(p->fd);
    p->fd = -1;
    p->mem = NULL;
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
    struct timeval tv;
    gettimeofday(&tv, NULL);
    in->opened_us = (long long)tv.tv_sec * 1000000 + tv.tv_usec;

    for (int i = 0; i < MAX_INPUTS; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        memset(name, 0, sizeof(name));
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        /* A Bluetooth audio device's AVRCP node is the speaker's keypad, not
         * this player's: its Back must not move the selector (see
         * iridium-inputs.h). */
        if (!iridium_input_is_own(fd, name)) {
            logline("input %s: %s (a Bluetooth device's keys; ignored)", path, name);
            close(fd);
            continue;
        }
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
struct system { char label[24], detail[24], mode[48]; };

/* The list: the iPod software, stock Rockbox, every other Rockbox build
 * installed in ROCKBOX_BUILDS (a folder <id> with rockbox.bin; its "label"
 * file gives the label on the first line and the description on the
 * second), then Linux. Built once by systems_scan(). */
#define ROCKBOX_BUILDS "/data/podium/rb"
#define MAX_SYSTEMS 12
static struct system SYSTEMS[MAX_SYSTEMS];
static int N_SYSTEMS;

/* The experience a package was built for, read from /data/podium/experience:
 * key=value lines written by the builder (docs/EXPERIENCES.md). A missing
 * file means the full Iridium selector, so an older package is unchanged.
 * `single` names the system to boot straight into; `systems` limits what the
 * menu may offer; `desktop`/`reborn` remove what a firmware-only package did
 * not stage, including the VNC rows. */
#define EXPERIENCE_FILE "/data/podium/experience"
static char xp_single[48];     /* mode to start at power-on, empty for the selector */
static char xp_label[24];      /* its name on the Restart row */
static char xp_systems[160];   /* comma list of allowed modes, empty for every one */
static int xp_desktop = 1;     /* the desktop (and its VNC settings) is present */
static int xp_reborn = 1;      /* Reborn is present */
/* Feature switches chosen in the builder (docs/EXPERIENCES.md, "Features").
 * A sealed firmware turns these off: the rows disappear from the menu and
 * the services they would start never run. Each defaults to on, so a
 * contract written before these keys existed keeps the full Iridium menu. */
static int xp_remote = 1;      /* SSH and VNC may be turned on */
static int xp_packages = 1;    /* the desktop's package keeper is offered */
static int xp_youtube = 1;     /* the YouTube downloader is offered */
static int xp_wireless = 1;    /* AirPlay/DLNA/Cast audio streaming is offered */

/* Read the experience contract. Called once before the first systems_scan(),
 * because the scan filters the list. A malformed line is ignored rather than
 * fatal: an unreadable contract must not leave a player with no system. */
static void experience_load(void)
{
    FILE *f = fopen(EXPERIENCE_FILE, "re");
    if (!f)
        return;
    char line[200];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#')
            continue;
        *eq = 0;
        char *value = eq + 1;
        value[strcspn(value, "\r\n")] = 0;
        if (strcmp(line, "single") == 0)
            snprintf(xp_single, sizeof(xp_single), "%s", value);
        else if (strcmp(line, "label") == 0)
            snprintf(xp_label, sizeof(xp_label), "%s", value);
        else if (strcmp(line, "systems") == 0)
            snprintf(xp_systems, sizeof(xp_systems), "%s", value);
        else if (strcmp(line, "desktop") == 0)
            xp_desktop = strcmp(value, "no") != 0;
        else if (strcmp(line, "reborn") == 0)
            xp_reborn = strcmp(value, "no") != 0;
        else if (strcmp(line, "remote") == 0)
            xp_remote = strcmp(value, "no") != 0;
        else if (strcmp(line, "packages") == 0)
            xp_packages = strcmp(value, "no") != 0;
        else if (strcmp(line, "youtube") == 0)
            xp_youtube = strcmp(value, "no") != 0;
        else if (strcmp(line, "wireless") == 0)
            xp_wireless = strcmp(value, "no") != 0;
    }
    fclose(f);
}

/* Two mode names that start the same system. "ipod" is the Classic guest:
 * packages and saved selections written before the Classic row say "ipod",
 * so a reprise row must match them and the reverse. */
static int same_experience(const char *a, const char *b)
{
    return !strcmp(a, b) ||
           (!strcmp(a, "ipod") && !strcmp(b, "reprise")) ||
           (!strcmp(a, "reprise") && !strcmp(b, "ipod"));
}

/* Whether the experience allows a mode. A list entry matches the mode whole
 * or as the prefix before ':' ("rockbox" allows "rockbox:podbox"), so a
 * package can allow every build of a fork without naming each id. */
static int experience_allows(const char *mode)
{
    if (!xp_systems[0])
        return 1;
    char list[sizeof(xp_systems)];
    snprintf(list, sizeof(list), "%s", xp_systems);
    for (char *tok = strtok(list, ","); tok; tok = strtok(NULL, ",")) {
        size_t n = strlen(tok);
        if (n && strncmp(mode, tok, n) == 0 && (mode[n] == 0 || mode[n] == ':'))
            return 1;
        if (same_experience(tok, mode))
            return 1;
    }
    return 0;
}

/* Say what the package asked for, once per start, so a log answers "why is
 * this system first" without reading /data/podium by hand. */
static void experience_log(void)
{
    if (!xp_single[0] && !xp_systems[0] && xp_desktop && xp_reborn &&
        xp_remote && xp_packages && xp_youtube && xp_wireless)
        return;      /* the full selector: nothing to explain */
    logline("experience: single=%s label=%s systems=%s desktop=%d reborn=%d "
            "remote=%d packages=%d youtube=%d wireless=%d",
            xp_single[0] ? xp_single : "(selector)", xp_label, xp_systems,
            xp_desktop, xp_reborn, xp_remote, xp_packages, xp_youtube, xp_wireless);
}
/* The account the desktop login accepted (set by the selector). */
static char desktop_user[32];

/* Add one entry to the list (ignored when the list is full). */
static void system_add(const char *label, const char *detail, const char *mode)
{
    if (N_SYSTEMS >= MAX_SYSTEMS)
        return;
    struct system *s = &SYSTEMS[N_SYSTEMS++];
    snprintf(s->label, sizeof(s->label), "%s", label);
    snprintf(s->detail, sizeof(s->detail), "%s", detail);
    snprintf(s->mode, sizeof(s->mode), "%s", mode);
}

/* Build the list. Builds are listed in name order; a folder whose name is
 * not a plain id (letters, digits, '-') or that has no rockbox.bin is
 * skipped. */
static void systems_scan(void)
{
    struct dirent **names = NULL;
    int n;

    N_SYSTEMS = 0;
    /* The rows follow the installed images: RepriseOS at the top, Rockbox
     * next, then Apple's unmodified iPod Classic at the bottom of a
     * triple-boot image. Each row boots with the S5L8702 Classic model and
     * its own image. A player without the Classic images keeps the older
     * Video selection instead of offering a row that starts nothing. */
    int has_reprise = access(CLASSIC_REPRISE, R_OK) == 0;
    int has_retail = access(CLASSIC_OSOS, R_OK) == 0;
    if (has_reprise)
        system_add("RepriseOS", "Classic 2.0.5", "reprise");
    else if (!has_retail)
        system_add("iPod", "", "ipod");
    /* The Rockbox row is the 6G build's own image whenever it is installed:
     * the image is a second-stage binary for this SoC, so a Video build cannot
     * stand in for it. Only the 6G build is listed, and the loop below skips
     * that id so the same build is not offered twice. */
    int rockbox_6g = access(ROCKBOX_BUILDS "/ipod6g/rockbox.bin", R_OK) == 0;
    /* One row, naming the build it starts: the 6G build when it is installed
     * (its label file reads "Rockbox 6G"), the stock image otherwise. */
    system_add(rockbox_6g ? "Rockbox 6G" : "Rockbox", rockbox_6g ? "Classic 4.0" : "4.0",
               rockbox_6g ? "rockbox:ipod6g" : "rockbox");
    n = scandir(ROCKBOX_BUILDS, &names, NULL, alphasort);
    for (int i = 0; i < n; i++) {
        const char *id = names[i]->d_name;
        char path[160], text[96] = {0}, mode[48];
        /* "stock" is podium-rbview's view of the stock build, which is
         * already the Rockbox row above: listing it showed one build twice. */
        if (id[0] != '.' && strlen(id) <= 32 && strcmp(id, "stock") != 0 &&
            !rockbox_6g &&
            strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(id)) {
            snprintf(path, sizeof(path), ROCKBOX_BUILDS "/%s/rockbox.bin", id);
            if (access(path, R_OK) == 0) {
                char *label = (char *)id, *detail = "";
                snprintf(path, sizeof(path), ROCKBOX_BUILDS "/%s/label", id);
                int fd = open(path, O_RDONLY | O_CLOEXEC);
                if (fd >= 0) {
                    ssize_t got = read(fd, text, sizeof(text) - 1);
                    close(fd);
                    if (got > 0) {
                        text[got] = 0;
                        char *nl = strchr(text, '\n');
                        if (nl) {
                            *nl = 0;
                            detail = nl + 1;
                            detail[strcspn(detail, "\r\n")] = 0;
                        }
                        if (text[0])
                            label = text;
                    }
                }
                snprintf(mode, sizeof(mode), "rockbox:%s", id);
                system_add(label, detail, mode);
            }
        }
        free(names[i]);
    }
    free(names);
    if (has_retail)
        system_add("iPod Classic", "Retail OS 2.0.5", "classic");
    /* "linux" stays the stored mode of Reborn, so a remembered choice from
     * an older menu still starts it. A firmware-only package hides it. */
    if (xp_reborn)
        system_add("Reborn", "Music player", "linux");
    if (xp_desktop && access(DESKTOP_TOOL, X_OK) == 0 &&
        access(DESKTOP_ROOT "/usr/bin/Xorg", X_OK) == 0)
        system_add("Desktop", "LXDE", "desktop");
    /* Keep only what this package was built to start. The copy is in place,
     * so a filtered entry leaves no hole behind. */
    int kept = 0;
    for (int i = 0; i < N_SYSTEMS; i++)
        if (experience_allows(SYSTEMS[i].mode))
            SYSTEMS[kept++] = SYSTEMS[i];
    N_SYSTEMS = kept;
}

/* Milliseconds on the monotonic clock. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Whether a system update waits for its first start to confirm it: the
 * update journal (/data/updates/state.json) says PendingHealth. The updater
 * confirms an update only when Reborn draws and reports itself healthy, and
 * restores the previous system when it never does, so that start goes to
 * Reborn instead of the menu (leaving Reborn then shows the menu). */
static int update_pending(void)
{
    char text[4096] = {0};
    int fd = open("/data/updates/state.json", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    return n > 0 && strstr(text, "\"PendingHealth\"") != NULL;
}

/* Index of the system whose mode is name, or -1. */
static int system_index(const char *name)
{
    for (int i = 0; i < N_SYSTEMS; i++)
        if (strcmp(SYSTEMS[i].mode, name) == 0)
            return i;
    /* "rockbox:<id>" names one build of a family ("--single rockbox:podbox").
     * The exact mode wins above; this prefix rule matches the one
     * experience_allows() uses for --systems. */
    for (int i = 0; i < N_SYSTEMS; i++) {
        size_t n = strlen(SYSTEMS[i].mode);
        if (n && strncmp(name, SYSTEMS[i].mode, n) == 0 && name[n] == ':')
            return i;
    }
    return -1;
}

/* Index of the remembered system, or -1 when none is stored. */
static int mode_remembered(void)
{
    char text[64] = {0};
    int fd = open(MODE_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    text[strcspn(text, "\r\n")] = 0;      /* exact: "rockbox" is not "rockbox:<id>" */
    for (int i = 0; n > 0 && i < N_SYSTEMS; i++)
        if (strcmp(text, SYSTEMS[i].mode) == 0)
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

/* Discard queued events: keys pressed in a guest must not drive the selector. */
static void inputs_drain(struct inputs *in)
{
    struct input_event events[16];
    for (int i = 0; i < in->count; i++)
        while (read(in->fd[i], events, sizeof(events)) > 0)
            ;
}

static void inputs_close(struct inputs *in)
{
    for (int i = 0; i < in->count; i++) {
        if (in->fd[i] >= 0) {
            close(in->fd[i]);
            in->fd[i] = -1;
        }
    }
    in->count = 0;
}

static unsigned char key_released_state[KEY_MAX / 8 + 1];
static int key_queue[64];
static int key_q_head, key_q_count;

static void key_press_reset(void)
{
    memset(key_released_state, 0, sizeof(key_released_state));
    key_q_head = 0;
    key_q_count = 0;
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

/* ---- Home screen ----
 *
 * An iPod-style menu: a title bar with the battery, full-width rows, a blue
 * bar on the selected row, a chevron on rows that open another screen. The
 * wheel moves, Center opens, Menu goes back. Screens:
 *
 *   Home   the systems (iPod, Rockbox, installed Rockbox builds, Linux),
 *          then Tools and Help
 *   Tools  Wi-Fi, Bluetooth, auto-start, and the drive tools
 *   Help   button combinations and rescue
 *
 * Everything is drawn into an off-screen picture (ui.back) and copied to
 * the panel in one step, so a redraw never flickers. Text uses the
 * anti-aliased Source Sans 3 tables of podium-ui-font.h. */

/* Colours (0xRRGGBB) from the active Light or Dark palette (iridium-theme.h).
 * Dark mode matches the Remote VNC hardware panel (#0E1117 base) and switches
 * automatically at local sundown/sunrise unless pinned in Settings. */
#define UI_GROUND        (iridium_theme_current()->ground)
#define UI_INK           (iridium_theme_current()->ink)
#define UI_INK_SOFT      (iridium_theme_current()->ink_soft)      /* values on the right, help text */
#define UI_INK_OFF       (iridium_theme_current()->ink_off)       /* rows that cannot be chosen now */
#define UI_BAR_TOP       (iridium_theme_current()->bar_top)       /* the title bar, a soft vertical gradient */
#define UI_BAR_BOTTOM    (iridium_theme_current()->bar_bottom)
#define UI_BAR_RULE      (iridium_theme_current()->bar_rule)
#define UI_SEL_TOP       (iridium_theme_current()->sel_top)       /* the selected row's bar */
#define UI_SEL_BOTTOM    (iridium_theme_current()->sel_bottom)
#define UI_ON_SEL        (iridium_theme_current()->on_sel)
#define UI_FOOT          (iridium_theme_current()->foot)
#define UI_FIELD         (iridium_theme_current()->field)
#define UI_ROW_DIV       (iridium_theme_current()->row_div)
#define UI_ACCENT        (iridium_theme_current()->accent)
#define UI_BAR_INK       (iridium_theme_is_dark() ? 0xE8E8E8u : 0x000000u)

#define UI_TITLE_H       20             /* OSOS 320x20 title bar */
#define UI_ROW_H         28             /* Classic list row at 240p */
#define UI_PAD           12             /* left and right text inset */
#define UI_FOOT_H        24             /* footer / hint strip */
#define UI_TITLE_BASE    14             /* title baseline inside the 20 px bar */
#define UI_ROW_BASE      20             /* row text baseline inside a 28 px row */
#define UI_SMALL_BASE    18             /* small right-hand value baseline in a row */

static struct {
    uint32_t *back;                     /* 320x240, 0xRRGGBB */
    int w, h;
} ui;

static struct surface ui_scale_surface;
static uint32_t ui_scale_out[480 * 360];

/* Every Iridium screen is drawn at 320x240 and presented through the guest's
 * own scaler/sharpening/contrast path with the shared upscale toggle. */
static int ui_open(const struct panel *p)
{
    (void)p;
    if (ui.back)
        return 0;
    ui.w = IR_UI_W;
    ui.h = IR_UI_H;
    ui.back = calloc((size_t)ui.w * (size_t)ui.h, sizeof(uint32_t));
    return ui.back ? 0 : -1;
}

/* Copy the picture to the panel (32 or 16 bits per pixel). */
static void ui_present(const struct panel *p)
{
    if (!ui.back)
        return;
    int upscale = ir_upscale_setting();
    int enhance = ir_enhance_setting();
    if (p->bpp == 32 && p->mem) {
        struct ir_scale_out o = { (uint32_t *)p->mem, p->width, p->height, p->stride };
        ir_present_240p(&o, ui.back, &ui_scale_surface, upscale, enhance);
    } else if (p->mem) {
        struct ir_scale_out o = { ui_scale_out, 480, 360, 480 * 4 };
        ir_present_240p(&o, ui.back, &ui_scale_surface, upscale, enhance);
        int w = p->width < 480 ? p->width : 480;
        int h = p->height < 360 ? p->height : 360;
        for (int y = 0; y < h; y++) {
            if (p->bpp == 32) {
                memcpy(p->mem + (size_t)y * p->stride, ui_scale_out + (size_t)y * 480,
                       (size_t)w * 4);
            } else if (p->bpp == 16) {
                uint16_t *row = (uint16_t *)(p->mem + (size_t)y * p->stride);
                for (int x = 0; x < w; x++)
                    row[x] = (uint16_t)pixel_value(p, ui_scale_out[(size_t)y * 480 + x]);
            }
        }
    }
    struct fb_var_screeninfo var;
    if (p->fd >= 0 && ioctl(p->fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(p->fd, FBIOPAN_DISPLAY, &var);
    }
}

/* Fill a rectangle, clipped. */
static void ui_fill(int x, int y, int w, int h, uint32_t rgb)
{
    for (int r = y < 0 ? 0 : y; r < y + h && r < ui.h; r++)
        for (int c = x < 0 ? 0 : x; c < x + w && c < ui.w; c++)
            ui.back[(size_t)r * ui.w + c] = rgb;
}

/* Mix colour b into a by alpha (0-255). */
static uint32_t ui_mix(uint32_t a, uint32_t b, unsigned alpha)
{
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned ca = (a >> shift) & 0xff, cb = (b >> shift) & 0xff;
        out |= ((ca * (255 - alpha) + cb * alpha + 127) / 255) << shift;
    }
    return out;
}

/* Fill a rectangle with a vertical gradient from top to bottom colour. */
static void ui_vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int r = 0; r < h; r++)
        ui_fill(x, y + r, w, 1, ui_mix(top, bottom, h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0));
}

/* Blend one pixel of colour rgb at coverage alpha. */
static void ui_blend(int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= ui.w || y >= ui.h || !alpha)
        return;
    uint32_t *px = &ui.back[(size_t)y * ui.w + x];
    *px = ui_mix(*px, rgb, alpha);
}

/* The width of text in font f, px. */
static int ui_text_width(const struct ui_font *f, const char *text)
{
    int w = 0;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++)
        if (*c >= 32 && *c <= 126)
            w += f->glyphs[*c - 32].advance;
    return w;
}

/* Draw text with its baseline at y, from x; at most max_w px wide (text
 * that is longer ends in "..."). Returns the x after it. */
static int ui_text(const struct ui_font *f, int x, int y, const char *text, uint32_t rgb, int max_w)
{
    int end = x + max_w;
    int cut = ui_text_width(f, text) > max_w ? end - ui_text_width(f, "...") : end;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        if (*c < 32 || *c > 126)
            continue;
        const struct ui_glyph *g = &f->glyphs[*c - 32];
        if (x + g->advance > cut) {
            if (cut < end)                  /* the rest does not fit: an ellipsis */
                return ui_text(f, x, y, "...", rgb, end - x);
            break;
        }
        const uint8_t *cov = f->data + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int col = 0; col < g->w; col++)
                ui_blend(x + g->left + col, y + g->top + r, rgb, cov[r * g->w + col]);
        x += g->advance;
    }
    return x;
}

/* ---- hardware button glyphs (from y1-community/solar) ---- */
struct ui_hint { int glyph; const char *label; };

static int ui_hint_width(const struct ui_hint *h, int n, int gap)
{
    int w = 0;
    for (int i = 0; i < n; i++)
        w += UI_BTN[h[i].glyph].w + 5 + ui_text_width(&UI_SMALL, h[i].label);
    return w + gap * (n > 0 ? n - 1 : 0);
}

/* Draw one centred line of glyph + label prompts, top at y_top. */
static void ui_hint_row(const struct ui_hint *h, int n, int y_top, uint32_t rgb)
{
    int gap = 16, total = ui_hint_width(h, n, gap);
    if (total > ui.w - 2 * UI_PAD) {
        gap = 8;
        total = ui_hint_width(h, n, gap);
    }
    int x = (ui.w - total) / 2;
    if (x < UI_PAD)
        x = UI_PAD;
    for (int i = 0; i < n; i++) {
        const struct ui_btn_glyph *g = &UI_BTN[h[i].glyph];
        for (int r = 0; r < g->h; r++)
            for (int c = 0; c < g->w; c++)
                ui_blend(x + c, y_top + r, rgb, g->data[r * g->w + c]);
        x += g->w + 5;
        int tw = ui_text_width(&UI_SMALL, h[i].label);
        ui_text(&UI_SMALL, x, y_top + 13, h[i].label, rgb, tw + 1);
        x += tw + gap;
    }
}

/* A chevron (">") centred on (x, cy), the sign of a row that opens a
 * screen: two 2 px strokes meeting at the right. Shared with the Quick Menu
 * and YouTube Music rows so every Iridium list draws the same glyph. */
static void ui_chevron(int x, int cy, uint32_t rgb)
{
    ir_osos_chevron(ui.back, ui.w, ui.h, x, cy, rgb);
}

/* The title bar: real OSOS StatusBarWhite gradient, title left aligned like
 * an iPod Classic, and the OSOS battery gauge at the right. */
static void ui_title_bar(const char *title)
{
    int pct, charging;
    ir_osos_battery_state(&pct, &charging);
    ir_osos_titlebar(ui.back, ui.w, UI_TITLE_H, iridium_theme_is_dark());
    ui_text(&UI_TITLE, UI_PAD, UI_TITLE_BASE, title, UI_BAR_INK, ui.w - 60);
    ir_osos_battery(ui.back, ui.w, UI_TITLE_H, ui.w - UI_PAD,
                    iridium_theme_is_dark(), pct, charging);
}

/* ---- the menu model ---- */

enum row_kind {
    ROW_SYSTEM,         /* starts SYSTEMS[arg] */
    ROW_OPEN,           /* opens screen arg */
    ROW_TOOL,           /* runs tool arg */
    ROW_TWEAK,          /* toggles the tweak at index arg */
    ROW_NOTE,           /* text only: never selectable */
};
enum screen_id { SCREEN_HOME, SCREEN_TOOLS, SCREEN_PACKAGES, SCREEN_TWEAKS, SCREEN_HELP, SCREEN_SETTINGS,
                 SCREEN_DRIVE, SCREEN_SETUP };
enum tool_id { TOOL_WIFI, TOOL_BLUETOOTH, TOOL_WIRELESS, TOOL_QUICK, TOOL_USB, TOOL_YOUTUBE,
               TOOL_SSH_SHOW, TOOL_SSH_NEW,
               TOOL_AUTOSTART, TOOL_FORMAT_WIN, TOOL_FORMAT_MAC, TOOL_CARD_RESET,
               TOOL_UPDATE, TOOL_REPRISE_UPDATE,
               TOOL_REPRISE_EXTENSIONS, TOOL_REPRISE_GAMES, TOOL_GAMES,
               TOOL_THEME, TOOL_TIMEZONE, TOOL_CLICK, TOOL_SSH_TOGGLE,
               TOOL_SSH_USB, TOOL_WIFI_GUEST, TOOL_KEEP_AWAKE,
               TOOL_VNC, TOOL_VNC_MODE, TOOL_VNC_SHOW, TOOL_DESKTOP_PASSWORD,
               TOOL_RB_USB, TOOL_REPAIR, TOOL_ABOUT, TOOL_IPSW, TOOL_STORAGE, TOOL_LIBRARY,
               TOOL_FIREFOX, TOOL_PKG_BROWSE, TOOL_PKG_SEARCH, TOOL_PKG_INSTALLED,
               TOOL_PKG_UPDATE, TOOL_PKG_UPGRADE, TOOL_TWEAKS_INSTALL, TOOL_TWEAKS_APPLY,
               TOOL_SETUP_RESET, TOOL_NAME, TOOL_LABEL, TOOL_RAM, TOOL_RESET };

struct row {
    char label[40];
    char value[24];     /* right-hand text, may be empty */
    int kind, arg;
    int enabled;        /* 0: drawn dim; choosing it shows why (reason) */
    const char *reason;
};

#define MAX_ROWS 24
struct menu {
    struct row rows[MAX_ROWS];
    int n;
    const char *title;
};

/* Append a row; returns it (or a scratch row when the menu is full). */
static struct row *menu_add(struct menu *m, const char *label, const char *value, int kind, int arg)
{
    static struct row scratch;
    struct row *r = m->n < MAX_ROWS ? &m->rows[m->n++] : &scratch;
    memset(r, 0, sizeof(*r));
    snprintf(r->label, sizeof(r->label), "%s", label);
    snprintf(r->value, sizeof(r->value), "%s", value ? value : "");
    r->kind = kind;
    r->arg = arg;
    r->enabled = kind != ROW_NOTE;
    return r;
}

/* 1 when the vPod drive is Mac-formatted (Apple partition map, a GPT with
 * an HFS+ partition, or an MBR partition of type 0xAF). Rockbox cannot use
 * such a drive; the iPod software can. */
static int drive_is_mac(void)
{
    char path[128] = {0};
    uint8_t s[1024];
    int fd = open("/run/podium-drive", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, path, sizeof(path) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    path[strcspn(path, "\r\n")] = 0;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    n = pread(fd, s, sizeof(s), 0);
    int mac = 0;
    if (n == (ssize_t)sizeof(s)) {
        if (s[512] == 'P' && s[513] == 'M')                     /* Apple partition map entry */
            mac = 1;
        else if (s[0] == 'E' && s[1] == 'R')                    /* Apple driver descriptor */
            mac = 1;
        else if (!memcmp(s + 512, "EFI PART", 8)) {             /* GPT: look for HFS+ */
            static const uint8_t hfs[16] = { 0x00, 0x53, 0x46, 0x48, 0x00, 0x00, 0xAA, 0x11,
                                             0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC };
            uint8_t e[128 * 4];
            if (pread(fd, e, sizeof(e), 1024) == (ssize_t)sizeof(e))
                for (int i = 0; i < 4; i++)
                    if (!memcmp(e + i * 128, hfs, 16))
                        mac = 1;
        } else if (s[510] == 0x55 && s[511] == 0xAA) {
            for (int i = 0; i < 4; i++)
                if (s[446 + i * 16 + 4] == 0xAF)
                    mac = 1;
        }
    }
    /* A card's vPod partition is a whole iPod disk. Disk Utility normally
     * formats its inner data volume, leaving the outer table and firmware
     * alone, so the outer sector alone cannot answer this question. */
    uint8_t inner[1024], sig[2];
    off_t base = (off_t)32768 * 512;
    if (!mac && pread(fd, inner, sizeof inner, base) == (ssize_t)sizeof inner) {
        if (inner[0] == 'E' && inner[1] == 'R')
            mac = 1;
        else if (inner[512] == 'P' && inner[513] == 'M')
            mac = 1;
        else if (inner[510] == 0x55 && inner[511] == 0xAA)
            for (int i = 0; i < 4; i++)
                if (inner[446 + i * 16 + 4] == 0xAF)
                    mac = 1;
    }
    if (!mac && pread(fd, sig, sizeof sig, base + 1024) == (ssize_t)sizeof sig &&
        sig[0] == 'H' && (sig[1] == '+' || sig[1] == 'X'))
        mac = 1;
    close(fd);
    return mac;
}


/* ---- Tweaks: local word-patch packages ----
 * The store is a directory of packages under /data/podium/tweaks; the
 * iridium-tweaks helper owns validation, composition and the enabled marker.
 * The menu only reads the package names for display and asks the helper to
 * toggle them, so the shell tool remains the single owner of the format. */
#define TWEAK_STATE "/data/podium/tweaks"
#define MAX_TWEAKS 12
#define TWEAK_NAME_MAX 40
static char tweak_ids[MAX_TWEAKS][64];
static char tweak_names[MAX_TWEAKS][TWEAK_NAME_MAX];
static int tweak_on[MAX_TWEAKS];
static int tweak_n;

/* Read the installed package directories into the menu's small table. */
static void tweaks_scan(void)
{
    tweak_n = 0;
    DIR *d = opendir(TWEAK_STATE);
    if (!d)
        return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && tweak_n < MAX_TWEAKS) {
        char path[300], name[TWEAK_NAME_MAX] = {0};
        if (de->d_name[0] == '.' || !strcmp(de->d_name, "enabled"))
            continue;
        snprintf(path, sizeof(path), "%s/%s/manifest", TWEAK_STATE, de->d_name);
        if (access(path, F_OK) != 0)
            continue;
        snprintf(path, sizeof(path), "%s/%s/name", TWEAK_STATE, de->d_name);
        FILE *f = fopen(path, "re");
        if (f) {
            if (fgets(name, sizeof(name), f))
                name[strcspn(name, "\r\n")] = 0;
            fclose(f);
        }
        if (!name[0])
            snprintf(name, sizeof(name), "%s", de->d_name);
        snprintf(tweak_ids[tweak_n], sizeof(tweak_ids[tweak_n]), "%s", de->d_name);
        snprintf(tweak_names[tweak_n], sizeof(tweak_names[tweak_n]), "%s", name);
        snprintf(path, sizeof(path), "%s/enabled/%s", TWEAK_STATE, de->d_name);
        tweak_on[tweak_n] = access(path, F_OK) == 0;
        tweak_n++;
    }
    closedir(d);
}

/* Run the tweak helper without a shell, so a package id can never become a
 * command. Returns its exit status, or -1 if it could not start. */
static int run_tweaks(const char *a, const char *b)
{
    pid_t pid = fork();
    if (pid == 0) {
        if (b)
            execl("/usr/bin/iridium-tweaks", "iridium-tweaks", a, b, (char *)NULL);
        else
            execl("/usr/bin/iridium-tweaks", "iridium-tweaks", a, (char *)NULL);
        _exit(127);
    }
    if (pid < 0)
        return -1;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Toggle one tweak by index; the helper rebuilds the composed patch file. */
static int tweak_toggle(int i)
{
    if (i < 0 || i >= tweak_n)
        return -1;
    int st = run_tweaks("toggle", tweak_ids[i]);
    logline("conduit: tweak %s toggle status %d", tweak_ids[i], st);
    return st;
}

static int desktop_vnc_mode_is_remote(void)
{
    char b[32] = {0};
    int fd = open(IRIDIUM_STATE "/vnc-mode", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[strcspn(b, "\r\n ")] = 0;
    return strcmp(b, "remote") == 0;
}

static void toggle_desktop_vnc_mode(void)
{
    mkdir(IRIDIUM_STATE, 0755);
    const char *next = desktop_vnc_mode_is_remote() ? "mirror\n" : "remote\n";
    int fd = open(IRIDIUM_STATE "/vnc-mode", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        if (write(fd, next, strlen(next)) < 0) { /* best effort */ }
        close(fd);
    }
}

static char pkg_root[256] = DESKTOP_ROOT;

/* Active APK installed database: live SD overlay if mounted, else cached DB
 * when the SD desktop container exists, else the internal desktop root. */
static const char *pkg_db_path(void)
{
    if (access(MERGED_PKG_DB, R_OK) == 0)
        return MERGED_PKG_DB;
    if ((access("/media/sd/.iridium/desktop.img", F_OK) == 0 ||
         access(DESKTOP_STORAGE_IMG, F_OK) == 0) &&
        access(APK_DB_CACHE, R_OK) == 0)
        return APK_DB_CACHE;
    return PKG_DB;
}

/* The package screen's status lines are cheap and read only local files; the
 * APK code itself is below the page helpers. */
static int package_available(void)
{
    return access(PKG_APK, X_OK) == 0 &&
           access(DESKTOP_ROOT "/etc/apk/repositories", R_OK) == 0;
}

/* Number of package names in APK's installed database. */
static int package_installed_count(void)
{
    char line[256];
    int n = 0;
    FILE *f = fopen(pkg_db_path(), "re");
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f))
        if (line[0] == 'P' && line[1] == ':')
            n++;
    fclose(f);
    return n;
}

/* Free writable space in MiB for the desktop & APK: delegates to the MicroSD
 * overlay helper so gigabytes on /media/sd are reported instead of tiny /data. */
static int package_free_mb(void)
{
    if (access(DESKTOP_STORAGE_TOOL, X_OK) == 0) {
        FILE *fp = popen(DESKTOP_STORAGE_TOOL " free-mb 2>/dev/null", "r");
        if (fp) {
            char buf[32] = {0};
            int ok = fgets(buf, sizeof(buf), fp) != NULL;
            int rc = pclose(fp);
            if (ok && rc == 0) {
                long mb = strtol(buf, NULL, 10);
                if (mb >= 0)
                    return mb > 99999 ? 99999 : (int)mb;
            }
        }
    }
    struct statvfs st;
    if (statvfs(DESKTOP_ROOT, &st) != 0 || st.f_frsize == 0)
        return 0;
    unsigned long long bytes = (unsigned long long)st.f_bavail * st.f_frsize;
    unsigned long long mb = bytes / (1024ULL * 1024ULL);
    return mb > 99999 ? 99999 : (int)mb;
}

static void packages_page(struct panel *p, struct inputs *in, int action);

/* Build screen id into m. mac: the drive is Mac-formatted. */
static void menu_build(struct menu *m, int id, int mac)
{
    m->n = 0;
    if (id == SCREEN_HOME) {
        m->title = vpod_name_cache[0] ? vpod_name_cache : "Iridium";
        for (int i = 0; i < N_SYSTEMS; i++) {
            /* A targeted package carries only the systems it staged. The
             * contract's systems list is authoritative here as well as at
             * power-on, so a retailOS-only image never offers another
             * firmware, Reborn or the desktop. */
            if (!experience_allows(SYSTEMS[i].mode))
                continue;
            /* A single-system package keeps the menu for its extras, so the
             * one row reads Restart <firmware> instead of looking like a
             * picker with a single choice. */
            char restart[40];
            const char *label = SYSTEMS[i].label;
            if (xp_single[0] && same_experience(SYSTEMS[i].mode, xp_single)) {
                snprintf(restart, sizeof(restart), "Restart %s",
                         xp_label[0] ? xp_label : SYSTEMS[i].label);
                label = restart;
            }
            menu_add(m, label, SYSTEMS[i].detail, ROW_SYSTEM, i);
        }
        if (mac)
            menu_add(m, "Rockbox reads Mac format read-only", NULL, ROW_NOTE, 0);
        /* The update is a first-class Home row: the owner should not have to
         * know it lives under Apps & Software. */
        if (reprise_update_available() &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0)
            menu_add(m, "Update RepriseOS", reprise_online_update() ? "Wi-Fi" : "Matching set",
                     ROW_TOOL, TOOL_REPRISE_UPDATE);
        /* One row per job: radios, the vPod's drive, software, settings.
         * Each screen is reachable from here only, so nothing is listed
         * twice (2026-12-06 clean-up). */
        menu_add(m, "Wi-Fi & Bluetooth", "Audio, USB", ROW_TOOL, TOOL_QUICK);
        menu_add(m, "vPod Drive", "microSD", ROW_OPEN, SCREEN_DRIVE);
        menu_add(m, "Apps & Software", NULL, ROW_OPEN, SCREEN_TOOLS);
        menu_add(m, "Settings", NULL, ROW_OPEN, SCREEN_SETTINGS);
        menu_add(m, "Help", NULL, ROW_OPEN, SCREEN_HELP);
    } else if (id == SCREEN_TOOLS) {
        m->title = "Apps & Software";
        if (xp_youtube)
            menu_add(m, "YouTube Music", "Search/Sync", ROW_TOOL, TOOL_YOUTUBE);
        if (xp_wireless)
            menu_add(m, "Wireless audio", "AirPlay/DLNA", ROW_TOOL, TOOL_WIRELESS);
        if (access("/usr/bin/iridium-tweaks", X_OK) == 0)
            menu_add(m, "Tweaks", "Patches", ROW_OPEN, SCREEN_TWEAKS);
        if (xp_packages && package_available())
            menu_add(m, "Packages", "APK", ROW_OPEN, SCREEN_PACKAGES);
        menu_add(m, "Install iPod software", "IPSW", ROW_TOOL, TOOL_IPSW);
        if (access("/usr/bin/iridium-rbupdate", X_OK) == 0)
            menu_add(m, "Update Rockbox builds", "Wi-Fi", ROW_TOOL, TOOL_UPDATE);
        /* Update RepriseOS lives on Home only (one row per job). */
        /* The on-device manager: the guest's Extras > Extensions writes a
         * request, and this row runs the volume work on the shared drive. */
        if (access("/usr/bin/iridium-reprise-extensions", X_OK) == 0 &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0) {
            menu_add(m, "RepriseOS extensions", "Install/remove", ROW_TOOL, TOOL_REPRISE_EXTENSIONS);
            menu_add(m, "RepriseOS games", "Homebrew", ROW_TOOL, TOOL_REPRISE_GAMES);
        }
        if (access("/usr/bin/iridium-games", X_OK) == 0 &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0)
            menu_add(m, "Get Games", "Click-wheel/Homebrew", ROW_TOOL, TOOL_GAMES);
        if (xp_desktop && xp_packages && access(DESKTOP_TOOL, X_OK) == 0)
            menu_add(m, "Install Firefox", access(IRIDIUM_STATE "/firefox-installed", F_OK) == 0
                     ? "Installed" : "Wi-Fi", ROW_TOOL, TOOL_FIREFOX);
        if (access("/usr/bin/iridium-repair", X_OK) == 0 || access(IRIDIUM_STATE "/repair.sh", X_OK) == 0)
            menu_add(m, "System self-repair", "Overlay", ROW_TOOL, TOOL_REPAIR);
    } else if (id == SCREEN_DRIVE) {
        /* Everything about the microSD drive the vPod uses as its disk. */
        m->title = "vPod Drive";
        if (access(SPLIT_TOOL, X_OK) == 0)
            menu_add(m, "Set up microSD card", "Size", ROW_TOOL, TOOL_STORAGE);
        menu_add(m, "USB settings", "Computer", ROW_TOOL, TOOL_USB);
        if (access("/usr/bin/iridium-library", X_OK) == 0)
            menu_add(m, "Rebuild music library", "iTunesDB", ROW_TOOL, TOOL_LIBRARY);
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 && access("/usr/bin/mkfs.fat", X_OK) == 0)
            menu_add(m, "Erase for Windows/Linux", "FAT32", ROW_TOOL, TOOL_FORMAT_WIN);
        /* The Mac volume is made on the player, so a Mac is not needed to set
         * the card up; the row appears only when the formatter is installed. */
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 && access("/usr/sbin/mkfs.hfsplus", X_OK) == 0)
            menu_add(m, "Erase for Mac", "HFS+", ROW_TOOL, TOOL_FORMAT_MAC);
        /* The full reset: the whole card, both sides, back to new; set-up
         * and onboarding follow as for a new card. */
        if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
            menu_add(m, "Erase microSD card", "Start over", ROW_TOOL, TOOL_CARD_RESET);
        if (access("/usr/bin/iridium-rbroot", X_OK) == 0) {
            char rbpref[24] = "default";
            FILE *rf = fopen(IRIDIUM_STATE "/rb-usb-fork", "re");
            if (rf) {
                if (fgets(rbpref, sizeof(rbpref), rf))
                    rbpref[strcspn(rbpref, "\r\n \t")] = 0;
                fclose(rf);
            }
            menu_add(m, "Rockbox folder on USB", rbpref[0] ? rbpref : "default", ROW_TOOL, TOOL_RB_USB);
        }
        menu_add(m, "A Mac erases it in Finder", NULL, ROW_NOTE, 0);
    } else if (id == SCREEN_SETUP) {
        /* Initial installation after Menu+Select held for 12 s: the guest is
         * stopped, so the drive can be reset and the latest builds installed. */
        m->title = "vPod Setup";
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 &&
            access("/usr/bin/mkfs.fat", X_OK) == 0 &&
            reprise_update_available() &&
            access("/usr/bin/iridium-rbupdate", X_OK) == 0 &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0)
            menu_add(m, "Reset + install latest", "Reprise/Rockbox", ROW_TOOL, TOOL_SETUP_RESET);
        if (access(SPLIT_TOOL, X_OK) == 0)
            menu_add(m, "Storage size", "microSD", ROW_TOOL, TOOL_STORAGE);
        if (reprise_update_available() &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0)
            menu_add(m, "Update RepriseOS only", reprise_online_update() ? "Wi-Fi" : "Matching set",
                     ROW_TOOL, TOOL_REPRISE_UPDATE);
        if (access("/usr/bin/iridium-rbupdate", X_OK) == 0)
            menu_add(m, "Update Rockbox only", "Wi-Fi", ROW_TOOL, TOOL_UPDATE);
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 && access("/usr/bin/mkfs.fat", X_OK) == 0)
            menu_add(m, "Erase vPod drive", "FAT32", ROW_TOOL, TOOL_FORMAT_WIN);
        if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
            menu_add(m, "Erase microSD card", "Start over", ROW_TOOL, TOOL_CARD_RESET);
        menu_add(m, "A reset erases music on the vPod drive", NULL, ROW_NOTE, 0);
        menu_add(m, "Builds come from their sources", NULL, ROW_NOTE, 0);
    } else if (id == SCREEN_TWEAKS) {
        m->title = "Tweaks";
        tweaks_scan();
        if (!tweak_n)
            menu_add(m, "No tweaks installed", NULL, ROW_NOTE, 0);
        for (int i = 0; i < tweak_n; i++)
            menu_add(m, tweak_names[i], tweak_on[i] ? "On" : "Off", ROW_TWEAK, i);
        menu_add(m, "Install from SD card", "Tweaks/*.itweak", ROW_TOOL, TOOL_TWEAKS_INSTALL);
        menu_add(m, "Rebuild patch set", NULL, ROW_TOOL, TOOL_TWEAKS_APPLY);
        menu_add(m, "Applies at next iPod start", NULL, ROW_NOTE, 0);
    } else if (id == SCREEN_PACKAGES) {
        char value[24];
        m->title = "Packages";
        if (!package_available()) {
            menu_add(m, "Alpine packages are not available", NULL, ROW_NOTE, 0);
            menu_add(m, "Install Iridium's desktop first", NULL, ROW_NOTE, 0);
        } else {
            menu_add(m, "Browse available packages", NULL, ROW_TOOL, TOOL_PKG_BROWSE);
            menu_add(m, "Search packages", NULL, ROW_TOOL, TOOL_PKG_SEARCH);
            snprintf(value, sizeof(value), "%d", package_installed_count());
            menu_add(m, "Installed packages", value, ROW_TOOL, TOOL_PKG_INSTALLED);
            menu_add(m, "Update package lists", "Wi-Fi", ROW_TOOL, TOOL_PKG_UPDATE);
            menu_add(m, "Upgrade installed packages", "All", ROW_TOOL, TOOL_PKG_UPGRADE);
            snprintf(value, sizeof(value), "%d MB free", package_free_mb());
            menu_add(m, "Desktop storage", value, ROW_NOTE, 0);
            menu_add(m, "Packages go in the desktop", NULL, ROW_NOTE, 0);
        }
    } else if (id == SCREEN_SETTINGS) {
        char value[24];
        m->title = "Settings";
        menu_add(m, "Name", vpod_name_cache[0] ? vpod_name_cache : "iPod", ROW_TOOL, TOOL_NAME);
        {
            char label[24] = "IPOD";
            FILE *lf = fopen(IRIDIUM_STATE "/vpod-label", "re");
            if (lf) {
                if (fgets(label, sizeof label, lf))
                    label[strcspn(label, "\r\n \t")] = 0;
                fclose(lf);
            }
            menu_add(m, "Drive label", label[0] ? label : "IPOD", ROW_TOOL, TOOL_LABEL);
        }
        iridium_theme_label(value, sizeof(value));
        menu_add(m, "Appearance", value, ROW_TOOL, TOOL_THEME);
        iridium_tz_label(value, sizeof(value));
        menu_add(m, "Time zone", value, ROW_TOOL, TOOL_TIMEZONE);
        menu_add(m, "Click", click_enabled() ? "Vibrate" : "Off", ROW_TOOL, TOOL_CLICK);
        menu_add(m, "Start last system at power-on", access(AUTOBOOT_FILE, F_OK) == 0 ? "On" : "Off",
                 ROW_TOOL, TOOL_AUTOSTART);
        menu_add(m, "Keep screen on (USB)", keep_awake_on() ? "On" : "Off",
                 ROW_TOOL, TOOL_KEEP_AWAKE);
        menu_add(m, "Brightness", "Set in your vPod", ROW_NOTE, 0);
        /* No GPU presenter row: on the Y2 it drew 430-600 ms frames, lost
         * quality against the CPU scaler and hid the Quick Menu (owner,
         * 2026-12-21). The emulator keeps it for developers through
         * PODIUM_GPU=1 or /data/iridium/gpu-presenter. */
        menu_add(m, "Extra Classic RAM", file_flag_on(IRIDIUM_STATE "/extra-ram", 1) ? "On" : "Off",
                 ROW_TOOL, TOOL_RAM);
        if (xp_remote) {
            int ssh_wifi, ssh_usb;
            ssh_switches(&ssh_wifi, &ssh_usb);
            menu_add(m, "Wi-Fi SSH", ssh_wifi ? "On" : "Off", ROW_TOOL, TOOL_SSH_TOGGLE);
            menu_add(m, "USB SSH", ssh_usb ? "On" : "Off", ROW_TOOL, TOOL_SSH_USB);
            menu_add(m, "Wi-Fi SSH in iPod", wifi_guest_on() ? "On" : "Off", ROW_TOOL, TOOL_WIFI_GUEST);
            menu_add(m, "SSH login", "Show", ROW_TOOL, TOOL_SSH_SHOW);
            menu_add(m, "New SSH password", NULL, ROW_TOOL, TOOL_SSH_NEW);
        }
        if (xp_desktop && access(DESKTOP_TOOL, X_OK) == 0) {
            if (xp_remote) {
                menu_add(m, "Desktop display", desktop_vnc_mode_is_remote() ? "Remote VNC" : "On-device",
                         ROW_TOOL, TOOL_VNC_MODE);
                menu_add(m, "Remote desktop (VNC)", access(IRIDIUM_STATE "/vnc-off", F_OK) == 0 ? "Off" : "On",
                         ROW_TOOL, TOOL_VNC);
                menu_add(m, "VNC password", "Show", ROW_TOOL, TOOL_VNC_SHOW);
            }
            menu_add(m, "Desktop password", "Change", ROW_TOOL, TOOL_DESKTOP_PASSWORD);
        }
        menu_add(m, "About this player", NULL, ROW_TOOL, TOOL_ABOUT);
        menu_add(m, "Reset", "Set up again", ROW_TOOL, TOOL_RESET);
    }
}

/* The help page's lines. A line starting with '#' is a heading. `need`
 * names the parts of the experience a line applies to, so a firmware-only
 * package never explains Reborn, the desktop or Rockbox builds it does not
 * carry. The visible list is built once after the contract is read. */
enum help_need {
    HELP_ALWAYS = 0,
    HELP_REBORN = 1u << 0,
    HELP_DESKTOP = 1u << 1,
    HELP_ROCKBOX = 1u << 2,
    HELP_PACKAGES = 1u << 3,
    HELP_REMOTE = 1u << 4,     /* SSH and VNC are part of this firmware */
};
struct help_line { const char *text; unsigned need; };
static const struct help_line HELP[] = {
    { "#Buttons", HELP_ALWAYS },
    { "Wheel: move. Center: open or start.", HELP_ALWAYS },
    { "Menu: back. Power: hold switch.", HELP_ALWAYS },
    { "#Back to this screen", HELP_ALWAYS },
    { "In a system, press Menu and Select for", HELP_ALWAYS },
    { "the Quick Menu. Then choose Advanced >", HELP_ALWAYS },
    { "Shut down iPod.", HELP_ALWAYS },
    { "Y2 Linux is the Y2's own music player.", HELP_REBORN },
    { "Desktop: Leave desktop, or hold Menu", HELP_DESKTOP },
    { "and Play together for 2 s.", HELP_DESKTOP },
    { "#Desktop", HELP_DESKTOP },
    { "Menu, Play, Left, Right: move the", HELP_DESKTOP },
    { "pointer. Wheel: scroll. Center: click.", HELP_DESKTOP },
    { "Hold Center: right click, keyboard.", HELP_DESKTOP },
    { "#Settings", HELP_ALWAYS },
    { "Time zone, click, and other settings.", HELP_ALWAYS },
    { "Wi-Fi SSH and USB SSH turn on and", HELP_REMOTE },
    { "off here or in the Quick Menu.", HELP_REMOTE },
    { "VNC is under Settings when installed.", HELP_DESKTOP | HELP_REMOTE },
    { "#Quick Menu", HELP_ALWAYS },
    { "Press Menu and Select together inside a", HELP_ALWAYS },
    { "system for Wi-Fi, Bluetooth, USB & Sync.", HELP_ALWAYS },
    { "#Packages", HELP_PACKAGES },
    { "Browse, search or remove Alpine", HELP_PACKAGES },
    { "packages using MicroSD desktop storage.", HELP_PACKAGES },
    { "Update lists before looking for new ones.", HELP_PACKAGES },
    { "#Computer", HELP_ALWAYS },
    { "Plug in USB: the vPod drive appears as", HELP_ALWAYS },
    { "an iPod. Eject it on the computer first.", HELP_ALWAYS },
    { "#Rescue", HELP_ALWAYS },
    { "Hold Menu while this screen appears to", HELP_ALWAYS },
    { "stop auto-start. Hold Power 10 s to", HELP_ALWAYS },
    { "restart the player.", HELP_ALWAYS },
    { "#Rockbox builds", HELP_ROCKBOX },
    { "Each build keeps its own settings and", HELP_ROCKBOX },
    { "themes; music is shared by all of them.", HELP_ROCKBOX },
};
#define N_HELP (int)(sizeof(HELP) / sizeof(HELP[0]))

/* The lines this package should show, in order, and their count. */
static const struct help_line *HELP_VISIBLE[N_HELP];
static int N_HELP_VISIBLE;

/* Whether a line's subject is present in this experience. */
static int help_need_met(unsigned need)
{
    if ((need & HELP_REBORN) && !xp_reborn)
        return 0;
    if ((need & HELP_DESKTOP) && !xp_desktop)
        return 0;
    if ((need & HELP_PACKAGES) && (!xp_desktop || !xp_packages))
        return 0;
    if ((need & HELP_REMOTE) && !xp_remote)
        return 0;
    if ((need & HELP_ROCKBOX) && !experience_allows("rockbox"))
        return 0;
    return 1;
}

/* Build the visible help list; call once after experience_load(). */
static void help_prepare(void)
{
    N_HELP_VISIBLE = 0;
    for (int i = 0; i < N_HELP; i++)
        if (help_need_met(HELP[i].need))
            HELP_VISIBLE[N_HELP_VISIBLE++] = &HELP[i];
}

/* Draw the help page from line first. */
static void help_render(struct panel *p, int first)
{
    static const struct ui_hint hints[] = {{UG_WHEEL, "Scroll"}, {UG_BACK, "Back"}};
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar("Help");
    int y = UI_TITLE_H + 18;
    for (int i = first; i < N_HELP_VISIBLE && y < ui.h - UI_FOOT_H - 6; i++) {
        const char *text = HELP_VISIBLE[i]->text;
        if (text[0] == '#') {
            if (i != first)
                y += 5;
            ui_text(&UI_ROW, UI_PAD, y, text + 1, UI_INK, ui.w - 2 * UI_PAD);
            y += 20;
        } else {
            ui_text(&UI_SMALL, UI_PAD, y, text, UI_INK_SOFT, ui.w - 2 * UI_PAD);
            y += 16;
        }
    }
    ui_fill(0, ui.h - UI_FOOT_H, ui.w, UI_FOOT_H, UI_FOOT);
    ui_hint_row(hints, 2, ui.h - UI_FOOT_H + 7, UI_INK_SOFT);
    ui_present(p);
}

static const struct ui_hint MSG_OK_HINT[] = {{UG_OK, "Continue"}};

/* Draw a message page (a reason, a result): title, wrapped text and a
 * bottom strip of button glyph prompts. "\n" starts a new line. */
static void message_render_hints(struct panel *p, const char *title, const char *text,
                                 const struct ui_hint *hints, int n)
{
    char line[96];
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(title);
    int y = UI_TITLE_H + 24, max = ui.w - 2 * UI_PAD;
    const char *t = text;
    while (*t && y < ui.h - UI_FOOT_H - 4) {
        if (*t == '\n') {
            y += 8;
            t++;
            continue;
        }
        const char *end = strchr(t, '\n');
        size_t left = end ? (size_t)(end - t) : strlen(t);
        int len = 0, last_space = 0;
        while (len < (int)left && len < (int)sizeof(line) - 1) {
            memcpy(line, t, (size_t)len + 1);
            line[len + 1] = 0;
            if (ui_text_width(&UI_ROW, line) > max)
                break;
            if (t[len] == ' ')
                last_space = len;
            len++;
        }
        if (len < (int)left && last_space)
            len = last_space;
        if (len == 0)
            len = 1;
        memcpy(line, t, (size_t)len);
        line[len] = 0;
        ui_text(&UI_ROW, UI_PAD, y, line, UI_INK, max);
        y += 21;
        t += len;
        while (*t == ' ')
            t++;
    }
    ui_fill(0, ui.h - UI_FOOT_H, ui.w, UI_FOOT_H, UI_FOOT);
    if (hints && n > 0)
        ui_hint_row(hints, n, ui.h - UI_FOOT_H + 7, UI_INK_SOFT);
    ui_present(p);
}

static void message_render(struct panel *p, const char *title, const char *text)
{
    message_render_hints(p, title, text, MSG_OK_HINT, 1);
}

/* Draw menu m with row sel selected; countdown (s) when >= 0 shows the
 * auto-start strip, frac its remaining part (0-1000). */
static void menu_render(struct panel *p, const struct menu *m, int sel, int countdown, int frac)
{
    int list_h = ui.h - UI_TITLE_H - UI_FOOT_H;
    int rows = list_h / UI_ROW_H;
    int first = sel - rows / 2;
    if (first > m->n - rows)
        first = m->n - rows;
    if (first < 0)
        first = 0;

    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(m->title);
    for (int i = first; i < m->n && i < first + rows; i++) {
        const struct row *r = &m->rows[i];
        int y = UI_TITLE_H + (i - first) * UI_ROW_H;
        int on = i == sel;
        uint32_t ink = on ? UI_ON_SEL : r->enabled ? UI_INK : UI_INK_OFF;
        if (on)
            ui_vgrad(0, y, ui.w, UI_ROW_H, UI_SEL_TOP, UI_SEL_BOTTOM);
        int right = ui.w - UI_PAD;
        if (r->kind == ROW_OPEN) {
            ui_chevron(right - 8, y + UI_ROW_H / 2, on ? UI_ON_SEL : UI_INK_SOFT);
            right -= 20;
        }
        if (r->value[0] && (!strcmp(r->value, "On") || !strcmp(r->value, "Off"))) {
            ir_osos_toggle(ui.back, ui.w, ui.h, right - 30, y + (UI_ROW_H - 16) / 2,
                           !strcmp(r->value, "On"), iridium_theme_is_dark());
            right -= 40;
        } else if (r->value[0]) {
            int vw = ui_text_width(&UI_SMALL, r->value);
            ui_text(&UI_SMALL, right - vw, y + UI_SMALL_BASE, r->value, on ? UI_ON_SEL : UI_ACCENT, vw + 1);
            right -= vw + 14;
        }
        const struct ui_font *f = r->kind == ROW_NOTE ? &UI_SMALL : &UI_ROW;
        ui_text(f, UI_PAD, y + UI_ROW_BASE, r->label, r->kind == ROW_NOTE ? UI_INK_SOFT : ink, right - UI_PAD);
    }
    if (first + rows < m->n)                    /* more below: a fade at the list's foot */
        for (int k = 0; k < 6; k++)
            for (int x = 0; x < ui.w; x++)
                ui_blend(x, UI_TITLE_H + rows * UI_ROW_H - 6 + k, UI_GROUND, (unsigned)(k * 30));
    int top = ui.h - UI_FOOT_H;
    ui_fill(0, top, ui.w, UI_FOOT_H, UI_FOOT);
    if (countdown >= 0) {
        char line[96];
        const struct row *r = &m->rows[sel];
        ui_fill(0, top, ui.w * frac / 1000, 3, UI_SEL_BOTTOM);     /* the time left */
        snprintf(line, sizeof(line), "Starting %s in %d s. Any button stays here.", r->label, countdown);
        ui_text(&UI_SMALL, UI_PAD, top + 15, line, UI_INK_SOFT, ui.w - 2 * UI_PAD);
    } else {
        static const struct ui_hint nav[] = {
            {UG_WHEEL, "Scroll"}, {UG_OK, "Select"}, {UG_BACK, "Back"},
        };
        ui_hint_row(nav, 3, top + 7, UI_INK_SOFT);
    }
    ui_present(p);
}

/* The next selectable row from sel in direction dir (+1/-1); sel if none. */
static int menu_step(const struct menu *m, int sel, int dir)
{
    for (int k = 1; k <= m->n; k++) {
        int i = ((sel + dir * k) % m->n + m->n) % m->n;
        if (m->rows[i].kind != ROW_NOTE)
            return i;
    }
    return sel;
}

/* Run one of the Linux menus (the radio menu's page) on the panel and come
 * back. The menu draws and reads the keys itself. Returns the page's exit
 * status (podium-radio wifi-setup: 0 connected, 1 set up later), or -1 when
 * it could not run or was stopped. */
static int run_radio_page(struct inputs *in, const char *page)
{
    int status = -1;
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/podium-radio", "podium-radio", page, (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR && !stop_requested)
            ;
    inputs_drain(in);
    /* Host-side Wi-Fi/Bluetooth pages run with the guest stopped, so this is
     * the safe point to save the radio keychain. The Quick Menu changes are
     * saved after the guest stops (same call below run_emulator). */
    if (access("/usr/bin/iridium-keychain", X_OK) == 0)
        system("/usr/bin/iridium-keychain save >/dev/null 2>&1");
    profile_save_host();
    return pid > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* 1 if headphones are currently routed (audio-route override or EV_SW jack). */
static int headphones_plugged(const struct inputs *in)
{
    char line[64] = {0};
    FILE *rf = fopen("/data/podium/audio-route", "re");
    if (rf) {
        if (fgets(line, sizeof line, rf)) {
            line[strcspn(line, "\r\n ")] = 0;
            if (strcmp(line, "speaker") == 0) { fclose(rf); return 0; }
            if (strcmp(line, "headphones") == 0) { fclose(rf); return 1; }
        }
        fclose(rf);
    }
    unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1];
    for (int i = 0; i < in->count; i++) {
        memset(sw, 0, sizeof sw);
        if (ioctl(in->fd[i], EVIOCGSW(sizeof sw), sw) >= 0 &&
            ((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
              (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1UL))
            return 1;
    }
    return 0;
}

/* Take a screenshot of the panel without blocking the menu. The helper reads
 * /dev/fb0 and queues the copy into the vPod Photos folder. */
static void screenshot_take(void)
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

/* Both volume buttons together take a screenshot. Track the two keys and fire
 * once per chord; releasing either button arms the next one. */
static int vol_up_down, vol_down_down, vol_chord_fired;
static void vol_chord_event(int code, int value)
{
    if (code == KEY_VOLUMEUP)
        vol_up_down = value != 0;
    else if (code == KEY_VOLUMEDOWN)
        vol_down_down = value != 0;
    else
        return;
    if (value == 0) {
        if (!vol_up_down || !vol_down_down)
            vol_chord_fired = 0;
        return;
    }
    if (value == 1 && vol_up_down && vol_down_down && !vol_chord_fired) {
        vol_chord_fired = 1;
        logline("conduit: volume chord: screenshot");
        screenshot_take();
    }
}

/* Wait for one key press that follows a release of the same key (see
 * selector()). Returns the key code, 0 on timeout, -1 on stop. */
static int key_press(struct inputs *in, int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];

    if (key_q_count) {
        int key = key_queue[key_q_head];
        key_q_head = (key_q_head + 1) % 64;
        key_q_count--;
        return key;
    }
    for (int i = 0; i < in->count; i++) {
        fds[i].fd = in->fd[i];
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    if (poll(fds, (nfds_t)in->count, timeout_ms) < 0 && stop_requested)
        return -1;
    if (stop_requested)
        return -1;
    if (wake_next_mode)
        return -2;
    for (int i = 0; i < in->count; i++) {
        struct input_event ev[64];
        if (!(fds[i].revents & POLLIN))
            continue;
        ssize_t bytes = read(in->fd[i], ev, sizeof(ev));
        for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= bytes; k += (ssize_t)sizeof(*ev)) {
            const struct input_event *e = &ev[k / (ssize_t)sizeof(*ev)];
            int take = 0;
            if (e->type != EV_KEY || e->code >= KEY_MAX)
                continue;
            /* Prev+Next+Play/Pause toggles the shared upscale setting from any
             * Iridium screen, the same chord as inside a guest. */
            {
                static struct iridium_overlay_chord ui_chord;
                int ck = e->code == KEY_LEFT || e->code == KEY_RIGHT || e->code == KEY_PLAYPAUSE;
                if (ck) {
                    int act = iridium_overlay_chord_event(
                        0, 0, 0, e->code == KEY_LEFT, e->code == KEY_RIGHT,
                        e->code == KEY_PLAYPAUSE, e->value, &ui_chord);
                    if (act == IRIDIUM_OVERLAY_UPSCALE) {
                        ir_upscale_save(!ir_upscale_setting());
                        return 0;       /* redraw the current screen */
                    }
                    if (ui_chord.fired)
                        continue;       /* swallow the rest of the chord */
                }
            }
            if (e->code == KEY_VOLUMEUP || e->code == KEY_VOLUMEDOWN)
                vol_chord_event(e->code, e->value);
            if (e->value == 0) {
                key_released_state[e->code / 8] |= (unsigned char)(1u << (e->code % 8));
                continue;
            }
            /* The click-wheel controller reports a press when its device is
             * opened, with no release before it: such a press is ignored.
             * Wheel detents repeat (value 2) as well as press. */
            if (e->code == KEY_UP || e->code == KEY_DOWN || e->code == KEY_PAGEUP || e->code == KEY_PAGEDOWN)
                take = 1;
            else if (e->value == 1 && (key_released_state[e->code / 8] & (1u << (e->code % 8))))
                take = 1;
            else if (e->value == 1 && !strcmp(in->name[i], "y2-testkeys"))
                take = 1;                       /* a test keypad has no stuck keys */
            /* Only the press reported as the device opens is suspect; any
             * later one is the owner's. Requiring a release for every key
             * after boot made the first click on each row do nothing. */
            else if (e->value == 1 &&
                     (long long)e->input_event_sec * 1000000 + e->input_event_usec > in->opened_us + 500000)
                take = 1;
            if (!take)
                continue;
            if (e->code == KEY_VOLUMEUP || e->code == KEY_VOLUMEDOWN) {
                if (e->value == 1 || e->value == 2)
                    iridium_vol_step(e->code == KEY_VOLUMEUP ? 1 : -1, headphones_plugged(in));
                continue;
            }
            if (e->code != KEY_POWER)
                click();                        /* the wheel's click (iridium-click.h) */
            if (key_q_count < 64) {
                key_queue[(key_q_head + key_q_count) % 64] = e->code;
                key_q_count++;
            }
        }
    }
    if (key_q_count) {
        int key = key_queue[key_q_head];
        key_q_head = (key_q_head + 1) % 64;
        key_q_count--;
        return key;
    }
    return 0;
}

/* Show the SSH login in a message page; rotate makes a new password first.
 * The tool prints one item per line (user, password, each address, then why
 * SSH cannot be reached, if it cannot), and the page keeps those lines: run
 * together, the password was hard to pick out of the paragraph. */
static void ssh_page(struct panel *p, struct inputs *in, int rotate)
{
    char text[640] = {0};
    FILE *tool;

    if (access("/usr/bin/podium-ssh", X_OK) != 0) {
        snprintf(text, sizeof(text), "The SSH tool is not installed on this player.");
    } else {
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
    }
    message_render(p, rotate ? "New SSH password" : "SSH access", text);
    for (;;) {
        int key = key_press(in, 1000);
        if (key < 0 || stop_requested)
            return;
        if (key == 0 || key == KEY_UP || key == KEY_DOWN ||
            key == KEY_PAGEUP || key == KEY_PAGEDOWN)
            continue;
        return;
    }
}

/* ---- Settings, the desktop login and the desktop handoff ---- */

/* 1 when the click (a vibration pulse) is on; see iridium-click.h. */
static int click_enabled(void)
{
    click_state.checked_ms = 0;          /* read the file now, not from the cache */
    click_setting();
    return click_state.on;
}

/* Write a small text file atomically (path.new, then rename). */
static void write_setting(const char *path, const char *text)
{
    char tmp[160];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    mkdir(IRIDIUM_STATE, 0755);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    if (write(fd, text, strlen(text)) < 0 || rename(tmp, path) < 0)
        logline("conduit: cannot store %s: %s", path, strerror(errno));
    close(fd);
}

/* Create or remove a flag file; on is 1 to create. */
static void flag_set(const char *path, int on)
{
    if (!on) {
        unlink(path);
        return;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0)
        close(fd);
}

/* Light the panel for the menu at the guest's full level. */
static void backlight_menu(void)
{
    char text[8];
    int fd = open(BACKLIGHT_PATH, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    int n = snprintf(text, sizeof(text), "32\n");
    if (write(fd, text, (size_t)n) != n)
        logline("conduit: backlight write failed: %s", strerror(errno));
    close(fd);
}

/* Wait for a key that leaves a page (anything but the wheel); -1 on stop. */
static int page_wait(struct inputs *in)
{
    for (;;) {
        int key = key_press(in, 1000);
        if (key < 0 || stop_requested)
            return -1;
        if (key == 0 || key == KEY_UP || key == KEY_DOWN || key == KEY_PAGEUP || key == KEY_PAGEDOWN)
            continue;
        return key;
    }
}

/* Run a command and put the last len-1 bytes of its output in out, newlines
 * kept. The tail is what reports a failure: a long progress log must not
 * push the error out of the message, and a page that shows the first lines
 * takes the last line from that tail. Returns the command's exit status, -1
 * if it did not run. */
static int run_capture(const char *cmd, char *out, size_t len)
{
    FILE *f = popen(cmd, "r");
    out[0] = 0;
    if (!f)
        return -1;
    size_t keep = len - 1, n = 0;
    char chunk[256];
    size_t r;
    while ((r = fread(chunk, 1, sizeof chunk, f)) > 0) {
        if (r >= keep) {
            memcpy(out, chunk + r - keep, keep);
            n = keep;
        } else {
            if (n + r > keep) {
                memmove(out, out + n + r - keep, keep - r);
                n = keep - r;
            }
            memcpy(out + n, chunk, r);
            n += r;
        }
    }
    out[n] = 0;
    while (n && (out[n - 1] == '\n' || out[n - 1] == ' '))
        out[--n] = 0;
    int st = pclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---- profile and download preflight ------------------------------------- */

/* Save host settings to the internal profile and the inserted microSD. */
static void profile_save_host(void)
{
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        system("/usr/bin/iridium-profile save-host >/dev/null 2>&1");
}

/* Save guest and host settings after the vPod drive is released. */
static void profile_save_guest(void)
{
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        system("/usr/bin/iridium-profile save >/dev/null 2>&1");
}

/* Erasing the drive discards its guest preferences from the profile while the
 * host settings and the card's identity stay. */
static void profile_forget_guest(void)
{
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        system("/usr/bin/iridium-profile forget-guest >/dev/null 2>&1");
}

/* True when the Y2 network state reports Online (or the radio already has an
 * association with an IP address). Same source S43y2-time uses for ntpd. */
static int network_online(void)
{
    FILE *f = fopen("/run/y2/network.json", "re");
    if (f) {
        char buf[4096];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        char *s = strstr(buf, "\"state\"");
        if (s && strstr(s, "Online"))
            return 1;
    }
    char out[256] = "";
    if (run_capture("/usr/bin/podium-radio-ctl wifi-state 2>/dev/null", out, sizeof out) == 0 &&
        strstr(out, "COMPLETED"))
        return 1;
    return 0;
}

/* True when the inserted microSD carries an iridium/vPod profile (or radio
 * keychain) to load, primary path or fallback on the vPod drive. */
static int card_has_profile(void)
{
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        return system("/usr/bin/iridium-profile present >/dev/null 2>&1") == 0;
    if (access("/usr/bin/iridium-keychain", X_OK) == 0)
        return system("/usr/bin/iridium-keychain present >/dev/null 2>&1") == 0;
    return 0;
}

/* The Wi-Fi step every setup path shares: podium-radio's wifi-setup page
 * switches the radio on, lists networks at once and ends by itself when one
 * connects. A joined network still needs its address before a download can
 * start, so this waits up to 10 s for one (wifi-state's third field), with a
 * screen saying so. Returns 1 when the player is online, 0 when the owner
 * chose to set Wi-Fi up later or the network gave no address. */
static int wifi_setup(struct panel *p, struct inputs *in)
{
    if (run_radio_page(in, "wifi-setup") != 0)
        return network_online();
    for (int i = 0; i < 20 && !stop_requested; i++) {
        char out[256] = "", *ip;
        if (run_capture("/usr/bin/podium-radio-ctl wifi-state 2>/dev/null", out, sizeof out) == 0 &&
            (ip = strrchr(out, '\t')) && ip[1] && ip[1] != '\n')
            return 1;
        if (i == 0)
            message_render(p, "Wi-Fi", "Connected. Getting an address...");
        usleep(500000);
    }
    return network_online();
}

/* Prompt for Wi-Fi before a download. Returns 1 when online, 0 when the user
 * cancels or the connection is still offline; nothing is downloaded then. */
static int prompt_wifi_for_download(struct panel *p, struct inputs *in, const char *what)
{
    if (network_online())
        return 1;
    char text[360];
    snprintf(text, sizeof text,
             "No Wi-Fi connection. Center: set up Wi-Fi. Menu: cancel. Then %s.", what);
    message_render(p, "Connect to Wi-Fi", text);
    if (page_wait(in) != KEY_ENTER)
        return 0;
    if (wifi_setup(p, in))
        return 1;
    message_render(p, "Connect to Wi-Fi",
                   "Still offline. Connect to Wi-Fi and try again. Nothing was downloaded.");
    page_wait(in);
    return 0;
}

/* The last non-empty line of captured output: the line a tool ends with is
 * its answer, and the panel shows the first lines, so a long progress log
 * must not bury the verdict under them. */
static const char *last_line(const char *s)
{
    const char *last = s;
    for (const char *c = s; *c; c++)
        if (*c == '\n' && c[1])
            last = c + 1;
    return last;
}

/* Append bytes to the tail of a captured-output buffer. */
static void tail_add(char *out, size_t len, size_t *n, const char *s, size_t slen)
{
    size_t keep = len - 1;
    if (slen >= keep) {
        memcpy(out, s + slen - keep, keep);
        *n = keep;
    } else {
        if (*n + slen > keep) {
            memmove(out, out + *n + slen - keep, keep - slen);
            *n = keep - slen;
        }
        memcpy(out + *n, s, slen);
        *n += slen;
    }
    out[*n] = 0;
}

/* Draw a live progress page: title, message, bar and percentage. pct < 0
 * animates an indeterminate segment (for tools that do not report progress). */
static void progress_render(struct panel *p, const char *title, const char *msg, int pct, int phase)
{
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(title);
    int max = ui.w - 2 * UI_PAD;
    if (msg && msg[0])
        ui_text(&UI_ROW, UI_PAD, UI_TITLE_H + 30, msg, UI_INK, max);
    int bw = 200, bh = 18;
    int bx = (ui.w - bw) / 2, by = ui.h / 2 - 6;
    ir_osos_bar(ui.back, ui.w, ui.h, bx, by, bw, bh,
                pct >= 0 ? pct : (phase % 100), iridium_theme_is_dark());
    char line[32];
    if (pct >= 0)
        snprintf(line, sizeof line, "%d%%", pct);
    else
        snprintf(line, sizeof line, "Working...");
    int lw = ui_text_width(&UI_SMALL, line);
    ui_text(&UI_SMALL, (ui.w - lw) / 2, by + 30, line, UI_INK_SOFT, max);
    ui_text(&UI_SMALL, UI_PAD, ui.h - 10, "Please keep the player on", UI_INK_SOFT, max);
    ui_present(p);
}

/* Parse one @progress line and paint it. Returns 1 when the line was a
 * progress line (and must not go into the output tail). */
static int progress_line(struct panel *p, const char *title, const char *line,
                         int *pct, char *msg, size_t msglen, int phase)
{
    if (strncmp(line, "@progress ", 10) != 0)
        return 0;
    int np = -1;
    char nm[160] = "";
    if (sscanf(line + 10, "%d %159[^\n]", &np, nm) >= 1) {
        if (np < 0) np = 0;
        if (np > 100) np = 100;
        *pct = np;
        if (nm[0]) snprintf(msg, msglen, "%s", nm);
        progress_render(p, title, msg, *pct, phase);
    }
    return 1;
}

/* Run a command and show its @progress lines live. The command's non-progress
 * output is kept in out (tail), as run_capture does. Returns the exit status. */
static int run_progress(struct panel *p, const char *title, const char *cmd, char *out, size_t len)
{
    out[0] = 0;
    size_t outn = 0;
    FILE *f = popen(cmd, "r");
    if (!f)
        return -1;
    int fd = fileno(f);
    char buf[1024];
    size_t blen = 0;
    int pct = -1, phase = 0;
    char msg[160] = "Working...";
    progress_render(p, title, msg, pct, phase);
    for (;;) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 200);
        if (pr < 0 && errno == EINTR)
            continue;
        if (pr < 0)
            break;
        if (pr == 0) {
            phase = (phase + 12) % 400;
            progress_render(p, title, msg, pct, phase);
            continue;
        }
        char chunk[512];
        ssize_t r = read(fd, chunk, sizeof chunk);
        if (r <= 0)
            break;
        for (ssize_t i = 0; i < r; i++) {
            char c = chunk[i];
            if (c == '\r')
                continue;
            if (c == '\n') {
                buf[blen] = 0;
                if (!progress_line(p, title, buf, &pct, msg, sizeof msg, phase) && blen) {
                    tail_add(out, len, &outn, buf, blen);
                    tail_add(out, len, &outn, "\n", 1);
                }
                blen = 0;
            } else if (blen + 1 < sizeof buf) {
                buf[blen++] = c;
            }
        }
    }
    if (blen) {
        buf[blen] = 0;
        if (!progress_line(p, title, buf, &pct, msg, sizeof msg, phase))
            tail_add(out, len, &outn, buf, blen);
    }
    while (outn && (out[outn - 1] == '\n' || out[outn - 1] == ' '))
        out[--outn] = 0;
    int st = pclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void card_cid(char *cid, size_t cap)
{
    cid[0] = 0;
    char sd[32], path[160];
    const char *dev = sd_block_name(sd, sizeof sd);
    if (!dev)
        return;
    snprintf(path, sizeof path, "/sys/block/%s/device/cid", dev);
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    if (fgets(cid, cap, f))
        cid[strcspn(cid, "\r\n")] = 0;
    else
        cid[0] = 0;
    fclose(f);
}

/* Read the vPod's name from the card. The selector runs with no guest, so a
 * failed read means the card is gone or unnamed: forget the old name instead
 * of showing a stale cache (and so onboarding runs for a new unnamed card). */
static void vpod_name_refresh(void)
{
    char out[160] = "";
    int rc = run_capture("/usr/bin/iridium-vpod name --card 2>/dev/null", out, sizeof out);
    if (rc == 0 && out[0]) {
        char *nl = strchr(out, '\n');
        if (nl) *nl = 0;
        snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", out);
        vpod_name_known = 1;
        return;
    }
    /* A card profile can carry the name in its host settings while the
     * guest's iTunesDB is not readable yet; restore already applied it. An
     * HFS+ card cannot be renamed from Linux, so the name chosen at setup is
     * cached here together with the card's CID. */
    int cached = card_profile_at_boot;
    if (!cached) {
        char cid[80] = "", saved[80] = "", path[64];
        card_cid(cid, sizeof cid);
        snprintf(path, sizeof path, "%s/vpod-name-cid", IRIDIUM_STATE);
        FILE *cf = fopen(path, "re");
        if (cf) {
            if (fgets(saved, sizeof saved, cf))
                saved[strcspn(saved, "\r\n")] = 0;
            fclose(cf);
            if (!strcmp(saved, cid))
                cached = 1;
        }
    }
    if (cached) {
        FILE *f = fopen(IRIDIUM_STATE "/vpod-name", "re");
        if (f) {
            if (fgets(out, sizeof out, f)) {
                out[strcspn(out, "\r\n")] = 0;
                fclose(f);
                if (out[0]) {
                    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", out);
                    vpod_name_known = 1;
                    return;
                }
            } else {
                fclose(f);
            }
        }
    }
    vpod_name_known = 0;
    vpod_name_cache[0] = 0;
}

/* Set the vPod's name through iridium-vpod (no shell quoting: the name is an
 * argv element). Returns 0 on success. */
static int run_vpod_name_set(const char *name)
{
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "name", name, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Type a line of text with the wheel. The wheel picks a character from the
 * strip (ending in the Return/Enter glyph), Center adds it or accepts on the
 * glyph, Left removes the last one, Play changes the set (abc, ABC, 123,
 * symbols), Next-track (Enter) accepts and Menu cancels. secret: show dots
 * instead of the text (the character being chosen is always shown).
 * hint: one line of small print under the field, may be NULL.
 * Returns 1 when accepted (out holds the text), 0 when cancelled, -1 on stop. */
static int text_entry_ex(struct panel *p, struct inputs *in, const char *title, const char *hint,
                         char *out, size_t len, int secret, const char *initial)
{
    int set = 0, pos = 0;
    if (initial && initial != out)
        snprintf(out, len, "%s", initial);
    else if (!initial)
        out[0] = 0;
    size_t n = strlen(out);
    for (;;) {
        const char *chars = IR_CHARSET_SETS[set];
        int count = (int)strlen(chars);
        int choices = ir_charset_choices(set);
        char shown[80];
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar(title);

        /* the field */
        int fy = UI_TITLE_H + 12;
        ui_fill(UI_PAD, fy, ui.w - 2 * UI_PAD, 28, UI_BAR_RULE);
        ui_fill(UI_PAD + 1, fy + 1, ui.w - 2 * UI_PAD - 2, 26, UI_FIELD);
        size_t k;
        for (k = 0; k < n && k < sizeof(shown) - 1; k++)
            shown[k] = secret ? '*' : out[k];
        shown[k] = 0;
        int tw = ui_text_width(&UI_ROW, shown);
        int maxw = ui.w - 2 * UI_PAD - 30;
        const char *visible = shown;
        while (tw > maxw && *visible)                      /* keep the end in view */
            tw = ui_text_width(&UI_ROW, ++visible);
        ui_text(&UI_ROW, UI_PAD + 8, fy + 20, visible, UI_INK, maxw);
        ui_fill(UI_PAD + 9 + tw, fy + 6, 2, 17, UI_SEL_BOTTOM);   /* the caret */
        if (hint)
            ui_text(&UI_SMALL, UI_PAD, fy + 44, hint, UI_INK_SOFT, ui.w - 2 * UI_PAD);

        /* the strip: the chosen character in the middle, 240p cell */
        int sy = fy + 52, cell = 28;
        ui_vgrad(ui.w / 2 - cell / 2, sy, cell, 36, UI_SEL_TOP, UI_SEL_BOTTOM);
        for (int d = -5; d <= 5; d++) {
            int idx = ((pos + d) % choices + choices) % choices;
            uint32_t ink = d == 0 ? UI_ON_SEL : (d == -1 || d == 1) ? UI_INK : UI_INK_SOFT;
            if (idx == count) {
                int gx = ui.w / 2 + d * cell - IR_ENTER_GLYPH_W / 2;
                int gy = sy + (36 - IR_ENTER_GLYPH_H) / 2;
                for (int r = 0; r < IR_ENTER_GLYPH_H; r++)
                    for (int c = 0; c < IR_ENTER_GLYPH_W; c++)
                        ui_blend(gx + c, gy + r, ink, IR_ENTER_GLYPH[r * IR_ENTER_GLYPH_W + c]);
            } else {
                char c[2] = { chars[idx], 0 };
                const char *label = c[0] == ' ' ? "_" : c;
                int cw = ui_text_width(&UI_ROW, label);
                ui_text(&UI_ROW, ui.w / 2 + d * cell - cw / 2, sy + 24, label, ink, cell);
            }
        }
        ui_fill(0, ui.h - 42, ui.w, 42, UI_FOOT);
        static const struct ui_hint keys[] = {
            {UG_WHEEL, "Choose"}, {UG_OK, "Add"},
            {UG_PREV, "Delete"}, {UG_NEXT, "Enter"},
        };
        ui_hint_row(keys, 4, ui.h - 39, UI_INK_SOFT);
        char setlabel[24];
        snprintf(setlabel, sizeof setlabel, "Set: %s", IR_CHARSET_NAMES[set]);
        const struct ui_hint row2[2] = {{UG_PLAY, setlabel}, {UG_BACK, "Back"}};
        ui_hint_row(row2, 2, ui.h - 19, UI_INK_SOFT);
        ui_present(p);

        int key = key_press(in, 1000);
        if (key < 0)
            return -1;
        if (key == KEY_UP)
            pos = (pos - 1 + choices) % choices;
        else if (key == KEY_DOWN)
            pos = (pos + 1) % choices;
        else if (key == KEY_PAGEUP)
            pos = (pos - 4 + choices * 4) % choices;
        else if (key == KEY_PAGEDOWN)
            pos = (pos + 4) % choices;
        else if (key == KEY_ENTER) {
            if (pos == count)
                return 1;
            if (n + 1 < len) {
                out[n++] = chars[pos];
                out[n] = 0;
            }
        } else if (key == KEY_LEFT && n) {
            out[--n] = 0;
        } else if (key == KEY_PLAYPAUSE) {
            set = (set + 1) % IR_CHARSET_COUNT;
            pos = 0;
        } else if (key == KEY_RIGHT || key == KEY_NEXTSONG) {
            return 1;
        } else if (key == KEY_BACK) {
            return 0;                   /* keep typed text for the caller */
        }
    }
}

static int text_entry(struct panel *p, struct inputs *in, const char *title, const char *hint,
                      char *out, size_t len, int secret)
{
    return text_entry_ex(p, in, title, hint, out, len, secret, NULL);
}

/* Feed text to a command's standard input; returns its exit status (-1 if
 * it did not run). Used for passwords, which never appear on a command line. */
static int run_with_input(const char *cmd, const char *text)
{
    FILE *f = popen(cmd, "w");
    if (!f)
        return -1;
    fprintf(f, "%s\n", text);
    int st = pclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---- Packages: the Alpine package keeper ----
 *
 * APK lives inside the desktop's Alpine root, not on the Y2Linux host. We
 * chroot only for the command, with the same pseudo-filesystems the desktop
 * mounts around a session; the host's network namespace is shared, so Wi-Fi
 * works from the menu. Nothing is downloaded or installed until the owner
 * confirms it on the panel. */
struct pkg_entry {
    char name[96];
    char version[48];
    unsigned char installed;
};

static struct pkg_entry pkg_available[PKG_MAX];
static int pkg_available_n;
static struct pkg_entry pkg_installed[PKG_INSTALLED_MAX];
static int pkg_installed_n;
static int pkg_available_loaded;
static int pkg_installed_loaded;
static char pkg_error[512];

struct pkg_mount {
    const char *rel, *type, *data;
    unsigned long flags;
    int active;
};
static struct pkg_mount pkg_mounts[] = {
    { "/proc",     "proc",     NULL,                 MS_NOSUID | MS_NOEXEC | MS_NODEV, 0 },
    { "/sys",      "sysfs",    NULL,                 MS_NOSUID | MS_NOEXEC | MS_NODEV, 0 },
    { "/dev",      "devtmpfs", "mode=0755",         MS_NOSUID,                        0 },
    { "/dev/pts",  "devpts",   "mode=620,ptmxmode=666", 0,                            0 },
    { "/dev/shm",  "tmpfs",    "mode=1777",          MS_NOSUID | MS_NODEV,             0 },
    { "/run",      "tmpfs",    "mode=755,size=8m",   MS_NOSUID | MS_NODEV,             0 },
    { "/tmp",      "tmpfs",    "mode=1777,size=64m", MS_NOSUID | MS_NODEV,             0 },
};
#define N_PKG_MOUNTS (int)(sizeof(pkg_mounts) / sizeof(pkg_mounts[0]))

/* Mount what APK and package scripts expect. Existing desktop mounts are
 * left alone; only what this operation mounted is released afterwards. */
/* Mount the MicroSD desktop overlay (if available) plus kernel/tmp filesystems
 * APK expects. Existing desktop mounts are left alone; only what this
 * operation mounted is released afterwards. */
static void pkg_mounts_on(void)
{
    snprintf(pkg_root, sizeof(pkg_root), "%s", DESKTOP_ROOT);
    if (access(DESKTOP_STORAGE_TOOL, X_OK) == 0) {
        FILE *fp = popen(DESKTOP_STORAGE_TOOL " mount 2>/dev/null", "r");
        if (fp) {
            char line[256] = {0};
            int got = fgets(line, sizeof(line), fp) != NULL;
            int rc = pclose(fp);
            if (got && rc == 0) {
                line[strcspn(line, "\r\n")] = 0;
                if (line[0] == '/' && access(line, F_OK) == 0)
                    snprintf(pkg_root, sizeof(pkg_root), "%s", line);
            }
        }
    }
    for (int i = 0; i < N_PKG_MOUNTS; i++) {
        struct pkg_mount *m = &pkg_mounts[i];
        char path[280];
        snprintf(path, sizeof(path), "%s%s", pkg_root, m->rel);
        mkdir(path, 0755);
        if (mount(m->type, path, m->type, m->flags, m->data) == 0)
            m->active = 1;
        else if (errno != EBUSY)
            logline("conduit: package mount %s failed: %s", path, strerror(errno));
    }
}

static void pkg_mounts_off(void)
{
    for (int i = N_PKG_MOUNTS - 1; i >= 0; i--) {
        struct pkg_mount *m = &pkg_mounts[i];
        if (!m->active)
            continue;
        char path[280];
        snprintf(path, sizeof(path), "%s%s", pkg_root, m->rel);
        if (umount2(path, MNT_DETACH) != 0)
            logline("conduit: package unmount %s failed: %s", path, strerror(errno));
        m->active = 0;
    }
    if (access(DESKTOP_STORAGE_TOOL, X_OK) == 0) {
        if (system(DESKTOP_STORAGE_TOOL " umount >/dev/null 2>&1") != 0) {
            /* best-effort overlay release and installed DB sync */
        }
    }
    snprintf(pkg_root, sizeof(pkg_root), "%s", DESKTOP_ROOT);
}

/* Make terminal output safe for the small panel font. Escape sequences and
 * control characters from APK's progress display are dropped. */
static void pkg_clean(const char *in, char *out, size_t len)
{
    size_t n = 0;
    if (!len)
        return;
    while (*in && n + 1 < len) {
        unsigned char c = (unsigned char)*in++;
        if (c == 0x1b) {                     /* an ANSI escape sequence */
            if (*in == '[') {
                in++;
                while (*in && !(*in >= 0x40 && *in <= 0x7e))
                    in++;
                if (*in)
                    in++;
            }
            continue;
        }
        if (c == '\r' || c == '\n' || c == '\t')
            c = ' ';
        if (c < 32 || c > 126 || (c == ' ' && (n == 0 || out[n - 1] == ' ')))
            continue;
        out[n++] = (char)c;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

/* The last few hundred printable characters of a command's output. */
static void pkg_tail(const char *in, char *out, size_t len)
{
    if (!in) {
        if (len)
            out[0] = 0;
        return;
    }
    size_t n = strlen(in);
    const char *start = n > 420 ? in + n - 420 : in;
    pkg_clean(start, out, len);
}

/* The last non-empty line of a package command's output, cleaned the same
 * way: it is the line that says whether the command finished. */
static void pkg_last(const char *in, char *out, size_t len)
{
    pkg_clean(last_line(in ? in : ""), out, len);
}

static void pkg_busy_render(struct panel *p, const char *title, const char *out, int frame)
{
    char tail[220], dots[8];
    pkg_tail(out, tail, sizeof(tail));
    int n = frame / 2 % 4;
    snprintf(dots, sizeof(dots), "%.*s", n, "...");
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(title);
    ui_text(&UI_ROW, UI_PAD, UI_TITLE_H + 34, "Working", UI_INK, ui.w - 2 * UI_PAD);
    ui_text(&UI_ROW, UI_PAD + ui_text_width(&UI_ROW, "Working"), UI_TITLE_H + 34,
            dots, UI_SEL_BOTTOM, 40);
    ui_text(&UI_SMALL, UI_PAD, UI_TITLE_H + 58,
            "Keep the player on. Wi-Fi may be needed.", UI_INK_SOFT, ui.w - 2 * UI_PAD);
    if (tail[0])
        ui_text(&UI_SMALL, UI_PAD, UI_TITLE_H + 82, tail, UI_INK, ui.w - 2 * UI_PAD);
    ui_text(&UI_SMALL, UI_PAD, ui.h - 8, "This can take a minute.", UI_INK_SOFT,
            ui.w - 2 * UI_PAD);
    ui_present(p);
}

/* Run the desktop's APK and collect its combined output. The child gets the
 * pseudo-filesystems above, stdin from /dev/null, and no inherited signal
 * handlers. timeout_ms is a hard stop for a network operation (0: none). */
static int apk_capture(char *const argv[], char **out, size_t cap, struct panel *p,
                       const char *title, int timeout_ms)
{
    int fds[2], status = 0, timed_out = 0, reaped = 0;
    pid_t pid;
    long long started, last_draw = 0;

    *out = calloc(1, cap ? cap : 1);
    if (!*out)
        return -1;
    if (!package_available()) {
        snprintf(*out, cap, "The desktop's APK is not installed.");
        return 127;
    }
    pkg_mounts_on();
    if (pipe(fds) != 0) {
        snprintf(*out, cap, "Could not create a pipe: %s", strerror(errno));
        pkg_mounts_off();
        return -1;
    }
    pid = fork();
    if (pid < 0) {
        snprintf(*out, cap, "Could not start APK: %s", strerror(errno));
        close(fds[0]);
        close(fds[1]);
        pkg_mounts_off();
        return -1;
    }
    if (pid == 0) {
        int nullfd;
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);
        nullfd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (nullfd >= 0) {
            dup2(nullfd, STDIN_FILENO);
            close(nullfd);
        }
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        if (chroot(pkg_root) != 0 || chdir("/") != 0) {
            dprintf(STDERR_FILENO, "Cannot enter the desktop root: %s\n", strerror(errno));
            _exit(127);
        }
        setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);
        setenv("HOME", "/root", 1);
        setenv("LANG", "C", 1);
        setenv("TERM", "dumb", 1);
        execv("/sbin/apk", argv);
        dprintf(STDERR_FILENO, "Cannot run /sbin/apk: %s\n", strerror(errno));
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL, 0) | O_NONBLOCK);
    started = now_ms();
    for (;;) {
        char tmp[2048];
        ssize_t got;
        struct pollfd pfd = { fds[0], POLLIN, 0 };
        int ready = poll(&pfd, 1, 200);

        while ((got = read(fds[0], tmp, sizeof(tmp))) > 0) {
            size_t used = strlen(*out);
            if (used + (size_t)got < cap) {
                memcpy(*out + used, tmp, (size_t)got);
                (*out)[used + (size_t)got] = 0;
            }
        }
        if (ready > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
            /* The child closed the pipe; the loop below still reaps it. */
        }
        if (p && now_ms() - last_draw >= 250) {
            pkg_busy_render(p, title, *out, (int)((now_ms() - started) / 100));
            last_draw = now_ms();
        }
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            reaped = 1;
            while ((got = read(fds[0], tmp, sizeof(tmp))) > 0) {
                size_t used = strlen(*out);
                if (used + (size_t)got < cap) {
                    memcpy(*out + used, tmp, (size_t)got);
                    (*out)[used + (size_t)got] = 0;
                }
            }
            break;
        }
        if (stop_requested) {
            kill(pid, SIGTERM);
            break;
        }
        if (timeout_ms > 0 && now_ms() - started > timeout_ms) {
            timed_out = 1;
            kill(pid, SIGTERM);
            break;
        }
    }
    close(fds[0]);
    if (!reaped) {
        for (int i = 0; i < 30; i++) {
            pid_t done = waitpid(pid, &status, WNOHANG);
            if (done == pid) { reaped = 1; break; }
            if (done < 0 && errno != EINTR) break;
            usleep(100000);
        }
        if (!reaped) {
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            reaped = 1;
        }
    }
    pkg_mounts_off();
    if (timed_out)
        return 124;
    if (stop_requested)
        return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Load the package names APK says are installed. This is the database APK
 * itself maintains, so it is available without spending a network call. */
static void pkg_load_installed(void)
{
    char line[256], name[sizeof(pkg_installed[0].name)] = {0};
    FILE *f;

    if (pkg_installed_loaded)
        return;
    pkg_installed_n = 0;
    f = fopen(pkg_db_path(), "re");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] == 'P' && line[1] == ':') {
                snprintf(name, sizeof(name), "%s", line + 2);
            } else if (line[0] == 'V' && line[1] == ':' && name[0] &&
                       pkg_installed_n < PKG_INSTALLED_MAX) {
                struct pkg_entry *e = &pkg_installed[pkg_installed_n++];
                snprintf(e->name, sizeof(e->name), "%s", name);
                snprintf(e->version, sizeof(e->version), "%s", line + 2);
                e->installed = 1;
                name[0] = 0;
            }
        }
        fclose(f);
    }
    pkg_installed_loaded = 1;
}

/* Mark the available packages that the installed database knows. */
static void pkg_mark_installed(void)
{
    pkg_load_installed();
    for (int i = 0; i < pkg_available_n; i++) {
        pkg_available[i].installed = 0;
        for (int j = 0; j < pkg_installed_n; j++) {
            if (strcmp(pkg_available[i].name, pkg_installed[j].name) == 0) {
                pkg_available[i].installed = 1;
                break;
            }
        }
    }
}

/* APK prints repository entries as name-version. The version starts at the
 * last '-' before a digit, which handles names such as apk-tools-3.0.9-r0. */
static int pkg_split(char *line, char **name, char **version)
{
    size_t n = strlen(line);
    for (size_t i = n; i > 1; i--) {
        if (line[i - 1] == '-' && isdigit((unsigned char)line[i])) {
            line[i - 1] = 0;
            *name = line;
            *version = line + i;
            return 1;
        }
    }
    return 0;
}

/* Read the repository index once. The list is large (about 27k entries), so
 * it stays in memory until the owner asks for new package lists. */
static int pkg_load_available(struct panel *p)
{
    char *out = NULL, *save = NULL, *line;
    int st;
    char *argv[] = { "apk", "search", "--all", NULL };

    if (pkg_available_loaded)
        return 0;
    pkg_error[0] = 0;
    st = apk_capture(argv, &out, 8 * 1024 * 1024, p, "Packages", 60000);
    pkg_available_n = 0;
    if (out) {
        for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            char *name, *version;
            line[strcspn(line, "\r")] = 0;
            if (!line[0] || strchr(line, ' '))
                continue;                    /* an error/progress line, not a package */
            if (!pkg_split(line, &name, &version) || !name[0] || !version[0])
                continue;
            if (strlen(name) >= sizeof(pkg_available[0].name) ||
                strlen(version) >= sizeof(pkg_available[0].version))
                continue;
            if (pkg_available_n >= PKG_MAX)
                break;
            struct pkg_entry *e = &pkg_available[pkg_available_n++];
            snprintf(e->name, sizeof(e->name), "%s", name);
            snprintf(e->version, sizeof(e->version), "%s", version);
            e->installed = 0;
        }
    }
    if (pkg_available_n) {
        pkg_available_loaded = 1;
        pkg_mark_installed();
    } else {
        pkg_last(out, pkg_error, sizeof(pkg_error));
        if (!pkg_error[0])
            snprintf(pkg_error, sizeof(pkg_error),
                     st == 0 ? "No package lists are available. Update package lists first."
                             : "APK could not read the package lists. Check Wi-Fi.");
    }
    free(out);
    return pkg_available_n ? 0 : (st == 0 ? -1 : st);
}

static const char *pkg_installed_version(const char *name)
{
    pkg_load_installed();
    for (int i = 0; i < pkg_installed_n; i++)
        if (strcmp(pkg_installed[i].name, name) == 0)
            return pkg_installed[i].version;
    return NULL;
}

static int pkg_matches(const char *name, const char *query)
{
    if (!query || !query[0])
        return 1;
    size_t n = strlen(query);
    for (const char *p = name; *p; p++)
        if (strncasecmp(p, query, n) == 0)
            return 1;
    return 0;
}

/* Draw one page of the browser. Package names can be long, so the version
 * gets the right-hand column and the name is truncated before it. */
static void pkg_list_render(struct panel *p, const struct pkg_entry *list, const int *hits,
                            int n, int sel, const char *title)
{
    int rows = (ui.h - UI_TITLE_H - 28) / UI_ROW_H;
    int first = sel - rows / 2;
    if (first > n - rows) first = n - rows;
    if (first < 0) first = 0;
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(title);
    for (int i = first; i < n && i < first + rows; i++) {
        const struct pkg_entry *e = &list[hits[i]];
        int y = UI_TITLE_H + (i - first) * UI_ROW_H;
        int on = i == sel;
        if (on) {
            ui_vgrad(0, y, ui.w, UI_ROW_H, UI_SEL_TOP, UI_SEL_BOTTOM);
            ui_fill(4, y + 10, 3, 6, UI_ON_SEL);
        } else if (e->installed) {
            ui_fill(4, y + 10, 3, 6, UI_SEL_BOTTOM);
        }
        int right = ui.w - UI_PAD;
        int vw = ui_text_width(&UI_SMALL, e->version);
        if (vw > ui.w / 2)
            vw = ui.w / 2;
        ui_text(&UI_SMALL, right - vw, y + UI_SMALL_BASE, e->version,
                on ? UI_ON_SEL : UI_INK_SOFT, vw + 1);
        int maxw = right - vw - 14 - UI_PAD;
        ui_text(&UI_ROW, UI_PAD, y + UI_ROW_BASE, e->name, on ? UI_ON_SEL : UI_INK, maxw);
    }
    if (first + rows < n)
        for (int k = 0; k < 6; k++)
            for (int x = 0; x < ui.w; x++)
                ui_blend(x, UI_TITLE_H + rows * UI_ROW_H - 6 + k, UI_GROUND, (unsigned)(k * 30));
    char line[96];
    snprintf(line, sizeof(line), "%d-%d of %d", first + 1,
             first + rows < n ? first + rows : n, n);
    ui_text(&UI_SMALL, UI_PAD, ui.h - 8, line, UI_INK_SOFT, ui.w / 2);
    int mw = ui_text_width(&UI_SMALL, "Open: Center. Back: Menu.");
    if (mw < ui.w - 2 * UI_PAD)
        ui_text(&UI_SMALL, ui.w - UI_PAD - mw, ui.h - 8, "Open: Center. Back: Menu.",
                UI_INK_SOFT, mw + 1);
    ui_present(p);
}

static int pkg_confirm(struct panel *p, struct inputs *in, const char *title, const char *text)
{
    message_render(p, title, text);
    return page_wait(in) == KEY_ENTER;
}

static void pkg_show_result(struct panel *p, struct inputs *in, const char *title,
                            const char *out, int status)
{
    char tail[300], text[420];
    pkg_last(out, tail, sizeof(tail));
    if (status == 124)
        snprintf(text, sizeof(text), "APK stopped after waiting too long. It may have finished; open the package list to check.");
    else if (status == 127)
        snprintf(text, sizeof(text), "APK could not start. Install Iridium's desktop first.");
    else if (status == 0)
        snprintf(text, sizeof(text), "Finished. %s", tail[0] ? tail : "The package manager is done.");
    else
        snprintf(text, sizeof(text), "APK reported an error. %s",
                 tail[0] ? tail : "No details were returned. Check Wi-Fi and free space.");
    logline("conduit: packages: %s: %s", title, tail[0] ? tail : "(no output)");
    message_render(p, title, text);
    page_wait(in);
}

/* Install or upgrade one package, after the owner confirms it. */
static void pkg_install_page(struct panel *p, struct inputs *in, const struct pkg_entry *e)
{
    char title[64], text[420];
    const char *installed = pkg_installed_version(e->name);
    char *out = NULL;
    char *argv[] = { "apk", "add", "--no-cache", (char *)e->name, NULL };

    if (package_free_mb() < 12) {
        message_render(p, "Packages",
                       "There is not enough free space in desktop storage for another package. "
                       "Remove some packages or free card space first.");
        page_wait(in);
        return;
    }
    snprintf(title, sizeof(title), "Install %.40s", e->name);
    if (installed)
        snprintf(text, sizeof(text),
                 "%s is installed (%s). APK will reinstall it or upgrade it with the repository version"
                 " (%s). Center: install. Menu: cancel.",
                 e->name, installed, e->version);
    else
        snprintf(text, sizeof(text),
                 "Install %s %s? It will be stored in desktop storage (MicroSD overlay when available). "
                 "Center: install. Menu: cancel.",
                 e->name, e->version);
    if (!pkg_confirm(p, in, title, text))
        return;
    if (!prompt_wifi_for_download(p, in, "download the package"))
        return;
    int status = apk_capture(argv, &out, 64 * 1024, p, title, 300000);
    if (status == 0) {
        pkg_installed_loaded = 0;
        pkg_load_installed();
        pkg_mark_installed();
        logline("conduit: package installed: %s", e->name);
    }
    pkg_show_result(p, in, title, out, status);
    free(out);
}

/* Return 1 when removing name would break APK or the desktop runtime. */
static int pkg_is_core(const char *name)
{
    static const char *const exact[] = {
        "apk-tools", "busybox", "openbox", "lxsession", "sudo",
        "ca-certificates", "zlib", "libgcc", "libstdc++", "scanelf", "openssl",
    };
    static const char *const prefixes[] = {
        "musl", "alpine-", "xorg-server", "libcrypto", "libssl",
    };
    if (!name || !*name)
        return 1;
    for (size_t i = 0; i < sizeof(exact) / sizeof(exact[0]); i++)
        if (strcmp(name, exact[i]) == 0)
            return 1;
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
        if (strncmp(name, prefixes[i], strlen(prefixes[i])) == 0)
            return 1;
    return 0;
}

/* Remove one non-core installed package after confirmation. Returns 1 on success. */
static int pkg_uninstall_page(struct panel *p, struct inputs *in, const struct pkg_entry *e)
{
    char title[64], text[420];
    char *out = NULL;
    char *argv[] = { "apk", "del", (char *)e->name, NULL };

    snprintf(title, sizeof(title), "Uninstall %.38s", e->name);
    if (pkg_is_core(e->name)) {
        snprintf(text, sizeof(text),
                 "%s is a core desktop or package-manager package and cannot be removed here.",
                 e->name);
        message_render(p, title, text);
        page_wait(in);
        return 0;
    }
    snprintf(text, sizeof(text),
             "Uninstall %s (%s)? Unused dependencies installed for it may also be removed. "
             "Center: uninstall. Menu: cancel.",
             e->name, e->version[0] ? e->version : "installed");
    if (!pkg_confirm(p, in, title, text))
        return 0;
    int status = apk_capture(argv, &out, 64 * 1024, p, title, 300000);
    if (status == 0) {
        pkg_installed_loaded = 0;
        pkg_load_installed();
        pkg_mark_installed();
        logline("conduit: package uninstalled: %s", e->name);
    }
    pkg_show_result(p, in, title, out, status);
    free(out);
    return status == 0;
}

/* Present install directly for absent packages, or Reinstall/Uninstall for installed ones. */
static void pkg_action_page(struct panel *p, struct inputs *in, const struct pkg_entry *e)
{
    const char *installed = e->installed ? (e->version[0] ? e->version : "installed")
                                         : pkg_installed_version(e->name);
    if (!installed) {
        pkg_install_page(p, in, e);
        return;
    }
    int core = pkg_is_core(e->name);
    int sel = 0;
    for (;;) {
        const char *labels[2] = { "Reinstall / Upgrade", "Uninstall package" };
        const char *values[2] = { e->version[0] ? e->version : installed,
                                  core ? "Protected" : "Remove" };
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar(e->name);
        for (int i = 0; i < 2; i++) {
            int y = UI_TITLE_H + i * UI_ROW_H;
            int on = (i == sel);
            int enabled = (i == 0 || !core);
            uint32_t ink = on ? UI_ON_SEL : (enabled ? UI_INK : UI_INK_OFF);
            if (on)
                ui_vgrad(0, y, ui.w, UI_ROW_H, UI_SEL_TOP, UI_SEL_BOTTOM);
            int right = ui.w - UI_PAD;
            int vw = ui_text_width(&UI_SMALL, values[i]);
            ui_text(&UI_SMALL, right - vw, y + UI_SMALL_BASE, values[i],
                    on ? UI_ON_SEL : UI_INK_SOFT, vw + 1);
            ui_text(&UI_ROW, UI_PAD, y + UI_ROW_BASE, labels[i], ink, right - vw - 14 - UI_PAD);
        }
        char info[128];
        snprintf(info, sizeof(info), "Installed: %s (%s)", installed,
                 core ? "core package protected" : "removable");
        ui_text(&UI_SMALL, UI_PAD, UI_TITLE_H + 2 * UI_ROW_H + 18, info,
                UI_INK_SOFT, ui.w - 2 * UI_PAD);
        ui_text(&UI_SMALL, UI_PAD, ui.h - 8,
                "Wheel: choose. Center: open. Menu: back.", UI_INK_SOFT, ui.w - 2 * UI_PAD);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return;
        if (key == KEY_UP || key == KEY_DOWN || key == KEY_LEFT || key == KEY_RIGHT ||
            key == KEY_PAGEUP || key == KEY_PAGEDOWN) {
            sel = 1 - sel;
        } else if (key == KEY_ENTER) {
            if (sel == 0) {
                pkg_install_page(p, in, e);
                return;
            }
            if (core) {
                message_render(p, e->name,
                               "Core system and desktop packages cannot be uninstalled safely.");
                page_wait(in);
            } else {
                pkg_uninstall_page(p, in, e);
                return;
            }
        }
    }
}

/* Browse all packages, or the installed set, and install or remove from the list. */
static void pkg_browse(struct panel *p, struct inputs *in, const char *query, int installed_only)
{
    const struct pkg_entry *list;
    int n;

    if (installed_only) {
        pkg_load_installed();
        list = pkg_installed;
        n = pkg_installed_n;
    } else if (pkg_load_available(p) != 0) {
        message_render(p, "Packages", pkg_error[0] ? pkg_error : "APK did not return a package list.");
        page_wait(in);
        return;
    } else {
        list = pkg_available;
        n = pkg_available_n;
    }
    if (n == 0) {
        message_render(p, installed_only ? "Installed packages" : "Packages",
                       installed_only ? "No packages are installed yet." : "No packages are available.");
        page_wait(in);
        return;
    }
    int hits_cap = installed_only ? PKG_INSTALLED_MAX : n;
    int *hits = calloc((size_t)(hits_cap > 0 ? hits_cap : 1), sizeof(*hits));
    if (!hits)
        return;
    int count = 0;
    for (int i = 0; i < n && count < hits_cap; i++)
        if (pkg_matches(list[i].name, query))
            hits[count++] = i;
    if (count == 0) {
        message_render(p, "Packages", "No package matches that search. Try a shorter name.");
        page_wait(in);
        free(hits);
        return;
    }
    const char *title = installed_only ? "Installed" : (query && query[0] ? "Search" : "Packages");
    int sel = 0;
    for (;;) {
        pkg_list_render(p, list, hits, count, sel, title);
        int key = key_press(in, 1000);
        if (key < 0) {
            free(hits);
            return;
        }
        if (key == KEY_BACK) {
            free(hits);
            return;
        }
        if (key == KEY_UP) sel = (sel - 1 + count) % count;
        else if (key == KEY_DOWN) sel = (sel + 1) % count;
        else if (key == KEY_PAGEUP || key == KEY_LEFT)
            sel = sel - 6 < 0 ? 0 : sel - 6;
        else if (key == KEY_PAGEDOWN || key == KEY_RIGHT)
            sel = sel + 6 >= count ? count - 1 : sel + 6;
        else if (key == KEY_ENTER) {
            struct pkg_entry chosen = list[hits[sel]];
            pkg_action_page(p, in, &chosen);
            if (installed_only) {
                pkg_installed_loaded = 0;
                pkg_load_installed();
                list = pkg_installed;
                n = pkg_installed_n;
                count = 0;
                for (int i = 0; i < n && count < hits_cap; i++)
                    if (pkg_matches(list[i].name, query))
                        hits[count++] = i;
                if (count == 0) {
                    free(hits);
                    return;
                }
                if (sel >= count)
                    sel = count - 1;
            } else {
                pkg_mark_installed();
            }
        }
    }
}

static void packages_page(struct panel *p, struct inputs *in, int action)
{
    if (!package_available()) {
        message_render(p, "Packages", "The desktop's Alpine package keeper is not installed.");
        page_wait(in);
        return;
    }
    if (action == TOOL_PKG_BROWSE) {
        pkg_browse(p, in, "", 0);
    } else if (action == TOOL_PKG_SEARCH) {
        char query[64] = {0};
        int got = text_entry(p, in, "Search packages",
                             "Type a package name.",
                             query, sizeof(query), 0);
        if (got > 0)
            pkg_browse(p, in, query, 0);
    } else if (action == TOOL_PKG_INSTALLED) {
        pkg_browse(p, in, "", 1);
    } else if (action == TOOL_PKG_UPDATE) {
        if (!prompt_wifi_for_download(p, in, "update the package lists"))
            return;
        char *out = NULL;
        char *argv[] = { "apk", "update", NULL };
        int status = apk_capture(argv, &out, 64 * 1024, p, "Package lists", 180000);
        pkg_available_loaded = 0;
        pkg_installed_loaded = 0;
        pkg_show_result(p, in, "Package lists", out, status);
        free(out);
    } else if (action == TOOL_PKG_UPGRADE) {
        if (package_free_mb() < 16) {
            message_render(p, "Upgrade packages",
                           "There is not enough free space to upgrade safely. Free some space first.");
            page_wait(in);
            return;
        }
        if (!pkg_confirm(p, in, "Upgrade packages",
                         "Upgrade all installed Alpine packages? This needs Wi-Fi and can take "
                         "a few minutes. Center: upgrade. Menu: cancel."))
            return;
        if (!prompt_wifi_for_download(p, in, "upgrade packages"))
            return;
        char *out = NULL;
        char *argv[] = { "apk", "upgrade", "--no-cache", NULL };
        int status = apk_capture(argv, &out, 128 * 1024, p, "Upgrade packages", 600000);
        pkg_available_loaded = 0;
        pkg_installed_loaded = 0;
        pkg_show_result(p, in, "Upgrade packages", out, status);
        free(out);
    }
}

/* 1 if name is a plain account name (safe on a command line). */
static int plain_name(const char *name)
{
    return name[0] && strlen(name) < 32 &&
           strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") == strlen(name);
}

/* The desktop's accounts (iridium-desktop users, one name per line), up to
 * max; returns how many. Splits on any whitespace so a line-separated list
 * works as well as a space-separated one. */
static int desktop_users(char users[][32], int max)
{
    char text[512];
    int n = 0;
    if (run_capture(DESKTOP_TOOL " users 2>/dev/null", text, sizeof(text)) != 0)
        return 0;
    for (char *t = strtok(text, " \t\r\n"); t && n < max; t = strtok(NULL, " \t\r\n"))
        if (plain_name(t))
            snprintf(users[n++], 32, "%s", t);
    return n;
}

/* The desktop login: choose the account (when there is more than one), then
 * type its password, checked against the desktop's own accounts. Returns 1
 * with user filled in when the password is right, 0 when cancelled, -1 on
 * stop. While the first account still has its first password a hint says so. */
static int desktop_login(struct panel *p, struct inputs *in, char *user, size_t len)
{
    char users[8][32], pw[64], title[64];
    int n = desktop_users(users, 8), pick = 0;
    if (n == 0) {
        message_render(p, "Desktop", "The desktop has no accounts. Reinstall Iridium's desktop.");
        return page_wait(in) < 0 ? -1 : 0;
    }
    if (n > 1) {
        struct menu m;
        m.n = 0;
        m.title = "Who is this?";
        for (int i = 0; i < n; i++)
            menu_add(&m, users[i], NULL, ROW_TOOL, i);
        for (;;) {
            menu_render(p, &m, pick, -1, 0);
            int key = key_press(in, 1000);
            if (key < 0)
                return -1;
            if (key == KEY_UP || key == KEY_PAGEUP)
                pick = menu_step(&m, pick, -1);
            else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
                pick = menu_step(&m, pick, 1);
            else if (key == KEY_BACK)
                return 0;
            else if (key == KEY_ENTER)
                break;
        }
    }
    snprintf(title, sizeof(title), "Password for %.31s", users[pick]);
    const char *hint = access(IRIDIUM_STATE "/desktop-password-set", F_OK) == 0 ? NULL
                     : "First time: the password is iridium. Change it in Settings.";
    for (;;) {
        int got = text_entry(p, in, title, hint, pw, sizeof(pw), 1);
        if (got <= 0)
            return got;
        char cmd[128];
        snprintf(cmd, sizeof(cmd), DESKTOP_TOOL " check %.31s", users[pick]);
        message_render(p, "Desktop", "Checking...");
        int ok = run_with_input(cmd, pw) == 0;
        memset(pw, 0, sizeof(pw));
        if (ok) {
            snprintf(user, len, "%.31s", users[pick]);
            return 1;
        }
        logline("conduit: desktop login for %s refused", users[pick]);
        message_render(p, "Desktop", "That password is not right. Try again, or press Menu to go back.");
        if (page_wait(in) < 0)
            return -1;
    }
}

/* Settings > Desktop password: the account's current password, then the new
 * one twice. */
static void desktop_password_page(struct panel *p, struct inputs *in)
{
    char user[32], pw[64], again[64], cmd[128];
    if (desktop_login(p, in, user, sizeof(user)) <= 0)
        return;
    if (text_entry(p, in, "New password", NULL, pw, sizeof(pw), 1) <= 0 || !pw[0])
        return;
    if (text_entry(p, in, "Type it again", NULL, again, sizeof(again), 1) <= 0)
        return;
    if (strcmp(pw, again) != 0) {
        message_render(p, "Desktop password", "The two passwords were different. Nothing was changed.");
    } else {
        snprintf(cmd, sizeof(cmd), DESKTOP_TOOL " passwd %s", user);
        if (run_with_input(cmd, pw) == 0) {
            flag_set(IRIDIUM_STATE "/desktop-password-set", 1);
            message_render(p, "Desktop password", "Changed. Use it next time you start the desktop.");
        } else {
            message_render(p, "Desktop password", "The password could not be changed. See /data/podium/logs/desktop.log.");
        }
    }
    memset(pw, 0, sizeof(pw));
    memset(again, 0, sizeof(again));
    page_wait(in);
}

/* Settings > VNC password: shows it with the addresses to connect to. */
static void vnc_page(struct panel *p, struct inputs *in)
{
    char pw[32], ip[96], text[256];
    run_capture(DESKTOP_TOOL " vnc-password 2>/dev/null", pw, sizeof(pw));
    run_capture("ip -4 -o addr show 2>/dev/null | awk '$2 != \"lo\" {sub(\"/.*\", \"\", $4); printf \"%s \", $4}'",
                ip, sizeof(ip));
    snprintf(text, sizeof(text), "Password: %s. While the desktop runs, connect a VNC viewer to %s port 5900.",
             pw[0] ? pw : "(none)", ip[0] ? ip : "this player");
    message_render(p, "VNC password", text);
    page_wait(in);
}

/* Settings > About this player: credits, addresses, and installed components. */
static void about_page(struct panel *p, struct inputs *in)
{
    char ip[96], text[512], kernel[64], desktop[40] = "";
    run_capture("ip -4 -o addr show 2>/dev/null | awk '$2 != \"lo\" {sub(\"/.*\", \"\", $4); printf \"%s \", $4}'",
                ip, sizeof(ip));
    run_capture("uname -r", kernel, sizeof(kernel));
    /* The credit line is required by the licences of the code the player
     * carries; the full texts are staged by make-flash-package.py. A
     * firmware-only build does not mention a desktop it does not carry. */
    if (xp_desktop)
        snprintf(desktop, sizeof(desktop), ", Desktop: %s",
                 access(DESKTOP_ROOT "/usr/bin/Xorg", X_OK) == 0 ? "installed" : "not installed");
    snprintf(text, sizeof(text),
             "Iridium — built on Y2Linux %s%s. The vPod runner derives from "
             "retailos-y1 by spirk0 (GPL-2.0); RepriseOS by lgreitis and contributors "
             "(GPL-3.0); Rockbox by its contributors (GPL-2.0+). Licences and credits: "
             "/usr/share/podium/licenses. Addresses: %s. Systems: %d%s.",
             kernel, xp_reborn ? ", includes Y2 Linux" : "",
             ip[0] ? ip : "none", N_SYSTEMS, desktop);
    message_render(p, "About this player", text);
    page_wait(in);
}

/* Choose which Rockbox fork a computer sees at /.rockbox in USB disk mode. */
static void rb_usb_page(struct panel *p, struct inputs *in)
{
    char list_out[512] = "", cur[48] = "default";
    FILE *rf = fopen(IRIDIUM_STATE "/rb-usb-fork", "re");
    if (rf) {
        if (fgets(cur, sizeof(cur), rf)) cur[strcspn(cur, "\r\n \t")] = 0;
        fclose(rf);
    }
    run_capture("dev=$(/usr/bin/podium-drive path 2>/dev/null) && [ -n \"$dev\" ] && /usr/bin/iridium-rbroot list \"$dev\" 2>/dev/null",
                list_out, sizeof(list_out));

    struct menu m;
    memset(&m, 0, sizeof(m));
    m.title = "Rockbox USB fork";
    menu_add(&m, "default", strcmp(cur, "default") == 0 ? "Active" : NULL, ROW_TOOL, 0);
    for (int i = 0; i < N_SYSTEMS; i++) {
        if (!strncmp(SYSTEMS[i].mode, "rockbox:", 8)) {
            const char *id = SYSTEMS[i].mode + 8;
            menu_add(&m, id, strcmp(cur, id) == 0 ? "Active" : NULL, ROW_TOOL, 0);
        }
    }
    for (char *lp = list_out; lp && *lp; ) {
        char *nl = strchr(lp, '\n');
        if (nl) *nl++ = 0;
        lp[strcspn(lp, "\r\t ")] = 0;
        if (lp[0] && strcmp(lp, "default") != 0) {
            int seen = 0;
            for (int i = 0; i < m.n; i++)
                if (strcmp(m.rows[i].label, lp) == 0) seen = 1;
            if (!seen) menu_add(&m, lp, strcmp(cur, lp) == 0 ? "Active" : NULL, ROW_TOOL, 0);
        }
        lp = nl;
    }

    int sel = 0;
    for (;;) {
        menu_render(p, &m, sel, -1, 0);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK) return;
        if (key == KEY_UP || key == KEY_PAGEUP) sel = menu_step(&m, sel, -1);
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN) sel = menu_step(&m, sel, 1);
        else if (key == KEY_ENTER) {
            char cmd[128], res[256];
            snprintf(cmd, sizeof(cmd), "/usr/bin/iridium-rbroot pref '%s' 2>&1", m.rows[sel].label);
            run_capture(cmd, res, sizeof(res));
            snprintf(res, sizeof(res), "USB disk mode will show '%s' at /.rockbox.", m.rows[sel].label);
            message_render(p, "Rockbox USB fork", res);
            page_wait(in);
            return;
        }
    }
}

/* Format partition 2 of the vPod drive as a clean FAT32 iPod after explicit
 * consent. The tool writes the empty iTunesDB too: without it libgpod and
 * Apple's hosts treat the formatted volume as an uninitialized disk. */
static void format_win_page(struct panel *p, struct inputs *in)
{
    message_render(p, "Format drive for Windows/Linux",
                   "Erase all music and data on the vPod drive and format as FAT32? "
                   "Internal Y2Linux storage stays untouched. No restart is needed. "
                   "Center: erase & format. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    message_render(p, "Format drive for Windows/Linux", "Formatting vPod partition as FAT32...");
    char out[512] = "";
    int rc = run_capture("/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out));
    if (rc == 0)
        profile_forget_guest();
    message_render(p, "Format drive for Windows/Linux",
                   rc == 0 ? "vPod drive is ready as a FAT32 iPod (IPOD). No restart is needed."
                           : (out[0] ? last_line(out) : "Format failed."));
    page_wait(in);
}

/* Erase the vPod drive as a Mac-formatted iPod: the data volume becomes a
 * fresh HFS+ volume named IPOD and the partition is marked as one. The Mac
 * initializes the iPod on its first connection: this kernel's HFS+ writer
 * corrupts a new volume's catalog, so the player leaves it empty and clean.
 * The firmware partition and the card's other partition are untouched, as in
 * the Windows erase; the owner's music and games were on the volume, so the
 * consent screen counts them. */
static void format_mac_page(struct panel *p, struct inputs *in)
{
    message_render(p, "Erase for Mac",
                   "Erase all music and data on the vPod drive and set it up as a Mac-formatted "
                   "iPod (HFS+)? The Mac initializes it on its first connection; Erase for "
                   "Windows initializes it here. Internal Y2Linux storage stays untouched. "
                   "No restart is needed. Center: erase & format. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    message_render(p, "Erase for Mac", "Formatting the vPod drive as HFS+...");
    char out[512] = "";
    int rc = run_capture("/usr/bin/iridium-format-vpod --mac --yes 2>&1", out, sizeof(out));
    if (rc == 0)
        profile_forget_guest();
    message_render(p, "Erase for Mac",
                   rc == 0 ? "Fresh HFS+ volume (IPOD). No restart is needed. "
                             "The Mac sets up the iPod on its first connection."
                           : (out[0] ? last_line(out) : "Format failed."));
    page_wait(in);
}

/* Settings > Rebuild music library: ask the library service for one fresh
 * scan and database build. The service owns the writer lock and refuses while
 * a guest is running; the page only reports that one-line answer so a user
 * never has to learn a shell command for a routine repair. */
static void library_page(struct panel *p, struct inputs *in)
{
    char out[512] = "";
    message_render(p, "Music library", "Rebuilding iTunesDB and the tag views...");
    int rc = run_capture("/usr/bin/iridium-library sync 2>&1", out, sizeof(out));
    if (rc == 0)
        message_render(p, "Music library", out[0] ? last_line(out)
            : "The library update finished; see the service log for details.");
    else
        message_render(p, "Music library", out[0] ? last_line(out)
            : "The library was not rebuilt; see the service log.");
    page_wait(in);
}

/* Update stock Rockbox over Wi-Fi using iridium-rbupdate. */
static void rb_update_page(struct panel *p, struct inputs *in)
{
    const char *fork = access("/data/podium/rb/ipod6g/rockbox.bin", R_OK) == 0
                     ? "ipod6g" : "default";
    message_render(p, "Update Rockbox builds",
                   "Download the latest Rockbox build over Wi-Fi and update the Rockbox folder? "
                   "Music files are kept. Center: update. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    if (!prompt_wifi_for_download(p, in, "update Rockbox"))
        return;
    char out[512] = "", cmd[128];
    snprintf(cmd, sizeof cmd, "/usr/bin/iridium-rbupdate %s 2>&1", fork);
    int rc = run_progress(p, "Update Rockbox builds", cmd, out, sizeof(out));
    message_render(p, "Update Rockbox builds",
                   rc == 0 ? "Rockbox updated cleanly." : (out[0] ? last_line(out) : "Update failed (check Wi-Fi)."));
    page_wait(in);
    profile_save_guest();
}

/* Apps & Software > Update RepriseOS: download the latest published release
 * over Wi-Fi and install its extensions and version marker into the Classic
 * guest. The updater refuses while a guest runs and reports that in one line,
 * so this page only has to show the answer. It does not replace the guest's
 * OS body: a release carries patches, not a per-device assembly. */
static void reprise_update_page(struct panel *p, struct inputs *in)
{
    int has_online = reprise_online_update();
    int online = has_online && network_online();
    if (has_online && !online) {
        int have_sync = reprise_sync_tool();
        message_render(p, "Update RepriseOS", have_sync
                       ? "No Wi-Fi connection. Center: set up Wi-Fi to download the latest RepriseOS. "
                         "Menu: install the matching set already on this player."
                       : "No Wi-Fi connection. Center: set up Wi-Fi to download the latest RepriseOS. "
                         "Menu: cancel. Nothing was downloaded.");
        if (page_wait(in) == KEY_ENTER) {
            online = wifi_setup(p, in);
            if (!online) {
                message_render(p, "Update RepriseOS",
                               "Still offline. Nothing was downloaded.");
                page_wait(in);
            }
        }
        if (!online && !have_sync)
            return;
    }
    if (online)
        message_render(p, "Update RepriseOS",
                       "Download the latest RepriseOS release over Wi-Fi and install its "
                       "extensions into the iPod? Music and settings are kept. "
                       "Center: update. Menu: cancel.");
    else if (reprise_sync_tool())
        message_render(p, "Update RepriseOS",
                       "Install the RepriseOS extension set that matches the installed "
                       "iPod body? Music and settings are kept. "
                       "Center: install. Menu: cancel.");
    else
        return;
    if (page_wait(in) != KEY_ENTER)
        return;
    char out[512] = "";
    const char *cmd = online ? reprise_update_cmd() : "/usr/bin/iridium-reprise-sync apply 2>&1";
    int rc = run_progress(p, "Update RepriseOS", cmd, out, sizeof(out));
    message_render(p, "Update RepriseOS",
                   rc == 0 ? "RepriseOS extensions installed. Start the iPod to load them."
                           : (out[0] ? last_line(out) : "Update failed."));
    page_wait(in);
    profile_save_guest();
}

/* vPod Setup > Reset with latest RepriseOS + Rockbox: the initial-install
 * path behind the 12 s Menu+Select hold. The guest is already stopped. It
 * formats the vPod drive, downloads and verifies the latest RepriseOS release
 * extensions and the latest stock Rockbox build, and stops at the first step
 * that fails so the user sees why. */
static void setup_reset_page(struct panel *p, struct inputs *in)
{
    message_render(p, "Reset vPod",
                   "Reset the vPod drive and install the latest RepriseOS and Rockbox builds? "
                   "This erases all music and data on the vPod drive. Internal storage stays "
                   "untouched. Wi-Fi is needed. Center: reset. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    if (!prompt_wifi_for_download(p, in, "reset the vPod and download RepriseOS and Rockbox"))
        return;
    char out[512] = "";
    message_render(p, "Reset vPod", "Formatting the vPod drive as FAT32...");
    if (run_capture("/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out)) != 0) {
        message_render(p, "Reset vPod", out[0] ? last_line(out) : "Format failed.");
        page_wait(in);
        return;
    }
    profile_forget_guest();
    const char *rpx = reprise_online_update() ? reprise_update_cmd()
                                               : "/usr/bin/iridium-reprise-sync apply 2>&1";
    if (run_progress(p, "Reset vPod", rpx, out, sizeof(out)) != 0) {
        char msg[320];
        snprintf(msg, sizeof msg, "The drive was erased, but RepriseOS did not install: %s",
                 out[0] ? last_line(out) : "use Update RepriseOS only.");
        message_render(p, "Reset vPod", msg);
        page_wait(in);
        return;
    }
    const char *rb_fork = access("/data/podium/rb/ipod6g/rockbox.bin", R_OK) == 0
                        ? "ipod6g" : "default";
    char rb_cmd[128];
    snprintf(rb_cmd, sizeof rb_cmd, "/usr/bin/iridium-rbupdate %s 2>&1", rb_fork);
    if (run_progress(p, "Reset vPod", rb_cmd, out, sizeof(out)) != 0) {
        char msg[320];
        snprintf(msg, sizeof msg, "The drive was erased and RepriseOS is installed, but Rockbox failed: %s",
                 out[0] ? last_line(out) : "check Wi-Fi, then use Update Rockbox only.");
        message_render(p, "Reset vPod", msg);
        page_wait(in);
        return;
    }
    profile_save_guest();
    message_render(p, "Reset vPod", "Ready: RepriseOS and Rockbox are installed. Start the iPod.");
    page_wait(in);
}

/* Apps & Software > RepriseOS extensions/games: the host side of the guest's
 * Extras > Extensions app. The app can only write its own data folder, so it
 * leaves a request there; this page runs the tool, which mounts the shared
 * volume, does the copy or the removal and writes the list back for the app. */
static void reprise_extensions_page(struct panel *p, struct inputs *in, int games)
{
    char out[1024] = "";
    const char *cmd = games ? "/usr/bin/iridium-reprise-extensions --games 2>&1"
                            : "/usr/bin/iridium-reprise-extensions --process 2>&1";
    const char *title = games ? "RepriseOS games" : "RepriseOS extensions";

    message_render(p, title, games
        ? "Install the homebrew games into the iPod? Stop the iPod first. Center: install. Menu: cancel."
        : "Install or update the iPod's extensions? Stop the iPod first. Center: install. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    int rc = run_progress(p, title, cmd, out, sizeof(out));
    message_render(p, title, out[0] ? last_line(out)
                                    : (rc == 0 ? "Finished. Start the iPod."
                                               : "The tool did not finish."));
    page_wait(in);
}

/* Apps & Software > Get Games: the host side of the guest's Extras > Games >
 * Get Games extension. The extension lists the catalog and writes the chosen
 * game to its data folder; this page runs the installer, which downloads the
 * zip, verifies its SHA-256 and installs it on the shared volume. */
static void games_page(struct panel *p, struct inputs *in)
{
    char out[1024] = "";

    message_render(p, "Get Games",
        "Install the game requested in Extras > Games > Get Games? Stop the iPod first. Center: install. Menu: cancel.");
    if (page_wait(in) != KEY_ENTER)
        return;
    if (!prompt_wifi_for_download(p, in, "download the game"))
        return;
    int rc = run_progress(p, "Get Games", "/usr/bin/iridium-games --process 2>&1", out, sizeof(out));
    message_render(p, "Get Games", out[0] ? last_line(out)
        : (rc == 0 ? "Finished. Start the iPod."
                   : "The tool did not finish."));
    page_wait(in);
}

/* Tools > System self-repair: verifies modular overlay and repairs OTA drift. */
static void repair_page(struct panel *p, struct inputs *in)
{
    char out[512] = "", text[640];
    const char *tool = access(IRIDIUM_STATE "/repair.sh", X_OK) == 0
                     ? IRIDIUM_STATE "/repair.sh" : "/usr/bin/iridium-repair";
    char cmd[128];
    snprintf(cmd, sizeof cmd, "%s check 2>&1", tool);
    int rc = run_capture(cmd, out, sizeof(out));
    if (rc == 0) {
        snprintf(text, sizeof(text), "%s Modular overlay is intact. Menu: back.",
                 out[0] ? last_line(out) : "Iridium overlay verified.");
        message_render(p, "System self-repair", text);
        page_wait(in);
        return;
    }
    snprintf(text, sizeof(text),
             "%s Center: run self-repair now (preserves system updates and new trust keys). Menu: back.",
             out[0] ? last_line(out) : "Overlay drift detected.");
    message_render(p, "System self-repair", text);
    if (page_wait(in) != KEY_ENTER)
        return;
    snprintf(cmd, sizeof cmd, "%s repair 2>&1", tool);
    rc = run_capture(cmd, out, sizeof(out));
    message_render(p, "System self-repair",
                   out[0] ? last_line(out) : (rc == 0 ? "Self-repair finished. Menu: back."
                                          : "Self-repair did not finish. See Tools > Logs?"));
    page_wait(in);
}

/* Read the two switches from `podium-flags switches` ("wifi=on", "usb=off").
 * A missing or failing tool reads as both off, which is what the player does
 * without it. */
static void ssh_switches(int *wifi, int *usb)
{
    char out[96];
    *wifi = *usb = 0;
    if (run_capture(FLAGS_TOOL " switches 2>/dev/null", out, sizeof out) != 0)
        return;
    *wifi = strstr(out, "wifi=on") != NULL;
    *usb = strstr(out, "usb=on") != NULL;
}

/* Settings > Wi-Fi SSH and Settings > USB SSH: flip one interface, leave the
 * other as it was, and say what changed. Logins take the password shown in
 * Settings > SSH login; no key is needed. */
static void ssh_switch_toggle(struct panel *p, struct inputs *in, int usb_row)
{
    int wifi, usb;
    ssh_switches(&wifi, &usb);
    int on = !(usb_row ? usb : wifi);
    char cmd[96], out[256];
    snprintf(cmd, sizeof cmd, FLAGS_TOOL " set %s %s 2>&1", usb_row ? "usb" : "wifi",
             on ? "on" : "off");
    int rc = run_capture(cmd, out, sizeof out);
    logline("conduit: %s SSH %s (rc %d)", usb_row ? "USB" : "Wi-Fi", on ? "on" : "off", rc);
    if (rc != 0) {
        message_render(p, "SSH", out[0] ? last_line(out)
                                         : "SSH could not be changed. Menu: back.");
    } else if (usb_row) {
        message_render(p, on ? "USB SSH: on" : "USB SSH: off",
                       on ? "Connect the USB cable and log in at 10.42.0.1 while Iridium is on "
                            "screen. While the iPod runs, its USB port belongs to the iPod. "
                            "SSH login shows the user and password. Menu: back."
                          : "The player no longer accepts SSH over USB. Menu: back.");
    } else {
        message_render(p, on ? "Wi-Fi SSH: on" : "Wi-Fi SSH: off",
                       on ? "Log in at the player's Wi-Fi address. SSH login shows the "
                            "address, user and password. Menu: back."
                          : "The player no longer accepts SSH over Wi-Fi. Menu: back.");
    }
    page_wait(in);
}

/* Settings > Wi-Fi SSH in guest. Off by default. Turning it on keeps the Wi-Fi
 * listener up while a vPod firmware owns the USB port, where USB SSH is
 * impossible; the flags watcher applies it within two seconds. */
static void wifi_guest_toggle(struct panel *p, struct inputs *in)
{
    int on = !wifi_guest_on();
    flag_set(WIFI_GUEST_FLAG, on);
    logline("conduit: Wi-Fi SSH during guests %s", on ? "on" : "off");
    message_render(p, on ? "Wi-Fi SSH in iPod: on" : "Wi-Fi SSH in iPod: off",
                   on ? "SSH stays reachable on the Wi-Fi address while a firmware runs. "
                        "USB SSH is off then. Menu: back."
                      : "SSH is off on Wi-Fi while a firmware runs, and USB SSH is off then "
                        "too. Menu: back.");
    page_wait(in);
}

/* Settings > Keep screen on (USB): stop the guest sleeping while the player
 * has external power, so a test or a panel capture always finds a live screen.
 * The front end does the work, one wheel nudge every 20 s: a detent down and a
 * detent up, which is the smallest input the guest's backlight timer answers
 * to, and it leaves the selection where it was. */
static void keep_awake_toggle(struct panel *p, struct inputs *in)
{
    int on = !keep_awake_on();
    flag_set(KEEP_AWAKE_FLAG, on);
    logline("conduit: keep awake on USB %s", on ? "on" : "off");
    message_render(p, on ? "Keep screen on: on" : "Keep screen on: off",
                   on ? "USB or charger power keeps the iPod awake. It gets one wheel nudge "
                        "every 20 s: a click down and back, so the selection stays put. "
                        "Menu: back."
                      : "The iPod sleeps on its own idle timer again, as a real iPod does. "
                        "Menu: back.");
    page_wait(in);
}

/* ---- setup progress and naming helpers ---------------------------------- */

static int pending_exists(void)
{
    return access(ONBOARDING_FILE, F_OK) == 0;
}

static int pending_read(const char *key, char *out, size_t len)
{
    out[0] = 0;
    FILE *f = fopen(ONBOARDING_FILE, "re");
    if (!f)
        return 0;
    size_t kl = strlen(key);
    char line[512];
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            snprintf(out, len, "%s", line + kl + 1);
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Save the setup answers before the restart; fsync so a power loss after the
 * reboot still resumes with the name and firmware the owner chose. */
static int pending_save(const char *user, const char *player, const char *host,
                        int pct, const char *fw)
{
    char text[768];
    int n = snprintf(text, sizeof text, "user=%s\nplayer=%s\nhost=%s\npct=%d\nfirmware=%s\n",
                     user ? user : "", player, host, pct, fw ? fw : "");
    if (n < 0 || (size_t)n >= sizeof text)
        return -1;
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.new", ONBOARDING_FILE);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    int ok = write(fd, text, (size_t)n) == n && fsync(fd) == 0;
    if (close(fd) != 0)
        ok = 0;
    if (!ok || rename(tmp, ONBOARDING_FILE) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static void save_vpod_name_cache(const char *name)
{
    char line[180], cid[80];
    snprintf(line, sizeof line, "%s\n", name);
    if (write_text_atomic(IRIDIUM_STATE "/vpod-name", line) != 0)
        logline("conduit: could not save vPod name cache");
    card_cid(cid, sizeof cid);
    snprintf(line, sizeof line, "%s\n", cid);
    write_text_atomic(IRIDIUM_STATE "/vpod-name-cid", line);
    snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", name);
    vpod_name_known = 1;
}

/* iridium-vpod label --from-name works on both FAT32 and HFS+ (through
 * iridium-fatlabel's catalog patch) and updates the cached drive label. */
static int set_vpod_label_from_name(const char *name)
{
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "label", "--from-name", name, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* The firmware this package will start after setup: the single system for a
 * one-firmware image, else the remembered choice, else RepriseOS. */
static const char *onboarding_target_firmware(void)
{
    static char fw[48];
    fw[0] = 0;
    int idx = xp_single[0] && experience_allows(xp_single) ? system_index(xp_single) : -1;
    if (idx < 0)
        idx = mode_remembered();
    if (idx < 0)
        idx = system_index("reprise");
    if (idx < 0)
        idx = system_index("rockbox");
    if (idx < 0)
        for (int i = 0; i < N_SYSTEMS; i++)
            if (strcmp(SYSTEMS[i].mode, "desktop") != 0) {
                idx = i;
                break;
            }
    if (idx >= 0)
        snprintf(fw, sizeof fw, "%s", SYSTEMS[idx].mode);
    else if (xp_single[0])
        snprintf(fw, sizeof fw, "%s", xp_single);
    return fw;
}

/* 1 when the card has a readable vPod volume (podium-drive's own check). */
static int vpod_drive_ready(void)
{
    char out[256] = "";
    if (run_capture("/usr/bin/podium-drive path 2>/dev/null", out, sizeof out) != 0)
        return 0;
    char *nl = strchr(out, '\n');
    if (nl) *nl = 0;
    return out[0] == '/';
}

static int has_guest_system(void)
{
    for (int i = 0; i < N_SYSTEMS; i++)
        if (strcmp(SYSTEMS[i].mode, "desktop") != 0)
            return 1;
    return 0;
}

/* Ask which computer the vPod drive is for: Mac uses HFS+, Windows and
 * Linux use FAT32. Returns 1 with fmt set to "mac" or "windows",
 * 0 on Back/stop. */
static int ask_host_fmt(struct panel *p, struct inputs *in, char *fmt, size_t cap)
{
    struct menu m;
    m.n = 0;
    m.title = "Which computer?";
    menu_add(&m, "Mac", "HFS+", ROW_TOOL, 0);
    menu_add(&m, "Windows or Linux", "FAT32", ROW_TOOL, 1);
    int sel = 0;
    for (;;) {
        menu_render(p, &m, sel, -1, 0);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return 0;
        if (key == KEY_UP || key == KEY_PAGEUP)
            sel = menu_step(&m, sel, -1);
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
            sel = menu_step(&m, sel, 1);
        else if (key == KEY_ENTER)
            break;
    }
    snprintf(fmt, cap, "%s", sel == 0 ? "mac" : "windows");
    return 1;
}

/* Onboarding for a card that needs its vPod space: name, suggested player
 * name (editable), computer format, storage share, then a restart that stages
 * the card. After the restart onboarding completes with Wi-Fi and firmware. */
static void card_setup_wizard(struct panel *p, struct inputs *in, long card_mb)
{
    static const struct ui_hint name_hints[] = {
        {UG_OK, "Use this name"}, {UG_PLAY, "Edit"}, {UG_BACK, "Back"},
    };
    char name[128] = "", suggestion[160] = "", host[16] = "windows";
    int want = 80;
    if (pending_exists()) {
        pending_read("user", name, sizeof name);
        pending_read("player", suggestion, sizeof suggestion);
        char tmp[32] = "";
        if (pending_read("host", tmp, sizeof tmp) && tmp[0])
            snprintf(host, sizeof host, "%s", tmp);
        if (pending_read("pct", tmp, sizeof tmp)) {
            int v = atoi(tmp);
            if (v >= 10 && v <= 90)
                want = v;
        }
    }
    int redraw_name = 1;
    for (;;) {
        if (redraw_name) {
            int got = text_entry_ex(p, in, "Your name", "Type your name with the wheel.",
                                    name, sizeof name, 0, name[0] ? name : NULL);
            if (got <= 0)
                return;
            trim_name(name);
            if (!name[0])
                snprintf(name, sizeof name, "My");
            if (!suggestion[0])
                snprintf(suggestion, sizeof suggestion, "%s's Y2", name);
            redraw_name = 0;
        }
        int back = 0;
        for (;;) {
            char text[360];
            snprintf(text, sizeof text,
                     "Your iPod will be named:\n\"%s\"\nYou can change it later in Settings > Name.",
                     suggestion);
            message_render_hints(p, "Name your iPod", text, name_hints, 3);
            int key = page_wait(in);
            if (key < 0)
                return;
            if (key == KEY_ENTER)
                break;
            if (key == KEY_PLAYPAUSE) {
                char edited[160];
                snprintf(edited, sizeof edited, "%s", suggestion);
                int got = text_entry_ex(p, in, "iPod name", "Type the iPod name with the wheel.",
                                        edited, sizeof edited, 0, edited);
                if (got < 0)
                    return;
                if (got == 1) {
                    trim_name(edited);
                    if (edited[0])
                        snprintf(suggestion, sizeof suggestion, "%s", edited);
                }
                continue;
            }
            back = 1;
            break;
        }
        if (back) {
            redraw_name = 1;
            continue;
        }
        if (!ask_host_fmt(p, in, host, sizeof host))
            continue;
        int slider_back = 0;
        for (;;) {
            char line[96], title[48];
            long nvp = card_mb * want / 100, nlin = card_mb - nvp;
            ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
            ui_title_bar("Prepare microSD card");
            int x = UI_PAD, w = ui.w - 2 * UI_PAD, y = UI_TITLE_H + 36, h = 20;
            ir_osos_bar(ui.back, ui.w, ui.h, x, y, w, h, 100 - want,
                        iridium_theme_is_dark());
            snprintf(title, sizeof title, "Media / vPod share: %d%% of %.1f GB card", want, card_mb / 1024.0);
            ui_text(&UI_ROW, x, y - 10, title, UI_INK, w);
            snprintf(line, sizeof line, "Y2Linux apps & docs:  %.1f GB", nlin / 1024.0);
            ui_text(&UI_SMALL, x, y + h + 18, line, UI_INK, w);
            snprintf(line, sizeof line, "vPod / Music pool:    %.1f GB", nvp / 1024.0);
            ui_text(&UI_SMALL, x, y + h + 34, line, UI_INK, w);
            ui_text(&UI_SMALL, UI_PAD, ui.h - 8, "Wheel: adjust. Center: next. Menu: back.",
                    UI_INK_SOFT, ui.w - 2 * UI_PAD);
            ui_present(p);
            int key = key_press(in, 1000);
            if (key < 0)
                return;
            if (key == KEY_BACK) {
                slider_back = 1;
                break;
            }
            if (key == KEY_UP || key == KEY_PAGEUP || key == KEY_LEFT) want -= 5;
            else if (key == KEY_DOWN || key == KEY_PAGEDOWN || key == KEY_RIGHT) want += 5;
            else if (key == KEY_ENTER) break;
            want = want < 10 ? 10 : want > 90 ? 90 : want;
        }
        if (slider_back)
            continue;
        char text[640], cmd[64];
        snprintf(text, sizeof(text),
                 "The microSD card only will be formatted (internal storage is untouched) for %s: "
                 "%.1f GB for Linux apps/docs and %.1f GB for the vPod. "
                 "The player will restart (reboot) now to prepare the card. After the restart, "
                 "setup continues with Wi-Fi and your firmware. Center: restart and prepare. Menu: cancel.",
                 !strcmp(host, "mac") ? "Mac (HFS+)" : "Windows or Linux (FAT32)",
                 (card_mb - card_mb * want / 100) / 1024.0, (card_mb * want / 100) / 1024.0);
        message_render(p, "Prepare microSD?", text);
        int key = page_wait(in);
        if (key < 0)
            return;
        if (key != KEY_ENTER)
            return;
        char fw[48];
        snprintf(fw, sizeof fw, "%s", onboarding_target_firmware());
        if (pending_save(name, suggestion, host, want, fw) != 0) {
            message_render(p, "Prepare microSD?", "Could not save the setup answers; nothing was changed.");
            page_wait(in);
            return;
        }
        int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        int n = snprintf(cmd, sizeof(cmd), "stage %d %s\n", want, host);
        if (fd < 0 || write(fd, cmd, (size_t)n) != n) {
            if (fd >= 0)
                close(fd);
            unlink(ONBOARDING_FILE);
            message_render(p, "Prepare microSD?", "Could not save the card request; nothing was changed.");
            page_wait(in);
            return;
        }
        fsync(fd);
        close(fd);
        logline("conduit: storage stage %d%% for %s requested; restarting", want, host);
        message_render(p, "Prepare microSD",
                       "The player is restarting (reboot) now to prepare the card. Keep it charging.");
        sync();
        if (system("/sbin/reboot") != 0)
            logline("conduit: reboot failed");
        return;
    }
}

/* Settings > Storage: how the microSD card is shared between Y2Linux (its
 * files, Reborn's music, the desktop's apps) and the vPod drive. Two bars
 * show each side's size and use; the wheel moves the vPod share in 5% steps;
 * Center checks the plan (iridium-split plan: do the files fit?) and asks to
 * confirm. The change needs the card unmounted, so it is recorded in
 * SPLIT_REQUEST and the player restarts: S02iridium-split applies it before
 * the card is mounted, keeping every file. */
static void onboarding_ask_name_and_finish(struct panel *p, struct inputs *in);

static void storage_page(struct panel *p, struct inputs *in)
{
    char info[128] = "", out[512] = "";
    long card_mb = 0;
    message_render(p, "Storage", "Inspecting microSD card...");
    run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    if (!strncmp(info, "missing", 7)) {
        message_render(p, "Storage",
                       "No microSD card detected. Iridium starts and runs from internal storage. "
                       "Insert a microSD card, then choose vPod Drive > Set up microSD card.");
        page_wait(in);
        return;
    }
    if (sscanf(strchr(info, ' ') ? strchr(info, ' ') + 1 : info, "%ld", &card_mb) != 1 || card_mb <= 0)
        card_mb = 0;
    /* A new card, a setup that did not finish (its answers are still
     * pending), or a split card whose vPod volume is unreadable runs the full
     * wizard: name, player name, computer format, space and the restart. */
    int is_split = !strncmp(info, "split ", 6);
    int needs_stage = pending_exists() || (is_split && !vpod_drive_ready()) ||
        ((!strncmp(info, "single ", 7) || !strncmp(info, "unpartitioned ", 14)) && card_mb > 0);
    if (needs_stage) {
        if (card_mb > 0) {
            card_setup_wizard(p, in, card_mb);
        } else {
            message_render(p, "Storage", "The card size could not be read. Reinsert the card and try again.");
            page_wait(in);
        }
        return;
    }
    /* A prepared card without a stored player name finishes onboarding
     * without reformatting its music volume. */
    if (is_split && !vpod_name_known) {
        onboarding_ask_name_and_finish(p, in);
        return;
    }

    long card = 0, lin = 0, lin_used = -1, vp = 0, vp_used = -1;
    int pct = 0;
    if (run_capture(SPLIT_TOOL " status 2>&1", out, sizeof(out)) != 0 ||
        sscanf(out, "card %ld linux %ld %ld vpod %ld %ld vpod_percent %d",
               &card, &lin, &lin_used, &vp, &vp_used, &pct) < 6) {
        message_render(p, "Storage", out[0] ? last_line(out) : "The card could not be read.");
        page_wait(in);
        return;
    }
    int want = (pct + 2) / 5 * 5;
    for (;;) {
        char line[96];
        long total = lin + vp, nvp = total * want / 100, nlin = total - nvp;
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar("Storage");
        /* the card as one bar: Y2Linux's part plain, the vPod's selected */
        int x = UI_PAD, w = ui.w - 2 * UI_PAD, y = UI_TITLE_H + 36, h = 20;
        ir_osos_bar(ui.back, ui.w, ui.h, x, y, w, h, want, iridium_theme_is_dark());
        snprintf(line, sizeof(line), "vPod drive: %d%% of the card", want);
        ui_text(&UI_ROW, x, y - 10, line, UI_INK, w);
        snprintf(line, sizeof(line), "Y2Linux  %.1f GB  (now %.1f GB, %.1f GB used)",
                 nlin / 1024.0, lin / 1024.0, lin_used / 1024.0);
        ui_text(&UI_SMALL, x, y + h + 18, line, UI_INK, w);
        snprintf(line, sizeof(line), "vPod  %.1f GB  (now %.1f GB, %.1f GB used)",
                 nvp / 1024.0, vp / 1024.0, vp_used / 1024.0);
        ui_text(&UI_SMALL, x, y + h + 34, line, UI_INK, w);
        ui_text(&UI_SMALL, UI_PAD, ui.h - 8, "Wheel: change. Center: apply. Menu: back.",
                UI_INK_SOFT, ui.w - 2 * UI_PAD);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return;
        if (key == KEY_UP || key == KEY_PAGEUP || key == KEY_LEFT)
            want -= 5;
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN || key == KEY_RIGHT)
            want += 5;
        else if (key == KEY_ENTER)
            break;
        want = want < 10 ? 10 : want > 90 ? 90 : want;
    }
    if (want == (pct + 2) / 5 * 5)
        return;
    char cmd[96], plan[512], text[600];
    message_render(p, "Storage", "Checking that the files fit...");
    snprintf(cmd, sizeof(cmd), SPLIT_TOOL " plan %d 2>&1", want);
    long plin = 0, pvp = 0, move = 0;
    if (run_capture(cmd, plan, sizeof(plan)) != 0 ||
        sscanf(plan, "linux %ld vpod %ld move_mb %ld", &plin, &pvp, &move) != 3) {
        snprintf(text, sizeof(text), "This split does not fit: %s",
                 strncmp(plan, "iridium-split: ", 15) ? plan : plan + 15);
        message_render(p, "Storage", text);
        page_wait(in);
        return;
    }
    snprintf(text, sizeof(text),
             "Y2Linux gets %.1f GB and the vPod drive %.1f GB. Every file stays. The player "
             "will restart (reboot) now to change the card before it starts; %s Keep it charging. "
             "Center: restart and change. Menu: cancel.",
             plin / 1024.0, pvp / 1024.0,
             move > 256 ? "files must move, so this can take several minutes." : "this takes about a minute.");
    message_render(p, "Change the split?", text);
    if (page_wait(in) != KEY_ENTER)
        return;
    int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int n = snprintf(cmd, sizeof(cmd), "%d\n", want);
    if (fd < 0 || write(fd, cmd, (size_t)n) != n) {
        message_render(p, "Storage", "The request could not be saved; nothing was changed.");
        if (fd >= 0)
            close(fd);
        page_wait(in);
        return;
    }
    fsync(fd);
    close(fd);
    logline("conduit: storage split to vPod %d%% requested; restarting", want);
    message_render(p, "Storage", "The player is restarting (reboot) now to change the card. Keep it charging.");
    sync();
    if (system("/sbin/reboot") != 0)
        logline("conduit: reboot failed");
}

/* Name (e.g. "mmcblk0") of the removable microSD card, or NULL when absent. */
static const char *sd_block_name(char *buf, size_t size)
{
    DIR *d = opendir("/sys/block");
    struct dirent *de;

    if (!d)
        return NULL;
    while ((de = readdir(d)) != NULL) {
        char p[280], typ[16] = "";
        FILE *f;
        if (strncmp(de->d_name, "mmcblk", 6) != 0)
            continue;
        snprintf(p, sizeof p, "/sys/block/%s/device/type", de->d_name);
        f = fopen(p, "re");
        if (!f)
            continue;
        if (fgets(typ, sizeof typ, f))
            typ[strcspn(typ, " \t\r\n")] = 0;
        fclose(f);
        if (strcmp(typ, "SD") == 0) {
            snprintf(buf, size, "%s", de->d_name);
            closedir(d);
            return buf;
        }
    }
    closedir(d);
    return NULL;
}

/* 1 when a microSD card is in the slot. The vPod's drive lives on the card,
 * as an iPod's disk does, so a guest never starts without one. */
static int vpod_card_present(void)
{
    char info[64] = "", sd[32];
    if (access(SPLIT_TOOL, X_OK) != 0)
        return sd_block_name(sd, sizeof sd) != NULL || access("/dev/mmcblk1", F_OK) == 0;
    run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    return info[0] && strncmp(info, "missing", 7) != 0;
}

/* 1 when a guest may start: the microSD card is split, its vPod volume is
 * readable, and no setup step is pending. The desktop needs no card. */
static int guest_ready_for_mode(const char *mode)
{
    if (mode && !strcmp(mode, "desktop"))
        return 1;
    char info[64] = "";
    if (access(SPLIT_TOOL, X_OK) == 0)
        run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    else
        snprintf(info, sizeof info, "%s", vpod_card_present() ? "split 0" : "missing");
    if (strncmp(info, "split ", 6) != 0)
        return 0;
    if (pending_exists() || !vpod_name_known)
        return 0;
    return vpod_drive_ready();
}

/* Detect a microSD card inserted or swapped while the selector runs. The
 * first call records the boot card (main already restored its profile); a
 * later change adopts the new card's name, settings and Wi-Fi/Bluetooth. */
static char card_seen_cid[64];
static int card_seen_ready;
static int card_profile_changed(void)
{
    char cid[80] = "", path[160], sd[32];
    const char *dev = sd_block_name(sd, sizeof sd);
    if (dev) {
        snprintf(path, sizeof path, "/sys/block/%s/device/cid", dev);
        FILE *f = fopen(path, "re");
        if (f) {
            if (!fgets(cid, sizeof cid, f))
                cid[0] = 0;
            fclose(f);
        }
        cid[strcspn(cid, "\r\n")] = 0;
    }
    if (!card_seen_ready) {
        card_seen_ready = 1;
        snprintf(card_seen_cid, sizeof card_seen_cid, "%s", cid);
        return 0;
    }
    if (!strcmp(cid, card_seen_cid))
        return 0;
    logline("conduit: microSD %s", cid[0] ? "changed" : "removed");
    snprintf(card_seen_cid, sizeof card_seen_cid, "%s", cid);
    if (!cid[0])
        return 0;
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        system("/usr/bin/iridium-profile restore >/dev/null 2>&1");
    else if (access("/usr/bin/iridium-keychain", X_OK) == 0)
        system("/usr/bin/iridium-keychain restore >/dev/null 2>&1");
    card_profile_at_boot = card_has_profile();
    onboarding_offered = 0;
    card_setup_announced = 0;
    return 1;
}

/* First use of a card: one that is not yet split for the vPod is offered
 * the set-up once (its CID is remembered, so "Not now" sticks). The same
 * flow stays in vPod Drive > Set up microSD card. */
#define CARDS_SEEN "/data/podium/cards-seen"

/* The first-use set-up prompt: one line of purpose, then the short steps
 * and what the restart does. Kept as a macro so the render test shows the
 * same text. */
#define CARD_SETUP_TEXT \
    "Get this card ready for your iPod.\n" \
    "Next:\n" \
    "- Your name and iPod name\n" \
    "- Mac or Windows/Linux\n" \
    "- Space for the vPod\n" \
    "The player restarts, then sets up Wi-Fi."

/* vPod Drive > Erase microSD card: reset the vPod by erasing the whole card
 * (music, videos, games, the iPod's settings and Y2Linux's files on it) and
 * setting it up again. Two confirmations, then the card's "seen" mark, the
 * guest profile and the stored vPod name are dropped so the next start
 * treats it as a new card; S02iridium-split erases it before anything mounts
 * it (iridium-split factory), and the start after that offers the set-up
 * (space for the vPod), then naming and Wi-Fi. Internal storage is not
 * touched. A card set up elsewhere that is inserted instead is adopted, as
 * at any start. */
static void card_reset_page(struct panel *p, struct inputs *in)
{
    static const struct ui_hint go[] = {{UG_OK, "Continue"}, {UG_BACK, "Cancel"}};
    static const struct ui_hint erase[] = {{UG_OK, "Erase"}, {UG_BACK, "Cancel"}};
    char cid_path[128], sd[32], cid[64] = "", line[80];

    if (!sd_block_name(sd, sizeof sd)) {
        message_render(p, "Erase microSD card",
                       "No microSD card detected. Insert a card first; nothing was erased.");
        page_wait(in);
        return;
    }
    message_render_hints(p, "Erase microSD card",
                         "Start over with this card: everything on it is erased - music, "
                         "videos, games and your iPod's settings. Then you set it up again "
                         "like a new card. The player restarts (reboots) to erase it. "
                         "The Y2's own storage is not touched.",
                         go, 2);
    if (page_wait(in) != KEY_ENTER)
        return;
    message_render_hints(p, "Erase everything?",
                         "This cannot be undone. Sync your music back from the computer "
                         "afterwards. Center: erase and restart. Menu: cancel.", erase, 2);
    if (page_wait(in) != KEY_ENTER)
        return;

    /* Forget that this card was offered its set-up, so it is offered again. */
    snprintf(cid_path, sizeof cid_path, "/sys/block/%s/device/cid",
             sd_block_name(sd, sizeof sd) ? sd : "mmcblk1");
    FILE *f = fopen(cid_path, "re");
    if (f) {
        if (!fgets(cid, sizeof cid, f))
            cid[0] = 0;
        fclose(f);
    }
    cid[strcspn(cid, "\r\n")] = 0;
    FILE *in_f = fopen(CARDS_SEEN, "re"), *out_f = fopen(CARDS_SEEN ".new", "we");
    if (in_f && out_f) {
        while (fgets(line, sizeof line, in_f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] && strcmp(line, cid))
                fprintf(out_f, "%s\n", line);
        }
    }
    if (in_f)
        fclose(in_f);
    if (out_f) {
        fclose(out_f);
        rename(CARDS_SEEN ".new", CARDS_SEEN);
    }
    profile_forget_guest();
    unlink(IRIDIUM_STATE "/vpod-name");
    unlink(IRIDIUM_STATE "/vpod-name-cid");
    unlink(ONBOARDING_FILE);

    int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, "factory\n", 8) != 8) {
        if (fd >= 0)
            close(fd);
        message_render(p, "Erase microSD card", "The request could not be saved; nothing was erased.");
        page_wait(in);
        return;
    }
    fsync(fd);
    close(fd);
    logline("conduit: microSD card %s erase requested; restarting", cid[0] ? cid : "(no CID)");
    message_render(p, "Erase microSD card",
                   "The player is restarting (reboot) now to erase the card. When it starts again, "
                   "setup asks for your name, computer format, storage and Wi-Fi.");
    sync();
    if (system("/sbin/reboot") != 0)
        logline("conduit: reboot failed");
}
static void card_onboarding(struct panel *p, struct inputs *in)
{
    char info[64] = "", cid[64] = "", line[80], sd[32], cid_path[128];
    if (access(SPLIT_TOOL, X_OK) != 0)
        return;
    run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    if (strncmp(info, "single ", 7) != 0 && strncmp(info, "unpartitioned ", 14) != 0)
        return;
    snprintf(cid_path, sizeof cid_path, "/sys/block/%s/device/cid",
             sd_block_name(sd, sizeof sd) ? sd : "mmcblk1");
    FILE *f = fopen(cid_path, "re");
    if (f) {
        if (!fgets(cid, sizeof(cid), f))
            cid[0] = 0;
        fclose(f);
    }
    cid[strcspn(cid, "\r\n")] = 0;
    if (!cid[0])
        return;
    f = fopen(CARDS_SEEN, "re");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strcmp(line, cid)) {
                fclose(f);
                return;
            }
        }
        fclose(f);
    }
    f = fopen(CARDS_SEEN, "ae");
    if (f) {
        fprintf(f, "%s\n", cid);
        fclose(f);
    }
    static const struct ui_hint hints[] = {{UG_OK, "Set up"}, {UG_BACK, "Not now"}};
    logline("conduit: new microSD card %s (%s): offering set-up", cid, info);
    message_render_hints(p, "Set up microSD card", CARD_SETUP_TEXT, hints, 2);
    if (page_wait(in) == KEY_ENTER)
        storage_page(p, in);
}

static void trim_name(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

/* Apply the player name to the card where the format allows it, and cache it
 * so the selector knows the name on every later start. HFS+ cannot be renamed
 * through the kernel mount; iridium-vpod label --from-name patches its label
 * directly through iridium-fatlabel. */
static void onboarding_apply_name(const char *player, const char *host)
{
    int mac = host && !strcmp(host, "mac");
    if (!mac && run_vpod_name_set(player) == 0) {
        logline("conduit: vPod named %s", player);
    } else {
        if (set_vpod_label_from_name(player) == 0)
            logline("conduit: vPod label follows %s", player);
        else
            logline("conduit: vPod label could not be set");
    }
    save_vpod_name_cache(player);
    profile_save_host();
}

/* Onboarding's Wi-Fi step, shown only while the player is offline. OK goes
 * straight to the network list with the radio already switched on, and a
 * connection moves setup on by itself (wifi_setup). Returns 1 when online. */
static int onboarding_wifi(struct panel *p, struct inputs *in)
{
    static const struct ui_hint wifi_hints[] = {{UG_OK, "Choose a network"}, {UG_BACK, "Skip"}};
    if (network_online())
        return 1;
    message_render_hints(p, "Connect to Wi-Fi",
                         "Wi-Fi keeps the iPod software up to date. You can also set it up later in Settings.",
                         wifi_hints, 2);
    return page_wait(in) == KEY_ENTER ? wifi_setup(p, in) : 0;
}

/* Set up the firmware selected for this image after the card is ready:
 * RepriseOS update, Rockbox-family build download, or nothing for the stock
 * iPod firmware (it is already installed). */
static void onboarding_firmware(struct panel *p, struct inputs *in, const char *fw, const char *player)
{
    static const struct ui_hint update_hints[] = {{UG_OK, "Update"}, {UG_BACK, "Skip"}};
    static const struct ui_hint ok_cont[] = {{UG_OK, "Continue"}};
    char out[512] = "";
    if (!fw)
        return;
    if (!strncmp(fw, "rockbox", 7)) {
        if (!network_online() || access("/usr/bin/iridium-rbupdate", X_OK) != 0)
            return;
        char fork[40] = "default";
        if (fw[7] == ':' && fw[8])
            snprintf(fork, sizeof fork, "%s", fw + 8);
        if (!fork[0] || strspn(fork, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(fork))
            snprintf(fork, sizeof fork, "default");
        char text[300];
        snprintf(text, sizeof text,
                 "Download the latest Rockbox build for \"%s\" over Wi-Fi now? You can skip and update later in Apps & Software.",
                 player && player[0] ? player : "iPod");
        message_render_hints(p, "Set up Rockbox", text, update_hints, 2);
        int key = page_wait(in);
        if (key == KEY_ENTER) {
            char cmd[160];
            snprintf(cmd, sizeof cmd, "/usr/bin/iridium-rbupdate %s 2>&1", fork);
            int rc = run_progress(p, "Set up Rockbox", cmd, out, sizeof out);
            message_render_hints(p, "Set up Rockbox",
                                 rc == 0 ? "Rockbox build installed."
                                         : (out[0] ? last_line(out)
                                                   : "Rockbox could not be updated. You can try again later."),
                                 ok_cont, 1);
            page_wait(in);
        }
        return;
    }
    if (!strcmp(fw, "reprise") || !strcmp(fw, "ipod")) {
        if (network_online() && reprise_update_available() &&
            access("/data/podium/guest/classic/reprise.bin", R_OK) == 0) {
            message_render_hints(p, "Update RepriseOS",
                                 "A newer RepriseOS update is available. Install it now?",
                                 update_hints, 2);
            int key = page_wait(in);
            if (key == KEY_ENTER) {
                const char *cmd = reprise_online_update() ? reprise_update_cmd()
                                                           : "/usr/bin/iridium-reprise-sync apply 2>&1";
                int rc = run_progress(p, "Update RepriseOS", cmd, out, sizeof out);
                message_render_hints(p, "Update RepriseOS",
                                     rc == 0 ? "RepriseOS is up to date."
                                             : (out[0] ? last_line(out)
                                                       : "Update failed. You can update later from the Home menu."),
                                     ok_cont, 1);
                page_wait(in);
                profile_save_guest();
            }
        }
    }
}

/* The last onboarding steps: Wi-Fi, the firmware's own setup, then the
 * finish page. When the card can run the image's firmware, the finish page
 * starts it (OK) and turns on "Start last system at power-on", so setup ends
 * inside RepriseOS (or the image's single firmware) instead of on a menu;
 * Menu opens the Iridium menu without starting anything. A card that cannot
 * run a guest yet (a Mac volume waiting for its first Mac connection) gets
 * the old "open Iridium" page. The pending file is removed before the
 * readiness check, because guest_ready_for_mode() refuses a guest while setup
 * is pending; all of setup's work is done by then. */
static void onboarding_finish(struct panel *p, struct inputs *in, const char *player,
                              const char *host, const char *fw)
{
    static const struct ui_hint ok_cont[] = {{UG_OK, "Open Iridium"}};
    int online = onboarding_wifi(p, in);
    const char *target = fw && fw[0] ? fw : onboarding_target_firmware();
    onboarding_firmware(p, in, target, player);
    unlink(ONBOARDING_FILE);
    sync();
    profile_save_host();
    onboarding_force = 0;

    const char *name = vpod_name_cache[0] ? vpod_name_cache : player;
    int mac = host && !strcmp(host, "mac");
    int idx = target && target[0] ? system_index(target) : -1;
    int can_start = idx >= 0 && guest_ready_for_mode(SYSTEMS[idx].mode);
    char text[320];
    if (can_start) {
        char ok_label[48];
        snprintf(ok_label, sizeof ok_label, "Start %s", SYSTEMS[idx].label);
        const struct ui_hint start_hints[] = {{UG_OK, ok_label}, {UG_BACK, "Iridium menu"}};
        snprintf(text, sizeof text,
                 "\"%s\" is ready. %s starts now, and each time you turn the player on.%s",
                 name, SYSTEMS[idx].label, online ? "" : " Wi-Fi is in Settings when you want it.");
        message_render_hints(p, "You're all set", text, start_hints, 2);
        int key = page_wait(in);
        if (key == KEY_ENTER) {
            mode_store(idx);
            if (access(AUTOBOOT_FILE, F_OK) != 0)
                autoboot_toggle();
            onboarding_next = idx;
        } else if (key >= 0) {
            onboarding_next = ONBOARDING_MENU;
        }
    } else {
        if (mac)
            snprintf(text, sizeof text,
                     "\"%s\" is set up. Connect it to a Mac once to create the iPod library.", name);
        else if (!online)
            snprintf(text, sizeof text,
                     "\"%s\" is set up. Wi-Fi is in Settings when you want it.", name);
        else
            snprintf(text, sizeof text, "\"%s\" is set up.", name);
        message_render_hints(p, "You're all set", text, ok_cont, 1);
        if (page_wait(in) >= 0)
            onboarding_next = ONBOARDING_MENU;
    }
    logline("conduit: onboarding complete name=%s host=%s fw=%s start=%d next=%d",
            vpod_name_cache, host ? host : "", target ? target : "", can_start, onboarding_next);
}

/* What the finished onboarding asked for, once: a system index to start,
 * ONBOARDING_MENU to stay on the menu, or -1. */
static int onboarding_take(void)
{
    int next = onboarding_next;
    onboarding_next = -1;
    return next;
}

static void onboarding_complete_pending(struct panel *p, struct inputs *in)
{
    char user[128] = "", player[160] = "", host[16] = "windows", fw[48] = "";
    pending_read("user", user, sizeof user);
    pending_read("player", player, sizeof player);
    pending_read("host", host, sizeof host);
    pending_read("firmware", fw, sizeof fw);
    if (!host[0])
        snprintf(host, sizeof host, "windows");
    if (!player[0])
        snprintf(player, sizeof player, "%s's Y2", user[0] ? user : "My");
    logline("conduit: finishing card setup name=%s host=%s fw=%s", player, host, fw[0] ? fw : "(default)");
    onboarding_apply_name(player, host);
    onboarding_finish(p, in, player, host, fw);
}

/* Split card without a stored name (prepared on another player or earlier
 * build): ask the name, then Wi-Fi and firmware setup. No card space or
 * restart is needed because the vPod volume already exists. */
static void onboarding_ask_name_and_finish(struct panel *p, struct inputs *in)
{
    static const struct ui_hint name_hints[] = {
        {UG_OK, "Use this name"}, {UG_PLAY, "Edit"}, {UG_BACK, "Back"},
    };
    char name[128] = "", suggestion[160] = "";
    int got = text_entry_ex(p, in, "Your name", "Type your name with the wheel.",
                            name, sizeof name, 0, NULL);
    if (got <= 0)
        return;
    trim_name(name);
    if (!name[0])
        snprintf(name, sizeof name, "My");
    snprintf(suggestion, sizeof suggestion, "%s's Y2", name);
    for (;;) {
        char text[360];
        snprintf(text, sizeof text,
                 "Your iPod will be named:\n\"%s\"\nYou can change it later in Settings > Name.",
                 suggestion);
        message_render_hints(p, "Name your iPod", text, name_hints, 3);
        int key = page_wait(in);
        if (key < 0)
            return;
        if (key == KEY_ENTER)
            break;
        if (key == KEY_PLAYPAUSE) {
            char edited[160];
            snprintf(edited, sizeof edited, "%s", suggestion);
            int g = text_entry_ex(p, in, "iPod name", "Type the iPod name with the wheel.",
                                  edited, sizeof edited, 0, edited);
            if (g < 0)
                return;
            if (g == 1) {
                trim_name(edited);
                if (edited[0])
                    snprintf(suggestion, sizeof suggestion, "%s", edited);
            }
            continue;
        }
        return;
    }
    char host[16] = "windows";
    FILE *hf = fopen("/data/podium/vpod-host", "re");
    if (hf) {
        if (fgets(host, sizeof host, hf)) {
            host[strcspn(host, "\r\n \t")] = 0;
            if (strcmp(host, "mac") != 0)
                snprintf(host, sizeof host, "windows");
        } else {
            host[0] = 0;
        }
        fclose(hf);
    }
    if (!host[0])
        snprintf(host, sizeof host, "%s", drive_is_mac() ? "mac" : "windows");
    char fw[48];
    snprintf(fw, sizeof fw, "%s", onboarding_target_firmware());
    onboarding_apply_name(suggestion, host);
    onboarding_finish(p, in, suggestion, host, fw);
}

/* Onboarding before any guest can auto-start. A pending setup resumes after
 * its restart; a new or erased card asks for name, player name, computer,
 * space and reboot; a missing card gives guidance instead of a dead end; a
 * ready card with a name skips every question. */
/* The card this player last showed "Setup found" for, or finished setting up,
 * by its SD CID. The notice is news only for a card the player has not met: a
 * new or swapped card, or the first start after a fresh install (no file).
 * Shown on every start it only repeated the iPod's name, so a known card
 * starts straight into the iPod. A card without a CID (a reader that hides
 * it) is treated as known, which keeps the old card quiet rather than nagging. */
#define CARD_ANNOUNCED "/data/podium/card-announced"

/* True when CID is the card recorded in CARD_ANNOUNCED. Reads only. */
static int card_announced(const char *cid)
{
    char line[80] = "";
    FILE *f = fopen(CARD_ANNOUNCED, "re");
    if (!f)
        return 0;
    if (!fgets(line, sizeof line, f))
        line[0] = 0;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    return line[0] && !strcmp(line, cid);
}

/* Record the inserted card in CARD_ANNOUNCED (write and rename, so a power
 * cut leaves the old record or the new one, never half of one). No card or
 * no CID records nothing. */
static void card_mark_announced(void)
{
    char cid[80];
    card_cid(cid, sizeof cid);
    if (!cid[0])
        return;
    FILE *f = fopen(CARD_ANNOUNCED ".new", "we");
    if (!f)
        return;
    int ok = fprintf(f, "%s\n", cid) > 0;
    ok = (fclose(f) == 0) && ok;
    if (ok && rename(CARD_ANNOUNCED ".new", CARD_ANNOUNCED) == 0)
        logline("conduit: microSD %s recorded as known", cid);
    else
        unlink(CARD_ANNOUNCED ".new");
}

static void onboarding_run(struct panel *p, struct inputs *in)
{
    static const struct ui_hint ok_cont[] = {{UG_OK, "Continue"}};
    if (onboarding_offered)
        return;
    onboarding_offered = 1;
    vpod_name_refresh();
    char info[64] = "";
    if (access(SPLIT_TOOL, X_OK) == 0)
        run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    else
        snprintf(info, sizeof info, "%s", vpod_card_present() ? "split 0" : "missing");
    int split = !strncmp(info, "split ", 6);
    int missing = !info[0] || !strncmp(info, "missing", 7);
    int profile = card_profile_at_boot || card_has_profile();
    logline("conduit: onboarding known=%d card=%s pending=%d online=%d profile=%d",
            vpod_name_known, info[0] ? info : "missing", pending_exists(), network_online(), profile);
    if (pending_exists()) {
        if (split && vpod_drive_ready()) {
            onboarding_complete_pending(p, in);
            card_mark_announced();      /* set up here: not news next start */
        } else {
            logline("conduit: card setup pending; card not ready");
            if (has_guest_system()) {
                message_render_hints(p, "microSD card not ready",
                                     "The card setup did not finish. Choose vPod Drive > Set up microSD card to try again. "
                                     "The player restarts to prepare the card.",
                                     ok_cont, 1);
                page_wait(in);
            }
        }
        return;
    }
    if (missing) {
        if (has_guest_system()) {
            logline("conduit: no microSD card; showing guidance");
            message_render_hints(p, "No microSD card",
                                 "The iPod's drive is on the microSD card. Insert a card, then choose "
                                 "vPod Drive > Set up microSD card. The desktop and Wi-Fi settings work without one.",
                                 ok_cont, 1);
            page_wait(in);
        }
        return;
    }
    /* Desktop-only images do not stage an iPod drive or ask its setup. */
    if (!has_guest_system())
        return;
    if (!split) {
        card_onboarding(p, in);
        return;
    }
    if (!vpod_drive_ready()) {
        logline("conduit: split card has no readable vPod volume");
        if (has_guest_system()) {
            message_render_hints(p, "microSD card not ready",
                                 "The card is split but its iPod drive is not ready. Choose "
                                 "vPod Drive > Set up microSD card to prepare it again. The player restarts to prepare the card.",
                                 ok_cont, 1);
            page_wait(in);
        }
        return;
    }
    if (!vpod_name_known || onboarding_force) {
        onboarding_ask_name_and_finish(p, in);
        card_mark_announced();
        return;
    }
    char cid[80];
    card_cid(cid, sizeof cid);
    if (!cid[0] || card_announced(cid)) {
        /* A known card: no "Setup found" and no Wi-Fi offer on every start
         * (Settings > Wi-Fi stays one press away). */
        logline("conduit: microSD %s known; no setup notice", cid[0] ? cid : "(no CID)");
        card_setup_announced = 1;
        return;
    }
    if (!card_setup_announced) {
        char text[320];
        card_setup_announced = 1;
        card_mark_announced();
        if (profile)
            snprintf(text, sizeof text,
                     "microSD setup found: \"%s\"\n\nYour name, Wi-Fi, Bluetooth and settings came from the card.",
                     vpod_name_cache);
        else
            snprintf(text, sizeof text,
                     "microSD setup found: \"%s\"\n\nYour iPod name came from the card.",
                     vpod_name_cache);
        message_render_hints(p, "Setup found", text, ok_cont, 1);
        if (page_wait(in) < 0)
            return;
    }
    if (!profile)
        onboarding_wifi(p, in);
}

/* Settings > Reset: set the player up again at any time. "Set up again"
 * runs onboarding now with every question (name, Wi-Fi, the firmware's setup,
 * then Start) and keeps the card, its music and the saved Wi-Fi networks;
 * backing out of the name question changes nothing. "Erase microSD card" is
 * the full reset (card_reset_page): it restarts the player, erases the card
 * and sets it up as new. Returns the system the finish page started, or -1. */
static int reset_page(struct panel *p, struct inputs *in)
{
    struct menu m;
    m.n = 0;
    m.title = "Reset";
    menu_add(&m, "Set up again", "Keeps music", ROW_TOOL, 0);
    if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
        menu_add(&m, "Erase microSD card", "Erases music", ROW_TOOL, 1);
    menu_add(&m, "Setup asks for a name and Wi-Fi", NULL, ROW_NOTE, 0);
    int sel = 0;
    for (;;) {
        menu_render(p, &m, sel, -1, 0);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return -1;
        if (key == KEY_UP || key == KEY_PAGEUP)
            sel = menu_step(&m, sel, -1);
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
            sel = menu_step(&m, sel, 1);
        else if (key == KEY_ENTER)
            break;
    }
    if (m.rows[sel].arg == 1) {
        card_reset_page(p, in);
        return -1;
    }
    logline("conduit: setting up again (Settings > Reset)");
    onboarding_offered = 0;
    card_setup_announced = 0;
    onboarding_force = 1;
    onboarding_run(p, in);
    onboarding_force = 0;
    int next = onboarding_take();
    return next >= 0 ? next : -1;
}

/* Settings > Name: rename the vPod. The name is written to iTunesDB and the
 * fallback file, so iTunes shows it on the next sync. */
static void name_page(struct panel *p, struct inputs *in)
{
    char name[128];
    snprintf(name, sizeof name, "%s", vpod_name_cache[0] ? vpod_name_cache : "iPod");
    if (text_entry_ex(p, in, "iPod name", "This is the name iTunes sees.",
                      name, sizeof name, 0, name) <= 0)
        return;
    trim_name(name);
    if (!name[0])
        return;
    if (run_vpod_name_set(name) == 0) {
        snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", name);
        vpod_name_known = 1;
        profile_save_host();
        message_render(p, "iPod name",
                       "The iPod is renamed. Its drive label follows the name, and iTunes "
                       "sees the new name on its next sync.");
    } else {
        message_render(p, "iPod name",
                       "The name could not be saved. Stop the iPod and try again.");
    }
    page_wait(in);
}

/* Settings > Drive label: the FAT32 or HFS+ volume label a computer mounts
 * the iPod drive under. Separate from the iPod name; changing the iPod name
 * updates the label from the name again (see iridium-vpod name). */
static void label_page(struct panel *p, struct inputs *in)
{
    char label[1024] = "IPOD", text[1400];
    FILE *lf = fopen(IRIDIUM_STATE "/vpod-label", "re");
    if (lf) {
        if (fgets(label, sizeof label, lf))
            label[strcspn(label, "\r\n")] = 0;
        fclose(lf);
    }
    if (!label[0])
        snprintf(label, sizeof label, "IPOD");
    snprintf(text, sizeof text,
             "The drive label is the name a PC or Mac shows for the iPod drive. "
             "FAT32 keeps up to 11 letters, digits or - _ '. HFS+ keeps the full name. "
             "/ and : become spaces. Current: %s", label);
    if (text_entry_ex(p, in, "Drive label", text, label, sizeof label, 0, label) <= 0)
        return;
    trim_name(label);
    if (!label[0]) {
        message_render(p, "Drive label", "The label cannot be empty.");
        page_wait(in);
        return;
    }
    // iridium-vpod label takes one argv value; avoid shell quoting entirely.
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "label", label, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (pid > 0) {
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            profile_save_host();
            message_render(p, "Drive label",
                           "The drive label is saved. A PC or Mac sees it on the next connection.");
            page_wait(in);
            return;
        }
    }
    message_render(p, "Drive label",
                   "The label could not be saved. Stop the iPod and try again.");
    page_wait(in);
}

/* Tools > Install Firefox: the full web browser for the desktop, put on the
 * SD card's apps volume by iridium-desktop install-firefox over Wi-Fi (it is
 * too big for the internal storage; NetSurf, the desktop's light browser,
 * is always there). Shows the installer's last line. */
static void firefox_page(struct panel *p, struct inputs *in)
{
    if (!xp_desktop || !xp_packages)
        return;                 /* only a build with the desktop's packages runs this */
    char out[1024];
    message_render(p, "Install Firefox",
                   "Firefox needs Wi-Fi and about 300 MB on the SD card. It goes on the card's "
                   "Y2Linux side and opens from the desktop. Center: install. Menu: back.");
    if (page_wait(in) != KEY_ENTER)
        return;
    if (!prompt_wifi_for_download(p, in, "download Firefox"))
        return;
    int rc = run_progress(p, "Install Firefox", DESKTOP_TOOL " install-firefox 2>&1", out, sizeof(out));
    char text[sizeof out + 64];
    /* The status is the verdict; the last captured line is the evidence
     * under it (the panel shows the first lines, so a long log would
     * otherwise hide the line that says what failed). */
    const char *tail = last_line(out);
    snprintf(text, sizeof text, "%s%s%s",
             rc == 0 ? "Firefox is installed." : "The installer did not finish.",
             tail[0] ? " " : "", tail);
    logline("conduit: firefox: %s", out);
    message_render(p, "Install Firefox", text);
    page_wait(in);
}

/* After a start that changed the storage split: show its result once. */
static void storage_result(struct panel *p, struct inputs *in)
{
    char text[300] = {0};
    int fd = open(SPLIT_RESULT, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (n > 0) {
        text[strcspn(text, "\n")] = 0;
        message_render(p, "Storage", text);
        page_wait(in);
    }
    rename(SPLIT_RESULT, SPLIT_RESULT ".seen");
}

/* Tools > Install iPod software: the IPSW files on the SD card (copied there
 * over MTP), and the previous software when one is kept. Choosing one runs
 * iridium-ipsw-install and shows its one-line result. */
static void ipsw_page(struct panel *p, struct inputs *in)
{
    char list[2048], files[16][160];
    struct menu m;
    int n = 0, sel = 0;
    run_capture("/usr/bin/iridium-ipsw-install --list 2>/dev/null | tr '\\n' '|'", list, sizeof(list));
    m.n = 0;
    m.title = "Install iPod software";
    for (char *t = strtok(list, "|"); t && n < 16; t = strtok(NULL, "|")) {
        if (!*t || strchr(t, '\'') || strlen(t) >= sizeof(files[0]))
            continue;                               /* no quotes: the name goes on a command line */
        snprintf(files[n], sizeof(files[n]), "%s", t);
        const char *base = strrchr(t, '/') ? strrchr(t, '/') + 1 : t;
        menu_add(&m, base, NULL, ROW_TOOL, n++);
    }
    int prev = access("/data/podium/guest/osos.bin.prev", R_OK) == 0;
    if (prev)
        menu_add(&m, "Previous iPod software", "Restore", ROW_TOOL, -1);
    if (m.n == 0) {
        message_render(p, "Install iPod software",
                       "Copy an iPod Video IPSW, or a firmware file edited on a computer, to the "
                       "SD card (its top folder, or a folder named iPod Software) over USB, then "
                       "come back here.");
        page_wait(in);
        return;
    }
    for (;;) {
        menu_render(p, &m, sel, -1, 0);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return;
        if (key == KEY_UP || key == KEY_PAGEUP)
            sel = menu_step(&m, sel, -1);
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
            sel = menu_step(&m, sel, 1);
        else if (key == KEY_ENTER)
            break;
    }
    char cmd[256], result[256];
    int arg = m.rows[sel].arg;
    if (arg < 0)
        snprintf(cmd, sizeof(cmd), "/usr/bin/iridium-ipsw-install --restore 2>&1");
    else
        snprintf(cmd, sizeof(cmd), "/usr/bin/iridium-ipsw-install '%s' 2>&1", files[arg]);
    run_progress(p, "Install iPod software", cmd, result, sizeof(result));
    logline("conduit: ipsw: %s", result);
    message_render(p, "Install iPod software", result[0] ? result : "The installer did not answer.");
    page_wait(in);
}

/* Force the display back through the desktop helper's blank/unblank cycle
 * after the desktop process returns.
 *
 * Xorg's fbdev driver can leave the DSI panel parked with no valid scanout
 * when the session ends, which shows as coloured static even though the menu
 * is already in /dev/fb0. The helper owns the exact sequence and a
 * ten-second debounce, so a clean exit that already reset the panel is not
 * reset a second time. This is synchronous; a missing helper is ignored
 * because the menu still renders on fb0 and a later session can recover it.
 */
static void reset_panel_after_desktop(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        execl(DESKTOP_TOOL, DESKTOP_TOOL, "reset-panel", (char *)NULL);
        _exit(127);
    }
    if (pid > 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
            logline("conduit: panel reset helper failed (status 0x%x)", status);
    }
}

/* Hand the panel to the desktop for user and wait for the way back (log
 * out, the Iridium icon, or Menu held 2 s). Same contract as run_reborn:
 * 1 when the menu should show again, 0 when the conduit is stopping. */
static int run_desktop(struct panel *p, const char *user)
{
    pid_t pid;
    int status = 0;

    panel_close(p);
    logline("conduit: handing the panel to the desktop for %s", user);
    pid = fork();
    if (pid < 0) {
        logline("conduit: fork failed: %s", strerror(errno));
        panel_open(p);
        return 1;
    }
    if (pid == 0) {
        execl(DESKTOP_TOOL, DESKTOP_TOOL, "run", user, (char *)NULL);
        _exit(127);
    }
    for (;;) {
        pid_t done = waitpid(pid, &status, 0);
        if (done == pid)
            break;
        if (done < 0 && errno == EINTR) {
            if (stop_requested) {
                pid_t stopper = fork();
                if (stopper == 0) {
                    execl(DESKTOP_TOOL, DESKTOP_TOOL, "stop", (char *)NULL);
                    _exit(127);
                }
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                    ;
                break;
            }
            continue;
        }
        break;
    }
    logline("conduit: desktop returned (status 0x%x)", status);
    reset_panel_after_desktop();
    if (panel_open(p) < 0)
        logline("conduit: panel did not come back: %s", strerror(errno));
    backlight_menu();
    return !stop_requested;
}

/* Write text atomically to path using a sibling .new staging file. */
static int write_text_atomic(const char *path, const char *text)
{
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    size_t len = strlen(text);
    int ok = write(fd, text, len) == (ssize_t)len;
    close(fd);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* Cycle Appearance mode: Auto (Dark/Light by sundown) -> Dark -> Light -> Auto. */
static void toggle_theme_mode(void)
{
    const char *cur = iridium_theme_mode();
    const char *next = strcmp(cur, "auto") == 0 ? "dark"
                     : strcmp(cur, "dark") == 0 ? "light" : "auto";
    iridium_theme_set(next);
}

/* Scrollable list of time zone presets; saving updates /data/iridium/timezone,
 * tz-lat (for solar sundown), /etc/TZ when writable, and live TZ state. */
static void timezone_page(struct panel *p, struct inputs *in)
{
    char tz[96] = "", path[256];
    snprintf(path, sizeof(path), "%s/timezone", iridium_theme_state_dir());
    iridium_theme_read_line(path, tz, sizeof(tz));
    if (!tz[0])
        iridium_theme_read_line("/etc/TZ", tz, sizeof(tz));
    if (!tz[0])
        snprintf(tz, sizeof(tz), "%s", IRIDIUM_TZ_PRESETS[0].posix_tz);

    int current = -1;
    for (int i = 0; i < IRIDIUM_TZ_COUNT; i++) {
        if (strcmp(tz, IRIDIUM_TZ_PRESETS[i].posix_tz) == 0) {
            current = i;
            break;
        }
    }
    int sel = current >= 0 ? current : 0;
    int rows = (ui.h - UI_TITLE_H - 28) / UI_ROW_H;
    for (;;) {
        int first = sel - rows / 2;
        if (first > IRIDIUM_TZ_COUNT - rows)
            first = IRIDIUM_TZ_COUNT - rows;
        if (first < 0)
            first = 0;
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar("Time zone");
        for (int i = first; i < IRIDIUM_TZ_COUNT && i < first + rows; i++) {
            int y = UI_TITLE_H + (i - first) * UI_ROW_H;
            int on = (i == sel);
            if (on)
                ui_vgrad(0, y, ui.w, UI_ROW_H, UI_SEL_TOP, UI_SEL_BOTTOM);
            int right = ui.w - UI_PAD;
            const char *tag = (i == current) ? "Current" : "";
            int vw = tag[0] ? ui_text_width(&UI_SMALL, tag) : 0;
            if (vw > 0) {
                ui_text(&UI_SMALL, right - vw, y + UI_SMALL_BASE, tag,
                        on ? UI_ON_SEL : UI_INK_SOFT, vw + 1);
                right -= vw + 14;
            }
            ui_text(&UI_ROW, UI_PAD, y + UI_ROW_BASE, IRIDIUM_TZ_PRESETS[i].label,
                    on ? UI_ON_SEL : UI_INK, right - UI_PAD);
        }
        time_t now = time(NULL);
        struct tm tm;
        char foot[80];
        memset(&tm, 0, sizeof(tm));
        localtime_r(&now, &tm);
        snprintf(foot, sizeof(foot), "Local %02d:%02d  Center: set. Menu: back.",
                 tm.tm_hour, tm.tm_min);
        ui_text(&UI_SMALL, UI_PAD, ui.h - 8, foot, UI_INK_SOFT, ui.w - 2 * UI_PAD);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return;
        if (key == KEY_UP || key == KEY_PAGEUP || key == KEY_LEFT)
            sel = (sel - 1 + IRIDIUM_TZ_COUNT) % IRIDIUM_TZ_COUNT;
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN || key == KEY_RIGHT)
            sel = (sel + 1) % IRIDIUM_TZ_COUNT;
        else if (key == KEY_ENTER) {
            const struct iridium_tz_preset *z = &IRIDIUM_TZ_PRESETS[sel];
            char line[112];
            mkdir(iridium_theme_state_dir(), 0755);
            snprintf(line, sizeof(line), "%s\n", z->posix_tz);
            snprintf(path, sizeof(path), "%s/timezone", iridium_theme_state_dir());
            write_text_atomic(path, line);
            write_text_atomic("/etc/TZ", line);
            snprintf(line, sizeof(line), "%s\n", z->lat);
            snprintf(path, sizeof(path), "%s/tz-lat", iridium_theme_state_dir());
            write_text_atomic(path, line);
            iridium_tz_apply();
            iridium_theme_invalidate();
            logline("conduit: time zone set to %s (%s)", z->label, z->posix_tz);
            return;
        }
    }
}

/* Run the home screen until a system is chosen; returns its index in
 * SYSTEMS, or -1 when a stop was requested. allow_timeout: continue into
 * the remembered system by itself (only at power-on, never after returning
 * from a guest). */
#ifdef I2C_SLAVE_FORCE
static void wheel_pad_restore_normal(void)
{
    int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return;
    if (ioctl(fd, I2C_SLAVE_FORCE, 0x53) == 0) {
        unsigned char mode[2] = { 5, 0 };
        for (int tries = 0; tries < 3; tries++) {
            if (write(fd, mode, sizeof mode) == (ssize_t)sizeof mode)
                break;
            usleep(10000);
        }
    }
    close(fd);
}
#else
static void wheel_pad_restore_normal(void) {}
#endif

static int selector(struct panel *p, struct inputs *in, int allow_timeout, int open_packages)
{
    struct menu m;
    int screen = open_packages ? SCREEN_PACKAGES : SCREEN_HOME, home_sel = 0;
    /* A setup request opens on vPod Drive (microSD allocation, erase,
     * software) instead of Home. */
    if (access("/run/podium/setup-request", F_OK) == 0) {
        unlink("/run/podium/setup-request");
        screen = SCREEN_SETUP;
    }
    int mac = drive_is_mac();
    int remembered = mode_remembered();
    long long started_ms = now_ms();
    int touched = 0;

    wheel_pad_restore_normal();
    key_press_reset();

    if (ui_open(p) < 0)
        return remembered >= 0 ? remembered : 0;
    backlight_menu();
    if (!open_packages) {
        card_profile_changed();
        onboarding_run(p, in);
        int ob = onboarding_take();
        if (ob >= 0)
            return ob;                      /* setup ended with Start */
        if (ob == ONBOARDING_MENU)
            allow_timeout = 0;              /* the owner asked for the menu */
        mac = drive_is_mac();
    }
    allow_timeout = allow_timeout && access(AUTOBOOT_FILE, F_OK) == 0;
    menu_build(&m, screen, mac);
    int sel = menu_step(&m, -1, 1);
    if (screen == SCREEN_HOME)
        for (int i = 0; i < m.n; i++)
            if (m.rows[i].kind == ROW_SYSTEM && m.rows[i].arg == remembered)
                sel = i;
    /* The remembered system may be hidden (Rockbox on a Mac drive) or its
     * microSD card may not be set up: then nothing starts by itself. */
    int counting = !open_packages && allow_timeout && remembered >= 0 &&
                   guest_ready_for_mode(SYSTEMS[remembered].mode) &&
                   m.rows[sel].kind == ROW_SYSTEM &&
                   m.rows[sel].arg == remembered && !menu_held(in);
    long long deadline = started_ms + SELECT_TIMEOUT_MS;

    inputs_drain(in);
    for (;;) {
        long long left = deadline - now_ms();
        if (counting && left <= 0)
            return m.rows[sel].arg;
        /* With auto-start on, a key that reports stuck (no press was ever
         * seen) must not stop the boot; once the user touches anything,
         * the screen waits for them. */
        if (!counting && !touched && allow_timeout && remembered >= 0 &&
            guest_ready_for_mode(SYSTEMS[remembered].mode) &&
            now_ms() - started_ms >= SELECT_FAILSAFE_MS)
            return remembered;
        if (screen == SCREEN_HELP)
            help_render(p, sel);
        else
            menu_render(p, &m, sel, counting ? (int)((left + 999) / 1000) : -1,
                        counting ? (int)(left * 1000 / SELECT_TIMEOUT_MS) : 0);

        int key = key_press(in, counting ? 50 : 1000);
        if (key == -2 || wake_next_mode)
            return -2;
        if (key < 0)
            return -1;
        if (key == 0) {
            /* A card swapped while the menu is open: adopt it like a boot. */
            if (!open_packages && card_profile_changed()) {
                onboarding_run(p, in);
                int ob = onboarding_take();
                if (ob >= 0)
                    return ob;
                mac = drive_is_mac();
                menu_build(&m, screen, mac);
                sel = menu_step(&m, -1, 1);
                if (screen == SCREEN_HOME)
                    for (int i = 0; i < m.n; i++)
                        if (m.rows[i].kind == ROW_SYSTEM && m.rows[i].arg == remembered)
                            sel = i;
                counting = 0;
            }
            continue;                           /* a redraw: battery, countdown */
        }
        counting = 0;                           /* any key stops the countdown */
        touched = 1;

        if (screen == SCREEN_HELP) {
            if (key == KEY_UP || key == KEY_PAGEUP)
                sel = sel > 0 ? sel - 1 : 0;
            else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
                sel = sel < N_HELP_VISIBLE - 1 ? sel + 1 : sel;
            else if (key == KEY_BACK || key == KEY_ENTER) {
                screen = SCREEN_HOME;
                menu_build(&m, screen, mac);
                sel = home_sel;
            }
            continue;
        }
        if (key == KEY_UP || key == KEY_PAGEUP) {
            sel = menu_step(&m, sel, -1);
        } else if (key == KEY_DOWN || key == KEY_PAGEDOWN) {
            sel = menu_step(&m, sel, 1);
        } else if (key == KEY_BACK) {
            if (screen != SCREEN_HOME) {
                screen = SCREEN_HOME;
                menu_build(&m, screen, mac);
                sel = home_sel;
            }
        } else if (key == KEY_ENTER) {
            struct row *r = &m.rows[sel];
            if (!r->enabled) {
                message_render(p, r->label, r->reason ? r->reason : "Not available.");
                while ((key = key_press(in, 1000)) == 0 || key == KEY_UP || key == KEY_DOWN ||
                       key == KEY_PAGEUP || key == KEY_PAGEDOWN)
                    ;
                if (key == -2 || wake_next_mode)
                    return -2;
                if (key < 0)
                    return -1;
                continue;
            }
            if (r->kind == ROW_SYSTEM) {
                if (!guest_ready_for_mode(SYSTEMS[r->arg].mode)) {
                    message_render(p, SYSTEMS[r->arg].label,
                                   "The microSD card is not set up for the iPod. Insert a card if needed, then choose "
                                   "vPod Drive > Set up microSD card. The player restarts to prepare the card.");
                    int k = page_wait(in);
                    if (k == -2 || wake_next_mode)
                        return -2;
                    if (k < 0)
                        return -1;
                    continue;
                }
                /* The desktop asks who is using it before it starts. */
                if (!strcmp(SYSTEMS[r->arg].mode, "desktop")) {
                    int ok = desktop_login(p, in, desktop_user, sizeof(desktop_user));
                    if (ok < 0)
                        return -1;
                    if (!ok)
                        continue;
                }
                return r->arg;
            }
            if (r->kind == ROW_OPEN) {
                if (screen == SCREEN_HOME)
                    home_sel = sel;
                screen = r->arg;
                if (screen == SCREEN_HELP) {
                    sel = 0;
                } else {
                    menu_build(&m, screen, mac);
                    sel = menu_step(&m, -1, 1);
                }
            } else if (r->kind == ROW_TWEAK) {
                int at = sel;
                if (tweak_toggle(r->arg) == 0) {
                    menu_build(&m, screen, mac);
                    if (at < m.n)
                        sel = at;
                } else {
                    message_render(p, "Tweaks", "That tweak could not be changed. Check the package and try again.");
                    page_wait(in);
                }
            } else if (r->kind == ROW_TOOL) {
                int at = sel;
                if (r->arg == TOOL_WIFI)
                    run_radio_page(in, "wifi");
                else if (r->arg == TOOL_BLUETOOTH)
                    run_radio_page(in, "bluetooth");
                else if (r->arg == TOOL_WIRELESS)
                    run_radio_page(in, "wireless");
                else if (r->arg == TOOL_QUICK)
                    run_radio_page(in, "top");
                else if (r->arg == TOOL_USB)
                    run_radio_page(in, "usb");
                else if (r->arg == TOOL_YOUTUBE)
                    /* One launcher decides what the row means: the radio
                     * program opens the native screen or reports that it is
                     * not installed. Two independent exec paths were how the
                     * Quick Menu and Tools drifted apart before. */
                    run_radio_page(in, "youtube");
                else if (r->arg == TOOL_SSH_SHOW)
                    ssh_page(p, in, 0);
                else if (r->arg == TOOL_SSH_NEW)
                    ssh_page(p, in, 1);
                else if (r->arg == TOOL_AUTOSTART)
                    autoboot_toggle();
                else if (r->arg == TOOL_NAME)
                    name_page(p, in);
                else if (r->arg == TOOL_LABEL)
                    label_page(p, in);
                else if (r->arg == TOOL_THEME)
                    toggle_theme_mode();
                else if (r->arg == TOOL_TIMEZONE)
                    timezone_page(p, in);
                else if (r->arg == TOOL_CLICK)
                    write_setting(CLICK_SETTING, click_enabled() ? "off\n" : "haptic\n");
                else if (r->arg == TOOL_SSH_TOGGLE || r->arg == TOOL_SSH_USB)
                    ssh_switch_toggle(p, in, r->arg == TOOL_SSH_USB);
                else if (r->arg == TOOL_WIFI_GUEST)
                    wifi_guest_toggle(p, in);
                else if (r->arg == TOOL_KEEP_AWAKE)
                    keep_awake_toggle(p, in);
                else if (r->arg == TOOL_RAM) {
                    write_setting(IRIDIUM_STATE "/extra-ram",
                                  file_flag_on(IRIDIUM_STATE "/extra-ram", 1) ? "0\n" : "1\n");
                }
                else if (r->arg == TOOL_VNC)
                    flag_set(IRIDIUM_STATE "/vnc-off", access(IRIDIUM_STATE "/vnc-off", F_OK) != 0);
                else if (r->arg == TOOL_VNC_MODE)
                    toggle_desktop_vnc_mode();
                else if (r->arg == TOOL_VNC_SHOW)
                    vnc_page(p, in);
                else if (r->arg == TOOL_DESKTOP_PASSWORD)
                    desktop_password_page(p, in);
                else if (r->arg == TOOL_RB_USB)
                    rb_usb_page(p, in);
                else if (r->arg == TOOL_FORMAT_WIN)
                    format_win_page(p, in);
                else if (r->arg == TOOL_FORMAT_MAC)
                    format_mac_page(p, in);
                else if (r->arg == TOOL_CARD_RESET)
                    card_reset_page(p, in);
                else if (r->arg == TOOL_UPDATE)
                    rb_update_page(p, in);
                else if (r->arg == TOOL_REPRISE_UPDATE)
                    reprise_update_page(p, in);
                else if (r->arg == TOOL_SETUP_RESET)
                    setup_reset_page(p, in);
                else if (r->arg == TOOL_REPRISE_EXTENSIONS)
                    reprise_extensions_page(p, in, 0);
                else if (r->arg == TOOL_REPRISE_GAMES)
                    reprise_extensions_page(p, in, 1);
                else if (r->arg == TOOL_GAMES)
                    games_page(p, in);
                else if (r->arg == TOOL_REPAIR)
                    repair_page(p, in);
                else if (r->arg == TOOL_ABOUT)
                    about_page(p, in);
                else if (r->arg == TOOL_RESET) {
                    int start = reset_page(p, in);
                    if (start >= 0)
                        return start;          /* setup ended with Start */
                }
                else if (r->arg == TOOL_FIREFOX)
                    firefox_page(p, in);
                else if (r->arg == TOOL_STORAGE)
                    storage_page(p, in);
                else if (r->arg == TOOL_LIBRARY)
                    library_page(p, in);
                else if (r->arg == TOOL_IPSW)
                    ipsw_page(p, in);
                else if (r->arg == TOOL_PKG_BROWSE || r->arg == TOOL_PKG_SEARCH ||
                         r->arg == TOOL_PKG_INSTALLED || r->arg == TOOL_PKG_UPDATE ||
                         r->arg == TOOL_PKG_UPGRADE)
                    packages_page(p, in, r->arg);
                else if (r->arg == TOOL_TWEAKS_INSTALL) {
                    int st = run_tweaks("install-dir", "/media/sd/Tweaks");
                    message_render(p, "Tweaks", st == 0
                        ? "Installed. Start the iPod system to apply."
                        : "No package was installed. Put .itweak files in SD Card/Tweaks and try again.");
                    page_wait(in);
                } else if (r->arg == TOOL_TWEAKS_APPLY) {
                    int st = run_tweaks("apply", NULL);
                    message_render(p, "Tweaks", st == 0
                        ? "Patch set rebuilt. Start the iPod system to apply it."
                        : "The patch set could not be rebuilt.");
                    page_wait(in);
                }
                if (r->arg == TOOL_NAME || r->arg == TOOL_LABEL ||
                    r->arg == TOOL_THEME || r->arg == TOOL_TIMEZONE || r->arg == TOOL_CLICK ||
                    r->arg == TOOL_RB_USB)
                    profile_save_host();
                menu_build(&m, screen, mac);    /* values may have changed */
                sel = at;
            }
        }
    }
}

/* Hand the panel to the stock Reborn player and wait for the way back.
 *
 * Returns 1 when the player ran and the user came back, so the caller shows
 * the selector again. Returns 0 when Reborn or its watcher is not installed,
 * or the conduit is stopping; the caller then keeps the Linux status screen
 * (or exits). The framebuffer is unmapped first because Reborn owns the
 * display through DRM; it is reopened before returning so the menu always
 * draws into the current scanout buffer. */
static int run_reborn(struct panel *p)
{
    pid_t pid;
    int status = 0;

    if (access(REBORN_HELPER, X_OK) != 0 || access(REBORN_BIN, X_OK) != 0) {
        logline("conduit: Reborn is not installed; keeping the status screen");
        return 0;
    }
    panel_close(p);
    logline("conduit: handing the panel to Reborn");
    pid = fork();
    if (pid < 0) {
        logline("conduit: fork failed: %s", strerror(errno));
        panel_open(p);
        return 0;
    }
    if (pid == 0) {
        execl(REBORN_HELPER, REBORN_HELPER, (char *)NULL);
        _exit(127);
    }
    for (;;) {
        pid_t done = waitpid(pid, &status, 0);
        if (done == pid)
            break;
        if (done < 0 && errno == EINTR) {
            if (stop_requested) {
                kill(pid, SIGTERM);
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                    ;
                break;
            }
            continue;
        }
        break;
    }
    logline("conduit: Reborn returned (status 0x%x)", status);
    if (panel_open(p) < 0)
        logline("conduit: panel did not come back: %s", strerror(errno));
    return !stop_requested;
}

static int panel_owned_by_another(void);

/* Start the emulator if it is installed; the conduit stays as supervisor.
 * Releases the conduit's framebuffer mapping beforehand and reopens it on exit
 * so KMS/fbdev scanout and backlight state are always restored cleanly. */
static int run_emulator(struct panel *p, const char *label)
{
    pid_t pid;
    int status;

    if (access(EMULATOR_PATH, X_OK) != 0)
        return 0;

    /* A restarted selector can find the previous guest still on the panel
     * (its emulator outlived the conduit that started it). Drawing the
     * hand-off splash here and then forking a second emulator paints the
     * selector over the live firmware. Leave the guest alone and let the
     * caller return to its menu without touching the panel. */
    if (panel_owned_by_another()) {
        logline("conduit: another player owns the panel; not starting a guest");
        return -2;
    }

    /* Answer the click at once: the drive hand-off and the SysInfo check
     * below can take seconds on a large card, and a menu that stays put
     * reads as a click that was missed. */
    if (ui_open(p) == 0) {
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar(label);
        const char *msg = "Starting...";
        const int msg_y = ui.h / 2;
        ui_text(&UI_ROW, (ui.w - ui_text_width(&UI_ROW, msg)) / 2, msg_y, msg,
                UI_INK, ui.w - 2 * UI_PAD);
        ui_present(p);
    }

    /* The guest's disk must have no other writer: MTP's view of it goes. */
    if (system("/usr/bin/iridium-vpod unshare >/dev/null 2>&1") != 0)
        logline("conduit: the vPod drive's MTP folder did not unmount");
    /* Do not rewrite the disk's SysInfo here. The guest owns the disk's
     * identity; a write changes what the guest sees, touches
     * /data/podium/vpod-sync.stamp and drops the guest snapshot, so the next
     * start cold-boots into its "Device Preparation" library import over the
     * menus. The USB attach and `iridium-vpod sync` write the identity while
     * the guest is stopped; the direct front end has always skipped this. */
    /* A Mac pull without an eject leaves the volume's clean flag clear. Clean
     * the raw volume before the guest opens it; this is not an identity write
     * and does not touch the snapshot. */
    if (system("/usr/bin/podium-drive check >>/data/podium/logs/drive-check.log 2>&1") != 0)
        logline("conduit: the drive clean check reported problems");
    panel_close(p);
    logline("conduit: starting %s", EMULATOR_PATH);
    pid = fork();
    if (pid < 0) {
        logline("conduit: fork failed: %s", strerror(errno));
        panel_open(p);
        return -1;
    }
    if (pid == 0) {
        execl(EMULATOR_PATH, EMULATOR_PATH, PANEL_PATH, (char *)NULL);
        _exit(127);
    }
    for (;;) {
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            logline("conduit: emulator exited status 0x%x", status);
            break;
        }
        if (done < 0 && errno != EINTR) {
            logline("conduit: wait failed: %s", strerror(errno));
            break;
        }
        if (stop_requested) {
            kill(pid, SIGTERM);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            logline("conduit: emulator stopped on request");
            break;
        }
        if (access(USB_RESTORE_REQ, F_OK) == 0 || access(USB_UPDATE_REQ, F_OK) == 0) {
            logline("conduit: the computer asked for a %s; stopping the guest",
                    access(USB_RESTORE_REQ, F_OK) == 0 ? "restore" : "update");
            kill(pid, SIGTERM);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            logline("conduit: guest stopped for the computer's request");
            break;
        }
        usleep(100000);
    }
    if (panel_open(p) < 0)
        logline("conduit: panel did not come back: %s", strerror(errno));
    return 0;
}

/* Whether another process already owns the panel: the runtime's emulator (a
 * guest whose screen is up), Reborn, or a second selector. A restart of the
 * conduit (S90conduit after a guest, the platform's readiness supervisor, an
 * install/repair) used to open the panel and draw the menu on top of a live
 * guest, which the owner sees as the Iridium menu flashing over the firmware.
 * The process list is the truth here: state files only say what was asked for,
 * not what is on screen. */
static int panel_owned_by_another(void)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    pid_t self = getpid();
    int found = 0;
    struct dirent *e;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        if ((pid_t)atol(e->d_name) == self)
            continue;
        char path[64], comm[32] = {0};
        snprintf(path, sizeof(path), "/proc/%s/comm", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        ssize_t n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n <= 0)
            continue;
        comm[strcspn(comm, "\r\n")] = 0;
        if (strcmp(comm, "podium-emulator") == 0 || strcmp(comm, "runner-y2") == 0 ||
            strcmp(comm, "podium-reborn") == 0 || strcmp(comm, "podium-conduit") == 0)
            found = 1;
    }
    closedir(d);
    return found;
}

/* A restore erases the drive and installs the latest RepriseOS extensions;
 * an update keeps media and settings and installs the latest extensions. */
static int usb_request_install(struct panel *p, int restore) {
    char out[512] = "";
    const char *title = restore ? "iTunes Restore" : "iTunes Update";

    if (restore) {
        message_render(p, title, "Formatting the vPod drive...");
        if (run_capture("/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out)) != 0) {
            logline("conduit: USB restore format failed: %s", out[0] ? last_line(out) : "unknown");
            message_render(p, title, out[0] ? last_line(out) : "Format failed.");
            sleep(2);
            return -1;
        }
        profile_forget_guest();
    }
    const char *cmd = reprise_online_update() && network_online() ? reprise_update_cmd()
                    : reprise_sync_tool() ? "/usr/bin/iridium-reprise-sync apply 2>&1" : NULL;
    if (!cmd) {
        logline("conduit: USB %s: no RepriseOS installer available", restore ? "restore" : "update");
        message_render(p, title, "No RepriseOS installer is available.");
        sleep(3);
        return -1;
    }
    if (run_progress(p, title, cmd, out, sizeof(out)) != 0) {
        logline("conduit: USB %s install failed: %s", restore ? "restore" : "update",
                out[0] ? last_line(out) : "unknown");
        message_render(p, title, out[0] ? last_line(out) : "RepriseOS did not install.");
        sleep(3);
        return -1;
    }
    logline("conduit: USB %s installed latest RepriseOS", restore ? "restore" : "update");
    if (!restore)
        profile_save_guest();
    message_render(p, title, "RepriseOS is ready. Restarting the iPod...");
    sleep(1);
    return 0;
}

/* Entry point: prepare state, draw, then serve input until terminated. */
/* Keep the guest volume's extension set equal to the body's seeded set.
 * A body swapped without its extensions left older UI extensions on the
 * volume and wedged the guest UI (Cover Flow, or a selection after playing
 * to the end of the queue, 2026-12-15). At conduit start no guest runs. */
static void reprise_seed_sync(void)
{
    if (!reprise_sync_tool() || access("/data/podium/guest/classic/extensions", F_OK) != 0)
        return;
    char out[256] = "";
    int rc = run_capture("/usr/bin/iridium-reprise-sync ensure 2>&1", out, sizeof out);
    if (rc != 0)
        logline("conduit: RepriseOS extension sync failed: %s", out[0] ? last_line(out) : "no output");
    else if (strstr(out, "updated"))
        logline("conduit: RepriseOS extensions %s", last_line(out));
}

int main(void)
{
    struct panel panel;
    struct inputs in;
    struct pollfd fds[MAX_INPUTS];
    struct sigaction action;

    mkdir("/data/podium", 0700);
    mkdir("/data/podium/logs", 0700);
    signal(SIGPIPE, SIG_IGN);
    iridium_tz_apply();
    experience_load();
    experience_log();        /* once per start, not on every systems_scan() */
    help_prepare();          /* the help page follows the same contract */

    /* Never draw the selector over a system that is already on the panel. */
    if (panel_owned_by_another()) {
        logline("conduit: another player owns the panel; not drawing over it");
        return 0;
    }

    /* Install a flag-only handler. poll() returns EINTR and the loop stops at
     * a safe point; run_emulator forwards the request to its child. */
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    action.sa_handler = on_wake;
    sigaction(SIGUSR1, &action, NULL);

    memset(&in, 0, sizeof(in));
    logline("conduit: starting on %s", PANEL_PATH);

    if (panel_open(&panel) < 0)
        logline("conduit: %s unavailable: %s", PANEL_PATH, strerror(errno));
    else
        logline("conduit: panel %dx%d %dbpp stride %d", panel.width, panel.height,
                panel.bpp, panel.stride);

    unlink(USB_RESTORE_REQ);
    unlink(USB_UPDATE_REQ);
    inputs_open(&in);
    /* Remember whether the inserted card already carried a profile, so a
     * fresh card still gets the Wi-Fi offer after restore seeds it. */
    card_profile_at_boot = card_has_profile();
    /* Load the inserted card's profile (host settings, guest prefs, Wi-Fi and
     * Bluetooth secrets) before naming/onboarding runs. */
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        system("/usr/bin/iridium-profile restore >/dev/null 2>&1");
    else if (access("/usr/bin/iridium-keychain", X_OK) == 0)
        system("/usr/bin/iridium-keychain restore >/dev/null 2>&1");
    reprise_seed_sync();
    if (access("/usr/bin/iridium-vpod", X_OK) == 0)
        system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");

    /* Selector, then the chosen guest; a guest that exits returns here. */
    for (int first = 1; !stop_requested; first = 0) {
        /* Auto-start on and a remembered system: go straight there. The
         * selector is for choosing; with a choice already stored there is
         * nothing to ask. A key the hardware reports on its own, without a
         * press, would otherwise pick a different system on every boot. */
        systems_scan();                     /* builds installed since the last time appear */
        int remembered = mode_remembered();
        /* Only at power-on: after leaving a guest the user wants the
         * selector, not the same guest again. */
        /* RESUME_FILE (one start only): the guest stopped for USB disk mode
         * and comes back as a real iPod does after a sync, without the
         * selector. */
        int resume = first && unlink(RESUME_FILE) == 0;
        /* A single-system package starts that system at power-on, whether or
         * not auto-start was stored: it is the whole experience. Leaving the
         * guest still lands on the menu, where the only system row restarts
         * it and Tools/Settings/Help stay available. */
        int single = xp_single[0] ? system_index(xp_single) : -1;
        int onboarded = -1;
        if (first && panel.fd >= 0 && ui_open(&panel) == 0) {
            storage_result(&panel, &in);
            onboarding_run(&panel, &in);
            onboarded = onboarding_take();
        }
        int confirm = first && update_pending() ? system_index("linux") : -1;
        if (confirm >= 0)
            logline("conduit: a system update waits for Reborn to confirm it");
        /* A switch asked for from inside the desktop travels as a mode file
         * (see NEXT_MODE_FILE): that experience starts next, without the
         * selector. Ignored on the first pass, where the file could only be
         * a leftover from a session that ended badly. */
        int next = -1, want_packages = 0, vnc_ondemand = 0;
        if (!first || wake_next_mode) {
            wake_next_mode = 0;
            FILE *nf = fopen(NEXT_MODE_FILE, "re");
            if (nf) {
                char m[48] = {0};
                if (fgets(m, sizeof m, nf)) {
                    m[strcspn(m, "\r\n")] = 0;
                    if (strcmp(m, "packages") == 0)
                        want_packages = 1;
                    else if (strcmp(m, "desktop-vnc") == 0) {
                        next = system_index("desktop");
                        vnc_ondemand = 1;
                    } else
                        next = system_index(m);
                }
                fclose(nf);
            }
            unlink(NEXT_MODE_FILE);
            if (want_packages)
                logline("conduit: opening packages (asked for by the desktop)");
            else if (vnc_ondemand && next >= 0)
                logline("conduit: starting desktop for incoming VNC connection");
            else if (next >= 0)
                logline("conduit: next %s (asked for by the desktop)", SYSTEMS[next].mode);
        }
        int autostart = first && (resume || access(AUTOBOOT_FILE, F_OK) == 0) && remembered >= 0
                            ? remembered
                            : first && single >= 0 ? single : -1;
        /* Onboarding just ran: its finish page decides, Start or the menu. */
        if (onboarded >= 0)
            autostart = onboarded;
        else if (onboarded == ONBOARDING_MENU)
            autostart = -1;
        int choice = next >= 0 ? next
                     : confirm >= 0 ? confirm
                     : autostart >= 0 ? autostart
                     : selector(&panel, &in, first && onboarded != ONBOARDING_MENU, want_packages);
        want_packages = 0;
        if (choice == -2) {
            wake_next_mode = 0;
            continue;
        }
        if (choice < 0)
            break;
        if (!guest_ready_for_mode(SYSTEMS[choice].mode)) {
            logline("conduit: not starting %s: microSD card is not set up", SYSTEMS[choice].mode);
            inputs_drain(&in);
            continue;
        }
        mode_store(choice);
        logline("conduit: selected %s", SYSTEMS[choice].mode);
        if (strcmp(SYSTEMS[choice].mode, "linux") == 0) {
            /* The stock player, not a status screen. It returns when Menu is
             * held; the next pass then shows the selector (first = 0). */
            inputs_close(&in);
            int ok = run_reborn(&panel);
            inputs_open(&in);
            key_press_reset();
            inputs_drain(&in);
            if (!ok)
                break;
            continue;
        }
        if (strcmp(SYSTEMS[choice].mode, "desktop") == 0) {
            /* Auto-start never skips the login unless autologin or an authenticated
             * on-demand VNC session woke us: without a user from the selector, pick
             * the first account here (VNC still checks /root/.vnc/passwd). */
            if (!desktop_user[0] && (vnc_ondemand || access(AUTOLOGIN_FILE, F_OK) == 0)) {
                char users[8][32];
                if (desktop_users(users, 8) > 0)
                    snprintf(desktop_user, sizeof desktop_user, "%s", users[0]);
            }
            vnc_ondemand = 0;
            if (!desktop_user[0] && (ui_open(&panel) < 0 ||
                desktop_login(&panel, &in, desktop_user, sizeof(desktop_user)) <= 0)) {
                if (stop_requested)
                    break;
                continue;
            }
            inputs_close(&in);
            int ok = run_desktop(&panel, desktop_user);
            inputs_open(&in);
            key_press_reset();
            desktop_user[0] = 0;
            inputs_drain(&in);
            if (!ok)
                break;
            continue;
        }
        inputs_close(&in);
        int emu_rc = run_emulator(&panel, SYSTEMS[choice].label);
        inputs_open(&in);
        key_press_reset();
        /* The guest owned the vPod drive while it ran: save its changed
         * settings back to the internal profile and the inserted card, and
         * save the Quick Menu's Wi-Fi/Bluetooth changes now. */
        profile_save_guest();
        if (access("/usr/bin/iridium-keychain", X_OK) == 0)
            system("/usr/bin/iridium-keychain save >/dev/null 2>&1");
        if (access("/usr/bin/iridium-vpod", X_OK) == 0)
            system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");
        int usb_restore = access(USB_RESTORE_REQ, F_OK) == 0;
        int usb_update = access(USB_UPDATE_REQ, F_OK) == 0;
        if ((usb_restore || usb_update) && emu_rc == 0 && !stop_requested) {
            unlink(USB_RESTORE_REQ);
            unlink(USB_UPDATE_REQ);
            logline("conduit: running the computer's %s request", usb_restore ? "restore" : "update");
            inputs_close(&in);
            int usb_rc = usb_request_install(&panel, usb_restore);
            inputs_open(&in);
            key_press_reset();
            inputs_drain(&in);
            if (usb_rc == 0 && !stop_requested) {
                inputs_close(&in);
                emu_rc = run_emulator(&panel, SYSTEMS[choice].label);
                inputs_open(&in);
                key_press_reset();
                profile_save_guest();
                inputs_drain(&in);
            }
        }
        if (emu_rc == -2) {
            /* A live guest owns the panel. Do not fall through to the
             * selector and paint the Iridium menu over it: leave the panel
             * to that guest and stop this conduit. */
            logline("conduit: leaving the panel to the running guest");
            stop_requested = 1;
            break;
        }
        if (emu_rc < 0) {
            /* The refresh refused the launch because another writer still has
             * the volume. Keep the menu usable instead of dropping to the
             * self-test screen; the user can retry after the writer leaves. */
            logline("conduit: emulator handoff refused; staying on the menu");
            inputs_drain(&in);
            continue;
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
    panel_close(&panel);
    logline("conduit: stopped");
    return 0;
}
