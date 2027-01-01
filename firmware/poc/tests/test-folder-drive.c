/* Test the live folder-as-FAT32 drive: a folder is the iPod's disk, its
 * capacity/free space follow the host volume, and guest file writes
 * (modify, create, delete) persist back into host files and survive reopen. */
#define _GNU_SOURCE
#include "vdisk.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512u
#define PART_LBA 32768u
#define EOC 0x0fffffffu

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | ((uint32_t)rd16(p + 2) << 16); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static struct {
    uint32_t vol_sectors, spc, fat_sectors, reserved, nfats;
    uint64_t data_lba;
    int fat1_lba;
} geo;

static void read_sector(uint64_t lba, uint8_t *buf) { vdisk_read(lba, 1, buf); }

static void write_sector(uint64_t lba, const uint8_t *buf) {
    assert(vdisk_write(lba, 1, buf) == 0);
}

static void read_geo(void) {
    uint8_t mbr[SECTOR], boot[SECTOR];
    read_sector(0, mbr);
    assert(mbr[510] == 0x55 && mbr[511] == 0xaa);
    assert(mbr[0x1ce + 4] == 0x0b);
    assert(rd32(mbr + 0x1ce + 8) == PART_LBA);
    read_sector(PART_LBA, boot);
    assert(rd16(boot + 11) == SECTOR);
    geo.spc = boot[13];
    geo.reserved = rd16(boot + 14);
    geo.nfats = boot[16];
    geo.vol_sectors = rd32(boot + 32);
    geo.fat_sectors = rd32(boot + 36);
    assert(memcmp(boot + 82, "FAT32", 5) == 0);
    geo.fat1_lba = PART_LBA + geo.reserved;
    geo.data_lba = (uint64_t)PART_LBA + geo.reserved + geo.nfats * geo.fat_sectors;
    printf("geo: spc %u reserved %u nfats %u fat_sectors %u vol_sectors %u data_lba %llu\n",
           geo.spc, geo.reserved, geo.nfats, geo.fat_sectors, geo.vol_sectors,
           (unsigned long long)geo.data_lba);
}

static uint32_t fat_get(uint32_t c) {
    uint8_t sec[SECTOR];
    uint32_t byte = c * 4, fsec = byte / SECTOR;
    assert(fsec < geo.fat_sectors);
    read_sector((uint64_t)geo.fat1_lba + fsec, sec);
    return rd32(sec + byte % SECTOR) & 0x0fffffffu;
}

static void fat_set(uint32_t c, uint32_t val) {
    uint8_t sec[SECTOR];
    uint32_t byte = c * 4, fsec = byte / SECTOR, off = byte % SECTOR;
    for (uint32_t f = 0; f < geo.nfats; f++) {
        uint64_t lba = (uint64_t)geo.fat1_lba + (uint64_t)f * geo.fat_sectors + fsec;
        read_sector(lba, sec);
        put32(sec + off, val & 0x0fffffffu);
        write_sector(lba, sec);
    }
}

static uint64_t cluster_lba(uint32_t c) { return geo.data_lba + (uint64_t)(c - 2) * geo.spc; }

static uint32_t find_free_cluster(void) {
    for (uint32_t c = 4; c < 200000; c++) {
        if (c / (SECTOR / 4) >= geo.fat_sectors) break;
        if (fat_get(c) == 0) return c;
    }
    assert(0 && "no free cluster");
    return 0;
}

static uint32_t find_dir_entry(uint32_t cluster, const char name11[11], uint32_t *start, uint32_t *size, int *found) {
    uint8_t sec[SECTOR];
    for (uint32_t s = 0; s < geo.spc; s++) {
        read_sector(cluster_lba(cluster) + s, sec);
        for (uint32_t off = 0; off + 32 <= SECTOR; off += 32) {
            uint8_t *e = sec + off;
            if (e[0] == 0x00) { *found = 0; return off; }
            if (e[0] == 0xe5 || e[11] == 0x0f || (e[11] & 0x08)) continue;
            if (!memcmp(e, name11, 11)) {
                *start = ((uint32_t)rd16(e + 20) << 16) | rd16(e + 26);
                *size = rd32(e + 28);
                *found = 1;
                return off;
            }
        }
    }
    return 0;
}

static void put_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(data, 1, len, f) == len);
    assert(fclose(f) == 0);
}

static char *read_host_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    struct stat st;
    assert(fstat(fileno(f), &st) == 0);
    char *buf = malloc((size_t)st.st_size + 1);
    assert(buf != NULL);
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    buf[n] = 0;
    *len_out = n;
    return buf;
}

/* Make a scratch folder below $TMPDIR or /tmp, so the test can run on a card. */
static void make_base(char *base, size_t n, const char *pattern) {
    const char *tmp = getenv("TMPDIR");
    snprintf(base, n, "%s/%s", tmp && *tmp ? tmp : "/tmp", pattern);
    assert(mkdtemp(base) != NULL);
}

