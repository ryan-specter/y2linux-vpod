/*
 * iridium-rbroot — switch the active /.rockbox directory on a FAT32 vPod
 * drive for host USB Mass Storage sessions and restore it afterwards.
 *
 * Usage:
 *   iridium-rbroot apply <IMAGE> [FOLDER]
 *   iridium-rbroot restore <IMAGE>
 *
 * When a Rockbox fork mode (e.g. rockbox:podbox) is active, USB Mass Storage
 * exposes the real FAT32 root directory directly to a computer. Exchanging the
 * short directory entry cluster/size fields (bytes 20-21 and 26-31) between
 * ".rockbox" and ".rockbox-<id>" lets computers, updaters, and desktop apps
 * see that fork's own plugins and config at /.rockbox without copying files.
 *
 * State is recorded in $IRIDIUM_RBROOT_STATE (default /run/iridium/rbroot.state)
 * as "<IMAGE>\t<FOLDER>\n" so restore undoes the exact active swap cleanly.
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_STATE "/run/iridium/rbroot.state"
#define DEFAULT_MODE  "/data/podium/mode"

/* Location and cluster/size payload of one FAT32 root directory entry. */
struct rb_entry {
    off_t offset;       /* byte offset of the 32-byte short entry in IMAGE */
    uint8_t fields[12]; /* bytes 20..31: cluster_hi, mtime, mdate, cluster_lo, size */
    int found;
};

/* Parsed FAT32 volume geometry inside IMAGE. */
struct fat32_vol {
    uint64_t fat_lba;
    uint64_t data_lba;
    uint32_t spc;
    uint32_t root_cluster;
};

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (le16(p + 2) << 16);
}

