/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The virtual disk: the iPod's disk, built from a folder.
 *
 * Layout, as the disk of an iPod:
 *   sector 0        partition table: 1 = the firmware (type 0) at 63,
 *                   2 = FAT32 (type 0x0b) from PART_LBA to the end
 *   63 ...          the firmware partition: the Firmware-* file of the IPSW
 *   PART_LBA ...    the FAT32 volume
 *
 * The volume is made from the folder tree of the configuration, and the
 * lines of the manifest add more files (the music, at the short names of
 * iTunes). Nothing is copied: a read of file data reads the host file, and
 * the boot sector, the FAT and the folder entries are made in memory. Each
 * file and folder has one contiguous run of clusters. The volume has the
 * size of the configuration; the space that the volume does not use and
 * that is not free (other data on the host) is marked as bad clusters, so
 * the iPod shows the free space of the host.
 *
 * The volume is read only here. The IDE model keeps the guest's writes in
 * its overlay (dev_ide.c), which the snapshot saves. The layout id says
 * whether written sectors still fit: it changes with each name, size and
 * date, and with the free space in steps of 1/64 of the disk.
 */
#define _GNU_SOURCE
#include "vdisk.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "vpod-store.h"

#define ATA_SECTOR      512u
#define FW_BLOCK        63u
#define VIDEO_PART_LBA  32768u
#define RESERVED        32u
#define NFATS           2u
#define FSINFO_SECTOR   1u
#define BACKUP_SECTOR   6u
#define DIRENT          32u
#define EOC             0x0fffffffu
#define BAD_CLUSTER     0x0ffffff7u
#define MIN_CLUSTERS    65525u          /* fewer is FAT16 */
#define FREE_QUANT      (16ULL << 20)   /* gentle 16 MiB rounding for free space >= 32 MiB */
#define FAT32_MAX_CLUST 0x0fffffe0ULL   /* safe ceiling below 0x0ffffff0 EOC/bad markers */
#define FD_CACHE        8

struct node {
    char *name;                 /* the long name (UTF-8), NULL for the root */
    uint8_t sfn[11];            /* the 8.3 name, padded with spaces */
    int lfn;                    /* 1: long-name entries before the 8.3 entry */
    int is_dir;
    char *host;                 /* a file: the host file */
    uint64_t size;
    time_t mtime;
    uint32_t first, nclusters;
    struct node *parent, *child, *next;
    uint8_t *dir;               /* a folder: its entries, nclusters clusters */
};

struct run {
    uint32_t first, n;
    struct node *node;                      /* data source for the cluster run */
    uint64_t host_off;                      /* byte offset in node->host for this run */
};

/* A write overlay extent. Extents are sorted by lba and never overlap. The
 * bytes live in a temporary file, so writing a large library through guest
 * ATA does not grow RAM without bound. */
struct ov_extent { uint64_t lba; uint32_t n; uint64_t off; };

/* A node of the current FAT32 directory tree, parsed from the volume (base
 * layout plus the guest's overlay). Used to sync host files and to rebuild
 * the live cluster map after a flush. */
struct fnode {
    char *name;
    char *path;                             /* relative path with '/', root = "" */
    char *host;                             /* host path under vd.root (files and dirs) */
    int is_dir;
    uint32_t first, nclusters;
    uint64_t size;
    uint32_t chain_hash;                    /* cluster chain fingerprint */
    int hosted;                             /* this path came from the host folder */
    int odd;                                /* a name no guest may create */
    int held;                               /* the host owns this path: guest data stays in the overlay */
    int retry;                              /* the last flush could not put this file in place */
    uint64_t stamp;                         /* the host file as last seen, 0 when absent */
    uint64_t sum;                           /* content we last wrote there, 0 when unknown */
    char *tmp;                              /* staged content during a flush */
    const char *src;                        /* a manifest's file elsewhere, read until the guest changes it */
    struct fnode *parent, *child, *next;
};

/* Cluster runs serving regular files after a flush, plus the synthetic nodes
 * they point at. Rebuilt together on every successful flush. */
struct live_node { struct node node; };

static struct fnode *parse_fat_tree(void);
static int adopt_base(struct fnode *f, struct node *n);
static void snaptree_free(struct fnode *n);
static int flush_live(void);
static void vdisk_base_read(uint64_t lba, uint32_t n, uint8_t *buf);

static struct {
    int active;
    int live;                               /* 1: host folder receives guest writes */
    int dirty;                              /* 1: overlay has sectors since last flush */
    int data_dirty;                         /* 1: volume data region wrote since flush */
    uint32_t lsec;                          /* logical block / FAT sector bytes: 512 or 4096 */
    uint32_t per_lsec;                      /* 512-byte ATA sectors per logical block: 1 or 8 */
    uint64_t sectors;                       /* total disk size in 512-byte ATA sectors */
    int fw_fd;
    uint32_t fw_blocks;                     /* firmware partition length in logical blocks */
    uint32_t table_block;                   /* Classic: presented partition table block, else 0 */
    uint32_t part_block;                    /* FAT32 partition start in logical blocks */
    uint32_t vol_sectors, spc, fat_sectors, clusters;
    uint32_t alloc_end, bad_end;            /* clusters [alloc_end, bad_end) are bad */
    struct node *root;
    struct run *runs;
    uint32_t nruns, runs_cap;
    /* The runs as laid out at open. The base FAT comes from these alone: every
     * later change of the guest is in the overlay, and rebuild_runs() walks
     * that FAT while it replaces `runs`. */
    struct run *fat_runs;
    uint32_t nfat_runs;
    uint32_t layout, serial;
    struct { struct node *node; int fd; unsigned age; } fds[FD_CACHE];
    unsigned age;
    /* write overlay */
    int ov_fd;
    char *ov_path;
    uint64_t ov_end;
    struct ov_extent *ov;
    uint32_t nov, ov_cap;
    /* snapshot of the volume tree last synced to the folder */
    struct fnode *snap;
    struct node **live_nodes;
    uint32_t nlive_nodes, live_nodes_cap;
    const char *root_path;
    char *store;                            /* .vpod-store when the root is a store's drive */
    uint64_t room;                          /* bytes left for media from outside the store */
} vd = { .fw_fd = -1, .ov_fd = -1 };

static uint32_t cluster_bytes(void) { return vd.spc * vd.lsec; }
static uint32_t cluster_ata(void) { return vd.spc * vd.per_lsec; }
/* Classic (4 KiB blocks): the firmware lives at block 1 like podium-drive's
 * classic-view and the repaired iPod disk; block 0 is the MBR. Video keeps 63. */
static uint32_t fw_block(void) { return vd.lsec == 4096u ? 1u : FW_BLOCK; }
static uint64_t fw_ata_lba(void) { return (uint64_t)fw_block() * vd.per_lsec; }
static uint64_t fw_ata_sectors(void) { return (uint64_t)vd.fw_blocks * vd.per_lsec; }
static uint64_t table_ata_lba(void) { return (uint64_t)vd.table_block * vd.per_lsec; }
static uint64_t part_ata_lba(void) { return (uint64_t)vd.part_block * vd.per_lsec; }

/* ---------- the tree ---------- */

static struct node *node_new(struct node *parent, const char *name, int is_dir) {
    struct node *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    n->name = name ? strdup(name) : NULL;
    n->is_dir = is_dir;
    n->parent = parent;
    if (parent) {                                       /* sorted by name: the same layout for the same folder */
        struct node **p = &parent->child;
        while (*p && strcmp((*p)->name, name) < 0) p = &(*p)->next;
        n->next = *p;
        *p = n;
    }
    return n;
}

static struct node *find_child(struct node *dir, const char *name) {
    for (struct node *c = dir->child; c; c = c->next)
        if (!strcasecmp(c->name, name)) return c;       /* FAT names do not depend on case */
    return NULL;
}

static void node_free(struct node *n) {
    while (n) {
        struct node *next = n->next;
        node_free(n->child);
        free(n->name);
        free(n->host);
        free(n->dir);
        free(n);
        n = next;
    }
}

static void set_file(struct node *n, const char *host, const struct stat *st) {
    free(n->host);
    n->host = strdup(host);
    n->size = (uint64_t)st->st_size;
    n->mtime = st->st_mtime;
}

/* Host-owned folders that are not part of the iPod drive: Y2's hidden
 * .vpod working folder and the metadata/trash folders a desktop OS puts on
 * a removable card. A card's own music, iPod_Control, .rockbox and photos
 * are all kept. */
static int scan_skip(const char *name) {
    static const char *const skip[] = {
        ".vpod", ".vpod-store", ".Spotlight-V100", ".fseventsd", ".Trashes", "lost+found",
        "$RECYCLE.BIN", "System Volume Information",
    };
    for (unsigned i = 0; i < sizeof skip / sizeof skip[0]; i++)
        if (!strcmp(name, skip[i])) return 1;
    return 0;
}

/* Whether a live volume must leave a host file out: FAT32 holds under 4 GiB,
 * and writing a clamped file back would cut it short. */
static int too_big(const char *path, const struct stat *st) {
    if (!vd.live || (uint64_t)st->st_size <= 0xffffffffu) return 0;
    fprintf(stderr, "vdisk: %s is over 4 GiB and stays off the volume\n", path);
    return 1;
}

static void scan(const char *path, struct node *dir) {
    DIR *d = opendir(path);
    struct dirent *e;
    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (scan_skip(e->d_name)) continue;
        char *p;
        struct stat st;
        if (asprintf(&p, "%s/%s", path, e->d_name) < 0) continue;
        if ((vd.store ? store_lstat(p, &st) : stat(p, &st)) == 0) {
            if (S_ISDIR(st.st_mode)) {
                struct node *n = node_new(dir, e->d_name, 1);
                if (n) { n->mtime = st.st_mtime; scan(p, n); }
            } else if (S_ISREG(st.st_mode) && !too_big(p, &st)) {
                struct node *n = node_new(dir, e->d_name, 0);
                if (n) set_file(n, p, &st);
            }
        }
        free(p);
    }
    closedir(d);
}

/* Show the host file at `line` in the volume. `line` is cut up on the way. */
static void add_path(char *line, const char *host, struct stat st) {
    struct node *dir = vd.root;
    char *save = NULL;
    char *part = strtok_r(line, "/", &save);
    while (part) {
        char *next = strtok_r(NULL, "/", &save);
        struct node *c = find_child(dir, part);
        if (next) {                                     /* a folder on the way */
            if (!c) { c = node_new(dir, part, 1); if (!c) return; c->mtime = st.st_mtime; }
            if (!c->is_dir) return;
            dir = c;
        } else {
            if (c && (c->is_dir || vd.store)) return;   /* in a store the first file keeps its place */
            if (!c) c = node_new(dir, part, 0);
            if (c) set_file(c, host, &st);
        }
        part = next;
    }
}

