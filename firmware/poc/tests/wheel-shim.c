/*
 * wheel-shim: drive the front end's real pad path from a file.
 *
 * The front end opens /dev/i2c-0 and reads the wheel controller's 9-byte
 * frame. This shim replaces only that open with /dev/null and answers the
 * frame from /tmp/wheel-mask (a decimal 15-bit pad mask). Everything after
 * the read is the production path: iwp_mask, iwp_position, iwp_read,
 * wheel_pad_poll, the guest pipe and the guest's own input handling.
 *
 * Build for the player:
 *   arm-linux-gnueabihf-gcc -shared -fPIC -O2 -o wheel-shim.so wheel-shim.c -ldl
 * Run:
 *   LD_PRELOAD=/tmp/wheel-shim.so /usr/bin/podium-emulator /dev/fb0
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int fake_fd = -1;
static int (*real_open)(const char *, int, ...);
static int (*real_open64)(const char *, int, ...);
static int (*real_close)(int);
static ssize_t (*real_read)(int, void *, size_t);
static ssize_t (*real_write)(int, const void *, size_t);
static int (*real_ioctl)(int, unsigned long, ...);

static int wheel_path(const char *path)
{
    return path && strcmp(path, "/dev/i2c-0") == 0;
}

static int do_open(const char *path, int flags, mode_t mode, int wide)
{
    if (!real_open)
        real_open = dlsym(RTLD_NEXT, "open");
    if (!real_open64)
        real_open64 = dlsym(RTLD_NEXT, "open64");
    if (wheel_path(path)) {
        fake_fd = real_open("/dev/null", O_RDWR);
        return fake_fd;
    }
    return wide ? real_open64(path, flags, mode) : real_open(path, flags, mode);
}

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    return do_open(path, flags, mode, 0);
}

int open64(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    return do_open(path, flags, mode, 1);
}

int ioctl(int fd, unsigned long req, ...)
{
    if (!real_ioctl)
        real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    if (fd == fake_fd)
        return 0;
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return real_ioctl(fd, req, arg);
}

ssize_t read(int fd, void *buf, size_t n)
{
    if (!real_read)
        real_read = dlsym(RTLD_NEXT, "read");
    if (fd == fake_fd) {
        unsigned char *b = buf;
        int mask = 0;
        FILE *f = fopen("/tmp/wheel-mask", "r");
        if (f) {
            if (fscanf(f, "%d", &mask) != 1)
                mask = 0;
            fclose(f);
        }
        memset(b, 0, n);
        b[0] = 0xaa;
        b[1] = 0x55;
        b[7] = (unsigned char)(mask & 0xff);
        b[8] = (unsigned char)((mask >> 8) & 0xff);
        return n >= 9 ? 9 : (ssize_t)n;
    }
    return real_read(fd, buf, n);
}

ssize_t write(int fd, const void *buf, size_t n)
{
    if (!real_write)
        real_write = dlsym(RTLD_NEXT, "write");
    if (fd == fake_fd)
        return (ssize_t)n;
    return real_write(fd, buf, n);
}

int close(int fd)
{
    if (!real_close)
        real_close = dlsym(RTLD_NEXT, "close");
    if (fd == fake_fd) {
        fake_fd = -1;
        return real_close(fd);
    }
    return real_close(fd);
}
