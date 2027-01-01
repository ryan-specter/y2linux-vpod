/* Rockbox fork folders: identity, signatures and per-fork backups (C23). */
#include "vpod_forks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define VP_MKDIR(p) _mkdir(p)
#define VP_SEP '\\'
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#define VP_MKDIR(p) mkdir(p, 0755)
#define VP_SEP '/'
#endif

/* File size and mtime for the folder signature, portable across hosts. */
static int vp_file_info(const char *path, int *is_dir, long long *size, long long *mtime) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) return -1;
    if (is_dir) *is_dir = (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (size) *size = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    if (mtime) {
        long long ticks = ((long long)fa.ftLastWriteTime.dwHighDateTime << 32) |
                          fa.ftLastWriteTime.dwLowDateTime;
        *mtime = ticks / 10000000LL;
    }
    return 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
    if (size) *size = (long long)st.st_size;
    if (mtime) *mtime = (long long)st.st_mtime;
    return 0;
#endif
}

static const char *const FORK_FOLDERS[VPOD_FORK_COUNT] = {
    ".rockbox", ".rockbox-podbox", ".rockbox-rockpod"
};
static const char *const FORK_IDS[VPOD_FORK_COUNT] = {
    "rockbox", "podbox", "rockpod"
};

const char *vpod_forks_folder(const char *fork) {
    if (!fork) return NULL;
    for (int i = 0; i < VPOD_FORK_COUNT; i++)
        if (strcmp(fork, FORK_IDS[i]) == 0) return FORK_FOLDERS[i];
    return NULL;
}

static int path_join(char *out, size_t cap, const char *a, const char *b) {
    if (!a || !b) return -1;
    int n = snprintf(out, cap, "%s%c%s", a, VP_SEP, b);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static int file_exists(const char *path) {
    int is_dir = 0;
    return vp_file_info(path, &is_dir, NULL, NULL) == 0 && !is_dir;
}

static int dir_exists(const char *path) {
    int is_dir = 0;
    return vp_file_info(path, &is_dir, NULL, NULL) == 0 && is_dir;
}

static int file_contains(const char *path, const char *needle) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char buf[4096];
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[got] = '\0';
    return strstr(buf, needle) != NULL;
}

int vpod_forks_fingerprint(const char *fork_dir, char *fork, size_t fork_cap,
                           char *evidence, size_t ev_cap, int *has_binary) {
    if (fork && fork_cap) snprintf(fork, fork_cap, "rockbox");
    if (evidence && ev_cap) evidence[0] = '\0';
    if (has_binary) *has_binary = 0;
    if (!fork_dir || !*fork_dir || !dir_exists(fork_dir)) return -1;
    char p[1024];
    int binary = 0;
    path_join(p, sizeof p, fork_dir, "rockbox.ipod");
    if (file_exists(p)) {
        binary = 1;
        if (file_contains(p, "PodBox")) {
            if (fork && fork_cap) snprintf(fork, fork_cap, "podbox");
            if (evidence && ev_cap) snprintf(evidence, ev_cap, "rockbox.ipod names PodBox");
            if (has_binary) *has_binary = 1;
            return 0;
        }
    }
    static const char *const podbox_markers[] = {
        "default-config.cfg", "themes/scrim.cfg", "wps/scrim.wps", NULL
    };
    for (int i = 0; podbox_markers[i]; i++) {
        char rel[128];
        snprintf(rel, sizeof rel, "%s", podbox_markers[i]);
        for (char *q = rel; *q; q++) if (*q == '/') *q = VP_SEP;
        path_join(p, sizeof p, fork_dir, rel);
        if (file_exists(p)) {
            if (fork && fork_cap) snprintf(fork, fork_cap, "podbox");
            if (evidence && ev_cap) snprintf(evidence, ev_cap, "%s present", podbox_markers[i]);
            if (has_binary) *has_binary = binary;
            return binary ? 0 : -1;
        }
    }
    static const char *const rockpod_markers[] = { "themes/Themify_2.cfg", "rocks/h264_poc.rock", NULL };
    for (int i = 0; rockpod_markers[i]; i++) {
        char rel[128];
        snprintf(rel, sizeof rel, "%s", rockpod_markers[i]);
        for (char *q = rel; *q; q++) if (*q == '/') *q = VP_SEP;
        path_join(p, sizeof p, fork_dir, rel);
        if (file_exists(p)) {
            if (fork && fork_cap) snprintf(fork, fork_cap, "rockpod");
            if (evidence && ev_cap) snprintf(evidence, ev_cap, "%s present", rockpod_markers[i]);
            if (has_binary) *has_binary = binary;
            return binary ? 0 : -1;
        }
    }
    if (has_binary) *has_binary = binary;
    if (!binary) return -1;
    if (evidence && ev_cap) snprintf(evidence, ev_cap, "generic Rockbox build");
    return 0;
}

