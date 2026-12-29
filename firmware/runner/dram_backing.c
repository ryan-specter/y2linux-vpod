/* Guest DRAM backing selection. The contract and the reasoning are in
 * dram_backing.h; this file opens one mechanism and logs it.
 *
 * Why an anonymous mapping is not offered: DRAM is mapped at several guest
 * addresses, and only an fd-backed object can be mapped more than once.
 * MAP_ANONYMOUS memory is RAM, but a second mmap of it would be unrelated
 * zero pages, so it cannot hold aliased DRAM. DRAM_BACKING=anon is refused
 * with that reason; the host test still proves the primitive itself is RAM.
 */
#define _GNU_SOURCE
#include "dram_backing.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001u             /* close-on-exec for memfd_create */
#endif

/* /dev/ashmem's interface (AOSP uapi/linux/ashmem.h). The cross sysroot
 * ships no such header, so the two ioctls are defined here; their numbers
 * are part of that kernel ABI, not of a C library. The type byte is
 * __ASHMEMIOC, 0x77, not the character 'a'. */
#define ASHMEM_NAME_LEN 256
#define ASHMEM_IOC 0x77
#ifndef ASHMEM_SET_NAME
#define ASHMEM_SET_NAME _IOW(ASHMEM_IOC, 1, char[ASHMEM_NAME_LEN])
#endif
#ifndef ASHMEM_SET_SIZE
#define ASHMEM_SET_SIZE _IOW(ASHMEM_IOC, 3, size_t)
#endif

/* Append `reason` to why[] with a separator, never overrunning it. */
static void append_reason(char *why, size_t why_len, const char *reason) {
    size_t used = strlen(why);
    if (used >= why_len - 1) return;
    snprintf(why + used, why_len - used, "%s%s", used ? "; " : "", reason);
}

/* Create an unnamed RAM file of `size` bytes. Returns the fd, or -1 with a
 * reason in why[]. */
static int open_memfd(uint64_t size, char *why, size_t why_len) {
#if defined(__linux__) && !defined(__ANDROID__)
    int fd = memfd_create("guest-dram", MFD_CLOEXEC);
    if (fd < 0) {
        snprintf(why, why_len, "memfd: %s", strerror(errno));
        return -1;
    }
    if (ftruncate(fd, (off_t)size) != 0) {
        int e = errno;
        close(fd);
        snprintf(why, why_len, "memfd: ftruncate: %s", strerror(e));
        return -1;
    }
    return fd;
#else
    (void)size;
    snprintf(why, why_len, "memfd: unavailable on this host");
    return -1;
#endif
}

/* Open the Android ashmem device with its size set. Returns the fd, or -1
 * with a reason in why[]. */
static int open_ashmem(uint64_t size, char *why, size_t why_len) {
    int fd = open("/dev/ashmem", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        snprintf(why, why_len, "ashmem: %s", strerror(errno));
        return -1;
    }
    char name[ASHMEM_NAME_LEN] = "guest-dram";
    if (ioctl(fd, ASHMEM_SET_NAME, name) != 0 || ioctl(fd, ASHMEM_SET_SIZE, (size_t)size) != 0) {
        int e = errno;
        close(fd);
        snprintf(why, why_len, "ashmem: ioctl: %s", strerror(e));
        return -1;
    }
    return fd;
}

/* Record a successful RAM open and print the stable markers the deploy
 * script and the host test read. */
static int opened_ram(struct dram_backing *b, int fd, enum dram_backing_kind kind, uint64_t size) {
    b->fd = fd;
    b->ram = 1;
    b->kind = kind;
    fprintf(stderr, "DRAM_BACKING_OK %s\n", dram_backing_name(kind));
    fprintf(stderr, "loader: guest DRAM is %llu MB of RAM (%s)\n",
            (unsigned long long)(size >> 20), dram_backing_name(kind));
    return 0;
}

const char *dram_backing_name(enum dram_backing_kind kind) {
    switch (kind) {
    case DRAM_BACKING_MEMFD: return "memfd";
    case DRAM_BACKING_ASHMEM: return "ashmem";
    case DRAM_BACKING_FILE: return "file";
    default: return "none";
    }
}

int dram_backing_open(struct dram_backing *b, uint64_t size, const char *file_path) {
    const char *forced = getenv("DRAM_BACKING");
    const char *file_env = getenv("DRAM_FILE");
    int want_file = (file_env && *file_env && atoi(file_env) != 0) ||
                    (forced && !strcmp(forced, "file"));
    char why[256] = "";

    memset(b, 0, sizeof *b);
    b->fd = -1;
    b->kind = DRAM_BACKING_NONE;

    /* The file is the A/B path only: say so every time it is chosen. */
    if (want_file) {
        int fd = open(file_path, O_RDWR | O_CREAT, 0600);
        if (fd < 0 || ftruncate(fd, (off_t)size) != 0) {
            int e = errno;
            if (fd >= 0) close(fd);
            fprintf(stderr, "loader: cannot open the A/B DRAM file %s: %s\n", file_path, strerror(e));
            return -1;
        }
        b->fd = fd;
        b->ram = 0;
        b->kind = DRAM_BACKING_FILE;
        fprintf(stderr, "DRAM_BACKING_OK file\n");
        fprintf(stderr, "loader: guest DRAM is the file %s (DRAM_FILE=1: A/B measurement only, "
                        "it stalls on flash write-back)\n", file_path);
        return 0;
    }

    if (forced && !strcmp(forced, "anon")) {
        fprintf(stderr, "loader: DRAM_BACKING=anon refused: an anonymous mapping cannot be "
                        "mapped at a second alias, so the guest's DRAM aliases would not share bytes\n");
        return -1;
    }
    if (forced && strcmp(forced, "memfd") && strcmp(forced, "ashmem") && strcmp(forced, "none")) {
        fprintf(stderr, "loader: DRAM_BACKING=%s is not a mechanism (memfd, ashmem, none, file)\n", forced);
        return -1;
    }

    int try_memfd = !forced || !strcmp(forced, "memfd");
    int try_ashmem = !forced || !strcmp(forced, "ashmem");
    if (forced && !strcmp(forced, "none")) {
        try_memfd = try_ashmem = 0;
        append_reason(why, sizeof why, "both mechanisms disabled by DRAM_BACKING=none");
    }
    if (try_memfd) {
        char reason[128] = "";
        int fd = open_memfd(size, reason, sizeof reason);
        if (fd >= 0) return opened_ram(b, fd, DRAM_BACKING_MEMFD, size);
        append_reason(why, sizeof why, reason);
    }
    if (try_ashmem) {
        char reason[128] = "";
        int fd = open_ashmem(size, reason, sizeof reason);
        if (fd >= 0) return opened_ram(b, fd, DRAM_BACKING_ASHMEM, size);
        append_reason(why, sizeof why, reason);
    }

    /* No RAM mechanism: refuse to start on the card. The full reason names
     * every mechanism that was tried, so a device log explains the refusal
     * without a second run. */
    fprintf(stderr, "loader: no RAM backing for guest DRAM: %s\n", why[0] ? why : "no mechanism available");
    fprintf(stderr, "loader: not falling back to the flash-backed file; "
                    "DRAM_FILE=1 is the A/B escape hatch only\n");
    return -1;
}
