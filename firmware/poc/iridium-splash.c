/*
 * iridium-splash — Static DRM KMS boot splash and initramfs handoff daemon for
 * the Innioasis Y2 (MT6582, 480x360 panel).
 *
 * Uses direct kernel DRM/KMS ioctls (<drm/drm.h>, <drm/drm_mode.h>) so it runs
 * in early initramfs and on the root filesystem with zero shared-library
 * dependencies. Uses iridium-boot-render.h: single-firmware packages show the
 * clean 1:1 Classic Apple logo with no caption ever; Iridium Full shows the
 * Iridium wordmark with "Powered by Y2Linux", then "Starting Iridium + vPod"
 * once booted. Maintenance phases keep their action caption in both. A failed
 * start gets its own Classic error page (iridium-error-render.h). Hands
 * display mastership cleanly to the UI service on READY 1 / RELEASED 1 /
 * PRESENTED 1.
 *
 * "--start" must return at once: init calls it before the display driver is
 * loaded and waits for it, so anything that waits for the display belongs in
 * the child (tests/test-splash-boot.sh).
 *
 * Does not touch panel hardware clocks or power regulators beyond blanking
 * /sys/class/backlight/x/bl_power ("4\n" -> SETCRTC+VBLANK -> "0\n") during
 * initial CRTC modeset.
 */

#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <ctype.h>
#include <dirent.h>
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "iridium-boot-render.h"
#include "iridium-error-render.h"
#include "iridium-scaler.h"

/* What the owner reads while each boot phase runs. The tokens are the
 * platform's: init and rcS write them to the phase file. A token that is not
 * listed leaves the line as it is. action marks real maintenance work;
 * booted marks the first phase after switch_root. Routine startup has no
 * caption on the Apple-only splash; on Iridium Full it shows the wordmark +
 * tagline before boot and "Starting Iridium + vPod" once booted. */
#define STARTING_BOOT "Starting Iridium + vPod"
static const struct { const char *token, *status; unsigned char action, booted; } PHASES[] = {
    {"start", STARTING_BOOT, 0, 0},
    {"storage_discovery", STARTING_BOOT, 0, 0},
    {"rescue_update", "Updating", 1, 0},
    {"storage_preflight", "Checking Storage", 1, 0},
    {"fsck_start", "Checking Storage", 1, 0},
    {"root_data_mounted", STARTING_BOOT, 0, 0},
    {"switch_root", STARTING_BOOT, 0, 0},
    {"media_setup", STARTING_BOOT, 0, 1},
    {"rc_time", STARTING_BOOT, 0, 1},
    {"rc_power", STARTING_BOOT, 0, 1},
    {"rc_bluetooth", STARTING_BOOT, 0, 1},
    {"rc_connectivity", STARTING_BOOT, 0, 1},
    {"conn_wifi_wait", STARTING_BOOT, 0, 1},
    {"conn_wifi", STARTING_BOOT, 0, 1},
    {"conn_bluetooth_wait", STARTING_BOOT, 0, 1},
    {"conn_bluetooth", STARTING_BOOT, 0, 1},
    /* Written by S02iridium-split: work on the card the owner asked for. */
    {"card_setup", "Setting Up Your Card", 1, 1},
    {"card_space", "Changing iPod Space", 1, 1},
    {"card_erase", "Erasing Your Card", 1, 1},
};
#define PHASE_COUNT (sizeof PHASES / sizeof PHASES[0])
/* The token init writes when it gives up and stays in its rescue shell. */
#define FAILURE_TOKEN "rescue"

#define DEFAULT_SPLASH_DIR   "/run/reborn-splash"
#define BOOT_META_PATH       "/sys/firmware/y2_boot/metadata"
#define POWER_STATE_PATH     "/run/y2-platform/runtime/power/state"
#define BAT_PRESENT_PATH     "/sys/class/power_supply/BAT0/present"
#define BAT_VOLT_PATH        "/sys/class/power_supply/BAT0/voltage_now"
#define BACKLIGHT_DIR        "/sys/class/backlight"

/* Minimum battery microvolts required to treat boot as healthy normal startup. */
#define MIN_BOOT_UV          3400000L

/* Maximum panel wait timeout (ms) after RELEASED 1 before self-exiting. */
#define HANDOFF_GRACE_MS     10000L

/* Safety ceiling (ms) so splash never holds DRM master indefinitely. */
#define MAX_SPLASH_LIFETIME_MS 90000L

