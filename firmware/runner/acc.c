/* The accessory sources of the vPod layer (see acc.h for the contract).
 *
 * The guest's capture input is one stream: its I2S RX FIFO (dev_i2s.c) reads
 * 32-bit words, two signed 16-bit samples at a time, at 44100 Hz. This module
 * keeps a ring of those frames ready and fills it from whichever accessory is
 * on, so the guest's read never waits on a device, a pipe or a child process.
 *
 * Rate policy: the ring is filled only while at least a quarter of it is
 * free. A guest that reads slowly therefore stops the source rather than
 * losing frames at the front (the writer blocks in its own pipe and drops
 * there, which is the right place: it is the producer's problem, not the
 * guest's). A guest that reads faster than the source is fed the last frame
 * again: repeating one frame is inaudible next to the alternative, a gap that
 * a recording clock would count as time.
 */
#define _GNU_SOURCE
#include "acc.h"
#include "dock.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "fd_cloexec.h"

#define ACC_DIR_DEFAULT "/data/podium/accessory"
#define ACC_DIR_FALLBACK "/run/podium/accessory"   /* when /data is read-only */
#define ACC_POLL_MS     500u            /* state files and source retries */
#define ACC_RING_FRAMES 8192u           /* 0.19 s of 44.1 kHz stereo: power of two */
#define ACC_FILL_LOW    64u             /* refill as soon as there is room */
#define ACC_READ_BYTES  16384u          /* at most one pipe read per fill */
#define ACC_FM_MIN_KHZ  87500u          /* the FM band, so a stray number is ignored */
#define ACC_FM_MAX_KHZ  108000u

static struct {
    unsigned long long read_ms;         /* host time of the last state read */
    int read_once;                      /* the state was read at least once */
    int on[ACC_KIND_COUNT];             /* the two state files */
    int jack;                           /* the 3.5 mm plug at the last state read */
    int fm_held;                        /* the guard closed the tuner source: wait for power */
    unsigned fm_khz;                    /* line 2 of the tuner's file */
    int fd;                             /* the open source, -1 when none */
    int kind;                           /* which accessory acc.fd belongs to */
    int tried;                          /* the accessory the last open was for */
    int loop;                           /* a plain file: start again at its end */
    int fifo;                           /* a FIFO: no writer yet is not EOF */
    unsigned read_backoff;              /* frames to skip between empty reads */
    pid_t child;                        /* arecord, 0 when the source is not a pipe */
    char path[320];                     /* what the open source was opened on */
    unsigned long long open_ms;         /* host time of the last open attempt */
    int detect;                         /* cached accessory-detect counts */
    unsigned ticks;                     /* reads since the last clock check */
} acc = { .fd = -1, .kind = -1, .tried = -1, .detect = ACC_DETECT_COUNTS };

/* The capture ring: frames in S16_LE stereo, the format of the I2S word. */
static int16_t acc_ring[ACC_RING_FRAMES][2];
static unsigned acc_head, acc_tail;     /* frame counters, never wrapped by hand */
static int16_t acc_last[2];             /* the frame to repeat on an underrun */

/* Bytes of a partly read frame carried to the next read. A pipe returns what
 * it has, which need not be a whole 4-byte frame; keeping the remainder is
 * what stops a frame from shifting by a byte and turning into noise. */
static uint8_t acc_hold[4];
static unsigned acc_hold_n;

/* Milliseconds on the host's monotonic clock. */
static unsigned long long host_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000u + (unsigned long long)ts.tv_nsec / 1000000u;
}

/* Frames waiting in the ring. */
static unsigned ring_count(void) {
    return __atomic_load_n(&acc_head, __ATOMIC_ACQUIRE) - __atomic_load_n(&acc_tail, __ATOMIC_ACQUIRE);
}

/* Append frames (4 bytes each) to the ring, which the caller has checked has
 * room for. Copies around the end of the ring in one or two pieces. */
static void ring_push(const uint8_t *pcm, unsigned frames) {
    unsigned head = __atomic_load_n(&acc_head, __ATOMIC_RELAXED) & (ACC_RING_FRAMES - 1);
    unsigned first = frames < ACC_RING_FRAMES - head ? frames : ACC_RING_FRAMES - head;

    memcpy(&acc_ring[head][0], pcm, (size_t)first * 4u);
    if (frames > first)
        memcpy(&acc_ring[0][0], pcm + (size_t)first * 4u, (size_t)(frames - first) * 4u);
    __atomic_store_n(&acc_head, __atomic_load_n(&acc_head, __ATOMIC_RELAXED) + frames, __ATOMIC_RELEASE);
}