/* --- directory walk ----------------------------------------------------- */

static int list_dir(const char *dir, char ***names, int *count) {
    *names = NULL;
    *count = 0;
    int cap = 0;
#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (*count >= cap) {
            int ncap = cap ? cap * 2 : 16;
            char **nn = (char **)realloc(*names, sizeof(char *) * (size_t)ncap);
            if (!nn) { FindClose(h); return -1; }
            *names = nn;
            cap = ncap;
        }
        (*names)[(*count)++] = _strdup(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (*count >= cap) {
            int ncap = cap ? cap * 2 : 16;
            char **nn = (char **)realloc(*names, sizeof(char *) * (size_t)ncap);
            if (!nn) { closedir(d); return -1; }
            *names = nn;
            cap = ncap;
        }
        (*names)[(*count)++] = strdup(de->d_name);
    }
    closedir(d);
#endif
    return 0;
}

static void free_names(char **names, int count) {
    for (int i = 0; i < count; i++) free(names[i]);
    free(names);
}

static int cmp_names(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* append every relative file path under dir into list (recursive) */
static int collect_files(const char *dir, const char *rel, char ***list, int *count, int *cap) {
    char **names = NULL;
    int n = 0;
    if (list_dir(dir, &names, &n) != 0) return -1;
    qsort(names, (size_t)n, sizeof names[0], cmp_names);
    for (int i = 0; i < n; i++) {
        char full[1024], r[1024];
        if (path_join(full, sizeof full, dir, names[i]) != 0) continue;
        if (rel && *rel) snprintf(r, sizeof r, "%s/%s", rel, names[i]);
        else snprintf(r, sizeof r, "%s", names[i]);
        if (dir_exists(full)) {
            collect_files(full, r, list, count, cap);
        } else {
            if (*count >= *cap) {
                int ncap = *cap ? *cap * 2 : 32;
                char **nn = (char **)realloc(*list, sizeof(char *) * (size_t)ncap);
                if (!nn) { free_names(names, n); return -1; }
                *list = nn;
                *cap = ncap;
            }
            (*list)[(*count)++] = strdup(r);
        }
    }
    free_names(names, n);
    return 0;
}

static unsigned long long fnv1a(unsigned long long h, const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

int vpod_forks_signature(const char *dir, char *sig, size_t cap) {
    if (sig && cap) sig[0] = '\0';
    if (!dir || !*dir || !dir_exists(dir)) return -1;
    char **files = NULL;
    int count = 0, capn = 0;
    if (collect_files(dir, "", &files, &count, &capn) != 0) return -1;
    qsort(files, (size_t)count, sizeof files[0], cmp_names);
    unsigned long long h = 1469598103934665603ULL;
    for (int i = 0; i < count; i++) {
        char full[1200];
        snprintf(full, sizeof full, "%s%c%s", dir, VP_SEP, files[i]);
        long long size = 0, mtime = 0;
        vp_file_info(full, NULL, &size, &mtime);
        char line[256];
        snprintf(line, sizeof line, "%s|%lld|%lld\n", files[i], size, mtime);
        h = fnv1a(h, line, strlen(line));
    }
    free_names(files, count);
    if (sig && cap) snprintf(sig, cap, "%016llx", h);
    return 0;
}

static int ensure_dir(const char *path) {
    if (!path || !*path) return -1;
    if (dir_exists(path)) return 0;
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == VP_SEP) {
            *p = '\0';
            if (!dir_exists(tmp)) VP_MKDIR(tmp);
            *p = VP_SEP;
        }
    }
    if (!dir_exists(tmp)) VP_MKDIR(tmp);
    return dir_exists(tmp) ? 0 : -1;
}

