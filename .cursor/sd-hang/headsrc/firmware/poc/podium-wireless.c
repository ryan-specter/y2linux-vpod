/*
 * podium-wireless — send the player's audio to a Wi-Fi receiver.
 *
 * The player has no AirPlay, DLNA or Cast sender in its own software. This
 * daemon is the Linux-side bridge: a preloaded tap copies the PCM that Reborn
 * or the guest's aplay writes to libasound, and the daemon carries that PCM to
 * a receiver. The guest and Reborn are never modified and keep their own UI;
 * the daemon is independent of which one is playing.
 *
 * Protocols:
 *   - AirPlay 1 / RAOP: unencrypted 16-bit PCM over RTP (L16). This is the
 *     mode AirPort Express and Shairport-compatible receivers advertise with
 *     cn=0 and et=0. Receivers that only accept ALAC or an encrypted stream
 *     are rejected with a clear reason instead of being guessed at.
 *   - DLNA/UPnP AV: SSDP discovery, a live WAV stream over HTTP and the
 *     AVTransport SetAVTransportURI/Play/Stop actions.
 *   - Google Cast: mDNS discovery, CastV2 over TLS, the default media
 *     receiver, and the same live WAV URL. The path is tested end to end
 *     against the host test receiver, whose final audio measurement is
 *     `RECEIVER_CAST_AUDIO_OK`.
 *
 * Commands:
 *   podium-wireless --discover [--timeout MS]
 *   podium-wireless --send ID [--test-tone] [--renderer URL] [--raop HOST:PORT]
 *   podium-wireless --stop
 *
 * State for the menu is /data/podium/config/<fork>/wireless/{devices.tsv,state}
 * (see podium-config.h); the tap socket is /run/podium/wireless.sock.
 *
 * Build (device): see firmware/poc/README.md. The daemon links libssl and
 * libcrypto for Cast's TLS; the rest is libc and pthreads.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <math.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "podium-config.h"

#define WIRELESS_DIR_DEFAULT "/data/podium/wireless"
#define PID_FILE      "/run/podium/wireless.pid"
#define TAP_SOCKET    "/run/podium/wireless.sock"
static char g_wireless_dir[256] = WIRELESS_DIR_DEFAULT;
static char g_devices_tsv[320] = WIRELESS_DIR_DEFAULT "/devices.tsv";
static char g_state_file[320] = WIRELESS_DIR_DEFAULT "/state";

#define TAP_MAGIC     0x31545057u       /* "WPT1" */
#define MAX_DEVICES   32
#define MAX_RECORDS   256
#define RING_BYTES    (44100 * 2 * 2 * 2) /* two seconds of S16 stereo */
#define TAP_FRAMES    352               /* AirPlay frame size at 44.1 kHz */

/* One discovered receiver. `path` is a DLNA control URL; `meta` holds the
 * RAOP/Cast TXT record as key=value pairs separated by ';'. */
struct dev {
    char id[128];
    char proto[12];                     /* airplay, dlna, cast */
    char name[128];
    char host[64];
    int port;
    char path[512];
    char meta[768];
};

/* A DNS resource record. Names are stored uncompressed. `src` is the packet's
 * source address, used when a receiver omits its A record. */
struct rr {
    char name[256];
    char target[256];
    char txt[768];
    char src[16];
    int type;
    int port;
    uint32_t ip;
};

struct url {
    char host[128];
    char path[768];
    int port;
};

struct tap_header {
    uint32_t magic;
    uint16_t rate;
    uint8_t channels;
    uint8_t format;
    uint32_t frames;
};

/* ---- process state ---------------------------------------------------- */

static volatile sig_atomic_t g_stop;
/* Set by the HTTP server when a receiver stops pulling the live WAV. The
 * sender turns this into a terminal error instead of leaving `sending` in
 * the menu while no audio can arrive. g_stop means our own stop, not loss. */
static volatile sig_atomic_t g_http_stream_lost;
static char g_state_reason[256];
static pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_ring_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ring_cond = PTHREAD_COND_INITIALIZER;
static uint8_t g_ring[RING_BYTES];
static size_t g_ring_head, g_ring_tail, g_ring_used;
static int g_http_fd = -1;
static int g_http_port;
static pthread_t g_http_thread;
static int g_http_running;
static char g_peer[64];                 /* receiver used to choose the local IP */

/* ---- small utilities -------------------------------------------------- */

/* Milliseconds on the monotonic clock; wall-clock changes do not affect
 * pacing or timeouts. */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Append one line to stderr. The menu starts the daemon with stderr redirected
 * to the active fork's wireless/log, so no separate log file is needed here. */
static void logmsg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* Resolve the per-fork wireless directory once. The menu starts the daemon
 * with PODIUM_WIRELESS_DIR set; a manual start derives it from the active
 * mode through podium-config.h. */
static void paths_init(void)
{
    const char *dir = getenv("PODIUM_WIRELESS_DIR");

    if (!dir || !*dir)
        dir = WIRELESS_DIR_DEFAULT;
    snprintf(g_wireless_dir, sizeof(g_wireless_dir), "%s", dir);
    snprintf(g_devices_tsv, sizeof(g_devices_tsv), "%s/devices.tsv", dir);
    snprintf(g_state_file, sizeof(g_state_file), "%s/state", dir);
}

/* Create every missing directory in path, mode 0755. Existing components are
 * left alone. Returns 0 on success. */
static int mkdir_p(const char *path)
{
    char tmp[512];
    size_t n = strlen(path);
    if (n >= sizeof(tmp))
        return -1;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = 0;
        if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
            return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
        return -1;
    return 0;
}

/* Replace tabs and newlines in a display string. The TSV and the state file
 * are line-oriented; a receiver name must not be able to add fields. */
static void sanitize(char *s)
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
}

/* Write a whole file through a temporary name in the same directory. A reader
 * never sees a half-written state or device list. */
static int write_atomic(const char *path, const char *data, size_t len)
{
    char tmp[600];
    int fd;
    size_t off = 0;

    if (snprintf(tmp, sizeof(tmp), "%s.new", path) >= (int)sizeof(tmp))
        return -1;
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            unlink(tmp);
            return -1;
        }
        off += (size_t)n;
    }
    close(fd);
    if (rename(tmp, path) < 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* Publish the menu-visible state. `sending` is written only after the receiver
 * accepted the stream; `connecting` is written before the first handshake. */
static void state_write(const char *fmt, ...)
{
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    /* Tabs are field separators in the state file; callers sanitize names
     * and reasons before formatting, so the body's tabs must survive. */
    pthread_mutex_lock(&g_state_lock);
    snprintf(g_state_reason, sizeof(g_state_reason), "%s", body);
    write_atomic(g_state_file, body, strlen(body));
    pthread_mutex_unlock(&g_state_lock);
}

/* Record a terminal error, wake the main loop and leave the reason for the
 * menu. The daemon exits after the sender thread returns. */
static void state_error(const char *fmt, ...)
{
    char why[256], body[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    sanitize(why);
    snprintf(body, sizeof(body), "error\t%s", why);
    state_write("%s", body);
    logmsg("wireless: %s", why);
    g_stop = 1;
    pthread_mutex_lock(&g_ring_lock);
    pthread_cond_broadcast(&g_ring_cond);
    pthread_mutex_unlock(&g_ring_lock);
}

/* Encode bytes as base64. Used by the Apple-Challenge header. */
static void base64_encode(const uint8_t *in, size_t n, char *out, size_t outsz)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        if (o + 4 >= outsz) break;
        out[o++] = a[(v >> 18) & 63];
        out[o++] = a[(v >> 12) & 63];
        out[o++] = i + 1 < n ? a[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? a[v & 63] : '=';
    }
    if (outsz) out[o < outsz ? o : outsz - 1] = 0;
}

/* Fill buf from /dev/urandom; the return value is 0 only when it is safe to
 * use the bytes (the CPU RNG is not assumed). */
static int random_bytes(uint8_t *buf, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    size_t off = 0;
    if (fd < 0)
        return -1;
    while (off < n) {
        ssize_t r = read(fd, buf + off, n - off);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (r == 0) break;
        off += (size_t)r;
    }
    close(fd);
    return off == n ? 0 : -1;
}

/* The IPv4 address the host uses to reach peer. Connecting a UDP socket does
 * not send a packet; it only asks the routing table. */
static int local_ip_for(const char *peer, char *out, size_t outsz)
{
    struct addrinfo hints, *res = NULL;
    int fd = -1, rc = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(peer, "9", &hints, &res) != 0 || !res)
        goto done;
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        goto done;
    if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
        struct sockaddr_in local;
        socklen_t len = sizeof(local);
        if (getsockname(fd, (struct sockaddr *)&local, &len) == 0 &&
            inet_ntop(AF_INET, &local.sin_addr, out, outsz)) {
            rc = 0;
        }
    }
