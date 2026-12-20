/*
 * podium-emulator -- the RetailOS runtime front end.
 *
 * This is the process the conduit starts at /usr/bin/podium-emulator. It owns
 * the panel and the input devices, starts the guest runtime as a child, and
 * carries the guest's 320x240 frames to the Y2's 480x360 panel with a fixed
 * 1.5x bilinear scale. Wheel detents and the five navigation buttons are
 * translated into the one-byte key protocol the guest runtime expects.
 *
 * Inputs:
 *   argv[0]             this program
 *   argv[1]             framebuffer path (the conduit passes /dev/fb0)
 *   --seconds N         stop after N seconds (development only)
 *   --capture FILE      write the last panel frame as raw XRGB8888 on exit
 *   --no-runner         do not start a guest; only read frames from the FIFO
 *
 * Side effects:
 *   - maps /dev/fb0 and writes pixels to it;
 *   - reads /dev/input/event*, and writes key bytes to the guest's stdin;
 *   - creates a child process, its log and its run directory;
 *   - reads /sys/class/power_supply to forward battery state.
 *
 * Limits:
 *   - It forwards the guest's PCM to the selected output sink and discards it
 *     only when no sink can be started. It does not mix or route audio itself.
 *   - It accepts only 320x240 RGB565 guest frames. Any other geometry is
 *     reported once and dropped, because the scaler is built for exactly the
 *     Classic's 3:2 frame.
 *   - It does not execute guest instructions itself. The guest runtime is a
 *     separate program at /data/podium/guest/runner-y2; this front end can run
 *     without it (--no-runner) and shows a status screen instead.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "iridium-brightness.h"
#include "iridium-click.h"
#include "iridium-inputs.h"
#include "iridium-wheel-pad.h"
#include "keep_awake.h"
#include "iridium-gpu.h"
#include "iridium-overlay.h"
#include "iridium-theme.h"
#include "podium-config.h"
#include "podium-ui-font.h"
#include "snapshot_guard.h"
#include "wedge_guard.h"

#define SOURCE_WIDTH 320
#define SOURCE_HEIGHT 240
#define MAX_INPUTS 32

#define FRAME_HEADER 16u
#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */

#define DEFAULT_PANEL "/dev/fb0"
#define DEFAULT_RUNNER "/data/podium/guest/runner-y2"
#define DEFAULT_OSOS "/data/podium/guest/osos.bin"
/* Foreground guest selection. MODE_FILE holds "ipod", "rockbox" or
 * "rockbox:<id>" (another Rockbox build, in /data/podium/rb/<id>/); the boot
 * selector writes it. Rockbox is the iPod Video build's main image without
 * its 8-byte file header, so it loads at the DRAM base like retailOS. Each
 * guest keeps its snapshot in its own directory, so one can never resume
 * into the other's saved state. */
#define MODE_FILE "/data/podium/mode"
#define ROCKBOX_IMAGE "/data/podium/rb/rockbox.bin"
#define ROCKBOX_TMP "/data/podium/run/rockbox/"
#define CLASSIC_REPRISE "/data/podium/guest/classic/reprise.bin"
#define CLASSIC_OSOS    "/data/podium/guest/classic/osos-2.0.5.body"
#define CLASSIC_DISK_IMAGE "/media/sd/.vpod/classic-disk.img"
/* The owner's library as a Classic disk (built by tools/classic-real-view): a
 * view file holding the 4 KiB-block MBR, its size in bytes, and an extent map
 * that serves the firmware partition from the firmware image and the data
 * volume from the card's vPod partition. */
#define CLASSIC_VIEW_IMAGE   "/data/podium/classic-view/real/classic-view.img"
#define CLASSIC_VIEW_SIZE    "/data/podium/classic-view/real/classic-view.size"
#define CLASSIC_VIEW_EXTENTS "/data/podium/classic-view/real/classic.extents"
/* Settings > Advanced > USB over network: present the guest's USB on the
 * usbip-vudc virtual controller instead of the cabled one, so a computer can
 * attach it with `usbip` while the cable stays Linux's. */
#define USB_NETWORK_FLAG     "/data/podium/flags/manual/usb_network"
/* A debug identity for the guest's USB device: a serial distinct from the real
 * iPod's, so a host can see and drive both at the same time. */
#define DEBUG_SERIAL_FLAG    "/data/podium/flags/manual/debug_serial"

/* Boot-screen handover policy. The guest's first frames can be black while
 * its boot path runs; the status screen owns the panel until the guest has
 * painted, not merely until it has sent a frame. See fifo_message(). */
#define BOOT_FRAME_FRACTION    100u  /* 1% of the guest frame has pixels */
#define BOOT_VISIBLE_FRAMES    1     /* consecutive frames before handover */
#define BOOT_DARK_GRACE_S      30    /* then a small icon is enough */
#define BOOT_DARK_MIN_PIXELS   16
#define BOOT_HINT_S            45    /* say the guest has not drawn yet */
#define BOOT_PROGRESS_CREEP_TO  90
#define BOOT_PROGRESS_MIN       84
#define BOOT_PROGRESS_MAX       98
enum guest_mode { MODE_IPOD, MODE_ROCKBOX };
static enum guest_mode g_mode = MODE_IPOD;
static int g_classic = 0;
/* Classic mode "classic" runs Apple's unmodified 2.0.5 image; "reprise" runs
 * the RepriseOS body. Both use the Classic S5L8702 machine. */
static int g_classic_retail = 0;
/* The Rockbox build: its image and snapshot directory. The stock build uses
 * ROCKBOX_IMAGE and ROCKBOX_TMP; a build <id> uses /data/podium/rb/<id>/
 * rockbox.bin, its own snapshot directory, and its own /.rockbox-<id>
 * folder on the vPod drive (the runtime shows it to the build as /.rockbox,
 * ROCKBOX_ROOT). */
static char g_rockbox_image[128] = ROCKBOX_IMAGE;
static char g_rockbox_tmp[128] = ROCKBOX_TMP;
/* Display name and short subtitle for the active foreground system, matching
 * the labels shown in the Iridium boot selector. */
static char g_os_name[48] = "iPod";
/* The drive a running guest reads: the card's vPod partition or a drive file.
 * Empty when the guest runs on the generated folder disk, which has nothing
 * removable behind it. */
static char g_guest_drive[128];
/* When the drive was last found alive (the removal check runs every two
 * seconds; a raw read of one sector is cheap but not free on a card). */
static time_t drive_checked;
/* When the board's temperature was last read, and how many samples in a row
 * were above the stop threshold (see the thermal guard in the main loop). */
static time_t temp_checked;
#define THERMAL_LIMIT_MC 78000  /* 78 C: under the platform's own 80 C cap */
#define THERMAL_SAMPLES  3      /* three samples five seconds apart: 15 s */
static char g_os_detail[48] = "Retail OS";
static void logline(const char *fmt, ...);   /* the front end's log (defined below) */
static void guest_nice(int value);           /* scheduling weight (defined below) */
#define FRONT_NICE (-5)                      /* front end, and the sinks it forks */

/* Read the selected guest from PODIUM_MODE or MODE_FILE ("rockbox" selects
 * Rockbox; anything else, or nothing, the iPod software) and resolve the
 * human-readable system name and subtitle for status screens. */
static void mode_read(void)
{
    char text[64] = {0};
    const char *env = getenv("PODIUM_MODE");

    /* A folder name belongs to one guest at a time. A ROCKBOX_ROOT left in the
     * environment by an earlier start (a shell, a service script) would show
     * another build's /.rockbox to this one, which is the contamination the
     * per-build folder exists to stop; only the branch below sets it again. */
    unsetenv("ROCKBOX_ROOT");
    if (env) {
        snprintf(text, sizeof(text), "%s", env);
    } else {
        int fd = open(MODE_FILE, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            ssize_t n = read(fd, text, sizeof(text) - 1);
            close(fd);
            if (n > 0) text[n] = 0;
        }
    }
    text[strcspn(text, "\r\n")] = 0;
    g_classic = 0;
    g_classic_retail = 0;
    g_mode = strncmp(text, "rockbox", 7) == 0 ? MODE_ROCKBOX : MODE_IPOD;
    if (g_mode == MODE_IPOD) {
        if (!strcmp(text, "reprise") || !strcmp(text, "classic") || !strcmp(text, "ipod:classic")) {
            g_classic = 1;
            g_classic_retail = strcmp(text, "reprise") != 0;
            snprintf(g_os_name, sizeof(g_os_name), g_classic_retail ? "iPod Classic" : "RepriseOS");
            snprintf(g_os_detail, sizeof(g_os_detail), g_classic_retail ? "Retail OS 2.0.5" : "OS 2.0.5");
            return;
        }
        /* A plain "ipod" selection is the Classic guest whenever its image is
         * installed: the project targets the 6G/7G software, and falling
         * through here would start the Video OS image instead. A Video-only
         * install keeps the older behaviour because the access() fails. */
        if (access(CLASSIC_REPRISE, R_OK) == 0) {
            g_classic = 1;
            snprintf(g_os_name, sizeof(g_os_name), "iPod");
            snprintf(g_os_detail, sizeof(g_os_detail), "Classic 2.0.5");
            return;
        }
        if (access(CLASSIC_OSOS, R_OK) == 0) {
            g_classic = 1;
            g_classic_retail = 1;
            snprintf(g_os_name, sizeof(g_os_name), "iPod Classic");
            snprintf(g_os_detail, sizeof(g_os_detail), "Retail OS 2.0.5");
            return;
        }
        int idfd = open("/data/podium/guest/identity", O_RDONLY | O_CLOEXEC);
        if (idfd >= 0) {
            char ib[32] = {0};
            ssize_t r = read(idfd, ib, sizeof(ib) - 1);
            close(idfd);
            if (r > 0 && (!strncmp(ib, "classic", 7) || !strncmp(ib, "real", 4)))
                g_classic = 1;
        }
        snprintf(g_os_name, sizeof(g_os_name), "iPod");
        snprintf(g_os_detail, sizeof(g_os_detail), g_classic ? "Classic 2.0.5" : "Retail OS");
        return;
    }
    snprintf(g_os_name, sizeof(g_os_name), "Rockbox");
    snprintf(g_os_detail, sizeof(g_os_detail), "Version 4.0");
    if (text[7] == ':' && text[8]) {
        const char *id = text + 8;
        char image[128], label_path[160], mach_path[160], lbuf[96] = {0}, root[64];
        /* An id is a plain folder name: letters, digits and '-' only, so a
         * mode file can never point outside /data/podium/rb/. */
        if (strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(id) || strlen(id) > 32) {
            logline("mode: bad Rockbox build name \"%s\"; the stock build starts", id);
            return;
        }
        snprintf(image, sizeof(image), "/data/podium/rb/%s/rockbox.bin", id);
        if (access(image, R_OK) != 0) {
            logline("mode: %s is not installed; the stock build starts", image);
            return;
        }
        snprintf(mach_path, sizeof(mach_path), "/data/podium/rb/%s/classic", id);
        if (!strcmp(id, "ipod6g") || !strncmp(id, "classic", 7) || access(mach_path, F_OK) == 0)
            g_classic = 1;
        snprintf(g_rockbox_image, sizeof(g_rockbox_image), "%s", image);
        snprintf(g_rockbox_tmp, sizeof(g_rockbox_tmp), "/data/podium/run/rockbox-%s/", id);
        snprintf(root, sizeof(root), ".rockbox-%s", id);
        setenv("ROCKBOX_ROOT", root, 1);     /* inherited by the runtime */

        snprintf(g_os_name, sizeof(g_os_name), "%s", id);
        snprintf(g_os_detail, sizeof(g_os_detail), "Rockbox build");
        snprintf(label_path, sizeof(label_path), "/data/podium/rb/%s/label", id);
        int lfd = open(label_path, O_RDONLY | O_CLOEXEC);
        if (lfd >= 0) {
            ssize_t got = read(lfd, lbuf, sizeof(lbuf) - 1);
            close(lfd);
            if (got > 0) {
                lbuf[got] = 0;
                char *nl = strpbrk(lbuf, "\r\n");
                if (nl) {
                    *nl++ = 0;
                    nl += strspn(nl, "\r\n");
                    nl[strcspn(nl, "\r\n")] = 0;
                    if (nl[0])
                        snprintf(g_os_detail, sizeof(g_os_detail), "%s",
                                 strcmp(nl, "ROCKBOX BUILD") == 0 ? "Rockbox build" : nl);
                }
                if (lbuf[0])
                    snprintf(g_os_name, sizeof(g_os_name), "%s", lbuf);
            }
        }
        logline("mode: Rockbox build %s (%s)", id, g_os_name);
    }
}
/* The firmware partition with its image directory in the 512-byte-sector
 * layout the virtual disk presents (poc/make-firmware-bin.py). The raw
 * 5.5G partition places every image 0x600 bytes early for that layout, so
 * retailOS cannot find its fonts in rsrc and restarts before the display. */
#define DEFAULT_FIRMWARE "/data/podium/guest/firmware.bin"
#define DEFAULT_DISK "/data/podium/disk"
/* The vPod drive's path, written by S90conduit from "podium-drive path": the
 * card's vPod partition or the drive file. */
#define VPOD_DRIVE_FILE "/run/podium-drive"
/* Present once a computer has synced the drive (podium-usbd writes it when
 * disk mode ends). Until then the guest keeps the folder disk with the
 * library built from the card's Music folder, so a new drive, still empty,
 * does not hide the owner's music. */
#define VPOD_DRIVE_IN_USE "/data/podium/drive-in-use"
#define GPU_PRESENTER_FLAG "/data/iridium/gpu-presenter"
#define EXTRA_RAM_FLAG "/data/iridium/extra-ram"

/* Persistent performance flags. Extra Classic RAM defaults ON for the
 * enhanced runtime. The Lima GPU presenter defaults OFF: on the Y2 it took
 * 430-600 ms per frame against 28 ms for the CPU scaler (2026-12-20 live log)
 * and flooded the kernel with LIMA page faults. Only an explicit "1", "on",
 * "yes" or "true" turns a flag on (or, for a default-on flag, an explicit
 * "0", "off", "no" or "false" turns it off). */
static int flag_enabled(const char *path, int on_by_default)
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
/* Written at the start of every library sync, including a sync that fails or
 * is interrupted. The drive's own mtime is useless for a block device, so a
 * half-built library must still invalidate a snapshot from before it. */
#define VPOD_SYNC_STAMP "/data/podium/vpod-sync.stamp"
/* Written by iridium-vpod when the shared volume is HFS+. Rockbox has no
 * HFS+ driver, so a Rockbox guest keeps the generated folder volume until a
 * virtual view is available; the retail software can use the drive. */
#define VPOD_DRIVE_MAC "/data/podium/drive-mac"
/* First sector of the card when its library was last indexed. A mismatch
 * means a different card is present, even at the same device path. */
#define VPOD_DRIVE_BOOT "/data/podium/drive-boot"
#define VPOD_SYNC_LOCK "/run/iridium/vpod-sync.lock"
/* A read-only mount of the same Mac-formatted volume. Rockbox has no HFS+
 * driver, so the runtime builds its own FAT view from this folder. */
#define HFS_VIEW "/run/iridium/hfs-ro"
/* The journal iridium-rbroot leaves while a USB export has moved the drive's
 * /.rockbox to the fork the computer asked for (podium-usb applies it when the
 * drive goes on USB and restores it when disk mode ends). */
#define RB_USB_SWAP "/data/podium/rb-usb-swap.state"
/* Image patches for the installed iPod firmware (runtime IMAGE_PATCHES).
 * The tweak store composes a second file from the stock hooks plus enabled
 * packages; it takes priority when present so disabling a tweak can simply
 * remove the file and return to the stock list. */
#define DEFAULT_PATCHES "/data/podium/guest/osos.patches"
#define TWEAK_PATCHES "/data/podium/guest/osos.tweaks.patches"
/* The iPod model this player presents, for messages about its own hardware:
 * the guest's identity file names the model the firmware wears. Returns a
 * static string; never NULL. */
static const char *model_name(void)
{
    static char name[32] = "iPod";
    static int read_once;
    if (!read_once) {
        read_once = 1;
        FILE *f = fopen("/data/podium/guest/identity", "re");
        if (f) {
            char id[32] = "";
            if (fgets(id, sizeof id, f)) {
                id[strcspn(id, "\r\n")] = 0;
                if (!strcmp(id, "video55")) snprintf(name, sizeof name, "iPod Video 5.5G");
                else if (!strcmp(id, "classic7")) snprintf(name, sizeof name, "iPod Classic 7G");
                else if (!strcmp(id, "classic6")) snprintf(name, sizeof name, "iPod Classic 6G");
                else if (!strcmp(id, "real") || !strcmp(id, "classic65"))
                    snprintf(name, sizeof name, "iPod Classic");
            }
            fclose(f);
        }
    }
    return name;
}

/* The board's hottest thermal zone in millidegrees, or 0 when no zone can be
 * read. Inputs: none. Side effects: opens and reads each zone's temp file.
 * The platform throttles at 80 C; the front end acts below that, because a
 * guest at full clock for minutes is what reaches it. */
static int board_temp_mc(void)
{
    int worst = 0;
    for (int i = 0; i < 8; i++) {
        char path[64], buf[32];
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", i);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        ssize_t n = read(fd, buf, sizeof buf - 1);
        close(fd);
        if (n <= 0)
            continue;
        buf[n] = 0;
        int v = atoi(buf);
        if (v > worst) worst = v;
    }
    return worst;
}

/* 1 while the drive answers a read of its first sector. A pulled card leaves
 * the block node behind on many kernels and only fails on access, so the
 * presence of the path proves nothing; the read is what the guest does. */
static int drive_alive(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    uint8_t sector[512];
    ssize_t got = pread(fd, sector, sizeof sector, 0);
    close(fd);
    return got > 0;
}

/* Ask podium-drive for the live card's path and cache it in VPOD_DRIVE_FILE.
 * S90conduit writes that file once at boot; when a card is inserted later the
 * cached path is missing or points at a card that is gone. */
static int drive_refresh_path(char *out, size_t size)
{
    int pfd[2];
    pid_t pid;
    int status = 0;
    char buf[160];
    size_t used = 0;
    ssize_t n;

    if (pipe(pfd) < 0)
        return 0;
    pid = fork();
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execl("/usr/bin/podium-drive", "podium-drive", "path", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) {
        close(pfd[0]);
        return 0;
    }
    while (used + 1 < sizeof buf) {
        n = read(pfd[0], buf + used, sizeof buf - 1 - used);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    close(pfd[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return 0;
    buf[used] = 0;
    while (used && (buf[used - 1] == '\n' || buf[used - 1] == '\r' ||
                    buf[used - 1] == ' ' || buf[used - 1] == '\t'))
        buf[--used] = 0;
    if (!buf[0] || strlen(buf) + 1 > size || !drive_alive(buf))
        return 0;
    snprintf(out, size, "%s", buf);
    {
        char tmp[128], line[160];
        snprintf(tmp, sizeof tmp, "%s.tmp", VPOD_DRIVE_FILE);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            int len = snprintf(line, sizeof line, "%s\n", out);
            ssize_t w = write(fd, line, (size_t)len);
            close(fd);
            if (w != len || rename(tmp, VPOD_DRIVE_FILE) < 0)
                unlink(tmp);
        }
    }
    return 1;
}

static size_t read_boot_sector(const char *path, unsigned char *buf)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    size_t got = 0;

    if (fd < 0)
        return 0;
    while (got < 512) {
        ssize_t n = read(fd, buf + got, 512 - got);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    return got;
}

/* 1 when the card's first sector matches the one saved at the last sync. */
static int drive_boot_matches(const char *path)
{
    unsigned char now[512], saved[512];
    size_t a = read_boot_sector(path, now);
    size_t b = read_boot_sector(VPOD_DRIVE_BOOT, saved);
    return a > 0 && a == b && memcmp(now, saved, a) == 0;
}

/* Read the vPod drive's path from VPOD_DRIVE_FILE into out. Returns 1 when
 * the drive is ready; 0 when there is no usable drive. */
static int drive_path(char *out, size_t size)
{
    char cached[128] = "";
    FILE *f = fopen(VPOD_DRIVE_FILE, "re");

    if (f) {
        if (fgets(cached, sizeof cached, f))
            cached[strcspn(cached, "\r\n")] = 0;
        fclose(f);
    }
    if (cached[0] && drive_alive(cached)) {
        if (!drive_boot_matches(cached)) {
            logline("storage: vPod card changed since the last library sync");
            unlink(VPOD_DRIVE_IN_USE);
            unlink(VPOD_DRIVE_MAC);
            unlink(VPOD_DRIVE_BOOT);
        }
        snprintf(out, size, "%s", cached);
        return 1;
    }
    if (drive_refresh_path(out, size)) {
        logline("storage: refreshed vPod drive path %s", out);
        /* The cached path was missing or dead, so a card was inserted or
         * swapped after boot. Old library markers belong to the old card;
         * index this card again before a guest starts. */
        unlink(VPOD_DRIVE_IN_USE);
        unlink(VPOD_DRIVE_MAC);
        unlink(VPOD_DRIVE_BOOT);
        return 1;
    }
    if (cached[0] || access(VPOD_DRIVE_FILE, F_OK) == 0) {
        unlink(VPOD_DRIVE_FILE);
        /* No card while a marker exists means the next card needs a fresh
         * library index and Classic view check. */
        unlink(VPOD_DRIVE_IN_USE);
        unlink(VPOD_DRIVE_MAC);
        unlink(VPOD_DRIVE_BOOT);
    }
    if (size)
        out[0] = 0;
    return 0;
}

/* Mount the shared HFS+ volume read-only for Rockbox's generated FAT view.
 * Returns 1 when the view is mounted. iridium-vpod owns the loop device and
 * the mount state, and refuses while a guest owns the port. */
static int hfs_view_active;
static int hfs_view_mount(const char *drive)
{
    pid_t pid = fork();
    int status = 0;

    if (pid == 0) {
        setenv("IRIDIUM_VPOD_DEV", drive, 1);
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "mount", HFS_VIEW, "ro", "0", "0",
              (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        logline("hfs: cannot start the read-only mount: %s", strerror(errno));
        return 0;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        logline("hfs: the Mac-formatted volume did not mount read-only");
        return 0;
    }
    hfs_view_active = 1;
    logline("hfs: Mac-formatted library mounted read-only at %s", HFS_VIEW);
    return 1;
}

/* Release the Rockbox HFS+ view at process exit. Idempotent: a failed or
 * absent mount leaves nothing to release. */
static void hfs_view_umount(void)
{
    pid_t pid;
    int status = 0;

    if (!hfs_view_active)
        return;
    hfs_view_active = 0;
    pid = fork();
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "umount", HFS_VIEW,
              (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
    logline("hfs: released %s", HFS_VIEW);
}

/* The ALSA player that plays the guest's PCM (see audio_sink_start). */
#define AUDIO_PLAYER "/usr/bin/aplay"
/* Pipe capacity between the runtime and the sink: 64 KiB is ~370 ms of
 * 44.1 kHz 16-bit stereo, enough to ride out scheduling jitter. */
#define AUDIO_PIPE_BYTES (64 * 1024)
#define DEFAULT_TMP "/data/podium/run/"
/* Keep the frame pipe on RAM tmpfs: FAT32 on /media/sd rejects mkfifo, and
 * keeping FIFOs out of /data avoids touching flash if /data fills up. */
#define DEFAULT_FIFO "/run/podium/frames.fifo"
#define LOG_PATH "/data/podium/logs/emulator.log"

/* Return non-zero when path is on a writable filesystem with at least min_bytes free. */
static int dir_has_room(const char *path, uint64_t min_bytes)
{
    struct statvfs vfs;

    if (statvfs(path, &vfs) != 0)
        return 0;
    if (vfs.f_flag & ST_RDONLY)
        return 0;
    return (uint64_t)vfs.f_bavail * (uint64_t)vfs.f_frsize >= min_bytes;
}

/* Choose where RUNNER_TMP (snapshots and scratch files) lives for guest_tag.
 * Prefers the microSD card (.vpod/run/<tag>) when writable with >= 192 MiB
 * free so 64 MB snapshots never exhaust the 753 MB /data partition; falls
 * back to /data/podium/run/<tag> if it has >= 192 MiB free, else tmpfs. */
static void select_runtime_tmp(char *out, size_t size, const char *guest_tag)
{
    const char *env = getenv("PODIUM_TMP");
    const uint64_t min_snap = 192ULL << 20;

    if (env && *env) {
        snprintf(out, size, "%s", env);
        return;
    }
    if (dir_has_room("/media/sd", min_snap)) {
        mkdir("/media/sd/.vpod", 0755);
        mkdir("/media/sd/.vpod/run", 0755);
        snprintf(out, size, "/media/sd/.vpod/run/%s/", guest_tag);
        mkdir(out, 0755);
        return;
    }
    if (dir_has_room("/data/podium", min_snap)) {
        snprintf(out, size, "/data/podium/run/%s/", guest_tag);
        mkdir(out, 0700);
        return;
    }
    mkdir("/run/podium", 0755);
    mkdir("/run/podium/run", 0755);
    snprintf(out, size, "/run/podium/run/%s/", guest_tag);
    mkdir(out, 0700);
}
/* Seconds without a guest frame before the front end stops the guest. The
 * firmware can otherwise loop in early boot and pin a core indefinitely.
 * PODIUM_BOOT_TIMEOUT overrides this; 0 disables the limit. */
#define DEFAULT_BOOT_TIMEOUT 600

/* One horizontal or vertical Catmull-Rom sample: four source neighbours and
 * their Q15 weights. */
struct ctap {
    int idx[4];
    int32_t w[4];
    int valid;
};

/* The mapped panel. Pixels are XRGB8888; only the low 24 bits are meaningful. */
struct panel {
    int fd;
    int headless;
    uint8_t *mapping;
    size_t mapping_bytes;
    uint32_t *pixels;
    int width;
    int height;
    int stride;
    struct fb_var_screeninfo var;
    struct iridium_gpu *gpu;   /* optional Lima/KMS presenter; NULL means fbdev */
    uint64_t present_frames;
    uint64_t present_gpu_frames;
    uint64_t present_latency_ns;
    uint64_t present_cpu_ns;
};

/* The guest's frame buffers, in the panel's pixel format. */
struct surface {
    uint32_t source[SOURCE_WIDTH * SOURCE_HEIGHT];
    uint32_t intermediate[SOURCE_HEIGHT * 480];
    uint32_t scaled[480 * 360];
    struct ctap x_ctaps[480];
    struct ctap y_ctaps[360];
};

/* Evdev nodes and the byte pipe into the guest runtime. */
struct inputs {
    int fd[MAX_INPUTS];
    char name[MAX_INPUTS][64];
    int count;
};

/* The guest runtime process and its frame pipe. */
struct runtime {
    pid_t pid;
    int in_fd;
    int fifo_fd;
    int started;
    int frame_seen;
    /* A frame arrived (frame_seen) versus a frame with something on it. The
     * boot status screen must stay up while the guest paints black, or the
     * panel goes dark with no explanation. */
    int visible_seen;
    int visible_frames;      /* consecutive frames with content */
    time_t first_frame_at;   /* when the guest first presented anything */
    long long last_frame_ms; /* monotonic time of the last frame read */
    long long last_input_ms; /* monotonic time of the last key sent to the guest;
                              * the wedge guard compares it with last_frame_ms to
                              * find a guest whose UI stopped answering (0 = none) */
    int blank_logged;        /* the suppression line is written once */
    int keep_last_frame;     /* a guest start or in-place restart keeps the
                              * panel free of the Iridium boot splash until
                              * the guest paints; set at every guest start */
    pid_t audio_pid;        /* the ALSA sink process, or 0 when there is none */
    int audio_read_fd;      /* the read end of the guest's PCM pipe, kept for re-routing */
    char audio_device[160]; /* the ALSA PCM the sink plays to now */
    uint32_t audio_rate_playing; /* rate the running sink was opened with */
    char fifo_path[256];
    char tmp[256];
};

/* Set by SIGTERM/SIGINT; the main loop checks it at safe points. */
static volatile sig_atomic_t stop_requested;

/* Record a stop request without doing work in the signal handler. */
static void on_stop(int signo)
{
    (void)signo;
    stop_requested = 1;
}

/* Set by SIGUSR1 from the Quick Menu ("Restart iPod"); the main loop does
 * the restart at a safe point. */
static volatile sig_atomic_t restart_requested;

static void on_restart(int signo)
{
    (void)signo;
    restart_requested = 1;
}

/* Append one line to the runtime log and to stderr. The panel is the primary
 * output, so a failed log is not fatal. */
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



/* ---- Guest upscaling ----
 * On means the existing 480x360 bilinear presentation. Off presents the
 * guest's 320x240 frame 1:1 in the centre of the panel with black borders,
 * so the native dot grid is visible and the scaler/GPU work is skipped. The
 * setting is shared with iridium-ctld through /data/iridium/upscale; a
 * missing file means on (the existing behaviour). */
#define UPSCALE_SETTING "/data/iridium/upscale"
#define ENHANCE_SETTING "/data/iridium/enhance"
static volatile int g_guest_upscale = 1;
static volatile int g_guest_enhance = 1;

static int upscale_read_setting(void)
{
    FILE *f = fopen(UPSCALE_SETTING, "r");
    if (!f)
        return 1;
    char b[16] = { 0 };
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    if (n == 0)
        return 1;
    if (b[0] == '0' || (b[0] == 'o' && b[1] == 'f'))
        return 0;
    return 1;
}

static int upscale_save_setting(int on)
{
    mkdir("/data/iridium", 0755);
    FILE *f = fopen(UPSCALE_SETTING ".tmp", "w");
    if (!f) {
        logline("panel: cannot save upscale setting: %s", strerror(errno));
        return -1;
    }
    fputs(on ? "1\n" : "0\n", f);
    if (fclose(f) != 0 || rename(UPSCALE_SETTING ".tmp", UPSCALE_SETTING) != 0) {
        logline("panel: cannot save upscale setting: %s", strerror(errno));
        return -1;
    }
    return 0;
}

static void upscale_apply(int on, int persist)
{
    /* Save first: if the setting cannot persist, leave the live mode alone so
     * the 500 ms file sync does not flip it back. */
    if (persist && upscale_save_setting(on != 0) != 0)
        return;
    g_guest_upscale = on != 0;
    logline("panel: upscale %s (%s)", g_guest_upscale ? "on" : "off",
            g_guest_upscale ? (g_guest_enhance ? "480x360 sharpened" : "480x360 bilinear")
                            : "320x240 native centred");
}

static void upscale_toggle(void)
{
    upscale_apply(!g_guest_upscale, 1);
}

/* Contrast, black-point and unsharp enhancement on the scaled picture. It is
 * separate from upscaling so the native 1:1 mode stays pixel-exact; a missing
 * file means on. Quick Menu > Advanced writes /data/iridium/enhance and the
 * run loop below picks the change up without a restart. */
static int enhance_read_setting(void)
{
    FILE *f = fopen(ENHANCE_SETTING, "r");
    if (!f)
        return 1;
    char b[16] = { 0 };
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    if (n == 0)
        return 1;
    if (b[0] == '0' || (b[0] == 'o' && b[1] == 'f'))
        return 0;
    return 1;
}

static int enhance_save_setting(int on)
{
    mkdir("/data/iridium", 0755);
    FILE *f = fopen(ENHANCE_SETTING ".tmp", "w");
    if (!f) {
        logline("panel: cannot save enhance setting: %s", strerror(errno));
        return -1;
    }
    fputs(on ? "1\n" : "0\n", f);
    if (fclose(f) != 0 || rename(ENHANCE_SETTING ".tmp", ENHANCE_SETTING) != 0) {
        logline("panel: cannot save enhance setting: %s", strerror(errno));
        return -1;
    }
    return 0;
}

static void enhance_apply(int on, int persist)
{
    if (persist && enhance_save_setting(on != 0) != 0)
        return;
    g_guest_enhance = on != 0;
    logline("panel: enhance %s (%s)", g_guest_enhance ? "on" : "off",
            g_guest_enhance ? "sharp bilinear, contrast and black level" : "plain bilinear");
}


/* ---- Catmull-Rom bicubic presentation ----
 * A 1.5x upscale of the guest's 320x240 frame to the 480x360 panel. The
 * source coordinate is the pixel-centre mapping (4i - 1) / 6. The content is
 * inset by 1.2% diagonally (0.988 linear) so the panel shows a thin black
 * border, matching the reference Classic's visible LCD area. Each axis uses
 * the four-tap Catmull-Rom kernel (a = 0.5), precomputed once in Q15. A mild
 * unsharp mask (0.3), 5% contrast and a two-level black-point stretch follow
 * the interpolation.
 *
 * The horizontal pass writes 480x240 XRGB rows; the vertical pass writes
 * 480x360 into surface->scaled; the post-process writes the mapped panel.
 * The NEON paths gather the four taps per output pixel and do the multiply-
 * accumulate four pixels at a time, which is the Cortex-A7's natural width
 * and keeps the working set inside its cache. */
#define SCALE_INSET 0.988
#define SCALE_SHARPEN_NUM 3
#define SCALE_SHARPEN_DEN 10
#define SCALE_CONTRAST_NUM 105
#define SCALE_CONTRAST_DEN 100
#define SCALE_BLACK_LEVEL 2

static inline int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* Build the four-tap table for one axis. `destination` is 480 or 360 and
 * `source` is 320 or 240. A destination pixel whose inset coordinate falls
 * outside the source is marked invalid: the caller writes black there. */
static void build_cubic_taps(struct ctap *taps, int destination, int source)
{
    for (int i = 0; i < destination; i++) {
        double u = ((double)i + 0.5) / (double)destination;
        double ui = (u - 0.5) / SCALE_INSET + 0.5;
        if (ui < 0.0 || ui > 1.0) {
            taps[i].valid = 0;
            for (int k = 0; k < 4; k++) {
                taps[i].idx[k] = 0;
                taps[i].w[k] = 0;
            }
            continue;
        }
        taps[i].valid = 1;
        double src = ui * (double)source - 0.5;
        int base = (int)floor(src);
        double t = src - (double)base;
        double t2 = t * t, t3 = t2 * t;
        double wf[4] = {
            -0.5 * t3 + t2 - 0.5 * t,
             1.5 * t3 - 2.5 * t2 + 1.0,
            -1.5 * t3 + 2.0 * t2 + 0.5 * t,
             0.5 * t3 - 0.5 * t2
        };
        int32_t wi[4], sum = 0;
        for (int k = 0; k < 4; k++) {
            wi[k] = (int32_t)lrint(wf[k] * 32768.0);
            sum += wi[k];
        }
        wi[1] += 32768 - sum;   /* keep the DC gain at one */
        for (int k = 0; k < 4; k++) {
            int idx = base - 1 + k;
            if (idx < 0)
                idx = 0;
            if (idx >= source)
                idx = source - 1;
            taps[i].idx[k] = idx;
            taps[i].w[k] = wi[k];
        }
    }
}

#ifdef __ARM_NEON
/* Horizontal 4-pixel block: each output pixel has its own four source taps. */
static void scale_horizontal_neon(const uint32_t *srow, uint32_t *drow,
                                  const struct ctap *taps, int count)
{
    int x = 0;
    for (; x + 4 <= count; x += 4) {
        const struct ctap *p = taps + x;
        int32_t rt[4][4], gt[4][4], bt[4][4], wt[4][4];
        for (int k = 0; k < 4; k++) {
            for (int j = 0; j < 4; j++) {
                if (!p[j].valid) {
                    rt[k][j] = gt[k][j] = bt[k][j] = wt[k][j] = 0;
                } else {
                    uint32_t c = srow[p[j].idx[k]];
                    rt[k][j] = (int32_t)((c >> 16) & 255u);
                    gt[k][j] = (int32_t)((c >> 8) & 255u);
                    bt[k][j] = (int32_t)(c & 255u);
                    wt[k][j] = p[j].w[k];
                }
            }
        }
        int32x4_t ar = vdupq_n_s32(0), ag = vdupq_n_s32(0), ab = vdupq_n_s32(0);
        for (int k = 0; k < 4; k++) {
            int32x4_t w = vld1q_s32(wt[k]);
            ar = vmlaq_s32(ar, vld1q_s32(rt[k]), w);
            ag = vmlaq_s32(ag, vld1q_s32(gt[k]), w);
            ab = vmlaq_s32(ab, vld1q_s32(bt[k]), w);
        }
        int32x4_t bias = vdupq_n_s32(16384);
        int32x4_t zero = vdupq_n_s32(0), lim = vdupq_n_s32(255);
        ar = vshrq_n_s32(vaddq_s32(ar, bias), 15);
        ag = vshrq_n_s32(vaddq_s32(ag, bias), 15);
        ab = vshrq_n_s32(vaddq_s32(ab, bias), 15);
        ar = vminq_s32(vmaxq_s32(ar, zero), lim);
        ag = vminq_s32(vmaxq_s32(ag, zero), lim);
        ab = vminq_s32(vmaxq_s32(ab, zero), lim);
        uint16x4_t r16 = vqmovun_s32(ar);
        uint16x4_t g16 = vqmovun_s32(ag);
        uint16x4_t b16 = vqmovun_s32(ab);
        uint32x4_t out = vorrq_u32(vshlq_n_u32(vmovl_u16(r16), 16),
                                   vorrq_u32(vshlq_n_u32(vmovl_u16(g16), 8),
                                             vmovl_u16(b16)));
        vst1q_u32(drow + x, out);
    }
    for (; x < count; x++) {
        const struct ctap *p = taps + x;
        if (!p->valid) {
            drow[x] = 0;
            continue;
        }
        int32_t r = 0, g = 0, b = 0;
        for (int k = 0; k < 4; k++) {
            uint32_t c = srow[p->idx[k]];
            int32_t w = p->w[k];
            r += (int32_t)((c >> 16) & 255u) * w;
            g += (int32_t)((c >> 8) & 255u) * w;
            b += (int32_t)(c & 255u) * w;
        }
        drow[x] = ((uint32_t)clamp255((r + 16384) >> 15) << 16) |
                  ((uint32_t)clamp255((g + 16384) >> 15) << 8) |
                  (uint32_t)clamp255((b + 16384) >> 15);
    }
}

/* Vertical 4-pixel block: four contiguous intermediate rows and one tap. */
static void scale_vertical_neon(const uint32_t *r0, const uint32_t *r1,
                                const uint32_t *r2, const uint32_t *r3,
                                uint32_t *out, int count, const int32_t w[4])
{
    int x = 0;
    uint32x4_t mask = vdupq_n_u32(255u);
    for (; x + 4 <= count; x += 4) {
        uint32x4_t p0 = vld1q_u32(r0 + x);
        uint32x4_t p1 = vld1q_u32(r1 + x);
        uint32x4_t p2 = vld1q_u32(r2 + x);
        uint32x4_t p3 = vld1q_u32(r3 + x);
        uint32x4_t r0v = vandq_u32(vshrq_n_u32(p0, 16), mask);
        uint32x4_t g0v = vandq_u32(vshrq_n_u32(p0, 8), mask);
        uint32x4_t b0v = vandq_u32(p0, mask);
        uint32x4_t r1v = vandq_u32(vshrq_n_u32(p1, 16), mask);
        uint32x4_t g1v = vandq_u32(vshrq_n_u32(p1, 8), mask);
        uint32x4_t b1v = vandq_u32(p1, mask);
        uint32x4_t r2v = vandq_u32(vshrq_n_u32(p2, 16), mask);
        uint32x4_t g2v = vandq_u32(vshrq_n_u32(p2, 8), mask);
        uint32x4_t b2v = vandq_u32(p2, mask);
        uint32x4_t r3v = vandq_u32(vshrq_n_u32(p3, 16), mask);
        uint32x4_t g3v = vandq_u32(vshrq_n_u32(p3, 8), mask);
        uint32x4_t b3v = vandq_u32(p3, mask);
        int32x4_t ar = vmulq_n_s32(vreinterpretq_s32_u32(r0v), w[0]);
        int32x4_t ag = vmulq_n_s32(vreinterpretq_s32_u32(g0v), w[0]);
        int32x4_t ab = vmulq_n_s32(vreinterpretq_s32_u32(b0v), w[0]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r1v), w[1]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g1v), w[1]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b1v), w[1]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r2v), w[2]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g2v), w[2]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b2v), w[2]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r3v), w[3]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g3v), w[3]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b3v), w[3]);
        int32x4_t bias = vdupq_n_s32(16384);
        int32x4_t zero = vdupq_n_s32(0), lim = vdupq_n_s32(255);
        ar = vshrq_n_s32(vaddq_s32(ar, bias), 15);
        ag = vshrq_n_s32(vaddq_s32(ag, bias), 15);
        ab = vshrq_n_s32(vaddq_s32(ab, bias), 15);
        ar = vminq_s32(vmaxq_s32(ar, zero), lim);
        ag = vminq_s32(vmaxq_s32(ag, zero), lim);
        ab = vminq_s32(vmaxq_s32(ab, zero), lim);
        uint16x4_t r16 = vqmovun_s32(ar);
        uint16x4_t g16 = vqmovun_s32(ag);
        uint16x4_t b16 = vqmovun_s32(ab);
        uint32x4_t pack = vorrq_u32(vshlq_n_u32(vmovl_u16(r16), 16),
                                    vorrq_u32(vshlq_n_u32(vmovl_u16(g16), 8),
                                              vmovl_u16(b16)));
        vst1q_u32(out + x, pack);
    }
    for (; x < count; x++) {
        uint32_t p[4] = { r0[x], r1[x], r2[x], r3[x] };
        int32_t cr = 0, cg = 0, cb = 0;
        for (int k = 0; k < 4; k++) {
            cr += (int32_t)((p[k] >> 16) & 255u) * w[k];
            cg += (int32_t)((p[k] >> 8) & 255u) * w[k];
            cb += (int32_t)(p[k] & 255u) * w[k];
        }
        out[x] = ((uint32_t)clamp255((cr + 16384) >> 15) << 16) |
                 ((uint32_t)clamp255((cg + 16384) >> 15) << 8) |
                 (uint32_t)clamp255((cb + 16384) >> 15);
    }
}
#endif

