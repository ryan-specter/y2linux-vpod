/* The movie file identity: see media.h.
 *
 * The guest's disk is the iPod disk image: an MBR, the firmware partition and
 * a FAT32 volume with the library. The guest opens a movie by resolving its
 * path through that volume's folder table, which reads the folder's sectors;
 * then it reads the movie's first cluster to start the stream. This module
 * learns the folders from the guest's own reads and matches a movie's first
 * cluster against them, so no host directory scan decides what plays.
 *
 * The host-side path of that file goes through the mounts the player has
 * (/media/internal/music), a manual read-only mount, or the PODIUM_MEDIA
 * override a test sets. A Mac-formatted (HFS+) volume has no FAT folder
 * table: a movie on it keeps only the tagged first-movie fallback until the
 * HFS+ catalog is read.
 */
#define _GNU_SOURCE
#include "media.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/mount.h>
#include <sys/wait.h>
#endif
#include <unistd.h>

#define NAME_LEN  256
#define LFN_UNITS 260
#define FAT_CACHE 8             /* FAT sectors kept from the guest's own reads */

struct media_dir { uint32_t cluster; char path[NAME_LEN]; };
struct media_movie { uint32_t cluster; char path[NAME_LEN]; };
struct media_track { uint32_t cluster; char path[NAME_LEN]; };

static struct {
    int mbr;                    /* the partition table is known */
    uint64_t vol_start;         /* the FAT32 volume's first sector (512-byte units) */
    uint64_t vol_start_alt;     /* partition start x8: a 4 KiB-unit table on a 512-byte view */
    int bpb;                    /* the volume's BIOS parameter block is known */
    uint32_t spc, reserved, fats, fat_size, root_cluster, data_start;
    /* The FAT sectors the guest read while following a folder's chain: the
     * entries for the low clusters that folders live in are in the first
     * sectors, so eight of them cover a library's directories.
     * shortcut: a folder whose chain entries the guest never read, or whose
     * chain runs past the 64-cluster walk bound, stays unknown beyond its
     * first cluster, and such a selection uses the fallback; raise FAT_CACHE
     * or read the FAT directly if a real library hits that. */
    struct { uint32_t sector; uint8_t bytes[512]; } fat[FAT_CACHE];
    int nfat;
    struct media_dir *dirs;     /* the folders seen so far, by first cluster */
    int ndirs, cap_dirs;
    struct media_movie *movies; /* the movie files seen so far */
    int nmovies, cap_movies;
    struct media_track *tracks; /* the audio files seen so far */
    int ntracks, cap_tracks;
    char opened_track[NAME_LEN]; /* the track the guest opened, volume path */
    int track_serial;           /* track opens since the start */
    char opened[NAME_LEN];      /* the movie file the guest read, volume path */
    int serial;                 /* movie-file reads since the start */
    int select_serial;          /* the serial when the guest last selected */
    int opened_serial;          /* the serial of the last movie read */
} m;

/* little-endian fields of a FAT structure; le16, because video.c has rd16 */
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The volumes the same library can be mounted at, in the order the player
 * has them: its own vPod drive first, then a manual read-only test mount,
 * then the guest disk's mount. */
static const char *const g_volumes[] = {
    "/media/internal/music",    /* the platform's loop mount of the vPod drive */
    "/mnt/ipod",                /* a manual read-only mount for a test */
    "/data/podium/disk",        /* the guest disk's own mount */
};

/* A folder drive (VDISK naming a directory) is the volume root itself: the
 * host path of a volume path is VDISK/<vpath>, the same as PODIUM_MEDIA.
 * A disk-image VDISK is a regular file and stays with the mounts below. */
static const char *vdisk_folder_root(void) {
    const char *vd = getenv("VDISK");
    struct stat st;
    if (vd && *vd && stat(vd, &st) == 0 && S_ISDIR(st.st_mode)) return vd;
    return NULL;
}

#ifdef __linux__
/* Trim a trailing newline in place. */
static void chomp(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = 0;
}