/*
 * Holds runtime paths, DRM/KMS objects, and mapped XRGB8888 dumb framebuffer.
 * Side effect: owns DRM mastership while fd >= 0 and master_held != 0.
 */
typedef struct {
    char dir[256];
    char sock_path[300];
    char sock_link_path[300];
    char lock_path[300];
    char phase_path[300];
    char state_path[300];
    char json_state_path[300];
    char pid_path[300];
    char ready_path[300];
    char released_path[300];

    int test_mode;
    int headless;
    int lock_fd;
    int drm_fd;
    int master_held;
    int crtc_set;

    uint32_t conn_id;
    uint32_t crtc_id;
    struct drm_mode_modeinfo mode;

    uint32_t handle;
    uint32_t fb_id;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint64_t map_size;
    uint32_t *pixels;

    const char *status;         /* the line under the logo */
    int booted;                 /* switch_root reached: post-boot caption */
    int failed;
    char current_token[64];
    char last_phase_file[64];
} SplashCtx;

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* Read an entire small sysfs/proc file into buf; returns bytes read or -1. */
static ssize_t read_small_file(const char *path, char *buf, size_t sz)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sz - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = '\0';
    return n;
}

/* Write a small string completely to path, ignoring short writes. */
static int write_small_file(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t len = strlen(s), off = 0;
    while (off < len) {
        ssize_t n = write(fd, s + off, len - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        off += (size_t)n;
    }
    close(fd);
    return 0;
}

/* Write sysfs attribute without O_CREAT|O_TRUNC so sysfs nodes accept it. */
static int write_sysfs_str(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, s, strlen(s));
    close(fd);
    return n >= 0 ? 0 : -1;
}

/* Retry ioctl across EINTR / transient EAGAIN during KMS operations. */
static int drm_ioctl_retry(int fd, unsigned long req, void *arg)
{
    int r;
    do {
        r = ioctl(fd, req, arg);
    } while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}

/*
 * Check hardware normal-boot criteria used by --quiet-if-normal:
 *  - /sys/firmware/y2_boot/metadata (available in early initramfs) or
 *    /run/y2-platform/runtime/power/state must carry valid=1 and offline=0
 *    (off-mode USB charging reports offline=1 and shows the battery flow instead)
 *  - /sys/class/power_supply/BAT0/present == 1 and voltage_now >= 3.4 V.
 * Returns 1 when all conditions hold, 0 otherwise.
 */
static int is_quiet_normal_boot(void)
{
    char buf[512];
    if (read_small_file(BOOT_META_PATH, buf, sizeof buf) < 0 &&
        read_small_file(POWER_STATE_PATH, buf, sizeof buf) < 0)
        return 0;
    int valid = 0, offline = -1;
    for (char *p = buf; *p; p++) {
        if (strncmp(p, "valid=", 6) == 0) valid = atoi(p + 6);
        else if (strncmp(p, "offline=", 8) == 0) offline = atoi(p + 8);
    }
    if (valid != 1 || offline != 0)
        return 0;

    char pres[32], volt[32];
    if (read_small_file(BAT_PRESENT_PATH, pres, sizeof pres) < 0 ||
        read_small_file(BAT_VOLT_PATH, volt, sizeof volt) < 0)
        return 0;
    if (atoi(pres) != 1 || strtol(volt, NULL, 10) < MIN_BOOT_UV)
        return 0;
    return 1;
}

/* Switch /dev/tty0 to KD_GRAPHICS so kernel fbcon cursor/text does not overdraw. */
static void enter_kd_graphics(void)
{
    int fd = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (fd >= 0) {
        if (ioctl(fd, KDSETMODE, KD_GRAPHICS) < 0) { /* ignore on PTY/no-VT */ }
        close(fd);
    }
}

/* Toggle all /sys/class/backlight/x/bl_power nodes ("4\n" blanks panel safely,
 * "0\n" unblanks). Returns count updated. */
static void set_all_backlights_power(const char *val)
{
    DIR *d = opendir(BACKLIGHT_DIR);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char path[512];
        snprintf(path, sizeof path, BACKLIGHT_DIR "/%s/bl_power", de->d_name);
        write_sysfs_str(path, val);
    }
    closedir(d);
}

/* Open the first KMS-capable /dev/dri/cardN with a connected display and resolve
 * its CRTC + preferred mode, then allocate a mapped 32-bit XRGB8888 dumb FB. */