/* One scalar post-processed pixel (used for the row edges and non-NEON). */
static inline uint32_t postprocess_pixel(uint32_t c, uint32_t l, uint32_t r,
                                         uint32_t u, uint32_t d)
{
    int cr = (int)((c >> 16) & 255u), cg = (int)((c >> 8) & 255u), cb = (int)(c & 255u);
    int br = (cr + (int)((l >> 16) & 255u) + (int)((r >> 16) & 255u) +
              (int)((u >> 16) & 255u) + (int)((d >> 16) & 255u) + 2) / 5;
    int bg = (cg + (int)((l >> 8) & 255u) + (int)((r >> 8) & 255u) +
              (int)((u >> 8) & 255u) + (int)((d >> 8) & 255u) + 2) / 5;
    int bb = (cb + (int)(l & 255u) + (int)(r & 255u) +
              (int)(u & 255u) + (int)(d & 255u) + 2) / 5;
    cr += (SCALE_SHARPEN_NUM * (cr - br)) / SCALE_SHARPEN_DEN;
    cg += (SCALE_SHARPEN_NUM * (cg - bg)) / SCALE_SHARPEN_DEN;
    cb += (SCALE_SHARPEN_NUM * (cb - bb)) / SCALE_SHARPEN_DEN;
    cr = ((cr - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cg = ((cg - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cb = ((cb - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cr = (cr - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    cg = (cg - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    cb = (cb - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    return ((uint32_t)clamp255(cr) << 16) |
           ((uint32_t)clamp255(cg) << 8) |
           (uint32_t)clamp255(cb);
}

#ifdef __ARM_NEON
/* Eight XRGB8888 pixels to three uint16x8 channel vectors. */
static inline void load8_rgb(const uint32_t *p, uint16x8_t *r, uint16x8_t *g,
                             uint16x8_t *b)
{
    uint32x4_t a = vld1q_u32(p);
    uint32x4_t c = vld1q_u32(p + 4);
    uint32x4_t m = vdupq_n_u32(255u);
    *r = vcombine_u16(vmovn_u32(vandq_u32(vshrq_n_u32(a, 16), m)),
                      vmovn_u32(vandq_u32(vshrq_n_u32(c, 16), m)));
    *g = vcombine_u16(vmovn_u32(vandq_u32(vshrq_n_u32(a, 8), m)),
                      vmovn_u32(vandq_u32(vshrq_n_u32(c, 8), m)));
    *b = vcombine_u16(vmovn_u32(vandq_u32(a, m)),
                      vmovn_u32(vandq_u32(c, m)));
}
#endif

/* Sharpen, contrast, black-point stretch and pack, eight pixels at a time on
 * NEON (the scalar per-pixel path would dominate the frame time on the A7). */
static void scale_postprocess(struct panel *panel, struct surface *surface)
{
    const uint32_t *scaled = surface->scaled;
    int w = panel->width, h = panel->height;

    for (int y = 0; y < h; y++) {
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * (size_t)panel->stride);
        const uint32_t *row = scaled + (size_t)y * (size_t)w;
        const uint32_t *up = scaled + (size_t)(y > 0 ? y - 1 : 0) * (size_t)w;
        const uint32_t *dn = scaled + (size_t)(y + 1 < h ? y + 1 : h - 1) * (size_t)w;
        int x = 0;

#ifdef __ARM_NEON
        const uint16x8_t two_u = vdupq_n_u16(2);
        const int16x8_t blur_k = vdupq_n_s16(6554);       /* 0.200012 * 32768 */
        const int16x8_t sharpen_k = vdupq_n_s16(9830);    /* 0.3 * 32768 */
        const int16x8_t contrast_k = vdupq_n_s16(1638);   /* 0.05 * 32768 */
        const int16x8_t black_k = vdupq_n_s16(259);       /* (255/253 - 1) * 32768 */
        const int16x8_t c128 = vdupq_n_s16(128);
        const int16x8_t two_s = vdupq_n_s16(SCALE_BLACK_LEVEL);
        const int16x8_t zero_s = vdupq_n_s16(0);
        const int16x8_t limit_s = vdupq_n_s16(255);

        for (int i = 0; i < 8 && i < w; i++)
            out[i] = postprocess_pixel(row[i], row[i > 0 ? i - 1 : 0],
                                       row[i + 1 < w ? i + 1 : w - 1],
                                       up[i], dn[i]);
        x = 8;
        for (; x + 8 < w; x += 8) {
            uint16x8_t cr, cg, cb, lr, lg, lb, rr, rg, rb, ur, ug, ub, dr, dg, db;
            load8_rgb(row + x, &cr, &cg, &cb);
            load8_rgb(row + x - 1, &lr, &lg, &lb);
            load8_rgb(row + x + 1, &rr, &rg, &rb);
            load8_rgb(up + x, &ur, &ug, &ub);
            load8_rgb(dn + x, &dr, &dg, &db);

            int16x8_t sr = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cr, lr), vaddq_u16(vaddq_u16(rr, ur), dr)), two_u));
            int16x8_t sg = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cg, lg), vaddq_u16(vaddq_u16(rg, ug), dg)), two_u));
            int16x8_t sb = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cb, lb), vaddq_u16(vaddq_u16(rb, ub), db)), two_u));
            int16x8_t br = vqdmulhq_s16(sr, blur_k);
            int16x8_t bg = vqdmulhq_s16(sg, blur_k);
            int16x8_t bb = vqdmulhq_s16(sb, blur_k);

            int16x8_t ar = vreinterpretq_s16_u16(cr);
            int16x8_t ag = vreinterpretq_s16_u16(cg);
            int16x8_t ab = vreinterpretq_s16_u16(cb);
            ar = vaddq_s16(ar, vqrdmulhq_s16(vsubq_s16(ar, br), sharpen_k));
            ag = vaddq_s16(ag, vqrdmulhq_s16(vsubq_s16(ag, bg), sharpen_k));
            ab = vaddq_s16(ab, vqrdmulhq_s16(vsubq_s16(ab, bb), sharpen_k));
            ar = vsubq_s16(ar, c128);
            ag = vsubq_s16(ag, c128);
            ab = vsubq_s16(ab, c128);
            ar = vaddq_s16(vaddq_s16(ar, vqrdmulhq_s16(ar, contrast_k)), c128);
            ag = vaddq_s16(vaddq_s16(ag, vqrdmulhq_s16(ag, contrast_k)), c128);
            ab = vaddq_s16(vaddq_s16(ab, vqrdmulhq_s16(ab, contrast_k)), c128);
            ar = vsubq_s16(ar, two_s);
            ag = vsubq_s16(ag, two_s);
            ab = vsubq_s16(ab, two_s);
            ar = vaddq_s16(ar, vqrdmulhq_s16(ar, black_k));
            ag = vaddq_s16(ag, vqrdmulhq_s16(ag, black_k));
            ab = vaddq_s16(ab, vqrdmulhq_s16(ab, black_k));
            ar = vminq_s16(vmaxq_s16(ar, zero_s), limit_s);
            ag = vminq_s16(vmaxq_s16(ag, zero_s), limit_s);
            ab = vminq_s16(vmaxq_s16(ab, zero_s), limit_s);

            uint16x8_t ru = vreinterpretq_u16_s16(ar);
            uint16x8_t gu = vreinterpretq_u16_s16(ag);
            uint16x8_t bu = vreinterpretq_u16_s16(ab);
            uint32x4_t out0 = vorrq_u32(
                vshlq_n_u32(vmovl_u16(vget_low_u16(ru)), 16),
                vorrq_u32(vshlq_n_u32(vmovl_u16(vget_low_u16(gu)), 8),
                          vmovl_u16(vget_low_u16(bu))));
            uint32x4_t out1 = vorrq_u32(
                vshlq_n_u32(vmovl_u16(vget_high_u16(ru)), 16),
                vorrq_u32(vshlq_n_u32(vmovl_u16(vget_high_u16(gu)), 8),
                          vmovl_u16(vget_high_u16(bu))));
            vst1q_u32(out + x, out0);
            vst1q_u32(out + x + 4, out1);
        }
#endif
        for (; x < w; x++)
            out[x] = postprocess_pixel(row[x], row[x > 0 ? x - 1 : 0],
                                       row[x + 1 < w ? x + 1 : w - 1],
                                       up[x], dn[x]);
    }
}

#ifdef __ARM_NEON
/* Fast equivalent of the three passes above for the Cortex-A7. The
 * horizontal pass multiplies each four-tap vector in place; the vertical
 * pass loads four rows with vld4_u8 (bytes per channel), accumulates in
 * 16-bit lanes and keeps three planar rows in a ring; the post-process is
 * fused per row and writes the panel with one vst4_u8. The LEGACY_SCALER
 * path uses the per-channel Q15 sharpen/contrast/black pass below; the
 * enhanced bilinear path uses the green-channel detail pass. */
static inline uint32_t scalar_cubic_pixel(const uint32_t *srow, const struct ctap *t)
{
    if (!t->valid)
        return 0;
    int32_t r = 0, g = 0, b = 0;
    for (int k = 0; k < 4; k++) {
        uint32_t c = srow[t->idx[k]];
        int32_t w = t->w[k];
        r += (int32_t)((c >> 16) & 255u) * w;
        g += (int32_t)((c >> 8) & 255u) * w;
        b += (int32_t)(c & 255u) * w;
    }
    return ((uint32_t)clamp255((r + 16384) >> 15) << 16) |
           ((uint32_t)clamp255((g + 16384) >> 15) << 8) |
           (uint32_t)clamp255((b + 16384) >> 15);
}

static inline uint32_t cubic_pixel_neon(const uint32_t *srow, const struct ctap *t,
                                        uint32x4_t m)
{
    uint32x4_t p = vld1q_u32(srow + t->idx[0]);
    int32x4_t w = vld1q_s32(t->w);
    int32x4_t pr = vmulq_s32(vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(p, 16), m)), w);
    int32x4_t pg = vmulq_s32(vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(p, 8), m)), w);
    int32x4_t pb = vmulq_s32(vreinterpretq_s32_u32(vandq_u32(p, m)), w);
    int32x2_t sr = vpadd_s32(vadd_s32(vget_low_s32(pr), vget_high_s32(pr)),
                             vadd_s32(vget_low_s32(pr), vget_high_s32(pr)));
    int32x2_t sg = vpadd_s32(vadd_s32(vget_low_s32(pg), vget_high_s32(pg)),
                             vadd_s32(vget_low_s32(pg), vget_high_s32(pg)));
    int32x2_t sb = vpadd_s32(vadd_s32(vget_low_s32(pb), vget_high_s32(pb)),
                             vadd_s32(vget_low_s32(pb), vget_high_s32(pb)));
    int32_t cr = vget_lane_s32(sr, 0);
    int32_t cg = vget_lane_s32(sg, 0);
    int32_t cb = vget_lane_s32(sb, 0);
    return ((uint32_t)clamp255((cr + 16384) >> 15) << 16) |
           ((uint32_t)clamp255((cg + 16384) >> 15) << 8) |
           (uint32_t)clamp255((cb + 16384) >> 15);
}

static __attribute__((noinline)) void fast_horizontal(const uint32_t *srow, uint32_t *drow,
                                                      const struct ctap *taps, int count,
                                                      int first, int last)
{
    for (int x = 0; x < first; x++)
        drow[x] = scalar_cubic_pixel(srow, &taps[x]);
    for (int x = last + 1; x < count; x++)
        drow[x] = scalar_cubic_pixel(srow, &taps[x]);
    const uint32x4_t m = vdupq_n_u32(255u);
    for (int x = first; x <= last; x++)
        drow[x] = cubic_pixel_neon(srow, &taps[x], m);
}

static inline uint16x8_t fast_accum8(uint8x8_t c0, uint8x8_t c1, uint8x8_t c2, uint8x8_t c3,
                                     int16x4_t w0, int16x4_t w1, int16x4_t w2, int16x4_t w3)
{
    int16x8_t s0 = vreinterpretq_s16_u16(vmovl_u8(c0));
    int16x8_t s1 = vreinterpretq_s16_u16(vmovl_u8(c1));
    int16x8_t s2 = vreinterpretq_s16_u16(vmovl_u8(c2));
    int16x8_t s3 = vreinterpretq_s16_u16(vmovl_u8(c3));
    int32x4_t lo = vmull_s16(vget_low_s16(s0), w0);
    lo = vmlal_s16(lo, vget_low_s16(s1), w1);
    lo = vmlal_s16(lo, vget_low_s16(s2), w2);
    lo = vmlal_s16(lo, vget_low_s16(s3), w3);
    int32x4_t hi = vmull_s16(vget_high_s16(s0), w0);
    hi = vmlal_s16(hi, vget_high_s16(s1), w1);
    hi = vmlal_s16(hi, vget_high_s16(s2), w2);
    hi = vmlal_s16(hi, vget_high_s16(s3), w3);
    int16x8_t r = vcombine_s16(vqrshrn_n_s32(lo, 15), vqrshrn_n_s32(hi, 15));
    r = vminq_s16(vmaxq_s16(r, vdupq_n_s16(0)), vdupq_n_s16(255));
    return vreinterpretq_u16_s16(r);
}

static __attribute__((noinline)) void fast_vertical_row(const uint32_t *r0, const uint32_t *r1,
                                                        const uint32_t *r2, const uint32_t *r3,
                                                        uint16_t *out_r, uint16_t *out_g,
                                                        uint16_t *out_b, int count,
                                                        const int32_t w[4])
{
    int16x4_t w0 = vdup_n_s16((int16_t)(w[0] > 32767 ? 32767 : w[0]));
    int16x4_t w1 = vdup_n_s16((int16_t)(w[1] > 32767 ? 32767 : w[1]));
    int16x4_t w2 = vdup_n_s16((int16_t)(w[2] > 32767 ? 32767 : w[2]));
    int16x4_t w3 = vdup_n_s16((int16_t)(w[3] > 32767 ? 32767 : w[3]));
    int x = 0;
    for (; x + 8 <= count; x += 8) {
        uint8x8x4_t p0 = vld4_u8((const uint8_t *)(r0 + x));
        uint8x8x4_t p1 = vld4_u8((const uint8_t *)(r1 + x));
        uint8x8x4_t p2 = vld4_u8((const uint8_t *)(r2 + x));
        uint8x8x4_t p3 = vld4_u8((const uint8_t *)(r3 + x));
        vst1q_u16(out_b + x, fast_accum8(p0.val[0], p1.val[0], p2.val[0], p3.val[0], w0, w1, w2, w3));
        vst1q_u16(out_g + x, fast_accum8(p0.val[1], p1.val[1], p2.val[1], p3.val[1], w0, w1, w2, w3));
        vst1q_u16(out_r + x, fast_accum8(p0.val[2], p1.val[2], p2.val[2], p3.val[2], w0, w1, w2, w3));
    }
    for (; x < count; x++) {
        uint32_t p[4] = { r0[x], r1[x], r2[x], r3[x] };
        int32_t cr = 0, cg = 0, cb = 0;
        for (int k = 0; k < 4; k++) {
            cr += (int32_t)((p[k] >> 16) & 255u) * w[k];
            cg += (int32_t)((p[k] >> 8) & 255u) * w[k];
            cb += (int32_t)(p[k] & 255u) * w[k];
        }
        out_r[x] = (uint16_t)clamp255((cr + 16384) >> 15);
        out_g[x] = (uint16_t)clamp255((cg + 16384) >> 15);
        out_b[x] = (uint16_t)clamp255((cb + 16384) >> 15);
    }
}

/* Detail comes from the green channel's 4-neighbour blur: green carries most
 * of the luma detail, so one blur per pixel and one delta for R, G and B
 * keeps text and edges crisp for ~2.7 ms per frame instead of ~5.9 ms for a
 * separate blur on each channel. The 5% contrast around 128 and the two-level
 * black point fold into one 5.83% gain (1910/32768) and an offset of 8. */
static inline int detail_pixel(const uint16_t *cur_g, const uint16_t *up_g,
                               const uint16_t *dn_g, int x, int w)
{
    int xl = x > 0 ? x - 1 : 0, xr = x + 1 < w ? x + 1 : w - 1;
    int c = cur_g[x];
    int blur = ((c + cur_g[xl] + cur_g[xr] + up_g[x] + dn_g[x] + SCALE_BLACK_LEVEL) *
                6554 + 16384) >> 15;
    return ((c - blur) * 9830 + 16384) >> 15;
}

static inline int apply_detail(int c, int delta)
{
    int a = c + delta;
    a = a + ((a * 1910 + 16384) >> 15) - 8;
    return clamp255(a);
}

static inline uint32_t planar_pixel_green(const uint16_t *cur_r, const uint16_t *cur_g,
                                          const uint16_t *cur_b, const uint16_t *up_g,
                                          const uint16_t *dn_g, int x, int w)
{
    int d = detail_pixel(cur_g, up_g, dn_g, x, w);
    int r = apply_detail(cur_r[x], d);
    int g = apply_detail(cur_g[x], d);
    int b = apply_detail(cur_b[x], d);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline int16x8_t detail_delta8(const uint16_t *cur_g, const uint16_t *up_g,
                                      const uint16_t *dn_g, int x, int16x8_t blur_k,
                                      int16x8_t sharpen_k, int16x8_t two)
{
    uint16x8_t c = vld1q_u16(cur_g + x);
    uint16x8_t sum = vaddq_u16(vld1q_u16(cur_g + x - 1), vld1q_u16(cur_g + x + 1));
    sum = vaddq_u16(sum, vld1q_u16(up_g + x));
    sum = vaddq_u16(sum, vld1q_u16(dn_g + x));
    sum = vaddq_u16(sum, c);
    sum = vaddq_u16(sum, vreinterpretq_u16_s16(two));
    int16x8_t blur = vqrdmulhq_s16(vreinterpretq_s16_u16(sum), blur_k);
    return vqrdmulhq_s16(vsubq_s16(vreinterpretq_s16_u16(c), blur), sharpen_k);
}

static inline uint8x8_t postchan8_g(uint16x8_t c, int16x8_t delta, int16x8_t gain_k,
                                    int16x8_t eight)
{
    int16x8_t a = vaddq_s16(vreinterpretq_s16_u16(c), delta);
    a = vaddq_s16(a, vqrdmulhq_s16(a, gain_k));
    a = vsubq_s16(a, eight);
    return vqmovun_s16(a);
}

static __attribute__((noinline)) void fast_postprocess_row(uint32_t *out,
                                 const uint16_t *cur_r, const uint16_t *cur_g, const uint16_t *cur_b,
                                 const uint16_t *up_g, const uint16_t *dn_g, int w)
{
    const int16x8_t blur_k = vdupq_n_s16(6554);
    const int16x8_t sharpen_k = vdupq_n_s16(9830);
    const int16x8_t gain_k = vdupq_n_s16(1910);
    const int16x8_t two = vdupq_n_s16(SCALE_BLACK_LEVEL);
    const int16x8_t eight = vdupq_n_s16(8);
    const uint8x8_t z8 = vdup_n_u8(0);
    int x = 0;
    for (; x < 8 && x < w; x++)
        out[x] = planar_pixel_green(cur_r, cur_g, cur_b, up_g, dn_g, x, w);
    for (; x + 8 < w; x += 8) {
        int16x8_t delta = detail_delta8(cur_g, up_g, dn_g, x, blur_k, sharpen_k, two);
        uint8x8x4_t pix;
        pix.val[0] = postchan8_g(vld1q_u16(cur_b + x), delta, gain_k, eight);
        pix.val[1] = postchan8_g(vld1q_u16(cur_g + x), delta, gain_k, eight);
        pix.val[2] = postchan8_g(vld1q_u16(cur_r + x), delta, gain_k, eight);
        pix.val[3] = z8;
        vst4_u8((uint8_t *)(out + x), pix);
    }
    for (; x < w; x++)
        out[x] = planar_pixel_green(cur_r, cur_g, cur_b, up_g, dn_g, x, w);
}

/* LEGACY_SCALER=1 keeps the original Catmull-Rom + per-channel sharpen
 * (0.3), 5% contrast and black-point 2 look, so this path still processes R,
 * G and B separately. */
static inline uint16_t legacy_chan_pixel(int c, int l, int r, int u, int d)
{
    int blur = (c + l + r + u + d + 2) / 5;
    c += (SCALE_SHARPEN_NUM * (c - blur)) / SCALE_SHARPEN_DEN;
    c = ((c - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    c = (c - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    return (uint16_t)clamp255(c);
}

static inline int16x8_t legacy_chan8(uint16x8_t c, uint16x8_t l, uint16x8_t r,
                                     uint16x8_t u, uint16x8_t d, int16x8_t blur_k,
                                     int16x8_t sharpen_k, int16x8_t contrast_k,
                                     int16x8_t black_k, int16x8_t two, int16x8_t c128)
{
    int16x8_t sum = vreinterpretq_s16_u16(vaddq_u16(
        vaddq_u16(vaddq_u16(c, l), vaddq_u16(vaddq_u16(r, u), d)),
        vreinterpretq_u16_s16(two)));
    int16x8_t blur = vqrdmulhq_s16(sum, blur_k);
    int16x8_t a = vreinterpretq_s16_u16(c);
    a = vaddq_s16(a, vqrdmulhq_s16(vsubq_s16(a, blur), sharpen_k));
    a = vsubq_s16(a, c128);
    a = vaddq_s16(vaddq_s16(a, vqrdmulhq_s16(a, contrast_k)), c128);
    a = vsubq_s16(a, two);
    a = vaddq_s16(a, vqrdmulhq_s16(a, black_k));
    return vminq_s16(vmaxq_s16(a, vdupq_n_s16(0)), vdupq_n_s16(255));
}

static __attribute__((noinline)) void legacy_postprocess_row(
    uint32_t *out, const uint16_t *cur_r, const uint16_t *cur_g, const uint16_t *cur_b,
    const uint16_t *up_r, const uint16_t *up_g, const uint16_t *up_b,
    const uint16_t *dn_r, const uint16_t *dn_g, const uint16_t *dn_b, int w)
{
    const int16x8_t blur_k = vdupq_n_s16(6554);
    const int16x8_t sharpen_k = vdupq_n_s16(9830);
    const int16x8_t contrast_k = vdupq_n_s16(1638);
    const int16x8_t black_k = vdupq_n_s16(259);
    const int16x8_t two = vdupq_n_s16(SCALE_BLACK_LEVEL);
    const int16x8_t c128 = vdupq_n_s16(128);
    int x = 0;
    for (; x < 8 && x < w; x++) {
        int xl = x > 0 ? x - 1 : 0, xr = x + 1 < w ? x + 1 : w - 1;
        uint16_t r = legacy_chan_pixel(cur_r[x], cur_r[xl], cur_r[xr], up_r[x], dn_r[x]);
        uint16_t g = legacy_chan_pixel(cur_g[x], cur_g[xl], cur_g[xr], up_g[x], dn_g[x]);
        uint16_t b = legacy_chan_pixel(cur_b[x], cur_b[xl], cur_b[xr], up_b[x], dn_b[x]);
        out[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
    for (; x + 8 < w; x += 8) {
        uint16x8_t r = vreinterpretq_u16_s16(legacy_chan8(
            vld1q_u16(cur_r + x), vld1q_u16(cur_r + x - 1), vld1q_u16(cur_r + x + 1),
            vld1q_u16(up_r + x), vld1q_u16(dn_r + x), blur_k, sharpen_k, contrast_k,
            black_k, two, c128));
        uint16x8_t g = vreinterpretq_u16_s16(legacy_chan8(
            vld1q_u16(cur_g + x), vld1q_u16(cur_g + x - 1), vld1q_u16(cur_g + x + 1),
            vld1q_u16(up_g + x), vld1q_u16(dn_g + x), blur_k, sharpen_k, contrast_k,
            black_k, two, c128));
        uint16x8_t b = vreinterpretq_u16_s16(legacy_chan8(
            vld1q_u16(cur_b + x), vld1q_u16(cur_b + x - 1), vld1q_u16(cur_b + x + 1),
            vld1q_u16(up_b + x), vld1q_u16(dn_b + x), blur_k, sharpen_k, contrast_k,
            black_k, two, c128));
        uint8x8x4_t pix;
        pix.val[0] = vmovn_u16(b);
        pix.val[1] = vmovn_u16(g);
        pix.val[2] = vmovn_u16(r);
        pix.val[3] = vdup_n_u8(0);
        vst4_u8((uint8_t *)(out + x), pix);
    }
    for (; x < w; x++) {
        int xl = x > 0 ? x - 1 : 0, xr = x + 1 < w ? x + 1 : w - 1;
        uint16_t r = legacy_chan_pixel(cur_r[x], cur_r[xl], cur_r[xr], up_r[x], dn_r[x]);
        uint16_t g = legacy_chan_pixel(cur_g[x], cur_g[xl], cur_g[xr], up_g[x], dn_g[x]);
        uint16_t b = legacy_chan_pixel(cur_b[x], cur_b[xl], cur_b[xr], up_b[x], dn_b[x]);
        out[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
}

static __attribute__((noinline)) void fast_scale_frame(struct panel *panel, struct surface *surface)
{
    uint32_t *inter = surface->intermediate;
    int w = panel->width, h = panel->height;
    int first = -1, last = -1;
    for (int i = 0; i < w; i++) {
        const struct ctap *t = &surface->x_ctaps[i];
        if (t->valid && t->idx[0] > 0 && t->idx[3] == t->idx[0] + 3 &&
            t->idx[0] + 3 < SOURCE_WIDTH) {
            if (first < 0)
                first = i;
            last = i;
        }
    }
    if (first < 0)
        first = 0, last = -1;
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        fast_horizontal(surface->source + (size_t)y * SOURCE_WIDTH,
                        inter + (size_t)y * (size_t)w, surface->x_ctaps,
                        w, first, last);
    static uint16_t ring_r[3][480] __attribute__((aligned(16)));
    static uint16_t ring_g[3][480] __attribute__((aligned(16)));
    static uint16_t ring_b[3][480] __attribute__((aligned(16)));
    for (int y = 0; y < h; y++) {
        int slot = y % 3;
        const struct ctap *t = &surface->y_ctaps[y];
        if (!t->valid) {
            memset(ring_r[slot], 0, (size_t)w * 2);
            memset(ring_g[slot], 0, (size_t)w * 2);
            memset(ring_b[slot], 0, (size_t)w * 2);
        } else {
            fast_vertical_row(inter + (size_t)t->idx[0] * (size_t)w,
                              inter + (size_t)t->idx[1] * (size_t)w,
                              inter + (size_t)t->idx[2] * (size_t)w,
                              inter + (size_t)t->idx[3] * (size_t)w,
                              ring_r[slot], ring_g[slot], ring_b[slot], w, t->w);
        }
        if (y >= 1) {
            int cur = (y - 1) % 3;
            int up = (y >= 2) ? (y - 2) % 3 : cur;
            uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                         (size_t)(y - 1) * (size_t)panel->stride);
            legacy_postprocess_row(out, ring_r[cur], ring_g[cur], ring_b[cur],
                                   ring_r[up], ring_g[up], ring_b[up],
                                   ring_r[slot], ring_g[slot], ring_b[slot], w);
        }
    }
    int ly = h - 1;
    int cur = ly % 3;
    int up = ly >= 1 ? (ly - 1) % 3 : cur;
    uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                 (size_t)ly * (size_t)panel->stride);
    legacy_postprocess_row(out, ring_r[cur], ring_g[cur], ring_b[cur],
                           ring_r[up], ring_g[up], ring_b[up],
                           ring_r[cur], ring_g[cur], ring_b[cur], w);
}
#endif

/* Fast bilinear 1.5x scaler for the 320x240 -> 480x360 panel. The Catmull-Rom
 * + unsharp + contrast path cost ~22 ms of CPU per frame on the A7, which
 * capped the panel at ~36 fps before the guest's own pacing even mattered.
 * The unrolled bilinear path is about 4.3 ms per frame and the enhanced
 * green-detail path about 6.4 ms, both inside the 60 fps budget;
 * LEGACY_SCALER=1 selects the old Catmull-Rom filter for comparison. */
struct btap {
    uint16_t i0, i1, f;   /* source indices and Q8 fraction (0..256) */
};
static struct btap g_bx[480], g_by[360];
static int g_btaps_ready;

static void build_bilinear_taps(void)
{
    for (int i = 0; i < 480; i++) {
        double u = ((double)i + 0.5) * (double)SOURCE_WIDTH / 480.0 - 0.5;
        if (u < 0.0) u = 0.0;
        if (u > (double)(SOURCE_WIDTH - 1)) u = (double)(SOURCE_WIDTH - 1);
        int i0 = (int)floor(u);
        if (i0 >= SOURCE_WIDTH - 1) i0 = SOURCE_WIDTH - 2;
        double f = u - (double)i0;
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        g_bx[i].i0 = (uint16_t)i0;
        g_bx[i].i1 = (uint16_t)(i0 + 1);
        g_bx[i].f = (uint16_t)lrint(f * 256.0);
    }
    for (int i = 0; i < 360; i++) {
        double u = ((double)i + 0.5) * (double)SOURCE_HEIGHT / 360.0 - 0.5;
        if (u < 0.0) u = 0.0;
        if (u > (double)(SOURCE_HEIGHT - 1)) u = (double)(SOURCE_HEIGHT - 1);
        int i0 = (int)floor(u);
        if (i0 >= SOURCE_HEIGHT - 1) i0 = SOURCE_HEIGHT - 2;
        double f = u - (double)i0;
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        g_by[i].i0 = (uint16_t)i0;
        g_by[i].i1 = (uint16_t)(i0 + 1);
        g_by[i].f = (uint16_t)lrint(f * 256.0);
    }
    g_btaps_ready = 1;
}

static inline uint32_t bilinear_lerp(uint32_t a, uint32_t b, unsigned f)
{
    unsigned g = 256u - f;
    /* Both terms must be summed before the shift and mask: each channel's
     * weight is complementary, so the lanes cannot overflow, and the single
     * round constant then applies once. Shifting and rounding each term on
     * its own overflowed into the other channels and turned white cyan. */
    unsigned rb = (((a & 0x00ff00ffu) * g + (b & 0x00ff00ffu) * f + 0x00800080u) >> 8) & 0x00ff00ffu;
    unsigned gr = ((((a >> 8) & 0xffu) * g + ((b >> 8) & 0xffu) * f + 0x80u) >> 8) & 0xffu;
    return rb | (gr << 8);
}

/* 320 -> 480 bilinear row with the 1.5x tap pattern unrolled (the six
 * outputs per four source pixels repeat with weights 213, 128, 43, 213, 128,
 * 43). The constants let the compiler inline the blends: 1.8 ms per frame
 * instead of 3.4 ms for a table loop, with identical output pixels. */
static void bilinear_horizontal_row(const uint32_t *srow, uint32_t *drow)
{
    drow[0] = srow[0];
    for (int x = 1; x < 6; x++) {
        const struct btap *t = &g_bx[x];
        drow[x] = bilinear_lerp(srow[t->i0], srow[t->i1], t->f);
    }
    for (int k = 1; k <= 78; k++) {
        const uint32_t *sp = srow + 4 * k - 1;
        uint32_t s0 = sp[0], s1 = sp[1], s2 = sp[2], s3 = sp[3], s4 = sp[4], s5 = sp[5];
        uint32_t *dp = drow + 6 * k;
        dp[0] = bilinear_lerp(s0, s1, 213);
        dp[1] = bilinear_lerp(s1, s2, 128);
        dp[2] = bilinear_lerp(s2, s3, 43);
        dp[3] = bilinear_lerp(s2, s3, 213);
        dp[4] = bilinear_lerp(s3, s4, 128);
        dp[5] = bilinear_lerp(s4, s5, 43);
    }
    for (int x = 474; x < 480; x++) {
        const struct btap *t = &g_bx[x];
        drow[x] = bilinear_lerp(srow[t->i0], srow[t->i1], t->f);
    }
}

static void scale_frame_bilinear(struct panel *panel, struct surface *surface)
{
    uint32_t *inter = surface->intermediate;
    const uint32_t *src = surface->source;
    int w = panel->width, h = panel->height;

    if (!g_btaps_ready)
        build_bilinear_taps();
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        bilinear_horizontal_row(src + (size_t)y * SOURCE_WIDTH,
                                inter + (size_t)y * 480);
    for (int y = 0; y < h; y++) {
        const struct btap *t = &g_by[y];
        const uint32_t *row0 = inter + (size_t)t->i0 * 480;
        const uint32_t *row1 = inter + (size_t)t->i1 * 480;
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * (size_t)panel->stride);
        unsigned f = t->f;
        int x = 0;
#ifdef __ARM_NEON
        /* The vertical pass is contiguous: 16 XRGB pixels at a time, four
         * 8-bit channels widened to 16-bit lanes and blended in parallel. */
        uint16x8_t w0 = vdupq_n_u16((uint16_t)(256u - f));
        uint16x8_t w1 = vdupq_n_u16((uint16_t)f);
        uint16x8_t half = vdupq_n_u16(128u);
        for (; x + 16 <= w; x += 16) {
            uint8x16x4_t va = vld4q_u8((const uint8_t *)(row0 + x));
            uint8x16x4_t vb = vld4q_u8((const uint8_t *)(row1 + x));
            uint8x16x4_t res;
            for (int c = 0; c < 4; c++) {
                uint16x8_t a_lo = vmovl_u8(vget_low_u8(va.val[c]));
                uint16x8_t a_hi = vmovl_u8(vget_high_u8(va.val[c]));
                uint16x8_t b_lo = vmovl_u8(vget_low_u8(vb.val[c]));
                uint16x8_t b_hi = vmovl_u8(vget_high_u8(vb.val[c]));
                uint16x8_t s_lo = vmlaq_u16(vmlaq_u16(half, a_lo, w0), b_lo, w1);
                uint16x8_t s_hi = vmlaq_u16(vmlaq_u16(half, a_hi, w0), b_hi, w1);
                res.val[c] = vcombine_u8(vshrn_n_u16(s_lo, 8),
                                         vshrn_n_u16(s_hi, 8));
            }
            vst4q_u8((uint8_t *)(out + x), res);
        }
#endif
        for (; x < w; x++)
            out[x] = bilinear_lerp(row0[x], row1[x], f);
    }
}

#ifdef __ARM_NEON
/* Vertical bilinear into 16-bit planar rows: the horizontal pass has already
 * produced the 480x240 intermediate, and the rows are shared with the same
 * unsharp/contrast/black-level pass the Catmull-Rom path uses. */
static inline uint16x8_t bilinear_chan8(uint8x8_t a8, uint8x8_t b8,
                                        uint16x8_t w0, uint16x8_t w1, uint16x8_t half)
{
    uint16x8_t a = vmovl_u8(a8);
    uint16x8_t b = vmovl_u8(b8);
    uint16x8_t s = vmlaq_u16(vmulq_u16(a, w0), b, w1);
    return vshrq_n_u16(vaddq_u16(s, half), 8);
}

static __attribute__((noinline)) void bilinear_vertical_planar(
    const uint32_t *row0, const uint32_t *row1,
    uint16_t *out_r, uint16_t *out_g, uint16_t *out_b, int w, unsigned f)
{
    uint16x8_t w0 = vdupq_n_u16((uint16_t)(256u - f));
    uint16x8_t w1 = vdupq_n_u16((uint16_t)f);
    uint16x8_t half = vdupq_n_u16(128u);
    int x = 0;
    for (; x + 8 <= w; x += 8) {
        uint8x8x4_t a = vld4_u8((const uint8_t *)(row0 + x));
        uint8x8x4_t b = vld4_u8((const uint8_t *)(row1 + x));
        vst1q_u16(out_b + x, bilinear_chan8(a.val[0], b.val[0], w0, w1, half));
        vst1q_u16(out_g + x, bilinear_chan8(a.val[1], b.val[1], w0, w1, half));
        vst1q_u16(out_r + x, bilinear_chan8(a.val[2], b.val[2], w0, w1, half));
    }
    for (; x < w; x++) {
        uint32_t c = bilinear_lerp(row0[x], row1[x], f);
        out_r[x] = (uint16_t)((c >> 16) & 255u);
        out_g[x] = (uint16_t)((c >> 8) & 255u);
        out_b[x] = (uint16_t)(c & 255u);
    }
}

/* Sharp bilinear: the cheap 1.5x bilinear scale followed by a mild 0.3
 * green-channel unsharp mask, 5% contrast and two-level black point (the
 * fast_postprocess_row pass above). It costs 6.4 ms per frame against 4.3 ms
 * for plain bilinear, so both stay inside the 16.7 ms 60 fps budget. */
static __attribute__((noinline)) void scale_frame_enhanced(struct panel *panel,
                                                           struct surface *surface)
{
    uint32_t *inter = surface->intermediate;
    const uint32_t *src = surface->source;
    int w = panel->width, h = panel->height;

    if (!g_btaps_ready)
        build_bilinear_taps();
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        bilinear_horizontal_row(src + (size_t)y * SOURCE_WIDTH,
                                inter + (size_t)y * 480);
    static uint16_t ring_r[3][480] __attribute__((aligned(16)));
    static uint16_t ring_g[3][480] __attribute__((aligned(16)));
    static uint16_t ring_b[3][480] __attribute__((aligned(16)));
    for (int y = 0; y < h; y++) {
        int slot = y % 3;
        const struct btap *t = &g_by[y];
        const uint32_t *row0 = inter + (size_t)t->i0 * 480;
        const uint32_t *row1 = inter + (size_t)t->i1 * 480;
        bilinear_vertical_planar(row0, row1, ring_r[slot], ring_g[slot],
                                 ring_b[slot], w, t->f);
        if (y >= 1) {
            int cur = (y - 1) % 3;
            int up = (y >= 2) ? (y - 2) % 3 : cur;
            uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                         (size_t)(y - 1) * (size_t)panel->stride);
            fast_postprocess_row(out, ring_r[cur], ring_g[cur], ring_b[cur],
                                 ring_g[up], ring_g[slot], w);
        }
    }
    int ly = h - 1;
    int cur = ly % 3;
    int up = ly >= 1 ? (ly - 1) % 3 : cur;
    uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                 (size_t)ly * (size_t)panel->stride);
    fast_postprocess_row(out, ring_r[cur], ring_g[cur], ring_b[cur],
                         ring_g[up], ring_g[cur], w);
}
#endif

/* Scale one guest frame into the mapped panel: sharp bilinear when image
 * enhancement is on, plain bilinear when it is off, or the legacy Catmull-Rom
 * + sharpen/contrast pass with LEGACY_SCALER=1. */
static void scale_frame(struct panel *panel, struct surface *surface)
{
    static int legacy = -1;
    if (legacy < 0)
        legacy = getenv("LEGACY_SCALER") != NULL;
    if (!legacy) {
#ifdef __ARM_NEON
        if (g_guest_enhance) {
            scale_frame_enhanced(panel, surface);
            return;
        }
#endif
        scale_frame_bilinear(panel, surface);
        return;
    }
#ifdef __ARM_NEON
    fast_scale_frame(panel, surface);
    return;
#endif
    uint32_t *inter = surface->intermediate;
    uint32_t *scaled = surface->scaled;
    int w = panel->width, h = panel->height;

    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        const uint32_t *srow = surface->source + (size_t)y * SOURCE_WIDTH;
        uint32_t *drow = inter + (size_t)y * (size_t)w;
#ifdef __ARM_NEON
        scale_horizontal_neon(srow, drow, surface->x_ctaps, w);
#else
        for (int x = 0; x < w; x++) {
            const struct ctap *t = &surface->x_ctaps[x];
            if (!t->valid) {
                drow[x] = 0;
                continue;
            }
            int32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t c = srow[t->idx[k]];
                int32_t wt = t->w[k];
                r += (int32_t)((c >> 16) & 255u) * wt;
                g += (int32_t)((c >> 8) & 255u) * wt;
                b += (int32_t)(c & 255u) * wt;
            }
            drow[x] = ((uint32_t)clamp255((r + 16384) >> 15) << 16) |
                      ((uint32_t)clamp255((g + 16384) >> 15) << 8) |
                      (uint32_t)clamp255((b + 16384) >> 15);
        }
#endif
    }

    for (int y = 0; y < h; y++) {
        const struct ctap *t = &surface->y_ctaps[y];
        uint32_t *out = scaled + (size_t)y * (size_t)w;
        if (!t->valid) {
            memset(out, 0, (size_t)w * 4u);
            continue;
        }
        const uint32_t *r0 = inter + (size_t)t->idx[0] * (size_t)w;
        const uint32_t *r1 = inter + (size_t)t->idx[1] * (size_t)w;
        const uint32_t *r2 = inter + (size_t)t->idx[2] * (size_t)w;
        const uint32_t *r3 = inter + (size_t)t->idx[3] * (size_t)w;
#ifdef __ARM_NEON
        scale_vertical_neon(r0, r1, r2, r3, out, w, t->w);
#else
        for (int x = 0; x < w; x++) {
            uint32_t p[4] = { r0[x], r1[x], r2[x], r3[x] };
            int32_t cr = 0, cg = 0, cb = 0;
            for (int k = 0; k < 4; k++) {
                cr += (int32_t)((p[k] >> 16) & 255u) * t->w[k];
                cg += (int32_t)((p[k] >> 8) & 255u) * t->w[k];
                cb += (int32_t)(p[k] & 255u) * t->w[k];
            }
            out[x] = ((uint32_t)clamp255((cr + 16384) >> 15) << 16) |
                     ((uint32_t)clamp255((cg + 16384) >> 15) << 8) |
                     (uint32_t)clamp255((cb + 16384) >> 15);
        }
#endif
    }

    scale_postprocess(panel, surface);
}

/* Open and map the panel. Only 32-bit XRGB8888 is accepted because that is
 * what the Y2 exposes; a mismatch is reported instead of drawing garbage. */
static int panel_open(struct panel *panel, const char *path)
{
    struct fb_fix_screeninfo fix;

    memset(panel, 0, sizeof(*panel));
    panel->fd = -1;
    if (strcmp(path, "headless") == 0) {
        panel->headless = 1;
        panel->width = 480;
        panel->height = 360;
        panel->stride = 480 * 4;
        panel->mapping_bytes = (size_t)panel->stride * panel->height;
        panel->mapping = calloc(1, panel->mapping_bytes);
        if (!panel->mapping)
            return -1;
        panel->pixels = (uint32_t *)panel->mapping;
        return 0;
    }
    panel->fd = open(path, O_RDWR | O_CLOEXEC);
    if (panel->fd < 0) {
        logline("panel: open %s failed: %s", path, strerror(errno));
        return -1;
    }
    /* The console can leave the panel powered down after boot.  The guest
     * path owns the panel while it runs, so clear that power state here; the
     * GPU/KMS page flip and the CPU/fbdev pan then both reach a lit panel. */
    if (ioctl(panel->fd, FBIOBLANK, FB_BLANK_UNBLANK) < 0)
        logline("panel: unblank failed: %s", strerror(errno));
    if (ioctl(panel->fd, FBIOGET_VSCREENINFO, &panel->var) < 0 ||
        ioctl(panel->fd, FBIOGET_FSCREENINFO, &fix) < 0) {
        logline("panel: fb ioctl failed: %s", strerror(errno));
        close(panel->fd);
        panel->fd = -1;
        return -1;
    }
    if (panel->var.bits_per_pixel != 32) {
        logline("panel: unsupported %u bpp (need 32)", panel->var.bits_per_pixel);
        close(panel->fd);
        panel->fd = -1;
        return -1;
    }

    panel->width = (int)panel->var.xres;
    panel->height = (int)panel->var.yres;
    panel->stride = (int)fix.line_length;
    panel->mapping_bytes = (size_t)panel->stride * panel->height;
    if (panel->mapping_bytes < (size_t)panel->width * panel->height * 4) {
        logline("panel: short stride %d for %dx%d", panel->stride,
                panel->width, panel->height);
        close(panel->fd);
        panel->fd = -1;
        return -1;
    }

    panel->mapping = mmap(NULL, panel->mapping_bytes, PROT_READ | PROT_WRITE,
                          MAP_SHARED, panel->fd, 0);
    if (panel->mapping == MAP_FAILED) {
        logline("panel: mmap failed: %s", strerror(errno));
        close(panel->fd);
        panel->fd = -1;
        return -1;
    }
    panel->pixels = (uint32_t *)panel->mapping;
    logline("panel: %dx%d stride %d bpp 32", panel->width, panel->height,
            panel->stride);
    return 0;
}

/* Ask fbdev to present the mapped pixels. */
static void panel_present(struct panel *panel)
{
    struct fb_var_screeninfo var = panel->var;

    if (panel->fd < 0)
        return;
    var.activate = FB_ACTIVATE_NOW;
    if (ioctl(panel->fd, FBIOPAN_DISPLAY, &var) < 0)
        logline("panel: pan failed: %s", strerror(errno));
}

static void present_native_240p(struct panel *panel, struct surface *surface);

/* Present a fully composed XRGB surface (the last guest frame restored when
 * the Quick Menu closes). It follows the same upscaling mode as live frames. */
static void panel_present_surface(struct panel *panel, struct surface *surface)
{
    if (!g_guest_upscale) {
        if (panel->gpu &&
            iridium_gpu_present_xrgb_native(panel->gpu, surface->source,
                                            SOURCE_WIDTH, SOURCE_HEIGHT) == 0)
            return;
        if (panel->gpu) {
            logline("gpu: native present failed; reverting to CPU native presenter");
            iridium_gpu_close(panel->gpu);
            panel->gpu = NULL;
        }
        present_native_240p(panel, surface);
        return;
    }
    if (panel->gpu &&
        iridium_gpu_present_xrgb(panel->gpu, surface->source,
                                 SOURCE_WIDTH, SOURCE_HEIGHT) == 0)
        return;
    if (panel->gpu) {
        logline("gpu: present failed; reverting to CPU scaler");
        iridium_gpu_close(panel->gpu);
        panel->gpu = NULL;
    }
    scale_frame(panel, surface);
    panel_present(panel);
}

/* Present the guest's 320x240 XRGB frame at its native size, centred on the
 * panel, with black borders. No interpolation and no scaler work. */
static void present_native_240p(struct panel *panel, struct surface *surface)
{
    int x0 = (panel->width - SOURCE_WIDTH) / 2;
    int y0 = (panel->height - SOURCE_HEIGHT) / 2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    int copy_w = panel->width < SOURCE_WIDTH ? panel->width : SOURCE_WIDTH;
    int copy_h = panel->height < SOURCE_HEIGHT ? panel->height : SOURCE_HEIGHT;
    memset(panel->pixels, 0, (size_t)panel->stride * (size_t)panel->height);
    for (int y = 0; y < copy_h; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)(y0 + y) * (size_t)panel->stride) + x0;
        memcpy(dst, surface->source + y * SOURCE_WIDTH, (size_t)copy_w * 4u);
    }
    panel_present(panel);
}

