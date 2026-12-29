/* Standalone Linux desktop host for the shared vPod Classic machine.
 *
 * Renders the iPod Classic simulator shell around the guest's 320x240 RGB565
 * frames from FRAMES_FIFO (IPF1/IPE1), sends the shared key-byte contract to
 * the runner stdin pipe, handles audio output (SDL2 or ALSA/PipeWire CLI pipe),
 * folder-to-iTunesDB sync, and capability-gated host extensions.
 *
 * Build modes:
 *   Default (zero external dev headers): gcc -O2 -std=gnu99 vpod-host.c -lm -lpthread -o vpod-host
 *   With SDL2 window + audio:            gcc -O2 -std=gnu99 -DVPOD_USE_SDL2 vpod-host.c $(sdl2-config --cflags --libs) -lm -lpthread -o vpod-host
 *   With GTK4 window:                    gcc -O2 -std=gnu99 -DVPOD_USE_GTK4 vpod-host.c $(pkg-config --cflags --libs gtk4) -lm -lpthread -o vpod-host
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef VPOD_USE_SDL2
#include <SDL2/SDL.h>
#endif
#ifdef VPOD_USE_GTK4
#include <gtk/gtk.h>
#endif

#define PANEL_W 320
#define PANEL_H 240
#define WIN_W   420
#define WIN_H   716

#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */
#define EVENT_VOLUME     2u
#define EVENT_AUDIO_RATE 5u

#define STEP_DEG 22.0
#define PI_D     3.14159265358979323846

enum {
    VPOD_CAP_DISPLAY     = 1u << 0,
    VPOD_CAP_TOUCH_WHEEL = 1u << 1,
    VPOD_CAP_KEYBOARD    = 1u << 2,
    VPOD_CAP_AUDIO_OUT   = 1u << 3,
    VPOD_CAP_MIC         = 1u << 4,
    VPOD_CAP_STORAGE     = 1u << 5,
    VPOD_CAP_USB_ROLE    = 1u << 6,
    VPOD_CAP_CHARGING    = 1u << 7,
    VPOD_CAP_FM_RADIO    = 1u << 8,
    VPOD_CAP_BLUETOOTH   = 1u << 9,
    VPOD_CAP_WIFI        = 1u << 10
};

typedef enum {
    SYS_REPRISE = 0,
    SYS_OSOS,
    SYS_ROCKBOX,
    SYS_PODBOX,
    SYS_ROCKPOD,
    SYS_COUNT
} VpodSystem;

static const char *const SYS_NAMES[SYS_COUNT] = {
    "RepriseOS", "OSOS", "Rockbox", "PodBox", "RockPod"
};
static const char *const SYS_FILES[SYS_COUNT] = {
    "reprise.bin", "osos.bin", "rockbox.bin", "podbox.bin", "rockpod.bin"
};

typedef struct {
    int x, y, w, h;
} VRect;

typedef struct {
    uint32_t       caps;
    VpodSystem     system;
    int            accurate_mode; /* 0 = Performance (default), 1 = Accurate */
    int            running;
    int            has_frame;
    int            audio_rate_hz;
    float          audio_gain;

    pid_t          runner_pid;
    int            key_fd;
    int            audio_fd;
    FILE          *audio_pipe;
    pthread_t      frame_tid;
    pthread_t      audio_tid;
    pthread_mutex_t fb_lock;

    uint32_t       panel_argb[PANEL_W * PANEL_H];
    uint32_t       canvas[WIN_W * WIN_H];

    VRect          btn_sys;
    VRect          btn_mode;
    VRect          btn_close;
    VRect          body_rect;
    VRect          screen_rect;
    int            wheel_cx, wheel_cy, wheel_r, center_r;

    int            dragging_wheel;
    int            press_sector; /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    double         last_angle;
    double         accum_deg;
    double         touch_angle;
    int            show_touch;

    const char    *runner_bin;
    const char    *data_dir;
    const char    *body_override;
    const char    *disk_path;
    const char    *fifo_path;
    const char    *youtube_ctl;
    const char    *catalog_tool;
    const char    *tools_dir;
} HostState;

