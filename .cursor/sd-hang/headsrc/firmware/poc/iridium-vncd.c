/*
 * iridium-vncd - zero-overhead on-demand VNC listener and auto-switch proxy
 * for Iridium.
 *
 * Keeps TCP port 5900 open at ~0% CPU even when the LXDE desktop and x11vnc
 * are stopped. An incoming VNC client is checked against /data/iridium/vnc-off;
 * if VNC is allowed:
 *   0. While x11vnc is not running, the listener sends the RFB greeting itself
 *      and acts only once the client answers with its RFB version, so a port
 *      scan or any stray connection never stops the player.
 *   1. If x11vnc is already listening on 127.0.0.1:5901, proxies straight in.
 *   2. Otherwise writes /run/iridium/vnc-ondemand and /data/podium/next-mode
 *      ("desktop-vnc"), stops any safe running player process (podium-emulator,
 *      runner-y2, podium-reborn, aplay — never touching USB/radio/platform
 *      daemons), sends SIGUSR1 to podium-conduit, waits for 127.0.0.1:5901 to
 *      accept, and relays the VNC RFB stream cleanly.
 *
 * Options (for hardware defaults or isolated host testing):
 *   --listen PORT        Public TCP port to bind (default: 5900)
 *   --target PORT        Localhost x11vnc port (default: 5901)
 *   --state DIR          State directory containing vnc-off (default: /data/iridium)
 *   --run DIR            Runtime directory for vnc-ondemand (default: /run/iridium)
 *   --next-mode PATH     Conduit mode handoff file (default: /data/podium/next-mode)
 *   --conduit-pid PATH   Conduit PID file (default: /run/podium-conduit.pid)
 *   --no-stop-guest      Do not signal emulator/player processes (host tests)
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t stop_req;

static void on_stop(int sig)
{
    (void)sig;
    stop_req = 1;
}

static void on_chld(int sig)
{
    (void)sig;
    int saved = errno;
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
    errno = saved;
}

/* Create directory path components if absent (0755). */
static void mkdir_p(const char *dir)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

/* Write a short string atomically via temporary file + rename. */
static int write_text(const char *path, const char *text)
{
    char dir[512], tmp[560];
    snprintf(dir, sizeof(dir), "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) {
        *sl = 0;
        mkdir_p(dir);
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    size_t len = strlen(text), off = 0;
    while (off < len) {
        ssize_t w = write(fd, text + off, len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); unlink(tmp); return -1; }
        off += (size_t)w;
    }
    fsync(fd);
    if (close(fd) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* Non-blocking / bounded local TCP connect to 127.0.0.1:port. */
static int connect_local(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons((uint16_t)port);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0)
        return fd;
    close(fd);
    return -1;
}

/* Read /proc/<pid>/comm (truncated, newline-stripped) and signal exact matches. */
static void signal_proc_by_comm(const char *name, int sig)
{
    DIR *d = opendir("/proc");
    if (!d) return;
    struct dirent *e;
    pid_t self = getpid();
    while ((e = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)e->d_name[0]))
            continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid <= 1 || pid == self)
            continue;
        char path[64], comm[64];
        snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ssize_t n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n <= 0) continue;
        comm[n] = 0;
        comm[strcspn(comm, "\r\n")] = 0;
        if (strcmp(comm, name) == 0)
            kill(pid, sig);
    }
    closedir(d);
}

/* Signal podium-conduit with SIGUSR1 via its PID file or /proc fallback. */
static void wake_conduit(const char *pid_file)
{
    int signaled = 0;
    FILE *f = fopen(pid_file, "re");
    if (f) {
        long pid = 0;
        if (fscanf(f, "%ld", &pid) == 1 && pid > 1) {
            if (kill((pid_t)pid, SIGUSR1) == 0)
                signaled = 1;
        }
        fclose(f);
    }
    if (!signaled)
        signal_proc_by_comm("podium-conduit", SIGUSR1);
}

