#define _GNU_SOURCE
/*
 * Host movie timing: the real video.c frame gate against the real
 * podium-video helper. A first frame delayed 3 s while the guest AAC
 * clock advances must not starve every later picture; normal pacing,
 * pause/resume and a fresh seek must still present frames. The 400 ms
 * late-drop in take_frame() is not raised.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "media.h"
#include "video.c"

static int g_presented;
static int g_last_w, g_last_h;
static int g_audio_clock;
static long long g_audio_wall;

/* Count frames the Classic sink actually accepted. Drops inside take_frame()
 * increment g_frames without reaching this sink. */
static int count_sink(const uint8_t *p, int w, int h)
{
    (void)p;
    g_presented++;
    g_last_w = w;
    g_last_h = h;
    return 1;                   /* 1: consumed, do not also call frameout */
}

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{
    (void)p; (void)w; (void)h; (void)s; (void)b;
}

void media_init(void) {}
void media_select(const char *payload) { (void)payload; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf)
{
    (void)lba; (void)n; (void)buf;
}
int media_serial(void) { return 1; }
int media_file(char *out, size_t out_len)
{
    (void)out; (void)out_len;
    return -1;
}
int media_current(char *out, size_t out_len)
{
    (void)out; (void)out_len;
    return -1;
}

/* Drive the guest AAC clock. Wall time advances the clock only while the
 * helper is not paused, matching the guest DSP stopping on Play/Pause. */
static void pump_audio(int duration_ms)
{
    long long end = now_ms() + duration_ms;
    if (!g_audio_wall) g_audio_wall = now_ms();
    while (now_ms() < end) {
        long long now = now_ms();
        if (!video_paused())
            g_audio_clock += (int)(now - g_audio_wall);
        g_audio_wall = now;
        g_audio_pts_valid = 1;
        g_audio_pts_ms = g_audio_clock;
        g_last_audio_pts = g_audio_clock;
        g_audio_pts_at = now;
        video_poll();
        usleep(8000);
    }
}

static void start_movie(const char *path, int start_ms)
{
    video_stop();
    g_presented = 0;
    snprintf(g_file, sizeof g_file, "%s", path);
    g_idx_valid = 0;
    g_audio_pts_valid = 0;
    g_av_lag_ms = 180;
    g_audio_clock = start_ms;
    g_audio_wall = 0;
    assert(decode_start_at(start_ms) == 0);
}

int main(int argc, char **argv)
{
    const char *movie, *helper, *delayed;
    char tmp[] = "/tmp/video-catchup.XXXXXX";
    int presented_delay, presented_normal, presented_pause, host_after_seek;

    if (argc < 4) {
        fprintf(stderr, "usage: test-video-catchup <movie> <podium-video> <delayed-helper>\n");
        return 2;
    }
    movie = argv[1];
    helper = argv[2];
    delayed = argv[3];
    assert(mkdtemp(tmp) != NULL);
    setenv("RUNNER_TMP", tmp, 1);
    /* The Classic runner registers a planar-YUV sink, so the real helper is
     * asked for "IPV2" frames here too; count_sink accepts either format. */
    video_set_yuv_sink(count_sink);

    /* Delayed first frame + advancing AAC: current helper resets its pacing
     * deadline, so every picture stays >400 ms late and the sink stays empty. */
    setenv("PODIUM_VIDEO", delayed, 1);
    start_movie(movie, 0);
    pump_audio(4500);
    g_presented = 0;
    pump_audio(1000);
    presented_delay = g_presented;
    fprintf(stderr, "catchup: delayed first frame presented %d host_pts %d audio %d\n",
            presented_delay, g_host_pts_ms, g_audio_pts_ms);
    video_stop();
    if (presented_delay < 20) {             /* of 25 in this second */
        fprintf(stderr, "test-video-catchup: FAIL delayed first frame starved the sink (%d frames)\n",
                presented_delay);
        return 1;
    }

    /* Normal pacing: pictures arrive, and a 1 s window is not a dump of the
     * whole clip. */
    setenv("PODIUM_VIDEO", helper, 1);
    start_movie(movie, 0);
    pump_audio(1000);
    presented_normal = g_presented;
    fprintf(stderr, "catchup: normal pacing presented %d in 1 s\n", presented_normal);
    assert(presented_normal >= 8);
    assert(presented_normal < 80);

    /* Pause holds the helper; resume continues without dumping the pause. */
    video_pause(1);
    presented_pause = g_presented;
    pump_audio(800);
    assert(video_paused());
    /* One frame already in the pipe may land after SIGSTOP. */
    assert(g_presented <= presented_pause + 2);
    video_pause(0);
    {
        int before = g_presented;
        pump_audio(500);
        fprintf(stderr, "catchup: resume presented %d more in 500 ms\n",
                g_presented - before);
        assert(g_presented > before);
        assert(g_presented - before < 40);
    }

    /* Fresh seek: helper restarts at the new origin and pictures resume. */
    assert(video_seek(1500) == 0);
    g_presented = 0;
    g_audio_clock = 1500;
    g_audio_wall = 0;
    pump_audio(1500);
    host_after_seek = g_host_pts_ms;
    fprintf(stderr, "catchup: seek presented %d host_pts %d\n", g_presented, host_after_seek);
    assert(g_presented >= 5);
    assert(host_after_seek >= 1400);
    video_stop();
    video_set_yuv_sink(NULL);

    puts("test-video-catchup: ok");
    return 0;
}