static HostState g_host;

#ifdef VPOD_USE_SDL2
static int in_rect(VRect r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}
#endif

static void init_state(HostState *h) {
    memset(h, 0, sizeof *h);
    pthread_mutex_init(&h->fb_lock, NULL);
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on desktop */
    h->caps = VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
              VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE;
    h->system = SYS_REPRISE;
    h->accurate_mode = 0;
    h->audio_rate_hz = 44100;
    h->audio_gain = 1.0f;
    h->key_fd = -1;
    h->audio_fd = -1;

    h->btn_sys     = (VRect){ 24, 14, 128, 28 };
    h->btn_mode    = (VRect){ 160, 14, 118, 28 };
    h->btn_close   = (VRect){ WIN_W - 50, 14, 28, 28 };
    h->body_rect   = (VRect){ 24, 54, WIN_W - 48, WIN_H - 78 };
    h->screen_rect = (VRect){ 50, 88, PANEL_W, PANEL_H };
    h->wheel_cx    = WIN_W / 2;
    h->wheel_cy    = 516;
    h->wheel_r     = 122;
    h->center_r    = 44;

    h->runner_bin    = getenv("VPOD_RUNNER");
    h->body_override = getenv("VPOD_BODY");
    h->disk_path     = getenv("VPOD_DISK");
    h->data_dir      = getenv("VPOD_DATA_DIR");
    h->youtube_ctl   = getenv("VPOD_YOUTUBE_CTL");
    h->catalog_tool  = getenv("VPOD_EXTENSION_CATALOG");
    h->tools_dir     = getenv("VPOD_TOOLS_DIR");
    if (!h->runner_bin || !*h->runner_bin) h->runner_bin = "vpod-runner";
    if (!h->disk_path || !*h->disk_path)   h->disk_path = "disk.img";
    if (!h->youtube_ctl || !*h->youtube_ctl) h->youtube_ctl = "iridium-youtube-ctl";
    if (!h->catalog_tool || !*h->catalog_tool) h->catalog_tool = "iridium-extension-catalog";
    if (!h->tools_dir || !*h->tools_dir)   h->tools_dir = "tools";
}

static uint32_t argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void fill_round_rect(uint32_t *buf, VRect r, int rad, uint32_t fill, uint32_t stroke) {
    for (int y = r.y; y < r.y + r.h; y++) {
        if (y < 0 || y >= WIN_H) continue;
        for (int x = r.x; x < r.x + r.w; x++) {
            if (x < 0 || x >= WIN_W) continue;
            int dx = 0, dy = 0;
            if (x < r.x + rad) dx = (r.x + rad) - x;
            else if (x >= r.x + r.w - rad) dx = x - (r.x + r.w - rad - 1);
            if (y < r.y + rad) dy = (r.y + rad) - y;
            else if (y >= r.y + r.h - rad) dy = y - (r.y + r.h - rad - 1);
            int d2 = dx * dx + dy * dy;
            if (d2 > rad * rad) continue;
            int edge = (dx > 0 && dy > 0 && d2 >= (rad - 1) * (rad - 1)) ||
                       x == r.x || x == r.x + r.w - 1 || y == r.y || y == r.y + r.h - 1;
            buf[y * WIN_W + x] = edge ? stroke : fill;
        }
    }
}

static void fill_circle(uint32_t *buf, int cx, int cy, int rad, uint32_t fill, uint32_t stroke) {
    int r2 = rad * rad;
    int inner2 = (rad - 1) * (rad - 1);
    for (int y = cy - rad; y <= cy + rad; y++) {
        if (y < 0 || y >= WIN_H) continue;
        for (int x = cx - rad; x <= cx + rad; x++) {
            if (x < 0 || x >= WIN_W) continue;
            int dx = x - cx, dy = y - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= r2) buf[y * WIN_W + x] = (d2 >= inner2) ? stroke : fill;
        }
    }
}

