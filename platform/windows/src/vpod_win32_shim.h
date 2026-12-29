/* Win32/POSIX compatibility shim for compiling firmware/runner on Windows.
 * Maps the subset of POSIX calls used by the shared Classic machine onto
 * native Win32 primitives without forking the device models. */
#ifndef VPOD_WIN32_SHIM_H
#define VPOD_WIN32_SHIM_H

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#include <direct.h>
#include <process.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* File & memory mapping constants */
#define PROT_NONE   0x0
#define PROT_READ   0x1
#define PROT_WRITE  0x2
#define PROT_EXEC   0x4

#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED    ((void *)-1)

void *vpod_win_mmap(void *addr, size_t len, int prot, int flags, int fd, long long offset);
int   vpod_win_munmap(void *addr, size_t len);
int   vpod_win_mprotect(void *addr, size_t len, int prot);
int   vpod_win_ftruncate(int fd, long long length);

#ifndef VPOD_NO_POSIX_MACROS
#define mmap(a, l, p, f, fd, off) vpod_win_mmap((a), (l), (p), (f), (fd), (long long)(off))
#define munmap(a, l)              vpod_win_munmap((a), (l))
#define mprotect(a, l, p)         vpod_win_mprotect((a), (l), (p))
#define ftruncate(fd, l)          vpod_win_ftruncate((fd), (long long)(l))
#endif

/* Time & sleep */
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME  0
#endif

int vpod_win_clock_gettime(int clk_id, struct timespec *tp);
int vpod_win_usleep(unsigned int usec);
int vpod_win_nanosleep(const struct timespec *req, struct timespec *rem);

#ifndef VPOD_NO_POSIX_MACROS
#define clock_gettime(id, tp) vpod_win_clock_gettime((id), (tp))
#define usleep(u)             vpod_win_usleep((u))
#define nanosleep(r, rem)     vpod_win_nanosleep((r), (rem))
#endif

/* Environment */
int vpod_win_setenv(const char *name, const char *value, int overwrite);
int vpod_win_unsetenv(const char *name);

#ifndef VPOD_NO_POSIX_MACROS
#define setenv(n, v, ow) vpod_win_setenv((n), (v), (ow))
#define unsetenv(n)      vpod_win_unsetenv((n))
#endif

/* IPC: named pipe wrapper replacing mkfifo() for IPF1/IPE1 frame stream */
int  vpod_win_mkfifo(const char *path, unsigned int mode);
int  vpod_win_pipe(int fds[2]);
void vpod_win_fifo_path(const char *in_path, char *out_buf, size_t out_cap);

#ifndef VPOD_NO_POSIX_MACROS
#define mkfifo(p, m) vpod_win_mkfifo((p), (m))
#endif

/* Minimal poll() replacement for pipe/socket FDs */
struct vpod_pollfd {
    int   fd;
    short events;
    short revents;
};
#define VPOD_POLLIN  0x001
#define VPOD_POLLOUT 0x004
#define VPOD_POLLERR 0x008
#define VPOD_POLLHUP 0x010
int vpod_win_poll(struct vpod_pollfd *fds, unsigned long nfds, int timeout_ms);

/* No fork/exec helper model on native Win32 hosts */
static inline int vpod_win_fork_unsupported(void) { return -1; }

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 */
#endif /* VPOD_WIN32_SHIM_H */