/* Panel path diagnostics (written to PANEL_STATE_PATH by the main loop).
 * frames_read counts FRAME_MAGIC messages drained from the runner; a frame
 * that is neither queued to the presenter nor presented directly is dropped
 * (drop names the first reason). queued_seq/done_seq and busy show whether
 * the presenter worker is keeping up; dark/lit/level show the backlight
 * handshake that can discard frames. */
static long long now_ms(void);
static unsigned long long g_frames_read;
static unsigned long long g_frames_dropped;
static const char *g_drop_why = "none";
static unsigned long long g_frames_presented;
static long long g_last_presented_ms;
static long long g_last_frame_ms;
static unsigned int g_last_seq;
static unsigned int g_frame_hash;
static unsigned int g_presented_frame_hash;

/* Fast frame fingerprint for the diagnostics state file. The old byte-at-a-
 * time FNV loop cost milliseconds per frame on the main and presenter cores;
 * four bytes per step is enough to tell frames apart. */
static unsigned int frame_hash565(const uint16_t *rgb)
{
    unsigned int h = 2166136261u;
    const uint8_t *pb = (const uint8_t *)rgb;
    size_t n = (size_t)SOURCE_WIDTH * SOURCE_HEIGHT * 2u;
    for (size_t i = 0; i + 4 <= n; i += 4) {
        uint32_t w;
        memcpy(&w, pb + i, 4);
        h = (h ^ w) * 16777619u;
    }
    return h;
}

static uint64_t panel_clock_ns(clockid_t id)
{
    struct timespec ts;

    if (clock_gettime(id, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Present a guest RGB565 frame.  Uploading the guest's native 16-bit frame
 * avoids expanding it before the GPU samples it.  The timing covers the whole
 * presentation (upload/draw/page-flip or scale/pan), so the same counters
 * compare the CPU and GPU paths on the player. */
static void panel_present_guest(struct panel *panel, struct surface *surface,
                                const uint16_t *rgb)
{
    uint64_t wall0 = panel_clock_ns(CLOCK_MONOTONIC);
    uint64_t cpu0 = panel_clock_ns(CLOCK_PROCESS_CPUTIME_ID);
    int gpu_used = 0;

    int gpu_ok = 0;
    if (panel->gpu) {
        gpu_ok = g_guest_upscale
            ? iridium_gpu_present_565(panel->gpu, rgb, SOURCE_WIDTH,
                                      SOURCE_HEIGHT) == 0
            : iridium_gpu_present_565_native(panel->gpu, rgb, SOURCE_WIDTH,
                                             SOURCE_HEIGHT) == 0;
    }
    if (gpu_ok) {
        gpu_used = 1;
    } else {
        if (panel->gpu) {
            logline("gpu: guest present failed; reverting to CPU %s",
                    g_guest_upscale ? "scaler" : "native presenter");
            iridium_gpu_close(panel->gpu);
            panel->gpu = NULL;
        }
        if (g_guest_upscale) {
            scale_frame(panel, surface);
            panel_present(panel);
        } else {
            present_native_240p(panel, surface);
        }
    }

    g_frames_presented++;
    g_last_presented_ms = now_ms();
    g_presented_frame_hash = frame_hash565(rgb);
    if (wall0 != 0) {
        uint64_t wall1 = panel_clock_ns(CLOCK_MONOTONIC);
        uint64_t cpu1 = panel_clock_ns(CLOCK_PROCESS_CPUTIME_ID);

        panel->present_frames++;
        if (gpu_used)
            panel->present_gpu_frames++;
        panel->present_latency_ns += wall1 - wall0;
        panel->present_cpu_ns += cpu1 - cpu0;
        if (panel->present_frames % 120 == 0) {
            logline("present: frames=%llu gpu=%llu avg_latency_us=%llu avg_cpu_us=%llu",
                    (unsigned long long)panel->present_frames,
                    (unsigned long long)panel->present_gpu_frames,
                    (unsigned long long)(panel->present_latency_ns /
                                         panel->present_frames / 1000),
                    (unsigned long long)(panel->present_cpu_ns /
                                         panel->present_frames / 1000));
        }
    }
}

/* Close the panel mapping; safe on a partially opened panel. */
static void panel_close(struct panel *panel)
{
    if (panel->present_frames) {
        logline("present: totals frames=%llu gpu=%llu avg_latency_us=%llu avg_cpu_us=%llu",
                (unsigned long long)panel->present_frames,
                (unsigned long long)panel->present_gpu_frames,
                (unsigned long long)(panel->present_latency_ns /
                                     panel->present_frames / 1000),
                (unsigned long long)(panel->present_cpu_ns /
                                     panel->present_frames / 1000));
    }
    if (panel->gpu)
        iridium_gpu_close(panel->gpu);
    if (panel->mapping) {
        if (panel->headless)
            free(panel->mapping);
        else
            munmap(panel->mapping, panel->mapping_bytes);
    }
    if (panel->fd >= 0)
        close(panel->fd);
    memset(panel, 0, sizeof(*panel));
    panel->fd = -1;
}

/* Dedicated multicore presenter worker so frame scaling/FBIOPAN_DISPLAY does
 * not stall input/wheel polling or guest audio management on CPU core 0. */
static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_cond_t idle;
    struct panel *panel;
    struct surface *surface;
    uint16_t frame[SOURCE_WIDTH * SOURCE_HEIGHT];
    uint16_t local[SOURCE_WIDTH * SOURCE_HEIGHT];
    uint64_t queued_seq;
    uint64_t done_seq;
    int active;
    int busy;
    int stop;
} g_pres = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .wake = PTHREAD_COND_INITIALIZER,
    .idle = PTHREAD_COND_INITIALIZER,
};

static void presenter_quiesce(void);

/* Expand one little-endian RGB565 pixel to XRGB8888 with bit replication, so
 * white stays white and the mid-tones keep their relative weight. */
static uint32_t rgb565_to_xrgb(uint16_t value)
{
    uint32_t r = (value >> 11) & 0x1f;
    uint32_t g = (value >> 5) & 0x3f;
    uint32_t b = value & 0x1f;

    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

/* Vectorized RGB565 -> XRGB8888 expansion over count pixels. */
static void expand_565_to_xrgb(uint32_t *dst, const uint16_t *src, size_t count)
{
    size_t i = 0;
#ifdef __ARM_NEON
    uint16x8_t mask6 = vdupq_n_u16(0x3fu);
    uint16x8_t mask5 = vdupq_n_u16(0x1fu);
    uint8x8_t z = vdup_n_u8(0);
    for (; i + 8 <= count; i += 8) {
        uint16x8_t px = vld1q_u16(src + i);
        uint8x8_t r5 = vmovn_u16(vshrq_n_u16(px, 11));
        uint8x8_t g6 = vmovn_u16(vandq_u16(vshrq_n_u16(px, 5), mask6));
        uint8x8_t b5 = vmovn_u16(vandq_u16(px, mask5));
        uint8x8_t r8 = vorr_u8(vshl_n_u8(r5, 3), vshr_n_u8(r5, 2));
        uint8x8_t g8 = vorr_u8(vshl_n_u8(g6, 2), vshr_n_u8(g6, 4));
        uint8x8_t b8 = vorr_u8(vshl_n_u8(b5, 3), vshr_n_u8(b5, 2));
        uint8x8x4_t out = {{ b8, g8, r8, z }};
        vst4_u8((uint8_t *)(dst + i), out);
    }
#endif
    for (; i < count; i++)
        dst[i] = rgb565_to_xrgb(src[i]);
}

static void *presenter_worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_pres.lock);
        while (!g_pres.stop && g_pres.queued_seq == g_pres.done_seq)
            pthread_cond_wait(&g_pres.wake, &g_pres.lock);
        if (g_pres.stop) {
            g_pres.busy = 0;
            pthread_cond_broadcast(&g_pres.idle);
            pthread_mutex_unlock(&g_pres.lock);
            break;
        }
        uint64_t seq = g_pres.queued_seq;
        memcpy(g_pres.local, g_pres.frame, sizeof(g_pres.local));
        g_pres.busy = 1;
        pthread_mutex_unlock(&g_pres.lock);

        expand_565_to_xrgb(g_pres.surface->source, g_pres.local,
                           SOURCE_WIDTH * SOURCE_HEIGHT);
        panel_present_guest(g_pres.panel, g_pres.surface, g_pres.local);

        pthread_mutex_lock(&g_pres.lock);
        g_pres.done_seq = seq;
        g_pres.busy = 0;
        if (g_pres.queued_seq == g_pres.done_seq)
            pthread_cond_broadcast(&g_pres.idle);
        pthread_mutex_unlock(&g_pres.lock);
    }
    return NULL;
}

static void presenter_start(struct panel *panel, struct surface *surface)
{
    if (panel->gpu)
        return; /* EGL context is bound to the main thread */
    g_pres.panel = panel;
    g_pres.surface = surface;
    g_pres.queued_seq = 0;
    g_pres.done_seq = 0;
    g_pres.busy = 0;
    g_pres.stop = 0;
    if (pthread_create(&g_pres.thread, NULL, presenter_worker, NULL) == 0) {
        g_pres.active = 1;
        logline("presenter: multicore worker started");
    }
}

/* Wait until any in-flight asynchronous present completes before main-thread
 * splash, capture, or radio menu touches panel/surface. */
static void presenter_quiesce(void)
{
    if (!g_pres.active)
        return;
    pthread_mutex_lock(&g_pres.lock);
    while (g_pres.busy || g_pres.queued_seq != g_pres.done_seq)
        pthread_cond_wait(&g_pres.idle, &g_pres.lock);
    pthread_mutex_unlock(&g_pres.lock);
}

static void presenter_stop(void)
{
    if (!g_pres.active)
        return;
    pthread_mutex_lock(&g_pres.lock);
    g_pres.stop = 1;
    pthread_cond_broadcast(&g_pres.wake);
    pthread_mutex_unlock(&g_pres.lock);
    pthread_join(g_pres.thread, NULL);
    g_pres.active = 0;
}

/* ---- Native 480x360 Iridium UI splash renderer ---- */

#define UI_W       480
#define UI_H       360
#define UI_TITLE_H 40
#define UI_PAD     18
#define UI_FOOT_H  34

static uint32_t ui_back[UI_W * UI_H];
/* The package's own splash, as the builder wrote it: 480x360 little-endian
 * BGRA, the panel's byte order. Kept file-scope because it is read once and
 * is too large for the stack. */
static unsigned char ui_splash[UI_W * UI_H * 4];

/* Draw the package's splash behind the loading screen when it has one.
 * Reads /data/podium/splash.fb once (docs/EXPERIENCES.md): a firmware-only
 * build carries the porter's artwork there, while the full Iridium build has
 * no file and keeps the plain themed background. Converts B,G,R,A to the
 * XRGB words the panel takes. Returns 1 when a backdrop was drawn. */
static int splash_backdrop(void)
{
    static int tried, drawn;
    if (!tried) {
        tried = 1;
        /* The experience contract may name the file; the default is the one
         * every package builder writes. A relative name is under /data/podium. */
        char path[128] = "/data/podium/splash.fb";
        FILE *contract = fopen("/data/podium/experience", "re");
        if (contract) {
            char line[200];
            while (fgets(line, sizeof(line), contract)) {
                if (strncmp(line, "splash=", 7) != 0)
                    continue;
                char *name = line + 7;
                name[strcspn(name, "\r\n")] = 0;
                if (name[0] == '/')
                    snprintf(path, sizeof(path), "%s", name);
                else if (name[0])
                    snprintf(path, sizeof(path), "/data/podium/%s", name);
                break;
            }
            fclose(contract);
        }
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        size_t got = 0;
        while (fd >= 0 && got < sizeof(ui_splash)) {
            ssize_t n = read(fd, ui_splash + got, sizeof(ui_splash) - got);
            if (n <= 0)
                break;
            got += (size_t)n;
        }
        if (fd >= 0)
            close(fd);
        if (got == sizeof(ui_splash)) {
            logline("splash: drawing %s", path);
            for (size_t i = 0; i < (size_t)UI_W * UI_H; i++) {
                const unsigned char *p = ui_splash + i * 4;       /* B,G,R,A */
                ui_back[i] = (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
            }
            drawn = 1;
        } else if (got) {
            logline("splash: /data/podium/splash.fb is not 480x360 BGRA; "
                    "keeping the Iridium background");
        }
    }
    return drawn;
}

static int platform_battery(int *percent, char *state);

/* Fill a clipped rectangle in ui_back with a 0xRRGGBB pixel colour. */
static void ui_fill(int x, int y, int w, int h, uint32_t rgb)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > UI_W ? UI_W : x + w;
    int y1 = y + h > UI_H ? UI_H : y + h;
    for (int r = y0; r < y1; r++)
        for (int c = x0; c < x1; c++)
            ui_back[r * UI_W + c] = rgb;
}

/* Blend colour b over a with alpha in [0, 255]. */
static uint32_t ui_mix(uint32_t a, uint32_t b, unsigned alpha)
{
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned ca = (a >> shift) & 0xffu;
        unsigned cb = (b >> shift) & 0xffu;
        out |= ((ca * (255u - alpha) + cb * alpha + 127u) / 255u) << shift;
    }
    return out;
}

/* Fill a rectangle with a smooth vertical gradient from top to bottom colour. */
static void ui_vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int r = 0; r < h; r++) {
        unsigned a = h > 1 ? (unsigned)(r * 255 / (h - 1)) : 0u;
        ui_fill(x, y + r, w, 1, ui_mix(top, bottom, a));
    }
}

/* Blend one anti-aliased foreground glyph pixel onto ui_back. */
static void ui_blend(int x, int y, uint32_t rgb, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= UI_W || y >= UI_H || !alpha)
        return;
    uint32_t *px = &ui_back[y * UI_W + x];
    *px = ui_mix(*px, rgb, alpha);
}

/* Return the pixel width of text in the anti-aliased UI font f. */
static int ui_text_width(const struct ui_font *f, const char *text)
{
    int w = 0;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++)
        if (*c >= 32 && *c <= 126)
            w += f->glyphs[*c - 32].advance;
    return w;
}