done:
    if (fd >= 0) close(fd);
    if (res) freeaddrinfo(res);
    if (rc < 0 && outsz) snprintf(out, outsz, "127.0.0.1");
    return rc;
}

/* Resolve peer to one IPv4 address. Used for RTP and Cast sockets. */
static int resolve_ipv4(const char *peer, struct in_addr *out)
{
    struct addrinfo hints, *res = NULL;
    int rc = -1;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(peer, NULL, &hints, &res) == 0 && res) {
        *out = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
        rc = 0;
    }
    if (res) freeaddrinfo(res);
    return rc;
}

/* ---- PCM ring --------------------------------------------------------- */

/* Append PCM to the ring. If the sender falls behind, old audio is dropped
 * rather than delaying live sound; the receiver may hear a short gap, which is
 * preferable to seconds of latency. */
static void ring_write(const void *data, size_t n)
{
    const uint8_t *p = data;
    pthread_mutex_lock(&g_ring_lock);
    if (n > RING_BYTES) {
        p += n - RING_BYTES;
        n = RING_BYTES;
    }
    if (n > RING_BYTES - g_ring_used) {
        size_t drop = n - (RING_BYTES - g_ring_used);
        g_ring_tail = (g_ring_tail + drop) % RING_BYTES;
        g_ring_used -= drop;
    }
    for (size_t i = 0; i < n; i++) {
        g_ring[g_ring_head] = p[i];
        g_ring_head = (g_ring_head + 1) % RING_BYTES;
    }
    g_ring_used += n;
    pthread_cond_broadcast(&g_ring_cond);
    pthread_mutex_unlock(&g_ring_lock);
}

/* Read exactly n bytes, waiting up to timeout_ms. On a timeout, silence is
 * returned so AirPlay and DLNA keep their clocks and connections alive while
 * the player is paused. Returns the number of real bytes copied. */
static size_t ring_read(uint8_t *out, size_t n, int timeout_ms)
{
    struct timespec ts;
    size_t real = 0;

    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }

    pthread_mutex_lock(&g_ring_lock);
    while (g_ring_used < n && !g_stop) {
        if (pthread_cond_timedwait(&g_ring_cond, &g_ring_lock, &ts) == ETIMEDOUT)
            break;
    }
    real = g_ring_used < n ? g_ring_used : n;
    for (size_t i = 0; i < real; i++) {
        out[i] = g_ring[g_ring_tail];
        g_ring_tail = (g_ring_tail + 1) % RING_BYTES;
    }
    g_ring_used -= real;
    pthread_mutex_unlock(&g_ring_lock);
    if (real < n)
        memset(out + real, 0, n - real);
    return real;
}

/* ---- URLs and HTTP ---------------------------------------------------- */

/* Parse http://host[:port][/path]. Only plain HTTP is needed for UPnP
 * descriptions and control; Cast uses TLS on a raw socket. */
static int url_parse(const char *s, struct url *u)
{
    const char *p, *end;
    size_t n;

    memset(u, 0, sizeof(*u));
    if (strncasecmp(s, "http://", 7) != 0)
        return -1;
    p = s + 7;
    end = strchr(p, '/');
    if (!end)
        end = p + strlen(p);
    const char *colon = memchr(p, ':', (size_t)(end - p));
    n = (size_t)((colon ? colon : end) - p);
    if (!n || n >= sizeof(u->host))
        return -1;
    memcpy(u->host, p, n);
    u->host[n] = 0;
    u->port = 80;
    if (colon)
        u->port = atoi(colon + 1);
    if (u->port <= 0 || u->port > 65535)
        return -1;
    snprintf(u->path, sizeof(u->path), "%s", *end ? end : "/");
    return 0;
}

/* Resolve a possibly relative URL against a base. A leading slash replaces the
 * path; a scheme is used as-is; anything else is relative to the base's last
 * slash. */
static int resolve_url(const char *base, const char *rel, char *out, size_t outsz)
{
    struct url b;
    if (strncasecmp(rel, "http://", 7) == 0) {
        snprintf(out, outsz, "%s", rel);
        return 0;
    }
    if (url_parse(base, &b) < 0)
        return -1;
    if (rel[0] == '/')
        snprintf(out, outsz, "http://%s:%d%s", b.host, b.port, rel);
    else {
        char dir[768];
        snprintf(dir, sizeof(dir), "%s", b.path);
        char *slash = strrchr(dir, '/');
        if (slash) slash[1] = 0; else snprintf(dir, sizeof(dir), "/");
        snprintf(out, outsz, "http://%s:%d%s%s", b.host, b.port, dir, rel);
    }
    return 0;
}

/* Connect to host:port with a bounded wait. Returns a blocking fd or -1. */
static int connect_tcp(const char *host, int port, int timeout_ms)
{
    struct addrinfo hints, *res = NULL, *it;
    char service[16];
    int fd = -1;

    snprintf(service, sizeof(service), "%d", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, service, &hints, &res) != 0)
        return -1;
    for (it = res; it; it = it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype | SOCK_CLOEXEC, 0);
        if (fd < 0)
            continue;
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int rc = connect(fd, it->ai_addr, it->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            struct pollfd pfd = { .fd = fd, .events = POLLOUT };
            rc = poll(&pfd, 1, timeout_ms);
            if (rc > 0) {
                int err = 0;
                socklen_t el = sizeof(err);
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
                if (err) rc = -1;
            } else {
                rc = -1;
            }
        }
        if (rc >= 0) {
            fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
            break;
        }
        close(fd);
        fd = -1;
    }
    if (res) freeaddrinfo(res);
    return fd;
}

/* Write all bytes, retrying on EINTR. Returns 0 on success. */
static int send_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, p + off, n - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

/* Read until the peer closes or the buffer fills. The request always asks for
 * Connection: close, so this terminates on UPnP and Cast helper servers. */
static int read_until_close(int fd, char *buf, size_t size)
{
    size_t off = 0;
    while (off + 1 < size) {
        ssize_t n = read(fd, buf + off, size - off - 1);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        off += (size_t)n;
    }
    buf[off] = 0;
    return (int)off;
}

/* POST or GET an HTTP URL. `soap_action`, when set, is sent as SOAPACTION
 * (including its quotes). Returns the HTTP status code, or -1 on transport
 * failure. `resp` holds headers and body. */
static int http_request(const char *method, const char *url, const char *soap_action,
                        const char *content_type, const char *body,
                        char *resp, size_t respsz)
{
    struct url u;
    char req[4096];
    int fd, status = -1, n;
    size_t blen = body ? strlen(body) : 0;

    if (url_parse(url, &u) < 0)
        return -1;
    fd = connect_tcp(u.host, u.port, 4000);
    if (fd < 0)
        return -1;
    struct timeval tv = { .tv_sec = 4, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    n = snprintf(req, sizeof(req),
                 "%s %s HTTP/1.1\r\n"
                 "Host: %s:%d\r\n"
                 "User-Agent: Podium/1.0 UPnP/1.1\r\n"
                 "Connection: close\r\n"
                 "%s%s%s"
                 "%s%s%s"
                 "Content-Length: %zu\r\n\r\n",
                 method, u.path, u.host, u.port,
                 soap_action ? "SOAPACTION: \"" : "",
                 soap_action ? soap_action : "",
                 soap_action ? "\"\r\n" : "",
                 content_type ? "Content-Type: " : "",
                 content_type ? content_type : "",
                 content_type ? "\r\n" : "",
                 blen);
    if (n < 0 || (size_t)n >= sizeof(req)) {
        close(fd);
        return -1;
    }
    if (send_all(fd, req, (size_t)n) < 0 ||
        (blen && send_all(fd, body, blen) < 0)) {
        close(fd);
        return -1;
    }
    read_until_close(fd, resp, respsz);
    close(fd);
    if (sscanf(resp, "HTTP/%*d.%*d %d", &status) != 1)
        status = -1;
    return status;
}

/* The body after the first blank line of an HTTP response. */
static char *http_body(char *resp)
{
    char *p = strstr(resp, "\r\n\r\n");
    return p ? p + 4 : resp;
}

/* Extract the text of the first <tag>...</tag>. Returns 0 when found. The
 * EVE/UPnP descriptions are small and do not use the tag in text content. */
static int xml_tag(const char *xml, const char *tag, char *out, size_t outsz)
{
    char open[64], close[64];
    const char *a, *b;
    size_t n;
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    a = strstr(xml, open);
    if (!a) return -1;
    a += strlen(open);
    b = strstr(a, close);
    if (!b) return -1;
    n = (size_t)(b - a);
    if (n >= outsz) n = outsz - 1;
    memcpy(out, a, n);
    out[n] = 0;
    /* trim */
    while (*out == ' ' || *out == '\r' || *out == '\n' || *out == '\t')
        memmove(out, out + 1, strlen(out));
    n = strlen(out);
    while (n && (out[n-1] == ' ' || out[n-1] == '\r' || out[n-1] == '\n' || out[n-1] == '\t'))
        out[--n] = 0;
    return 0;
}

/* Escape text for XML content. The DIDL metadata contains URLs and titles. */
static void xml_escape(const char *in, char *out, size_t outsz)
{
    size_t o = 0;
    for (; *in && o + 6 < outsz; in++) {
        const char *rep = NULL;
        switch (*in) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'': rep = "&apos;"; break;
        default: out[o++] = *in; continue;
        }
        size_t l = strlen(rep);
        memcpy(out + o, rep, l);
        o += l;
    }
    out[o] = 0;
}