/* one manifest line: "path in the volume<TAB>host file" */
static void manifest_line(char *line) {
    char *tab = strchr(line, '\t');
    if (!tab) return;
    *tab = 0;
    char *host = tab + 1;
    host[strcspn(host, "\r\n")] = 0;
    struct stat st;
    if (getenv("VDISK_TRACE"))
        fprintf(stderr, "vdisk: manifest line '%s' host '%s' stat=%d\n", line, host, stat(host, &st));
    if (stat(host, &st) != 0 || !S_ISREG(st.st_mode) || too_big(host, &st)) return;
    if (vd.store && (uint64_t)st.st_size > vd.room) return;
    add_path(line, host, st);
}

/* Bytes the tree below n takes on the volume, rounded up per file. */
static uint64_t tree_bytes(const struct node *n) {
    uint64_t sum = (n->size + 0x7fff) & ~(uint64_t)0x7fff;
    for (const struct node *c = n->child; c; c = c->next) sum += tree_bytes(c);
    return sum;
}

/* A media file from outside the store joins the volume where it stands. It
 * is only read: adopt_base() marks it as a file from elsewhere. */
static void add_shared(void *ctx, const char *host, const char *vol, const struct stat *st) {
    (void)ctx;
    char line[STORE_PATH];
    uint64_t need = ((uint64_t)st->st_size + 0x7fff) & ~(uint64_t)0x7fff;
    if (need > vd.room) return;
    vd.room -= need;
    snprintf(line, sizeof line, "%s", vol);
    add_path(line, host, *st);
}

static void read_manifest(const char *path) {
    FILE *f = path ? fopen(path, "r") : NULL;
    char line[2048];
    if (!f) return;
    while (fgets(line, sizeof line, f)) manifest_line(line);
    fclose(f);
}

/* ---------- 8.3 names ---------- */

static int sfn_valid(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr("!#$%&'()-@^_`{}~", c));
}

/* The 8.3 name of n. Without a change from the long name (upper case, 8.3)
 * no long-name entries; else "BASE~N.EXT", unique among the earlier
 * children of the folder. */
static void make_sfn(struct node *n) {
    char base[16] = "", ext[4] = "";
    const char *name = n->name, *dot = strrchr(name, '.');
    if (dot == name) dot = NULL;                        /* ".name": no extension */
    int exact = strlen(name) <= 12, nb = 0, ne = 0;
    for (const char *p = name; *p && (!dot || p < dot); p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '.') { exact = 0; continue; }
        if (c >= 'a' && c <= 'z') { c = (unsigned char)(c - 32); exact = 0; }
        if (!sfn_valid(c)) { c = '_'; exact = 0; }
        if (nb < 8) base[nb++] = (char)c; else exact = 0;
    }
    for (const char *p = dot ? dot + 1 : ""; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '.') { exact = 0; continue; }
        if (c >= 'a' && c <= 'z') { c = (unsigned char)(c - 32); exact = 0; }
        if (!sfn_valid(c)) { c = '_'; exact = 0; }
        if (ne < 3) ext[ne++] = (char)c; else exact = 0;
    }
    if (!nb) { base[0] = '_'; nb = 1; exact = 0; }
    for (int tail = 0; tail < 1000000; tail++) {
        uint8_t s[11];
        memset(s, ' ', sizeof s);
        if (tail == 0 && exact) {
            memcpy(s, base, (size_t)nb);
        } else {
            char t[12];
            int tl = snprintf(t, sizeof t, "~%d", tail + 1);
            int keep = nb < 8 - tl ? nb : 8 - tl;
            memcpy(s, base, (size_t)keep);
            memcpy(s + keep, t, (size_t)tl);
        }
        memcpy(s + 8, ext, (size_t)ne);
        int used = 0;
        for (struct node *c = n->parent->child; c && c != n; c = c->next)
            if (!memcmp(c->sfn, s, sizeof s)) { used = 1; break; }
        if (!used) {
            memcpy(n->sfn, s, sizeof s);
            n->lfn = !(tail == 0 && exact);
            return;
        }
    }
}

static void make_sfns(struct node *dir) {
    for (struct node *c = dir->child; c; c = c->next) {
        make_sfn(c);
        if (c->is_dir) make_sfns(c);
    }
}

/* UTF-8 to UTF-16: returns the number of units (at most max) */
static int utf16(const char *s, uint16_t *out, int max) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max) {
        uint32_t c = *p++;
        if (c >= 0xf0 && p[0] && p[1] && p[2]) { c = (c & 7) << 18 | (p[0] & 0x3fu) << 12 | (p[1] & 0x3fu) << 6 | (p[2] & 0x3fu); p += 3; }
        else if (c >= 0xe0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 0x3fu) << 6 | (p[1] & 0x3fu); p += 2; }
        else if (c >= 0xc0 && p[0]) { c = (c & 31) << 6 | (p[0] & 0x3fu); p += 1; }
        if (c >= 0x10000) {
            if (n + 2 > max) break;
            c -= 0x10000;
            out[n++] = (uint16_t)(0xd800 | (c >> 10));
            out[n++] = (uint16_t)(0xdc00 | (c & 0x3ff));
        } else {
            out[n++] = (uint16_t)c;
        }
    }
    return n;
}

#define LFN_MAX 255

static int lfn_entries(const struct node *n) {
    uint16_t u[LFN_MAX];
    int len = n->lfn ? utf16(n->name, u, LFN_MAX) : 0;
    return len ? len / 13 + 1 : 0;
}

/* ---------- clusters ---------- */

static int add_run(struct node *n) {
    if (vd.nruns == vd.runs_cap) {
        uint32_t cap = vd.runs_cap ? vd.runs_cap * 2 : 256;
        struct run *r = realloc(vd.runs, cap * sizeof *r);
        if (!r) return -1;
        vd.runs = r;
        vd.runs_cap = cap;
    }
    vd.runs[vd.nruns].first = n->first;
    vd.runs[vd.nruns].n = n->nclusters;
    vd.runs[vd.nruns].node = n;
    vd.runs[vd.nruns].host_off = 0;
    vd.nruns++;
    return 0;
}

static uint32_t dir_entries(const struct node *dir) {
    uint32_t e = dir->parent ? 2 : 1;                   /* "." and "..", or the volume label */
    for (const struct node *c = dir->child; c; c = c->next) e += (uint32_t)lfn_entries(c) + 1;
    return e;
}

/* clusters in tree order, the root first: returns -1 if the volume is too small */
static int allocate(struct node *n) {
    uint64_t bytes = n->is_dir ? (uint64_t)dir_entries(n) * DIRENT : n->size;
    uint64_t nc = (bytes + cluster_bytes() - 1) / cluster_bytes();
    if (n->is_dir && !nc) nc = 1;
    if (nc) {
        if (vd.alloc_end + nc > vd.clusters + 2) return -1;
        n->first = vd.alloc_end;
        n->nclusters = (uint32_t)nc;
        vd.alloc_end += (uint32_t)nc;
        if (add_run(n)) return -1;
    }
    for (struct node *c = n->child; c; c = c->next)
        if (allocate(c)) return -1;
    return 0;
}

/* The run of the sorted array `runs` that holds cluster c, or NULL. */
static struct run *run_in(struct run *runs, uint32_t n, uint32_t c) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (c < runs[mid].first) hi = mid;
        else if (c >= runs[mid].first + runs[mid].n) lo = mid + 1;
        else return &runs[mid];
    }
    return NULL;
}

static struct run *find_run(uint32_t c) { return run_in(vd.runs, vd.nruns, c); }

static uint32_t fat_entry(uint32_t c) {
    if (c == 0) return 0x0ffffff8u;                     /* the media byte */
    if (c == 1) return EOC;
    if (c < vd.alloc_end) {
        struct run *r = run_in(vd.fat_runs, vd.nfat_runs, c);
        if (!r) return 0;
        return c + 1 < r->first + r->n ? c + 1 : EOC;
    }
    if (c < vd.bad_end) return BAD_CLUSTER;
    return 0;
}

/* ---------- folder entries ---------- */

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static void fat_time(time_t t, uint16_t *date, uint16_t *tim) {
    struct tm tm;
    gmtime_r(&t, &tm);
    if (tm.tm_year < 80) { *date = (1 << 5) | 1; *tim = 0; return; }
    *date = (uint16_t)((tm.tm_year - 80) << 9 | (tm.tm_mon + 1) << 5 | tm.tm_mday);
    *tim = (uint16_t)(tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2);
}

static void sfn_entry(uint8_t *e, const uint8_t name[11], uint8_t attr, uint32_t first, uint32_t size, time_t mtime) {
    uint16_t date, tim;
    memset(e, 0, DIRENT);
    memcpy(e, name, 11);
    e[11] = attr;
    fat_time(mtime, &date, &tim);
    put16(e + 14, tim);
    put16(e + 16, date);
    put16(e + 18, date);
    put16(e + 20, first >> 16);
    put16(e + 22, tim);
    put16(e + 24, date);
    put16(e + 26, first & 0xffff);
    put32(e + 28, size);
}

static uint8_t sfn_checksum(const uint8_t name[11]) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + name[i]);
    return sum;
}

static const int lfn_pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static uint8_t *lfn_put(uint8_t *e, const struct node *n) {
    uint16_t u[LFN_MAX];
    int len = utf16(n->name, u, LFN_MAX), count = len ? len / 13 + 1 : 0;
    uint8_t sum = sfn_checksum(n->sfn);
    for (int k = count; k >= 1; k--, e += DIRENT) {
        memset(e, 0, DIRENT);
        e[0] = (uint8_t)(k | (k == count ? 0x40 : 0));
        e[11] = 0x0f;
        e[13] = sum;
        for (int i = 0; i < 13; i++) {
            int at = (k - 1) * 13 + i;
            uint16_t ch = at < len ? u[at] : at == len ? 0x0000 : 0xffff;
            put16(e + lfn_pos[i], ch);
        }
    }
    return e;
}

static int make_dir(struct node *dir) {
    size_t bytes = (size_t)dir->nclusters * cluster_bytes();
    uint8_t *e = calloc(1, bytes);
    if (!e) return -1;
    dir->dir = e;
    if (dir->parent) {
        uint8_t dot[11], dotdot[11];
        memset(dot, ' ', 11); dot[0] = '.';
        memset(dotdot, ' ', 11); dotdot[0] = dotdot[1] = '.';
        sfn_entry(e, dot, 0x10, dir->first, 0, dir->mtime);
        e += DIRENT;
        sfn_entry(e, dotdot, 0x10, dir->parent->parent ? dir->parent->first : 0, 0, dir->mtime);
        e += DIRENT;
    } else {
        uint8_t label[11];
        memcpy(label, "IPOD       ", 11);
        sfn_entry(e, label, 0x08, 0, 0, 0);
        e += DIRENT;
    }
    for (struct node *c = dir->child; c; c = c->next) {
        if (c->lfn) e = lfn_put(e, c);
        sfn_entry(e, c->sfn, c->is_dir ? 0x10 : 0x20, c->first,
                  c->is_dir ? 0 : (uint32_t)(c->size > 0xffffffffu ? 0xffffffffu : c->size), c->mtime);
        e += DIRENT;
    }
    for (struct node *c = dir->child; c; c = c->next)
        if (c->is_dir && make_dir(c)) return -1;
    return 0;
}

