/* podium-iap: the accessory serial bridge for vPod guests.
 *
 * The player's 30-pin connector carries a UART that dock accessories use for
 * their control protocol (the iPod accessory protocol, iAP): the accessory and
 * the player exchange short framed messages, and the dock also charges and
 * takes analog line-out from the same connector. An iPod in a dock is a USB
 * device, but the accessory conversation itself is serial.
 *
 * The Y2 has no 30-pin connector and its one USB port is device-only, so an
 * accessory cannot be plugged in directly. What this program does instead:
 * it gives the guest's UART model (firmware/runner/dev_soc.c) a character
 * device to talk to, and relays those bytes to whoever plays the accessory.
 * On the accessory side that is an adapted cable: a USB-serial adapter wired
 * to the dock's serial pins, driven by a small bridge on a computer, or with
 * --device a UART wired to the connector directly. The Y2 publishes the relay
 * endpoint; the guest still owns the USB port 1:1 in the iAP dock mode, so a
 * real dock's USB side and serial side can both be served. docs/USB-ACCESS.md
 * has the wiring and the limits.
 *
 * Frame format (the accessory protocol's, restated as a format):
 *   0xFF 0x55  len  body[len]  checksum
 *   body[0] is the message mode, the command follows, then its parameters.
 *   checksum = (0x100 - sum of bytes 2 .. 2+len) & 0xFF
 *   the whole frame is len + 4 bytes.
 * This program does not act on frames: it relays them and counts them, so a
 * guest and an accessory see each other's bytes unchanged. That is the honest
 * limit of what can be done without the dock: the protocol's commands and
 * device semantics belong to the accessory, not to the layer.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define IAP_SYNC0     0xFF
#define IAP_SYNC1     0x55
#define IAP_MAX_BODY  251        /* the length byte leaves room for mode+cmd */
#define UART_PATH     "/run/podium/uart-path"
#define STATS_PATH    "/run/podium/iap-stats"
#define LISTEN_PORT   7421

static int g_verbose;
static volatile sig_atomic_t g_stop;

/* diagnostics: one line on stderr, which the runtime collects in its log */
static void logf_(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static void on_signal(int s) {
    (void)s;
    g_stop = 1;
}

/* ---------- the framer: validate and count, never modify ---------- */

struct framer {
    const char *name;                   /* "guest" or "accessory", for the log */
    uint8_t buf[IAP_MAX_BODY + 8];
    size_t n;
    unsigned frames, bad;
};

/* Bytes in the frame whose header is at p, or 0 when its length byte cannot
 * be a frame length. */
static size_t frame_total(const uint8_t *p) {
    if (p[2] < 2 || p[2] > IAP_MAX_BODY) return 0;
    return (size_t)p[2] + 4;
}

/* The checksum covers the length byte and the whole body. */
static int frame_ok(const uint8_t *p, size_t total) {
    unsigned sum = 0;
    for (size_t i = 2; i + 1 < total; i++) sum += p[i];
    return ((0x100 - sum) & 0xFF) == p[total - 1];
}

/* Take as many complete frames as the buffer holds. Anything that is not a
 * frame loses one byte and the search restarts at the next sync pair, so one
 * bad message cannot swallow the ones behind it. */
static void framer_step(struct framer *f) {
    while (f->n) {
        size_t total;

        if (f->buf[0] != IAP_SYNC0) { f->n--; memmove(f->buf, f->buf + 1, f->n); continue; }
        if (f->n < 2) return;
        if (f->buf[1] != IAP_SYNC1) { f->n--; memmove(f->buf, f->buf + 1, f->n); continue; }
        if (f->n < 3) return;
        total = frame_total(f->buf);
        if (!total) {
            f->bad++;
            if (g_verbose) logf_("iap: %s: impossible length 0x%02x", f->name, f->buf[2]);
            f->n--; memmove(f->buf, f->buf + 1, f->n);
            continue;
        }
        if (f->n < total) return;       /* the rest is in the next read */
        if (frame_ok(f->buf, total)) {
            f->frames++;
            if (g_verbose)
                logf_("iap: %s: frame mode=0x%02x cmd=0x%02x len=%u", f->name,
                      f->buf[3], f->buf[4], f->buf[2]);
        } else {
            f->bad++;
            if (g_verbose) logf_("iap: %s: bad checksum", f->name);
        }
        f->n -= total;
        memmove(f->buf, f->buf + total, f->n);
    }
}

/* Feed received bytes through the framer; chunk boundaries do not matter. */
static void framer_feed(struct framer *f, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (f->n == sizeof f->buf) {    /* cannot happen with framer_step, but never overflow */
            f->bad++;
            f->n = 0;
        }
        f->buf[f->n++] = data[i];
        framer_step(f);
    }
}