/* ---- mDNS discovery --------------------------------------------------- */

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* Decode a DNS name at *off, following compression pointers and updating *off
 * to the first byte after the name at the original position. */
static int dns_name(const uint8_t *pkt, size_t len, size_t *off, char *out, size_t outsz)
{
    size_t pos = *off, next = 0, o = 0;
    int jumped = 0, hops = 0;

    while (pos < len && hops++ < 24) {
        uint8_t l = pkt[pos];
        if ((l & 0xc0) == 0xc0) {
            if (pos + 1 >= len) return -1;
            if (!jumped) next = pos + 2;
            pos = ((size_t)(l & 0x3f) << 8) | pkt[pos + 1];
            jumped = 1;
            continue;
        }
        if (l == 0) {
            pos++;
            break;
        }
        if (pos + 1 + l > len || o + l + 2 >= outsz)
            return -1;
        if (o) out[o++] = '.';
        memcpy(out + o, pkt + pos + 1, l);
        o += l;
        pos += 1 + l;
    }
    out[o] = 0;
    *off = jumped ? next : pos;
    return 0;
}

/* Parse one mDNS packet into resource records. PTR, SRV, TXT and A are the
 * only types the receiver discovery needs. */
static void mdns_parse(const uint8_t *pkt, size_t len, const char *src,
                       struct rr *rrs, int *nr)
{
    size_t off = 12;
    int qd, an, ns, ar;

    if (len < 12 || *nr >= MAX_RECORDS)
        return;
    qd = be16(pkt + 4); an = be16(pkt + 6); ns = be16(pkt + 8); ar = be16(pkt + 10);
    for (int i = 0; i < qd; i++) {
        char name[256];
        if (dns_name(pkt, len, &off, name, sizeof(name)) < 0 || off + 4 > len)
            return;
        off += 4;
    }
    for (int i = 0; i < an + ns + ar && *nr < MAX_RECORDS; i++) {
        char name[256];
        uint16_t type, class_, rdlen;
        uint32_t ttl;
        size_t rdata;
        if (dns_name(pkt, len, &off, name, sizeof(name)) < 0 || off + 10 > len)
            return;
        type = be16(pkt + off);
        class_ = be16(pkt + off + 2);
        ttl = be32(pkt + off + 4);
        rdlen = be16(pkt + off + 8);
        (void)class_; (void)ttl;
        off += 10;
        rdata = off;
        size_t rstart = rdata;
        if (off + rdlen > len)
            return;
        if (type == 12 || type == 33 || type == 16 || type == 1) {
            struct rr *r = &rrs[(*nr)++];
            memset(r, 0, sizeof(*r));
            snprintf(r->name, sizeof(r->name), "%s", name);
            snprintf(r->src, sizeof(r->src), "%s", src);
            r->type = type;
            if (type == 12) {
                if (dns_name(pkt, len, &rdata, r->target, sizeof(r->target)) < 0)
                    continue;
            } else if (type == 33 && rdlen >= 7) {
                r->port = be16(pkt + rdata + 4);
                rdata += 6;
                if (dns_name(pkt, len, &rdata, r->target, sizeof(r->target)) < 0)
                    continue;
            } else if (type == 16) {
                size_t o = 0, p = rdata;
                while (p < rdata + rdlen && o + 1 < sizeof(r->txt)) {
                    uint8_t l = pkt[p++];
                    if (p + l > rdata + rdlen) break;
                    if (o) r->txt[o++] = ';';
                    memcpy(r->txt + o, pkt + p, l);
                    o += l;
                    p += l;
                }
                r->txt[o] = 0;
            } else if (type == 1 && rdlen == 4) {
                memcpy(&r->ip, pkt + rdata, 4);
            }
        }
        off = rstart + rdlen;
    }
}

/* Find a key in a TXT string stored as k=v;k=v. */
static const char *meta_get(const char *meta, const char *key, char *out, size_t outsz)
{
    char pat[32];
    const char *p;
    snprintf(pat, sizeof(pat), "%s=", key);
    p = meta;
    while (p && *p) {
        const char *end = strchr(p, ';');
        size_t l = end ? (size_t)(end - p) : strlen(p);
        if (l > strlen(pat) && !strncmp(p, pat, strlen(pat))) {
            size_t n = l - strlen(pat);
            if (n >= outsz) n = outsz - 1;
            memcpy(out, p + strlen(pat), n);
            out[n] = 0;
            return out;
        }
        p = end ? end + 1 : NULL;
    }
    return NULL;
}

/* Send one mDNS PTR question. The QU bit asks for a unicast reply to the
 * source port, which is how the daemon avoids depending on a multicast daemon. */
static void mdns_query(int fd, const char *service)
{
    uint8_t pkt[512];
    size_t o = 12;
    pkt[0] = pkt[1] = 0;             /* id 0 */
    pkt[2] = pkt[3] = 0;             /* flags */
    pkt[4] = 0; pkt[5] = 1;          /* qdcount */
    memset(pkt + 6, 0, 6);
    const char *p = service;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t l = dot ? (size_t)(dot - p) : strlen(p);
        if (l == 0 || l > 63 || o + l + 1 >= sizeof(pkt)) break;
        pkt[o++] = (uint8_t)l;
        memcpy(pkt + o, p, l);
        o += l;
        p = dot ? dot + 1 : p + l;
    }
    pkt[o++] = 0;
    pkt[o++] = 0; pkt[o++] = 12;     /* PTR */
    pkt[o++] = 0x80; pkt[o++] = 1;   /* IN, QU */
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(5353);
    inet_pton(AF_INET, "224.0.0.251", &dst.sin_addr);
    sendto(fd, pkt, o, 0, (struct sockaddr *)&dst, sizeof(dst));
}

