/* Host-only measurement helper for Y2 RAM, eMMC and microSD.
 * Reads only. Optional write path must be a caller-named scratch file.
 * Not a product binary. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void die(const char *what)
{
    fprintf(stderr, "bench: %s: %s\n", what, strerror(errno));
    exit(1);
}

static uint32_t xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int open_ro(const char *path, int direct)
{
    int flags = O_RDONLY;
#ifdef O_DIRECT
    if (direct)
        flags |= O_DIRECT;
#endif
    int fd = open(path, flags);
    if (fd < 0)
        die(path);
    return fd;
}

static void memcpy_bench(size_t bytes, int loops)
{
    uint8_t *a = malloc(bytes);
    uint8_t *b = malloc(bytes);
    if (!a || !b)
        die("malloc memcpy");
    memset(a, 0x5a, bytes);
    memset(b, 0, bytes);
    volatile uint8_t sink = 0;
    double t0 = now_s();
    for (int i = 0; i < loops; i++) {
        memcpy(b, a, bytes);
        sink ^= b[0] ^ b[bytes - 1];
    }
    double dt = now_s() - t0;
    double mb = (double)bytes * (double)loops / (1024.0 * 1024.0);
    printf("RESULT ram_memcpy bytes=%zu loops=%d sec=%.6f MiBps=%.2f sink=%u\n",
           bytes, loops, dt, mb / dt, (unsigned)sink);
    free(a);
    free(b);
}

static void seq_read(const char *path, int direct, size_t bs, size_t bytes, off_t skip)
{
    int fd = open_ro(path, direct);
    void *buf = NULL;
    if (posix_memalign(&buf, 4096, bs) != 0)
        die("memalign");
    if (lseek(fd, skip, SEEK_SET) < 0)
        die("lseek");
    size_t got = 0;
    double t0 = now_s();
    while (got < bytes) {
        ssize_t n = read(fd, buf, bs);
        if (n < 0)
            die("read");
        if (n == 0)
            break;
        got += (size_t)n;
    }
    double dt = now_s() - t0;
    double mb = (double)got / (1024.0 * 1024.0);
    printf("RESULT seq path=%s direct=%d bs=%zu skip=%lld bytes=%zu sec=%.6f MiBps=%.2f\n",
           path, direct, bs, (long long)skip, got, dt, dt > 0 ? mb / dt : 0);
    free(buf);
    close(fd);
}

static void rand4k(const char *path, int direct, int ops, off_t span)
{
    int fd = open_ro(path, direct);
    void *buf = NULL;
    if (posix_memalign(&buf, 4096, 4096) != 0)
        die("memalign");
    struct stat st;
    if (fstat(fd, &st) != 0)
        die("fstat");
    off_t limit = span;
    if (S_ISREG(st.st_mode) && st.st_size > 4096)
        limit = st.st_size;
    if (limit < 8192)
        limit = 8192;
    uint32_t rng = 0xC0FFEEu;
    double t0 = now_s();
    int done = 0;
    for (int i = 0; i < ops; i++) {
        off_t off = (off_t)(xorshift32(&rng) % (uint32_t)((limit / 4096) - 1)) * 4096;
        if (lseek(fd, off, SEEK_SET) < 0)
            die("lseek rand");
        ssize_t n = read(fd, buf, 4096);
        if (n != 4096)
            die("rand read");
        done++;
    }
    double dt = now_s() - t0;
    printf("RESULT rand4k path=%s direct=%d ops=%d sec=%.6f iops=%.1f MiBps=%.2f\n",
           path, direct, done, dt, done / dt, (done * 4096.0 / (1024.0 * 1024.0)) / dt);
    free(buf);
    close(fd);
}

static void write_scratch(const char *path, size_t bytes)
{
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0)
        die(path);
    void *buf = NULL;
    if (posix_memalign(&buf, 4096, 1024 * 1024) != 0)
        die("memalign");
    memset(buf, 0xa5, 1024 * 1024);
    size_t put = 0;
    double t0 = now_s();
    while (put < bytes) {
        size_t chunk = bytes - put;
        if (chunk > 1024 * 1024)
            chunk = 1024 * 1024;
        ssize_t n = write(fd, buf, chunk);
        if (n < 0)
            die("write");
        put += (size_t)n;
    }
    if (fsync(fd) != 0)
        die("fsync");
    double dt = now_s() - t0;
    printf("RESULT write path=%s bytes=%zu sec=%.6f MiBps=%.2f\n",
           path, put, dt, (put / (1024.0 * 1024.0)) / dt);
    free(buf);
    close(fd);
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t ua = *(const uint64_t *)a;
    uint64_t ub = *(const uint64_t *)b;
    return (ua > ub) - (ua < ub);
}

static void rand4kw(const char *path, int direct, int sync_each, int ops, off_t span)
{
    int flags = O_CREAT | O_RDWR;
#ifdef O_DIRECT
    if (direct)
        flags |= O_DIRECT;
#endif
    int fd = open(path, flags, 0644);
    if (fd < 0)
        die(path);
    void *buf = NULL;
    if (posix_memalign(&buf, 4096, 4096) != 0)
        die("memalign");
    memset(buf, 0x5c, 4096);
    if (span < 65536)
        span = 65536;
    /* Pre-extend scratch file once with buffered writes so O_DIRECT overwrites cleanly. */
    struct stat st;
    if (fstat(fd, &st) != 0)
        die("fstat");
    if (st.st_size < span) {
        int init_fd = open(path, O_WRONLY, 0644);
        if (init_fd < 0)
            die(path);
        void *z = calloc(1, 65536);
        if (!z)
            die("calloc");
        for (off_t off = st.st_size; off < span; off += 65536) {
            size_t chunk = (size_t)(span - off > 65536 ? 65536 : span - off);
            if (pwrite(init_fd, z, chunk, off) != (ssize_t)chunk)
                die("prealloc");
        }
        fsync(init_fd);
        free(z);
        close(init_fd);
    }
    uint64_t *lats = malloc((size_t)ops * sizeof(*lats));
    if (!lats)
        die("malloc lats");
    uint32_t rng = 0xDEADBEEFu;
    uint32_t blocks = (uint32_t)(span / 4096);
    uint64_t t0 = now_ns();
    for (int i = 0; i < ops; i++) {
        off_t off = (off_t)(xorshift32(&rng) % (blocks - 1u)) * 4096;
        uint64_t o0 = now_ns();
        if (pwrite(fd, buf, 4096, off) != 4096)
            die("pwrite4k");
        if (sync_each && fdatasync(fd) != 0)
            die("fdatasync4k");
        lats[i] = now_ns() - o0;
    }
    if (!sync_each && fdatasync(fd) != 0)
        die("fdatasync end");
    double dt = (double)(now_ns() - t0) / 1e9;
    qsort(lats, (size_t)ops, sizeof(*lats), cmp_u64);
    double avg_us = (dt * 1e6) / (double)ops;
    double p50_us = (double)lats[(ops * 50) / 100] / 1e3;
    double p95_us = (double)lats[(ops * 95) / 100] / 1e3;
    double max_us = (double)lats[ops - 1] / 1e3;
    printf("RESULT rand4kw path=%s direct=%d sync=%d ops=%d span_mib=%.1f sec=%.6f iops=%.1f MiBps=%.2f avg_us=%.1f p50_us=%.1f p95_us=%.1f max_us=%.1f\n",
           path, direct, sync_each, ops, (double)span / (1024.0 * 1024.0), dt,
           ops / dt, (ops * 4096.0 / (1024.0 * 1024.0)) / dt,
           avg_us, p50_us, p95_us, max_us);
    free(lats);
    free(buf);
    close(fd);
}

