/*
 * iridium-video - the iPod Classic video player on the Linux side.
 *
 * The guest's own video path (firmware/runner/video.c plus podium-video.c)
 * decodes the picture into the guest's plane and lets the guest draw its OSD,
 * subtitles and audio. This program is the alternative the owner asked for:
 * Linux plays the whole film itself - H.264/MPEG-4 picture, AAC/other sound,
 * subtitles and Alternate Audio - and draws the iPod's own video OSD over it
 * (iridium-video-osd.h: the real OSOS 2.0.5 play/pause marks, title bar and
 * battery art, and the scrubber geometry measured on real RepriseOS captures).
 * While it runs, the caller keeps the guest's display and audio stopped, so
 * the owner sees one player, not two.
 *
 * Keys (iPod controls through evdev; the same letters through --keys):
 *   Select          open the scrubber; Select again seeks to the playhead
 *   Menu            close the scrubber; from playback, leave the player
 *   Play/Pause      pause or resume; hold (0.6 s) for Alternate Audio
 *   Select held     subtitles on or off
 *   Wheel           scrub when the scrubber is open, else volume
 *   Previous/Next   seek back or forward 10 s
 *
 * Usage: iridium-video <movie> [options]
 *   --title TEXT         name in the title bar (default: file name)
 *   --start-ms N         start position
 *   --audio N            audio track, 1-based (0: no sound)
 *   --subs N|off         subtitle track, 1-based (default: first, if any)
 *   --no-audio           decode sound but do not open the audio output
 *   --audio-dev DEV      ALSA device for aplay (default: $IRIDIUM_VIDEO_AUDIO_DEV or default)
 *   --audio-pcm FILE     write the decoded S16LE stereo PCM to FILE instead
 *   --keys SPEC          timed key script, e.g. "300:s,800:p,1200:a"
 *   --quit-after-ms N    stop after N ms of playback
 *   --test-dir DIR       headless: draw into memory and write DIR/NNN-tag.ppm
 *   --fb PATH            framebuffer (default /dev/fb0)
 * Exit status 0 when the film ends or the owner leaves it.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>

#include "iridium-inputs.h"
#include "iridium-scaler.h"
#include "iridium-video-osd.h"

#define MAX_AUDIO 8
#define MAX_SUBS 8
#define MAX_INPUTS 32
#define MAX_KEYS 64
#define MAX_CHAPTERS 64

struct sched_key { long long at_ms; int key; };
struct chapter { long long ms; };

struct player {
    const char *path;
    char title[160];
    int test;
    char test_dir[512];
    const char *fb_path;

    AVFormatContext *fmt;
    int vstream, astreams[MAX_AUDIO], naudio, audio_sel, adec_stream;
    int sstreams[MAX_SUBS], nsubs, sub_sel, subs_on, subs_off;
    AVCodecContext *vdec, *adec, *sdec;
    struct SwsContext *sws;
    AVFrame *frame;
    AVPacket *pkt;
    int dw, dh, dx, dy;
    uint8_t *rgb;

    long long dur_ms;
    long long anchor_us;        /* pos_ms = (now - anchor_us) / 1000 */
    long long paused_pos;
    long long skip_v_ms, skip_a_ms;
    int skip_valid;
    int paused, quit, scrub_open;
    long long scrub_ms;
    long long show_until_us, banner_until_us;
    char banner[96];
    char snap_tag[24];
    int snapshot_pending;
    int epoch;

    char sub_text[256];
    long long sub_start_ms, sub_end_ms;

    long long session_start_us;
    long long quit_after_ms;
    struct sched_key keys[MAX_KEYS];
    int nkeys, next_key;

    int volume;
    int no_audio;
    const char *audio_dev;
    FILE *pcm_fp;
    int aplay_fd;
    pid_t aplay_pid;
    int aplay_rate;
    long long audio_bytes;

    uint32_t *video_buf;
    uint32_t *canvas_buf;
    struct ir_canvas canvas;

    int fb_fd, fb_w, fb_h, fb_stride;
    uint8_t *fb_mem;
    struct surface *surface;
    uint32_t *out;

    int frames;
    int snap_seq;
    int input_fd[MAX_INPUTS], input_count;
    long long play_down_us, select_down_us;
    int up_down, down_down;
};

static struct player *g_player;

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void on_signal(int sig) { (void)sig; if (g_player) g_player->quit = 1; }

static long long pos_ms(struct player *p)
{
    if (p->paused)
        return p->paused_pos;
    long long v = (now_us() - p->anchor_us) / 1000;
    if (v < 0)
        v = 0;
    if (p->dur_ms > 0 && v > p->dur_ms)
        v = p->dur_ms;
    return v;
}