/* Read one short line from a file. Returns 0 on success, -1 on failure. */
static int read_line_file(const char *path, char *out, size_t n) {
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    int ok = fgets(out, (int)n, f) != NULL;
    fclose(f);
    if (!ok) return -1;
    chomp(out);
    return out[0] ? 0 : -1;
}

/* The Classic volume at /mnt/ipod is a read-only loop mount made before the
 * guest starts. When a computer syncs files through the guest's USB bridge,
 * the runner writes the data partition directly, while that loop mount keeps
 * its own cached FAT and directory data: after a sync it answers EIO or shows
 * stale files, and the movie helper cannot open the film the guest just
 * chose (the guest's video plane then shows green with no decoder frames).
 * Refresh that mount from the same loop backing file and offset before media
 * paths are resolved, so every movie open sees the disk as it is now. */
static void refresh_media_mount(void) {
    if (getenv("PODIUM_MEDIA") || vdisk_folder_root()) return;  /* a test, a config or a folder drive owns the root */
    FILE *f = fopen("/proc/mounts", "re");
    if (!f) return;
    char line[1024], dev[256] = "", mp[256] = "", fstype[32] = "";
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%255s %255s %31s", dev, mp, fstype) == 3 &&
            !strcmp(mp, "/mnt/ipod")) break;
        dev[0] = mp[0] = fstype[0] = 0;
    }
    fclose(f);
    if (!dev[0] || strncmp(dev, "/dev/loop", 9) != 0) return;
    const char *loop = dev + 5;               /* "loopN" */
    char path[320], backing[256] = "", offset[32] = "";
    snprintf(path, sizeof path, "/sys/block/%s/loop/backing_file", loop);
    if (read_line_file(path, backing, sizeof backing) != 0) return;
    snprintf(path, sizeof path, "/sys/block/%s/loop/offset", loop);
    if (read_line_file(path, offset, sizeof offset) != 0) return;
    if (backing[0] != '/' || access(backing, R_OK) != 0) return;
    if (umount2("/mnt/ipod", MNT_DETACH) != 0 && errno != EINVAL) {
        fprintf(stderr, "media: cannot refresh /mnt/ipod: %s\n", strerror(errno));
        return;
    }
    char opts[96];
    snprintf(opts, sizeof opts, "ro,loop,offset=%s", offset);
    pid_t pid = fork();
    if (pid == 0) {
        execl("/bin/mount", "mount", "-t", fstype, "-o", opts, backing,
              "/mnt/ipod", (char *)NULL);
        execl("/usr/bin/mount", "mount", "-t", fstype, "-o", opts, backing,
              "/mnt/ipod", (char *)NULL);
        _exit(127);
    }
    if (pid < 0) return;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fprintf(stderr, "media: could not refresh /mnt/ipod (%s, offset %s)\n",
                backing, offset);
    else
        fprintf(stderr, "media: refreshed /mnt/ipod (%s, offset %s)\n", backing, offset);
}
#else
static void refresh_media_mount(void) {}
#endif

/* The host path of a volume path through the player's mounts (or PODIUM_MEDIA,
 * a volume root a test or a config overrides). */
static void host_path(char *out, size_t n, const char *vpath) {
    const char *env = getenv("PODIUM_MEDIA");
    if ((!env || !*env) && vdisk_folder_root()) env = vdisk_folder_root();
    if (env && *env) { snprintf(out, n, "%s/%s", env, vpath); return; }
    for (size_t i = 0; i < sizeof g_volumes / sizeof g_volumes[0]; i++) {
        snprintf(out, n, "%s/%s", g_volumes[i], vpath);
        if (access(out, R_OK) == 0) return;
    }
    snprintf(out, n, "%s/%s", g_volumes[0], vpath);  /* for the error the decode prints */
}

static int is_movie(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return 0;
    return !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".mov");
}

/* Audio files the guest streams from the same Music tree. A track is the
 * file a player opens to decode, so the first read of its first cluster is
 * the guest starting it, exactly like a movie. */
static int is_audio(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return 0;
    return !strcasecmp(dot, ".mp3") || !strcasecmp(dot, ".m4a") ||
           !strcasecmp(dot, ".aac") || !strcasecmp(dot, ".wav") ||
           !strcasecmp(dot, ".aif") || !strcasecmp(dot, ".aiff") ||
           !strcasecmp(dot, ".m4b") || !strcasecmp(dot, ".alac");
}

