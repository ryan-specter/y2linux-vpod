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
#include "iridium-wheel-pad.h"
#include "iridium-volume.h"
#include "iridium-theme.h"
#include "iridium-osos.h"
#include "iridium-list.h"
#include "iridium-entry.h"
#include "iridium-sky.h"
#include "iridium-onboarding-render.h"
#include "iridium-lock.h"
#include "iridium-power.h"
#include "iridium-net.h"
#include "iridium-scaler.h"
#include "iridium-overlay.h"
#include "credits_data.h"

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
/* S02's card stage result for this pending setup: setup may only finish on a
 * card it actually staged. A failed Mac stage still leaves a valid HFS+ header,
 * so podium-drive path alone would call it ready. The result file stays while
 * the setup is pending, so a restart before the finish page still sees it. */
static int card_stage_prepared;
/* Set by Settings > Reset > Set up again: onboarding asks every question
 * even though the card already names the iPod. */
static int onboarding_force;
static int card_profile_at_boot;
static int card_setup_announced;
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
/* Written by the Quick Menu or RepriseOS before it stops the guest: open Get More after. */
#define EXTRAS_OPEN_FILE "/run/podium/extras-open"
#define GUEST_STOPPING_FILE "/run/podium/guest-stopping"
static pid_t bg_emulator_pid;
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
/* Present: iridium-flavour onboard asks this start to run onboarding again
 * (asks every question, keeps the card). Consumed once, before onboarding. */