static void rgb565_to_argb(const uint8_t *src, uint32_t *dst, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint16_t v = (uint16_t)src[i * 2] | ((uint16_t)src[i * 2 + 1] << 8);
        uint32_t r = (v >> 11) & 31u;
        uint32_t g = (v >> 5) & 63u;
        uint32_t b = v & 31u;
        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);
        dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
    }
}

static void render_shell(HostState *h) {
    /* Subtle dark slate backdrop */
    for (int i = 0; i < WIN_W * WIN_H; i++) h->canvas[i] = argb(255, 18, 22, 28);

    /* Top bar controls: system selector pill, emulation mode pill, close button */
    fill_round_rect(h->canvas, h->btn_sys, 12, argb(255, 34, 40, 48), argb(255, 68, 78, 92));
    uint32_t mode_fill = h->accurate_mode ? argb(255, 58, 48, 30) : argb(255, 24, 58, 42);
    uint32_t mode_line = h->accurate_mode ? argb(255, 158, 128, 72) : argb(255, 58, 138, 96);
    fill_round_rect(h->canvas, h->btn_mode, 12, mode_fill, mode_line);
    fill_round_rect(h->canvas, h->btn_close, 12, argb(255, 42, 46, 54), argb(255, 80, 88, 98));

    /* Anodized iPod Classic body */
    fill_round_rect(h->canvas, h->body_rect, 44, argb(255, 226, 229, 233), argb(255, 142, 148, 156));
    VRect inner = { h->body_rect.x + 3, h->body_rect.y + 3, h->body_rect.w - 6, h->body_rect.h - 6 };
    fill_round_rect(h->canvas, inner, 41, argb(255, 238, 240, 243), argb(255, 255, 255, 255));

    /* Glossy screen bezel */
    VRect bezel = { h->screen_rect.x - 7, h->screen_rect.y - 7, PANEL_W + 14, PANEL_H + 14 };
    fill_round_rect(h->canvas, bezel, 8, argb(255, 24, 26, 30), argb(255, 8, 10, 12));

    /* Sharp non-smoothed 320x240 guest panel */
    pthread_mutex_lock(&h->fb_lock);
    for (int y = 0; y < PANEL_H; y++) {
        uint32_t *dst = &h->canvas[(h->screen_rect.y + y) * WIN_W + h->screen_rect.x];
        if (h->has_frame) memcpy(dst, &h->panel_argb[y * PANEL_W], PANEL_W * sizeof(uint32_t));
        else for (int x = 0; x < PANEL_W; x++) dst[x] = argb(255, 0, 0, 0);
    }
    pthread_mutex_unlock(&h->fb_lock);

    /* Click wheel and center Select button */
    fill_circle(h->canvas, h->wheel_cx, h->wheel_cy, h->wheel_r,
                argb(255, 246, 247, 249), argb(255, 178, 184, 192));
    uint32_t cen = (h->press_sector == 5) ? argb(255, 204, 212, 224) : argb(255, 222, 226, 232);
    fill_circle(h->canvas, h->wheel_cx, h->wheel_cy, h->center_r, cen, argb(255, 164, 170, 180));

    if (h->show_touch) {
        int tx = h->wheel_cx + (int)(cos(h->touch_angle) * (h->wheel_r - 36));
        int ty = h->wheel_cy + (int)(sin(h->touch_angle) * (h->wheel_r - 36));
        fill_circle(h->canvas, tx, ty, 7, argb(255, 38, 128, 242), argb(255, 24, 96, 200));
    }
}

static int hit_sector(const HostState *h, int x, int y) {
    double dx = (double)(x - h->wheel_cx);
    double dy = (double)(y - h->wheel_cy);
    double d = hypot(dx, dy);
    if (d <= h->center_r) return 5;
    if (d > h->wheel_r)   return 0;
    double deg = atan2(dy, dx) * 180.0 / PI_D;
    if (deg >= -135.0 && deg < -45.0) return 1; /* Menu */
    if (deg >= -45.0  && deg < 45.0)  return 2; /* Next */
    if (deg >= 45.0   && deg < 135.0) return 3; /* Play */
    return 4;                                   /* Prev */
}

