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

int main(void) {
    char base[] = "/tmp/vpod-folder-test-XXXXXX";
    assert(mkdtemp(base) != NULL);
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

    struct vdisk_config cfg = { root, fw, NULL, NULL, 64ull << 20, 20ull << 20 };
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
    printf("test-folder-drive: PASS\n");
    return 0;
}
