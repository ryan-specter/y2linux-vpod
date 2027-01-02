/* In-process C bridge connecting the iOS host to the shared Classic runner.
 * See VpodRunnerBridge.h for contract.
 */
#include "VpodRunnerBridge.h"
#include "../../../firmware/poc/vpod-calendar.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define RX_BUF_CAP (VPOD_IOS_HEADER_BYTES + VPOD_IOS_FRAME_BYTES)
#define RUNNER_STACK (16u * 1024u * 1024u)  /* iOS gives secondary threads 512 KiB */
#define STOP_WAIT_MS 5000
/* Synthetic FireWire GUID shared by the runner and the iTunesDB signature. */
#define HOST_GUID "000A270012345678"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;
static int g_thread_started = 0;
static int g_running = 0;
static int g_exit_code = 0;

static int g_saved_stdin = -1;
static int g_saved_stdout = -1;
static int g_key_fd = -1;
static int g_pcm_fd = -1;
static int g_frame_fd = -1;
static ino_t g_fifo_ino = 0;

static char *g_body = NULL;
static char *g_drive = NULL;
static char *g_fifo_path = NULL;
static int g_argc = 0;

static uint8_t g_rx_buf[RX_BUF_CAP];
static size_t g_rx_len = 0;

#ifdef VPOD_IN_PROCESS
extern int vpod_inproc_run(int argc, char **argv);
extern int vpod_library_run(int argc, char **argv);
void vpod_host_frame(const uint8_t *msg, uint32_t len);
void vpod_host_pcm(const uint8_t *pcm, uint32_t len);

#define MAX_EVENTS 32
#define PCM_CAP (256u * 1024u)              /* about 1.5 s at 44.1 kHz */
static pthread_mutex_t g_io = PTHREAD_MUTEX_INITIALIZER;   /* guards the buffers below */
static int g_have_frame;
static vpod_ios_event_t g_events[MAX_EVENTS];
static int g_n_events;
static uint8_t g_pcm[PCM_CAP];
static size_t g_pcm_head, g_pcm_len;
#endif

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }
}

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, s, n + 1);
    return copy;
}