/* Discover RAOP and Cast receivers. Returns the number added. */
static int mdns_discover(int timeout_ms, struct dev *devs, int max)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in bindaddr;
    struct ip_mreqn mreq;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    struct rr rrs[MAX_RECORDS];
    int nr = 0, added = 0;
    long long end;

    if (fd < 0)
        return 0;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int));
    memset(&bindaddr, 0, sizeof(bindaddr));
    bindaddr.sin_family = AF_INET;
    bindaddr.sin_port = htons(5353);
    bindaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&bindaddr, sizeof(bindaddr)) < 0) {
        /* Another responder owns 5353. A unicast reply can still reach an
         * ephemeral port; multicast replies would be missed. */
        bindaddr.sin_port = 0;
        bind(fd, (struct sockaddr *)&bindaddr, sizeof(bindaddr));
    }
    memset(&mreq, 0, sizeof(mreq));
    inet_pton(AF_INET, "224.0.0.251", &mreq.imr_multiaddr);
    mreq.imr_ifindex = (int)if_nametoindex("wlan0");
    if (mreq.imr_ifindex == 0)
        mreq.imr_ifindex = (int)if_nametoindex("eth0");
    setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    mdns_query(fd, "_raop._tcp.local");
    mdns_query(fd, "_googlecast._tcp.local");
    end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        uint8_t pkt[4096];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        ssize_t n = recvfrom(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &fl);
        if (n < 0) {
            if (errno == EINTR) continue;
            continue;
        }
        char src[16];
        inet_ntop(AF_INET, &from.sin_addr, src, sizeof(src));
        mdns_parse(pkt, (size_t)n, src, rrs, &nr);
    }
    close(fd);

    for (int i = 0; i < nr; i++) {
        struct rr *p = &rrs[i];
        const char *proto = NULL;
        if (p->type != 12)
            continue;
        if (strstr(p->name, "_raop._tcp"))
            proto = "airplay";
        else if (strstr(p->name, "_googlecast._tcp"))
            proto = "cast";
        else
            continue;
        struct rr *srv = NULL, *txt = NULL;
        for (int j = 0; j < nr; j++) {
            if (rrs[j].type == 33 && !strcasecmp(rrs[j].name, p->target)) srv = &rrs[j];
            if (rrs[j].type == 16 && !strcasecmp(rrs[j].name, p->target)) txt = &rrs[j];
        }
        char host[64] = {0};
        int port = 0;
        if (srv) {
            port = srv->port;
            for (int j = 0; j < nr; j++)
                if (rrs[j].type == 1 && !strcasecmp(rrs[j].name, srv->target)) {
                    inet_ntop(AF_INET, &rrs[j].ip, host, sizeof(host));
                    break;
                }
        }
        if (!host[0])
            snprintf(host, sizeof(host), "%s", p->src);
        if (!port || !host[0])
            continue;
        char id[128];
        snprintf(id, sizeof(id), "%s-%s-%d", proto, host, port);
        int dup = 0;
        for (int j = 0; j < added; j++)
            if (!strcmp(devs[j].id, id)) dup = 1;
        if (dup || added >= max)
            continue;
        struct dev *d = &devs[added++];
        memset(d, 0, sizeof(*d));
        snprintf(d->id, sizeof(d->id), "%s", id);
        snprintf(d->proto, sizeof(d->proto), "%s", proto);
        snprintf(d->host, sizeof(d->host), "%s", host);
        d->port = port;
        if (txt) snprintf(d->meta, sizeof(d->meta), "%s", txt->txt);
        if (!strcmp(proto, "airplay")) {
            const char *at = strchr(p->target, '@');
            snprintf(d->name, sizeof(d->name), "%s", at ? at + 1 : p->target);
        } else {
            char fn[128];
            if (txt && meta_get(txt->txt, "fn", fn, sizeof(fn)))
                snprintf(d->name, sizeof(d->name), "%s", fn);
            else
                snprintf(d->name, sizeof(d->name), "%s", p->target);
        }
        sanitize(d->name);
    }
    return added;
}

/* ---- SSDP / DLNA discovery ------------------------------------------- */

/* Fetch a UPnP description and add the AVTransport renderer it describes.
 * `location` is the LOCATION URL from SSDP. */
static int dlna_from_location(const char *location, struct dev *d)
{
    char resp[65536], name[128], control[512], base[512], full[1024];
    char *body;
    int status;

    status = http_request("GET", location, NULL, NULL, NULL, resp, sizeof(resp));
    if (status != 200)
        return -1;
    body = http_body(resp);
    if (xml_tag(body, "friendlyName", name, sizeof(name)) < 0)
        snprintf(name, sizeof(name), "DLNA speaker");
    /* The AVTransport service is the only one this sender controls. Its
     * controlURL follows the serviceType in the same service block. */
    char *avt = strstr(body, "urn:schemas-upnp-org:service:AVTransport:1");
    if (!avt)
        return -1;
    char *cu = strstr(avt, "<controlURL>");
    if (!cu || xml_tag(cu, "controlURL", control, sizeof(control)) < 0)
        return -1;
    if (xml_tag(body, "URLBase", base, sizeof(base)) < 0)
        snprintf(base, sizeof(base), "%s", location);
    if (resolve_url(base, control, full, sizeof(full)) < 0)
        return -1;
    struct url u;
    if (url_parse(full, &u) < 0)
        return -1;
    memset(d, 0, sizeof(*d));
    snprintf(d->proto, sizeof(d->proto), "dlna");
    snprintf(d->name, sizeof(d->name), "%s", name);
    sanitize(d->name);
    snprintf(d->host, sizeof(d->host), "%s", u.host);
    d->port = u.port;
    snprintf(d->path, sizeof(d->path), "%s", full);
    uint32_t hash = 2166136261u;
    for (const char *p = full; *p; p++) {
        hash ^= (uint8_t)*p;
        hash *= 16777619u;
    }
    snprintf(d->id, sizeof(d->id), "dlna-%s-%d-%08x", u.host, u.port, hash);
    return 0;
}

/* SSDP M-SEARCH for MediaRenderers, then fetch each unique description. */
static int ssdp_discover(int timeout_ms, struct dev *devs, int max)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in dst;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    long long end;
    int added = 0;
    char seen[16][256];
    int nseen = 0;

    if (fd < 0)
        return 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &dst.sin_addr);
    const char *msearch =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 2\r\n"
        "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
    sendto(fd, msearch, strlen(msearch), 0, (struct sockaddr *)&dst, sizeof(dst));
    end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        char buf[4096];
        ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0)
            continue;
        buf[n] = 0;
        char *loc = strcasestr(buf, "LOCATION:");
        if (!loc)
            continue;
        loc += 9;
        while (*loc == ' ') loc++;
        char *e = strpbrk(loc, "\r\n");
        if (e) *e = 0;
        int dup = 0;
        for (int i = 0; i < nseen; i++)
            if (!strcmp(seen[i], loc)) dup = 1;
        if (dup || nseen >= 16)
            continue;
        snprintf(seen[nseen++], sizeof(seen[0]), "%s", loc);
        struct dev d;
        if (dlna_from_location(loc, &d) == 0) {
            int have = 0;
            for (int i = 0; i < added; i++)
                if (!strcmp(devs[i].id, d.id)) have = 1;
            if (!have && added < max)
                devs[added++] = d;
        }
    }
    close(fd);
    return added;
}

/* ---- device list ------------------------------------------------------ */

/* Write the TSV the menu reads: id, protocol, name, host, port, path, meta. */
static int devs_save(const struct dev *devs, int n)
{
    char buf[16384];
    size_t o = 0;
    for (int i = 0; i < n && o + 512 < sizeof(buf); i++) {
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%s\t%s\t%s\t%s\t%d\t%s\t%s\n",
                              devs[i].id, devs[i].proto, devs[i].name, devs[i].host,
                              devs[i].port, devs[i].path, devs[i].meta);
    }
    return write_atomic(g_devices_tsv, buf, o);
}

/* Load one device by id from the TSV. Returns 0 when found. */
static int dev_load(const char *id, struct dev *d)
{
    FILE *f = fopen(g_devices_tsv, "re");
    char line[2048];
    if (!f)
        return -1;
    while (fgets(line, sizeof(line), f)) {
        char *fld[8];
        int n = 0;
        line[strcspn(line, "\r\n")] = 0;
        char *p = line;
        while (n < 8) {
            fld[n++] = p;
            char *t = strchr(p, '\t');
            if (!t) break;
            *t = 0;
            p = t + 1;
        }
        if (n < 6 || strcmp(fld[0], id))
            continue;
        memset(d, 0, sizeof(*d));
        snprintf(d->id, sizeof(d->id), "%s", fld[0]);
        snprintf(d->proto, sizeof(d->proto), "%s", fld[1]);
        snprintf(d->name, sizeof(d->name), "%s", fld[2]);
        snprintf(d->host, sizeof(d->host), "%s", fld[3]);
        d->port = atoi(fld[4]);
        snprintf(d->path, sizeof(d->path), "%s", fld[5]);
        if (n > 6) snprintf(d->meta, sizeof(d->meta), "%s", fld[6]);
        fclose(f);
        return 0;
    }
    fclose(f);
    return -1;
}

/* ---- HTTP WAV server -------------------------------------------------- */

static void wav_header(uint8_t h[44])
{
    memcpy(h, "RIFF", 4);
    uint32_t v = 0xffffffffu;
    memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16; memcpy(h + 16, &v, 4);
    h[20] = 1; h[21] = 0;             /* PCM */
    h[22] = 2; h[23] = 0;             /* stereo */
    v = 44100; memcpy(h + 24, &v, 4);
    v = 44100 * 4; memcpy(h + 28, &v, 4);
    h[32] = 4; h[33] = 0;             /* block align */
    h[34] = 16; h[35] = 0;            /* bits per sample */
    memcpy(h + 36, "data", 4);
    v = 0xffffffffu;
    memcpy(h + 40, &v, 4);
}

/* Serve one client. The WAV length is deliberately unknown: the stream ends
 * when the sender stops, which is what a live DLNA/Cast stream is. */