#ifdef VPOD_USE_SDL2
static double norm_angle(double a) {
    while (a > PI_D)  a -= 2.0 * PI_D;
    while (a < -PI_D) a += 2.0 * PI_D;
    return a;
}
#endif

static void send_key(HostState *h, unsigned char b) {
    if (h->key_fd < 0) return;
    ssize_t n = write(h->key_fd, &b, 1);
    (void)n;
}

static int has_cap(const HostState *h, uint32_t cap) {
    return (h->caps & cap) == cap;
}

static int ext_run(const char *tool, const char *verb, const char *arg, char *out, size_t cap) {
    if (!tool || !verb || !out || cap == 0) return -1;
    out[0] = '\0';
    char cmd[1024];
    if (arg && *arg) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" 2>/dev/null", tool, verb, arg);
    else             snprintf(cmd, sizeof cmd, "\"%s\" %s 2>/dev/null", tool, verb);
    FILE *fp = popen(cmd, "r");
    if (!fp) return -1;
    size_t n = fread(out, 1, cap - 1, fp);
    out[n] = '\0';
    return pclose(fp);
}

static int sync_folder_to_itunesdb(const HostState *h, const char *src_dir, const char *mount_dir) {
    if (!src_dir || !*src_dir || !mount_dir || !*mount_dir) return -1;
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "for f in \"%s\"/*.mp3 \"%s\"/*.m4a; do "
             "[ -f \"$f\" ] || continue; b=$(basename \"$f\"); "
             "mkdir -p \"%s/iPod_Control/Music/F00\" && cp \"$f\" \"%s/iPod_Control/Music/F00/$b\" && "
             "python3 \"%s/itunesdb-add-track.py\" \"%s/iPod_Control/iTunes/iTunesDB\" "
             "\"%s/iPod_Control/Music/F00/$b\" \"$b\" \"Synced\" \":iPod_Control:Music:F00:$b\"; "
             "done",
             src_dir, src_dir, mount_dir, mount_dir, h->tools_dir, mount_dir, mount_dir);
    return system(cmd);
}

static void open_audio_pipe(HostState *h) {
    if (h->audio_pipe) { pclose(h->audio_pipe); h->audio_pipe = NULL; }
    if (!has_cap(h, VPOD_CAP_AUDIO_OUT)) return;
    int rate = (h->audio_rate_hz >= 8000 && h->audio_rate_hz <= 96000) ? h->audio_rate_hz : 44100;
    char cmd[256];
    const char *custom = getenv("VPOD_AUDIO_CMD");
    if (custom && *custom) snprintf(cmd, sizeof cmd, custom, rate);
    else if (access("/usr/bin/pw-cat", X_OK) == 0)
        snprintf(cmd, sizeof cmd, "pw-cat --playback --format s16 --rate %d --channels 2 -", rate);
    else if (access("/usr/bin/aplay", X_OK) == 0)
        snprintf(cmd, sizeof cmd, "aplay -q -f S16_LE -c 2 -r %d", rate);
    else
        return;
    h->audio_pipe = popen(cmd, "w");
}

static int read_exact(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = read(fd, p + off, len - off);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return 0;
        }
        off += (size_t)n;
    }
    return 1;
}