/* Take one frame from the ring. Returns 0 when it is empty. */
static int ring_pop(int16_t frame[2]) {
    unsigned tail = __atomic_load_n(&acc_tail, __ATOMIC_RELAXED);

    if (tail == __atomic_load_n(&acc_head, __ATOMIC_ACQUIRE))
        return 0;
    memcpy(frame, &acc_ring[tail & (ACC_RING_FRAMES - 1)][0], 4);
    __atomic_store_n(&acc_tail, tail + 1, __ATOMIC_RELEASE);
    return 1;
}

/* Read a small text file into buf (NUL terminated). Returns the length, or -1
 * when it cannot be read. */
static int read_text(const char *path, char *buf, size_t len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0)
        return -1;
    n = read(fd, buf, len - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    return (int)n;
}

/* The state directory: PODIUM_ACCESSORY_DIR, else the player's own. */
static const char *acc_dir(void) {
    const char *e = getenv("PODIUM_ACCESSORY_DIR");
    struct stat st;

    if (e && *e) return e;
    /* The menu keeps its state under /run when /data cannot be written; read
     * that tree too, or the choice would be stored where nothing looks. */
    if (stat(ACC_DIR_DEFAULT, &st) != 0) return ACC_DIR_FALLBACK;
    return ACC_DIR_DEFAULT;
}

/* The first word of a state file is "on" (any case): that accessory is
 * presented. A missing, empty, partly written ("o") or unknown value is off,
 * so a menu that is midway through a write can never half-enable anything. */
static int read_on(const char *path) {
    char text[64];
    char *p;

    if (read_text(path, text, sizeof text) < 0)
        return 0;
    p = text;
    p += strspn(p, " \t\r\n");
    if (strncasecmp(p, "on", 2) != 0)
        return 0;
    p += 2;
    return *p == 0 || *p == '\n' || *p == '\r' || *p == ' ' || *p == '\t';
}

/* The tuner's frequency from the file's second line, 0 when absent or
 * outside the FM band. */
static unsigned read_fm_khz(const char *path) {
    char text[64];
    char *line, *end;
    unsigned long khz;

    if (read_text(path, text, sizeof text) < 0)
        return 0;
    line = strchr(text, '\n');
    if (!line)
        return 0;
    line++;
    while (*line == ' ' || *line == '\t' || *line == '\r')
        line++;
    khz = strtoul(line, &end, 10);
    if (end == line || khz < ACC_FM_MIN_KHZ || khz > ACC_FM_MAX_KHZ)
        return 0;
    return (unsigned)khz;
}

/* Reap the arecord child if it has exited, so a source that died is not left
 * as a zombie. Never waits. */
static void reap_child(void) {
    if (!acc.child)
        return;
    if (waitpid(acc.child, NULL, WNOHANG) == acc.child)
        acc.child = 0;
}

/* Close the source. A pipe's child is asked to stop; it writes to a closed
 * pipe after that, which ends it. Never blocks and never waits. */
static void close_source(void) {
    if (acc.fd >= 0)
        close(acc.fd);
    acc.fd = -1;
    acc.kind = -1;
    acc.loop = 0;
    acc.fifo = 0;
    acc.read_backoff = 0;
    acc_hold_n = 0;
    acc.path[0] = 0;
    /* Drop what is queued: it belongs to the source that is ending, and after
     * a switch it would otherwise play the other accessory for as long as the
     * ring holds (0.19 s). acc_last still repeats across the change. */
    __atomic_store_n(&acc_tail, __atomic_load_n(&acc_head, __ATOMIC_RELAXED), __ATOMIC_RELEASE);
    if (acc.child) {
        kill(acc.child, SIGTERM);
        /* Reap it now if it has already gone; otherwise keep the pid so a
         * later poll reaps it instead of leaving a zombie behind. */
        if (waitpid(acc.child, NULL, WNOHANG) == acc.child)
            acc.child = 0;
    }
}

/* Start arecord on an ALSA PCM and return the read end of its output, or -1.
 * The name comes from our own configuration but is passed as one argv entry,
 * after a character check, so a name can never become a shell command. The
 * child's stdout is a pipe that this side keeps non-blocking. */