static void http_client(int fd)
{
    char req[2048];
    ssize_t n = read(fd, req, sizeof(req) - 1);
    uint8_t hdr[44], pcm[4096];
    if (n <= 0) { close(fd); return; }
    req[n] = 0;
    if (!strstr(req, "GET ") && !strstr(req, "HEAD ")) { close(fd); return; }
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: audio/wav\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "transferMode.dlna.org: Streaming\r\n"
        "\r\n";
    if (send_all(fd, resp, strlen(resp)) < 0) { close(fd); return; }
    if (strstr(req, "HEAD ")) { close(fd); return; }
    wav_header(hdr);
    if (send_all(fd, hdr, sizeof(hdr)) < 0) { close(fd); return; }
    while (!g_stop) {
        ring_read(pcm, sizeof(pcm), 200);
        if (send_all(fd, pcm, sizeof(pcm)) < 0) {
            if (!g_stop)
                g_http_stream_lost = 1;
            break;
        }
    }
    close(fd);
}

/* Accept loop. One renderer at a time is enough: the menu sends one stream. */
static void *http_thread(void *arg)
{
    (void)arg;
    while (!g_stop) {
        struct pollfd pfd = { .fd = g_http_fd, .events = POLLIN };
        if (poll(&pfd, 1, 200) <= 0)
            continue;
        int fd = accept(g_http_fd, NULL, NULL);
        if (fd < 0)
            continue;
        http_client(fd);
    }
    return NULL;
}

/* Start the WAV server. Returns the URL in out, or -1. The port is chosen
 * from 8099 upward so another service can coexist. */
static int http_start(const char *peer, char *out, size_t outsz)
{
    for (int port = 8099; port <= 8110; port++) {
        int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        int one = 1;
        struct sockaddr_in a;
        if (fd < 0) return -1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        a.sin_port = htons((uint16_t)port);
        if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0 ||
            listen(fd, 4) < 0) {
            close(fd);
            continue;
        }
        g_http_fd = fd;
        g_http_port = port;
        g_http_stream_lost = 0;
        snprintf(g_peer, sizeof(g_peer), "%s", peer);
        if (pthread_create(&g_http_thread, NULL, http_thread, NULL) != 0) {
            close(fd);
            g_http_fd = -1;
            return -1;
        }
        g_http_running = 1;
        char ip[64];
        local_ip_for(peer, ip, sizeof(ip));
        snprintf(out, outsz, "http://%s:%d/stream.wav", ip, port);
        return 0;
    }
    return -1;
}

/* Stop the HTTP server and wait for its thread. Closing the listen socket
 * makes accept() return; an active stream sees g_stop and closes. */
static void http_stop(void)
{
    if (g_http_fd >= 0) {
        close(g_http_fd);
        g_http_fd = -1;
    }
    if (g_http_running) {
        pthread_join(g_http_thread, NULL);
        g_http_running = 0;
    }
}

/* ---- shared helpers -------------------------------------------------- */

/* Sleep for ms, returning early when a stop is requested. */
static void sleep_ms(int ms)
{
    struct timespec ts = { .tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L };
    while (ms > 0 && !g_stop) {
        if (nanosleep(&ts, &ts) == 0)
            break;
        if (errno != EINTR)
            break;
    }
}

/* Bind a UDP socket to an ephemeral port and return its port in *port. */
static int udp_bind_any(int *port)
{
    struct sockaddr_in a;
    socklen_t len = sizeof(a);
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0 ||
        getsockname(fd, (struct sockaddr *)&a, &len) < 0) {
        close(fd);
        return -1;
    }
    *port = ntohs(a.sin_port);
    return fd;
}

/* ---- AirPlay 1 / RAOP ------------------------------------------------ */

struct rtsp {
    int fd;
    int cseq;
    char session[128];
};

/* Open the RTSP control connection with a bounded receive timeout. */
static int rtsp_open(struct rtsp *r, const char *host, int port)
{
    memset(r, 0, sizeof(*r));
    r->fd = connect_tcp(host, port, 5000);
    if (r->fd < 0)
        return -1;
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(r->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(r->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    r->cseq = 1;
    return 0;
}

/* Read one RTSP response: header, Content-Length, then body. Returns the
 * status code, or -1 on a transport or framing failure. */
static int rtsp_response(struct rtsp *r, char *resp, size_t respsz)
{
    size_t off = 0, header_end = 0;
    int content = 0, status = -1;

    if (!respsz)
        return -1;
    while (off + 1 < respsz) {
        ssize_t n = recv(r->fd, resp + off, respsz - off - 1, 0);
        if (n <= 0)
            return -1;
        off += (size_t)n;
        resp[off] = 0;
        char *h = strstr(resp, "\r\n\r\n");
        if (h) {
            header_end = (size_t)(h - resp) + 4;
            break;
        }
    }
    if (!header_end)
        return -1;
    char *cl = strcasestr(resp, "Content-Length:");
    if (cl)
        content = atoi(cl + 15);
    if (content < 0 || content > 65536)
        return -1;
    while (off < header_end + (size_t)content && off + 1 < respsz) {
        ssize_t n = recv(r->fd, resp + off, respsz - off - 1, 0);
        if (n <= 0)
            return -1;
        off += (size_t)n;
        resp[off] = 0;
    }
    if (sscanf(resp, "RTSP/%*d.%*d %d", &status) != 1)
        return -1;
    return status;
}

/* Send one RTSP request. `extra` is a header block ending in CRLF (or empty);
 * `body` may be empty. Keeps the sequence number and the session id. */
static int rtsp_request(struct rtsp *r, const char *method, const char *url,
                        const char *extra, const char *body, char *resp, size_t respsz)
{
    char req[4096];
    size_t blen = body ? strlen(body) : 0;
    int n = snprintf(req, sizeof(req),
                     "%s %s RTSP/1.0\r\n"
                     "CSeq: %d\r\n"
                     "User-Agent: iTunes/10.2.1 (Macintosh; N; PPC)\r\n"
                     "%s"
                     "%s%s"
                     "Content-Length: %zu\r\n\r\n",
                     method, url, r->cseq++, extra ? extra : "",
                     r->session[0] ? "Session: " : "",
                     r->session[0] ? r->session : "",
                     blen);
    if (n < 0 || (size_t)n >= sizeof(req))
        return -1;
    if (send_all(r->fd, req, (size_t)n) < 0)
        return -1;
    if (blen && send_all(r->fd, body, blen) < 0)
        return -1;
    return rtsp_response(r, resp, respsz);
}

/* Start an unencrypted L16 RAOP stream. The receiver must advertise PCM
 * (cn contains 0) and no encryption (et contains 0); anything else is a
 * deliberate refusal rather than an attempt to guess a codec or key. */
static int raop_send(const struct dev *d)
{
    char cn[64] = "0", et[64] = "0", challenge[32], hdr[1024], resp[8192];
    char local[64], base[256], stream[300], sdp[1200];
    uint8_t rnd[16];
    struct rtsp r;
    int control_fd = -1, timing_fd = -1, control_port = 0, timing_port = 0;
    int server_port = 0, status, rtp_fd = -1;
    uint16_t seq;
    uint32_t ts, ssrc = 0;
    uint8_t pcm[1408], pkt[12 + 1408];
    struct sockaddr_in dst;
    uint32_t session = 0;
    long long next;

    meta_get(d->meta, "cn", cn, sizeof(cn));
    meta_get(d->meta, "et", et, sizeof(et));
    if (!strstr(cn, "0"))
        return -1;
    if (!strstr(et, "0"))
        return -1;
    if (local_ip_for(d->host, local, sizeof(local)) < 0)
        return -1;
    /* A loopback source is only meaningful in a local protocol test; on the
     * player a loopback address means the receiver is unreachable. */
    if (!strcmp(local, "127.0.0.1") && strcmp(d->host, "127.0.0.1") &&
        strcmp(d->host, "localhost"))
        return -1;
    if (random_bytes(rnd, sizeof(rnd)) < 0)
        return -1;
    base64_encode(rnd, sizeof(rnd), challenge, sizeof(challenge));
    if (random_bytes((uint8_t *)&session, sizeof(session)) < 0)
        session = (uint32_t)now_ms();
    if (random_bytes((uint8_t *)&ssrc, sizeof(ssrc)) < 0)
        ssrc = (uint32_t)now_ms() * 2654435761u;

    if (rtsp_open(&r, d->host, d->port) < 0)
        return -1;
    snprintf(hdr, sizeof(hdr), "Apple-Challenge: %s\r\n", challenge);
    status = rtsp_request(&r, "OPTIONS", "*", hdr, NULL, resp, sizeof(resp));
    if (status != 200) {
        logmsg("airplay: OPTIONS returned %d", status);
        close(r.fd);
        return -1;
    }
    snprintf(base, sizeof(base), "rtsp://%s/%u", local, session);
    snprintf(stream, sizeof(stream), "%s/stream", base);
    snprintf(sdp, sizeof(sdp),
             "v=0\r\n"
             "o=iTunes %u 0 IN IP4 %s\r\n"
             "s=iTunes\r\n"
             "c=IN IP4 %s\r\n"
             "t=0 0\r\n"
             "m=audio 0 RTP/AVP 96\r\n"
             "a=rtpmap:96 L16/44100/2\r\n"
             "a=ptime:8\r\n"
             "a=control:%s\r\n",
             session, local, d->host, stream);
    snprintf(hdr, sizeof(hdr), "Content-Type: application/sdp\r\nApple-Challenge: %s\r\n",
             challenge);
    status = rtsp_request(&r, "ANNOUNCE", base, hdr, sdp, resp, sizeof(resp));
    if (status != 200) {
        logmsg("airplay: ANNOUNCE returned %d", status);
        close(r.fd);
        return -1;
    }
    control_fd = udp_bind_any(&control_port);
    timing_fd = udp_bind_any(&timing_port);
    if (control_fd < 0 || timing_fd < 0)
        goto fail;
    snprintf(hdr, sizeof(hdr),
             "Transport: RTP/AVP/UDP;unicast;interleaved=0-1;mode=record;"
             "control_port=%d;timing_port=%d\r\n", control_port, timing_port);
    status = rtsp_request(&r, "SETUP", stream, hdr, NULL, resp, sizeof(resp));
    if (status != 200) {
        logmsg("airplay: SETUP returned %d", status);
        goto fail;
    }
    char *sp = strstr(resp, "server_port=");
    if (sp)
        server_port = atoi(sp + 12);
    char *sess = strcasestr(resp, "Session:");
    if (sess) {
        sess += 8;
        while (*sess == ' ') sess++;
        size_t n = strcspn(sess, ";\r\n");
        if (n >= sizeof(r.session)) n = sizeof(r.session) - 1;
        memcpy(r.session, sess, n);
        r.session[n] = 0;
    }
    if (!server_port) {
        logmsg("airplay: receiver did not offer an audio port");
        goto fail;
    }
    if (random_bytes((uint8_t *)&seq, sizeof(seq)) < 0)
        seq = (uint16_t)now_ms();
    if (random_bytes((uint8_t *)&ts, sizeof(ts)) < 0)
        ts = (uint32_t)now_ms() * 44100u;
    snprintf(hdr, sizeof(hdr), "RTP-Info: seq=%u;rtptime=%u\r\n", seq, ts);
    status = rtsp_request(&r, "RECORD", stream, hdr, NULL, resp, sizeof(resp));
    if (status != 200) {
        logmsg("airplay: RECORD returned %d", status);
        goto fail;
    }
    /* The receiver is ready. The volume parameter is best-effort: some
     * receivers do not implement it, and the stream is already running. */
    rtsp_request(&r, "SET_PARAMETER", base, "Content-Type: text/parameters\r\n",
                 "volume: -6.0\r\n", resp, sizeof(resp));

    rtp_fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (rtp_fd < 0)
        goto fail;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)server_port);
    if (resolve_ipv4(d->host, &dst.sin_addr) < 0)
        goto fail;

    state_write("sending\tAirPlay\t%s", d->name);
    next = now_ms();
    while (!g_stop) {
        ring_read(pcm, sizeof(pcm), 200);
        /* L16 is big-endian; the player's samples are little-endian. */
        for (size_t i = 0; i < sizeof(pcm); i += 2) {
            pkt[12 + i] = pcm[i + 1];
            pkt[12 + i + 1] = pcm[i];
        }
        pkt[0] = 0x80;
        pkt[1] = 96;
        pkt[2] = (uint8_t)(seq >> 8); pkt[3] = (uint8_t)seq;
        pkt[4] = (uint8_t)(ts >> 24); pkt[5] = (uint8_t)(ts >> 16);
        pkt[6] = (uint8_t)(ts >> 8); pkt[7] = (uint8_t)ts;
        pkt[8] = (uint8_t)(ssrc >> 24); pkt[9] = (uint8_t)(ssrc >> 16);
        pkt[10] = (uint8_t)(ssrc >> 8); pkt[11] = (uint8_t)ssrc;
        sendto(rtp_fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst));
        seq++;
        ts += TAP_FRAMES;
        next += 8;
        long long delay = next - now_ms();
        if (delay < -80) next = now_ms();
        else if (delay > 0) sleep_ms((int)delay);
    }
    rtsp_request(&r, "TEARDOWN", base, NULL, NULL, resp, sizeof(resp));
    close(rtp_fd);
    close(control_fd);
    close(timing_fd);
    close(r.fd);
    return 0;