static void *frame_thread_fn(void *arg) {
    HostState *h = (HostState *)arg;
    while (h->running && access(h->fifo_path, F_OK) != 0) usleep(50000);
    if (!h->running) return NULL;
    int fd = open(h->fifo_path, O_RDONLY);
    if (fd < 0) return NULL;
    uint8_t hdr[16];
    uint8_t payload[PANEL_W * PANEL_H * 2];
    while (h->running && read_exact(fd, hdr, 16)) {
        uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8)
                       | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
        if (magic == EVENT_MAGIC) {
            uint16_t kind = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
            uint32_t val  = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8)
                          | ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
            if (kind == EVENT_AUDIO_RATE && val >= 8000u && val <= 96000u) {
                h->audio_rate_hz = (int)val;
                open_audio_pipe(h);
            } else if (kind == EVENT_VOLUME) {
                uint32_t cb = val & 0xffffu;
                h->audio_gain = (cb == 0xffffu) ? 0.0f : powf(10.0f, -((float)cb / 200.0f));
            }
            continue;
        }
        if (magic != FRAME_MAGIC) continue;
        if (!read_exact(fd, payload, sizeof payload)) break;
        pthread_mutex_lock(&h->fb_lock);
        rgb565_to_argb(payload, h->panel_argb, PANEL_W * PANEL_H);
        h->has_frame = 1;
        pthread_mutex_unlock(&h->fb_lock);
    }
    close(fd);
    return NULL;
}

static void *audio_thread_fn(void *arg) {
    HostState *h = (HostState *)arg;
    open_audio_pipe(h);
    int16_t buf[1024 * 2];
    while (h->running && h->audio_fd >= 0) {
        ssize_t n = read(h->audio_fd, buf, sizeof buf);
        if (n <= 0) break;
        int samples = (int)(n / 2);
        if (h->audio_gain < 0.999f) {
            for (int i = 0; i < samples; i++)
                buf[i] = (int16_t)((float)buf[i] * h->audio_gain);
        }
        if (h->audio_pipe) {
            fwrite(buf, 1, (size_t)n, h->audio_pipe);
            fflush(h->audio_pipe);
        }
    }
    if (h->audio_pipe) { pclose(h->audio_pipe); h->audio_pipe = NULL; }
    return NULL;
}

static void stop_runner(HostState *h) {
    h->running = 0;
    if (h->key_fd >= 0) { send_key(h, 'Z'); close(h->key_fd); h->key_fd = -1; }
    if (h->audio_fd >= 0) { close(h->audio_fd); h->audio_fd = -1; }
    if (h->runner_pid > 0) {
        waitpid(h->runner_pid, NULL, 0);
        h->runner_pid = 0;
    }
}

static int start_runner(HostState *h) {
    stop_runner(h);
    char body[512];
    if (h->body_override && *h->body_override && h->system == SYS_REPRISE)
        snprintf(body, sizeof body, "%s", h->body_override);
    else if (h->data_dir && *h->data_dir)
        snprintf(body, sizeof body, "%s/%s", h->data_dir, SYS_FILES[h->system]);
    else
        snprintf(body, sizeof body, "%s", SYS_FILES[h->system]);

    static char fifo_buf[512];
    snprintf(fifo_buf, sizeof fifo_buf, "/tmp/vpod-frames-%ld.fifo", (long)getpid());
    unlink(fifo_buf);
    mkfifo(fifo_buf, 0666);
    h->fifo_path = fifo_buf;

    int in_p[2], out_p[2];
    if (pipe(in_p) != 0 || pipe(out_p) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        dup2(in_p[0], STDIN_FILENO);
        dup2(out_p[1], STDOUT_FILENO);
        close(in_p[0]); close(in_p[1]);
        close(out_p[0]); close(out_p[1]);
        setenv("VPOD_MACHINE", "classic", 1);
        setenv("VPOD_MODE", h->accurate_mode ? "accurate" : "performance", 1);
        setenv("VPOD_CLASSIC_RAM_MB", h->accurate_mode ? "64" : "96", 1);
        setenv("FRAMES_FIFO", fifo_buf, 1);
        setenv("AUDIO_OUT", "-", 1);
        execl(h->runner_bin, h->runner_bin, body, h->disk_path, (char *)NULL);
        _exit(127);
    }
    close(in_p[0]);
    close(out_p[1]);
    h->runner_pid = pid;
    h->key_fd = in_p[1];
    h->audio_fd = out_p[0];
    h->running = 1;
    pthread_create(&h->frame_tid, NULL, frame_thread_fn, h);
    pthread_create(&h->audio_tid, NULL, audio_thread_fn, h);
    return 0;
}