/* Draw anti-aliased text at baseline y with ellipsis clipping at max_w px. */
static int ui_text(const struct ui_font *f, int x, int y, const char *text,
                   uint32_t rgb, int max_w)
{
    int end = x + max_w;
    int cut = ui_text_width(f, text) > max_w ? end - ui_text_width(f, "...") : end;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        if (*c < 32 || *c > 126)
            continue;
        const struct ui_glyph *g = &f->glyphs[*c - 32];
        if (x + g->advance > cut) {
            if (cut < end)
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

/* Draw the 26x13 px battery icon matching the Iridium home title bar. */
static void ui_battery(int x, int y, int pct, char state, uint32_t ink)
{
    const int w = 26, h = 13;
    ui_fill(x, y, w, 1, ink);
    ui_fill(x, y + h - 1, w, 1, ink);
    ui_fill(x, y, 1, h, ink);
    ui_fill(x + w - 1, y, 1, h, ink);
    ui_fill(x + w, y + 4, 2, h - 8, ink);
    if (pct < 0)
        return;
    int fill = (w - 4) * (pct > 100 ? 100 : pct) / 100;
    uint32_t colour = (pct <= 15 && state != 'c' && state != 'r') ? 0xD93A2Bu
                      : (state == 'c') ? 0x2E9D4Bu : ink;
    ui_fill(x + 2, y + 2, fill, h - 4, colour);
}

/* Present ui_back cleanly at native 480x360 to panel->pixels (for both
 * fbdev and --capture) and the optional GPU presenter. */
static void panel_present_ui(struct panel *panel)
{
    int w = panel->width < UI_W ? panel->width : UI_W;
    int h = panel->height < UI_H ? panel->height : UI_H;
    if (panel->pixels) {
        for (int y = 0; y < h; y++)
            memcpy((uint8_t *)panel->pixels + (size_t)y * panel->stride,
                   ui_back + (size_t)y * UI_W, (size_t)w * 4);
    }
    if (panel->gpu &&
        iridium_gpu_present_xrgb(panel->gpu, ui_back, UI_W, UI_H) == 0)
        return;
    if (panel->gpu) {
        logline("gpu: UI present failed; reverting to CPU scaler");
        iridium_gpu_close(panel->gpu);
        panel->gpu = NULL;
    }
    panel_present(panel);
}

/* Every non-guest screen names the host chord that opens the Quick Menu,
 * where Advanced > Shut down iPod returns to the selector. */
#define QUICK_MENU_HINT "Menu + Select: Quick Menu"

/* The last non-guest screen, so closing the Quick Menu over a boot, stopped
 * or error screen can paint it again when no guest frame owns the panel. */
static struct {
    int valid;
    char heading[96], subtitle[160], footer[96], hint[64];
    int progress;
} last_splash;

static void splash_copy(char *dst, size_t size, const char *src)
{
    if (src == dst)
        return;
    snprintf(dst, size, "%s", src ? src : "");
}

/* Render a native 480x360 status screen matching Iridium's Light / Dark
 * menu palette, Source Sans 3 typography, title bar, and footer strip. */
static void splash_render_ex(struct panel *panel, const char *heading,
                             const char *subtitle, const char *footer,
                             int progress, const char *hint)
{
    presenter_quiesce();
    last_splash.valid = 1;
    last_splash.progress = progress;
    splash_copy(last_splash.heading, sizeof last_splash.heading, heading);
    splash_copy(last_splash.subtitle, sizeof last_splash.subtitle, subtitle);
    splash_copy(last_splash.footer, sizeof last_splash.footer, footer);
    splash_copy(last_splash.hint, sizeof last_splash.hint, hint);
    const struct iridium_palette *pal = iridium_theme_current();
    int pct = -1;
    char state = 'u';

    platform_battery(&pct, &state);
    if (!splash_backdrop())
        ui_fill(0, 0, UI_W, UI_H, pal->ground);

    /* Title bar (40 px): shared Iridium chrome + right-aligned battery cell. */
    ui_vgrad(0, 0, UI_W, UI_TITLE_H - 1, pal->bar_top, pal->bar_bottom);
    ui_fill(0, UI_TITLE_H - 1, UI_W, 1, pal->bar_rule);
    {
        const char *title = "Iridium";
        int tw = ui_text_width(&UI_TITLE, title);
        ui_text(&UI_TITLE, (UI_W - tw) / 2, 27, title, pal->ink, UI_W - 120);
    }
    ui_battery(UI_W - UI_PAD - 28, 14, pct, state, pal->ink);

    /* Primary OS heading + subtitle centered vertically in the main field. */
    if (heading && heading[0]) {
        int max_w = UI_W - 2 * UI_PAD;
        int hw = ui_text_width(&UI_ROW, heading);
        int hx = hw < max_w ? (UI_W - hw) / 2 : UI_PAD;
        ui_text(&UI_ROW, hx, 148, heading, pal->ink, max_w);
    }
    if (subtitle && subtitle[0]) {
        int max_w = UI_W - 2 * UI_PAD;
        int sw = ui_text_width(&UI_SMALL, subtitle);
        int sx = sw < max_w ? (UI_W - sw) / 2 : UI_PAD;
        ui_text(&UI_SMALL, sx, 178, subtitle, pal->ink_soft, max_w);
    }

    /* Sleek 300x8 px progress track accented with Iridium's blue selection gradient. */
    if (progress >= 0) {
        const int bw = 300, bh = 8;
        const int bx = (UI_W - bw) / 2, by = 208;
        int pct_clamped = progress > 100 ? 100 : progress;
        int fill_w = (bw - 4) * pct_clamped / 100;
        if (fill_w < 16)
            fill_w = 16;

        ui_fill(bx, by, bw, bh, pal->row_div);
        ui_fill(bx + 1, by + 1, bw - 2, bh - 2, pal->foot);
        /* Trim outer 1 px corners for crisp pill geometry. */
        ui_fill(bx, by, 1, 1, pal->ground);
        ui_fill(bx + bw - 1, by, 1, 1, pal->ground);
        ui_fill(bx, by + bh - 1, 1, 1, pal->ground);
        ui_fill(bx + bw - 1, by + bh - 1, 1, 1, pal->ground);
        ui_vgrad(bx + 2, by + 2, fill_w, bh - 4, pal->sel_top, pal->sel_bottom);

        if (!hint || !hint[0])
            hint = "Loading system...";
        int lw = ui_text_width(&UI_SMALL, hint);
        ui_text(&UI_SMALL, (UI_W - lw) / 2, 244, hint, pal->ink_soft, UI_W - 2 * UI_PAD);
    }

    /* Bottom footer strip (34 px) matching Iridium's status footer rhythm. */
    if (footer && footer[0]) {
        int top = UI_H - UI_FOOT_H;
        ui_fill(0, top, UI_W, 1, pal->row_div);
        ui_fill(0, top + 1, UI_W, UI_FOOT_H - 1, pal->foot);
        int max_w = UI_W - 2 * UI_PAD;
        int fw = ui_text_width(&UI_SMALL, footer);
        int fx = fw < max_w ? (UI_W - fw) / 2 : UI_PAD;
        ui_text(&UI_SMALL, fx, top + 24, footer, pal->ink_soft, max_w);
    }

    panel_present_ui(panel);
}

static void splash_render(struct panel *panel, const char *heading,
                          const char *subtitle, const char *footer,
                          int progress)
{
    splash_render_ex(panel, heading, subtitle, footer, progress,
                     "Loading system...");
}

/* ---- Output HAL: routing, volume and backlight for the guest ----
 *
 * The guest controls volume in its (emulated) codec, not in the PCM it emits,
 * and it switches its backlight through a LED driver the Y2 does not have.
 * The runtime reports both as events on the frame pipe; this module applies
 * them to the Y2's mixer and panel backlight. It also chooses the output pin
 * from the headphone jack switch, as the iPod hardware did electrically.
 *
 * Mixer changes go through amixer, so the front end stays a static binary
 * without an ALSA library. Volume events can arrive many times per second
 * while the wheel turns, so they are coalesced and applied at most every
 * HAL_VOLUME_PERIOD_MS. */

#define AMIXER "/usr/bin/amixer"
/* A Bluetooth route plays through BlueALSA, whose mixer is a separate PCM with
 * its own control ("<device name> A2DP"); the Y2's card 0 is not in that path.
 * The control travels to the headset as AVRCP absolute volume, so it is how the
 * player's volume reaches Bluetooth headphones. */
#define AMIXER_BT "bluealsa"
/* A headset's A2DP stream can appear a moment after the route is chosen, so a
 * refused level is retried once a second until it lands. A device that never
 * answers must not leave a permanent poll behind, hence the cap. */
#define BT_RETRY_MS 1000
#define BT_RETRY_MAX 30
/* A Bluetooth route has no mixer of its own: BlueALSA's PCM declares no ALSA
 * control ("amixer -D bluealsa scontrols" is empty) and the A2DP transport
 * belongs to BlueALSA, which is the transport acquirer, so
 * org.bluez.MediaTransport1 Volume is not writable by us. What BlueALSA does
 * own is its per-PCM volume, and podium-btvol writes that value.
 *
 * The PCM is kept in software-volume mode, where BlueALSA scales the samples
 * itself: forwarding the value to the headset as AVRCP only works on a headset
 * that obeys AVRCP, and a device left quiet by an earlier player stays quiet.
 * A PCM that has just been created is in native mode, so the first command on
 * a new sink is "--open", which opens the headset to full while the value is
 * still forwarded and then switches the PCM to software volume. */
#define BTVOL "/usr/bin/podium-btvol"
#define BACKLIGHT_PATH "/sys/class/backlight/y2-backlight/brightness"
#define HEADPHONE_INPUT_NAME "Y2Audio Headphone"
/* The guest's codec attenuation is the player's volume. Master on this codec
 * is linear in dB (0-255 maps to -127.5..0 dB), so guest full volume (0 cB)
 * maps to Master 0 dB and the guest's PCM reaches the codec unattenuated, and
 * the codec's bottom step (-57 dB) maps to Master 0 (silent). Nothing scales
 * the samples in this path. */
#define HAL_VOLUME_FLOOR_CDB 5700u  /* WM8758 OUT1 bottom step, -57 dB */
#define HAL_VOLUME_PERIOD_MS 60
#define HAL_MUTE 0xffffu            /* the runtime's "muted" attenuation */
#define FRAMEOUT_EVENT_VOLUME 2      /* value: left | right << 16, attenuation in cB */
#define FRAMEOUT_EVENT_BACKLIGHT 3   /* value: 0 = dark, 1-32 = brightness */
#define FRAMEOUT_EVENT_RADIO 4       /* value: the radio menu page (0 top, 1 Bluetooth, 2 Wi-Fi) */
#define FRAMEOUT_EVENT_AUDIO_RATE 5  /* value: I2S sample rate in Hz */
#define FRAMEOUT_EVENT_GAME 6        /* value: 0; the guest asked Iridium to install the requested games */

/* ---- Radio menu ----
 *
 * Bluetooth, Wi-Fi and the audio output are Linux functions with a Linux
 * menu (podium-radio). The guest asks for it with a hypercall, which the
 * runtime passes on as FRAMEOUT_EVENT_RADIO; Menu + Select together open it
 * from any screen as well. While it is open the guest keeps running
 * (music goes on), its frames are taken but not drawn, and the keys go to
 * the menu, which reads the input devices itself. When it closes the last
 * guest frame is drawn again and the audio route is re-read. */
#define RADIO_TOOL "/usr/bin/podium-radio"
static struct {
    pid_t pid;              /* the open menu, or 0 */
    int requested;          /* the page asked for + 1, or 0 */
    struct iridium_overlay_chord chord;
} radio;

/* The Game Installer extension asks the front end to stop the guest, run
 * iridium-games --process, then start the guest again. */
static struct {
    int requested;
} game;

/* A guest brightness change must stay this long before it is saved as the
 * owner's brightness setting. Covers a wake's fade-in steps and a slider drag. */
#define BL_SETTLE_MS 700
/* A fresh guest can fade its own boot screen in steps. Nothing counts as the
 * boot baseline or a user change until the guest has been lit this long. */
#define BL_SESSION_BOOT_MS 5000

static struct {
    int held;                /* the guest's hold switch is on (toggled by Power) */
    int dark;                /* the panel backlight is off */
    long long wake_until_ms; /* a host wake lights the panel until this time */
    unsigned guest_level;    /* the guest's last backlight level (0-32) */
    int headphones;          /* 1 if a plug is in the headphone jack */
    int force_route;         /* Music plays on: 0 the jack decides, 1 speaker, 2 headphones */
    int route_dirty;         /* the pin switches must be rewritten */
    uint32_t attenuation;    /* the guest's codec attenuation in cB, or HAL_MUTE */
    int volume_dirty;        /* Master must be rewritten */
    long long volume_at_ms;  /* when Master was last written */
    int guest_lit;           /* the guest has asked for a lit panel once */
    long long bl_lit_ms;     /* when the guest first lit this session */
    unsigned bl_base;        /* first settled guest level of the session (boot default) */
    unsigned bl_cand;        /* a changed guest level waiting to settle, 0 if none */
    long long bl_cand_ms;    /* when the candidate arrived */
    int bl_session;          /* the boot level of this session has been recorded */
    int bl_user_set;         /* the guest's slider was changed this session */
    unsigned last_level;     /* last nonzero guest level, for a host wake */
    long long guest_lit_at_ms; /* when the guest last turned its light on */
    long long guest_timeout_ms; /* learned guest backlight timeout, 0 if unknown */
    int wake_pending;        /* a host wake waits for hal_poll to write it */
} hal = { 0, 0, 0, 32, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0, 0 };

/* A locked wake press was not sent to the guest; drop its repeats and release
 * as well so the guest does not see a key-up without a key-down. */
static int swallow_wake_release;
static unsigned swallow_wake_code;

/* The ALSA PCM the sink plays to now (audio_route_apply keeps it current).
 * A BlueALSA route plays through a separate PCM, so the guest's volume has to
 * go to that device's mixer; card 0's Master is not in the path. */
static char hal_sink[160];
/* The route last sent to the runner ('~s', '~h' or '~b'). The runner puts
 * the guest volume on its own samples on every route, so Master and the
 * BlueALSA PCM stay at unity and the clicker can keep its own fixed level. */
static char hal_route_sent;
static void runner_key(struct runtime *runtime, char key);
/* The guest's I2S rate, updated by FRAMEOUT_EVENT_AUDIO_RATE. 44.1 kHz is
 * the power-on value every machine starts with. */
static uint32_t guest_audio_rate = 44100u;
/* The guest has reported its volume at least once. Until it has, a Bluetooth
 * sink is left at its own volume: the runtime has only a guess, and writing a
 * guessed level would override what the listener set on the headset. */
static int volume_known;

static int hal_bt_route(void)
{
    return !strncmp(hal_sink, AMIXER_BT ":", strlen(AMIXER_BT) + 1);
}

/* How long a host wake lights the panel when the guest's own backlight
 * timeout has not been learned yet. */
#define HOLD_WAKE_MS 5000
/* The runner exports guest-power once a second. Do not let a stale "screen
 * off" turn a panel dark just after the guest has lit it. */
#define GUEST_POWER_GRACE_MS 1500
/* The runner exports the guest's hold switch here. The front end mirrors it so
 * an H/L/U change from the runner, or a guest that changes hold itself, keeps
 * both sides in step and wakes a dark panel when the switch is released. */
#define GUEST_HOLD_PATH "/run/podium/guest-hold"

static void guest_hold_write(int on)
{
    int fd = open(GUEST_HOLD_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char text[2] = { on ? '1' : '0', '\n' };
        if (write(fd, text, sizeof text) != (ssize_t)sizeof text) { /* keep the switch state in memory */ }
        close(fd);
    }
}

static int guest_hold_read(void)
{
    char c = 0;
    int fd = open(GUEST_HOLD_PATH, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, &c, 1);
    close(fd);
    if (n != 1 || (c != '0' && c != '1'))
        return -1;
    return c - '0';
}

/* 1 when the music goes to the headphone pin: the choice in Music plays on
 * when one was made, else the jack. */
static int hal_on_headphones(void)
{
    return hal.force_route ? hal.force_route == 2 : hal.headphones;
}

/* The guest's brightness for a host wake, before the guest has spoken again. */
static unsigned hal_wake_level(void)
{
    if (hal.guest_level > 0)
        return hal.guest_level;
    return hal.last_level > 0 ? hal.last_level : 32u;
}

/* The guest's own backlight timeout for a locked wake, or the default. */
static long long hal_wake_ms(void)
{
    if (hal.guest_timeout_ms >= 2000 && hal.guest_timeout_ms <= 30000)
        return hal.guest_timeout_ms;
    return HOLD_WAKE_MS;
}

/* Write a backlight level (0 = off, 1-32) to the panel. The guest owns the
 * brightness: the host mirrors its level directly, with no host scaling. */
static void backlight_write(unsigned level)
{
    static unsigned shown = ~0u;
    int fd = open(BACKLIGHT_PATH, O_WRONLY | O_CLOEXEC);
    if (level > 32) level = 32;
    if (fd >= 0) {
        char text[8];
        if (level != shown) {
            shown = level;
            logline("backlight: panel %u", level);
        }
        int n = snprintf(text, sizeof(text), "%u\n", level);
        if (write(fd, text, (size_t)n) != n)
            logline("backlight: write failed: %s", strerror(errno));
        close(fd);
    }
}

/* Monotonic time in milliseconds. */
static long long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Light the panel for a host wake and let hal_poll() apply it on the next turn.
 * The guest keeps its own screen-off state, so its next backlight request is 0;
 * the wake window holds the panel lit until the guest lights it or the window
 * ends. */
static void hal_wake_panel(void)
{
    if (!hal.dark)
        return;
    hal.dark = 0;
    hal.wake_until_ms = now_ms() + hal_wake_ms();
    hal.wake_pending = 1;
}

/* Non-blocking amixer command queue so volume/route changes never stall the
 * main input/frame event loop while amixer executes. */
#define AMIXER_Q 8
struct amixer_cmd {
    char a[64], b[24], c[24];    /* a Bluetooth command: a address, b percent */
    int has_c;
    int bt;                      /* headset level instead of an amixer control */
};
static struct amixer_cmd amixer_q[AMIXER_Q];
static int amixer_qn;
static pid_t amixer_pid;
static char amixer_inflight[128];
static int amixer_inflight_bt;  /* that command carries a headset level */
/* The level this player last <b>got</b> onto the headset, 0-100. The value is
 * absolute, so there is nothing to accumulate: it is written when the guest's
 * volume differs from it, and it stays unset until a write actually lands, so
 * a stream that opens late still receives the guest's level. */
static int bt_pct;
static int bt_pct_valid;
static int bt_opened;           /* the sink has had its one "--open" */
static long long bt_retry_at;   /* no new attempt before this time (ms) */
static int bt_retries;          /* attempts since the last landed write */
static int amixer_inflight_opt; /* the running command is a "--open", not a level */

/* Reap completed async amixer child and launch next queued command if idle. */
static void amixer_pump(void)
{
    if (amixer_pid > 0) {
        int status = 0;
        pid_t r = waitpid(amixer_pid, &status, WNOHANG);
        if (r == amixer_pid) {
            if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                logline("audio: amixer sset %s failed", amixer_inflight);
                if (amixer_inflight_bt && amixer_inflight_opt) {
                    /* The headset was not opened; ask again with the next
                     * level, since a stream that opens late still needs it. */
                    bt_opened = 0;
                } else if (amixer_inflight_bt) {
                    /* The headset was not given the level - most often because
                     * its A2DP stream is not open yet. Forget the belief and
                     * try again shortly while the guest's volume stays put. */
                    bt_pct_valid = 0;
                    bt_retry_at = now_ms() + BT_RETRY_MS;
                    if (++bt_retries <= BT_RETRY_MAX)
                        hal.volume_dirty = 1;
                    else if (bt_retries == BT_RETRY_MAX + 1)
                        logline("audio: the headset took no volume in %d tries",
                                BT_RETRY_MAX);
                }
            } else if (amixer_inflight_bt && !amixer_inflight_opt) {
                bt_pct_valid = 1;        /* this level is now on the device */
                bt_retries = 0;
            }
            amixer_pid = 0;
        } else if (r < 0 && errno == ECHILD) {
            amixer_pid = 0;              /* reaped elsewhere: forget its state */
            amixer_inflight_bt = 0;
            bt_pct_valid = 0;
        }
    }
    if (amixer_pid <= 0 && amixer_qn > 0) {
        struct amixer_cmd cmd = amixer_q[0];
        if (amixer_qn > 1)
            memmove(&amixer_q[0], &amixer_q[1], (size_t)(amixer_qn - 1) * sizeof(amixer_q[0]));
        amixer_qn--;
        amixer_inflight_bt = cmd.bt;
        amixer_inflight_opt = cmd.bt && cmd.a[0] == '-';
        if (cmd.bt && !amixer_inflight_opt)
            bt_pct = atoi(cmd.b);        /* what this attempt asks for */
        snprintf(amixer_inflight, sizeof(amixer_inflight), "%s %s %s",
                 cmd.bt ? "Bluetooth" : AMIXER_BT,
                 cmd.a, cmd.b);
        pid_t pid = fork();
        if (pid == 0) {
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO)
                    close(devnull);
            }
            if (cmd.bt)              /* both forms: podium-btvol A B ("--open" as A) */
                execl(BTVOL, "podium-btvol", cmd.a, cmd.b, (char *)NULL);
            else
                execl(AMIXER, "amixer", "-q", "-c", "0", "sset",
                      cmd.a, cmd.b, cmd.has_c ? cmd.c : NULL, (char *)NULL);
            _exit(127);
        }
        if (pid > 0)
            amixer_pid = pid;
    }
}

/* Queue an amixer sset command, coalescing duplicate queued controls. bt picks
 * the BlueALSA PCM instead of card 0. */
static void amixer_dev(int bt, const char *a, const char *b, const char *c)
{
    for (int i = 0; i < amixer_qn; i++) {
        if (amixer_q[i].bt == bt && strcmp(amixer_q[i].a, a) == 0) {
            /* The level is absolute, so a newer one replaces the queued one. */
            snprintf(amixer_q[i].b, sizeof(amixer_q[i].b), "%s", b ? b : "");
            snprintf(amixer_q[i].c, sizeof(amixer_q[i].c), "%s", c ? c : "");
            amixer_q[i].has_c = (c != NULL);
            amixer_pump();
            return;
        }
    }
    if (amixer_qn < AMIXER_Q) {
        struct amixer_cmd *dst = &amixer_q[amixer_qn++];
        snprintf(dst->a, sizeof(dst->a), "%s", a ? a : "");
        snprintf(dst->b, sizeof(dst->b), "%s", b ? b : "");
        snprintf(dst->c, sizeof(dst->c), "%s", c ? c : "");
        dst->has_c = (c != NULL);
        dst->bt = bt;
    }
    amixer_pump();
}

/* Queue an amixer sset command on card 0. */
static void amixer3(const char *a, const char *b, const char *c)
{
    amixer_dev(0, a, b, c);
}

/* The A2DP device a route names ("bluealsa:DEV=<address>,PROFILE=a2dp"), as
 * the address podium-btvol needs. Returns 0 when the route carries none, or
 * carries something that is not a device address (it reaches a command line). */
static int bt_mac(char *out, size_t size)
{
    const char *dev = strstr(hal_sink, "DEV=");
    const char *start, *end;
    size_t n;

    if (!dev)
        return 0;
    start = dev + 4;
    end = strchr(start, ',');
    n = end ? (size_t)(end - start) : strlen(start);
    if (n == 0 || n >= size || strspn(start, "0123456789abcdefABCDEF:") != n)
        return 0;
    memcpy(out, start, n);
    out[n] = 0;
    return 1;
}

/* Apply pending routing and volume changes. Call from the main loop; it does
 * nothing while there is nothing to change or the volume period has not
 * passed. Routing is applied before volume so the new pin gets its own
 * ceiling. */
static int guest_screen_off(void);
static int keep_awake_forced(void);

static char hal_route_now(void)
{
    if (hal_bt_route()) return 'b';
    return hal_on_headphones() ? 'h' : 's';
}

/* Send a multi-byte frame to the guest runtime in one atomic write(). */
static void runner_write(struct runtime *runtime, const char *buf, size_t len)
{
    if (runtime->in_fd < 0 || !buf || !len)
        return;
    if (write(runtime->in_fd, buf, len) != (ssize_t)len)
        logline("input: guest pipe write failed: %s", strerror(errno));
}

/* Tell the runner where the PCM is going. It needs this to leave the clicker
 * off a headset and to know whether it owns the volume (local outputs) or
 * BlueALSA does (Bluetooth). */
static void hal_send_route(struct runtime *runtime)
{
    char route = hal_route_now();
    /* A stopped runner has no route state. Forget what was sent, so the next
     * start (or restart) gets the route before it plays anything. */
    if (!runtime->started) {
        hal_route_sent = 0;
        return;
    }
    if (route == hal_route_sent) return;
    hal_route_sent = route;
    char msg[2] = { '~', route };
    runner_write(runtime, msg, sizeof(msg));
}

static void hal_poll(struct runtime *runtime)
{
    amixer_pump();
    hal_send_route(runtime);
    int guest_held = guest_hold_read();
    if (guest_held >= 0 && guest_held != hal.held) {
        hal.held = guest_held;
        iridium_overlay_chord_reset(&radio.chord);
        if (!hal.held)
            hal_wake_panel();
        logline("hold: guest %s", hal.held ? "on" : "off");
    }
    if (radio.pid > 0)                   /* the radio menu keeps the panel lit */
        goto audio;
    if (hal.wake_pending) {
        hal.wake_pending = 0;
        if (!hal.dark)
            backlight_write(hal_wake_level());
    }
    /* The wake window a press opened has ended. If the guest has meanwhile
     * asked for the light to be off, honour it now; if the guest is still
     * lit, leave the panel to the guest - its own screen timeout is what
     * turns an iPod's light off, and forcing it here would cut that short.
     * The window is the marker: 0 means no press is pending. */
    if (!hal.dark && hal.wake_until_ms && now_ms() >= hal.wake_until_ms) {
        hal.wake_until_ms = 0;
        if (hal.guest_level == 0) {
            hal.dark = 1;                /* the guest turned its light off */
            backlight_write(0);
        }
    }
    /* Some guests time the display out without a backlight write the front
     * end can see. The runner's exported state is then the only evidence. */
    /* The testing override keeps the panel lit: the guest's own idle timer
     * otherwise mirrors "off" here and a capture finds a frozen frame. */
    /* The override keeps the panel lit even when the guest's own idle timer
     * has asked for the backlight off. It deliberately does not inject a
     * power or Menu key: the keep-awake nudge already gives the guest wheel
     * input, and a forced power press during boot or a screen-off transition
     * left the guest on a black display. */
    if (keep_awake_forced() && (hal.dark || guest_screen_off())) {
        hal.dark = 0;
        hal.wake_until_ms = 0;
        backlight_write(32);
    }
    /* The file holds the previous guest's state until the new runner writes
     * its first state. Do not let that stale "screen off" darken the boot
     * screen: apply the fallback only after this guest has lit the panel and
     * the grace has passed. */
    if (!hal.dark && !hal.wake_until_ms && !keep_awake_forced() &&
        guest_screen_off() && hal.guest_lit_at_ms &&
        now_ms() - hal.guest_lit_at_ms >= GUEST_POWER_GRACE_MS) {
        hal.dark = 1;
        backlight_write(0);
        logline("screen: guest display off");
    }
audio:
    if (hal.route_dirty) {
        hal.route_dirty = 0;
        /* Y2Audio calls its DAPM pin switches "Headphone Switch" and
         * "Speaker Switch" (y2-cs43131.c). The card only changes one pin at
         * a time while a stream runs, so clear the other output first. The
         * older unprefixed names stay as a fallback for earlier kernels. */
        if (hal_on_headphones()) {
            amixer3("Speaker Switch", "off", NULL);
            amixer3("Headphone Switch", "on", NULL);
            amixer3("Speaker", "off", NULL);
            amixer3("Headphone", "on", NULL);
        } else {
            amixer3("Headphone Switch", "off", NULL);
            amixer3("Speaker Switch", "on", NULL);
            amixer3("Headphone", "off", NULL);
            amixer3("Speaker", "on", NULL);
        }
        /* The analog headphone amp has its own three-step gain. Its power-on
         * default is Low, which made the guest's full scale quiet even with
         * Master at 0 dB. The guest's volume is the only level control; this
         * fixed gain just gives the amp the headroom the Y2 was built with. */
        amixer3("HP Output Level", "High", NULL);
        amixer3("Master", "0dB", NULL);
        logline("audio: output %s%s", hal_on_headphones() ? "headphones" : "speaker",
                hal.force_route ? " (chosen in Music plays on)" : "");
        hal.volume_dirty = 1;
        hal.volume_at_ms = 0;
    }
    if (hal.volume_dirty && now_ms() - hal.volume_at_ms >= HAL_VOLUME_PERIOD_MS) {
        hal.volume_dirty = 0;
        hal.volume_at_ms = now_ms();
        if (hal_bt_route()) {
            /* The PCM stays at unity and the runtime applies the guest volume,
             * exactly as it does for the speaker and the jack. The player's
             * piezo click is mixed into that PCM after the gain, so it keeps
             * one quiet level on a headset while the music moves; a PCM whose
             * own volume followed the guest would scale the click too. The
             * BlueALSA value is written once per sink (and after a failed
             * attempt), because 100 is a constant and not the guest's level. */
            char mac[24];
            unsigned pct = 100;
            if (!volume_known)    /* never override a headset with a guess */
                return;
            if (!bt_mac(mac, sizeof(mac))) {
                logline("audio: %s names no Bluetooth address", hal_sink);
                return;
            }
            if (bt_pct_valid && bt_pct == (int)pct)
                return;           /* the PCM is already at unity */
            if (now_ms() < bt_retry_at)
                return;           /* the last attempt failed; wait it out */
            /* Queued before the level and run before it by the single child:
             * opens the headset to full, then puts the PCM in software mode. */
            if (!bt_opened) {
                bt_opened = 1;
                amixer_dev(1, "--open", mac, NULL);
            }
            {
                char value[8];
                snprintf(value, sizeof(value), "%u", pct);
                amixer_dev(1, mac, value, NULL);
            }
            logline("audio: guest volume %u cB -> Bluetooth PCM unity (runtime gain)",
                    hal.attenuation);
            return;
        }
        /* The runner applies the guest volume to its PCM, after the clicker
         * has been kept separate; Master is pinned at 0dB on route changes. */
        logline("audio: guest volume %u cB -> runtime gain", hal.attenuation);
    }
    amixer_pump();
}

/* Handle one runtime event from the frame pipe. */
static void hal_event(uint16_t kind, uint32_t value)
{
    if (kind == FRAMEOUT_EVENT_VOLUME) {
        uint32_t left = value & 0xffff, right = value >> 16;
        volume_known = 1;
        /* Both channels move together in the iPod UI; use the quieter one so
         * a balance difference can never make the output louder. */
        uint32_t att = (left == HAL_MUTE && right == HAL_MUTE) ? HAL_MUTE
                       : (left > right ? left : right);
        if (att != hal.attenuation) {
            hal.attenuation = att;
            hal.volume_dirty = 1;
        }
    } else if (kind == FRAMEOUT_EVENT_AUDIO_RATE) {
        if (value >= 8000u && value <= 96000u)
            guest_audio_rate = value;
    } else if (kind == FRAMEOUT_EVENT_GAME) {
        static int warned;
        if (!iridium_overlay_allowed(hal.held)) {
            if (!warned) {
                logline("games: ignored a request while hold is on");
                warned = 1;
            }
        } else {
            warned = 0;
            game.requested = 1;
        }
    } else if (kind == FRAMEOUT_EVENT_RADIO) {
        static int warned;
        if (!radio.pid) {
            if (!iridium_overlay_allowed(hal.held)) {
                /* The guest asked for a host menu while its own padlock is
                 * up. RetailOS and Rockbox have their own hold policies;
                 * a host overlay must not be a way around them. */
                if (!warned) {
                    logline("radio: ignored a menu request while hold is on");
                    warned = 1;
                }
            } else {
                warned = 0;
                radio.requested = (int)(value > 2 ? 0 : value) + 1;
            }
        }
    } else if (kind == FRAMEOUT_EVENT_BACKLIGHT) {
        uint32_t level = value > 32 ? 32u : value;
        /* The Linux radio menu owns the panel and the keys: the guest gets
         * no input meanwhile, so its idle timer runs out and it asks for
         * the light to go off. Obeying would leave a dark screen nobody can
         * wake (the keys go to the menu). Remember the level, apply nothing;
         * radio_poll() lights the panel for the menu. */
        if (radio.pid > 0) {
            hal.guest_level = level;
            return;
        }
        /* A guest that asks for light is awake: the panel is not dark any
         * more, and the guest owns the light again, so any host wake window
         * ends here. */
        int was_lit = hal.guest_lit;
        int was_dark = hal.dark;
        if (level > 0) {
            if (!was_lit)
                hal.bl_lit_ms = now_ms();
            hal.guest_lit = 1;
            hal.dark = 0;
            hal.wake_until_ms = 0;
            hal.wake_pending = 0;
        } else if (!hal.guest_lit) {
            /* A firmware can write 0 before its UI lights the panel. The
             * panel is showing the boot screen; a zero here is not a request
             * to go dark yet. */
            hal.guest_level = 0;
            return;
        }
        /* A wake from a host press lights the panel while the guest still
         * believes its screen is off, so the guest's next backlight message is
         * 0; obeying it flashed the panel off in the same second (Rockbox,
         * 2026-12-04: "flickers on and off"). Remember the guest's wish and
         * let the wake window finish; hal_poll() applies it at the end. */
        if (level == 0 && now_ms() < hal.wake_until_ms) {
            hal.guest_level = 0;
            return;
        }
        /* Turning the light off is immediate: a locked or timed-out screen
         * must never stay lit. Turning it on is immediate too, so a wake is
         * not held back behind a settle delay. */
        if (level == 0 || hal.dark) {
            if (level == 0 && !hal.held && !was_dark &&
                hal.guest_level > 0 && hal.guest_lit_at_ms) {
                long long dur = now_ms() - hal.guest_lit_at_ms;
                if (dur >= 2000 && dur <= 30000)
                    hal.guest_timeout_ms = dur;
            }
            hal.guest_level = level;
            if (!hal.dark) {
                backlight_write(0);
                hal.dark = 1;
            }
            return;
        }
        if (level == hal.guest_level && !was_dark)
            return;
        if (was_dark || hal.guest_level == 0)
            hal.guest_lit_at_ms = now_ms();
        hal.last_level = level;
        hal.guest_level = level;
        backlight_write(level);
    }
}

/* Whether the guest has turned its own display off. The runner exports this
 * state; the guest's backlight writes are not modeled on every image, so the
 * front end cannot infer it from mach_backlight alone. */
static int guest_screen_off(void)
{
    char text[64];
    int fd = open("/run/podium/guest-power", O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0)
        return 0;
    n = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    text[n] = 0;
    return strstr(text, "screen-off") != NULL || strstr(text, "idle") != NULL;
}

/* Drop the previous guest's exported power state when a new guest starts.
 * The runner writes its own state on its first poll; until then, the old
 * "screen-off" must not be read as the new guest's screen. */
static void guest_power_reset(void)
{
    int fd = open("/run/podium/guest-power",
                  O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        ssize_t w = write(fd, "booting\n", 8);
        (void)w;
        close(fd);
    }
}

/* Presses of Power closer together than this are one press (contact bounce
 * and accidental double taps would otherwise toggle hold twice). */
#define POWER_DEBOUNCE_MS 300

/* Power was pressed. It is the Y2's Hold switch: every press toggles the
 * guest's hold state and nothing else. It never changes the backlight, so a
 * lit screen stays lit and the guest's own timeout decides when it goes dark.
 * Returns the byte to send to the guest: 'L' (hold on) or 'U' (hold off) set
 * the switch absolutely, so the front end and the guest cannot drift apart;
 * 0 for a bounced press. */
static char hal_power_pressed(void)
{
    static long long last_ms;
    long long now = now_ms();

    if (now - last_ms < POWER_DEBOUNCE_MS)
        return 0;
    last_ms = now;
    hal.held = !hal.held;
    guest_hold_write(hal.held);    /* avoid a stale runner export undoing the toggle */
    /* A key can be down before the switch changes. Throw away any partial
     * chord now so the next press after unlocking cannot complete one that
     * began in a pocket. */
    iridium_overlay_chord_reset(&radio.chord);
    /* Entering hold leaves the panel as it is; releasing hold while it is dark
     * brings the panel back so the player is usable again. */
    if (!hal.held)
        hal_wake_panel();
    logline("hold: %s", hal.held ? "on" : "off");
    return hal.held ? 'L' : 'U';
}

/* A new guest is starting: the switch starts off on both sides. */
static char hal_hold_reset(void)
{
    hal.held = 0;
    guest_hold_write(0);
    iridium_overlay_chord_reset(&radio.chord);
    hal.dark = 0;
    hal.guest_lit = 0;
    hal.guest_lit_at_ms = 0;
    hal.guest_timeout_ms = 0;
    hal.last_level = 32;
    hal.wake_pending = 0;
    hal.wake_until_ms = 0;
    guest_power_reset();             /* the previous guest's screen-off is stale */
    backlight_write(32);             /* the guest's boot screen must be visible */
    logline("screen: guest start");
    return 'U';
}

/* An allowed button on a dark screen lights the real panel for a glance. The
 * guest keeps its own screen-off state, so its next backlight request is 0;
 * hal_poll applies that when the wake window ends. This covers both a held
 * guest (its lock screen or screensaver) and a guest that timed its own
 * display out while playing. A locked press only lights the panel and is
 * swallowed; an unlocked press also goes to the guest, so Select works from a
 * dark screen. The panel holds the guest's own last frame (a real Classic's
 * transflective LCD needs no separate image). Returns 1 when the press must
 * not reach the guest. */
static int hal_screen_wake_key(void)
{
    if (!hal.dark)
        return 0;
    hal_wake_panel();
    return hal.held;
}

/* A wheel touch on a dark screen wakes the host panel for both locked and
 * unlocked guests. A locked pad touch is then swallowed by the caller; an
 * unlocked touch goes to the guest and its own backlight takes over. */
static void hal_screen_wake_wheel(void)
{
    if (hal.dark)
        hal_wake_panel();
}

/* Write the presenter path's live state for tests and logs. The handshake is:
 * main loop drains a guest frame -> queues it to the presenter worker (or
 * presents directly) -> worker presents; hal.dark gates the queue. A stale
 * panel with alive guest shows either done_seq behind queued_seq/busy, or a
 * growing drop count (drop=dark/radio/hidden), or no frames_read growth. */
#define PANEL_STATE_PATH "/run/podium/panel-state"
static void panel_state_write(struct panel *panel, struct runtime *rt)
{
    static int prev_dark = -1, prev_lit = -1, prev_held = -1, prev_off = -1, prev_active = -1;
    static const char *prev_drop = "";
    unsigned long long q = 0, d = 0;
    int busy = 0, active = g_pres.active;
    long long now = now_ms();
    int off = guest_screen_off();
    unsigned int fb_hash = 0;
    if (panel->pixels) {
        const unsigned int *pp = panel->pixels;
        unsigned int h = 2166136261u;
        for (size_t i = 0; i < (size_t)panel->width * (size_t)panel->height; i++)
            h = (h ^ (pp[i] & 0xffffffu)) * 16777619u;
        fb_hash = h;
    }

    if (active) {
        pthread_mutex_lock(&g_pres.lock);
        q = g_pres.queued_seq; d = g_pres.done_seq; busy = g_pres.busy;
        pthread_mutex_unlock(&g_pres.lock);
    }
    char buf[720];
    int n = snprintf(buf, sizeof buf,
        "frames_read=%llu presented=%llu dropped=%llu drop=%s queued=%llu done=%llu busy=%d active=%d dark=%d lit=%d level=%u held=%d guest_off=%d radio=%d frame_age_ms=%lld present_age_ms=%lld input_age_ms=%lld frame_seen=%d seq=%u frame_hash=%08x presented_hash=%08x fb_hash=%08x upscale=%d enhance=%d\n",
        g_frames_read, g_frames_presented, g_frames_dropped, g_drop_why, q, d, busy, active,
        hal.dark, hal.guest_lit, hal.guest_level, hal.held, off, radio.pid > 0 ? 1 : 0,
        rt->last_frame_ms ? now - rt->last_frame_ms : -1,
        g_last_presented_ms ? now - g_last_presented_ms : -1,
        rt->last_input_ms ? now - rt->last_input_ms : -1, rt->frame_seen,
        g_last_seq, g_frame_hash, g_presented_frame_hash, fb_hash,
        g_guest_upscale, g_guest_enhance);
    if (n > 0) {
        int fd = open(PANEL_STATE_PATH ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            ssize_t w = write(fd, buf, (size_t)n);
            (void)w;
            close(fd);
            rename(PANEL_STATE_PATH ".tmp", PANEL_STATE_PATH);
        }
    }
    if (hal.dark != prev_dark || hal.guest_lit != prev_lit || hal.held != prev_held ||
        off != prev_off || active != prev_active || strcmp(g_drop_why, prev_drop) != 0) {
        prev_dark = hal.dark; prev_lit = hal.guest_lit; prev_held = hal.held;
        prev_off = off; prev_active = active; prev_drop = g_drop_why;
        logline("panel: dark=%d lit=%d level=%u held=%d guest_off=%d active=%d read=%llu presented=%llu dropped=%llu drop=%s q=%llu d=%llu busy=%d",
                hal.dark, hal.guest_lit, hal.guest_level, hal.held, off, active,
                g_frames_read, g_frames_presented, g_frames_dropped, g_drop_why, q, d, busy);
    }
}

static int key_trace = -1;       /* PODIUM_KEY_TRACE: log every key event */
static int vol_invert = -1;      /* /data/podium/vol-invert or PODIUM_VOL_INVERT=1 */
/* A finger is on the ring (set by wheel_pad_poll). */
static int wheel_touch;
/* Last time the pad reported a real touch change. A mask that stays set after
 * a lift is stale after 250 ms and must not suppress the physical wheel. */
static long long wheel_pad_last_ms;

/* Return 1 when key code acts as Menu/Back for navigation and the Quick Menu
 * chord. */
static int is_menu_key(unsigned code)
{
    return code == KEY_BACK || code == KEY_MENU || code == KEY_ESC;
}

/*
 * Return 1 when volume button wheel polarity is inverted so Vol+ scrolls up
 * instead of clockwise (Volume Up on Now Playing). Cached on first check.
 */
static int vol_wheel_inverted(void)
{
    if (vol_invert < 0)
        vol_invert = (getenv("PODIUM_VOL_INVERT") != NULL ||
                      access("/data/podium/vol-invert", F_OK) == 0) ? 1 : 0;
    return vol_invert;
}

/* Both volume buttons together take a screenshot of the panel. The helper
 * reads /dev/fb0 and queues the copy into the vPod Photos folder. */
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
        logline("guest: volume chord: screenshot");
        screenshot_take();
    }
}

/* 1 while a running guest owns the panel: it has started and drawn a visible
 * frame. Before that, and after the runner stops, the boot, restart, stopped
 * or error screen owns the panel and the host keeps Power lock for itself. */
static int guest_owns_panel(const struct runtime *runtime)
{
    return runtime->started && runtime->visible_seen;
}

/* 1 while the panel is dark: frames are drained but not drawn. */
static int hal_panel_dark(void)
{
    return hal.dark;
}

/* Record the headphone jack state; the change is applied by hal_poll(). */
static void hal_set_headphones(int inserted)
{
    if (inserted != hal.headphones) {
        hal.headphones = inserted;
        hal.route_dirty = 1;
    }
}

/* Open every evdev node (or nodes under PODIUM_INPUT_DIR for tests). The wheel
 * and navigation devices are identified by name for logging, but all readable
 * nodes are polled so a board revision with different numbering still works. */
static void inputs_open(struct inputs *inputs)
{
    const char *dir = getenv("PODIUM_INPUT_DIR");
    inputs->count = 0;
    memset(inputs->fd, -1, sizeof(inputs->fd));
    if (!dir || !*dir)
        dir = "/dev/input";

    for (int i = 0; i < MAX_INPUTS; i++) {
        char path[256];
        char name[64] = {0};
        int fd;

        snprintf(path, sizeof(path), "%s/event%d", dir, i);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        /* A Bluetooth audio device's AVRCP node is the speaker's keypad, not
         * this player's: its Back must not be a Menu hold and its Power must
         * not flick the hold switch (iridium-inputs.h). */
        if (!iridium_input_is_own(fd, name)) {
            logline("input %s: %s (a Bluetooth device's keys; ignored)", path, name);
            close(fd);
            continue;
        }
        if (strcmp(name, HEADPHONE_INPUT_NAME) == 0) {
            /* The jack switch only reports changes; read its state now. */
            unsigned long sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
            if (ioctl(fd, EVIOCGSW(sizeof(sw)), sw) >= 0)
                hal_set_headphones((sw[SW_HEADPHONE_INSERT / (8 * sizeof(long))] >>
                                    (SW_HEADPHONE_INSERT % (8 * sizeof(long)))) & 1);
            hal.route_dirty = 1;
        }
        inputs->fd[inputs->count] = fd;
        snprintf(inputs->name[inputs->count], sizeof(inputs->name[0]), "%s",
                 name);
        logline("input %s: %s", path, name);
        inputs->count++;
    }
    logline("input: %d node(s)", inputs->count);
}

