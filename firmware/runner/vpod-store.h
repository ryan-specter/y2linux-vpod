/* vpod-store.h: vPod's own storage inside a place the user chose.
 *
 * The user may pick any folder or a whole drive. The folder itself is the
 * iPod volume and vPod keeps its metadata in .vpod-store inside it:
 *
 *   <location>/.vpod-store/vpod-owned         says vPod made this folder
 *   <location>/.vpod-store/library.manifest   podium-library's list of tracks
 *
 * Older installs that keep the volume in <location>/.vpod-store/drive are
 * still accepted and stay readable/writable there. vdisk.c and
 * podium-library.c share this file so that both find the same files under the
 * same names. */
#ifndef VPOD_STORE_H
#define VPOD_STORE_H
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#define store_mkdir(p) _mkdir(p)
#else
#define store_mkdir(p) mkdir(p, 0755)
#endif
#ifndef O_BINARY
#ifdef _O_BINARY
#define O_BINARY _O_BINARY
#else
#define O_BINARY 0
#endif
#endif

#define STORE_DIR      ".vpod-store"
#define STORE_DRIVE    "drive"
#define STORE_MARK     "vpod-owned"
#define STORE_MAGIC    "vpod-store 1"
#define STORE_MANIFEST "library.manifest"
#define STORE_PATH     1024             /* bytes of one host path, as podium-library keeps */

/* Bounds of one scan, so that a whole system drive costs a known amount. */
#ifndef STORE_MAX_ENTRIES
#define STORE_MAX_ENTRIES 50000         /* directory entries looked at */
#endif
#define STORE_MAX_FILES 20000           /* media files taken; podium-library's MAX_TRACKS */
#define STORE_MAX_DEPTH 8

/* 1 for a path separator of this host. */
static inline int store_sep(char c)
{
#ifdef _WIN32
    if (c == '\\') return 1;
#endif
    return c == '/';
}

/* stat() that describes a link itself. On Windows a reparse point (link or
 * junction) fails, so callers pass over it. Returns 0 or -1. */
static inline int store_lstat(const char *path, struct stat *st)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return -1;
    return stat(path, st);
#else
    return lstat(path, st);
#endif
}

