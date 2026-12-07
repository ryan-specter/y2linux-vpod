/* The movie file identity: see media.h.
 *
 * The guest's disk is the iPod disk image: an MBR, the firmware partition, and
 * a FAT32 volume with the library (the host mounts the same volume at /mnt/ipod).
 * The guest opens a movie by resolving its path through the FAT, which reads
 * the folder's sectors; then it reads the movie's first cluster to start the
 * stream. This module learns the folder layout from the guest's own reads and
 * matches the first cluster of a movie file against them. No directory scan
 * on the host decides what plays.
 *
 * The passthru select is kept only for the log: "passthru:0 0" is identical
 * for every row in this firmware, so it cannot name the file.
 */
#define _GNU_SOURCE
#include "media.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define HOST_ROOT   "/mnt/ipod"     /* where the same volume is mounted */
#define MAX_DIRS    128
#define MAX_MOVIES  64
#define NAME_LEN    256
#define LFN_UNITS   260

struct media_dir { uint32_t cluster; char path[NAME_LEN]; };
struct media_movie { uint32_t cluster; char path[NAME_LEN]; };

static struct {
    int mbr;                    /* the partition table is known */
    uint32_t vol_start;         /* the FAT32 volume's first sector */
    int bpb;                    /* the volume's BIOS parameter block is known */
    uint32_t spc, reserved, fats, fat_size, root_cluster, data_start;
    struct media_dir dirs[MAX_DIRS];
    int ndirs;
    struct media_movie movies[MAX_MOVIES];
    int nmovies;
    char selected[512];         /* the guest's mp_selectplay payload */
    char opened[NAME_LEN];      /* the movie file the guest read, volume path */
    int serial;                 /* movie-file reads since the start */
} m;

/* little-endian fields of a FAT structure; le16, because video.c has rd16 */
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int is_movie(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return 0;
    return !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".mov");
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

static void add_dir(uint32_t cluster, const char *parent, const char *name) {
    char path[NAME_LEN];
    snprintf(path, sizeof path, "%s%s%s", parent[0] ? parent : "", parent[0] ? "/" : "", name);
    for (int i = 0; i < m.ndirs; i++)
        if (m.dirs[i].cluster == cluster || !strcmp(m.dirs[i].path, path)) return;
    /* shortcut: the map holds 128 folders, and the library has fewer in every
     * layout this player builds; past that the identity falls back to the
     * first movie. Replace with a dynamic list when a card is seen with more. */
    if (m.ndirs >= MAX_DIRS) return;
    m.dirs[m.ndirs].cluster = cluster;
    snprintf(m.dirs[m.ndirs].path, sizeof m.dirs[0].path, "%s", path);
    m.ndirs++;
}

static void add_movie(uint32_t cluster, const char *dir, const char *name) {
    char path[NAME_LEN];
    snprintf(path, sizeof path, "%s%s%s", dir[0] ? dir : "", dir[0] ? "/" : "", name);
    for (int i = 0; i < m.nmovies; i++)
        if (!strcmp(m.movies[i].path, path)) return;
    /* shortcut: 64 movie files are tracked; a larger movie library would need
     * more than the fallback for the untracked ones. */
    if (m.nmovies >= MAX_MOVIES) return;
    m.movies[m.nmovies].cluster = cluster;
    snprintf(m.movies[m.nmovies].path, sizeof m.movies[0].path, "%s", path);
    m.nmovies++;
}

/* Scan one 512-byte sector of a known folder: learn its subfolders and its
 * movie files, and record the movie whose first cluster the guest read. */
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
                    m.mbr = 1;
                    break;
                }
            }
            continue;
        }
        if (m.mbr && !m.bpb && a == m.vol_start) {
            if (le16(s + 11) == 512 && s[13] && s[16] && le32(s + 36)) {
                m.spc = s[13];
                m.reserved = le16(s + 14);
                m.fats = s[16];
                m.fat_size = le32(s + 36);
                m.root_cluster = le32(s + 44);
                m.data_start = m.reserved + m.fats * m.fat_size;
                m.bpb = 1;
                add_dir(m.root_cluster, "", "");
            }
            continue;
        }
        if (!m.bpb) continue;
        if (a < (uint64_t)m.vol_start + m.data_start) continue;
        uint32_t cluster = (uint32_t)(a - m.vol_start - m.data_start) / m.spc + 2;
        int dir = -1;
        for (int d = 0; d < m.ndirs; d++) if (m.dirs[d].cluster == cluster) { dir = d; break; }
        if (dir >= 0) { scan_dir(s, &m.dirs[dir]); continue; }
        for (int v = 0; v < m.nmovies; v++) {
            if (m.movies[v].cluster != cluster) continue;
            m.serial++;
            if (!strcmp(m.opened, m.movies[v].path)) break;
            snprintf(m.opened, sizeof m.opened, "%s", m.movies[v].path);
            fprintf(stderr, "media: the guest read %s -> %s/%s\n", m.opened, HOST_ROOT, m.opened);
            break;
        }
    }
}

void media_init(void) {
    memset(&m, 0, sizeof m);
}

int media_serial(void) { return m.serial; }

void media_select(const char *payload) {
    const char *p = payload ? payload : "";
    while (*p == ' ' || *p == '\t') p++;
    snprintf(m.selected, sizeof m.selected, "%s", p);
    fprintf(stderr, "media: guest selected \"%s\"\n", m.selected);
}

/* The first movie on the media tree, one level of subdirectories deep
 * (iPod_Control/Music/F03/HQSC.m4v). Used only for the tagged fallback. */
static int first_movie(char *out, size_t out_len) {
    const char *roots[] = {
        getenv("PODIUM_MEDIA"), "/mnt/ipod/iPod_Control/Music",
        "/data/podium/disk/iPod_Control/Music", "/data/podium/test-media"
    };
    for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        const char *root = roots[i];
        if (!root || !*root) continue;
        DIR *d = opendir(root);
        if (!d) continue;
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
    }
    return -1;
}

int media_file(char *out, size_t out_len) {
    if (m.opened[0]) {
        snprintf(out, out_len, "%s/%s", HOST_ROOT, m.opened);
        return 0;
    }
    /* shortcut: a guest that never reads a movie file through the IDE disk
     * leaves no identity, and the first .m4v on the media tree plays.
     * Replace this when such a guest hands over its own file identity (this
     * firmware's passthru select carries only "0 0"). */
    if (first_movie(out, out_len) == 0) {
        fprintf(stderr, "media: the guest opened no movie; falling back to %s\n", out);
        return 0;
    }
    return -1;
}