/* The 8.3 name of a directory entry, with its case flags, or "" when the
 * entry is the dot entry or a volume label. */
static void sfn_name(const uint8_t *e, char *out, size_t len) {
    char base[9], ext[4];
    memcpy(base, e, 8);
    base[8] = 0;
    int nb = 8;
    while (nb && base[nb - 1] == ' ') base[--nb] = 0;
    memcpy(ext, e + 8, 3);
    ext[3] = 0;
    int ne = 3;
    while (ne && ext[ne - 1] == ' ') ext[--ne] = 0;
    if (e[12] & 0x08) for (int i = 0; i < nb; i++) if (base[i] >= 'A' && base[i] <= 'Z') base[i] += 32;
    if (e[12] & 0x10) for (int i = 0; i < ne; i++) if (ext[i] >= 'A' && ext[i] <= 'Z') ext[i] += 32;
    if (ne) snprintf(out, len, "%s.%s", base, ext);
    else snprintf(out, len, "%s", base);
}

/* the checksum over the 8.3 name that a long-name entry carries */
static uint8_t sfn_sum(const uint8_t *e) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + e[i]);
    return sum;
}

/* UTF-16 to UTF-8. A surrogate pair (a character outside the BMP) leaves the
 * name empty so the caller uses the 8.3 name instead. */
static void utf8_name(const uint16_t *u, int units, char *out, size_t len) {
    size_t n = 0;
    for (int i = 0; i < units && n + 4 < len; i++) {
        uint32_t c = u[i];
        if (!c || c == 0xffff) break;
        if (c >= 0xd800 && c <= 0xdfff) { out[0] = 0; return; }
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) {
            out[n++] = (char)(0xc0 | (c >> 6));
            out[n++] = (char)(0x80 | (c & 0x3f));
        } else {
            out[n++] = (char)(0xe0 | (c >> 12));
            out[n++] = (char)(0x80 | ((c >> 6) & 0x3f));
            out[n++] = (char)(0x80 | (c & 0x3f));
        }
    }
    out[n] = 0;
}

/* Grow a map by one entry; the map is read on every guest disk read, so a
 * library larger than the first allocation keeps working. */
static int grow_dirs(void) {
    if (m.ndirs < m.cap_dirs) return 0;
    int cap = m.cap_dirs ? m.cap_dirs * 2 : 64;
    struct media_dir *p = realloc(m.dirs, (size_t)cap * sizeof *p);
    if (!p) return -1;
    m.dirs = p;
    m.cap_dirs = cap;
    return 0;
}

static int grow_movies(void) {
    if (m.nmovies < m.cap_movies) return 0;
    int cap = m.cap_movies ? m.cap_movies * 2 : 64;
    struct media_movie *p = realloc(m.movies, (size_t)cap * sizeof *p);
    if (!p) return -1;
    m.movies = p;
    m.cap_movies = cap;
    return 0;
}

static int grow_tracks(void) {
    if (m.ntracks < m.cap_tracks) return 0;
    int cap = m.cap_tracks ? m.cap_tracks * 2 : 64;
    struct media_track *p = realloc(m.tracks, (size_t)cap * sizeof *p);
    if (!p) return -1;
    m.tracks = p;
    m.cap_tracks = cap;
    return 0;
}

static void add_dir(uint32_t cluster, const char *parent, const char *name) {
    char path[NAME_LEN];
    snprintf(path, sizeof path, "%s%s%s", parent[0] ? parent : "", parent[0] ? "/" : "", name);
    for (int i = 0; i < m.ndirs; i++)
        if (m.dirs[i].cluster == cluster || !strcmp(m.dirs[i].path, path)) return;
    if (grow_dirs() < 0) return;
    m.dirs[m.ndirs].cluster = cluster;
    snprintf(m.dirs[m.ndirs].path, sizeof m.dirs[0].path, "%s", path);
    m.ndirs++;
}