static int write_all(int fd, const void *data, size_t len)
{
    const uint8_t *q = data;
    while (len) {
        ssize_t n = write(fd, q, len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        q += n;
        len -= (size_t)n;
    }
    return 0;
}

/* ---- audio output ------------------------------------------------------ */

static void stop_audio(struct player *p)
{
    if (p->aplay_fd >= 0) {
        close(p->aplay_fd);
        p->aplay_fd = -1;
    }
    if (p->aplay_pid > 0) {
        kill(p->aplay_pid, SIGCONT);
        kill(p->aplay_pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            if (waitpid(p->aplay_pid, NULL, WNOHANG) == p->aplay_pid) {
                p->aplay_pid = 0;
                break;
            }
            usleep(10000);
        }
        if (p->aplay_pid > 0) {
            kill(p->aplay_pid, SIGKILL);
            waitpid(p->aplay_pid, NULL, 0);
            p->aplay_pid = 0;
        }
    }
    p->aplay_rate = 0;
}

static void start_audio(struct player *p)
{
    if (p->no_audio || p->pcm_fp || p->naudio <= 0 || p->audio_sel < 0 || p->aplay_pid > 0)
        return;
    AVStream *st = p->fmt->streams[p->astreams[p->audio_sel]];
    int rate = st->codecpar->sample_rate > 0 ? st->codecpar->sample_rate : 48000;
    int fds[2];
    if (pipe(fds) < 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGPIPE, SIG_DFL);
        dup2(fds[0], STDIN_FILENO);
        close(fds[0]);
        close(fds[1]);
        char rate_s[16];
        snprintf(rate_s, sizeof rate_s, "%d", rate);
        execlp("aplay", "aplay", "-q", "-t", "raw", "-f", "S16_LE", "-r", rate_s, "-c", "2",
               "-D", p->audio_dev, (char *)NULL);
        _exit(127);
    }
    close(fds[0]);
    if (pid < 0) {
        close(fds[1]);
        return;
    }
    p->aplay_pid = pid;
    p->aplay_fd = fds[1];
    p->aplay_rate = rate;
}

/* ---- OSD presentation and test snapshots ------------------------------- */