#define ONBOARDING_FORCE_FILE "/data/podium/onboarding-force"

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
#define USB_CABLE_ASK "/run/podium/usb-cable-ask"
#define USB_CABLE_ANSWER "/run/podium/usb-cable-answer"
#define USB_MTP_FILE "/data/podium/usb-mtp"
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
    long long opened_ms;   /* monotonic clock at open, immune to NTP jumps */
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
    /* Restore panel backlight if an exiting guest/DRM handoff left it at 0.
     * The level is the guest brightness stored for the host screens. */
    int blfd = open(BACKLIGHT_PATH, O_RDWR | O_CLOEXEC);
    if (blfd >= 0) {
        char bbuf[16] = {0};
        ssize_t bn = read(blfd, bbuf, sizeof(bbuf) - 1);
        if (bn <= 0 || atoi(bbuf) <= 0)
            ir_pwr_backlight_write(ir_pwr_host_level());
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

static long long now_ms(void);

/* Open every evdev node so the conduit does not depend on a fixed event number. */
static void inputs_open(struct inputs *in)
{
    char path[64];
    char name[64];

    memset(in->fd, -1, sizeof(in->fd));
    in->count = 0;
    in->marker_x = 228;
    in->marker_y = 280;
    in->opened_ms = now_ms();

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

/* 1 when mode starts a Rockbox build, stock or a fork. */
static int mode_is_rockbox(const char *mode)
{
    return mode && !strncmp(mode, "rockbox", 7) && (mode[7] == 0 || mode[7] == ':');
}

/* 1 when every guest this player offers is a Rockbox build: Rockbox has no
 * HFS+ driver, so such a player needs a FAT32 vPod drive. */
static int package_rockbox_only(void)
{
    int rockbox = 0;
    for (int i = 0; i < N_SYSTEMS; i++) {
        if (!strcmp(SYSTEMS[i].mode, "desktop"))
            continue;
        if (!mode_is_rockbox(SYSTEMS[i].mode))
            return 0;
        rockbox = 1;
    }
    return rockbox;
}

/* Whether this package has RepriseOS: it is one of its systems and its body
 * is on the player. */
static int package_has_reprise(void)
{
    return experience_allows("reprise") &&
           access("/data/podium/guest/classic/reprise.bin", R_OK) == 0;
}

/* Whether this package includes an OSOS-like firmware (RepriseOS or Classic
 * 2.0.5) that owns Screen Lock. A Rockbox-only or Linux-only package has no
 * screen lock at all. */
static int package_has_osos(void)
{
    const char *force_off = getenv("IRIDIUM_LOCK_FORCE_OFF");
    if (force_off && force_off[0] == '1')
        return 0;
    const char *dir = getenv("IRIDIUM_LOCK_DRIVE_DIR");
    if (dir && dir[0])
        return experience_allows("reprise") || experience_allows("classic") ||
               experience_allows("ipod");
    return (experience_allows("reprise") && access(CLASSIC_REPRISE, R_OK) == 0) ||
           (experience_allows("classic") && access(CLASSIC_OSOS, R_OK) == 0) ||
           (experience_allows("ipod") && access("/data/podium/guest/osos.bin", R_OK) == 0);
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
    /* The rows follow the installed images: one iPod Classic row (the
     * RepriseOS body by default, the stock firmware when the Developer
     * RepriseOS toggle is off), Rockbox next, and any other installed
     * builds. Each row boots with the S5L8702 Classic model and its own
     * image. A player without the Classic images keeps the older Video
     * selection instead of offering a row that starts nothing. */
    int has_reprise = access(CLASSIC_REPRISE, R_OK) == 0;
    int has_retail = access(CLASSIC_OSOS, R_OK) == 0;
    /* One iPod Classic row. It boots the RepriseOS body by default; the
     * Settings > Developer "RepriseOS" toggle switches it to the stock
     * firmware (the stock image is never a row of its own). */
    int repriseos_on = file_flag_on(IRIDIUM_STATE "/repriseos", 1);
    if (has_reprise || (has_retail && !repriseos_on))
        system_add("iPod Classic", repriseos_on ? "RepriseOS" : "Retail OS 2.0.5",
                   repriseos_on ? "reprise" : "classic");
    else if (!has_retail)
        system_add("iPod", "", "ipod");
    /* The Rockbox row is the 6G build's own image whenever it is installed:
     * the image is a second-stage binary for this SoC, so a Video build cannot
     * stand in for it. The loop below lists any other installed build (PodBox,
     * RockPod, ...) and skips the 6G id so it is not offered twice. */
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
            strcmp(id, "ipod6g") != 0 &&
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

static int rockbox_slot(void);

/* Index of the system whose mode is name, or -1. "rockbox" without an id is
 * the build in the Rockbox slot when no build is called just that. */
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
    return strcmp(name, "rockbox") ? -1 : rockbox_slot();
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
 * the panel in one step, so a redraw never flickers. Lists follow the
 * iPod's own recipe (iridium-list.h) in the iPod's own typeface
 * (podium-ui-font.h). */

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
#define UI_PAD           12             /* left and right text inset of a page (lists: iridium-list.h) */
#define UI_FOOT_H        28             /* footer / hint strip */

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

/* Copy the picture to the panel (32 or 16 bits per pixel). When Hold is on,
 * the padlock is drawn over the page; the saved canvas is restored after
 * presenting so the page itself stays intact. */
static unsigned ui_frames;              /* pages shown so far */
static uint32_t ui_lock_saved[IR_UI_W * IR_UI_H];
static void ui_present(const struct panel *p)
{
    if (!ui.back)
        return;
    ui_frames++;
    ir_pwr_host_tick();
    int locked = ir_pwr_locked();
    if (locked) {
        memcpy(ui_lock_saved, ui.back, sizeof ui_lock_saved);
        struct ir_canvas lock_canvas = { ui.back, ui.w, ui.h };
        ir_sky_padlock(&lock_canvas);
    }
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
    if (locked)
        memcpy(ui.back, ui_lock_saved, sizeof ui_lock_saved);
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

/* Blend one pixel of colour rgb at coverage alpha. */
static void ui_blend(int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= ui.w || y >= ui.h || !alpha)
        return;
    uint32_t *px = &ui.back[(size_t)y * ui.w + x];
    *px = ui_mix(*px, rgb, alpha);
}

/* Inline hardware button tokens: {OK}, {BACK}, {WHEEL}, {PREV}, {NEXT},
 * {PLAY}. They draw the solar glyph in the text's colour, sized to the font
 * height, so the Help page names buttons without words. */
static int ui_button_token(const char **pp)
{
    static const struct { const char *tag; int glyph; } tokens[] = {
        {"{OK}", UG_OK}, {"{BACK}", UG_BACK}, {"{WHEEL}", UG_WHEEL},
        {"{PREV}", UG_PREV}, {"{NEXT}", UG_NEXT}, {"{PLAY}", UG_PLAY},
    };
    const char *s = *pp;
    if (s[0] != '{')
        return -1;
    for (unsigned i = 0; i < sizeof(tokens) / sizeof(tokens[0]); i++) {
        size_t n = strlen(tokens[i].tag);
        if (!strncmp(s, tokens[i].tag, n)) {
            *pp = s + n;
            return tokens[i].glyph;
        }
    }
    return -1;
}

static int ui_button_w(int glyph, const struct ui_font *f)
{
    const struct ui_btn_glyph *g = &UI_BTN[glyph];
    int h = f->height > 1 ? f->height - 1 : f->height;
    return (g->w * h + g->h / 2) / g->h + 1;
}

static void ui_button_draw(int glyph, int x, int y, const struct ui_font *f, uint32_t rgb)
{
    const struct ui_btn_glyph *g = &UI_BTN[glyph];
    int h = f->height > 1 ? f->height - 1 : f->height;
    int w = (g->w * h + g->h / 2) / g->h;
    int top = y - f->ascent + 1;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            int sx = dx * g->w / w, sy = dy * g->h / h;
            unsigned a = g->data[sy * g->w + sx];
            if (a)
                ui_blend(x + dx, top + dy, rgb, a);
        }
}

/* The width of text in font f, px. A button token takes its scaled glyph. */
static int ui_text_width(const struct ui_font *f, const char *text)
{
    int w = 0;
    while (*text) {
        const char *q = text;
        int tok = ui_button_token(&q);
        if (tok >= 0) {
            w += ui_button_w(tok, f);
            text = q;
            continue;
        }
        unsigned char c = (unsigned char)*text++;
        if (c >= 32 && c <= 126)
            w += f->glyphs[c - 32].advance;
    }
    return w;
}

/* Draw text with its baseline at y, from x; at most max_w px wide (text
 * that is longer ends in "..."). Returns the x after it. */
static int ui_text(const struct ui_font *f, int x, int y, const char *text, uint32_t rgb, int max_w)
{
    int end = x + max_w;
    int cut = ui_text_width(f, text) > max_w ? end - ui_text_width(f, "...") : end;
    while (*text) {
        const char *q = text;
        int tok = ui_button_token(&q);
        if (tok >= 0) {
            int adv = ui_button_w(tok, f);
            if (x + adv > cut) {
                if (cut < end)
                    return ui_text(f, x, y, "...", rgb, end - x);
                break;
            }
            ui_button_draw(tok, x, y, f, rgb);
            x += adv;
            text = q;
            continue;
        }
        unsigned char c = (unsigned char)*text++;
        if (c < 32 || c > 126)
            continue;
        const struct ui_glyph *g = &f->glyphs[c - 32];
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

/* The 320x240 picture as a canvas for the shared list code. */
static struct ir_canvas ui_canvas(void)
{
    return (struct ir_canvas){ ui.back, ui.w, ui.h };
}

/* The iPod's title bar across the screen, with the battery at the right. */
static void ui_title_bar(const char *title)
{
    struct ir_canvas c = ui_canvas();
    ir_title_bar(&c, ui.w, title);
}

/* The first visible row of the list called title, with row sel of n chosen.
 * Remembers where the list stood between redraws, so the bar travels and the
 * list scrolls only at its edge; another list starts at its top. */
static int ui_list_first(const char *title, int sel, int n)
{
    static char last[40];
    static int first, count;
    if (n != count || strncmp(last, title, sizeof(last) - 1) != 0) {
        snprintf(last, sizeof(last), "%s", title);
        count = n;
        first = 0;
    }
    ir_list_follow(&first, sel, n);
    return first;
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
                 SCREEN_DRIVE, SCREEN_SETUP, SCREEN_UPDATE, SCREEN_GENERAL, SCREEN_REMOTE,
                 SCREEN_DEVELOPER };
enum tool_id { TOOL_WIFI, TOOL_BLUETOOTH, TOOL_WIRELESS, TOOL_USB, TOOL_GUEST_MODES, TOOL_YOUTUBE,
               TOOL_SSH_SHOW, TOOL_SSH_NEW,
               TOOL_AUTOSTART, TOOL_FORMAT_WIN, TOOL_FORMAT_MAC, TOOL_CARD_RESET,
               TOOL_REPRISE_UPDATE,
               TOOL_REPRISE_EXTENSIONS, TOOL_REPRISE_GAMES, TOOL_REPRISE_APPS, TOOL_GAMES,
               TOOL_UPDATE_EXTENSIONS,
               TOOL_THEME, TOOL_SSH_TOGGLE,
               TOOL_SSH_USB, TOOL_WIFI_GUEST, TOOL_KEEP_AWAKE,
               TOOL_VNC, TOOL_VNC_MODE, TOOL_VNC_SHOW, TOOL_DESKTOP_PASSWORD,
               TOOL_REPAIR, TOOL_ABOUT, TOOL_POWER, TOOL_IPSW, TOOL_STORAGE, TOOL_LIBRARY,
               TOOL_FIREFOX, TOOL_PKG_BROWSE, TOOL_PKG_SEARCH, TOOL_PKG_INSTALLED,
               TOOL_PKG_UPDATE, TOOL_PKG_UPGRADE, TOOL_TWEAKS_INSTALL, TOOL_TWEAKS_APPLY,
               TOOL_SETUP_RESET, TOOL_NAME, TOOL_LABEL, TOOL_RAM, TOOL_RESET, TOOL_IRIDIUM_UPDATE,
               TOOL_REPRISEOS,
               TOOL_FLAVOUR, TOOL_ROCKBOX_SLOT,
               TOOL_RB_UPDATE = 1000 };    /* + the index in SYSTEMS of the build to update */

struct row {
    char label[40];
    char value[24];     /* right-hand text, may be empty */
    int kind, arg;
    int enabled;        /* 0: drawn dim; choosing it shows why (reason) */
    const char *reason;
};

#define MAX_ROWS 64
struct menu {
    struct row rows[MAX_ROWS];
    int n;
    int split;          /* list on the left half, the row's icon on the right */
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

/* The name this package gives system i: its own label when it carries only that
 * one, so a package named PodBox says PodBox everywhere. */
static const char *system_name(int i)
{
    if (xp_label[0] && xp_single[0] && same_experience(SYSTEMS[i].mode, xp_single))
        return xp_label;
    return SYSTEMS[i].label;
}

/* The only system this player's menu offers, or -1 when the owner has a
 * choice. With one there is nothing to choose: it starts at power-on and no
 * setting mentions it. Several Rockbox builds count as the one in the slot. */
static int only_system(void)
{
    int only = -1, slot = rockbox_slot();
    for (int i = 0; i < N_SYSTEMS; i++) {
        if (!experience_allows(SYSTEMS[i].mode) || (mode_is_rockbox(SYSTEMS[i].mode) && i != slot))
            continue;
        if (only >= 0)
            return -1;
        only = i;
    }
    return only;
}

/* The build id iridium-rbupdate knows Rockbox system i by, or NULL when i is
 * not a Rockbox build or has no published download. */
static const char *rockbox_fork(int i)
{
    const char *mode = SYSTEMS[i].mode;
    if (strncmp(mode, "rockbox", 7) != 0 || (mode[7] && mode[7] != ':'))
        return NULL;
    if (!mode[7])
        return "default";
    const char *id = mode + 8;
    if (!id[0] || strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(id))
        return NULL;
    char url[96];
    snprintf(url, sizeof url, "/data/podium/rb/%.48s/url", id);
    /* The Classic builds have a published release; any other fork needs its
     * update address in .../url. */
    return !strcmp(id, "ipod6g") || !strcmp(id, "podbox") || !strcmp(id, "rockpod") ||
           access(url, R_OK) == 0 ? id : NULL;
}

/* The Rockbox slot. A player can carry several Rockbox builds, but its menu
 * shows one: the build whose id is in ROCKBOX_SLOT_FILE ("podbox"; "stock" is
 * the build without an id). Set-up asks for it, Settings > Rockbox Build
 * changes it. Every build uses the drive's one /.rockbox folder, switched from
 * its internal template at /data/podium/rb/<id>/.rockbox on start. */
#define ROCKBOX_SLOT_FILE "/data/podium/rb-build"

/* 1 when this player opens on the full menu instead of one firmware. */
static int full_selector(void)
{
    return !xp_single[0];
}

/* The system that starts by itself at power-on, or -1 for the menu. The
 * flavour "rockbox" names no build: the owner's choice in the slot starts. */
static int single_system(void)
{
    if (!xp_single[0])
        return only_system();
    return strcmp(xp_single, "rockbox") ? system_index(xp_single) : rockbox_slot();
}

/* The id of the Rockbox build system i starts, or NULL when i is no Rockbox. */
static const char *rockbox_id(int i)
{
    const char *mode = SYSTEMS[i].mode;
    return !mode_is_rockbox(mode) ? NULL : mode[7] ? mode + 8 : "stock";
}

/* The build the owner chose for the slot, or -1 while none is chosen (or the
 * chosen one is no longer installed). */
static int rockbox_slot_chosen(void)
{
    char id[40] = "";
    FILE *f = fopen(ROCKBOX_SLOT_FILE, "re");
    if (!f)
        return -1;
    if (!fgets(id, sizeof id, f))
        id[0] = 0;
    fclose(f);
    id[strcspn(id, "\r\n \t")] = 0;
    for (int i = 0; i < N_SYSTEMS; i++) {
        const char *have = rockbox_id(i);
        if (have && !strcmp(have, id))
            return i;
    }
    return -1;
}

/* Number of Rockbox builds this flavour lets the owner choose from. */
static int rockbox_choices(void)
{
    int n = 0;
    for (int i = 0; i < N_SYSTEMS; i++)
        n += experience_allows(SYSTEMS[i].mode) && rockbox_id(i) != NULL;
    return n;
}

/* The build in the slot: the chosen one, else the one that ran last, else the
 * first (systems_scan() lists Rockbox 6G first). -1 without any Rockbox. */
static int rockbox_slot(void)
{
    int i = rockbox_slot_chosen();
    if (i < 0)
        i = mode_remembered();
    if (i >= 0 && rockbox_id(i))
        return i;
    for (i = 0; i < N_SYSTEMS; i++)
        if (rockbox_id(i))
            return i;
    return -1;
}

/* One update row for each firmware this package carries, by its own name:
 * a RepriseOS package never mentions Rockbox, and a PodBox one says PodBox. */
static void menu_add_updates(struct menu *m)
{
    char label[40];
    if (reprise_update_available() && package_has_reprise())
        menu_add(m, "Update RepriseOS", m->split ? "Get the Latest Version" : NULL, ROW_TOOL, TOOL_REPRISE_UPDATE);
    if (access("/usr/bin/iridium-rbupdate", X_OK) != 0)
        return;
    for (int i = 0; i < N_SYSTEMS; i++)
        if (experience_allows(SYSTEMS[i].mode) && rockbox_fork(i)) {
            snprintf(label, sizeof label, "Update %s", system_name(i));
            menu_add(m, label, m->split ? "Get the Latest Version" : NULL, ROW_TOOL, TOOL_RB_UPDATE + i);
        }
}

/* Build screen id into m. */
static void menu_build(struct menu *m, int id)
{
    m->n = 0;
    /* The two main menus have the iPod's preview pane. */
    m->split = id == SCREEN_HOME || id == SCREEN_SETTINGS;
    if (id == SCREEN_HOME) {
        m->title = vpod_name_cache[0] ? vpod_name_cache : "Iridium";
        int slot = rockbox_slot();
        int ask = rockbox_choices() > 1 && rockbox_slot_chosen() < 0;
        for (int i = 0; i < N_SYSTEMS; i++) {
            /* The contract's systems list decides what this flavour offers,
             * and of several Rockbox builds only the one in the slot shows. */
            if (!experience_allows(SYSTEMS[i].mode) || (rockbox_id(i) && i != slot))
                continue;
            char restart[40];
            const char *label = SYSTEMS[i].label, *detail = SYSTEMS[i].detail;
            if (i == slot && ask) {
                label = "Rockbox";
                detail = "Choose a Build";
            } else if (i == only_system()) {
                snprintf(restart, sizeof(restart), "Start %s", system_name(i));
                label = restart;
            }
            menu_add(m, label, detail, ROW_SYSTEM, i);
        }
        /* The iPod is the product: everything else is one press away. */
        menu_add(m, "Get More", "Music, Games and More", ROW_OPEN, SCREEN_TOOLS);
        menu_add(m, "Settings", "Wi-Fi, Updates and More", ROW_OPEN, SCREEN_SETTINGS);
        menu_add(m, "Power Off Y2", "Turn Everything Off", ROW_TOOL, TOOL_POWER);
    } else if (id == SCREEN_TOOLS) {
        m->title = "Get More";
        if (xp_youtube)
            menu_add(m, "YouTube Music", NULL, ROW_TOOL, TOOL_YOUTUBE);
        if (xp_wireless)
            menu_add(m, "AirPlay and DLNA", NULL, ROW_TOOL, TOOL_WIRELESS);
        if (access("/usr/bin/iridium-tweaks", X_OK) == 0)
            menu_add(m, "Tweaks", NULL, ROW_OPEN, SCREEN_TWEAKS);
        if (xp_packages && package_available())
            menu_add(m, "Packages", NULL, ROW_OPEN, SCREEN_PACKAGES);
        /* iPod Video software: only a package that carries that iPod. */
        if (access("/data/podium/guest/osos.bin", R_OK) == 0)
            menu_add(m, "Install iPod Software", NULL, ROW_TOOL, TOOL_IPSW);
        /* Get More lists the same catalogs as RepriseOS Extras > Get More.
         * Click-wheel games run on Classic OS and RepriseOS, so that row
         * follows package_has_osos(); extensions, apps and homebrew games
         * need the Reprise body. iridium-install is the one backend. */
        if (access("/usr/bin/iridium-install", X_OK) == 0) {
            if (package_has_osos())
                menu_add(m, "Click-wheel Games", NULL, ROW_TOOL, TOOL_GAMES);
            if (package_has_reprise()) {
                menu_add(m, "RepriseOS Games", NULL, ROW_TOOL, TOOL_REPRISE_GAMES);
                menu_add(m, "RepriseOS Apps", NULL, ROW_TOOL, TOOL_REPRISE_APPS);
                menu_add(m, "RepriseOS Extensions", NULL, ROW_TOOL, TOOL_REPRISE_EXTENSIONS);
                menu_add(m, "Update Extensions", NULL, ROW_TOOL, TOOL_UPDATE_EXTENSIONS);
            }
        }
        if (xp_desktop && xp_packages && access(DESKTOP_TOOL, X_OK) == 0)
            menu_add(m, "Install Firefox", access(IRIDIUM_STATE "/firefox-installed", F_OK) == 0
                     ? "Installed" : "Wi-Fi", ROW_TOOL, TOOL_FIREFOX);
    } else if (id == SCREEN_UPDATE) {
        m->title = "Software Update";
        menu_add_updates(m);
        menu_add(m, "Update Iridium", NULL, ROW_TOOL, TOOL_IRIDIUM_UPDATE);
        if (access("/usr/bin/iridium-repair", X_OK) == 0 || access(IRIDIUM_STATE "/repair.sh", X_OK) == 0)
            menu_add(m, "Repair Iridium", NULL, ROW_TOOL, TOOL_REPAIR);
    } else if (id == SCREEN_DRIVE) {
        /* Everything about the microSD drive the iPod uses as its disk. */
        m->title = "iPod Drive";
        if (access(SPLIT_TOOL, X_OK) == 0)
            menu_add(m, "Set Up microSD Card", NULL, ROW_TOOL, TOOL_STORAGE);
        menu_add(m, "USB", NULL, ROW_TOOL, TOOL_USB);
        if (access("/usr/bin/iridium-library", X_OK) == 0)
            menu_add(m, "Rebuild Music Library", NULL, ROW_TOOL, TOOL_LIBRARY);
        /* The full reset: the whole card, both sides, back to new; set-up
         * and onboarding follow as for a new card. */
        if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
            menu_add(m, "Erase microSD Card", NULL, ROW_TOOL, TOOL_CARD_RESET);
        /* One .rockbox folder means there is no fork to choose for USB. */
    } else if (id == SCREEN_SETUP) {
        /* Initial installation after Menu+Select held for 12 s: the guest is
         * stopped, so the drive can be reset and the latest builds installed. */
        m->title = "iPod Setup";
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 &&
            access("/usr/bin/mkfs.fat", X_OK) == 0)
            menu_add(m, "Erase and Reinstall", NULL, ROW_TOOL, TOOL_SETUP_RESET);
        menu_add_updates(m);
        if (access(SPLIT_TOOL, X_OK) == 0)
            menu_add(m, "Change iPod Space", NULL, ROW_TOOL, TOOL_STORAGE);
        if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
            menu_add(m, "Erase microSD Card", NULL, ROW_TOOL, TOOL_CARD_RESET);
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
        m->title = "Settings";
        menu_add(m, "Wi-Fi", "Networks", ROW_TOOL, TOOL_WIFI);
        menu_add(m, "Bluetooth", "Headphones and Speakers", ROW_TOOL, TOOL_BLUETOOTH);
        menu_add(m, "Software Update", "Get the Latest Version", ROW_OPEN, SCREEN_UPDATE);
        menu_add(m, "iPod Drive", "microSD Card", ROW_OPEN, SCREEN_DRIVE);
        if (rockbox_choices() > 1)
            menu_add(m, "Rockbox Build", SYSTEMS[rockbox_slot()].label, ROW_TOOL, TOOL_ROCKBOX_SLOT);
        menu_add(m, "General", "Name, Time and More", ROW_OPEN, SCREEN_GENERAL);
        menu_add(m, "Guest Modes", "FM, USB and Video", ROW_TOOL, TOOL_GUEST_MODES);
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0)
            menu_add(m, "Developer", "Advanced and Experimental", ROW_OPEN, SCREEN_DEVELOPER);
        if (xp_remote)
            menu_add(m, "Remote Access", "SSH", ROW_OPEN, SCREEN_REMOTE);
        menu_add(m, "Help", "Buttons and Tips", ROW_OPEN, SCREEN_HELP);
        menu_add(m, "About", "Storage and Versions", ROW_TOOL, TOOL_ABOUT);
        menu_add(m, "Reset", "Set Up Again", ROW_TOOL, TOOL_RESET);
    } else if (id == SCREEN_GENERAL) {
        char value[24];
        m->title = "General";
        menu_add(m, "Name", vpod_name_cache[0] ? vpod_name_cache : "iPod", ROW_TOOL, TOOL_NAME);
        {
            char label[24] = "IPOD";
            FILE *lf = fopen(IRIDIUM_STATE "/vpod-label", "re");
            if (lf) {
                if (fgets(label, sizeof label, lf))
                    label[strcspn(label, "\r\n \t")] = 0;
                fclose(lf);
            }
            menu_add(m, "Drive Name", label[0] ? label : "IPOD", ROW_TOOL, TOOL_LABEL);
        }
        iridium_theme_label(value, sizeof(value));
        menu_add(m, "Appearance", value, ROW_TOOL, TOOL_THEME);
        /* Y2 sets the clock and time zone over the network and iTunes sync;
         * the vPod's own Time Zone setting is the one the owner chooses. */
        menu_add(m, "Time Zone", "Set in your iPod", ROW_NOTE, 0);
        /* The iPod's own Clicker setting decides (iridium-click.h). */
        menu_add(m, "Click", "Set in your iPod", ROW_NOTE, 0);
        /* A player with one firmware always starts it. */
        if (only_system() < 0)
            menu_add(m, "Start Last iPod", access(AUTOBOOT_FILE, F_OK) == 0 ? "On" : "Off",
                     ROW_TOOL, TOOL_AUTOSTART);
        menu_add(m, "Keep Screen On", keep_awake_on() ? "On" : "Off",
                 ROW_TOOL, TOOL_KEEP_AWAKE);
        menu_add(m, "Brightness", "Set in your iPod", ROW_NOTE, 0);
        /* No GPU presenter row: on the Y2 it drew 430-600 ms frames, lost
         * quality against the CPU scaler and hid the Quick Menu (owner,
         * 2026-12-21). The emulator keeps it for developers through
         * PODIUM_GPU=1 or /data/iridium/gpu-presenter. */
        menu_add(m, "Extra Memory", file_flag_on(IRIDIUM_STATE "/extra-ram", 1) ? "On" : "Off",
                 ROW_TOOL, TOOL_RAM);
    } else if (id == SCREEN_DEVELOPER) {
        m->title = "Developer";
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 && access("/usr/bin/mkfs.fat", X_OK) == 0)
            menu_add(m, "Erase", "FAT32, works with all computers", ROW_TOOL, TOOL_FORMAT_WIN);
        if (access("/usr/bin/iridium-format-vpod", X_OK) == 0 && access("/usr/sbin/mkfs.hfsplus", X_OK) == 0)
            menu_add(m, "Erase as HFS+", "Experimental, Mac only", ROW_TOOL, TOOL_FORMAT_MAC);
        menu_add(m, "Onboarding and resets make FAT32", NULL, ROW_NOTE, 0);
        if (access("/usr/bin/iridium-flavour", X_OK) == 0)
            menu_add(m, "Flavour", "Developer Only", ROW_TOOL, TOOL_FLAVOUR);
        if (access(CLASSIC_OSOS, R_OK) == 0 || access(CLASSIC_REPRISE, R_OK) == 0)
            menu_add(m, "RepriseOS", file_flag_on(IRIDIUM_STATE "/repriseos", 1)
                         ? "iPod Classic boots RepriseOS" : "iPod Classic boots the stock firmware",
                     ROW_TOOL, TOOL_REPRISEOS);
    } else if (id == SCREEN_REMOTE) {
        m->title = "Remote Access";
        {
            int ssh_wifi, ssh_usb;
            ssh_switches(&ssh_wifi, &ssh_usb);
            menu_add(m, "SSH over Wi-Fi", ssh_wifi ? "On" : "Off", ROW_TOOL, TOOL_SSH_TOGGLE);
            menu_add(m, "SSH over USB", ssh_usb ? "On" : "Off", ROW_TOOL, TOOL_SSH_USB);
            menu_add(m, "While iPod Runs", wifi_guest_on() ? "On" : "Off", ROW_TOOL, TOOL_WIFI_GUEST);
            menu_add(m, "Show Login", NULL, ROW_TOOL, TOOL_SSH_SHOW);
            menu_add(m, "New Password", NULL, ROW_TOOL, TOOL_SSH_NEW);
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
    { "{WHEEL}: move. {OK}: open or start.", HELP_ALWAYS },
    { "{BACK}: back. Power: hold switch.", HELP_ALWAYS },
    { "#Back to this screen", HELP_ALWAYS },
    { "In a system, press {BACK} and {OK} for", HELP_ALWAYS },
    { "the Quick Menu. Then choose Advanced >", HELP_ALWAYS },
    { "Shut down iPod.", HELP_ALWAYS },
    { "Y2 Linux is the Y2's own music player.", HELP_REBORN },
    { "Desktop: Leave desktop, or hold {BACK}", HELP_DESKTOP },
    { "and {PLAY} together for 2 s.", HELP_DESKTOP },
    { "#Desktop", HELP_DESKTOP },
    { "Ring buttons move the pointer: {BACK}", HELP_DESKTOP },
    { "up, {PLAY} down, {PREV} left, {NEXT}", HELP_DESKTOP },
    { "right; hold one to speed up.", HELP_DESKTOP },
    { "Touch wheel scrolls; a fast turn is 3", HELP_DESKTOP },
    { "steps. {OK} clicks.", HELP_DESKTOP },
    { "Hold {OK} and move with the ring", HELP_DESKTOP },
    { "buttons to drag.", HELP_DESKTOP },
    { "Hold {OK} still: menu with Secondary", HELP_DESKTOP },
    { "click, Type here, Voice input, Leave", HELP_DESKTOP },
    { "desktop. {WHEEL} picks, {OK} takes.", HELP_DESKTOP },
    { "Choose Type here for the keyboard:", HELP_DESKTOP },
    { "{WHEEL} moves, {OK} types, {PREV}", HELP_DESKTOP },
    { "deletes, {NEXT} is a space, {PLAY} changes", HELP_DESKTOP },
    { "the set, {BACK} closes it.", HELP_DESKTOP },
    { "#Settings", HELP_ALWAYS },
    { "Name, time zone and other settings.", HELP_ALWAYS },
    { "SSH over Wi-Fi and USB turn on and", HELP_REMOTE },
    { "off here or in the Quick Menu.", HELP_REMOTE },
    { "VNC is under Settings when installed.", HELP_DESKTOP | HELP_REMOTE },
    { "#Quick Menu", HELP_ALWAYS },
    { "Press {BACK} and {OK} together inside a", HELP_ALWAYS },
    { "system for Wi-Fi, Bluetooth, USB & Sync.", HELP_ALWAYS },
    { "#Packages", HELP_PACKAGES },
    { "Browse, search or remove Alpine", HELP_PACKAGES },
    { "packages using MicroSD desktop storage.", HELP_PACKAGES },
    { "Update lists before looking for new ones.", HELP_PACKAGES },
    { "#Computer", HELP_ALWAYS },
    { "Plug in USB: the iPod drive appears as", HELP_ALWAYS },
    { "an iPod. Eject it on the computer first.", HELP_ALWAYS },
    { "#Rescue", HELP_ALWAYS },
    { "Hold {BACK} while this screen appears to", HELP_ALWAYS },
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
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar("Help");
    int y = UI_TITLE_H + 18;
    for (int i = first; i < N_HELP_VISIBLE && y < ui.h - 4; i++) {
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
    ui_present(p);
}

static const struct ui_hint MSG_OK_HINT[] = {{UG_OK, "Select"}};

/* The question on the screen: page_wait() turns the wheel into the choice that
 * is lit and the centre button into that choice, for every page that asks. */
static struct {
    struct panel *p;
    unsigned frame;             /* ui_frames when it was drawn */
    int n, sel;
    struct ui_hint choice[IR_DIALOG_MAX];
    char title[64], text[700], label[IR_DIALOG_MAX][48];
} asked;

static void asked_draw_at(int pos_x256)
{
    struct ir_canvas c = ui_canvas();
    ir_dialog_at(&c, asked.title, asked.text, asked.choice, asked.n, asked.sel, pos_x256);
    ui_present(asked.p);
    asked.frame = ui_frames;
}

static void asked_draw(void)
{
    asked_draw_at(asked.sel << 8);
}

/* Ask the owner something, or tell them something that OK closes. choice[0] is
 * what the page is for. It is lit first, unless symbol is IR_SYM_ALERT: then
 * something would be lost and the way out is. */
static void message_render_hints(struct panel *p, int symbol, const char *title, const char *text,
                                 const struct ui_hint *hints, int n)
{
    asked.p = p;
    asked.n = n > IR_DIALOG_MAX ? IR_DIALOG_MAX : n;
    asked.sel = symbol == IR_SYM_ALERT ? asked.n - 1 : 0;
    snprintf(asked.title, sizeof asked.title, "%s", title);
    snprintf(asked.text, sizeof asked.text, "%s", text);
    for (int i = 0; i < asked.n; i++) {
        snprintf(asked.label[i], sizeof asked.label[i], "%s", hints[i].label);
        asked.choice[i] = (struct ui_hint){ hints[i].glyph, asked.label[i] };
    }
    asked_draw();
}

static void message_render(struct panel *p, int symbol, const char *title, const char *text)
{
    message_render_hints(p, symbol, title, text, MSG_OK_HINT, 1);
}

/* Work is going on and no button does anything yet: the iPod's own
 * "Synchronizing" page, saying what is being done and, below, a detail. */
static void busy_render(struct panel *p, const char *title, const char *doing, const char *detail)
{
    struct ir_canvas c = ui_canvas();
    ir_sky_working(&c, title, doing, detail, -1, (int)(now_ms() / 120));
    ir_pwr_host_activity();         /* nobody presses a key while it works: keep it lit */
    ui_present(p);
}

/* The firmware's own icon for a row of a split menu. */
static int row_icon(const struct row *r)
{
    if (r->kind == ROW_SYSTEM)
        return IR_ICON_IPOD;
    if (r->kind == ROW_OPEN)
        return r->arg == SCREEN_TOOLS ? IR_ICON_EXTENSIONS : r->arg == SCREEN_HELP ? IR_ICON_INFO
             : r->arg == SCREEN_UPDATE ? IR_ICON_RESET : r->arg == SCREEN_DRIVE ? IR_ICON_IPOD
             : r->arg == SCREEN_REMOTE ? IR_ICON_WIFI : IR_ICON_MENU;
    return r->arg == TOOL_WIFI ? IR_ICON_WIFI : r->arg == TOOL_BLUETOOTH ? IR_ICON_BT : r->arg == TOOL_ABOUT ? IR_ICON_INFO
         : r->arg == TOOL_POWER ? IR_ICON_POWER : IR_ICON_RESET;
}

/* Whether a row opens another page, which the iPod shows with an arrow. */
static int row_pushes(const struct row *r)
{
    return r->kind == ROW_OPEN || (r->kind == ROW_TOOL && (r->arg == TOOL_WIFI || r->arg == TOOL_BLUETOOTH ||
                                                           r->arg == TOOL_ABOUT || r->arg == TOOL_PKG_BROWSE ||
                                                           r->arg == TOOL_PKG_SEARCH || r->arg == TOOL_PKG_INSTALLED));
}

/* Microseconds on the monotonic clock for slide frame timing. */
static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL;
}

static long long last_slide_frame_us;

/* Draw menu m into ui.back without presenting it; shared by menu_render and menu_slide. */
static void menu_draw(const struct menu *m, int sel, int countdown, int frac)
{
    struct ir_canvas c = ui_canvas();
    int first = ui_list_first(m->title, sel, m->n);
    int list_w = m->split ? IR_SPLIT_W : ui.w;

    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    if (m->split)
        ir_pane(&c, row_icon(&m->rows[sel]), m->rows[sel].label, m->rows[sel].value);
    ir_title_bar(&c, list_w, m->title);
    for (int i = first; i < m->n && i < first + IR_LIST_ROWS; i++) {
        const struct row *r = &m->rows[i];
        if (r->kind == ROW_NOTE && !r->value[0])
            ui_text(&UI_SMALL, IR_LIST_INSET, ir_row_base(i - first), r->label, UI_INK_SOFT,
                    list_w - 2 * IR_LIST_INSET);
        else
            ir_list_row(&c, i - first, list_w, r->label, m->split ? NULL : r->value,
                        (i == sel ? IR_ROW_SELECTED : 0) | (r->enabled ? 0 : IR_ROW_DIMMED) |
                        (row_pushes(r) ? IR_ROW_PUSHES : 0));
    }
    ir_list_scrollbar(&c, list_w, first, m->n);
    if (countdown >= 0) {
        char line[96];
        int top = ui.h - UI_FOOT_H;
        ui_fill(0, top, ui.w, UI_FOOT_H, UI_FOOT);
        ui_fill(0, top, ui.w * frac / 1000, 3, UI_SEL_BOTTOM);     /* the time left */
        snprintf(line, sizeof(line), "%s starts in %d. Press any button to stay.",
                 m->rows[sel].label, countdown);
        ui_text(&UI_SMALL, UI_PAD, top + 16, line, UI_INK_SOFT, ui.w - 2 * UI_PAD);
    }
}

/* Draw menu m with row sel selected; countdown (s) when >= 0 shows the
 * auto-start strip over the last row, frac its remaining part (0-1000). */
static void menu_render(struct panel *p, const struct menu *m, int sel, int countdown, int frac)
{
    menu_draw(m, sel, countdown, frac);
    ui_present(p);
}

/* Animate a horizontal menu slide from from_px into menu to using the measured
 * OSOS quadratic ease-out curve (iridium-list.h). Records per-frame timing. */
static void menu_slide(struct panel *p, const uint32_t *from_px, const struct menu *to,
                       int to_sel, int from_split, int push)
{
    static uint32_t to_px[IR_UI_W * IR_UI_H];
    struct ir_canvas c = ui_canvas();
    int slide_w = (from_split && to->split) ? IR_SPLIT_W : ui.w;
    int no_delay = getenv("IRIDIUM_NO_SLIDE_DELAY") != NULL;

    menu_draw(to, to_sel, -1, 0);
    memcpy(to_px, ui.back, sizeof to_px);
    long long t0 = now_us();
    for (int step = 1; step <= IR_SLIDE_FRAMES; step++) {
        int q = ir_slide_ease_q16(step, IR_SLIDE_FRAMES);
        memcpy(ui.back, to_px, sizeof to_px);
        ir_slide_composite(&c, from_px, to_px, slide_w, push, q);
        ui_present(p);
        if (p->fd >= 0 && !no_delay && step < IR_SLIDE_FRAMES) {
            long long due = t0 + (long long)step * IR_SLIDE_MS * 1000LL / IR_SLIDE_FRAMES;
            long long rem = due - now_us();
            if (rem > 0)
                usleep((useconds_t)rem);
        }
    }
    long long dt = now_us() - t0;
    last_slide_frame_us = dt / IR_SLIDE_FRAMES;
    logline("conduit: slide %s %dpx %d frames in %lld us (%lld.%lld ms/frame)",
            push ? "push" : "pop", slide_w, IR_SLIDE_FRAMES, dt,
            last_slide_frame_us / 1000, (last_slide_frame_us % 1000) / 100);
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

/* ---- Capacitive wheel pad state for finger-only scrollbar ---- */
static struct iwp_src conduit_wheel_pad = { -1 };
static struct iwp_follow conduit_wheel_follow;
static int conduit_wheel_pad_on;
static int conduit_wheel_pad_live;
static long long conduit_wheel_pad_last_ms;
static long long conduit_wheel_activity_ms;
static long long conduit_wheel_key_ms;

static void conduit_wheel_bus_path(char *path, size_t len)
{
    const char *env = getenv("IRIDIUM_WHEEL_I2C");
    if (env && *env) {
        snprintf(path, len, "%s", env);
        return;
    }
    DIR *d = opendir("/sys/bus/i2c/devices");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] < '0' || de->d_name[0] > '9' || !strchr(de->d_name, '-'))
                continue;
            char f[256], name[64];
            snprintf(f, sizeof f, "/sys/bus/i2c/devices/%s/name", de->d_name);
            FILE *fp = fopen(f, "r");
            if (!fp) continue;
            if (fgets(name, sizeof name, fp) && !strncmp(name, "apt32f-wheel", 12)) {
                fclose(fp);
                snprintf(path, len, "/dev/i2c-%ld", strtol(de->d_name, NULL, 10));
                closedir(d);
                return;
            }
            fclose(fp);
        }
        closedir(d);
    }
    snprintf(path, len, "/dev/i2c-1");
}

static void conduit_wheel_start(void)
{
    const char *off = getenv("IRIDIUM_WHEEL_PADS");
    char path[64];
    if (conduit_wheel_pad_on)
        return;
    if (off && (!*off || !atoi(off)))
        return;
    conduit_wheel_bus_path(path, sizeof path);
    conduit_wheel_pad_on = iwp_open(&conduit_wheel_pad, path);
    if (!conduit_wheel_pad_on && !getenv("IRIDIUM_WHEEL_I2C"))
        conduit_wheel_pad_on = iwp_open(&conduit_wheel_pad, "/dev/i2c-0");
    conduit_wheel_pad_live = 0;
    iwp_prepare(&conduit_wheel_follow);
}

static void conduit_wheel_stop(void)
{
    if (conduit_wheel_pad_on) {
        iwp_close(&conduit_wheel_pad);
        conduit_wheel_pad_on = 0;
        conduit_wheel_pad_live = 0;
    }
    conduit_wheel_key_ms = 0;
    ir_wheel_finger_set(0);
}

static void conduit_wheel_poll(void)
{
    static long long next_ms, mode_ms;
    long long now = now_ms();
    if (conduit_wheel_pad_on && now >= next_ms) {
        int recent = now - conduit_wheel_activity_ms <= 3000;
        next_ms = now + (conduit_wheel_pad_live ? 4 : recent ? 16 : 250);
        int mask = iwp_mask(&conduit_wheel_pad);
        if (mask < 0) {
            conduit_wheel_pad_live = 0;
            next_ms = now + 500;
        } else if (mask > 0 || conduit_wheel_pad_live) {
            struct iwp_events ev;
            conduit_wheel_pad_live = 1;
            if (mask > 0) {
                conduit_wheel_pad_last_ms = now;
                ir_wheel_finger_set(1);
            } else {
                if (now - mode_ms >= 1000) {
                    mode_ms = now;
                    iwp_test_mode(&conduit_wheel_pad);
                }
                if (now - conduit_wheel_pad_last_ms > 250)
                    ir_wheel_finger_set(0);
            }
            if (iwp_read(&conduit_wheel_follow, iwp_position(mask), now, &ev)) {
                int steps = ev.rows;
                int key = steps > 0 ? KEY_DOWN : KEY_UP;
                if (steps < 0) steps = -steps;
                for (int s = 0; s < steps && key_q_count < 64; s++) {
                    click();
                    key_queue[(key_q_head + key_q_count) % 64] = key;
                    key_q_count++;
                }
            }
            return;
        }
    }
    /* Non-I2C fallback (host, y2-testkeys, or sleeping pad controller): show
     * the scrollbar briefly after wheel step keys and hide once idle. */
    if (!conduit_wheel_pad_live) {
        if (conduit_wheel_key_ms && now - conduit_wheel_key_ms < 600)
            ir_wheel_finger_set(1);
        else {
            conduit_wheel_key_ms = 0;
            ir_wheel_finger_set(0);
        }
    }
}

static int conduit_wheel_fraction_x256(void)
{
    if (!conduit_wheel_pad_live || !conduit_wheel_follow.touching)
        return 0;
    int full = IWP_ROW_POS * IWP_ROW_SCALE;
    if (full <= 0)
        return 0;
    int frac = (conduit_wheel_follow.acc * 256) / full;
    if (frac > 220) frac = 220;
    if (frac < -220) frac = -220;
    return frac;
}

/* Run one of the Linux menus (the radio menu's page) on the panel and come
 * back. The menu draws and reads the keys itself. Returns the page's exit
 * status (podium-radio wifi-setup: 0 connected, 1 set up later), or -1 when
 * it could not run or was stopped. */
static int run_radio_page(struct inputs *in, const char *page)
{
    int status = -1;
    conduit_wheel_stop();
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/podium-radio", "podium-radio", page, (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR && !stop_requested)
            ;
    inputs_drain(in);
    conduit_wheel_start();
    ir_pwr_host_enter();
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
    int finger_before = ir_wheel_finger_get();

    ir_pwr_host_tick();
    conduit_wheel_poll();
    if (key_q_count) {
        int key = key_queue[key_q_head];
        key_q_head = (key_q_head + 1) % 64;
        key_q_count--;
        if (ir_pwr_locked()) {
            if (key == KEY_ENTER)
                ir_pwr_host_activity();     /* Select wakes a locked page */
            return 0;
        }
        return ir_pwr_host_activity() ? 0 : key;    /* a dark page only lights up */
    }
    if (ir_wheel_finger_get() != finger_before) {
        if (!ir_pwr_locked())
            ir_pwr_host_activity();         /* a locked wheel does not wake */
        return 0;
    }
    if ((conduit_wheel_pad_live || ir_wheel_finger_get()) && timeout_ms > 50)
        timeout_ms = 50;
    for (int i = 0; i < in->count; i++) {
        fds[i].fd = in->fd[i];
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    if (poll(fds, (nfds_t)in->count, timeout_ms) < 0 && stop_requested)
        return -1;
    ir_pwr_host_tick();
    if (stop_requested)
        return -1;
    if (wake_next_mode)
        return -2;
    conduit_wheel_poll();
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
            conduit_wheel_activity_ms = now_ms();
            if (e->code == BTN_TOUCH) {
                conduit_wheel_key_ms = 0;
                ir_wheel_finger_set(e->value != 0);
                continue;
            }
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
            if (e->code == KEY_UP || e->code == KEY_DOWN || e->code == KEY_PAGEUP || e->code == KEY_PAGEDOWN) {
                if (conduit_wheel_pad_live && now_ms() - conduit_wheel_pad_last_ms < 250)
                    continue;
                conduit_wheel_key_ms = now_ms();
                ir_wheel_finger_set(1);
                take = 1;
            }
            else if (e->value == 1 && (key_released_state[e->code / 8] & (1u << (e->code % 8))))
                take = 1;
            else if (e->value == 1 && !strcmp(in->name[i], "y2-testkeys"))
                take = 1;                       /* a test keypad has no stuck keys */
            /* Only the press reported right after opening the device is
             * suspect; use monotonic time so NTP jumps after joining Wi-Fi
             * never lock up dialogs. */
            else if (e->value == 1 && now_ms() - in->opened_ms > 250)
                take = 1;
            if (!take)
                continue;
            /* Power is Hold in every Iridium screen. Dark, Power only wakes;
             * lit, it locks or unlocks. A locked page wakes on Select, as the
             * locked Classic does, and swallows every other key. */
            if (e->code == KEY_POWER) {
                if (e->value == 1) {
                    ir_pwr_host_power_press();
                    return 0;
                }
                continue;
            }
            if (ir_pwr_locked()) {
                if (e->code == KEY_ENTER && e->value == 1)
                    ir_pwr_host_activity();
                if (e->value == 1)
                    return 0;
                continue;
            }
            if (ir_pwr_host_activity())
                return 0;                       /* a dark page only lights up */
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
    ir_pwr_host_tick();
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
    struct ir_canvas c = ui_canvas();
    ir_sky_login(&c, rotate ? "New Password" : "Login", text);
    ui_present(p);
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

/* Enter a host menu: light the panel at the guest's stored brightness and
 * start the inherited idle timer. */
static void backlight_menu(void)
{
    ir_pwr_host_enter();
}

/* Wait for a key that leaves a page (anything but the wheel); -1 on stop. On a
 * question the wheel lights another choice, and the centre button returns the
 * key that the lit one stands for. */
static int page_wait(struct inputs *in)
{
    int last_pos = asked.sel << 8;
    for (;;) {
        int key = key_press(in, 50);
        int question = asked.n > 0 && asked.frame == ui_frames;
        int back = key == KEY_UP || key == KEY_PAGEUP, on = key == KEY_DOWN || key == KEY_PAGEDOWN;
        if (key < 0 || stop_requested)
            return -1;
        if (question && asked.n > 1 && (back || on || key == KEY_LEFT || key == KEY_RIGHT)) {
            int from = last_pos;
            int sel = ir_dialog_turn(asked.sel, asked.n, on || key == KEY_RIGHT);
            int to = sel << 8;
            if (sel != asked.sel || from != to) {
                asked.sel = sel;
                for (int step = 1; step <= 6; step++) {
                    int inv = 6 - step;
                    int pos = to + ((from - to) * inv * inv) / 36;
                    asked_draw_at(pos);
                    usleep(12000);
                }
                last_pos = to;
            }
            continue;
        }
        if (question && asked.n == 1) {
            /* One labelled choice: Select does that choice, Menu/Back goes
             * back. Mapping every key to ENTER answered the question under
             * a full-screen alert (owner 2026-12-23). */
            if (key == KEY_ENTER || key == KEY_BACK) {
                int ret = key == KEY_BACK ? KEY_BACK
                    : asked.choice[0].glyph == UG_BACK ? KEY_BACK : KEY_ENTER;
                return ret;
            }
            if (key == KEY_PLAYPAUSE || key == KEY_LEFT || key == KEY_RIGHT)
                continue;
        }
        if (key == 0) {
            if (question && asked.n > 1) {
                int target = (asked.sel << 8) - conduit_wheel_fraction_x256();
                if (target != last_pos) {
                    last_pos = target;
                    asked_draw_at(target);
                }
            }
            continue;
        }
        if (back || on)
            continue;
        if (question && key == KEY_ENTER) {
            int glyph = asked.choice[asked.sel].glyph;
            int ret = glyph == UG_BACK ? KEY_BACK : glyph == UG_PLAY ? KEY_PLAYPAUSE : KEY_ENTER;
            return ret;
        }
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
    conduit_wheel_stop();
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

/* Ask one question: Center does what `ok` says, Menu cancels. Returns 1 for
 * Center. */
static int confirm_page(struct panel *p, struct inputs *in, int symbol, const char *title,
                        const char *text, const char *ok)
{
    const struct ui_hint hints[] = {{UG_OK, ok}, {UG_BACK, "Cancel"}};
    inputs_drain(in);
    conduit_wheel_start();
    message_render_hints(p, symbol, title, text, hints, 2);
    return page_wait(in) == KEY_ENTER;
}

/* Idle cable: Charge or Sync. Menu/Back is Charge. The wheel moves between
 * the two choices and Select/OK confirms the lit one. Writes the answer
 * podium-usbd is waiting for. Does not take the USB port itself. */
static void usb_cable_ask(struct panel *p, struct inputs *in)
{
    int mtp = access(USB_MTP_FILE, F_OK) == 0;
    const struct ui_hint hints_sync[] = {{UG_BACK, "Charge"}, {UG_OK, "Sync"}};
    const struct ui_hint hints_connect[] = {{UG_BACK, "Charge"}, {UG_OK, "Connect"}};
    const struct ui_hint *hints = mtp ? hints_connect : hints_sync;
    int key;
    const char *ans = "charge";

    if (access(USB_CABLE_ASK, F_OK) != 0 || access(USB_CABLE_ANSWER, F_OK) == 0)
        return;
    inputs_drain(in);
    conduit_wheel_start();
    message_render_hints(p, IR_SYM_SYNC, "USB",
                         mtp ? "Charge only, or connect this iPod to the computer?"
                             : "Charge only, or sync this iPod with the computer?",
                         hints, 2);
    asked.sel = 0;                  /* Charge is lit first: a stray Select does not export the disk */
    asked_draw();
    key = page_wait(in);
    if (key == KEY_ENTER)
        ans = "sync";
    {
        FILE *f = fopen(USB_CABLE_ANSWER, "we");
        if (f) {
            fprintf(f, "%s\n", ans);
            fclose(f);
        }
    }
    logline("conduit: USB cable answered %s", ans);
}

/* Tell the owner how something ended and wait for a key. */
static void result_page(struct panel *p, struct inputs *in, int ok, const char *title, const char *text)
{
    inputs_drain(in);
    conduit_wheel_start();
    message_render(p, ok ? IR_SYM_DONE : IR_SYM_ALERT, title, text);
    page_wait(in);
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
    if (run_radio_page(in, "wifi-setup") != 0) {
        inputs_drain(in);
        return iridium_online();
    }
    for (int i = 0; i < 20 && !stop_requested; i++) {
        char out[256] = "", *ip;
        if (run_capture("/usr/bin/podium-radio-ctl wifi-state 2>/dev/null", out, sizeof out) == 0 &&
            (ip = strrchr(out, '\t')) && ip[1] && ip[1] != '\n') {
            inputs_drain(in);
            return 1;
        }
        if (i == 0)
            busy_render(p, "Wi-Fi", "Connecting", NULL);
        usleep(500000);
    }
    inputs_drain(in);
    return iridium_online();
}

/* Every download passes here first. Online returns 1 at once. Offline says why
 * Wi-Fi is needed, opens the network list with the radio already on, and
 * returns 1 once connected; 0 when the owner cancels. what completes "to". */
static int prompt_wifi_for_download(struct panel *p, struct inputs *in, const char *what)
{
    if (iridium_online())
        return 1;
    char text[200];
    snprintf(text, sizeof text, "Connect to Wi-Fi\n\nYou need it to %s.", what);
    while (confirm_page(p, in, IR_SYM_WIFI, "Wi-Fi", text, "Choose a Network")) {
        if (wifi_setup(p, in))
            return 1;
        snprintf(text, sizeof text, "Not connected yet\n\nYou need Wi-Fi to %s.", what);
    }
    return 0;
}

/* The last line of a tool's output is its answer. The tools prefix a failure
 * with their own name or "error:" for the log; the owner reads the sentence. */
static const char *last_line(const char *s)
{
    const char *last = s;
    for (const char *c = s; *c; c++)
        if (*c == '\n' && c[1])
            last = c + 1;
    if (!strncmp(last, "iridium-", 8) || !strncmp(last, "podium-", 7)) {
        const char *colon = strstr(last, ": ");
        if (colon && !memchr(last, ' ', (size_t)(colon - last)))
            last = colon + 2;
    }
    if (!strncmp(last, "error: ", 7))
        last += 7;
    else if (!strncmp(last, "error\t", 6)) {
        /* A field after the sentence is for programs ("offline"). */
        static char said[256];
        last += 6;
        snprintf(said, sizeof said, "%.*s", (int)strcspn(last, "\t\n"), last);
        return said;
    }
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

/* Run a command and show how far it is (struct ir_progress). Its other output
 * is kept in out (the tail), as run_capture does. Returns the exit status. */
static int run_progress(struct panel *p, const char *title, const char *cmd, char *out, size_t len)
{
    struct ir_progress g = { .pct = -1, .doing = "Getting Ready" };
    struct ir_canvas c = ui_canvas();
    char buf[1024];
    size_t outn = 0, blen = 0;
    conduit_wheel_stop();
    FILE *f = popen(cmd, "r");
    out[0] = 0;
    if (!f)
        return -1;
    int fd = fileno(f);
    long long drawn = 0;
    for (;;) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        char chunk[512];
        if (now_ms() - drawn >= 120) {          /* the arrows turn eight times a second */
            drawn = now_ms();
            ir_progress_draw(&c, title, &g, drawn);
            ir_pwr_host_activity();             /* as in busy_render() */
            ui_present(p);
        }
        int pr = poll(&pfd, 1, 120);
        if (pr < 0 && errno != EINTR)
            break;
        if (pr <= 0)
            continue;
        ssize_t r = read(fd, chunk, sizeof chunk);
        if (r <= 0)
            break;
        for (ssize_t i = 0; i < r; i++) {
            if (chunk[i] == '\n') {
                buf[blen] = 0;
                if (blen && !ir_progress_line(&g, buf, now_ms())) {
                    tail_add(out, len, &outn, buf, blen);
                    tail_add(out, len, &outn, "\n", 1);
                }
                blen = 0;
            } else if (chunk[i] != '\r' && blen + 1 < sizeof buf) {
                buf[blen++] = chunk[i];
            }
        }
    }
    buf[blen] = 0;
    if (blen && !ir_progress_line(&g, buf, now_ms()))
        tail_add(out, len, &outn, buf, blen);
    while (outn && (out[outn - 1] == '\n' || out[outn - 1] == ' '))
        out[--outn] = 0;
    int st = pclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Boot-logo frames while a synchronous check runs. The white Tiger throbber
 * turns for the first 5 s; a step still running then shows its caption for
 * 1.6 s and goes back to the throbber, so long waits stay alive but quiet. */
#define BOOT_STEP_CAPTION_MS 5000
#define BOOT_STEP_CAPTION_SHOW_MS 1600
static void boot_step_frame(int apple, const char *caption, long long elapsed, int *caption_done)
{
    struct ir_canvas c = { ui.back, ui.w, ui.h };
    if (elapsed >= BOOT_STEP_CAPTION_MS + BOOT_STEP_CAPTION_SHOW_MS)
        *caption_done = 1;
    if (caption && caption[0] && elapsed >= BOOT_STEP_CAPTION_MS && !*caption_done) {
        ir_boot_brand(ui.back, apple);
        ir_text_centred(&c, &UI_HEAD, ui.w / 2, IR_BOOT_SPIN_CY - 7, caption, 0xFFFFFFu, ui.w - 24);
    } else {
        ir_boot_screen_loading_brand(ui.back, apple, (int)(elapsed / 110));
    }
}

static int run_boot_step(struct panel *p, int apple, const char *caption, const char *cmd,
                         char *out, size_t len)
{
    if (!p || p->fd < 0 || ui_open(p) != 0) {
        if (out && len)
            return run_capture(cmd, out, len);
        int rc = system(cmd);
        return rc < 0 ? -1 : WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
    }
    char buf[512];
    size_t outn = 0;
    if (out && len)
        out[0] = 0;
    FILE *f = popen(cmd, "r");
    if (!f)
        return -1;
    int fd = fileno(f), caption_done = 0;
    long long start = now_ms(), drawn = -1;
    for (;;) {
        long long t = now_ms();
        if (drawn < 0 || t - drawn >= 110) {
            drawn = t;
            boot_step_frame(apple, caption, t - start, &caption_done);
            ui_present(p);
        }
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int pr = poll(&pfd, 1, 110);
        if (pr < 0 && errno != EINTR)
            break;
        if (pr <= 0)
            continue;
        ssize_t r = read(fd, buf, sizeof buf - 1);
        if (r <= 0)
            break;
        if (out && len) {
            buf[r] = 0;
            tail_add(out, len, &outn, buf, (size_t)r);
        }
    }
    if (out && len)
        while (outn && (out[outn - 1] == '\n' || out[outn - 1] == ' '))
            out[--outn] = 0;
    int st = pclose(f);
    ir_boot_screen_loading_brand(ui.back, apple, (int)((now_ms() - start) / 110));
    ui_present(p);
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

/* Type a line of text with the wheel (iridium-entry.h has the buttons). secret:
 * show stars instead of the text. hint: one line of small print while nothing is
 * typed, may be NULL. initial: the text to start with; NULL for none.
 * Returns 1 when accepted (out holds the text), 0 when cancelled, -1 on stop. */
static int text_entry_ex(struct panel *p, struct inputs *in, const char *title, const char *hint,
                         char *out, size_t len, int secret, const char *initial)
{
    struct ir_entry e;

    if (initial && initial != out)
        snprintf(out, len, "%s", initial);
    else if (!initial)
        out[0] = 0;
    ir_entry_open(&e, out, len, ir_charset_start_set(title));
    for (;;) {
        struct ir_canvas c = ui_canvas();
        long long now = now_ms();
        ir_entry_screen(&c, title, title, hint, &e, secret, strncmp(title, "Search", 6) == 0, now);
        ui_present(p);

        int key = key_press(in, IR_ENTRY_WAIT(now));
        if (key < 0)
            return -1;
        if (key == KEY_BACK)
            return 0;                   /* keep typed text for the caller */
        if (key ? ir_entry_key(&e, key, now_ms()) : ir_entry_held(&e, in->fd, in->count, now_ms()))
            return 1;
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
            busy_render(p, title, "Working", "Keep your Y2 turned on.");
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

/* Draw one page of the package browser: installed packages say so, the rest
 * show their version. */
static void pkg_list_render(struct panel *p, const struct pkg_entry *list, const int *hits,
                            int n, int sel, const char *title)
{
    struct ir_canvas c = ui_canvas();
    int first = ui_list_first(title, sel, n);
    ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
    ui_title_bar(title);
    for (int i = first; i < n && i < first + IR_LIST_ROWS; i++) {
        const struct pkg_entry *e = &list[hits[i]];
        ir_list_row(&c, i - first, ui.w, e->name, e->installed ? "Installed" : e->version,
                    i == sel ? IR_ROW_SELECTED : 0);
    }
    ir_list_scrollbar(&c, ui.w, first, n);
    ui_present(p);
}

static int pkg_confirm(struct panel *p, struct inputs *in, const char *title, const char *text)
{
    return confirm_page(p, in, IR_SYM_SYNC, title, text, "Continue");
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
    result_page(p, in, status == 0, title, text);
}

/* Install or upgrade one package, after the owner confirms it. */
static void pkg_install_page(struct panel *p, struct inputs *in, const struct pkg_entry *e)
{
    char title[64], text[420];
    const char *installed = pkg_installed_version(e->name);
    char *out = NULL;
    char *argv[] = { "apk", "add", "--no-cache", (char *)e->name, NULL };

    if (package_free_mb() < 12) {
        message_render(p, IR_SYM_ALERT, "Packages",
                       "There is not enough free space in desktop storage for another package. "
                       "Remove some packages or free card space first.");
        page_wait(in);
        return;
    }
    snprintf(title, sizeof(title), "Install %.40s", e->name);
    if (installed)
        snprintf(text, sizeof(text),
                 "%s is installed (%s). APK will reinstall it or upgrade it with the repository version"
                 " (%s).",
                 e->name, installed, e->version);
    else
        snprintf(text, sizeof(text),
                 "Install %s %s? It will be stored in desktop storage (MicroSD overlay when available).",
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
        message_render(p, IR_SYM_ALERT, title, text);
        page_wait(in);
        return 0;
    }
    snprintf(text, sizeof(text),
             "Uninstall %s (%s)? Unused dependencies installed for it may also be removed.",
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
        const char *labels[2] = { "Update or Reinstall", "Remove" };
        const char *values[2] = { installed, "" };
        ui_fill(0, 0, ui.w, ui.h, UI_GROUND);
        ui_title_bar(e->name);
        struct ir_canvas c = ui_canvas();
        for (int i = 0; i < 2; i++)
            ir_list_row(&c, i, ui.w, labels[i], values[i],
                        (i == sel ? IR_ROW_SELECTED : 0) | (i == 1 && core ? IR_ROW_DIMMED : 0));
        if (core)
            ui_text(&UI_SMALL, IR_LIST_INSET, ir_row_base(2), "Iridium needs this package.",
                    UI_INK_SOFT, ui.w - 2 * IR_LIST_INSET);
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
                message_render(p, IR_SYM_ALERT, e->name,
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
        message_render(p, IR_SYM_ALERT, "Packages", pkg_error[0] ? pkg_error : "APK did not return a package list.");
        page_wait(in);
        return;
    } else {
        list = pkg_available;
        n = pkg_available_n;
    }
    if (n == 0) {
        message_render(p, IR_SYM_INFO, installed_only ? "Installed packages" : "Packages",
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
        message_render(p, IR_SYM_ALERT, "Packages", "No package matches that search. Try a shorter name.");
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
        message_render(p, IR_SYM_ALERT, "Packages", "The desktop's Alpine package keeper is not installed.");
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
            message_render(p, IR_SYM_ALERT, "Upgrade packages",
                           "There is not enough free space to upgrade safely. Free some space first.");
            page_wait(in);
            return;
        }
        if (!pkg_confirm(p, in, "Upgrade packages",
                         "Upgrade all installed Alpine packages? This needs Wi-Fi and can take "
                         "a few minutes."))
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
        message_render(p, IR_SYM_ALERT, "Desktop", "The desktop has no accounts. Reinstall Iridium's desktop.");
        return page_wait(in) < 0 ? -1 : 0;
    }
    if (n > 1) {
        struct menu m = {0};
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
    /* The desktop image keeps a changed password across a /data reset, and
     * changing it inside the desktop never writes the old marker. */
    char chk[128];
    snprintf(chk, sizeof(chk), DESKTOP_TOOL " check %.31s", users[pick]);
    const char *hint = run_with_input(chk, "iridium") == 0
                     ? "First time: the password is iridium. Change it in Settings." : NULL;
    for (;;) {
        int got = text_entry(p, in, title, hint, pw, sizeof(pw), 1);
        if (got <= 0)
            return got;
        char cmd[128];
        snprintf(cmd, sizeof(cmd), DESKTOP_TOOL " check %.31s", users[pick]);
        busy_render(p, "Desktop", "Checking", NULL);
        int ok = run_with_input(cmd, pw) == 0;
        memset(pw, 0, sizeof(pw));
        if (ok) {
            snprintf(user, len, "%.31s", users[pick]);
            return 1;
        }
        logline("conduit: desktop login for %s refused", users[pick]);
        message_render(p, IR_SYM_ALERT, "Desktop", "That password is not right. Try again, or press {BACK} to go back.");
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
        message_render(p, IR_SYM_ALERT, "Desktop password", "The two passwords were different. Nothing was changed.");
    } else {
        snprintf(cmd, sizeof(cmd), DESKTOP_TOOL " passwd %s", user);
        if (run_with_input(cmd, pw) == 0) {
            flag_set(IRIDIUM_STATE "/desktop-password-set", 1);
            message_render(p, IR_SYM_DONE, "Desktop password", "Changed. Use it next time you start the desktop.");
        } else {
            message_render(p, IR_SYM_ALERT, "Desktop password", "The password could not be changed. See /data/podium/logs/desktop.log.");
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
    message_render(p, IR_SYM_INFO, "VNC password", text);
    page_wait(in);
}

/* The value of a "key": "value" member of a small JSON file, or "". */
static const char *json_value(const char *path, const char *key, char *out, size_t size)
{
    char text[4096], want[48];
    out[0] = 0;
    FILE *f = fopen(path, "re");
    if (!f)
        return out;
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    snprintf(want, sizeof want, "\"%s\"", key);
    char *p = strstr(text, want);
    p = p ? strchr(p + strlen(want), ':') : NULL;
    if (p && p[1 + strspn(p + 1, " \t\r\n")] == '"') {
        p = strchr(p, '"') + 1;
        snprintf(out, size, "%.*s", (int)strcspn(p, "\""), p);
    }
    return out;
}

/* Settings > About credits: the built-in list (licenses/donors.csv in the
 * image, generated into credits_data.h) with donors, projects we support and
 * attributions. When online, refresh /data/podium/donors.csv in the
 * background from https://innioasis.app/donors.csv; the next open uses it. */
#define CREDITS_CACHE "/data/podium/donors.csv"
#define CREDITS_BUILTIN "/usr/share/podium/licenses/donors.csv"
static char credits_lines[420][IR_LINE_MAX];
static int credits_line_count;

static void credits_refresh_async(void)
{
    static int tried;
    if (tried || !iridium_online())
        return;
    tried = 1;
    pid_t pid = fork();
    if (pid < 0)
        return;
    if (pid == 0) {
        pid_t g = fork();
        if (g == 0) {
            execl("/bin/sh", "sh", "-c",
                  "curl -fsSL --max-time 20 -o /data/podium/donors.csv.new "
                  "https://innioasis.app/donors.csv && "
                  "grep -q '^Name,' /data/podium/donors.csv.new && "
                  "mv /data/podium/donors.csv.new /data/podium/donors.csv || "
                  "rm -f /data/podium/donors.csv.new", (char *)NULL);
            _exit(127);
        }
        _exit(g < 0);
    }
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
}

static int credits_csv_field(char **pp, char *out, size_t cap)
{
    char *p = *pp;
    size_t k = 0;
    if (*p == '"') {
        p++;
        while (*p && *p != '\r' && *p != '\n') {
            if (*p == '"') {
                if (p[1] == '"') {
                    if (k + 1 < cap)
                        out[k++] = '"';
                    p += 2;
                    continue;
                }
                p++;
                break;
            }
            if (k + 1 < cap)
                out[k++] = *p;
            p++;
        }
    } else {
        while (*p && *p != ',' && *p != '\r' && *p != '\n') {
            if (k + 1 < cap)
                out[k++] = *p;
            p++;
        }
    }
    out[k] = 0;
    if (*p == ',')
        p++;
    *pp = p;
    return 1;
}

static int credits_folded_eq(const char *a, const char *b)
{
    return strcasecmp(a, b) == 0;
}

static int credits_anonymous(const char *name)
{
    return credits_folded_eq(name, "Supporter") ||
           credits_folded_eq(name, "Anonymous") ||
           credits_folded_eq(name, "Anon") ||
           credits_folded_eq(name, "Someone");
}

static int credits_self(const char *name)
{
    return credits_folded_eq(name, "Innioasis") ||
           credits_folded_eq(name, "Y1") ||
           strncasecmp(name, "innioasis", 9) == 0;
}

static int credits_date_key(const char *d)
{
    int day = 0, month = 0, year = 0;
    if (sscanf(d, "%d/%d/%d", &day, &month, &year) != 3)
        return 0;
    if (year < 100)
        year += 2000;
    return year * 10000 + month * 100 + day;
}

struct credits_row {
    char name[48];
    int date;
};

static int credits_row_newer(const void *a, const void *b)
{
    const struct credits_row *ra = a, *rb = b;
    return rb->date - ra->date;
}

/* Donor rows, newest first, deduped by name. Anonymous names keep every row.
 * Outbound donations and our own names are never listed as donors. */
static int credits_read_csv(const char *path, char names[][48], int cap)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char line[512];
    struct credits_row rows[220];
    int n = 0, first = 1, saw_header = 0;
    while (n < 220 && fgets(line, sizeof line, f)) {
        char *p = line;
        if (first && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF)
            p += 3;
        first = 0;
        if (p[0] == '\r' || p[0] == '\n' || p[0] == 0)
            continue;
        char name[48] = "", amount[24] = "", date[16] = "";
        credits_csv_field(&p, name, sizeof name);
        credits_csv_field(&p, amount, sizeof amount);
        credits_csv_field(&p, date, sizeof date);
        if (!name[0])
            continue;
        if (!saw_header) {
            if (strcmp(name, "Name")) {
                fclose(f);
                return 0;
            }
            saw_header = 1;
            continue;
        }
        if (!strcmp(name, "Name"))
            continue;
        if (amount[0] == '-')
            continue;
        if (credits_self(name))
            continue;
        snprintf(rows[n].name, sizeof rows[n].name, "%s", name);
        rows[n].date = credits_date_key(date);
        n++;
    }
    fclose(f);
    qsort(rows, (size_t)n, sizeof rows[0], credits_row_newer);
    int out = 0;
    for (int i = 0; i < n && out < cap; i++) {
        if (!credits_anonymous(rows[i].name)) {
            int dup = 0;
            for (int j = 0; j < out; j++) {
                if (credits_folded_eq(names[j], rows[i].name)) {
                    dup = 1;
                    break;
                }
            }
            if (dup)
                continue;
        }
        snprintf(names[out], 48, "%s", rows[i].name);
        out++;
    }
    return out;
}

static void credits_add_line(const struct ui_font *f, int width, const char *text)
{
    if (!text || !text[0]) {
        if (credits_line_count < 420)
            credits_lines[credits_line_count++][0] = 0;
        return;
    }
    char wrapped[8][IR_LINE_MAX];
    int n = ir_wrap(f, text, text + strlen(text), width, wrapped, 8);
    if (n > 8)
        n = 8;
    for (int i = 0; i < n && credits_line_count < 420; i++) {
        size_t len = strlen(wrapped[i]);
        if (len >= IR_LINE_MAX)
            len = IR_LINE_MAX - 1;
        memcpy(credits_lines[credits_line_count], wrapped[i], len);
        credits_lines[credits_line_count][len] = 0;
        credits_line_count++;
    }
}

static void credits_build(const struct ir_canvas *c)
{
    static char donor_names[220][48];
    credits_line_count = 0;
    int width = c->w - 16;
    for (int i = 0; i < CREDITS_STATIC_COUNT; i++)
        credits_add_line(&UI_SMALL, width, CREDITS_STATIC[i]);
    credits_add_line(&UI_SMALL, width, "");
    credits_add_line(&UI_SMALL, width, "Open source projects we have donated to:");
    char joined[512] = "";
    for (int i = 0; i < CREDITS_PROJECTS_COUNT; i++) {
        if (joined[0])
            strncat(joined, ", ", sizeof joined - strlen(joined) - 1);
        strncat(joined, CREDITS_PROJECTS[i], sizeof joined - strlen(joined) - 1);
    }
    credits_add_line(&UI_SMALL, width, joined);
    credits_add_line(&UI_SMALL, width, "");
    int n = credits_read_csv(CREDITS_CACHE, donor_names, 220);
    if (!n)
        n = credits_read_csv(CREDITS_BUILTIN, donor_names, 220);
    if (n) {
        char hdr[40];
        snprintf(hdr, sizeof hdr, "Donors (%d)", n);
        credits_add_line(&UI_SMALL, width, hdr);
        for (int i = 0; i < n; i++)
            credits_add_line(&UI_SMALL, width, donor_names[i]);
    } else {
        char hdr[40];
        snprintf(hdr, sizeof hdr, "Donors (%d)", CREDITS_DONOR_COUNT);
        credits_add_line(&UI_SMALL, width, hdr);
        for (int i = 0; i < CREDITS_DONOR_COUNT; i++)
            credits_add_line(&UI_SMALL, width, CREDITS_DONORS[i]);
    }
}

/* Settings > About, in the look of the iPod's own About: the wheel turns the
 * pages (storage, versions, how to update Iridium, credits), Menu leaves. */
enum { ABOUT_STORAGE, ABOUT_VERSIONS, ABOUT_UPDATE, ABOUT_CREDITS, ABOUT_PAGES };
static void about_page(struct panel *p, struct inputs *in, int page)
{
    char used[32] = "", free_text[32] = "", iridium[32], reprise[32], linux_ver[64], ip[96], out[256] = "";
    long card = 0, lin = 0, lin_used = 0, vp = 0, vp_used = 0;
    const char *title = vpod_name_cache[0] ? vpod_name_cache : "iPod";
    if (run_capture(SPLIT_TOOL " status 2>/dev/null", out, sizeof out) != 0 ||
        sscanf(out, "card %ld linux %ld %ld vpod %ld %ld", &card, &lin, &lin_used, &vp, &vp_used) != 5 ||
        vp <= 0 || vp_used < 0)
        vp = 0;
    if (vp) {
        snprintf(used, sizeof used, "%.1f GB Used", vp_used / 1024.0);
        snprintf(free_text, sizeof free_text, "%.1f GB Free", (vp - vp_used) / 1024.0);
    }
    if (page == ABOUT_CREDITS)
        credits_refresh_async();
    json_value("/etc/y2linux/versions.json", "release_version", iridium, sizeof iridium);
    json_value("/data/podium/guest/classic/release/classic-manifest.json", "version", reprise, sizeof reprise);
    run_capture("uname -r", linux_ver, sizeof linux_ver);
    linux_ver[strcspn(linux_ver, "-")] = 0;
    run_capture("ip -4 -o addr show wlan0 2>/dev/null | awk '{sub(\"/.*\", \"\", $4); print $4; exit}'", ip, sizeof ip);
    /* Iridium's own revision is what its owner can compare with a download. */
    char *rev = strstr(iridium, "-iridium.");
    const char *label[6], *value[6];
    int n = 0;
    label[n] = "Iridium", value[n++] = rev ? rev + 9 : iridium[0] ? iridium : "Unknown";
    if (package_has_reprise() && reprise[0])
        label[n] = "RepriseOS", value[n++] = reprise;
    label[n] = "Linux", value[n++] = linux_ver[0] ? linux_ver : "Unknown";
    label[n] = "Wi-Fi", value[n++] = ip[0] ? ip : "Not Connected";
    static const char *const update[] = {
        "Connect your Y2 to a computer and use",
        "Innioasis Updater to install the latest",
        "Iridium. Your music, name and settings",
        "stay on your microSD card.",
    };
    static int credits_scroll;
    int credits_shown = 0;
    for (;;) {
        struct ir_canvas c = ui_canvas();
        if (page == ABOUT_STORAGE) {
            if (vp)
                ir_sky_capacity(&c, title, used, free_text, (int)(vp_used * 100 / vp));
            else
                ir_sky_facts(&c, title, (const char *const[]){"Storage"}, (const char *const[]){"No Card"}, 1);
        } else if (page == ABOUT_VERSIONS) {
            ir_sky_facts(&c, title, label, value, n);
        } else if (page == ABOUT_UPDATE) {
            ir_sky_page(&c, title);
            ir_text_centred(&c, &UI_HEAD, ui.w / 2, 62, "Updating Iridium", 0xFFFFFFu, ui.w - 24);
            for (int i = 0; i < 4; i++)
                ir_text_centred(&c, &UI_SMALL, ui.w / 2, 92 + i * 19, update[i], 0xF0F0F0u, ui.w - 16);
        } else {
            if (!credits_shown++) {
                credits_build(&c);
                if (credits_scroll > credits_line_count - 7)
                    credits_scroll = credits_line_count > 7 ? credits_line_count - 7 : 0;
            }
            if (credits_scroll < 0)
                credits_scroll = 0;
            ir_sky_page(&c, title);
            ir_text_centred(&c, &UI_HEAD, ui.w / 2, 52, "Credits", 0xFFFFFFu, ui.w - 24);
            for (int i = 0; i < 7 && credits_scroll + i < credits_line_count; i++)
                ir_text_centred(&c, &UI_SMALL, ui.w / 2, 78 + i * 19, credits_lines[credits_scroll + i],
                                i == 0 && credits_scroll == 0 ? 0xFFFFFFu : 0xF0F0F0u, ui.w - 16);
        }
        ir_sky_dots(&c, page, ABOUT_PAGES);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0 || key == KEY_BACK)
            return;
        if (page == ABOUT_CREDITS && key == KEY_UP) {
            if (credits_scroll > 0)
                credits_scroll--;
        } else if (page == ABOUT_CREDITS && key == KEY_DOWN) {
            if (credits_scroll + 7 < credits_line_count)
                credits_scroll++;
        } else if (page == ABOUT_CREDITS && key == KEY_PAGEUP) {
            credits_scroll = credits_scroll > 7 ? credits_scroll - 7 : 0;
        } else if (page == ABOUT_CREDITS && key == KEY_PAGEDOWN) {
            if (credits_scroll + 7 < credits_line_count)
                credits_scroll = credits_scroll + 7 < credits_line_count - 7 ? credits_scroll + 7
                                                                             : credits_line_count - 7;
        } else if (key == KEY_UP || key == KEY_PAGEUP)
            page = page > 0 ? page - 1 : 0;
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
            page = page < ABOUT_PAGES - 1 ? page + 1 : page;
        else if (key == KEY_ENTER) {
            credits_scroll = 0;
            page = (page + 1) % ABOUT_PAGES;
        }
    }
}

/* Read the inserted microSD card's CID for Screen Lock mirror reconciliation. */
static void conduit_card_cid(char *cid, size_t sz)
{
    char sd[32], path[160];
    cid[0] = 0;
    const char *env_cid = getenv("IRIDIUM_LOCK_CID");
    if (env_cid && env_cid[0]) {
        snprintf(cid, sz, "%s", env_cid);
        return;
    }
    const char *dev = sd_block_name(sd, sizeof sd);
    if (!dev)
        return;
    snprintf(path, sizeof path, "/sys/block/%s/device/cid", dev);
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    if (!fgets(cid, (int)sz, f))
        cid[0] = 0;
    fclose(f);
    cid[strcspn(cid, "\r\n")] = 0;
}

/* Native 4-digit Screen Lock tumbler prompt. Returns 1 on match, 0 when
 * cancelled (only if allow_cancel != 0), or -1 on stop/wake. */
static int screen_lock_prompt(struct panel *p, struct inputs *in, const char *title,
                              const char *prompt, int allow_cancel,
                              const struct ir_lock_state *st)
{
    char digits[5] = "0000";
    int slot = 0;
    const char *msg = (prompt && prompt[0]) ? prompt : "Enter Combination";
    const char *sub = NULL;

    for (;;) {
        struct ir_canvas c = ui_canvas();
        ir_sky_lock(&c, title, digits, slot, msg, sub);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0 || stop_requested)
            return -1;
        if (key == 0)
            continue;
        if (key == KEY_DOWN || key == KEY_PAGEDOWN) {
            digits[slot] = (char)('0' + (digits[slot] - '0' + 1) % 10);
        } else if (key == KEY_UP || key == KEY_PAGEUP) {
            digits[slot] = (char)('0' + (digits[slot] - '0' + 9) % 10);
        } else if (key == KEY_BACK) {
            if (slot > 0)
                slot--;
            else if (allow_cancel)
                return 0;
        } else if (key == KEY_ENTER) {
            if (slot < 3) {
                slot++;
            } else if (strcmp(digits, st->code) == 0) {
                return 1;
            } else {
                msg = "Incorrect Combination";
                sub = "Forgotten code? Reinstall Iridium.";
                strcpy(digits, "0000");
                slot = 0;
            }
        }
    }
}

/* Enforce Screen Lock when the package carries an OSOS-like firmware and a
 * combination is set. startup_menu=1 asks only while _locked; startup_menu=0
 * (reset, format, card erase) asks whenever any combination is set. */
static int screen_lock_require(struct panel *p, struct inputs *in, int startup_menu,
                               const char *title)
{
    if (!package_has_osos())
        return 1;
    struct ir_lock_state st;
    char cid[64];
    conduit_card_cid(cid, sizeof cid);
    ir_lock_sync_and_load(&st, cid);
    if (!st.has_code)
        return 1;
    if (startup_menu && !st.locked)
        return 1;
    int rc = screen_lock_prompt(p, in, title, "Enter Combination", !startup_menu, &st);
    if (rc == 1 && startup_menu)
        ir_lock_unlock_persist(&st);
    return rc;
}

/* Erase the vPod drive for a Mac (HFS+) or for Windows and Linux (FAT32) after
 * a clear yes. The tool also writes the empty iPod folders and database, so
 * the iPod and the computer both know the drive. Nothing else on the card or
 * in the Y2 is touched, and no restart is needed. */
static void wait_bg_emulator(struct panel *p);

static void format_page(struct panel *p, struct inputs *in, int mac)
{
    const char *title = mac ? "Erase as HFS+" : "Erase";
    char out[512] = "";
    if (screen_lock_require(p, in, 0, title) != 1)
        return;
    if (!confirm_page(p, in, IR_SYM_ALERT, title,
                      mac ? "Erase this iPod as HFS+?\n\n"
                            "Experimental Mac-only format. All its music and settings are erased. You can't undo this."
                          : "Erase this iPod?\n\n"
                            "All its music and settings are erased. You can't undo this. "
                            "It uses FAT32, which works with Windows, Linux and Mac.", "Erase"))
        return;
    wait_bg_emulator(p);
    busy_render(p, title, "Erasing", "Keep your Y2 turned on.");
    int rc = run_capture(mac ? "/usr/bin/iridium-format-vpod --mac --yes 2>&1"
                             : "/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out));
    if (rc == 0) {
        ir_lock_clear_after_erase();
        profile_forget_guest();
        if (package_has_reprise() && access("/usr/bin/iridium-reprise-sync", X_OK) == 0) {
            busy_render(p, title, "Installing RepriseOS", "Keep your Y2 turned on.");
            rc = run_capture("/usr/bin/iridium-reprise-sync apply 2>&1", out, sizeof(out));
        }
    }
    logline("conduit: format %s: rc %d %s", mac ? "mac" : "windows", rc, out[0] ? last_line(out) : "");
    result_page(p, in, rc == 0, title, rc == 0 ? "Your iPod is ready."
                                               : (out[0] ? last_line(out) : "The iPod wasn't erased. Try again."));
}

/* Settings > Rebuild music library: ask the library service for one fresh
 * scan and database build. The service owns the writer lock and refuses while
 * a guest is running; the page only reports that one-line answer so a user
 * never has to learn a shell command for a routine repair. */
static void library_page(struct panel *p, struct inputs *in)
{
    char out[512] = "";
    wait_bg_emulator(p);
    busy_render(p, "Music Library", "Updating Library", NULL);
    int rc = run_capture("/usr/bin/iridium-library sync 2>&1", out, sizeof(out));
    if (rc == 0)
        message_render(p, IR_SYM_DONE, "Music library", out[0] ? last_line(out)
            : "Your music library is ready.");
    else
        message_render(p, IR_SYM_ALERT, "Music library", out[0] ? last_line(out)
            : "The library wasn't rebuilt. Try again.");
    page_wait(in);
}

/* Home > Update <Rockbox build>: download and install the latest build of
 * system i (iridium-rbupdate). Music and settings stay. */
static void rb_update_page(struct panel *p, struct inputs *in, int i)
{
    const char *fork = i >= 0 && i < N_SYSTEMS ? rockbox_fork(i) : NULL;
    char title[48], text[160], out[512] = "", cmd[128];
    if (!fork)
        return;
    snprintf(title, sizeof title, "Update %s", system_name(i));
    snprintf(text, sizeof text, "Install the latest %s?\n\nYour music and settings stay on your iPod.",
             system_name(i));
    if (!confirm_page(p, in, IR_SYM_SYNC, title, text, "Install"))
        return;
    snprintf(text, sizeof text, "download %s", system_name(i));
    if (!prompt_wifi_for_download(p, in, text)) {
        snprintf(text, sizeof text, "Using the %s already on this Y2.", system_name(i));
        result_page(p, in, 1, title, text);
        return;
    }
    snprintf(cmd, sizeof cmd, "/usr/bin/iridium-rbupdate %s 2>&1", fork);
    int rc = run_progress(p, title, cmd, out, sizeof(out));
    snprintf(text, sizeof text, "%s is up to date.", system_name(i));
    result_page(p, in, rc == 0, title, rc == 0 ? text : (out[0] ? last_line(out) : "The update didn't finish. Try again."));
    profile_save_guest();
}

/* Home > Update RepriseOS: download the latest release from RepriseOS, build
 * its OS body on the player and install it with its extensions. A player that
 * cannot go online can put back the version its package came with. */
static void reprise_update_page(struct panel *p, struct inputs *in)
{
    static const struct ui_hint offline[] = {{UG_OK, "Choose a Network"}, {UG_BACK, "Use Included"}};
    const char *title = "Update RepriseOS";
    char out[512] = "";
    int online = reprise_online_update();
    if (online && !iridium_online()) {
        if (reprise_sync_tool()) {
            message_render_hints(p, IR_SYM_WIFI, title,
                                 "Connect to Wi-Fi\n\nYou need it to download the latest RepriseOS. "
                                 "Or reinstall the version that came with your Y2.", offline, 2);
            int key = page_wait(in);
            if (key < 0)
                return;
            online = key == KEY_ENTER && wifi_setup(p, in);
        } else if (!prompt_wifi_for_download(p, in, "download RepriseOS")) {
            return;
        }
    }
    if (!confirm_page(p, in, IR_SYM_SYNC, title,
                      online ? "Install the latest RepriseOS?\n\nYour music and settings stay on your iPod."
                             : "Reinstall the RepriseOS that came with your Y2?\n\n"
                               "Your music and settings stay on your iPod.", "Install"))
        return;
    int rc = run_progress(p, title, online ? reprise_update_cmd()
                                           : "/usr/bin/iridium-reprise-sync apply 2>&1", out, sizeof(out));
    if (rc == 0) {
        busy_render(p, title, "Saving Settings", NULL);
        profile_save_guest();
    }
    result_page(p, in, rc == 0, title, rc == 0 ? "RepriseOS is installed."
                                               : (out[0] ? last_line(out) : "The update didn't finish. Try again."));
}

/* vPod Setup > Erase and reinstall (behind the 12 s Menu+Select hold; the
 * guest is already stopped): erase the vPod drive in the format it has, then
 * install the latest version of each firmware this package carries. It stops
 * at the first step that fails and says which. */
static void setup_reset_page(struct panel *p, struct inputs *in)
{
    const char *title = "Erase and reinstall";
    char out[512] = "", msg[320], cmd[128];
    if (screen_lock_require(p, in, 0, title) != 1)
        return;
    if (!confirm_page(p, in, IR_SYM_ALERT, title,
                      "Erase and reinstall?\n\n"
                      "All music and settings on this iPod are erased, then the latest software is "
                      "installed. You can't undo this.", "Erase"))
        return;
    int fetch_latest = iridium_online();
    if (!fetch_latest) {
        static const struct ui_hint offline[] = {{UG_OK, "Choose a Network"}, {UG_BACK, "Use this version"}};
        inputs_drain(in);
        message_render_hints(p, IR_SYM_WIFI, title,
                             "Connect to Wi-Fi\n\nYou need it to download the latest software. "
                             "Or reinstall the version that came with your Y2.",
                             offline, 2);
        int key = page_wait(in);
        if (key < 0)
            return;
        fetch_latest = key == KEY_ENTER && wifi_setup(p, in);
        if (!fetch_latest && key == KEY_ENTER)
            return;
    } else if (!prompt_wifi_for_download(p, in, "download the latest software"))
        return;
    busy_render(p, title, "Erasing", "Keep your Y2 turned on.");
    if (run_capture("/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out)) != 0) {
        result_page(p, in, 0, title, out[0] ? last_line(out) : "The iPod wasn't erased. Try again.");
        return;
    }
    ir_lock_clear_after_erase();
    profile_forget_guest();
    if (package_has_reprise() && reprise_update_available() &&
        run_progress(p, title, fetch_latest && reprise_online_update() ? reprise_update_cmd()
                                                       : "/usr/bin/iridium-reprise-sync apply 2>&1",
                     out, sizeof(out)) != 0) {
        /* The drive is already erased: put the packaged RepriseOS back. */
        if (!reprise_sync_tool() ||
            run_progress(p, title, "/usr/bin/iridium-reprise-sync apply 2>&1", out, sizeof(out)) != 0) {
            snprintf(msg, sizeof msg, "RepriseOS didn't install\n\nYour iPod is erased. %s",
                     out[0] ? last_line(out) : "Choose Update RepriseOS to try again.");
            result_page(p, in, 0, title, msg);
            return;
        }
    }
    for (int i = 0; i < N_SYSTEMS; i++) {
        const char *fork = experience_allows(SYSTEMS[i].mode) ? rockbox_fork(i) : NULL;
        if (!fork || access("/usr/bin/iridium-rbupdate", X_OK) != 0)
            continue;
        snprintf(cmd, sizeof cmd, fetch_latest ? "/usr/bin/iridium-rbupdate %s 2>&1"
                                               : "/usr/bin/iridium-rbupdate %s --from-disk 2>&1", fork);
        if (run_progress(p, title, cmd, out, sizeof(out)) != 0) {
            snprintf(cmd, sizeof cmd, "/usr/bin/iridium-rbupdate %s --from-disk 2>&1", fork);
            if (!fetch_latest || run_progress(p, title, cmd, out, sizeof(out)) != 0) {
                snprintf(msg, sizeof msg, "%s didn't install\n\nYour iPod is erased. %s",
                         system_name(i), out[0] ? last_line(out) : "Try the update again.");
                result_page(p, in, 0, title, msg);
                return;
            }
        }
    }
    profile_save_guest();
    result_page(p, in, 1, title, "Your iPod is ready.");
}

/* Extras: RepriseOS extensions, apps and games through iridium-install, the
 * one backend the guest's Extras extension also uses. The guest is stopped
 * in Iridium's menus, so an install stages and applies in one step. */
/* Render a white/theme-background item info screen matching RepriseOS
 * extension-info: version/author header with rounded status pill, full
 * description, bottom metadata rows (formatted size, optional needs), and a
 * bottom action bar with the Center/OK button prompt glyph. */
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

    /* Right-aligned rounded status pill. */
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

    /* Bottom action bar: Center/OK glyph beside the action label. */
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

static int extras_info_page(struct panel *p, struct inputs *in, const char *kind,
                             const char *id, const char *title,
                             char *name, size_t name_sz, char *desc, size_t desc_sz,
                             char *state, size_t state_sz, char *version, size_t version_sz,
                             char *author, size_t author_sz, char *size, size_t size_sz,
                             char *needs, size_t needs_sz)
{
    char cmd[160], out[2048] = "";
    busy_render(p, title, "Loading", "Fetching details...");
    snprintf(cmd, sizeof cmd, "/usr/bin/iridium-install --info %s %s 2>&1", kind, id);
    if (run_capture(cmd, out, sizeof out) != 0) {
        result_page(p, in, 0, title, out[0] ? last_line(out) : "That didn't load. Try again.");
        return 0;
    }
    name[0] = desc[0] = state[0] = version[0] = author[0] = size[0] = needs[0] = 0;
    for (char *line = out; *line; ) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *tab = strchr(line, '\t');
        if (tab) {
            *tab++ = 0;
            if (!strcmp(line, "name")) snprintf(name, name_sz, "%s", tab);
            else if (!strcmp(line, "description")) snprintf(desc, desc_sz, "%s", tab);
            else if (!strcmp(line, "state")) snprintf(state, state_sz, "%s", tab);
            else if (!strcmp(line, "version")) snprintf(version, version_sz, "%s", tab);
            else if (!strcmp(line, "author")) snprintf(author, author_sz, "%s", tab);
            else if (!strcmp(line, "size")) snprintf(size, size_sz, "%s", tab);
            else if (!strcmp(line, "needs")) snprintf(needs, needs_sz, "%s", tab);
        }
        if (!nl) break;
        line = nl + 1;
    }
    for (;;) {
        struct ir_canvas c = ui_canvas();
        extras_info_render(&c, name[0] ? name : title, version, author, size, needs, state, desc);
        ui_present(p);
        int key = page_wait(in);
        if (key < 0 || key == KEY_BACK)
            return 0;
        if (key == KEY_ENTER)
            return 1;
    }
}

/* Returns the system index to start now (RepriseOS / iPod Classic from the
 * completion toolbar), or -1 when the owner went back to the list. */
static int extras_catalog_page(struct panel *p, struct inputs *in, const char *kind, const char *title)
{
    static struct menu m;
    static char ids[MAX_ROWS][48];
    char cmd[220], line[512], out[1024] = "", text[200];
    int sel = 0;

    if (!strcmp(kind, "extension") && !prompt_wifi_for_download(p, in, "browse extensions"))
        return -1;
    for (;;) {
        memset(&m, 0, sizeof m);
        m.title = title;
        busy_render(p, title, "Loading", "Checking available items...");
        snprintf(cmd, sizeof cmd, "/usr/bin/iridium-install --list %s 2>&1", kind);
        conduit_wheel_stop();
    FILE *f = popen(cmd, "r");
        if (!f) {
            result_page(p, in, 0, title, "Get More isn't available on this Y2.");
            return -1;
        }
        out[0] = 0;
        while (m.n < MAX_ROWS && fgets(line, sizeof line, f)) {
            if (!strncmp(line, "error\t", 6)) {
                snprintf(out, sizeof out, "%s", line);
                continue;
            }
            char *k = strtok(line, "\t\n");
            char *id = strtok(NULL, "\t\n"), *name = strtok(NULL, "\t\n");
            char *ver = strtok(NULL, "\t\n"), *bytes = strtok(NULL, "\t\n");
            char *state = strtok(NULL, "\t\n");
            (void)bytes;
            if (!k || !id || !name || !ver || !state || strcmp(k, kind) != 0)
                continue;
            int safe = id[0] && strlen(id) < sizeof ids[0];
            for (const char *c = id; safe && *c; c++)
                safe = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                       (*c >= '0' && *c <= '9') || *c == '.' || *c == '_' || *c == '-';
            if (!safe)
                continue;
            snprintf(ids[m.n], sizeof ids[0], "%s", id);
            const char *detail = !strcmp(state, "installed") ? "Installed" :
                                 !strcmp(state, "update") ? "Update" :
                                 !strcmp(state, "staged") ? "Staged" : ver;
            menu_add(&m, name, detail, ROW_TOOL, m.n);
        }
        pclose(f);
        if (!m.n) {
            result_page(p, in, 0, title, out[0] ? last_line(out) :
                        "Nothing to install\n\nConnect to Wi-Fi, then try again.");
            return -1;
        }
        if (sel >= m.n)
            sel = 0;
        int key;
        for (;;) {
            menu_render(p, &m, sel, -1, 0);
            key = key_press(in, 1000);
            if (key < 0 || key == KEY_BACK)
                return -1;
            if (key == KEY_UP || key == KEY_PAGEUP)
                sel = menu_step(&m, sel, -1);
            else if (key == KEY_DOWN || key == KEY_PAGEDOWN)
                sel = menu_step(&m, sel, 1);
            else if (key == KEY_ENTER)
                break;
        }
        const struct row *r = &m.rows[sel];
        char info_name[96], info_desc[300], info_state[16], info_ver[48], info_author[80];
        char info_size[24], info_needs[120];
        if (!extras_info_page(p, in, kind, ids[r->arg], title, info_name, sizeof info_name,
                              info_desc, sizeof info_desc, info_state, sizeof info_state,
                              info_ver, sizeof info_ver, info_author, sizeof info_author,
                              info_size, sizeof info_size, info_needs, sizeof info_needs))
            continue;
        const char *label = info_name[0] ? info_name : r->label;
        int remove = !strcmp(info_state, "installed");
        int update = !strcmp(info_state, "update");
        snprintf(text, sizeof text, "%s %s?%s", remove ? "Remove" : update ? "Update" : "Install",
                 label, remove ? "\n\nIt's installed on your iPod." :
                 "\n\nIt downloads to your iPod. Keep your Y2 on Wi-Fi.");
        if (!confirm_page(p, in, remove ? IR_SYM_INFO : IR_SYM_SYNC, title, text,
                          remove ? "Remove" : update ? "Update" : "Install"))
            continue;
        if (!remove && !prompt_wifi_for_download(p, in,
                !strcmp(kind, "game") || !strcmp(kind, "clickwheel") ? "download games" :
                !strcmp(kind, "extension") ? "download extensions" : "download apps"))
            continue;
        wait_bg_emulator(p);
        if (remove)
            snprintf(cmd, sizeof cmd,
                     "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --remove %s %s 2>&1 && "
                     "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --apply 2>&1",
                     kind, ids[r->arg]);
        else
            snprintf(cmd, sizeof cmd,
                     "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --stage %s %s 2>&1 && "
                     "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --apply 2>&1",
                     kind, ids[r->arg]);
        int rc = run_progress(p, title, cmd, out, sizeof out);
        if (rc != 0) {
            result_page(p, in, 0, title, out[0] ? last_line(out) : "That didn't finish. Try again.");
            continue;
        }
        profile_save_guest();
        char done[240];
        snprintf(done, sizeof done, "%s%s\n\n%s", label, remove ? " removed" : " installed",
                 remove ? "It was removed from your iPod." :
                 !strcmp(kind, "extension") ? "Start RepriseOS to use it." :
                 !strcmp(kind, "app") ? "Start RepriseOS to open it." : "Start RepriseOS to play it.");
        /* Completion toolbar, in the same dialog as the OS screens: RepriseOS
         * starts the guest now, Back returns to the list for another item. */
        int start = -1;
        if (system_index("reprise") >= 0 && experience_allows("reprise") &&
            package_has_reprise())
            start = system_index("reprise");
        else if (!strcmp(kind, "clickwheel") && system_index("classic") >= 0 &&
                 experience_allows("classic"))
            start = system_index("classic");
        if (start < 0) {
            result_page(p, in, 1, title, done);
            continue;
        }
        struct ui_hint hints[2] = {
            { UG_OK, "iPod Classic" },
            { UG_BACK, "Back" },
        };
        inputs_drain(in);
        conduit_wheel_start();
        message_render_hints(p, IR_SYM_DONE, title, done, hints, 2);
        if (page_wait(in) == KEY_ENTER)
            return start;
    }
}

/* Get More > Update Extensions: fetch the latest official RepriseOS
 * extensions, our own extensions and Rockbox add-ons, then put them in place. */
static void update_extensions_page(struct panel *p, struct inputs *in)
{
    char out[1024] = "";
    const char *title = "Update Extensions";
    static const struct ui_hint hints[] = {{UG_OK, "Update"}, {UG_BACK, "Cancel"}};
    inputs_drain(in);
    message_render_hints(p, IR_SYM_SYNC, title,
                         "Update Extensions?\n\nGets the latest RepriseOS, Iridium, vPod "
                         "and Rockbox extensions and add-ons.",
                         hints, 2);
    if (page_wait(in) != KEY_ENTER)
        return;
    if (!prompt_wifi_for_download(p, in, "update extensions"))
        return;
    wait_bg_emulator(p);
    int rc = run_progress(p, title,
                          "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --update-all 2>&1 && "
                          "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --apply 2>&1",
                          out, sizeof out);
    logline("conduit: update extensions rc %d: %s", rc, out[0] ? last_line(out) : "");
    result_page(p, in, rc == 0, title,
                rc == 0 ? "Extensions and Rockbox add-ons are up to date."
                        : (out[0] ? last_line(out) : "That didn't finish. Try again."));
    if (rc == 0)
        profile_save_guest();
}

/* Tools > System self-repair: verifies modular overlay and repairs OTA drift. */
static void repair_page(struct panel *p, struct inputs *in)
{
    char out[512] = "", cmd[128];
    const char *title = "Repair Iridium";
    const char *tool = access(IRIDIUM_STATE "/repair.sh", X_OK) == 0
                     ? IRIDIUM_STATE "/repair.sh" : "/usr/bin/iridium-repair";
    snprintf(cmd, sizeof cmd, "%s check 2>&1", tool);
    busy_render(p, title, "Checking Iridium", "Inspecting installed files...");
    int rc = run_capture(cmd, out, sizeof(out));
    logline("conduit: repair check rc %d: %s", rc, out[0] ? last_line(out) : "");
    if (rc == 0) {
        result_page(p, in, 1, title, "Nothing to repair\n\nIridium is working properly.");
        return;
    }
    if (!confirm_page(p, in, IR_SYM_ALERT, title,
                      "Repair Iridium?\n\n"
                      "Some of its files are damaged or missing. Your music and settings stay.", "Repair"))
        return;
    snprintf(cmd, sizeof cmd, "%s repair 2>&1", tool);
    busy_render(p, title, "Repairing Iridium", "Keep your Y2 turned on.");
    rc = run_capture(cmd, out, sizeof(out));
    logline("conduit: repair rc %d: %s", rc, out[0] ? last_line(out) : "");
    result_page(p, in, rc == 0, title, rc == 0 ? "Iridium is repaired." : "The repair didn't finish. Try again.");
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
        message_render(p, IR_SYM_ALERT, "Remote Access", out[0] ? last_line(out)
                                                                : "That didn't work. Try again.");
    } else if (usb_row) {
        message_render(p, IR_SYM_INFO, "Remote Access",
                       on ? "SSH over USB is on\n\nYour address is 10.42.0.1 while Iridium is on the screen. "
                            "Your user name and password are under Show Login."
                          : "SSH over USB is off.");
    } else {
        message_render(p, IR_SYM_WIFI, "Remote Access",
                       on ? "SSH over Wi-Fi is on\n\nYour address, user name and password are under "
                            "Show Login. You don't need a key."
                          : "SSH over Wi-Fi is off.");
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
    message_render(p, IR_SYM_WIFI, "Remote Access",
                   on ? "You can log in over Wi-Fi while your iPod runs."
                      : "You can log in only while Iridium is on the screen.");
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
    message_render(p, IR_SYM_INFO, "Keep Screen On",
                   on ? "The screen stays on while your Y2 is plugged in."
                      : "The screen turns off by itself, as on any iPod.");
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

/* Say that the player goes down, run cmd (init's reboot or poweroff, which
 * returns at once) and keep the page up, taking no buttons, until it does:
 * going back to the menu let owners keep navigating until the screen went
 * dark. */
static void go_down(struct panel *p, const char *doing, const char *detail, const char *cmd)
{
    busy_render(p, "Y2", doing, detail);
    sync();
    if (system(cmd) != 0) {
        logline("conduit: %s failed", cmd);
        return;
    }
    for (int i = 0; i < 250; i++) {
        busy_render(p, "Y2", doing, detail);
        usleep(120000);
    }
}

static void conduit_reboot(struct panel *p, const char *detail)
{
    go_down(p, "Restarting Your Y2", detail, "/sbin/reboot");
}

/* Developer > Flavour: switch the experience contract on the fly with
 * iridium-flavour (same presets as make-flash-package.py) and restart into
 * it. Card, vPod drive, music and profile are untouched. */
static void flavour_page(struct panel *p, struct inputs *in)
{
    char out[1600] = "";
    if (run_capture("/usr/bin/iridium-flavour list 2>/dev/null", out, sizeof out) != 0) {
        message_render(p, IR_SYM_ALERT, "Flavour", "The flavour tool is not installed.");
        page_wait(in);
        return;
    }
    struct menu m;
    memset(&m, 0, sizeof m);
    m.title = "Flavour";
    for (char *line = out; line && *line; ) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl++ = 0;
        int current = line[0] == '*';
        char *name = line + current;
        while (*name == ' ')
            name++;
        char *end = name;
        while (*end && *end != ' ')
            end++;
        if (end > name) {
            char saved = *end;
            *end = 0;
            menu_add(&m, name, current ? "Current" : NULL, ROW_TOOL, 0);
            *end = saved;
        }
        line = nl;
    }
    if (!m.n) {
        message_render(p, IR_SYM_ALERT, "Flavour", "No flavours are available.");
        page_wait(in);
        return;
    }
    int sel = 0;
    for (int i = 0; i < m.n; i++)
        if (!strcmp(m.rows[i].value, "Current"))
            sel = i;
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
    char cmd[160], res[512] = "", text[320];
    snprintf(cmd, sizeof cmd, "/usr/bin/iridium-flavour set '%s' 2>&1", m.rows[sel].label);
    if (run_capture(cmd, res, sizeof res) != 0) {
        snprintf(text, sizeof text, "That didn't work.\n\n%s",
                 res[0] ? last_line(res) : "Try again.");
        message_render(p, IR_SYM_ALERT, "Flavour", text);
        page_wait(in);
        return;
    }
    static const struct ui_hint go[] = {{UG_OK, "Restart"}, {UG_BACK, "Not Now"}};
    snprintf(text, sizeof text, "Flavour set to %s.\n\nRestart your Y2 to use it. "
             "The vPod drive, card and music are untouched.", m.rows[sel].label);
    message_render_hints(p, IR_SYM_INFO, "Flavour", text, go, 2);
    if (page_wait(in) == KEY_ENTER)
        conduit_reboot(p, "Then it starts the new flavour.");
    else
        logline("conduit: flavour %s saved; restart later", m.rows[sel].label);
}

/* Home > Power Off Y2. */
static void power_off_page(struct panel *p, struct inputs *in)
{
    if (confirm_page(p, in, IR_SYM_INFO, "Y2", "Turn off your Y2?", "Turn Off"))
        go_down(p, "Turning Off Your Y2", NULL, "/usr/bin/podium-radio-ctl system-poweroff");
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
    int idx = single_system();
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

/* 1 when this start is headed for a Rockbox build (the only system, or the
 * one setup will start): Rockbox needs a FAT32 vPod drive. */
static int package_wants_fat32(void)
{
    return package_rockbox_only() || mode_is_rockbox(onboarding_target_firmware());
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

/* The same, after one repair: a card that lost power or was pulled out is put
 * right as a computer would, before its owner hears that it can't be used. */
static int vpod_drive_heal(struct panel *p)
{
    if (vpod_drive_ready())
        return 1;
    busy_render(p, "microSD Card", "Checking Your Card", NULL);
    if (system("/usr/bin/podium-drive check >>/data/podium/logs/drive-check.log 2>&1") != 0)
        logline("conduit: the card's check found a problem it could not correct");
    return vpod_drive_ready();
}

static int has_guest_system(void)
{
    for (int i = 0; i < N_SYSTEMS; i++)
        if (strcmp(SYSTEMS[i].mode, "desktop") != 0)
            return 1;
    return 0;
}

/* The smallest card that is set up: one sold as 8 GB (the smallest hold about 7000 MiB). */
#define MIN_CARD_MB 7000

/* What the player's own Linux system keeps of a card of total_mb at least, for the programs
 * and services that it installs: 2 GB on cards up to 32 GB, 4 GB above that, 8 GB on cards
 * sold as 128 GB or more, and never more than half. iridium-split's linux_min() holds to the
 * same numbers. */
static long system_min_mb(long total_mb)
{
    long min = total_mb > 100000 ? 8192 : total_mb > 32768 ? 4096 : 2048;
    return min * 2 > total_mb ? total_mb / 2 : min;
}

/* The vPod side's own 32-bit MBR entry cannot address more than 2 TiB; larger
 * cards give the rest to Y2Linux (iridium-split's MAX_VPOD is the same limit). */
#define VPOD_MAX_MB 2097152L

/* The highest 5 % step for the iPod: the first one that leaves the system min_mb or less
 * and stays within the vPod side's 2 TiB address limit. */
static int space_top(long total_mb, long min_mb)
{
    int top = 95;
    while (top > 10 && (total_mb * (top - 5) / 100 >= total_mb - min_mb ||
                        total_mb * top / 100 > VPOD_MAX_MB))
        top -= 5;
    return top;
}

/* Ask how much of the card the iPod gets, in 5 % steps from 10 % up to what leaves the
 * system min_mb; the last step stops exactly there. *want holds the choice; the sizes are
 * MiB. ipod_used and other_used are what is on each side now, or -1 on a card that is about
 * to be erased. Returns 1 on Center, 0 on Menu, -1 on stop. */
static int space_page(struct panel *p, struct inputs *in, long total_mb, long min_mb, int *want,
                      long ipod_used, long other_used)
{
    int top = space_top(total_mb, min_mb);

    if (*want > top)
        *want = top;
    for (;;) {
        char line[96];
        long ipod = total_mb * *want / 100;
        int full = ipod >= total_mb - min_mb;
        if (full)
            ipod = total_mb - min_mb;
        const struct { const char *name; long mb, used; } side[2] = {
            {"iPod", ipod, ipod_used},
            {only_system() >= 0 ? "Linux system" : "Desktop & files", total_mb - ipod, other_used},
        };
        struct ir_canvas c = ui_canvas();
        ir_sky_page(&c, "iPod Space");
        ir_text_centred(&c, &UI_HEAD, ui.w / 2, 62, "How much space for your iPod?", 0xFFFFFFu, ui.w - 24);
        IR_SKY_BAR3(&c, 13, 82, 294, CAP);
        IR_SKY_BAR3(&c, 13, 82, (int)(294 * ipod / total_mb), USED);
        for (int i = 0; i < 2; i++) {
            int y = 144 + i * 26;
            snprintf(line, sizeof line, "%.1f GB", side[i].mb / 1024.0);
            ir_text(&c, &UI_SMALL, 20, y, side[i].name, 0xFFFFFFu, 108);
            ir_text(&c, &UI_HEAD, 130, y, line, 0xFFFFFFu, 90);
            if (side[i].used >= 0) {
                snprintf(line, sizeof line, "%.1f GB used", side[i].used / 1024.0);
                ir_text(&c, &UI_SMALL, 300 - ir_text_width(&UI_SMALL, line), y, line, 0xF0F0F0u, 90);
            }
        }
        snprintf(line, sizeof line, full ? "Linux keeps at least %.3g GB for its programs."
                                         : "Turn the wheel to assign space for your iPod.", min_mb / 1024.0);
        ir_text_centred(&c, &UI_SMALL, ui.w / 2, 208, line, 0xF0F0F0u, ui.w - 24);
        ir_text_centred(&c, &UI_SMALL, ui.w / 2, 224, "Press {OK} to continue.", 0xF0F0F0u,
                        ui.w - 24);
        ui_present(p);
        int key = key_press(in, 1000);
        if (key < 0)
            return -1;
        if (key == KEY_BACK)
            return 0;
        if (key == KEY_ENTER)
            return 1;
        if (key == KEY_UP || key == KEY_PAGEUP || key == KEY_LEFT)
            *want -= 5;
        else if (key == KEY_DOWN || key == KEY_PAGEDOWN || key == KEY_RIGHT)
            *want += 5;
        *want = *want < 10 ? 10 : *want > top ? top : *want;
    }
}

/* Onboarding for a card that needs its vPod space: name, suggested player
 * name (editable), storage share, then a restart that stages the card as a
 * FAT32 (Windows-format) iPod for the widest compatibility. HFS+ is an
 * experimental option in Settings > Developer only. After the restart
 * onboarding completes with Wi-Fi, firmware and starting the prepared guest. */
static void card_setup_wizard(struct panel *p, struct inputs *in, long card_mb, int fat32_only)
{
    static const struct ui_hint name_hints[] = {
        {UG_OK, "Use This Name"}, {UG_PLAY, "Edit"}, {UG_BACK, "Back"},
    };
    char name[128] = "", suggestion[160] = "", host[16] = "windows";
    int want = only_system() >= 0 ? 90 : 80;
    if (card_mb < MIN_CARD_MB) {
        logline("conduit: a card of %ld MB is too small", card_mb);
        message_render(p, IR_SYM_CARD, "microSD Card",
                       "This card is too small\n\nUse a microSD card with 8 GB or more. "
                       "With 64 GB or more there is plenty of room for music.");
        page_wait(in);
        return;
    }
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
    /* Every onboarding, reset and erase makes a FAT32 (Windows-format) iPod,
     * including Rockbox builds; HFS+ is an experimental Developer option. */
    snprintf(host, sizeof host, "windows");
    (void)fat32_only;
    /* A Y2 that has a name gives it to every card, and a set-up that was cut
     * short keeps its answers. Settings > General > Name changes it. */
    int ask_name = !suggestion[0];
    if (ask_name && !onboarding_force && vpod_name_known && vpod_name_cache[0]) {
        snprintf(name, sizeof name, "%s", vpod_name_cache);
        snprintf(suggestion, sizeof suggestion, "%s", vpod_name_cache);
        ask_name = 0;
    }
    int redraw_name = ask_name;
    for (;;) {
        if (redraw_name) {
            int got = text_entry_ex(p, in, "Your name", "Turn the wheel to choose letters.",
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
        while (ask_name) {
            char text[360];
            snprintf(text, sizeof text,
                     "%s\n\nThis is your iPod's name. You can change it later in Settings.",
                     suggestion);
            message_render_hints(p, IR_SYM_INFO, "Name Your iPod", text, name_hints, 3);
            int key = page_wait(in);
            if (key < 0)
                return;
            if (key == KEY_ENTER)
                break;
            if (key == KEY_PLAYPAUSE) {
                char edited[160];
                snprintf(edited, sizeof edited, "%s", suggestion);
                int got = text_entry_ex(p, in, "iPod name", "Turn the wheel to choose letters.",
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
        snprintf(host, sizeof host, "windows");
        int single = only_system() >= 0;
        if (!single) {
            int go = space_page(p, in, card_mb, system_min_mb(card_mb), &want, -1, -1);
            if (go < 0)
                return;
            if (!go)
                continue;
        }
        char cmd[64];
        const char *confirm = fat32_only
            ? "Set up this card for Rockbox?\n\n"
              "Rockbox needs a Windows-format (FAT32) iPod drive. Everything on the card "
              "is erased. Your Y2 restarts now to prepare the card. Don't take the card out."
            : "Set up this card?\n\n"
              "Everything on it is erased. Your Y2 restarts now to prepare the card. "
              "Don't take the card out.";
        if (!confirm_page(p, in, IR_SYM_ALERT, "Set Up microSD Card", confirm, "Erase and Restart"))
            return;
        char fw[48];
        snprintf(fw, sizeof fw, "%s", onboarding_target_firmware());
        if (pending_save(name, suggestion, host, want, fw) != 0) {
            result_page(p, in, 0, "Set Up microSD Card", "That didn't work\n\nNothing on the card was changed. Try again.");
            continue;
        }
        int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        int n = single ? snprintf(cmd, sizeof(cmd), "stage min %s\n", host)
                       : snprintf(cmd, sizeof(cmd), "stage %d %s\n", want, host);
        if (fd < 0 || write(fd, cmd, (size_t)n) != n) {
            if (fd >= 0)
                close(fd);
            unlink(ONBOARDING_FILE);
            result_page(p, in, 0, "Set Up microSD Card", "That didn't work\n\nNothing on the card was changed. Try again.");
            continue;
        }
        fsync(fd);
        close(fd);
        if (single)
            logline("conduit: storage stage min for %s requested; restarting", host);
        else
            logline("conduit: storage stage %d%% for %s requested; restarting", want, host);
        conduit_reboot(p, "Then it sets up your card. Don't take it out.");
        return;
    }
}

/* A Rockbox build cannot read an HFS+ vPod drive. Explain why and run the
 * card setup with the format fixed to Windows (FAT32), erasing the card.
 * Returns 1 when the setup wizard was opened. */
static int rockbox_fat32_setup(struct panel *p, struct inputs *in)
{
    static const struct ui_hint hints[] = {{UG_OK, "Set Up"}, {UG_BACK, "Not Now"}};
    logline("conduit: Rockbox needs a FAT32 vPod drive; offering card setup");
    message_render_hints(p, IR_SYM_CARD, "Rockbox Needs FAT32",
                         "This card has a Mac-formatted (HFS+) iPod drive.\n\n"
                         "Rockbox can't read that. Setting up the card makes a Windows-format "
                         "(FAT32) drive for Rockbox. Everything on the card is erased.",
                         hints, 2);
    if (page_wait(in) != KEY_ENTER)
        return 0;
    char info[64] = "";
    long mb = 0;
    if (run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof info) == 0 &&
        sscanf(info, "split %ld", &mb) == 1 && mb > 0) {
        card_setup_wizard(p, in, mb, 1);
        return 1;
    }
    message_render(p, IR_SYM_ALERT, "Rockbox Needs FAT32",
                   "Your Y2 can't read this card. Take it out, put it back in and try again.");
    page_wait(in);
    return 0;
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
    wait_bg_emulator(p);
    busy_render(p, "iPod Space", "Checking Card", NULL);
    run_capture(SPLIT_TOOL " card-info 2>/dev/null", info, sizeof(info));
    if (!strncmp(info, "missing", 7)) {
        message_render(p, IR_SYM_CARD, "iPod Space",
                       "No microSD card\n\nYour iPod keeps its music on the card. Put one in and try again.");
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
            card_setup_wizard(p, in, card_mb, package_wants_fat32());
        } else {
            message_render(p, IR_SYM_ALERT, "iPod Space", "Your Y2 can't read this card. Take it out, put it back in and try again.");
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
        message_render(p, IR_SYM_ALERT, "iPod Space", out[0] ? last_line(out) : "Your Y2 can't read this card.");
        page_wait(in);
        return;
    }
    if (only_system() >= 0) {
        /* Single-firmware packages give Linux only the space its programs
         * need; there is no share to choose. */
        char text[220];
        snprintf(text, sizeof text,
                 "Shared card\n\n%.1f GB for your iPod, %.1f GB for the Linux system. "
                 "The Linux system keeps only the space its programs need.",
                 vp / 1024.0, lin / 1024.0);
        message_render(p, IR_SYM_CARD, "iPod Space", text);
        page_wait(in);
        return;
    }
    int want = (pct + 2) / 5 * 5;
    /* A card that gave the system less than today's minimum keeps that as its limit. */
    long min = system_min_mb(lin + vp);
    if (space_page(p, in, lin + vp, lin < min ? lin : min, &want, vp_used, lin_used) != 1 ||
        want == (pct + 2) / 5 * 5)
        return;
    char cmd[96], plan[512], text[600];
    busy_render(p, "iPod Space", "Checking Files", NULL);
    snprintf(cmd, sizeof(cmd), SPLIT_TOOL " plan %d 2>&1", want);
    long plin = 0, pvp = 0, move = 0;
    if (run_capture(cmd, plan, sizeof(plan)) != 0 ||
        sscanf(plan, "linux %ld vpod %ld move_mb %ld", &plin, &pvp, &move) != 3) {
        logline("conduit: split plan %d%%: %s", want, plan);
        snprintf(text, sizeof(text), "Your files don't fit\n\nChoose another size. %s", last_line(plan));
        result_page(p, in, 0, "iPod Space", text);
        return;
    }
    snprintf(text, sizeof(text),
             "Change iPod space?\n\n%.1f GB for your iPod, %.1f GB for the Linux system. Your files stay. "
             "Your Y2 restarts to make the change%s. Keep it plugged in.",
             pvp / 1024.0, plin / 1024.0, move > 256 ? ", which can take several minutes" : "");
    if (!confirm_page(p, in, IR_SYM_CARD, "iPod Space", text, "Change and Restart"))
        return;
    int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int n = snprintf(cmd, sizeof(cmd), "%d\n", want);
    if (fd < 0 || write(fd, cmd, (size_t)n) != n) {
        message_render(p, IR_SYM_ALERT, "iPod Space", "That didn't work, and nothing was changed. Try again.");
        if (fd >= 0)
            close(fd);
        page_wait(in);
        return;
    }
    fsync(fd);
    close(fd);
    logline("conduit: storage split to vPod %d%% requested; restarting", want);
    conduit_reboot(p, "Then it changes your iPod's space. Keep it plugged in.");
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
    /* Rockbox has no HFS+ driver: an HFS+ card cannot start it. */
    if (mode_is_rockbox(mode) && drive_is_mac())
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
 * the set-up once (its CID is remembered, so "Not Now" sticks). The same
 * flow stays in Settings > vPod Drive > Set Up microSD Card. */
#define CARDS_SEEN "/data/podium/cards-seen"

/* The first-use set-up prompt. Kept as a macro so the render test shows the
 * same text. */
#define CARD_SETUP_TEXT \
    "Set up this card for your iPod?\n\n" \
    "You'll name your iPod and choose how much space it gets. Everything on the card is erased."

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

    if (screen_lock_require(p, in, 0, "Erase microSD Card") != 1)
        return;
    if (!sd_block_name(sd, sizeof sd)) {
        message_render(p, IR_SYM_CARD, "Erase microSD Card", "There's no card in your Y2.");
        page_wait(in);
        return;
    }
    message_render_hints(p, IR_SYM_CARD, "Erase microSD Card",
                         "Erase this card?\n\nAll its music, videos, games and settings are erased. "
                         "Then you can set up your iPod as new.",
                         go, 2);
    if (page_wait(in) != KEY_ENTER)
        return;
    message_render_hints(p, IR_SYM_ALERT, "Erase microSD Card",
                         "Erase everything?\n\nYou can't undo this. To get your music back, sync your "
                         "iPod with your computer afterwards.", erase, 2);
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
    ir_lock_clear_after_erase();
    profile_forget_guest();
    unlink(IRIDIUM_STATE "/vpod-name");
    unlink(IRIDIUM_STATE "/vpod-name-cid");
    unlink(ONBOARDING_FILE);

    int fd = open(SPLIT_REQUEST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, "factory\n", 8) != 8) {
        if (fd >= 0)
            close(fd);
        message_render(p, IR_SYM_ALERT, "Erase microSD Card", "That didn't work, and nothing was erased. Try again.");
        page_wait(in);
        return;
    }
    fsync(fd);
    close(fd);
    logline("conduit: microSD card %s erase requested; restarting", cid[0] ? cid : "(no CID)");
    conduit_reboot(p, "Then it erases your card. Don't take it out.");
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
    static const struct ui_hint hints[] = {{UG_OK, "Set Up"}, {UG_BACK, "Not Now"}};
    logline("conduit: new microSD card %s (%s): offering set-up", cid, info);
    message_render_hints(p, IR_SYM_CARD, "New microSD Card", CARD_SETUP_TEXT, hints, 2);
    int card_key = page_wait(in);
    if (card_key == KEY_ENTER)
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

/* Onboarding's Wi-Fi step, shown only while the player is offline. Select
 * opens the network list with the radio already on. Menu / Don't connect
 * keeps the firmware already on this Y2. Returns 1 when online. */
static int onboarding_wifi(struct panel *p, struct inputs *in)
{
    static const struct ui_hint wifi_hints[] = {{UG_OK, "Choose a Network"}, {UG_BACK, "Don't connect"}};
    if (iridium_online())
        return 1;
    inputs_drain(in);
    message_render_hints(p, IR_SYM_WIFI, "Wi-Fi",
                         "Connect to Wi-Fi\n\nYour Y2 can download a newer version of your iPod software. "
                         "You can also keep the version already on this Y2.",
                         wifi_hints, 2);
    return page_wait(in) == KEY_ENTER ? wifi_setup(p, in) : 0;
}

/* Offer the latest version of the firmware this image starts. Select installs;
 * Menu / Use this version keeps the package copy and never fetches. A failed
 * download names the cause and offers Try Again or Use this version; Skip
 * does not retry the network. The stock iPod firmware has no newer version. */
static void onboarding_firmware(struct panel *p, struct inputs *in, const char *fw)
{
    int i = fw ? system_index(fw) : -1;
    int reprise = i >= 0 && (!strcmp(fw, "reprise") || !strcmp(fw, "ipod"));
    if (i < 0)
        return;
    const char *fork = rockbox_fork(i);
    char cmd[160], title[48], text[240], out[512] = "";
    if (reprise && reprise_online_update() && package_has_reprise())
        snprintf(cmd, sizeof cmd, "%s", reprise_update_cmd());
    else if (fork && access("/usr/bin/iridium-rbupdate", X_OK) == 0)
        snprintf(cmd, sizeof cmd, "/usr/bin/iridium-rbupdate %s 2>&1", fork);
    else
        return;
    snprintf(title, sizeof title, "Install %s", system_name(i));
    if (!iridium_online()) {
        snprintf(text, sizeof text, "Using the %s already on this Y2.\n\nPress {OK} to continue.",
                 system_name(i));
        result_page(p, in, 1, title, text);
        return;
    }
    static const struct ui_hint hints[] = {{UG_OK, "Install"}, {UG_BACK, "Use this version"}};
    snprintf(text, sizeof text, "Install the latest %s now?\n\nThe version that came with your Y2 already works. "
             "You can update later from the menu.",
             system_name(i));
    for (;;) {
        inputs_drain(in);
        message_render_hints(p, IR_SYM_SYNC, title, text, hints, 2);
        if (page_wait(in) != KEY_ENTER)
            return;
        if (run_progress(p, title, cmd, out, sizeof out) == 0) {
            profile_save_guest();
            return;
        }
        static const struct ui_hint retry_net[] = {{UG_OK, "Choose a Network"}, {UG_BACK, "Use this version"}};
        static const struct ui_hint retry[] = {{UG_OK, "Try Again"}, {UG_BACK, "Use this version"}};
        inputs_drain(in);
        if (!iridium_online()) {
            message_render_hints(p, IR_SYM_ALERT, title,
                                 out[0] ? last_line(out) : "Wi-Fi is not connected. Connect to Wi-Fi, or use the version already on this Y2.",
                                 retry_net, 2);
            int key = page_wait(in);
            if (key != KEY_ENTER)
                return;
            if (!wifi_setup(p, in))
                continue;
        } else {
            message_render_hints(p, IR_SYM_ALERT, title,
                                 out[0] ? last_line(out) : "The download failed. Try again, or use the version already on this Y2.",
                                 retry, 2);
            if (page_wait(in) != KEY_ENTER)
                return;
        }
    }
}

static int rockbox_build_page(struct panel *p, struct inputs *in);

/* The last onboarding steps: Wi-Fi, which Rockbox (when there are several),
 * the firmware's own setup, then start the prepared guest straight away. Setup ends inside the ready firmware, so the
 * owner can sync through USB passthrough instead of being sent to a computer.
 * The pending file is removed before the readiness check, because
 * guest_ready_for_mode() refuses a guest while setup is pending; all of
 * setup's work is done by then. A card that cannot run a guest yet gets the
 * short ready page and opens the Iridium menu. */
static void onboarding_finish(struct panel *p, struct inputs *in, const char *player,
                              const char *host)
{
    static const struct ui_hint ok_cont[] = {{UG_OK, "Start"}};
    inputs_drain(in);
    onboarding_wifi(p, in);
    /* Which Rockbox? Asked once, and again by "Set up again". Back leaves it
     * to the menu's Rockbox row. */
    if (rockbox_choices() > 1 && (onboarding_force || rockbox_slot_chosen() < 0))
        rockbox_build_page(p, in);
    if (full_selector()) {
        /* Iridium Full lands on its menu: the owner picks the system there
         * instead of being sent into one. */
        unlink(ONBOARDING_FILE);
        rename(SPLIT_RESULT, SPLIT_RESULT ".seen");
        sync();
        profile_save_host();
        onboarding_force = 0;
        onboarding_next = ONBOARDING_MENU;
        logline("conduit: onboarding complete name=%s host=%s fw=selector next=menu",
                vpod_name_cache, host ? host : "");
        return;
    }
    const char *target = onboarding_target_firmware();
    onboarding_firmware(p, in, target);
    unlink(ONBOARDING_FILE);
    rename(SPLIT_RESULT, SPLIT_RESULT ".seen");
    sync();
    profile_save_host();
    onboarding_force = 0;

    const char *name = vpod_name_cache[0] ? vpod_name_cache : player;
    int idx = target && target[0] ? system_index(target) : -1;
    int can_start = idx >= 0 && guest_ready_for_mode(SYSTEMS[idx].mode);
    if (can_start) {
        mode_store(idx);
        onboarding_next = idx;
    } else {
        const char *text = "Your iPod is ready\n\nClick start to begin, then connect to your computer "
                           "to add music, videos, photos, games (or whatever you like)";
        (void)name;
        inputs_drain(in);
        message_render_hints(p, IR_SYM_DONE, "iPod", text, ok_cont, 1);
        if (page_wait(in) == KEY_ENTER)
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
    char user[128] = "", player[160] = "", host[16] = "windows";
    pending_read("user", user, sizeof user);
    pending_read("player", player, sizeof player);
    pending_read("host", host, sizeof host);
    if (!host[0] || package_wants_fat32())
        snprintf(host, sizeof host, "windows");
    if (!player[0])
        snprintf(player, sizeof player, "%s's Y2", user[0] ? user : "My");
    logline("conduit: finishing card setup name=%s host=%s", player, host);
    onboarding_apply_name(player, host);
    onboarding_finish(p, in, player, host);
}

/* Split card without a stored name (prepared on another player or earlier
 * build): ask the name, then Wi-Fi and firmware setup. No card space or
 * restart is needed because the vPod volume already exists. */
static void onboarding_ask_name_and_finish(struct panel *p, struct inputs *in)
{
    static const struct ui_hint name_hints[] = {
        {UG_OK, "Use This Name"}, {UG_PLAY, "Edit"}, {UG_BACK, "Back"},
    };
    char name[128] = "", suggestion[160] = "";
    int got = text_entry_ex(p, in, "Your name", "Turn the wheel to choose letters.",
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
                 "%s\n\nThis is your iPod's name. You can change it later in Settings.",
                 suggestion);
        message_render_hints(p, IR_SYM_INFO, "Name Your iPod", text, name_hints, 3);
        int key = page_wait(in);
        if (key < 0)
            return;
        if (key == KEY_ENTER)
            break;
        if (key == KEY_PLAYPAUSE) {
            char edited[160];
            snprintf(edited, sizeof edited, "%s", suggestion);
            int g = text_entry_ex(p, in, "iPod name", "Turn the wheel to choose letters.",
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
    if (package_wants_fat32())
        snprintf(host, sizeof host, "windows");     /* Rockbox needs FAT32 */
    else if (!host[0])
        snprintf(host, sizeof host, "%s", drive_is_mac() ? "mac" : "windows");
    onboarding_apply_name(suggestion, host);
    onboarding_finish(p, in, suggestion, host);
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

/* 1 when this card has a CID and has not been recorded on this Y2 yet. */
static int card_is_new_here(const char *cid)
{
    return cid[0] && !card_announced(cid);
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

static void onboarding_run(struct panel *p, struct inputs *in);

/* No-card onboarding page (wait=0 is Insert MicroSD; wait=1 is Please Wait). */
static void onboard_card_page(struct panel *p, int wait, int frame)
{
    struct ir_canvas c = ui_canvas();
    if (wait)
        ir_onboard_please_wait_screen(c.px, c.w, c.h, frame);
    else
        ir_onboard_no_card_screen(c.px, c.w, c.h);
    ir_pwr_host_activity();
    ui_present(p);
}

/* No card: show the iPod-style Insert MicroSD page until one is put in.
 * There is no way past this page into the Iridium menu without a card.
 * Returns 1 when a card went in and its settings are loaded. */
static int ask_for_card(struct panel *p, struct inputs *in, const char *without)
{
    (void)without;
    for (;;) {
        onboard_card_page(p, 0, 0);
        int key = key_press(in, 250);
        if (card_profile_changed()) {
            char sd[32];
            int present = sd_block_name(sd, sizeof sd) != NULL;
            if (present) {
                /* Card detected: show Please Wait until the wizard reads it. */
                for (int f = 0; f < 6; f++) {
                    onboard_card_page(p, 1, f);
                    usleep(IR_ONBOARD_FRAME_MS * 1000);
                }
                return 1;
            }
        }
        if (key < 0 || stop_requested)
            return 0;
    }
}

/* Start was chosen, but the card can't run an iPod yet: ask for one when there
 * is none, else set it up now, instead of sending the owner to Settings. A
 * set-up that ends with Start leaves that for onboarding_take(). */
static void card_make_ready(struct panel *p, struct inputs *in)
{
    char sd[32];
    if (sd_block_name(sd, sizeof sd))
        storage_page(p, in);
    else if (ask_for_card(p, in, "Back"))
        onboarding_run(p, in);
}

static void onboarding_run(struct panel *p, struct inputs *in)
{
    static const struct ui_hint again[] = {{UG_OK, "Try Again"}, {UG_BACK, "Not Now"}};
    static const struct ui_hint setup[] = {{UG_OK, "Set Up"}, {UG_BACK, "Not Now"}};
    if (onboarding_offered)
        return;
    onboarding_offered = 1;
    onboard_card_page(p, 1, 0);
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
            vpod_name_known, info[0] ? info : "missing", pending_exists(), iridium_online(), profile);
    if (pending_exists()) {
        if (split && card_stage_prepared && vpod_drive_heal(p)) {
            onboarding_complete_pending(p, in);
            card_mark_announced();      /* set up here: not news next start */
        } else {
            logline("conduit: card setup pending; card not ready");
            if (has_guest_system()) {
                /* A restart for setup is expected here. Missing, unfinished
                 * and unreadable are different states; none of them means
                 * the card hardware has failed. */
                if (missing) {
                    if (ask_for_card(p, in, "Not Now"))
                        card_make_ready(p, in);
                } else {
                    for (;;) {
                        inputs_drain(in);
                        message_render_hints(p, IR_SYM_CARD, "microSD Card",
                                             split
                                             ? "Setup didn't finish\n\nYour Y2 can't read the card yet. "
                                               "Your answers are kept. Leave the card in and try again."
                                             : "Setup didn't finish\n\nThe card was not prepared. "
                                               "Your answers are kept. Leave the card in and try again.",
                                             again, 2);
                        if (page_wait(in) != KEY_ENTER)
                            break;
                        card_make_ready(p, in);
                        if (card_stage_prepared && vpod_drive_heal(p)) {
                            onboarding_complete_pending(p, in);
                            card_mark_announced();
                            break;
                        }
                    }
                }
            }
        }
        return;
    }
    if (missing) {
        if (has_guest_system()) {
            logline("conduit: no microSD card; showing guidance");
            if (ask_for_card(p, in, "Continue"))
                onboarding_run(p, in);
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
    if (!vpod_drive_heal(p)) {
        logline("conduit: split card has no readable vPod volume");
        if (has_guest_system()) {
            message_render_hints(p, IR_SYM_CARD, "microSD Card",
                                 "Your Y2 can't read this card\n\nSet it up again to use it with your iPod. "
                                 "That erases what is on it.", setup, 2);
            if (page_wait(in) == KEY_ENTER)
                card_make_ready(p, in);
        }
        return;
    }
    /* A Rockbox build cannot read an HFS+ vPod drive (from a Mac, Disk
     * Utility or an iPod): take the user through setup so the card gets a
     * FAT32 vPod drive for Rockbox. */
    if (package_wants_fat32() && drive_is_mac()) {
        logline("conduit: Rockbox target on an HFS+ vPod drive; offering FAT32 setup");
        rockbox_fat32_setup(p, in);
        return;
    }
    if (!vpod_name_known || onboarding_force) {
        onboarding_ask_name_and_finish(p, in);
        card_mark_announced();
        return;
    }
    char cid[80];
    card_cid(cid, sizeof cid);
    /* A Rockbox first-install package on a Y2 that has never run Iridium+vPod
     * (no card recorded here yet) also runs onboarding, so its FAT32 drive,
     * Wi-Fi and latest Rockbox are set up. */
    if (package_rockbox_only() && card_is_new_here(cid)) {
        logline("conduit: first Rockbox setup on this Y2; running onboarding");
        onboarding_ask_name_and_finish(p, in);
        card_mark_announced();
        return;
    }
    if (!cid[0] || card_announced(cid)) {
        /* A known card: no "Setup found" and no Wi-Fi offer on every start
         * (Settings > Wi-Fi stays one press away). */
        logline("conduit: microSD %s known; no setup notice", cid[0] ? cid : "(no CID)");
        card_setup_announced = 1;
        return;
    }
    /* A card set up before, in this Y2 or another, or before this Y2's
     * storage was erased: its name, settings and Wi-Fi were restored with its
     * profile, so there is nothing to ask. Start its iPod, as every other
     * time the Y2 is turned on. */
    int idx = system_index(onboarding_target_firmware());
    card_setup_announced = 1;
    card_mark_announced();
    logline("conduit: set-up card found (\"%s\", profile %d); %s", vpod_name_cache, profile,
            full_selector() ? "showing the selector without questions" : "starting without questions");
    if (!full_selector() && idx >= 0 && guest_ready_for_mode(SYSTEMS[idx].mode))
        onboarding_next = idx;
}

/* Settings > Reset: set the player up again at any time. "Set up again"
 * runs onboarding now with every question (name, Wi-Fi, the firmware's setup,
 * then Start) and keeps the card, its music and the saved Wi-Fi networks;
 * backing out of the name question changes nothing. "Erase microSD Card" is
 * the full reset (card_reset_page): it restarts the player, erases the card
 * and sets it up as new. Returns the system the finish page started, or -1. */
static int reset_page(struct panel *p, struct inputs *in)
{
    if (screen_lock_require(p, in, 0, "Reset") != 1)
        return -1;
    struct menu m = {0};
    m.n = 0;
    m.title = "Reset";
    menu_add(&m, "Set up again", "Keeps music", ROW_TOOL, 0);
    if (access(SPLIT_TOOL, X_OK) == 0 && access("/usr/sbin/mkfs.exfat", X_OK) == 0)
        menu_add(&m, "Erase microSD Card", "Erases music", ROW_TOOL, 1);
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
    if (text_entry_ex(p, in, "iPod name", "iTunes shows this name.",
                      name, sizeof name, 0, name) <= 0)
        return;
    trim_name(name);
    if (!name[0])
        return;
    if (run_vpod_name_set(name) == 0) {
        snprintf(vpod_name_cache, sizeof vpod_name_cache, "%s", name);
        vpod_name_known = 1;
        profile_save_host();
        message_render(p, IR_SYM_DONE, "iPod name",
                       "Your iPod has a new name\n\niTunes shows it the next time you sync.");
    } else {
        message_render(p, IR_SYM_ALERT, "iPod name",
                       "The name wasn't saved. Try again.");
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
             "Your computer shows this name for the drive.%s",
             drive_is_mac() ? "" : " Up to 11 letters.");
    if (text_entry_ex(p, in, "Drive label", text, label, sizeof label, 0, label) <= 0)
        return;
    trim_name(label);
    if (!label[0]) {
        message_render(p, IR_SYM_ALERT, "Drive label", "Type a name first.");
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
            message_render(p, IR_SYM_DONE, "Drive label",
                           "Your computer shows the new name the next time you connect.");
            page_wait(in);
            return;
        }
    }
    message_render(p, IR_SYM_ALERT, "Drive label",
                   "The name wasn't saved. Try again.");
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
    if (!confirm_page(p, in, IR_SYM_SYNC, "Install Firefox",
                      "Firefox needs 1.5 GB free on the microSD card. You can open it from the desktop.",
                      "Install"))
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
             rc == 0 ? "Firefox is installed." : "Firefox didn't install.",
             tail[0] ? " " : "", tail);
    logline("conduit: firefox: %s", out);
    message_render(p, rc ? IR_SYM_ALERT : IR_SYM_DONE, "Install Firefox", text);
    page_wait(in);
}

/* After a start that worked on the card (S02iridium-split): show how it went,
 * once. First-run still holds its answers in the pending file, so onboarding
 * continues or reports an unfinished setup; a Settings change has no pending
 * file and shows this result. Match the ready heading exactly: "Your card
 * isn't set up" shares the old 13-character prefix and is a failure. */
static void storage_result(struct panel *p, struct inputs *in)
{
    char text[300] = {0};
    int fd = open(SPLIT_RESULT, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    ssize_t n = read(fd, text, sizeof(text) - 1);
    close(fd);
    while (n > 0 && text[n - 1] == '\n')
        text[--n] = 0;
    int prepared = n > 0 && (!strncmp(text, "Your card is ready", 18) ||
                             !strncmp(text, "Restart your Y2", 15));
    card_stage_prepared = prepared;
    int ok = prepared
        || (n > 0 && !strncmp(text, "Your card is erased", 19))
        || (n > 0 && !strncmp(text, "Nothing was changed", 19));
    /* While setup is pending, leave the result file for onboarding_run to read
     * on every start; onboarding_finish moves it aside once setup is done. */
    if (n > 0 && !pending_exists()) {
        result_page(p, in, ok, "microSD Card", text);
        rename(SPLIT_RESULT, SPLIT_RESULT ".seen");
    }
}

/* Tools > Install iPod software: the IPSW files on the SD card (copied there
 * over MTP), and the previous software when one is kept. Choosing one runs
 * iridium-ipsw-install and shows its one-line result. */
static void ipsw_page(struct panel *p, struct inputs *in)
{
    char list[2048], files[16][160];
    struct menu m = {0};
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
        message_render(p, IR_SYM_INFO, "Install iPod software",
                       "Copy an iPod software file (.ipsw) from your computer to the microSD card, "
                       "then come back here.");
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
    message_render(p, IR_SYM_INFO, "Install iPod software", result[0] ? last_line(result) : "The software didn't install. Try again.");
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

/* Let the owner choose the Rockbox build for the slot and save it. Returns
 * the chosen system, or -1 after Back, which changes nothing. The build's
 * files are checked when it starts (iridium-rbupdate --check), not here. */
static int rockbox_build_page(struct panel *p, struct inputs *in)
{
    static struct menu m;
    int sel = 0, current = rockbox_slot_chosen(), slot = rockbox_slot();
    memset(&m, 0, sizeof m);
    m.title = "Rockbox Build";
    for (int i = 0; i < N_SYSTEMS; i++) {
        if (!rockbox_id(i))
            continue;
        if (i == slot)
            sel = m.n;
        menu_add(&m, SYSTEMS[i].label, i == current ? "Current" : SYSTEMS[i].detail, ROW_TOOL, i);
    }
    menu_add(&m, "Music, playlists and photos stay", NULL, ROW_NOTE, 0);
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
    int pick = m.rows[sel].arg;
    char text[40];
    snprintf(text, sizeof text, "%s\n", rockbox_id(pick));
    if (write_text_atomic(ROCKBOX_SLOT_FILE, text) != 0) {
        result_page(p, in, 0, "Rockbox Build", "That didn't work. Try again.");
        return -1;
    }
    logline("conduit: Rockbox build set to %s", rockbox_id(pick));
    return pick;
}

/* Cycle Appearance mode: Auto (Dark/Light by sundown) -> Dark -> Light -> Auto. */
static void toggle_theme_mode(void)
{
    const char *cur = iridium_theme_mode();
    const char *next = strcmp(cur, "auto") == 0 ? "dark"
                     : strcmp(cur, "dark") == 0 ? "light" : "auto";
    iridium_theme_set(next);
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

/* The front end sent the card here and set-up found nothing to ask. Start the
 * iPod again: the card may only have needed its repair. When it comes back
 * within a minute the card itself is the trouble, so offer the one thing that
 * helps. Returns the system to start, or -1 for the menu. */
static int card_try_again(struct panel *p, struct inputs *in, int system)
{
    static const struct ui_hint setup[] = {{UG_OK, "Set Up"}, {UG_BACK, "Not Now"}};
    static long long tried;
    char sd[32], text[200];
    if (system < 0 || !sd_block_name(sd, sizeof sd) || !vpod_drive_ready())
        return -1;                      /* the owner chose to go on without */
    if (!tried || now_ms() - tried > 60000) {
        tried = now_ms();
        return system;
    }
    tried = 0;
    snprintf(text, sizeof text, "%s can't use this card\n\nSet it up again to use it with your iPod. "
             "That erases what is on it.", system_name(system));
    message_render_hints(p, IR_SYM_CARD, "microSD Card", text, setup, 2);
    if (page_wait(in) != KEY_ENTER)
        return -1;
    card_make_ready(p, in);
    return onboarding_take();
}

static int selector(struct panel *p, struct inputs *in, int allow_timeout, int open_packages, int open_extras)
{
    struct menu m = {0};
    int screen = open_packages ? SCREEN_PACKAGES : open_extras ? SCREEN_TOOLS : SCREEN_HOME;
    struct { int screen, sel; } back[8];    /* where Menu goes, innermost last */
    int depth = 0;
    /* The front end could not use the card (start_setup in podium-emulator.c):
     * look at it afresh. Any other request opens on vPod Drive instead of
     * Home. */
    int card_request = 0;
    FILE *request = fopen("/run/podium/setup-request", "re");
    if (request) {
        char what[16] = "";
        card_request = fgets(what, sizeof what, request) && !strncmp(what, "card", 4);
        fclose(request);
        unlink("/run/podium/setup-request");
        if (card_request)
            onboarding_offered = 0;
        else
            screen = SCREEN_SETUP;
    }
    int remembered = mode_remembered();
    long long started_ms = now_ms();
    int touched = 0;

    conduit_wheel_start();
    key_press_reset();

    if (ui_open(p) < 0)
        return remembered >= 0 ? remembered : 0;
    backlight_menu();
    /* A locked host menu does not count down or auto-start a guest. */
    int host_locked = ir_pwr_locked();
    if (screen_lock_require(p, in, 1, "Screen Lock") != 1)
        return -1;
    if (!open_packages && !open_extras) {
        card_profile_changed();
        onboarding_run(p, in);
        int ob = onboarding_take();
        if (card_request && ob == -1)
            ob = card_try_again(p, in, remembered);
        if (ob >= 0)
            return ob;                      /* setup ended with Start */
        if (ob == ONBOARDING_MENU || card_request)
            allow_timeout = 0;              /* the owner asked for the menu */
    }
    allow_timeout = allow_timeout && access(AUTOBOOT_FILE, F_OK) == 0;
    menu_build(&m, screen);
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
        if (ir_pwr_locked() != host_locked) {
            host_locked = ir_pwr_locked();
            counting = 0;
        }
        if (host_locked)
            counting = 0;
        long long left = deadline - now_ms();
        if (counting && left <= 0)
            return m.rows[sel].arg;
        /* With auto-start on, a key that reports stuck (no press was ever
         * seen) must not stop the boot; once the user touches anything,
         * the screen waits for them. A locked screen never auto-starts. */
        if (!counting && !touched && allow_timeout && remembered >= 0 &&
            !host_locked && guest_ready_for_mode(SYSTEMS[remembered].mode) &&
            now_ms() - started_ms >= SELECT_FAILSAFE_MS)
            return remembered;
        if (screen == SCREEN_HELP)
            help_render(p, sel);
        else
            menu_render(p, &m, sel, counting ? (int)((left + 999) / 1000) : -1,
                        counting ? (int)(left * 1000 / SELECT_TIMEOUT_MS) : 0);

        if (access(USB_CABLE_ASK, F_OK) == 0 && access(USB_CABLE_ANSWER, F_OK) != 0) {
            counting = 0;
            usb_cable_ask(p, in);
            continue;
        }
        int key = key_press(in, counting ? 50 : 1000);
        if (key == -2 || wake_next_mode)
            return -2;
        if (key < 0)
            return -1;
        if (key == 0) {
            /* A card swapped while the menu is open: adopt it like a boot. */
            if (!open_packages && card_profile_changed()) {
                if (screen_lock_require(p, in, 1, "Screen Lock") != 1)
                    return -1;
                onboarding_run(p, in);
                int ob = onboarding_take();
                if (ob >= 0)
                    return ob;
                menu_build(&m, screen);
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
            else if (key == KEY_BACK || key == KEY_ENTER)
                goto go_back;
            continue;
        }
        if (key == KEY_UP || key == KEY_PAGEUP) {
            sel = menu_step(&m, sel, -1);
        } else if (key == KEY_DOWN || key == KEY_PAGEDOWN) {
            sel = menu_step(&m, sel, 1);
        } else if (key == KEY_BACK) {
go_back:
            if (screen != SCREEN_HOME) {
                static uint32_t slide_from[IR_UI_W * IR_UI_H];
                int from_screen = screen, from_split = m.split;
                if (from_screen != SCREEN_HELP)
                    memcpy(slide_from, ui.back, sizeof slide_from);
                screen = depth ? back[depth - 1].screen : SCREEN_HOME;
                menu_build(&m, screen);
                sel = depth ? back[--depth].sel : menu_step(&m, -1, 1);
                if (sel >= m.n)
                    sel = m.n - 1;
                if (from_screen != SCREEN_HELP && screen != SCREEN_HELP)
                    menu_slide(p, slide_from, &m, sel, from_split, 0);
            }
        } else if (key == KEY_ENTER) {
            struct row *r = &m.rows[sel];
            if (!r->enabled) {
                message_render(p, IR_SYM_ALERT, r->label, r->reason ? r->reason : "Not available.");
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
                int sys = r->arg;
                /* Set-up was left without choosing a Rockbox build: ask now. */
                if (rockbox_id(sys) && rockbox_choices() > 1 && rockbox_slot_chosen() < 0 &&
                    (sys = rockbox_build_page(p, in)) < 0)
                    continue;
                if (mode_is_rockbox(SYSTEMS[sys].mode) && drive_is_mac()) {
                    rockbox_fat32_setup(p, in);
                    if (wake_next_mode)
                        return -2;
                    if (stop_requested)
                        return -1;
                    int ob = onboarding_take();
                    if (ob >= 0)
                        return ob;
                    continue;
                }
                if (!guest_ready_for_mode(SYSTEMS[sys].mode)) {
                    card_make_ready(p, in);
                    if (wake_next_mode)
                        return -2;
                    if (stop_requested)
                        return -1;
                    int ob = onboarding_take();
                    if (ob >= 0)
                        return ob;
                    if (!guest_ready_for_mode(SYSTEMS[sys].mode))
                        continue;
                }
                /* The desktop asks who is using it before it starts. */
                if (!strcmp(SYSTEMS[sys].mode, "desktop")) {
                    int ok = desktop_login(p, in, desktop_user, sizeof(desktop_user));
                    if (ok < 0)
                        return -1;
                    if (!ok)
                        continue;
                }
                return sys;
            }
            if (r->kind == ROW_OPEN) {
                static uint32_t slide_from[IR_UI_W * IR_UI_H];
                int from_screen = screen, from_split = m.split;
                if (from_screen != SCREEN_HELP)
                    memcpy(slide_from, ui.back, sizeof slide_from);
                if (depth < (int)(sizeof back / sizeof back[0])) {
                    back[depth].screen = screen;
                    back[depth++].sel = sel;
                }
                screen = r->arg;
                if (screen == SCREEN_HELP) {
                    sel = 0;
                } else {
                    menu_build(&m, screen);
                    sel = menu_step(&m, -1, 1);
                    if (from_screen != SCREEN_HELP)
                        menu_slide(p, slide_from, &m, sel, from_split, 1);
                }
            } else if (r->kind == ROW_TWEAK) {
                int at = sel;
                if (tweak_toggle(r->arg) == 0) {
                    menu_build(&m, screen);
                    if (at < m.n)
                        sel = at;
                } else {
                    message_render(p, IR_SYM_ALERT, "Tweaks", "That tweak could not be changed. Check the package and try again.");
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
                else if (r->arg == TOOL_USB)
                    run_radio_page(in, "usb");
                else if (r->arg == TOOL_GUEST_MODES)
                    run_radio_page(in, "guest-modes");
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
                else if (r->arg == TOOL_REPRISEOS) {
                    /* The RepriseOS toggle: what the iPod Classic row boots.
                     * Applies at the next guest start. */
                    write_setting(IRIDIUM_STATE "/repriseos",
                                  file_flag_on(IRIDIUM_STATE "/repriseos", 1) ? "0\n" : "1\n");
                }
                else if (r->arg == TOOL_VNC)
                    flag_set(IRIDIUM_STATE "/vnc-off", access(IRIDIUM_STATE "/vnc-off", F_OK) != 0);
                else if (r->arg == TOOL_VNC_MODE)
                    toggle_desktop_vnc_mode();
                else if (r->arg == TOOL_VNC_SHOW)
                    vnc_page(p, in);
                else if (r->arg == TOOL_DESKTOP_PASSWORD)
                    desktop_password_page(p, in);
                else if (r->arg == TOOL_FORMAT_WIN)
                    format_page(p, in, 0);
                else if (r->arg == TOOL_FORMAT_MAC)
                    format_page(p, in, 1);
                else if (r->arg == TOOL_CARD_RESET)
                    card_reset_page(p, in);
                else if (r->arg >= TOOL_RB_UPDATE)
                    rb_update_page(p, in, r->arg - TOOL_RB_UPDATE);
                else if (r->arg == TOOL_REPRISE_UPDATE)
                    reprise_update_page(p, in);
                else if (r->arg == TOOL_SETUP_RESET)
                    setup_reset_page(p, in);
                else if (r->arg == TOOL_UPDATE_EXTENSIONS)
                    update_extensions_page(p, in);
                else if (r->arg == TOOL_REPRISE_EXTENSIONS) {
                    int st = extras_catalog_page(p, in, "extension", "RepriseOS Extensions");
                    if (st >= 0)
                        return st;
                }
                else if (r->arg == TOOL_REPRISE_APPS) {
                    int st = extras_catalog_page(p, in, "app", "RepriseOS Apps");
                    if (st >= 0)
                        return st;
                }
                else if (r->arg == TOOL_REPRISE_GAMES) {
                    int st = extras_catalog_page(p, in, "game", "RepriseOS Games");
                    if (st >= 0)
                        return st;
                }
                else if (r->arg == TOOL_GAMES) {
                    int st = extras_catalog_page(p, in, "clickwheel", "Click-wheel Games");
                    if (st >= 0)
                        return st;
                }
                else if (r->arg == TOOL_REPAIR)
                    repair_page(p, in);
                else if (r->arg == TOOL_IRIDIUM_UPDATE)
                    about_page(p, in, ABOUT_UPDATE);
                else if (r->arg == TOOL_ABOUT)
                    about_page(p, in, 0);
                else if (r->arg == TOOL_POWER)
                    power_off_page(p, in);
                else if (r->arg == TOOL_RESET) {
                    int start = reset_page(p, in);
                    if (start >= 0)
                        return start;          /* setup ended with Start */
                }
                else if (r->arg == TOOL_FLAVOUR)
                    flavour_page(p, in);
                else if (r->arg == TOOL_ROCKBOX_SLOT)
                    (void)rockbox_build_page(p, in);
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
                    message_render(p, st ? IR_SYM_ALERT : IR_SYM_DONE, "Tweaks", st == 0
                        ? "Installed. Start the iPod system to apply."
                        : "No package was installed. Put .itweak files in SD Card/Tweaks and try again.");
                    page_wait(in);
                } else if (r->arg == TOOL_TWEAKS_APPLY) {
                    int st = run_tweaks("apply", NULL);
                    message_render(p, st ? IR_SYM_ALERT : IR_SYM_DONE, "Tweaks", st == 0
                        ? "Patch set rebuilt. Start the iPod system to apply it."
                        : "The patch set could not be rebuilt.");
                    page_wait(in);
                }
                if (r->arg == TOOL_NAME || r->arg == TOOL_LABEL ||
                    r->arg == TOOL_THEME)
                    profile_save_host();
                menu_build(&m, screen);    /* values may have changed */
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
static int reap_bg_emulator(void)
{
    if (bg_emulator_pid <= 0)
        return 0;
    int status = 0;
    pid_t done = waitpid(bg_emulator_pid, &status, WNOHANG);
    if (done == bg_emulator_pid || (done < 0 && errno == ECHILD)) {
        logline("conduit: background emulator %d finished (status 0x%x)",
                (int)bg_emulator_pid, status);
        bg_emulator_pid = 0;
        unlink(GUEST_STOPPING_FILE);
        profile_save_guest();
        if (access("/usr/bin/iridium-keychain", X_OK) == 0)
            system("/usr/bin/iridium-keychain save >/dev/null 2>&1");
        if (access("/usr/bin/iridium-vpod", X_OK) == 0)
            system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");
        return 1;
    }
    return 0;
}

static void wait_bg_emulator(struct panel *p)
{
    if (bg_emulator_pid <= 0 && access(GUEST_STOPPING_FILE, F_OK) != 0)
        return;
    reap_bg_emulator();
    if (bg_emulator_pid <= 0 && access(GUEST_STOPPING_FILE, F_OK) != 0)
        return;
    if (p && p->fd >= 0)
        busy_render(p, "Get More", "Finishing iPod Shutdown",
                    "Wait a moment before changing files.");
    for (int i = 0; i < 300; i++) {
        reap_bg_emulator();
        if (bg_emulator_pid <= 0 && access(GUEST_STOPPING_FILE, F_OK) != 0)
            break;
        usleep(50000);
    }
    if (bg_emulator_pid > 0) {
        logline("conduit: background emulator %d still stopping after 15s; waiting",
                (int)bg_emulator_pid);
        int status = 0;
        while (waitpid(bg_emulator_pid, &status, 0) < 0 && errno == EINTR)
            ;
        bg_emulator_pid = 0;
        unlink(GUEST_STOPPING_FILE);
        profile_save_guest();
    }
}

static int run_emulator(struct panel *p, const char *label)
{
    pid_t pid;
    int status;

    if (access(EMULATOR_PATH, X_OK) != 0)
        return 0;
    wait_bg_emulator(p);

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
        /* The hand-off stays alive while these checks run; the front end
         * replaces the logo with the guest's own screen when it starts. */
        (void)label;
        ir_boot_screen_loading_brand(ui.back, 1, 0);
        ui_present(p);
    }

    /* The guest's disk must have no other writer: MTP's view of it goes. */
    if (run_boot_step(p, 1, "Starting Storage", "/usr/bin/iridium-vpod unshare >/dev/null 2>&1",
                      NULL, 0) != 0)
        logline("conduit: the vPod drive's MTP folder did not unmount");
    /* Repair or seed the valid Preferences right before the guest starts, so
     * a fresh card never asks for the language again (seed, 2026-12-23). */
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        run_boot_step(p, 1, "Setting Up Connectivity", "/usr/bin/iridium-profile prefs >/dev/null 2>&1",
                      NULL, 0);
    /* Do not rewrite the disk's SysInfo here. The guest owns the disk's
     * identity; a write changes what the guest sees, touches
     * /data/podium/vpod-sync.stamp and drops the guest snapshot, so the next
     * start cold-boots into its "Device Preparation" library import over the
     * menus. The USB attach and `iridium-vpod sync` write the identity while
     * the guest is stopped; the direct front end has always skipped this. */
    /* A Mac pull without an eject leaves the volume's clean flag clear. Clean
     * the raw volume before the guest opens it; this is not an identity write
     * and does not touch the snapshot. */
    if (run_boot_step(p, 1, "Starting Storage",
                      "/usr/bin/podium-drive check >>/data/podium/logs/drive-check.log 2>&1",
                      NULL, 0) != 0)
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
        if (access(GUEST_STOPPING_FILE, F_OK) == 0 && access(EXTRAS_OPEN_FILE, F_OK) == 0) {
            bg_emulator_pid = pid;
            logline("conduit: Get More handoff — emulator %d stopping in background", (int)pid);
            break;
        }
        usleep(50000);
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
            strcmp(comm, "podium-reborn") == 0 || strcmp(comm, "podium-conduit") == 0) {
            if ((strcmp(comm, "podium-emulator") == 0 || strcmp(comm, "runner-y2") == 0) &&
                (bg_emulator_pid > 0 || access(GUEST_STOPPING_FILE, F_OK) == 0))
                continue;
            found = 1;
        }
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
        busy_render(p, title, "Erasing", "Keep your Y2 turned on.");
        if (run_capture(drive_is_mac() ? "/usr/bin/iridium-format-vpod --mac --yes 2>&1"
                                       : "/usr/bin/iridium-format-vpod --yes 2>&1", out, sizeof(out)) != 0) {
            logline("conduit: USB restore format failed: %s", out[0] ? last_line(out) : "unknown");
            message_render(p, IR_SYM_ALERT, title, out[0] ? last_line(out) : "The iPod wasn't erased.");
            sleep(2);
            return -1;
        }
        profile_forget_guest();
    }
    const char *cmd = reprise_online_update() && iridium_online() ? reprise_update_cmd()
                    : reprise_sync_tool() ? "/usr/bin/iridium-reprise-sync apply 2>&1" : NULL;
    if (!cmd) {
        logline("conduit: USB %s: no RepriseOS installer available", restore ? "restore" : "update");
        message_render(p, IR_SYM_ALERT, title, "RepriseOS isn't on this Y2.");
        sleep(3);
        return -1;
    }
    if (run_progress(p, title, cmd, out, sizeof(out)) != 0) {
        /* Latest fetch failed: keep the player usable with the packaged set. */
        if (cmd == reprise_update_cmd() && reprise_sync_tool() &&
            run_progress(p, title, "/usr/bin/iridium-reprise-sync apply 2>&1", out, sizeof(out)) == 0) {
            logline("conduit: USB %s used the packaged RepriseOS after the download failed",
                    restore ? "restore" : "update");
        } else {
            logline("conduit: USB %s install failed: %s", restore ? "restore" : "update",
                    out[0] ? last_line(out) : "unknown");
            message_render(p, IR_SYM_ALERT, title, out[0] ? last_line(out) : "RepriseOS didn't install.");
            sleep(3);
            return -1;
        }
    }
    logline("conduit: USB %s installed latest RepriseOS", restore ? "restore" : "update");
    if (!restore)
        profile_save_guest();
    busy_render(p, title, "Restarting", NULL);
    sleep(1);
    return 0;
}

/* Entry point: prepare state, draw, then serve input until terminated. */
/* Keep the guest volume's extension set equal to the body's seeded set.
 * A body swapped without its extensions left older UI extensions on the
 * volume and wedged the guest UI (Cover Flow, or a selection after playing
 * to the end of the queue, 2026-12-15). At conduit start no guest runs. */
static void reprise_seed_sync(struct panel *p, int apple)
{
    if (!reprise_sync_tool() || access("/data/podium/guest/classic/extensions", F_OK) != 0)
        return;
    char out[256] = "";
    int rc = run_boot_step(p, apple, "Setting Up Connectivity",
                           "/usr/bin/iridium-reprise-sync ensure 2>&1", out, sizeof out);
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
    /* The card's settings and the extension check take a few seconds: they
     * pass under the animated start-up throbber (the wordmark for Full, the
     * Apple logo for a single-firmware package). */
    int boot_apple = xp_single[0] != '\0';
    if (panel.fd >= 0 && ui_open(&panel) == 0) {
        ir_boot_screen_loading_brand(ui.back, boot_apple, 0);
        ui_present(&panel);
    }

    unlink(USB_RESTORE_REQ);
    unlink(USB_UPDATE_REQ);
    inputs_open(&in);
    /* Remember whether the inserted card already carried a profile, so a
     * fresh card still gets the Wi-Fi offer after restore seeds it. */
    card_profile_at_boot = card_has_profile();
    /* Load the inserted card's profile (host settings, guest prefs, Wi-Fi and
     * Bluetooth secrets) before naming/onboarding runs. */
    if (access("/usr/bin/iridium-profile", X_OK) == 0)
        run_boot_step(&panel, boot_apple, "Starting Storage",
                      "/usr/bin/iridium-profile restore >/dev/null 2>&1", NULL, 0);
    else if (access("/usr/bin/iridium-keychain", X_OK) == 0)
        run_boot_step(&panel, boot_apple, "Starting Storage",
                      "/usr/bin/iridium-keychain restore >/dev/null 2>&1", NULL, 0);
    reprise_seed_sync(&panel, boot_apple);
    if (access("/usr/bin/iridium-vpod", X_OK) == 0)
        run_boot_step(&panel, boot_apple, "Starting Storage",
                      "/usr/bin/iridium-vpod screenshots >/dev/null 2>&1", NULL, 0);

    /* Selector, then the chosen guest; a guest that exits returns here. */
    for (int first = 1; !stop_requested; first = 0) {
        /* Auto-start on and a remembered system: go straight there. The
         * selector is for choosing; with a choice already stored there is
         * nothing to ask. A key the hardware reports on its own, without a
         * press, would otherwise pick a different system on every boot. */
        systems_scan();                     /* builds installed since the last time appear */
        int remembered = mode_remembered();
        if (remembered >= 0 && rockbox_id(remembered))
            remembered = rockbox_slot();    /* the build may have been changed since */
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
        int single = single_system();
        int onboarded = -1;
        if (first && panel.fd >= 0 && ui_open(&panel) == 0) {
            storage_result(&panel, &in);
            if (unlink(ONBOARDING_FORCE_FILE) == 0)
                onboarding_force = 1;
            onboarding_run(&panel, &in);
            onboarding_force = 0;           /* one request, one time: backing out is an answer */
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
        int open_extras = unlink(EXTRAS_OPEN_FILE) == 0;
        if (open_extras) {
            autostart = -1;
            confirm = -1;
        }
        int choice = next >= 0 ? next
                     : confirm >= 0 ? confirm
                     : autostart >= 0 ? autostart
                     : selector(&panel, &in, first && onboarded != ONBOARDING_MENU, want_packages,
                                open_extras);
        conduit_wheel_stop();
        want_packages = 0;
        if (choice == -2) {
            wake_next_mode = 0;
            continue;
        }
        if (choice < 0)
            break;
        /* RepriseOS and Classic enforce _locked natively; gate non-OSOS
         * auto-starts (Rockbox, Linux, Desktop) before handing off the panel. */
        if (autostart >= 0 && choice == autostart &&
            strcmp(SYSTEMS[choice].mode, "reprise") != 0 &&
            strcmp(SYSTEMS[choice].mode, "classic") != 0 &&
            strcmp(SYSTEMS[choice].mode, "ipod") != 0 &&
            panel.fd >= 0 && ui_open(&panel) == 0 &&
            screen_lock_require(&panel, &in, 1, "Screen Lock") != 1)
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
        if (bg_emulator_pid == 0) {
            ir_pwr_host_enter();
            /* The guest owned the vPod drive while it ran: save its changed
             * settings back to the internal profile and the inserted card, and
             * save the Quick Menu's Wi-Fi/Bluetooth changes now. */
            profile_save_guest();
            if (access("/usr/bin/iridium-keychain", X_OK) == 0)
                system("/usr/bin/iridium-keychain save >/dev/null 2>&1");
            if (access("/usr/bin/iridium-vpod", X_OK) == 0)
                system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");
        }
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
    conduit_wheel_stop();
    for (int i = 0; i < in.count; i++)
        close(in.fd[i]);
    panel_close(&panel);
    logline("conduit: stopped");
    return 0;
}