/* ---------- the layout ---------- */

static uint32_t fnv(uint32_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    while (n--) { h ^= *b++; h *= 16777619u; }
    return h;
}

static uint32_t hash_tree(uint32_t h, const struct node *n) {
    for (const struct node *c = n->child; c; c = c->next) {
        int64_t t = (int64_t)c->mtime;
        h = fnv(h, c->name, strlen(c->name) + 1);
        h = fnv(h, &c->is_dir, sizeof c->is_dir);
        if (!c->is_dir) { h = fnv(h, &c->size, sizeof c->size); h = fnv(h, &t, sizeof t); }
        h = hash_tree(h, c);
    }
    return h;
}

/* Resolve the logical block / FAT32 sector size: 512 for Video 5G, 4096 for Classic. */
static uint32_t resolve_lsec(const struct vdisk_config *cfg, uint64_t fw_bytes) {
    if (cfg->sector_size) {
        if (cfg->sector_size == 512u || cfg->sector_size == 4096u) return cfg->sector_size;
        return 0;
    }
    const char *env_ss = getenv("VDISK_SECTOR_SIZE");
    if (env_ss && *env_ss) {
        unsigned long v = strtoul(env_ss, NULL, 0);
        if (v == 512ul || v == 4096ul) return (uint32_t)v;
        return 0;
    }
    const char *mach = getenv("VPOD_MACHINE");
    if (mach && !strcmp(mach, "classic")) return 4096u;
    if (fw_bytes > (uint64_t)(VIDEO_PART_LBA - FW_BLOCK) * ATA_SECTOR) return 4096u;
    return 512u;
}

/* the cluster size: the largest (up to 32 KiB) that still gives a FAT32 volume */
static int geometry(void) {
    static const uint32_t spcs[] = { 64, 32, 16, 8, 4, 2, 1 };
    uint64_t total_blocks = vd.sectors / vd.per_lsec;
    if (total_blocks <= (uint64_t)vd.part_block + RESERVED + 1024u) return -1;
    uint64_t vol = total_blocks - vd.part_block;
    vd.vol_sectors = (uint32_t)(vol < 0xffffffffu ? vol : 0xffffffffu);
    for (unsigned i = 0; i < sizeof spcs / sizeof spcs[0]; i++) {
        uint32_t spc = spcs[i], fs = 1;
        if (spc * vd.lsec > 32768u) continue;
        for (;;) {
            if ((uint64_t)RESERVED + (uint64_t)NFATS * fs >= vd.vol_sectors) { fs = 0; break; }
            uint64_t data = vd.vol_sectors - RESERVED - (uint64_t)NFATS * fs;
            uint64_t need = ((data / spc + 2) * 4 + vd.lsec - 1) / vd.lsec;
            if (need > 0xffffffffu) { fs = 0; break; }
            if ((uint32_t)need <= fs) break;
            fs = (uint32_t)need;
        }
        if (!fs) continue;
        uint64_t clusters = (vd.vol_sectors - RESERVED - (uint64_t)NFATS * fs) / spc;
        if (clusters >= MIN_CLUSTERS + 16 && clusters < 0x0ffffff0u) {
            vd.spc = spc;
            vd.fat_sectors = fs;
            vd.clusters = (uint32_t)clusters;
            return 0;
        }
    }
    return -1;
}

int vdisk_open(const struct vdisk_config *cfg) {
    struct stat st;
    uint64_t fw_bytes = 0;
    vdisk_close();
    vd.fw_fd = cfg->firmware ? open(cfg->firmware, O_RDONLY) : -1;
    if (vd.fw_fd >= 0 && fstat(vd.fw_fd, &st) == 0) {
        fw_bytes = (uint64_t)st.st_size;
    } else {
        if (vd.fw_fd >= 0) {
            close(vd.fw_fd);
            vd.fw_fd = -1;
        }
    }
    vd.lsec = resolve_lsec(cfg, fw_bytes);
    if (!vd.lsec) { fprintf(stderr, "vdisk: no logical sector size\n"); goto fail; }
    vd.per_lsec = vd.lsec / ATA_SECTOR;
    vd.sectors = (cfg->size_bytes / vd.lsec) * vd.per_lsec;
    /* Some Classic-only folder launches have no firmware partition;
     * allow an absent firmware file by leaving fw_blocks = 0. */
    vd.fw_blocks = (uint32_t)((fw_bytes + vd.lsec - 1) / vd.lsec);
    if (vd.lsec == 4096u) {
        /* Classic layout (tools/make-firmware-disk.py):
         *   block 0: MBR in 4096-byte blocks
         *   block 63 .. 63+fw_blocks-1: firmware partition (ATA LBA 504..)
         *   table_block = 63+fw_blocks: presented 1-entry partition table
         *   part_block = table_block+1: FAT32 data volume (bps=4096) */
        vd.table_block = fw_block() + vd.fw_blocks;
        vd.part_block = vd.table_block + 1u;
    } else {
        vd.table_block = 0;
        vd.part_block = VIDEO_PART_LBA;
        if (FW_BLOCK + vd.fw_blocks > vd.part_block) { fprintf(stderr, "vdisk: firmware partition overlaps FAT\n"); goto fail; }
    }
    /* Clamp volumes larger than FAT32's 32 KiB-cluster limit (~7.9 TiB) so 8 TB+
     * host drives still mount cleanly instead of failing geometry(). */
    uint64_t max_data_bytes = FAT32_MAX_CLUST * 32768ULL;
    uint64_t max_sectors = (max_data_bytes / vd.lsec + vd.part_block + RESERVED + 16384ULL) * vd.per_lsec;
    if (vd.sectors > max_sectors) vd.sectors = max_sectors;
    if (geometry()) { fprintf(stderr, "vdisk: no FAT geometry (size %llu MB)\n", (unsigned long long)(cfg->size_bytes >> 20)); goto fail; }
    vd.root = node_new(NULL, NULL, 1);
    if (!vd.root) { fprintf(stderr, "vdisk: no root node\n"); goto fail; }
    vd.live = getenv("VDISK_READONLY") == NULL;
    char location[STORE_PATH];
    int in_store = store_location(cfg->root, location, sizeof location);
    if (in_store < 0) {
        fprintf(stderr, "vdisk: %s is not a store that vPod made\n", cfg->root);
        goto fail;
    }
    int nested = in_store && !store_same_path(location, cfg->root);
    if (in_store) {
        char store[STORE_PATH];
        if (store_join(store, sizeof store, location, STORE_DIR) || !(vd.store = strdup(store))) goto fail;
        if (nested && store_adopt_native(location, cfg->root) < 0)
            fprintf(stderr, "vdisk: could not adopt the iTunes library at %s\n", location);
    }
    fprintf(stderr, "vdisk: scanning %s\n", cfg->root); scan(cfg->root, vd.root);
    if (vd.store) {
        uint64_t cap = (uint64_t)vd.clusters * cluster_bytes(), used = tree_bytes(vd.root);
        cap -= cap / 16;                                /* room for folders and the guest's own files */
        vd.room = cap > used ? cap - used : 0;
        if (nested) {
            if (store_scan(location, add_shared, NULL))
                fprintf(stderr, "vdisk: %s is too large to search whole; some media is left out\n", location);
            char *own = NULL;
            if (asprintf(&own, "%s/" STORE_MANIFEST, vd.store) >= 0) { read_manifest(own); free(own); }
        }
    }
    read_manifest(cfg->manifest);
    /* A second list, because two independent things add files to a generated
     * volume: the library index and the Rockbox builds installed on the
     * internal storage. One environment variable would force one of them to
     * belong to the other. */
    read_manifest(cfg->manifest_extra);
    make_sfns(vd.root);
    vd.alloc_end = 2;
    if (allocate(vd.root) || make_dir(vd.root)) { fprintf(stderr, "vdisk: allocation failed\n"); goto fail; }
    vd.fat_runs = malloc((size_t)vd.nruns * sizeof *vd.runs);
    if (!vd.fat_runs) goto fail;
    memcpy(vd.fat_runs, vd.runs, (size_t)vd.nruns * sizeof *vd.runs);
    vd.nfat_runs = vd.nruns;
    /* Keep free space aligned with the host drive. Avoid coarse 1/64 rounding
     * (which zeroed out <1.56% free on large drives, e.g. <3.6 GiB on 233 GiB). */
    uint64_t free_bytes = cfg->free_bytes;
    uint64_t max_vol_bytes = (uint64_t)vd.clusters * cluster_bytes();
    if (free_bytes > max_vol_bytes) free_bytes = max_vol_bytes;
    uint64_t free_q = free_bytes;
    if (free_q >= (32ULL << 20)) free_q &= ~(FREE_QUANT - 1ULL);
    uint64_t want = free_q / cluster_bytes();
    uint32_t avail = vd.clusters + 2 - vd.alloc_end;
    if (free_bytes > 0 && want == 0 && avail > 0) want = 1;
    vd.bad_end = vd.alloc_end + (want < avail ? avail - (uint32_t)want : 0);
    uint32_t h = 2166136261u;
    uint64_t eff_size = vd.sectors * ATA_SECTOR;
    h = fnv(h, &eff_size, sizeof eff_size);
    h = fnv(h, &vd.bad_end, sizeof vd.bad_end);
    h = fnv(h, &vd.fw_blocks, sizeof vd.fw_blocks);
    if (vd.lsec != 512u) {
        h = fnv(h, &vd.lsec, sizeof vd.lsec);
        h = fnv(h, &vd.part_block, sizeof vd.part_block);
    }
    vd.layout = hash_tree(h, vd.root);
    vd.serial = vd.layout ^ 0x1234abcdu;
    vd.root_path = cfg->root ? strdup(cfg->root) : NULL;
    if (getenv("VDISK_TRACE"))
        fprintf(stderr, "vdisk: trace lsec %u sectors %llu fw_fd %d fw_bytes %llu fw_blocks %u fw_block %u table %u part %u vol_sec %u spc %u fat %u\n",
                vd.lsec, (unsigned long long)vd.sectors, vd.fw_fd, (unsigned long long)fw_bytes,
                vd.fw_blocks, fw_block(), vd.table_block, vd.part_block, vd.vol_sectors, vd.spc, vd.fat_sectors);
    vd.active = 1;
    /* The snapshot is the volume as a flush will read it, so a host name that
     * FAT spells differently never looks deleted. */
    if (vd.live && (!(vd.snap = parse_fat_tree()) || adopt_base(vd.snap, vd.root))) {
        fprintf(stderr, "vdisk: cannot follow this folder tree; writes stay in the overlay\n");
        snaptree_free(vd.snap);
        vd.snap = NULL;
        vd.live = 0;
    }
    return 0;
fail:
    vdisk_close();
    return -1;
}

