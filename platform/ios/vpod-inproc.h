/* Forced include (-include) for every firmware/runner source in the iOS build.
 * It routes the runner's process-level calls to vpod-inproc.c, so that a
 * runner written as a standalone process can live inside an app: exit ends
 * only the run, no signal handler, child process or clock change reaches the
 * host, and memory and descriptors are released for the next run.
 * Function-like macros leave variables of the same name alone. */
#ifndef VPOD_INPROC_H
#define VPOD_INPROC_H
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

void vpod_ip_exit(int code) __attribute__((noreturn));
void *vpod_ip_malloc(size_t n);
void *vpod_ip_calloc(size_t n, size_t size);
void *vpod_ip_realloc(void *p, size_t n);
void vpod_ip_free(void *p);
char *vpod_ip_strdup(const char *s);
int vpod_ip_asprintf(char **out, const char *fmt, ...);
void *vpod_ip_mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int vpod_ip_munmap(void *addr, size_t len);
int vpod_ip_track(int fd);
int vpod_ip_close(int fd);
FILE *vpod_ip_fopen(const char *path, const char *mode);
int vpod_ip_fclose(FILE *f);
DIR *vpod_ip_opendir(const char *path);
int vpod_ip_closedir(DIR *d);
int vpod_ip_refuse(void);

#define exit(c) vpod_ip_exit(c)
#define _exit(c) vpod_ip_exit(c)
#define atexit(fn) ((void)(fn), 0)          /* debug summaries only; they would outlive the run */
#define signal(s, h) ((void)(s), (void)(h), SIG_DFL)
#define sigaction(s, a, o) ((void)(s), (void)(a), 0)
#define fork() ((pid_t)vpod_ip_refuse())
#define kill(p, s) ((void)(p), (void)(s), vpod_ip_refuse())
#define clock_settime(c, t) ((void)(t), vpod_ip_refuse())
#define pthread_create(t, a, fn, arg) ((void)(t), (void)(fn), 11) /* EAGAIN: vpu.c decodes inline */
#define fdatasync(fd) fsync(fd)             /* not declared in the iOS SDK */

#define malloc(n) vpod_ip_malloc(n)
#define calloc(n, s) vpod_ip_calloc(n, s)
#define realloc(p, n) vpod_ip_realloc(p, n)
#define free(p) vpod_ip_free(p)
#define strdup(s) vpod_ip_strdup(s)
#define asprintf(...) vpod_ip_asprintf(__VA_ARGS__)
#define mmap(a, l, p, f, fd, o) vpod_ip_mmap(a, l, p, f, fd, o)
#define munmap(a, l) vpod_ip_munmap(a, l)
#define open(...) vpod_ip_track(open(__VA_ARGS__))
#define mkstemp(t) vpod_ip_track(mkstemp(t))
#define kqueue() vpod_ip_track(kqueue())
#define socket(d, t, p) vpod_ip_track(socket(d, t, p))
#define close(fd) vpod_ip_close(fd)
#define fopen(p, m) vpod_ip_fopen(p, m)
#define fclose(f) vpod_ip_fclose(f)
#define opendir(p) vpod_ip_opendir(p)
#define closedir(d) vpod_ip_closedir(d)
#endif
