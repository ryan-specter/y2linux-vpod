/*
 * podium-radio-ctl.c — Y1 client for the InniLib radio daemon.
 *
 * The Y1 has no BlueZ, BlueALSA, amixer or arecord. The inni-pcm-sink
 * --radio-daemon process owns Bluetooth, the FM tuner and the audio route,
 * and answers the podium-radio-ctl protocol on a UNIX socket. This helper
 * forwards one command, starts the daemon when needed, and relays the reply.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/types.h>
#include <unistd.h>

#define VPOD_ROOT_DEFAULT "/mnt/sdcard/.vpod"
#define VPOD_RUN_DEFAULT "/tmp/vpod"

static const char *vpod_root(void)
{
    const char *env = getenv("PODIUM_DATA_DIR");
    return (env && *env) ? env : VPOD_ROOT_DEFAULT;
}

static void sock_path(char *out, size_t size)
{
    const char *env = getenv("PODIUM_RADIO_SOCK");
    if (env && *env) {
        snprintf(out, size, "%s", env);
        return;
    }
    env = getenv("PODIUM_RUN_DIR");
    if (!env || !*env)
        env = VPOD_RUN_DEFAULT;
    snprintf(out, size, "%s/radio.sock", env);
}

static int connect_daemon(const char *path)
{
    struct sockaddr_un addr;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void start_daemon(void)
{
    char link[512], exe[512], root[512], logs[512], logpath[512], run[512];

    snprintf(root, sizeof root, "%s", vpod_root());
    mkdir(root, 0777);
    snprintf(logs, sizeof logs, "%s/logs", root);
    mkdir(logs, 0777);
    snprintf(logpath, sizeof logpath, "%s/logs/radio-daemon.log", root);

    const char *env = getenv("PODIUM_RUN_DIR");
    if (!env || !*env)
        env = VPOD_RUN_DEFAULT;
    snprintf(run, sizeof run, "%s", env);
    mkdir(run, 0777);

    ssize_t n = readlink("/proc/self/exe", link, sizeof link - 1);
    if (n > 0) {
        link[n] = 0;
        char *slash = strrchr(link, '/');
        if (slash) {
            *slash = 0;
            snprintf(exe, sizeof exe, "%s/inni-pcm-sink", link);
        } else {
            snprintf(exe, sizeof exe, "%s/bin/inni-pcm-sink", root);
        }
    } else {
        snprintf(exe, sizeof exe, "%s/bin/inni-pcm-sink", root);
    }

    pid_t pid = fork();
    if (pid != 0)
        return;
    setsid();
    int lf = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (lf >= 0) {
        dup2(lf, STDIN_FILENO);
        dup2(lf, STDOUT_FILENO);
        dup2(lf, STDERR_FILENO);
        if (lf > 2)
            close(lf);
    } else {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            if (dn > 2)
                close(dn);
        }
    }
    execl(exe, "inni-pcm-sink", "--radio-daemon", (char *)NULL);
    _exit(127);
}

int main(int argc, char **argv)
{
    char request[1024];
    size_t len = 0;

    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) {
        fputs("error\tmissing command\n", stdout);
        return 1;
    }
    for (int i = 1; i < argc && len + 4 < sizeof request; i++) {
        if (i > 1)
            request[len++] = '\t';
        for (const char *p = argv[i]; *p && len + 4 < sizeof request; p++) {
            char c = *p;
            if (c == '\t' || c == '\r' || c == '\n')
                c = ' ';
            request[len++] = c;
        }
    }
    request[len++] = '\n';
    request[len] = 0;

    char path[512];
    sock_path(path, sizeof path);
    int fd = connect_daemon(path);
    if (fd < 0) {
        start_daemon();
        for (int i = 0; i < 40 && fd < 0; i++) {
            usleep(50000);
            fd = connect_daemon(path);
        }
    }
    if (fd < 0) {
        fputs("error\tThe radio service is not available\n", stdout);
        return 1;
    }

    size_t sent = 0;
    while (sent < len) {
        ssize_t w = send(fd, request + sent, len - sent, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        sent += (size_t)w;
    }
    /* Do not half-close: the daemon peeks for EOF to notice a cancelled
     * client, and keeps its own side open while it is still working. */
    bool saw_error = false;
    char line[32];
    size_t line_len = 0;
    char buf[2048];
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof buf, 0);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (r == 0)
            break;
        for (ssize_t i = 0; i < r; i++) {
            char c = buf[i];
            if (c == '\n') {
                line[line_len] = 0;
                if (!strncmp(line, "error\t", 6) || !strcmp(line, "error"))
                    saw_error = true;
                line_len = 0;
            } else if (line_len + 1 < sizeof line) {
                line[line_len++] = c;
            }
        }
        size_t off = 0;
        while (off < (size_t)r) {
            ssize_t w = write(STDOUT_FILENO, buf + off, (size_t)r - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            off += (size_t)w;
        }
    }
    close(fd);
    /* Several read verbs (bt-list, fm-stations, wireless-cached) answer
     * with no lines when there is nothing to list, matching the Y2 helper. */
    return saw_error ? 1 : 0;
}
