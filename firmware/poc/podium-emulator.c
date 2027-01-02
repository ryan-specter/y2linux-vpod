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
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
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
#include <strings.h>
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
#include "iridium-sky.h"
#include "iridium-net.h"
#include "iridium-brightness.h"
#include "iridium-power.h"
#include "iridium-click.h"
#include "iridium-inputs.h"
#include "iridium-wheel-pad.h"
#include "keep_awake.h"
#include "iridium-gpu.h"
#include "iridium-osos.h"
#include "iridium-scaler.h"
#include "iridium-overlay.h"
#include "iridium-theme.h"
#include "podium-config.h"
#include "podium-ui-font.h"
#include "snapshot_guard.h"
#include "wedge_guard.h"
#include "../runner/vpod-store.h"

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
/* The Rockbox view (podium-drive rockbox-view): the drive with block 0 a table
 * counting 4 KiB blocks, for a Classic Rockbox guest. */
#define ROCKBOX_VIEW_IMAGE   "/data/podium/rockbox-view/rockbox-view.img"
#define ROCKBOX_VIEW_SIZE    "/data/podium/rockbox-view/rockbox-view.size"
#define ROCKBOX_VIEW_EXTENTS "/data/podium/rockbox-view/rockbox.extents"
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
enum guest_mode { MODE_IPOD, MODE_ROCKBOX };
static enum guest_mode g_mode = MODE_IPOD;
static int g_classic = 0;
/* Classic mode "classic" runs Apple's unmodified 2.0.5 image; "reprise" runs
 * the RepriseOS body. Both use the Classic S5L8702 machine. */
static int g_classic_retail = 0;
/* The Rockbox build: its image and snapshot directory. The stock build uses
 * ROCKBOX_IMAGE and ROCKBOX_TMP; a build <id> uses /data/podium/rb/<id>/
 * rockbox.bin, its own snapshot directory, and its .rockbox template in
 * /data/podium/rb/<id>/. Every build runs on the single visible /.rockbox
 * folder; ROCKBOX_BUILD names the selected build to iridium-rbensure, which
 * installs its template there before the runner starts. */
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
static void logline(const char *fmt, ...);   /* the front end's log (defined below) */
static void guest_nice(int value);           /* scheduling weight (defined below) */
#define FRONT_NICE (-5)                      /* front end, and the sinks it forks */

/* Read the selected guest from PODIUM_MODE or MODE_FILE ("rockbox" selects
 * Rockbox; anything else, or nothing, the iPod software) and resolve the
 * name the screens call it by. */
static void mode_read(void)
{
    char text[64] = {0};
    const char *env = getenv("PODIUM_MODE");

    /* Selected build is published to iridium-rbensure; every build runs on
     * the one visible .rockbox folder and never maps another folder name. */
    unsetenv("ROCKBOX_ROOT");
    unsetenv("ROCKBOX_BUILD");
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
            return;
        }
        /* A plain "ipod" selection is the Classic guest whenever its image is
         * installed: the project targets the 6G/7G software, and falling
         * through here would start the Video OS image instead. A Video-only
         * install keeps the older behaviour because the access() fails. */
        if (access(CLASSIC_REPRISE, R_OK) == 0) {
            g_classic = 1;
            snprintf(g_os_name, sizeof(g_os_name), "iPod");
            return;
        }
        if (access(CLASSIC_OSOS, R_OK) == 0) {
            g_classic = 1;
            g_classic_retail = 1;
            snprintf(g_os_name, sizeof(g_os_name), "iPod Classic");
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
        return;
    }
    snprintf(g_os_name, sizeof(g_os_name), "Rockbox");
    if (text[7] == ':' && text[8]) {
        const char *id = text + 8;
        char image[128], label_path[160], mach_path[160], lbuf[96] = {0};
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
        setenv("ROCKBOX_BUILD", id, 1);     /* inherited by iridium-rbensure */

        snprintf(g_os_name, sizeof(g_os_name), "%s", id);
        snprintf(label_path, sizeof(label_path), "/data/podium/rb/%s/label", id);
        int lfd = open(label_path, O_RDONLY | O_CLOEXEC);
        if (lfd >= 0) {
            ssize_t got = read(lfd, lbuf, sizeof(lbuf) - 1);
            close(lfd);
            if (got > 0) {
                lbuf[got] = 0;
                lbuf[strcspn(lbuf, "\r\n")] = 0;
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

/* The folder-drive root: a protected vPod store inside the card's own file
 * system, presented to the guest as a FAT32 volume built from it (vdisk.c),
 * so the card needs no vPod partition and existing files stay in place.
 * Only <card>/.vpod-store is writable; media elsewhere on the card is read
 * only. Usable only when the card is a writable mount point of its own file
 * system (not a plain folder on the rootfs). PODIUM_CARD overrides /media/sd.
 * Off unless PODIUM_FOLDER_DRIVE=1 (or on, yes, true): a normal card mounts
 * its small shared partition at /media/sd beside the vPod drive, and taking
 * that folder would hide the owner's library and skip the drive preparation
 * and the USB export guard. An explicit disk image or folder disk keeps the
 * old path. Returns 1 with the root in out, otherwise 0. */
static int card_folder_drive(char *out, size_t size)
{
    const char *on = getenv("PODIUM_FOLDER_DRIVE");
    const char *card;
    struct stat st, parent;
    struct statvfs vfs;
    char parent_path[PATH_MAX];

    /* shortcut: opt-in only, reconsider the default once the folder drive
     * has passed real iTunes and Finder sync tests on a player. */
    if (!on || (strcmp(on, "1") && strcasecmp(on, "on") &&
                strcasecmp(on, "yes") && strcasecmp(on, "true")))
        return 0;
    if (getenv("PODIUM_DISK_IMAGE") || getenv("PODIUM_DISK"))
        return 0;
    card = getenv("PODIUM_CARD");
    if (!card || !*card)
        card = "/media/sd";
    if (strlen(card) >= size || stat(card, &st) != 0 || !S_ISDIR(st.st_mode))
        return 0;
    if (access(card, R_OK | W_OK | X_OK) != 0)
        return 0;
    if (statvfs(card, &vfs) != 0 || (vfs.f_flag & ST_RDONLY))
        return 0;
    if (snprintf(parent_path, sizeof(parent_path), "%s/..", card) >=
            (int)sizeof(parent_path) ||
        stat(parent_path, &parent) != 0 || st.st_dev == parent.st_dev)
        return 0;                       /* not a mount point of its own volume */
    /* Never hand the card root to VDISK: only the marked store can receive
     * guest writes and deletes. Existing files and the card's root stay. */
    if (store_claim(card, out, size) != 0)
        return 0;
    return 1;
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
    int unanswered;          /* Menu and centre presses since the last frame */
    long long last_input_ms; /* monotonic time of the last key sent to the guest;
                              * the wedge guard compares it with last_frame_ms to
                              * find a guest whose UI stopped answering (0 = none) */
    int blank_logged;        /* the suppression line is written once */
    pid_t audio_pid;        /* the ALSA sink process, or 0 when there is none */
    int audio_read_fd;      /* the read end of the guest's PCM pipe, kept for re-routing */
    char audio_device[160]; /* the ALSA PCM the sink plays to now */
    uint32_t audio_rate_playing; /* rate the running sink was opened with */
    char fifo_path[256];
    char tmp[256];
};

/* Set by SIGTERM/SIGINT; the main loop checks it at safe points. */
static volatile sig_atomic_t stop_requested;
static int retry_requested;             /* the centre button on a message page */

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
#define POWER_QUICK_MENU_SETTING "/data/iridium/power-quick-menu"
#define POWER_QUICK_MENU_HOLD_MS 500
#define GUEST_UNLOCK_PATH "/run/podium/guest-unlock"

static long long now_ms(void);

/* Opt-out toggle for Hold Power (1.5 s) opening the Quick Menu instead of
 * Menu + Select. Absent file means on. Cached for 500 ms so the input loop
 * stays fast. */
static int power_quick_menu_enabled(void)
{
    static long long checked = -1;
    static int cached = 1;
    long long now = now_ms();
    if (checked >= 0 && now >= checked && now - checked < 500)
        return cached;
    FILE *f = fopen(POWER_QUICK_MENU_SETTING, "r");
    cached = 1;
    if (f) {
        char b[16] = { 0 };
        size_t n = fread(b, 1, sizeof(b) - 1, f);
        fclose(f);
        if (n > 0 && (b[0] == '0' || (b[0] == 'o' && b[1] == 'f')))
            cached = 0;
    }
    checked = now;
    return cached;
}

static struct {
    int down;
    int acted;
    long long since_ms;
} power_hold;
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
            g_guest_enhance ? "Catmull-Rom, 0.3 definition, contrast and black level"
                            : "plain bilinear");
}


/* The scaler lives in iridium-scaler.h so the guest frames and every Iridium
 * screen use one presentation path (same scaler, sharpening, contrast and
 * upscale toggle). These wrappers keep the emulator's panel surface API. */
#ifdef __ARM_NEON
static __attribute__((noinline)) void fast_scale_frame(struct panel *panel, struct surface *surface)
{
    struct ir_scale_out o = { panel->pixels, panel->width, panel->height, panel->stride };
    ir_fast_scale_frame(&o, surface);
}
#endif
static void scale_frame(struct panel *panel, struct surface *surface)
{
    struct ir_scale_out o = { panel->pixels, panel->width, panel->height, panel->stride };
    ir_scale_frame(&o, surface, g_guest_enhance);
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
    /* mediatekdrmfb exposes one 480x360 scanout buffer (yres_virtual ==
     * yres), so FBIOPAN_DISPLAY cannot show a second buffer. The CPU scaler
     * writes straight to the mapping as before: the r14 shadow buffer with a
     * blocking FBIO_WAITFORVSYNC on every present added up to a panel frame of
     * wait plus a 691 KB copy per frame and starved the guest (audio stutter
     * and frozen input on the Y2). */
    logline("panel: %dx%d stride %d bpp 32", panel->width, panel->height,
            panel->stride);
    return 0;
}

/* Ask fbdev to present the mapped pixels. Never blocks on vertical blanking:
 * the r14 shadow copy waited in FBIO_WAITFORVSYNC and copied 691 KB on every
 * present, which stalled the presenter and starved the guest on the Y2. */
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
    struct ir_scale_out o = { panel->pixels, panel->width, panel->height, panel->stride };
    ir_present_native_240p(&o, surface->source);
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

/* Sampled frame fingerprint for /run/podium/panel-state (16-word stride cuts
 * work 16x vs scanning all 153 KB every frame). */
static unsigned int frame_hash565(const uint16_t *rgb)
{
    unsigned int h = 2166136261u;
    const uint8_t *pb = (const uint8_t *)rgb;
    size_t n = (size_t)SOURCE_WIDTH * SOURCE_HEIGHT * 2u;
    for (size_t i = 0; i + 4 <= n; i += 64) {
        uint32_t w;
        memcpy(&w, pb + i, 4);
        h = (h ^ w) * 16777619u;
    }
    return h;
}

static long long g_frame_hash_ms;
static long long g_presented_hash_ms;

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
    long long pnow = now_ms();
    g_last_presented_ms = pnow;
    if (pnow - g_presented_hash_ms >= 250) {
        g_presented_hash_ms = pnow;
        g_presented_frame_hash = frame_hash565(rgb);
    }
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

/* The newest picture the iPod drew while its light was off. An iPod's screen can
 * be read without its light, so the lock screen's clock is drawn just then, and
 * it has to be there when the light comes back. */
static struct {
    uint16_t *rgb;
    struct panel *panel;
    struct surface *surface;
    int waits;
} dark_frame;

/* Put the picture drawn in the dark on the panel. backlight_write() calls this
 * before it switches the light on. */
static void dark_frame_show(void)
{
    if (!dark_frame.waits)
        return;
    dark_frame.waits = 0;
    presenter_quiesce();
    expand_565_to_xrgb(dark_frame.surface->source, dark_frame.rgb, SOURCE_WIDTH * SOURCE_HEIGHT);
    panel_present_guest(dark_frame.panel, dark_frame.surface, dark_frame.rgb);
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

/* ---- Native 320x240 Iridium UI splash renderer ---- */

#define UI_W       320
#define UI_H       240
#define UI_TITLE_H 20
#define UI_PAD     12
#define UI_FOOT_H  24

/* Every Iridium screen (including boot splash and status pages) is drawn in
 * this 320x240 buffer and then presented through iridium-scaler.h, exactly
 * like a guest frame (same scaler, sharpening, contrast and upscale toggle). */
static struct surface ui_surface;
#define ui_back (ui_surface.source)
/* The package's own splash, as the builder wrote it: 480x360 little-endian
 * BGRA, the panel's byte order. Kept file-scope because it is read once and
 * is too large for the stack. */
static unsigned char ui_splash[480 * 360 * 4];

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
            drawn = 1;
        } else if (got) {
            logline("splash: /data/podium/splash.fb is not 480x360 BGRA; "
                    "keeping the Iridium background");
        }
    }
    /* The package artwork contract is 480x360 BGRA; bring it onto the 320x240
     * screen so one presentation path scales every Iridium screen. */
    for (int y = 0; drawn && y < UI_H; y++)
        for (int x = 0; x < UI_W; x++) {
            const unsigned char *p = ui_splash + ((size_t)(y * 3 / 2) * 480 + x * 3 / 2) * 4;
            ui_back[(size_t)y * UI_W + x] = (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
        }
    return drawn;
}