/* Whether the scratch folder is on FAT, which has no sparse files, no file
 * modes and no backslash in a name. */
static int on_fat(void) {
    char base[256], path[300];
    make_base(base, sizeof base, "vpod-folder-probe-XXXXXX");
    snprintf(path, sizeof path, "%s/x\\y", base);
    int fd = open(path, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) { close(fd); unlink(path); }
    rmdir(base);
    return fd < 0;
}

static void test_video_512(void) {
    char base[256];
    make_base(base, sizeof base, "vpod-folder-test-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    char root[512], fw[512], path[600];
    snprintf(root, sizeof root, "%s/card", base);
    assert(mkdir(root, 0755) == 0);
    snprintf(path, sizeof path, "%s/iPod_Control", root);
    assert(mkdir(path, 0755) == 0);
    snprintf(path, sizeof path, "%s/iPod_Control/Music", root);
    assert(mkdir(path, 0755) == 0);
    snprintf(path, sizeof path, "%s/hello.txt", root);
    put_file(path, "hello folder\n", 13);
    snprintf(path, sizeof path, "%s/iPod_Control/note.txt", root);
    put_file(path, "nested original\n", 16);
    snprintf(fw, sizeof fw, "%s/fw.bin", base);
    put_file(fw, "firmware", 8);

    struct vdisk_config cfg = { root, fw, NULL, NULL, 64ull << 20, 20ull << 20, 0 };
    assert(vdisk_open(&cfg) == 0);
    assert(vdisk_active() && vdisk_live());
    read_geo();
    assert(geo.data_lba > 0 && geo.fat_sectors > 0);
    printf("open: %llu MB, layout %08x\n", (unsigned long long)(vdisk_sectors() >> 11), vdisk_layout_id());

    uint32_t hello_start = 0, hello_size = 0;
    int found = 0;
    find_dir_entry(2, "HELLO   TXT", &hello_start, &hello_size, &found);
    if (!found) {
        /* The long-name file's SFN is HELLO~1.TXT. */
        find_dir_entry(2, "HELLO~1 TXT", &hello_start, &hello_size, &found);
    }
    assert(found && hello_start >= 3 && hello_size == 13);
    printf("hello: cluster %u size %u\n", hello_start, hello_size);

    /* 1. Modify an existing file's data sector. */
    uint8_t sec[SECTOR];
    read_sector(cluster_lba(hello_start), sec);
    memcpy(sec, "HELLO FOLDER\n", 13);
    write_sector(cluster_lba(hello_start), sec);
    assert(vdisk_dirty());
    assert(vdisk_flush() == 0);
    assert(!vdisk_dirty());
    size_t hlen = 0;
    snprintf(path, sizeof path, "%s/hello.txt", root);
    char *host = read_host_file(path, &hlen);
    assert(host && hlen == 13 && !memcmp(host, "HELLO FOLDER\n", 13));
    free(host);
    read_sector(cluster_lba(hello_start), sec);
    assert(!memcmp(sec, "HELLO FOLDER\n", 13));           /* live read after overlay drop */
    printf("modify: persisted and live read ok\n");

    /* 2. Create NEW.TXT from guest FAT + directory + data writes. */
    uint32_t c_new = find_free_cluster();
    assert(c_new >= 4);
    const char *new_data = "new file from guest\n";
    size_t ndlen = strlen(new_data);
    assert(ndlen <= SECTOR);
    memset(sec, 0, sizeof sec);
    memcpy(sec, new_data, ndlen);
    write_sector(cluster_lba(c_new), sec);
    fat_set(c_new, EOC);
    uint8_t rootsec[SECTOR];
    read_sector(cluster_lba(2), rootsec);
    uint32_t slot = SECTOR;
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32)
        if (rootsec[off] == 0x00) { slot = off; break; }
    assert(slot < SECTOR);
    uint8_t *ne = rootsec + slot;
    memset(ne, 0, 32);
    memcpy(ne, "NEW     TXT", 11);
    ne[11] = 0x20;
    put16(ne + 20, 0);
    put16(ne + 26, c_new & 0xffff);
    put32(ne + 28, (uint32_t)ndlen);
    write_sector(cluster_lba(2), rootsec);
    assert(vdisk_flush() == 0);
    snprintf(path, sizeof path, "%s/NEW.TXT", root);
    host = read_host_file(path, &hlen);
    assert(host && hlen == ndlen && !memcmp(host, new_data, ndlen));
    free(host);
    read_sector(cluster_lba(c_new), sec);
    assert(!memcmp(sec, new_data, ndlen));               /* live run maps new file */
    printf("create: NEW.TXT persisted at host and readable live\n");

    /* 3. Delete NEW.TXT (mark entry deleted and free cluster). */
    read_sector(cluster_lba(2), rootsec);
    int found_new = 0;
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32) {
        uint8_t *e = rootsec + off;
        if (e[0] == 0x00) break;
        if (!memcmp(e, "NEW     TXT", 11)) {
            e[0] = 0xe5;
            found_new = 1;
            break;
        }
    }
    assert(found_new);
    write_sector(cluster_lba(2), rootsec);
    fat_set(c_new, 0);
    assert(vdisk_flush() == 0);
    snprintf(path, sizeof path, "%s/NEW.TXT", root);
    FILE *gone = fopen(path, "rb");
    assert(gone == NULL && errno == ENOENT);
    printf("delete: NEW.TXT removed from host folder\n");

    /* 4. Modify a nested file and reopen the folder to prove persistence. */
    uint32_t ic_start = 0, ic_size = 0;
    read_sector(cluster_lba(2), rootsec);
    found = 0;
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32) {
        uint8_t *e = rootsec + off;
        if (e[0] == 0x00) break;
        if (e[0] == 0xe5 || e[11] == 0x0f || (e[11] & 0x08)) continue;
        if (e[11] & 0x10) {
            ic_start = ((uint32_t)rd16(e + 20) << 16) | rd16(e + 26);
            ic_size = rd32(e + 28);
            found = 1;
            break;
        }
    }
    assert(found && ic_start >= 3);
    printf("iPod_Control dir: cluster %u (size %u)\n", ic_start, ic_size);
    /* Its host directory and nested file stayed intact. */
    snprintf(path, sizeof path, "%s/iPod_Control/note.txt", root);
    host = read_host_file(path, &hlen);
    assert(host && hlen == 16 && !memcmp(host, "nested original\n", 16));
    free(host);

    vdisk_close();
    vdisk_close();                                        /* idempotent close */
    assert(vdisk_open(&cfg) == 0);
    read_geo();
    /* Reopen sees NEW.TXT removed and hello.txt changed in the volume. */
    read_sector(cluster_lba(hello_start), sec);
    assert(!memcmp(sec, "HELLO FOLDER\n", 13));
    read_sector(geo.data_lba + (uint64_t)(2 - 2) * geo.spc, rootsec);
    int hello_count = 0;
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32) {
        uint8_t *e = rootsec + off;
        if (e[0] == 0x00) break;
        if (e[0] == 0xe5 || e[11] == 0x0f || (e[11] & 0x08)) continue;
        if (!(e[11] & 0x10) && !memcmp(e, "HELLO~1 TXT", 11)) hello_count++;
        if (!memcmp(e, "NEW     TXT", 11)) assert(0 && "deleted entry survived reopen");
    }
    assert(hello_count == 1);
    printf("reopen: host folder is the new disk layout, updates persisted\n");

    vdisk_close();
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    printf("test-folder-drive (512B Video): PASS\n");
}

