/*
 * iridium-uevent-wait — wait with zero idle CPU for a USB/power_supply kernel
 * uevent, or exit after timeout_ms.
 *
 * Used by podium-usbd in place of a fixed `sleep 1` so cable/charger/UDC
 * transitions wake the daemon immediately instead of waiting 1-3 seconds.
 *
 * Usage: iridium-uevent-wait [timeout_ms]
 * Returns 0 on matching uevent or timeout; 1 only if netlink cannot open.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/netlink.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* Return the current monotonic timestamp in milliseconds. */
static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

/* Return non-zero if a netlink uevent payload targets a USB/power subsystem. */
static int is_usb_uevent(const char *buf, ssize_t n)
{
    const char *p = buf;
    const char *end = buf + n;
    while (p < end) {
        if (strcmp(p, "SUBSYSTEM=power_supply") == 0 ||
            strcmp(p, "SUBSYSTEM=udc") == 0 ||
            strcmp(p, "SUBSYSTEM=usb") == 0 ||
            strcmp(p, "SUBSYSTEM=android_usb") == 0)
            return 1;
        size_t len = strlen(p);
        p += len + 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    int timeout_ms = (argc > 1) ? atoi(argv[1]) : 1000;
    if (timeout_ms < 0)
        timeout_ms = 0;

    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (fd < 0)
        return 1;

    struct sockaddr_nl sa;
    memset(&sa, 0, sizeof sa);
    sa.nl_family = AF_NETLINK;
    sa.nl_pid = (unsigned)getpid();
    sa.nl_groups = 1; /* kernel multicast group */
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return 1;
    }

    long long deadline = mono_ms() + timeout_ms;
    char buf[4096];
    for (;;) {
        long long rem = deadline - mono_ms();
        if (rem <= 0)
            break;
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int pr = poll(&pfd, 1, (int)rem);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pr == 0)
            break;
        ssize_t n = recv(fd, buf, sizeof buf - 1, MSG_DONTWAIT);
        if (n > 0) {
            buf[n] = '\0';
            if (is_usb_uevent(buf, n))
                break;
        }
    }
    close(fd);
    return 0;
}