static void write_ppm(struct player *p, const char *tag)
{
    char path[640];
    snprintf(path, sizeof path, "%s/%03d-%s.ppm", p->test_dir, p->snap_seq++, tag[0] ? tag : "frame");
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6 %d %d 255\n", IR_VIDEO_W, IR_VIDEO_H);
    for (int i = 0; i < IR_VIDEO_W * IR_VIDEO_H; i++) {
        uint32_t v = p->canvas.px[i];
        fputc((int)((v >> 16) & 0xff), f);
        fputc((int)((v >> 8) & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    fclose(f);
    p->snapshot_pending = 0;
}

static void fb_present(struct player *p)
{
    if (!p->fb_mem || !p->surface || !p->out)
        return;
    struct ir_scale_out o = { p->out, 480, 360, 480 * 4 };
    ir_present_240p(&o, p->canvas.px, p->surface, ir_upscale_setting(), ir_enhance_setting());
    int cw = p->fb_w < 480 ? p->fb_w : 480;
    int ch = p->fb_h < 360 ? p->fb_h : 360;
    for (int y = 0; y < ch; y++)
        memcpy(p->fb_mem + (size_t)y * p->fb_stride, p->out + (size_t)y * 480,
               (size_t)cw * 4);
    struct fb_var_screeninfo var;
    if (ioctl(p->fb_fd, FBIOGET_VSCREENINFO, &var) == 0) {
        var.activate = FB_ACTIVATE_NOW;
        ioctl(p->fb_fd, FBIOPAN_DISPLAY, &var);
    }
}

static void present(struct player *p)
{
    long long now = now_us();
    long long pos = p->scrub_open ? p->scrub_ms : pos_ms(p);
    long long play_pos = pos_ms(p);
    int subtitle_on = p->subs_on && p->sub_text[0] && play_pos >= p->sub_start_ms &&
                      play_pos <= p->sub_end_ms;
    int banner_on = now < p->banner_until_us && p->banner[0];

    memcpy(p->canvas.px, p->video_buf, (size_t)IR_VIDEO_W * IR_VIDEO_H * 4);
    struct ir_video_osd_state s = {0};
    s.title = p->title;
    s.paused = p->paused;
    s.pos_ms = pos;
    s.dur_ms = p->dur_ms;
    s.bar = p->paused || p->scrub_open || now < p->show_until_us || banner_on;
    s.scrub = p->scrub_open;
    s.banner = banner_on ? p->banner : NULL;
    s.subtitle = subtitle_on ? p->sub_text : NULL;
    ir_video_osd_draw(&p->canvas, &s);

    if (p->test) {
        if (p->snapshot_pending || (p->frames > 0 && p->frames % 12 == 1)) {
            const char *tag = p->snap_tag[0] ? p->snap_tag :
                              (s.scrub ? "scrub" : s.paused ? "paused" :
                               subtitle_on ? "subtitle" : banner_on ? "banner" : "play");
            write_ppm(p, tag);
        }
    } else {
        fb_present(p);
    }
}

/* ---- seeking, pause and track switches ---------------------------------- */

static void set_banner(struct player *p, const char *text, const char *tag)
{
    snprintf(p->banner, sizeof p->banner, "%s", text);
    p->banner_until_us = now_us() + 2000000;
    p->show_until_us = p->banner_until_us;
    snprintf(p->snap_tag, sizeof p->snap_tag, "%s", tag ? tag : "banner");
    p->snapshot_pending = 1;
}

static void flush_decoders(struct player *p)
{
    if (p->vdec)
        avcodec_flush_buffers(p->vdec);
    if (p->adec)
        avcodec_flush_buffers(p->adec);
    if (p->sdec)
        avcodec_flush_buffers(p->sdec);
}

static void do_seek(struct player *p, long long target)
{
    if (target < 0)
        target = 0;
    if (p->dur_ms > 0 && target > p->dur_ms)
        target = p->dur_ms;
    int64_t ts = target * 1000;
    if (av_seek_frame(p->fmt, -1, ts, AVSEEK_FLAG_BACKWARD) < 0) {
        fprintf(stderr, "iridium-video: seek to %lld ms failed\n", target);
        return;
    }
    flush_decoders(p);
    p->skip_v_ms = target;
    p->skip_a_ms = target;
    p->skip_valid = 1;
    p->sub_text[0] = 0;
    p->epoch++;
    if (p->paused)
        p->paused_pos = target;
    else
        p->anchor_us = now_us() - target * 1000;
    stop_audio(p);
    if (!p->paused)
        start_audio(p);
    p->show_until_us = now_us() + 3000000;
    p->snapshot_pending = 1;
    fprintf(stderr, "iridium-video: seek %lld ms\n", target);
}

static void set_paused(struct player *p, int paused)
{
    if (p->paused == paused)
        return;
    long long pos = pos_ms(p);
    p->paused = paused;
    if (paused) {
        p->paused_pos = pos;
        if (p->aplay_pid > 0)
            kill(p->aplay_pid, SIGSTOP);
        fprintf(stderr, "iridium-video: pause at %lld ms\n", pos);
        snprintf(p->snap_tag, sizeof p->snap_tag, "paused");
    } else {
        p->anchor_us = now_us() - pos * 1000;
        if (p->aplay_pid > 0)
            kill(p->aplay_pid, SIGCONT);
        else
            start_audio(p);
        p->show_until_us = now_us() + 3000000;
        fprintf(stderr, "iridium-video: resume at %lld ms\n", pos);
        snprintf(p->snap_tag, sizeof p->snap_tag, "resumed");
    }
    p->snapshot_pending = 1;
    present(p);
}

static int open_audio_decoder(struct player *p)
{
    if (p->adec) {
        avcodec_free_context(&p->adec);
        p->adec = NULL;
    }
    p->adec_stream = -1;
    if (p->naudio <= 0 || p->audio_sel < 0 || p->audio_sel >= p->naudio)
        return 0;
    AVStream *st = p->fmt->streams[p->astreams[p->audio_sel]];
    const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
    if (!c)
        return -1;
    p->adec = avcodec_alloc_context3(c);
    if (!p->adec)
        return -1;
    if (avcodec_parameters_to_context(p->adec, st->codecpar) < 0 ||
        avcodec_open2(p->adec, c, NULL) < 0) {
        avcodec_free_context(&p->adec);
        return -1;
    }
    p->adec_stream = p->astreams[p->audio_sel];
    int ch = st->codecpar->ch_layout.nb_channels;
    if (ch <= 0)
        ch = 2;
    fprintf(stderr, "iridium-video: audio track %d/%d: %s %d Hz %d ch\n", p->audio_sel + 1,
            p->naudio, avcodec_get_name(st->codecpar->codec_id), st->codecpar->sample_rate, ch);
    return 0;
}

static void alt_audio(struct player *p)
{
    if (p->naudio < 2) {
        set_banner(p, "No alternate audio", "banner");
        return;
    }
    p->audio_sel = (p->audio_sel + 1) % p->naudio;
    open_audio_decoder(p);
    char msg[96];
    snprintf(msg, sizeof msg, "Alternate Audio %d/%d", p->audio_sel + 1, p->naudio);
    set_banner(p, msg, "alt-audio");
    long long pos = pos_ms(p);
    do_seek(p, pos);
    fprintf(stderr, "iridium-video: alternate audio: track %d/%d\n", p->audio_sel + 1, p->naudio);
    present(p);
}

static void toggle_subs(struct player *p)
{
    if (p->nsubs <= 0) {
        set_banner(p, "No subtitles", "banner");
        return;
    }
    p->subs_on = !p->subs_on;
    if (p->subs_on && !p->sdec) {
        AVStream *ss = p->fmt->streams[p->sstreams[p->sub_sel >= 0 ? p->sub_sel : 0]];
        const AVCodec *sc = avcodec_find_decoder(ss->codecpar->codec_id);
        if (sc) {
            p->sdec = avcodec_alloc_context3(sc);
            if (p->sdec &&
                (avcodec_parameters_to_context(p->sdec, ss->codecpar) < 0 ||
                 avcodec_open2(p->sdec, sc, NULL) < 0))
                avcodec_free_context(&p->sdec);
        }
        if (p->sdec)
            p->sub_sel = p->sub_sel >= 0 ? p->sub_sel : 0;
    }
    if (!p->subs_on)
        p->sub_text[0] = 0;
    set_banner(p, p->subs_on ? "Subtitles On" : "Subtitles Off", "banner");
    fprintf(stderr, "iridium-video: subtitles %s\n", p->subs_on ? "on" : "off");
    present(p);
}

/* ---- keys --------------------------------------------------------------- */

static void handle_key(struct player *p, int k)
{
    long long now = now_us();
    switch (k) {
    case 's':
        if (p->scrub_open) {
            p->scrub_open = 0;
            snprintf(p->snap_tag, sizeof p->snap_tag, "seeked");
            do_seek(p, p->scrub_ms);
        } else {
            p->scrub_open = 1;
            p->scrub_ms = pos_ms(p);
            snprintf(p->snap_tag, sizeof p->snap_tag, "scrub");
        }
        p->show_until_us = now + 3000000;
        p->snapshot_pending = 1;
        present(p);
        break;
    case 'b':
        if (p->scrub_open) {
            p->scrub_open = 0;
            p->snapshot_pending = 1;
            present(p);
        } else {
            p->quit = 1;
        }
        break;
    case 'p':
        set_paused(p, !p->paused);
        break;
    case 'a':
        alt_audio(p);
        break;
    case 't':
        toggle_subs(p);
        break;
    case 'l':
        if (p->scrub_open) {
            p->scrub_ms -= 1000;
            if (p->scrub_ms < 0)
                p->scrub_ms = 0;
            p->snapshot_pending = 1;
            present(p);
        } else {
            do_seek(p, pos_ms(p) - 10000);
        }
        break;
    case 'r':
        if (p->scrub_open) {
            p->scrub_ms += 1000;
            if (p->dur_ms > 0 && p->scrub_ms > p->dur_ms)
                p->scrub_ms = p->dur_ms;
            p->snapshot_pending = 1;
            present(p);
        } else {
            do_seek(p, pos_ms(p) + 10000);
        }
        break;
    case 'e':
        do_seek(p, pos_ms(p) - 30000);
        break;
    case 'n':
        do_seek(p, pos_ms(p) + 30000);
        break;
    case 'u':
    case 'd': {
        p->volume += k == 'u' ? 5 : -5;
        if (p->volume > 100)
            p->volume = 100;
        if (p->volume < 0)
            p->volume = 0;
        char msg[48];
        snprintf(msg, sizeof msg, "Volume %d%%", p->volume);
        set_banner(p, msg, "banner");
        fprintf(stderr, "iridium-video: volume %d\n", p->volume);
        present(p);
        break;
    }
    case 'q':
        p->quit = 1;
        break;
    default:
        break;
    }
}

static void poll_keys(struct player *p)
{
    if (p->quit)
        return;
    long long elapsed_us = now_us() - p->session_start_us;
    if (p->quit_after_ms > 0 && elapsed_us >= p->quit_after_ms * 1000)
        p->quit = 1;

    if (p->test) {
        long long elapsed_ms = elapsed_us / 1000;
        while (p->next_key < p->nkeys && p->keys[p->next_key].at_ms <= elapsed_ms) {
            int k = p->keys[p->next_key++].key;
            handle_key(p, k);
            if (p->quit)
                return;
        }
        return;
    }
    if (p->input_count <= 0)
        return;
    for (int i = 0; i < p->input_count; i++) {
        struct input_event ev[16];
        ssize_t n;
        while ((n = read(p->input_fd[i], ev, sizeof ev)) > 0) {
            for (ssize_t k = 0; k + (ssize_t)sizeof(*ev) <= n; k += (ssize_t)sizeof(*ev)) {
                const struct input_event *e = &ev[k / (ssize_t)sizeof(*ev)];
                if (e->type != EV_KEY)
                    continue;
                long long t = now_us();
                if (e->code == KEY_PLAYPAUSE) {
                    if (e->value == 1)
                        p->play_down_us = t;
                    else if (e->value == 0 && p->play_down_us) {
                        handle_key(p, t - p->play_down_us >= 600000 ? 'a' : 'p');
                        p->play_down_us = 0;
                    }
                } else if (e->code == KEY_ENTER) {
                    if (e->value == 1)
                        p->select_down_us = t;
                    else if (e->value == 0 && p->select_down_us) {
                        handle_key(p, t - p->select_down_us >= 600000 ? 't' : 's');
                        p->select_down_us = 0;
                    }
                } else if (e->code == KEY_BACK && e->value == 1) {
                    handle_key(p, 'b');
                } else if (e->code == KEY_LEFT && e->value >= 1) {
                    handle_key(p, 'e');
                } else if (e->code == KEY_RIGHT && e->value >= 1) {
                    handle_key(p, 'n');
                } else if (e->code == KEY_UP && e->value >= 1) {
                    if (p->scrub_open) {
                        handle_key(p, 'l');
                    } else {
                        handle_key(p, 'd');
                    }
                } else if (e->code == KEY_DOWN && e->value >= 1) {
                    if (p->scrub_open) {
                        handle_key(p, 'r');
                    } else {
                        handle_key(p, 'u');
                    }
                }
                if (p->quit)
                    return;
            }
        }
    }
}

/* Wait until playback reaches due_ms, watching keys and pause. Returns 0 when
 * a seek, audio switch or quit must discard the current packet. */
static int wait_until(struct player *p, long long due_ms)
{
    int epoch = p->epoch;
    if (due_ms < 0)
        return 1;
    for (;;) {
        poll_keys(p);
        if (p->quit || p->epoch != epoch)
            return 0;
        if (p->paused) {
            usleep(10000);
            continue;
        }
        long long pos = pos_ms(p);
        if (pos >= due_ms)
            return 1;
        long long wait = (due_ms - pos) * 1000;
        if (wait > 10000)
            wait = 10000;
        if (wait < 1000)
            wait = 1000;
        usleep((useconds_t)wait);
    }
}

/* ---- decoding ----------------------------------------------------------- */

static long long stream_ms(struct player *p, int stream, int64_t ts)
{
    AVStream *st = p->fmt->streams[stream];
    if (ts == AV_NOPTS_VALUE)
        return -1;
    if (st->start_time != AV_NOPTS_VALUE)
        ts -= st->start_time;
    return av_rescale_q(ts, st->time_base, (AVRational){1, 1000});
}

static void render_frame(struct player *p)
{
    uint8_t *dst_data[4] = { p->rgb, NULL, NULL, NULL };
    int dst_linesize[4] = { p->dw * 3, 0, 0, 0 };
    sws_scale(p->sws, (const uint8_t *const *)p->frame->data, p->frame->linesize, 0,
              p->vdec->height, dst_data, dst_linesize);
    memset(p->video_buf, 0, (size_t)IR_VIDEO_W * IR_VIDEO_H * 4);
    const uint8_t *src = p->rgb;
    for (int y = 0; y < p->dh; y++) {
        uint32_t *dst = p->video_buf + (size_t)(p->dy + y) * IR_VIDEO_W + p->dx;
        for (int x = 0; x < p->dw; x++) {
            const uint8_t *q = src + (size_t)y * p->dw * 3 + x * 3;
            dst[x] = ((uint32_t)q[0] << 16) | ((uint32_t)q[1] << 8) | q[2];
        }
    }
}

static void decode_video(struct player *p, AVPacket *pkt)
{
    if (!p->vdec)
        return;
    int ret = avcodec_send_packet(p->vdec, pkt);
    if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF)
        return;
    for (;;) {
        ret = avcodec_receive_frame(p->vdec, p->frame);
        if (ret < 0)
            break;
        int64_t ts = p->frame->best_effort_timestamp;
        long long ms = stream_ms(p, p->vstream, ts);
        if (ms < 0)
            ms = p->frames ? pos_ms(p) : 0;
        if (p->skip_valid && p->skip_v_ms >= 0 && ms + 20 < p->skip_v_ms) {
            av_frame_unref(p->frame);
            continue;
        }
        if (p->skip_valid && ms + 20 >= p->skip_v_ms)
            p->skip_v_ms = -1;
        if (!wait_until(p, ms)) {
            av_frame_unref(p->frame);
            return;
        }
        render_frame(p);
        p->frames++;
        if (p->frames == 1)
            p->snapshot_pending = 1;
        present(p);
        av_frame_unref(p->frame);
    }
}

static void write_pcm(struct player *p, const int16_t *samples, size_t frames)
{
    size_t n = frames * 2;
    if (p->volume != 100) {
        int16_t *scaled = malloc(n * sizeof(int16_t));
        if (!scaled)
            return;
        for (size_t i = 0; i < n; i++)
            scaled[i] = (int16_t)((int)samples[i] * p->volume / 100);
        if (p->pcm_fp)
            fwrite(scaled, sizeof(int16_t), n, p->pcm_fp);
        else if (p->aplay_fd >= 0)
            write_all(p->aplay_fd, scaled, n * sizeof(int16_t));
        free(scaled);
    } else {
        if (p->pcm_fp)
            fwrite(samples, sizeof(int16_t), n, p->pcm_fp);
        else if (p->aplay_fd >= 0)
            write_all(p->aplay_fd, samples, n * sizeof(int16_t));
    }
    p->audio_bytes += (long long)(n * sizeof(int16_t));
}

static int16_t sample_at(AVFrame *f, int ch, int i, int channels, int *valid)
{
    int fmt = f->format;
    *valid = 1;
    switch (fmt) {
    case AV_SAMPLE_FMT_FLTP: {
        const float *v = (const float *)f->extended_data[ch];
        float x = v[i];
        if (x > 1.0f) x = 1.0f;
        if (x < -1.0f) x = -1.0f;
        return (int16_t)(x * 32767.0f);
    }
    case AV_SAMPLE_FMT_FLT: {
        const float *v = (const float *)f->extended_data[0];
        float x = v[i * channels + ch];
        if (x > 1.0f) x = 1.0f;
        if (x < -1.0f) x = -1.0f;
        return (int16_t)(x * 32767.0f);
    }
    case AV_SAMPLE_FMT_S16P:
        return ((const int16_t *)f->extended_data[ch])[i];
    case AV_SAMPLE_FMT_S16:
        return ((const int16_t *)f->extended_data[0])[i * channels + ch];
    case AV_SAMPLE_FMT_S32P: {
        const int32_t *v = (const int32_t *)f->extended_data[ch];
        return (int16_t)(v[i] >> 16);
    }
    case AV_SAMPLE_FMT_S32:
        return (int16_t)(((const int32_t *)f->extended_data[0])[i * channels + ch] >> 16);
    default:
        *valid = 0;
        return 0;
    }
}

static void decode_audio(struct player *p, AVPacket *pkt)
{
    if (!p->adec || p->adec_stream < 0)
        return;
    int ret = avcodec_send_packet(p->adec, pkt);
    if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF)
        return;
    for (;;) {
        ret = avcodec_receive_frame(p->adec, p->frame);
        if (ret < 0)
            break;
        long long ms = stream_ms(p, p->adec_stream, p->frame->best_effort_timestamp);
        if (ms < 0)
            ms = pos_ms(p);
        if (p->skip_valid && p->skip_a_ms >= 0 && ms + 20 < p->skip_a_ms) {
            av_frame_unref(p->frame);
            continue;
        }
        if (p->skip_valid && ms + 20 >= p->skip_a_ms)
            p->skip_a_ms = -1;
        if (!wait_until(p, ms)) {
            av_frame_unref(p->frame);
            return;
        }
        int channels = p->frame->ch_layout.nb_channels;
        if (channels <= 0)
            channels = 1;
        int nb = p->frame->nb_samples;
        if (nb > 0 && p->frame->format != AV_SAMPLE_FMT_NONE) {
            int16_t *out = malloc((size_t)nb * 2 * sizeof(int16_t));
            if (out) {
                int valid = 1;
                for (int i = 0; i < nb; i++) {
                    int16_t l = sample_at(p->frame, 0, i, channels, &valid);
                    int16_t r = channels > 1 ? sample_at(p->frame, 1, i, channels, &valid) : l;
                    out[i * 2] = l;
                    out[i * 2 + 1] = r;
                }
                if (valid)
                    write_pcm(p, out, (size_t)nb);
                free(out);
            }
        }
        av_frame_unref(p->frame);
    }
}

static void strip_ass(const char *src, char *dst, size_t cap)
{
    size_t o = 0;
    int depth = 0;
    /* mov_text hands back the SSA event fields too: "0,0,Default,,0,0,0,,text".
     * Drop the eight fields before the dialogue text. */
    if (src) {
        int commas = 0;
        for (const char *q = src; *q && *q != '{'; q++) {
            if (*q == ',') {
                commas++;
                if (commas == 8) {
                    src = q + 1;
                    break;
                }
            }
        }
    }
    for (const char *q = src; q && *q && o + 1 < cap; q++) {
        if (*q == '{') {
            depth++;
            continue;
        }
        if (*q == '}') {
            if (depth > 0)
                depth--;
            continue;
        }
        if (depth > 0)
            continue;
        if (*q == '\\' && (q[1] == 'N' || q[1] == 'n')) {
            dst[o++] = '\n';
            q++;
            continue;
        }
        if (*q == '\\' && (q[1] == 'h')) {
            dst[o++] = ' ';
            q++;
            continue;
        }
        if (*q == '\r')
            continue;
        dst[o++] = *q;
    }
    dst[o] = 0;
}

static void decode_subtitle(struct player *p, AVPacket *pkt)
{
    if (!p->sdec)
        return;
    AVStream *sst = p->fmt->streams[p->sstreams[p->sub_sel]];
    long long pkt_ms = stream_ms(p, p->sstreams[p->sub_sel],
                                 pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts);
    if (pkt_ms < 0)
        pkt_ms = pos_ms(p);
    long long pkt_dur = pkt->duration > 0
        ? av_rescale_q(pkt->duration, sst->time_base, (AVRational){1, 1000}) : 0;
    AVSubtitle sub;
    memset(&sub, 0, sizeof sub);
    int got = 0;
    if (avcodec_decode_subtitle2(p->sdec, &sub, &got, pkt) < 0 || !got) {
        if (got)
            avsubtitle_free(&sub);
        return;
    }
    char text[256] = "";
    for (unsigned i = 0; i < sub.num_rects && i < 2; i++) {
        const AVSubtitleRect *r = sub.rects[i];
        const char *src = r->ass ? r->ass : r->text;
        if (!src)
            continue;
        char one[192];
        strip_ass(src, one, sizeof one);
        if (!one[0])
            continue;
        if (text[0] && strlen(text) + 2 < sizeof text)
            strncat(text, "\n", sizeof text - strlen(text) - 1);
        strncat(text, one, sizeof text - strlen(text) - 1);
    }
    long long dur = pkt_dur;
    if (sub.end_display_time > sub.start_display_time)
        dur = sub.end_display_time - sub.start_display_time;
    if (dur <= 0)
        dur = 3000;
    long long start = pkt_ms + sub.start_display_time;
    long long end = start + dur;
    avsubtitle_free(&sub);
    if (!text[0])
        return;
    snprintf(p->sub_text, sizeof p->sub_text, "%s", text);
    p->sub_start_ms = start;
    p->sub_end_ms = end;
    snprintf(p->snap_tag, sizeof p->snap_tag, "subtitle");
    p->snapshot_pending = 1;
    fprintf(stderr, "iridium-video: subtitle %lld..%lld ms: \"%s\"\n", start, end, text);
}

/* ---- setup -------------------------------------------------------------- */

static int open_content(struct player *p)
{
    if (avformat_open_input(&p->fmt, p->path, NULL, NULL) < 0) {
        fprintf(stderr, "iridium-video: cannot open %s\n", p->path);
        return -1;
    }
    if (avformat_find_stream_info(p->fmt, NULL) < 0) {
        fprintf(stderr, "iridium-video: cannot read %s\n", p->path);
        return -1;
    }
    const AVCodec *vcodec = NULL;
    p->vstream = av_find_best_stream(p->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &vcodec, 0);
    if (p->vstream < 0 || !vcodec) {
        fprintf(stderr, "iridium-video: %s has no video stream\n", p->path);
        return -1;
    }
    p->naudio = 0;
    p->nsubs = 0;
    for (unsigned i = 0; i < p->fmt->nb_streams; i++) {
        enum AVMediaType type = p->fmt->streams[i]->codecpar->codec_type;
        if (type == AVMEDIA_TYPE_AUDIO && p->naudio < MAX_AUDIO)
            p->astreams[p->naudio++] = (int)i;
        else if (type == AVMEDIA_TYPE_SUBTITLE && p->nsubs < MAX_SUBS)
            p->sstreams[p->nsubs++] = (int)i;
    }
    AVStream *vs = p->fmt->streams[p->vstream];
    p->vdec = avcodec_alloc_context3(vcodec);
    p->pkt = av_packet_alloc();
    p->frame = av_frame_alloc();
    if (!p->vdec || !p->pkt || !p->frame)
        return -1;
    if (avcodec_parameters_to_context(p->vdec, vs->codecpar) < 0 ||
        avcodec_open2(p->vdec, vcodec, NULL) < 0) {
        fprintf(stderr, "iridium-video: decoder refused %s\n", p->path);
        return -1;
    }
    p->vdec->thread_count = 2;
    p->dur_ms = p->fmt->duration > 0 ? p->fmt->duration / (AV_TIME_BASE / 1000) : 0;
    if (p->dur_ms <= 0 && vs->duration != AV_NOPTS_VALUE)
        p->dur_ms = av_rescale_q(vs->duration, vs->time_base, (AVRational){1, 1000});

    int cw = p->vdec->width, ch = p->vdec->height;
    double sx = (double)IR_VIDEO_W / (cw > 0 ? cw : 1);
    double sy = (double)IR_VIDEO_H / (ch > 0 ? ch : 1);
    double scale = sx < sy ? sx : sy;
    p->dw = (int)(cw * scale) & ~1;
    p->dh = (int)(ch * scale) & ~1;
    if (p->dw < 2)
        p->dw = 2;
    if (p->dh < 2)
        p->dh = 2;
    p->dx = (IR_VIDEO_W - p->dw) / 2;
    p->dy = (IR_VIDEO_H - p->dh) / 2;
    p->sws = sws_getContext(cw, ch, p->vdec->pix_fmt, p->dw, p->dh, AV_PIX_FMT_RGB24,
                            SWS_BILINEAR, NULL, NULL, NULL);
    if (!p->sws)
        return -1;
    p->rgb = malloc((size_t)p->dw * p->dh * 3);
    p->video_buf = calloc((size_t)IR_VIDEO_W * IR_VIDEO_H, 4);
    p->canvas_buf = calloc((size_t)IR_VIDEO_W * IR_VIDEO_H, 4);
    if (!p->rgb || !p->video_buf || !p->canvas_buf)
        return -1;
    p->canvas.px = p->canvas_buf;
    p->canvas.w = IR_VIDEO_W;
    p->canvas.h = IR_VIDEO_H;

    AVRational fr = av_guess_frame_rate(p->fmt, vs, NULL);
    double fps = fr.den ? (double)fr.num / fr.den : 0.0;
    fprintf(stderr, "iridium-video: %s: %s %dx%d, duration %lld ms, %.2f fps, audio %d, subtitles %d\n",
            p->path, vcodec->name, cw, ch, p->dur_ms, fps, p->naudio, p->nsubs);

    if (p->audio_sel < 0 || p->audio_sel >= p->naudio)
        p->audio_sel = p->naudio > 0 ? 0 : -1;
    if (p->audio_sel >= 0 && open_audio_decoder(p) < 0)
        fprintf(stderr, "iridium-video: no audio decoder for track %d\n", p->audio_sel + 1);

    if (p->nsubs > 0) {
        if (p->sub_sel < 0 || p->sub_sel >= p->nsubs)
            p->sub_sel = 0;
        if (!p->subs_off) {
            AVStream *ss = p->fmt->streams[p->sstreams[p->sub_sel]];
            const AVCodec *sc = avcodec_find_decoder(ss->codecpar->codec_id);
            if (sc) {
                p->sdec = avcodec_alloc_context3(sc);
                if (p->sdec &&
                    (avcodec_parameters_to_context(p->sdec, ss->codecpar) < 0 ||
                     avcodec_open2(p->sdec, sc, NULL) < 0))
                    avcodec_free_context(&p->sdec);
                if (p->sdec)
                    fprintf(stderr, "iridium-video: subtitle track %d/%d: %s\n",
                            p->sub_sel + 1, p->nsubs,
                            avcodec_get_name(ss->codecpar->codec_id));
            }
        }
    }
    return 0;
}

static int open_fb(struct player *p)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    p->fb_fd = open(p->fb_path, O_RDWR | O_CLOEXEC);
    if (p->fb_fd < 0)
        return -1;
    if (ioctl(p->fb_fd, FBIOGET_VSCREENINFO, &var) < 0 ||
        ioctl(p->fb_fd, FBIOGET_FSCREENINFO, &fix) < 0 || var.bits_per_pixel != 32)
        return -1;
    p->fb_w = (int)var.xres;
    p->fb_h = (int)var.yres;
    p->fb_stride = (int)fix.line_length;
    size_t size = (size_t)p->fb_stride * (size_t)p->fb_h;
    p->fb_mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, p->fb_fd, 0);
    if (p->fb_mem == MAP_FAILED) {
        p->fb_mem = NULL;
        return -1;
    }
    p->surface = calloc(1, sizeof *p->surface);
    p->out = calloc(480 * 360, 4);
    if (!p->surface || !p->out)
        return -1;
    int bfd = open("/sys/class/graphics/fb0/blank", O_WRONLY | O_CLOEXEC);
    if (bfd >= 0) {
        if (write(bfd, "0\n", 2) < 0) { /* best effort */ }
        close(bfd);
    }
    return 0;
}