static int drm_open_and_alloc(SplashCtx *ctx)
{
    if (ctx->test_mode) {
        ctx->headless = 1;
        ctx->width = 480;
        ctx->height = 360;
        ctx->pitch = 480u * 4u;
        ctx->pixels = calloc(480u * 360u, sizeof(uint32_t));
        return ctx->pixels ? 0 : -1;
    }

    for (int card = 0; card < 4; card++) {
        char dev[32];
        snprintf(dev, sizeof dev, "/dev/dri/card%d", card);
        int fd = open(dev, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;

        /* Skip render-only drivers such as lima so only MediaTek KMS owns CRTC. */
        char drv_name[32] = {0};
        struct drm_version ver = {0};
        ver.name_len = sizeof(drv_name) - 1;
        ver.name = drv_name;
        if (drm_ioctl_retry(fd, DRM_IOCTL_VERSION, &ver) == 0 &&
            strcmp(drv_name, "lima") == 0) {
            close(fd);
            continue;
        }

        /* Acquire mastership if available; non-fatal if no other master exists. */
        if (drm_ioctl_retry(fd, DRM_IOCTL_SET_MASTER, NULL) == 0)
            ctx->master_held = 1;

        struct drm_mode_card_res res = {0};
        if (drm_ioctl_retry(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 ||
            res.count_crtcs == 0 || res.count_connectors == 0) {
            if (ctx->master_held) {
                drm_ioctl_retry(fd, DRM_IOCTL_DROP_MASTER, NULL);
                ctx->master_held = 0;
            }
            close(fd);
            continue;
        }

        uint32_t *fb_ids = calloc(res.count_fbs ? res.count_fbs : 1, sizeof(uint32_t));
        uint32_t *crtc_ids = calloc(res.count_crtcs, sizeof(uint32_t));
        uint32_t *conn_ids = calloc(res.count_connectors, sizeof(uint32_t));
        uint32_t *enc_ids = calloc(res.count_encoders ? res.count_encoders : 1, sizeof(uint32_t));
        if (!fb_ids || !crtc_ids || !conn_ids || !enc_ids) {
            free(fb_ids); free(crtc_ids); free(conn_ids); free(enc_ids);
            if (ctx->master_held) {
                drm_ioctl_retry(fd, DRM_IOCTL_DROP_MASTER, NULL);
                ctx->master_held = 0;
            }
            close(fd);
            return -1;
        }
        res.fb_id_ptr = (uintptr_t)fb_ids;
        res.crtc_id_ptr = (uintptr_t)crtc_ids;
        res.connector_id_ptr = (uintptr_t)conn_ids;
        res.encoder_id_ptr = (uintptr_t)enc_ids;

        if (drm_ioctl_retry(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
            free(fb_ids); free(crtc_ids); free(conn_ids); free(enc_ids);
            if (ctx->master_held) {
                drm_ioctl_retry(fd, DRM_IOCTL_DROP_MASTER, NULL);
                ctx->master_held = 0;
            }
            close(fd);
            continue;
        }

        int found = 0;
        for (uint32_t i = 0; i < res.count_connectors && !found; i++) {
            struct drm_mode_get_connector conn = {0};
            conn.connector_id = conn_ids[i];
            if (drm_ioctl_retry(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0)
                continue;
            /* connection == 1 means DRM_MODE_CONNECTED. */
            if (conn.connection != 1 || conn.count_modes == 0)
                continue;

            struct drm_mode_modeinfo *modes = calloc(conn.count_modes, sizeof(*modes));
            uint32_t *c_encs = calloc(conn.count_encoders ? conn.count_encoders : 1, sizeof(uint32_t));
            uint32_t *props = calloc(conn.count_props ? conn.count_props : 1, sizeof(uint32_t));
            uint64_t *pvals = calloc(conn.count_props ? conn.count_props : 1, sizeof(uint64_t));
            if (!modes || !c_encs || !props || !pvals) {
                free(modes); free(c_encs); free(props); free(pvals);
                continue;
            }
            conn.modes_ptr = (uintptr_t)modes;
            conn.encoders_ptr = (uintptr_t)c_encs;
            conn.props_ptr = (uintptr_t)props;
            conn.prop_values_ptr = (uintptr_t)pvals;

            if (drm_ioctl_retry(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) == 0 && conn.count_modes > 0) {
                uint32_t picked_crtc = 0;
                uint32_t eid = conn.encoder_id ? conn.encoder_id : (conn.count_encoders ? c_encs[0] : 0);
                if (eid) {
                    struct drm_mode_get_encoder enc = {0};
                    enc.encoder_id = eid;
                    if (drm_ioctl_retry(fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0) {
                        if (enc.crtc_id) {
                            picked_crtc = enc.crtc_id;
                        } else {
                            for (uint32_t ci = 0; ci < res.count_crtcs; ci++) {
                                if (enc.possible_crtcs & (1u << ci)) {
                                    picked_crtc = crtc_ids[ci];
                                    break;
                                }
                            }
                        }
                    }
                }
                if (!picked_crtc && res.count_crtcs > 0)
                    picked_crtc = crtc_ids[0];

                if (picked_crtc) {
                    /* Prefer native preferred mode, else index 0 (480x360 on Y2). */
                    uint32_t m_idx = 0;
                    for (uint32_t mi = 0; mi < conn.count_modes; mi++) {
                        if (modes[mi].type & DRM_MODE_TYPE_PREFERRED) {
                            m_idx = mi;
                            break;
                        }
                    }
                    ctx->drm_fd = fd;
                    ctx->conn_id = conn.connector_id;
                    ctx->crtc_id = picked_crtc;
                    ctx->mode = modes[m_idx];
                    ctx->width = modes[m_idx].hdisplay;
                    ctx->height = modes[m_idx].vdisplay;
                    found = 1;
                }
            }
            free(modes); free(c_encs); free(props); free(pvals);
        }

        free(fb_ids); free(crtc_ids); free(conn_ids); free(enc_ids);
        if (found) break;
        if (ctx->master_held) {
            drm_ioctl_retry(fd, DRM_IOCTL_DROP_MASTER, NULL);
            ctx->master_held = 0;
        }
        close(fd);
    }

    if (ctx->drm_fd < 0)
        return -1;

    /* Create dumb scanout buffer and register it as XRGB8888 DRM FB. */
    struct drm_mode_create_dumb cd = {0};
    cd.width = ctx->width;
    cd.height = ctx->height;
    cd.bpp = 32;
    if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0)
        return -1;
    ctx->handle = cd.handle;
    ctx->pitch = cd.pitch;
    ctx->map_size = cd.size;

    struct drm_mode_fb_cmd2 fb = {0};
    fb.width = ctx->width;
    fb.height = ctx->height;
    fb.pixel_format = DRM_FORMAT_XRGB8888;
    fb.handles[0] = ctx->handle;
    fb.pitches[0] = ctx->pitch;
    if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) {
        /* Fallback to legacy ADDFB if ADDFB2 isn't accepted on a driver revision. */
        struct drm_mode_fb_cmd lfb = {0};
        lfb.width = ctx->width;
        lfb.height = ctx->height;
        lfb.pitch = ctx->pitch;
        lfb.bpp = 32;
        lfb.depth = 24;
        lfb.handle = ctx->handle;
        if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_ADDFB, &lfb) < 0)
            return -1;
        ctx->fb_id = lfb.fb_id;
    } else {
        ctx->fb_id = fb.fb_id;
    }

    struct drm_mode_map_dumb md = {0};
    md.handle = ctx->handle;
    if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &md) < 0)
        return -1;

    void *map = mmap(NULL, (size_t)ctx->map_size, PROT_READ | PROT_WRITE, MAP_SHARED,
                     ctx->drm_fd, (off_t)md.offset);
    if (map == MAP_FAILED)
        return -1;
    ctx->pixels = (uint32_t *)map;
    return 0;
}