/* Safely stop active guest runtimes (never USB, radio, or platform daemons). */
static void stop_guest_runtimes(void)
{
    static const char *const safe_stop[] = {
        "podium-emulator",
        "runner-y2",
        "podium-reborn",
        "aplay",
        NULL
    };
    for (int i = 0; safe_stop[i]; i++)
        signal_proc_by_comm(safe_stop[i], SIGTERM);
}

/* Write all bytes in buf[0..n) to fd, handling EINTR and partial writes. */
static int write_all_fd(int fd, const uint8_t *buf, size_t n)
{
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, buf + off, n - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        off += (size_t)w;
    }
    return 0;
}

/* Read exactly n bytes from fd within ms milliseconds in total. Returns 0 when
 * all n bytes arrived, -1 on a timeout, an error or the peer closing. */
static int read_full_timeout(int fd, uint8_t *buf, size_t n, int ms)
{
    size_t off = 0;
    while (off < n) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int rc = poll(&p, 1, ms);
        if (rc < 0 && errno == EINTR) continue;
        if (rc <= 0) return -1;
        ssize_t r = read(fd, buf + off, n - off);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        off += (size_t)r;
        ms = ms > 250 ? ms - 250 : 250;   /* coarse budget: a viewer answers at once */
    }
    return 0;
}

/* RFB ProtocolVersion: the server speaks first with these 12 bytes and a VNC
 * viewer answers with its own 12 ("RFB 003.00x\n"). A port scan, a router's
 * device probe or any other stray TCP connection sends nothing, so only a
 * viewer's answer may stop the guest and start the desktop. */
#define RFB_VERSION     "RFB 003.008\n"
#define RFB_VERSION_LEN 12
#define RFB_ANSWER_MS   10000

/* Greet a new client as the RFB server would and wait for its version reply.
 * Returns 0 and fills answer[12] when the client is a VNC viewer; -1 for
 * anything else (no answer within RFB_ANSWER_MS, a hang-up, other bytes).
 * Changes no player state. */
static int rfb_client_hello(int cfd, uint8_t answer[RFB_VERSION_LEN])
{
    if (write_all_fd(cfd, (const uint8_t *)RFB_VERSION, RFB_VERSION_LEN) != 0)
        return -1;
    if (read_full_timeout(cfd, answer, RFB_VERSION_LEN, RFB_ANSWER_MS) != 0)
        return -1;
    if (memcmp(answer, "RFB 003.", 8) != 0 || answer[RFB_VERSION_LEN - 1] != '\n')
        return -1;
    return 0;
}

/* Finish the version exchange with x11vnc on behalf of a client that already
 * answered our greeting: drop x11vnc's own 12-byte greeting (the client has
 * had one) and pass on the client's answer. Both offer 3.8, so the answer the
 * client chose for ours is valid for x11vnc too. Returns 0 on success. */
static int rfb_server_hello(int tfd, const uint8_t answer[RFB_VERSION_LEN])
{
    uint8_t greeting[RFB_VERSION_LEN];
    if (read_full_timeout(tfd, greeting, RFB_VERSION_LEN, 5000) != 0 ||
        memcmp(greeting, "RFB ", 4) != 0)
        return -1;
    return write_all_fd(tfd, answer, RFB_VERSION_LEN);
}