/* ---------- the PTY the guest's UART model opens ---------- */

/* Create a raw PTY. Returns the master descriptor and its slave path. */
static int uart_pty(char *slave, size_t size) {
    int fd = posix_openpt(O_RDWR | O_NOCTTY);
    struct termios tio;

    if (fd < 0 || grantpt(fd) != 0 || unlockpt(fd) != 0) {
        if (fd >= 0) close(fd);
        return -1;
    }
    const char *name = ptsname(fd);
    if (!name) { close(fd); return -1; }
    snprintf(slave, size, "%s", name);
    if (tcgetattr(fd, &tio) == 0) {         /* the bytes are another protocol's, not a session */
        cfmakeraw(&tio);
        tio.c_cflag |= CLOCAL | CREAD;
        tcsetattr(fd, TCSANOW, &tio);
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

/* Publish the guest's UART path atomically: the runner never opens a
 * half-written file. */
static int publish_path(const char *path, const char *slave) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "we");
    if (!f) return -1;
    fprintf(f, "%s\n", slave);
    if (fclose(f) != 0) return -1;
    return rename(tmp, path);
}

/* The accessory-side endpoint: a listening socket on loopback, or a character
 * device with --device. */
static int listen_on(int port, int *bound) {
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;

    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(fd, 1) != 0) {
        close(fd);
        return -1;
    }
    if (getsockname(fd, (struct sockaddr *)&sa, &sl) == 0) *bound = ntohs(sa.sin_port);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

/* Write all of buf, waiting briefly for a full socket. A stalled accessory
 * bridge drops the buffer instead of wedging the guest. */
static void write_all(int fd, const uint8_t *buf, size_t len) {
    while (len) {
        ssize_t n = write(fd, buf, len);
        if (n > 0) { buf += n; len -= (size_t)n; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            struct pollfd p = { .fd = fd, .events = POLLOUT };
            if (poll(&p, 1, 100) <= 0) return;
            continue;
        }
        return;
    }
}

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

/* Relay the guest's UART to the accessory side until a signal stops the
 * bridge. ready_path receives the bound port when one was asked for (port 0). */