fail:
    if (rtp_fd >= 0) close(rtp_fd);
    if (control_fd >= 0) close(control_fd);
    if (timing_fd >= 0) close(timing_fd);
    close(r.fd);
    return -1;
}

/* ---- DLNA / UPnP AV -------------------------------------------------- */

/* POST one SOAP action to an AVTransport control URL. Returns 0 only for a
 * 200 response; a SOAP fault or transport failure is an error. */
static int soap_post(const char *control, const char *action, const char *inner,
                     char *resp, size_t respsz)
{
    char body[4096], hdr[256];
    snprintf(hdr, sizeof(hdr), "urn:schemas-upnp-org:service:AVTransport:1#%s", action);
    snprintf(body, sizeof(body),
             "<?xml version=\"1.0\"?>"
             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
             "<s:Body><u:%s xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
             "%s"
             "</u:%s></s:Body></s:Envelope>",
             action, inner, action);
    int status = http_request("POST", control, hdr, "text/xml; charset=\"utf-8\"",
                              body, resp, respsz);
    return status == 200 ? 0 : -1;
}

/* Start a live WAV stream and point a DLNA renderer at it. The renderer
 * pulls from the HTTP server; the sender stays until stopped. */
static int dlna_send(const struct dev *d)
{
    char url[256], didl[2048], esc_url[1024], esc_didl[4096], inner[4096], resp[8192];
    if (http_start(d->host, url, sizeof(url)) < 0)
        return -1;
    snprintf(didl, sizeof(didl),
             "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
             "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
             "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
             "<item id=\"0\" parentID=\"-1\" restricted=\"1\">"
             "<dc:title>Iridium</dc:title>"
             "<upnp:class>object.item.audioItem.musicTrack</upnp:class>"
             "<res protocolInfo=\"http-get:*:audio/wav:*\">%s</res>"
             "</item></DIDL-Lite>", url);
    xml_escape(url, esc_url, sizeof(esc_url));
    xml_escape(didl, esc_didl, sizeof(esc_didl));
    snprintf(inner, sizeof(inner),
             "<InstanceID>0</InstanceID><CurrentURI>%s</CurrentURI>"
             "<CurrentURIMetaData>%s</CurrentURIMetaData>", esc_url, esc_didl);
    if (soap_post(d->path, "SetAVTransportURI", inner, resp, sizeof(resp)) < 0) {
        logmsg("dlna: SetAVTransportURI failed: %s", http_body(resp));
        http_stop();
        return -1;
    }
    if (soap_post(d->path, "Play",
                  "<InstanceID>0</InstanceID><Speed>1</Speed>",
                  resp, sizeof(resp)) < 0) {
        logmsg("dlna: Play failed: %s", http_body(resp));
        http_stop();
        return -1;
    }
    state_write("sending\tDLNA\t%s", d->name);
    while (!g_stop) {
        if (g_http_stream_lost) {
            state_error("DLNA receiver closed the audio stream");
            http_stop();
            return -1;
        }
        sleep_ms(200);
    }
    soap_post(d->path, "Stop", "<InstanceID>0</InstanceID>", resp, sizeof(resp));
    http_stop();
    return 0;
}

/* ---- Google Cast ----------------------------------------------------- */

/* Append a protobuf varint. Returns the new length. */
static size_t pb_varint(uint8_t *p, uint64_t v)
{
    size_t o = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7;
        p[o++] = (uint8_t)(b | (v ? 0x80 : 0));
    } while (v);
    return o;
}

/* Append a length-delimited protobuf field. */
static size_t pb_str(uint8_t *p, int field, const char *s)
{
    size_t n = strlen(s), o = pb_varint(p, (uint64_t)((field << 3) | 2));
    o += pb_varint(p + o, n);
    memcpy(p + o, s, n);
    return o + n;
}

/* Send one CastMessage. The 4-byte big-endian length prefix is CastV2's
 * framing; the payload is always a UTF-8 JSON string for this sender. */