/* Send one byte to the guest runtime. A closed pipe is not fatal: the panels
 * and the status screen keep working. Only keys that ask the UI to redraw
 * are stamped, so the wedge guard can tell a guest that answered a press
 * from one that ignored it; key releases and lock-state bytes draw nothing. */
static int g_key_synthetic;   /* a keep-awake nudge, not a person's key */

static void runner_key(struct runtime *runtime, char key)
{
    if (runtime->in_fd < 0)
        return;
    if (write(runtime->in_fd, &key, 1) != 1)
        logline("input: guest pipe write failed: %s", strerror(errno));
    else if (!g_key_synthetic && wedge_key_expects_frame((unsigned char)key))
        runtime->last_input_ms = now_ms();
}

/* When a person last pressed a key or turned the wheel (time(NULL) seconds,
 * 0 = never). Set by handle_event(); read by the keep-awake nudge, which must
 * not interleave its own detents with a person's. */
static long g_last_input_s;

/* ---- The wheel as a touch surface ----
 *
 * The stock wheel driver is a spinner: one step key per detent and nothing at
 * all for a thumb that lands and lifts without turning. The Classic games read
 * the wheel as a surface (touch bit and ring position), so a game that asks
 * for a tap is unplayable on the keys alone. This reads the controller's 15
 * pad bits over I2C and iridium-wheel-pad.h turns them into ring positions and
 * whole rows. Rows go to the guest as the same 'e'/'q' keys the driver sends;
 * a touch goes as '@' + position and '&' for the lift, which the runner turns
 * into the guest's own touch packet. If the bus does not answer, nothing is
 * sent and the step keys remain the only source: the fallback is the stock
 * path, not a broken one. */
static struct iwp_src wheel_pad;
static struct iwp_follow wheel_follow;
static int wheel_pad_on;
/* Frames have arrived within the last few seconds. The controller sleeps when
 * the ring is idle, so "open" alone does not mean "working": the step keys
 * must keep the wheel until a frame proves the pad source is live. */
static int wheel_pad_live;
static long long wheel_pad_live_ms;
static long long wheel_pad_activity_ms;   /* last hardware key/touch event */
#define WHEEL_PAD_LIVE_MS 3000
/* Poll the pad only while a finger is on the ring or shortly after a hardware
 * key event. The controller is awake all the time on this kernel, so an
 * unconditional 4 ms poll kept the main loop in mtk_i2c_transfer and starved
 * frame presentation and input. */
#define WHEEL_PAD_PROBE_WINDOW_MS 3000
#define WHEEL_PAD_IDLE_MS 600
#define WHEEL_PAD_IDLE_PROBE_MS 250
#define WHEEL_PAD_FORCE_FLAG "/data/iridium/wheel-pad"

/* Open the pad source. IRIDIUM_WHEEL_PADS=0 disables it (a test or a board
 * whose controller answers differently); IRIDIUM_WHEEL_I2C names another bus. */
/* The wheel controller sits at I2C address 0x51, but the Linux bus number is
 * not fixed across the Y2 kernels: the current image binds apt32f-wheel at
 * 1-0051 (i2c-1), while older images had it on i2c-0. Find the bus that owns
 * the apt32f-wheel device instead of assuming one; the environment override
 * still wins and the old bus stays as the fallback. */
static void wheel_pad_bus_path(char *path, size_t len)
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

static void wheel_pad_start(void)
{
    const char *off = getenv("IRIDIUM_WHEEL_PADS");
    char path[64];

    if (off && (!*off || !atoi(off)))
        return;
    wheel_pad_bus_path(path, sizeof path);
    wheel_pad_on = iwp_open(&wheel_pad, path);
    if (!wheel_pad_on && !getenv("IRIDIUM_WHEEL_I2C")) {
        wheel_pad_on = iwp_open(&wheel_pad, "/dev/i2c-0");
        if (wheel_pad_on) snprintf(path, sizeof path, "/dev/i2c-0");
    }
    iwp_prepare(&wheel_follow);
    logline("wheel: pad source %s (%s)%s", wheel_pad_on ? "open" : "unavailable", path,
            wheel_pad_on ? " (the step keys carry it until frames arrive)" :
                           " (the step keys carry the wheel)");
}

/* Read the pad mask and send what changed. Polled at the controller's own
 * frame rate; a row is one 'e'/'q', exactly as a stock step key would be. */
static void wheel_pad_poll(struct runtime *runtime)
{
    static long long next_ms;
    static int mode_seen;
    static int touch_pos = IWP_NONE;   /* the last absolute angle sent */
    static int touch_target = IWP_NONE;/* the place the follower last reported */
    static long long touch_sent_ms;
    struct iwp_events ev;
    long long now;

    if (!wheel_pad_on || radio.pid > 0)
        return;
    now = now_ms();
    if (now < next_ms)
        return;
    int forced = access(WHEEL_PAD_FORCE_FLAG, F_OK) == 0;
    int recent = now - wheel_pad_activity_ms <= WHEEL_PAD_PROBE_WINDOW_MS;
    if (wheel_pad_live)
        next_ms = now + 4;
    else if (forced || recent)
        next_ms = now + 16;
    else
        next_ms = now + WHEEL_PAD_IDLE_PROBE_MS;   /* slow touch wake only */
    int mask = iwp_mask(&wheel_pad);
    wheel_touch = mask > 0;
    if (mask < 0) {
        if (wheel_pad_live) {
            wheel_pad_live = 0;
            logline("wheel: pad source error; the step keys carry the wheel");
        }
        next_ms = now + 500;   /* do not hammer a stuck bus */
        return;
    }
    if (mask == 0 && !wheel_pad_live) {
        /* Probing after a key event: the controller answers, but no finger is
         * down yet. Stay with the step keys until a touch arrives. */
        mode_seen = 0;
        return;
    }
    if (!wheel_pad_live)
        logline("wheel: pad source live");
    wheel_pad_live = 1;
    wheel_pad_live_ms = now;
    /* The kernel puts the controller back to normal mode when it resumes it.
     * With no finger down, re-assert test mode at once after a sleep and then
     * once a second, so a session that spans one keeps its mask source. */
    static long long mode_ms;
    if (mask) {
        mode_seen = 1;
    } else if (!mode_seen || now - mode_ms >= 1000) {
        mode_ms = now;
        iwp_test_mode(&wheel_pad);
    }
    iwp_read(&wheel_follow, iwp_position(mask), now, &ev);
    if (ev.down || ev.rows || ev.lift || ev.pos != IWP_NONE)
        wheel_pad_last_ms = now;
    int idle = (mask == 0 && now - wheel_pad_last_ms > WHEEL_PAD_IDLE_MS);
    /* Any pad movement wakes a dark host screen, held or not. Hold then blocks
     * the wheel in the guest: no touch reaches it, a finger that was down is
     * released, and the follower restarts for a fresh touch-down on unlock. */
    if (hal.dark && (ev.down || ev.rows || ev.pos != IWP_NONE))
        hal_screen_wake_wheel();
    if (hal.held) {
        if (touch_pos != IWP_NONE) {
            runner_key(runtime, '&');
            touch_pos = touch_target = IWP_NONE;
        }
        iwp_prepare(&wheel_follow);
        goto done;
    }
    /* The guest's own wheel node emits a pulse before the guest has painted,
     * and the boot code is not ready for a touch packet: hold the pad path
     * back for the same two seconds the step keys wait. */
    if (!runtime->first_frame_at || time(NULL) - runtime->first_frame_at < 2)
        goto done;
    if (ev.pos != IWP_NONE || ev.rows) {
        g_last_input_s = (long)time(NULL);
    }
    /* A new touch always starts from a released ring. Without the lift first,
     * a touch that lands while a step gesture still owns the wheel is read as
     * a moved finger, not a touch-down, and a game never sees the finger. */
    if (ev.down) {
        /* Name the sector on every touch-down. This is the owner's answer used
         * at runtime: the log says N/NE/E... for the same mask the touch packet
         * carries, so a reported zone and the guest's position can be compared. */
        logline("wheel: touch %s (mask %03x)",
                iwp_compass_name(iwp_compass(mask)), mask);
        runner_key(runtime, '&');
    }
    if (ev.pos != IWP_NONE)
        touch_target = ev.pos;
    if (touch_target != IWP_NONE &&
        (ev.down || touch_pos == IWP_NONE || touch_pos != touch_target)) {
        /* One packet per physical position change. The old catch-up loop sent
         * several @ packets in one poll and split a single pad crossing into
         * bursts, which the guest's own wheel decoder read as fast turns and
         * accelerated across multiple list rows. Let the pad's crossing cadence
         * drive the decoder exactly as a real wheel's sensor does. */
        char msg[4];
        touch_pos = touch_target;
        touch_sent_ms = now;
        snprintf(msg, sizeof(msg), "@%02x", (unsigned)touch_pos % 120u);
        runner_write(runtime, msg, 3);
    }
    if (ev.rows) {
        /* The touch packets above already carry the finger's movement: the
         * guest's own scroll decoder turns the position delta into rows and
         * accelerates it. Sending 'e'/'q' as well moved two rows per touch
         * and made the volume bar jump two pixels a detent. Keep the piezo
         * click and the keep-awake stamp, not the duplicate key. */
        if (!hal.held)
            click();
    }
    if (ev.lift) {
        touch_pos = touch_target = IWP_NONE;
        runner_key(runtime, '&');
    }
    /* A game reads the wheel as a surface: keep the absolute angle fresh while
     * the finger rests, the way the stock sensor repeats it every scan. */
    if (wheel_touch && !ev.lift && touch_pos != IWP_NONE &&
        now - touch_sent_ms >= 100) {
        char msg[4];
        touch_sent_ms = now;
        snprintf(msg, sizeof(msg), "@%02x", (unsigned)touch_pos % 120u);
        runner_write(runtime, msg, 3);
    }
done:
    if (idle) {
        wheel_pad_live = 0;
        mode_seen = 0;
        logline("wheel: pad source idle; the step keys carry the wheel");
    }
}

/* Translate one evdev event into the guest's key protocol.
 *
 * Wheel: up/anticlockwise is 'q', down/clockwise is 'e'.
 * Buttons: select 'C', menu 'M', left 'B', right 'F', play 'P'; the lower-case
 * byte is the release the runtime expects before the next press. */
/* Act on a completed overlay gesture: release every chord key (the guest saw
 * some of them pressed, the completing key was not forwarded), then open the
 * Quick Menu or toggle upscaling. */
static void overlay_chord_action(struct runtime *runtime, int action)
{
    runner_key(runtime, 'm');       /* Menu */
    runner_key(runtime, 0);         /* Select */
    runner_key(runtime, 'b');       /* Left */
    runner_key(runtime, 'f');       /* Right */
    runner_key(runtime, 'p');       /* Play/Pause */
    if (action == IRIDIUM_OVERLAY_UPSCALE)
        upscale_toggle();
    else if (action == IRIDIUM_OVERLAY_MENU)
        radio.requested = 1;
}

static void handle_event(struct runtime *runtime, const struct input_event *event)
{
    if (event->type == EV_SW && event->code == SW_HEADPHONE_INSERT) {
        hal_set_headphones(event->value != 0);
        return;
    }
    if (event->type != EV_KEY)
        return;
    if (event->value == 1)
        wheel_pad_activity_ms = now_ms();
    /* The radio menu reads the keys itself while it is open, including the
     * volume screenshot chord. Leave those keys to podium-radio so one chord
     * press makes one screenshot. */
    if (radio.pid > 0)
        return;
    /* Both volume buttons are a screenshot chord, even while the hold switch
     * is on. */
    if (event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN)
        vol_chord_event(event->code, event->value);
    /* A person is using the player: the keep-awake nudge stands aside. */
    g_last_input_s = (long)time(NULL);
    /* Menu+Select opens the Quick Menu; Left+Right+Play/Pause toggles guest
     * upscaling. Every key goes to the guest at once. If the chord completes,
     * overlay_chord_action() releases the keys the guest already saw, and the
     * remaining chord-key events are swallowed until all keys are up. */
    int chord_key = is_menu_key(event->code) || event->code == KEY_ENTER ||
                    event->code == KEY_LEFT || event->code == KEY_RIGHT ||
                    event->code == KEY_PLAYPAUSE;
    if (chord_key) {
        int was_fired = radio.chord.fired;
        int action = iridium_overlay_chord_event(
            hal.held, is_menu_key(event->code), event->code == KEY_ENTER,
            event->code == KEY_LEFT, event->code == KEY_RIGHT,
            event->code == KEY_PLAYPAUSE, event->value, &radio.chord);
        if (action != IRIDIUM_OVERLAY_NONE) {
            overlay_chord_action(runtime, action);
            return;
        }
        if (was_fired)
            return;
    }

    /* PODIUM_KEY_TRACE=1 logs every key this program receives. Off by
     * default; used to check that the input path yields the expected codes. */
    if (key_trace < 0)
        key_trace = getenv("PODIUM_KEY_TRACE") != NULL;
    if (key_trace)
        logline("key: code %d value %d", event->code, event->value);

    /* A locked, dark screen lights its last frame and swallows the press. On
     * an unlocked device the press also goes to the guest, so one Select or
     * Menu both wakes the screen and acts. */
    if (swallow_wake_release) {
        if (event->code == swallow_wake_code && event->value != 1) {
            if (event->value == 0)
                swallow_wake_release = 0;
            return;
        }
        if (event->value == 1)
            swallow_wake_release = 0;   /* a fresh press is not the old release */
    }
    if (event->value == 1 &&
        (event->code == KEY_ENTER || is_menu_key(event->code) ||
         event->code == KEY_LEFT || event->code == KEY_RIGHT ||
         event->code == KEY_PLAYPAUSE || event->code == KEY_VOLUMEUP ||
         event->code == KEY_VOLUMEDOWN || event->code == KEY_UP ||
         event->code == KEY_DOWN || event->code == KEY_PAGEUP ||
         event->code == KEY_PAGEDOWN)) {
        if (hal_screen_wake_key()) {
            swallow_wake_release = 1;
            swallow_wake_code = event->code;
            return;
        }
    }

    /* Power: a short press toggles the iPod's hold switch (a long press is
     * the platform's hardware reset and never reaches here as a policy).
     * Do not turn hold on while no guest owns the panel (no runner, a started
     * guest that has only drawn hidden black frames, or a stopped guest's
     * status screen): a lock pressed during startup or on a boot/stopped/error
     * screen must not change the guest's boot state or lock the owner out of
     * the screen. An unlock still works, and normal toggling resumes as soon
     * as the guest has drawn a visible frame. */
    if (event->code == KEY_POWER) {
        if (event->value == 1) {
            if (hal.dark) {
                /* Dark screen: Power only wakes. A locked guest stays locked
                 * and gets no input; the next press (now lit) unlocks it. An
                 * unlocked guest gets the non-destructive touch wake so its
                 * own screen and backlight timer restart without moving the
                 * menu selection. */
                int was_held = hal.held;
                hal_wake_panel();
                if (!was_held)
                    runner_key(runtime, 'T');
                logline("power: wake (%s)", was_held ? "locked" : "unlocked");
            } else if (!hal.held && !guest_owns_panel(runtime)) {
                logline("hold: ignored until the guest has drawn");
            } else {
                char cmd = hal_power_pressed();
                if (cmd)
                    runner_key(runtime, cmd);
            }
        }
        return;
    }
    /* Hold blocks every other key in the guest, lit or dark. A locked press on
     * a dark panel was handled above as a glance wake and swallowed; here the
     * rest of a held press, a repeat, or any press on a lit panel is dropped. */
    if (hal.held)
        return;

    /* Page-up/down are the wheel's accelerated detents; one page is one row. */
    /* The driver emits one down/up pulse when its node opens, before the guest
     * has painted anything. On the stock guest that moved the language
     * selection one row. Ignore wheel keys until the guest's first frame is
     * two seconds old; the UI is not usable before that anyway. */
    int wheel_key = event->code == KEY_UP || event->code == KEY_DOWN ||
                    event->code == KEY_PAGEUP || event->code == KEY_PAGEDOWN;
    if (wheel_key &&
        (!runtime->first_frame_at || time(NULL) - runtime->first_frame_at < 2))
        return;
    /* While the pad source answers, it owns the ring: the old step-key
     * driver reads the same chip and can emit a row between pad frames,
     * which double-moved the list or hopped it one row backwards. Step keys
     * take over only when the pad source stops answering. */
    if (wheel_key && wheel_pad_on && wheel_pad_live &&
        now_ms() - wheel_pad_live_ms < 500)
        return;
    if (wheel_key)
        hal_screen_wake_wheel();
    if (wheel_key)
        g_last_input_s = (long)time(NULL);

    /* The iPod's piezo click, as a pulse of the Y2's vibration motor
     * (iridium-click.h): one per row and per button press, never while the
     * hold switch is on, as on the iPod. The wheel rows click in their own
     * branches below, so the catch-all excludes the wheel codes. */
    if (event->value != 0 && !hal.held &&
        (event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN ||
         (event->value == 1 && event->code != KEY_POWER &&
          event->code != KEY_UP && event->code != KEY_DOWN &&
          event->code != KEY_PAGEUP && event->code != KEY_PAGEDOWN)))
        click();

    /* Hardware volume buttons are the iPod inline remote's volume keys: send
     * them to the guest as Mikey remote events so they work on every screen,
     * not only on Now Playing. V/v = vol+ press/release, N/n = vol- press/
     * release. vol-invert still swaps the two buttons. */
    if (event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN) {
        int up = (event->code == KEY_VOLUMEUP);
        if (vol_wheel_inverted())
            up = !up;
        if (event->value == 1)
            runner_key(runtime, up ? 'V' : 'N');
        else if (event->value == 0)
            runner_key(runtime, up ? 'v' : 'n');
        return;
    }

    if (event->code == KEY_PAGEUP || event->code == KEY_PAGEDOWN) {
        if (event->value == 0)
            return;
        /* One page event is one row, like one unit event. The host menu's
         * four-step page is not the asked behavior. */
        static long long page_last_ms;
        long long now = now_ms();
        if (page_last_ms && now - page_last_ms < 25)
            return;
        page_last_ms = now;
        int up = event->code == KEY_PAGEUP;
        runner_key(runtime, up ? 'q' : 'e');
        click();
        logline("haptic: page %s code %u", up ? "up" : "down", event->code);
        return;
    }

    if (event->code == KEY_UP || event->code == KEY_DOWN) {
        if (event->value == 0)
            return;
        /* The Iridium menu moves one step per unit event. Send one key; the
         * runner's gesture queue is the only pacer. */
        int up = event->code == KEY_UP;
        runner_key(runtime, up ? 'q' : 'e');
        click();
        logline("haptic: row code %u", event->code);
        return;
    }

    /* Select is a click, not a hold: the stock parser treats the held Select
     * bit as a scroll and moved two rows (measured). The click bit is set by
     * '\n' and cleared by a zero byte. */
    if (event->code == KEY_ENTER) {
        if (event->value == 1)
            runner_key(runtime, '\n');
        else if (event->value == 0)
            runner_key(runtime, 0);
        return;
    }

    char press = 0;
    switch (event->code) {
    case KEY_BACK:
    case KEY_MENU:
    case KEY_ESC: press = 'M'; break;
    case KEY_LEFT: press = 'B'; break;
    case KEY_RIGHT: press = 'F'; break;
    case KEY_PLAYPAUSE: press = 'P'; break;
    default: return;
    }

    if (event->value == 1)
        runner_key(runtime, press);
    else if (event->value == 0)
        runner_key(runtime, (char)(press - 'A' + 'a'));
}

/* Read pending evdev events from a single descriptor into handle_event(). */
static void inputs_read_fd(int fd, struct runtime *runtime)
{
    struct input_event events[16];
    ssize_t bytes;

    while ((bytes = read(fd, events, sizeof(events))) > 0) {
        for (ssize_t n = 0; n + (ssize_t)sizeof(*events) <= bytes;
             n += (ssize_t)sizeof(*events))
            handle_event(runtime, &events[n / (ssize_t)sizeof(*events)]);
    }
}

/* Poll every input node for up to timeout_ms and translate what arrived. */
static void inputs_poll(struct inputs *inputs, struct runtime *runtime,
                        int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];
    int ready;

    for (int i = 0; i < inputs->count; i++) {
        fds[i].fd = inputs->fd[i];
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    ready = poll(fds, (nfds_t)inputs->count, timeout_ms);
    if (ready <= 0)
        return;

    for (int i = 0; i < inputs->count; i++) {
        if (fds[i].revents & POLLIN)
            inputs_read_fd(inputs->fd[i], runtime);
    }
}

/* Test input: bytes written to TEST_KEYS_FIFO are passed to the runtime as
 * key commands, exactly as the physical controls produce them (e.g. "C" then
 * "c" is a Center press and release, "q"/"e" turn the wheel). This is how
 * automated tests drive a guest; the kernel does not deliver events written
 * into the polled GPIO keypad node. Only the runtime's key letters pass. */
#define TEST_KEYS_FIFO "/data/podium/run/keys.fifo"

static int test_keys_open(void)
{
    static int fd = -1;
    if (fd < 0) {
        mkfifo(TEST_KEYS_FIFO, 0600);
        fd = open(TEST_KEYS_FIFO, O_RDWR | O_NONBLOCK | O_CLOEXEC);  /* RDWR: never EOF */
    }
    return fd;
}

static void test_keys_poll(struct runtime *runtime)
{
    static char frame;
    static int frame_need;
    int fd = test_keys_open();
    char buf[64];
    ssize_t n;

    if (fd < 0)
        return;
    while ((n = read(fd, buf, sizeof(buf))) > 0)
        for (ssize_t i = 0; i < n; i++) {
            char c = buf[i];
            /* Touch and control frames must reach the runner as raw bytes.
             * Consuming them here dropped '@xx' touches and '&' lifts, so a
             * light finger produced no packet at all. */
            if (frame) {
                int hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                          (c >= 'A' && c <= 'F');
                if (frame == '@' && !hex) {
                    frame = 0;
                    frame_need = 0;
                } else {
                    runner_write(runtime, &c, 1);
                    if (--frame_need <= 0) frame = 0;
                    continue;
                }
            }
            if (c == '@' || c == '~' || c == '%') {
                runner_write(runtime, &c, 1);
                frame = c;
                frame_need = c == '@' ? 2 : c == '%' ? 4 : 1;
                continue;
            }
            if (c == '&') {
                runner_write(runtime, &c, 1);
                continue;
            }
            /* The documented Center press/release pair is "C" then "c";
             * '\n' and NUL are the same press and release. NUL must pass:
             * a press without its release leaves Select held in the guest. */
            char k = c == 'C' ? '\n' : c == 'c' ? 0 : c;
            if (k == '\n' || k == 0 || (strchr("MBPFCmbpfcqeLU", k) && k))
                runner_key(runtime, k);
        }
}

/* Close every input node. */
static void inputs_close(struct inputs *inputs)
{
    for (int i = 0; i < inputs->count; i++)
        if (inputs->fd[i] >= 0)
            close(inputs->fd[i]);
}

/* Where Y2Linux's power service publishes battery state, and how often the
 * front end forwards it to the guest. */
#define POWER_STATE_PATH "/run/y2/power.json"
#define BATTERY_POLL_S 1

/* Read the platform's battery state from POWER_STATE_PATH.
 * Outputs: *percent (0-100) and *state ('c' charging, 'f' full, 'u' on
 * battery). Returns 0 on success, -1 when the file or its "battery" object
 * is missing. A minimal scan, not a JSON parser: it looks for the keys only
 * inside the "battery" object, whose field names are part of the platform
 * contract. */
/* The live USB cable state, from the same sources the runner uses: the test
 * override, the run-time switch, then the platform power supplies. Returns
 * -1 when no source is available (a host test without a cable supply). */
static int platform_cable_state(void)
{
    const char *sim = getenv("PODIUM_USB_CABLE");
    const char *dir = getenv("PODIUM_POWER_SUPPLY_DIR");
    int fd, seen = 0, presence = -1;
    DIR *d;
    struct dirent *e;

    if (sim && (!strcmp(sim, "0") || !strcmp(sim, "1")))
        return sim[0] == '1';
    fd = open("/run/podium/usb-cable-sim", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char c = 0;
        ssize_t n = read(fd, &c, 1);
        close(fd);
        if (n == 1 && (c == '0' || c == '1'))
            return c == '1';
    }
    if (!dir || !*dir)
        dir = "/sys/class/power_supply";
    d = opendir(dir);
    if (!d)
        return -1;
    while ((e = readdir(d)) != NULL) {
        char path[512], buf[32];
        ssize_t n;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "%s/%s/online", dir, e->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0)
            continue;
        buf[n] = 0;
        if (!strcmp(e->d_name, "y2-usb-presence")) {
            presence = atoi(buf) != 0;
            continue;
        }
        seen = 1;
        if (atoi(buf) != 0) {
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    if (presence < 0 && !seen)
        return -1;
    if (presence != 1)
        return 0;
    /* A paused platform service can leave presence high; a battery that is
     * discharging overrides it, as in the runner's cable owner. */
    {
        char path[512], buf[64];
        ssize_t n;
        snprintf(path, sizeof(path), "%s/BAT0/status", dir);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n > 0) {
                buf[n] = 0;
                if (strstr(buf, "Discharging"))
                    return 0;
            }
        }
    }
    return 1;
}

static int platform_battery(int *percent, char *state)
{
    char text[4096];
    const char *path = getenv("PODIUM_POWER_JSON");
    int fd;
    ssize_t n;

    if (!path || !*path)
        path = POWER_STATE_PATH;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    n = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    text[n] = 0;
    char *battery = strstr(text, "\"battery\":{");
    if (!battery)
        return -1;
    char *pct = strstr(battery, "\"percent\":");
    if (!pct)
        return -1;
    *percent = atoi(pct + strlen("\"percent\":"));
    *state = 'u';
    if (strstr(battery, "\"full_latched\":true") || strstr(battery, "\"status\":\"Full\""))
        *state = 'f';
    else if (strstr(battery, "\"charging\":true") || strstr(battery, "\"status\":\"Charging\""))
        *state = 'c';
    else if (strstr(battery, "\"status\":\"Not charging\""))
        *state = 'r';
    /* The platform's JSON can lag a cable change. The live cable state owns
     * the charging letter: unplugged is on battery, cable with no charging
     * status is external power resting. */
    {
        int cable = platform_cable_state();
        if (cable == 0)
            *state = 'u';
        else if (cable == 1 && *state == 'u')
            *state = 'r';
    }
    return 0;
}

/* Keep the guest awake while the player has external power.
 *
 * The decision and the input it sends live in keep_awake.c, which a host test
 * drives with fakes; this file only supplies the two things it needs: the
 * setting file and a way to hand a wheel byte to the guest exactly as a finger
 * does. The power state comes from the same poll as the charge message, so a
 * cable that is attached in Y2Linux but not yet reported cannot hold the guest
 * awake by itself, and nothing is sent on battery. */
static struct runtime *g_keep_awake_rt;
static long keep_awake_last_input(void)
{
    return g_last_input_s;
}
static int keep_awake_flag_present(void)
{
    return access(KEEP_AWAKE_FLAG, F_OK) == 0;
}
/* The testing override, re-checked once a second so a capture session can
 * turn it on and off without a restart. While it is on, the nudges run on
 * battery too and the guest's display-off request is not mirrored to the
 * panel, so a capture never finds a dark or sleeping screen. */
static int keep_awake_forced(void)
{
    static long long next_ms;
    static int on;
    long long now = now_ms();

    if (now >= next_ms) {
        next_ms = now + 1000;
        on = access(KEEP_AWAKE_FORCE, F_OK) == 0 || getenv("PODIUM_KEEP_AWAKE") != NULL;
    }
    return on;
}
static int keep_awake_force_present(void)
{
    return keep_awake_forced();
}
static void keep_awake_key(char ch)
{
    if (g_keep_awake_rt) {
        /* The nudge must not look like a person's key to the wedge guard:
         * otherwise it resets the "key drew nothing" timer every period and
         * a frozen guest is never restarted. */
        g_key_synthetic = 1;
        runner_key(g_keep_awake_rt, ch);
        g_key_synthetic = 0;
    }
}
static void keep_awake_poll(struct runtime *runtime, char power_state, long *next)
{
    static const struct keep_awake_io io = { keep_awake_flag_present, keep_awake_force_present,
                                             keep_awake_key, keep_awake_last_input };

    g_keep_awake_rt = runtime;
    keep_awake_tick(&io, power_state, runtime->started, (long)time(NULL), next);
}

/* Forward the Y2 battery state as the guest's power message: '%', three digits
 * of charge, and u (no external power), c (charging), f (full) or r (external
 * power, not charging). Missing sysfs entries are ignored. */
static void battery_poll(struct runtime *runtime, int *last_percent,
                         char *last_state, time_t *next)
{
    time_t now = time(NULL);
    DIR *dir;
    struct dirent *entry;
    int percent = -1;
    char state = 'u';

    if (now < *next)
        return;
    *next = now + BATTERY_POLL_S;

    /* The platform's power service publishes the calibrated state of charge
     * (the battery driver itself exposes only voltage). Use it when present. */
    if (platform_battery(&percent, &state) == 0)
        goto send;

    dir = opendir("/sys/class/power_supply");
    if (!dir)
        return;
    while ((entry = readdir(dir)) != NULL) {
        char path[512];
        char buf[64];
        int fd;
        ssize_t n;

        if (entry->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/capacity",
                 entry->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0)
            continue;
        buf[n] = 0;
        percent = atoi(buf);

        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/status",
                 entry->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n > 0) {
                buf[n] = 0;
                if (strncmp(buf, "Charging", 8) == 0)
                    state = 'c';
                else if (strncmp(buf, "Full", 4) == 0)
                    state = 'f';
                else if (strncmp(buf, "Not charging", 12) == 0)
                    state = 'r';
            }
        }
        break;
    }
    closedir(dir);

send:
    if (percent < 0 || percent > 100)
        return;
    if (percent == *last_percent && state == *last_state)
        return;
    *last_percent = percent;
    *last_state = state;

    char message[8];
    snprintf(message, sizeof(message), "%%%03d%c", percent, state);
    runner_write(runtime, message, strlen(message));
}

/* Read exactly len bytes, waiting in short intervals so a stop request or a
 * stalled FIFO writer never blocks input polling. Returns 0 on success, -1 on
 * EOF, error, timeout, or stop. */
#define READ_EXACT_TIMEOUT_MS 500

static int read_exact(int fd, void *buffer, size_t len)
{
    uint8_t *p = buffer;
    size_t done = 0;
    long long deadline = now_ms() + READ_EXACT_TIMEOUT_MS;

    while (done < len && !stop_requested) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        int ready = poll(&pfd, 1, 100);

        if (ready < 0 && errno != EINTR)
            return -1;
        if (ready <= 0) {
            if (now_ms() >= deadline)
                return -1;
            continue;
        }
        ssize_t n = read(fd, p + done, len - done);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (now_ms() >= deadline)
                return -1;
            continue;
        }
        if (n <= 0)
            return -1;
        done += (size_t)n;
        deadline = now_ms() + READ_EXACT_TIMEOUT_MS;
    }
    return done == len ? 0 : -1;
}

/* Open the frame pipe without blocking. A FIFO with no writer reads as EOF;
 * the caller closes and retries, which keeps the status screen responsive. */
static int fifo_open(struct runtime *runtime)
{
    int fd = open(runtime->fifo_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fd >= 0)
        runtime->fifo_fd = fd;
    return fd;
}

/* Return 1 if the open frame pipe is no longer the file at fifo_path.
 *
 * The runtime removes and recreates its pipe when it presents its first
 * frame. A reader that opened the earlier pipe keeps a file nobody will ever
 * write: a FIFO that never had a writer reports no poll events, so without
 * this check the panel would stay on the status screen while the guest draws.
 * Comparing device and inode numbers detects the replacement; a missing path
 * also counts as replaced so the caller retries the open. */
static int fifo_replaced(const struct runtime *runtime)
{
    struct stat open_st, path_st;

    if (fstat(runtime->fifo_fd, &open_st) != 0)
        return 1;
    if (stat(runtime->fifo_path, &path_st) != 0)
        return 1;
    return open_st.st_dev != path_st.st_dev || open_st.st_ino != path_st.st_ino;
}

/* Read and display one message from the frame pipe. Returns 1 if a frame was
 * displayed, 0 for a non-frame event, -1 when the writer went away. */
static int fifo_message(struct panel *panel, struct surface *surface,
                        struct runtime *runtime)
{
    uint8_t header[FRAME_HEADER];
    uint32_t magic;
    uint16_t width;
    uint16_t height;
    static uint16_t *rgb;
    static int reported_geometry;

    if (!rgb && (rgb = malloc(SOURCE_WIDTH * SOURCE_HEIGHT * sizeof(*rgb))) == NULL)
        return -1;
    if (read_exact(runtime->fifo_fd, header, sizeof(header)) != 0)
        return -1;

    memcpy(&magic, header, 4);
    memcpy(&width, header + 4, 2);
    memcpy(&height, header + 6, 2);

    if (magic == EVENT_MAGIC) {
        uint32_t value;
        memcpy(&value, header + 8, 4);
        hal_event(width, value);    /* bytes 4-5 hold the event kind */
        return 0;
    }
    if (magic != FRAME_MAGIC) {
        logline("frame: unknown message %08x", magic);
        return -1;
    }
    g_frames_read++;
    g_last_frame_ms = now_ms();
    memcpy(&g_last_seq, header + 8, 4);
    /* Any 4:3 frame 240-360 lines tall is a guest frame, as on hardware
     * (packages take a 240p-360p splash and scale it): it is scaled to the
     * panel here. Requiring exactly 480x360 ignored a live guest's screen, so
     * frame_seen stayed 0 and the splash repainted over the guest every
     * second while the boot timeout stopped it after 600 s - the Iridium menu
     * appearing over the firmware. */
    if (width < 240 || height < 240 || width > SOURCE_WIDTH || height > SOURCE_HEIGHT ||
        (unsigned)width * 3 != (unsigned)height * 4) {
        g_frames_dropped++; g_drop_why = "geometry";
        if (!reported_geometry) {
            logline("frame: unsupported %ux%u (want 4:3, 240-360p, up to %dx%d)",
                    width, height, SOURCE_WIDTH, SOURCE_HEIGHT);
            reported_geometry = 1;
        }
        /* Drain the payload so the stream stays aligned. */
        size_t payload = (size_t)width * height * 2;
        uint8_t scratch[4096];
        while (payload) {
            size_t chunk = payload < sizeof(scratch) ? payload : sizeof(scratch);
            if (read_exact(runtime->fifo_fd, scratch, chunk) != 0)
                return -1;
            payload -= chunk;
        }
        return 0;
    }

    if (width == SOURCE_WIDTH && height == SOURCE_HEIGHT) {
        if (read_exact(runtime->fifo_fd, rgb, SOURCE_WIDTH * SOURCE_HEIGHT * 2) != 0)
            return -1;
    } else {
        /* Scale the guest's native 16-bit frame to the panel by nearest
         * neighbour, the same rule the builder uses for a splash. */
        static uint16_t *from;
        if (!from && (from = malloc(width * height * sizeof(*from))) == NULL)
            return -1;
        if (read_exact(runtime->fifo_fd, from, (size_t)width * height * 2) != 0)
            return -1;
        for (int y = 0; y < SOURCE_HEIGHT; y++) {
            const uint16_t *row = from + (size_t)(y * height / SOURCE_HEIGHT) * width;
            for (int x = 0; x < SOURCE_WIDTH; x++)
                rgb[(size_t)y * SOURCE_WIDTH + x] = row[x * width / SOURCE_WIDTH];
        }
    }
    g_frame_hash = frame_hash565(rgb);
    runtime->frame_seen = 1;
    runtime->keep_last_frame = 0;
    runtime->last_frame_ms = now_ms();
    if (!runtime->first_frame_at)
        runtime->first_frame_at = time(NULL);
    /* A guest in its boot path can present entirely black frames before it
     * has drawn anything. Letting the first one through blanks the panel over
     * the status screen, which is the "starting then black" the owner sees.
     * Count consecutive frames with real content instead, so a boot logo does
     * not hand the panel over just before the black gap that follows it. */
    if (!runtime->visible_seen) {
        size_t lit = 0;
        for (size_t i = 0; i < (size_t)SOURCE_WIDTH * SOURCE_HEIGHT; i++)
            if (rgb[i]) lit++;
        int content = lit >= (size_t)SOURCE_WIDTH * SOURCE_HEIGHT / BOOT_FRAME_FRACTION;
        /* A dark screen with one small icon is still the guest's screen; after
         * the grace period a few lit pixels are enough, so a legitimate dark
         * UI is not hidden for ever. A completely black frame never is. */
        int grace = lit >= BOOT_DARK_MIN_PIXELS &&
                    time(NULL) - runtime->first_frame_at >= BOOT_DARK_GRACE_S;
        runtime->visible_frames = content ? runtime->visible_frames + 1 : 0;
        if (runtime->visible_frames < BOOT_VISIBLE_FRAMES && !grace) {
            g_frames_dropped++; g_drop_why = "hidden";
            if (!runtime->blank_logged) {
                logline("frame: guest frame has no content yet (%zu lit pixels); keeping the boot screen",
                        lit);
                runtime->blank_logged = 1;
            }
            return 1;
        }
    }
    if (hal_panel_dark()) {     /* the backlight is off: skip the scaling work */
        g_frames_dropped++; g_drop_why = "dark";
        return 1;
    }
    /* Accepted for the panel: the branches below either present it now or
     * hand it to the presenter/radio, so the boot screen is done. */
    runtime->visible_seen = 1;
    if (radio.pid > 0) {        /* the menu owns the panel; keep latest source for restore on close */
        g_frames_dropped++; g_drop_why = "radio";
        expand_565_to_xrgb(surface->source, rgb, SOURCE_WIDTH * SOURCE_HEIGHT);
        return 1;
    }
    if (g_pres.active) {
        pthread_mutex_lock(&g_pres.lock);
        memcpy(g_pres.frame, rgb, sizeof(g_pres.frame));
        g_pres.queued_seq++;
        pthread_cond_signal(&g_pres.wake);
        pthread_mutex_unlock(&g_pres.lock);
        return 1;
    }
    expand_565_to_xrgb(surface->source, rgb, SOURCE_WIDTH * SOURCE_HEIGHT);
    panel_present_guest(panel, surface, rgb);
    return 1;
}

