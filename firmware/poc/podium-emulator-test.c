/*
 * podium-emulator-test — development stand-in for the Apple-firmware runtime.
 *
 * This program exercises the seam that the real runtime will use: it receives
 * the panel device, renders a 320x240 guest-sized frame, upscales that frame
 * 1.5x to the Y2's 480x360 panel, reads the wheel and buttons, and exits on a
 * signal or after a requested number of seconds.
 *
 * It is deliberately not a product. It has no Apple code, no audio, no storage
 * and no platform services. Its only purpose is to prove on the player that
 * the conduit hand-off, the 1.5x presentation path and evdev input work before
 * the guest loader exists. The real emulator replaces this file at
 * /usr/bin/podium-emulator.
 *
 * Usage: podium-emulator-test [--seconds N] [--capture FILE] [FRAMEBUFFER]
 *
 * The conduit starts it with /dev/fb0 as the only argument. A capture is a raw
 * 480x360 XRGB8888 frame, stride included, for inspection over SSH.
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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SOURCE_WIDTH 320
#define SOURCE_HEIGHT 240
#define MAX_INPUTS 32
#define LOG_PATH "/data/podium/logs/emulator-test.log"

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
};

/* A guest-sized frame in the same pixel format as the panel. */
struct frame {
    uint32_t pixels[SOURCE_WIDTH * SOURCE_HEIGHT];
};

/* Evdev nodes and the marker that proves wheel and key events reach userspace. */
struct inputs {
    int fd[MAX_INPUTS];
    char name[MAX_INPUTS][64];
    int count;
    int marker_x;
    int marker_y;
};

static volatile sig_atomic_t stopping;

/* Set by SIGTERM/SIGINT so the main loop can leave cleanly. */
static void on_signal(int signo)
{
    (void)signo;
    stopping = 1;
}

/* Append one line to the development log and stderr. Failure to log is not
 * fatal: the panel is the primary output. */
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

/* Compose an XRGB8888 value from 8-bit channels. */
static uint32_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

/* Clip a source rectangle and fill it with one colour. */
static void source_fill(struct frame *frame, int x, int y, int w, int h,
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
            frame->pixels[row * SOURCE_WIDTH + col] = colour;
}

/* Build the static test image. The corner blocks, three top bars, grid and
 * ring make it possible to verify orientation and scaling from a raw frame
 * without relying on a font. */
static void build_background(struct frame *frame)
{
    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        for (int x = 0; x < SOURCE_WIDTH; x++) {
            uint8_t r = (uint8_t)(x * 255 / (SOURCE_WIDTH - 1));
            uint8_t g = (uint8_t)(y * 255 / (SOURCE_HEIGHT - 1));
            uint8_t b = 96;
            frame->pixels[y * SOURCE_WIDTH + x] = rgb(r, g, b);
        }
    }

    /* Three saturated bars expose channel order after scaling. */
    source_fill(frame, 0, 0, SOURCE_WIDTH, 16, rgb(255, 0, 0));
    source_fill(frame, 0, 16, SOURCE_WIDTH, 16, rgb(0, 255, 0));
    source_fill(frame, 0, 32, SOURCE_WIDTH, 16, rgb(0, 0, 255));

    /* One-pixel source grid becomes a 1.5-pixel grid on the panel. */
    for (int x = 0; x < SOURCE_WIDTH; x += 40)
        source_fill(frame, x, 48, 1, SOURCE_HEIGHT - 48, rgb(200, 200, 200));
    for (int y = 48; y < SOURCE_HEIGHT; y += 40)
        source_fill(frame, 0, y, SOURCE_WIDTH, 1, rgb(200, 200, 200));

    /* A ring centred in the guest frame proves the 1.5x geometry. */
    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        for (int x = 0; x < SOURCE_WIDTH; x++) {
            int dx = x - SOURCE_WIDTH / 2;
            int dy = y - SOURCE_HEIGHT / 2;
            int d2 = dx * dx + dy * dy;
            if (d2 >= 68 * 68 && d2 <= 72 * 72)
                frame->pixels[y * SOURCE_WIDTH + x] = rgb(255, 160, 0);
        }
    }

    /* Corner blocks: red, green, blue and white, inset from the border. */
    source_fill(frame, 10, 58, 14, 14, rgb(255, 0, 0));
    source_fill(frame, SOURCE_WIDTH - 24, 58, 14, 14, rgb(0, 255, 0));
    source_fill(frame, 10, SOURCE_HEIGHT - 24, 14, 14, rgb(0, 0, 255));
    source_fill(frame, SOURCE_WIDTH - 24, SOURCE_HEIGHT - 24, 14, 14,
                 rgb(255, 255, 255));

    /* A four-pixel source border stays visible after scaling. */
    source_fill(frame, 0, 0, SOURCE_WIDTH, 4, rgb(255, 255, 0));
    source_fill(frame, 0, SOURCE_HEIGHT - 4, SOURCE_WIDTH, 4, rgb(255, 255, 0));
    source_fill(frame, 0, 0, 4, SOURCE_HEIGHT, rgb(255, 255, 0));
    source_fill(frame, SOURCE_WIDTH - 4, 0, 4, SOURCE_HEIGHT, rgb(255, 255, 0));
}

