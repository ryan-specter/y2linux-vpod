/* The host stand-in for mplayer.vll: decode one movie, write panel frames.
 *
 * The retailOS hands a movie to the VideoCore with "mp_selectplay" (the
 * retail player does not send "mp_play") and the chip's own mplayer.vll then
 * decodes and paints the panel. This runner models the chip but runs no
 * VideoCore code, so the retail player used to get no picture at all. This
 * program stands where mplayer stands: the runner spawns it for the file the
 * player named, and passes
 * its frames to the panel through frameout.c.
 *
 * Frames go to the named pipe as 16-byte headers (magic, width, height,
 * sequence, pts) and pixels, 320x240, the panel's size. With the mode word
 * "yuv" (the Classic runner's default) the pixels are planar YUV420, magic
 * "IPV2": the runner writes them straight into the guest's planar video
 * plane, skipping the RGB565 colour round trip. "rgb" keeps the old "IPV1"
 * RGB565 stream for a runner without that sink. The movie plays once: when
 * the last frame is written the helper exits, the runner marks the service
 * eof, and the retail player's end-of-film screen runs.
 *
 * Audio is not decoded: the panel is the output this service is for, and
 * the retail player sets the movie's volume to 0 (mp_setvol 0).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PANEL_W 320
#define PANEL_H 240
#define FRAME_MAGIC 0x31565049u             /* "IPV1": RGB565 pixels */
#define FRAME_MAGIC_YUV 0x32565049u         /* "IPV2": planar YUV420, tight */
#define FRAME_HDR 16u
#define DEFAULT_FRAME_US 66667              /* when the file names no frame rate */
#define LATE_US 80000                       /* later than this: decode, do not paint ... */
#define SHOW_US 200000                      /* ... but still paint one this often */

static volatile sig_atomic_t g_stop;
static volatile sig_atomic_t g_continued;

static void on_term(int sig) { (void)sig; g_stop = 1; }
static void on_cont(int sig) { (void)sig; g_continued = 1; }

static long long now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, unsigned v) { put16(p, v); put16(p + 2, v >> 16); }