/* Drop DRM mastership if still held, free dumb FB/mapping, and close DRM fd. */
static void drm_release_master(SplashCtx *ctx)
{
    if (ctx->drm_fd >= 0 && ctx->master_held) {
        drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_DROP_MASTER, NULL);
        ctx->master_held = 0;
    }
}

static void drm_cleanup(SplashCtx *ctx)
{
    if (ctx->test_mode) {
        free(ctx->pixels);
        ctx->pixels = NULL;
        return;
    }
    if (ctx->pixels && ctx->map_size) {
        munmap(ctx->pixels, (size_t)ctx->map_size);
        ctx->pixels = NULL;
    }
    if (ctx->drm_fd >= 0) {
        drm_release_master(ctx);
        if (ctx->fb_id) {
            uint32_t id = ctx->fb_id;
            drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_RMFB, &id);
            ctx->fb_id = 0;
        }
        if (ctx->handle) {
            struct drm_mode_destroy_dumb dd = { .handle = ctx->handle };
            drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
            ctx->handle = 0;
        }
        close(ctx->drm_fd);
        ctx->drm_fd = -1;
    }
}

/* Render the branded boot screen at 320x240 and present it through the
 * same scaler, sharpening, contrast and upscale setting as every Iridium
 * screen and guest frame. Performs the initial CRTC modeset if needed. */