void vdisk_close(void) {
    if (vd.active && vd.live && vd.dirty) vdisk_flush();
    for (int i = 0; i < FD_CACHE; i++) if (vd.fds[i].node && vd.fds[i].fd >= 0) close(vd.fds[i].fd);
    if (vd.fw_fd >= 0) close(vd.fw_fd);
    if (vd.ov_fd >= 0) close(vd.ov_fd);
    if (vd.ov_path) unlink(vd.ov_path);
    free(vd.ov_path);
    free(vd.ov);
    snaptree_free(vd.snap);
    for (uint32_t i = 0; i < vd.nlive_nodes; i++) {
        free(vd.live_nodes[i]->host);
        free(vd.live_nodes[i]);
    }
    free(vd.live_nodes);
    free((char *)vd.root_path);
    free(vd.store);
    node_free(vd.root);
    free(vd.runs);
    free(vd.fat_runs);
    memset(&vd, 0, sizeof vd);
    vd.fw_fd = -1;
    vd.ov_fd = -1;
}

int vdisk_active(void) { return vd.active; }
uint64_t vdisk_sectors(void) { return vd.active ? vd.sectors : 0; }
uint32_t vdisk_layout_id(void) { return vd.layout; }
int vdisk_live(void) { return vd.active && vd.live; }
int vdisk_dirty(void) { return vd.dirty; }

/* ---------- reads ---------- */

static int host_fd(struct node *n) {
    int oldest = 0;
    for (int i = 0; i < FD_CACHE; i++) {
        if (vd.fds[i].node == n) { vd.fds[i].age = ++vd.age; return vd.fds[i].fd; }
        if (vd.fds[i].age < vd.fds[oldest].age) oldest = i;
    }
    if (vd.fds[oldest].node && vd.fds[oldest].fd >= 0) close(vd.fds[oldest].fd);
    vd.fds[oldest].node = n;
    vd.fds[oldest].fd = open(n->host, O_RDONLY);
    vd.fds[oldest].age = ++vd.age;
    return vd.fds[oldest].fd;
}

/* LBA-only CHS marker: FE FF FF, as podium-drive classic-view writes. Zeroed
 * CHS made the OS treat the table as unformatted and repartition the disk. */
static void put_chs_ff(uint8_t *e) {
    e[1] = 0xfe; e[2] = 0xff; e[3] = 0xff;
    e[5] = 0xfe; e[6] = 0xff; e[7] = 0xff;
}

static void read_mbr(uint8_t *s) {
    if (vd.lsec == 4096u) {
        /* Same shape as podium-drive classic-view: slot 0 firmware (type 0)
         * at block 1, slot 1 FAT32 data after the presented table block. */
        uint8_t *fw = s + 0x1be, *data = s + 0x1ce;
        put_chs_ff(fw);
        fw[0] = 0x00; fw[4] = 0x00;
        put32(fw + 8, fw_block());
        put32(fw + 12, vd.fw_blocks);
        put_chs_ff(data);
        data[0] = 0x00; data[4] = 0x0b;
        put32(data + 8, vd.part_block);
        put32(data + 12, vd.vol_sectors);
    } else {
        put32(s + 0x1be + 8, FW_BLOCK);
        put32(s + 0x1be + 12, vd.fw_blocks);            /* type 0: the firmware */
        s[0x1ce + 4] = 0x0b;
        put32(s + 0x1ce + 8, vd.part_block);
        put32(s + 0x1ce + 12, vd.vol_sectors);
    }
    s[510] = 0x55; s[511] = 0xaa;
    if (getenv("VDISK_TRACE"))
        fprintf(stderr, "vdisk: trace mbr %08x %08x %08x %08x | %08x %08x %08x %08x sig %02x%02x\n",
                *(uint32_t *)(s + 0x1be), *(uint32_t *)(s + 0x1c2), *(uint32_t *)(s + 0x1c6), *(uint32_t *)(s + 0x1ca),
                *(uint32_t *)(s + 0x1ce), *(uint32_t *)(s + 0x1d2), *(uint32_t *)(s + 0x1d6), *(uint32_t *)(s + 0x1da),
                s[510], s[511]);
}

static void read_table(uint8_t *s) {
    if (vd.lsec == 4096u) put_chs_ff(s + 0x1be);
    s[0x1be + 4] = 0x0b;
    put32(s + 0x1be + 8, 1u);
    put32(s + 0x1be + 12, vd.vol_sectors);
    s[510] = 0x55; s[511] = 0xaa;
}

static void read_boot(uint8_t *s) {
    static const uint8_t jump[3] = { 0xeb, 0x58, 0x90 };
    memcpy(s, jump, 3);
    memcpy(s + 3, "MSDOS5.0", 8);
    put16(s + 11, vd.lsec);
    s[13] = (uint8_t)vd.spc;
    put16(s + 14, RESERVED);
    s[16] = NFATS;
    s[21] = 0xf8;
    put16(s + 24, 63);
    put16(s + 26, 255);
    put32(s + 28, vd.part_block);
    put32(s + 32, vd.vol_sectors);
    put32(s + 36, vd.fat_sectors);
    put32(s + 44, 2);                                   /* the root folder */
    put16(s + 48, FSINFO_SECTOR);
    put16(s + 50, BACKUP_SECTOR);
    if (vd.lsec == 4096u) memcpy(s + 0x34, "FAT", 3);   /* Classic OS volume mark */
    s[64] = 0x80;
    s[66] = 0x29;
    put32(s + 67, vd.serial);
    memcpy(s + 71, "IPOD       ", 11);
    memcpy(s + 82, "FAT32   ", 8);
    s[510] = 0x55; s[511] = 0xaa;
}

static void read_fsinfo(uint8_t *s) {
    uint32_t free_clusters = vd.clusters + 2 - vd.bad_end;
    put32(s, 0x41615252u);
    put32(s + 484, 0x61417272u);
    put32(s + 488, free_clusters);
    put32(s + 492, vd.bad_end);
    put32(s + 508, 0xaa550000u);
}

/* one 512-byte ATA sector of the volume: v_ata is the ATA sector offset inside the partition */
static void read_volume(uint64_t v_ata, uint8_t *s) {
    uint64_t v_lsec = v_ata / vd.per_lsec;
    uint32_t sub = (uint32_t)(v_ata % vd.per_lsec);
    if (v_lsec < RESERVED) {
        if (sub != 0) return;                           /* bytes 512..4095 of boot/FSInfo are zero */
        uint32_t r = (uint32_t)(v_lsec >= BACKUP_SECTOR ? v_lsec - BACKUP_SECTOR : v_lsec);
        if (r == 0) read_boot(s);
        else if (r == FSINFO_SECTOR) read_fsinfo(s);
        return;
    }
    uint64_t f_lsec = v_lsec - RESERVED;
    if (f_lsec < (uint64_t)NFATS * vd.fat_sectors) {
        uint64_t in_fat_ata = (f_lsec % vd.fat_sectors) * vd.per_lsec + sub;
        uint64_t c0 = in_fat_ata * (ATA_SECTOR / 4);
        for (uint32_t i = 0; i < ATA_SECTOR / 4; i++)
            if (c0 + i < (uint64_t)vd.clusters + 2) put32(s + 4 * i, fat_entry((uint32_t)(c0 + i)));
        return;
    }
    uint64_t data_ata_off = ((uint64_t)RESERVED + (uint64_t)NFATS * vd.fat_sectors) * vd.per_lsec;
    uint64_t d_ata = v_ata - data_ata_off;
    uint32_t c_ata = cluster_ata();
    uint64_t c64 = d_ata / c_ata + 2;
    if (c64 >= (uint64_t)vd.clusters + 2) return;
    uint32_t c = (uint32_t)c64;
    struct run *r = find_run(c);
    if (!r) return;
    uint64_t off = r->host_off + (uint64_t)(c - r->first) * cluster_bytes() + (d_ata % c_ata) * ATA_SECTOR;
    struct node *n = r->node;
    if (n->is_dir) {
        if (off + ATA_SECTOR <= (uint64_t)n->nclusters * cluster_bytes())
            memcpy(s, n->dir + off, ATA_SECTOR);
        return;
    }
    if (off >= n->size) return;
    int fd = host_fd(n);
    if (fd >= 0 && pread(fd, s, ATA_SECTOR, (off_t)off) < 0) memset(s, 0, ATA_SECTOR);
}

/* Serve a whole read from one file when all of it lies in one contiguous
 * cluster run: one pread instead of one per sector. A tag database build
 * reads every file in the library, and the per-sector path made that tens of
 * thousands of syscalls per track; this path is what makes the library
 * reachable at the rate the card allows.
 * Inputs: v_ata is the first 512-byte ATA sector in the volume, n the count, buf the buffer.
 * Returns 1 when the whole request was served, 0 when the caller must fall
 * back to the per-sector path. */
static int read_volume_run(uint64_t v_ata, uint32_t n, uint8_t *buf) {
    uint64_t data_ata_off = ((uint64_t)RESERVED + (uint64_t)NFATS * vd.fat_sectors) * vd.per_lsec;
    if (v_ata < data_ata_off) return 0;                 /* boot, FSInfo, FAT: synthesised */
    uint64_t d_ata = v_ata - data_ata_off;
    uint32_t c_ata = cluster_ata();
    uint64_t c64 = d_ata / c_ata + 2;
    if (c64 >= (uint64_t)vd.clusters + 2) return 0;
    uint32_t c = (uint32_t)c64;
    struct run *r = find_run(c);
    if (!r) return 0;
    uint64_t rel = (uint64_t)(c - r->first) * cluster_bytes() + (d_ata % c_ata) * ATA_SECTOR;
    uint64_t off = r->host_off + rel;
    uint64_t bytes = (uint64_t)n * ATA_SECTOR;
    if (bytes == 0) return 1;
    /* The last byte must still be in this run: a read that crosses into the
     * next file would return that file's data. */
    uint64_t last = r->first + (rel + bytes - 1) / cluster_bytes();
    if (last >= (uint64_t)r->first + r->n) return 0;
    struct node *node = r->node;
    if (node->is_dir) {
        if (rel + bytes > (uint64_t)node->nclusters * cluster_bytes()) return 0;
        memcpy(buf, node->dir + rel, (size_t)bytes);
        return 1;
    }
    if (off + bytes > node->size) return 0;
    int fd = host_fd(node);
    if (fd < 0) return 0;
    return pread(fd, buf, (size_t)bytes, (off_t)off) == (ssize_t)bytes;
}

/* ---------- write overlay ---------- */

