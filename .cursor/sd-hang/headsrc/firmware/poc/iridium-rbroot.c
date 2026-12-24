/*
 * iridium-rbroot - crash-safe FAT32 /.rockbox fork switcher for USB export.
 *
 * The vPod partition (partition 2, FAT32) can hold multiple Rockbox builds side
 * by side: /.rockbox for the stock build and /.rockbox-<id> for alternate forks
 * (such as PodBox or RockPod). When exporting the vPod drive to a PC over USB
 * mass storage (for Rockbox Utility, theme installs, or updates), callers may
 * want PCs to see a chosen fork at /.rockbox.
 *
 * Rather than copying thousands of files on the flash storage, iridium-rbroot
 * swaps ONLY the 8.3 cluster pointer & size fields (bytes 20-21 and 26-31)
 * between the ".rockbox" and ".rockbox-<fork>" short directory entries in the
 * FAT32 root directory, recording the original fields in an fsync'd journal
 * file so "restore" (including automatic boot recovery) reverses the swap
 * byte-identically.
 *
 * Verbs:
 *   list   <dev>         List available forks ("default" + suffix of .rockbox-*)
 *   active <dev>         Print active or preferred fork name
 *   select <dev> <fork>  Refuse if mounted rw; restore any prior swap; swap to <fork>
 *   apply  <dev>         Apply saved preference (/data/iridium/rb-usb-fork)
 *   restore <dev>        Restore original /.rockbox mapping from swap journal
 *   pref   [<fork>]      Get/set preferred fork without touching disk sectors
 *
 * Options:
 *   --swap-file PATH     Override /data/podium/rb-usb-swap.state
 *   --pref-file PATH     Override /data/iridium/rb-usb-fork
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <ctype.h>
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
#include <unistd.h>

#define DEFAULT_SWAP_FILE "/data/podium/rb-usb-swap.state"
#define DEFAULT_PREF_FILE "/data/iridium/rb-usb-fork"

static const char *g_swap_file = DEFAULT_SWAP_FILE;
static const char *g_pref_file = DEFAULT_PREF_FILE;

struct rb_entry {
    char name[96];
    uint64_t lba;
    uint32_t off;
    uint8_t fields[12]; /* bytes 20..31: clusHI(2), mtime(2), mdate(2), clusLO(2), size(4) */
};

/* All LBAs and spc are in 512-byte disk sectors, so a 4096-byte FAT sector
 * (8 disk sectors) works with the same directory scans and swaps. */
struct fat32_vol {
    uint64_t fat_lba;
    uint64_t data_lba;
    uint32_t spc;
    uint32_t root_clus;
};

static uint16_t le16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)le16(p) | ((uint32_t)le16(p + 2) << 16); }