/* ---------- 4096-byte Classic logical block mode ---------- */

static void test_classic_4k(void) {
    char base[256];
    make_base(base, sizeof base, "vpod-folder-4k-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    char root[512], fw[512], path[600];
    snprintf(root, sizeof root, "%s/card", base);
    assert(mkdir(root, 0755) == 0);
    snprintf(path, sizeof path, "%s/Notes", root);
    assert(mkdir(path, 0755) == 0);

    /* 5000-byte file spans two 4096-byte clusters (tests cross-boundary 512B ATA I/O). */
    uint8_t big[5000];
    for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)((i * 37u + 11u) & 0xffu);
    snprintf(path, sizeof path, "%s/BIG.BIN", root);
    put_file(path, (const char *)big, sizeof big);

    /* Fake Classic ]ih[ firmware image: 12 KiB (3 x 4096-byte blocks). */
    uint8_t fwbuf[12288];
    memset(fwbuf, 0, sizeof fwbuf);
    put32(fwbuf + 0x100, 0x5b68695du);                    /* ']ih[' */
    put32(fwbuf + 0x104, 0x4000u);
    for (size_t i = 0; i < 1024; i++) fwbuf[3584 + i] = (uint8_t)((i ^ 0x5au) & 0xffu);
    snprintf(fw, sizeof fw, "%s/classic-fw.bin", base);
    put_file(fw, (const char *)fwbuf, sizeof fwbuf);

    /* Verify env VPOD_MACHINE=classic auto-selects 4096-byte blocks when sector_size==0. */
    setenv("VPOD_MACHINE", "classic", 1);
    unsetenv("VDISK_SECTOR_SIZE");
    struct vdisk_config cfg = { root, fw, NULL, NULL, 512ull << 20, 380ull << 20, 0 };
    assert(vdisk_open(&cfg) == 0);
    assert(vdisk_active() && vdisk_live());

    /* 1. MBR in 4096-byte blocks: slot 0 = fw @ 63 cnt 3, slot 1 = FAT32 @ 67. */
    uint8_t sec[SECTOR], zero[SECTOR];
    memset(zero, 0, sizeof zero);
    read_sector(0, sec);
    assert(sec[510] == 0x55 && sec[511] == 0xaa);
    assert(sec[0x1be] == 0x80 && sec[0x1be + 4] == 0x00);
    assert(rd32(sec + 0x1be + 8) == 63u && rd32(sec + 0x1be + 12) == 3u);
    assert(sec[0x1ce + 4] == 0x0b);
    uint32_t part_blk = rd32(sec + 0x1ce + 8);
    uint32_t vol_blks = rd32(sec + 0x1ce + 12);
    assert(part_blk == 67u && vol_blks > 65541u);
    for (uint64_t a = 1; a < 8; a++) { read_sector(a, sec); assert(memcmp(sec, zero, SECTOR) == 0); }

    /* 2. Firmware partition at ATA LBA 63*8 = 504 + unaligned read across block 0->1 boundary. */
    read_sector(63u * 8u, sec);
    assert(rd32(sec + 0x100) == 0x5b68695du && rd32(sec + 0x104) == 0x4000u);
    uint8_t span[SECTOR * 2];
    vdisk_read(63u * 8u + 7u, 2u, span);
    assert(memcmp(span, fwbuf + 3584, sizeof span) == 0);

    /* 3. Presented partition table at block 66 (ATA LBA 528). */
    read_sector(66u * 8u, sec);
    assert(sec[510] == 0x55 && sec[511] == 0xaa);
    assert(sec[0x1be + 4] == 0x0b && rd32(sec + 0x1be + 8) == 1u && rd32(sec + 0x1be + 12) == vol_blks);
    read_sector(66u * 8u + 1u, sec);
    assert(memcmp(sec, zero, SECTOR) == 0);

    /* 4. FAT32 boot sector (block 67) + backup boot sector (block 67+6) + FSInfo (block 67+1). */
    uint64_t part_ata = (uint64_t)part_blk * 8u;
    read_sector(part_ata, sec);
    assert(rd16(sec + 11) == 4096u);
    uint32_t spc = sec[13], rsvd = rd16(sec + 14), nfats = sec[16], fat_blks = rd32(sec + 36);
    assert(spc >= 1 && spc <= 8 && rsvd == 32 && nfats == 2 && fat_blks > 0);
    assert(memcmp(sec + 0x34, "FAT", 3) == 0 && memcmp(sec + 82, "FAT32", 5) == 0);
    assert(sec[510] == 0x55 && sec[511] == 0xaa);
    read_sector(part_ata + 1u, sec);
    assert(memcmp(sec, zero, SECTOR) == 0);
    read_sector(part_ata + 6u * 8u, sec);                 /* backup boot sector */
    assert(rd16(sec + 11) == 4096u && memcmp(sec + 0x34, "FAT", 3) == 0);
    read_sector(part_ata + 1u * 8u, sec);                 /* FSInfo */
    assert(rd32(sec) == 0x41615252u && rd32(sec + 508) == 0xaa550000u);

    uint64_t fat1_ata = part_ata + (uint64_t)rsvd * 8u;
    uint64_t data_ata = fat1_ata + (uint64_t)nfats * fat_blks * 8u;
    uint32_t cl_ata = spc * 8u;
    printf("4k geo: part_blk=%u vol_blks=%u spc=%u fat_blks=%u data_ata=%llu\n",
           part_blk, vol_blks, spc, fat_blks, (unsigned long long)data_ata);

    /* 5. Find BIG.BIN in root dir (cluster 2) and test unaligned 512B read+write across 4096B boundary. */
    uint32_t big_cl = 0, big_sz = 0;
    read_sector(data_ata, sec);
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32) {
        if (sec[off] == 0x00) break;
        if (!memcmp(sec + off, "BIG     BIN", 11)) {
            big_cl = ((uint32_t)rd16(sec + off + 20) << 16) | rd16(sec + off + 26);
            big_sz = rd32(sec + off + 28);
            break;
        }
    }
    assert(big_cl >= 3 && big_sz == sizeof big);
    uint64_t big_ata = data_ata + (uint64_t)(big_cl - 2) * cl_ata;
    vdisk_read(big_ata + 7u, 2u, span);                   /* bytes 3584..4607 crossing 4096B boundary */
    assert(memcmp(span, big + 3584, sizeof span) == 0);

    for (size_t i = 0; i < sizeof span; i++) span[i] ^= 0xa5u;
    assert(vdisk_write(big_ata + 7u, 2u, span) == 0);
    assert(vdisk_dirty());
    assert(vdisk_flush() == 0);
    assert(!vdisk_dirty());
    size_t hlen = 0;
    snprintf(path, sizeof path, "%s/BIG.BIN", root);
    char *host = read_host_file(path, &hlen);
    assert(host && hlen == sizeof big && memcmp(host + 3584, span, sizeof span) == 0);
    free(host);
    uint8_t check_span[SECTOR * 2];
    vdisk_read(big_ata + 7u, 2u, check_span);
    assert(memcmp(check_span, span, sizeof span) == 0);

    /* 6. Create NEW4K.TXT via FAT/dir writes in 4096B mode, flush, delete, flush, reopen. */
    uint32_t c_new = 0;
    for (uint32_t c = 4; c < 200000; c++) {
        if ((c * 4) / SECTOR >= fat_blks * 8u) break;
        uint8_t fsec[SECTOR];
        read_sector(fat1_ata + (c * 4) / SECTOR, fsec);
        if ((rd32(fsec + (c * 4) % SECTOR) & 0x0fffffffu) == 0) { c_new = c; break; }
    }
    assert(c_new >= 4);
    const char *msg = "classic 4k guest file\n";
    memset(sec, 0, sizeof sec);
    memcpy(sec, msg, strlen(msg));
    write_sector(data_ata + (uint64_t)(c_new - 2) * cl_ata, sec);
    for (uint32_t f = 0; f < nfats; f++) {
        uint64_t flba = fat1_ata + (uint64_t)f * fat_blks * 8u + (c_new * 4) / SECTOR;
        read_sector(flba, sec);
        put32(sec + (c_new * 4) % SECTOR, EOC);
        write_sector(flba, sec);
    }
    read_sector(data_ata, sec);
    uint32_t slot = SECTOR;
    for (uint32_t off = 0; off + 32 <= SECTOR; off += 32)
        if (sec[off] == 0x00) { slot = off; break; }
    assert(slot < SECTOR);
    memset(sec + slot, 0, 32);
    memcpy(sec + slot, "NEW4K   TXT", 11);
    sec[slot + 11] = 0x20;
    put16(sec + slot + 26, c_new & 0xffffu);
    put32(sec + slot + 28, (uint32_t)strlen(msg));
    write_sector(data_ata, sec);
    assert(vdisk_flush() == 0);

    snprintf(path, sizeof path, "%s/NEW4K.TXT", root);
    host = read_host_file(path, &hlen);
    assert(host && hlen == strlen(msg) && memcmp(host, msg, strlen(msg)) == 0);
    free(host);

    /* Delete NEW4K.TXT and verify across reopen with explicit cfg.sector_size = 4096. */
    read_sector(data_ata, sec);
    sec[slot] = 0xe5;
    write_sector(data_ata, sec);
    for (uint32_t f = 0; f < nfats; f++) {
        uint64_t flba = fat1_ata + (uint64_t)f * fat_blks * 8u + (c_new * 4) / SECTOR;
        read_sector(flba, sec);
        put32(sec + (c_new * 4) % SECTOR, 0);
        write_sector(flba, sec);
    }
    assert(vdisk_flush() == 0);
    assert(access(path, F_OK) != 0);

    vdisk_close();
    unsetenv("VPOD_MACHINE");
    cfg.sector_size = 4096;
    assert(vdisk_open(&cfg) == 0);
    vdisk_read(big_ata + 7u, 2u, check_span);
    assert(memcmp(check_span, span, sizeof span) == 0);
    vdisk_close();

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    printf("test-folder-drive (4096B Classic): PASS\n");
}