static struct surface splash_surface;
static uint32_t splash_src[IR_BOOT_SRC_W * IR_BOOT_SRC_H];

static void render_frame(SplashCtx *ctx)
{
    if (!ctx->pixels) return;
    if (ctx->failed)
        ir_error_screen(splash_src, "Error", "Can't Start Up",
                        "Your Y2 could not start.\nRestart it. If the problem\ncontinues, install the\nfirmware again.");
    else
        ir_boot_screen(splash_src, ctx->status);
    struct ir_scale_out out = {
        ctx->pixels, (int)ctx->width, (int)ctx->height, (int)ctx->pitch
    };
    int upscale = ir_upscale_setting();
    int enhance = ir_enhance_setting();
    ir_present_240p(&out, splash_src, &splash_surface, upscale, enhance);

    if (!ctx->test_mode && ctx->drm_fd >= 0 && !ctx->crtc_set) {
        /* Blank panel power briefly around initial SETCRTC + vblank sync so the
         * MT6582 DSI panel transitions without a half-drawn frame flash. */
        set_all_backlights_power("4\n");

        uint32_t conns[1] = { ctx->conn_id };
        struct drm_mode_crtc crtc = {0};
        crtc.set_connectors_ptr = (uintptr_t)conns;
        crtc.count_connectors = 1;
        crtc.crtc_id = ctx->crtc_id;
        crtc.fb_id = ctx->fb_id;
        crtc.mode_valid = 1;
        crtc.mode = ctx->mode;

        if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_MODE_SETCRTC, &crtc) == 0) {
            ctx->crtc_set = 1;
            for (int v = 0; v < 5; v++) {
                union drm_wait_vblank vb;
                memset(&vb, 0, sizeof vb);
                vb.request.type = _DRM_VBLANK_RELATIVE;
                vb.request.sequence = 1;
                if (drm_ioctl_retry(ctx->drm_fd, DRM_IOCTL_WAIT_VBLANK, &vb) == 0)
                    break;
                usleep(5000);
            }
        }
        set_all_backlights_power("0\n");
    } else if (ctx->test_mode) {
        /* For tests/test-splash-boot.sh: the picture as it would be scanned out. */
        char path[320];
        snprintf(path, sizeof path, "%s/frame.raw", ctx->dir);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(ctx->pixels, ctx->pitch, ctx->height, f);
            fclose(f);
        }
    } else if (!ctx->test_mode && ctx->drm_fd >= 0 && ctx->crtc_set && ctx->fb_id) {
        /* Flush manual-update DSI command panels cleanly; no-op if unsupported. */
        struct drm_mode_fb_dirty_cmd dirty = {0};
        dirty.fb_id = ctx->fb_id;
        ioctl(ctx->drm_fd, DRM_IOCTL_MODE_DIRTYFB, &dirty);
    }
}

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

/* Persist human/script readable splash progress under /run/reborn-splash/state
 * and /run/reborn-splash/state.json. */
static void write_state_file(const SplashCtx *ctx)
{
    char buf[256];
    snprintf(buf, sizeof buf, "token=%s failed=%d\n",
             ctx->current_token[0] ? ctx->current_token : "start", ctx->failed);
    write_small_file(ctx->state_path, buf);
    snprintf(buf, sizeof buf,
             "{\"state\":\"%s\",\"pid\":%ld,\"mono_ms\":%llu}\n",
             ctx->current_token[0] ? ctx->current_token : "start",
             (long)getpid(), (unsigned long long)mono_ms());
    write_small_file(ctx->json_state_path, buf);
}

/* Follow a phase or failure token: change the status line and repaint when it
 * reads differently. */
static void apply_token(SplashCtx *ctx, const char *tok_in)
{
    if (!tok_in || !*tok_in) return;
    char tok[64];
    size_t n = 0;
    while (tok_in[n] && !isspace((unsigned char)tok_in[n]) && n + 1 < sizeof tok) {
        tok[n] = tok_in[n];
        n++;
    }
    tok[n] = '\0';
    if (!tok[0]) return;

    if (strcmp(tok, FAILURE_TOKEN) == 0) {
        ctx->failed = 1;
        snprintf(ctx->current_token, sizeof ctx->current_token, "%s", tok);
        render_frame(ctx);
        write_state_file(ctx);
        return;
    }

    for (size_t i = 0; i < PHASE_COUNT; i++) {
        size_t len = strlen(PHASES[i].token);
        /* "media_setup" also covers its percentages, "media_setup_40" say. */
        if (strncmp(tok, PHASES[i].token, len) != 0 ||
            (tok[len] && !(tok[len] == '_' && isdigit((unsigned char)tok[len + 1]))))
            continue;
        if (PHASES[i].booted)
            ctx->booted = 1;
        const char *status = PHASES[i].action ? PHASES[i].status :
#if IR_BOOT_APPLE
                             "";
#else
                             ctx->booted ? STARTING_BOOT : "";
#endif
        int same = !ctx->failed && ctx->status && strcmp(ctx->status, status) == 0;
        ctx->status = status;
        ctx->failed = 0;
        snprintf(ctx->current_token, sizeof ctx->current_token, "%s", tok);
        if (!same)
            render_frame(ctx);
        write_state_file(ctx);
        return;
    }
}