static void open_inputs(struct player *p)
{
    for (int i = 0; i < MAX_INPUTS && p->input_count < MAX_INPUTS; i++) {
        char path[64], name[64] = {0};
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        if (!iridium_input_is_own(fd, name)) {
            close(fd);
            continue;
        }
        p->input_fd[p->input_count++] = fd;
    }
}

/* Parse "at_ms:key,at_ms:key,..." (keys are single letters). */
static void parse_keys(struct player *p, const char *spec)
{
    const char *s = spec;
    while (s && *s && p->nkeys < MAX_KEYS) {
        char *end = NULL;
        long long at = strtoll(s, &end, 10);
        if (end == s || *end != ':') {
            while (*s && *s != ',')
                s++;
            if (*s == ',')
                s++;
            continue;
        }
        s = end + 1;
        if (*s && *s != ',') {
            p->keys[p->nkeys].at_ms = at;
            p->keys[p->nkeys].key = (unsigned char)*s;
            p->nkeys++;
            s++;
        }
        while (*s && *s != ',')
            s++;
        if (*s == ',')
            s++;
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: iridium-video <movie> [--title TEXT] [--start-ms N] [--audio N]\n"
            "       [--subs N|off] [--no-audio] [--audio-dev DEV] [--audio-pcm FILE]\n"
            "       [--keys \"ms:k,...\"] [--quit-after-ms N] [--test-dir DIR] [--fb PATH]\n");
}

