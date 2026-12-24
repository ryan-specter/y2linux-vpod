/*
 * iridium-fatlabel: read and set the volume label of the vPod drive.
 *
 * The drive is either FAT32 (Windows/PC format) or HFS+ (Mac format). A
 * computer mounts the volume under its label, so the name a user gives the
 * iPod in Settings, through iTunes, or on the Mac/PC must stay in step with
 * the filesystem itself. This tool updates:
 *   - FAT32: the primary and backup boot sectors and the root directory's
 *     volume-label entry (adding one when the root has none).
 *   - HFS+: the root folder's catalog key and its folder thread record in the
 *     catalog B-tree, kept on one consistent leaf node so fsck_hfs and macOS
 *     accept the volume. A journaled volume is changed only when its journal
 *     has no pending transactions; a mounted or inconsistent volume is refused.
 *
 * Usage:
 *   iridium-fatlabel get [DEVICE]
 *   iridium-fatlabel set LABEL [DEVICE]
 *   iridium-fatlabel name IPOD_NAME [DEVICE]   derive from NAME (FAT32: 11
 *                                               uppercase characters; HFS+: the
 *                                               name itself), then set it
 *   iridium-fatlabel derive IPOD_NAME          print the FAT32 label derived
 *                                               from the name
 *
 * DEVICE defaults to $IRIDIUM_FATLABEL_DEV, $IRIDIUM_VPOD_DEV, the output of
 * `podium-drive path`, or /dev/mmcblk1p2. DEVICE may be a bare volume or a
 * whole iPod disk with an MBR, GPT or Apple Partition Map partition table.
 * `set` and `name` print the label now on the volume.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fd = -1;

static void die(const char *msg)
{
    fprintf(stderr, "iridium-fatlabel: %s\n", msg);
    exit(1);
}

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | (uint32_t)p[3];
}
static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | (uint64_t)be32(p + 4);
}

static int read_at(uint64_t off, void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = pread(fd, (char *)buf + done, n - done, (off_t)(off + done));
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return 0;
        done += (size_t)r;
    }
    return 1;
}

static int write_at(uint64_t off, const void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = pwrite(fd, (const char *)buf + done, n - done, (off_t)(off + done));
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return 0;
        done += (size_t)r;
    }
    return 1;
}

/* The size of DEVICE when the system tells us; 0 means unknown. */
static uint64_t device_size(void)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return 0;
    if (S_ISREG(st.st_mode))
        return (uint64_t)st.st_size;
    off_t end = lseek(fd, 0, SEEK_END);
    if (end > 0) {
        (void)lseek(fd, 0, SEEK_SET);
        return (uint64_t)end;
    }
    return 0;
}

/* ---- volume discovery -------------------------------------------------- */

enum { FS_NONE = 0, FS_FAT32 = 1, FS_HFS = 2 };

static int fat32_boot_at(uint64_t base, uint8_t *boot, size_t bootsz)
{
    uint8_t b[512];
    if (!read_at(base, b, sizeof b))
        return 0;
    if (b[510] != 0x55 || b[511] != 0xAA || memcmp(b + 82, "FAT32", 5) != 0)
        return 0;
    uint16_t bps = le16(b + 11);
    uint8_t spc = b[13];
    if ((bps != 512 && bps != 4096) || spc == 0 || (spc & (spc - 1)) != 0)
        return 0;
    if (boot && bootsz >= bps) {
        memset(boot, 0, bootsz);
        if (!read_at(base, boot, bps))
            return 0;
    }
    return 1;
}

static int hfs_header_at(uint64_t base, uint8_t hdr[512])
{
    uint8_t h[512];
    if (!read_at(base + 1024, h, sizeof h))
        return 0;
    if (memcmp(h, "H+", 2) != 0 && memcmp(h, "HX", 2) != 0)
        return 0;
    if (hdr)
        memcpy(hdr, h, sizeof h);
    return 1;
}

/*
 * Find the data volume and its filesystem. A bare volume starts at offset 0;
 * otherwise look through the Apple Partition Map, GPT or MBR for an HFS+ or
 * FAT32 data partition. Returns the byte offset and sets *fs.
 */