static int cast_send(SSL *ssl, const char *source, const char *dest,
                     const char *ns, const char *json)
{
    uint8_t msg[4096], frame[4100];
    size_t o = 0;
    o += pb_varint(msg + o, (1u << 3) | 0);   /* protocol_version = 1.0 */
    o += pb_varint(msg + o, 0);
    o += pb_str(msg + o, 2, source);
    o += pb_str(msg + o, 3, dest);
    o += pb_str(msg + o, 4, ns);
    o += pb_varint(msg + o, (5u << 3) | 0);   /* payload_type = STRING */
    o += pb_varint(msg + o, 0);
    o += pb_str(msg + o, 6, json);
    if (o + 4 > sizeof(frame))
        return -1;
    frame[0] = (uint8_t)(o >> 24); frame[1] = (uint8_t)(o >> 16);
    frame[2] = (uint8_t)(o >> 8); frame[3] = (uint8_t)o;
    memcpy(frame + 4, msg, o);
    int total = (int)(o + 4), done = 0;
    while (done < total) {
        int n = SSL_write(ssl, frame + done, total - done);
        if (n <= 0)
            return -1;
        done += n;
    }
    return 0;
}

/* Read one CastMessage and return its payload_utf8. The socket has a receive
 * timeout, so a silent receiver cannot hold the menu forever. */
static int cast_recv(SSL *ssl, char *payload, size_t outsz)
{
    uint8_t hdr[4];
    int got = 0;
    while (got < 4) {
        int n = SSL_read(ssl, hdr + got, 4 - got);
        if (n <= 0) return -1;
        got += n;
    }
    size_t len = ((size_t)hdr[0] << 24) | ((size_t)hdr[1] << 16) |
                 ((size_t)hdr[2] << 8) | hdr[3];
    if (!len || len > 65535) return -1;
    uint8_t *buf = malloc(len);
    if (!buf) return -1;
    size_t off = 0;
    while (off < len) {
        int n = SSL_read(ssl, buf + off, (int)(len - off));
        if (n <= 0) { free(buf); return -1; }
        off += (size_t)n;
    }
    size_t p = 0, po = 0;
    payload[0] = 0;
    while (p < len) {
        uint64_t key = 0;
        int shift = 0;
        while (p < len && shift < 64) {
            uint8_t b = buf[p++];
            key |= (uint64_t)(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80)) break;
        }
        int field = (int)(key >> 3), wire = (int)(key & 7);
        if (wire == 0) {
            while (p < len && (buf[p++] & 0x80)) { }
        } else if (wire == 2) {
            uint64_t l = 0;
            shift = 0;
            while (p < len && shift < 64) {
                uint8_t b = buf[p++];
                l |= (uint64_t)(b & 0x7f) << shift;
                shift += 7;
                if (!(b & 0x80)) break;
            }
            if (p + l > len) break;
            if (field == 6 && po + l < outsz) {
                memcpy(payload + po, buf + p, l);
                po += l;
                payload[po] = 0;
            }
            p += l;
        } else {
            break;
        }
    }
    free(buf);
    return payload[0] ? 0 : -1;
}

/* Find a JSON string field. This is deliberate minimal parsing: the Cast
 * receiver's messages are a small, known subset. */
static int json_string(const char *json, const char *key, char *out, size_t outsz)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return -1;
    p = strchr(p + strlen(pat), ':');
    if (!p) return -1;
    p++;
    while (*p == ' ') p++;
    if (*p != '"') return -1;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < outsz) out[o++] = *p++;
    out[o] = 0;
    return o ? 0 : -1;
}

/* Find a JSON integer field. */
static long json_int(const char *json, const char *key, long fallback)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return fallback;
    p = strchr(p + strlen(pat), ':');
    if (!p) return fallback;
    return strtol(p + 1, NULL, 10);
}

/* Start a Cast session to the default media receiver. The receiver fetches
 * the same live WAV URL as DLNA; the CastV2 control channel is TLS. */
static int cast_send_dev(const struct dev *d)
{
    char url[256], json[2048], payload[4096], transport[128] = {0};
    int fd = -1;
    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;

    if (http_start(d->host, url, sizeof(url)) < 0)
        return -1;
    fd = connect_tcp(d->host, d->port, 5000);
    if (fd < 0) goto fail;
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) goto fail;
    ssl = SSL_new(ctx);
    if (!ssl) goto fail;
    SSL_set_fd(ssl, fd);
    if (SSL_connect(ssl) != 1) goto fail;

    cast_send(ssl, "sender-0", "receiver-0",
              "urn:x-cast:com.google.cast.tp.connection", "{\"type\":\"CONNECT\"}");
    snprintf(json, sizeof(json),
             "{\"type\":\"LAUNCH\",\"appId\":\"CC1AD845\",\"requestId\":1}");
    if (cast_send(ssl, "sender-0", "receiver-0",
                  "urn:x-cast:com.google.cast.receiver", json) < 0) goto fail;

    long long end = now_ms() + 6000;
    while (now_ms() < end && !transport[0]) {
        if (cast_recv(ssl, payload, sizeof(payload)) < 0)
            continue;
        json_string(payload, "transportId", transport, sizeof(transport));
    }
    if (!transport[0]) goto fail;
    cast_send(ssl, "sender-0", transport,
              "urn:x-cast:com.google.cast.tp.connection", "{\"type\":\"CONNECT\"}");
    snprintf(json, sizeof(json),
             "{\"type\":\"LOAD\",\"requestId\":2,\"media\":{\"contentId\":\"%s\","
             "\"streamType\":\"LIVE\",\"contentType\":\"audio/wav\","
             "\"metadata\":{\"metadataType\":0,\"title\":\"Iridium\"}},"
             "\"autoplay\":true}", url);
    if (cast_send(ssl, "sender-0", transport,
                  "urn:x-cast:com.google.cast.media", json) < 0) goto fail;
    long media = 1;
    end = now_ms() + 6000;
    while (now_ms() < end) {
        if (cast_recv(ssl, payload, sizeof(payload)) < 0)
            continue;
        long v = json_int(payload, "mediaSessionId", -1);
        if (v >= 0) { media = v; break; }
    }
    snprintf(json, sizeof(json),
             "{\"type\":\"PLAY\",\"requestId\":3,\"mediaSessionId\":%ld}", media);
    if (cast_send(ssl, "sender-0", transport,
                  "urn:x-cast:com.google.cast.media", json) < 0)
        goto fail;
    state_write("sending\tCast\t%s", d->name);
    /* Cast receivers expect a heartbeat while the media session is open.
     * Without it a real receiver may close the control channel even though
     * the HTTP stream is healthy. */
    long long beat = now_ms();
    while (!g_stop) {
        if (g_http_stream_lost) {
            state_error("Cast receiver closed the audio stream");
            goto fail;
        }
        if (now_ms() - beat >= 3000) {
            if (cast_send(ssl, "sender-0", transport,
                          "urn:x-cast:com.google.cast.tp.heartbeat",
                          "{\"type\":\"PING\"}") < 0) {
                state_error("Cast receiver closed the control channel");
                goto fail;
            }
            beat = now_ms();
        }
        sleep_ms(200);
    }
    snprintf(json, sizeof(json),
             "{\"type\":\"STOP\",\"requestId\":4,\"mediaSessionId\":%ld}", media);
    cast_send(ssl, "sender-0", transport, "urn:x-cast:com.google.cast.media", json);
    SSL_shutdown(ssl);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(fd);
    http_stop();
    return 0;

fail:
    if (ssl) SSL_free(ssl);
    if (ctx) SSL_CTX_free(ctx);
    if (fd >= 0) close(fd);
    http_stop();
    return -1;
}

/* ---- sender thread and main ----------------------------------------- */

/* SIGTERM/SIGINT makes the streaming loops leave at their next poll. */
static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void *sender_thread(void *arg)
{
    struct dev *d = arg;
    int rc;
    if (!strcmp(d->proto, "airplay"))
        rc = raop_send(d);
    else if (!strcmp(d->proto, "dlna"))
        rc = dlna_send(d);
    else if (!strcmp(d->proto, "cast"))
        rc = cast_send_dev(d);
    else
        rc = -1;
    if (rc < 0 && !g_stop)
        state_error("%s receiver did not accept the stream", d->proto);
    else if (rc < 0 && g_stop) {
        /* An explicit error was already published. */
    }
    g_stop = 1;
    pthread_mutex_lock(&g_ring_lock);
    pthread_cond_broadcast(&g_ring_cond);
    pthread_mutex_unlock(&g_ring_lock);
    return NULL;
}