static int pwrite_all(int fd, const void *buf, size_t len, uint64_t off) {
    const uint8_t *p = buf;
    while (len) {
        ssize_t n = pwrite(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
    }
    return 0;
}

static int pread_all(int fd, void *buf, size_t len, uint64_t off) {
    uint8_t *p = buf;
    while (len) {
        ssize_t n = pread(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
    }
    return 0;
}

static int ov_new_tmp(void) {
    /* A store keeps the overlay beside its drive: /tmp is often RAM. */
    const char *dir = vd.store ? vd.store : getenv("RUNNER_TMP");
    if (!dir || !*dir) dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = "/tmp";
    char tpl[PATH_MAX];
    if (snprintf(tpl, sizeof tpl, "%s/vdisk-write-XXXXXX", dir) >= (int)sizeof tpl) return -1;
    int fd = mkstemp(tpl);
    if (fd < 0) {
        const char *alt = "/tmp";
        if (snprintf(tpl, sizeof tpl, "%s/vdisk-write-XXXXXX", alt) >= (int)sizeof tpl) return -1;
        fd = mkstemp(tpl);
    }
    if (fd >= 0) unlink(tpl);
    return fd;
}

static int ov_ensure(void) {
    if (vd.ov_fd >= 0) return 0;
    vd.ov_fd = ov_new_tmp();
    return vd.ov_fd < 0 ? -1 : 0;
}

static uint64_t ov_append(const uint8_t *data, size_t len) {
    if (ov_ensure()) return UINT64_MAX;
    uint64_t off = vd.ov_end;
    if (pwrite_all(vd.ov_fd, data, len, off)) return UINT64_MAX;
    vd.ov_end += len;
    return off;
}

static int ov_cmp(const void *a, const void *b) {
    const struct ov_extent *x = a, *y = b;
    return x->lba < y->lba ? -1 : x->lba > y->lba ? 1 : 0;
}

static int ov_replace(uint64_t lba, uint32_t n, const uint8_t *buf) {
    size_t bytes = (size_t)n * ATA_SECTOR;
    /* Sequential DMA/PIO writes: extend the last extent in place. */
    if (vd.nov) {
        struct ov_extent *last = &vd.ov[vd.nov - 1];
        if (last->lba + last->n == lba && last->off + (uint64_t)last->n * ATA_SECTOR == vd.ov_end) {
            if (ov_append(buf, bytes) == UINT64_MAX) return -1;
            last->n += n;
            return 0;
        }
        if (last->lba == lba && last->n == n) {           /* rewrite the newest sector block */
            if (pwrite_all(vd.ov_fd, buf, bytes, last->off)) return -1;
            return 0;
        }
    }
    /* Rewriting one whole existing extent is common for directory/FAT sectors. */
    for (uint32_t i = 0; i < vd.nov; i++)
        if (vd.ov[i].lba == lba && vd.ov[i].n == n) {
            if (pwrite_all(vd.ov_fd, buf, bytes, vd.ov[i].off)) return -1;
            return 0;
        }
    uint64_t end = lba + n;
    uint32_t cap = vd.nov + 4;
    struct ov_extent *out = malloc((size_t)cap * sizeof *out);
    if (!out) return -1;
    uint32_t on = 0;
    for (uint32_t i = 0; i < vd.nov; i++) {
        struct ov_extent e = vd.ov[i];
        uint64_t e_end = e.lba + e.n;
        if (e_end <= lba || e.lba >= end) { out[on++] = e; continue; }
        if (e.lba < lba) {                                 /* keep left piece */
            e.n = (uint32_t)(lba - e.lba);
            out[on++] = e;
        }
        if (e_end > end) {                                 /* keep right piece */
            struct ov_extent r = { end, (uint32_t)(e_end - end), e.off + (end - e.lba) * ATA_SECTOR };
            out[on++] = r;
        }
    }
    uint64_t off = ov_append(buf, bytes);
    if (off == UINT64_MAX) { free(out); return -1; }
    out[on++] = (struct ov_extent){ lba, n, off };
    qsort(out, on, sizeof *out, ov_cmp);
    uint32_t m = 0;
    for (uint32_t i = 0; i < on; i++) {
        struct ov_extent e = out[i];
        if (m) {
            struct ov_extent *p = &out[m - 1];
            if (p->lba + p->n == e.lba && p->off + (uint64_t)p->n * ATA_SECTOR == e.off) {
                p->n += e.n;
                continue;
            }
        }
        out[m++] = e;
    }
    free(vd.ov);
    vd.ov = out;
    vd.nov = m;
    vd.ov_cap = cap;
    return 0;
}

static uint32_t ov_first_ending_after(uint64_t lba) {
    uint32_t lo = 0, hi = vd.nov;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (vd.ov[mid].lba + vd.ov[mid].n <= lba) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static int ov_overlaps(uint64_t lba, uint64_t n) {
    if (!vd.nov || !n) return 0;
    uint32_t i = ov_first_ending_after(lba);
    return i < vd.nov && vd.ov[i].lba < lba + n;
}

static void ov_apply(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (!vd.nov || !n) return;
    uint64_t end = lba + n;
    for (uint32_t i = ov_first_ending_after(lba); i < vd.nov && vd.ov[i].lba < end; i++) {
        struct ov_extent *e = &vd.ov[i];
        uint64_t a = e->lba > lba ? e->lba : lba;
        uint64_t b = e->lba + e->n < end ? e->lba + e->n : end;
        if (b > a)
            (void)pread_all(vd.ov_fd, buf + (size_t)(a - lba) * ATA_SECTOR,
                            (size_t)(b - a) * ATA_SECTOR, e->off + (a - e->lba) * ATA_SECTOR);
    }
}

static void ov_drop_range(uint64_t a, uint64_t b) {
    if (!vd.nov || b <= a) return;
    uint32_t m = 0;
    for (uint32_t i = 0; i < vd.nov; i++) {
        struct ov_extent e = vd.ov[i];
        uint64_t e_end = e.lba + e.n;
        if (e_end <= a || e.lba >= b) { vd.ov[m++] = e; continue; }
        if (e.lba < a) { e.n = (uint32_t)(a - e.lba); vd.ov[m++] = e; }
        if (e_end > b) {
            struct ov_extent r = { b, (uint32_t)(e_end - b), e.off + (b - e.lba) * ATA_SECTOR };
            vd.ov[m++] = r;
        }
    }
    vd.nov = m;
}

static int ov_compact(void) {
    if (vd.ov_fd < 0) return 0;
    if (!vd.nov) { ftruncate(vd.ov_fd, 0); vd.ov_end = 0; return 0; }
    int nfd = ov_new_tmp();
    if (nfd < 0) return -1;
    uint64_t noff = 0;
    uint8_t buf[16384];
    for (uint32_t i = 0; i < vd.nov; i++) {
        uint64_t len = (uint64_t)vd.ov[i].n * ATA_SECTOR, done = 0;
        while (done < len) {
            size_t chunk = len - done > sizeof buf ? sizeof buf : (size_t)(len - done);
            if (pread_all(vd.ov_fd, buf, chunk, vd.ov[i].off + done) ||
                pwrite_all(nfd, buf, chunk, noff + done)) {
                close(nfd); return -1;
            }
            done += chunk;
        }
        noff += len;
    }
    noff = 0;                                           /* only now: a failure leaves the old file in use */
    for (uint32_t i = 0; i < vd.nov; i++) { vd.ov[i].off = noff; noff += (uint64_t)vd.ov[i].n * ATA_SECTOR; }
    close(vd.ov_fd);
    vd.ov_fd = nfd;
    vd.ov_end = noff;
    return 0;
}

/* ---------- FAT32 parser for folder writeback ---------- */

#define FAT_CACHE_SLOTS 64
static struct { uint64_t sec; int valid; uint8_t data[ATA_SECTOR]; } fat_cache[FAT_CACHE_SLOTS];

static void fat_cache_reset(void) { memset(fat_cache, 0, sizeof fat_cache); }

static uint32_t vrd16(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8); }
static uint32_t vrd32(const uint8_t *p) { return vrd16(p) | ((uint32_t)vrd16(p + 2) << 16); }

static void read_lba_current(uint64_t lba, uint8_t *buf) {
    vdisk_base_read(lba, 1, buf);
    ov_apply(lba, 1, buf);
}

static int read_vol_ata_sector(uint64_t v_ata, uint8_t *s) {
    if (v_ata >= (uint64_t)vd.vol_sectors * vd.per_lsec) { memset(s, 0, ATA_SECTOR); return -1; }
    read_lba_current(part_ata_lba() + v_ata, s);
    return 0;
}

static uint64_t volume_data_lba(void) {
    return part_ata_lba() + ((uint64_t)RESERVED + (uint64_t)NFATS * vd.fat_sectors) * vd.per_lsec;
}

static uint32_t fat_get(uint32_t c) {
    if (c >= vd.clusters + 2) return EOC;
    uint64_t byte = (uint64_t)c * 4;
    uint64_t fsec = byte / ATA_SECTOR;
    if (fsec >= (uint64_t)vd.fat_sectors * vd.per_lsec) return EOC;
    uint32_t slot = (uint32_t)(fsec % FAT_CACHE_SLOTS);
    if (!fat_cache[slot].valid || fat_cache[slot].sec != fsec) {
        if (read_vol_ata_sector((uint64_t)RESERVED * vd.per_lsec + fsec, fat_cache[slot].data)) return EOC;
        fat_cache[slot].sec = fsec;
        fat_cache[slot].valid = 1;
    }
    return vrd32(fat_cache[slot].data + (byte % ATA_SECTOR)) & 0x0fffffffu;
}

static int cluster_valid(uint32_t c) { return c >= 2 && c < vd.clusters + 2 && c != BAD_CLUSTER; }

static int cluster_is_end(uint32_t c) {
    return c >= 0x0ffffff8u || c == 0 || c == BAD_CLUSTER || c < 2 || c >= vd.clusters + 2;
}

static void read_cluster_raw(uint32_t c, uint8_t *buf) {
    if (!cluster_valid(c)) { memset(buf, 0, cluster_bytes()); return; }
    uint32_t c_ata = cluster_ata();
    uint64_t lba = volume_data_lba() + (uint64_t)(c - 2) * c_ata;
    for (uint32_t i = 0; i < c_ata; i++) read_lba_current(lba + i, buf + (size_t)i * ATA_SECTOR);
}

/* Walk a FAT chain: count its clusters and fingerprint contiguous runs. */
static uint32_t chain_hash(uint32_t first, uint32_t *count_out) {
    uint32_t h = 2166136261u, count = 0;
    *count_out = 0;
    if (!cluster_valid(first)) return h;
    uint32_t c = first, run_first = 0, run_n = 0, guard = 0;
    while (cluster_valid(c) && guard++ < vd.clusters + 2) {
        if (!run_n) { run_first = c; run_n = 1; }
        else if (c == run_first + run_n) run_n++;
        else {
            uint32_t pair[2] = { run_first, run_n };
            h = fnv(h, pair, sizeof pair);
            run_first = c; run_n = 1;
        }
        count++;
        uint32_t next = fat_get(c);
        if (cluster_is_end(next)) break;
        c = next;
    }
    if (run_n) {
        uint32_t pair[2] = { run_first, run_n };
        h = fnv(h, pair, sizeof pair);
    }
    *count_out = count;
    return h;
}

static char *path_join(const char *a, const char *b) {
    char *p = NULL;
    if (!a || !*a) { if (asprintf(&p, "%s", b) < 0) return NULL; return p; }
    if (!b || !*b) { if (asprintf(&p, "%s", a) < 0) return NULL; return p; }
    size_t la = strlen(a), lb = strlen(b);
    int slash = a[la - 1] != '/';
    p = malloc(la + (size_t)slash + lb + 1);
    if (!p) return NULL;
    memcpy(p, a, la);
    if (slash) p[la] = '/';
    memcpy(p + la + slash, b, lb + 1);
    return p;
}

static struct fnode *fnode_new(struct fnode *parent, const char *name, int is_dir) {
    struct fnode *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    n->name = strdup(name ? name : "");
    n->is_dir = is_dir;
    n->parent = parent;
    if (parent) {
        n->path = path_join(parent->path, name);
        n->host = path_join(parent->host ? parent->host : "", name);
        struct fnode **pp = &parent->child;
        while (*pp) pp = &(*pp)->next;
        *pp = n;
    }
    return n;
}

static void snaptree_free(struct fnode *n) {
    while (n) {
        struct fnode *next = n->next;
        snaptree_free(n->child);
        free(n->name);
        free(n->path);
        free(n->host);
        free(n->tmp);
        free(n);
        n = next;
    }
}

/* Fingerprint of a host file's size and time; 0 when there is none. No inode
 * number: Linux gives a FAT file a new one when it leaves the cache. */
static uint64_t host_stamp(const char *host) {
    struct stat st;
    if (!host || stat(host, &st) != 0) return 0;
    int64_t v[3] = { (int64_t)st.st_size, (int64_t)st.st_mtime, 0 };
#if defined(__APPLE__)
    v[2] = st.st_mtimespec.tv_nsec;
#elif !defined(_WIN32)
    v[2] = st.st_mtim.tv_nsec;
#endif
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof v; i++) { h ^= ((uint8_t *)v)[i]; h *= 1099511628211ull; }
    return h | 1;
}

/* Fingerprint of `size` bytes that hashed to `h`; never 0. */
static uint64_t sum_of(uint32_t h, uint64_t size) { return ((size + 1) << 32) | h; }

/* Whether the host file of `n` is still the one last seen. Some FUSE and FAT
 * drivers move a file's time after it was written, so content we wrote
 * ourselves counts as unchanged whatever its time. */
static int host_unchanged(const struct fnode *n) {
    uint64_t now = host_stamp(n->host);
    if (now == n->stamp) return 1;
    struct stat st;
    if (!now || !n->sum || stat(n->host, &st) || ((uint64_t)st.st_size + 1) != n->sum >> 32) return 0;
    int fd = open(n->host, O_RDONLY);
    if (fd < 0) return 0;
    uint8_t buf[16384];
    uint32_t h = 2166136261u;
    ssize_t got;
    while ((got = read(fd, buf, sizeof buf)) > 0 || (got < 0 && errno == EINTR))
        if (got > 0) h = fnv(h, buf, (size_t)got);
    close(fd);
    return got == 0 && sum_of(h, (uint64_t)st.st_size) == n->sum;
}

/* Give each entry of the freshly built volume the host path it was made from.
 * Both trees list their children in the same order. Returns -1 when they differ. */
static int adopt_base(struct fnode *f, struct node *n) {
    struct node *b = n->child;
    for (struct fnode *c = f->child; c; c = c->next, b = b->next) {
        if (!b) return -1;
        free(c->host);
        if (!(c->host = path_join(f->host, b->name))) return -1;
        c->stamp = host_stamp(c->host);
        c->hosted = c->stamp != 0;
        if (!b->is_dir && b->host) {
            struct stat x, y;
            if (!c->stamp || (strcmp(b->host, c->host) &&
                (stat(b->host, &x) || stat(c->host, &y) || x.st_dev != y.st_dev || x.st_ino != y.st_ino)))
                c->src = b->host;                       /* the base tree lives until close */
        }
        if (c->is_dir && adopt_base(c, b)) return -1;
    }
    return b ? -1 : 0;
}

static int sfn_name_ok(const char *s) {
    if (!s || !*s || !strcmp(s, ".") || !strcmp(s, "..")) return 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '/' || c == '\\' || c < 0x20) return 0;
    }
    return 1;
}

