/* Win32 implementations of the POSIX primitives required by firmware/runner. */
#ifdef _WIN32

#include "vpod_win32_shim.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static DWORD prot_to_page(int prot) {
    int r = (prot & PROT_READ) != 0;
    int w = (prot & PROT_WRITE) != 0;
    int x = (prot & PROT_EXEC) != 0;
    if (x && w) return PAGE_EXECUTE_READWRITE;
    if (x && r) return PAGE_EXECUTE_READ;
    if (x)      return PAGE_EXECUTE;
    if (w)      return PAGE_READWRITE;
    if (r)      return PAGE_READONLY;
    return PAGE_NOACCESS;
}

static DWORD prot_to_map_access(int prot) {
    DWORD a = FILE_MAP_READ;
    if (prot & PROT_WRITE) a |= FILE_MAP_WRITE;
    if (prot & PROT_EXEC)  a |= FILE_MAP_EXECUTE;
    return a;
}

void *vpod_win_mmap(void *addr, size_t len, int prot, int flags, int fd, long long offset) {
    (void)addr;
    if (len == 0) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    if (flags & MAP_ANONYMOUS) {
        void *p = VirtualAlloc(NULL, len, MEM_RESERVE | MEM_COMMIT, prot_to_page(prot));
        if (!p) {
            errno = ENOMEM;
            return MAP_FAILED;
        }
        return p;
    }
    HANDLE fh = (HANDLE)_get_osfhandle(fd);
    if (fh == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return MAP_FAILED;
    }
    DWORD size_hi = (DWORD)((unsigned long long)(offset + (long long)len) >> 32);
    DWORD size_lo = (DWORD)((unsigned long long)(offset + (long long)len) & 0xffffffffu);
    DWORD page_prot = (prot & PROT_WRITE) ? PAGE_READWRITE : PAGE_READONLY;
    if (prot & PROT_EXEC) page_prot = (prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
    HANDLE hm = CreateFileMappingA(fh, NULL, page_prot, size_hi, size_lo, NULL);
    if (!hm) {
        errno = EACCES;
        return MAP_FAILED;
    }
    DWORD off_hi = (DWORD)((unsigned long long)offset >> 32);
    DWORD off_lo = (DWORD)((unsigned long long)offset & 0xffffffffu);
    void *view = MapViewOfFile(hm, prot_to_map_access(prot), off_hi, off_lo, len);
    CloseHandle(hm);
    if (!view) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return view;
}

int vpod_win_munmap(void *addr, size_t len) {
    (void)len;
    if (!addr || addr == MAP_FAILED) return -1;
    if (UnmapViewOfFile(addr)) return 0;
    if (VirtualFree(addr, 0, MEM_RELEASE)) return 0;
    return -1;
}

int vpod_win_mprotect(void *addr, size_t len, int prot) {
    DWORD old_prot = 0;
    return VirtualProtect(addr, len, prot_to_page(prot), &old_prot) ? 0 : -1;
}

int vpod_win_ftruncate(int fd, long long length) {
    HANDLE fh = (HANDLE)_get_osfhandle(fd);
    if (fh == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    LARGE_INTEGER li;
    li.QuadPart = length;
    if (!SetFilePointerEx(fh, li, NULL, FILE_BEGIN)) return -1;
    return SetEndOfFile(fh) ? 0 : -1;
}

int vpod_win_clock_gettime(int clk_id, struct timespec *tp) {
    if (!tp) return -1;
    if (clk_id == CLOCK_MONOTONIC) {
        static LARGE_INTEGER freq;
        LARGE_INTEGER counter;
        if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
        if (!QueryPerformanceCounter(&counter) || freq.QuadPart == 0) return -1;
        tp->tv_sec = (time_t)(counter.QuadPart / freq.QuadPart);
        tp->tv_nsec = (long)(((counter.QuadPart % freq.QuadPart) * 1000000000LL) / freq.QuadPart);
        return 0;
    }
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned long long ticks = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    /* Windows epoch (1601) to Unix epoch (1970) in 100 ns units */
    const unsigned long long epoch = 116444736000000000ULL;
    if (ticks < epoch) ticks = epoch;
    ticks -= epoch;
    tp->tv_sec = (time_t)(ticks / 10000000ULL);
    tp->tv_nsec = (long)((ticks % 10000000ULL) * 100ULL);
    return 0;
}

int vpod_win_usleep(unsigned int usec) {
    if (usec == 0) {
        SwitchToThread();
        return 0;
    }
    DWORD ms = (usec + 999u) / 1000u;
    Sleep(ms);
    return 0;
}

int vpod_win_nanosleep(const struct timespec *req, struct timespec *rem) {
    if (!req) return -1;
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    unsigned long long us = (unsigned long long)req->tv_sec * 1000000ULL
                          + (unsigned long long)req->tv_nsec / 1000ULL;
    return vpod_win_usleep((unsigned int)(us > 0xffffffffULL ? 0xffffffffULL : us));
}

int vpod_win_setenv(const char *name, const char *value, int overwrite) {
    if (!name || !*name) return -1;
    if (!overwrite) {
        char dummy[4];
        if (GetEnvironmentVariableA(name, dummy, sizeof dummy) > 0) return 0;
    }
    return SetEnvironmentVariableA(name, value ? value : "") ? 0 : -1;
}

int vpod_win_unsetenv(const char *name) {
    if (!name || !*name) return -1;
    return SetEnvironmentVariableA(name, NULL) ? 0 : -1;
}

void vpod_win_fifo_path(const char *in_path, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    if (!in_path || !*in_path) {
        snprintf(out_buf, out_cap, "\\\\.\\pipe\\vpod-frames");
        return;
    }
    if (strncmp(in_path, "\\\\.\\pipe\\", 9) == 0) {
        snprintf(out_buf, out_cap, "%s", in_path);
        return;
    }
    /* Derive a stable named-pipe path from the requested FIFO basename */
    const char *base = strrchr(in_path, '\\');
    const char *slash = strrchr(in_path, '/');
    if (slash && (!base || slash > base)) base = slash;
    base = base ? base + 1 : in_path;
    snprintf(out_buf, out_cap, "\\\\.\\pipe\\vpod-%s", base);
}

int vpod_win_mkfifo(const char *path, unsigned int mode) {
    (void)mode;
    char pipe_name[256];
    vpod_win_fifo_path(path, pipe_name, sizeof pipe_name);
    HANDLE h = CreateNamedPipeA(
        pipe_name,
        PIPE_ACCESS_OUTBOUND,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1,
        262144,
        65536,
        0,
        NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY || err == ERROR_ACCESS_DENIED) return 0;
        return -1;
    }
    CloseHandle(h);
    return 0;
}

int vpod_win_pipe(int fds[2]) {
    if (!fds) return -1;
    return _pipe(fds, 65536, _O_BINARY);
}

int vpod_win_poll(struct vpod_pollfd *fds, unsigned long nfds, int timeout_ms) {
    if (!fds) return -1;
    DWORD start = GetTickCount();
    for (;;) {
        int ready = 0;
        for (unsigned long i = 0; i < nfds; i++) {
            fds[i].revents = 0;
            if (fds[i].fd < 0) continue;
            HANDLE h = (HANDLE)_get_osfhandle(fds[i].fd);
            if (h == INVALID_HANDLE_VALUE) {
                fds[i].revents = VPOD_POLLERR;
                ready++;
                continue;
            }
            DWORD avail = 0;
            if (GetFileType(h) == FILE_TYPE_PIPE) {
                if (PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) {
                    if (avail > 0 && (fds[i].events & VPOD_POLLIN)) {
                        fds[i].revents |= VPOD_POLLIN;
                        ready++;
                    }
                } else if (GetLastError() == ERROR_BROKEN_PIPE) {
                    fds[i].revents |= VPOD_POLLHUP;
                    ready++;
                }
            } else if (fds[i].events & (VPOD_POLLIN | VPOD_POLLOUT)) {
                fds[i].revents |= (fds[i].events & (VPOD_POLLIN | VPOD_POLLOUT));
                ready++;
            }
        }
        if (ready > 0 || timeout_ms == 0) return ready;
        if (timeout_ms > 0 && (int)(GetTickCount() - start) >= timeout_ms) return 0;
        Sleep(1);
    }
}

#endif /* _WIN32 */