static void add_movie(uint32_t cluster, const char *dir, const char *name) {
    char path[NAME_LEN];
    snprintf(path, sizeof path, "%s%s%s", dir[0] ? dir : "", dir[0] ? "/" : "", name);
    for (int i = 0; i < m.nmovies; i++)
        if (!strcmp(m.movies[i].path, path)) return;
    if (grow_movies() < 0) return;
    m.movies[m.nmovies].cluster = cluster;
    snprintf(m.movies[m.nmovies].path, sizeof m.movies[0].path, "%s", path);
    m.nmovies++;
}

static void add_track(uint32_t cluster, const char *dir, const char *name) {
    char path[NAME_LEN];
    snprintf(path, sizeof path, "%s%s%s", dir[0] ? dir : "", dir[0] ? "/" : "", name);
    for (int i = 0; i < m.ntracks; i++)
        if (!strcmp(m.tracks[i].path, path)) return;
    if (grow_tracks() < 0) return;
    m.tracks[m.ntracks].cluster = cluster;
    snprintf(m.tracks[m.ntracks].path, sizeof m.tracks[0].path, "%s", path);
    m.ntracks++;
}

/* The next cluster of c from a FAT sector the guest read, or 0 when the
 * entry is not in the cache or ends the chain. */
static uint32_t fat_next(uint32_t c) {
    uint32_t sec = (c * 4) / 512, off = (c * 4) % 512;
    for (int i = 0; i < m.nfat; i++) {
        if (m.fat[i].sector != sec) continue;
        uint32_t v = le32(m.fat[i].bytes + off) & 0x0fffffffu;
        return v >= 0x0ffffff8u ? 0 : v;
    }
    return 0;                   /* the guest has not read that FAT sector yet */
}

/* The folder whose cluster chain holds c, or -1. The first cluster of each
 * known folder is checked first, so the common read stays one comparison per
 * folder; the chain walk covers a folder's later clusters (a Music folder
 * with more entries than one cluster). */
static int dir_of_cluster(uint32_t c) {
    for (int d = 0; d < m.ndirs; d++) if (m.dirs[d].cluster == c) return d;
    for (int d = 0; d < m.ndirs; d++) {
        uint32_t x = m.dirs[d].cluster;
        for (int hop = 0; hop < 64; hop++) {
            uint32_t n = fat_next(x);
            if (!n) break;
            if (n == c) return d;
            x = n;
        }
    }
    return -1;
}

/* Scan one 512-byte sector of a known folder: learn its subfolders and its
 * movie files, and record the movie whose first cluster the guest read. A
 * folder's later clusters are scanned the same way; their entries carry the
 * same folder path. */
static void scan_dir(const uint8_t *s, const struct media_dir *dir) {
    static const int pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    uint16_t u[LFN_UNITS];
    int max = 0;
    unsigned have = 0;
    uint8_t sum = 0;
    for (int off = 0; off + 32 <= 512; off += 32) {
        const uint8_t *e = s + off;
        if (e[0] == 0x00) break;                        /* end of the folder */
        if (e[0] == 0xe5) { max = 0; have = 0; continue; }  /* deleted entry */
        if (e[11] == 0x0f) {                            /* a long-name part */
            int seq = e[0] & 0x3f;
            if (e[0] & 0x40) { max = seq; have = 0; memset(u, 0, sizeof u); }
            sum = e[13];
            if (seq >= 1 && seq <= 20) {
                int base = (seq - 1) * 13;
                for (int i = 0; i < 13 && base + i < LFN_UNITS; i++) u[base + i] = le16(e + pos[i]);
                have |= 1u << seq;
            }
            continue;
        }
        if (e[11] & 0x08) { max = 0; have = 0; continue; }   /* volume label */
        char name[NAME_LEN];
        unsigned need = max >= 30 ? 0xffffffffu : ((1u << (max + 1)) - 2u);
        if (max > 0 && (have & need) == need && sum == sfn_sum(e))
            utf8_name(u, max * 13, name, sizeof name);
        else
            name[0] = 0;
        if (!name[0]) sfn_name(e, name, sizeof name);
        max = 0;
        have = 0;
        if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..")) continue;
        uint32_t cluster = ((uint32_t)le16(e + 20) << 16) | le16(e + 26);
        if (e[11] & 0x10) add_dir(cluster, dir->path, name);
        else if (is_movie(name)) add_movie(cluster, dir->path, name);
        else if (is_audio(name)) add_track(cluster, dir->path, name);
    }
}