static int copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[16384];
    size_t got;
    int rc = 0;
    while ((got = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, got, out) != got) { rc = -1; break; }
    }
    fclose(in);
    fclose(out);
    return rc;
}

static int copy_tree(const char *src, const char *dst) {
    if (ensure_dir(dst) != 0) return -1;
    char **names = NULL;
    int n = 0;
    if (list_dir(src, &names, &n) != 0) return -1;
    for (int i = 0; i < n; i++) {
        char s[1024], d[1024];
        if (path_join(s, sizeof s, src, names[i]) != 0 ||
            path_join(d, sizeof d, dst, names[i]) != 0) continue;
        if (dir_exists(s)) copy_tree(s, d);
        else copy_file(s, d);
    }
    free_names(names, n);
    return 0;
}

static int read_line_value(const char *path, const char *key, char *out, size_t cap) {
    if (out && cap) out[0] = '\0';
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) return -1;
    char line[1024];
    size_t klen = strlen(key);
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            char *v = line + klen + 1;
            size_t n = strlen(v);
            while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = '\0';
            if (out && cap) snprintf(out, cap, "%s", v);
            fclose(f);
            return 0;
        }
    }
    fclose(f);
    return -1;
}

int vpod_forks_backup_exists(const char *fork, const char *backup_root) {
    if (!vpod_forks_folder(fork) || !backup_root || !*backup_root) return 0;
    char p[1024], f[1200];
    snprintf(p, sizeof p, "%s%c%s", backup_root, VP_SEP, fork);
    path_join(f, sizeof f, p, ".rockbox");
    char q[1300];
    path_join(q, sizeof q, f, "rockbox.ipod");
    return file_exists(q);
}

int vpod_forks_backup(const char *fork, const char *src_dir, const char *backup_root,
                      char *sig_out, size_t sig_cap, int *unchanged) {
    if (unchanged) *unchanged = 0;
    if (sig_out && sig_cap) sig_out[0] = '\0';
    if (!vpod_forks_folder(fork) || !src_dir || !backup_root || !*backup_root) return -1;
    if (!dir_exists(src_dir)) return -1;
    char sig[32];
    if (vpod_forks_signature(src_dir, sig, sizeof sig) != 0) return -1;
    if (sig_out && sig_cap) snprintf(sig_out, sig_cap, "%s", sig);
    char root[1024], dst[1200], meta[1200];
    snprintf(root, sizeof root, "%s%c%s", backup_root, VP_SEP, fork);
    ensure_dir(backup_root);
    ensure_dir(root);
    path_join(dst, sizeof dst, root, ".rockbox");
    path_join(meta, sizeof meta, root, "backup.json");
    char old[32] = "";
    read_line_value(meta, "signature", old, sizeof old);
    if (old[0] && strcmp(old, sig) == 0 && vpod_forks_backup_exists(fork, backup_root)) {
        if (unchanged) *unchanged = 1;
        return 0;
    }
    if (copy_tree(src_dir, dst) != 0) return -1;
    FILE *f = fopen(meta, "wb");
    if (f) {
        fprintf(f, "fork=%s\nsignature=%s\nsource=%s\norigin=vpod-windows\n",
                fork, sig, src_dir);
        fclose(f);
    }
    return 1;
}

int vpod_forks_restore(const char *fork, const char *backup_root, const char *dst_dir) {
    if (!vpod_forks_folder(fork) || !backup_root || !dst_dir || !*dst_dir) return -1;
    if (dir_exists(dst_dir)) return 0;
    if (!vpod_forks_backup_exists(fork, backup_root)) return 0;
    char root[1024], src[1200];
    snprintf(root, sizeof root, "%s%c%s", backup_root, VP_SEP, fork);
    path_join(src, sizeof src, root, ".rockbox");
    return copy_tree(src, dst_dir) == 0 ? 1 : -1;
}