static int open_alsa(const char *name) {
    int fds[2];
    pid_t pid;

    if (!*name || strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_,.:=@-+") != strlen(name))
        return -1;
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        cloexec_from(3);   /* arecord gets only stdio */
        dup2(fds[1], 1);                        /* arecord writes to the pipe */
        close(fds[0]);
        close(fds[1]);
        execlp("arecord", "arecord", "-q", "-t", "raw", "-f", "S16_LE", "-r", "44100",
               "-c", "2", "-D", name, "-", (char *)NULL);
        _exit(127);                             /* no arecord: caught as EOF by the parent */
    }
    close(fds[1]);
    if (fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK) < 0) {
        close(fds[0]);
        kill(pid, SIGTERM);
        return -1;
    }
    acc.child = pid;
    return fds[0];
}

/* The source the state names for one accessory: the environment's capture
 * value as it is (so "alsa:" stays visible to the comparison), or the PCM
 * file in the accessory directory. */
static void source_path(int kind, char *out, size_t len) {
    const char *env = kind == ACC_FM ? getenv("PODIUM_FM_CAPTURE") : getenv("PODIUM_MIC_CAPTURE");
    char path[320], device[128];

    if (env && *env) {
        snprintf(out, len, "%s", env);
        return;
    }
    /* The radio menu records the ALSA capture the kernel exposes for the
     * MT6627 or the MT6323 microphone. A player with no such file falls back
     * to fm.pcm/mic.pcm, which a test or a demo can fill. */
    snprintf(path, sizeof path, "%s/%s-device", acc_dir(),
             kind == ACC_FM ? "fm" : "mic");
    if (read_text(path, device, sizeof device) > 0) {
        device[strcspn(device, "\r\n")] = 0;
        if (device[0]) {
            snprintf(out, len, "%s", device);
            return;
        }
    }
    snprintf(out, len, "%s/%s.pcm", acc_dir(), kind == ACC_FM ? "fm" : "mic");
}

/* Open the source of one accessory. Returns its descriptor, or -1 when there
 * is none. A plain file is looped, so a test or a demo can be replayed; a FIFO
 * or a capture child is not, because its end is the end of the audio. */
static int open_source(int kind) {
    char path[320];
    struct stat st;
    int fd;

    source_path(kind, path, sizeof path);
    if (!strncmp(path, "alsa:", 5)) {
        acc.loop = 0;                            /* a capture stream never repeats */
        acc.fifo = 0;
        return open_alsa(path + 5);
    }
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0) {
        close(fd);
        return -1;
    }
    acc.loop = S_ISREG(st.st_mode);
    acc.fifo = S_ISFIFO(st.st_mode);
    return fd;
}

/* Fill the ring from the open source, up to one read. A short read leaves the
 * remainder of its frame in acc_hold for the next call. */
static void source_fill(void) {
    static uint8_t buf[ACC_READ_BYTES + 4];
    unsigned space, frames;
    size_t want;
    ssize_t n;

    if (acc.fd < 0)
        return;
    /* After an empty read, wait a few frames before trying again: a host FIFO
     * that has not produced a new buffer yet answers EAGAIN immediately, and
     * reading it on every guest sample burns the guest thread's time. The
     * backoff caps at 32 frames (0.7 ms at 44.1 kHz), far below the ring's
     * cushion, and a successful read resets it. */
    if (acc.read_backoff) {
        acc.read_backoff--;
        return;
    }
    /* Read until the pipe is drained or the ring is full. One read per call
     * was not enough: a host FIFO holds only 8 KiB (2048 frames) on macOS,
     * while the guest's capture DMA consumes 2048 frames every 46 ms, so a
     * read that returned less than the ring's free space (a short pipe fill
     * or a 941-frame chunk) left the ring draining until it repeated frames
     * and the recording came out stretched. */
    for (;;) {
        space = ACC_RING_FRAMES - ring_count();
        if (space < ACC_FILL_LOW)
            return;                              /* the guest is behind: stop pulling */
        memcpy(buf, acc_hold, acc_hold_n);
        want = (size_t)space * 4u - acc_hold_n;
        if (want > ACC_READ_BYTES)
            want = ACC_READ_BYTES;
        n = read(acc.fd, buf + acc_hold_n, want);
        if (n > 0) {
            size_t total = acc_hold_n + (size_t)n;
            frames = (unsigned)(total / 4u);
            if (frames > space)
                frames = space;
            ring_push(buf, frames);
            acc_hold_n = (unsigned)(total - (size_t)frames * 4u);
            if (acc_hold_n)
                memcpy(acc_hold, buf + (size_t)frames * 4u, acc_hold_n);
            acc.read_backoff = 0;
            if ((size_t)n < want)
                return;                          /* the pipe is drained */
            continue;                            /* more may be queued */
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            acc.read_backoff = acc.read_backoff < 32u ? (acc.read_backoff ? acc.read_backoff * 2u : 1u) : 32u;
            return;                                  /* no samples yet: the last frame repeats */
        }
        if (n == 0 && acc.loop) {
            lseek(acc.fd, 0, SEEK_SET);              /* a file source starts again */
            acc.read_backoff = 0;
            return;
        }
        /* A FIFO with no writer yet reads 0 like EOF. Keep the read end open so
         * the host writer's next open(O_WRONLY|O_NONBLOCK) succeeds; closing and
         * reopening here races its 100 ms retry and leaves recording silent. */
        if (n == 0 && acc.fifo && !acc.child) {
            acc_last[0] = acc_last[1] = 0;           /* no writer: silence, not a held sample */
            return;
        }
        close_source();                              /* the end of a FIFO or of the child */
        return;
    }
}