/* Present the 320x240 Iridium screen through the guest's own presenter path:
 * panel_present_surface() honours the same upscale toggle, enhance setting,
 * Catmull-Rom/0.3 sharpening and contrast as guest frames. */
static void panel_present_ui(struct panel *panel)
{
    dark_frame.waits = 0;               /* this page has the screen now */
    ir_prepare_surface(&ui_surface);
    panel_present_surface(panel, &ui_surface);
}

/* The last screen that was not the iPod's, so closing the Quick Menu over it
 * paints it again: a message (its symbol and text), or, when symbol is -1,
 * the boot screen with text under the logo. */
static struct { int valid, symbol; char text[240]; } last_screen;

/* Whether a vPod drive answered when the message on the screen was drawn. */
static int message_had_card;

/* The screen while a guest starts: a package's own artwork behind the loading
 * throbber, or the regular Apple logo with the throbber. No startup caption is
 * drawn; text is reserved for messages and errors. */
static unsigned splash_spin;
static long long splash_spin_at;

static void splash_paint(struct panel *panel, unsigned spin)
{
    presenter_quiesce();
    if (splash_backdrop())
        ir_boot_throbber(ui_back, (int)spin);
    else
        ir_boot_screen_loading_brand(ui_back, 1, (int)spin);
    panel_present_ui(panel);
}

static void splash_render(struct panel *panel, const char *heading)
{
    last_screen.valid = 1;
    last_screen.symbol = -1;
    snprintf(last_screen.text, sizeof last_screen.text, "%s", heading);
    splash_spin = 0;
    splash_spin_at = now_ms();
    splash_paint(panel, splash_spin);
}

/* Turn the loading throbber while a guest starts and has not presented its
 * first frame yet. Called from the guest-start wait in the main loop. */
static void splash_tick(struct panel *panel, struct runtime *runtime, int guest_running)
{
    if (!guest_running || runtime->frame_seen || !runtime->started)
        return;
    long long now = now_ms();
    if (now - splash_spin_at < 110)
        return;
    splash_spin = (splash_spin + 1) % IR_BOOT_SPIN_FRAMES;
    splash_spin_at = now;
    splash_paint(panel, splash_spin);
}

/* The lit choice of the message on the screen, and whether it moved. */
static int message_sel, message_moved;

/* A message while no iPod runs, as the iPod's own question: text is what
 * happened and, after an empty line, what to do about it. handle_event() moves
 * between the two choices and acts on them. */
static void message_render(struct panel *panel, int symbol, const char *text)
{
    static const struct ui_hint choice[] = {{UG_OK, "Try Again"}, {UG_BACK, "Iridium"}};
    struct ir_canvas c = { ui_back, UI_W, UI_H };
    presenter_quiesce();
    last_screen.valid = 1;
    last_screen.symbol = symbol;
    if (text != last_screen.text) {
        snprintf(last_screen.text, sizeof last_screen.text, "%s", text);
        message_sel = 0;
    }
    ir_dialog(&c, g_mode == MODE_ROCKBOX ? g_os_name : "iPod", text, choice, 2, message_sel);
    panel_present_ui(panel);
}

/* The same page with its text put together here. */
static __attribute__((format(printf, 3, 4)))
void message_show(struct panel *panel, int symbol, const char *fmt, ...)
{
    char text[sizeof last_screen.text];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    message_render(panel, symbol, text);
}

/* Why the iPod was not started, for that page. Whatever refuses a start says
 * so here and returns this function's -1. */
static struct { int symbol; char text[sizeof last_screen.text]; } start_problem;

static __attribute__((format(printf, 2, 3)))
int start_refuse(int symbol, const char *fmt, ...)
{
    va_list ap;
    start_problem.symbol = symbol;
    va_start(ap, fmt);
    vsnprintf(start_problem.text, sizeof start_problem.text, fmt, ap);
    va_end(ap);
    logline("runner: not started: %.*s", (int)strcspn(start_problem.text, "\n"), start_problem.text);
    return -1;
}

/* The card can't run the iPod as it is. Iridium deals with that: it asks for a
 * card, repairs it, sets a new one up, and starts this iPod again
 * (podium-conduit.c, onboarding_run). A page here could only say so. */
#define SETUP_REQUEST "/run/podium/setup-request"
static int start_setup(const char *why)
{
    FILE *f = fopen(SETUP_REQUEST, "we");
    logline("storage: %s; Iridium's set-up takes over", why);
    if (f) {
        fputs("card\n", f);
        fclose(f);
    }
    stop_requested = 1;
    return -1;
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
#define FRAMEOUT_EVENT_CLICK 1       /* the guest pulsed its piezo */
#define FRAMEOUT_EVENT_VOLUME 2      /* value: left | right << 16, attenuation in cB */
#define FRAMEOUT_EVENT_BACKLIGHT 3   /* value: 0 = dark, 1-32 = brightness */
#define FRAMEOUT_EVENT_RADIO 4       /* value: the radio menu page (0 top, 1 Bluetooth, 2 Wi-Fi, 3 Wi-Fi setup, 4 Audio Output, 5 YouTube Music) */
#define FRAMEOUT_EVENT_AUDIO_RATE 5  /* value: I2S sample rate in Hz */
#define FRAMEOUT_EVENT_GAME 6        /* value: 0; the guest asked Iridium to install the requested games */
#define FRAMEOUT_EVENT_PLAYSTATE 10  /* value: 1 the guest's audio is playing, 0 paused or stopped */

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
#define RADIO_CTL  "/usr/bin/podium-radio-ctl"
static struct {
    pid_t pid;              /* the open menu, or 0 */
    int requested;          /* the page asked for + 1, or 0 */
    int by_power_hold;      /* opened via 0.5 s Power hold (allowed while locked) */
    struct iridium_overlay_chord chord;
} radio;

/* The Game Installer extension asks the front end to stop the guest, run
 * iridium-install --apply, then start the guest again. */
static struct {
    int requested;
    int asked_wifi;     /* the Wi-Fi page was opened for this request */
} game;

/* A guest brightness change must stay this long before it is saved as the
 * owner's brightness setting. Covers a wake's fade-in steps and a slider drag. */
#define BL_SETTLE_MS 700
/* A fresh guest can fade its own boot screen in steps. Nothing counts as the
 * boot baseline or a user change until the guest has been lit this long. */
#define BL_SESSION_BOOT_MS 5000
/* A slider move reaches the guest as wheel rows; only a brightness event this
 * soon after a person's key or wheel row is a setting change. The guest's idle
 * timeout is at least 2 s after the last key, so a dim arrives outside it. */
#define BL_INPUT_MS 1500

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
    int bl_cand_owner;       /* the candidate followed the owner's own input */
    long long bl_cand_ms;    /* when the candidate arrived */
    int bl_session;          /* the boot level of this session has been recorded */
    int bl_user_set;         /* the guest's slider was changed this session */
    unsigned last_level;     /* last nonzero guest level, for a host wake */
    long long guest_lit_at_ms; /* when the guest last turned its light on */
    long long guest_timeout_ms; /* learned guest backlight timeout, 0 if unknown */
    int wake_pending;        /* a host wake waits for hal_poll to write it */
    int playing;             /* the guest's audio is playing (FRAMEOUT_EVENT_PLAYSTATE) */
    int idle_lit;            /* guest light off while playing: panel holds the idle floor */
} hal = { 0, 0, 0, 32, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0, 0, 0, 0 };

/* A locked wake press was not sent to the guest; drop its repeats and release
 * as well so the guest does not see a key-up without a key-down. */
static int swallow_wake_release;
static unsigned swallow_wake_code;
/* Last Power press, for ignoring light-off events that follow a lock or wake
 * press too closely to be the guest's own backlight timeout. */
static long long hal_last_power_ms = -1000000;
/* When a person's key or wheel row last reached the guest (0 = none). The
 * guest's own idle dim follows no input and must not become its brightness. */
static long long hal_input_ms;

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

/* The guest's brightness setting for a host screen, before the guest has
 * spoken again. Never the guest's idle dim: `last_level` keeps the setting
 * across a dim (3), and only rises again on a boot, wake or owner input. */
static unsigned hal_wake_level(void)
{
    unsigned lvl = hal.last_level;
    /* 1..3 without owner input is the idle dim (OSOS dims to 3 before off);
     * it must not override a lower stored setting of 1 or 2. */
    if (hal.guest_level > lvl && (hal.guest_level > 3 || hal.bl_cand_owner))
        lvl = hal.guest_level;
    return lvl > 0 ? lvl : 32u;
}

/* The guest's own backlight timeout for a locked wake, or the default. */
static long long hal_wake_ms(void)
{
    if (ir_pwr_timeout_learnable(hal.guest_timeout_ms))
        return hal.guest_timeout_ms;
    return HOLD_WAKE_MS;
}

/* Write a backlight level (0 = off, 1-32) to the panel. The guest owns the
 * brightness: the host mirrors its level directly, with no host scaling. What the
 * guest drew in the dark is put up first, so no older picture is ever lit. */
static void backlight_write(unsigned level)
{
    static unsigned shown = ~0u;
    if (level > 0)
        dark_frame_show();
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

/* The guest's own idle state after its backlight goes off (Now Playing dimmed,
 * then its idle status/time screen) is drawn for the transflective LCD, which
 * needs no light. The Y2 panel is backlit, so a dark panel hides the guest's
 * own idle frame. While the guest plays, hold its own idle dim (OSOS level 3 of
 * 32) instead of switching the panel off; any input wakes the guest and its own
 * brightness level replaces it. */
#define IDLE_TRANSFLECTIVE_LEVEL 3u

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
    int cset;                    /* raw control by name: cset name=<a> <b> */
};
static struct amixer_cmd amixer_q[AMIXER_Q];
static int amixer_qn;
static pid_t amixer_pid;
static char amixer_inflight[128];
static int amixer_inflight_bt;   /* that command carries a headset level */
static int amixer_inflight_cset; /* the running command is a raw cset */
static int amixer_inflight_pin;  /* ... and it is one of the output pin switches */
/* The Y2 refuses a pin switch while the other pin is active during a stream,
 * and refuses Speaker while the headphone plug is in. Retry a refused pin
 * change a few times; a jack or route change starts a fresh budget. */
static long long route_retry_at_ms;
static int route_retries;
static int route_fallback_pin;    /* 1 speaker, 2 headphones: restore after refused pin */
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
                logline("audio: %s failed", amixer_inflight);
                if (amixer_inflight_pin && route_retries < 40) {
                    /* The codec's pin switch is refused until the other pin is
                     * off, or until the codec has seen the jack leave. A short
                     * retry lets the unplug event win that race. */
                    route_retries++;
                    route_retry_at_ms = now_ms() + 150;
                    hal.route_dirty = 1;
                } else if (amixer_inflight_pin && route_retries == 40) {
                    /* The driver still reports a plug that refuses the
                     * speaker, or the pin never settled. Restore the other pin
                     * once so both outputs are not left off and silent. */
                    route_retries++;
                    logline("audio: output pin switch is still refused; restoring %s",
                            strstr(amixer_inflight, "Speaker Switch on") ?
                            "headphones" : "speaker");
                    route_fallback_pin = strstr(amixer_inflight, "Speaker Switch on") ? 2 : 1;
                    route_retry_at_ms = now_ms() + 50;
                    hal.route_dirty = 1;
                } else if (amixer_inflight_bt && amixer_inflight_opt) {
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
            amixer_inflight_cset = 0;
            amixer_inflight_pin = 0;
            bt_pct_valid = 0;
        }
    }
    if (amixer_pid <= 0 && amixer_qn > 0) {
        struct amixer_cmd cmd = amixer_q[0];
        if (amixer_qn > 1)
            memmove(&amixer_q[0], &amixer_q[1], (size_t)(amixer_qn - 1) * sizeof(amixer_q[0]));
        amixer_qn--;
        amixer_inflight_bt = cmd.bt;
        amixer_inflight_cset = cmd.cset;
        amixer_inflight_pin = cmd.cset &&
            (!strcmp(cmd.a, "Speaker Switch") || !strcmp(cmd.a, "Headphone Switch"));
        amixer_inflight_opt = cmd.bt && cmd.a[0] == '-';
        if (cmd.bt && !amixer_inflight_opt)
            bt_pct = atoi(cmd.b);        /* what this attempt asks for */
        snprintf(amixer_inflight, sizeof(amixer_inflight), "%s %s %s",
                 cmd.bt ? "Bluetooth" : cmd.cset ? "amixer cset" : "amixer sset",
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
            else if (cmd.cset) {
                char sel[80];
                const char *bin = getenv("PODIUM_AMIXER");
                if (!bin || !*bin)
                    bin = AMIXER;
                snprintf(sel, sizeof sel, "name=%s", cmd.a);
                execl(bin, "amixer", "-q", "-c", "0", "cset", sel, cmd.b,
                      (char *)NULL);
            } else {
                const char *bin = getenv("PODIUM_AMIXER");
                if (!bin || !*bin)
                    bin = AMIXER;
                execl(bin, "amixer", "-q", "-c", "0", "sset",
                      cmd.a, cmd.b, cmd.has_c ? cmd.c : NULL, (char *)NULL);
            }
            _exit(127);
        }
        if (pid > 0)
            amixer_pid = pid;
    }
}