static uint64_t find_volume(int *fs)
{
    uint8_t s0[512];
    *fs = FS_NONE;
    if (!read_at(0, s0, sizeof s0))
        die("cannot read the device");
    if (fat32_boot_at(0, NULL, 0)) {
        *fs = FS_FAT32;
        return 0;
    }
    if (hfs_header_at(0, NULL)) {
        *fs = FS_HFS;
        return 0;
    }

    uint64_t fat_base = UINT64_MAX;
    int have_fat = 0;

    /* Apple Partition Map: block 0 is ER, block 1 is the map entry. */
    if (memcmp(s0, "ER", 2) == 0) {
        uint16_t bs = be16(s0 + 2);
        if (bs < 512)
            bs = 512;
        uint8_t m[512];
        if (read_at(bs, m, sizeof m) && memcmp(m, "PM", 2) == 0) {
            uint32_t num = be32(m + 4);
            for (uint32_t i = 1; i <= num && i < 4096; i++) {
                uint8_t e[512];
                if (!read_at((uint64_t)i * bs, e, sizeof e))
                    break;
                char type[33];
                memcpy(type, e + 48, 32);
                type[32] = 0;
                uint32_t start = be32(e + 8);
                uint64_t base = (uint64_t)start * bs;
                if (strcmp(type, "Apple_HFS") == 0 || strcmp(type, "Apple_HFSX") == 0) {
                    if (hfs_header_at(base, NULL)) {
                        *fs = FS_HFS;
                        return base;
                    }
                } else if (strncmp(type, "DOS_FAT_32", 10) == 0 || strcmp(type, "Microsoft_FAT32") == 0) {
                    if (!have_fat && fat32_boot_at(base, NULL, 0)) {
                        fat_base = base;
                        have_fat = 1;
                    }
                }
            }
        }
    }

    /* GPT: protective MBR entry 0xEE, then a header at LBA 1. */
    if (s0[510] == 0x55 && s0[511] == 0xAA && s0[450] == 0xEE) {
        uint8_t g[512];
        if (read_at(512, g, sizeof g) && memcmp(g, "EFI PART", 8) == 0) {
            uint64_t lba = le64(g + 72);
            uint32_t num = le32(g + 80), sz = le32(g + 84);
            if (sz >= 128 && sz <= 4096 && num <= 4096) {
                static const uint8_t hfs_guid[16] = {
                    0x00, 0x53, 0x46, 0x48, 0x00, 0x00, 0xAA, 0x11,
                    0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC
                };
                static const uint8_t basic[16] = {
                    0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x44, 0x33,
                    0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
                };
                static const uint8_t basic_rev[16] = {
                    0xEB, 0xD0, 0xA0, 0xA2, 0xB9, 0xE5, 0x44, 0x33,
                    0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
                };
                for (uint32_t i = 0; i < num; i++) {
                    uint8_t e[128];
                    if (!read_at(lba * 512 + (uint64_t)i * sz, e, sizeof e))
                        break;
                    uint64_t base = le64(e + 32) * 512;
                    if (memcmp(e, hfs_guid, 16) == 0) {
                        if (hfs_header_at(base, NULL)) {
                            *fs = FS_HFS;
                            return base;
                        }
                    } else if ((memcmp(e, basic, 16) == 0 || memcmp(e, basic_rev, 16) == 0) &&
                               !have_fat && fat32_boot_at(base, NULL, 0)) {
                        fat_base = base;
                        have_fat = 1;
                    }
                }
            }
        }
    }

    /* MBR: four entries; check HFS+ and FAT32, in 512- or 4096-byte units. */
    if (s0[510] == 0x55 && s0[511] == 0xAA) {
        for (int i = 0; i < 4; i++) {
            const uint8_t *e = s0 + 446 + i * 16;
            uint8_t type = e[4];
            uint32_t lba = le32(e + 8);
            if (!lba)
                continue;
            uint64_t units[2] = { 512, 4096 };
            for (int u = 0; u < 2; u++) {
                uint64_t base = (uint64_t)lba * units[u];
                if (type == 0xAF) {
                    if (hfs_header_at(base, NULL)) {
                        *fs = FS_HFS;
                        return base;
                    }
                } else if (type == 0x0B || type == 0x0C) {
                    if (!have_fat && fat32_boot_at(base, NULL, 0)) {
                        fat_base = base;
                        have_fat = 1;
                    }
                }
            }
        }
    }

    if (have_fat) {
        *fs = FS_FAT32;
        return fat_base;
    }
    die("no FAT32 or HFS+ data volume found");
    return 0;
}

/* ---- FAT32 ------------------------------------------------------------- */

struct fat {
    uint64_t base;
    uint32_t bps, spc, reserved, nfats, fatsz, root_cluster, clusters;
    uint8_t boot[4096];
};

static void fat_open(struct fat *f, uint64_t base)
{
    memset(f, 0, sizeof *f);
    f->base = base;
    if (!fat32_boot_at(base, f->boot, sizeof f->boot))
        die("the volume is not FAT32");
    f->bps = le16(f->boot + 11);
    f->spc = f->boot[13];
    f->reserved = le16(f->boot + 14);
    f->nfats = f->boot[16];
    f->fatsz = le32(f->boot + 36);
    f->root_cluster = le32(f->boot + 44);
    uint32_t total = le32(f->boot + 32);
    uint32_t data_sec = total > f->reserved + f->nfats * f->fatsz
                      ? total - (f->reserved + f->nfats * f->fatsz) : 0;
    f->clusters = data_sec / f->spc;
    if (f->root_cluster < 2 || f->clusters < 2 || f->fatsz == 0)
        die("the FAT32 geometry is not usable");
}

static uint64_t cluster_off(const struct fat *f, uint32_t cl)
{
    uint64_t sec = (uint64_t)f->reserved + (uint64_t)f->nfats * f->fatsz +
                   (uint64_t)(cl - 2) * f->spc;
    return f->base + sec * f->bps;
}

static uint32_t fat_next(const struct fat *f, uint32_t cl)
{
    uint8_t e[4];
    uint64_t off = f->base + ((uint64_t)f->reserved * f->bps) +
                   (uint64_t)cl * 4;
    if (!read_at(off, e, sizeof e))
        return 0x0FFFFFF8u;
    return le32(e) & 0x0FFFFFFFu;
}

/* Find a root-directory volume-label entry. Returns 1 and its absolute byte
 * offset when one exists; else 0 and the offset of a free slot when *free_off
 * is nonzero. */