static void cleanup(struct player *p)
{
    stop_audio(p);
    if (p->pcm_fp)
        fclose(p->pcm_fp);
    for (int i = 0; i < p->input_count; i++)
        close(p->input_fd[i]);
    if (p->fb_mem)
        munmap(p->fb_mem, (size_t)p->fb_stride * (size_t)p->fb_h);
    if (p->fb_fd >= 0)
        close(p->fb_fd);
    free(p->surface);
    free(p->out);
    free(p->rgb);
    free(p->video_buf);
    free(p->canvas_buf);
    sws_freeContext(p->sws);
    av_frame_free(&p->frame);
    av_packet_free(&p->pkt);
    avcodec_free_context(&p->vdec);
    avcodec_free_context(&p->adec);
    avcodec_free_context(&p->sdec);
    avformat_close_input(&p->fmt);
}

int main(int argc, char **argv)
{
    struct player p;
    memset(&p, 0, sizeof p);
    g_player = &p;
    p.fb_fd = -1;
    p.aplay_fd = -1;
    p.volume = 100;
    p.sub_sel = -1;
    p.subs_on = 1;
    p.audio_sel = 0;
    p.dur_ms = 0;
    p.fb_path = "/dev/fb0";
    p.audio_dev = getenv("IRIDIUM_VIDEO_AUDIO_DEV");
    if (!p.audio_dev || !*p.audio_dev)
        p.audio_dev = "default";
    const char *test_env = getenv("IRIDIUM_VIDEO_TEST");
    if (test_env && *test_env) {
        p.test = 1;
        snprintf(p.test_dir, sizeof p.test_dir, "%s", test_env);
    }
    long long start_ms = 0;

    if (argc < 2) {
        usage();
        return 2;
    }
    p.path = argv[1];
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--title") && i + 1 < argc)
            snprintf(p.title, sizeof p.title, "%s", argv[++i]);
        else if (!strcmp(a, "--start-ms") && i + 1 < argc)
            start_ms = atoll(argv[++i]);
        else if (!strcmp(a, "--audio") && i + 1 < argc) {
            int n = atoi(argv[++i]);
            p.audio_sel = n > 0 ? n - 1 : -1;
            p.no_audio = n <= 0;
        } else if (!strcmp(a, "--subs") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "off") || !strcmp(v, "0")) {
                p.subs_on = 0;
                p.subs_off = 1;
            } else {
                p.sub_sel = atoi(v) - 1;
            }
        } else if (!strcmp(a, "--no-audio"))
            p.no_audio = 1;
        else if (!strcmp(a, "--audio-dev") && i + 1 < argc)
            p.audio_dev = argv[++i];
        else if (!strcmp(a, "--audio-pcm") && i + 1 < argc) {
            p.pcm_fp = fopen(argv[++i], "wb");
            if (!p.pcm_fp) {
                fprintf(stderr, "iridium-video: cannot write %s\n", argv[i]);
                return 1;
            }
        } else if (!strcmp(a, "--keys") && i + 1 < argc)
            parse_keys(&p, argv[++i]);
        else if (!strcmp(a, "--quit-after-ms") && i + 1 < argc)
            p.quit_after_ms = atoll(argv[++i]);
        else if (!strcmp(a, "--test-dir") && i + 1 < argc) {
            p.test = 1;
            snprintf(p.test_dir, sizeof p.test_dir, "%s", argv[++i]);
        } else if (!strcmp(a, "--fb") && i + 1 < argc)
            p.fb_path = argv[++i];
        else {
            usage();
            return 2;
        }
    }
    if (!p.title[0]) {
        const char *base = strrchr(p.path, '/');
        snprintf(p.title, sizeof p.title, "%s", base ? base + 1 : p.path);
        char *dot = strrchr(p.title, '.');
        if (dot && dot != p.title)
            *dot = 0;
    }
    if (p.test) {
        mkdir(p.test_dir, 0755);
    } else if (open_fb(&p) < 0) {
        fprintf(stderr, "iridium-video: cannot open %s\n", p.fb_path);
        return 1;
    }
    if (open_content(&p) < 0) {
        cleanup(&p);
        return 1;
    }
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (!p.test)
        open_inputs(&p);

    p.session_start_us = now_us();
    p.anchor_us = p.session_start_us;
    p.show_until_us = p.session_start_us + 3000000;
    p.snapshot_pending = 1;
    if (start_ms > 0)
        do_seek(&p, start_ms);
    if (!p.paused)
        start_audio(&p);

    /* Main demux loop: every decoded frame and audio block paces itself in
     * wait_until(), so the guest's clock (or aplay) never runs ahead. */
    while (!p.quit) {
        poll_keys(&p);
        if (p.quit)
            break;
        if (p.paused) {
            usleep(10000);
            continue;
        }
        int ret = av_read_frame(p.fmt, p.pkt);
        if (ret < 0) {
            decode_video(&p, NULL);
            decode_audio(&p, NULL);
            if (!p.quit && p.dur_ms > 0) {
                while (!p.quit && pos_ms(&p) < p.dur_ms - 20)
                    poll_keys(&p), usleep(10000);
            }
            break;
        }
        if (p.pkt->stream_index == p.vstream)
            decode_video(&p, p.pkt);
        else if (p.adec && p.adec_stream >= 0 && p.pkt->stream_index == p.adec_stream)
            decode_audio(&p, p.pkt);
        else if (p.sdec && p.sub_sel >= 0 && p.pkt->stream_index == p.sstreams[p.sub_sel])
            decode_subtitle(&p, p.pkt);
        av_packet_unref(p.pkt);
    }
    present(&p);
    if (p.pcm_fp)
        fflush(p.pcm_fp);
    fprintf(stderr, "iridium-video: done: frames %d, audio_bytes %lld\n", p.frames, p.audio_bytes);
    cleanup(&p);
    return 0;
}
