/* The host movie service: see video.h.
 *
 * The file identity is media.c's (the movie the guest opened on its disk);
 * this file decodes that host file. podium-video writes 16-byte headers and
 * 320x240 RGB565 frames to a named pipe. On VideoCore boards they go to the
 * app through frameout_send(); on Classic they go into the guest's own
 * planar-YUV video plane, so the firmware still draws its scrubber and HUD
 * above the picture. The guest's own presents are skipped only on VideoCore
 * (bcm_scanout()): Classic composes them and must keep doing so.
 */
#define _GNU_SOURCE
#include "video.h"
#include "frameout.h"
#include "media.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "fd_cloexec.h"

#ifndef RUNNER_TMP
#define RUNNER_TMP "/data/local/tmp/"
#endif

#define FRAME_MAGIC 0x31565049u     /* "IPV1" */
#define FRAME_HDR 16u
#define MAX_W 1024u
#define MAX_H 1024u

static pid_t g_pid = -1;
static int g_fd = -1, g_active, g_paused, g_eof;
/* A select is waiting for the guest to open its movie: the retail player
 * sends mp_selectplay first and reads the file right after (traced), so the
 * file read, not the select, names the movie. */
#define PENDING_MS 300
static int g_pending;
static int g_pending_serial;
static long long g_pending_at;
static char g_file[1024];           /* the host file the media named */
static char g_fifo[512], g_meta[512];
static long long g_started, g_paused_at, g_paused_total;
static int g_duration;
static uint64_t g_frames;
static unsigned g_seq;

static uint8_t *g_in;               /* bytes read but not yet a whole frame */
static size_t g_in_len;
static uint8_t *g_frame;            /* a whole frame, then passed to frameout */
static int g_classic_serial = -1;   /* the media serial the decoder last saw */
static long long g_classic_read_at; /* when a movie file was last read */
static int g_classic_read_serial;   /* the media serial of that read */
static int g_classic_started_serial;/* the read already consumed by a start */
static long long g_plane_lost_at;   /* when an inactive plane stops the decoder */
static int g_no_plane;              /* Classic frames dropped: no active plane */
static int (*g_sink)(const uint8_t *, int, int); /* Classic plane sink, if any */
static void (*g_host_hook)(int);    /* Classic composer ownership hook */
#define CLASSIC_START_WINDOW_MS 500   /* a movie read just before the plane rises */
#define CLASSIC_PLANE_LOST_MS   1200  /* bridge seek/reconfiguration, not a menu */
static uint64_t g_dsp_jobs;         /* guest audio jobs seen on the last tick */
static long long g_dsp_job_at;      /* when that count last advanced (0: not yet) */
static long long g_restart_at;      /* last movie restart from a guest re-read */
static int g_audio_rate;            /* the movie's audio rate, from the meta file */

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t rd32(const uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }

/* The runtime's tmp may sit on a read-only mount (the conduit points it at
 * /media/sd/.vpod/run/ipod): a fifo needs a writable directory, so fall back
 * to the runner's own tmp or /tmp when the first choice refuses it. */
static int make_fifo(void) {
    const char *dirs[] = { getenv("RUNNER_TMP"), "/data/local/tmp/", "/tmp/" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        const char *d = dirs[i];
        if (!d || !*d) continue;
        snprintf(g_fifo, sizeof g_fifo, "%s/video.fifo", d);
        snprintf(g_meta, sizeof g_meta, "%s/video.meta", d);
        unlink(g_fifo);
        unlink(g_meta);
        if (mkfifo(g_fifo, 0666) == 0) {
            chmod(g_fifo, 0666);
            return 0;
        }
    }
    return -1;
}

/* The guest's select payload is a passthru stream, not a file; the media
 * service owns the file identity (see media.h). */
void video_select(const char *payload) {
    video_stop();
    media_select(payload);
}