static int find_root_label(const struct fat *f, uint64_t *label_off,
                           uint64_t *free_off)
{
    uint32_t cl = f->root_cluster;
    *label_off = 0;
    *free_off = 0;
    size_t bytes = (size_t)f->spc * f->bps;
    uint8_t *buf = malloc(bytes);
    if (!buf)
        die("out of memory");
    for (uint32_t hops = 0; cl >= 2 && cl < f->clusters + 2 && hops < 65536; hops++) {
        uint64_t off = cluster_off(f, cl);
        if (!read_at(off, buf, bytes))
            break;
        for (size_t i = 0; i + 32 <= bytes; i += 32) {
            uint8_t *e = buf + i;
            if (e[0] == 0x00) {
                if (!*free_off)
                    *free_off = off + i;
                free(buf);
                return 0;
            }
            if (e[0] == 0xE5) {
                if (!*free_off)
                    *free_off = off + i;
                continue;
            }
            uint8_t attr = e[11];
            if ((attr & 0x0F) == 0x0F)       /* long name fragment */
                continue;
            if (attr & 0x08) {               /* volume label */
                *label_off = off + i;
                free(buf);
                return 1;
            }
        }
        uint32_t next = fat_next(f, cl);
        if (next >= 0x0FFFFFF8u || next < 2)
            break;
        cl = next;
    }
    free(buf);
    return 0;
}

static void label_to_83(const char *text, uint8_t out[11], int from_name)
{
    memset(out, ' ', 11);
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n < 11; p++) {
        unsigned char c = *p;
        if (c >= 'a' && c <= 'z')
            c = (unsigned char)(c - 'a' + 'A');
        int ok;
        if (from_name)
            ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '\'' || c == '-' || c == '_' || c == ' ';
        else
            ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 strchr(" !#$%&'()-@^_`{}~", c) != NULL;
        if (!ok)
            c = ' ';
        out[n++] = c;
    }
    /* Trim leading spaces by shifting the name left; FAT labels are not
     * allowed to start with a space. */
    size_t lead = 0;
    while (lead < n && out[lead] == ' ')
        lead++;
    if (lead) {
        memmove(out, out + lead, n - lead);
        memset(out + n - lead, ' ', 11 - (n - lead));
    }
    size_t end = 11;
    while (end && out[end - 1] == ' ')
        end--;
    if (end == 0) {
        memcpy(out, "IPOD       ", 11);
    } else {
        memset(out + end, ' ', 11 - end);
    }
}

static void print_label(const uint8_t raw[11])
{
    char s[12];
    memcpy(s, raw, 11);
    s[11] = 0;
    int end = 11;
    while (end > 0 && (s[end - 1] == ' ' || s[end - 1] == 0))
        s[--end] = 0;
    if (strcmp(s, "NO NAME") == 0)
        s[0] = 0;
    printf("%s\n", s);
}

static void fatlabel_get(uint64_t base)
{
    struct fat f;
    fat_open(&f, base);
    uint64_t label_off = 0, free_off = 0;
    uint8_t saved[32];
    if (find_root_label(&f, &label_off, &free_off) && label_off &&
        read_at(label_off, saved, 32)) {
        print_label(saved);
        return;
    }
    print_label(f.boot + 71);
}

static void fatlabel_set(uint64_t base, const char *text, int from_name)
{
    struct fat f;
    fat_open(&f, base);
    uint8_t label[11];
    label_to_83(text, label, from_name);

    /* Primary boot sector. */
    memcpy(f.boot + 71, label, 11);
    if (!write_at(f.base, f.boot, f.bps))
        die("cannot write the boot sector");

    /* Backup boot sector, when the BPB names one inside the reserved area. */
    uint16_t bk = le16(f.boot + 50);
    if (bk > 0 && bk < f.reserved) {
        uint8_t b2[4096];
        if (read_at(f.base + (uint64_t)bk * f.bps, b2, f.bps) &&
            b2[510] == 0x55 && b2[511] == 0xAA &&
            memcmp(b2 + 82, "FAT32", 5) == 0) {
            memcpy(b2 + 71, label, 11);
            if (!write_at(f.base + (uint64_t)bk * f.bps, b2, f.bps))
                die("cannot write the backup boot sector");
        }
    }

    /* Root directory volume-label entry. */
    uint64_t label_off = 0, free_off = 0;
    if (find_root_label(&f, &label_off, &free_off)) {
        if (!write_at(label_off, label, 11))
            die("cannot update the root volume label");
    } else if (free_off) {
        uint8_t e[32];
        memset(e, 0, sizeof e);
        memcpy(e, label, 11);
        e[11] = 0x08;                        /* ATTR_VOLUME_ID */
        if (!write_at(free_off, e, sizeof e))
            die("cannot add the root volume label");
    }
    if (fsync(fd) != 0)
        die("cannot flush the device");
}

/* ---- HFS+ -------------------------------------------------------------- */

#define HFS_ATTR_UNMOUNTED      (1u << 8)
#define HFS_ATTR_BOOT_INCONSIST  (1u << 11)
#define HFS_ATTR_JOURNALED      (1u << 13)
#define HFS_ATTR_INCONSISTENT   (1u << 14)

struct hfs {
    uint64_t base;
    uint32_t block_size;
    uint32_t total_blocks;
    uint64_t volume_bytes;
    uint64_t cat_logical;
    uint32_t cat_blocks;
    uint32_t cat_ext_start[8];
    uint32_t cat_ext_count[8];
    uint8_t header[512];
};

