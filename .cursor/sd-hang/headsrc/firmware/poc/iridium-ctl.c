/*
 * iridium-ctl - unprivileged desktop client for iridium-ctld.
 *
 * Connects to /run/iridium/ctl.sock (or IRIDIUM_CTL_SOCK), serializes command
 * arguments separated by ASCII TAB, prints the daemon's response to stdout,
 * and exits 0 unless the socket is unreachable or the response reports error\t.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define DEFAULT_SOCK "/run/iridium/ctl.sock"

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s VERB [ARG...]\n", argv[0]);
        return 2;
    }
    const char *sock = getenv("IRIDIUM_CTL_SOCK");
    if (!sock || !sock[0]) sock = DEFAULT_SOCK;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { perror("iridium-ctl"); return 1; }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock) >= sizeof(addr.sun_path)) {
        fprintf(stderr, "iridium-ctl: socket path too long\n");
        close(fd);
        return 1;
    }
    strcpy(addr.sun_path, sock);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "error\tcontrol daemon unavailable (%s)\n", strerror(errno));
        close(fd);
        return 1;
    }

    char line[4096];
    size_t pos = 0;
    for (int i = 1; i < argc; i++) {
        if (i > 1 && pos + 1 < sizeof(line)) line[pos++] = '\t';
        for (const char *p = argv[i]; *p && pos + 2 < sizeof(line); p++) {
            /* Strip tabs/newlines from arguments so protocol framing stays exact. */
            line[pos++] = (*p == '\t' || *p == '\n' || *p == '\r') ? ' ' : *p;
        }
    }
    line[pos++] = '\n';
    size_t off = 0;
    while (off < pos) {
        ssize_t w = write(fd, line + off, pos - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); return 1; }
        off += (size_t)w;
    }
    shutdown(fd, SHUT_WR);

    int failed = 0;
    char head[16] = "";
    size_t head_len = 0;
    for (;;) {
        char buf[2048];
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        if (head_len < 6) {
            size_t cp = (size_t)r;
            if (cp > 6 - head_len) cp = 6 - head_len;
            memcpy(head + head_len, buf, cp);
            head_len += cp;
            head[head_len] = 0;
        }
        fwrite(buf, 1, (size_t)r, stdout);
    }
    close(fd);
    if (!strncmp(head, "error\t", 6))
        failed = 1;
    return failed ? 1 : 0;
}
