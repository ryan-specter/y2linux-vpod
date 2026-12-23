#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <libgen.h>
#include <limits.h>
int main(int argc, char **argv) {
    char path[PATH_MAX], real[PATH_MAX], p[PATH_MAX];
    if (argc != 2) return 2;
    snprintf(path, sizeof path, "/sys/block/%s/device", argv[1]);
    if (!realpath(path, real)) { perror("realpath"); return 1; }
    char *dir = real;
    int bus = -1, devn = -1;
    for (int i = 0; i < 12; i++) {
        char f[PATH_MAX], b[32];
        snprintf(f, sizeof f, "%s/busnum", dir);
        FILE *fp = fopen(f, "r"); if (fp) { if (fgets(b, sizeof b, fp)) bus = atoi(b); fclose(fp); }
        snprintf(f, sizeof f, "%s/devnum", dir);
        fp = fopen(f, "r"); if (fp) { if (fgets(b, sizeof b, fp)) devn = atoi(b); fclose(fp); }
        if (bus > 0 && devn > 0) break;
        snprintf(p, sizeof p, "%s/..", dir);
        if (!realpath(p, real)) break;
        if (strcmp(real, dir) == 0) break;
        dir = real;
    }
    if (bus <= 0 || devn <= 0) { fprintf(stderr, "no usb bus/dev\n"); return 1; }
    snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d", bus, devn);
    int fd = open(p, O_RDWR);
    if (fd < 0) { perror(p); return 1; }
    int r = ioctl(fd, 0x5514u, 0); /* USBDEVFS_RESET */
    if (r < 0) { perror("USBDEVFS_RESET"); close(fd); return 1; }
    close(fd);
    printf("reset %s (%03d/%03d) ok\n", argv[1], bus, devn);
    return 0;
}