static void hfs_open(struct hfs *v, uint64_t base)
{
    memset(v, 0, sizeof *v);
    v->base = base;
    if (!hfs_header_at(base, v->header))
        die("the volume is not HFS+");
    if (be16(v->header + 2) != 4)
        die("unsupported HFS+ version");
    v->block_size = be32(v->header + 40);
    v->total_blocks = be32(v->header + 44);
    if (v->block_size < 512 || v->block_size > (1u << 20) ||
        (v->block_size & (v->block_size - 1)) != 0 || v->total_blocks == 0)
        die("the HFS+ geometry is not usable");
    v->volume_bytes = (uint64_t)v->block_size * v->total_blocks;
    if (v->volume_bytes < 4096)
        die("the HFS+ volume is too small");
    uint64_t dsize = device_size();
    if (dsize && base + v->volume_bytes > dsize)
        die("the HFS+ volume runs past the end of the device");
    uint8_t alt[512];
    if (!read_at(base + v->volume_bytes - 1024, alt, sizeof alt) ||
        (memcmp(alt, "H+", 2) != 0 && memcmp(alt, "HX", 2) != 0) ||
        be32(alt + 40) != v->block_size || be32(alt + 44) != v->total_blocks)
        die("the HFS+ alternate volume header is missing or does not match");

    const uint8_t *fork = v->header + 272;
    v->cat_logical = be64(fork);
    v->cat_blocks = be32(fork + 12);
    if (v->cat_logical < 4096 || v->cat_blocks == 0)
        die("the HFS+ catalog file is not usable");
    for (int i = 0; i < 8; i++) {
        uint32_t start = be32(fork + 16 + i * 8);
        uint32_t count = be32(fork + 20 + i * 8);
        v->cat_ext_start[i] = start;
        v->cat_ext_count[i] = count;
        if (count && ((uint64_t)start + count > v->total_blocks))
            die("the HFS+ catalog extents are outside the volume");
    }
}

/* Map a logical catalog-file byte offset to a disk offset and the bytes
 * available before the next extent (or the end of the file). */
static int hfs_cat_map(const struct hfs *v, uint64_t off, uint64_t *disk, size_t *chunk)
{
    if (off >= v->cat_logical)
        return 0;
    uint64_t pos = 0;
    for (int i = 0; i < 8; i++) {
        uint32_t start = v->cat_ext_start[i], count = v->cat_ext_count[i];
        if (!count)
            continue;
        uint64_t len = (uint64_t)count * v->block_size;
        if (off < pos + len) {
            uint64_t in = off - pos;
            *disk = v->base + (uint64_t)start * v->block_size + in;
            uint64_t left = len - in;
            if (left > v->cat_logical - off)
                left = v->cat_logical - off;
            *chunk = (size_t)left;
            return 1;
        }
        pos += len;
    }
    return 0;
}

static int hfs_cat_pread(const struct hfs *v, uint64_t off, void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        uint64_t disk;
        size_t chunk;
        if (!hfs_cat_map(v, off + done, &disk, &chunk))
            return 0;
        if (chunk > n - done)
            chunk = n - done;
        if (!read_at(disk, (char *)buf + done, chunk))
            return 0;
        done += chunk;
    }
    return 1;
}

static int hfs_cat_pwrite(const struct hfs *v, uint64_t off, const void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        uint64_t disk;
        size_t chunk;
        if (!hfs_cat_map(v, off + done, &disk, &chunk))
            return 0;
        if (chunk > n - done)
            chunk = n - done;
        if (!write_at(disk, (const char *)buf + done, chunk))
            return 0;
        done += chunk;
    }
    return 1;
}

/* Refuse writes that could damage a mounted, dirty or functionally broken
 * volume. A cleanly unmounted journaled volume with an empty journal is safe
 * to edit: the journal has no transactions for the host to replay. */
static void hfs_check_writable(const struct hfs *v)
{
    uint32_t attrs = be32(v->header + 4);
    if (!(attrs & HFS_ATTR_UNMOUNTED))
        die("HFS+ volume is not cleanly unmounted; eject it before changing the label");
    if (attrs & (HFS_ATTR_BOOT_INCONSIST | HFS_ATTR_INCONSISTENT))
        die("HFS+ volume is marked inconsistent; run fsck.hfsplus first");
    if (!(attrs & HFS_ATTR_JOURNALED))
        return;
    uint32_t jib_block = be32(v->header + 12);
    if (jib_block == 0 || jib_block >= v->total_blocks)
        die("HFS+ journal info block is invalid");
    uint8_t jib[64];
    if (!read_at(v->base + (uint64_t)jib_block * v->block_size, jib, sizeof jib))
        die("cannot read the HFS+ journal info block");
    uint32_t jflags = be32(jib);
    uint64_t joff = be64(jib + 36);
    uint64_t jsize = be64(jib + 44);
    if (jflags & 0x4u)              /* journal has not been initialized yet */
        return;
    if (!(jflags & 0x1u))
        die("HFS+ journal layout is not supported");
    if (jsize < 64 || joff > v->volume_bytes || v->volume_bytes - joff < 64)
        die("HFS+ journal location is invalid");
    uint8_t jh[32];
    if (!read_at(v->base + joff, jh, sizeof jh))
        die("cannot read the HFS+ journal header");
    if (le32(jh) != 0x4a4e4c78u || le32(jh + 4) != 0x12345678u)
        die("HFS+ journal header is not valid");
    uint64_t start = le64(jh + 8), end = le64(jh + 16);
    if (start != end)
        die("HFS+ journal has pending changes; mount and eject the volume on the Mac first");
}