static void relay(int uart, int acc_dev, int listen_fd, int port, const char *ready_path) {
    struct framer guest = { .name = "guest" }, acc = { .name = "accessory" };
    uint8_t buf[4096];
    int client = -1;
    long long uart_retry_at = 0, acc_retry_at = 0;

    if (ready_path && ready_path[0]) {
        FILE *f = fopen(ready_path, "we");
        if (f) { fprintf(f, "%d\n", port); fclose(f); }
    }
    while (!g_stop) {
        struct pollfd pfd[3];
        int n = 0, uart_i = -1, acc_i = -1, lsn_i = -1;
        long long now = now_ms();
        int timeout = 500;

        if (uart_retry_at > now) {
            int rem = (int)(uart_retry_at - now);
            if (rem < timeout) timeout = rem;
        } else {
            pfd[n].fd = uart; pfd[n].events = POLLIN; uart_i = n++;
        }
        if (acc_dev >= 0) {
            if (acc_retry_at > now) {
                int rem = (int)(acc_retry_at - now);
                if (rem < timeout) timeout = rem;
            } else {
                pfd[n].fd = acc_dev; pfd[n].events = POLLIN; acc_i = n++;
            }
        } else if (client >= 0) {
            pfd[n].fd = client; pfd[n].events = POLLIN; acc_i = n++;
        } else {
            pfd[n].fd = listen_fd; pfd[n].events = POLLIN; lsn_i = n++;
        }
        if (poll(pfd, (nfds_t)n, timeout) <= 0) continue;

        if (lsn_i >= 0 && (pfd[lsn_i].revents & POLLIN)) {
            client = accept(listen_fd, NULL, NULL);
            if (client >= 0) {
                fcntl(client, F_SETFL, fcntl(client, F_GETFL) | O_NONBLOCK);
                logf_("iap: an accessory bridge connected");
            }
            continue;
        }
        if (uart_i >= 0) {
            if (pfd[uart_i].revents & POLLIN) {
                ssize_t got = read(uart, buf, sizeof buf);
                if (got > 0) {
                    framer_feed(&guest, buf, (size_t)got);
                    if (acc_dev >= 0) write_all(acc_dev, buf, (size_t)got);
                    else if (client >= 0) write_all(client, buf, (size_t)got);
                } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                    /* Linux reports EIO when no slave holds the PTY open; back off
                     * instead of spinning at 100 % until the guest reopens it. */
                    uart_retry_at = now_ms() + 50;
                }
            } else if (pfd[uart_i].revents & (POLLHUP | POLLERR | POLLNVAL)) {
                uart_retry_at = now_ms() + 50;
            }
        }
        if (acc_i >= 0) {
            if (pfd[acc_i].revents & POLLIN) {
                ssize_t got = read(acc_dev >= 0 ? acc_dev : client, buf, sizeof buf);
                if (got > 0) {
                    framer_feed(&acc, buf, (size_t)got);
                    write_all(uart, buf, (size_t)got);
                } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                    if (acc_dev < 0) {
                        logf_("iap: the accessory bridge disconnected");
                        close(client);
                        client = -1;
                    } else {
                        /* A character device at EOF (or unplugged) stays readable
                         * forever: back off so this loop does not spin at 100 %. */
                        acc_retry_at = now_ms() + 200;
                    }
                }
            } else if (pfd[acc_i].revents & (POLLHUP | POLLERR | POLLNVAL)) {
                if (acc_dev < 0) {
                    logf_("iap: the accessory bridge disconnected");
                    close(client);
                    client = -1;
                } else {
                    acc_retry_at = now_ms() + 200;
                }
            }
        }
    }
    if (g_verbose)
        logf_("iap: guest frames %u bad %u; accessory frames %u bad %u",
              guest.frames, guest.bad, acc.frames, acc.bad);
    mkdir("/run/podium", 0755);
    const char *stats = getenv("PODIUM_IAP_STATS");
    FILE *st = fopen(stats && *stats ? stats : STATS_PATH, "we");
    if (st) {
        fprintf(st, "guest %u %u\naccessory %u %u\n", guest.frames, guest.bad,
                acc.frames, acc.bad);
        fclose(st);
    }
    if (client >= 0) close(client);
}

/* ---------- self test ---------- */

/* Build one frame of the format above into p. */
static void put_frame(uint8_t *p, uint8_t mode, uint8_t cmd, const uint8_t *params, int n) {
    size_t total;
    unsigned sum = 0;

    p[0] = IAP_SYNC0; p[1] = IAP_SYNC1;
    p[2] = (uint8_t)(2 + n);
    p[3] = mode; p[4] = cmd;
    memcpy(p + 5, params, (size_t)n);
    total = (size_t)p[2] + 4;
    for (size_t i = 2; i + 1 < total; i++) sum += p[i];
    p[total - 1] = (uint8_t)((0x100 - sum) & 0xFF);
}

static int expect(const char *what, struct framer *f, unsigned frames, unsigned bad) {
    if (f->frames == frames && f->bad == bad) return 0;
    logf_("selftest: %s: frames %u bad %u, want %u/%u", what, f->frames, f->bad, frames, bad);
    return 1;
}