/* Queue an amixer command, coalescing duplicate queued controls. bt picks the
 * BlueALSA PCM instead of card 0; cset selects a raw control by name. */
static void amixer_dev(int bt, const char *a, const char *b, const char *c, int cset)
{
    for (int i = 0; i < amixer_qn; i++) {
        if (amixer_q[i].bt == bt && amixer_q[i].cset == cset &&
            strcmp(amixer_q[i].a, a) == 0) {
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
        dst->cset = cset;
    }
    amixer_pump();
}

/* Queue an amixer sset command on card 0. */
static void amixer3(const char *a, const char *b, const char *c)
{
    amixer_dev(0, a, b, c, 0);
}

/* Queue an amixer cset command on card 0. The Y2 pin switches are DAPM
 * controls whose simple-mixer names do not include " Switch"; cset with the
 * exact control name is the only form that reaches them. */
static void amixer_cset3(const char *a, const char *b)
{
    amixer_dev(0, a, b, NULL, 1);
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
    /* A guest starts each session at its own saved brightness (and may fade
     * it in steps). Remember the first lit session before anything changed;
     * only a settled level that follows the owner's own key or wheel input is
     * the guest's brightness setting. The idle dim (OSOS level 3) arrives
     * with no input and must never be stored as that setting. */
    if (!hal.bl_session && hal.guest_lit && hal.guest_level > hal.bl_base)
        hal.bl_base = hal.guest_level;
    if (!hal.bl_session && hal.guest_lit && !hal.dark && hal.bl_base > 0 &&
        hal.bl_lit_ms && now_ms() - hal.bl_lit_ms >= BL_SESSION_BOOT_MS)
        hal.bl_session = 1;
    if (hal.bl_cand && hal.guest_lit && hal.guest_lit_at_ms &&
        now_ms() - hal.bl_cand_ms >= BL_SETTLE_MS) {
        unsigned lvl = hal.bl_cand;
        int owner_input = hal.bl_cand_owner;
        hal.bl_cand = 0;
        hal.bl_cand_owner = 0;
        if (hal.bl_session && lvl && owner_input &&
            (lvl != hal.bl_base || hal.bl_user_set)) {
            ir_pwr_save_level(lvl);
            hal.bl_user_set = 1;
            logline("backlight: saved brightness %u from the guest", lvl);
        }
    }
    int guest_held = guest_hold_read();
    if (guest_held >= 0 && guest_held != hal.held) {
        hal.held = guest_held;
        iridium_overlay_chord_reset(&radio.chord);
        if (!hal.held)
            hal_wake_panel();
        else if (hal.idle_lit) {
            hal.idle_lit = 0;
            hal.dark = 1;
            backlight_write(0);
        }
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
            if (hal.playing && !hal.held) {
                hal.idle_lit = 1;        /* keep the guest's idle screen readable */
                backlight_write(IDLE_TRANSFLECTIVE_LEVEL);
            } else {
                hal.dark = 1;            /* the guest turned its light off */
                backlight_write(0);
            }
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
        hal.idle_lit = 0;
        hal.wake_until_ms = 0;
        backlight_write(hal_wake_level());
    }
    /* The file holds the previous guest's state until the new runner writes
     * its first state. Do not let that stale "screen off" darken the boot
     * screen: apply the fallback only after this guest has lit the panel and
     * the grace has passed. */
    if (!hal.dark && !hal.wake_until_ms && !keep_awake_forced() &&
        guest_screen_off() && hal.guest_lit_at_ms &&
        now_ms() - hal.guest_lit_at_ms >= GUEST_POWER_GRACE_MS) {
        if (!hal.held && now_ms() - hal_last_power_ms >= 1000) {
            long long dur = now_ms() - hal.guest_lit_at_ms;
            if (ir_pwr_timeout_learnable(dur)) {
                hal.guest_timeout_ms = dur;
                ir_pwr_save_timeout_ms(dur);
            }
        }
        hal.bl_cand = 0;
        hal.bl_cand_owner = 0;
        if (hal.playing && !hal.held) {
            hal.idle_lit = 1;
            backlight_write(IDLE_TRANSFLECTIVE_LEVEL);
        } else {
            hal.dark = 1;
            backlight_write(0);
            logline("screen: guest display off");
        }
    }
audio:
    if (hal.route_dirty && now_ms() >= route_retry_at_ms) {
        hal.route_dirty = 0;
        /* Y2Audio calls its DAPM pin switches "Headphone Switch" and
         * "Speaker Switch" (y2-cs43131.c). The card only changes one pin at
         * a time while a stream runs, so clear the other output first. The
         * driver also refuses Speaker while the 3.5 mm jack has a plug; a
         * forced Speaker choice then stays on headphones until the plug
         * leaves, instead of turning both pins off. The controls are reached
         * with cset by exact name: sset cannot find "Speaker Switch". */
        int want_hp = hal_on_headphones();
        int fallback = route_fallback_pin;
        route_fallback_pin = 0;
        int pin_hp = fallback ? fallback == 2 :
            (want_hp || (hal.headphones && hal.force_route == 1));
        if (pin_hp) {
            amixer_cset3("Speaker Switch", "off");
            amixer_cset3("Headphone Switch", "on");
        } else {
            amixer_cset3("Headphone Switch", "off");
            amixer_cset3("Speaker Switch", "on");
        }
        /* The analog headphone amp has its own three-step gain. Its power-on
         * default is Low, which made the guest's full scale quiet even with
         * Master at 0 dB. The guest's volume is the only level control; this
         * fixed gain just gives the amp the headroom the Y2 was built with. */
        amixer3("HP Output Level", "High", NULL);
        amixer3("Master", "0dB", NULL);
        if (fallback) {
            logline("audio: output %s after refused pin switch",
                    pin_hp ? "headphones" : "speaker");
            hal.volume_dirty = 1;
            hal.volume_at_ms = 0;
        } else if (route_retries == 0) {
            /* Log once per route attempt; a refused pin retries quietly. */
            logline("audio: output %s%s%s", pin_hp ? "headphones" : "speaker",
                    !want_hp && pin_hp ? " (speaker refused while the jack is in)" : "",
                    (want_hp || !pin_hp) && hal.force_route ? " (chosen in Music plays on)" : "");
            hal.volume_dirty = 1;
            hal.volume_at_ms = 0;
        }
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
                amixer_dev(1, "--open", mac, NULL, 0);
            }
            {
                char value[8];
                snprintf(value, sizeof(value), "%u", pct);
                amixer_dev(1, mac, value, NULL, 0);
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

/* Wheel rows sent to the guest since its piezo last fired. */
static int clicker_silent_rows;

/* The guest pulsed its piezo: that is the click, and proof its clicker is on. */
static void clicker_fired(void)
{
    clicker_silent_rows = 0;
    click_pulse();
    click_note(1);
}

/* A wheel row went to the guest. A guest whose clicker is on answers nearly
 * every row with its piezo; forty rows in silence mean the clicker is off.
 * shortcut: an owner turning the wheel forty rows at the end of a list also
 * reads as off, until the next click; read the preference itself when its
 * address in the Classic OS is known. */
static void clicker_row(void)
{
    if (++clicker_silent_rows == 40)
        click_note(0);
}

/* Handle one runtime event from the frame pipe. */
static void hal_event(uint16_t kind, uint32_t value)
{
    if (kind == FRAMEOUT_EVENT_CLICK) {
        clicker_fired();
    } else if (kind == FRAMEOUT_EVENT_VOLUME) {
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
    } else if (kind == FRAMEOUT_EVENT_PLAYSTATE) {
        hal.playing = value ? 1 : 0;
        if (!hal.playing && hal.idle_lit) {
            /* Playback paused or stopped with the guest's light still off: the
             * while-playing idle screen no longer applies, so the panel goes
             * dark as it did before. */
            hal.idle_lit = 0;
            if (!hal.dark && hal.guest_level == 0) {
                hal.dark = 1;
                backlight_write(0);
            }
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
                /* Page 7 is the Rockbox FM fork add-on, not a host menu. */
                radio.requested = (int)((value > 5 && value != 7) ? 0 : value) + 1;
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
            hal.idle_lit = 0;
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
                hal.guest_level > 0 && hal.guest_lit_at_ms &&
                now_ms() - hal_last_power_ms >= 1000) {
                long long dur = now_ms() - hal.guest_lit_at_ms;
                if (ir_pwr_timeout_learnable(dur)) {
                    hal.guest_timeout_ms = dur;
                    ir_pwr_save_timeout_ms(dur);
                }
            }
            if (level == 0) {
                hal.bl_cand = 0;
                hal.bl_cand_owner = 0;
            }
            hal.guest_level = level;
            if (!hal.dark) {
                if (level == 0 && hal.playing && !hal.held) {
                    /* The guest's own idle state while playing (light off): keep
                     * its status/time frame readable on the backlit panel. */
                    hal.idle_lit = 1;
                    backlight_write(IDLE_TRANSFLECTIVE_LEVEL);
                } else {
                    hal.idle_lit = 0;
                    backlight_write(0);
                    hal.dark = 1;
                }
            }
            return;
        }
        if (level == hal.guest_level && !was_dark)
            return;
        int was_boot_or_wake = hal.guest_level == 0;
        if (was_dark || was_boot_or_wake)
            hal.guest_lit_at_ms = now_ms();
        /* Keep the guest's brightness setting, not its idle dim: a level that
         * drops with no owner input is the timeout dim, not a new setting. */
        int owner_input = hal_input_ms && now_ms() - hal_input_ms <= BL_INPUT_MS;
        /* A low level with no owner input is the timeout dim; never let it
         * raise a stored brightness setting of 1 or 2. */
        if (was_boot_or_wake || owner_input ||
            (level > 3 && level >= hal.last_level))
            hal.last_level = level;
        hal.guest_level = level;
        hal.idle_lit = 0;
        hal.bl_cand = level;
        hal.bl_cand_owner = owner_input;
        hal.bl_cand_ms = now_ms();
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
     * brings the panel back so the player is usable again. A locked panel does
     * not hold the playing idle floor: hold is the lock screen, not the idle
     * status/time display. */
    if (!hal.held)
        hal_wake_panel();
    else if (hal.idle_lit) {
        hal.idle_lit = 0;
        hal.dark = 1;
        backlight_write(0);
    }
    logline("hold: %s", hal.held ? "on" : "off");
    return hal.held ? 'L' : 'U';
}

/* A new guest is starting: the switch starts off on both sides. */
static char hal_hold_reset(void)
{
    int saved_timeout = ir_pwr_stored_timeout_ms();
    if (saved_timeout < 0) {
        saved_timeout = ir_pwr_default_timeout_ms(g_mode == MODE_ROCKBOX);
        ir_pwr_save_timeout_ms(saved_timeout);
    }
    unsigned saved_level = ir_pwr_host_level();
    hal.held = 0;
    guest_hold_write(0);
    iridium_overlay_chord_reset(&radio.chord);
    hal.dark = 0;
    hal.guest_lit = 0;
    hal.guest_lit_at_ms = 0;
    hal.guest_timeout_ms = saved_timeout;
    hal.last_level = saved_level;
    hal.bl_session = 0;
    hal.bl_user_set = 0;
    hal.bl_base = 0;
    hal.bl_lit_ms = 0;
    hal.bl_cand = 0;
    hal.bl_cand_owner = 0;
    hal.wake_pending = 0;
    hal.wake_until_ms = 0;
    hal.playing = 0;
    hal.idle_lit = 0;
    guest_power_reset();             /* the previous guest's screen-off is stale */
    backlight_write(hal_wake_level()); /* the guest's boot screen must be visible */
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
static int hal_screen_wake_key(int code)
{
    if (!hal.dark)
        return 0;
    /* Locked: only Select wakes the backlight; wheel and other keys stay dark
     * and are swallowed. Unlocked: any key wakes and goes to the guest. */
    if (hal.held && code != KEY_ENTER)
        return 1;
    hal_wake_panel();
    return hal.held;
}

/* A wheel touch on a dark screen wakes an unlocked guest and goes to it. A
 * locked Classic wheel touch does not wake the panel; the caller swallows it. */
static void hal_screen_wake_wheel(void)
{
    if (hal.dark && !hal.held)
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
        /* Sample every 16th pixel: the old full-frame loop read all 172,800
         * pixels on the main thread every 500 ms and stalled input polling. */
        const unsigned int *pp = panel->pixels;
        unsigned int h = 2166136261u;
        size_t count = (size_t)panel->width * (size_t)panel->height;
        for (size_t i = 0; i < count; i += 16)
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

/* Publish the headphone jack for the FM tools and menus: the 3.5 mm plug is
 * also the FM antenna, so the radio is offered only while it is in. */
#define HEADPHONES_FILE "/run/podium/headphones"
static void headphones_publish(void)
{
    mkdir("/run/podium", 0755);
    FILE *f = fopen(HEADPHONES_FILE, "w");
    if (!f)
        return;
    fprintf(f, "%d\n", hal.headphones ? 1 : 0);
    fclose(f);
}

/* Record the headphone jack state; the change is applied by hal_poll(). */
static void hal_set_headphones(int inserted)
{
    if (inserted != hal.headphones) {
        hal.headphones = inserted;
        hal.route_dirty = 1;
        route_retry_at_ms = 0;
        route_retries = 0;
        route_fallback_pin = 0;
        headphones_publish();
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
    else if (!g_key_synthetic) {
        hal_input_ms = now_ms();
        if (wedge_key_expects_frame((unsigned char)key)) {
            if (runtime->last_frame_ms >= runtime->last_input_ms)
                runtime->unanswered = 0;
            runtime->unanswered++;
            runtime->last_input_ms = now_ms();
        }
    }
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
    /* Any pad movement wakes a dark unlocked screen. Held, the wheel does not
     * wake the panel: no touch reaches the guest, a finger that was down is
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
         * and made the volume bar jump two pixels a detent. The guest clicks
         * its own piezo for the rows it moves (clicker_fired). */
        if (!hal.held)
            clicker_row();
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
    int left_key = event->code == KEY_LEFT || event->code == KEY_PREVIOUSSONG;
    int right_key = event->code == KEY_RIGHT || event->code == KEY_NEXTSONG;
    int chord_key = is_menu_key(event->code) || event->code == KEY_ENTER ||
                    left_key || right_key || event->code == KEY_PLAYPAUSE;
    if (chord_key) {
        int was_fired = radio.chord.fired;
        int want_menu_chord = !power_quick_menu_enabled();
        int action = iridium_overlay_chord_event(
            hal.held, is_menu_key(event->code),
            want_menu_chord && event->code == KEY_ENTER,
            left_key, right_key,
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
         event->code == KEY_PREVIOUSSONG || event->code == KEY_NEXTSONG ||
         event->code == KEY_PLAYPAUSE || event->code == KEY_VOLUMEUP ||
         event->code == KEY_VOLUMEDOWN || event->code == KEY_UP ||
         event->code == KEY_DOWN || event->code == KEY_PAGEUP ||
         event->code == KEY_PAGEDOWN)) {
        if (hal_screen_wake_key(event->code)) {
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
        if (!power_quick_menu_enabled()) {
            if (event->value == 1) {
                hal_last_power_ms = now_ms();
                if (hal.dark) {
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
        if (event->value == 1) {
            power_hold.down = 1;
            power_hold.acted = 0;
            power_hold.since_ms = now_ms();
        } else if (event->value == 0) {
            int was_down = power_hold.down;
            int was_acted = power_hold.acted;
            power_hold.down = 0;
            power_hold.acted = 0;
            if (!was_down || was_acted)
                return;
            hal_last_power_ms = now_ms();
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

    /* No iPod is running: the message on the screen offers two buttons. They
     * act when released, so Menu and Select together still open the Quick
     * Menu, and only for a press made here, not the one that started this. */
    if (!runtime->started) {
        static int down;
        int back = event->code == KEY_UP || event->code == KEY_PAGEUP;
        if (event->value == 1 && (back || event->code == KEY_DOWN || event->code == KEY_PAGEDOWN)) {
            int sel = ir_dialog_turn(message_sel, 2, !back);
            message_moved |= sel != message_sel;
            message_sel = sel;
        } else if (event->value == 1)
            down = event->code;
        else if (event->value == 0 && down == event->code) {
            down = 0;
            if (event->code == KEY_ENTER && message_sel == 0)
                retry_requested = 1;
            else if (event->code == KEY_ENTER || is_menu_key(event->code))
                stop_requested = 1;
        }
        return;
    }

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
        clicker_row();
        return;
    }

    if (event->code == KEY_UP || event->code == KEY_DOWN) {
        if (event->value == 0)
            return;
        /* The Iridium menu moves one step per unit event. Send one key; the
         * runner's gesture queue is the only pacer. */
        int up = event->code == KEY_UP;
        runner_key(runtime, up ? 'q' : 'e');
        clicker_row();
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
    case KEY_LEFT:
    case KEY_PREVIOUSSONG: press = 'B'; break;
    case KEY_RIGHT:
    case KEY_NEXTSONG: press = 'F'; break;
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

/* Close and forget one input node. Swapping the last node into its slot keeps
 * the poll array compact, so a removed evdev cannot keep waking the loop with
 * POLLHUP and starve the guest. */
static void inputs_remove(struct inputs *inputs, int idx)
{
    if (idx < 0 || idx >= inputs->count)
        return;
    logline("input %s removed (device gone)", inputs->name[idx]);
    if (inputs->fd[idx] >= 0)
        close(inputs->fd[idx]);
    inputs->count--;
    if (idx != inputs->count) {
        inputs->fd[idx] = inputs->fd[inputs->count];
        memcpy(inputs->name[idx], inputs->name[inputs->count],
               sizeof(inputs->name[idx]));
    }
    inputs->fd[inputs->count] = -1;
    inputs->name[inputs->count][0] = '\0';
}

/* Poll every input node for up to timeout_ms and translate what arrived. A
 * node that disappeared (POLLHUP, POLLERR or POLLNVAL) is closed and removed:
 * leaving it in the set makes poll return at once on every pass. */
static void inputs_poll(struct inputs *inputs, struct runtime *runtime,
                        int timeout_ms)
{
    struct pollfd fds[MAX_INPUTS];
    int ready;
    int count = inputs->count;

    for (int i = 0; i < count; i++) {
        fds[i].fd = inputs->fd[i];
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    ready = poll(fds, (nfds_t)count, timeout_ms);
    if (ready <= 0)
        return;

    for (int i = 0; i < count; i++) {
        if (fds[i].revents & POLLIN)
            inputs_read_fd(inputs->fd[i], runtime);
    }
    for (int i = count - 1; i >= 0; i--) {
        if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
            inputs_remove(inputs, i);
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
    int full = strstr(battery, "\"full_latched\":true") != NULL ||
               strstr(battery, "\"status\":\"Full\"") != NULL;
    if (full)
        *state = 'f';
    else if (strstr(battery, "\"charging\":true") || strstr(battery, "\"status\":\"Charging\""))
        *state = 'c';
    else if (strstr(battery, "\"status\":\"Not charging\""))
        *state = 'r';
    char *vv = strstr(battery, "\"voltage_uv\":");
    int uv = vv ? atoi(vv + strlen("\"voltage_uv\":")) : -1;
    int anchor = podium_full_anchor(battery);
    /* The platform's JSON can lag a cable change. The live cable state owns
     * the charging letter: unplugged is on battery, cable with no charging
     * status is external power resting. */
    {
        int cable = platform_cable_state();
        if (cable == 0)
            *state = 'u';
        else if (cable == 1 && *state == 'u')
            *state = 'r';
        /* podium-charge sets /run/podium/charged when the charger enters its
         * finish step, but power.json can keep saying Charging while the gauge
         * holds at 92-97 % during top-off. Show Charged at 100 % when the pack
         * is high (>= 4.0 V or >= 90 %); a stale mark on a low pack stays as
         * it is. */
        if (cable == 1 && ir_osos_charged() &&
            (full || *percent >= 90 || uv >= 4000000)) {
            *percent = 100;
            *state = 'f';
        }
        /* full_latched is the platform's Full anchor: display it at 100 %.
         * A full pack that has stopped taking charge still reports Not
         * charging; the guest Charged icon needs state 'f' / BAT_FULL. */
        if (cable == 1 && full) {
            *percent = 100;
            *state = 'f';
        } else if (cable == 1 && *percent >= 100 && *state == 'r') {
            *state = 'f';
        }
        /* The gauge holds at 92-96 % at the end of a charge: the anchor
         * percent from podium-charge is the pack's 100 % and scales down as
         * the gauge falls, so an unplugged full pack keeps showing 100 %.
         * The anchor scales the percent only; Charged still needs the full
         * latch or the finish mark above, so a cable at the anchor without
         * the mark stays charging (or resting) at 100 %. */
        if (*percent < 100) {
            int shown = podium_full_scaled(*percent, anchor);

            if (shown != *percent)
                *percent = shown;
        }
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
        if (platform_cable_state() == 1 && percent >= 100 && state == 'r')
            state = 'f';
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
    long long fnow = now_ms();
    if (fnow - g_frame_hash_ms >= 250) {
        g_frame_hash_ms = fnow;
        g_frame_hash = frame_hash565(rgb);
    }
    runtime->frame_seen = 1;
    last_screen.valid = 0;              /* the iPod has the screen now */
    runtime->last_frame_ms = fnow;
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
    /* Accepted for the panel: the branches below either present it now or
     * hand it on, so the boot screen is done. */
    runtime->visible_seen = 1;
    if (hal_panel_dark()) {     /* keep the newest one, but scale none */
        uint16_t *older = dark_frame.rgb;
        if (dark_frame.waits) {
            g_frames_dropped++; g_drop_why = "dark";
        }
        dark_frame.rgb = rgb;
        dark_frame.panel = panel;
        dark_frame.surface = surface;
        dark_frame.waits = 1;
        rgb = older;            /* a missing buffer is made for the next picture */
        return 1;
    }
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

/* The active Rockbox folder on the internal disk: the single "/.rockbox"
 * folder carries the selected build's complete tree. It is read for a guest
 * whose drive cannot carry it itself (a Mac-formatted library, where the
 * volume the guest sees is generated from a read-only mount). */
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

/* Write the manifest that gives a generated volume the single /.rockbox
 * folder, holding the selected build, and return its path (a static buffer),
 * or NULL when no build folder exists. ROCKBOX_BUILD names a fork id (mode_read
 * sets it); without it, the package default on the virtual disk is the stock
 * build. Called only for a guest whose drive is generated rather than the
 * card's own volume. Side effects: writes ROCKBOX_FOLDERS_MANIFEST. */
static const char *rockbox_folders_manifest(void)
{
    static char path[PATH_MAX];
    char candidates[4][PATH_MAX];
    int n = 0, found = -1;
    const char *build = getenv("ROCKBOX_BUILD");
    if (build && *build && strlen(build) <= 32 &&
        strspn(build, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(build)) {
        snprintf(candidates[n], sizeof candidates[n], "/data/podium/rb/%s/.rockbox", build);
        n++;
        snprintf(candidates[n], sizeof candidates[n], "%s/.rockbox-%s", ROCKBOX_FOLDERS, build);
        n++;
    }
    snprintf(candidates[n], sizeof candidates[n], "%s/.rockbox", ROCKBOX_FOLDERS);
    n++;
    snprintf(candidates[n], sizeof candidates[n], "/data/podium/rb/.rockbox");
    n++;
    for (int i = 0; i < n; i++) {
        char check[PATH_MAX];
        struct stat st;
        snprintf(check, sizeof check, "%s/rockbox.ipod", candidates[i]);
        if (stat(candidates[i], &st) == 0 && S_ISDIR(st.st_mode) && access(check, R_OK) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) return NULL;
    snprintf(path, sizeof path, "%s", ROCKBOX_FOLDERS_MANIFEST);
    FILE *out = fopen(path, "w");
    if (!out) return NULL;
    /* The folder is the walk's root, so its own name is the mount and the
     * first path component is empty. */
    int total = manifest_add_tree(out, candidates[found], ".rockbox", "", 0);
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
    int force = 0;
    if (f) {
        char line[160];
        if (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            /* "speaker" and "headphones" choose the Y2's own pin (Music
             * plays on); the PCM is still the Y2's output. */
            force = !strcmp(line, "speaker") ? 1 : !strcmp(line, "headphones") ? 2 : 0;
            if (line[0] && !force)
                snprintf(out, size, "%s", line);
        }
        fclose(f);
    }
    /* An absent or cleared route file goes back to the jack. */
    if (force != hal.force_route) {
        hal.force_route = force;
        hal.route_dirty = 1;
        route_retry_at_ms = 0;
        route_retries = 0;
        route_fallback_pin = 0;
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
#define BT_BUFFER_US "260000"
/* The player buffer of every route. Raised from 120 ms to 260 ms to absorb
 * transient scheduling jitter without adding sluggish pause latency (pairs
 * with native op 46/49 handling in the runner). */
#define PLAYER_BUFFER_US "260000"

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
    char addr[18], cmd[128], line[128];
    FILE *f;
    int ready = 0, saw = 0;

    if (strncmp(device, "bluealsa", 8) != 0)
        return 1;
    dev = strstr(device, "DEV=");
    if (!dev || strspn(dev + 4, "0123456789ABCDEFabcdef:") < 17)
        return 1;                        /* no address: let ALSA answer */
    snprintf(addr, sizeof addr, "%.17s", dev + 4);
    /* The check runs on the main loop every retry. A D-Bus query that stalls
     * must not freeze the panel and the guest's backlight; other daemons wrap
     * bluetoothctl the same way. The kill-after also catches a child that
     * ignores SIGTERM, so the probe is bounded at 0.9 s. A missing tool or a
     * killed probe does not prove the device is gone: let ALSA answer, and
     * the sink's own exit handles a dead route. Only a completed query that
     * reports Connected: no (or no device) counts as not ready. */
    snprintf(cmd, sizeof cmd, "timeout -k 0.2 0.7 bluetoothctl info %s 2>/dev/null", addr);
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
    if (WIFSIGNALED(status))
        return 1;                        /* timed out: let ALSA answer */
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        if (code == 124 || code == 137 || code == 143)
            return 1;                    /* timeout's exit codes */
        if (code == 127)
            return 1;                    /* no tool: let ALSA answer */
    }
    return 0;
}

static void audio_route_apply(struct runtime *runtime, int force)
{
    static time_t last, failed_at;
    static char failed[160], not_ready[160];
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
    /* Never take a working sink down for a route that cannot open yet. A
     * device that is not connected is checked again on the next second, not
     * locked out for the ten-second sink-failure pause, so a headset that
     * finishes connecting takes the audio at once. */
    if (strcmp(want, runtime->audio_device) && strcmp(want, "default") &&
        !audio_route_ready(want)) {
        if (strcmp(not_ready, want)) {
            logline("audio: %s is not connected; keeping %s", want,
                    runtime->audio_device[0] ? runtime->audio_device : "default");
            snprintf(not_ready, sizeof(not_ready), "%s", want);
        }
        snprintf(want, sizeof(want), "default");
    } else if (not_ready[0]) {
        not_ready[0] = 0;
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
        /* Re-assert the pin route once the old stream has closed; the Y2
         * only allows a pin change after the previous stream releases it. */
        hal.route_dirty = 1;
        route_retry_at_ms = 0;
        route_retries = 0;
        route_fallback_pin = 0;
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

/* Whether the Classic library view can be used: its view file, size file and
 * extent map are readable, and so is every store the map names. A map left by
 * a card that is out names a partition that is gone, and an iPod started on it
 * would find no music and nothing to write to. Changes nothing. */
static int classic_view_ready(void)
{
    if (access(CLASSIC_VIEW_IMAGE, R_OK) != 0 || access(CLASSIC_VIEW_SIZE, R_OK) != 0)
        return 0;
    FILE *f = fopen(CLASSIC_VIEW_EXTENTS, "re");
    if (!f)
        return 0;
    char line[512], store[256];
    int stores = 0, missing = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, "%*u %*u %255s", store) != 1)
            continue;
        stores++;
        missing += access(store, R_OK) != 0;
    }
    fclose(f);
    return stores > 0 && !missing;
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
static void classic_media_prewarm(const char *root);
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

/* Close the film folder of a guest that has ended. Left open it counts as an
 * owner of the card: Linux could write nothing to it, and the next guest was
 * refused with "Your card is in use" (Y2, 2026-12-26). The film helper may
 * need a moment to close its file; after one second the folder goes anyway,
 * because it is read-only and nobody opens it again. */
static void classic_media_close(void)
{
    for (int i = 0; classic_media_mounted(); i++) {
        if (umount2(CLASSIC_MEDIA_MOUNT, i < 20 ? 0 : MNT_DETACH) == 0)
            continue;                   /* there may be one below it */
        if (errno != EBUSY || i >= 20) {
            logline("classic: could not close %s: %s", CLASSIC_MEDIA_MOUNT, strerror(errno));
            return;
        }
        usleep(50000);
    }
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
            classic_media_prewarm(CLASSIC_MEDIA_MOUNT);
            return;
        }
    }
    logline("classic: could not mount %s at %s", best, CLASSIC_MEDIA_MOUNT);
}

/* Read-only page-cache prewarm of files the guest later reads through ATA.
 *
 * The guest never opens Linux paths: CE-ATA pread()s the card. A read of the
 * same volume through /mnt/ipod still fills that card's page cache (Y2,
 * 2026-12-25: fincore of /dev/mmcblk1p2 rose after reading a file on
 * /mnt/ipod; a cold 10.8 MiB song took 0.28 s and 0.02 s when warm). This
 * walk runs after the read-only mount and before the runner starts. It does
 * not write the card, does not copy files into a ramdisk, and does not
 * change guest DRAM. Music files stay on demand: warming the whole library
 * would delay start. Files larger than 64 MiB are skipped (a 105 MiB
 * iTunesControl of zeroes on the owner card). The total is capped so leftover
 * RAM stays available for the guest. */
#define MEDIA_PREWARM_CAP      (96u * 1024u * 1024u)
#define MEDIA_PREWARM_FILE_MAX (64u * 1024u * 1024u)
#define MEDIA_PREWARM_HEADROOM (128u * 1024u * 1024u)

static unsigned long media_prewarm_budget(void)
{
    FILE *f = fopen("/proc/meminfo", "re");
    char line[128];
    unsigned long avail_kb = 0;

    if (!f)
        return MEDIA_PREWARM_CAP;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "MemAvailable: %lu kB", &avail_kb) == 1)
            break;
    }
    fclose(f);
    if (avail_kb == 0)
        return MEDIA_PREWARM_CAP;
    if (avail_kb * 1024ul < MEDIA_PREWARM_HEADROOM)
        return 0;
    if (avail_kb * 1024ul / 4ul < MEDIA_PREWARM_CAP)
        return (unsigned long)(avail_kb * 1024ul / 4ul);
    return MEDIA_PREWARM_CAP;
}

static size_t media_prewarm_file(const char *path, size_t budget)
{
    struct stat st;
    int fd;
    char buf[65536];
    size_t got = 0;

    if (budget == 0 || lstat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return 0;
    if (st.st_size <= 0 || (unsigned long long)st.st_size > MEDIA_PREWARM_FILE_MAX)
        return 0;
    if ((unsigned long long)st.st_size > budget)
        return 0;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    while (got < (size_t)st.st_size) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    return got;
}

static size_t media_prewarm_tree(const char *dir, size_t budget)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    size_t used = 0;

    if (!d)
        return 0;
    while (used < budget && (e = readdir(d)) != NULL) {
        char path[512];
        struct stat st;
        size_t n;

        if (e->d_name[0] == '.' &&
            (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0)))
            continue;
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path)
            continue;
        if (lstat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            n = media_prewarm_tree(path, budget - used);
        else
            n = media_prewarm_file(path, budget - used);
        used += n;
    }
    closedir(d);
    return used;
}

static void classic_media_prewarm(const char *root)
{
    unsigned long budget = media_prewarm_budget();
    size_t used = 0;
    char path[512];

    if (!root || !root[0] || budget == 0)
        return;
    snprintf(path, sizeof path, "%s/.rockbox", root);
    used += media_prewarm_tree(path, (size_t)budget - used);
    snprintf(path, sizeof path, "%s/iPod_Control/Artwork", root);
    used += media_prewarm_tree(path, (size_t)budget - used);
    snprintf(path, sizeof path, "%s/iPod_Control/iTunes", root);
    used += media_prewarm_tree(path, (size_t)budget - used);
    if (used)
        logline("classic: prewarmed %zu KiB of %s into the card page cache",
                used / 1024u, root);
}

/* Point the runner at the Classic library view, in the guest child before it
 * execs the runner.
 *
 * Returns the view's image path after setting the runner's view switches
 * (PODIUM_DISK_VIEW, PODIUM_DISK_BYTES from the size file, DISK_EXTENTS), or
 * NULL with nothing changed when the view is incomplete or its size file does
 * not hold a byte count, so the caller falls back to CLASSIC_DISK_IMAGE.
 *
 * Always reads classic.extents, which podium-drive classic-view rewrites for
 * the card inserted now and marks writable. A staged classic.extents.w from
 * an older layout is never preferred: after a card/layout change it pointed
 * at the old offsets and the guest showed an empty volume with 0 KB free.
 * A map with no writable store sets *writable to 0 so the caller keeps the
 * read-only RAM overlay. */
static const char *classic_library_view(int *writable)
{
    char size[32] = "";
    FILE *f;
    size_t n;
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
    sync_classic_extents_sd(CLASSIC_VIEW_EXTENTS);
    if (writable)
        *writable = classic_view_map_writable(CLASSIC_VIEW_EXTENTS);
    setenv("PODIUM_DISK_VIEW", "1", 1);
    setenv("PODIUM_DISK_BYTES", size, 1);
    setenv("DISK_EXTENTS", CLASSIC_VIEW_EXTENTS, 1);
    classic_media_mount(CLASSIC_VIEW_EXTENTS);
    return CLASSIC_VIEW_IMAGE;
}

/* Give a Classic Rockbox guest the drive with a 4 KiB-block partition table,
 * in the guest child before it execs the runner.
 *
 * Rockbox on the Classic presents its disk over USB in 4096-byte blocks, and a
 * computer reads the partition table in the device's block unit. The drive's
 * own table counts 512-byte sectors, so the computer looked for the volume at
 * eight times its offset and could not mount it. podium-drive rockbox-view
 * builds the same drive with only block 0 replaced by a table in 4 KiB blocks;
 * every other sector, and every write, is the drive's own. Rockbox finds its
 * volume through either table.
 *
 * Returns the view's image path after setting PODIUM_DISK_VIEW,
 * PODIUM_DISK_BYTES and DISK_EXTENTS, or NULL with nothing changed when the
 * view cannot be built (no FAT32 entry on a 4 KiB boundary, no podium-drive),
 * so the caller keeps the drive with its own table. Rebuilt at every start,
 * because a view made for another card names the wrong offsets. */
static const char *rockbox_view(void)
{
    char size[32] = "";
    FILE *f;
    size_t n;
    if (access("/usr/bin/podium-drive", X_OK) != 0 ||
        system("/usr/bin/podium-drive rockbox-view >>/data/podium/logs/vpod-mount.log 2>&1") != 0 ||
        !(f = fopen(ROCKBOX_VIEW_SIZE, "r")))
        return NULL;
    n = fread(size, 1, sizeof(size) - 1, f);
    fclose(f);
    size[n] = 0;
    size[strcspn(size, " \t\r\n")] = 0;
    if (!size[0] || strspn(size, "0123456789") != strlen(size) ||
        access(ROCKBOX_VIEW_IMAGE, R_OK | W_OK) != 0 || access(ROCKBOX_VIEW_EXTENTS, R_OK) != 0)
        return NULL;
    setenv("PODIUM_DISK_VIEW", "1", 1);
    setenv("PODIUM_DISK_BYTES", size, 1);
    setenv("DISK_EXTENTS", ROCKBOX_VIEW_EXTENTS, 1);
    /* The Rockbox extent map's largest store starts at card sector 8, which is
     * not the FAT volume. The Classic map records the volume at sector 32768,
     * which is the offset classic_media_mount needs. */
    if (access(CLASSIC_VIEW_EXTENTS, R_OK) == 0)
        classic_media_mount(CLASSIC_VIEW_EXTENTS);
    return ROCKBOX_VIEW_IMAGE;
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
static void guest_clicker_active_clear(void)
{
    unlink(CLICK_GUEST_ACTIVE);
}

static void guest_clicker_active_set(void)
{
    mkdir("/run/podium", 0755);
    int fd = open(CLICK_GUEST_ACTIVE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0)
        close(fd);
}

static void hal_guest_session_start(void)
{
    guest_clicker_active_set();
    int saved_timeout = ir_pwr_stored_timeout_ms();
    if (saved_timeout < 0) {
        saved_timeout = ir_pwr_default_timeout_ms(g_mode == MODE_ROCKBOX);
        ir_pwr_save_timeout_ms(saved_timeout);
    }
    hal.bl_session = 0;
    hal.bl_user_set = 0;
    hal.bl_base = 0;
    hal.bl_lit_ms = 0;
    hal.bl_cand = 0;
    hal.bl_cand_owner = 0;
    hal.guest_lit = 0;
    hal.guest_level = 0;
    hal.guest_lit_at_ms = 0;
    hal.guest_timeout_ms = saved_timeout;
    hal.last_level = ir_pwr_host_level();
    hal.wake_pending = 0;
    hal.held = 0;
    swallow_wake_release = 0;
}

/* Whether a microSD card is in the slot, set up or not. */
static int card_in_slot(void)
{
    for (int i = 0; i < 4; i++) {
        char path[64], type[8] = "";
        snprintf(path, sizeof path, "/sys/block/mmcblk%d/device/type", i);
        FILE *f = fopen(path, "re");
        if (!f)
            continue;
        if (!fgets(type, sizeof type, f))
            type[0] = 0;
        fclose(f);
        if (!strncmp(type, "SD", 2))
            return 1;
    }
    return 0;
}

/* podium-drive's exit status for "the iPod's own firmware is not here". */
#define VIEW_NO_FIRMWARE 3

/* Build the Classic guest's view of the card; its reasons go to the log. */
static int classic_view_build(void)
{
    int rc = system("/usr/bin/podium-drive classic-view >>/data/podium/logs/vpod-mount.log 2>&1");
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

/* Get the vPod drive ready for the iPod that is about to start, or say what
 * is wrong with it. The card may have been inserted after the player booted:
 * refresh its path, build the Classic guest's view of it and, when no guest
 * has indexed it yet, its library and SysInfo. iridium-vpod normally does the
 * last part at boot; the ALLOW_EMULATOR switch lets that one startup call
 * pass the front end's own process check (no runner is alive yet).
 * Returns 0, or -1 with start_problem set. */
static int prepare_drive_before_guest(void)
{
    char drive[128], folder[PATH_MAX];

    if (card_folder_drive(folder, sizeof folder))
        return 0;                       /* the folder drive needs no view/sync */
    if (getenv("PODIUM_DISK_IMAGE") || getenv("PODIUM_DISK"))
        return 0;
    if (!drive_path(drive, sizeof drive) || !drive_alive(drive)) {
        /* A complete view can stand on its own (one made from a real unit, or
         * a card whose layout podium-drive does not know). */
        if (g_classic && g_mode == MODE_IPOD && classic_view_ready())
            return 0;
        return start_setup(card_in_slot() ? "the card has no vPod drive" : "there is no card");
    }
    /* The Classic guest's disk is a view made of the card's own MBR, firmware
     * and FAT32 or HFS+ volume. Build it for the card that is in now; a view
     * made for another card has the wrong partition size or offset, and the
     * iPod would write to the wrong place. */
    if (g_classic && g_mode == MODE_IPOD && access("/usr/bin/podium-drive", X_OK) == 0) {
        int vrc = classic_view_build();
        if (vrc != 0 && vrc != VIEW_NO_FIRMWARE) {
            logline("storage: Classic view rebuild failed (%d); marking the volume", vrc);
            system("/usr/bin/podium-drive mark >>/data/podium/logs/vpod-mount.log 2>&1");
            vrc = classic_view_build();
        }
        if (vrc != 0 && vrc != VIEW_NO_FIRMWARE) {
            /* What a computer would do with it: repair the volume, then look
             * again. Only a card that is still no use reaches the owner. */
            logline("storage: checking the vPod drive");
            system("/usr/bin/podium-drive check >>/data/podium/logs/drive-check.log 2>&1");
            vrc = classic_view_build();
        }
        logline("storage: Classic view %s", vrc == 0 ? "rebuilt for the current card" : "rebuild failed");
        if (vrc != 0 && access(CLASSIC_DISK_IMAGE, R_OK) != 0)
            return vrc == VIEW_NO_FIRMWARE
                ? start_refuse(IR_SYM_ALERT, "%s can't start\n\nPart of its software is missing from your Y2. "
                               "Install it again with Innioasis Updater. Your music stays on the card.", g_os_name)
                : start_setup("the card gives no iPod drive");
    }
    if (access("/usr/bin/iridium-vpod", X_OK) != 0)
        return 0;
    /* S90conduit starts a detached first scan; let it finish instead of
     * scanning the same library twice. A lock whose holder is gone is stale:
     * break at once and let iridium-vpod's sync clean it. */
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
        return 0;
    logline("storage: indexing vPod drive %s before the guest starts", drive);
    int rc = system("IRIDIUM_VPOD_ALLOW_EMULATOR=1 /usr/bin/iridium-vpod sync "
                    ">>/data/podium/logs/vpod-mount.log 2>&1");
    logline("storage: drive sync %s", rc == 0 ? "finished" : "failed");
    return 0;
}

static int run_progress_cmd(struct panel *panel, const char *title, const char *log_tag,
                            const char *cmd, const char *default_err, char *err, size_t err_sz);

static int runner_start(struct runtime *runtime, struct panel *panel)
{
    char err[160];
    int pipefd[2];
    int audio_fd;
    pid_t pid;
    char folder_root[PATH_MAX];
    int folder_drive = card_folder_drive(folder_root, sizeof folder_root);

    classic_media_close();              /* of a front end that was killed */
    /* Before anything else: no guest may start on a drive an interrupted USB
     * export left pointing at another build's folder. */
    if (!folder_drive && g_mode == MODE_ROCKBOX && !getenv("PODIUM_DISK_IMAGE") &&
        !getenv("PODIUM_DISK") && access("/run/podium-usb.disk", F_OK) == 0)
        return start_refuse(IR_SYM_CARD, "Your card is in use\n\nEject it on your computer. Then try again.");
    if (!folder_drive)
        restore_usb_export_swap();
    if (!folder_drive && prepare_drive_before_guest() != 0)
        return -1;
    if (folder_drive)
        logline("storage: using the protected store %s on the card as the drive", folder_root);

    /* A Mac's Disk Utility writes an Apple Partition Map with the map and
     * HFS+ data volume, but retailOS also looks for the Apple_MDFW firmware
     * partition at sector 63 and the data volume in the third map slot. The
     * shell helper adds only that entry and the installed firmware image; it
     * leaves the HFS+ volume's start, length and bytes alone and is idempotent.
     * Run it before opening the drive so a Mac format followed by an eject and
     * immediate guest start cannot boot a disk the firmware cannot parse. */
    int drive_hfs = 0;
    if (!folder_drive && !getenv("PODIUM_DISK_IMAGE") &&
        access("/usr/bin/podium-drive", X_OK) == 0 &&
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
    if (!folder_drive && !getenv("PODIUM_DISK_IMAGE")) {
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

    /* mode_read set ROCKBOX_BUILD for this build. Inherit it as data, after
     * sync and unshare, before the runner opens the card; iridium-rbensure
     * installs that build's template into the one visible .rockbox folder.
     * Mac volumes use the internal folder manifest instead. Never race a
     * failed unmount. */
    int want_rbensure = g_mode == MODE_ROCKBOX && !getenv("PODIUM_DISK") &&
                        access("/usr/bin/iridium-rbensure", X_OK) == 0 &&
                        (folder_drive || (g_guest_drive[0] && !drive_hfs));
    if (folder_drive && g_mode == MODE_ROCKBOX)
        setenv("IRIDIUM_RB_FOLDER", folder_root, 1);
    if (release_drive_share() != 0 ||
        (want_rbensure &&
         !run_progress_cmd(panel, "Rockbox", "rockbox", "/usr/bin/iridium-rbensure 2>&1", "", err, sizeof err)))
        return start_refuse(IR_SYM_CARD, "Your card is in use\n\nIf it's open on a computer, eject it "
                            "there. Then try again.");
    /* A Classic guest boots only its own 4 KiB-block disk. Given the Video
     * drive instead it finds no firmware image header (']ih[' at +0x100),
     * cannot mount its font volume and stops at OS PANIC / DATA ABORT, PC
     * 0x0817B444, so when that disk cannot be read the guest is not started. */
    if (!folder_drive && g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK_IMAGE") &&
        !getenv("PODIUM_DISK") && access(CLASSIC_DISK_IMAGE, R_OK) != 0 &&
        !classic_view_ready()) {
        logline("runner: no Classic view and no %s", CLASSIC_DISK_IMAGE);
        return start_setup("the iPod's drive is not complete");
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
        if (!folder_drive && !image && g_classic && g_mode == MODE_IPOD &&
            !getenv("PODIUM_DISK") &&
            (image = classic_library_view(&classic_view_rw)) != NULL)
            image_ro = !classic_view_rw;
        /* An explicit folder disk is the caller's choice (desktop and test
         * runs). Do not replace it with the shared drive or the card image. */
        if (getenv("PODIUM_DISK"))
            image = NULL;
        if (!folder_drive && !image && !getenv("PODIUM_DISK") &&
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
                     * own files: give the generated volume the single
                     * /.rockbox folder from internal storage, holding the
                     * selected build. */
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
                const char *rv = NULL;
                image = drive;
                if (g_classic && g_mode == MODE_ROCKBOX && (rv = rockbox_view()) != NULL) {
                    image = rv;
                    logline("rockbox: the drive with a 4 KiB-block table, so a computer "
                            "mounts it over USB (%s)", rv);
                } else if (!g_classic || g_mode != MODE_IPOD) {
                    /* Sector 63..N of the drive answer from the internal MMC;
                     * every other sector is the card's own. The guest parses
                     * one disk. */
                    setenv("DISK_EXTENTS", "/run/podium/disk-extents", 1);
                }
            }
        }
        if (!folder_drive && !image && g_classic && g_mode == MODE_IPOD &&
            !getenv("PODIUM_DISK") && access(CLASSIC_DISK_IMAGE, R_OK) == 0) {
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
        const char *folder_disk = folder_drive ? folder_root :
            (getenv("PODIUM_DISK") ? getenv("PODIUM_DISK") : DEFAULT_DISK);
        char folder_db[4096] = "";
        /* The folder fallback builds a Video-style FAT volume. A Classic
         * firmware cannot read it and reaches the OS PANIC site, so no
         * Classic guest is ever started that way unless the caller named a
         * folder disk explicitly (tests and desktop runs). */
        if (!folder_drive && !image && g_classic && g_mode == MODE_IPOD && !getenv("PODIUM_DISK")) {
            logline("runner: no Classic disk image is readable; the guest is not started");
            _exit(1);
        }
        setenv("RUNNER_TMP", runtime->tmp, 1);
        if (!image) {
            setenv("VDISK", folder_disk, 1);
            /* The older folder disks (the Mac-format view, the fallback
             * folder) keep their 512-byte layout and the write overlay:
             * live writes would go to a read-only mount or to the
             * provisioning copy, and bypass VDISK_OVERLAY. */
            if (!folder_drive) {
                setenv("VDISK_READONLY", "1", 0);
                setenv("VDISK_SECTOR_SIZE", "512", 0);
            }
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

/* What every end of a guest has in common, whether it was stopped or left by
 * itself: its sound, its hold on the player's power, and its view of the card. */
static void runner_ended(struct runtime *runtime)
{
    runtime->started = 0;
    audio_sink_reap(runtime);
    activity_lease_release();
    classic_media_close();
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
    guest_clicker_active_clear();
    runner_ended(runtime);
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
#define WEDGE_DISK_QUIET_S 10       /* unless the guest used its disk this recently */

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
static long long runner_guest_ms(long long *disk)
{
    char buf[SPIN_TAIL_BYTES + 1];
    *disk = -1;
    if (runner_log_tail(buf, SPIN_TAIL_BYTES) < 0)
        return -1;
    *disk = wedge_guest_disk(buf);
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
                runner_ended(runtime);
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
                runner_ended(runtime);
                return;
            }
            usleep(100000);
        }
        kill(runtime->pid, SIGKILL);
    }
    waitpid(runtime->pid, NULL, 0);
    runner_ended(runtime);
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
/* Ramp the backlight up to hal_wake_level() over ~125 ms when opening the
 * Quick Menu from a dark panel. Runs once per dark-to-menu wake. */
static void power_hold_fade_in(void)
{
    unsigned target = hal_wake_level();
    if (target < 1)
        target = 1;
    for (int step = 1; step <= 6; step++) {
        unsigned lvl = (target * (unsigned)step + 5u) / 6u;
        if (lvl < 1)
            lvl = 1;
        backlight_write(lvl);
        if (step < 6)
            usleep(25000);
    }
    hal.dark = 0;
    hal.wake_pending = 0;
    hal.wake_until_ms = now_ms() + hal_wake_ms();
}

/* Advance the Hold Power (0.5 s) timer: opens the Quick Menu whether locked
 * or unlocked (while locked, Quick Menu shows an Unlock row at the top). */
static void power_hold_poll(struct runtime *runtime, struct panel *panel, struct surface *surface)
{
    (void)runtime;
    (void)panel;
    (void)surface;
    long long now = now_ms();

    if (power_hold.down && !power_hold.acted && power_quick_menu_enabled() &&
        radio.pid <= 0 && now - power_hold.since_ms >= POWER_QUICK_MENU_HOLD_MS) {
        power_hold.acted = 1;
        if (hal.dark)
            power_hold_fade_in();
        guest_hold_write(hal.held);
        radio.by_power_hold = 1;
        radio.requested = 1;
        logline("power: hold 0.5s; opening Quick Menu (%s)", hal.held ? "locked" : "unlocked");
    }
}

/* Open the radio menu when it was asked for, and restore the guest's
 * screen and the audio route when it closes. */
static void radio_poll(struct runtime *runtime, struct panel *panel, struct surface *surface)
{
    static const char *const pages[] = { "", "bluetooth", "wifi", "wifi-setup", "output", "youtube" };

    if (radio.pid > 0) {
        if (waitpid(radio.pid, NULL, WNOHANG) != radio.pid)
            return;
        radio.pid = 0;
        radio.by_power_hold = 0;
        iridium_overlay_chord_reset(&radio.chord);
        if (access(GUEST_UNLOCK_PATH, F_OK) == 0) {
            unlink(GUEST_UNLOCK_PATH);
            if (hal.held) {
                hal.held = 0;
                guest_hold_write(0);
                runner_key(runtime, 'U');
                logline("power: unlocked from Quick Menu");
            }
        } else if (hal.held && guest_hold_read() == 0) {
            hal.held = 0;
            runner_key(runtime, 'U');
            logline("power: unlocked via Power inside Quick Menu");
        }
        logline("radio: menu closed");
        /* Back to the guest with the panel lit, whatever the guest asked for
         * while the menu was open: the owner is looking at the screen. The
         * guest's next request (its next key or timeout) takes over again. */
        hal.wake_until_ms = now_ms() + hal_wake_ms();
        backlight_write(hal_wake_level());
        if (hal_panel_dark())
            ;
        else if (runtime->frame_seen || !last_screen.valid)
            panel_present_surface(panel, surface);
        else if (last_screen.symbol < 0)
            splash_render(panel, last_screen.text);
        else
            message_render(panel, last_screen.symbol, last_screen.text);
        audio_route_apply(runtime, 1);
        wheel_pad_start();
        return;
    }
    if (!radio.requested)
        return;
    int from_locked = radio.by_power_hold && hal.held;
    if (!radio.by_power_hold && !iridium_overlay_allowed(hal.held)) {
        /* Defence in depth: non-Power requests must not bypass hold. */
        radio.requested = 0;
        return;
    }
    radio.by_power_hold = 0;
    int page = radio.requested - 1;
    radio.requested = 0;
    if (page == 7) {
        /* A tiny fork add-on can only open page 7. Route it through the
         * broker so mode, jack and tuner are checked like fm-open; a created
         * /run/podium/fm-request is picked up by the main loop below. */
        pid_t ctl = fork();
        if (ctl == 0) {
            execl(RADIO_CTL, "podium-radio-ctl", "fm-open", (char *)NULL);
            _exit(127);
        }
        int st = 0;
        if (ctl > 0)
            while (waitpid(ctl, &st, 0) < 0 && errno == EINTR)
                ;
        logline("fm: rockbox add-on page 7 %s",
                ctl > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "queued" : "refused");
        return;
    }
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
        if (from_locked)
            setenv("PODIUM_OVERLAY_FROM_LOCKED", "1", 1);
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
        backlight_write(hal_wake_level());
        logline("radio: menu open (page %d)", page);
    }
}

/* ---- FM radio handoff ----
 *
 * The Quick Menu's FM Radio row (iridium mode) and guest plugins ask for the
 * Iridium FM player by creating /run/podium/fm-request. The front end asks
 * first (--fm-confirm), then stops the guest so the tuner's capture can use
 * the audio card alone, runs podium-radio --fm until it exits, and starts
 * the guest again. With no guest running the player just runs. */
#define FM_REQUEST_FILE "/run/podium/fm-request"

static int fm_confirm_dialog(void)
{
    pid_t pid = fork();
    int st = 0;

    if (pid == 0) {
        execl(RADIO_TOOL, "podium-radio", "--fm-confirm", (char *)NULL);
        _exit(127);
    }
    if (pid < 0)
        return 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static void fm_player_run(void)
{
    pid_t pid = fork();
    int st = 0;

    if (pid == 0) {
        execl(RADIO_TOOL, "podium-radio", "--fm", (char *)NULL);
        _exit(127);
    }
    if (pid < 0)
        return;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
}

/* A helper that is done sooner than this and says nothing needs no page. */
#define PROGRESS_PAGE_MS 700

/* Run a helper that prints @progress lines and show how far it is on a
 * progress page; the iPod's start screen comes back after it. Returns 1 when
 * the helper exited successfully; otherwise fills err with its last plain
 * line. */
static int run_progress_cmd(struct panel *panel, const char *title, const char *log_tag,
                            const char *cmd, const char *default_err, char *err, size_t err_sz)
{
    struct ir_progress g = { .pct = -1, .doing = "Getting Ready" };
    struct ir_canvas c = { ui_back, UI_W, UI_H };
    char line[256], chunk[256];
    size_t used = 0;
    uint64_t drawn = 0, began = now_ms();

    snprintf(err, err_sz, "%s", default_err);
    FILE *f = popen(cmd, "r");
    if (!f)
        return 0;
    for (;;) {
        struct pollfd pfd = { .fd = fileno(f), .events = POLLIN };
        uint64_t now = now_ms();
        if (now - drawn >= 120 && (g.pct >= 0 || now - began >= PROGRESS_PAGE_MS)) {
            drawn = now;
            ir_progress_draw(&c, title, &g, (long long)now);
            panel_present_ui(panel);
        } else if (!drawn && last_screen.valid && last_screen.symbol < 0 &&
                   now - splash_spin_at >= 110) {
            /* Keep the boot throbber turning before the progress page appears. */
            splash_spin = (splash_spin + 1) % IR_BOOT_SPIN_FRAMES;
            splash_spin_at = now;
            splash_paint(panel, splash_spin);
        }
        int pr = poll(&pfd, 1, 120);
        if (pr < 0 && errno != EINTR)
            break;
        if (pr <= 0)
            continue;
        ssize_t n = read(pfd.fd, chunk, sizeof chunk);
        if (n <= 0)
            break;
        for (ssize_t i = 0; i < n; i++) {
            if (chunk[i] != '\n') {
                if (used + 1 < sizeof line)
                    line[used++] = chunk[i];
                continue;
            }
            line[used] = 0;
            used = 0;
            if (!line[0] || ir_progress_line(&g, line, (long long)now_ms()))
                continue;
            logline("%s: %s", log_tag, line);
            const char *msg = line;
            if (!strncmp(msg, "error\t", 6))
                msg += 6;
            else if (!strncmp(msg, "error: ", 7))
                msg += 7;
            snprintf(err, err_sz, "%s", msg);
        }
    }
    int status = pclose(f);
    if (drawn && last_screen.valid && last_screen.symbol < 0)
        splash_render(panel, last_screen.text);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* Run iridium-install --apply after the guest stopped and show how far it is,
 * on the iPod's own "Synchronizing" page. Returns 1 when the installer exited
 * successfully; otherwise fills err with its last line. */
static int run_game_installer(struct panel *panel, char *err, size_t err_sz)
{
    return run_progress_cmd(panel, "iPod", "games",
                            "IRIDIUM_INSTALL_GUEST_STOPPED=1 /usr/bin/iridium-install --apply 2>&1; "
                            "rc=$?; if [ $rc -eq 0 ]; then "
                            "IRIDIUM_LIBRARY_GUEST_STOPPED=1 /usr/bin/iridium-library sync 2>&1 || :; "
                            "fi; exit $rc",
                            "The game didn't install. Try again.", err, err_sz);
}

/* Songs from Iridium's YouTube Music page wait on the internal storage while an
 * iPod runs, because the card is the iPod's then. Put them on the card and into
 * the library before one starts again; "update" is there when the owner asked for
 * that. What can't be added stays for the next start. */
#define YT_QUEUE "/data/iridium/ytmusic"
static void library_catch_up(struct panel *panel)
{
    char err[160];
    glob_t songs = { 0 };
    int waiting = glob(YT_QUEUE "/song.*/" "*.m4a", 0, NULL, &songs) == 0;

    globfree(&songs);
    if (access(YT_QUEUE "/update", F_OK) == 0)
        waiting = 1;
    if (!waiting || getenv("PODIUM_DISK_IMAGE") || access("/usr/bin/iridium-library", X_OK) != 0)
        return;
    unlink(YT_QUEUE "/update");
    if (!run_progress_cmd(panel, "YouTube Music", "library",
                          "IRIDIUM_LIBRARY_GUEST_STOPPED=1 /usr/bin/iridium-library add 2>&1",
                          "songs are still waiting", err, sizeof err))
        logline("library: %s", err);
}

/* The runner exited before its first frame because the selected build's
 * .rockbox folder is not complete on the drive. One restore from the internal
 * template is allowed per start. Returns 1 when the folder is now on the
 * drive, so the caller can start the guest again. */
static int rockbox_folder_restore(struct panel *panel, const char *root,
                                  int *tried)
{
    char err[256];

    if (*tried || g_mode != MODE_ROCKBOX || !g_guest_drive[0] ||
        getenv("PODIUM_DISK_IMAGE") || getenv("PODIUM_DISK") || access(VPOD_DRIVE_MAC, F_OK) == 0)
        return 0;
    if (!root)
        root = ".rockbox";
    *tried = 1;
    backlight_write(hal_wake_level());
    if (run_progress_cmd(panel, "Rockbox", "rockbox", "/usr/bin/iridium-rbensure --retry 2>&1",
                         "Rockbox folder didn't copy. Try again.", err, sizeof err)) {
        logline("rockbox: restored %s from internal storage; starting %s",
                root, g_os_name);
        return 1;
    }
    logline("rockbox: could not restore %s: %s", root, err);
    return 0;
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

/* Forget what the last guest drew, so the next one is judged on its own
 * frames. */
static void runtime_fresh(struct runtime *runtime)
{
    runtime->frame_seen = 0;
    runtime->visible_seen = 0;
    runtime->visible_frames = 0;
    runtime->first_frame_at = 0;
    runtime->last_frame_ms = 0;
    runtime->last_input_ms = 0;
    runtime->unanswered = 0;
    runtime->blank_logged = 0;
}

/* Start the iPod behind its boot screen ("Starting ...", "Restarting ...").
 * The screen is drawn first, because getting the card ready can take seconds.
 * When it can't start, the screen says why instead, in words the owner can
 * act on. Returns 1 when the iPod runs. */
static int guest_start(struct runtime *runtime, struct panel *panel, const char *doing)
{
    char heading[64];
    const char *runner = getenv("PODIUM_RUNNER") ? getenv("PODIUM_RUNNER") : DEFAULT_RUNNER;

    runtime_fresh(runtime);
    snprintf(heading, sizeof heading, "%s %s", doing, g_os_name);
    splash_render(panel, heading);
    hal.dark = 0;                       /* an iPod that restarts itself turns its light off first */
    backlight_write(hal_wake_level());
    library_catch_up(panel);
    start_problem.text[0] = 0;
    retry_requested = 0;
    if (access(runner, X_OK) != 0)
        start_refuse(IR_SYM_ALERT, "%s can't start\n\nPart of its software is missing from your Y2. "
                     "Install it again with Innioasis Updater.", g_os_name);
    else if (runner_start(runtime, panel) == 0)
        return 1;
    if (stop_requested)
        return 0;                       /* start_setup(): Iridium has it now */
    if (!start_problem.text[0])
        start_refuse(IR_SYM_ALERT, "%s didn't start\n\nTry again. If it keeps happening, turn your Y2 "
                     "off and on.", g_os_name);
    message_render(panel, start_problem.symbol, start_problem.text);
    return 0;
}

/* Whether the vPod drive answers now. */
static int drive_here(void)
{
    char drive[128];
    return drive_path(drive, sizeof drive) && drive_alive(drive);
}

#define EXTRAS_HANDOFF_FILE "/run/podium/extras-handoff"
#define GUEST_STOPPING_FILE "/run/podium/guest-stopping"

static int extras_handoff_requested;

static void write_guest_stopping_pid(void)
{
    char tmp[64];
    mkdir("/run/podium", 0755);
    snprintf(tmp, sizeof tmp, "%s.tmp", GUEST_STOPPING_FILE);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "%d\n", (int)getpid());
    if (fclose(f) == 0)
        rename(tmp, GUEST_STOPPING_FILE);
    else
        unlink(tmp);
}

static void write_oom_score_adj(int val)
{
    FILE *f = fopen("/proc/self/oom_score_adj", "w");
    if (f) {
        fprintf(f, "%d\n", val);
        fclose(f);
    }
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
    int guest_running = 0;
    int rockbox_folder_tried = 0;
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
        const char *rb = getenv("ROCKBOX_BUILD");
        if (rb && *rb) {
            static char tag[48];
            snprintf(tag, sizeof tag, "rockbox-%s", rb);
            snap_tag = tag;
        } else {
            snap_tag = "rockbox";
        }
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
            g_guest_enhance ? "Catmull-Rom, 0.3 definition, contrast and black level"
                            : "plain bilinear");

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
    headphones_publish();
    wheel_pad_start();
    /* A radio menu left by an earlier front end would still read the keys. */
    if (system("pkill -x podium-radio >/dev/null 2>&1") < 0)
        logline("radio: could not clear old menus");

    /* The guest's drive lives on the microSD card. A player whose card is out,
     * or whose card carries no drive yet, says so instead of booting an empty
     * iPod: the library, the identity and the guest's own writes all belong
     * on that drive (prepare_drive_before_guest). The guest owns the panel
     * from its first frame; until then its boot screen stays up. */
    if (!no_runner) {
        /* Keep the snapshot across starts so a first boot can resume where it
         * stopped. PODIUM_COLD_BOOT=1 discards it when the disk layout or the
         * runtime changed enough that the old state is not wanted. */
        if (getenv("PODIUM_COLD_BOOT")) {
            char snap[300];
            snprintf(snap, sizeof(snap), "%ssnap.bin", runtime.tmp);
            unlink(snap);
        }
        guest_running = guest_start(&runtime, &panel, "Starting");
        guest_started = time(NULL);
    } else
        splash_render(&panel, g_os_name);
    message_had_card = guest_running || no_runner || drive_here();

    write_oom_score_adj(-500);
    int test_fd = test_keys_open();
    while (!stop_requested) {
        struct pollfd pfds[MAX_INPUTS + 2];
        nfds_t nfds = 0;
        int test_idx = -1, fifo_idx = -1;
        int ready;

        if (access(EXTRAS_HANDOFF_FILE, F_OK) == 0) {
            unlink(EXTRAS_HANDOFF_FILE);
            extras_handoff_requested = 1;
            write_guest_stopping_pid();
            logline("handoff: releasing panel immediately for Iridium Get More");
            presenter_stop();
            iwp_close(&wheel_pad);
            wheel_pad_on = 0;
            inputs_close(&inputs);
            panel_close(&panel);
            stop_requested = 1;
            break;
        }

        if (seconds > 0) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - started.tv_sec >= seconds)
                break;
        }

        /* No iPod runs and a message says why. The centre button tries again,
         * and so does putting a card in. */
        if (!no_runner && !guest_running && !runtime.started) {
            static long long look_ms;
            if (message_moved && last_screen.valid && last_screen.symbol >= 0)
                message_render(&panel, last_screen.symbol, last_screen.text);
            message_moved = 0;
            if (now_ms() >= look_ms) {
                int here = drive_here();
                look_ms = now_ms() + 1000;
                if (here && !message_had_card) {
                    logline("storage: vPod drive appeared; starting the guest");
                    retry_requested = 1;
                }
                message_had_card = here;
            }
            if (retry_requested) {
                rockbox_folder_tried = 0;
                guest_running = guest_start(&runtime, &panel, "Starting");
                guest_started = time(NULL);
            }
        }

        /* A Rockbox start whose .rockbox folder is not ready exits at once
         * instead of booting on another build's files. Say why, so the owner
         * sees what to reinstall rather than a timeout. */
        if (guest_running && !runtime.frame_seen) {
            splash_tick(&panel, &runtime, guest_running);
            int code = runner_exit_early(&runtime);
            if (code) {
                guest_running = 0;
                if (code == 78) {
                    const char *root = ".rockbox";
                    logline("rockbox: %s is not complete on the vPod drive; not starting %s",
                            root, g_os_name);
                    if (rockbox_folder_restore(&panel, root, &rockbox_folder_tried)) {
                        clear_runner_snapshots(runtime.tmp);
                        last_percent = -1;
                        last_state = 0;
                        guest_running = guest_start(&runtime, &panel, "Starting");
                        guest_started = time(NULL);
                        continue;
                    }
                    message_show(&panel, IR_SYM_ALERT, "%s isn't on this card\n\nPress {BACK}, then choose "
                                 "Settings > Software Update to install it.", g_os_name);
                } else {
                    logline("runner: exited (%d) before its first frame", code);
                    message_show(&panel, IR_SYM_ALERT, "%s didn't start\n\nTry again. If it keeps "
                                 "happening, turn your Y2 off and on.", g_os_name);
                }
            }
        }

        /* A guest that has not presented a frame within the limit is stopped
         * before it can pin the CPU indefinitely. The last status screen stays
         * on the panel and names the runtime log for diagnosis. */
        if (guest_running && !runtime.frame_seen && boot_timeout > 0 &&
            time(NULL) - guest_started >= boot_timeout) {
            logline("runner: no frame after %d s; stopping the guest", boot_timeout);
            runner_stop(&runtime);
            guest_running = 0;
            message_show(&panel, IR_SYM_ALERT, "%s didn't start\n\nTry again. If it keeps happening, "
                         "turn your Y2 off and on.", g_os_name);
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
                    message_show(&panel, IR_SYM_ALERT, "%s stopped\n\nSomething went wrong and it was "
                                 "stopped to protect your music.", g_os_name);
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
            static long long wedge_gt, wedge_disk;
            static time_t wedge_disk_moved;
            static int wedge_hits, wedge_deaf_hits, wedge_restarts;
            static int wedge_cold_tried;   /* one reset boot per front end */
            time_t wedge_now = time(NULL);
            if (wedge_pid != runtime.pid) {   /* a new guest starts clean */
                wedge_pid = runtime.pid;
                wedge_at = wedge_now;
                wedge_cpu = proc_cpu_ticks(runtime.pid);
                wedge_log = runner_log_size();
                wedge_gt = runner_guest_ms(&wedge_disk);
                wedge_disk_moved = wedge_now;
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
                long long disk;
                long long gt = runner_guest_ms(&disk);
                if (disk != wedge_disk) {
                    wedge_disk = disk;
                    wedge_disk_moved = wedge_now;
                }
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
                /* A guest that took a row of keys and drew nothing is deaf even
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
                int working = usb_disk_ready || usb_bridge_active(wedge_now) ||
                    wedge_now - wedge_disk_moved < WEDGE_DISK_QUIET_S;
                int deaf = awake && idle_ms >= WEDGE_IDLE_S * 1000 &&
                    wedge_input_ignored(runtime.unanswered,
                                        runtime.last_input_ms, runtime.last_frame_ms,
                                        now_ms(), wedge_silent_s() * 1000, working);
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
                        message_show(&panel, IR_SYM_ALERT, "%s keeps stopping\n\nTry again. If it keeps "
                                     "happening, turn your Y2 off and on.", g_os_name);
                    } else {
                        /* Warm restart: the snapshots hold the guest's RAM,
                         * so its unsaved settings survive the recovery. */
                        runner_stop(&runtime);
                        guest_running = guest_start(&runtime, &panel, "Restarting");
                        guest_started = time(NULL);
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
                logline("thermal: %d mC for %d samples; stopping the guest", mc, hot_hits);
                runner_stop(&runtime);
                guest_running = 0;
                hot_hits = 0;
                message_show(&panel, IR_SYM_ALERT, "Your Y2 is too hot\n\n%s is stopped so it can cool "
                             "down. Try again in a few minutes.", g_os_name);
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
                logline("storage: the vPod drive disappeared; stopping the guest");
                runner_stop(&runtime);
                guest_running = 0;
                unlink(VPOD_DRIVE_FILE);
                unlink(VPOD_DRIVE_IN_USE);
                unlink(VPOD_DRIVE_MAC);
                unlink(VPOD_DRIVE_BOOT);
                start_setup("the card was taken out");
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
            int input_count = inputs.count;
            for (int i = 0; i < input_count; i++) {
                if (pfds[i].revents & POLLIN)
                    inputs_read_fd(inputs.fd[i], &runtime);
            }
            /* A removed evdev node reports POLLHUP/POLLERR/POLLNVAL on every
             * poll. Drop it before the fifo path can poll the inputs again, or
             * the main loop spins at full speed and starves the guest audio. */
            for (int i = input_count - 1; i >= 0; i--) {
                if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
                    inputs_remove(&inputs, i);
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
        power_hold_poll(&runtime, &panel, surface);
        radio_poll(&runtime, &panel, surface);
        /* FM Radio: the Quick Menu (or a guest plugin) asks for the Iridium
         * player. Ask, stop the guest, play, and start the guest again. */
        if (access(FM_REQUEST_FILE, F_OK) == 0 && radio.pid <= 0 && !radio.requested) {
            struct input_event flush[32];
            unlink(FM_REQUEST_FILE);
            if (!iridium_overlay_allowed(hal.held) || access(RADIO_TOOL, X_OK) != 0) {
                logline("fm: request ignored (hold is on or podium-radio is missing)");
            } else {
                int was_running = runtime.started && guest_running;
                backlight_write(hal_wake_level());
                if (wheel_pad_on) {
                    iwp_close(&wheel_pad);
                    wheel_pad_on = 0;
                }
                presenter_quiesce();
                logline("fm: radio requested; asking");
                if (fm_confirm_dialog()) {
                    if (was_running) {
                        logline("fm: stopping the guest for the radio");
                        runner_stop(&runtime);
                        guest_running = 0;
                    }
                    fm_player_run();
                    /* Keys pressed in the player must not reach the restarted guest. */
                    for (int i = 0; i < inputs.count; i++)
                        while (read(inputs.fd[i], flush, sizeof flush) > 0)
                            ;
                    if (was_running && !stop_requested) {
                        clear_runner_snapshots(runtime.tmp);
                        last_percent = -1;
                        last_state = 0;
                        guest_running = guest_start(&runtime, &panel, "Restarting");
                        guest_started = time(NULL);
                        logline("fm: radio finished; guest restarted");
                    } else if (!was_running) {
                        hal.wake_until_ms = now_ms() + hal_wake_ms();
                        backlight_write(hal_wake_level());
                        audio_route_apply(&runtime, 1);
                    }
                    wheel_pad_start();
                } else {
                    logline("fm: start cancelled");
                    for (int i = 0; i < inputs.count; i++)
                        while (read(inputs.fd[i], flush, sizeof flush) > 0)
                            ;
                    hal.wake_until_ms = now_ms() + hal_wake_ms();
                    backlight_write(hal_wake_level());
                    if (runtime.frame_seen || !last_screen.valid)
                        panel_present_surface(&panel, surface);
                    else if (last_screen.symbol < 0)
                        splash_render(&panel, last_screen.text);
                    else
                        message_render(&panel, last_screen.symbol, last_screen.text);
                    audio_route_apply(&runtime, 1);
                    wheel_pad_start();
                }
            }
        }
        /* A game comes over Wi-Fi: offline, the network list opens over the
         * running iPod first, and the request ends if none is chosen. */
        int game_ready = game.requested && radio.pid <= 0 && !radio.requested;
        if (game_ready && !game.asked_wifi && !iridium_online()) {
            game.asked_wifi = 1;
            game_ready = 0;
            radio.requested = 4;                /* pages[3] */
        } else if (game_ready && game.asked_wifi && !iridium_online()) {
            logline("games: no network was chosen; request dropped");
            game.requested = game.asked_wifi = game_ready = 0;
        }
        if (game_ready) {
            game.requested = game.asked_wifi = 0;
            if (runtime.started && guest_running && iridium_overlay_allowed(hal.held)) {
                logline("games: install requested by the guest");
                backlight_write(hal_wake_level());
                runner_stop(&runtime);
                guest_running = 0;
                char install_err[160] = "";
                int installed = run_game_installer(&panel, install_err,
                                                   sizeof install_err);
                if (installed) {
                    logline("games: install finished; restarting the guest");
                } else {
                    logline("games: install failed: %s",
                            install_err[0] ? install_err : "unknown error");
                    struct ir_canvas c = { ui_back, UI_W, UI_H };
                    ir_sky_message(&c, "iPod", IR_SYM_ALERT, install_err);
                    panel_present_ui(&panel);
                    for (int w = 0; w < 30 && !stop_requested; w++)
                        usleep(100000);
                }
                if (!stop_requested) {
                    clear_runner_snapshots(runtime.tmp);
                    last_percent = -1;
                    last_state = 0;
                    guest_running = guest_start(&runtime, &panel, "Restarting");
                    guest_started = time(NULL);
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
                char apply_err[160];
                logline("runner: restart requested from the Quick Menu");
                backlight_write(hal_wake_level());
                runner_stop(&runtime);
                if (access("/data/iridium/staged", F_OK) == 0 &&
                    !run_game_installer(&panel, apply_err, sizeof apply_err))
                    logline("runner: get-more apply failed: %s", apply_err);
                last_percent = -1;
                last_state = 0;
                guest_running = guest_start(&runtime, &panel, "Restarting");
                guest_started = time(NULL);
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

        int status = 0;
        if (runtime.started && waitpid(runtime.pid, &status, WNOHANG) == runtime.pid) {
            guest_clicker_active_clear();
            runner_ended(&runtime);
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
                last_percent = -1;
                last_state = 0;
                guest_running = guest_start(&runtime, &panel, "Restarting");
                guest_started = time(NULL);
                continue;
            }
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                logline("runner: guest powered off cleanly; returning to selector");
                stop_requested = 1;
                continue;
            }
            /* The runner can exit before the loop's early check runs, so the
             * fork-root exit is handled here too; otherwise it fell through to
             * the generic error and never restored the build's folder. */
            if (!runtime.frame_seen && WIFEXITED(status) &&
                WEXITSTATUS(status) == 78) {
                const char *root = ".rockbox";
                logline("rockbox: %s is not complete on the vPod drive; not starting %s",
                        root, g_os_name);
                if (rockbox_folder_restore(&panel, root, &rockbox_folder_tried)) {
                    clear_runner_snapshots(runtime.tmp);
                    last_percent = -1;
                    last_state = 0;
                    guest_running = guest_start(&runtime, &panel, "Starting");
                    guest_started = time(NULL);
                    continue;
                }
                backlight_write(hal_wake_level());
                message_show(&panel, IR_SYM_ALERT, "%s isn't on this card\n\nPress {BACK}, then choose "
                             "Settings > Software Update to install it.", g_os_name);
                continue;
            }
            logline("runner: exited (status 0x%x); returning to selector", status);
            if (!runtime.frame_seen) {
                backlight_write(hal_wake_level());
                message_show(&panel, IR_SYM_ALERT, "%s didn't start\n\nTry again. If it keeps happening, "
                             "turn your Y2 off and on.", g_os_name);
            }
            /* A guest that died before its first frame is a failed start, not
             * a reason to take the panel down. Stopping here left the player
             * dark at 20:07Z: the conduit exits when its emulator does, so a
             * boot-timeout kill ended the whole stack. Keep the error screen
             * up; its buttons start again or return to the selector, and a real
             * wedge is handled by the clock and input guards above. */
            if (!no_runner && runtime.frame_seen) {
                /* An unexpected end must not lead to the Iridium selector: the
                 * iPod starts again behind its own start screen. A clean
                 * power-off and the Quick Menu's Shut down iPod do lead there. */
                logline("runner: guest exited; starting it again");
                guest_running = guest_start(&runtime, &panel, "Restarting");
                guest_started = time(NULL);
                continue;
            }
        }
        if (!runtime.started && no_runner)
            continue;
    }

    if (!extras_handoff_requested) {
        presenter_stop();
        capture_frame(&panel, capture);
        iwp_close(&wheel_pad);
        wheel_pad_on = 0;
    }
    runner_write(&runtime, "mcbpf&", 6);
    runner_stop(&runtime);
    if (!extras_handoff_requested) {
        inputs_close(&inputs);
        backlight_write(hal_wake_level());
        if (panel.fd >= 0)
            ioctl(panel.fd, FBIOBLANK, FB_BLANK_UNBLANK);
        panel_close(&panel);
    }
    free(surface);
    if (access("/usr/bin/iridium-vpod", X_OK) == 0)
        system("/usr/bin/iridium-vpod screenshots >/dev/null 2>&1");
    if (extras_handoff_requested)
        unlink(GUEST_STOPPING_FILE);
    logline("podium-emulator: stopped");
    return 0;
}