/* The guest's disk sectors: the MBR at 0, the volume's boot sector at
 * vol_start, then the volume's data. A read of a known folder's cluster is a
 * path lookup (the guest opening a file); a read of a movie's first cluster
 * is the guest starting that movie. */
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf) {
    for (uint32_t i = 0; i < n; i++) {
        uint64_t a = lba + i;
        const uint8_t *s = buf + (size_t)i * 512;
        if (!m.mbr && a == 0) {
            for (int p = 0; p < 4; p++) {
                const uint8_t *e = s + 0x1be + p * 16;
                if (e[4] == 0x0b || e[4] == 0x0c) {
                    m.vol_start = le32(e + 8);
                    m.vol_start_alt = m.vol_start * 8u;
                    m.mbr = 1;
                    break;
                }
            }
            continue;
        }
        if (m.mbr && !m.bpb && (a == m.vol_start || a == m.vol_start_alt)) {
            uint32_t bps = le16(s + 11);
            if ((bps == 512 || bps == 4096) && s[13] && s[16] && le32(s + 36)) {
                /* Work in 512-byte disk sectors: the guest's ATA reads and this
                 * cache are 512 bytes, while a 4096-byte FAT sector is 8 of
                 * them. FAT entry packing and 32-byte directory entries keep
                 * the same byte offsets in either sector size. */
                uint32_t unit = bps / 512;
                m.spc = (uint32_t)s[13] * unit;
                m.reserved = (uint32_t)le16(s + 14) * unit;
                m.fats = s[16];
                m.fat_size = le32(s + 36) * unit;
                m.root_cluster = le32(s + 44);
                m.data_start = m.reserved + m.fats * m.fat_size;
                m.vol_start = a;        /* this candidate is the volume base */
                m.bpb = 1;
                add_dir(m.root_cluster, "", "");
            }
            continue;
        }
        if (!m.bpb) continue;
        /* The guest's own FAT reads carry the folder chains; keep the sectors
         * so dir_of_cluster() can follow a folder past its first cluster. */
        if (a >= m.vol_start + m.reserved &&
            a < m.vol_start + m.reserved + (uint64_t)m.fats * m.fat_size) {
            uint32_t sec = (uint32_t)(a - m.vol_start - m.reserved) % m.fat_size;
            int slot = -1;
            for (int i = 0; i < m.nfat; i++) if (m.fat[i].sector == sec) { slot = i; break; }
            if (slot < 0 && m.nfat < FAT_CACHE) slot = m.nfat++;
            if (slot < 0) {                 /* keep the low sectors: folders live there */
                slot = 0;
                for (int i = 1; i < m.nfat; i++) if (m.fat[i].sector > m.fat[slot].sector) slot = i;
            }
            m.fat[slot].sector = sec;
            memcpy(m.fat[slot].bytes, s, 512);
            continue;
        }
        if (a < m.vol_start + m.data_start) continue;
        uint32_t cluster = (uint32_t)(a - m.vol_start - m.data_start) / m.spc + 2;
        int dir = dir_of_cluster(cluster);
        if (dir >= 0) { scan_dir(s, &m.dirs[dir]); continue; }
        for (int v = 0; v < m.nmovies; v++) {
            if (m.movies[v].cluster != cluster) continue;
            /* A repeat read of the same movie's first cluster is the guest
             * opening it again (a second play): it counts as a read for the
             * select guard even though the path is unchanged, and the trace
             * says so instead of leaving the identity implicit. */
            m.serial++;
            m.opened_serial = m.serial;
            int again = m.opened[0] && !strcmp(m.opened, m.movies[v].path);
            snprintf(m.opened, sizeof m.opened, "%s", m.movies[v].path);
            char host[1024];
            host_path(host, sizeof host, m.opened);
            fprintf(stderr, "media: the guest %s %s -> %s\n",
                    again ? "re-read" : "read", m.opened, host);
            break;
        }
        for (int v = 0; v < m.ntracks; v++) {
            if (m.tracks[v].cluster != cluster) continue;
            m.track_serial++;
            snprintf(m.opened_track, sizeof m.opened_track, "%s", m.tracks[v].path);
            fprintf(stderr, "media: the guest opened track %s\n", m.opened_track);
            break;
        }
    }
}