static int selftest(void) {
    uint8_t ok[300], bad[300];
    uint8_t params[4] = { 0x01, 0x02, 0x03, 0x04 };
    struct framer f = { .name = "test" };
    int fails = 0;

    put_frame(ok, 0x00, 0x01, params, 3);
    size_t total = (size_t)ok[2] + 4;
    if (total != 9 || ok[2] != 5) { logf_("selftest: frame is %zu bytes", total); fails++; }
    f.frames = f.bad = 0; framer_feed(&f, ok, total);
    fails += expect("whole frame", &f, 1, 0);
    f.frames = f.bad = 0;                       /* one byte per read */
    for (size_t i = 0; i < total; i++) framer_feed(&f, ok + i, 1);
    fails += expect("split frame", &f, 1, 0);
    f.frames = f.bad = 0;                       /* leading garbage, then the frame */
    framer_feed(&f, (const uint8_t *)"\x00\x11\xff\x22", 4);
    framer_feed(&f, ok, total);
    fails += expect("leading garbage", &f, 1, 0);
    memcpy(bad, ok, total);                     /* one wrong checksum byte */
    bad[total - 1] ^= 0x40;
    f.frames = f.bad = 0;
    framer_feed(&f, bad, total);
    framer_feed(&f, ok, total);
    fails += expect("bad checksum then a good frame", &f, 1, 1);
    memcpy(bad, ok, total);                     /* an impossible length byte */
    bad[2] = 0xFF;
    f.frames = f.bad = 0;
    framer_feed(&f, bad, total);
    framer_feed(&f, ok, total);
    fails += expect("bad length then a good frame", &f, 1, 1);
    f.frames = f.bad = 0;                       /* two frames back to back */
    uint8_t two[600];
    memcpy(two, ok, total);
    put_frame(two + total, 0x04, 0x02, params, 0);
    framer_feed(&f, two, total + (size_t)two[total + 2] + 4);
    fails += expect("two frames", &f, 2, 0);

    if (fails) { logf_("podium-iap: selftest failed (%d)", fails); return 1; }
    printf("podium-iap: selftest ok\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *device = NULL, *path = getenv("PODIUM_UART_PATH"), *ready_path = NULL;
    int port = LISTEN_PORT, uart, listen_fd = -1, acc_dev = -1, bound = port;
    char slave[128] = "";

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--device") && i + 1 < argc) device = argv[++i];
        else if (!strcmp(argv[i], "--listen") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--path") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--ready") && i + 1 < argc) ready_path = argv[++i];
        else if (!strcmp(argv[i], "--verbose")) g_verbose = 1;
        else if (!strcmp(argv[i], "--selftest")) return selftest();
        else {
            fprintf(stderr, "usage: podium-iap [--device PATH] [--listen PORT] [--path PATH] "
                            "[--ready FILE] [--verbose] [--selftest]\n");
            return 2;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    uart = uart_pty(slave, sizeof slave);
    if (uart < 0) { logf_("podium-iap: cannot create the UART link: %s", strerror(errno)); return 1; }
    if (!path) path = UART_PATH;
    mkdir("/run/podium", 0755);
    int published = (publish_path(path, slave) == 0);
    if (!published)
        logf_("podium-iap: cannot publish %s: %s", path, strerror(errno));
    else
        logf_("iap: the guest's UART is %s", slave);

    if (device) {
        acc_dev = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (acc_dev < 0) {
            logf_("podium-iap: cannot open the accessory device %s: %s", device, strerror(errno));
            if (published) unlink(path);
            close(uart);
            return 1;
        }
        logf_("iap: the accessory side is %s", device);
    } else {
        listen_fd = listen_on(port, &bound);
        if (listen_fd < 0) {
            logf_("podium-iap: cannot listen on 127.0.0.1:%d: %s", port, strerror(errno));
            if (published) unlink(path);
            close(uart);
            return 1;
        }
        logf_("iap: an adapted cable can connect to 127.0.0.1:%d", bound);
    }
    relay(uart, acc_dev, listen_fd, bound, ready_path);
    if (published) unlink(path);
    if (listen_fd >= 0) close(listen_fd);
    if (acc_dev >= 0) close(acc_dev);
    close(uart);
    return 0;
}