static void utf16_to_utf8(const uint16_t *u, int maxu, char **out) {
    char *s = malloc((size_t)maxu * 3 + 4);
    if (!s) { *out = NULL; return; }
    size_t o = 0;
    for (int i = 0; i < maxu; i++) {
        uint32_t c = u[i];
        if (!c) break;
        if (c == 0xffff) continue;
        if (c >= 0xd800 && c <= 0xdbff && i + 1 < maxu && u[i + 1] >= 0xdc00 && u[i + 1] <= 0xdfff) {
            c = 0x10000 + ((c - 0xd800) << 10) + (u[++i] - 0xdc00);
        }
        if (c < 0x80) s[o++] = (char)c;
        else if (c < 0x800) { s[o++] = (char)(0xc0 | (c >> 6)); s[o++] = (char)(0x80 | (c & 0x3f)); }
        else if (c < 0x10000) { s[o++] = (char)(0xe0 | (c >> 12)); s[o++] = (char)(0x80 | ((c >> 6) & 0x3f)); s[o++] = (char)(0x80 | (c & 0x3f)); }
        else { s[o++] = (char)(0xf0 | (c >> 18)); s[o++] = (char)(0x80 | ((c >> 12) & 0x3f)); s[o++] = (char)(0x80 | ((c >> 6) & 0x3f)); s[o++] = (char)(0x80 | (c & 0x3f)); }
    }
    s[o] = 0;
    *out = s;
}