static void tierwb_bench(const char *path, int ops, int hot_slots)
{
    int fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0)
        die(path);
    size_t span = (size_t)hot_slots * 4096u;
    uint8_t *ram = calloc((size_t)hot_slots, 4096u);
    uint8_t *dirty = calloc((size_t)hot_slots, 1u);
    uint8_t *sec = malloc(4096u);
    if (!ram || !dirty || !sec)
        die("alloc tierwb");
    if (ftruncate(fd, (off_t)span) != 0)
        die("ftruncate");
    memset(sec, 0x33, 4096);

    /* Uncached synchronous writes: each write goes straight to storage + fdatasync. */
    uint32_t rng = 0x12345678u;
    uint64_t t0 = now_ns();
    for (int i = 0; i < ops; i++) {
        uint32_t slot = xorshift32(&rng) % (uint32_t)hot_slots;
        sec[0] = (uint8_t)i;
        if (pwrite(fd, sec, 4096, (off_t)slot * 4096) != 4096)
            die("sync pwrite");
        if (fdatasync(fd) != 0)
            die("sync fdatasync");
    }
    double sync_dt = (double)(now_ns() - t0) / 1e9;

    /* Tiered RAM write-back + coalesced final flush. */
    rng = 0x12345678u;
    t0 = now_ns();
    for (int i = 0; i < ops; i++) {
        uint32_t slot = xorshift32(&rng) % (uint32_t)hot_slots;
        sec[0] = (uint8_t)i;
        memcpy(ram + (size_t)slot * 4096u, sec, 4096u);
        dirty[slot] = 1;
    }
    double wb_ingest_dt = (double)(now_ns() - t0) / 1e9;
    int flushed = 0;
    for (int s = 0; s < hot_slots; s++) {
        if (!dirty[s])
            continue;
        if (pwrite(fd, ram + (size_t)s * 4096u, 4096, (off_t)s * 4096) != 4096)
            die("wb pwrite");
        flushed++;
    }
    if (fdatasync(fd) != 0)
        die("wb fdatasync");
    double wb_total_dt = (double)(now_ns() - t0) / 1e9;
    printf("RESULT tierwb path=%s ops=%d slots=%d sync_sec=%.6f sync_iops=%.1f wb_ingest_sec=%.6f wb_total_sec=%.6f flushed=%d speedup=%.1fx\n",
           path, ops, hot_slots, sync_dt, ops / sync_dt, wb_ingest_dt, wb_total_dt,
           flushed, sync_dt / (wb_total_dt > 0 ? wb_total_dt : 1e-9));
    free(sec);
    free(dirty);
    free(ram);
    close(fd);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: y2-storage-bench memcpy|seq|rand4k|rand4kw|write|tierwb ...\n");
        return 2;
    }
    if (!strcmp(argv[1], "memcpy") && argc == 4) {
        memcpy_bench((size_t)strtoul(argv[2], NULL, 0), atoi(argv[3]));
        return 0;
    }
    if (!strcmp(argv[1], "seq") && argc == 7) {
        seq_read(argv[2], atoi(argv[3]), (size_t)strtoul(argv[4], NULL, 0),
                 (size_t)strtoul(argv[5], NULL, 0), (off_t)strtoll(argv[6], NULL, 0));
        return 0;
    }
    if (!strcmp(argv[1], "rand4k") && argc == 5) {
        rand4k(argv[2], atoi(argv[3]), atoi(argv[4]), 256LL * 1024 * 1024);
        return 0;
    }
    if (!strcmp(argv[1], "rand4kw") && argc == 6) {
        rand4kw(argv[2], atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), 16LL * 1024 * 1024);
        return 0;
    }
    if (!strcmp(argv[1], "write") && argc == 4) {
        write_scratch(argv[2], (size_t)strtoul(argv[3], NULL, 0));
        return 0;
    }
    if (!strcmp(argv[1], "tierwb") && argc == 5) {
        tierwb_bench(argv[2], atoi(argv[3]), atoi(argv[4]));
        return 0;
    }
    fprintf(stderr, "bad args\n");
    return 2;
}