/* 1 or 0 from the tuner's sysfs power, or -1 when the file is missing (an
 * older kernel, or a host test without a tuner): then the menu switch alone
 * decides, as before. */
static int fm_power_on(void) {
    const char *env = getenv("PODIUM_FM_SYSFS");
    char path[256], line[32];
    FILE *f;

    if (!env || !*env) env = "/sys/devices/platform/18070000.connectivity/fm";
    if (snprintf(path, sizeof path, "%s/power", env) >= (int)sizeof path)
        return -1;
    f = fopen(path, "r");
    if (!f)
        return -1;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return strtol(line, NULL, 10) != 0;
}

/* Which accessory the capture input should carry: the tuner wins while it is
 * on, because a radio is what the guest asked to record; else the
 * microphone; else nothing. The tuner's power is not checked here: the guest
 * opens its capture path as the Radio screen appears, often just before the
 * first power write lands, and must find a source. acc_jack_guard() closes it
 * when the tuner stays off (a paused or closed Radio screen). Runs once per
 * captured frame, so it reads only the cached state. */
static int wanted_kind(void) {
    if (acc.on[ACC_FM] && acc.jack) return ACC_FM;
    if (acc.on[ACC_MIC]) return ACC_MIC;
    return -1;
}

/* Open or close the source to match the state, at most one attempt per poll
 * interval, so a missing source costs a failed open twice a second and never
 * a loop in the guest thread. */
static void sync_source(void) {
    char path[320];
    int want = wanted_kind();

    reap_child();
    if (want != ACC_FM)
        acc.fm_held = 0;
    if (want < 0) {
        if (acc.kind >= 0 || acc.fd >= 0)
            close_source();
        acc.tried = -1;                          /* the next choice opens at once */
        return;
    }
    if (acc.kind >= 0 && acc.kind != want)       /* the other accessory came on */
        close_source();
    /* Reopening while the tuner is still off would start and kill an arecord
     * about once a second for as long as the Radio screen stays paused. */
    if (acc.fm_held) {
        if (fm_power_on() == 0)
            return;
        acc.fm_held = 0;
    }
    source_path(want, path, sizeof path);
    if (acc.fd >= 0 && strcmp(path, acc.path) != 0) {    /* a different source */
        close_source();
        acc.open_ms = 0;
    }
    if (acc.tried != want) {                     /* a chosen switch, not a retry */
        acc.tried = want;
        acc.open_ms = 0;
    }
    if (acc.fd >= 0)
        return;
    if (acc.open_ms && host_ms() - acc.open_ms < ACC_POLL_MS)
        return;                                  /* tried too recently */
    acc.open_ms = host_ms();
    acc.fd = open_source(want);
    /* A failed open leaves no source, so the next poll tries again; the time
     * of the attempt is what keeps it to twice a second. */
    acc.kind = acc.fd >= 0 ? want : -1;
    acc.read_backoff = 0;
    if (acc.fd >= 0)
        snprintf(acc.path, sizeof acc.path, "%s", path);
    acc_hold_n = 0;
}