static char *sfn_to_name(const uint8_t e[32]) {
    char base[9], ext[4];
    int nb = 0, ne = 0;
    int lower_base = e[12] & 0x08, lower_ext = e[12] & 0x10;
    for (int i = 0; i < 8; i++) {
        unsigned char c = e[i];
        if (c == ' ') continue;
        if (i == 0 && c == 0x05) c = 0xe5;
        if (lower_base && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        base[nb++] = (char)c;
    }
    base[nb] = 0;
    for (int i = 8; i < 11; i++) {
        unsigned char c = e[i];
        if (c == ' ') continue;
        if (lower_ext && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        ext[ne++] = (char)c;
    }
    ext[ne] = 0;
    char *s = NULL;
    if (ne) { if (asprintf(&s, "%s.%s", base, ext) < 0) return NULL; }
    else s = strdup(base);
    return s;
}

static int parse_dir(struct fnode *dir, uint32_t first, int depth, uint8_t *seen) {
    if (depth > 64 || !cluster_valid(first)) return 0;
    uint32_t cb = cluster_bytes();
    uint8_t *cl = malloc(cb);
    if (!cl) return -1;
    uint16_t lfn[20 * 13];                              /* 255 units take 20 entries */
    int lfn_total = 0, lfn_ok = 0;
    uint8_t lfn_sum = 0;
    int ended = 0, rc = 0;
    uint32_t c = first, guard = 0;
    while (!ended && cluster_valid(c) && guard++ < vd.clusters + 2) {
        if (seen[c >> 3] & (1u << (c & 7))) break;
        seen[c >> 3] |= (uint8_t)(1u << (c & 7));
        read_cluster_raw(c, cl);
        for (uint32_t off = 0; off + DIRENT <= cb; off += DIRENT) {
            uint8_t *e = cl + off;
            if (e[0] == 0x00) { ended = 1; break; }
            if (e[0] == 0xe5) { lfn_total = 0; lfn_ok = 0; continue; }
            uint8_t attr = e[11];
            if (attr == 0x0f) {
                int seq = e[0] & 0x1f;
                if (e[0] & 0x40) {
                    lfn_total = seq; lfn_sum = e[13]; lfn_ok = seq > 0 && seq <= 20;
                }
                if (lfn_ok && seq >= 1 && seq <= lfn_total) {
                    for (int i = 0; i < 13; i++) lfn[(seq - 1) * 13 + i] = (uint16_t)vrd16(e + lfn_pos[i]);
                } else lfn_ok = 0;
                continue;
            }
            if (attr & 0x08) { lfn_total = 0; lfn_ok = 0; continue; }
            if (!memcmp(e, ".          ", 11) || !memcmp(e, "..         ", 11)) {
                lfn_total = 0; lfn_ok = 0; continue;
            }
            char *name = NULL;
            if (lfn_ok && lfn_total > 0 && lfn_sum == sfn_checksum(e)) {
                utf16_to_utf8(lfn, lfn_total * 13, &name);
                lfn_total = 0; lfn_ok = 0;
            } else {
                name = sfn_to_name(e);
                lfn_total = 0; lfn_ok = 0;
            }
            if (!name) { rc = -1; break; }
            int odd = !sfn_name_ok(name);
            int is_dir = (attr & 0x10) != 0;
            uint32_t start = ((uint32_t)vrd16(e + 20) << 16) | vrd16(e + 26);
            uint64_t size = is_dir ? 0 : vrd32(e + 28);
            struct fnode *fn = fnode_new(dir, name, is_dir);
            free(name);
            if (!fn) { rc = -1; break; }
            fn->odd = odd;
            fn->first = start;
            fn->size = size;
            if (!is_dir) {
                fn->chain_hash = chain_hash(start, &fn->nclusters);
            } else if (cluster_valid(start)) {
                fn->chain_hash = chain_hash(start, &fn->nclusters);
                if (parse_dir(fn, start, depth + 1, seen)) { rc = -1; break; }
            }
        }
        if (rc) break;
        if (!ended) {
            uint32_t next = fat_get(c);
            if (cluster_is_end(next)) break;
            c = next;
        }
    }
    free(cl);
    return rc;
}

static struct fnode *parse_fat_tree(void) {
    fat_cache_reset();
    size_t seen_bytes = ((size_t)vd.clusters + 10) / 8;
    uint8_t *seen = calloc(seen_bytes ? seen_bytes : 1, 1);
    if (!seen) return NULL;
    struct fnode *root = fnode_new(NULL, "", 1);
    if (!root) { free(seen); return NULL; }
    root->name = strdup("");
    root->path = strdup("");
    root->host = strdup(vd.root_path ? vd.root_path : "");
    root->first = 2;
    if (!root->name || !root->path || !root->host) { snaptree_free(root); free(seen); return NULL; }
    root->chain_hash = chain_hash(2, &root->nclusters);
    if (parse_dir(root, 2, 0, seen)) { snaptree_free(root); free(seen); return NULL; }
    free(seen);
    return root;
}

static void flatten_collect(struct fnode *dir, struct fnode ***arr, size_t *n, size_t *cap) {
    for (struct fnode *c = dir->child; c; c = c->next) {
        if (*n == *cap) {
            size_t nc = *cap ? *cap * 2 : 256;
            struct fnode **na = realloc(*arr, nc * sizeof *na);
            if (!na) return;
            *arr = na; *cap = nc;
        }
        (*arr)[(*n)++] = c;
        if (c->is_dir) flatten_collect(c, arr, n, cap);
    }
}

static int flat_cmp(const void *a, const void *b) {
    const struct fnode *x = *(struct fnode *const *)a, *y = *(struct fnode *const *)b;
    int r = strcasecmp(x->path, y->path);
    return r ? r : strcmp(x->path, y->path);
}

/* 1 while path is a directory below root with no symlink component. */
static int host_dir_safe(const char *root, const char *path) {
    if (!root || !path) return 0;
    size_t rl = strlen(root);
    while (rl > 1 && root[rl - 1] == '/') rl--;
    if (strncmp(root, path, rl) != 0 || (path[rl] != '\0' && path[rl] != '/')) return 0;
    char buf[PATH_MAX];
    struct stat st;
    if (rl >= sizeof buf) return 0;
    memcpy(buf, root, rl);
    size_t len = rl;
    const char *p = path + rl;
    while (*p == '/') p++;
    if (!*p) return 1;
    while (*p) {
        const char *q = strchr(p, '/');
        size_t n = q ? (size_t)(q - p) : strlen(p);
        if (len + 1 + n >= sizeof buf) return 0;
        buf[len++] = '/';
        memcpy(buf + len, p, n);
        len += n;
        buf[len] = '\0';
        if (lstat(buf, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
        p = q ? q + 1 : p + n;
        while (*p == '/') p++;
    }
    return 1;
}

static int mkdir_p(const char *path) {
    if (!path || !*path) return 0;
    char *tmp = strdup(path);
    struct stat st;
    if (!tmp) return -1;
    size_t rl = vd.root_path ? strlen(vd.root_path) : 0;
    while (rl > 1 && vd.root_path[rl - 1] == '/') rl--;
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        int in_root = rl && strlen(tmp) >= rl && !strncmp(tmp, vd.root_path, rl) &&
                      (tmp[rl] == '\0' || tmp[rl] == '/');
        if (tmp[0] && mkdir(tmp, 0755) != 0 &&
            (errno != EEXIST || (in_root && (lstat(tmp, &st) != 0 || !S_ISDIR(st.st_mode))))) {
            free(tmp); return -1;
        }
        *p = '/';
    }
    int in_root = rl && strlen(tmp) >= rl && !strncmp(tmp, vd.root_path, rl) &&
                  (tmp[rl] == '\0' || tmp[rl] == '/');
    if (mkdir(tmp, 0755) != 0 &&
        (errno != EEXIST || (in_root && (lstat(tmp, &st) != 0 || !S_ISDIR(st.st_mode))))) {
        free(tmp); return -1;
    }
    free(tmp);
    return 0;
}

static int host_mkdir_parent(const char *host) {
    char *p = strdup(host ? host : "");
    if (!p) return -1;
    char *slash = strrchr(p, '/');
    if (!slash) { free(p); return 0; }
    *slash = 0;
    int rc = mkdir_p(p);
    free(p);
    return rc;
}

static int file_overlay_dirty(const struct fnode *cur) {
    if (!cur->size) return 0;
    uint32_t c = cur->first, guard = 0;
    while (cluster_valid(c) && guard++ < vd.clusters + 2) {
        uint32_t run_first = c, run_n = 1;
        uint32_t next = fat_get(c);
        while (!cluster_is_end(next) && next == run_first + run_n && guard++ < vd.clusters + 2) {
            c = next; run_n++;
            next = fat_get(c);
        }
        uint64_t lba = volume_data_lba() + (uint64_t)(run_first - 2) * cluster_ata();
        if (ov_overlaps(lba, (uint64_t)run_n * cluster_ata())) return 1;
        if (cluster_is_end(next)) break;
        c = next;
    }
    return 0;
}

/* Write the guest's content of `cur` to a new file in host folder `dir` and
 * keep its name in cur->tmp. The host file itself is not touched. */
static int stage_host_file(struct fnode *cur, const char *dir, size_t seq) {
    char *tmp = NULL;
    static unsigned long turn;                          /* a kept copy may have the same seq */
    if (asprintf(&tmp, "%s/.vpod-tmp.%ld.%lu.%lu", dir, (long)getpid(), ++turn, (unsigned long)seq) < 0) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { free(tmp); return -1; }
    uint32_t cb = cluster_bytes();
    uint8_t *buf = malloc(cb);
    int rc = 0;
    if (!buf) rc = -1;
    uint64_t left = cur->size, done = 0;
    uint32_t c = cur->first, guard = 0, h = 2166136261u;
    /* shortcut: content of files over 16 MiB is not hashed, to keep large
     * copies fast; hash a sample if those ever show false conflicts. */
    int hashed = cur->size <= (16u << 20);
    while (!rc && left > 0) {
        if (!cluster_valid(c) || guard++ > vd.clusters + 2) { rc = -1; break; }
        read_cluster_raw(c, buf);
        uint32_t chunk = left > cb ? cb : (uint32_t)left;
        if (pwrite_all(fd, buf, chunk, done)) { rc = -1; break; }
        if (hashed) h = fnv(h, buf, chunk);
        done += chunk; left -= chunk;
        c = fat_get(c);
    }
    free(buf);
    if (close(fd) != 0) rc = -1;
    if (rc) { unlink(tmp); free(tmp); }
    else { cur->tmp = tmp; cur->sum = hashed ? sum_of(h, cur->size) : 0; }
    return rc;
}

/* Copy the guest's content of `cur` into the overlay, for a file that is not
 * written back: the host file below it may differ or be gone. */
static int pin_file(const struct fnode *cur) {
    uint32_t cb = cluster_bytes();
    uint8_t *buf = malloc(cb);
    int rc = buf ? 0 : -1;
    uint64_t left = cur->size;
    uint32_t guard = 0;
    for (uint32_t c = cur->first; !rc && left && cluster_valid(c) && guard++ <= vd.clusters; c = fat_get(c)) {
        read_cluster_raw(c, buf);
        rc = ov_replace(volume_data_lba() + (uint64_t)(c - 2) * cluster_ata(), cluster_ata(), buf);
        left -= left > cb ? cb : left;
    }
    free(buf);
    return rc;
}

/* Whether the guest may remove this host file: it is the one the guest saw. */
static int removable(const struct fnode *n) {
    return !n->is_dir && !n->held && !n->src && n->stamp && host_unchanged(n);
}

/* Remove what the guest deleted. A file the host changed meanwhile stays. */
static void host_remove_node(const struct fnode *n) {
    if (!n->host) return;
    if (n->is_dir) rmdir(n->host);
    else if (removable(n)) unlink(n->host);
}

static int add_live_node(struct node *n) {
    if (vd.nlive_nodes == vd.live_nodes_cap) {
        uint32_t nc = vd.live_nodes_cap ? vd.live_nodes_cap * 2 : 64;
        struct node **nn = realloc(vd.live_nodes, nc * sizeof *nn);
        if (!nn) return -1;
        vd.live_nodes = nn; vd.live_nodes_cap = nc;
    }
    vd.live_nodes[vd.nlive_nodes++] = n;
    return 0;
}

static int add_run_raw(uint32_t first, uint32_t n, struct node *node, uint64_t host_off) {
    if (!n) return 0;
    if (vd.nruns == vd.runs_cap) {
        uint32_t nc = vd.runs_cap ? vd.runs_cap * 2 : 256;
        struct run *r = realloc(vd.runs, nc * sizeof *r);
        if (!r) return -1;
        vd.runs = r; vd.runs_cap = nc;
    }
    vd.runs[vd.nruns].first = first;
    vd.runs[vd.nruns].n = n;
    vd.runs[vd.nruns].node = node;
    vd.runs[vd.nruns].host_off = host_off;
    vd.nruns++;
    return 0;
}

static int run_cmp(const void *a, const void *b) {
    const struct run *x = a, *y = b;
    return x->first < y->first ? -1 : x->first > y->first ? 1 : 0;
}

static int runs_overlap(uint32_t first, uint32_t n) {
    for (uint32_t i = 0; i < vd.nruns; i++)
        if (first < vd.runs[i].first + vd.runs[i].n && first + n > vd.runs[i].first) return 1;
    return 0;
}

static void add_base_dir_runs(struct node *n) {
    if (n->is_dir && n->nclusters && !runs_overlap(n->first, n->nclusters))
        (void)add_run_raw(n->first, n->nclusters, n, 0);
    for (struct node *c = n->child; c; c = c->next)
        if (c->is_dir) add_base_dir_runs(c);
}

static int rebuild_runs(struct fnode **flat, size_t nflat) {
    /* A new node can get a freed one's address and would inherit its open file. */
    for (int i = 0; i < FD_CACHE; i++) if (vd.fds[i].node && vd.fds[i].fd >= 0) close(vd.fds[i].fd);
    memset(vd.fds, 0, sizeof vd.fds);
    for (uint32_t i = 0; i < vd.nlive_nodes; i++) {
        free(vd.live_nodes[i]->host);
        free(vd.live_nodes[i]);
    }
    vd.nlive_nodes = 0;
    vd.nruns = 0;
    for (size_t i = 0; i < nflat; i++) {
        struct fnode *f = flat[i];
        if (f->is_dir || !cluster_valid(f->first) || !f->size || f->held || f->retry) continue;
        struct node *sn = calloc(1, sizeof *sn);
        if (!sn) return -1;
        sn->host = strdup(f->src ? f->src : f->host ? f->host : "");
        sn->size = f->size;
        sn->is_dir = 0;
        if (!sn->host || add_live_node(sn)) { free(sn->host); free(sn); return -1; }
        uint32_t c = f->first, idx = 0, guard = 0;
        while (cluster_valid(c) && guard++ < vd.clusters + 2) {
            uint32_t rfirst = c, rn = 1;
            uint32_t next = fat_get(c);
            while (!cluster_is_end(next) && next == rfirst + rn && guard++ < vd.clusters + 2) {
                c = next; rn++;
                next = fat_get(c);
            }
            if (add_run_raw(rfirst, rn, sn, (uint64_t)idx * cluster_bytes())) return -1;
            idx += rn;
            if (cluster_is_end(next)) break;
            c = next;
        }
    }
    add_base_dir_runs(vd.root);
    qsort(vd.runs, vd.nruns, sizeof *vd.runs, run_cmp);
    return 0;
}

static void clear_file_overlay(struct fnode **flat, size_t nflat) {
    for (size_t i = 0; i < nflat; i++) {
        struct fnode *f = flat[i];
        if (f->is_dir || !f->size || !cluster_valid(f->first) || f->held || f->retry) continue;
        uint32_t c = f->first, guard = 0;
        while (cluster_valid(c) && guard++ < vd.clusters + 2) {
            uint32_t rfirst = c, rn = 1;
            uint32_t next = fat_get(c);
            while (!cluster_is_end(next) && next == rfirst + rn && guard++ < vd.clusters + 2) {
                c = next; rn++;
                next = fat_get(c);
            }
            uint64_t lba = volume_data_lba() + (uint64_t)(rfirst - 2) * cluster_ata();
            ov_drop_range(lba, lba + (uint64_t)rn * cluster_ata());
            if (cluster_is_end(next)) break;
            c = next;
        }
    }
}

struct del_item { struct fnode *n; };

static int del_cmp(const void *a, const void *b) {
    const struct fnode *x = ((const struct del_item *)a)->n;
    const struct fnode *y = ((const struct del_item *)b)->n;
    size_t lx = strlen(x->path), ly = strlen(y->path);
    if (lx != ly) return lx < ly ? 1 : -1;        /* deepest paths first */
    return strcasecmp(x->path, y->path);
}

static struct fnode *flat_find(struct fnode **a, size_t n, const char *path, int is_dir) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcasecmp(a[mid]->path, path);
        if (!c) c = strcmp(a[mid]->path, path);
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo < n && !strcmp(a[lo]->path, path) && a[lo]->is_dir == is_dir) return a[lo];
    return NULL;
}

/* Point each entry of a parsed tree at its host path. Entries known from the
 * snapshot keep theirs; new ones go below their folder's. Returns -1 on OOM. */
static int place_tree(struct fnode *dir, struct fnode **sa, size_t sn) {
    for (struct fnode *c = dir->child; c; c = c->next) {
        struct fnode *was = flat_find(sa, sn, c->path, c->is_dir);
        free(c->host);
        c->host = was ? strdup(was->host) : path_join(dir->host, c->name);
        if (!c->host) return -1;
        if (dir->held || (c->odd && !was)) c->held = 1;
#ifdef _WIN32
        /* "C:x" and "x:stream" would leave the folder on Windows. */
        if (vd.store && strchr(c->name, ':')) c->held = 1;
#endif
        if (c->is_dir && place_tree(c, sa, sn)) return -1;
    }
    return 0;
}

/* Whether this flush removes the host file at `host`, as after a change of
 * case on a file system that ignores case. The file's identity also catches
 * names that differ outside ASCII or only in Unicode form. */
static int replaces_removed(const char *host, struct del_item *dels, size_t ndel) {
    struct stat x, y;
    if (!ndel || stat(host, &x) != 0) return 0;
    for (size_t k = 0; k < ndel; k++) {
        const struct fnode *n = dels[k].n;
        if (n->is_dir || !n->host) continue;
        if ((!strcasecmp(host, n->host) || (x.st_ino && x.st_nlink <= 1 && !stat(n->host, &y) &&
             x.st_dev == y.st_dev && x.st_ino == y.st_ino)) && removable(n)) return 1;
    }
    return 0;
}

/* 1 while the volume still has the layout it was built with. A format that
 * changes it, or frees the root folder, cannot be followed file by file. */
static int layout_kept(void) {
    uint8_t was[ATA_SECTOR] = { 0 }, now[ATA_SECTOR];
    read_boot(was);
    read_vol_ata_sector(0, now);
    /* Bytes per sector .. FAT count, total sectors and FAT size, root cluster. */
    if (memcmp(was + 11, now + 11, 6) || memcmp(was + 32, now + 32, 8) || memcmp(was + 44, now + 44, 4) ||
        now[510] != 0x55 || now[511] != 0xaa) return 0;
    fat_cache_reset();
    return fat_get(2) != 0;
}

static int flush_live(void) {
    if (!vd.active || !vd.live) return 0;
    if (vd.store && !layout_kept()) {
        fprintf(stderr, "vdisk: the volume was reformatted; %s is left as it was\n", vd.root_path);
        vd.dirty = 0;
        return 0;
    }
    struct fnode *cur = parse_fat_tree();
    if (!cur) return -1;
    struct fnode **ca = NULL, **sa = NULL;
    size_t cn = 0, cc = 0, sn = 0, sc = 0;
    flatten_collect(cur, &ca, &cn, &cc);
    flatten_collect(vd.snap, &sa, &sn, &sc);
    qsort(ca, cn, sizeof *ca, flat_cmp);
    qsort(sa, sn, sizeof *sa, flat_cmp);
    struct del_item *dels = NULL;
    size_t ndel = 0;
    int rc = place_tree(cur, sa, sn);
    /* First collect paths that disappeared, changed type or changed case. */
    size_t i = 0, j = 0;
    while (!rc && i < cn && j < sn) {
        int r = strcasecmp(ca[i]->path, sa[j]->path);
        if (r < 0) i++;
        else if (r > 0) {
            dels = realloc(dels, (ndel + 1) * sizeof *dels);
            if (!dels) { rc = -1; break; }
            dels[ndel++].n = sa[j++];
        } else {
            if (strcmp(ca[i]->path, sa[j]->path) != 0 || ca[i]->is_dir != sa[j]->is_dir) {
                dels = realloc(dels, (ndel + 1) * sizeof *dels);
                if (!dels) { rc = -1; break; }
                dels[ndel++].n = sa[j];
            }
            i++; j++;
        }
    }
    while (!rc && j < sn) {
        dels = realloc(dels, (ndel + 1) * sizeof *dels);
        if (!dels) { rc = -1; break; }
        dels[ndel++].n = sa[j++];
    }
    /* Stage every new or changed file while the old ones can still be read. */
    for (i = 0; !rc && i < cn; i++) {
        struct fnode *cnode = ca[i];
        struct fnode *snode = flat_find(sa, sn, cnode->path, cnode->is_dir);
        if (cnode->is_dir) { cnode->hosted = 1; continue; }
        int need = 1;
        if (snode) {
            cnode->stamp = snode->stamp;
            cnode->sum = snode->sum;
            cnode->hosted = snode->hosted;
            if (snode->held) { cnode->held = 1; continue; }
            need = snode->retry || snode->size != cnode->size || snode->first != cnode->first ||
                snode->nclusters != cnode->nclusters || snode->chain_hash != cnode->chain_hash ||
                (vd.data_dirty && file_overlay_dirty(cnode));
            if (!need) { cnode->src = snode->src; continue; }
        }
        if (!cnode->held && ((snode && snode->src && host_stamp(cnode->host)) ||
            (!host_unchanged(cnode) && (snode || !replaces_removed(cnode->host, dels, ndel))))) {
            fprintf(stderr, "vdisk: %s changed on the host and is kept\n", cnode->host);
            cnode->held = 1;
        }
        if (cnode->held) { rc = pin_file(cnode); continue; }
        /* The nearest folder that this flush leaves in place. */
        struct fnode *d = cnode->parent;
        while (d->parent && (!flat_find(sa, sn, d->path, 1) || !host_dir_safe(vd.root_path, d->host)))
            d = d->parent;
        rc = stage_host_file(cnode, d->host, i);
    }
    if (rc) {
        for (i = 0; i < cn; i++) if (ca[i]->tmp) unlink(ca[i]->tmp);
    } else {
        if (ndel) {
            qsort(dels, ndel, sizeof *dels, del_cmp);
            for (size_t k = 0; k < ndel; k++) host_remove_node(dels[k].n);
        }
        int failed = 0;
        for (i = 0; i < cn; i++) {
            struct fnode *cnode = ca[i];
            if (cnode->held) continue;
            if (cnode->is_dir) {
                if (!flat_find(sa, sn, cnode->path, 1) && mkdir_p(cnode->host)) failed = 1;
                continue;
            }
            if (!cnode->tmp) continue;
            if (host_mkdir_parent(cnode->host) || rename(cnode->tmp, cnode->host) != 0) {
                /* The source of a rename may be deleted already: keep the
                 * staged copy until a later flush puts the file in place. */
                fprintf(stderr, "vdisk: cannot write %s; kept as %s\n", cnode->host, cnode->tmp);
                cnode->retry = failed = 1;
                cnode->sum = 0;
                if (pin_file(cnode)) rc = -1;
            } else {
                cnode->hosted = 1;
                free(cnode->tmp);
                cnode->tmp = NULL;
            }
            cnode->stamp = host_stamp(cnode->host);
        }
        /* Copies an earlier flush kept: this one has staged them again. */
        for (i = 0; i < sn; i++) if (sa[i]->tmp) unlink(sa[i]->tmp);
        if (!rc && rebuild_runs(ca, cn)) rc = -1;
        if (!rc) {
            clear_file_overlay(ca, cn);
            if (vd.ov_end > (16u << 20)) (void)ov_compact();
            snaptree_free(vd.snap);
            vd.snap = cur;
            cur = NULL;
            vd.dirty = failed;
            /* Folder writes may still have unreferenced data sectors. */
            vd.data_dirty = vd.nov && ov_overlaps(volume_data_lba(), (uint64_t)vd.clusters * cluster_ata());
            if (failed) rc = -1;
        }
    }
    free(dels);
    free(ca);
    free(sa);
    snaptree_free(cur);
    return rc;
}

int vdisk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    if (!vd.active || !vd.live || !n || lba >= vd.sectors || n > vd.sectors - lba) return -1;
    if (getenv("VDISK_TRACE")) {
        fprintf(stderr, "vdisk: write lba %llu n %u bytes %02x %02x %02x %02x %02x %02x %02x %02x\n",
                (unsigned long long)lba, (unsigned)n,
                n ? buf[0] : 0, n ? buf[1] : 0, n ? buf[2] : 0, n ? buf[3] : 0,
                n ? buf[4] : 0, n ? buf[5] : 0, n ? buf[6] : 0, n ? buf[7] : 0);
    }
    if (ov_replace(lba, n, buf)) return -1;
    vd.dirty = 1;
    if (lba + n > volume_data_lba()) vd.data_dirty = 1;
    return 0;
}