static size_t utf8_decode(const unsigned char *s, uint32_t *cp)
{
    unsigned char c = s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if (c >= 0xC2 && c <= 0xDF) {
        if ((s[1] & 0xC0) != 0x80)
            return 0;
        *cp = (uint32_t)(c & 0x1F) << 6 | (s[1] & 0x3F);
        return 2;
    }
    if (c >= 0xE0 && c <= 0xEF) {
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80)
            return 0;
        if (c == 0xE0 && s[1] < 0xA0)
            return 0;
        if (c == 0xED && s[1] >= 0xA0)
            return 0;
        *cp = (uint32_t)(c & 0x0F) << 12 |
              (uint32_t)(s[1] & 0x3F) << 6 | (s[2] & 0x3F);
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 || (s[3] & 0xC0) != 0x80)
            return 0;
        if (c == 0xF0 && s[1] < 0x90)
            return 0;
        if (c == 0xF4 && s[1] >= 0x90)
            return 0;
        *cp = (uint32_t)(c & 0x07) << 18 |
              (uint32_t)(s[1] & 0x3F) << 12 |
              (uint32_t)(s[2] & 0x3F) << 6 | (s[3] & 0x3F);
        return 4;
    }
    return 0;
}

/* Encode a label as UTF-16BE units. HFS+ volume names cannot contain '/',
 * ':', control characters or NUL; those map to spaces, as the FAT writer does.
 * Leading and trailing spaces are removed; an empty result becomes IPOD. */
static void hfs_encode_label(const char *text, uint8_t out[510], uint16_t *out_units)
{
    uint16_t units[255];
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = 0;
        size_t used = utf8_decode(p, &cp);
        if (!used)
            die("the label is not valid UTF-8");
        p += used;
        if (cp < 0x20 || cp == 0x7F || cp == '/' || cp == ':')
            cp = ' ';
        if (cp <= 0xFFFF) {
            units[n++] = (uint16_t)cp;
        } else {
            cp -= 0x10000;
            units[n++] = (uint16_t)(0xD800 | (cp >> 10));
            units[n++] = (uint16_t)(0xDC00 | (cp & 0x3FF));
        }
        if (n > 255)
            die("HFS+ label is longer than 255 UTF-16 characters");
    }
    size_t first = 0, end = n;
    while (first < end && units[first] == ' ')
        first++;
    while (end > first && units[end - 1] == ' ')
        end--;
    n = end - first;
    if (n == 0) {
        static const char fallback[] = "IPOD";
        n = 4;
        for (size_t i = 0; i < n; i++)
            units[i] = (uint16_t)fallback[i];
        first = 0;
    }
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = (uint8_t)(units[first + i] >> 8);
        out[i * 2 + 1] = (uint8_t)(units[first + i] & 0xFF);
    }
    *out_units = (uint16_t)n;
}