/* Discover on both protocols, write the menu's list and print it. */
static int do_discover(int timeout_ms)
{
    struct dev devs[MAX_DEVICES];
    int n = 0;
    mkdir_p(g_wireless_dir);
    n += ssdp_discover(timeout_ms, devs + n, MAX_DEVICES - n);
    n += mdns_discover(timeout_ms, devs + n, MAX_DEVICES - n);
    devs_save(devs, n);
    for (int i = 0; i < n; i++)
        printf("%s\t%s\t%s\t%s\t%d\t%s\t%s\n", devs[i].id, devs[i].proto,
               devs[i].name, devs[i].host, devs[i].port, devs[i].path, devs[i].meta);
    return n;
}

/* Parse host:port for the test switches. */
static int split_hostport(const char *s, char *host, size_t hostsz, int *port)
{
    const char *colon = strrchr(s, ':');
    if (!colon) return -1;
    size_t n = (size_t)(colon - s);
    if (!n || n >= hostsz) return -1;
    memcpy(host, s, n);
    host[n] = 0;
    *port = atoi(colon + 1);
    return *port > 0 && *port < 65536 ? 0 : -1;
}

/* Build a receiver from a menu-entered address, so discovery is not the only
 * way to reach a device: airplay:HOST:PORT, cast:HOST:PORT, or dlna:URL. */
static int dev_from_spec(const char *spec, struct dev *d)
{
    char host[64];
    int port;
    memset(d, 0, sizeof(*d));
    if (!strncmp(spec, "airplay:", 8)) {
        if (split_hostport(spec + 8, host, sizeof(host), &port) < 0)
            return -1;
        snprintf(d->proto, sizeof(d->proto), "airplay");
        snprintf(d->name, sizeof(d->name), "AirPlay %s", host);
        snprintf(d->host, sizeof(d->host), "%s", host);
        d->port = port;
        snprintf(d->meta, sizeof(d->meta), "cn=0;et=0");
        return 0;
    }
    if (!strncmp(spec, "cast:", 5)) {
        if (split_hostport(spec + 5, host, sizeof(host), &port) < 0)
            return -1;
        snprintf(d->proto, sizeof(d->proto), "cast");
        snprintf(d->name, sizeof(d->name), "Cast %s", host);
        snprintf(d->host, sizeof(d->host), "%s", host);
        d->port = port;
        return 0;
    }
    if (!strncmp(spec, "dlna:", 5))
        return dlna_from_location(spec + 5, d);
    return -1;
}

int main(int argc, char **argv)
{
    const char *send_id = NULL, *renderer = NULL, *raop = NULL, *cast = NULL;
    int discover_ms = 3000, test_tone = 0, stop = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--discover")) { /* default action */ }
        else if (!strcmp(argv[i], "--send") && i + 1 < argc) send_id = argv[++i];
        else if (!strcmp(argv[i], "--stop")) stop = 1;
        else if (!strcmp(argv[i], "--test-tone")) test_tone = 1;
        else if (!strcmp(argv[i], "--renderer") && i + 1 < argc) renderer = argv[++i];
        else if (!strcmp(argv[i], "--raop") && i + 1 < argc) raop = argv[++i];
        else if (!strcmp(argv[i], "--cast") && i + 1 < argc) cast = argv[++i];
        else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) discover_ms = atoi(argv[++i]);
    }
    podium_config_activate(NULL);
    paths_init();
    mkdir_p(g_wireless_dir);
    mkdir_p("/run/podium");

    if (stop) {
        FILE *f = fopen(PID_FILE, "re");
        if (f) {
            int pid = 0;
            if (fscanf(f, "%d", &pid) == 1 && pid > 1)
                kill(pid, SIGTERM);
            fclose(f);
        }
        unlink(g_state_file);
        unlink(PID_FILE);
        unlink(TAP_SOCKET);
        return 0;
    }
    if (!send_id && !renderer && !raop && !cast) {
        int n = do_discover(discover_ms);
        logmsg("wireless: %d receiver(s)", n);
        return 0;
    }

    struct dev d;
    memset(&d, 0, sizeof(d));
    if (send_id && dev_from_spec(send_id, &d) < 0 && dev_load(send_id, &d) < 0) {
        do_discover(2500);
        if (dev_load(send_id, &d) < 0) {
            state_write("error\treceiver is no longer available");
            return 1;
        }
    }
    if (renderer) {
        memset(&d, 0, sizeof(d));
        snprintf(d.proto, sizeof(d.proto), "dlna");
        snprintf(d.name, sizeof(d.name), "DLNA test receiver");
        if (dlna_from_location(renderer, &d) < 0) {
            state_write("error\tDLNA description could not be read");
            return 1;
        }
    } else if (raop) {
        char host[64]; int port;
        memset(&d, 0, sizeof(d));
        if (split_hostport(raop, host, sizeof(host), &port) < 0) {
            state_write("error\tbad --raop address");
            return 1;
        }
        snprintf(d.proto, sizeof(d.proto), "airplay");
        snprintf(d.name, sizeof(d.name), "AirPlay test receiver");
        snprintf(d.host, sizeof(d.host), "%s", host);
        d.port = port;
        snprintf(d.meta, sizeof(d.meta), "cn=0;et=0");
    } else if (cast) {
        char host[64]; int port;
        memset(&d, 0, sizeof(d));
        if (split_hostport(cast, host, sizeof(host), &port) < 0) {
            state_write("error\tbad --cast address");
            return 1;
        }
        snprintf(d.proto, sizeof(d.proto), "cast");
        snprintf(d.name, sizeof(d.name), "Cast test receiver");
        snprintf(d.host, sizeof(d.host), "%s", host);
        d.port = port;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    unlink(PID_FILE);
    FILE *pf = fopen(PID_FILE, "we");
    if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }
    state_write("connecting\t%s\t%s", d.proto, d.name);

    /* The tap socket exists only while a sender runs; the preload shim sends
     * to it opportunistically and never blocks when it is absent. */
    int tap_fd = -1;
    if (!test_tone) {
        tap_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (tap_fd >= 0) {
            struct sockaddr_un sa_un;
            unlink(TAP_SOCKET);
            memset(&sa_un, 0, sizeof(sa_un));
            sa_un.sun_family = AF_UNIX;
            snprintf(sa_un.sun_path, sizeof(sa_un.sun_path), "%s", TAP_SOCKET);
            if (bind(tap_fd, (struct sockaddr *)&sa_un, sizeof(sa_un)) < 0) {
                close(tap_fd);
                tap_fd = -1;
            } else {
                chmod(TAP_SOCKET, 0666);
            }
        }
    }

    pthread_t sender;
    if (pthread_create(&sender, NULL, sender_thread, &d) != 0) {
        state_error("cannot start the sender");
        if (tap_fd >= 0) { close(tap_fd); unlink(TAP_SOCKET); }
        return 1;
    }

    if (test_tone) {
        uint8_t pcm[1408];
        double phase = 0;
        while (!g_stop) {
            for (int i = 0; i < 352; i++) {
                int16_t s = (int16_t)(sin(phase) * 6000);
                memcpy(pcm + i * 4, &s, 2);
                memcpy(pcm + i * 4 + 2, &s, 2);
                phase += 2 * 3.141592653589793 * 440 / 44100;
                if (phase > 2 * 3.141592653589793)
                    phase -= 2 * 3.141592653589793;
            }
            ring_write(pcm, sizeof(pcm));
            sleep_ms(8);
        }
    } else if (tap_fd >= 0) {
        while (!g_stop) {
            struct pollfd pfd = { .fd = tap_fd, .events = POLLIN };
            if (poll(&pfd, 1, 200) <= 0)
                continue;
            uint8_t buf[65536];
            ssize_t n = recv(tap_fd, buf, sizeof(buf), 0);
            if (n < (ssize_t)sizeof(struct tap_header))
                continue;
            struct tap_header h;
            memcpy(&h, buf, sizeof(h));
            if (h.magic != TAP_MAGIC || h.rate != 44100 || h.channels != 2 ||
                h.format != 0 || h.frames == 0 || h.frames > TAP_FRAMES)
                continue;
            size_t bytes = (size_t)h.frames * 4;
            if ((size_t)n < sizeof(h) + bytes)
                continue;
            ring_write(buf + sizeof(h), bytes);
        }
    }

    pthread_join(sender, NULL);
    if (tap_fd >= 0) { close(tap_fd); unlink(TAP_SOCKET); }
    unlink(PID_FILE);
    if (!g_state_reason[0] || strncmp(g_state_reason, "error", 5))
        state_write("idle");
    return 0;
}