int vdisk_flush(void) {
    if (!vd.active || !vd.live || !vd.dirty) return 0;
    int rc = flush_live();
    if (rc) fprintf(stderr, "vdisk: writeback to %s failed\n", vd.root_path ? vd.root_path : "folder");
    return rc;
}

void vdisk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    vdisk_base_read(lba, n, buf);
    if (vd.active) ov_apply(lba, n, buf);
}

static void vdisk_base_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    memset(buf, 0, (size_t)n * ATA_SECTOR);
    if (!vd.active || !n) return;
    uint64_t p_lba = part_ata_lba();
    uint64_t f_lba = fw_ata_lba();
    uint64_t f_sec = fw_ata_sectors();
    /* The common case first: a run of sectors inside one file or one firmware
     * region, served by one read. The per-sector path below stays for a read
     * that starts on a boundary sector or crosses two files. */
    if (lba >= p_lba && lba < vd.sectors &&
        read_volume_run(lba - p_lba, n, buf))
        return;
    if (vd.fw_fd >= 0 && lba >= f_lba && lba + n <= f_lba + f_sec) {
        ssize_t got = pread(vd.fw_fd, buf, (size_t)n * ATA_SECTOR, (off_t)((lba - f_lba) * ATA_SECTOR));
        if (got >= 0) {
            if ((size_t)got < (size_t)n * ATA_SECTOR)
                memset(buf + got, 0, (size_t)n * ATA_SECTOR - (size_t)got);
            return;
        }
    }
    uint64_t t_lba = table_ata_lba();
    for (uint32_t i = 0; i < n; i++) {
        uint64_t a = lba + i;
        uint8_t *s = buf + (size_t)i * ATA_SECTOR;
        if (a == 0) read_mbr(s);
        else if (vd.fw_fd >= 0 && a >= f_lba && a < f_lba + f_sec) {
            ssize_t got = pread(vd.fw_fd, s, ATA_SECTOR, (off_t)((a - f_lba) * ATA_SECTOR));
            if (got < 0) memset(s, 0, ATA_SECTOR);
            else if ((size_t)got < ATA_SECTOR) memset(s + got, 0, ATA_SECTOR - (size_t)got);
        }
        else if (vd.table_block && a == t_lba) read_table(s);
        else if (a >= p_lba && a < vd.sectors) read_volume(a - p_lba, s);
    }
}