static void read_meta(void) {
    char buf[256];
    int fd = open(g_meta, O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    const char *p = strstr(buf, "duration_ms=");
    if (p) {
        int d = atoi(p + 12);
        if (d > 0) g_duration = d;
    }
    /* The guest sends the movie's AAC frames to its DSP without changing its
     * codec clock; the file's audio rate is what those frames carry. */
    const char *q = strstr(buf, "audio_rate=");
    if (q) {
        int r = atoi(q + 11);
        if (r >= 8000 && r <= 96000) g_audio_rate = r;
    }
}

/* Start the decoder on the file the media named, at start_ms into the film. */
static int decode_start_at(int start_ms) {
    if (make_fifo() < 0) {
        fprintf(stderr, "video: no writable tmp for the video fifo\n");
        return -1;
    }
    g_fd = open(g_fifo, O_RDONLY | O_NONBLOCK);
    if (g_fd < 0) {
        fprintf(stderr, "video: cannot open %s: %s\n", g_fifo, strerror(errno));
        return -1;
    }
    if (!g_in) {
        g_in = malloc((size_t)MAX_W * MAX_H * 2 + FRAME_HDR);
        g_frame = malloc((size_t)MAX_W * MAX_H * 2);
        if (!g_in || !g_frame) { close(g_fd); g_fd = -1; return -1; }
    }
    g_in_len = 0;
    g_frames = g_seq = 0;
    g_duration = 0;
    g_audio_rate = 0;
    g_eof = g_paused = 0;
    g_paused_total = 0;
    g_dsp_jobs = 0;
    g_dsp_job_at = 0;
    g_started = now_ms() - start_ms;

    g_pid = fork();
    if (g_pid == 0) {
        /* The helper gets only stdio: no runner descriptor outlives it. */
        prctl(PR_SET_PDEATHSIG, SIGKILL);   /* no stopped orphan after a runner restart */
        cloexec_from(3);
        const char *helper = getenv("PODIUM_VIDEO");
        if (!helper || !*helper) helper = "/data/podium/bin/podium-video";
        char arg[32];
        snprintf(arg, sizeof arg, "%d", start_ms > 0 ? start_ms : 0);
        execl(helper, "podium-video", g_file, g_fifo, g_meta, arg, (char *)NULL);
        fprintf(stderr, "video: cannot run %s: %s\n", helper, strerror(errno));
        _exit(127);
    }
    if (g_pid < 0) {
        fprintf(stderr, "video: fork failed: %s\n", strerror(errno));
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    g_active = 1;
    if (g_host_hook) g_host_hook(1);
    fprintf(stderr, "video: decoding %s from %d ms (pid %d)\n", g_file, start_ms, (int)g_pid);
    return 0;
}

static int decode_start(void) { return decode_start_at(0); }

/* The select only arms the wait; decode_start runs when the media names a
 * file (or the wait ends and the fallback is used). */
int video_start(void) {
    if (g_active) return 0;                 /* already decoding; mp_play resumes it */
    video_stop();
    g_pending = 1;
    g_pending_serial = media_serial();
    g_pending_at = now_ms();
    fprintf(stderr, "video: waiting for the guest's movie read\n");
    return 0;
}

/* Resume or replay: mp_play is not a new selection, so the media's last movie
 * read is the film and the status can report it at once. */
int video_play(void) {
    if (g_pending) return 0;                /* the select's wait owns the start */
    if (g_active) return 0;                 /* paused: video_pause(0) resumes it */
    video_stop();
    if (media_current(g_file, sizeof g_file) < 0) return -1;
    return decode_start();
}

void video_stop(void) {
    g_pending = 0;
    if (g_pid > 0) {
        kill(g_pid, SIGCONT);
        kill(g_pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            if (waitpid(g_pid, NULL, WNOHANG) == g_pid) { g_pid = -1; break; }
            usleep(10000);
        }
        if (g_pid > 0) {
            kill(g_pid, SIGKILL);
            waitpid(g_pid, NULL, 0);
            g_pid = -1;
        }
    }
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
    if (g_fifo[0]) unlink(g_fifo);
    if (g_meta[0]) unlink(g_meta);
    g_active = g_paused = g_eof = 0;
    g_audio_rate = 0;
    g_in_len = 0;
    if (g_host_hook) g_host_hook(0);
}

/* Restart the same file while keeping the panel's host ownership across the
 * swap: the guest drops/clears its YUV plane on a seek or a reopen, and
 * showing that raw buffer in the gap is the green flash. */
static int video_restart_at(int ms) {
    if (!g_file[0]) return -1;
    char file[sizeof g_file];
    snprintf(file, sizeof file, "%s", g_file);
    video_stop();
    snprintf(g_file, sizeof g_file, "%s", file);
    g_restart_at = now_ms();
    return decode_start_at(ms);
}

void video_pause(int on) {
    if (g_pid <= 0) return;
    if (on && !g_paused) {
        kill(g_pid, SIGSTOP);
        g_paused = 1;
        g_paused_at = now_ms();
    } else if (!on && g_paused) {
        kill(g_pid, SIGCONT);
        g_paused = 0;
        g_paused_total += now_ms() - g_paused_at;
    }
}

int video_paused(void) { return g_paused; }

int video_seek(int ms) {
    if (!g_active && g_pid <= 0) return -1;
    if (!g_file[0]) return -1;
    if (ms < 0) ms = 0;
    if (g_duration > 0 && ms > g_duration) ms = g_duration;
    int paused = g_paused;
    char file[sizeof g_file];
    snprintf(file, sizeof file, "%s", g_file);
    video_stop();
    snprintf(g_file, sizeof g_file, "%s", file);
    if (decode_start_at(ms) < 0) return -1;
    if (paused) video_pause(1);
    fprintf(stderr, "video: seek to %d ms%s\n", ms, paused ? " (paused)" : "");
    return 0;
}
int video_active(void) { return g_active; }
int video_audio_rate(void) { return g_active ? g_audio_rate : 0; }
void video_set_sink(int (*sink)(const uint8_t *, int, int)) { g_sink = sink; }
void video_set_host_hook(void (*hook)(int)) { g_host_hook = hook; }
unsigned video_frames(void) { return (unsigned)g_frames; }

int video_duration_ms(void) { return g_duration; }

int video_elapsed_ms(void) {
    /* At the end of the film the player shows the full duration, not a clock
     * that keeps running past it (the decoder has already stopped). */
    if (g_eof) return g_duration;
    if (!g_active) return 0;
    long long e = (g_paused ? g_paused_at : now_ms()) - g_started - g_paused_total;
    if (e < 0) e = 0;
    /* the movie plays once: the clock stops at the duration, it does not wrap */
    if (g_duration > 0 && e > g_duration) e = g_duration;
    return (int)e;
}

const char *video_state(void) {
    if (g_active) return g_paused ? "suspended" : "playing";
    return g_eof ? "eof" : "idle";
}

/* a whole frame: header + RGB565, in g_in */
static int take_frame(void) {
    while (g_in_len >= FRAME_HDR) {
        if (rd32(g_in) != FRAME_MAGIC) { g_in_len = 0; return 0; }
        uint32_t w = rd16(g_in + 4), h = rd16(g_in + 6);
        if (w == 0 || h == 0 || w > MAX_W || h > MAX_H) { g_in_len = 0; return 0; }
        size_t need = FRAME_HDR + (size_t)w * h * 2;
        if (g_in_len < need) return 0;
        memcpy(g_frame, g_in + FRAME_HDR, (size_t)w * h * 2);
        int sink = g_sink ? g_sink(g_frame, (int)w, (int)h) : 0;
        if (sink < 0) {
            /* -1: no active movie plane yet; -2: the guest points the video
             * plane at a different layout (leaving the picture for a menu
             * backdrop or art). Drop frames and let video_classic_tick decide:
             * a brief plane transition during seek must not stop the decoder,
             * while a menu keeps the plane away long enough for it to stop. */
            if (sink == -2 && !g_no_plane) {
                g_no_plane = 1;
                fprintf(stderr, "video: Classic plane layout changed; holding frames\n");
            } else if (!g_no_plane) {
                g_no_plane = 1;
                fprintf(stderr, "video: Classic plane is not active; dropping frames\n");
            }
            g_seq++;
            g_frames++;
            memmove(g_in, g_in + need, g_in_len - need);
            g_in_len -= need;
            continue;
        }
        g_no_plane = 0;
        if (sink == 0)
            frameout_send(g_frame, w, h, w * 2, 2);
        g_seq++;
        g_frames++;
        if (g_frames == 1 || g_frames % 15 == 0)
            fprintf(stderr, "video: frame %u on the panel (%ux%u, seq %u)\n",
                    (unsigned)g_frames, w, h, g_seq);
        memmove(g_in, g_in + need, g_in_len - need);
        g_in_len -= need;
    }
    return (int)g_frames;
}

/* Start on the movie the guest's disk read named. The plane is raised by
 * boot art, menu pane backdrops and the movie player alike, so the read is
 * what names a film. */
static void classic_start(void) {
    video_stop();
    if (media_current(g_file, sizeof g_file) < 0)
        return;
    decode_start();
}

void video_classic_tick(int plane_active, int plane_valid, uint64_t dsp_jobs) {
    int serial = media_serial();
    long long now = now_ms();

    if (serial != g_classic_serial) {
        g_classic_serial = serial;
        /* A movie-file read names the picture. Library scans read the movie
         * file too, so the read only arms a start for a short window; a plane
         * that rises later without a fresh read is a menu backdrop and must
         * not start the last film the guest happened to scan. */
        if (serial > 0) {
            g_classic_read_at = now;
            g_classic_read_serial = serial;
            if (g_active) {
                g_classic_started_serial = serial;
                /* The movie player reopens the file at the start or after a
                 * seek/restart. Its old decode position is gone; restart the
                 * host decoder in the same tick so the plane never falls
                 * back to the guest's cleared YUV buffer (green/blank). */
                if (plane_active && now - g_restart_at >= 250) {
                    int ms = 0;
                    fprintf(stderr, "video: guest reopened the movie; restarting at %d ms\n", ms);
                    video_restart_at(ms);
                }
            }
        } else {
            g_classic_read_at = 0;
            g_classic_read_serial = 0;
        }
    }

    if (!g_active && plane_active && g_classic_read_at &&
        g_classic_read_serial != g_classic_started_serial &&
        now - g_classic_read_at <= CLASSIC_START_WINDOW_MS) {
        g_classic_started_serial = g_classic_read_serial;
        classic_start();
    }

    if (g_active) {
        if (plane_active) {
            g_plane_lost_at = 0;
        } else {
            /* The movie player drops the plane when the guest leaves. Bridge a
             * one-frame transition, then stop promptly so the decoder cannot
             * paint a menu pane or keep running behind another screen. */
            if (!g_plane_lost_at) g_plane_lost_at = now + CLASSIC_PLANE_LOST_MS;
            else if (now >= g_plane_lost_at) {
                g_plane_lost_at = 0;
                video_stop();
            }
        }
    } else {
        g_plane_lost_at = 0;
    }

    /* The guest pauses a film by stopping its audio DSP jobs (Play/Pause key)
     * and resumes them on the second press. Freeze the host picture with the
     * guest's pause, so the frames do not run on while the clock stands. A
     * stale job count on a plane with no host frame means the guest has left
     * the player for another screen (Ken Burns art, menu backdrop): stop. */
    if (g_active && g_pid > 0 && plane_active) {
        if (!g_dsp_job_at) {
            g_dsp_jobs = dsp_jobs;
            g_dsp_job_at = now;
        } else if (dsp_jobs != g_dsp_jobs) {
            g_dsp_jobs = dsp_jobs;
            g_dsp_job_at = now;
        }
        if (now - g_started >= 1500 && now - g_dsp_job_at >= 700) {
            if (!plane_valid) video_stop();
            else video_pause(1);
        } else if (now - g_dsp_job_at < 700) {
            video_pause(0);
        }
    }
    video_poll();
}

void video_poll(void) {
    if (g_pending) {
        /* the guest read a movie file after the select, or gave none in time */
        if (media_serial() != g_pending_serial || now_ms() - g_pending_at >= PENDING_MS) {
            g_pending = 0;
            if (media_file(g_file, sizeof g_file) < 0) {
                fprintf(stderr, "video: no movie to play\n");
            } else {
                decode_start();
            }
        }
    }
    if (g_active && g_pid > 0 && !g_duration) read_meta();
    if (g_fd >= 0) {
        for (;;) {
            ssize_t n = read(g_fd, g_in + g_in_len,
                             (size_t)MAX_W * MAX_H * 2 + FRAME_HDR - g_in_len);
            if (n > 0) { g_in_len += (size_t)n; take_frame(); continue; }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
    }
    if (g_pid > 0) {
        int status;
        if (waitpid(g_pid, &status, WNOHANG) == g_pid) {
            g_pid = -1;
            if (g_fd >= 0) { close(g_fd); g_fd = -1; }
            if (g_active) {
                g_active = 0;
                g_eof = 1;
                if (g_host_hook) g_host_hook(0);
                fprintf(stderr, "video: decoder ended after %u frames\n", (unsigned)g_frames);
            }
        }
    }
}