/* Read count 512-byte sectors from lba into buf; return 0 on full read. */
static int read_sectors(int fd, uint64_t lba, uint32_t count, void *buf)
{
    size_t want = (size_t)count * 512u;
    size_t done = 0;
    off_t off = (off_t)(lba * 512ull);
    uint8_t *p = (uint8_t *)buf;

    while (done < want) {
        ssize_t n = pread(fd, p + done, want - done, off + (off_t)done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

/* Write len bytes at exact byte offset; return 0 on full write. */
static int write_exact(int fd, off_t off, const void *buf, size_t len)
{
    size_t done = 0;
    const uint8_t *p = (const uint8_t *)buf;

    while (done < len) {
        ssize_t n = pwrite(fd, p + done, len - done, off + (off_t)done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

/* Open the FAT32 data volume (partition 2 of an MBR iPod disk, or bare FAT32). */
static int open_fat32(int fd, struct fat32_vol *v)
{
    uint8_t s[512];
    uint64_t base = 0;

    if (read_sectors(fd, 0, 1, s) < 0 || le16(s + 510) != 0xaa55)
        return -1;

    /* Check bare FAT32 first so standalone FAT32 images also work directly. */
    if (le16(s + 11) == 512 && s[13] != 0 && memcmp(s + 82, "FAT32   ", 8) == 0) {
        base = 0;
    } else {
        const uint8_t *p = s + 446 + 16; /* MBR partition 2 */
        if (p[4] != 0x0b && p[4] != 0x0c)
            return -1;
        base = le32(p + 8);
        if (read_sectors(fd, base, 1, s) < 0 || le16(s + 11) != 512 || !s[13])
            return -1;
        if (memcmp(s + 82, "FAT32   ", 8) != 0)
            return -1;
    }

    v->spc = s[13];
    v->fat_lba = base + le16(s + 14);
    v->data_lba = v->fat_lba + (uint64_t)s[16] * le32(s + 36);
    v->root_cluster = le32(s + 44);
    return 0;
}

/* Follow the FAT32 cluster chain for the root directory. */
static uint32_t next_cluster(int fd, const struct fat32_vol *v, uint32_t c)
{
    uint8_t s[512];
    if (read_sectors(fd, v->fat_lba + c / 128u, 1, s) < 0)
        return 0;
    return le32(s + (c % 128u) * 4u) & 0x0fffffffu;
}

/* Locate both ".rockbox" and `want` in the FAT32 root directory. */
static void find_entries(int fd, const struct fat32_vol *v, const char *want,
                         struct rb_entry *stock, struct rb_entry *build)
{
    char lfn[256] = "";
    uint32_t c = v->root_cluster;

    memset(stock, 0, sizeof(*stock));
    memset(build, 0, sizeof(*build));

    for (int hops = 0; c >= 2 && c < 0x0ffffff8u && hops < 4096;
         hops++, c = next_cluster(fd, v, c)) {
        for (uint32_t k = 0; k < v->spc; k++) {
            uint8_t s[512];
            uint64_t lba = v->data_lba + (uint64_t)(c - 2) * v->spc + k;
            if (read_sectors(fd, lba, 1, s) < 0)
                return;
            for (uint32_t i = 0; i < 512; i += 32) {
                const uint8_t *e = s + i;
                if (e[0] == 0)
                    return;
                if (e[0] == 0xe5) {
                    lfn[0] = 0;
                    continue;
                }
                if (e[11] == 0x0f) {
                    static const int at[13] = {
                        1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
                    };
                    int seq = (e[0] & 0x1f) - 1;
                    if (seq < 0 || seq > 18)
                        continue;
                    if (e[0] & 0x40)
                        memset(lfn, 0, sizeof(lfn));
                    for (int j = 0; j < 13; j++) {
                        uint32_t ch = le16(e + at[j]);
                        if (ch && ch != 0xffff)
                            lfn[seq * 13 + j] = ch < 128 ? (char)ch : '?';
                    }
                    continue;
                }
                struct rb_entry *hit = NULL;
                if ((e[11] & 0x10) && lfn[0]) {
                    if (!strcasecmp(lfn, ".rockbox"))
                        hit = stock;
                    else if (!strcasecmp(lfn, want))
                        hit = build;
                }
                lfn[0] = 0;
                if (hit && !hit->found) {
                    hit->offset = (off_t)(lba * 512ull + i);
                    memcpy(hit->fields, e + 20, 12);
                    hit->found = 1;
                }
                if (stock->found && build->found)
                    return;
            }
        }
    }
}

/* Exchange bytes 20..21 (cluster high) and 26..31 (cluster low + size) on disk. */
static int swap_entries(int fd, const struct rb_entry *a, const struct rb_entry *b)
{
    uint8_t a_lo[6], b_lo[6];

    memcpy(a_lo, b->fields + 6, 6);
    memcpy(b_lo, a->fields + 6, 6);

    if (write_exact(fd, a->offset + 20, b->fields, 2) < 0 ||
        write_exact(fd, a->offset + 26, a_lo, 6) < 0 ||
        write_exact(fd, b->offset + 20, a->fields, 2) < 0 ||
        write_exact(fd, b->offset + 26, b_lo, 6) < 0)
        return -1;
    fsync(fd);
    return 0;
}

static const char *state_path(void)
{
    const char *p = getenv("IRIDIUM_RBROOT_STATE");
    return (p && *p) ? p : DEFAULT_STATE;
}

static int ensure_parent(const char *path)
{
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return 0;
    *slash = '\0';
    for (char *p = dir + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(dir, 0755);
            *p = '/';
        }
    }
    mkdir(dir, 0755);
    return 0;
}

static int read_state(char *img, size_t isz, char *folder, size_t fsz)
{
    FILE *f = fopen(state_path(), "r");
    char line[2048];
    if (!f)
        return 0;
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    line[strcspn(line, "\r\n")] = '\0';
    char *tab = strchr(line, '\t');
    if (!tab)
        return 0;
    *tab = '\0';
    snprintf(img, isz, "%s", line);
    snprintf(folder, fsz, "%s", tab + 1);
    return img[0] && folder[0];
}

static int write_state(const char *img, const char *folder)
{
    const char *sp = state_path();
    char tmp[1024];
    ensure_parent(sp);
    snprintf(tmp, sizeof(tmp), "%s.tmp", sp);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "%s\t%s\n", img, folder);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    return rename(tmp, sp);
}

/* Resolve the requested Rockbox folder from arg2 or /data/podium/mode. */
static void resolve_folder(const char *arg, char *out, size_t sz)
{
    out[0] = '\0';
    if (arg && *arg) {
        snprintf(out, sz, "%s", arg);
        return;
    }
    const char *env = getenv("PODIUM_MODE");
    char buf[128] = "";
    if (env && *env) {
        snprintf(buf, sizeof(buf), "%s", env);
    } else {
        FILE *f = fopen(DEFAULT_MODE, "r");
        if (f) {
            if (!fgets(buf, sizeof(buf), f))
                buf[0] = '\0';
            fclose(f);
        }
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    if (!strncmp(buf, "rockbox:", 8) && buf[8])
        snprintf(out, sz, ".rockbox-%s", buf + 8);
}

static int do_swap_on_image(const char *image, const char *folder)
{
    int fd = open(image, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return -1;
    struct fat32_vol v;
    if (open_fat32(fd, &v) < 0) {
        close(fd);
        return -1;
    }
    struct rb_entry stock, build;
    find_entries(fd, &v, folder, &stock, &build);
    if (!stock.found || !build.found) {
        close(fd);
        return 1; /* folder absent on this volume: no swap needed */
    }
    int rc = swap_entries(fd, &stock, &build) == 0 ? 0 : -1;
    close(fd);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s apply|restore IMAGE [FOLDER]\n", argv[0]);
        return 2;
    }
    const char *cmd = argv[1];
    const char *image = argv[2];
    char cur_img[1024], cur_folder[256];
    int has_state = read_state(cur_img, sizeof(cur_img), cur_folder, sizeof(cur_folder));

    if (!strcmp(cmd, "restore")) {
        if (!has_state)
            return 0;
        if (strcmp(cur_img, image) != 0)
            return 0;
        int rc = do_swap_on_image(cur_img, cur_folder);
        if (rc >= 0)
            unlink(state_path());
        return rc < 0 ? 1 : 0;
    }

    if (!strcmp(cmd, "apply")) {
        char folder[256];
        resolve_folder(argc >= 4 ? argv[3] : NULL, folder, sizeof(folder));
        if (!folder[0] || !strcasecmp(folder, ".rockbox")) {
            /* Restoring any prior fork swap before exposing stock/.rockbox. */
            if (has_state && !strcmp(cur_img, image)) {
                if (do_swap_on_image(cur_img, cur_folder) < 0)
                    return 1;
                unlink(state_path());
            }
            return 0;
        }
        if (has_state) {
            if (!strcmp(cur_img, image) && !strcasecmp(cur_folder, folder))
                return 0; /* already applied */
            if (do_swap_on_image(cur_img, cur_folder) < 0)
                return 1;
            unlink(state_path());
        }
        int rc = do_swap_on_image(image, folder);
        if (rc == 1)
            return 0; /* build folder missing on image */
        if (rc < 0)
            return 1;
        return write_state(image, folder) == 0 ? 0 : 1;
    }

    fprintf(stderr, "iridium-rbroot: unknown command %s\n", cmd);
    return 2;
}