static void test_host_free_space(void) {
    char base[256];
    make_base(base, sizeof base, "vpod-folder-free-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    setenv("VPOD_MACHINE", "classic", 1);
    unsetenv("VDISK_SECTOR_SIZE");
    char root[512];
    snprintf(root, sizeof root, "%s/card", base);
    assert(mkdir(root, 0755) == 0);

    /* 233 GiB host volume with 3 GiB free (< 1/64 of disk, previously truncated to 0!). */
    const uint64_t cases[2][2] = {
        { 233ULL << 30, 3ULL << 30 },
        { 233ULL << 30, (9ULL << 30) + (100ULL << 20) },
    };
    for (int i = 0; i < 2; i++) {
        struct vdisk_config cfg = { root, NULL, NULL, NULL, cases[i][0], cases[i][1], 4096 };
        assert(vdisk_open(&cfg) == 0);
        uint8_t mbr[SECTOR], boot[SECTOR], fsinfo[SECTOR];
        read_sector(0, mbr);
        uint32_t part_blk = rd32(mbr + 0x1ce + 8);
        read_sector((uint64_t)part_blk * 8u, boot);
        uint32_t spc = boot[13];
        uint32_t lsec = rd16(boot + 11);
        assert(lsec == 4096u);
        read_sector((uint64_t)(part_blk + 1u) * 8u, fsinfo);
        assert(rd32(fsinfo) == 0x41615252u);
        uint64_t free_bytes = (uint64_t)rd32(fsinfo + 488) * spc * lsec;
        assert(free_bytes > 0);
        assert(free_bytes <= cases[i][1]);
        assert(cases[i][1] - free_bytes < (16ULL << 20));
        printf("free-space case %d: want %llu MB, fsinfo %llu MB\n",
               i, (unsigned long long)(cases[i][1] >> 20), (unsigned long long)(free_bytes >> 20));
        vdisk_close();
    }

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    unsetenv("VPOD_MACHINE");
    printf("test-folder-drive (host free space): PASS\n");
}

/* A flush must leave the FAT as the guest wrote it, also when the files span
 * more FAT sectors than the 64 that vdisk.c caches (over 256 MiB of files). */
static void test_fat_survives_flush(void) {
    if (on_fat()) { printf("test-folder-drive (FAT after flush): skipped, no sparse files\n"); return; }
    char base[256];
    make_base(base, sizeof base, "vpod-folder-fat-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    char root[512], path[600];
    snprintf(root, sizeof root, "%s/card", base);
    assert(mkdir(root, 0755) == 0);
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s/F%d.BIN", root, i);
        put_file(path, "x", 1);
        assert(truncate(path, 100 << 20) == 0);           /* sparse: 400 MiB, 100 FAT sectors */
    }
    struct vdisk_config cfg = { root, NULL, NULL, NULL, 64ull << 30, 4ull << 30, 4096 };
    assert(vdisk_open(&cfg) == 0);
    uint8_t sec[SECTOR];
    read_sector(0, sec);
    uint64_t part = (uint64_t)rd32(sec + 0x1ce + 8) * 8u;
    read_sector(part, sec);
    uint64_t fat = part + 32u * 8u, data = fat + 2u * (uint64_t)rd32(sec + 36) * 8u;
    static uint8_t before[128 * SECTOR], after[128 * SECTOR];
    vdisk_read(fat, 128, before);
    read_sector(data, sec);
    write_sector(data, sec);
    assert(vdisk_flush() == 0);
    vdisk_read(fat, 128, after);
    assert(!memcmp(before, after, sizeof before));
    vdisk_close();
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    printf("test-folder-drive (FAT after flush): PASS\n");
}

static char safe_root[512];

/* Host path of `name` in the folder of test_safe_writeback(). */
static const char *at(const char *name) {
    static char path[4][900];
    static int k;
    k = (k + 1) % 4;
    snprintf(path[k], sizeof path[k], "%s/%s", safe_root, name);
    return path[k];
}

/* Fail unless host file `name` holds `want`, or is absent when want is NULL. */
static void expect_host(const char *name, const char *want) {
    size_t len = 0;
    char *got = read_host_file(at(name), &len);
    if (want ? !got || strcmp(got, want) : got != NULL) {
        fprintf(stderr, "%s: got '%s', want '%s'\n", name, got ? got : "(none)", want ? want : "(none)");
        assert(0);
    }
    free(got);
}

/* First cluster of the 8.3 entry `name11` in folder `dir`. */
static uint32_t start_of(uint32_t dir, const char name11[11]) {
    uint32_t start = 0, size = 0;
    int found = 0;
    find_dir_entry(dir, name11, &start, &size, &found);
    assert(found);
    return start;
}

/* Give an entry another 8.3 name, or delete it when `to` is NULL. */
static void guest_rename(uint32_t dir, const char from[11], const char *to) {
    uint8_t sec[SECTOR];
    for (uint32_t s = 0; s < geo.spc; s++) {
        read_sector(cluster_lba(dir) + s, sec);
        for (uint32_t off = 0; off < SECTOR; off += 32) {
            if (memcmp(sec + off, from, 11)) continue;
            if (to) memcpy(sec + off, to, 11); else sec[off] = 0xe5;
            write_sector(cluster_lba(dir) + s, sec);
            return;
        }
    }
    assert(0 && "no such entry");
}

/* Overwrite the start of file `name11` in folder `dir` as the guest would. */
static void guest_write(uint32_t dir, const char name11[11], const char *text) {
    uint8_t sec[SECTOR] = { 0 };
    memcpy(sec, text, strlen(text));
    write_sector(cluster_lba(start_of(dir, name11)), sec);
}

/* Write-back keeps what the host changed, loses nothing when a write fails,
 * and still carries the guest's own writes, renames and deletes. */
static void test_safe_writeback(void) {
    char base[256];
    make_base(base, sizeof base, "vpod-folder-safe-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    snprintf(safe_root, sizeof safe_root, "%s/card", base);
    assert(mkdir(safe_root, 0755) == 0 && mkdir(at("SUB"), 0755) == 0);
    char longest[256];
    memset(longest, 'n', 255); longest[255] = 0;        /* needs all 20 long-name entries */
    const char *names[] = { "A.TXT", "B.TXT", "C.TXT", "D.TXT", "E.TXT", "F.TXT", "SUB/G.TXT", longest };
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) put_file(at(names[i]), "old", 3);
    int fat = on_fat();
    if (!fat) put_file(at("x\\y.txt"), "old", 3);
#ifndef _WIN32
    if (!fat) {
        put_file(at("HUGE.BIN"), "", 0);
        assert(truncate(at("HUGE.BIN"), 5ll << 30) == 0);   /* sparse */
    }
#endif
    char outside[600], manifest[600], line[700];
    snprintf(outside, sizeof outside, "%s/outside", base);
    snprintf(manifest, sizeof manifest, "%s/manifest", base);
    put_file(outside, "ext", 3);
    snprintf(line, sizeof line, "M.TXT\t%s\n", outside);
    put_file(manifest, line, strlen(line));
    struct vdisk_config cfg = { safe_root, NULL, manifest, NULL, 4ull << 30, 1ull << 30, 512 };
    assert(vdisk_open(&cfg) == 0);
    read_geo();

    /* The guest's own changes arrive. */
    guest_write(2, "A       TXT", "new");
    guest_rename(2, "B       TXT", "Z       TXT");
    guest_rename(2, "C       TXT", NULL);
    assert(vdisk_flush() == 0);
    expect_host("A.TXT", "new");
    expect_host("B.TXT", NULL);
    expect_host("Z.TXT", "old");
    expect_host("C.TXT", NULL);
    if (!fat) expect_host("x\\y.txt", "old");
    expect_host(longest, "old");
    uint8_t sec[SECTOR];
    read_sector(cluster_lba(start_of(2, "M       TXT")), sec);
    assert(!memcmp(sec, "ext", 3));                     /* a manifest's file stays readable */
    /* Root on Linux drops the inode cache, so FAT reads its times from disk. */
    if (geteuid() == 0 && access("/proc/sys/vm/drop_caches", W_OK) == 0) { sync(); put_file("/proc/sys/vm/drop_caches", "3", 1); }
    guest_write(2, "A       TXT", "two");               /* our own write is no host change */
    assert(vdisk_flush() == 0);
    expect_host("A.TXT", "two");

    /* Two names swapped in one flush. */
    guest_rename(2, "A       TXT", "T       TXT");
    guest_rename(2, "Z       TXT", "A       TXT");
    guest_rename(2, "T       TXT", "Z       TXT");
    assert(vdisk_flush() == 0);
    expect_host("A.TXT", "old");
    expect_host("Z.TXT", "two");

    /* A change of case only, through the lower-case flag of the 8.3 entry. */
    for (uint32_t s = 0; s < geo.spc; s++) {
        read_sector(cluster_lba(2) + s, sec);
        for (uint32_t off = 0; off < SECTOR; off += 32)
            if (!memcmp(sec + off, "Z       TXT", 11)) { sec[off + 12] = 0x18; write_sector(cluster_lba(2) + s, sec); }
    }
    assert(vdisk_flush() == 0);
    expect_host("z.txt", "two");
    char cmd[700];
    snprintf(cmd, sizeof cmd, "ls '%s' | grep -qx z.txt", safe_root);
    assert(system(cmd) == 0);

    /* What the host changed meanwhile stays, whether the guest left it,
     * wrote it or deleted it. */
    put_file(at("D.TXT"), "host grew", 9);
    put_file(at("E.TXT"), "host", 4);
    put_file(at("F.TXT"), "host", 4);
    guest_write(2, "E       TXT", "gst");
    guest_rename(2, "F       TXT", NULL);
    assert(vdisk_flush() == 0);
    expect_host("D.TXT", "host grew");
    expect_host("E.TXT", "host");
    expect_host("F.TXT", "host");
    read_sector(cluster_lba(start_of(2, "E       TXT")), sec);
    assert(!memcmp(sec, "gst", 3));                     /* the guest still reads its own */

    /* A rename whose write fails keeps the source and succeeds later. */
    int modes = geteuid() != 0 && !fat;
    if (modes) {
        uint32_t sub = start_of(2, "SUB        ");
        assert(chmod(at("SUB"), 0555) == 0);
        guest_rename(sub, "G       TXT", "H       TXT");
        assert(vdisk_flush() != 0);
        expect_host("SUB/G.TXT", "old");
        assert(chmod(at("SUB"), 0755) == 0);
        assert(vdisk_flush() == 0);
        expect_host("SUB/G.TXT", NULL);
        expect_host("SUB/H.TXT", "old");
    }

    /* Renaming a folder moves its files. */
    guest_rename(2, "SUB        ", "MOVED      ");
    assert(vdisk_flush() == 0);
    assert(access(at("SUB"), F_OK) != 0);
    expect_host(modes ? "MOVED/H.TXT" : "MOVED/G.TXT", "old");
    /* Moving a file into a new folder whose name the host has taken keeps
     * the content, and the move completes once the name is free. */
    uint32_t moved = start_of(2, "MOVED      "), fresh = find_free_cluster();
    const char *inner = modes ? "H       TXT" : "G       TXT";
    uint8_t dirsec[SECTOR] = { 0 };
    read_sector(cluster_lba(moved), dirsec);
    memcpy(dirsec, ".          ", 11); dirsec[11] = 0x10; put16(dirsec + 20, fresh >> 16); put16(dirsec + 26, fresh);
    memcpy(dirsec + 32, "..         ", 11); dirsec[43] = 0x10;
    write_sector(cluster_lba(fresh), dirsec);
    fat_set(fresh, EOC);
    guest_rename(moved, inner, NULL);
    read_sector(cluster_lba(2), sec);
    memcpy(sec + 32, "TAKEN      ", 11);                /* in place of z.txt */
    memset(sec + 43, 0, 21); sec[43] = 0x10; put16(sec + 52, fresh >> 16); put16(sec + 58, fresh);
    write_sector(cluster_lba(2), sec);
    put_file(at("TAKEN"), "host", 4);
    assert(vdisk_flush() != 0);
    snprintf(cmd, sizeof cmd, "cat '%s'/.vpod-tmp.* | grep -qx old", safe_root);
    assert(system(cmd) == 0);
    assert(unlink(at("TAKEN")) == 0);
    assert(vdisk_flush() == 0);
    expect_host(modes ? "TAKEN/H.TXT" : "TAKEN/G.TXT", "old");
    snprintf(cmd, sizeof cmd, "! ls -A '%s' | grep -q vpod-tmp", safe_root);
    assert(system(cmd) == 0);
    vdisk_close();
#ifndef _WIN32
    struct stat st;
    if (!fat) assert(stat(at("HUGE.BIN"), &st) == 0 && st.st_size == 5ll << 30);
#endif
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    printf("test-folder-drive (safe write-back): PASS\n");
}

/* Move the time of host file `name` without writing to it. */
static void retime(const char *name, time_t when) {
    struct timespec t[2] = { { when, 0 }, { when, 0 } };
    assert(utimensat(AT_FDCWD, at(name), t, 0) == 0);
}

/* A moved time on content the guest wrote, and a change of case outside
 * ASCII, are no host changes. Other content of the same size still is. */
static void test_false_conflicts(void) {
    char base[256], cmd[700];
    make_base(base, sizeof base, "vpod-folder-same-XXXXXX");
    setenv("RUNNER_TMP", base, 1);
    snprintf(safe_root, sizeof safe_root, "%s/card", base);
    assert(mkdir(safe_root, 0755) == 0);
    put_file(at("A.TXT"), "old", 3);
    put_file(at("\xc3\x84.txt"), "old", 3);             /* "Ä.txt" */
    struct vdisk_config cfg = { safe_root, NULL, NULL, NULL, 64ull << 20, 20ull << 20, 512 };
    assert(vdisk_open(&cfg) == 0);
    read_geo();

    guest_write(2, "A       TXT", "one");
    assert(vdisk_flush() == 0);
    retime("A.TXT", 1000000000);
    guest_write(2, "A       TXT", "two");
    assert(vdisk_flush() == 0);
    expect_host("A.TXT", "two");

    uint8_t sec[SECTOR];
    read_sector(cluster_lba(2), sec);
    for (uint32_t off = 0; off < SECTOR; off += 32)
        if (sec[off + 11] == 0x0f && sec[off + 1] == 0xc4) sec[off + 1] = 0xe4;    /* Ä -> ä */
    write_sector(cluster_lba(2), sec);
    guest_write(2, "__~1    TXT", "new");
    assert(vdisk_flush() == 0);
    expect_host("\xc3\xa4.txt", "new");

    put_file(at("A.TXT"), "hst", 3);
    retime("A.TXT", 1000000000);
    guest_write(2, "A       TXT", "gst");
    assert(vdisk_flush() == 0);
    expect_host("A.TXT", "hst");
    vdisk_close();
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    assert(system(cmd) == 0);
    printf("test-folder-drive (false conflicts): PASS\n");
}

int main(void) {
    test_false_conflicts();
    test_safe_writeback();
    test_fat_survives_flush();
    test_video_512();
    test_classic_4k();
    test_host_free_space();
    printf("test-folder-drive: ALL PASS\n");
    return 0;
}
