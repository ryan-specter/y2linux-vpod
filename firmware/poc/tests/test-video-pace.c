#define _GNU_SOURCE
/*
 * Video pacing through a small pipe. macOS FIFOs hold 8 KiB and one 320x240
 * IPV2 frame is 115,216 bytes, so a runner that drains the helper's pipe
 * only on the 8 ms housekeeping tick plays Classic video at ~8 fps instead
 * of the helper's 25 fps (VPOD-7 measured ~7-9 fps in the app; a fake runner
 * polling every 2 ms got 25 fps). The shared runner drains every slice:
 * video_drain() is called from cpu.c periodic(). This drives the real
 * video.c with a fake 25 fps IPV2 helper through an 8 KiB FIFO (shrunk with
 * F_SETPIPE_SZ where the host allows it; Darwin FIFOs are 8 KiB already) and
 * counts the frames the sink accepts in a 3 s film:
 *   - housekeeping only (video_poll every 8 ms): ~25-30 of 75 frames;
 *   - per-slice drain (video_drain every 300 us, video_poll every 8 ms):
 *     all 75 frames, ~25 fps, last pts 2960 ms;
 *   - WFI sleep cadence (video_drain every 2 ms): all 75 frames.
 * The .sh checks the cpu.c/video.c/video.h wiring.
 */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "media.h"
#include "video.c"

static long long now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ---- the fake podium-video helper: this binary, VPOD_PACE_HELPER=1 ---- */
static int helper_main(int argc, char **argv) {
    const char *fifo = argc > 2 ? argv[2] : NULL;
    const char *meta = argc > 3 ? argv[3] : NULL;
    int yuv = argc > 6 && !strcmp(argv[6], "yuv");
    const char *delay = getenv("VPOD_PACE_DELAY_MS");
    if (delay && atoi(delay) > 0) usleep((useconds_t)atoi(delay) * 1000);
    if (!fifo) return 2;
    int fd = open(fifo, O_WRONLY);
    if (fd < 0) return 1;
    if (meta && *meta) {
        FILE *f = fopen(meta, "w");
        if (f) { fputs("duration_ms=3000\nwidth=320\nheight=240\naudio_rate=48000\n", f); fclose(f); }
    }
    enum { W = 320, H = 240, N = 75, STEP_MS = 40 };
    size_t payload = yuv ? (size_t)W * H * 3 / 2 : (size_t)W * H * 2;
    uint8_t *buf = malloc(16 + payload);
    if (!buf) return 1;
    memset(buf, 0, 16);
    memset(buf + 16, yuv ? 0x80 : 0x5a, payload);
    long long zero = now_ms();
    for (int i = 0; i < N; i++) {
        long long due = zero + (long long)i * STEP_MS;
        long long now = now_ms();
        if (due > now) usleep((useconds_t)((due - now) * 1000));
        put32(buf, yuv ? 0x32565049u : 0x31565049u);   /* "IPV2" / "IPV1" */
        put16(buf + 4, W);
        put16(buf + 6, H);
        put32(buf + 8, (uint32_t)(i + 1));
        put32(buf + 12, (uint32_t)(i * STEP_MS));
        size_t off = 0, len = 16 + payload;
        while (off < len) {
            ssize_t n = write(fd, buf + off, len - off);
            if (n < 0) { if (errno == EINTR) continue; close(fd); return 1; }
            if (n == 0) break;
            off += (size_t)n;
        }
    }
    close(fd);
    return 0;
}

/* media.h and frameout.h stubs: this is video.c without the disk or app. */
void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b) {
    (void)p; (void)w; (void)h; (void)s; (void)b;
}
void media_init(void) {}
void media_select(const char *payload) { (void)payload; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf) { (void)lba; (void)n; (void)buf; }
int media_serial(void) { return 1; }
int media_file(char *out, size_t out_len) { (void)out; (void)out_len; return -1; }
int media_current(char *out, size_t out_len) { (void)out; (void)out_len; return -1; }

static int g_presented;
static long long g_arrive[128];
static int count_sink(const uint8_t *p, int w, int h) {
    (void)p; (void)w; (void)h;
    if (g_presented < 128) g_arrive[g_presented] = now_us();
    g_presented++;
    return 1;
}