/* Bidirectional poll() proxy between VNC client cfd and local x11vnc tfd. */
static void proxy_loop(int cfd, int tfd)
{
    uint8_t buf[32768];
    struct pollfd pf[2];

    for (;;) {
        pf[0].fd = cfd; pf[0].events = POLLIN; pf[0].revents = 0;
        pf[1].fd = tfd; pf[1].events = POLLIN; pf[1].revents = 0;
        int rc = poll(pf, 2, 60000);
        if (rc < 0 && errno == EINTR) continue;
        if (rc < 0) break;
        for (int i = 0; i < 2; i++) {
            if (pf[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if (!(pf[i].revents & POLLIN))
                    return;
            }
            if (pf[i].revents & POLLIN) {
                ssize_t n = read(pf[i].fd, buf, sizeof(buf));
                if (n <= 0)
                    return;
                int dst = (i == 0) ? tfd : cfd;
                if (write_all_fd(dst, buf, (size_t)n) != 0)
                    return;
            }
        }
    }
}

int main(int argc, char **argv)
{
    int listen_port = 5900, target_port = 5901, no_stop_guest = 0;
    const char *state_dir = "/data/iridium";
    const char *run_dir = "/run/iridium";
    const char *next_mode = "/data/podium/next-mode";
    const char *conduit_pid = "/run/podium-conduit.pid";

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--listen") && i + 1 < argc) listen_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) target_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) state_dir = argv[++i];
        else if (!strcmp(argv[i], "--run") && i + 1 < argc) run_dir = argv[++i];
        else if (!strcmp(argv[i], "--next-mode") && i + 1 < argc) next_mode = argv[++i];
        else if (!strcmp(argv[i], "--conduit-pid") && i + 1 < argc) conduit_pid = argv[++i];
        else if (!strcmp(argv[i], "--no-stop-guest")) no_stop_guest = 1;
        else {
            fprintf(stderr, "usage: %s [--listen PORT] [--target PORT] [--state DIR] "
                    "[--run DIR] [--next-mode PATH] [--conduit-pid PATH] [--no-stop-guest]\n", argv[0]);
            return 2;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    struct sigaction sc;
    memset(&sc, 0, sizeof(sc));
    sc.sa_handler = on_chld;
    sc.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sc, NULL);

    int lfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (lfd < 0) {
        perror("iridium-vncd: socket");
        return 1;
    }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)listen_port);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 8) != 0) {
        perror("iridium-vncd: bind/listen");
        close(lfd);
        return 1;
    }

    char vnc_off_path[512], ondemand_path[512];
    snprintf(vnc_off_path, sizeof(vnc_off_path), "%s/vnc-off", state_dir);
    snprintf(ondemand_path, sizeof(ondemand_path), "%s/vnc-ondemand", run_dir);

    while (!stop_req) {
        struct pollfd pfd = { .fd = lfd, .events = POLLIN };
        int pr = poll(&pfd, 1, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            continue;
        }
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

        if (access(vnc_off_path, F_OK) == 0) {
            close(cfd);
            continue;
        }

        int tfd = connect_local(target_port);
        if (tfd < 0) {
            /* Nothing is listening yet, so starting the desktop would stop the
             * guest: do it only for a client that speaks VNC. This loop
             * serves one client at a time, which is all the desktop takes. */
            uint8_t answer[RFB_VERSION_LEN];
            if (rfb_client_hello(cfd, answer) != 0) {
                close(cfd);
                continue;
            }
            /* Request desktop remote VNC session and wait up to 20s for x11vnc. */
            write_text(ondemand_path, "1\n");
            write_text(next_mode, "desktop-vnc\n");
            if (!no_stop_guest)
                stop_guest_runtimes();
            wake_conduit(conduit_pid);

            for (int step = 0; step < 134 && !stop_req; step++) {
                struct pollfd chk = { .fd = cfd, .events = POLLERR | POLLHUP };
                if (poll(&chk, 1, 0) > 0 && (chk.revents & (POLLERR | POLLHUP)))
                    break;
                usleep(150000);
                tfd = connect_local(target_port);
                if (tfd >= 0)
                    break;
            }
            if (tfd >= 0 && rfb_server_hello(tfd, answer) != 0) {
                close(tfd);
                tfd = -1;
            }
        }
        if (tfd < 0) {
            close(cfd);
            continue;
        }

        pid_t pid = fork();
        if (pid == 0) {
            close(lfd);
            proxy_loop(cfd, tfd);
            close(tfd);
            close(cfd);
            _exit(0);
        }
        close(cfd);
        close(tfd);
    }

    close(lfd);
    return 0;
}