void media_init(void) {
    free(m.dirs);
    free(m.movies);
    free(m.tracks);
    memset(&m, 0, sizeof m);
}

int media_serial(void) { return m.serial; }

int media_track_serial(void) { return m.track_serial; }

int media_track_path(char *out, size_t out_len) {
    if (!m.track_serial || !m.opened_track[0] || !out_len) return -1;
    snprintf(out, out_len, "%s", m.opened_track);
    return 0;
}

void media_select(const char *payload) {
    const char *p = payload ? payload : "";
    while (*p == ' ' || *p == '\t') p++;
    /* The payload names a stream, not a file: remember when the select
     * happened, so a movie read from before it is not taken as this select's
     * identity. */
    m.select_serial = m.serial;
    fprintf(stderr, "media: guest selected \"%s\" (stream, not a file)\n", p);
}

/* The first movie in one folder level of root: a movie file directly in
 * root, or in a subdirectory of root. */
static int scan_one(const char *root, char *out, size_t out_len) {
    DIR *d = opendir(root);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        int n = snprintf(path, sizeof path, "%s/%s", root, e->d_name);
        if (n < 0 || (size_t)n >= sizeof path) continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISREG(st.st_mode)) {
            if (is_movie(e->d_name)) {
                snprintf(out, out_len, "%s", path);
                closedir(d);
                return 0;
            }
            continue;
        }
        if (!S_ISDIR(st.st_mode)) continue;
        DIR *sub = opendir(path);
        if (!sub) continue;
        struct dirent *se;
        while ((se = readdir(sub))) {
            if (se->d_name[0] == '.') continue;
            if (!is_movie(se->d_name)) continue;
            n = snprintf(out, out_len, "%s/%s", path, se->d_name);
            if (n > 0 && (size_t)n < out_len) {
                closedir(sub);
                closedir(d);
                return 0;
            }
        }
        closedir(sub);
    }
    closedir(d);
    return -1;
}

/* The first movie on a volume: its standard iPod_Control/Music folder, then
 * the volume's own one-level tree. Used only for the tagged fallback. */
static int first_movie(char *out, size_t out_len) {
    const char *vols[4];
    int nv = 0;
    const char *env = getenv("PODIUM_MEDIA");
    if ((!env || !*env) && vdisk_folder_root()) env = vdisk_folder_root();
    if (env && *env) {
        vols[nv++] = env;                       /* a test or a config override */
    } else {
        for (size_t i = 0; i < sizeof g_volumes / sizeof g_volumes[0]; i++)
            vols[nv++] = g_volumes[i];
    }
    for (int v = 0; v < nv; v++) {
        char music[1024];
        int n = snprintf(music, sizeof music, "%s/iPod_Control/Music", vols[v]);
        if (n > 0 && (size_t)n < sizeof music && scan_one(music, out, out_len) == 0) return 0;
        if (scan_one(vols[v], out, out_len) == 0) return 0;
    }
    return -1;
}

int media_file(char *out, size_t out_len) {
    refresh_media_mount();
    if (m.opened[0] && m.opened_serial > m.select_serial) {
        host_path(out, out_len, m.opened);
        return 0;
    }
    /* shortcut: a guest that reads no movie file after this select gives no
     * identity, and the first movie on the media tree plays. Replace this
     * when such a guest hands over its own file identity. */
    if (first_movie(out, out_len) == 0) {
        fprintf(stderr, "media: no movie read since the select; falling back to %s\n", out);
        return 0;
    }
    return -1;
}

int media_current(char *out, size_t out_len) {
    refresh_media_mount();
    if (!m.opened[0]) return -1;
    host_path(out, out_len, m.opened);
    return 0;
}