/* Overlay the wheel/key marker on a copy of the static background. */
static void draw_marker(struct frame *frame, int marker_x, int marker_y)
{
    source_fill(frame, marker_x - 16, marker_y - 16, 32, 32, rgb(0, 0, 0));
    source_fill(frame, marker_x - 12, marker_y - 12, 24, 24, rgb(255, 255, 255));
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
 * 480x360. This halves the number of four-sample blends compared with a direct
 * 2D loop and keeps both rows in cache. */
static void scale_frame(struct panel *panel, const struct frame *frame,
                        uint32_t *intermediate, const struct tap *x_taps,
                        const struct tap *y_taps)
{
    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        const uint32_t *source_row = frame->pixels + y * SOURCE_WIDTH;
        uint32_t *scaled_row = intermediate + y * panel->width;

        for (int x = 0; x < panel->width; x++) {
            const struct tap *tx = &x_taps[x];
            scaled_row[x] = lerp(source_row[tx->first], source_row[tx->second],
                                 tx->weight);
        }
    }

    for (int y = 0; y < panel->height; y++) {
        const struct tap *ty = &y_taps[y];
        const uint32_t *row0 = intermediate + ty->first * panel->width;
        const uint32_t *row1 = intermediate + ty->second * panel->width;
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * panel->stride);

        for (int x = 0; x < panel->width; x++)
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
        logline("panel: short stride %d for %dx%d", panel->stride, panel->width,
                panel->height);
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

/* Ask fbdev to present the mapped pixels. Some DRM fbdev emulations need this
 * nudge; it also makes the frame visible before the next vertical interval. */
static void panel_present(struct panel *panel)
{
    struct fb_var_screeninfo var = panel->var;

    var.activate = FB_ACTIVATE_NOW;
    if (ioctl(panel->fd, FBIOPAN_DISPLAY, &var) < 0)
        logline("panel: pan failed: %s", strerror(errno));
}

/* Close the panel mapping; safe on a partially opened panel. */
static void panel_close(struct panel *panel)
{
    if (panel->mapping)
        munmap(panel->mapping, panel->mapping_bytes);
    if (panel->fd >= 0)
        close(panel->fd);
    memset(panel, 0, sizeof(*panel));
    panel->fd = -1;
}

/* Open every evdev node. The wheel and navigation devices are identified by
 * name for logging, but all readable nodes are polled so a board revision with
 * different numbering still works. */
static void inputs_open(struct inputs *inputs)
{
    inputs->count = 0;
    inputs->marker_x = 80;
    inputs->marker_y = 180;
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
        inputs->fd[inputs->count] = fd;
        snprintf(inputs->name[inputs->count], sizeof(inputs->name[0]), "%s",
                 name);
        logline("input %s: %s", path, name);
        inputs->count++;
    }
    logline("input: %d node(s)", inputs->count);
}