/* The on-device library builder and where its outputs go. */
#define LIBRARY_TOOL "/usr/bin/podium-library"
#define LIBRARY_MANIFEST "/data/podium/library.manifest"
/* The tag tree (symlinks on ext4, never on the card) and the folder the
 * owner drops files into over MTP or disk mode; both are views of the one
 * copy of the music in LIBRARY_ROOTS. */
#define LIBRARY_VIEWS "/data/podium/library-views"
#define LIBRARY_DROP  "/media/sd/Add-to-iPod"
/* Folders on the microSD card that hold the user's audio. */
static const char *const LIBRARY_ROOTS[] = { "/media/sd/Music", "/media/sd/Audiobooks" };

/* Refresh the iPod library from the Y2's storage, then point the runtime at
 * the manifest. Runs in the runtime's child process just before exec, so a
 * slow first scan delays only the guest, never the panel. The builder skips
 * its work when the files are unchanged and the tag tree exists.
 * PODIUM_LIBRARY=0 disables it.
 * Inputs: the iPod disk folder. Side effects: moves files out of
 * LIBRARY_DROP into the library, rewrites the disk folder's iTunesDB,
 * LIBRARY_MANIFEST and LIBRARY_VIEWS; sets VDISK_MANIFEST. */
static void library_update(const char *disk)
{
    const char *enabled = getenv("PODIUM_LIBRARY");
    const char *argv[12];
    int argc = 0, roots = 0;
    pid_t pid;

    if ((enabled && strcmp(enabled, "0") == 0) || access(LIBRARY_TOOL, X_OK) != 0)
        return;
    argv[argc++] = "podium-library";
    if (access(LIBRARY_DROP, R_OK) == 0) {
        argv[argc++] = "--ingest";
        argv[argc++] = LIBRARY_DROP;
    }
    /* Always asked for: a missing tree makes the builder read the tags so it
     * can create it, and an existing one costs nothing. */
    argv[argc++] = "--views";
    argv[argc++] = LIBRARY_VIEWS;
    argv[argc++] = disk;
    argv[argc++] = LIBRARY_MANIFEST;
    for (size_t i = 0; i < sizeof(LIBRARY_ROOTS) / sizeof(LIBRARY_ROOTS[0]); i++)
        if (access(LIBRARY_ROOTS[i], R_OK) == 0) {
            argv[argc++] = LIBRARY_ROOTS[i];
            roots++;
        }
    argv[argc] = NULL;
    if (!roots)
        return;                 /* no card or no media folders */
    pid = fork();
    if (pid == 0) {
        execv(LIBRARY_TOOL, (char *const *)argv);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
    if (access(LIBRARY_MANIFEST, R_OK) == 0)
        setenv("VDISK_MANIFEST", LIBRARY_MANIFEST, 1);
}

/* The Rockbox builds installed on the player: one folder per build at the root
 * of the internal disk folder - "/.rockbox" for the stock build and
 * "/.rockbox-<id>" for each fork. They are read for a guest whose drive cannot
 * carry them itself (a Mac-formatted library, where the volume the guest sees
 * is generated from a read-only mount). */
#define ROCKBOX_FOLDERS "/data/podium/disk"
/* Where the generated manifest is written: /run is a tmpfs and always exists,
 * while the runtime's temporary directory is the runtime's to create. */
#define ROCKBOX_FOLDERS_MANIFEST "/run/podium/rockbox-folders.manifest"

/* Add every regular file of one folder tree to a vdisk manifest: the line is
 * "<mount>/<relative path><TAB><host file>". Returns the number of files
 * added. Inputs: out is open for writing, root is the host folder itself,
 * mount is the name that folder must have in the guest's volume, rel the path
 * walked so far ("" at root). rel is separate from mount on purpose: the
 * folder's own name belongs in the mount only, never twice in the line, or
 * the guest sees "/.rockbox/.rockbox" instead of "/.rockbox". depth stops a
 * loop in a damaged tree; no other limit. */
static int manifest_add_tree(FILE *out, const char *root, const char *mount,
                             const char *rel, int depth)
{
    if (depth > 24) return 0;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s%s%s", root, rel[0] ? "/" : "", rel);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int added = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[PATH_MAX], full[PATH_MAX];
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        snprintf(full, sizeof full, "%s/%s", root, sub);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))
            added += manifest_add_tree(out, root, mount, sub, depth + 1);
        else if (S_ISREG(st.st_mode) &&
                 fprintf(out, "%s/%s\t%s\n", mount, sub, full) > 0)
            added++;
    }
    closedir(d);
    return added;
}

/* Write the manifest that gives a generated volume the Rockbox builds, and
 * return its path (a static buffer), or NULL when no build folder exists.
 * Called only for a guest whose drive is generated rather than the card's own
 * volume. Side effects: writes ROCKBOX_FOLDERS_MANIFEST. */
static const char *rockbox_folders_manifest(void)
{
    static char path[PATH_MAX];
    DIR *d = opendir(ROCKBOX_FOLDERS);
    if (!d) return NULL;
    snprintf(path, sizeof path, "%s", ROCKBOX_FOLDERS_MANIFEST);
    FILE *out = fopen(path, "w");
    if (!out) {
        closedir(d);
        return NULL;
    }
    int total = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, ".rockbox", 8) != 0) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", ROCKBOX_FOLDERS, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        /* The folder is the walk's root, so its own name is the mount and the
         * first path component is empty. */
        total += manifest_add_tree(out, full, e->d_name, "", 0);
    }
    closedir(d);
    if (fclose(out) != 0 || total == 0) {
        unlink(path);
        return NULL;
    }
    return path;
}

/* The file that names the ALSA PCM the guest plays to (written by the radio
 * menu: a Bluetooth device's BlueALSA PCM); absent means the Y2's output.
 * PODIUM_AUDIO_ROUTE points at the active fork's file (podium-config.h). */
#define AUDIO_ROUTE_FILE "/data/podium/audio-route"
/* The ALSA tap is preloaded into aplay, not into the front end: every PCM
 * write the sink makes is copied to the wireless sender's socket. */
#define WIRELESS_TAP "/usr/lib/podium-wireless-tap.so"

/* Stop the audio sink without ever blocking the front end for long: SIGTERM,
 * then SIGKILL if it does not answer. Why: an `aplay` blocked on a BlueALSA
 * PCM that just disappeared does not act on SIGTERM, and an unbounded wait
 * here froze the panel, every button and the guest's supervision while the
 * guest itself kept running (seen on 2026-12-04 at 15:09: the emulator sat in
 * wait4 on aplay for minutes, so the screen showed one stale frame and the
 * only way out was killing the process). The guest is the owner of the port
 * and the drive; nothing about a headset coming or going may take the front
 * end down with it. */
static void audio_sink_terminate(pid_t pid, const char *device)
{
    if (pid <= 0)
        return;
    kill(pid, SIGTERM);
    for (int i = 0; i < 30; i++) {          /* 300 ms to leave on its own */
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return;
        usleep(10000);
    }
    logline("audio: the sink on %s ignored SIGTERM; killed", device);
    kill(pid, SIGKILL);
    for (int i = 0; i < 30; i++) {
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return;
        usleep(10000);
    }
}

/* The PCM the guest should play to now: the route file, else
 * PODIUM_AUDIO_DEVICE, else "default". */
static void audio_route_wanted(char *out, size_t size)
{
    const char *env = getenv("PODIUM_AUDIO_DEVICE");
    const char *route = getenv("PODIUM_AUDIO_ROUTE");
    FILE *f = fopen(route && *route ? route : AUDIO_ROUTE_FILE, "re");

    snprintf(out, size, "%s", env ? env : "default");
    if (f) {
        char line[160];
        if (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            /* "speaker" and "headphones" choose the Y2's own pin (Music
             * plays on); the PCM is still the Y2's output. */
            int force = !strcmp(line, "speaker") ? 1 : !strcmp(line, "headphones") ? 2 : 0;
            if (force != hal.force_route) {
                hal.force_route = force;
                hal.route_dirty = 1;
            }
            if (line[0] && !force)
                snprintf(out, size, "%s", line);
        }
        fclose(f);
    }
}

/* Start an aplay on the kept read end of the guest's PCM pipe, playing to
 * device. Returns the pid, or -1. */
/* A Bluetooth sink takes audio in bursts with pauses between them (the radio
 * sends packets, BlueALSA encodes ahead), so it gets a larger pipe than the
 * speaker's 64 KB. It must not be much larger: whatever sits in the pipe and
 * the player's buffer is played after the guest has stopped, which is heard
 * as audio that keeps going for seconds after a pause. 128 KB is 0.7 s of
 * audio at most; with the 120 ms player buffer the sink is empty well inside
 * a quarter of a second of the guest going quiet. */
#define BT_PIPE_BYTES (128 * 1024)
#define BT_BUFFER_US "120000"
/* The player buffer of every route. The kernel default is about 500 ms, which
 * is audible as a pause that takes half a second to go quiet. */
#define PLAYER_BUFFER_US "120000"

static pid_t audio_spawn(struct runtime *runtime, const char *device)
{
    int bt = strncmp(device, "bluealsa", 8) == 0;
    char rate[16];
    snprintf(rate, sizeof rate, "%u", guest_audio_rate);
    fcntl(runtime->audio_read_fd, F_SETPIPE_SZ, bt ? BT_PIPE_BYTES : AUDIO_PIPE_BYTES);
    pid_t pid = fork();

    if (pid == 0) {
        dup2(runtime->audio_read_fd, STDIN_FILENO);
        if (access(WIRELESS_TAP, R_OK) == 0)
            setenv("LD_PRELOAD", WIRELESS_TAP, 1);
        execl(AUDIO_PLAYER, "aplay", "-q", "-t", "raw", "-f", "S16_LE",
              "-r", rate, "-c", "2", "-B", bt ? BT_BUFFER_US : PLAYER_BUFFER_US,
              "-D", device, (char *)NULL);
        _exit(127);
    }
    if (pid < 0)
        logline("audio: fork failed: %s", strerror(errno));
    return pid;
}

/* Follow the audio route. Called once a second, and with force = 1 when the
 * route may have changed (start, the radio menu closed). Restarts the sink
 * when the wanted PCM differs from the one playing, or when the sink ended
 * (a Bluetooth device that went away). A PCM whose sink ends at once falls
 * back to the Y2's own output and is tried again every
 * AUDIO_ROUTE_RETRY_S: headphones that reconnect take the music back. */
#define AUDIO_ROUTE_RETRY_S 10

/* 1 when the route can be opened right now, 0 when it certainly cannot.
 *
 * A Bluetooth route names a paired device, and its BlueALSA PCM exists only
 * while that device is connected. Spawning the player for it anyway costs the
 * audio that is already playing: the dead player swallows the samples written
 * to it until the next one-second tick notices, so a saved headset that is
 * switched off cut about a second out of the song on every retry (measured:
 * 8666 KB lost across 55 retries, heard as a stutter every ten seconds).
 * Every other route is assumed ready; its player's own exit reports a local
 * device that went away. */
static int audio_route_ready(const char *device)
{
    const char *dev;
    char addr[18], cmd[64], line[128];
    FILE *f;
    int ready = 1, saw = 0;

    if (strncmp(device, "bluealsa", 8) != 0)
        return 1;
    dev = strstr(device, "DEV=");
    if (!dev || strspn(dev + 4, "0123456789ABCDEFabcdef:") < 17)
        return 1;                        /* no address: let ALSA answer */
    snprintf(addr, sizeof addr, "%.17s", dev + 4);
    /* The check runs on the main loop every retry. A D-Bus query that stalls
     * must not freeze the panel and the guest's backlight; other daemons wrap
     * bluetoothctl the same way. The kill-after also catches a child that
     * ignores SIGTERM, so the probe is bounded at 0.7 s. A timeout is "not
     * ready": a missing tool (127) still lets ALSA answer, as before. */
    snprintf(cmd, sizeof cmd, "timeout -k 0.2 0.5 bluetoothctl info %s 2>/dev/null", addr);
    if ((f = popen(cmd, "r")) == NULL)
        return 1;
    while (fgets(line, sizeof line, f)) {
        saw = 1;
        if (strstr(line, "Connected: yes"))
            ready = 1;
        else if (strstr(line, "Connected: no"))
            ready = 0;
    }
    int status = pclose(f);
    if (saw)
        return ready;
    return WIFEXITED(status) && WEXITSTATUS(status) == 127; /* no tool: let ALSA answer */
}

static void audio_route_apply(struct runtime *runtime, int force)
{
    static time_t last, failed_at;
    static char failed[160];
    char want[160];
    time_t now = time(NULL);

    if (runtime->audio_read_fd < 0 || (!force && now == last))
        return;
    last = now;
    if (runtime->audio_pid > 0 && waitpid(runtime->audio_pid, NULL, WNOHANG) == runtime->audio_pid) {
        logline("audio: the sink on %s ended", runtime->audio_device);
        if (strcmp(runtime->audio_device, "default")) {
            snprintf(failed, sizeof(failed), "%s", runtime->audio_device);
            failed_at = now;
        }
        runtime->audio_pid = 0;
        hal_sink[0] = 0;                 /* no sink: no volume target either */
    }
    audio_route_wanted(want, sizeof(want));
    if (!force && failed[0] && !strcmp(want, failed) && now - failed_at < AUDIO_ROUTE_RETRY_S)
        snprintf(want, sizeof(want), "default");
    if (force)
        failed[0] = 0;
    /* Never take a working sink down for a route that cannot open yet. */
    if (strcmp(want, runtime->audio_device) && strcmp(want, "default") &&
        !audio_route_ready(want)) {
        if (!failed[0] || strcmp(failed, want))
            logline("audio: %s is not connected; keeping %s", want,
                    runtime->audio_device[0] ? runtime->audio_device : "default");
        snprintf(failed, sizeof(failed), "%s", want);
        failed_at = now;
        snprintf(want, sizeof(want), "default");
    }
    if (runtime->audio_pid > 0 && !strcmp(want, runtime->audio_device) &&
        runtime->audio_rate_playing == guest_audio_rate)
        return;
    if (runtime->audio_pid > 0 && !strcmp(want, runtime->audio_device)) {
        logline("audio: rate %u -> %u Hz; restarting the sink",
                runtime->audio_rate_playing, guest_audio_rate);
    }
    if (runtime->audio_pid > 0) {
        audio_sink_terminate(runtime->audio_pid, runtime->audio_device);
        runtime->audio_pid = 0;
    }
    pid_t pid = audio_spawn(runtime, want);
    if (pid > 0) {
        runtime->audio_pid = pid;
        runtime->audio_rate_playing = guest_audio_rate;
        snprintf(runtime->audio_device, sizeof(runtime->audio_device), "%s", want);
        /* A new stream is a new PCM: it starts in native (AVRCP) mode and has
         * been given no level, even when the route itself did not change, so
         * the belief must be dropped on every sink start. */
        bt_pct_valid = 0;
        bt_opened = 0;
        bt_retries = 0;
        bt_retry_at = 0;
        snprintf(hal_sink, sizeof(hal_sink), "%s", want);
        /* A new sink gets the guest's current volume: a headset's mixer is
         * separate from card 0's Master, so it must be written on arrival. */
        hal.volume_dirty = 1;
        hal.volume_at_ms = 0;
        logline("audio: sink pid %d on %s at %u Hz", (int)pid, want, guest_audio_rate);
    }
}

/* Start the audio sink: an aplay process that plays the guest's PCM.
 *
 * The guest runtime writes the iPod's DAC output to its stdout as raw signed
 * 16-bit little-endian stereo at the rate its I2S clock selects (44.1 kHz at
 * power-on, then 32/44.1/48 kHz as the codec programs it). This creates a pipe, starts aplay
 * with the pipe's read end as stdin, and returns the write end for the
 * runtime's stdout. The runtime writes without blocking and drops samples if
 * the sink falls behind, so a stalled sink can never stall the guest.
 *
 * PODIUM_AUDIO=0 disables the sink; PODIUM_AUDIO_DEVICE selects the ALSA PCM
 * ("default" otherwise). Returns the write end, or -1 when there is no sink
 * (the caller then discards the audio). aplay exits by itself when the
 * runtime closes the pipe; the caller reaps it with audio_sink_reap(). */
static int audio_sink_start(struct runtime *runtime)
{
    const char *enabled = getenv("PODIUM_AUDIO");
    int pipefd[2];

    runtime->audio_pid = 0;
    runtime->audio_read_fd = -1;
    runtime->audio_device[0] = 0;
    if (enabled && strcmp(enabled, "0") == 0)
        return -1;
    if (access(AUDIO_PLAYER, X_OK) != 0) {
        logline("audio: %s not found; guest audio is discarded", AUDIO_PLAYER);
        return -1;
    }
    if (pipe2(pipefd, O_CLOEXEC) < 0) {
        logline("audio: pipe failed: %s", strerror(errno));
        return -1;
    }
    /* About 370 ms of audio in flight: absorbs scheduling jitter on the
     * handheld without making volume and pause feel late. */
    fcntl(pipefd[1], F_SETPIPE_SZ, AUDIO_PIPE_BYTES);
    /* The front end keeps the read end: a new sink (another output) takes
     * over the same pipe, and the runtime never notices the change. */
    runtime->audio_read_fd = pipefd[0];
    audio_route_apply(runtime, 1);
    return pipefd[1];
}

/* Stop and reap the audio sink if one is running. The sink normally ends on
 * its own once the runtime has closed the pipe; it gets one second to drain
 * before it is terminated. */
static void audio_sink_reap(struct runtime *runtime)
{
    if (runtime->audio_read_fd >= 0) {
        /* aplay sees the end of the stream once no one else holds the pipe */
        close(runtime->audio_read_fd);
        runtime->audio_read_fd = -1;
    }
    if (runtime->audio_pid <= 0)
        return;
    for (int i = 0; i < 10; i++) {
        if (waitpid(runtime->audio_pid, NULL, WNOHANG) == runtime->audio_pid) {
            runtime->audio_pid = 0;
            return;
        }
        usleep(100000);
    }
    audio_sink_terminate(runtime->audio_pid, runtime->audio_device);
    runtime->audio_pid = 0;
}

/* ---- Platform activity lease ----
 *
 * Y2Linux treats a shared flock on ACTIVITY_LOCK as "active work in progress":
 * the platform's sleep path needs the lock exclusively and refuses while any
 * shared holder exists. A running iPod guest is active work (it may be playing
 * audio), so the front end holds a shared lease for the guest's whole life and
 * drops it when the guest stops. The lock is taken without blocking; when it is
 * unavailable (the platform holds it exclusively) the guest still runs and the
 * refusal is only logged. */
#define ACTIVITY_LOCK "/run/y2/activity.lock"

static int activity_fd = -1;    /* open lease descriptor, or -1 */

/* Take the shared activity lease if it is not already held. */
static void activity_lease_take(void)
{
    if (activity_fd >= 0 || access("/run/y2", F_OK) != 0)
        return;
    activity_fd = open(ACTIVITY_LOCK, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (activity_fd < 0)
        return;
    if (flock(activity_fd, LOCK_SH | LOCK_NB) != 0) {
        logline("activity: lease unavailable: %s", strerror(errno));
        close(activity_fd);
        activity_fd = -1;
    }
}

/* Drop the activity lease; closing the descriptor releases the flock. */
static void activity_lease_release(void)
{
    if (activity_fd >= 0) {
        close(activity_fd);
        activity_fd = -1;
    }
}

/* Put the drive's own Rockbox folders back before a guest starts.
 *
 * A USB export asks for one build's folder to appear as /.rockbox on the disk
 * the computer sees: podium-usb runs iridium-rbroot when the drive goes on USB
 * and restores it when disk mode ends. If that export is interrupted — the
 * cable pulled while disk mode was open, the power lost, a crash — the drive
 * stays pointing /.rockbox at that build's folder. The build then maps its own
 * folder on top correctly, but the stock build maps nothing and would read and
 * write the same folder, so two builds share one set of settings and themes.
 * Restoring first means the runtime's mapping is always built on the stock
 * layout, whatever the last export did. Failing to restore is logged, not
 * fatal: each build still gets its own folder, and the stock build's guest is
 * the one case the log is there for. */
static void restore_usb_export_swap(void)
{
    char drive[128];
    pid_t pid;
    int st = 0;

    if (access(RB_USB_SWAP, F_OK) != 0)
        return;                          /* no export pending: nothing moved */
    if (!drive_path(drive, sizeof(drive))) {
        logline("rbroot: a USB export swap is pending and the drive path is unknown");
        return;
    }
    pid = fork();
    if (pid == 0) {
        execl("/usr/bin/iridium-rbroot", "iridium-rbroot", "restore", drive, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        logline("rbroot: cannot restore %s: %s", drive, strerror(errno));
        return;
    }
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
        logline("rbroot: the drive's own /.rockbox is back before the guest starts");
    else
        logline("rbroot: %s still carries a USB export swap; its .rockbox is "
                "the exported build's folder", drive);
}

/* Resolve the removable SD card block device name (e.g. "mmcblk0") from sysfs,
 * because mmcblk0/mmcblk1 numbering can swap between boots on MediaTek Linux. */
static const char *find_sd_block_name(char *out, size_t size)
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
            snprintf(out, size, "%s", de->d_name);
            closedir(d);
            return out;
        }
    }
    closedir(d);
    return NULL;
}

static unsigned long long sysfs_block_sectors(const char *part_name)
{
    char p[256], buf[64] = "";
    FILE *f;

    snprintf(p, sizeof p, "/sys/class/block/%s/size", part_name);
    f = fopen(p, "re");
    if (!f)
        return 0;
    if (!fgets(buf, sizeof buf, f))
        buf[0] = 0;
    fclose(f);
    return strtoull(buf, NULL, 10);
}

/* Keep an extent map's /dev/mmcblkNpM store aligned with the live SD card
 * when mmcblk numbering swaps across boots, verifying the target partition is
 * large enough so an internal eMMC partition is never targeted. */
static void sync_classic_extents_sd(const char *path)
{
    char sd[32], line[512], tmp[512], out[4096];
    FILE *in, *tf;
    size_t used = 0;
    int changed = 0;

    if (!find_sd_block_name(sd, sizeof sd))
        return;
    in = fopen(path, "re");
    if (!in)
        return;
    while (fgets(line, sizeof line, in)) {
        char *p = line;
        unsigned long long start = 0, sectors = 0, store_lba = 0;
        char store[256] = "", attrs[16] = "";
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p != '#' && *p != '\n' && *p != 0 &&
            sscanf(p, "%llu %llu %255s %llu %15s", &start, &sectors, store, &store_lba, attrs) >= 4 &&
            strncmp(store, "/dev/mmcblk", 11) == 0) {
            const char *part = strchr(store + 11, 'p');
            char target_part[64];
            if (part && strncmp(store + 5, sd, (size_t)(part - (store + 5))) != 0) {
                snprintf(target_part, sizeof target_part, "%s%s", sd, part);
                unsigned long long cap = sysfs_block_sectors(target_part);
                if (cap > store_lba && sectors <= cap - store_lba) {
                    snprintf(line, sizeof line, "%llu %llu /dev/%s %llu%s%s\n",
                             start, sectors, target_part, store_lba,
                             attrs[0] ? " " : "", attrs);
                    changed = 1;
                }
            }
        }
        size_t len = strlen(line);
        if (used + len >= sizeof out) {
            fclose(in);
            return;
        }
        memcpy(out + used, line, len);
        used += len;
    }
    fclose(in);
    if (!changed)
        return;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    tf = fopen(tmp, "we");
    if (!tf)
        return;
    if (fwrite(out, 1, used, tf) == used && fflush(tf) == 0) {
        fclose(tf);
        if (rename(tmp, path) == 0)
            logline("classic: updated %s SD extent to /dev/%sp2", path, sd);
        else
            unlink(tmp);
    } else {
        fclose(tf);
        unlink(tmp);
    }
}

/* Whether the Classic library view is complete: its view file, size file and
 * extent map are all readable. Reads nothing else and changes nothing. */
static int classic_view_ready(void)
{
    return access(CLASSIC_VIEW_IMAGE, R_OK) == 0 && access(CLASSIC_VIEW_SIZE, R_OK) == 0 &&
           access(CLASSIC_VIEW_EXTENTS, R_OK) == 0;
}

/* 1 when the extent map has at least one writable store (the 'w' flag). */
static int classic_view_map_writable(const char *path)
{
    FILE *f = fopen(path, "re");
    char line[512];
    int writable = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        unsigned long long start = 0, sectors = 0, store_lba = 0;
        char store[256] = "", attrs[16] = "";
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == 0)
            continue;
        if (sscanf(p, "%llu %llu %255s %llu %15s", &start, &sectors, store, &store_lba,
                   attrs) >= 4 && strchr(attrs, 'w')) {
            writable = 1;
            break;
        }
    }
    fclose(f);
    return writable;
}

/* Mount the Classic data volume read-only at /mnt/ipod so the guest runtime's
 * movie helper can open the files the firmware reads. The data partition is
 * the largest extent in the view map; its store LBA is in 512-byte sectors.
 * A missing mount is not fatal: audio still works from the internal view. */
#define CLASSIC_MEDIA_MOUNT "/mnt/ipod"
static int classic_media_mounted(void)
{
    FILE *f = fopen("/proc/mounts", "re");
    char line[512], dev[256], mp[256];
    int found = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%255s %255s", dev, mp) == 2 && !strcmp(mp, CLASSIC_MEDIA_MOUNT)) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static void classic_media_mount(const char *ext)
{
    FILE *f = fopen(ext, "re");
    char line[512], best[256] = "";
    unsigned long long best_sectors = 0, best_lba = 0;

    if (!f) {
        logline("classic: cannot read %s for /mnt/ipod mount", ext);
        return;
    }
    while (fgets(line, sizeof line, f)) {
        char *p = line, store[256] = "", attrs[16] = "";
        unsigned long long start = 0, sectors = 0, lba = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == 0)
            continue;
        if (sscanf(p, "%llu %llu %255s %llu %15s", &start, &sectors, store, &lba, attrs) >= 4 &&
            sectors > best_sectors &&
            (strncmp(store, "/dev/", 5) == 0 || access(store, R_OK) == 0)) {
            best_sectors = sectors;
            best_lba = lba;
            snprintf(best, sizeof best, "%s", store);
        }
    }
    fclose(f);
    if (!best[0]) {
        logline("classic: no data extent in %s for /mnt/ipod", ext);
        return;
    }
    mkdir(CLASSIC_MEDIA_MOUNT, 0755);
    if (classic_media_mounted() && umount2(CLASSIC_MEDIA_MOUNT, MNT_DETACH) != 0)
        logline("classic: could not release old %s: %s", CLASSIC_MEDIA_MOUNT, strerror(errno));
    char offset[32], opts[96];
    snprintf(offset, sizeof offset, "%llu", best_lba * 512ULL);
    snprintf(opts, sizeof opts, "ro,loop,offset=%s", offset);
    static const char *const fstypes[] = { "vfat", "hfsplus", "hfs" };
    for (size_t i = 0; i < sizeof fstypes / sizeof fstypes[0]; i++) {
        pid_t pid = fork();
        if (pid == 0) {
            execl("/bin/mount", "mount", "-t", fstypes[i], "-o", opts,
                  best, CLASSIC_MEDIA_MOUNT, (char *)NULL);
            execl("/usr/bin/mount", "mount", "-t", fstypes[i], "-o", opts,
                  best, CLASSIC_MEDIA_MOUNT, (char *)NULL);
            _exit(127);
        }
        if (pid < 0)
            break;
        int status = 0;
        while (waitpid(pid, &status, 0) < 0)
            if (errno != EINTR) { status = -1; break; }
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && classic_media_mounted()) {
            logline("classic: mounted %s at %s read-only (%s, offset %s)",
                    best, CLASSIC_MEDIA_MOUNT, fstypes[i], offset);
            return;
        }
    }
    logline("classic: could not mount %s at %s", best, CLASSIC_MEDIA_MOUNT);
}

/* Point the runner at the Classic library view, in the guest child before it
 * execs the runner.
 *
 * Returns the view's image path after setting the runner's view switches
 * (PODIUM_DISK_VIEW, PODIUM_DISK_BYTES from the size file, DISK_EXTENTS), or
 * NULL with nothing changed when the view is incomplete or its size file does
 * not hold a byte count, so the caller falls back to CLASSIC_DISK_IMAGE.
 *
 * classic.extents.w (the writable map) is preferred when present: the runner
 * keeps guest writes in its RAM write-back cache and mirrors them to the MBR
 * image, the firmware file on internal storage and the SD data partition. A
 * map with no writable store sets *writable to 0 so the caller keeps the
 * read-only RAM overlay. */
static const char *classic_library_view(int *writable)
{
    char size[32] = "";
    FILE *f;
    size_t n;
    const char *ext = CLASSIC_VIEW_EXTENTS;

    if (writable)
        *writable = 0;
    if (!classic_view_ready() || !(f = fopen(CLASSIC_VIEW_SIZE, "r")))
        return NULL;
    n = fread(size, 1, sizeof(size) - 1, f);
    fclose(f);
    size[n] = 0;
    size[strcspn(size, " \t\r\n")] = 0;
    if (!size[0] || strspn(size, "0123456789") != strlen(size))
        return NULL;
    if (access(CLASSIC_VIEW_EXTENTS ".w", R_OK) == 0)
        ext = CLASSIC_VIEW_EXTENTS ".w";
    sync_classic_extents_sd(ext);
    if (writable)
        *writable = classic_view_map_writable(ext);
    setenv("PODIUM_DISK_VIEW", "1", 1);
    setenv("PODIUM_DISK_BYTES", size, 1);
    setenv("DISK_EXTENTS", ext, 1);
    classic_media_mount(ext);
    return CLASSIC_VIEW_IMAGE;
}

/* Release the Linux-side MTP view of the shared vPod drive before a guest
 * writes it. The conduit normally does this too; doing it here covers a
 * direct emulator start and a stale mount left by an interrupted selector.
 * Returns 0 when there is no recorded share, or when it was released; returns
 * -1 when the share exists but cannot be released, because starting a guest
 * then would leave two writers on one FAT volume. Does not unmount the HFS+
 * view used by Rockbox: that is owned by hfs_view_mount() and is read-only. */