static int read_sector(int fd, uint64_t lba, uint8_t *buf)
{
    off_t off = (off_t)(lba * 512ULL);
    size_t got = 0;
    while (got < 512) {
        ssize_t r = pread(fd, buf + got, 512 - got, off + (off_t)got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int write_sector(int fd, uint64_t lba, const uint8_t *buf)
{
    off_t off = (off_t)(lba * 512ULL);
    size_t put = 0;
    while (put < 512) {
        ssize_t w = pwrite(fd, buf + put, 512 - put, off + (off_t)put);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        put += (size_t)w;
    }
    return 0;
}

static void mkdir_p_for(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    char *sl = strrchr(tmp, '/');
    if (!sl || sl == tmp) return;
    *sl = 0;
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static int read_pref(char *out, size_t sz)
{
    out[0] = 0;
    FILE *f = fopen(g_pref_file, "re");
    if (!f) { snprintf(out, sz, "default"); return 0; }
    if (fgets(out, (int)sz, f)) out[strcspn(out, "\r\n \t")] = 0;
    fclose(f);
    if (!out[0]) snprintf(out, sz, "default");
    return 0;
}

static int write_pref(const char *fork_name)
{
    mkdir_p_for(g_pref_file);
    char tmp[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", g_pref_file, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    char line[128];
    int n = snprintf(line, sizeof(line), "%s\n", fork_name);
    if (n <= 0 || write(fd, line, (size_t)n) != n) { close(fd); unlink(tmp); return -1; }
    fsync(fd);
    if (close(fd) != 0 || rename(tmp, g_pref_file) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* Open bare FAT32 (BPB at LBA 0) or partition 2 of an MBR iPod disk. Returns 0 on valid FAT32. */
static int open_fat32(int fd, struct fat32_vol *v)
{
    uint8_t s[512];
    if (read_sector(fd, 0, s) != 0 || le16(s + 510) != 0xaa55) {
        fprintf(stderr, "iridium-rbroot: missing valid MBR/VBR\n");
        return -1;
    }
    uint64_t base = 0;
    /* Check bare FAT32 first so standalone FAT32 images also work directly. */
    uint32_t bps = le16(s + 11);
    if ((bps == 512 || bps == 4096) && s[13] != 0 && le32(s + 36) != 0 &&
        memcmp(s + 82, "FAT32   ", 8) == 0) {
        base = 0;
    } else {
        const uint8_t *p = s + 446 + 16; /* Partition 2 (vPod data volume) */
        if (p[4] != 0x0b && p[4] != 0x0c) {
            fprintf(stderr, "iridium-rbroot: partition 2 is not FAT32 (type=0x%02x)\n", p[4]);
            return -1;
        }
        base = le32(p + 8);
        if (read_sector(fd, base, s) != 0 || !s[13] || !le32(s + 36) ||
            memcmp(s + 82, "FAT32   ", 8) != 0) {
            fprintf(stderr, "iridium-rbroot: invalid FAT32 boot sector\n");
            return -1;
        }
        bps = le16(s + 11);
        if (bps != 512 && bps != 4096) {
            fprintf(stderr, "iridium-rbroot: unsupported FAT32 sector size %u\n", bps);
            return -1;
        }
    }
    uint32_t unit = bps / 512;
    v->spc = (uint32_t)s[13] * unit;
    v->fat_lba = base + (uint64_t)le16(s + 14) * unit;
    v->data_lba = v->fat_lba + (uint64_t)s[16] * le32(s + 36) * unit;
    v->root_clus = le32(s + 44);
    return 0;
}

static uint32_t next_cluster(int fd, const struct fat32_vol *v, uint32_t c)
{
    uint8_t s[512];
    if (read_sector(fd, v->fat_lba + c / 128, s) != 0) return 0;
    return le32(s + (c % 128) * 4) & 0x0fffffffu;
}

/* Scan FAT32 root directory for all ".rockbox" and ".rockbox-*" folders. */
static int scan_rockbox_dirs(int fd, const struct fat32_vol *v, struct rb_entry *out, int max)
{
    int count = 0;
    char lfn[256] = "";
    uint32_t c = v->root_clus;
    for (int hops = 0; c >= 2 && c < 0x0ffffff8u && hops < 4096; hops++, c = next_cluster(fd, v, c)) {
        for (uint32_t k = 0; k < v->spc; k++) {
            uint8_t s[512];
            uint64_t lba = v->data_lba + (uint64_t)(c - 2) * v->spc + k;
            if (read_sector(fd, lba, s) != 0) return count;
            for (uint32_t i = 0; i < 512; i += 32) {
                const uint8_t *e = s + i;
                if (e[0] == 0) return count;
                if (e[0] == 0xe5) { lfn[0] = 0; continue; }
                if (e[11] == 0x0f) {
                    static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                    int seq = (e[0] & 0x1f) - 1;
                    if (seq < 0 || seq > 18) continue;
                    if (e[0] & 0x40) memset(lfn, 0, sizeof(lfn));
                    for (int j = 0; j < 13; j++) {
                        uint16_t ch = le16(e + at[j]);
                        if (ch && ch != 0xffff)
                            lfn[seq * 13 + j] = (ch < 128) ? (char)ch : '?';
                    }
                    continue;
                }
                if ((e[11] & 0x10) && (!strcasecmp(lfn, ".rockbox") || !strncasecmp(lfn, ".rockbox-", 9))) {
                    if (count < max) {
                        struct rb_entry *r = &out[count++];
                        snprintf(r->name, sizeof(r->name), "%s", lfn);
                        r->lba = lba;
                        r->off = i;
                        memcpy(r->fields, e + 20, 12);
                    }
                }
                lfn[0] = 0;
            }
        }
    }
    return count;
}

/* 1 while a foreground guest is running: the runner holds the drive and the
 * front end that starts it. A running guest caches the root directory's
 * cluster numbers in its own memory (Rockbox and the iPod software both do),
 * so moving them on the disk underneath it makes the guest write its settings
 * through the cluster it remembers, which after a swap is another build's
 * /.rockbox. That is the cross-build contamination this tool must never cause,
 * so every verb that changes the disk waits briefly for a guest that is
 * already shutting down and then refuses. */
static int guest_running(void)
{
    DIR *d = opendir("/proc");
    struct dirent *de;
    int running = 0;

    if (!d) return 0;                     /* no /proc: nothing to check */
    while ((de = readdir(d)) != NULL) {
        char path[300], comm[32];
        ssize_t n;
        int fd;

        if (!isdigit((unsigned char)de->d_name[0])) continue;
        snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n <= 0) continue;
        comm[n] = 0;
        comm[strcspn(comm, "\r\n")] = 0;
        if (!strcmp(comm, "runner-y2") || !strcmp(comm, "podium-emulator")) {
            running = 1;
            break;
        }
    }
    closedir(d);
    return running;
}

/* Wait up to the given time for a guest to finish, so a stop that is already
 * under way (the USB scripts stop the guest, then call this) is not refused
 * for the second it takes to exit. Returns 0 when no guest is running. */
static int wait_no_guest(int ms)
{
    for (int waited = 0; ; waited += 50) {
        if (!guest_running()) return 0;
        if (waited >= ms) return -1;
        usleep(50000);
    }
}

/* Check /proc/mounts and loop backing files so we never mutate a rw-mounted disk. */
static int check_not_mounted_rw(const char *dev)
{
    char real_dev[PATH_MAX];
    if (!realpath(dev, real_dev))
        snprintf(real_dev, sizeof(real_dev), "%s", dev);

    FILE *f = fopen("/proc/mounts", "re");
    if (!f) return 0;
    char line[1024];
    int conflict = 0;
    while (fgets(line, sizeof(line), f)) {
        char mdev[256], mp[256], fst[64], opts[256];
        if (sscanf(line, "%255s %255s %63s %255s", mdev, mp, fst, opts) < 4)
            continue;
        if (!strstr(opts, "rw")) continue;
        char real_mdev[PATH_MAX];
        if (!realpath(mdev, real_mdev))
            snprintf(real_mdev, sizeof(real_mdev), "%s", mdev);
        /* Direct block device, partition suffix (e.g. /dev/mmcblk1p2 vs /dev/mmcblk1), or loop backing. */
        size_t rlen = strlen(real_dev);
        if (!strcmp(real_mdev, real_dev) ||
            (rlen > 0 && !strncmp(real_mdev, real_dev, rlen) &&
             (!isdigit((unsigned char)real_dev[rlen - 1]) || real_mdev[rlen] == 'p'))) {
            conflict = 1;
            break;
        }
        if (!strncmp(real_mdev, "/dev/loop", 9)) {
            char bpath[300], backing[PATH_MAX] = "";
            const char *lname = strrchr(real_mdev, '/') + 1;
            snprintf(bpath, sizeof(bpath), "/sys/block/%s/loop/backing_file", lname);
            FILE *bf = fopen(bpath, "re");
            if (bf) {
                if (fgets(backing, sizeof(backing), bf)) {
                    backing[strcspn(backing, "\r\n")] = 0;
                    if (!strcmp(backing, real_dev)) conflict = 1;
                }
                fclose(bf);
                if (conflict) break;
            }
        }
    }
    fclose(f);
    return conflict ? -1 : 0;
}

/* Put bytes 20-21 (cluster HI) and 26-31 (cluster LO + size) into a dir entry. */
static void put_cluster_fields(uint8_t *entry, const uint8_t *fields12)
{
    memcpy(entry + 20, fields12, 2);
    memcpy(entry + 26, fields12 + 6, 6);
}

static void to_hex(const uint8_t *in, size_t n, char *out)
{
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = hx[in[i] >> 4];
        out[i * 2 + 1] = hx[in[i] & 0xf];
    }
    out[n * 2] = 0;
}

static int from_hex(const char *in, uint8_t *out, size_t n)
{
    if (strlen(in) < n * 2) return -1;
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        if (sscanf(in + i * 2, "%2x", &v) != 1) return -1;
        out[i] = (uint8_t)v;
    }
    return 0;
}

/* Idempotent recovery/restore from swap journal file. */
static int do_restore(const char *dev)
{
    FILE *jf = fopen(g_swap_file, "re");
    if (!jf)
        return 0; /* Nothing swapped. */
    char fork[64], h1[32], h2[32];
    unsigned long long lba1 = 0, lba2 = 0;
    unsigned off1 = 0, off2 = 0;
    int ok = fscanf(jf, "%63s %llu %u %24s %llu %u %24s",
                    fork, &lba1, &off1, h1, &lba2, &off2, h2) == 7;
    fclose(jf);

    uint8_t f1[12], f2[12];
    if (!ok || off1 >= 512 || off2 >= 512 || from_hex(h1, f1, 12) != 0 || from_hex(h2, f2, 12) != 0) {
        fprintf(stderr, "iridium-rbroot: corrupt swap journal\n");
        return -1;
    }
    if (check_not_mounted_rw(dev) != 0) {
        fprintf(stderr, "iridium-rbroot: refusing restore while %s is mounted rw\n", dev);
        return -1;
    }
    if (wait_no_guest(4000) != 0) {
        fprintf(stderr, "iridium-rbroot: refusing restore while a guest runs: "
                        "the guest remembers the old mapping and would write "
                        "through it into another build's folder\n");
        return -1;
    }

    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("iridium-rbroot: open"); return -1; }

    uint8_t s1[512], s2[512];
    if (read_sector(fd, (uint64_t)lba1, s1) != 0 || read_sector(fd, (uint64_t)lba2, s2) != 0) {
        close(fd);
        return -1;
    }
    put_cluster_fields(s1 + off1, f1);
    if (lba1 == lba2) {
        put_cluster_fields(s1 + off2, f2);
        if (write_sector(fd, (uint64_t)lba1, s1) != 0) { close(fd); return -1; }
    } else {
        put_cluster_fields(s2 + off2, f2);
        if (write_sector(fd, (uint64_t)lba1, s1) != 0 ||
            write_sector(fd, (uint64_t)lba2, s2) != 0) {
            close(fd);
            return -1;
        }
    }
    fsync(fd);
    close(fd);
    unlink(g_swap_file);
    return 0;
}

static int do_select(const char *dev, const char *fork_name, int update_pref)
{
    if (!fork_name || !fork_name[0]) return -1;
    if (check_not_mounted_rw(dev) != 0) {
        fprintf(stderr, "iridium-rbroot: refusing to swap while %s is mounted rw\n", dev);
        return -1;
    }
    if (wait_no_guest(4000) != 0) {
        fprintf(stderr, "iridium-rbroot: refusing to swap while a guest runs: "
                        "the guest remembers the old mapping and would write "
                        "through it into another build's folder\n");
        return -1;
    }
    if (do_restore(dev) != 0)
        return -1;

    const char *norm = !strncasecmp(fork_name, ".rockbox-", 9) ? fork_name + 9 : fork_name;
    if (!strcasecmp(norm, "default") || !strcasecmp(norm, ".rockbox")) {
        if (update_pref) write_pref("default");
        return 0;
    }

    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("iridium-rbroot: open"); return -1; }
    struct fat32_vol v;
    if (open_fat32(fd, &v) != 0) { close(fd); return -1; }

    struct rb_entry ents[16];
    int n = scan_rockbox_dirs(fd, &v, ents, 16);
    struct rb_entry *stock = NULL, *target = NULL;
    char want[112];
    snprintf(want, sizeof(want), ".rockbox-%s", norm);
    for (int i = 0; i < n; i++) {
        if (!strcasecmp(ents[i].name, ".rockbox")) stock = &ents[i];
        else if (!strcasecmp(ents[i].name, want)) target = &ents[i];
    }
    if (!stock || !target) {
        fprintf(stderr, "iridium-rbroot: missing .rockbox or %s on disk\n", want);
        close(fd);
        return -1;
    }

    /* Persist swap journal atomically BEFORE altering directory sectors. */
    mkdir_p_for(g_swap_file);
    char tmp[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", g_swap_file, (long)getpid());
    int jfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (jfd < 0) { close(fd); return -1; }
    char h1[32], h2[32], rec[256];
    to_hex(stock->fields, 12, h1);
    to_hex(target->fields, 12, h2);
    int rlen = snprintf(rec, sizeof(rec), "%s %llu %u %s %llu %u %s\n",
                        norm, (unsigned long long)stock->lba, stock->off, h1,
                        (unsigned long long)target->lba, target->off, h2);
    if (rlen <= 0 || write(jfd, rec, (size_t)rlen) != rlen) {
        close(jfd); unlink(tmp); close(fd); return -1;
    }
    fsync(jfd);
    if (close(jfd) != 0 || rename(tmp, g_swap_file) != 0) {
        unlink(tmp); close(fd); return -1;
    }

    uint8_t s1[512], s2[512];
    if (read_sector(fd, stock->lba, s1) != 0 || read_sector(fd, target->lba, s2) != 0) {
        close(fd); return -1;
    }
    put_cluster_fields(s1 + stock->off, target->fields);
    if (stock->lba == target->lba) {
        put_cluster_fields(s1 + target->off, stock->fields);
        if (write_sector(fd, stock->lba, s1) != 0) { close(fd); return -1; }
    } else {
        put_cluster_fields(s2 + target->off, stock->fields);
        if (write_sector(fd, stock->lba, s1) != 0 || write_sector(fd, target->lba, s2) != 0) {
            close(fd); return -1;
        }
    }
    fsync(fd);
    close(fd);
    if (update_pref) write_pref(norm);
    return 0;
}

int main(int argc, char **argv)
{
    const char *env_swap = getenv("IRIDIUM_RBROOT_STATE");
    if (env_swap && *env_swap) g_swap_file = env_swap;
    const char *args[4] = { 0 };
    int na = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--swap-file") && i + 1 < argc) g_swap_file = argv[++i];
        else if (!strcmp(argv[i], "--pref-file") && i + 1 < argc) g_pref_file = argv[++i];
        else if (na < 4) args[na++] = argv[i];
    }
    if (na < 1) {
        fprintf(stderr, "usage: %s <list|active|select|apply|restore|pref> [DEV] [FORK]\n", argv[0]);
        return 2;
    }
    const char *cmd = args[0];
    if (!strcmp(cmd, "pref")) {
        if (na >= 2) return write_pref(args[1]) == 0 ? 0 : 1;
        char p[64];
        read_pref(p, sizeof(p));
        printf("%s\n", p);
        return 0;
    }
    if (!strcmp(cmd, "active")) {
        FILE *jf = fopen(g_swap_file, "re");
        if (jf) {
            char fork[64] = "";
            if (fscanf(jf, "%63s", fork) == 1 && fork[0]) {
                fclose(jf);
                printf("%s\n", fork);
                return 0;
            }
            fclose(jf);
        }
        char p[64];
        read_pref(p, sizeof(p));
        printf("%s\n", p);
        return 0;
    }
    if (na < 2) {
        fprintf(stderr, "iridium-rbroot: missing device/image argument\n");
        return 2;
    }
    const char *dev = args[1];
    if (!strcmp(cmd, "list")) {
        int fd = open(dev, O_RDONLY | O_CLOEXEC);
        if (fd < 0) { perror("iridium-rbroot: open"); return 1; }
        struct fat32_vol v;
        if (open_fat32(fd, &v) != 0) { close(fd); return 1; }
        struct rb_entry ents[16];
        int n = scan_rockbox_dirs(fd, &v, ents, 16);
        close(fd);
        for (int i = 0; i < n; i++) {
            if (!strcasecmp(ents[i].name, ".rockbox")) printf("default\n");
            else if (!strncasecmp(ents[i].name, ".rockbox-", 9)) printf("%s\n", ents[i].name + 9);
        }
        return 0;
    }
    if (!strcmp(cmd, "restore"))
        return do_restore(dev) == 0 ? 0 : 1;
    if (!strcmp(cmd, "apply")) {
        if (na >= 3)
            return do_select(dev, args[2], 0) == 0 ? 0 : 1;
        char p[64];
        read_pref(p, sizeof(p));
        return do_select(dev, p, 0) == 0 ? 0 : 1;
    }
    if (!strcmp(cmd, "select") && na >= 3)
        return do_select(dev, args[2], 1) == 0 ? 0 : 1;

    fprintf(stderr, "iridium-rbroot: invalid verb or arguments\n");
    return 2;
}
