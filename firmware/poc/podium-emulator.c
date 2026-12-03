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
 *   - It deliberately does not decode or play audio. The guest's PCM output is
 *     discarded; routing it to the codec is a separate piece of work.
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
#include <poll.h>
#include <pthread.h>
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
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "iridium-brightness.h"
#include "iridium-click.h"
#include "iridium-gpu.h"
#include "podium-config.h"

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
enum guest_mode { MODE_IPOD, MODE_ROCKBOX };
static enum guest_mode g_mode = MODE_IPOD;
/* The Rockbox build: its image and snapshot directory. The stock build uses
 * ROCKBOX_IMAGE and ROCKBOX_TMP; a build <id> uses /data/podium/rb/<id>/
 * rockbox.bin, its own snapshot directory, and its own /.rockbox-<id>
 * folder on the vPod drive (the runtime shows it to the build as /.rockbox,
 * ROCKBOX_ROOT). */
static char g_rockbox_image[128] = ROCKBOX_IMAGE;
static char g_rockbox_tmp[128] = ROCKBOX_TMP;
static void logline(const char *fmt, ...);   /* the front end's log (defined below) */

/* Read the selected guest from PODIUM_MODE or MODE_FILE ("rockbox" selects
 * Rockbox; anything else, or nothing, the iPod software). */