static void utf8_put(char *out, size_t cap, size_t *at, uint32_t cp)
{
    if (*at + 4 >= cap)
        return;
    if (cp < 0x80) {
        out[(*at)++] = (char)cp;
    } else if (cp < 0x800) {
        out[(*at)++] = (char)(0xC0 | (cp >> 6));
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out[(*at)++] = (char)(0xE0 | (cp >> 12));
        out[(*at)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        out[(*at)++] = (char)(0xF0 | (cp >> 18));
        out[(*at)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[(*at)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    }
}

static void hfs_utf16_to_utf8(const uint8_t *be, uint16_t units, char *out, size_t cap)
{
    size_t at = 0;
    for (size_t i = 0; i < units; i++) {
        uint32_t u = be16(be + i * 2);
        if (u >= 0xD800 && u <= 0xDBFF && i + 1 < units) {
            uint32_t lo = be16(be + (i + 1) * 2);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                i++;
            } else {
                u = 0xFFFD;
            }
        } else if (u >= 0xD800 && u <= 0xDFFF) {
            u = 0xFFFD;
        }
        utf8_put(out, cap, &at, u);
    }
    out[at] = 0;
}

struct hfs_meta {
    uint32_t folder_node, thread_node;
    uint16_t folder_index, thread_index;
    uint16_t folder_units, thread_units;
    uint8_t folder_name[510], thread_name[510];
    uint16_t old_units;
    uint8_t old_name[510];
};

/* Parse one catalog leaf record. Returns 1 when it is well formed and gives
 * its key fields and record body offset. */
static int hfs_parse_key(const uint8_t *rec, size_t len, uint16_t *key_len,
                         uint32_t *parent, uint16_t *name_units,
                         const uint8_t **name, size_t *data_off)
{
    if (len < 8)
        return 0;
    uint16_t kl = be16(rec);
    if (kl < 6 || (size_t)kl + 2 > len)
        return 0;
    uint32_t pid = be32(rec + 2);
    uint16_t nu = be16(rec + 6);
    if (6u + 2u * nu != kl || (size_t)kl + 2 + 2 > len)
        return 0;
    *key_len = kl;
    *parent = pid;
    *name_units = nu;
    *name = rec + 8;
    *data_off = (size_t)kl + 2;
    return 1;
}

static void hfs_leaf_record(const uint8_t *node, size_t node_size, size_t num,
                            size_t i, size_t *off, size_t *len)
{
    size_t table_start = node_size - 2 * (num + 1);
    if (table_start < 14 || i >= num)
        die("the HFS+ catalog leaf node is not usable");
    size_t a = be16(node + node_size - 2 * (i + 1));
    size_t b = (i + 1 < num) ? be16(node + node_size - 2 * (i + 2))
                             : be16(node + node_size - 2 * (num + 1));
    if (a < 14 || b < a || b > table_start)
        die("the HFS+ catalog leaf node offsets are invalid");
    *off = a;
    *len = b - a;
}

static void hfs_leaf_check(const uint8_t *node, size_t node_size, size_t *num_out)
{
    if ((int8_t)node[8] != -1)
        die("the HFS+ catalog node is not a leaf");
    size_t num = be16(node + 10);
    if (num > (node_size - 14) / 8)
        die("the HFS+ catalog leaf node has too many records");
    /* Check every offset pair even when the caller only needs the root. */
    for (size_t i = 0; i < num; i++) {
        size_t off, len;
        hfs_leaf_record(node, node_size, num, i, &off, &len);
    }
    *num_out = num;
}

static void hfs_read_meta(const struct hfs *v, struct hfs_meta *m)
{
    memset(m, 0, sizeof *m);
    uint8_t head[64];
    if (!hfs_cat_pread(v, 0, head, sizeof head))
        die("cannot read the HFS+ catalog header node");
    if ((int8_t)head[8] != 1)
        die("the HFS+ catalog header node is not valid");
    size_t node_size = be16(head + 32);
    uint32_t first_leaf = be32(head + 24);
    uint32_t total_nodes = be32(head + 36);
    uint32_t leaf_records = be32(head + 20);
    if (node_size < 512 || node_size > 65536 ||
        (node_size & (node_size - 1)) != 0 || first_leaf == 0 ||
        first_leaf >= total_nodes || leaf_records < 2 ||
        (uint64_t)node_size > v->cat_logical)
        die("the HFS+ catalog B-tree header is not usable");

    uint32_t node_num = first_leaf;
    int have_folder = 0, have_thread = 0;
    for (uint32_t hops = 0; node_num != 0 && node_num < total_nodes && hops < 65536; hops++) {
        uint8_t *node = malloc(node_size);
        if (!node)
            die("out of memory");
        if (!hfs_cat_pread(v, (uint64_t)node_num * node_size, node, node_size))
            die("cannot read an HFS+ catalog leaf node");
        size_t num = 0;
        hfs_leaf_check(node, node_size, &num);
        for (size_t i = 0; i < num; i++) {
            size_t off, len;
            hfs_leaf_record(node, node_size, num, i, &off, &len);
            const uint8_t *rec = node + off;
            uint16_t kl, nu;
            uint32_t pid;
            const uint8_t *name;
            size_t doff;
            if (node_size - off < len || off + len > node_size)
                die("the HFS+ catalog leaf record is outside its node");
            if (!hfs_parse_key(rec, len, &kl, &pid, &nu, &name, &doff))
                continue;
            if (doff + 2 > len)
                continue;
            uint16_t rt = be16(rec + doff);
            if (pid == 1 && rt == 1) {
                if (doff + 88 > len || be32(rec + doff + 8) != 2)
                    continue;
                if (have_folder)
                    die("the HFS+ catalog has more than one root folder record");
                if (nu > 255)
                    die("the HFS+ root folder name is too long");
                m->folder_node = node_num;
                m->folder_index = (uint16_t)i;
                m->folder_units = nu;
                memcpy(m->folder_name, name, (size_t)nu * 2);
                have_folder = 1;
            } else if (pid == 2 && rt == 3 && nu == 0) {
                if (doff + 10 > len)
                    continue;
                uint32_t body_parent = be32(rec + doff + 4);
                uint16_t body_units = be16(rec + doff + 8);
                if (body_parent != 1 || doff + 10 + (size_t)body_units * 2 > len)
                    continue;
                if (have_thread)
                    die("the HFS+ catalog has more than one root folder thread");
                if (body_units > 255)
                    die("the HFS+ root folder name is too long");
                m->thread_node = node_num;
                m->thread_index = (uint16_t)i;
                m->thread_units = body_units;
                memcpy(m->thread_name, rec + doff + 10, (size_t)body_units * 2);
                have_thread = 1;
            }
        }
        free(node);
        if (have_folder && have_thread)
            break;
        uint8_t link[4];
        if (!hfs_cat_pread(v, (uint64_t)node_num * node_size, link, sizeof link))
            die("cannot read the next HFS+ catalog leaf link");
        uint32_t next = be32(link);
        if (next == node_num)
            break;
        node_num = next;
    }
    if (!have_folder || !have_thread)
        die("the HFS+ root folder record was not found in the catalog");
    if (m->folder_units != m->thread_units ||
        memcmp(m->folder_name, m->thread_name, (size_t)m->folder_units * 2) != 0)
        die("the HFS+ catalog root name and thread disagree; run fsck.hfsplus");
    m->old_units = m->folder_units;
    memcpy(m->old_name, m->folder_name, (size_t)m->old_units * 2);
}

static void hfs_get(uint64_t base)
{
    struct hfs v;
    hfs_open(&v, base);
    struct hfs_meta m;
    hfs_read_meta(&v, &m);
    char label[1024];
    hfs_utf16_to_utf8(m.old_name, m.old_units, label, sizeof label);
    printf("%s\n", label);
}

static void hfs_patch_node(const struct hfs *v, const struct hfs_meta *m,
                           uint32_t node_num, size_t node_size,
                           const uint8_t *new_name, uint16_t new_units,
                           uint8_t **out_buf)
{
    uint8_t *old = malloc(node_size);
    if (!old)
        die("out of memory");
    if (!hfs_cat_pread(v, (uint64_t)node_num * node_size, old, node_size))
        die("cannot read the HFS+ catalog leaf node");
    size_t num = 0;
    hfs_leaf_check(old, node_size, &num);

    struct rec { uint8_t *p; size_t n; } *rs = calloc(num ? num : 1, sizeof *rs);
    if (!rs)
        die("out of memory");
    for (size_t i = 0; i < num; i++) {
        size_t off, len;
        hfs_leaf_record(old, node_size, num, i, &off, &len);
        rs[i].p = malloc(len ? len : 1);
        if (!rs[i].p)
            die("out of memory");
        memcpy(rs[i].p, old + off, len);
        rs[i].n = len;
    }
    free(old);

    int replaced = 0;
    if (m->folder_node == node_num) {
        size_t idx = m->folder_index;
        if (idx >= num)
            die("the HFS+ root folder record moved; run fsck.hfsplus");
        uint16_t kl, nu;
        uint32_t pid;
        const uint8_t *name;
        size_t doff;
        if (!hfs_parse_key(rs[idx].p, rs[idx].n, &kl, &pid, &nu, &name, &doff) ||
            pid != 1 || be16(rs[idx].p + doff) != 1 || nu != m->old_units ||
            memcmp(name, m->old_name, (size_t)nu * 2) != 0 || doff + 88 > rs[idx].n)
            die("the HFS+ root folder record does not match; run fsck.hfsplus");
        size_t body_len = rs[idx].n - doff;
        size_t key_bytes = 8 + (size_t)new_units * 2;
        size_t nlen = key_bytes + body_len;
        uint8_t *nr = malloc(nlen);
        if (!nr)
            die("out of memory");
        uint16_t klen = (uint16_t)(6 + new_units * 2);
        nr[0] = (uint8_t)(klen >> 8);
        nr[1] = (uint8_t)klen;
        nr[2] = 0; nr[3] = 0; nr[4] = 0; nr[5] = 1;       /* parentID 1 */
        nr[6] = (uint8_t)(new_units >> 8);
        nr[7] = (uint8_t)new_units;
        memcpy(nr + 8, new_name, (size_t)new_units * 2);
        memcpy(nr + key_bytes, rs[idx].p + doff, body_len);
        free(rs[idx].p);
        rs[idx].p = nr;
        rs[idx].n = nlen;
        replaced = 1;
    }
    if (m->thread_node == node_num) {
        size_t idx = m->thread_index;
        if (idx >= num)
            die("the HFS+ root folder thread moved; run fsck.hfsplus");
        uint16_t kl, nu;
        uint32_t pid;
        const uint8_t *name;
        size_t doff;
        if (!hfs_parse_key(rs[idx].p, rs[idx].n, &kl, &pid, &nu, &name, &doff) ||
            pid != 2 || be16(rs[idx].p + doff) != 3 || nu != 0 ||
            doff + 10 > rs[idx].n)
            die("the HFS+ root folder thread does not match; run fsck.hfsplus");
        uint32_t body_parent = be32(rs[idx].p + doff + 4);
        uint16_t body_units = be16(rs[idx].p + doff + 8);
        if (body_parent != 1 || body_units != m->old_units ||
            doff + 10 + (size_t)body_units * 2 > rs[idx].n ||
            memcmp(rs[idx].p + doff + 10, m->old_name, (size_t)body_units * 2) != 0)
            die("the HFS+ root folder thread name does not match; run fsck.hfsplus");
        size_t key_bytes = doff;
        size_t old_tail = rs[idx].n - (doff + 10 + (size_t)body_units * 2);
        size_t nlen = key_bytes + 10 + (size_t)new_units * 2 + old_tail;
        uint8_t *nr = malloc(nlen);
        if (!nr)
            die("out of memory");
        memcpy(nr, rs[idx].p, key_bytes + 8);
        nr[key_bytes + 8] = (uint8_t)(new_units >> 8);
        nr[key_bytes + 9] = (uint8_t)new_units;
        memcpy(nr + key_bytes + 10, new_name, (size_t)new_units * 2);
        if (old_tail)
            memcpy(nr + key_bytes + 10 + (size_t)new_units * 2,
                   rs[idx].p + doff + 10 + (size_t)body_units * 2, old_tail);
        free(rs[idx].p);
        rs[idx].p = nr;
        rs[idx].n = nlen;
        replaced = 1;
    }
    if (!replaced)
        die("the HFS+ root folder record is not in its expected leaf node");

    size_t total = 14;
    for (size_t i = 0; i < num; i++)
        total += rs[i].n;
    size_t table_start = node_size - 2 * (num + 1);
    if (total > table_start)
        die("not enough free space in the HFS+ catalog leaf node for the new label");

    uint8_t *out = calloc(1, node_size);
    if (!out)
        die("out of memory");
    uint8_t desc[14];
    if (!hfs_cat_pread(v, (uint64_t)node_num * node_size, desc, sizeof desc))
        die("cannot read the HFS+ catalog node descriptor");
    memcpy(out, desc, sizeof desc);
    size_t pos = 14;
    for (size_t i = 0; i < num; i++) {
        size_t off = pos;
        memcpy(out + pos, rs[i].p, rs[i].n);
        pos += rs[i].n;
        out[node_size - 2 * (i + 1)] = (uint8_t)(off >> 8);
        out[node_size - 2 * (i + 1) + 1] = (uint8_t)off;
    }
    out[node_size - 2 * (num + 1)] = (uint8_t)(pos >> 8);
    out[node_size - 2 * (num + 1) + 1] = (uint8_t)pos;
    for (size_t i = 0; i < num; i++)
        free(rs[i].p);
    free(rs);
    *out_buf = out;
}

static void hfs_set(uint64_t base, const char *text, int from_name)
{
    (void)from_name;
    struct hfs v;
    hfs_open(&v, base);
    hfs_check_writable(&v);
    struct hfs_meta m;
    hfs_read_meta(&v, &m);

    uint8_t new_name[510];
    uint16_t new_units = 0;
    hfs_encode_label(text, new_name, &new_units);
    if (new_units == 0 || new_units > 255)
        die("the HFS+ label is not usable");

    uint8_t head[64];
    if (!hfs_cat_pread(&v, 0, head, sizeof head))
        die("cannot read the HFS+ catalog header node");
    size_t node_size = be16(head + 32);

    uint32_t nodes[2];
    uint8_t *bufs[2] = { NULL, NULL };
    int nout = 0;
    uint32_t want[2] = { m.folder_node, m.thread_node };
    for (int i = 0; i < 2; i++) {
        int seen = 0;
        for (int j = 0; j < nout; j++)
            if (nodes[j] == want[i])
                seen = 1;
        if (seen)
            continue;
        nodes[nout] = want[i];
        hfs_patch_node(&v, &m, want[i], node_size, new_name, new_units, &bufs[nout]);
        nout++;
    }
    for (int i = 0; i < nout; i++) {
        if (!hfs_cat_pwrite(&v, (uint64_t)nodes[i] * node_size, bufs[i], node_size)) {
            for (int j = 0; j < nout; j++)
                free(bufs[j]);
            die("cannot write the HFS+ catalog leaf node");
        }
        free(bufs[i]);
    }
    if (fsync(fd) != 0)
        die("cannot flush the device");
    char label[1024];
    hfs_utf16_to_utf8(new_name, new_units, label, sizeof label);
    printf("%s\n", label);
}

/* ---- device and commands ---------------------------------------------- */

static char *find_device(void)
{
    const char *env = getenv("IRIDIUM_FATLABEL_DEV");
    if ((!env || !*env) && (env = getenv("IRIDIUM_VPOD_DEV")) && !*env)
        env = NULL;
    if (env && *env)
        return strdup(env);
    FILE *f = popen("/usr/bin/podium-drive path 2>/dev/null", "r");
    if (f) {
        char buf[512] = "";
        if (fgets(buf, sizeof buf, f)) {
            buf[strcspn(buf, "\r\n")] = 0;
            if (buf[0]) {
                pclose(f);
                return strdup(buf);
            }
        }
        pclose(f);
    }
    return strdup("/dev/mmcblk1p2");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr,
                "usage: iridium-fatlabel get [DEVICE]\n"
                "       iridium-fatlabel set LABEL [DEVICE]\n"
                "       iridium-fatlabel name NAME [DEVICE]\n"
                "       iridium-fatlabel derive NAME\n");
        return 2;
    }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "derive")) {
        if (argc < 3) {
            fprintf(stderr, "iridium-fatlabel: derive needs a name\n");
            return 2;
        }
        uint8_t label[11];
        label_to_83(argv[2], label, 1);
        print_label(label);
        return 0;
    }
    const char *value = NULL, *devarg = NULL;
    if (!strcmp(cmd, "get")) {
        if (argc >= 3 && argv[2][0])
            devarg = argv[2];
    } else if (!strcmp(cmd, "set") || !strcmp(cmd, "name")) {
        if (argc < 3 || !argv[2][0]) {
            fprintf(stderr, "iridium-fatlabel: %s needs a value\n", cmd);
            return 2;
        }
        value = argv[2];
        if (argc >= 4 && argv[3][0])
            devarg = argv[3];
    } else {
        fprintf(stderr, "iridium-fatlabel: unknown command: %s\n", cmd);
        return 2;
    }

    char *dev = devarg ? strdup(devarg) : find_device();
    int rdonly = !strcmp(cmd, "get");
    fd = open(dev, (rdonly ? O_RDONLY : O_RDWR) | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "iridium-fatlabel: cannot open %s: %s\n", dev, strerror(errno));
        free(dev);
        return 1;
    }
    int fs = FS_NONE;
    uint64_t base = find_volume(&fs);
    if (!strcmp(cmd, "get")) {
        if (fs == FS_HFS)
            hfs_get(base);
        else
            fatlabel_get(base);
    } else if (fs == FS_HFS) {
        hfs_set(base, value, !strcmp(cmd, "name"));
    } else {
        fatlabel_set(base, value, !strcmp(cmd, "name"));
        fatlabel_get(base);
    }
    close(fd);
    free(dev);
    return 0;
}
