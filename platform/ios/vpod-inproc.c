/* Host side of vpod-inproc.h: runs the real runner inside the app process.
 *
 * The runner keeps its state in globals and expects the process to end with
 * it. build.sh links the runner's objects into one and moves their writable
 * globals to the sections __vpod_data and __vpod_bss. Before each run those
 * sections get their initial contents back, and after each run everything the
 * run allocated or opened is released. All of this happens on the one runner
 * thread, so the tables need no lock. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/getsect.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

extern int vpod_runner_main(int argc, char **argv);
extern void vdisk_close(void);

extern const struct mach_header_64 _mh_execute_header;

/* Header in front of every heap block of the run; 32 bytes keep 16-byte alignment. */
struct blk { struct blk *prev, *next; size_t n, pad; };
static struct blk *heap;
static void *pristine;
static jmp_buf leave;
static int status;

#define MAX_FD 4096
#define MAX_HELD 64
static unsigned char fds[MAX_FD];
static struct { void *p; size_t n; } maps[MAX_HELD];
static FILE *files[MAX_HELD];
static DIR *dirs[MAX_HELD];

/* Ends the current run with `code`; never ends the process. */
void vpod_ip_exit(int code) { status = code; longjmp(leave, 1); }

/* Refuses a call the host app must not make. */
int vpod_ip_refuse(void) { errno = EPERM; return -1; }

static void link_blk(struct blk *b, size_t n) {
    b->n = n; b->prev = NULL; b->next = heap;
    if (heap) heap->prev = b;
    heap = b;
}
static void unlink_blk(struct blk *b) {
    if (b->prev) b->prev->next = b->next; else heap = b->next;
    if (b->next) b->next->prev = b->prev;
}

/* malloc/calloc/realloc/free/strdup/asprintf whose blocks die with the run. */
void *vpod_ip_malloc(size_t n) {
    struct blk *b = n > SIZE_MAX - sizeof *b ? NULL : malloc(sizeof *b + n);
    if (!b) return NULL;
    link_blk(b, n);
    return b + 1;
}
void *vpod_ip_calloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX / size) return NULL;
    void *p = vpod_ip_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void vpod_ip_free(void *p) {
    if (!p) return;
    struct blk *b = (struct blk *)p - 1;
    unlink_blk(b);
    free(b);
}
void *vpod_ip_realloc(void *p, size_t n) {
    if (!p) return vpod_ip_malloc(n);
    struct blk *b = (struct blk *)p - 1;
    if (n > SIZE_MAX - sizeof *b) return NULL;
    unlink_blk(b);
    struct blk *nb = realloc(b, sizeof *b + n);
    if (!nb) { link_blk(b, b->n); return NULL; }
    link_blk(nb, n);
    return nb + 1;
}
char *vpod_ip_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = vpod_ip_malloc(n);
    return p ? memcpy(p, s, n) : NULL;
}
int vpod_ip_asprintf(char **out, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    *out = n < 0 ? NULL : vpod_ip_malloc((size_t)n + 1);
    if (*out) vsnprintf(*out, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return *out ? n : -1;
}

/* mmap that never replaces host memory and is undone after the run. */
void *vpod_ip_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    int i = 0;
    while (i < MAX_HELD && maps[i].p) i++;
    if ((flags & MAP_FIXED) || i == MAX_HELD) { errno = ENOMEM; return MAP_FAILED; }
    void *p = mmap(addr, len, prot, flags, fd, off);
    if (p != MAP_FAILED) { maps[i].p = p; maps[i].n = len; }
    return p;
}
int vpod_ip_munmap(void *addr, size_t len) {
    for (int i = 0; i < MAX_HELD; i++) if (maps[i].p == addr) maps[i].p = NULL;
    return munmap(addr, len);
}

/* Descriptors, streams and directories closed after the run. */
int vpod_ip_track(int fd) {
    if (fd > 2 && fd < MAX_FD) fds[fd] = 1;
    return fd;
}
int vpod_ip_close(int fd) {
    if (fd >= 0 && fd < MAX_FD) fds[fd] = 0;
    return close(fd);
}
FILE *vpod_ip_fopen(const char *path, const char *mode) {
    FILE *f = fopen(path, mode);
    for (int i = 0; f && i < MAX_HELD; i++) if (!files[i]) { files[i] = f; break; }
    return f;
}
int vpod_ip_fclose(FILE *f) {
    for (int i = 0; i < MAX_HELD; i++) if (files[i] == f) files[i] = NULL;
    return fclose(f);
}
DIR *vpod_ip_opendir(const char *path) {
    DIR *d = opendir(path);
    for (int i = 0; d && i < MAX_HELD; i++) if (!dirs[i]) { dirs[i] = d; break; }
    return d;
}
int vpod_ip_closedir(DIR *d) {
    for (int i = 0; i < MAX_HELD; i++) if (dirs[i] == d) dirs[i] = NULL;
    return closedir(d);
}

/* Runs one guest from a fresh runner state and returns its exit status
 * (0 stopped, 75 guest reset, other values are failures). */
int vpod_inproc_run(int argc, char **argv) {
    unsigned long ndata = 0, nbss = 0;
    uint8_t *data = getsectiondata(&_mh_execute_header, "__DATA", "__vpod_data", &ndata);
    uint8_t *bss = getsectiondata(&_mh_execute_header, "__DATA", "__vpod_bss", &nbss);
    if (!data || !bss) return 1;
    if (!pristine) {
        if (!(pristine = malloc(ndata))) return 1;
        memcpy(pristine, data, ndata);
    } else {
        memcpy(data, pristine, ndata);
        memset(bss, 0, nbss);
    }
    if (!setjmp(leave)) status = vpod_runner_main(argc, argv);
    /* A fatal stop skips the runner's own sync; vdisk_close() writes back. */
    if (!setjmp(leave)) vdisk_close();

    for (int i = 0; i < MAX_HELD; i++) {
        if (files[i]) { fclose(files[i]); files[i] = NULL; }
        if (dirs[i]) { closedir(dirs[i]); dirs[i] = NULL; }
        if (maps[i].p) { munmap(maps[i].p, maps[i].n); maps[i].p = NULL; }
    }
    for (int fd = 3; fd < MAX_FD; fd++) if (fds[fd]) { close(fd); fds[fd] = 0; }
    while (heap) vpod_ip_free(heap + 1);
    return status;
}