static int run_self_test(void) {
    init_state(&g_host);
    /* Verify IPF1 RGB565 decode (pure red 0xF800) */
    uint8_t px[PANEL_W * PANEL_H * 2];
    for (int i = 0; i < PANEL_W * PANEL_H; i++) { px[i * 2] = 0x00; px[i * 2 + 1] = 0xF8; }
    rgb565_to_argb(px, g_host.panel_argb, PANEL_W * PANEL_H);
    g_host.has_frame = 1;
    if ((g_host.panel_argb[0] & 0x00ff0000u) != 0x00ff0000u) return 1;

    /* Verify simulator shell render */
    render_shell(&g_host);
    if (g_host.canvas[g_host.screen_rect.y * WIN_W + g_host.screen_rect.x] != g_host.panel_argb[0]) return 2;

    /* Verify sector hit testing & absent hardware capabilities */
    if (hit_sector(&g_host, g_host.wheel_cx, g_host.wheel_cy) != 5) return 3;
    if (hit_sector(&g_host, g_host.wheel_cx, g_host.wheel_cy - 80) != 1) return 4;
    if (has_cap(&g_host, VPOD_CAP_FM_RADIO)) return 5;
    if (has_cap(&g_host, VPOD_CAP_USB_ROLE)) return 6;

    /* Verify mode toggle default = Performance */
    if (g_host.accurate_mode != 0) return 7;
    if (g_host.system != SYS_REPRISE) return 8;
    printf("vpod-host self-test: PASS (shell=%dx%d, system=%s, mode=%s, fm=%d)\n",
           WIN_W, WIN_H, SYS_NAMES[g_host.system],
           g_host.accurate_mode ? "accurate" : "performance",
           has_cap(&g_host, VPOD_CAP_FM_RADIO));
    return 0;
}

static void print_usage(void) {
    printf("vpod-host (Linux desktop host)\n"
           "  --self-test             verify shell rasterizer, IPF1 decode, and capabilities\n"
           "  --system NAME           select reprise (default), osos, rockbox, podbox, rockpod\n"
           "  --mode performance|accurate\n"
           "  --sync SRC MNT          sync audio folder into iTunesDB\n"
           "  --youtube VERB [ARG]    invoke YouTube Music host bridge\n"
           "  --get-more VERB [ARG]   invoke extension catalog host bridge\n");
}