/* one whole message, so a reader never sees half a frame */
static int write_all(int fd, const void *data, size_t len) {
    const uint8_t *p = data;
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Duration for the runner. Written once, before the first frame. */
static void write_meta(const char *path, long long duration_ms, int audio_rate) {
    char buf[160];
    int n = snprintf(buf, sizeof buf, "duration_ms=%lld\nwidth=%d\nheight=%d\naudio_rate=%d\n",
                     duration_ms, PANEL_W, PANEL_H, audio_rate);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return;
    (void)write_all(fd, buf, (size_t)n);
    close(fd);
}

/* When each picture is due. The runner shows pictures on the guest's sound
 * clock: it holds one that is early and drops one that is 400 ms late. So this
 * side keeps its deadline from the start or seek request for the whole film
 * and works debt off at decoding speed; settling for "late" would leave every
 * picture after it dropped, which looks like a frozen film. */
struct pace {
    long long zero_us;                      /* when the picture at start_ms is due */
    long long painted_us;                   /* when the last one was sent */
};

/* Wait until the picture at ms (after the start) is due. Returns 0 when it is
 * so late that it should only be decoded, 1 to paint it. */
static int pace_wait(struct pace *p, long long ms) {
    for (;;) {
        long long now = now_us(), due = p->zero_us + ms * 1000;
        if (g_continued) {                  /* a pause does not count as debt */
            g_continued = 0;
            p->zero_us += now - due;
            due = now;
        }
        if (g_stop) return 0;
        if (now - due > LATE_US && now - p->painted_us < SHOW_US) return 0;
        if (now >= due) return 1;
        usleep((useconds_t)(due - now));
    }
}

/* The picture went out after from_us. A long write means that the runner is
 * holding pictures back, so its clock is behind ours: follow it. */
static void pace_sent(struct pace *p, long long from_us) {
    p->painted_us = now_us();
    if (p->painted_us - from_us > 30000) p->zero_us += p->painted_us - from_us;
}

/* Decode the file from start_ms to EOF. Returns 0, or -1 when the file
 * cannot be opened or has no video stream. */
static int play_once(const char *path, int out, const char *meta, int first,
                     long long *duration_ms, int *audio_rate, int start_ms,
                     long long origin_ms, int yuv) {
    AVFormatContext *fmt = NULL;
    AVCodecContext *codec = NULL;
    struct SwsContext *sws = NULL;
    AVPacket *pkt = NULL;
    AVFrame *frame = NULL;
    uint8_t rgb[PANEL_W * PANEL_H * 2];
    int ret = -1, stream;

    if (avformat_open_input(&fmt, path, NULL, NULL) < 0) {
        fprintf(stderr, "podium-video: cannot open %s\n", path);
        return -1;
    }
    if (avformat_find_stream_info(fmt, NULL) < 0) goto out;
    const AVCodec *dec = NULL;
    stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
    if (stream < 0 || !dec) {
        fprintf(stderr, "podium-video: %s has no video stream\n", path);
        goto out;
    }
    codec = avcodec_alloc_context3(dec);
    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!codec || !pkt || !frame) goto out;
    if (avcodec_parameters_to_context(codec, fmt->streams[stream]->codecpar) < 0) goto out;
    codec->thread_count = 2;                /* a jump decodes up to 10 s of film first */
    if (avcodec_open2(codec, dec, NULL) < 0) {
        fprintf(stderr, "podium-video: decoder refused %s\n", path);
        goto out;
    }
    sws = sws_getContext(codec->width, codec->height, codec->pix_fmt,
                         PANEL_W, PANEL_H,
                         yuv ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_RGB565LE,
                         SWS_BILINEAR, NULL, NULL, NULL);
    if (!sws) goto out;
    *duration_ms = fmt->duration > 0 ? fmt->duration / (AV_TIME_BASE / 1000) : 0;
    *audio_rate = 0;
    for (unsigned i = 0; i < fmt->nb_streams; i++) {
        AVCodecParameters *par = fmt->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_AUDIO && par->sample_rate > 0) {
            *audio_rate = par->sample_rate;
            break;
        }
    }
    if (first && meta) write_meta(meta, *duration_ms, *audio_rate);
    AVRational tb = fmt->streams[stream]->time_base;
    if (start_ms > 0) {
        int64_t target = (int64_t)start_ms * 1000;
        if (avformat_seek_file(fmt, -1, INT64_MIN, target, target, AVSEEK_FLAG_BACKWARD) < 0)
            fprintf(stderr, "podium-video: seek to %d ms failed; playing from start\n", start_ms);
        else
            avcodec_flush_buffers(codec);
    }
    /* Pace each frame at the file's own frame rate, so the host picture runs
     * on the same clock as the guest's HUD and audio. */
    AVRational fr = av_guess_frame_rate(fmt, fmt->streams[stream], NULL);
    long long frame_us = DEFAULT_FRAME_US;
    if (fr.num > 0 && fr.den > 0 && fr.num <= 240 * fr.den)
        frame_us = (1000000LL * fr.den + fr.num / 2) / fr.num;
    if (frame_us < 1000) frame_us = 1000;
    fprintf(stderr, "podium-video: %s: %s %dx%d, duration %lld ms, %.2f fps, audio %d Hz, start %d ms\n", path,
            dec->name, codec->width, codec->height, *duration_ms, 1000000.0 / (double)frame_us,
            *audio_rate, start_ms);

    uint32_t seq = 0;
    struct pace pace = { origin_ms > 0 ? origin_ms * 1000 : now_us(), 0 };
    int eof = 0;
    while (!g_stop && !eof) {
        eof = av_read_frame(fmt, pkt) < 0;
        if (!eof && pkt->stream_index != stream) { av_packet_unref(pkt); continue; }
        int sent = avcodec_send_packet(codec, eof ? NULL : pkt);
        av_packet_unref(pkt);
        if (sent < 0) continue;
        while (!g_stop && avcodec_receive_frame(codec, frame) == 0) {
            long long ms = frame->best_effort_timestamp != AV_NOPTS_VALUE
                ? av_rescale_q(frame->best_effort_timestamp, tb, (AVRational){1, 1000})
                : start_ms + seq * frame_us / 1000;
            seq++;
            if ((start_ms > 0 && ms < start_ms - 2) || !pace_wait(&pace, ms - start_ms)) {
                av_frame_unref(frame);
                continue;
            }
            uint8_t hdr[FRAME_HDR] = {0};
            uint8_t *dst[4];
            int stride[4];
            size_t payload;
            if (yuv) {                   /* tight Y, then U, then V */
                dst[0] = rgb;
                dst[1] = rgb + PANEL_W * PANEL_H;
                dst[2] = rgb + PANEL_W * PANEL_H + (PANEL_W / 2) * (PANEL_H / 2);
                dst[3] = NULL;
                stride[0] = PANEL_W;
                stride[1] = PANEL_W / 2;
                stride[2] = PANEL_W / 2;
                stride[3] = 0;
                payload = (size_t)PANEL_W * PANEL_H * 3 / 2;
            } else {
                dst[0] = rgb; dst[1] = dst[2] = dst[3] = NULL;
                stride[0] = PANEL_W * 2; stride[1] = stride[2] = stride[3] = 0;
                payload = (size_t)PANEL_W * PANEL_H * 2;
            }
            sws_scale(sws, (const uint8_t *const *)frame->data, frame->linesize,
                      0, codec->height, dst, stride);
            av_frame_unref(frame);
            put32(hdr, yuv ? FRAME_MAGIC_YUV : FRAME_MAGIC);
            put16(hdr + 4, PANEL_W);
            put16(hdr + 6, PANEL_H);
            put32(hdr + 8, seq);
            put32(hdr + 12, (uint32_t)ms);
            long long from = now_us();
            if (write_all(out, hdr, sizeof hdr) < 0 || write_all(out, rgb, payload) < 0) {
                ret = -1;
                goto out;
            }
            pace_sent(&pace, from);
        }
    }
    ret = 0;
out:
    sws_freeContext(sws);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&codec);
    avformat_close_input(&fmt);
    return ret;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: podium-video <movie> <frame-fifo> [meta-file] [start-ms] [origin-ms] [rgb|yuv]\n");
        return 2;
    }
    const char *path = argv[1], *fifo = argv[2], *meta = argc > 3 ? argv[3] : NULL;
    int start_ms = argc > 4 ? atoi(argv[4]) : 0;
    long long origin_ms = argc > 5 ? atoll(argv[5]) : 0;
    int yuv = argc > 6 && !strcmp(argv[6], "yuv");
    if (start_ms < 0) start_ms = 0;
    if (origin_ms < 0) origin_ms = 0;
    struct sigaction sa = {0};
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sa.sa_handler = on_cont;
    sigaction(SIGCONT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    int out = open(fifo, O_WRONLY);
    if (out < 0) {
        fprintf(stderr, "podium-video: cannot open %s\n", fifo);
        return 1;
    }
    long long duration = 0;
    int audio_rate = 0;
    if (play_once(path, out, meta, 1, &duration, &audio_rate, start_ms, origin_ms, yuv) < 0) {
        fprintf(stderr, "podium-video: %s did not decode\n", path);
        close(out);
        return 1;
    }
    close(out);
    return 0;
}