static int release_drive_share(void)
{
    pid_t pid;
    int status = 0;

    if (access(VPOD_DRIVE_IN_USE, F_OK) != 0)
        return 0;
    if (access("/usr/bin/iridium-vpod", X_OK) != 0) {
        logline("runner: the vPod drive's share is recorded but iridium-vpod is missing");
        return -1;
    }
    pid = fork();
    if (pid == 0) {
        execl("/usr/bin/iridium-vpod", "iridium-vpod", "unshare", (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
    if (pid < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        logline("runner: the vPod drive's MTP folder did not unmount; guest not started");
        return -1;
    }
    return 0;
}

/* Start the guest runtime with a pipe on stdin and its stdout feeding the
 * audio sink (or discarded when there is none). The runtime's stderr goes to
 * its own log so its status lines stay inspectable. */
/* Reset the brightness-session state when a guest starts or restarts. */
static void hal_guest_session_start(void)
{
    hal.bl_session = 0;
    hal.bl_user_set = 0;
    hal.bl_base = 0;
    hal.bl_cand = 0;
    hal.guest_lit = 0;
    hal.guest_level = 0;
    hal.guest_lit_at_ms = 0;
    hal.guest_timeout_ms = 0;
    hal.last_level = 32;
    hal.wake_pending = 0;
    hal.held = 0;
    swallow_wake_release = 0;
}

/* The vPod drive can be inserted after the player booted. Refresh its path
 * and, when no guest has indexed it yet, build the library and SysInfo on it
 * before a guest starts. iridium-vpod normally runs this at boot; the
 * ALLOW_EMULATOR switch lets that one startup call pass the front end's own
 * process check (no runner is alive yet). */
static void prepare_drive_before_guest(void)
{
    char drive[128];

    if (getenv("PODIUM_DISK_IMAGE") || getenv("PODIUM_DISK"))
        return;
    if (access("/usr/bin/iridium-vpod", X_OK) != 0)
        return;
    if (!drive_path(drive, sizeof drive) || !drive_alive(drive))
        return;
    /* S90conduit starts a detached first scan; let it finish instead of
     * scanning the same library twice. A lock whose holder is gone is stale:
     * break at once and let iridium-vpod's sync clean it. */
    /* The Classic guest's disk is a view made of the card's own MBR, firmware
     * and FAT32 volume. Rebuild it for the card that is inserted now; a view
     * staged for another card has the wrong partition size or offset and
     * shows no music. */
    if (g_classic && g_mode == MODE_IPOD && access("/usr/bin/podium-drive", X_OK) == 0) {
        int vrc = system("/usr/bin/podium-drive classic-view >>/data/podium/logs/vpod-mount.log 2>&1");
        if (vrc != 0) {
            logline("storage: Classic view rebuild failed (%d); marking the volume", vrc);
            system("/usr/bin/podium-drive mark >>/data/podium/logs/vpod-mount.log 2>&1");
            vrc = system("/usr/bin/podium-drive classic-view >>/data/podium/logs/vpod-mount.log 2>&1");
        }
        logline("storage: Classic view %s", vrc == 0 ? "rebuilt for the current card" : "rebuild failed");
    }
    for (int i = 0; i < 3600 && access(VPOD_SYNC_LOCK, F_OK) == 0; i++) {
        char pidpath[128], line[32] = "";
        snprintf(pidpath, sizeof pidpath, "%s/pid", VPOD_SYNC_LOCK);
        FILE *pf = fopen(pidpath, "re");
        if (pf) {
            if (!fgets(line, sizeof line, pf))
                line[0] = 0;
            fclose(pf);
        }
        long pid = strtol(line, NULL, 10);
        if (pid <= 0 || kill((pid_t)pid, 0) != 0)
            break;
        usleep(100000);
    }
    if (access(VPOD_DRIVE_IN_USE, F_OK) == 0)
        return;
    logline("storage: indexing vPod drive %s before the guest starts", drive);
    int rc = system("IRIDIUM_VPOD_ALLOW_EMULATOR=1 /usr/bin/iridium-vpod sync "
                    ">>/data/podium/logs/vpod-mount.log 2>&1");
    logline("storage: drive sync %s", rc == 0 ? "finished" : "failed");
}

static int runner_start(struct runtime *runtime)
{
    int pipefd[2];
    int audio_fd;
    pid_t pid;

    /* Before anything else: no guest may start on a drive an interrupted USB
     * export left pointing at another build's folder. */
    restore_usb_export_swap();
    prepare_drive_before_guest();

    /* A Mac's Disk Utility writes an Apple Partition Map with the map and
     * HFS+ data volume, but retailOS also looks for the Apple_MDFW firmware
     * partition at sector 63 and the data volume in the third map slot. The
     * shell helper adds only that entry and the installed firmware image; it
     * leaves the HFS+ volume's start, length and bytes alone and is idempotent.
     * Run it before opening the drive so a Mac format followed by an eject and
     * immediate guest start cannot boot a disk the firmware cannot parse. */
    int drive_hfs = 0;
    if (!getenv("PODIUM_DISK_IMAGE") && access("/usr/bin/podium-drive", X_OK) == 0 &&
        system("/usr/bin/podium-drive fs 2>/dev/null | grep -q '^hfsplus '") == 0) {
        int prep;
        drive_hfs = 1;
        prep = system("/usr/bin/podium-drive prepare-apm >/dev/null 2>&1");
        if (prep != 0)
            logline("runner: APM firmware preparation failed (status 0x%x); see vpod-mount.log", prep);
    }

    /* The drive this guest will read, for the removal check in the main loop,
     * and the extent map that serves its firmware partition from the internal
     * MMC. Both are best effort: a guest still starts on a card whose map the
     * helper could not build - it just reads the firmware from the card, which
     * is where prepare-apm wrote it. */
    int drive_ready = 0;
    g_guest_drive[0] = 0;
    if (!getenv("PODIUM_DISK_IMAGE")) {
        char probe[128];
        if (drive_path(probe, sizeof probe) && drive_alive(probe) &&
            access(probe, R_OK | W_OK) == 0)
            drive_ready = 1;
    }
    if (drive_ready && (access(VPOD_DRIVE_IN_USE, F_OK) == 0 ||
                        (g_mode == MODE_ROCKBOX && !drive_hfs)) &&
        drive_path(g_guest_drive, sizeof g_guest_drive)) {
        if (system("/usr/bin/podium-drive firmware-map >/dev/null 2>&1") != 0)
            logline("storage: no firmware extent map; the firmware is read from the card");
    } else {
        g_guest_drive[0] = 0;
    }

    if (release_drive_share() != 0)
        return -1;
    /* A Classic guest boots only its own 4 KiB-block disk. Given the Video
     * drive instead it finds no firmware image header (']ih[' at +0x100),
     * cannot mount its font volume and stops at OS PANIC / DATA ABORT, PC
     * 0x0817B444, so when that disk cannot be read the guest is not started. */
    if (g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK_IMAGE") &&
        !getenv("PODIUM_DISK") && access(CLASSIC_DISK_IMAGE, R_OK) != 0 &&
        !classic_view_ready()) {
        logline("runner: %s is not readable; the Classic guest is not started on the Video drive",
                CLASSIC_DISK_IMAGE);
        return -1;
    }
    if (pipe2(pipefd, O_CLOEXEC) < 0) {
        logline("runner: pipe failed: %s", strerror(errno));
        return -1;
    }
    /* The start-stop-daemon path can drop the caller's environment, so a
     * live PC watch is also accepted from a file. The runner reads
     * VPOD_PC_HIT at its first instruction; this only makes the documented
     * instrument reachable without a full environment restart. */
    {
        FILE *pcf = fopen("/run/podium/pc-hit", "r");
        if (pcf) {
            char pc[128];
            if (fgets(pc, sizeof pc, pcf)) {
                pc[strcspn(pc, "\r\n")] = 0;
                if (pc[0])
                    setenv("VPOD_PC_HIT", pc, 1);
            }
            fclose(pcf);
        }
    }
    audio_fd = audio_sink_start(runtime);
    pid = fork();
    if (pid < 0) {
        logline("runner: fork failed: %s", strerror(errno));
        close(pipefd[0]);
        close(pipefd[1]);
        if (audio_fd >= 0)
            close(audio_fd);
        audio_sink_reap(runtime);
        return -1;
    }
    if (pid == 0) {
        int devnull;
        int logfd;

        /* If this front end is killed outright, the runtime must die with it:
         * a leftover runtime would hold the snapshot and the disk while the
         * next one starts, which is the one situation that corrupts a saved
         * guest state. The handler above stops it politely first. */
        prctl(PR_SET_PDEATHSIG, SIGKILL);

        dup2(pipefd[0], STDIN_FILENO);
        close(pipefd[0]);
        close(pipefd[1]);
        if (audio_fd >= 0) {
            /* The runtime writes PCM to stdout only when AUDIO_OUT is "-". */
            dup2(audio_fd, STDOUT_FILENO);
            close(audio_fd);
            setenv("AUDIO_OUT", "-", 1);
        } else {
            devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                close(devnull);
            }
        }
        /* Rotate the previous run's log on every launch so each boot starts clean
         * while preserving the prior run (e.g. crash/panic diagnostics) in
         * runner.log.1. */
        {
            struct stat st;
            if (stat("/data/podium/run/runner.log", &st) == 0 && st.st_size > 0)
                (void)rename("/data/podium/run/runner.log", "/data/podium/run/runner.log.1");
        }
        logfd = open("/data/podium/run/runner.log",
                     O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (logfd >= 0) {
            dup2(logfd, STDERR_FILENO);
            close(logfd);
        }

        /* PODIUM_DISK_IMAGE: boot a prepared disk image (MBR, firmware
         * partition, standard FAT32) instead of building a FAT from a host
         * folder. This is the path for a known-good image; the folder path
         * stays the default for a generated volume. */
        const char *image = getenv("PODIUM_DISK_IMAGE");
        /* The vPod drive on the microSD card (podium-drive): a real iPod disk
         * that iTunes and Rockbox's USB mode write to. The guest writes go
         * straight to it (DISK_WRITE), so they are there for the computer;
         * the folder disk and its generated library are for players
         * without a drive. */
        static char drive[128];
        /* Classic retail/Reprise guests require the 4 KiB-sector Classic image
         * (with its own resource partition); never fall back to the 5G partition
         * if /media/sd is mounted read-only. */
        int image_ro = 0;
        int classic_view_rw = 0;
        /* The owner's library first: a Classic guest given the library view
         * shows the synced music; the standalone image has none. */
        if (!image && g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK") &&
            (image = classic_library_view(&classic_view_rw)) != NULL)
            image_ro = !classic_view_rw;
        /* An explicit folder disk is the caller's choice (desktop and test
         * runs). Do not replace it with the shared drive or the card image. */
        if (getenv("PODIUM_DISK"))
            image = NULL;
        if (!image && !getenv("PODIUM_DISK") &&
            (access(VPOD_DRIVE_IN_USE, F_OK) == 0 ||
             (g_mode == MODE_ROCKBOX && !drive_hfs)) &&
            drive_path(drive, sizeof(drive)) &&
            access(drive, R_OK | W_OK) == 0) {
            if (g_mode == MODE_ROCKBOX && access(VPOD_DRIVE_MAC, F_OK) == 0) {
                /* Rockbox cannot read HFS+, but the runtime can build a FAT
                 * view from the read-only mount. The mount's size and free
                 * space become the virtual volume's, so USB reports the same
                 * capacity as the real drive. Writes stay in the runtime's
                 * overlay; this is a playback view, not a second filesystem. */
                if (hfs_view_mount(drive)) {
                    struct statvfs hv;
                    if (statvfs(HFS_VIEW, &hv) == 0) {
                        char mb[32], free_mb[32];
                        snprintf(mb, sizeof(mb), "%llu",
                                 ((unsigned long long)hv.f_blocks * hv.f_frsize) >> 20);
                        snprintf(free_mb, sizeof(free_mb), "%llu",
                                 ((unsigned long long)hv.f_bavail * hv.f_frsize) >> 20);
                        setenv("PODIUM_DISK_MB", mb, 1);
                        setenv("PODIUM_FREE_MB", free_mb, 1);
                    }
                    setenv("PODIUM_DISK", HFS_VIEW, 1);
                    /* A Mac's volume carries the music but none of Rockbox's
                     * own files: give the generated volume the builds from the
                     * internal storage at their real folder names, so
                     * /.rockbox and /.rockbox-<id> exist and the per-build
                     * mapping has the folder it is told to map. */
                    const char *folders = rockbox_folders_manifest();
                    if (folders)
                        setenv("VDISK_MANIFEST_EXTRA", folders, 1);
                    else
                        logline("rockbox: no build folder on the internal storage to add "
                                "to the Mac-formatted view");
                    /* Rockbox writes its tag database, settings and caches to
                     * /.rockbox, which here is a folder of the generated
                     * volume: those writes live in the runtime's overlay. A
                     * file on the internal storage makes them survive the
                     * guest (its own layout id discards them when the volume
                     * changes), instead of being rebuilt after every start. */
                    setenv("VDISK_OVERLAY", "/data/podium/run/rockbox-hfs.overlay", 1);
                    /* The HFS+ volume already has its iTunesDB and views are
                     * generated by the Linux side; do not write a second index
                     * into a read-only mount. */
                    setenv("PODIUM_LIBRARY", "0", 1);
                    atexit(hfs_view_umount);
                    image = NULL;
                    fprintf(stderr, "emulator: Rockbox plays the Mac-formatted library through %s\n",
                            HFS_VIEW);
                } else {
                    fprintf(stderr, "emulator: the shared drive is Mac-formatted and "
                                    "cannot be mounted; Rockbox keeps its card library\n");
                }
            } else if (g_classic && g_mode == MODE_IPOD &&
                       access(CLASSIC_DISK_IMAGE, R_OK) == 0) {
                image = CLASSIC_DISK_IMAGE;
                if (access(CLASSIC_DISK_IMAGE, W_OK) != 0)
                    image_ro = 1;
            } else if (g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK")) {
                /* No Classic image and no library view: the shared vPod
                 * drive has no ]ih[ firmware header. Refuse it here too, not
                 * only in runner_start(), so a bad view file cannot fall
                 * through to the 0x0817B444 panic. */
                logline("runner: no readable Classic disk; not starting on the shared vPod drive");
                _exit(1);
            } else {
                image = drive;
                /* Sector 63..N of the drive answer from the internal MMC; every
                 * other sector is the card's own. The guest parses one disk. */
                if (!g_classic || g_mode != MODE_IPOD)
                    setenv("DISK_EXTENTS", "/run/podium/disk-extents", 1);
            }
        }
        if (!image && g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK") &&
            access(CLASSIC_DISK_IMAGE, R_OK) == 0) {
            image = CLASSIC_DISK_IMAGE;
            if (access(CLASSIC_DISK_IMAGE, W_OK) != 0)
                image_ro = 1;
        }
        if (access(DEBUG_SERIAL_FLAG, F_OK) == 0) {
            FILE *sf = fopen(DEBUG_SERIAL_FLAG, "r");
            char serial[32] = "";
            if (sf) {
                if (fgets(serial, sizeof serial, sf))
                    serial[strcspn(serial, " \t\r\n")] = 0;
                fclose(sf);
            }
            if (serial[0]) {
                setenv("PODIUM_SERIAL", serial, 1);
                setenv("PODIUM_GUID", serial, 1);
                setenv("VPOD_SERIAL", serial, 1);
                setenv("VPOD_GUID", serial, 1);
                logline("usb: debug identity %s", serial);
            }
        }
        if (access(USB_NETWORK_FLAG, F_OK) == 0) {
            setenv("PODIUM_UDC_DRIVER", "usbip-vudc", 1);
            setenv("PODIUM_UDC_DEVICE", "usbip-vudc.0", 1);
            logline("usb: network mode, the guest's USB binds usbip-vudc.0");
        }
        if (image_ro) {
            logline("classic: %s is read-only; booting with in-RAM write overlay", image);
            setenv("DISK_RO_OVERLAY", "1", 1);
            unsetenv("DISK_WRITE");
        } else if (image && !getenv("PODIUM_DISK_OVERLAY")) {
            unsetenv("DISK_RO_OVERLAY");
            setenv("DISK_WRITE", "1", 1);
        }
        /* mode "classic" is Apple's unmodified 2.0.5 image; mode "reprise"
         * is the RepriseOS body. If the selected file is missing, fall back
         * to the other Classic image so a partial install still starts. */
        const char *classic_osos;
        if (g_classic_retail && access(CLASSIC_OSOS, R_OK) == 0)
            classic_osos = CLASSIC_OSOS;
        else if (access(CLASSIC_REPRISE, R_OK) == 0)
            classic_osos = CLASSIC_REPRISE;
        else
            classic_osos = CLASSIC_OSOS;
        const char *osos = getenv("PODIUM_OSOS") ? getenv("PODIUM_OSOS")
                           : g_mode == MODE_ROCKBOX ? g_rockbox_image
                           : g_classic ? classic_osos : DEFAULT_OSOS;
        /* Say which machine and image this start uses: the two guests look
         * alike on the panel and in the USB descriptors, so the log is what
         * tells a Classic boot from a Video one after the fact. */
        logline("guest: %s (%s machine) image %s", g_os_name,
                g_classic ? "Classic S5L8702" : "iPod Video PP5022", osos);
        const char *runner = getenv("PODIUM_RUNNER") ? getenv("PODIUM_RUNNER") : DEFAULT_RUNNER;
        const char *folder_disk = getenv("PODIUM_DISK") ? getenv("PODIUM_DISK") : DEFAULT_DISK;
        char folder_db[4096] = "";
        /* The folder fallback builds a Video-style FAT volume. A Classic
         * firmware cannot read it and reaches the OS PANIC site, so no
         * Classic guest is ever started that way unless the caller named a
         * folder disk explicitly (tests and desktop runs). */
        if (!image && g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK")) {
            logline("runner: no Classic disk image is readable; the guest is not started");
            _exit(1);
        }
        setenv("RUNNER_TMP", runtime->tmp, 1);
        if (!image) {
            setenv("VDISK", folder_disk, 1);
            /* The builder rewrites this folder's iTunesDB, so it must run
             * before the snapshot comparison, not after it. */
            library_update(folder_disk);
            snprintf(folder_db, sizeof(folder_db),
                     "%s/iPod_Control/iTunes/iTunesDB", folder_disk);
            setenv("VDISK_FIRMWARE",
                   getenv("PODIUM_FIRMWARE") ? getenv("PODIUM_FIRMWARE") : DEFAULT_FIRMWARE, 1);
            /* Without a size the runtime gives the volume the size and the
             * free space of the host file system that holds the folder, as a
             * real iPod disk would report. A size is passed only when one is
             * asked for; it must leave room for a FAT32 volume (>= 65525
             * clusters), or the runtime refuses to build the disk. */
            if (getenv("PODIUM_DISK_MB")) {
                setenv("VDISK_SIZE_MB", getenv("PODIUM_DISK_MB"), 1);
                if (getenv("PODIUM_FREE_MB"))
                    setenv("VDISK_FREE_MB", getenv("PODIUM_FREE_MB"), 1);
            }
        }
        /* Resume only a snapshot that is newer than the disk it describes
         * (see snapshot_guard.h): a stale one loses synced music, settings or
         * the folder library that library_update() just rebuilt. A folder's
         * root mtime does not follow a nested iTunesDB rewrite, so that file
         * is the folder's generation marker. For a real drive the USB and
         * library-sync markers cover writes the block node cannot timestamp. */
        if (snapshot_drop_stale(runtime->tmp, image ? image : folder_disk,
                                image ? VPOD_DRIVE_IN_USE : folder_db,
                                VPOD_SYNC_STAMP))
            fprintf(stderr, "emulator: the drive or its library is newer than the saved snapshot: cold boot\n");
        setenv("FRAMES_FIFO", runtime->fifo_path, 1);
        setenv("VPOD_MACHINE", g_classic ? "classic" : "video", 1);
        /* The Classic body's early boot gates itself on a hardware-revision
         * word: the function at guest 0x082B32E4 returns 0 unless the high
         * half is 0x13 and the low half is at least 0x300, and its caller at
         * 0x083899B8 answers 0 by clearing the watchdog and writing the
         * software-reset magic 0xAA5 to CLKCON+0x50. A 9G-era 0x00130100
         * fails that gate, so every boot resets itself; the value the player
         * reports in its own identity line is 0x00130300. */
        setenv("IPOD_HWVR", getenv("PODIUM_HWVR") ? getenv("PODIUM_HWVR") : (g_classic ? "0x00130300" : "0x000b0010"), 1);
        /* Hooks into the guest firmware are word patches the runtime applies
         * at load (see the patch file's header); the image stays unmodified. */
        if (g_mode == MODE_ROCKBOX) {
            /* Rockbox runs its own start-up, has privileged instructions
             * throughout its image, and none of the retailOS-specific stubs or
             * patches apply. Only the dual-core PP502x Video build has a COP. */
            if (!g_classic)
                setenv("COP_AT_RESET", "1", 1);
            setenv("CODE_RANGES", "image", 1);
            setenv("PV", "0", 1);
            setenv("EXIT_ON_POWEROFF", "1", 1);
            unsetenv("IMAGE_PATCHES");
        } else if (g_classic) {
            unsetenv("IMAGE_PATCHES");
        } else if (!getenv("IMAGE_PATCHES") && access(TWEAK_PATCHES, R_OK) == 0) {
            setenv("IMAGE_PATCHES", TWEAK_PATCHES, 1);
        } else if (!getenv("IMAGE_PATCHES") && access(DEFAULT_PATCHES, R_OK) == 0) {
            setenv("IMAGE_PATCHES", DEFAULT_PATCHES, 1);
        }
        setenv("HIBERNATE_ON_EOF", "0", 1);

        /* The JIT routes guest page-0 data accesses through the bus, because
         * this kernel cannot map the first 8 KiB. PODIUM_INTERP=1 is the
         * fallback for a runner build that cannot use the JIT here. */
        if (getenv("PODIUM_INTERP"))
            setenv("NOJIT", "1", 1);
        if (g_classic && !getenv("VPOD_CLASSIC_RAM_MB") &&
            flag_enabled(EXTRA_RAM_FLAG, 1))
            setenv("VPOD_CLASSIC_RAM_MB", "96", 1);

        if (image)
            execl(runner, "runner-y2", osos, image, (char *)NULL);
        else
            execl(runner, "runner-y2", osos, (char *)NULL);
        _exit(127);
    }

    close(pipefd[0]);
    if (audio_fd >= 0)
        close(audio_fd);    /* only the runtime holds the write end now */
    runtime->pid = pid;
    runtime->in_fd = pipefd[1];
    runtime->started = 1;
    hal_guest_session_start();
    activity_lease_take();
    runner_key(runtime, hal_hold_reset());  /* a resumed guest may have saved hold on */
    logline("runner: started pid %d", (int)pid);
    return 0;
}

/* Remove saved snapshot files in tmp_dir before a clean guest reboot so the
 * restarted instance cold-boots from the committed disk state. */
static void clear_runner_snapshots(const char *tmp_dir)
{
    char path[320];
    snprintf(path, sizeof(path), "%ssnap.bin", tmp_dir);
    unlink(path);
    snprintf(path, sizeof(path), "%sguest-dram.bin", tmp_dir);
    unlink(path);
    snprintf(path, sizeof(path), "%ssnap.bin.tmp", tmp_dir);
    unlink(path);
}

/* Reap a runtime that ended on its own before its first frame, and return its
 * exit code (0 when it still runs). The one code the front end acts on is
 * RUNNER_EXIT_FORK_ROOT: the Rockbox build's own folder is missing, and the
 * runtime refused to start it on the stock /.rockbox. */
static int runner_exit_early(struct runtime *runtime)
{
    int st = 0;

    if (!runtime->started || runtime->pid <= 0) return 0;
    if (waitpid(runtime->pid, &st, WNOHANG) != runtime->pid) return 0;
    if (runtime->fifo_fd >= 0) { close(runtime->fifo_fd); runtime->fifo_fd = -1; }
    if (runtime->in_fd >= 0) { close(runtime->in_fd); runtime->in_fd = -1; }
    runtime->pid = -1;
    runtime->started = 0;
    audio_sink_reap(runtime);
    activity_lease_release();
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---- A guest whose CPU spins is stopped ----
 *
 * The runner prints a cumulative interrupt counter (`irq=N`) in its status
 * line once a second. A healthy guest takes about a thousand interrupts a
 * second: its 1 kHz timer dominates, and disk or audio add a few hundred. A
 * firmware that has wedged inside an interrupt handler - a USB interrupt
 * status bit left asserted after the computer left, a driver waiting for a
 * completion that will never come - runs tens of thousands, holds the CPU at
 * full clock and heats the board while the panel shows one stale frame.
 * Seen on 2026-12-04: Rockbox froze and the player got hot seconds after a
 * USB disconnect. Stopping the guest turns a firmware fault into a message
 * the owner can act on instead of a thermal event; it is not a preemption,
 * because a guest that is drawing normally never reaches the threshold.
 *
 * Only the tail of the log is read, because the runtime appends to it for the
 * whole session. */
#define RUNNER_STATUS_LOG "/data/podium/run/runner.log"
#define SPIN_IRQ_PER_S 20000u   /* about twenty times a healthy guest's rate */
#define SPIN_SAMPLES 3          /* consecutive samples above the ceiling */
/* Wedge watchdog: a busy core with no frame and no status line for this long
 * is a stuck guest. A healthy runner writes a status line every 2 s even when
 * the guest is busy, so a stale status log separates a wedge from long, real
 * work (the tag database build is full CPU for minutes but keeps logging). */
#define WEDGE_PERIOD_S 2
#define WEDGE_TREND_CPU 80          /* per cent of one core over the period */
#define WEDGE_IDLE_S 10
/* The USB bridge appends one line per host SCSI command to this log. A fresh
 * mtime means the host is actively syncing, so a busy guest that has not drawn
 * is serving the transfer, not wedged. */
#define USB_BRIDGE_LOG "/data/podium/logs/usb-bridge.log"
#define USB_BRIDGE_FRESH_S 20
#define WEDGE_SAMPLES 3
#define WEDGE_STATUS_STALE_S 6      /* three status periods without a write */
#define WEDGE_INPUT_SILENT_S 20     /* a press this long unanswered is a stall */

/* The silence threshold above, overridable for a test run:
 * PODIUM_WEDGE_INPUT_SILENT_S=<seconds>. A run sets it low to prove the
 * restart-and-recover path without waiting for a real wedge; production
 * leaves it unset and gets WEDGE_INPUT_SILENT_S. */
static int usb_bridge_active(time_t now)
{
    struct stat st;
    return stat(USB_BRIDGE_LOG, &st) == 0 &&
           wedge_usb_active(st.st_mtime, now, USB_BRIDGE_FRESH_S);
}

static int wedge_silent_s(void)
{
    static int cached;
    if (!cached) {
        const char *e = getenv("PODIUM_WEDGE_INPUT_SILENT_S");
        int v = e ? atoi(e) : 0;
        cached = v > 0 ? v : WEDGE_INPUT_SILENT_S;
    }
    return cached;
}
#define SPIN_PERIOD_S 2         /* the runner writes a status line this often
                                 * (STATUS_PERIOD_US in cpu.c); sampling it
                                 * faster would divide one period's change by
                                 * a shorter interval and double the rate */
#define SPIN_TAIL_BYTES 4096

/* CPU ticks (utime + stime) of a process, from /proc/<pid>/stat. 0 when the
 * process or the file is gone. Fields after the comm in parentheses: state is
 * 3, utime 14 and stime 15. */
static unsigned long long proc_cpu_ticks(pid_t pid)
{
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    char *p = strrchr(buf, ')');
    if (!p)
        return 0;
    int field = 2;
    unsigned long long utime = 0, stime = 0;
    for (char *tok = strtok(p + 1, " "); tok; tok = strtok(NULL, " "))
        if (++field == 14)
            utime = strtoull(tok, NULL, 10);
        else if (field == 15) {
            stime = strtoull(tok, NULL, 10);
            break;
        }
    return utime + stime;
}

/* The guest's cumulative interrupt count from the last status line, or 0 when
 * the log is missing or has no status line yet. Inputs: none. Side effects:
 * opens and reads the tail of the runtime log. */
/* Size of the runtime log: a healthy runner appends a status line every 2 s,
 * a wedged one stops writing. -1 when the log cannot be read. */
static long long runner_log_size(void)
{
    struct stat st;
    return stat(RUNNER_STATUS_LOG, &st) == 0 ? (long long)st.st_size : -1;
}

/* Copy the tail of the runtime log into buf (NUL-terminated) and return its
 * length, or -1 when the log cannot be read. */
static ssize_t runner_log_tail(char *buf, size_t cap)
{
    int fd = open(RUNNER_STATUS_LOG, O_RDONLY);
    if (fd < 0)
        return -1;
    off_t end = lseek(fd, 0, SEEK_END);
    if (end <= 0 ||
        lseek(fd, end > (off_t)cap ? end - (off_t)cap : 0, SEEK_SET) < 0) {
        close(fd);
        return -1;
    }
    ssize_t n = read(fd, buf, cap);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    return n;
}

static unsigned long long runner_irq_total(void)
{
    char buf[SPIN_TAIL_BYTES + 1];
    if (runner_log_tail(buf, SPIN_TAIL_BYTES) < 0)
        return 0;
    /* The last `irq=` in the tail is the newest status line. */
    unsigned long long total = 0;
    for (char *p = buf; (p = strstr(p, "irq=")) != NULL; p += 4)
        total = strtoull(p + 4, NULL, 10);
    return total;
}

/* The guest's own clock from the newest status line, or -1. A wedged guest
 * keeps writing this line, so it is the signal a stale log cannot give. */
static long long runner_guest_ms(void)
{
    char buf[SPIN_TAIL_BYTES + 1];
    if (runner_log_tail(buf, SPIN_TAIL_BYTES) < 0)
        return -1;
    return wedge_guest_ms(buf);
}

/* Stop the guest runtime cleanly so settings and databases flush to disk.
 * First arms clean PMU power-off via SIGUSR2 and holds Play so RetailOS /
 * Rockbox commits Preferences / config.cfg and halts via GOSTDBY; falls back
 * to SIGTERM hibernation (5 s) and finally SIGKILL. */
static void runner_stop(struct runtime *runtime)
{
    if (!runtime->started || runtime->pid <= 0)
        return;
    if (runtime->fifo_fd >= 0) {
        close(runtime->fifo_fd);
        runtime->fifo_fd = -1;
    }
    if (runtime->in_fd >= 0) {
        kill(runtime->pid, SIGUSR2);
        runner_key(runtime, 'P');
        for (int i = 0; i < 35; i++) {
            int st = 0;
            if (waitpid(runtime->pid, &st, WNOHANG) == runtime->pid) {
                if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
                    logline("runner: stopped cleanly after guest power-off");
                else
                    logline("runner: exited (%d) during stop",
                            WIFEXITED(st) ? WEXITSTATUS(st) : -WTERMSIG(st));
                close(runtime->in_fd);
                runtime->in_fd = -1;
                runtime->started = 0;
                audio_sink_reap(runtime);
                activity_lease_release();
                return;
            }
            usleep(100000);
        }
        runner_key(runtime, 'p');
        close(runtime->in_fd);
        runtime->in_fd = -1;
    }
    if (kill(runtime->pid, SIGTERM) == 0) {
        for (int i = 0; i < 50; i++) {
            if (waitpid(runtime->pid, NULL, WNOHANG) == runtime->pid) {
                logline("runner: stopped");
                runtime->started = 0;
                audio_sink_reap(runtime);
                activity_lease_release();
                return;
            }
            usleep(100000);
        }
        kill(runtime->pid, SIGKILL);
    }
    waitpid(runtime->pid, NULL, 0);
    runtime->started = 0;
    audio_sink_reap(runtime);
    activity_lease_release();
    logline("runner: killed after not stopping");
}

/* Write the last mapped panel frame to a raw XRGB8888 file for inspection. */
static int capture_frame(const struct panel *panel, const char *path)
{
    int fd;
    size_t done = 0;

    if (!path)
        return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        logline("capture: open %s failed: %s", path, strerror(errno));
        return -1;
    }
    while (done < panel->mapping_bytes) {
        ssize_t n = write(fd, panel->mapping + done, panel->mapping_bytes - done);
        if (n <= 0) {
            logline("capture: write failed: %s", strerror(errno));
            close(fd);
            return -1;
        }
        done += (size_t)n;
    }
    close(fd);
    logline("capture: %zu bytes to %s", done, path);
    return 0;
}

/* Entry point: open the panel and inputs, start the guest, then carry frames
 * and keys until stopped or until the guest exits. */
/* Open the radio menu when it was asked for, and restore the guest's
 * screen and the audio route when it closes. */
static void radio_poll(struct runtime *runtime, struct panel *panel, struct surface *surface)
{
    static const char *const pages[] = { "", "bluetooth", "wifi" };

    if (radio.pid > 0) {
        if (waitpid(radio.pid, NULL, WNOHANG) != radio.pid)
            return;
        radio.pid = 0;
        iridium_overlay_chord_reset(&radio.chord);
        logline("radio: menu closed");
        /* Back to the guest with the panel lit, whatever the guest asked for
         * while the menu was open: the owner is looking at the screen. The
         * guest's next request (its next key or timeout) takes over again. */
        hal.wake_until_ms = now_ms() + hal_wake_ms();
        backlight_write(hal_wake_level());
        if ((runtime->frame_seen || runtime->keep_last_frame) && !hal_panel_dark())
            panel_present_surface(panel, surface);
        else if (last_splash.valid && !hal_panel_dark())
            splash_render_ex(panel, last_splash.heading, last_splash.subtitle,
                             last_splash.footer, last_splash.progress,
                             last_splash.hint);
        audio_route_apply(runtime, 1);
        wheel_pad_start();
        return;
    }
    if (!radio.requested)
        return;
    if (!iridium_overlay_allowed(hal.held)) {
        /* Defence in depth: the request may have arrived before a Power press
         * locked the guest. Never paint a host menu over the padlock. */
        radio.requested = 0;
        return;
    }
    int page = radio.requested - 1;
    radio.requested = 0;
    presenter_quiesce();
    if (access(RADIO_TOOL, X_OK) != 0) {
        logline("radio: %s is not installed", RADIO_TOOL);
        return;
    }
    if (wheel_pad_on) {
        iwp_close(&wheel_pad);
        wheel_pad_on = 0;
    }
    pid_t pid = fork();
    if (pid == 0) {
        if (page)
            execl(RADIO_TOOL, "podium-radio", pages[page], (char *)NULL);
        else
            execl(RADIO_TOOL, "podium-radio", (char *)NULL);
        _exit(127);
    }
    if (pid > 0) {
        radio.pid = pid;
        iridium_overlay_chord_reset(&radio.chord);
        hal.dark = 0;                    /* the menu needs a lit panel, held or not */
        hal.wake_pending = 0;
        backlight_write(32);
        logline("radio: menu open (page %d)", page);
    }
}

/* Run iridium-games --process after the guest stopped and draw its progress
 * on the panel. Returns 1 when the installer exited successfully; otherwise
 * fills err with the last error line. */
static int run_game_installer(struct panel *panel, char *err, size_t err_sz)
{
    static const char *const tool = "/usr/bin/iridium-games";
    int fds[2], status = 0;
    char line[256], chunk[256], msg[96] = "Preparing";
    char last_err[160] = "", shown[96] = "";
    size_t used = 0;
    int progress = 0, last_progress = -1, eof = 0;
    uint64_t started_ms = now_ms(), last_draw_ms = started_ms;

    err[0] = 0;
    if (access(tool, X_OK) != 0) {
        snprintf(err, err_sz, "The game installer is not installed");
        return 0;
    }
    if (pipe(fds) != 0) {
        snprintf(err, err_sz, "Cannot start the game installer");
        return 0;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        snprintf(err, err_sz, "Cannot start the game installer");
        return 0;
    }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        if (fds[1] != STDOUT_FILENO && fds[1] != STDERR_FILENO)
            close(fds[1]);
        setenv("IRIDIUM_GAMES_GUEST_STOPPED", "1", 1);
        setenv("IRIDIUM_GAMES_PROGRESS", "1", 1);
        execl(tool, "iridium-games", "--process", (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
    splash_render_ex(panel, "Installing game", msg, "The player restarts when done",
                     0, "Please wait");

    while (!eof) {
        struct pollfd pfd = { .fd = fds[0], .events = POLLIN };
        if (poll(&pfd, 1, 250) > 0) {
            for (;;) {
                ssize_t n = read(fds[0], chunk, sizeof chunk);
                if (n > 0) {
                    for (ssize_t i = 0; i < n; i++) {
                        char ch = chunk[i];
                        if (ch == '\n') {
                            line[used] = 0;
                            used = 0;
                            if (!line[0])
                                continue;
                            if (strncmp(line, "@progress ", 10) == 0) {
                                int p = atoi(line + 10);
                                char *text = strchr(line + 10, ' ');
                                if (p < 0) p = 0;
                                if (p > 100) p = 100;
                                progress = p;
                                if (text) {
                                    while (*text == ' ')
                                        text++;
                                    if (*text)
                                        snprintf(msg, sizeof msg, "%s", text);
                                }
                                logline("games: %d%% %s", progress, msg);
                            } else {
                                logline("games: %s", line);
                                if (strncmp(line, "error:", 6) == 0) {
                                    const char *m = line + 6;
                                    while (*m == ' ')
                                        m++;
                                    snprintf(last_err, sizeof last_err, "%s", m);
                                }
                            }
                        } else if (used + 1 < sizeof line) {
                            line[used++] = ch;
                        }
                    }
                } else if (n == 0) {
                    eof = 1;
                    break;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else {
                    eof = 1;
                    break;
                }
            }
        }
        uint64_t now = now_ms();
        if (!eof && (progress != last_progress || strcmp(msg, shown) != 0 ||
                     now - last_draw_ms >= 800)) {
            char hint[64];
            static const char dot_text[] = "....";
            int dots = (int)(((now - started_ms) / 350) & 3);
            if (now - last_draw_ms >= 800 && progress > 0 && progress < 100)
                snprintf(hint, sizeof hint, "Working%.*s", dots, dot_text);
            else
                snprintf(hint, sizeof hint, "Do not turn off the player");
            splash_render_ex(panel, "Installing game", msg,
                             "The player restarts when done", progress, hint);
            snprintf(shown, sizeof shown, "%s", msg);
            last_progress = progress;
            last_draw_ms = now;
        }
    }
    close(fds[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (used > 0) {
        line[used] = 0;
        logline("games: %s", line);
    }
    if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
        if (last_err[0])
            snprintf(err, err_sz, "%s", last_err);
        else if (WIFSIGNALED(status))
            snprintf(err, err_sz, "The installer stopped (%d)", WTERMSIG(status));
        else
            snprintf(err, err_sz, "Check Wi-Fi and try again");
        return 0;
    }
    return 1;
}

/* The guest is an RTOS: its audio buffer, USB bridge and firmware timers all
 * run on guest deadlines, and every other job on the handheld (an SSH
 * session, a test suite, a Bluetooth encode, a library scan) competes for the
 * same four cores. Two things give the guest the machine's attention:
 *
 *   - This process is narrowed to CPUs 1 and up. CPU 0 carries the Wi-Fi,
 *     Bluetooth, storage and system-timer interrupts (about 10 M of them a
 *     minute while idle on this handheld), so a guest on it loses an audio
 *     deadline to interrupt work as soon as the radio or the card is busy.
 *     The runtime takes its own fixed core from this mask (firmware/runner/
 *     main.c), and the front end drains the guest's 370 ms audio pipe, which
 *     is only useful if the front end is scheduled too.
 *   - The front end, and the aplay sinks it forks, run at a small raised
 *     weight. The runtime raises its own more (prio.h, RUNNER_NICE -10),
 *     because its audio buffer is the one that must never run dry.
 *
 * Both are nice levels and a mask, not SCHED_FIFO. A guest that spun under
 * real-time policy could starve sshd and this front end's own spin guard,
 * and the player would need a power cycle to get back; a weight boost cannot
 * do that and still takes nearly every share of a contended core.
 * PODIUM_GUEST_PRIO=0 turns both off, for an A/B measurement or a debugging
 * session that wants stock scheduling. */
static int guest_prio_enabled(void)
{
    const char *off = getenv("PODIUM_GUEST_PRIO");
    return !(off && !atoi(off));
}
/* The platform starts its services with RLIMIT_NICE 0 (init's `ulimit -e`),
 * and setpriority() below that limit is silently clamped to zero: the -10 that
 * firmware/runner/prio.h documents had never applied on this player. Root may
 * lift the limit, and every child inherits it, so the runtime gets a real
 * boost with the front end's. */
static void guest_rlimit_nice(void)
{
    struct rlimit rl = { 20, 20 };

    if (setrlimit(RLIMIT_NICE, &rl) != 0)
        logline("schedule: could not raise RLIMIT_NICE: %s", strerror(errno));
}
/* Give this process a scheduling weight. Affinity is inherited across fork,
 * so a child called here keeps the front end's core set. */
static void guest_nice(int value)
{
    if (!guest_prio_enabled())
        return;
    guest_rlimit_nice();
    if (setpriority(PRIO_PROCESS, 0, value) != 0)
        logline("schedule: nice %d failed: %s", value, strerror(errno));
}
/* Raise the front end and move it off CPU 0, where the radio and storage
 * interrupts are delivered. A single-core machine keeps every core. */
static void guest_schedule(void)
{
    cpu_set_t set;
    long n;

    if (!guest_prio_enabled())
        return;
    guest_nice(FRONT_NICE);
    n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 2)
        return;
    CPU_ZERO(&set);
    for (long i = 1; i < n; i++)
        CPU_SET((int)i, &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0)
        logline("schedule: could not keep the guest off CPU 0: %s", strerror(errno));
}

/* One guest owns the panel, the input devices and the runner. A second launch
 * must not start a runner or write frames: it exits before touching either.
 * flock is released by the kernel when the owner exits, so a crash leaves no
 * stale lock. */
static int guest_single_instance(void)
{
    int fd = open("/run/podium/emulator.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        fd = open("/tmp/podium-emulator.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) {
        logline("guest: cannot open the lock file; exiting");
        return -2;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK)
            logline("guest: another instance already owns the panel; exiting");
        else
            logline("guest: cannot lock the panel: %s; exiting", strerror(errno));
        close(fd);
        return -2;
    }
    return fd;
}

/* A guest that exits must not leave the USB bridge request behind. The
 * runner normally removes it, but a stop that reaches it as SIGKILL cannot;
 * the request then keeps podium-usbd from giving the port back to Linux. */
static void usb_bridge_request_cleanup(void)
{
    unlink("/run/podium-usb-bridge");
}

int main(int argc, char **argv)
{
    const char *framebuffer = DEFAULT_PANEL;
    const char *capture = NULL;
    int seconds = 0;
    int no_runner = 0;
    struct panel panel;
    struct surface *surface;
    struct inputs inputs;
    struct runtime runtime;
    struct timespec started;
    int last_percent = -1;
    char last_state = 0;
    time_t battery_next = 0;
    long keep_awake_next = 0;
    int progress = 0;
    int progress_dir = 1;
    int guest_running = 0;
    int boot_timeout = DEFAULT_BOOT_TIMEOUT;
    time_t guest_started = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture = argv[++i];
        } else if (strcmp(argv[i], "--no-runner") == 0) {
            no_runner = 1;
        } else {
            framebuffer = argv[i];
        }
    }

    if (getenv("PODIUM_BOOT_TIMEOUT"))
        boot_timeout = atoi(getenv("PODIUM_BOOT_TIMEOUT"));

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_stop);
    signal(SIGINT, on_stop);
    signal(SIGUSR1, on_restart);
    mkdir("/data/podium", 0700);
    mkdir("/data/podium/logs", 0700);
    mkdir("/data/podium/run", 0700);
    mkdir("/run/podium", 0755);
    int lock_fd = guest_single_instance();
    if (lock_fd == -2)
        return 0;
    (void)lock_fd;                 /* held until this process exits */
    /* Only the instance that owns the lock may remove the bridge request; a
     * second start exits above without touching the live guest's request. */
    atexit(usb_bridge_request_cleanup);
    guest_schedule();
    /* Purge leftover uncompressed DRAM backing files on /data so /data stays writable. */
    unlink("/data/podium/run/guest-dram.bin");
    unlink("/data/podium/run/rockbox/guest-dram.bin");
    clock_gettime(CLOCK_MONOTONIC, &started);

    memset(&runtime, 0, sizeof(runtime));
    runtime.pid = -1;
    runtime.in_fd = -1;
    runtime.fifo_fd = -1;
    runtime.audio_read_fd = -1;
    mode_read();
    /* Give the active guest its own extension state and audio route. The
     * guest's own settings stay on its disk; this covers our wireless list
     * and the ALSA route the sink follows. */
    podium_config_activate(NULL);
    logline("config: %s", getenv("PODIUM_CONFIG_DIR"));
    /* The wheel is sent in quarter-click units (dev_soc.c): the stock iPod
     * software reads eight units as one item, while Rockbox's clickwheel
     * driver divides by four, so eight units moved two rows there. One key
     * must be one click on every firmware: Rockbox guests get four units. */
    if (g_mode == MODE_ROCKBOX && !getenv("WHEEL_UNITS"))
        setenv("WHEEL_UNITS", "4", 1);
    /* Rockbox reads the wheel position as one count per detent, and its
     * driver posts a row every four counts. The 6G machine's default doubles
     * each wire unit for the stock guest's measured shape, which gave Rockbox
     * two rows per key; the Classic Rockbox front end asks for the plain shape:
     * one packet of four counts per key, i.e. exactly one row. Video keeps the
     * 5G model's own 1:1 counts. */
    if (g_mode == MODE_ROCKBOX && g_classic) {
        if (!getenv("WHEEL_PACKET")) setenv("WHEEL_PACKET", "4", 1);
        if (!getenv("WHEEL_SCALE")) setenv("WHEEL_SCALE", "1", 1);
        /* Rockbox has no dead zone to fill: a settle movement would be a row. */
        if (!getenv("WHEEL_SETTLE")) setenv("WHEEL_SETTLE", "0", 1);
    }
    /* The stock Classic uses the machine default: one key is eight counts in
     * 2-count packets after a 4-count settle movement the OS discards
     * (s5l8702_wheel_config()). This lets the stock WheelAccumulator accelerate
     * on fast wheel events and, on long lists, return the moves QuickScroll
     * needs (abs(moves) >= 16 and IsFastTurn) to show alphabet letters. The
     * volume moves 4 levels per packet instead of 16 at once. WHEEL_PACKET=8
     * WHEEL_SETTLE=0 restores the old one-packet shape for an A/B. The wire
     * step stays 4 ms: 8 ms made the parser flip direction and 15 ms made it
     * drop the packet entirely (one-packet shape). */
    /* Each key is a gesture of its own (dev_soc.c). The default lift waits
     * 80 ms after the last step, because the stock firmware read rapid
     * gestures as a fast finger and accelerated the list. Rockbox's own
     * click-wheel driver already does that acceleration, and here the long
     * gap only delays every key that waits in the queue: a burst of twenty
     * detents took about 1.8 s. A 20 ms lift leaves a single click as
     * immediate and makes such a burst about five times faster. */
    if (g_mode == MODE_ROCKBOX && !getenv("WHEEL_LIFT_US"))
        setenv("WHEEL_LIFT_US", "20000", 1);
    else if (g_mode == MODE_IPOD && !getenv("WHEEL_LIFT_US"))
        setenv("WHEEL_LIFT_US", "40000", 1);
    const char *snap_tag = g_classic ? "classic" : "ipod";
    if (g_mode == MODE_ROCKBOX) {
        const char *rb = getenv("ROCKBOX_ROOT");
        if (rb && strncmp(rb, ".rockbox-", 9) == 0 && rb[9])
            snap_tag = rb + 1; /* rockbox-<id> */
        else
            snap_tag = "rockbox";
    }
    select_runtime_tmp(runtime.tmp, sizeof(runtime.tmp), snap_tag);
    snprintf(runtime.fifo_path, sizeof(runtime.fifo_path), "%s",
             getenv("PODIUM_FIFO") ? getenv("PODIUM_FIFO") : DEFAULT_FIFO);
    mkdir(runtime.tmp, 0700);
    logline("runtime tmp: %s fifo: %s", runtime.tmp, runtime.fifo_path);

    logline("podium-emulator: starting on %s (%s)", framebuffer, g_mode == MODE_ROCKBOX ? "rockbox" : "ipod");
    if (panel_open(&panel, framebuffer) < 0)
        return 1;
    if (panel.width != 480 || panel.height != 360) {
        logline("podium-emulator: expected 480x360, got %dx%d", panel.width,
                panel.height);
        panel_close(&panel);
        return 1;
    }
    g_guest_upscale = upscale_read_setting();
    g_guest_enhance = enhance_read_setting();
    logline("panel: upscale %s (%s); Prev+Next+Play/Pause toggles",
            g_guest_upscale ? "on" : "off",
            g_guest_upscale ? (g_guest_enhance ? "480x360 sharpened" : "480x360 bilinear")
                            : "320x240 native centred");
    logline("panel: enhance %s (%s)", g_guest_enhance ? "on" : "off",
            g_guest_enhance ? "sharp bilinear, contrast and black level" : "plain bilinear");

    /* The CPU scaler is the default because it measured lower on this
     * hardware: 12,614 us CPU and 21,592 us latency per frame against 14,540
     * and 23,422 for the GPU path (11 real frames each, 2026-12-01). A live
     * Y2 run with the GPU presenter on 2026-12-20 logged 430-600 ms per frame
     * and hundreds of LIMA page faults; the CPU path logged 27.8 ms. The GPU
     * path stays selectable with PODIUM_GPU=1 or /data/iridium/gpu-presenter. */
    const char *gpu_env = getenv("PODIUM_GPU");
    int gpu_on = gpu_env ? !strcmp(gpu_env, "1") : flag_enabled(GPU_PRESENTER_FLAG, 0);
    if (!gpu_on || getenv("PODIUM_GPU_FAIL")) {
        logline("gpu: CPU scaler (%s)",
                getenv("PODIUM_GPU_FAIL") ? "forced failure" :
                gpu_env ? "PODIUM_GPU is not 1" : "flag off");
    } else {
        char gpu_why[160];
        panel.gpu = iridium_gpu_open(panel.width, panel.height,
                                     gpu_why, sizeof(gpu_why));
        if (panel.gpu)
            logline("gpu: active (Lima render node + EGL/GBM + MediaTek KMS)");
        else
            logline("gpu: unavailable (%s); using CPU scaler",
                    gpu_why[0] ? gpu_why : "unknown");
    }

    surface = calloc(1, sizeof(*surface));
    if (!surface) {
        logline("podium-emulator: out of memory");
        panel_close(&panel);
        return 1;
    }
    build_cubic_taps(surface->x_ctaps, panel.width, SOURCE_WIDTH);
    build_cubic_taps(surface->y_ctaps, panel.height, SOURCE_HEIGHT);
    presenter_start(&panel, surface);

    inputs_open(&inputs);
    wheel_pad_start();
    /* A radio menu left by an earlier front end would still read the keys. */
    if (system("pkill -x podium-radio >/dev/null 2>&1") < 0)
        logline("radio: could not clear old menus");

    /* The guest's drive lives on the microSD card. A player whose card is out,
     * or whose card carries no drive yet, must say so instead of booting an
     * empty iPod on the folder view: the library, the identity and the guest's
     * own writes all belong on that drive. An explicit PODIUM_DISK (a test or
     * a desktop run) or PODIUM_DISK_IMAGE is the one exception, because those
     * name a drive the caller supplied. */
    static char storage_line[96];
    const char *storage_heading = NULL;
    if (!no_runner && !getenv("PODIUM_DISK_IMAGE") && !getenv("PODIUM_DISK")) {
        char drive[128];
        /* A complete Classic view is a drive of its own: it carries the
         * partition table, the firmware extents and the data volume, even when
         * podium-drive cannot name a card partition (a changed internal card
         * layout, or a view made from a real unit). runner_start() selects the
         * view before it falls back to CLASSIC_DISK_IMAGE, so do not stop the
         * guest here. */
        int have_view = g_classic && g_mode == MODE_IPOD && classic_view_ready();
        if ((!drive_path(drive, sizeof drive) || !drive_alive(drive)) && !have_view) {
            logline("storage: no usable vPod drive; the guest is not started");
            snprintf(storage_line, sizeof storage_line,
                     "The %s keeps its library on it", model_name());
            storage_heading = "Insert the microSD card";
            no_runner = 1;
        } else if (g_classic && g_mode == MODE_IPOD && access(CLASSIC_DISK_IMAGE, R_OK) != 0 &&
                   !classic_view_ready()) {
            /* The drive is there but the card's FAT volume, which holds the
             * Classic disk, is not (a computer holds it, or it is not mounted
             * yet). runner_start() refuses this too; here it gets a screen. */
            logline("storage: %s is not readable; the guest is not started", CLASSIC_DISK_IMAGE);
            snprintf(storage_line, sizeof storage_line, "The iPod Classic disk is on the card");
            storage_heading = "Classic disk not found";
            no_runner = 1;
        }
    }

    if (!no_runner) {
        /* Keep the snapshot across starts so a first boot can resume where it
         * stopped. PODIUM_COLD_BOOT=1 discards it when the disk layout or the
         * runtime changed enough that the old state is not wanted. */
        if (getenv("PODIUM_COLD_BOOT")) {
            char snap[300];
            snprintf(snap, sizeof(snap), "%ssnap.bin", runtime.tmp);
            unlink(snap);
        }
        if (access(getenv("PODIUM_RUNNER") ? getenv("PODIUM_RUNNER") : DEFAULT_RUNNER,
                   X_OK) == 0) {
            if (runner_start(&runtime) == 0) {
                guest_running = 1;
                guest_started = time(NULL);
            }
        } else {
            logline("runner: not installed; showing status only");
        }
    }

    /* The guest owns the panel from the moment it starts. Do not paint the
     * Iridium boot screen over it: a guest that paints black, or whose boot
     * screen takes a while, is still the guest. Clear once so a menu frame
     * from the previous front end is not left behind; the guest's first frame
     * replaces the black. keep_last_frame also stops the progress painter in
     * the loop below from covering a guest that has not drawn yet. */
    char boot_heading[64];
    snprintf(boot_heading, sizeof(boot_heading), "Starting %s", g_os_name);
    if (guest_running) {
        runtime.keep_last_frame = 1;
        last_splash.valid = 0;
        ui_fill(0, 0, UI_W, UI_H, 0x000000);
        panel_present_ui(&panel);
    } else if (storage_heading)
        splash_render(&panel, storage_heading, storage_line,
                      "Put the card in, then restart", -1);
    else
        splash_render(&panel, no_runner ? boot_heading : "Runtime not installed",
                      g_os_detail, QUICK_MENU_HINT,
                      no_runner ? 0 : -1);
    time_t last_progress_s = time(NULL);

    int test_fd = test_keys_open();
    while (!stop_requested) {
        struct pollfd pfds[MAX_INPUTS + 2];
        nfds_t nfds = 0;
        int test_idx = -1, fifo_idx = -1;
        int ready;

        if (seconds > 0) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - started.tv_sec >= seconds)
                break;
        }

        /* The startup card check refused to start a guest. If the owner
         * inserts a card while this screen is up, refresh the drive path and
         * start the guest in place instead of requiring a restart. */
        if (no_runner && !guest_running && !getenv("PODIUM_DISK_IMAGE") &&
            !getenv("PODIUM_DISK")) {
            static long long drive_retry_ms;
            if (now_ms() >= drive_retry_ms) {
                char drive[128];
                drive_retry_ms = now_ms() + 1000;
                if (drive_path(drive, sizeof drive) && drive_alive(drive) &&
                    access(getenv("PODIUM_RUNNER") ? getenv("PODIUM_RUNNER") : DEFAULT_RUNNER,
                           X_OK) == 0) {
                    logline("storage: vPod drive appeared; starting the guest");
                    if (runner_start(&runtime) == 0) {
                        no_runner = 0;
                        storage_heading = NULL;
                        guest_running = 1;
                        guest_started = time(NULL);
                        runtime.keep_last_frame = 1;
                        last_splash.valid = 0;
                        ui_fill(0, 0, UI_W, UI_H, 0x000000);
                        panel_present_ui(&panel);
                    }
                }
            }
        }

        /* A Rockbox build whose own /.rockbox-<id> folder is not on the drive
         * exits at once instead of booting on the stock folder. Say why, so the
         * owner sees which folder to reinstall rather than a timeout. */
        if (guest_running && !runtime.frame_seen) {
            int code = runner_exit_early(&runtime);
            if (code) {
                guest_running = 0;
                if (code == 78) {
                    char heading[64], why[96];
                    const char *root = getenv("ROCKBOX_ROOT");
                    logline("rockbox: %s is not on the vPod drive; not starting %s on the stock folder",
                            root ? root : ".rockbox-<id>", g_os_name);
                    snprintf(heading, sizeof(heading), "%s has no folder", g_os_name);
                    snprintf(why, sizeof(why), "Missing /%s on the vPod drive",
                             root ? root : ".rockbox-<id>");
                    splash_render(&panel, heading, why, "Reinstall the build, then retry", -1);
                } else {
                    char heading[64];
                    logline("runner: exited (%d) before its first frame", code);
                    snprintf(heading, sizeof(heading), "%s did not start", g_os_name);
                    splash_render(&panel, heading, "Check the emulator log",
                                  QUICK_MENU_HINT, -1);
                }
            }
        }

        /* A guest that has not presented a frame within the limit is stopped
         * before it can pin the CPU indefinitely. The last status screen stays
         * on the panel and names the runtime log for diagnosis. */
        if (guest_running && !runtime.frame_seen && boot_timeout > 0 &&
            time(NULL) - guest_started >= boot_timeout) {
            char fail_heading[64];
            logline("runner: no frame after %d s; stopping the guest", boot_timeout);
            runner_stop(&runtime);
            guest_running = 0;
            snprintf(fail_heading, sizeof(fail_heading), "%s did not start", g_os_name);
            splash_render(&panel, fail_heading, "Check the emulator log",
                          QUICK_MENU_HINT, -1);
        }

        /* A guest that has drawn at least one frame and now takes interrupts
         * far faster than any real workload is wedged in a handler. Stop it
         * before it heats the board; the panel stays usable and says why. */
        if (guest_running && runtime.frame_seen) {
            static time_t spin_at;
            static unsigned long long spin_irq;
            static pid_t spin_pid;
            static int spin_hits;
            time_t spin_now = time(NULL);
            if (spin_pid != runtime.pid) {      /* a new guest starts clean */
                spin_pid = runtime.pid;
                spin_at = spin_now;
                spin_irq = runner_irq_total();
                spin_hits = 0;
            } else if (spin_now - spin_at >= SPIN_PERIOD_S) {
                unsigned long long irq = runner_irq_total();
                unsigned long long rate = irq >= spin_irq
                    ? (irq - spin_irq) / (unsigned long long)(spin_now - spin_at) : 0;
                spin_at = spin_now;
                spin_irq = irq;
                spin_hits = rate > SPIN_IRQ_PER_S ? spin_hits + 1 : 0;
                if (spin_hits >= SPIN_SAMPLES) {
                    logline("runner: the guest's CPU is spinning (%llu interrupts/s); stopping it",
                            rate);
                    /* The runner truncates its log at every start, and the
                     * guest is restarted from here: keep this run's log, whose
                     * "irq lines:" status names the line that was storming,
                     * or the cause is gone before anyone can read it. */
                    if (rename("/data/podium/run/runner.log",
                               "/data/podium/run/runner-spin.log") == 0)
                        logline("runner: its log is kept as /data/podium/run/runner-spin.log");
                    runner_stop(&runtime);
                    guest_running = 0;
                    spin_hits = 0;
                    spin_pid = 0;
                    char spin_heading[64];
                    snprintf(spin_heading, sizeof(spin_heading), "%s stopped", g_os_name);
                    splash_render(&panel, spin_heading,
                                  "Its CPU was spinning; the iPod was stopped",
                                  "Restart the iPod to continue", -1);
                }
            }
        }

        /* A guest that holds a full core busy and has not presented a frame
         * for WEDGE_IDLE_S seconds is not drawing: it is stuck (the wheel
         * direction run met one: pc on the paravirtual stub page with the IRQ
         * mask on, so the spin detector below cannot see it because the
         * interrupt rate is flat). A frozen panel reads as a slow animation,
         * so restart the guest instead of leaving it there. */
        if (guest_running && runtime.frame_seen) {
            static pid_t wedge_pid;
            static time_t wedge_at, wedge_window;
            static unsigned long long wedge_cpu;
            static long long wedge_log, wedge_log_moved;
            static long long wedge_gt;
            static int wedge_hits, wedge_deaf_hits, wedge_restarts;
            static int wedge_cold_tried;   /* one reset boot per front end */
            time_t wedge_now = time(NULL);
            if (wedge_pid != runtime.pid) {   /* a new guest starts clean */
                wedge_pid = runtime.pid;
                wedge_at = wedge_now;
                wedge_cpu = proc_cpu_ticks(runtime.pid);
                wedge_log = runner_log_size();
                wedge_gt = runner_guest_ms();
                wedge_log_moved = wedge_now;
                wedge_hits = 0;
                wedge_deaf_hits = 0;
            } else if (wedge_now - wedge_at >= WEDGE_PERIOD_S) {
                long hz = sysconf(_SC_CLK_TCK);
                unsigned long long cpu = proc_cpu_ticks(runtime.pid);
                unsigned long long delta = cpu >= wedge_cpu ? cpu - wedge_cpu : 0;
                unsigned long long busy = hz > 0
                    ? (unsigned long long)(hz * WEDGE_PERIOD_S * WEDGE_TREND_CPU / 100) : 1u;
                long long log = runner_log_size();
                int idle_ms = runtime.last_frame_ms
                    ? (int)(now_ms() - runtime.last_frame_ms) : 0;
                long long wall_ms = (long long)(wedge_now - wedge_at) * 1000;
                long long gt = runner_guest_ms();
                long long gt_delta = -1;
                if (gt >= 0 && wedge_gt >= 0) {
                    gt_delta = gt - wedge_gt;
                    if (gt_delta < 0) gt_delta = 0;   /* a reset is not progress */
                }
                wedge_gt = gt;
                wedge_at = wedge_now;
                wedge_cpu = cpu;
                if (log >= 0 && log != wedge_log) {   /* the runner is still talking */
                    wedge_log = log;
                    wedge_log_moved = wedge_now;
                }
                int log_stale = wedge_now - wedge_log_moved >= WEDGE_STATUS_STALE_S;
                int clock_stalled = gt_delta >= 0 &&
                    wedge_clock_stalled(gt_delta, wall_ms);
                /* A held or dark player expects no redraw: its lock screen or
                 * screensaver must not be mistaken for a wedged UI. */
                int awake = !hal.held && !hal.dark && !guest_screen_off();
                if (awake && delta >= busy && idle_ms >= WEDGE_IDLE_S * 1000 &&
                    (log_stale || clock_stalled))
                    wedge_hits++;
                else
                    wedge_hits = 0;
                /* A guest that took a key and then drew nothing is deaf even
                 * when its clock and its log look healthy (2026-12-14 20:07).
                 * It does not hold a whole core, so the busy rule above cannot
                 * see it. Three samples after WEDGE_INPUT_SILENT_S is about
                 * 26 s of silence; a live screen redraws on the next press. */
                int usb_disk_ready = access("/run/podium/guest-usb-disk", F_OK) == 0;
                /* The Connected screen ignores keys for the whole USB session,
                 * which can sit idle for minutes before or during a sync. The
                 * bridge's disk flag (or a live transfer) stands the deaf rule
                 * down so a key can never restart the guest and drop the host's
                 * mount. Once USB ends a silent key is still caught. */
                int usb_grace = usb_disk_ready || usb_bridge_active(wedge_now);
                int deaf = awake && idle_ms >= WEDGE_IDLE_S * 1000 &&
                    wedge_input_ignored(runtime.last_input_ms, runtime.last_frame_ms,
                                        now_ms(), wedge_silent_s() * 1000, usb_grace);
                if (deaf)
                    wedge_deaf_hits++;
                else
                    wedge_deaf_hits = 0;
                if (wedge_hits >= WEDGE_SAMPLES || wedge_deaf_hits >= WEDGE_SAMPLES) {
                    if (wedge_window == 0 || wedge_now - wedge_window > 600) {
                        wedge_window = wedge_now;
                        wedge_restarts = 0;
                    }
                    wedge_hits = 0;
                    wedge_deaf_hits = 0;
                    wedge_restarts++;
                    logline("runner: no frame for %d ms while its CPU was busy "
                            "(%llu ticks, guest time +%lld ms in %lld ms, "
                            "a key %lld ms ago drew nothing); restarting "
                            "the guest (restart %d in 10 min)",
                            idle_ms, delta, gt_delta, wall_ms,
                            deaf ? (long long)(now_ms() - runtime.last_input_ms) : -1LL,
                            wedge_restarts);
                    if (rename("/data/podium/run/runner.log",
                               "/data/podium/run/runner-wedge.log") == 0)
                        logline("runner: its log is kept as /data/podium/run/runner-wedge.log");
                    /* Four warm restarts share the snapshot the guest
                     * froze in, so the same stall comes straight back (the
                     * 20:07 case: the panel stayed dark until a person
                     * rebooted the player). Discard the snapshot once and
                     * let it boot from reset; only a stall after that cold
                     * boot is worth stopping the guest for. */
                    int cold = 0;
                    if (wedge_needs_cold_boot(wedge_restarts, wedge_cold_tried)) {
                        wedge_cold_tried = 1;
                        cold = 1;
                        wedge_restarts = 0;
                        wedge_window = 0;
                        setenv("PODIUM_COLD_BOOT", "1", 1);
                        logline("runner: warm restarts did not clear the stall; "
                                "booting from reset without the snapshot");
                    }
                    if (wedge_restarts > 3) {
                        runner_stop(&runtime);
                        guest_running = 0;
                        char wedge_heading[64];
                        snprintf(wedge_heading, sizeof(wedge_heading), "%s kept stalling", g_os_name);
                        splash_render(&panel, wedge_heading,
                                      "See runner-wedge.log; the iPod was stopped",
                                      QUICK_MENU_HINT, -1);
                    } else {
                        /* Warm restart: the snapshots hold the guest's RAM,
                         * so its unsaved settings survive the recovery. */
                        runner_stop(&runtime);
                        runtime.frame_seen = 0;
                        runtime.visible_seen = 0;
                        runtime.visible_frames = 0;
                        runtime.first_frame_at = 0;
                        runtime.last_frame_ms = 0;
                        runtime.last_input_ms = 0;
                        runtime.blank_logged = 0;
                        snprintf(boot_heading, sizeof(boot_heading), "Restarting %s", g_os_name);
                        splash_render(&panel, boot_heading, "Its screen stopped answering",
                                      QUICK_MENU_HINT, 0);
                        if (runner_start(&runtime) == 0) {
                            guest_running = 1;
                            guest_started = time(NULL);
                        } else {
                            stop_requested = 1;
                        }
                        /* The child read the flag at exec; every later start
                         * keeps its snapshot. */
                        if (cold)
                            unsetenv("PODIUM_COLD_BOOT");
                    }
                    continue;
                }
            }
        }

        /* A guest that is not spinning can still heat the board: building a
         * tag database reads the whole library in one go and holds the CPU at
         * full clock for minutes. The platform caps its own clock at 80 C;
         * the front end stops the guest below that, so the owner never meets
         * the state where the device throttles to a crawl and feels frozen. */
        if (guest_running && time(NULL) - temp_checked >= 5) {
            static int hot_hits;
            temp_checked = time(NULL);
            int mc = board_temp_mc();
            hot_hits = mc >= THERMAL_LIMIT_MC ? hot_hits + 1 : 0;
            if (hot_hits >= THERMAL_SAMPLES) {
                char line[96];
                logline("thermal: %d mC for %d samples; stopping the guest", mc, hot_hits);
                runner_stop(&runtime);
                guest_running = 0;
                hot_hits = 0;
                snprintf(line, sizeof line, "The %s was getting too hot", model_name());
                splash_render(&panel, "iPod stopped", line,
                              "Restart it when the player has cooled", -1);
            }
        }

        /* The card can be pulled out of a running player. The guest reads its
         * drive through the same partition, so its next write would fail with
         * a disk error it cannot explain - and its library, settings and
         * database are all mid-flight on a card that is now gone. Stop it the
         * polite way and say what happened, naming the model, so the card goes
         * back in before anything else is touched. */
        if (guest_running && g_guest_drive[0] && time(NULL) - drive_checked >= 2) {
            drive_checked = time(NULL);
            if (!drive_alive(g_guest_drive)) {
                char line[96];
                logline("storage: the vPod drive disappeared; stopping the guest");
                runner_stop(&runtime);
                guest_running = 0;
                unlink(VPOD_DRIVE_FILE);
                unlink(VPOD_DRIVE_IN_USE);
                unlink(VPOD_DRIVE_MAC);
                unlink(VPOD_DRIVE_BOOT);
                snprintf(line, sizeof line, "The %s keeps its library on it", model_name());
                splash_render(&panel, "microSD card removed", line,
                              "Put it back in, then restart", -1);
            }
        }

        if (runtime.fifo_fd >= 0 && fifo_replaced(&runtime)) {
            close(runtime.fifo_fd);
            runtime.fifo_fd = -1;
        }
        if (runtime.fifo_fd < 0)
            fifo_open(&runtime);

        for (int i = 0; i < inputs.count; i++) {
            pfds[nfds].fd = inputs.fd[i];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (test_fd >= 0) {
            test_idx = (int)nfds;
            pfds[nfds].fd = test_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (runtime.fifo_fd >= 0) {
            fifo_idx = (int)nfds;
            pfds[nfds].fd = runtime.fifo_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        /* Single unified poll ensures hardware wheel/button events wake us at
         * zero latency instead of waiting up to 50 ms behind frame intervals.
         * With the pad source live, wake every millisecond so its 4 ms frame
         * is read without an extra poll timeout of delay; a sleeping pad is
         * only probed every WHEEL_PAD_SLEEP_PROBE_MS, so 5 ms is enough. */
        ready = poll(pfds, nfds, wheel_pad_on && wheel_pad_live ? 1 : 5);

        if (ready > 0) {
            for (int i = 0; i < inputs.count; i++) {
                if (pfds[i].revents & POLLIN)
                    inputs_read_fd(inputs.fd[i], &runtime);
            }
            if (test_idx >= 0 && (pfds[test_idx].revents & POLLIN))
                test_keys_poll(&runtime);
            if (fifo_idx >= 0) {
                if (pfds[fifo_idx].revents & POLLIN) {
                    if (fifo_message(&panel, surface, &runtime) < 0) {
                        close(runtime.fifo_fd);
                        runtime.fifo_fd = -1;
                    }
                    /* Immediately drain any keys that arrived during frame draw. */
                    inputs_poll(&inputs, &runtime, 0);
                } else if (pfds[fifo_idx].revents & (POLLHUP | POLLERR)) {
                    close(runtime.fifo_fd);
                    runtime.fifo_fd = -1;
                }
            }
        } else {
            inputs_poll(&inputs, &runtime, 0);
        }

        test_keys_poll(&runtime);
        wheel_pad_poll(&runtime);
        radio_poll(&runtime, &panel, surface);
        if (game.requested && radio.pid <= 0) {
            game.requested = 0;
            if (runtime.started && guest_running && iridium_overlay_allowed(hal.held)) {
                logline("games: install requested by the guest");
                backlight_write(32);
                splash_render_ex(&panel, "Installing game", "Stopping the player",
                                 "Do not turn off the player", 0, "Please wait");
                runner_stop(&runtime);
                guest_running = 0;
                char install_err[160] = "";
                int installed = run_game_installer(&panel, install_err,
                                                   sizeof install_err);
                if (installed) {
                    logline("games: install finished; restarting the guest");
                    splash_render_ex(&panel, "Installing game", "Installed",
                                     "The player restarts when done", 100, "Done");
                    usleep(600000);
                } else {
                    logline("games: install failed: %s",
                            install_err[0] ? install_err : "unknown error");
                    splash_render_ex(&panel, "Game install failed",
                                     install_err[0] ? install_err : "Check Wi-Fi and try again",
                                     "Restarting the player", -1, NULL);
                    for (int w = 0; w < 30 && !stop_requested; w++)
                        usleep(100000);
                }
                if (!stop_requested) {
                    runtime.frame_seen = 0;
                    runtime.visible_seen = 0;
                    runtime.visible_frames = 0;
                    runtime.first_frame_at = 0;
                    runtime.last_frame_ms = 0;
                    runtime.last_input_ms = 0;
                    runtime.blank_logged = 0;
                    clear_runner_snapshots(runtime.tmp);
                    progress = 0;
                    progress_dir = 1;
                    last_percent = -1;
                    last_state = 0;
                    snprintf(boot_heading, sizeof(boot_heading), "Restarting %s", g_os_name);
                    splash_render(&panel, boot_heading, g_os_detail,
                                  QUICK_MENU_HINT, 0);
                    if (runner_start(&runtime) == 0) {
                        guest_running = 1;
                        guest_started = time(NULL);
                    } else {
                        stop_requested = 1;
                    }
                }
            }
        }
        if (runtime.started)
            audio_route_apply(&runtime, 0);
        if (restart_requested) {
            restart_requested = 0;
            if (radio.pid > 0) {             /* the Quick Menu asked for this */
                kill(radio.pid, SIGTERM);
                waitpid(radio.pid, NULL, 0);
                radio.pid = 0;
                wheel_pad_start();
            }
            if (runtime.started) {
                logline("runner: restart requested from the Quick Menu");
                backlight_write(32);
                snprintf(boot_heading, sizeof(boot_heading), "Restarting %s", g_os_name);
                splash_render(&panel, boot_heading, g_os_detail,
                              QUICK_MENU_HINT, 0);
                runner_stop(&runtime);
                runtime.frame_seen = 0;
                runtime.visible_seen = 0;
                runtime.visible_frames = 0;
                runtime.first_frame_at = 0;
                runtime.last_frame_ms = 0;
                runtime.last_input_ms = 0;
                runtime.blank_logged = 0;
                progress = 0;
                progress_dir = 1;
                last_percent = -1;
                last_state = 0;
                if (runner_start(&runtime) == 0) {
                    guest_running = 1;
                    guest_started = time(NULL);
                } else {
                    stop_requested = 1;
                }
            }
        }
        hal_poll(&runtime);
        {
            static long long state_next_ms;
            if (now_ms() >= state_next_ms) {
                state_next_ms = now_ms() + 500;
                int file_upscale = upscale_read_setting();
                if (file_upscale != g_guest_upscale)
                    upscale_apply(file_upscale, 0);
                int file_enhance = enhance_read_setting();
                if (file_enhance != g_guest_enhance)
                    enhance_apply(file_enhance, 0);
                panel_state_write(&panel, &runtime);
            }
        }
        battery_poll(&runtime, &last_percent, &last_state, &battery_next);
        keep_awake_poll(&runtime, last_state, &keep_awake_next);

        /* Without a guest frame, keep the status screen alive. A progress bar
         * that creeps forward tells the user the process is running during a
         * long interpreter boot; it is not a measured percentage. */
        if (guest_running && !runtime.visible_seen && !runtime.keep_last_frame) {
            time_t now = time(NULL);
            if (now != last_progress_s) {
                last_progress_s = now;
                if (progress < BOOT_PROGRESS_CREEP_TO) {
                    progress++;
                } else {
                    /* Indeterminate: the bar keeps moving so a slow boot is
                     * visibly alive, and it is not read as a measured 90%. */
                    progress += progress_dir;
                    if (progress >= BOOT_PROGRESS_MAX)
                        progress_dir = -1;
                    else if (progress <= BOOT_PROGRESS_MIN)
                        progress_dir = 1;
                }
                const char *hint = time(NULL) - guest_started >= BOOT_HINT_S
                    ? "No frame yet; Menu + Select: Quick Menu"
                    : QUICK_MENU_HINT;
                splash_render(&panel, boot_heading, g_os_detail, hint, progress);
            }
        }

        int status = 0;
        if (runtime.started && waitpid(runtime.pid, &status, WNOHANG) == runtime.pid) {
            runtime.started = 0;
            audio_sink_reap(&runtime);
            activity_lease_release();
            guest_running = 0;
            if (runtime.in_fd >= 0) {
                close(runtime.in_fd);
                runtime.in_fd = -1;
            }
            if (runtime.fifo_fd >= 0) {
                close(runtime.fifo_fd);
                runtime.fifo_fd = -1;
            }
            if (WIFEXITED(status) && WEXITSTATUS(status) == 75) {
                logline("runner: guest requested reboot; restarting");
                clear_runner_snapshots(runtime.tmp);
                runtime.frame_seen = 0;
                runtime.visible_seen = 0;
                runtime.visible_frames = 0;
                runtime.first_frame_at = 0;
                runtime.blank_logged = 0;
                progress = 0;
                progress_dir = 1;
                last_percent = -1;
                last_state = 0;
                snprintf(boot_heading, sizeof(boot_heading), "Restarting %s", g_os_name);
                splash_render(&panel, boot_heading, g_os_detail,
                              QUICK_MENU_HINT, 0);
                if (runner_start(&runtime) == 0) {
                    guest_running = 1;
                    guest_started = time(NULL);
                } else {
                    stop_requested = 1;
                }
                continue;
            }
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                logline("runner: guest powered off cleanly; returning to selector");
                stop_requested = 1;
                continue;
            }
            logline("runner: exited (status 0x%x); returning to selector", status);
            if (!runtime.frame_seen) {
                char stop_heading[64];
                backlight_write(32);
                snprintf(stop_heading, sizeof(stop_heading), "%s stopped", g_os_name);
                splash_render(&panel, stop_heading, "Check the emulator log",
                              QUICK_MENU_HINT, -1);
            }
            /* A guest that died before its first frame is a failed start, not
             * a reason to take the panel down. Stopping here left the player
             * dark at 20:07Z: the conduit exits when its emulator does, so a
             * boot-timeout kill ended the whole stack. Keep the error screen
             * up; Menu + Select opens the Quick Menu, whose Shut down iPod
             * returns to the selector, and a real wedge is handled by the
             * clock and input guards above. */
            if (!no_runner && runtime.frame_seen) {
                /* The guest owns the panel, including its own lock and idle
                 * screens. An unexpected exit must not replace that with the
                 * Iridium selector: keep the last frame and restart the guest
                 * in place. Reset the previous guest's frame and wedge state so
                 * the new one is judged on its own frames. A clean power-off
                 * and the Quick Menu's Shut down iPod still return to the
                 * selector. */
                logline("runner: guest exited; keeping the panel and restarting in place");
                runtime.keep_last_frame = 1;
                runtime.frame_seen = 0;
                runtime.visible_seen = 0;
                runtime.visible_frames = 0;
                runtime.first_frame_at = 0;
                runtime.last_frame_ms = 0;
                runtime.last_input_ms = 0;
                runtime.blank_logged = 0;
                if (runner_start(&runtime) == 0) {
                    guest_running = 1;
                    guest_started = time(NULL);
                    continue;
                }
                stop_requested = 1;
            }
        }
        if (!runtime.started && no_runner)
            continue;
    }

    presenter_stop();
    capture_frame(&panel, capture);
    iwp_close(&wheel_pad);
    wheel_pad_on = 0;
    runner_write(&runtime, "mcbpf&", 6);
    runner_stop(&runtime);
    inputs_close(&inputs);
    backlight_write(32);
    if (panel.fd >= 0)
        ioctl(panel.fd, FBIOBLANK, FB_BLANK_UNBLANK);
    panel_close(&panel);
    free(surface);
    if (access("/usr/bin/iridium-vpod", X_OK) == 0)
        system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");
    logline("podium-emulator: stopped");
    return 0;
}