/* Process one newline-separated protocol command from a client connection.
 * Returns 1 if PRESENTED / STOP asks the splash daemon to exit cleanly. */
static int handle_cmd_line(SplashCtx *ctx, int cfd, const char *line, int *released_sent)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!*line) return 0;

    if (strncmp(line, "READY", 5) == 0) {
        write_small_file(ctx->ready_path, "1\n");
        drm_release_master(ctx);
        write_small_file(ctx->released_path, "1\n");
        if (cfd >= 0) {
            ssize_t w = write(cfd, "RELEASED 1\n", 11);
            (void)w;
        }
        *released_sent = 1;
        return 0;
    }
    if (strncmp(line, "PRESENTED", 9) == 0 ||
        strcmp(line, "DONE") == 0 || strcmp(line, "QUIT") == 0 || strcmp(line, "STOP") == 0) {
        return 1;
    }
    if (strcmp(line, "FAILED") == 0) {
        ctx->failed = 1;
        render_frame(ctx);
        write_state_file(ctx);
        return 0;
    }
    if (strncmp(line, "phase ", 6) == 0)
        apply_token(ctx, line + 6);
    else if (strncmp(line, "status ", 7) == 0)
        apply_token(ctx, line + 7);
    else
        apply_token(ctx, line);
    return 0;
}