/* Poll input for up to timeout_ms. Wheel motion moves the marker horizontally;
 * any key press moves it vertically. This only proves delivery; the real
 * runtime owns the binding policy. */
static void inputs_poll(struct inputs *inputs, int timeout_ms)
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
             n += (ssize_t)sizeof(*events)) {
            const struct input_event *event =
                &events[n / (ssize_t)sizeof(*events)];

            if (event->type == EV_REL || event->type == EV_ABS) {
                if (event->value > 0)
                    inputs->marker_x += 8;
                else if (event->value < 0)
                    inputs->marker_x -= 8;
            } else if (event->type == EV_KEY && event->value == 1) {
                inputs->marker_y += 8;
            }
        }
    }

    if (inputs->marker_x < 20)
        inputs->marker_x = 20;
    if (inputs->marker_x > SOURCE_WIDTH - 20)
        inputs->marker_x = SOURCE_WIDTH - 20;
    if (inputs->marker_y < 60)
        inputs->marker_y = 60;
    if (inputs->marker_y > SOURCE_HEIGHT - 20)
        inputs->marker_y = SOURCE_HEIGHT - 20;
}

/* Close all input nodes. */
static void inputs_close(struct inputs *inputs)
{
    for (int i = 0; i < inputs->count; i++)
        if (inputs->fd[i] >= 0)
            close(inputs->fd[i]);
}

/* Write the last mapped frame to a raw file for host-side inspection. The
 * format is exactly the panel layout: 480x360 XRGB8888, stride included. */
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
        ssize_t written = write(fd, panel->mapping + done,
                                panel->mapping_bytes - done);
        if (written <= 0) {
            logline("capture: write failed: %s", strerror(errno));
            close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    close(fd);
    logline("capture: %zu bytes to %s", done, path);
    return 0;
}

/* Parse arguments, run the frame loop, then optionally capture the last frame.
 * The return value is 0 when the panel was usable, 1 otherwise. */
int main(int argc, char **argv)
{
    const char *framebuffer = "/dev/fb0";
    const char *capture = NULL;
    int seconds = 0;
    struct panel panel;
    struct inputs inputs;
    struct frame frame;
    struct frame background;
    uint32_t intermediate[SOURCE_HEIGHT * 480];
    struct tap x_taps[480];
    struct tap y_taps[360];
    struct timespec start;
    struct timespec now;
    unsigned long frames = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture = argv[++i];
        } else {
            framebuffer = argv[i];
        }
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    mkdir("/data/podium", 0700);
    mkdir("/data/podium/logs", 0700);

    logline("test-runtime: starting on %s", framebuffer);
    if (panel_open(&panel, framebuffer) < 0)
        return 1;
    if (panel.width != 480 || panel.height != 360) {
        logline("test-runtime: expected 480x360, got %dx%d", panel.width,
                panel.height);
        panel_close(&panel);
        return 1;
    }

    build_taps(x_taps, panel.width, SOURCE_WIDTH);
    build_taps(y_taps, panel.height, SOURCE_HEIGHT);
    build_background(&background);
    inputs_open(&inputs);

    clock_gettime(CLOCK_MONOTONIC, &start);
    while (!stopping) {
        if (seconds > 0) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - start.tv_sec >= seconds)
                break;
        }

        memcpy(&frame, &background, sizeof(frame));
        draw_marker(&frame, inputs.marker_x, inputs.marker_y);
        scale_frame(&panel, &frame, intermediate, x_taps, y_taps);
        panel_present(&panel);
        frames++;
        inputs_poll(&inputs, 0);
    }

    clock_gettime(CLOCK_MONOTONIC, &now);
    double elapsed = (double)(now.tv_sec - start.tv_sec) +
                     (double)(now.tv_nsec - start.tv_nsec) / 1e9;
    logline("test-runtime: %lu frames in %.2fs (%.1f fps), marker %d,%d", frames,
            elapsed, elapsed > 0 ? (double)frames / elapsed : 0.0,
            inputs.marker_x, inputs.marker_y);

    capture_frame(&panel, capture);
    inputs_close(&inputs);
    panel_close(&panel);
    logline("test-runtime: stopped");
    return 0;
}