/* Make the FIFO hold one 8 KiB chunk like a Darwin FIFO. 0: unknown, the
 * host kept its default (64 KiB) pipe and the housekeeping-only case is not
 * asserted to starve. */
static int shrink_pipe(int fd) {
#ifdef F_SETPIPE_SZ
    int r = fcntl(fd, F_SETPIPE_SZ, 8192);
    return r > 0 && r <= 16384;
#elif defined(__APPLE__)
    (void)fd;
    return 1;
#else
    (void)fd;
    return 0;
#endif
}

static int run_mode(const char *name, int slice_us, int poll_us, int small) {
    long long t0 = now_us(), end = t0 + 3350 * 1000;
    long long next_slice = t0, next_poll = t0, drains = 0, polls = 0;
    video_stop();
    g_presented = 0;
    g_idx_valid = 0;
    g_audio_pts_valid = 0;
    snprintf(g_file, sizeof g_file, "%s", "pace-clip.m4v");
    assert(decode_start_at(0) == 0);
    int small_here = shrink_pipe(g_fd);
    while (now_us() < end) {
        long long t = now_us();
        if (slice_us > 0 && t >= next_slice) {
            video_drain();
            drains++;
            next_slice += slice_us;
            if (next_slice < t) next_slice = t;
        }
        if (poll_us > 0 && t >= next_poll) {
            video_poll();
            polls++;
            next_poll += poll_us;
            if (next_poll < t) next_poll = t;
        }
        long long wake = end;
        if (slice_us > 0 && next_slice < wake) wake = next_slice;
        if (poll_us > 0 && next_poll < wake) wake = next_poll;
        long long dt = wake - now_us();
        if (dt > 0) usleep((useconds_t)(dt < 400 ? dt : 400));
    }
    int n = g_presented;
    double span_ms = n > 1 ? (double)(g_arrive[n - 1] - g_arrive[0]) / 1000.0 : 0.0;
    double fps = span_ms > 0 ? (double)(n - 1) * 1000.0 / span_ms : 0.0;
    printf("pace: %-24s slice=%4d us poll=%d us drains=%lld polls=%lld frames=%2d/75 span=%.2fs fps=%.1f pts=%d%s\n",
           name, slice_us, poll_us, drains, polls, n, span_ms / 1000.0, fps, g_host_pts_ms,
           small_here ? "" : " (pipe not shrunk)");
    fflush(stdout);
    if (slice_us > 0) {
        assert(n == 75);
        assert(g_host_pts_ms == 2960);
        assert(fps >= 22.0 && fps <= 27.0);
    } else if (small && small_here) {
        assert(n <= 40);                    /* one 8 KiB chunk per 8 ms tick */
    }
    video_stop();
    return n;
}

int main(int argc, char **argv) {
    if (getenv("VPOD_PACE_HELPER")) return helper_main(argc, argv);
    if (argc < 2) { fprintf(stderr, "usage: %s <self-path-for-PODIUM_VIDEO>\n", argv[0]); return 2; }
    char tmp[] = "/tmp/test-video-pace.XXXXXX";
    assert(mkdtemp(tmp) != NULL);
    setenv("RUNNER_TMP", tmp, 1);
    setenv("PODIUM_VIDEO", argv[1], 1);
    setenv("VPOD_PACE_HELPER", "1", 1);
    setenv("VPOD_PACE_DELAY_MS", "200", 1);
    video_set_yuv_sink(count_sink);
    int old = run_mode("housekeeping only", 0, 8000, 1);
    int fast = run_mode("per-slice drain 300us", 300, 8000, 1);
    int sleep = run_mode("per-slice drain 2ms", 2000, 8000, 1);
    video_set_yuv_sink(NULL);
    if (fast < 70 || sleep < 70) { fprintf(stderr, "test-video-pace: FAIL\n"); return 1; }
    printf("test-video-pace: ok (8 ms only %d/75 -> per-slice %d/75 and 2 ms %d/75)\n", old, fast, sleep);
    return 0;
}
