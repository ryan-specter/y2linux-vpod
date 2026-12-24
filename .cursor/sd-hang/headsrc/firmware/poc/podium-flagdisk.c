/*
 * podium-flagdisk - read control flags from the vPod disk without mounting it.
 *
 * The iPod disk is a whole-disk MBR container; its FAT32 data volume starts at
 * a partition offset. The player kernel has no loop devices, and mounting a
 * block device with an offset makes mount ask for one, so the flag watcher
 * cannot use the kernel's FAT driver. This reads the MBR, the FAT32 boot
 * sector and the root directory directly, and prints the flag files it finds.
 *
 * It is deliberately read-only and never follows a file's data: a flag's
 * presence is the signal. Call it while the guest is not using the disk (for
 * example after USB disk mode has detached the mass-storage function).
 *
 * Usage: podium-flagdisk DEVICE
 * Output: ssh_no and/or ssh_usb_no, one per line, when present.
 * Exit: 0 when the FAT32 volume was read (even with no flags), 1 on error.
 */
#define _FILE_OFFSET_BITS 64

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Little-endian fields of the on-disk structures. */
static uint16_t le16(const unsigned char *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Read exactly len bytes at off; short reads and EINTR are retried. */
static int read_at(int fd, void *buf, size_t len, off_t off)
{
    unsigned char *p = buf;

    while (len) {
        ssize_t n = pread(fd, p, len, off);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += (size_t)n;
        off += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Does this 512-byte sector look like a FAT32 boot sector? */
static int looks_fat32(const unsigned char *s)
{
    uint16_t bps = le16(s + 11);
    unsigned spc = s[13];
    uint16_t reserved = le16(s + 14);
    unsigned nfats = s[16];
    uint32_t fat_sz = le32(s + 36);
    uint32_t root = le32(s + 44);

    if (s[0] != 0xeb && s[0] != 0xe9)
        return 0;
    if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096)
        return 0;
    if (!spc || (spc & (spc - 1)))
        return 0;
    if (!reserved || !nfats || !fat_sz || root < 2)
        return 0;
    return 1;
}

/*
 * Find the FAT32 volume: a bare FAT32 image starts at sector 0; a whole iPod
 * disk carries an MBR and the data volume is the FAT32 partition (type 0x0b
 * or 0x0c). The first matching partition wins.
 */
struct volume {
    off_t off;
    uint64_t size;
};

static int find_fat32(int fd, struct volume *v)
{
    unsigned char s[512];

    if (read_at(fd, s, sizeof(s), 0))
        return -1;
    if (looks_fat32(s)) {
        v->off = 0;
        v->size = 0;
        return 0;
    }
    if (s[510] == 0x55 && s[511] == 0xaa) {
        for (int i = 0; i < 4; i++) {
            const unsigned char *e = s + 446 + i * 16;
            unsigned type = e[4];
            uint32_t lba = le32(e + 8);
            uint32_t sectors = le32(e + 12);

            if ((type == 0x0b || type == 0x0c) && lba && sectors) {
                v->off = (off_t)lba * 512;
                v->size = (uint64_t)sectors * 512;
                return 0;
            }
        }
    }
    return -1;
}

/* Case-insensitive comparison of an assembled long name with an ASCII flag. */
static int lfn_is(const uint16_t *name, const char *want)
{
    size_t i;

    for (i = 0; want[i]; i++) {
        uint16_t c = name[i];

        if (c == 0 || c == 0xffff || c > 0x7f)
            return 0;
        char a = (char)c;
        char b = want[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z')
            b = (char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return name[i] == 0 || name[i] == 0xffff;
}

/* Compare an 11-byte short directory name, which is upper-case and padded. */
static int short_is(const unsigned char *e, const char *want)
{
    size_t n = strlen(want);

    if (n > 11)
        return 0;
    for (size_t i = 0; i < 11; i++) {
        unsigned char a = i < n ? (unsigned char)want[i] : (unsigned char)' ';
        unsigned char b = e[i];

        if (a >= 'A' && a <= 'Z')
            a = (unsigned char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z')
            b = (unsigned char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return 1;
}

/*
 * Walk the FAT32 root directory and note the flags. The root is a cluster
 * chain in the FAT; each directory block may hold long-name entries (UTF-16)
 * before the 8.3 entry they describe. Long names are needed for ssh_usb_no,
 * which does not fit the 8.3 field.
 *
 * Returns 0 when the volume was read, -1 on a malformed or unreadable volume.
 */
static int fat32_flags(int fd, const struct volume *v, int *no, int *usb)
{
    unsigned char boot[512];
    unsigned char *dir;
    uint16_t lfn[256];
    int lfn_active = 0;
    int rc = -1;

    if (read_at(fd, boot, sizeof(boot), v->off))
        return -1;
    if (!looks_fat32(boot)) {
        fprintf(stderr, "podium-flagdisk: not a FAT32 volume\n");
        return -1;
    }

    uint32_t bps = le16(boot + 11);
    uint32_t spc = boot[13];
    uint32_t reserved = le16(boot + 14);
    uint32_t nfats = boot[16];
    uint32_t fat_sz = le32(boot + 36);
    uint32_t root = le32(boot + 44);
    uint32_t total = le32(boot + 32);

    if (!total)
        total = le16(boot + 19);
    if (!bps || !spc || !reserved || !nfats || !fat_sz || root < 2)
        return -1;

    uint64_t fat_off = (uint64_t)v->off + (uint64_t)reserved * bps;
    uint64_t data_off = fat_off + (uint64_t)nfats * fat_sz * bps;
    uint64_t cluster_bytes = (uint64_t)spc * bps;
    uint64_t meta_sectors = (uint64_t)reserved + (uint64_t)nfats * fat_sz;
    uint64_t data_sectors = total > meta_sectors ? total - meta_sectors : 0;
    uint64_t max_clusters = data_sectors / spc;

    if (!max_clusters || cluster_bytes > 1024 * 1024)
        return -1;
    dir = malloc((size_t)cluster_bytes);
    if (!dir)
        return -1;

    uint32_t cluster = root;
    for (uint64_t n = 0; n < max_clusters; n++) {
        if (cluster < 2 || (uint64_t)(cluster - 2) >= max_clusters)
            break;
        uint64_t off = data_off + (uint64_t)(cluster - 2) * cluster_bytes;
        if (read_at(fd, dir, (size_t)cluster_bytes, (off_t)off))
            goto out;

        for (uint32_t o = 0; o + 32 <= cluster_bytes; o += 32) {
            const unsigned char *e = dir + o;
            unsigned attr;

            if (e[0] == 0x00) {       /* end of this directory */
                rc = 0;
                goto out;
            }
            if (e[0] == 0xe5) {       /* deleted entry */
                lfn_active = 0;
                continue;
            }
            attr = e[11];
            if (attr == 0x0f) {
                unsigned seq = e[0] & 0x1f;

                if (e[0] & 0x40) {    /* last fragment first */
                    lfn_active = 1;
                    for (int i = 0; i < 256; i++)
                        lfn[i] = 0xffff;
                }
                if (!lfn_active || seq < 1 || seq > 20)
                    continue;
                /* 13 UTF-16 characters per entry, at (seq-1)*13. The
                 * characters are not contiguous: five at bytes 1-10, six
                 * at 14-25, and two at 28-31 (the gaps hold the attribute,
                 * checksum and first-cluster fields). */
                for (int i = 0; i < 13; i++) {
                    unsigned pos = (seq - 1) * 13 + (unsigned)i;
                    unsigned o = i < 5 ? 1 + 2 * i
                               : i < 11 ? 14 + 2 * (i - 5)
                               : 28 + 2 * (i - 11);
                    uint16_t c = (uint16_t)(e[o] | (e[o + 1] << 8));
                    if (pos < 256)
                        lfn[pos] = c;
                }
                continue;
            }
            if (attr & 0x08) {        /* volume label */
                lfn_active = 0;
                continue;
            }
            if (!(attr & 0x10)) {     /* a file, not a directory */
                if (lfn_active && lfn_is(lfn, "ssh_no"))
                    *no = 1;
                if (lfn_active && lfn_is(lfn, "ssh_usb_no"))
                    *usb = 1;
                if (short_is(e, "SSH_NO"))
                    *no = 1;
                if (short_is(e, "SSH_USB_NO"))
                    *usb = 1;
            }
            lfn_active = 0;
        }

        /* Follow the root directory's cluster chain through the first FAT. */
        unsigned char f[4];
        if (read_at(fd, f, sizeof(f), (off_t)(fat_off + (uint64_t)cluster * 4)))
            goto out;
        uint32_t next = le32(f) & 0x0fffffff;
        if (next >= 0x0ffffff8) {
            rc = 0;                   /* end of chain */
            break;
        }
        if (next == 0 || next == 0x0ffffff7)
            break;
        cluster = next;
    }

out:
    free(dir);
    return rc;
}

int main(int argc, char **argv)
{
    struct volume v;
    int no = 0, usb = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: podium-flagdisk DEVICE\n");
        return 2;
    }
    int fd = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        perror(argv[1]);
        return 1;
    }
    if (find_fat32(fd, &v)) {
        fprintf(stderr, "podium-flagdisk: no FAT32 volume\n");
        close(fd);
        return 1;
    }
    if (fat32_flags(fd, &v, &no, &usb)) {
        fprintf(stderr, "podium-flagdisk: cannot read the FAT32 root\n");
        close(fd);
        return 1;
    }
    close(fd);
    if (no)
        puts("ssh_no");
    if (usb)
        puts("ssh_usb_no");
    return 0;
}