static void mode_read(void)
{
    char text[64] = {0};
    const char *env = getenv("PODIUM_MODE");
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
    g_mode = strncmp(text, "rockbox", 7) == 0 ? MODE_ROCKBOX : MODE_IPOD;
    if (g_mode == MODE_ROCKBOX && text[7] == ':' && text[8]) {
        const char *id = text + 8;
        char image[128], root[64];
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
        snprintf(g_rockbox_image, sizeof(g_rockbox_image), "%s", image);
        snprintf(g_rockbox_tmp, sizeof(g_rockbox_tmp), "/data/podium/run/rockbox-%s/", id);
        snprintf(root, sizeof(root), ".rockbox-%s", id);
        setenv("ROCKBOX_ROOT", root, 1);     /* inherited by the runtime */
        logline("mode: Rockbox build %s", id);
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
/* Image patches for the installed iPod firmware (runtime IMAGE_PATCHES). */
#define DEFAULT_PATCHES "/data/podium/guest/osos.patches"
/* A snapshot (snap.bin, guest-dram.bin in the runtime's temporary folder)
 * resumes the guest's memory at the point it was stopped, and that memory
 * holds the guest's own idea of the disk: its cached library index and its
 * settings. If something else wrote the drive while the guest was not
 * running — a sync from the desktop or from USB disk mode — resuming that
 * memory makes the guest save the older index back over the newer one, which
 * looks to the user like a lost library and lost settings after a restart.
 * The fix is to keep the snapshot only while it is newer than the drive: a
 * snapshot saved after the guest's own last write is a real resume, one
 * older than the drive is stale and is thrown away so the guest cold boots
 * and reads what is actually there. Returns 1 when a snapshot was dropped. */
static int drop_stale_snapshot(const char *tmp, const char *drive) {
    char snap[4096];
    struct stat st_snap, st_drive;
    int dropped = 0;

    if (!tmp || !drive || getenv("PODIUM_RESUME")) return 0;
    snprintf(snap, sizeof snap, "%s/snap.bin", tmp);
    if (stat(snap, &st_snap) != 0 || stat(drive, &st_drive) != 0) return 0;
    if (st_drive.st_mtime <= st_snap.st_mtime) return 0;
    unlink(snap);
    snprintf(snap, sizeof snap, "%s/guest-dram.bin", tmp);
    if (unlink(snap) == 0) dropped = 1;
    snprintf(snap, sizeof snap, "%s/snap.bin.tmp", tmp);
    unlink(snap);
    return dropped;
}

/* Read the vPod drive's path from VPOD_DRIVE_FILE into out. Returns 1 when
 * there is a drive. */
static int drive_path(char *out, size_t size)
{
    FILE *f = fopen(VPOD_DRIVE_FILE, "re");
    int ok = 0;

    if (f) {
        if (fgets(out, (int)size, f)) {
            out[strcspn(out, "\r\n")] = 0;
            ok = out[0] != 0;
        }
        fclose(f);
    }
    return ok;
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

/* One horizontal or vertical source sample: two neighbours and the weight of
 * the second neighbour in 16.16 fixed point. */
struct tap {
    int first;
    int second;
    uint32_t weight;
};

/* The mapped panel. Pixels are XRGB8888; only the low 24 bits are meaningful. */
struct panel {
    int fd;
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
    struct tap x_taps[480];
    struct tap y_taps[360];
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
    pid_t audio_pid;        /* the ALSA sink process, or 0 when there is none */
    int audio_read_fd;      /* the read end of the guest's PCM pipe, kept for re-routing */
    char audio_device[160]; /* the ALSA PCM the sink plays to now */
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



/* One 5x7 glyph: seven rows, five pixels each, bit 4 is the leftmost pixel. */
struct glyph {
    char ch;
    uint8_t rows[7];
};

/* Only the characters the status screen needs. Keeping the table small avoids
 * pulling a font library into a static binary. */
static const struct glyph FONT[] = {
    {' ', {0, 0, 0, 0, 0, 0, 0}},
    {'-', {0, 0, 0, 0x1F, 0, 0, 0}},
    {'.', {0, 0, 0, 0, 0, 0x0C, 0x0C}},
    {':', {0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0}},
    {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
    {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}},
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

/* Compose an XRGB8888 value from 8-bit channels. */
static uint32_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

/* Clip a source rectangle and fill it with one colour. */
static void source_fill(struct surface *surface, int x, int y, int w, int h,
                        uint32_t colour)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > SOURCE_WIDTH)
        w = SOURCE_WIDTH - x;
    if (y + h > SOURCE_HEIGHT)
        h = SOURCE_HEIGHT - y;
    if (w <= 0 || h <= 0)
        return;

    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            surface->source[row * SOURCE_WIDTH + col] = colour;
}

/* Return the glyph for a character, or NULL for unsupported input. */
static const struct glyph *glyph_for(char ch)
{
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    for (size_t i = 0; i < sizeof(FONT) / sizeof(FONT[0]); i++)
        if (FONT[i].ch == ch)
            return &FONT[i];
    return NULL;
}

/* Draw one character at an integer scale. */
static void draw_char(struct surface *surface, int x, int y, char ch, int scale,
                      uint32_t colour)
{
    const struct glyph *g = glyph_for(ch);

    if (!g)
        return;
    for (int row = 0; row < 7; row++)
        for (int col = 0; col < 5; col++)
            if (g->rows[row] & (1 << (4 - col)))
                source_fill(surface, x + col * scale, y + row * scale,
                            scale, scale, colour);
}

/* Draw a NUL-terminated string and return the x position after it. */
static int draw_text(struct surface *surface, int x, int y, const char *text,
                     int scale, uint32_t colour)
{
    for (const char *c = text; *c; c++) {
        draw_char(surface, x, y, *c, scale, colour);
        x += 6 * scale;
    }
    return x;
}

/* Build the horizontal or vertical sample table for a 1.5x scale. The source
 * coordinate is (4*i - 1) / 6 for destination pixel i, clamped at the edges. */
static void build_taps(struct tap *taps, int destination, int source)
{
    for (int i = 0; i < destination; i++) {
        long fixed = ((long)(4 * i - 1) * 65536) / 6;
        long maximum = (long)(source - 1) << 16;

        if (fixed < 0)
            fixed = 0;
        if (fixed > maximum)
            fixed = maximum;
        taps[i].first = (int)(fixed >> 16);
        taps[i].weight = (uint32_t)(fixed & 0xffff);
        taps[i].second = taps[i].first + 1 < source ? taps[i].first + 1
                                                    : taps[i].first;
    }
}

/* Blend two XRGB8888 colours; weight is the fraction of b in 16.16. */
static uint32_t lerp(uint32_t a, uint32_t b, uint32_t weight)
{
    uint32_t inverse = 65536 - weight;
    uint32_t r = ((((a >> 16) & 0xff) * inverse) +
                  (((b >> 16) & 0xff) * weight)) >> 16;
    uint32_t g = ((((a >> 8) & 0xff) * inverse) +
                  (((b >> 8) & 0xff) * weight)) >> 16;
    uint32_t bl = (((a & 0xff) * inverse) + ((b & 0xff) * weight)) >> 16;

    return (r << 16) | (g << 8) | bl;
}

/* Bilinearly scale one guest frame into the mapped panel in two passes. The
 * horizontal pass writes 480x240 rows; the vertical pass blends those rows into
 * 480x360. */
static void scale_frame(struct panel *panel, struct surface *surface)
{
    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        const uint32_t *source_row = surface->source + y * SOURCE_WIDTH;
        uint32_t *scaled_row = surface->intermediate + y * panel->width;

        for (int x = 0; x < panel->width; x++) {
            const struct tap *tx = &surface->x_taps[x];
            scaled_row[x] = lerp(source_row[tx->first], source_row[tx->second],
                                 tx->weight);
        }
    }

    for (int y = 0; y < panel->height; y++) {
        const struct tap *ty = &surface->y_taps[y];
        const uint32_t *row0 = surface->intermediate + ty->first * panel->width;
        const uint32_t *row1 = surface->intermediate + ty->second * panel->width;
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * panel->stride);
        uint32_t w8 = (ty->weight + 128u) >> 8;
        int x = 0;

        if (w8 == 0) {
            memcpy(out, row0, (size_t)panel->width * 4u);
            continue;
        }
        if (w8 >= 256) {
            memcpy(out, row1, (size_t)panel->width * 4u);
            continue;
        }
#ifdef __ARM_NEON
        uint16x8_t v_w = vdupq_n_u16((uint16_t)w8);
        uint16x8_t v_inv = vdupq_n_u16((uint16_t)(256u - w8));
        for (; x + 4 <= panel->width; x += 4) {
            uint8x16_t a = vld1q_u8((const uint8_t *)(row0 + x));
            uint8x16_t b = vld1q_u8((const uint8_t *)(row1 + x));
            uint16x8_t lo = vaddq_u16(vmulq_u16(vmovl_u8(vget_low_u8(a)), v_inv),
                                      vmulq_u16(vmovl_u8(vget_low_u8(b)), v_w));
            uint16x8_t hi = vaddq_u16(vmulq_u16(vmovl_u8(vget_high_u8(a)), v_inv),
                                      vmulq_u16(vmovl_u8(vget_high_u8(b)), v_w));
            vst1q_u8((uint8_t *)(out + x),
                     vcombine_u8(vshrn_n_u16(lo, 8), vshrn_n_u16(hi, 8)));
        }
#endif
        for (; x < panel->width; x++)
            out[x] = lerp(row0[x], row1[x], ty->weight);
    }
}

/* Open and map the panel. Only 32-bit XRGB8888 is accepted because that is
 * what the Y2 exposes; a mismatch is reported instead of drawing garbage. */
static int panel_open(struct panel *panel, const char *path)
{
    struct fb_fix_screeninfo fix;

    memset(panel, 0, sizeof(*panel));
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

    var.activate = FB_ACTIVATE_NOW;
    if (ioctl(panel->fd, FBIOPAN_DISPLAY, &var) < 0)
        logline("panel: pan failed: %s", strerror(errno));
}

/* Present a fully composed XRGB surface.  The GPU path is used when it is
 * available; otherwise this is exactly the old CPU scaler plus fbdev pan. */
static void panel_present_surface(struct panel *panel, struct surface *surface)
{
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

    if (panel->gpu &&
        iridium_gpu_present_565(panel->gpu, rgb,
                                SOURCE_WIDTH, SOURCE_HEIGHT) == 0) {
        gpu_used = 1;
    } else {
        if (panel->gpu) {
            logline("gpu: guest present failed; reverting to CPU scaler");
            iridium_gpu_close(panel->gpu);
            panel->gpu = NULL;
        }
        scale_frame(panel, surface);
        panel_present(panel);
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
    if (panel->mapping)
        munmap(panel->mapping, panel->mapping_bytes);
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

/* Draw the 320x240 status screen shown while no guest frame has arrived. */
static void splash_render(struct panel *panel, struct surface *surface,
                          const char *title, const char *line1,
                          const char *line2, int progress)
{
    presenter_quiesce();
    source_fill(surface, 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT, rgb(0, 0, 0));
    source_fill(surface, 0, 0, SOURCE_WIDTH, 4, rgb(240, 240, 240));
    source_fill(surface, 0, SOURCE_HEIGHT - 4, SOURCE_WIDTH, 4,
                rgb(240, 240, 240));

    draw_text(surface, 20, 24, title, 3, rgb(255, 255, 255));
    draw_text(surface, 20, 80, line1, 2, rgb(180, 190, 205));
    draw_text(surface, 20, 108, line2, 2, rgb(180, 190, 205));

    /* A simple bar makes progress visible without implying a real percentage:
     * it advances with elapsed time, not with guest work. */
    if (progress >= 0) {
        int width = SOURCE_WIDTH - 40;
        int filled = width * progress / 100;

        source_fill(surface, 20, 160, width, 12, rgb(40, 45, 55));
        if (filled > 0)
            source_fill(surface, 20, 160, filled, 12, rgb(120, 200, 140));
        draw_text(surface, 20, 188, "RETAILOS", 2, rgb(120, 200, 140));
    }
    panel_present_surface(panel, surface);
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

/* ---- Radio menu ----
 *
 * Bluetooth, Wi-Fi and the audio output are Linux functions with a Linux
 * menu (podium-radio). The guest asks for it with a hypercall, which the
 * runtime passes on as FRAMEOUT_EVENT_RADIO; Left and Right held together
 * open it from any screen as well. While it is open the guest keeps running
 * (music goes on), its frames are taken but not drawn, and the keys go to
 * the menu, which reads the input devices itself. When it closes the last
 * guest frame is drawn again and the audio route is re-read. */
#define RADIO_TOOL "/usr/bin/podium-radio"
static struct {
    pid_t pid;              /* the open menu, or 0 */
    int requested;          /* the page asked for + 1, or 0 */
    int left_down, right_down;
} radio;

/* A rising backlight change must stay unchanged this long before it is
 * applied, so a firmware control loop cannot strobe the panel. */
#define BL_ON_SETTLE_MS 250

static struct {
    int held;                /* the guest's hold switch is on (toggled by Power) */
    int dark;                /* held and the wake period is over: backlight off */
    long long wake_until_ms; /* while held, light the panel until this time */
    unsigned guest_level;    /* the guest's last backlight level (0-32) */
    int headphones;          /* 1 if a plug is in the headphone jack */
    int force_route;         /* Music plays on: 0 the jack decides, 1 speaker, 2 headphones */
    int route_dirty;         /* the pin switches must be rewritten */
    uint32_t attenuation;    /* the guest's codec attenuation in cB, or HAL_MUTE */
    int volume_dirty;        /* Master must be rewritten */
    long long volume_at_ms;  /* when Master was last written */
    unsigned bl_pending;     /* a rising level waiting to settle, 0 if none */
    long long bl_since_ms;   /* when that level arrived */
} hal = { 0, 0, 0, 32, 0, 0, 1, 0, 1, 0, 0, 0 };

/* How long the panel stays lit after Power toggles hold on, or after Center
 * is pressed while held, before the backlight turns off to save power. */
#define HOLD_WAKE_MS 5000

/* 1 when the music goes to the headphone pin: the choice in Music plays on
 * when one was made, else the jack. */
static int hal_on_headphones(void)
{
    return hal.force_route ? hal.force_route == 2 : hal.headphones;
}

/* Write a backlight level (0 = off, 1-32) to the panel. */
static void backlight_write(unsigned level)
{
    int fd = open(BACKLIGHT_PATH, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        char text[8];
        /* The owner's Brightness setting scales every level the guest asks
         * for (iridium-brightness.h); 0 stays dark. */
        level = brightness_scale(level > 32 ? 32u : level);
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

/* Run amixer on card 0 with up to three arguments and wait for it. Failures
 * are logged once per call and otherwise ignored: audio routing must never
 * stop the display or the guest. */
static void amixer3(const char *a, const char *b, const char *c)
{
    pid_t pid = fork();

    if (pid < 0)
        return;
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
        }
        execl(AMIXER, "amixer", "-q", "-c", "0", "sset", a, b, c, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) == pid && (!WIFEXITED(status) || WEXITSTATUS(status) != 0))
        logline("audio: amixer sset %s %s %s failed", a, b, c ? c : "");
}

/* Apply pending routing and volume changes. Call from the main loop; it does
 * nothing while there is nothing to change or the volume period has not
 * passed. Routing is applied before volume so the new pin gets its own
 * ceiling. */
static void hal_poll(void)
{
    if (radio.pid > 0)                   /* the radio menu keeps the panel lit */
        goto audio;
    if (hal.bl_pending && now_ms() - hal.bl_since_ms >= BL_ON_SETTLE_MS) {
        uint32_t level = hal.bl_pending;
        hal.bl_pending = 0;
        if (!hal.dark && level != hal.guest_level) {
            hal.guest_level = level;
            backlight_write(level);
        }
    }
    if (hal.held && !hal.dark && now_ms() >= hal.wake_until_ms) {
        hal.dark = 1;                    /* the wake period ended: lights off */
        backlight_write(0);
    }
audio:
    if (hal.route_dirty) {
        hal.route_dirty = 0;
        amixer3("Speaker", hal_on_headphones() ? "off" : "on", NULL);
        amixer3("Headphone", hal_on_headphones() ? "on" : "off", NULL);
        logline("audio: output %s%s", hal_on_headphones() ? "headphones" : "speaker",
                hal.force_route ? " (chosen in Music plays on)" : "");
        hal.volume_dirty = 1;
        hal.volume_at_ms = 0;
    }
    if (hal.volume_dirty && now_ms() - hal.volume_at_ms >= HAL_VOLUME_PERIOD_MS) {
        char db[32];
        hal.volume_dirty = 0;
        hal.volume_at_ms = now_ms();
        if (hal.attenuation == HAL_MUTE || hal.attenuation >= HAL_VOLUME_FLOOR_CDB) {
            amixer3("Master", "0", NULL);
            logline("audio: guest volume at the bottom step; Master muted");
            return;
        }
        int cdb = -(int)hal.attenuation;
        /* Centibels to "[-]D.DdB": 100 cB is 1 dB, so the value is first
         * reduced to tenths of a decibel. The sign is written separately so
         * values between -1 and 0 dB keep it. */
        int db10 = abs(cdb) / 10;
        snprintf(db, sizeof(db), "%s%d.%ddB", cdb < 0 ? "-" : "", db10 / 10, db10 % 10);
        /* "--" keeps amixer from reading a negative level as an option. */
        amixer3("Master", "--", db);
        logline("audio: guest volume %u cB -> Master %s", hal.attenuation, db);
    }
}

/* Handle one runtime event from the frame pipe. */
static void hal_event(uint16_t kind, uint32_t value)
{
    if (kind == FRAMEOUT_EVENT_VOLUME) {
        uint32_t left = value & 0xffff, right = value >> 16;
        /* Both channels move together in the iPod UI; use the quieter one so
         * a balance difference can never make the output louder. */
        uint32_t att = (left == HAL_MUTE && right == HAL_MUTE) ? HAL_MUTE
                       : (left > right ? left : right);
        if (att != hal.attenuation) {
            hal.attenuation = att;
            hal.volume_dirty = 1;
        }
    } else if (kind == FRAMEOUT_EVENT_RADIO) {
        if (!radio.pid)
            radio.requested = (int)(value > 2 ? 0 : value) + 1;
    } else if (kind == FRAMEOUT_EVENT_BACKLIGHT) {
        uint32_t level = value > 32 ? 32u : value;
        /* The Linux radio menu owns the panel and the keys: the guest gets
         * no input meanwhile, so its idle timer runs out and it asks for
         * the light to go off. Obeying would leave a dark screen nobody can
         * wake (the keys go to the menu). Remember the level, apply nothing;
         * radio_poll() lights the panel for the menu. */
        if (radio.pid > 0) {
            hal.bl_pending = 0;
            hal.guest_level = level;
            return;
        }
        /* Turning the light off is immediate: a locked or timed-out screen
         * must never stay lit. Turning it on must be settled first. Firmware
         * that toggles its own backlight faster than the eye can follow (a
         * control loop fighting the hold switch) would otherwise strobe the
         * panel, so a rising change is held back for BL_ON_SETTLE_MS and only
         * applied if no newer change replaced it. */
        if (level == 0 || hal.dark) {
            hal.bl_pending = 0;
            hal.guest_level = level;
            if (!hal.dark)
                backlight_write(0);
            return;
        }
        if (level == hal.guest_level && !hal.bl_pending)
            return;
        hal.bl_pending = level;
        hal.bl_since_ms = now_ms();
    }
}

/* Presses of Power closer together than this are one press (contact bounce
 * and accidental double taps would otherwise toggle hold twice). */
#define POWER_DEBOUNCE_MS 300

/* Power was pressed. Three cases, so that a dark device is never unlocked by
 * accident:
 *   - locked and dark: light the panel for HOLD_WAKE_MS, stay locked;
 *   - locked and lit: unlock at once;
 *   - unlocked: lock; the panel stays lit for HOLD_WAKE_MS, then goes dark.
 * Returns the byte to send to the guest: 'L' (hold on) or 'U' (hold off) set
 * the switch absolutely, so the front end and the guest cannot drift apart;
 * 0 when the guest is not told anything (a wake, or a bounced press). */
static char hal_power_pressed(void)
{
    static long long last_ms;
    long long now = now_ms();

    if (now - last_ms < POWER_DEBOUNCE_MS)
        return 0;
    last_ms = now;
    if (hal.held && hal.dark) {          /* first press on a dark, locked device: wake only */
        hal.dark = 0;
        hal.wake_until_ms = now + HOLD_WAKE_MS;
        backlight_write(hal.guest_level ? hal.guest_level : 32);
        logline("hold: wake");
        return 0;
    }
    hal.held = !hal.held;
    hal.dark = 0;
    hal.wake_until_ms = now_ms() + HOLD_WAKE_MS;
    backlight_write(hal.guest_level ? hal.guest_level : 32);
    logline("hold: %s", hal.held ? "on" : "off");
    return hal.held ? 'L' : 'U';
}

/* A new guest is starting: the switch starts off on both sides. */
static char hal_hold_reset(void)
{
    hal.held = 0;
    hal.dark = 0;
    return 'U';
}

/* A button was pressed while held: wake the panel for another HOLD_WAKE_MS so
 * the iPod's hold or charging screen is visible. The wheel does not wake it,
 * so a brushed wheel cannot keep a locked device lit. */
static void hal_held_key(void)
{
    if (!hal.held)
        return;
    hal.dark = 0;
    hal.wake_until_ms = now_ms() + HOLD_WAKE_MS;
    backlight_write(hal.guest_level ? hal.guest_level : 32);
}

/* ---- Leaving a guest ----
 *
 * Holding Menu for LEAVE_HOLD_MS leaves the running system and returns to
 * the boot selector. The conduit waits for this program to exit and then
 * shows the selector again, so the same gesture works for every mode.
 *
 * Menu is the guest's own "back" button, so the press is still delivered;
 * the cost of the gesture is at most one extra back step before the screen
 * changes. A hold is used because a tap must stay instant for navigation.
 */
#define LEAVE_HOLD_MS 2000

static long long menu_down_ms;   /* when Menu went down, 0 when it is up */
static int key_trace = -1;       /* PODIUM_KEY_TRACE: log every key event */
static int vol_invert = -1;      /* /data/podium/vol-invert or PODIUM_VOL_INVERT=1 */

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

/* Leave the guest once Menu has been held long enough. Called from the main
 * loop, which polls input every 50 ms. */
static void leave_poll(void)
{
    if (menu_down_ms && now_ms() - menu_down_ms >= LEAVE_HOLD_MS) {
        menu_down_ms = 0;
        logline("leave: Menu held %d ms; returning to the selector", LEAVE_HOLD_MS);
        stop_requested = 1;
    }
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

/* Open every evdev node. The wheel and navigation devices are identified by
 * name for logging, but all readable nodes are polled so a board revision with
 * different numbering still works. */
static void inputs_open(struct inputs *inputs)
{
    inputs->count = 0;
    memset(inputs->fd, -1, sizeof(inputs->fd));

    for (int i = 0; i < MAX_INPUTS; i++) {
        char path[64];
        char name[64] = {0};
        int fd;

        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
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
 * and the status screen keep working. */
static void runner_key(struct runtime *runtime, char key)
{
    if (runtime->in_fd < 0)
        return;
    if (write(runtime->in_fd, &key, 1) != 1)
        logline("input: guest pipe write failed: %s", strerror(errno));
}

/* Translate one evdev event into the guest's key protocol.
 *
 * Wheel: up/anticlockwise is 'q', down/clockwise is 'e'.
 * Buttons: select 'C', menu 'M', left 'B', right 'F', play 'P'; the lower-case
 * byte is the release the runtime expects before the next press. */
static void handle_event(struct runtime *runtime, const struct input_event *event)
{
    if (event->type == EV_SW && event->code == SW_HEADPHONE_INSERT) {
        hal_set_headphones(event->value != 0);
        return;
    }
    if (event->type != EV_KEY)
        return;
    /* The radio menu reads the keys itself while it is open. */
    if (radio.pid > 0)
        return;
    /* Left and Right together open the radio menu. Both presses already went
     * to the guest, so it gets their releases now and nothing more. */
    if (event->code == KEY_LEFT || event->code == KEY_RIGHT) {
        int *down = event->code == KEY_LEFT ? &radio.left_down : &radio.right_down;
        if (event->value != 2)
            *down = event->value != 0;
        if (radio.left_down && radio.right_down && event->value == 1) {
            radio.left_down = radio.right_down = 0;
            runner_key(runtime, 'b');
            runner_key(runtime, 'f');
            radio.requested = 1;
            return;
        }
    }

    /* PODIUM_KEY_TRACE=1 logs every key this program receives. Off by
     * default; used to check that the input path yields the expected codes. */
    if (key_trace < 0)
        key_trace = getenv("PODIUM_KEY_TRACE") != NULL;
    if (key_trace)
        logline("key: code %d value %d", event->code, event->value);

    /* Menu doubling as "leave this system": remember when it went down so
     * the main loop can time the hold. Any other key press cancels the
     * gesture, so a normal button combination can never leave a guest by
     * accident. The Menu press itself is still forwarded below. */
    if (event->code == KEY_BACK) {
        if (event->value == 1)
            menu_down_ms = now_ms();
        else if (event->value == 0)
            menu_down_ms = 0;
    } else if (event->value == 1) {
        menu_down_ms = 0;
    }

    /* Power: a short press toggles the iPod's hold switch (a long press is
     * the platform's hardware reset and never reaches here as a policy). */
    if (event->code == KEY_POWER) {
        if (event->value == 1) {
            char cmd = hal_power_pressed();
            if (cmd)
                runner_key(runtime, cmd);
        }
        return;
    }
    /* Any button (not the wheel) lights a locked, dark panel, as a real
     * iPod shows its hold screen; the device stays locked. */
    if (event->value == 1 && (event->code == KEY_ENTER || event->code == KEY_BACK || event->code == KEY_LEFT ||
                              event->code == KEY_RIGHT || event->code == KEY_PLAYPAUSE ||
                              event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN))
        hal_held_key();

    /* Page-up/down are the wheel's accelerated detents; send several steps so
     * a fast flick moves through a list at a useful rate. */
    /* The iPod's piezo click, as a pulse of the Y2's vibration motor
     * (iridium-click.h): every wheel step and button press, never while the
     * hold switch is on, as on the iPod. */
    if (event->value != 0 && !hal.held &&
        (event->code == KEY_UP || event->code == KEY_DOWN || event->code == KEY_PAGEUP ||
         event->code == KEY_PAGEDOWN || event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN ||
         (event->value == 1 && event->code != KEY_POWER)))
        click();

    /* Hardware volume buttons act as click-wheel steps in vPod mode so users
     * can adjust guest volume from the Now Playing screen or scroll menus.
     * Default polarity: Vol+ -> clockwise ('e', volume up / list down) and
     * Vol- -> anticlockwise ('q', volume down / list up); vol-invert swaps. */
    if (event->code == KEY_VOLUMEUP || event->code == KEY_VOLUMEDOWN) {
        if (event->value == 0)
            return;
        int up = (event->code == KEY_VOLUMEUP);
        if (vol_wheel_inverted())
            up = !up;
        runner_key(runtime, up ? 'e' : 'q');
        return;
    }

    if (event->code == KEY_PAGEUP || event->code == KEY_PAGEDOWN) {
        char key = event->code == KEY_PAGEUP ? 'q' : 'e';
        if (event->value == 0)
            return;
        for (int i = 0; i < 4; i++)
            runner_key(runtime, key);
        return;
    }

    if (event->code == KEY_UP || event->code == KEY_DOWN) {
        char key = event->code == KEY_UP ? 'q' : 'e';
        if (event->value == 0)
            return;
        runner_key(runtime, key);
        return;
    }

    char press = 0;
    switch (event->code) {
    case KEY_ENTER: press = 'C'; break;
    case KEY_BACK: press = 'M'; break;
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
        struct input_event events[16];
        ssize_t bytes;

        if (!(fds[i].revents & POLLIN))
            continue;
        bytes = read(inputs->fd[i], events, sizeof(events));
        for (ssize_t n = 0; n + (ssize_t)sizeof(*events) <= bytes;
             n += (ssize_t)sizeof(*events))
            handle_event(runtime, &events[n / (ssize_t)sizeof(*events)]);
    }
}

/* Test input: bytes written to TEST_KEYS_FIFO are passed to the runtime as
 * key commands, exactly as the physical controls produce them (e.g. "C" then
 * "c" is a Center press and release, "q"/"e" turn the wheel). This is how
 * automated tests drive a guest; the kernel does not deliver events written
 * into the polled GPIO keypad node. Only the runtime's key letters pass. */
#define TEST_KEYS_FIFO "/data/podium/run/keys.fifo"

static void test_keys_poll(struct runtime *runtime)
{
    static int fd = -1;
    char buf[64];
    ssize_t n;

    if (fd < 0) {
        mkfifo(TEST_KEYS_FIFO, 0600);
        fd = open(TEST_KEYS_FIFO, O_RDWR | O_NONBLOCK | O_CLOEXEC);  /* RDWR: never EOF */
        if (fd < 0)
            return;
    }
    while ((n = read(fd, buf, sizeof(buf))) > 0)
        for (ssize_t i = 0; i < n; i++)
            if (strchr("MBPFCmbpfcqeLU", buf[i]) && buf[i])
                runner_key(runtime, buf[i]);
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
#define BATTERY_POLL_S 15

/* Read the platform's battery state from POWER_STATE_PATH.
 * Outputs: *percent (0-100) and *state ('c' charging, 'f' full, 'u' on
 * battery). Returns 0 on success, -1 when the file or its "battery" object
 * is missing. A minimal scan, not a JSON parser: it looks for the keys only
 * inside the "battery" object, whose field names are part of the platform
 * contract. */
static int platform_battery(int *percent, char *state)
{
    char text[4096];
    int fd = open(POWER_STATE_PATH, O_RDONLY | O_CLOEXEC);
    ssize_t n;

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
    else if (strstr(battery, "\"charging\":true"))
        *state = 'c';
    return 0;
}

/* Forward the Y2 battery state as the guest's power message: '%', three digits
 * of charge, and u (no external power), c (charging) or f (powered, not
 * charging). Missing sysfs entries are ignored. */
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
    for (char *p = message; *p; p++)
        runner_key(runtime, *p);
}

/* Read exactly len bytes, waiting in short intervals so a stop request is
 * noticed. Returns 0 on success, -1 on EOF, error or stop. */
static int read_exact(int fd, void *buffer, size_t len)
{
    uint8_t *p = buffer;
    size_t done = 0;

    while (done < len && !stop_requested) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        int ready = poll(&pfd, 1, 100);

        if (ready < 0 && errno != EINTR)
            return -1;
        if (ready <= 0)
            continue;
        ssize_t n = read(fd, p + done, len - done);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (n <= 0)
            return -1;
        done += (size_t)n;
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
    if (width != SOURCE_WIDTH || height != SOURCE_HEIGHT) {
        if (!reported_geometry) {
            logline("frame: unsupported %ux%u (need %dx%d)", width, height,
                    SOURCE_WIDTH, SOURCE_HEIGHT);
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

    if (read_exact(runtime->fifo_fd, rgb, SOURCE_WIDTH * SOURCE_HEIGHT * 2) != 0)
        return -1;
    runtime->frame_seen = 1;
    if (hal_panel_dark())       /* the backlight is off: skip the scaling work */
        return 1;
    if (radio.pid > 0) {        /* the menu owns the panel; keep latest source for restore on close */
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

/* The file that names the ALSA PCM the guest plays to (written by the radio
 * menu: a Bluetooth device's BlueALSA PCM); absent means the Y2's output.
 * PODIUM_AUDIO_ROUTE points at the active fork's file (podium-config.h). */
#define AUDIO_ROUTE_FILE "/data/podium/audio-route"
/* The ALSA tap is preloaded into aplay, not into the front end: every PCM
 * write the sink makes is copied to the wireless sender's socket. */
#define WIRELESS_TAP "/usr/lib/podium-wireless-tap.so"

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
    fcntl(runtime->audio_read_fd, F_SETPIPE_SZ, bt ? BT_PIPE_BYTES : AUDIO_PIPE_BYTES);
    pid_t pid = fork();

    if (pid == 0) {
        dup2(runtime->audio_read_fd, STDIN_FILENO);
        if (access(WIRELESS_TAP, R_OK) == 0)
            setenv("LD_PRELOAD", WIRELESS_TAP, 1);
        execl(AUDIO_PLAYER, "aplay", "-q", "-t", "raw", "-f", "S16_LE",
              "-r", "44100", "-c", "2", "-B", bt ? BT_BUFFER_US : PLAYER_BUFFER_US,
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
    }
    audio_route_wanted(want, sizeof(want));
    if (!force && failed[0] && !strcmp(want, failed) && now - failed_at < AUDIO_ROUTE_RETRY_S)
        snprintf(want, sizeof(want), "default");
    if (force)
        failed[0] = 0;
    if (runtime->audio_pid > 0 && !strcmp(want, runtime->audio_device))
        return;
    if (runtime->audio_pid > 0) {
        kill(runtime->audio_pid, SIGTERM);
        waitpid(runtime->audio_pid, NULL, 0);
        runtime->audio_pid = 0;
    }
    pid_t pid = audio_spawn(runtime, want);
    if (pid > 0) {
        runtime->audio_pid = pid;
        snprintf(runtime->audio_device, sizeof(runtime->audio_device), "%s", want);
        logline("audio: sink pid %d on %s", (int)pid, want);
    }
}

/* Start the audio sink: an aplay process that plays the guest's PCM.
 *
 * The guest runtime writes the iPod's DAC output to its stdout as raw signed
 * 16-bit little-endian stereo at 44.1 kHz. This creates a pipe, starts aplay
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
    kill(runtime->audio_pid, SIGTERM);
    waitpid(runtime->audio_pid, NULL, 0);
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

/* Start the guest runtime with a pipe on stdin and its stdout feeding the
 * audio sink (or discarded when there is none). The runtime's stderr goes to
 * its own log so its status lines stay inspectable. */
static int runner_start(struct runtime *runtime)
{
    int pipefd[2];
    int audio_fd;
    pid_t pid;

    if (pipe2(pipefd, O_CLOEXEC) < 0) {
        logline("runner: pipe failed: %s", strerror(errno));
        return -1;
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
        /* One log per start: the runtime caps its own output, but appending
         * across boots would still grow without bound on a 770 MB /data. */
        logfd = open("/data/podium/run/runner.log",
                     O_WRONLY | O_CREAT | O_TRUNC, 0600);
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
        if (!image && access(VPOD_DRIVE_IN_USE, F_OK) == 0 && drive_path(drive, sizeof(drive)) &&
            access(drive, R_OK | W_OK) == 0)
            image = drive;
        if (image && !getenv("PODIUM_DISK_OVERLAY"))
            setenv("DISK_WRITE", "1", 1);
        const char *osos = getenv("PODIUM_OSOS") ? getenv("PODIUM_OSOS")
                           : g_mode == MODE_ROCKBOX ? g_rockbox_image : DEFAULT_OSOS;
        const char *runner = getenv("PODIUM_RUNNER") ? getenv("PODIUM_RUNNER") : DEFAULT_RUNNER;
        setenv("RUNNER_TMP", runtime->tmp, 1);
        /* Resume only a snapshot that is newer than the drive it describes
         * (see drop_stale_snapshot): a stale one loses synced music and
         * settings. */
        if (image && drop_stale_snapshot(runtime->tmp, image))
            fprintf(stderr, "emulator: the drive is newer than the saved snapshot: cold boot\n");
        setenv("FRAMES_FIFO", runtime->fifo_path, 1);
        if (!image) {
            const char *disk = getenv("PODIUM_DISK") ? getenv("PODIUM_DISK") : DEFAULT_DISK;
            setenv("VDISK", disk, 1);
            library_update(disk);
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
        setenv("IPOD_HWVR", getenv("PODIUM_HWVR") ? getenv("PODIUM_HWVR") : "0x000b0010", 1);
        /* Hooks into the guest firmware are word patches the runtime applies
         * at load (see the patch file's header); the image stays unmodified. */
        if (g_mode == MODE_ROCKBOX) {
            /* Rockbox runs its own two-core start-up (both cores from
             * power-on), has privileged instructions throughout its image,
             * and none of the retailOS-specific stubs or patches apply. */
            setenv("COP_AT_RESET", "1", 1);
            setenv("CODE_RANGES", "image", 1);
            setenv("PV", "0", 1);
            unsetenv("IMAGE_PATCHES");
        } else if (!getenv("IMAGE_PATCHES") && access(DEFAULT_PATCHES, R_OK) == 0) {
            setenv("IMAGE_PATCHES", DEFAULT_PATCHES, 1);
        }
        setenv("HIBERNATE_ON_EOF", "0", 1);

        /* The JIT routes guest page-0 data accesses through the bus, because
         * this kernel cannot map the first 8 KiB. PODIUM_INTERP=1 is the
         * fallback for a runner build that cannot use the JIT here. */
        if (getenv("PODIUM_INTERP"))
            setenv("NOJIT", "1", 1);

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
    activity_lease_take();
    runner_key(runtime, hal_hold_reset());  /* a resumed guest may have saved hold on */
    logline("runner: started pid %d", (int)pid);
    return 0;
}

/* Stop the guest runtime and reap it. SIGTERM asks it to hibernate; a runtime
 * that does not leave within five seconds is killed. */
static void runner_stop(struct runtime *runtime)
{
    if (!runtime->started || runtime->pid <= 0)
        return;
    if (runtime->in_fd >= 0) {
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
        logline("radio: menu closed");
        /* Back to the guest with the panel lit, whatever the guest asked for
         * while the menu was open: the owner is looking at the screen. The
         * guest's next request (its next key or timeout) takes over again. */
        hal.wake_until_ms = now_ms() + HOLD_WAKE_MS;
        backlight_write(hal.guest_level ? hal.guest_level : 32);
        if (runtime->frame_seen && !hal_panel_dark())
            panel_present_surface(panel, surface);
        audio_route_apply(runtime, 1);
        return;
    }
    if (!radio.requested)
        return;
    int page = radio.requested - 1;
    radio.requested = 0;
    presenter_quiesce();
    if (access(RADIO_TOOL, X_OK) != 0) {
        logline("radio: %s is not installed", RADIO_TOOL);
        return;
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
        hal.dark = 0;                    /* the menu needs a lit panel, held or not */
        hal.bl_pending = 0;
        backlight_write(32);
        logline("radio: menu open (page %d)", page);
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
    int progress = 0;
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
    mkdir("/data/podium", 0700);
    mkdir("/data/podium/logs", 0700);
    mkdir("/data/podium/run", 0700);
    mkdir("/run/podium", 0755);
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
    /* Each key is a gesture of its own (dev_soc.c). The default lift waits
     * 80 ms after the last step, because the stock firmware read rapid
     * gestures as a fast finger and accelerated the list. Rockbox's own
     * click-wheel driver already does that acceleration, and here the long
     * gap only delays every key that waits in the queue: a burst of twenty
     * detents took about 1.8 s. A 20 ms lift leaves a single click as
     * immediate and makes such a burst about five times faster. */
    if (g_mode == MODE_ROCKBOX && !getenv("WHEEL_LIFT_US"))
        setenv("WHEEL_LIFT_US", "20000", 1);
    const char *snap_tag = "ipod";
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

    /* The CPU scaler is the default because it measured lower on this
     * hardware: 12,614 us CPU and 21,592 us latency per frame against 14,540
     * and 23,422 for the GPU path (11 real frames each, 2026-12-01). The GPU
     * path still presents real frames through KMS and stays selectable with
     * PODIUM_GPU=1; any setup failure leaves panel.gpu NULL, so every present
     * call then takes the scale_frame()/FBIOPAN_DISPLAY route. */
    const char *gpu_env = getenv("PODIUM_GPU");
    if (!gpu_env || !strcmp(gpu_env, "0")) {
        logline("gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter");
    } else if (!strcmp(gpu_env, "1") && !getenv("PODIUM_GPU_FAIL")) {
        char gpu_why[160];
        panel.gpu = iridium_gpu_open(panel.width, panel.height,
                                     gpu_why, sizeof(gpu_why));
        if (panel.gpu)
            logline("gpu: active (Lima render node + EGL/GBM + MediaTek KMS)");
        else
            logline("gpu: unavailable (%s); using CPU scaler",
                    gpu_why[0] ? gpu_why : "unknown");
    } else if (getenv("PODIUM_GPU_FAIL")) {
        logline("gpu: forced failure for fallback test; using CPU scaler");
    } else {
        logline("gpu: ignoring PODIUM_GPU=%s (only 1 selects it); using CPU scaler",
                gpu_env);
    }

    surface = calloc(1, sizeof(*surface));
    if (!surface) {
        logline("podium-emulator: out of memory");
        panel_close(&panel);
        return 1;
    }
    build_taps(surface->x_taps, panel.width, SOURCE_WIDTH);
    build_taps(surface->y_taps, panel.height, SOURCE_HEIGHT);
    presenter_start(&panel, surface);

    inputs_open(&inputs);
    /* A radio menu left by an earlier front end would still read the keys. */
    if (system("pkill -x podium-radio >/dev/null 2>&1") < 0)
        logline("radio: could not clear old menus");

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

    /* The first frame can take a while. This screen is drawn at once and
     * redrawn once a second so the panel is never blank while the guest
     * starts. */
    if (guest_running)
        splash_render(&panel, surface, "PODIUM", "RETAILOS BOOTING", "PLEASE WAIT", 0);
    else
        splash_render(&panel, surface, "PODIUM", "RUNTIME NOT STARTED", "SEE EMULATOR LOG", -1);
    time_t last_splash = time(NULL);

    while (!stop_requested) {
        struct pollfd pfd;
        int ready;

        if (seconds > 0) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - started.tv_sec >= seconds)
                break;
        }

        /* A guest that has not presented a frame within the limit is stopped
         * before it can pin the CPU indefinitely. The last status screen stays
         * on the panel and names the runtime log for diagnosis. */
        if (guest_running && !runtime.frame_seen && boot_timeout > 0 &&
            time(NULL) - guest_started >= boot_timeout) {
            logline("runner: no frame after %d s; stopping the guest", boot_timeout);
            runner_stop(&runtime);
            guest_running = 0;
            splash_render(&panel, surface, "PODIUM", "GUEST DID NOT START",
                          "SEE RUNTIME LOG", -1);
        }

        if (runtime.fifo_fd >= 0 && fifo_replaced(&runtime)) {
            close(runtime.fifo_fd);
            runtime.fifo_fd = -1;
        }
        if (runtime.fifo_fd < 0)
            fifo_open(&runtime);

        pfd.fd = runtime.fifo_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ready = poll(&pfd, runtime.fifo_fd >= 0 ? 1 : 0, 50);

        if (ready > 0 && (pfd.revents & POLLIN)) {
            int result = fifo_message(&panel, surface, &runtime);
            if (result < 0) {
                close(runtime.fifo_fd);
                runtime.fifo_fd = -1;
            }
        } else if (ready > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
            close(runtime.fifo_fd);
            runtime.fifo_fd = -1;
        }

        inputs_poll(&inputs, &runtime, 0);
        test_keys_poll(&runtime);
        radio_poll(&runtime, &panel, surface);
        if (runtime.started)
            audio_route_apply(&runtime, 0);
        leave_poll();
        hal_poll();
        battery_poll(&runtime, &last_percent, &last_state, &battery_next);

        /* Without a guest frame, keep the status screen alive. A progress bar
         * that creeps forward tells the user the process is running during a
         * long interpreter boot; it is not a measured percentage. */
        if (guest_running && !runtime.frame_seen) {
            time_t now = time(NULL);
            if (now != last_splash) {
                last_splash = now;
                if (progress < 90)
                    progress++;
                splash_render(&panel, surface, "PODIUM", "RETAILOS BOOTING",
                              "PLEASE WAIT", progress);
            }
        }

        if (runtime.started && waitpid(runtime.pid, NULL, WNOHANG) == runtime.pid) {
            logline("runner: exited; leaving the last frame on the panel");
            runtime.started = 0;
            audio_sink_reap(&runtime);
            activity_lease_release();
            guest_running = 0;
            if (runtime.in_fd >= 0) {
                close(runtime.in_fd);
                runtime.in_fd = -1;
            }
            if (!runtime.frame_seen)
                splash_render(&panel, surface, "PODIUM", "GUEST STOPPED",
                              "SEE EMULATOR LOG", -1);
        }
        if (!runtime.started && no_runner)
            continue;
    }

    presenter_stop();
    capture_frame(&panel, capture);
    runner_stop(&runtime);
    inputs_close(&inputs);
    panel_close(&panel);
    free(surface);
    logline("podium-emulator: stopped");
    return 0;
}