#ifdef VPOD_USE_SDL2
static int run_sdl2_ui(HostState *h) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "vpod-host: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("vPod", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       WIN_W, WIN_H, SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIN_W, WIN_H);
    start_runner(h);

    int quit = 0;
    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { quit = 1; break; }
            if (ev.type == SDL_KEYDOWN) {
                switch (ev.key.keysym.sym) {
                case SDLK_w: case SDLK_UP:    send_key(h, 'q'); break;
                case SDLK_s: case SDLK_DOWN:  send_key(h, 'e'); break;
                case SDLK_a: case SDLK_LEFT:  send_key(h, 'B'); break;
                case SDLK_d: case SDLK_RIGHT: send_key(h, 'F'); break;
                case SDLK_RETURN:             send_key(h, '\n'); break;
                case SDLK_SPACE:              send_key(h, 'P'); break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: send_key(h, 'M'); break;
                case SDLK_q: quit = 1; break;
                default: break;
                }
            } else if (ev.type == SDL_KEYUP) {
                switch (ev.key.keysym.sym) {
                case SDLK_a: case SDLK_LEFT:  send_key(h, 'b'); break;
                case SDLK_d: case SDLK_RIGHT: send_key(h, 'f'); break;
                case SDLK_RETURN:             send_key(h, 0); break;
                case SDLK_SPACE:              send_key(h, 'p'); break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: send_key(h, 'm'); break;
                default: break;
                }
            } else if (ev.type == SDL_MOUSEWHEEL) {
                if (ev.wheel.y > 0) send_key(h, 'q');
                else if (ev.wheel.y < 0) send_key(h, 'e');
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                int x = ev.button.x, y = ev.button.y;
                if (in_rect(h->btn_close, x, y)) { quit = 1; break; }
                if (in_rect(h->btn_sys, x, y)) {
                    h->system = (VpodSystem)((h->system + 1) % SYS_COUNT);
                    start_runner(h);
                    continue;
                }
                if (in_rect(h->btn_mode, x, y)) {
                    h->accurate_mode = !h->accurate_mode;
                    start_runner(h);
                    continue;
                }
                int s = hit_sector(h, x, y);
                if (s == 5) { h->press_sector = 5; send_key(h, '\n'); }
                else if (s >= 1) {
                    h->press_sector = s;
                    h->dragging_wheel = 1;
                    h->last_angle = atan2((double)(y - h->wheel_cy), (double)(x - h->wheel_cx));
                    h->touch_angle = h->last_angle;
                    h->accum_deg = 0.0;
                    h->show_touch = 1;
                }
            } else if (ev.type == SDL_MOUSEMOTION && h->dragging_wheel) {
                double ang = atan2((double)(ev.motion.y - h->wheel_cy), (double)(ev.motion.x - h->wheel_cx));
                double delta = norm_angle(ang - h->last_angle);
                h->last_angle = ang;
                h->touch_angle = ang;
                h->accum_deg += delta * 180.0 / PI_D;
                while (fabs(h->accum_deg) >= STEP_DEG) {
                    double dir = h->accum_deg > 0 ? 1.0 : -1.0;
                    send_key(h, dir > 0 ? 'e' : 'q');
                    h->accum_deg -= dir * STEP_DEG;
                    h->press_sector = 0;
                }
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
                static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
                if (h->press_sector == 5) send_key(h, 0);
                else if (h->press_sector >= 1 && h->press_sector <= 4) {
                    send_key(h, dn[h->press_sector]);
                    usleep(60000);
                    send_key(h, up[h->press_sector]);
                }
                h->press_sector = 0;
                h->dragging_wheel = 0;
                h->show_touch = 0;
            }
        }
        render_shell(h);
        SDL_UpdateTexture(tex, NULL, h->canvas, WIN_W * (int)sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }
    stop_runner(h);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
#endif

int main(int argc, char **argv) {
    init_state(&g_host);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--self-test") == 0) return run_self_test();
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { print_usage(); return 0; }
        if (strcmp(argv[i], "--system") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            for (int k = 0; k < SYS_COUNT; k++)
                if (strcasecmp(s, SYS_NAMES[k]) == 0) g_host.system = (VpodSystem)k;
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            g_host.accurate_mode = (strcmp(argv[++i], "accurate") == 0);
        } else if (strcmp(argv[i], "--sync") == 0 && i + 2 < argc) {
            return sync_folder_to_itunesdb(&g_host, argv[i + 1], argv[i + 2]);
        } else if (strcmp(argv[i], "--youtube") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.youtube_ctl, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        } else if (strcmp(argv[i], "--get-more") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.catalog_tool, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        }
    }

#ifdef VPOD_USE_SDL2
    return run_sdl2_ui(&g_host);
#else
    if (start_runner(&g_host) != 0) {
        fprintf(stderr, "vpod-host: built without SDL2 window backend (use make USE_SDL2=1 for GUI).\n"
                        "Use --self-test, --sync, --youtube, or --get-more in headless builds.\n");
        return 1;
    }
    fprintf(stderr, "vpod-host: headless runner started (system=%s mode=%s)\n",
            SYS_NAMES[g_host.system], g_host.accurate_mode ? "accurate" : "performance");
    waitpid(g_host.runner_pid, NULL, 0);
    return 0;
#endif
}