/* 1 when `path` is a real folder, not a link to one. */
static inline int store_is_dir(const char *path)
{
    struct stat st;
    return store_lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Join a and b with one '/'. Returns 0, or -1 when the result is too long. */
static inline int store_join(char *out, size_t n, const char *a, const char *b)
{
    size_t la = strlen(a);
    int r = snprintf(out, n, "%s%s%s", a, la && store_sep(a[la - 1]) ? "" : "/", b);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

/* 1 when both paths name the same folder, ignoring trailing separators. */
static inline int store_same_path(const char *a, const char *b)
{
    if (!a || !b) return 0;
    size_t la = strlen(a), lb = strlen(b);
    while (la > 1 && store_sep(a[la - 1])) la--;
    while (lb > 1 && store_sep(b[lb - 1])) lb--;
    if (la != lb) return 0;
#ifdef _WIN32
    return strncasecmp(a, b, la) == 0;
#else
    return memcmp(a, b, la) == 0;
#endif
}

#ifndef _WIN32
/* 1 when the tree below dir has no symlink component. */
static inline int store_tree_clean(const char *dir, int depth) {
    DIR *d = opendir(dir);
    struct dirent *e;
    int ok = d != NULL;
    while (ok && (e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[STORE_PATH];
        struct stat st;
        if (store_join(p, sizeof p, dir, e->d_name) || store_lstat(p, &st) ||
            S_ISLNK(st.st_mode) ||
            (S_ISDIR(st.st_mode) && (depth <= 0 || !store_tree_clean(p, depth - 1))))
            ok = 0;
    }
    if (d) closedir(d);
    return ok;
}
#endif

/* 1 when the folder `store` carries vPod's marker. */
static inline int store_owned(const char *store)
{
    char path[STORE_PATH], text[sizeof STORE_MAGIC + 1] = "";
    struct stat st;
    if (!store_is_dir(store) || store_join(path, sizeof path, store, STORE_MARK) ||
        store_lstat(path, &st) || !S_ISREG(st.st_mode))
        return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t got = fread(text, 1, sizeof STORE_MAGIC, f);
    fclose(f);
    /* Require the complete first line, including its newline. */
    return got == sizeof STORE_MAGIC && !memcmp(text, STORE_MAGIC "\n", sizeof STORE_MAGIC);
}

/* Find or make the store in `location` and put the path of its drive in
 * `drive`. New stores use `location` itself as the drive; old stores that
 * already have .vpod-store/drive keep using it. Makes only .vpod-store and
 * what is in it. Returns 0, or -1 with errno: EEXIST when something vPod did
 * not make has that name. */
static inline int store_claim(const char *location, char *drive, size_t n)
{
    char store[STORE_PATH], mark[STORE_PATH], legacy[STORE_PATH];
    struct stat st;
    if (stat(location, &st)) return -1;
    if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
    if (store_join(store, sizeof store, location, STORE_DIR) ||
        store_join(mark, sizeof mark, store, STORE_MARK)) { errno = ENAMETOOLONG; return -1; }
    if (store_mkdir(store) == 0) {
        int fd = open(mark, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0644);
        int ok = fd >= 0 && (long)write(fd, STORE_MAGIC "\n", sizeof STORE_MAGIC) == (long)sizeof STORE_MAGIC;
        if (fd >= 0 && close(fd)) ok = 0;
        if (!ok) {
            int why = errno;
            if (fd >= 0) unlink(mark);
            rmdir(store);
            errno = why;
            return -1;
        }
    } else if (errno != EEXIST) {
        return -1;
    } else if (!store_owned(store)) {
        errno = EEXIST;
        return -1;
    }
    /* Backward compatibility: an install that already made its drive beside
     * the store keeps it instead of moving files. */
    if (!store_join(legacy, sizeof legacy, store, STORE_DRIVE) && store_is_dir(legacy)) {
        if (strlen(legacy) >= n) { errno = ENAMETOOLONG; return -1; }
        strcpy(drive, legacy);
#ifndef _WIN32
        if (!store_tree_clean(drive, 16)) { errno = EEXIST; return -1; }
#endif
        return 0;
    }
    size_t ll = strlen(location);
    while (ll > 1 && store_sep(location[ll - 1])) ll--;
    if (ll >= n) { errno = ENAMETOOLONG; return -1; }
    memcpy(drive, location, ll);
    drive[ll] = 0;
    return 0;
}

/* When `drive` is the drive of a store, put its location in `location` and
 * return 1. Returns 0 for any other folder, and -1 when the path has the
 * store's shape but the store is not vPod's or a link stands in its place. */
static inline int store_location(const char *drive, char *location, size_t n)
{
    static const char tail[] = STORE_DIR "/" STORE_DRIVE;
    size_t len = drive ? strlen(drive) : 0, tl = sizeof tail - 1;
    while (len > 1 && store_sep(drive[len - 1])) len--;
    if (!len) return 0;
    char real[STORE_PATH];
    if (len >= sizeof real) return -1;
    memcpy(real, drive, len); real[len] = 0;
    if (len >= tl) {
        const char *t = drive + len - tl;
        int match = 1;
        for (size_t i = 0; i < tl && match; i++)
            if (tail[i] == '/' ? !store_sep(t[i]) : strncasecmp(t + i, tail + i, 1)) match = 0;
        if (match && (t == drive || store_sep(t[-1]))) {
            size_t keep = (size_t)(t - drive);
            char store[STORE_PATH];
            size_t sl = len - (sizeof STORE_DRIVE);
            if (sl >= sizeof store || keep + 2 > n) return -1;
            memcpy(store, drive, sl); store[sl] = 0;
            if (!store_owned(store) || !store_is_dir(real)) return -1;
            if (!keep) { strcpy(location, "."); return 1; }
            /* "/" and "C:/" keep their separator. */
            if (keep > 1 && drive[keep - 2] != ':') keep--;
            memcpy(location, drive, keep);
            location[keep] = 0;
            return 1;
        }
    }
    /* Root layout: the chosen folder itself has a marked .vpod-store. */
    char store[STORE_PATH];
    if (store_join(store, sizeof store, real, STORE_DIR)) return -1;
    struct stat st;
    if (store_lstat(store, &st) == 0) {
        if (!store_owned(store) || !store_is_dir(real)) return -1;
        if (len >= n) return -1;
        strcpy(location, real);
        return 1;
    }
    return 0;
}

/* 2 for an iTunesDB a computer wrote (version >= 0x30, longer header), 1 for
 * the one vPod writes (0x6c header), 0 for none or something else. */
static inline int store_db_kind(const char *path)
{
    unsigned char h[0x14];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(h, 1, sizeof h, f);
    fclose(f);
    if (n < sizeof h || memcmp(h, "mhbd", 4)) return 0;
    uint32_t hdr = (uint32_t)h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
    uint32_t ver = (uint32_t)h[0x10] | (uint32_t)h[0x11] << 8 | (uint32_t)h[0x12] << 16 | (uint32_t)h[0x13] << 24;
    if (ver < 0x30u) return 0;
    return hdr == 0x6cu ? 1 : 2;
}

/* 1 when `location` is a drive a computer already synced as an iPod: it has
 * a native iTunesDB (not the one vPod writes) and its Music folder. */
static inline int store_native_ipod(const char *location)
{
    char db[STORE_PATH], music[STORE_PATH];
    if (!location || !*location) return 0;
    if (store_join(db, sizeof db, location, "iPod_Control/iTunes/iTunesDB") || store_db_kind(db) != 2) return 0;
    if (store_join(music, sizeof music, location, "iPod_Control/Music") || !store_is_dir(music)) return 0;
    return 1;
}

/* 1 for the media endings the iPod library takes. */
static inline int store_media(const char *name)
{
    static const char *const ends[] = { ".mp3", ".m4a", ".m4b", ".wav", ".m4v", ".mp4" };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof ends / sizeof ends[0]; i++)
        if (!strcasecmp(dot, ends[i])) return 1;
    return 0;
}

/* 1 when a name can stand unchanged on a FAT volume and in an iTunesDB,
 * where ':' separates folders. */
static inline int store_name_ok(const char *name)
{
    size_t len = strlen(name);
    if (!len || len > 255 || name[0] == '.' || name[len - 1] == '.' || name[len - 1] == ' ') return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (*p < 0x20 || strchr(":\\/*?\"<>|", *p)) return 0;
    return 1;
}

/* 1 for folders that hold an operating system, programs or rubbish. */
static inline int store_skip_dir(const char *name, int depth)
{
    static const char *const anywhere[] = {
        "$RECYCLE.BIN", "System Volume Information", "LOST.DIR", "lost+found",
        "node_modules", "AppData", "Android",
    };
    static const char *const top[] = {
        "Windows", "Program Files", "Program Files (x86)", "ProgramData", "Recovery", "PerfLogs",
        "System", "Library", "Applications", "private", "cores", "usr", "bin", "sbin", "etc",
        "var", "opt", "proc", "sys", "dev", "run", "boot", "lib", "lib64", "snap", "Volumes",
    };
    for (size_t i = 0; i < sizeof anywhere / sizeof anywhere[0]; i++)
        if (!strcasecmp(name, anywhere[i])) return 1;
    for (size_t i = 0; !depth && i < sizeof top / sizeof top[0]; i++)
        if (!strcasecmp(name, top[i])) return 1;
    const char *dot = strrchr(name, '.');
    return dot && !strcasecmp(dot, ".app");
}

/* Where the guest sees the file at `rel` below the location. Folders that
 * the iPod software and vPod manage themselves move below "Shared".
 * Returns 0, or -1 when the path is too long. */
static inline int store_volume_path(const char *rel, char *out, size_t n)
{
    static const char *const own[] = { "iPod_Control", "Reprise", "Import", "Add-to-iPod" };
    size_t first = strcspn(rel, "/");
    int moved = 0;
    for (size_t i = 0; rel[first] && i < sizeof own / sizeof own[0]; i++)
        if (strlen(own[i]) == first && !strncasecmp(rel, own[i], first)) moved = 1;
    int r = snprintf(out, n, "%s%s", moved ? "Shared/" : "", rel);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

/* 1 when the regular file at `path` exists and is not empty. */
static inline int store_file_nonempty(const char *path)
{
    struct stat st;
    return store_lstat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

/* Make every folder of `path`. Returns 0 or -1. */
static inline int store_mkdir_p(const char *path)
{
    char tmp[STORE_PATH];
    size_t n = path ? strlen(path) : 0;
    if (!n || n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/' && *p != '\\') continue;
        if (p == tmp + 2 && tmp[1] == ':') continue;    /* C:\ */
        *p = 0;
        if (tmp[0] && store_mkdir(tmp) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (store_mkdir(tmp) != 0 && errno != EEXIST) return -1;
    return 0;
}

/* Copy `src` to `dst` through a temporary file beside `dst`, so a reader
 * never sees a half-written file. Returns 0 or -1. */
static inline int store_copy_file(const char *src, const char *dst)
{
    char tmp[STORE_PATH];
#ifdef _WIN32
    long pid = (long)GetCurrentProcessId();
#else
    long pid = (long)getpid();
#endif
    if (snprintf(tmp, sizeof tmp, "%s.vpod-tmp-%ld", dst, pid) >= (int)sizeof tmp) return -1;
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(tmp, "wb");
    char buf[65536];
    int ok = out != NULL;
    size_t got;
    while (ok && (got = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, got, out) == got;
    if (ferror(in)) ok = 0;
    if (out && fclose(out) != 0) ok = 0;
    fclose(in);
    if (!ok) { unlink(tmp); return -1; }
#ifdef _WIN32
    unlink(dst);
#endif
    if (rename(tmp, dst) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* Adopt a drive a computer already synced as an iPod: bring its database,
 * device identity, prefs and artwork into vPod's store so the guest sees the
 * same library, covers and mount state. The music and the rest of the drive
 * stay outside the store and are read through the shared scan. Returns 1 when
 * the store's database was replaced, 0 when the store already had a native
 * database (missing pieces are filled in), -1 on a copy error. Writes only
 * inside `drive` (and clears the stale manifest beside it). */
static inline int store_adopt_native(const char *location, const char *drive)
{
    char loc_db[STORE_PATH], dst_db[STORE_PATH], loc_dev[STORE_PATH], dst_dev[STORE_PATH],
         loc_art[STORE_PATH], dst_art[STORE_PATH], store[STORE_PATH];
    static const char *const dev_files[] = { "SysInfo", "SysInfoExtended" };
    static const char *const it_files[] = { "iTunesPrefs", "Play Counts" };
    /* The selected folder is the drive: its own library and identity are
     * already where the guest sees them, so there is nothing to copy. */
    if (store_same_path(location, drive)) return 0;
    if (!store_native_ipod(location)) return 0;
    if (store_join(loc_db, sizeof loc_db, location, "iPod_Control/iTunes/iTunesDB") ||
        store_join(dst_db, sizeof dst_db, drive, "iPod_Control/iTunes/iTunesDB") ||
        store_join(loc_dev, sizeof loc_dev, location, "iPod_Control/Device") ||
        store_join(dst_dev, sizeof dst_dev, drive, "iPod_Control/Device") ||
        store_join(loc_art, sizeof loc_art, location, "iPod_Control/Artwork") ||
        store_join(dst_art, sizeof dst_art, drive, "iPod_Control/Artwork") ||
        store_join(store, sizeof store, location, STORE_DIR)) return -1;

    int adopt = store_db_kind(dst_db) != 2;
    if (store_mkdir_p(dst_dev) || store_mkdir_p(dst_art)) return -1;
    if (adopt) {
        char dir[STORE_PATH];
        size_t n = strlen(dst_db);
        if (n >= sizeof dir) return -1;
        memcpy(dir, dst_db, n + 1);
        char *slash = strrchr(dir, '/');
#ifdef _WIN32
        char *bs = strrchr(dir, '\\');
        if (bs && (!slash || bs > slash)) slash = bs;
#endif
        if (slash) { *slash = 0; if (store_mkdir_p(dir)) return -1; }
        if (store_copy_file(loc_db, dst_db)) return -1;
    }
    /* The native database is signed for the FireWire GUID in SysInfo. */
    for (size_t i = 0; i < sizeof dev_files / sizeof dev_files[0]; i++) {
        char from[STORE_PATH], to[STORE_PATH];
        if (store_join(from, sizeof from, loc_dev, dev_files[i]) ||
            store_join(to, sizeof to, dst_dev, dev_files[i])) return -1;
        if (!store_file_nonempty(from)) continue;
        if ((adopt || !store_file_nonempty(to)) && store_copy_file(from, to)) return -1;
    }
    /* iTunesPrefs keeps the disk-use flag hosts mount on; Play Counts is the
     * guest's pending list. Both belong to the drive's state. */
    for (size_t i = 0; i < sizeof it_files / sizeof it_files[0]; i++) {
        char it[STORE_PATH], dst_it[STORE_PATH], from[STORE_PATH], to[STORE_PATH];
        if (store_join(it, sizeof it, location, "iPod_Control/iTunes") ||
            store_join(dst_it, sizeof dst_it, drive, "iPod_Control/iTunes") ||
            store_join(from, sizeof from, it, it_files[i]) ||
            store_join(to, sizeof to, dst_it, it_files[i])) return -1;
        if (!store_file_nonempty(from)) continue;
        if ((adopt || !store_file_nonempty(to)) && store_copy_file(from, to)) return -1;
    }
    /* Copy the artwork pictures first and ArtworkDB last, so a reader never
     * sees a list that names a picture file that is not there yet. */
    char adb[STORE_PATH];
    if (store_join(adb, sizeof adb, dst_art, "ArtworkDB")) return -1;
    int need_art = adopt || !store_file_nonempty(adb);
    if (need_art) {
        int only_missing = !adopt;
        DIR *d = opendir(loc_art);
        struct dirent *e;
        int art_db = 0;
        if (d) {
            while ((e = readdir(d))) {
                char src[STORE_PATH], dst[STORE_PATH];
                struct stat st;
                if (!strcmp(e->d_name, "ArtworkDB")) { art_db = 1; continue; }
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !store_name_ok(e->d_name)) continue;
                if (store_join(src, sizeof src, loc_art, e->d_name) || store_lstat(src, &st) || !S_ISREG(st.st_mode)) continue;
                if (store_join(dst, sizeof dst, dst_art, e->d_name)) continue;
                if (only_missing && store_file_nonempty(dst)) continue;
                if (store_copy_file(src, dst)) { closedir(d); return -1; }
            }
            closedir(d);
        }
        if (art_db) {
            char src[STORE_PATH];
            if (store_join(src, sizeof src, loc_art, "ArtworkDB")) return -1;
            if ((!only_missing || !store_file_nonempty(adb)) && store_copy_file(src, adb)) return -1;
        }
    }
    if (adopt) {
        /* The old manifest listed the library vPod built before adoption. */
        char mf[STORE_PATH], sig[STORE_PATH];
        if (!store_join(mf, sizeof mf, store, STORE_MANIFEST)) {
            unlink(mf);
            if (snprintf(sig, sizeof sig, "%s.sig", mf) < (int)sizeof sig) unlink(sig);
        }
    }
    return adopt ? 1 : 0;
}

/* One media file found by store_scan(). */
typedef void (*store_found)(void *ctx, const char *host, const char *vol, const struct stat *st);

/* The state of one scan. `cut` is 1 when a bound ended it early. */
struct store_scan {
    store_found found;
    void *ctx;
    dev_t dev;
    long entries, files;
    int cut;
    int native;                 /* location is an iPod volume a host synced */
};

/* qsort() order of two names. */
static inline int store_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Walk one folder in name order, so that a bounded scan finds the same files
 * every time. Files of a folder come before its subfolders. */
static inline void store_walk(struct store_scan *s, const char *dir, const char *rel, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char **names = NULL;
    size_t count = 0, cap = 0;
    if (!d) return;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (s->entries >= STORE_MAX_ENTRIES) { s->cut = 1; break; }
        s->entries++;
        if (!store_name_ok(e->d_name)) continue;
#if defined(DT_REG) && !defined(_WIN32)
        if (e->d_type == DT_LNK || (!s->native && e->d_type == DT_REG && !store_media(e->d_name))) continue;
#endif
        if (count == cap) {
            char **more = realloc(names, (cap ? cap * 2 : 64) * sizeof *names);
            if (!more) { s->cut = 1; break; }
            names = more;
            cap = cap ? cap * 2 : 64;
        }
        if ((names[count] = strdup(e->d_name))) count++;
    }
    closedir(d);
    if (count) qsort(names, count, sizeof *names, store_cmp);
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < count; i++) {
            char host[STORE_PATH], sub[STORE_PATH], vol[STORE_PATH];
            struct stat st;
            int media = store_media(names[i]);
            if (!s->native && media != (pass == 0)) continue;
            if ((s->native ? pass == 1 : pass) && (depth >= STORE_MAX_DEPTH || store_skip_dir(names[i], depth))) continue;
            if (store_join(host, sizeof host, dir, names[i]) || store_lstat(host, &st)) continue;
            if (snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", names[i]) >= (int)sizeof sub) continue;
            if (S_ISDIR(st.st_mode)) {
                if (s->native && pass != 1) continue;
                if (depth < STORE_MAX_DEPTH && st.st_dev == s->dev && !store_skip_dir(names[i], depth))
                    store_walk(s, host, sub, depth + 1);
            } else if (S_ISREG(st.st_mode) && st.st_size > 0 && (uint64_t)st.st_size <= 0xffffffffu) {
                if (s->native ? pass != 0 : !media) continue;
                if (s->native) {
                    if (snprintf(vol, sizeof vol, "%s", sub) >= (int)sizeof vol) continue;
                } else if (store_volume_path(sub, vol, sizeof vol)) continue;
                if (s->files >= STORE_MAX_FILES) { s->cut = 1; continue; }
                s->files++;
                s->found(s->ctx, host, vol, &st);
            }
        }
    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
}

/* Call `found` for each media file below `location`, within the bounds
 * above. Only reads. Returns 1 when a bound cut the scan short. */
static inline int store_scan(const char *location, store_found found, void *ctx)
{
    struct store_scan s = { found, ctx, 0, 0, 0, 0, 0 };
    struct stat st;
    if (stat(location, &st)) return 0;
    s.dev = st.st_dev;
    s.native = store_native_ipod(location);
    store_walk(&s, location, "", 0);
    return s.cut;
}
#endif