/* Read the two state files, then make the source match. */
void acc_refresh_now(void) {
    char path[320];

    snprintf(path, sizeof path, "%s/mic", acc_dir());
    acc.on[ACC_MIC] = read_on(path);
    snprintf(path, sizeof path, "%s/fm", acc_dir());
    acc.on[ACC_FM] = read_on(path);
    acc.fm_khz = acc.on[ACC_FM] ? read_fm_khz(path) : 0;
    acc.jack = acc.on[ACC_FM] && dock_jack();
    acc.read_ms = host_ms();
    acc.read_once = 1;
    sync_source();
}

void acc_refresh(void) {
    if (acc.read_once) {
        /* The FIFO is read up to 44100 times a second, and a file cannot change
         * faster than the poll interval anyway, so the clock is read once per
         * 256 calls: at full rate a menu change still lands within 6 ms. */
        if (++acc.ticks < 256)
            return;
        acc.ticks = 0;
        if (host_ms() - acc.read_ms < ACC_POLL_MS)
            return;
    }
    acc_refresh_now();
}

void acc_reset(void) {
    close_source();
    memset(acc.on, 0, sizeof acc.on);
    acc.fm_khz = 0;
    acc.jack = 0;
    acc.fm_held = 0;
    acc.read_once = 0;
    acc.read_ms = 0;
    acc.open_ms = 0;
    acc.tried = -1;
    acc.ticks = 0;
    acc.read_backoff = 0;
    acc_head = acc_tail = 0;
    memset(acc_last, 0, sizeof acc_last);
    acc_hold_n = 0;
}

int acc_present(void) {
    acc_refresh();
    return acc.on[ACC_MIC] || acc.on[ACC_FM];
}

uint16_t acc_detect_counts(void) {
    static int done;
    static int override;

    if (!done) {
        const char *e = getenv("PODIUM_ACC_DETECT");
        done = 1;
        if (e && *e) {
            long v = strtol(e, NULL, 0);
            if (v >= 0 && v <= 1023)
                override = (int)v;
        }
    }
    acc_refresh();
    /* The FM remote pulls the detect contact too: the firmware sees an
     * accessory on the connector even when the microphone and FM rows are
     * off, which is how the 3.5mm plug alone presents the remote. */
    if (!acc_present() && !dock_presented())
        return 1023;                             /* open input: no accessory */
    return (uint16_t)(override ? override : ACC_DETECT_COUNTS);
}

int acc_capture_active(void) {
    acc_refresh();
    return wanted_kind() >= 0;
}

int acc_capture_frame(int16_t frame[2]) {
    if (!acc_capture_active())
        return 0;
    /* No source yet (or it just died): retry on the same 256-call stride as
     * acc_refresh(), because each attempt reads the fm-device/mic-device file. */
    if (acc.kind < 0 && !acc.ticks)
        sync_source();
    source_fill();
    if (ring_pop(frame)) {
        acc_last[0] = frame[0];
        acc_last[1] = frame[1];
        return 1;
    }
    frame[0] = acc_last[0];                      /* underrun: repeat, never a gap */
    frame[1] = acc_last[1];
    return 1;
}

/* The 3.5 mm plug is the FM antenna. Close the tuner capture source as soon
 * as it leaves, or as soon as the tuner powers off, even when the guest has
 * stopped reading the capture input (a paused Radio screen no longer calls
 * acc_refresh): otherwise the arecord child keeps the FM capture PCM open
 * and the tuner audio path alive. A source that just opened gets one second
 * so the Radio screen's own power-up does not close it. A source closed for
 * power stays closed until the tuner is on again. */
void acc_jack_guard(void) {
    if (acc.kind != ACC_FM)
        return;
    acc.jack = dock_jack();
    if (acc.jack && (fm_power_on() != 0 || !acc.open_ms ||
                     host_ms() - acc.open_ms < 1000u))
        return;
    acc.fm_held = acc.jack;
    close_source();
    acc.tried = -1;
}

unsigned acc_fm_khz(void) {
    acc_refresh();
    return acc.fm_khz;
}

const char *acc_source_name(void) {
    if (acc.kind == ACC_FM) return "fm";
    if (acc.kind == ACC_MIC) return "mic";
    return "";
}
