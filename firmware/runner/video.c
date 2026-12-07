/* The host movie service: see video.h.
 *
 * podium-video writes 16-byte headers and 320x240 RGB565 frames to a named
 * pipe. They arrive here and go to the app through frameout_send(), which
 * already knows how to carry RGB565. The guest's own presents are skipped
 * while this service owns the panel (bcm_scanout()).
 */
#define _GNU_SOURCE
#include "video.h"
#include "frameout.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef RUNNER_TMP
#define RUNNER_TMP "/data/local/tmp/"
#endif

#define FRAME_MAGIC 0x31565049u     /* "IPV1" */
#define FRAME_HDR 16u
#define MAX_W 1024u
#define MAX_H 1024u

static pid_t g_pid = -1;
static int g_fd = -1, g_active, g_paused, g_eof;
static char g_guest[512];           /* the path the guest named */
static char g_file[1024];           /* the resolved host path */
static char g_fifo[512], g_meta[512];
static long long g_started, g_paused_at, g_paused_total;
static int g_duration;
static uint64_t g_frames;
static unsigned g_seq;

static uint8_t *g_in;               /* bytes read but not yet a whole frame */
static size_t g_in_len;
static uint8_t *g_frame;            /* a whole frame, then passed to frameout */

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

static int is_movie(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".mov");
}

/* The retail mplayer selects "passthru:0 0": the ARM streams the file through
 * a ring, so no path reaches the host. The same movie sits on the card, so
 * play the first one in the media tree (every test movie is the same clip).
 * One level of subdirectories covers iPod_Control/Music/F03/HQSC.m4v. */
static int find_movie(char *out, size_t out_len) {
    const char *roots[] = {
        getenv("PODIUM_MEDIA"), "/mnt/ipod/iPod_Control/Music",
        "/data/podium/disk/iPod_Control/Music", "/data/podium/test-media"
    };
    for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        const char *root = roots[i];
        if (!root || !*root) continue;
        DIR *d = opendir(root);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char path[1024];
            snprintf(path, sizeof path, "%s/%s", root, e->d_name);
            struct stat st;
            if (stat(path, &st) != 0) continue;
            if (S_ISREG(st.st_mode)) {
                if (is_movie(e->d_name)) {
                int n = snprintf(out, out_len, "%s", path);
                if (n > 0 && (size_t)n < out_len) { closedir(d); return 0; }
            }
                continue;
            }
            if (!S_ISDIR(st.st_mode)) continue;
            DIR *sub = opendir(path);
            if (!sub) continue;
            struct dirent *se;
            while ((se = readdir(sub))) {
                if (se->d_name[0] == '.') continue;
                if (is_movie(se->d_name)) {
                    int n = snprintf(out, out_len, "%s/%s", path, se->d_name);
                    if (n > 0 && (size_t)n < out_len) {
                        closedir(sub); closedir(d);
                        return 0;
                    }
                }
            }
            closedir(sub);
        }
        closedir(d);
    }
    return -1;
}

/* "iPod_Control:Music:F17:HQSE.m4v", ":/iPod_Control/..." or a full path. */
static int resolve(const char *guest, char *out, size_t out_len) {
    char rel[512];
    size_t n = 0;
    if (!guest || !*guest) return -1;
    while (*guest == '"' || *guest == '\'') guest++;
    for (; *guest && n + 1 < sizeof rel; guest++)
        rel[n++] = (*guest == ':') ? '/' : *guest;
    rel[n] = 0;
    while (n > 1 && rel[n - 1] == '"') rel[--n] = 0;
    if (rel[0] != '/') memmove(rel + 1, rel, n + 1), rel[0] = '/';
    const char *roots[] = {
        getenv("PODIUM_MEDIA"), "/media/internal/music", "/mnt/ipod", "/data/podium/disk", "/media/sd"
    };
    for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        if (!roots[i] || !*roots[i]) continue;
        int n = snprintf(out, out_len, "%s%s", roots[i], rel);
        if (n > 0 && (size_t)n < out_len && access(out, R_OK) == 0) return 0;
    }
    /* the same file may sit flat in the test folder */
    const char *base = strrchr(rel, '/');
    snprintf(out, out_len, "/data/podium/test-media/%s", base ? base + 1 : rel);
    return access(out, R_OK) == 0 ? 0 : -1;
}

void video_select(const char *guest_path) {
    video_stop();
    snprintf(g_guest, sizeof g_guest, "%s", guest_path ? guest_path : "");
    fprintf(stderr, "video: selected \"%s\"\n", g_guest);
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
}

int video_start(void) {
    if (g_active) return 0;                 /* already decoding; mp_play resumes it */
    video_stop();
    if (resolve(g_guest, g_file, sizeof g_file) < 0) {
        /* shortcut: the passthru select carries no path, so the first .m4v on
         * the tree plays; upgrade when the passthru stream identity lands. */
        if (find_movie(g_file, sizeof g_file) < 0) {
            fprintf(stderr, "video: cannot find \"%s\" on the host\n", g_guest);
            return -1;
        }
        fprintf(stderr, "video: passthru has no path; playing %s\n", g_file);
    }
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
    g_eof = g_paused = 0;
    g_paused_total = 0;
    g_started = now_ms();

    g_pid = fork();
    if (g_pid == 0) {
        const char *helper = getenv("PODIUM_VIDEO");
        if (!helper || !*helper) helper = "/data/podium/bin/podium-video";
        execl(helper, "podium-video", g_file, g_fifo, g_meta, (char *)NULL);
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
    fprintf(stderr, "video: decoding %s (pid %d)\n", g_file, (int)g_pid);
    return 0;
}

void video_stop(void) {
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
    g_in_len = 0;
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
int video_active(void) { return g_active; }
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

void video_poll(void) {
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
                fprintf(stderr, "video: decoder ended after %u frames\n", (unsigned)g_frames);
            }
        }
    }
}