static void close_fd(int *fd) {
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

#ifdef VPOD_IN_PROCESS
/* Runner thread: keeps the newest frame and queues events. */
void vpod_host_frame(const uint8_t *msg, uint32_t len) {
    pthread_mutex_lock(&g_io);
    if (read_le32(msg) == VPOD_IOS_EVENT_MAGIC) {
        if (g_n_events == MAX_EVENTS) {     /* nobody polls: drop the oldest */
            memmove(g_events, g_events + 1, (MAX_EVENTS - 1) * sizeof g_events[0]);
            g_n_events--;
        }
        g_events[g_n_events].kind = read_le16(msg + 4);
        g_events[g_n_events++].value = read_le32(msg + 8);
    } else if (len <= RX_BUF_CAP) {
        memcpy(g_rx_buf, msg, len);
        g_have_frame = 1;
    }
    pthread_mutex_unlock(&g_io);
}

/* Runner thread: appends PCM; a full buffer drops the chunk, as a full pipe would. */
void vpod_host_pcm(const uint8_t *pcm, uint32_t len) {
    pthread_mutex_lock(&g_io);
    if (len <= PCM_CAP - g_pcm_len) {
        size_t tail = (g_pcm_head + g_pcm_len) % PCM_CAP;
        size_t first = len < PCM_CAP - tail ? len : PCM_CAP - tail;
        memcpy(g_pcm + tail, pcm, first);
        memcpy(g_pcm, pcm + first, len - first);
        g_pcm_len += len;
    }
    pthread_mutex_unlock(&g_io);
}
#endif

static void *runner_thread_fn(void *arg) {
    (void)arg;
    char *argv[4];
    argv[0] = (char *)"vpod-runner";
    argv[1] = g_body;
    argv[2] = g_argc > 2 ? g_drive : NULL;
    argv[3] = NULL;
#ifdef VPOD_IN_PROCESS
    int rc = vpod_inproc_run(g_argc, argv);
#else
    int rc = vpod_runner_main(g_argc, argv);
#endif

    pthread_mutex_lock(&g_lock);
    g_exit_code = rc;
    g_running = 0;
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void cleanup_resources_locked(void) {
    if (g_saved_stdin >= 0) {
        (void)dup2(g_saved_stdin, STDIN_FILENO);
        close_fd(&g_saved_stdin);
    }
    if (g_saved_stdout >= 0) {
        (void)dup2(g_saved_stdout, STDOUT_FILENO);
        close_fd(&g_saved_stdout);
    }
    close_fd(&g_key_fd);
    close_fd(&g_pcm_fd);
    close_fd(&g_frame_fd);
    g_fifo_ino = 0;
    g_rx_len = 0;
    if (g_fifo_path) {
        unlink(g_fifo_path);
        free(g_fifo_path);
        g_fifo_path = NULL;
    }
    free(g_body);
    g_body = NULL;
    free(g_drive);
    g_drive = NULL;
    g_argc = 0;
}

int vpod_ios_start(const vpod_ios_config_t *cfg) {
    if (!cfg || !cfg->body_path || !*cfg->body_path ||
        !cfg->drive_path || !*cfg->drive_path ||
        !cfg->tmp_dir || !*cfg->tmp_dir) {
        return -1;
    }

    pthread_mutex_lock(&g_lock);
#ifdef VPOD_IN_PROCESS
    if (g_thread_started && !g_running) {   /* the last run ended by itself */
        (void)pthread_join(g_thread, NULL);
        g_thread_started = 0;
        cleanup_resources_locked();
    }
#endif
    if (g_running || g_thread_started) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    int key_pipe[2] = { -1, -1 };
    int pcm_pipe[2] = { -1, -1 };
    char tmp_norm[512];
    char fifo_path[544];

    size_t tlen = strlen(cfg->tmp_dir);
    while (tlen > 1 && cfg->tmp_dir[tlen - 1] == '/') {
        tlen--;
    }
    if (tlen >= sizeof(tmp_norm) - 2) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    memcpy(tmp_norm, cfg->tmp_dir, tlen);
    tmp_norm[tlen] = '/';
    tmp_norm[tlen + 1] = '\0';

    if (snprintf(fifo_path, sizeof(fifo_path), "%sframes.fifo", tmp_norm) >= (int)sizeof(fifo_path)) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    (void)mkdir(tmp_norm, 0700);
    unlink(fifo_path);
#ifndef VPOD_IN_PROCESS
    if (mkfifo(fifo_path, 0600) != 0) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
#endif
    /* An app may start with stdio closed; keep the pipes off descriptors 0-2. */
    for (int fd = 0; fd <= 2; fd++) {
        if (fcntl(fd, F_GETFD) < 0 && errno == EBADF) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0 && nul != fd) { (void)dup2(nul, fd); close(nul); }
        }
    }

    if (pipe(key_pipe) != 0) {
        unlink(fifo_path);
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    if (pipe(pcm_pipe) != 0) {
        close(key_pipe[0]);
        close(key_pipe[1]);
        unlink(fifo_path);
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    g_body = dup_str(cfg->body_path);
    g_drive = dup_str(cfg->drive_path);
    g_fifo_path = dup_str(fifo_path);
    if (!g_body || !g_drive || !g_fifo_path) {
        close(key_pipe[0]);
        close(key_pipe[1]);
        close(pcm_pipe[0]);
        close(pcm_pipe[1]);
        cleanup_resources_locked();
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    g_saved_stdin = dup(STDIN_FILENO);
    g_saved_stdout = dup(STDOUT_FILENO);
    if (g_saved_stdin < 0 || g_saved_stdout < 0) {
        close(key_pipe[0]);
        close(key_pipe[1]);
        close(pcm_pipe[0]);
        close(pcm_pipe[1]);
        cleanup_resources_locked();
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    set_nonblock(key_pipe[1]);
#ifdef F_SETNOSIGPIPE
    (void)fcntl(key_pipe[1], F_SETNOSIGPIPE, 1);   /* a key after the runner left must not kill the app */
#endif
    set_nonblock(pcm_pipe[0]);
    set_nonblock(pcm_pipe[1]);

#ifdef VPOD_IN_PROCESS
    close_fd(&g_saved_stdout);              /* PCM goes through memory; stdout stays the app's */
    pthread_mutex_lock(&g_io);
    g_have_frame = g_n_events = 0;
    g_pcm_head = g_pcm_len = 0;
    pthread_mutex_unlock(&g_io);
    if (dup2(key_pipe[0], STDIN_FILENO) < 0) {
#else
    if (dup2(key_pipe[0], STDIN_FILENO) < 0 || dup2(pcm_pipe[1], STDOUT_FILENO) < 0) {
#endif
        close(key_pipe[0]);
        close(key_pipe[1]);
        close(pcm_pipe[0]);
        close(pcm_pipe[1]);
        cleanup_resources_locked();
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    close(key_pipe[0]);
    close(pcm_pipe[1]);
    g_key_fd = key_pipe[1];
    g_pcm_fd = pcm_pipe[0];
    g_frame_fd = -1;
    g_fifo_ino = 0;
    g_rx_len = 0;
    g_exit_code = 0;

    int accurate = (cfg->emu_mode && strcmp(cfg->emu_mode, "accurate") == 0);
    setenv("VPOD_MACHINE", "classic", 1);
    setenv("VPOD_EMU_MODE", accurate ? "accurate" : "performance", 1);
    setenv("VPOD_CLASSIC_RAM_MB", accurate ? "64" : "96", 1);
    setenv("RUNNER_TMP", tmp_norm, 1);
    setenv("FRAMES_FIFO", g_fifo_path, 1);
    setenv("AUDIO_OUT", "-", 1);
    /* Film sound clock: VpodAudio ring primes at 80 ms + AVAudioEngine output. */
    setenv("VPOD_AV_LAG_MS", "90", 0);
    setenv("HIBERNATE_ON_EOF", "1", 1);     /* closing the key pipe saves the disk and ends the run */
    setenv("PODIUM_GUID", HOST_GUID, 1);
    setenv("PODIUM_FM_SYSFS", "/nonexistent", 1);
    setenv("VPOD_USB_VBUS", "1", 0);        /* external power, as the Mac and Android hosts */
    setenv("VPOD_VPU", "1", 0);             /* no host video helper exists here */
    if (accurate) setenv("PODIUM_NO_PV", "1", 1);
    else unsetenv("PODIUM_NO_PV");
#ifdef VPOD_IN_PROCESS
#ifdef F_SETNOSIGPIPE
    (void)fcntl(g_key_fd, F_SETNOSIGPIPE, 1);   /* a late key must not kill the app */
#endif
    /* Front-end choice of wheel shape: the Rockbox driver posts a row every
     * four counts and has no dead zone (see s5l8702_wheel_config). */
    const char *base = strrchr(g_body, '/');
    base = base ? base + 1 : g_body;
    if (!strcmp(base, "rockbox.bin") || !strcmp(base, "podbox.bin") || !strcmp(base, "rockpod.bin")) {
        setenv("WHEEL_UNITS", "4", 1); setenv("WHEEL_PACKET", "4", 1);
        setenv("WHEEL_SETTLE", "0", 1); setenv("WHEEL_LIFT_US", "20000", 1);
    } else {
        unsetenv("WHEEL_UNITS"); unsetenv("WHEEL_PACKET");
        unsetenv("WHEEL_SETTLE"); unsetenv("WHEEL_LIFT_US");
    }
    (void)!write(g_key_fd, "~s", 2);        /* speaker route: without one the clicker stays silent */
#endif
    if (cfg->jit_entitled) {
        unsetenv("VPOD_NO_JIT");
    } else {
        setenv("VPOD_NO_JIT", "1", 1);
    }

    if (cfg->gaming_extras && cfg->gaming_dir && *cfg->gaming_dir) {
        setenv("VPOD_GAMING_EXTRAS", "1", 1);
        setenv("VPOD_GAMING_DIR", cfg->gaming_dir, 1);
        setenv("VPOD_GAMING_GAME", (cfg->gaming_game && *cfg->gaming_game) ? cfg->gaming_game : "classic", 1);
        setenv("VPOD_REWIND_INTERVAL_MS", "1000", 0);
        setenv("VPOD_REWIND_MB", "48", 0);
    } else {
        unsetenv("VPOD_GAMING_EXTRAS");
        unsetenv("VPOD_GAMING_DIR");
        unsetenv("VPOD_GAMING_GAME");
        unsetenv("VPOD_REWIND_INTERVAL_MS");
        unsetenv("VPOD_REWIND_MB");
    }

    if (cfg->is_folder_drive) {
        setenv("VDISK", g_drive, 1);
        setenv("VDISK_SECTOR_SIZE", "4096", 1);
        unsetenv("DISK_WRITE");
        if (cfg->firmware_part_path && *cfg->firmware_part_path) {
            setenv("VDISK_FIRMWARE", cfg->firmware_part_path, 1);
        } else {
            unsetenv("VDISK_FIRMWARE");
        }
        g_argc = 2;
    } else {
        unsetenv("VDISK");
        unsetenv("VDISK_SECTOR_SIZE");
        unsetenv("VDISK_FIRMWARE");
        setenv("DISK_WRITE", "1", 1);
        g_argc = 3;
    }

    g_running = 1;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, RUNNER_STACK);
    int err = pthread_create(&g_thread, &attr, runner_thread_fn, NULL);
    pthread_attr_destroy(&attr);
    if (err != 0) {
        g_running = 0;
        cleanup_resources_locked();
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    g_thread_started = 1;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int vpod_ios_is_running(void) {
    pthread_mutex_lock(&g_lock);
    int r = g_running;
    pthread_mutex_unlock(&g_lock);
    return r;
}

void vpod_ios_set_host_power(const char *power_json_path) {
    if (power_json_path && *power_json_path) setenv("PODIUM_POWER_JSON", power_json_path, 1);
    else unsetenv("PODIUM_POWER_JSON");
}

ssize_t vpod_ios_send_keys(const uint8_t *bytes, size_t len) {
    if (!bytes || len == 0) return 0;
    pthread_mutex_lock(&g_lock);
    int fd = g_key_fd;
    pthread_mutex_unlock(&g_lock);
    if (fd < 0) return -1;

    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, bytes + sent, len - sent);
        if (n > 0) {
            sent += (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else {
            return sent > 0 ? (ssize_t)sent : -1;
        }
    }
    return (ssize_t)sent;
}

#ifdef VPOD_IN_PROCESS
int vpod_ios_poll_frame(uint8_t *rgb565_out, size_t rgb565_cap,
                        uint16_t *out_w, uint16_t *out_h, uint32_t *out_seq,
                        vpod_ios_event_t *out_event) {
    int rc = 0;
    pthread_mutex_lock(&g_io);
    if (g_n_events) {
        if (out_event) *out_event = g_events[0];
        memmove(g_events, g_events + 1, (size_t)--g_n_events * sizeof g_events[0]);
        rc = 2;
    } else if (g_have_frame) {
        uint16_t w = read_le16(g_rx_buf + 4), h = read_le16(g_rx_buf + 6);
        size_t payload = (size_t)w * h * 2u;
        if (rgb565_out) memcpy(rgb565_out, g_rx_buf + VPOD_IOS_HEADER_BYTES, payload < rgb565_cap ? payload : rgb565_cap);
        if (out_w) *out_w = w;
        if (out_h) *out_h = h;
        if (out_seq) *out_seq = read_le32(g_rx_buf + 8);
        g_have_frame = 0;
        rc = 1;
    }
    pthread_mutex_unlock(&g_io);
    return rc;
}

ssize_t vpod_ios_read_pcm(uint8_t *pcm_out, size_t max_bytes) {
    if (!pcm_out || max_bytes == 0) return 0;
    pthread_mutex_lock(&g_io);
    size_t n = (max_bytes < g_pcm_len ? max_bytes : g_pcm_len) & ~(size_t)3;  /* whole stereo frames */
    size_t first = n < PCM_CAP - g_pcm_head ? n : PCM_CAP - g_pcm_head;
    memcpy(pcm_out, g_pcm + g_pcm_head, first);
    memcpy(pcm_out + first, g_pcm, n - first);
    g_pcm_head = (g_pcm_head + n) % PCM_CAP;
    g_pcm_len -= n;
    pthread_mutex_unlock(&g_io);
    return (ssize_t)n;
}
#else
static int open_fifo_if_needed(void) {
    if (g_frame_fd >= 0) return 1;
    if (!g_fifo_path) return 0;
    int fd = open(g_fifo_path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) == 0) {
        g_fifo_ino = st.st_ino;
    } else {
        g_fifo_ino = 0;
    }
    g_frame_fd = fd;
    return 1;
}

static void consume_rx(size_t count) {
    if (count >= g_rx_len) {
        g_rx_len = 0;
        return;
    }
    memmove(g_rx_buf, g_rx_buf + count, g_rx_len - count);
    g_rx_len -= count;
}

int vpod_ios_poll_frame(uint8_t *rgb565_out, size_t rgb565_cap,
                        uint16_t *out_w, uint16_t *out_h, uint32_t *out_seq,
                        vpod_ios_event_t *out_event) {
    int reopened = 0;
    for (;;) {
        if (open_fifo_if_needed()) {
            while (g_rx_len < RX_BUF_CAP) {
                ssize_t n = read(g_frame_fd, g_rx_buf + g_rx_len, RX_BUF_CAP - g_rx_len);
                if (n > 0) {
                    g_rx_len += (size_t)n;
                } else if (n == 0) {
                    struct stat st;
                    /* frameout.c unlinks and recreates frames.fifo on first writer open. */
                    if (!reopened && g_fifo_path && stat(g_fifo_path, &st) == 0 &&
                        st.st_ino != g_fifo_ino) {
                        close_fd(&g_frame_fd);
                        g_fifo_ino = 0;
                        g_rx_len = 0;
                        reopened = 1;
                        goto retry_open;
                    }
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else {
                    return -1;
                }
            }
        }
        break;
retry_open:
        continue;
    }

    while (g_rx_len >= VPOD_IOS_HEADER_BYTES) {
        uint32_t magic = read_le32(g_rx_buf);
        if (magic == VPOD_IOS_EVENT_MAGIC) {
            if (out_event) {
                out_event->kind = read_le16(g_rx_buf + 4);
                out_event->value = read_le32(g_rx_buf + 8);
            }
            consume_rx(VPOD_IOS_HEADER_BYTES);
            return 2;
        }
        if (magic == VPOD_IOS_FRAME_MAGIC) {
            uint16_t w = read_le16(g_rx_buf + 4);
            uint16_t h = read_le16(g_rx_buf + 6);
            uint32_t seq = read_le32(g_rx_buf + 8);
            size_t pixels = (size_t)w * (size_t)h;
            if (w == 0 || h == 0 || pixels > (size_t)VPOD_IOS_FRAME_WIDTH * (size_t)VPOD_IOS_FRAME_HEIGHT) {
                consume_rx(1);
                continue;
            }
            size_t payload = pixels * 2u;
            size_t total = VPOD_IOS_HEADER_BYTES + payload;
            if (g_rx_len < total) {
                return 0;
            }
            if (rgb565_out && rgb565_cap > 0) {
                size_t to_copy = payload < rgb565_cap ? payload : rgb565_cap;
                memcpy(rgb565_out, g_rx_buf + VPOD_IOS_HEADER_BYTES, to_copy);
            }
            if (out_w) *out_w = w;
            if (out_h) *out_h = h;
            if (out_seq) *out_seq = seq;
            consume_rx(total);
            return 1;
        }
        consume_rx(1);
    }
    return 0;
}

ssize_t vpod_ios_read_pcm(uint8_t *pcm_out, size_t max_bytes) {
    if (!pcm_out || max_bytes == 0) return 0;
    pthread_mutex_lock(&g_lock);
    int fd = g_pcm_fd;
    pthread_mutex_unlock(&g_lock);
    if (fd < 0) return -1;

    for (;;) {
        ssize_t n = read(fd, pcm_out, max_bytes);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1;
    }
}

#endif

int vpod_ios_stop(void) {
    pthread_mutex_lock(&g_lock);
    int started = g_thread_started;
    pthread_t th = g_thread;
    close_fd(&g_key_fd);
    pthread_mutex_unlock(&g_lock);

    if (started) {
        for (int ms = 0; vpod_ios_is_running(); ms += 10) {
            if (ms >= STOP_WAIT_MS) return -1;
            usleep(10000);
        }
        (void)pthread_join(th, NULL);
    }

    pthread_mutex_lock(&g_lock);
    g_thread_started = 0;
    g_running = 0;
    int rc = g_exit_code;
    cleanup_resources_locked();
    pthread_mutex_unlock(&g_lock);
    return rc;
}

/* ---------- folder drive ---------- */

#define PATH_CAP 1024

/* Joins dir and rel into out. Returns 0, or -1 when it does not fit. */
static int join(char *out, const char *dir, const char *rel) {
    return snprintf(out, PATH_CAP, "%s/%s", dir, rel) < PATH_CAP ? 0 : -1;
}

static int is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }
static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

/* mkdir -p. */
static int make_dirs(const char *path) {
    char buf[PATH_CAP];
    if (snprintf(buf, sizeof buf, "%s", path) >= PATH_CAP) return -1;
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        (void)mkdir(buf, 0755);
        *p = '/';
    }
    return mkdir(buf, 0755) == 0 || is_dir(buf) ? 0 : -1;
}

/* Copies src to dst through a temporary file, so a failed copy keeps the old dst. */
static int copy_file(const char *src, const char *dst) {
    char tmp[PATH_CAP + 16], buf[32768];
    size_t n;
    snprintf(tmp, sizeof tmp, "%s.vpod-new", dst);
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return -1; }
    int bad = 0;
    while (!bad && (n = fread(buf, 1, sizeof buf, in)) > 0) bad = fwrite(buf, 1, n, out) != n;
    bad |= ferror(in) != 0;
    fclose(in);
    bad |= fclose(out) != 0;
    if (bad || rename(tmp, dst) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* FNV-1a hash of a file's contents; 0 when it cannot be read. */
static uint64_t file_hash(const char *path) {
    unsigned char buf[32768];
    uint64_t h = 1469598103934665603ull;
    size_t n;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 1099511628211ull;
    fclose(f);
    return h;
}

static int has_suffix(const char *name, const char *suffix) {
    size_t n = strlen(name), m = strlen(suffix);
    return n > m && strcasecmp(name + n - m, suffix) == 0;
}

/* Copies the tree src into dst. Files already in dst stay. */
static int merge_tree(const char *src, const char *dst) {
    DIR *d = opendir(src);
    if (!d) return -1;
    int rc = make_dirs(dst);
    struct dirent *e;
    while (!rc && (e = readdir(d))) {
        char from[PATH_CAP], to[PATH_CAP];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (join(from, src, e->d_name) || join(to, dst, e->d_name)) { rc = -1; break; }
        if (lstat(from, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) rc = merge_tree(from, to);
        else if (S_ISREG(st.st_mode) && access(to, F_OK) != 0) rc = copy_file(from, to);
    }
    closedir(d);
    return rc;
}

/* Installs one bundled extension when it is missing or the bundle changed
 * since the last install, so a copy the owner replaced survives. */
static int seed_extension(const char *src, const char *drive, const char *name) {
    char rel[PATH_CAP], dst[PATH_CAP], mark[PATH_CAP];
    snprintf(rel, sizeof rel, "Reprise/Extensions.removed/%s", name);
    if (join(dst, drive, rel)) return -1;
    if (access(dst, F_OK) == 0) return 0;
    snprintf(rel, sizeof rel, "Reprise/Extensions/%s", name);
    if (join(dst, drive, rel)) return -1;
    snprintf(rel, sizeof rel, ".vpod/seeded/%s", name);
    if (join(mark, drive, rel)) return -1;

    unsigned long long want = file_hash(src), had = 0;
    FILE *f = fopen(mark, "r");
    if (f) { if (fscanf(f, "%llx", &had) != 1) had = 0; fclose(f); }
    if (is_file(dst) && had == want) return 0;
    if (copy_file(src, dst)) return -1;
    if (!(f = fopen(mark, "w"))) return -1;
    fprintf(f, "%llx\n", want);
    return fclose(f) ? -1 : 0;
}

/* The RepriseOS core loads extensions only when its body is also on the drive. */
static int prepare_reprise(const char *bundle, const char *drive) {
    static const char *const dirs[] = { "Reprise/Firmware", "Reprise/Extensions",
        "Reprise/Data/Extensions", "Reprise/Crashes", ".vpod/seeded" };
    char src[PATH_CAP], dst[PATH_CAP];
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (join(dst, drive, dirs[i]) || make_dirs(dst)) return -1;
    if (join(src, bundle, "reprise.bin") || join(dst, drive, "Reprise/Firmware/reprise.bin")) return -1;
    if (!is_file(src)) return -1;
    if ((!is_file(dst) || file_hash(src) != file_hash(dst)) && copy_file(src, dst)) return -1;

    char exts[PATH_CAP];
    if (join(exts, bundle, "extensions")) return -1;
    DIR *d = opendir(exts);
    if (!d) return 0;                       /* no extensions staged */
    int rc = 0;
    struct dirent *e;
    while (!rc && (e = readdir(d))) {
        if (e->d_name[0] == '.' || !has_suffix(e->d_name, ".rvx")) continue;
        rc = join(src, exts, e->d_name) || seed_extension(src, drive, e->d_name) ? -1 : 0;
    }
    closedir(d);
    return rc;
}

int vpod_ios_prepare_drive(const char *bundle_dir, const char *drive_dir, const char *body_name) {
    static const char *const dirs[] = { "iPod_Control/iTunes", "iPod_Control/Device",
        "iPod_Control/Music", "iPod_Control/Artwork", "Photos", "Playlists",
        "Calendars", "Contacts", "Notes", "Recordings" };
    char src[PATH_CAP], dst[PATH_CAP];
    if (!bundle_dir || !*bundle_dir || !drive_dir || !*drive_dir || !body_name || vpod_ios_is_running())
        return -1;
    const char *slash = strrchr(body_name, '/');
    if (slash) body_name = slash + 1;
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (join(dst, drive_dir, dirs[i]) || make_dirs(dst)) return -1;

    if (join(src, bundle_dir, "Preferences.seed") || join(dst, drive_dir, "iPod_Control/Device/Preferences"))
        return -1;
    if (is_file(src) && access(dst, F_OK) != 0 && copy_file(src, dst)) return -1;

    if (!strcmp(body_name, "reprise.bin")) return prepare_reprise(bundle_dir, drive_dir);
    if (!strcmp(body_name, "rockbox.bin")) {
        if (join(src, bundle_dir, ".rockbox") || join(dst, drive_dir, ".rockbox")) return -1;
        if (is_dir(src)) return merge_tree(src, dst);
    }
    return 0;
}

#ifdef VPOD_IN_PROCESS
/* Copies the audio files under src into music/Fnn. The suffix is lowered
 * because the guest never starts a track that ends in ".MP3". A file of the
 * same name and size is taken as already imported. Sets *skipped for audio
 * formats the library builder cannot index. */
static int import_tree(const char *src, const char *music, int *skipped) {
    DIR *d = opendir(src);
    if (!d) return -1;
    int rc = 0;
    struct dirent *e;
    while (!rc && (e = readdir(d))) {
        char from[PATH_CAP], dir[PATH_CAP], to[PATH_CAP], name[300], rel[8];
        struct stat st, old;
        if (e->d_name[0] == '.' || strlen(e->d_name) > 255) continue;
        if (join(from, src, e->d_name)) { rc = -1; break; }
        if (lstat(from, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { rc = import_tree(from, music, skipped); continue; }
        if (!S_ISREG(st.st_mode)) continue;
        if (has_suffix(e->d_name, ".aac") || has_suffix(e->d_name, ".aif") || has_suffix(e->d_name, ".aiff") ||
            has_suffix(e->d_name, ".flac") || has_suffix(e->d_name, ".ogg") || has_suffix(e->d_name, ".opus"))
            *skipped = 1;
        if (!(has_suffix(e->d_name, ".mp3") || has_suffix(e->d_name, ".m4a") ||
                                      has_suffix(e->d_name, ".m4b") || has_suffix(e->d_name, ".wav") ||
                                      has_suffix(e->d_name, ".m4v") || has_suffix(e->d_name, ".mp4")))
            continue;
        strcpy(name, e->d_name);
        unsigned h = 0;
        for (char *p = strrchr(name, '.'); *p; p++) *p = (char)tolower((unsigned char)*p);
        for (const char *p = name; *p; p++) h = h * 31u + (unsigned char)*p;
        snprintf(rel, sizeof rel, "F%02u", h % 50u);
        if (join(dir, music, rel) || make_dirs(dir) || join(to, dir, name)) { rc = -1; break; }
        for (int i = 1; !rc && stat(to, &old) == 0 && old.st_size != st.st_size; i++) {
            char alt[320];
            snprintf(alt, sizeof alt, "%d-%s", i, name);
            rc = join(to, dir, alt);
        }
        if (!rc && access(to, F_OK) != 0) rc = copy_file(from, to);
    }
    closedir(d);
    return rc;
}
#endif

int vpod_ios_import_tracks(const char *drive_dir, const char *src_dir) {
#ifdef VPOD_IN_PROCESS
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    char drive[PATH_MAX], src[PATH_MAX], music[PATH_CAP], state[PATH_CAP], manifest[PATH_CAP];
    if (!drive_dir || !src_dir || vpod_ios_is_running()) return -1;
    if (!realpath(drive_dir, drive) || !realpath(src_dir, src) || !is_dir(src)) return -1;
    if (join(music, drive, "iPod_Control/Music") || join(state, drive, ".vpod") ||
        join(manifest, state, "library-" HOST_GUID) || make_dirs(music) || make_dirs(state))
        return -1;
    size_t n = strlen(music);
    int inside = !strncmp(src, music, n) && (src[n] == '\0' || src[n] == '/');
    if (!strcmp(src, drive)) return -1;     /* would copy the drive into itself */

    char *argv[] = { "podium-library", "--force", "--guid", HOST_GUID, drive, manifest, music, NULL };
    pthread_mutex_lock(&lock);
    int skipped = 0;
    int rc = inside ? 0 : import_tree(src, music, &skipped);
    if (!rc && vpod_library_run(7, argv) != 0) rc = -1;
    if (skipped) rc = -1;                   /* the caller deletes src_dir's files on success */
    pthread_mutex_unlock(&lock);
    return rc;
#else
    (void)drive_dir; (void)src_dir;
    return -1;
#endif
}

/* ---- Calendars (.ics) bridge ---- */

static char vpod_calendar_err[256] = "";

static void calendar_set_error(const char *msg) {
    snprintf(vpod_calendar_err, sizeof vpod_calendar_err, "%s", msg ? msg : "");
}

const char *vpod_ios_calendar_error(void) {
    return vpod_calendar_err;
}

void *vpod_ios_ics_begin(void) {
    calendar_set_error("");
    vpod_ics_t *b = vpod_ics_new();
    if (!b) calendar_set_error("Not enough memory for the calendar.");
    return (void *)b;
}

int vpod_ios_ics_add(void *builder, const char *uid, const char *summary,
                     const char *location, const char *description,
                     long long start, long long end, int all_day) {
    if (!builder) return -1;
    int rc = vpod_ics_add_event((vpod_ics_t *)builder, uid, summary, location, description,
                                (time_t)start, (time_t)end, all_day);
    if (rc != 0) calendar_set_error("Could not prepare the calendar.");
    return rc;
}

int vpod_ios_ics_save(void *builder, const char *drive_dir, const char *name) {
    if (!builder) return -1;
    char err[256] = "";
    int rc = vpod_ics_save((vpod_ics_t *)builder, drive_dir, name, err, sizeof err);
    calendar_set_error(rc == 0 ? "" : err);
    return rc;
}

void vpod_ios_ics_free(void *builder) {
    vpod_ics_free((vpod_ics_t *)builder);
}

int vpod_ios_calendar_import(const char *drive_dir, const char *source_path,
                             char *saved_name, size_t saved_cap) {
    char err[256] = "";
    int rc = vpod_calendar_import_file(drive_dir, source_path, saved_name, saved_cap,
                                       err, sizeof err);
    calendar_set_error(rc == 0 ? "" : err);
    return rc;
}