/* Create runtime directory and Unix stream socket at ctx->sock_path. */
static int setup_socket(SplashCtx *ctx)
{
    if (strlen(ctx->sock_path) >= sizeof(((struct sockaddr_un *)0)->sun_path))
        return -1;
    mkdir(ctx->dir, 0755);
    unlink(ctx->sock_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    memcpy(sa.sun_path, ctx->sock_path, strlen(ctx->sock_path) + 1);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    chmod(ctx->sock_path, 0666);
    if (ctx->sock_link_path[0]) {
        unlink(ctx->sock_link_path);
        if (symlink("control.sock", ctx->sock_link_path) < 0) { /* best-effort alias */ }
    }
    return fd;
}

static void init_ctx(SplashCtx *ctx, const char *dir, const char *sock)
{
    const char *env_dir = getenv("IRIDIUM_SPLASH_DIR");
    const char *base = dir ? dir : (env_dir && *env_dir ? env_dir : DEFAULT_SPLASH_DIR);

    memset(ctx, 0, sizeof *ctx);
    ctx->drm_fd = -1;
    ctx->lock_fd = -1;
    snprintf(ctx->dir, sizeof ctx->dir, "%s", base);
    if (sock) {
        snprintf(ctx->sock_path, sizeof ctx->sock_path, "%s", sock);
        ctx->sock_link_path[0] = '\0';
    } else {
        snprintf(ctx->sock_path, sizeof ctx->sock_path, "%s/control.sock", base);
        snprintf(ctx->sock_link_path, sizeof ctx->sock_link_path, "%s/sock", base);
    }
    snprintf(ctx->lock_path, sizeof ctx->lock_path, "%s/lock", base);
    snprintf(ctx->phase_path, sizeof ctx->phase_path, "%s/phase", base);
    snprintf(ctx->state_path, sizeof ctx->state_path, "%s/state", base);
    snprintf(ctx->json_state_path, sizeof ctx->json_state_path, "%s/state.json", base);
    snprintf(ctx->pid_path, sizeof ctx->pid_path, "%s/pid", base);
    snprintf(ctx->ready_path, sizeof ctx->ready_path, "%s/ready", base);
    snprintf(ctx->released_path, sizeof ctx->released_path, "%s/released", base);
    ctx->status = "";
    snprintf(ctx->current_token, sizeof ctx->current_token, "%s", PHASES[0].token);
}

/* Poll /run/reborn-splash/phase written by initramfs/rcS y2_stage() hooks. */
static void poll_phase_file(SplashCtx *ctx)
{
    char buf[64];
    if (read_small_file(ctx->phase_path, buf, sizeof buf) <= 0)
        return;
    size_t n = 0;
    while (buf[n] && !isspace((unsigned char)buf[n]))
        n++;
    buf[n] = '\0';
    if (!buf[0] || strcmp(buf, ctx->last_phase_file) == 0)
        return;
    snprintf(ctx->last_phase_file, sizeof ctx->last_phase_file, "%s", buf);
    apply_token(ctx, buf);
}

/* Paint the static splash straight into the kernel framebuffer and exit.
 *
 * The panel keeps scanning out whatever it held before a reboot, so a player
 * whose first userspace painter starts late shows the last frame of the
 * previous session (a guest's screen, a menu) for the whole kernel boot. This
 * mode runs from the first init script: it needs no DRM master, no daemon and
 * no cooperation from a display service, and the image stays on screen because
 * the CRTC keeps scanning the buffer the kernel exposes as /dev/fb0. The front
 * end's own splash replaces it later without any handoff. Returns 0 when the
 * frame was drawn, 1 when there is no usable framebuffer (the caller then
 * leaves earlier artwork alone). */
static int fb_once(void)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    SplashCtx ctx;
    void *map = MAP_FAILED;
    size_t len = 0;
    int fd = -1;

    /* The first init script runs while the drivers may still be probing, so a
     * framebuffer that is not ready yet is retried briefly before giving up. */
    for (int attempt = 0; attempt < 4; attempt++) {
        if (attempt)
            usleep(50 * 1000);
        if (fd < 0) {
            if ((fd = open("/dev/fb0", O_RDWR | O_CLOEXEC)) < 0)
                continue;
        }
        if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 ||
            ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0)
            continue;
        /* The compositor writes 32-bit XRGB rows; a panel of another depth
         * keeps whatever it had rather than showing a wrong image. */
        if (var.bits_per_pixel != 32 || var.xres == 0 || var.yres == 0 ||
            fix.line_length == 0)
            break;
        len = (size_t)fix.line_length * var.yres;
        if ((map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) != MAP_FAILED)
            break;
    }
    if (fd < 0)
        return 1;
    if (map == MAP_FAILED || len == 0) {
        close(fd);
        return 1;
    }
    memset(&ctx, 0, sizeof ctx);
    ctx.drm_fd = -1;
    ctx.pixels = map;
    ctx.pitch = fix.line_length;
    ctx.width = var.xres;
    ctx.height = var.yres;
    ctx.crtc_set = 1;               /* the kernel already scans this buffer */
    ctx.status = "";
    render_frame(&ctx);
    msync(map, len, MS_SYNC);
    munmap(map, len);
    close(fd);
    printf("splash: painted %ux%u into /dev/fb0\n", var.xres, var.yres);
    return 0;
}

int main(int argc, char **argv)
{
    enum { MODE_START, MODE_QUIET, MODE_FAILED, MODE_TEST, MODE_FB_ONCE } mode = MODE_START;
    const char *test_dir = NULL;
    const char *test_sock = NULL;
    int foreground = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--quiet-if-normal") == 0) mode = MODE_QUIET;
        else if (strcmp(argv[i], "--start") == 0) mode = MODE_START;
        else if (strcmp(argv[i], "--foreground") == 0) foreground = 1;
        else if (strcmp(argv[i], "--failed") == 0) mode = MODE_FAILED;
        else if (strcmp(argv[i], "--fb-once") == 0) mode = MODE_FB_ONCE;
        else if (strcmp(argv[i], "--test") == 0 && i + 2 < argc) {
            mode = MODE_TEST;
            test_dir = argv[++i];
            test_sock = argv[++i];
        }
    }

    if (mode == MODE_FB_ONCE)
        return fb_once();

    SplashCtx ctx;
    init_ctx(&ctx, test_dir, test_sock);
    if (mode == MODE_TEST) ctx.test_mode = 1;

    if (mode == MODE_QUIET) {
        if (!is_quiet_normal_boot())
            return 1;
        enter_kd_graphics();
        return 0;
    }

    if (mode == MODE_FAILED) {
        enter_kd_graphics();
        ctx.failed = 1;
        if (drm_open_and_alloc(&ctx) == 0) {
            render_frame(&ctx);
            drm_cleanup(&ctx);
        }
        return 0;
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (!ctx.test_mode)
        enter_kd_graphics();

    mkdir(ctx.dir, 0755);

    /* Non-blocking lock keeps --start idempotent between /init and rcS. */
    if (!ctx.test_mode && !foreground) {
        ctx.lock_fd = open(ctx.lock_path, O_RDWR | O_CREAT, 0644);
        if (ctx.lock_fd >= 0 && flock(ctx.lock_fd, LOCK_EX | LOCK_NB) < 0) {
            close(ctx.lock_fd);
            return 0;
        }
    }

    int lfd = setup_socket(&ctx);
    if (lfd < 0) {
        if (ctx.lock_fd >= 0) close(ctx.lock_fd);
        return 1;
    }

    /* Initramfs /init and reborn-boot-services call "--start" synchronously
     * before normal_boot=1 loads mediatek-drm.ko: daemonize cleanly now. */
    if (!ctx.test_mode && !foreground) {
        pid_t child = fork();
        if (child < 0) {
            close(lfd);
            if (ctx.lock_fd >= 0) close(ctx.lock_fd);
            return 1;
        }
        if (child > 0) {
            char pids[32];
            snprintf(pids, sizeof pids, "%ld\n", (long)child);
            write_small_file(ctx.pid_path, pids);
            close(lfd);
            if (ctx.lock_fd >= 0) close(ctx.lock_fd);
            return 0;
        }
        setsid();
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
    }

    char pids[32];
    snprintf(pids, sizeof pids, "%ld\n", (long)getpid());
    write_small_file(ctx.pid_path, pids);

    /* DRM may not exist yet in initramfs until normal_boot=1 loads mediatek-drm.ko. */
    if (drm_open_and_alloc(&ctx) == 0)
        render_frame(&ctx);
    poll_phase_file(&ctx);
    write_state_file(&ctx);

    int released_sent = 0;
    int done = 0;
    long long start_ms = mono_ms();
    long long released_at_ms = 0;

    while (!g_stop && !done) {
        long long now = mono_ms();
        if (now - start_ms >= MAX_SPLASH_LIFETIME_MS)
            break;
        if (released_sent) {
            if (!released_at_ms)
                released_at_ms = now;
            if (now - released_at_ms >= HANDOFF_GRACE_MS)
                break;
        }
        if (!ctx.test_mode && ctx.drm_fd < 0 && !released_sent) {
            if (drm_open_and_alloc(&ctx) == 0)
                render_frame(&ctx);
        }
        poll_phase_file(&ctx);

        int wait_ms = ctx.test_mode ? 200 : (ctx.drm_fd < 0 ? 50 : 100);
        struct pollfd pfd = { .fd = lfd, .events = POLLIN };
        int pr = poll(&pfd, 1, wait_ms);
        if (pr <= 0)
            continue;

        int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) continue;

        /* Read one or more command lines while client keeps socket open. */
        char buf[512];
        size_t len = 0;
        while (!g_stop && !done) {
            struct pollfd cpfd = { .fd = cfd, .events = POLLIN };
            int cr = poll(&cpfd, 1, released_sent ? 500 : 1000);
            if (cr == 0) {
                if (released_sent) done = 1;
                break;
            }
            if (cr < 0) break;
            ssize_t n = read(cfd, buf + len, sizeof(buf) - 1 - len);
            if (n <= 0) {
                if (len > 0) {
                    buf[len] = '\0';
                    if (handle_cmd_line(&ctx, cfd, buf, &released_sent))
                        done = 1;
                }
                break;
            }
            len += (size_t)n;
            buf[len] = '\0';
            char *start = buf, *nl;
            while ((nl = strchr(start, '\n')) != NULL) {
                *nl = '\0';
                if (nl > start && nl[-1] == '\r') nl[-1] = '\0';
                if (handle_cmd_line(&ctx, cfd, start, &released_sent)) {
                    done = 1;
                    break;
                }
                start = nl + 1;
            }
            size_t rem = strlen(start);
            memmove(buf, start, rem);
            len = rem;
            if (released_sent && !released_at_ms)
                released_at_ms = mono_ms();
        }
        close(cfd);
        if (released_sent && !released_at_ms)
            released_at_ms = mono_ms();
    }

    close(lfd);
    if (ctx.sock_link_path[0])
        unlink(ctx.sock_link_path);
    unlink(ctx.sock_path);
    unlink(ctx.pid_path);
    drm_cleanup(&ctx);
    if (ctx.lock_fd >= 0) {
        close(ctx.lock_fd);
        ctx.lock_fd = -1;
    }
    return 0;
}
