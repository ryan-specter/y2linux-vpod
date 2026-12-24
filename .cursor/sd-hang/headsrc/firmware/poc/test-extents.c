/* test-extents - the disk extent map's rules, on the host.
 *
 * Builds a small "drive" file and a small "firmware" file, maps the firmware
 * over part of the drive and checks that:
 *   - a read returns the drive's bytes outside the extent and the store's
 *     bytes inside it, including when one read straddles the boundary;
 *   - a sector no extent covers keeps the drive's content;
 *   - a write mirrors into the store and leaves the drive to its caller;
 *   - a map that names a missing store, or has a broken line, loads nothing
 *     and changes no read;
 *   - reloading replaces the table (no leaked store, no stale extent).
 *
 * Runs with no privileges and touches only a temporary directory. Exit code
 * 0 passes, 1 names the first failing case.
 */
#define _GNU_SOURCE
#include "../runner/disk_extent.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SECTOR 512u

static int failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

/* A file of `sectors` sectors whose byte at sector s, offset b is (s * 7 + b). */
static int make_store(const char *path, unsigned sectors, unsigned seed)
{
    unsigned char sector[SECTOR];
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    for (unsigned s = 0; s < sectors; s++) {
        for (unsigned b = 0; b < SECTOR; b++) sector[b] = (unsigned char)(s * 7 + b + seed);
        if (fwrite(sector, 1, SECTOR, f) != SECTOR) { fclose(f); return -1; }
    }
    fclose(f);
    return 0;
}

static int read_file_sector(const char *path, unsigned lba, unsigned char *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, (long)lba * SECTOR, SEEK_SET) != 0) { fclose(f); return -1; }
    int ok = fread(out, 1, SECTOR, f) == SECTOR;
    fclose(f);
    return ok ? 0 : -1;
}

static void fill_from_disk(const char *disk, unsigned lba, unsigned n, unsigned char *buf)
{
    for (unsigned i = 0; i < n; i++)
        if (read_file_sector(disk, lba + i, buf + i * SECTOR) != 0)
            memset(buf + i * SECTOR, 0xEE, SECTOR);
}

static int is_store(const unsigned char *s, unsigned store_sector, unsigned seed)
{
    for (unsigned b = 0; b < SECTOR; b++)
        if (s[b] != (unsigned char)(store_sector * 7 + b + seed)) return 0;
    return 1;
}

int main(void)
{
    char dir[] = "/tmp/extent-test-XXXXXX";
    char disk[256], fw[256], map[256], missing[256];
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    snprintf(disk, sizeof disk, "%s/disk.img", dir);
    snprintf(fw, sizeof fw, "%s/firmware.bin", dir);
    snprintf(map, sizeof map, "%s/extents", dir);
    snprintf(missing, sizeof missing, "%s/absent.bin", dir);

    /* A 200-sector drive and a 4-sector firmware in a 4-sector extent at 63. */
    if (make_store(disk, 200, 0) != 0 || make_store(fw, 4, 1000) != 0) {
        perror("make_store");
        return 1;
    }
    FILE *f = fopen(map, "w");
    fprintf(f, "# firmware from the internal MMC, writable so the mirror is tested\n63 4 %s 0 w\n", fw);
    fclose(f);

    check(disk_extent_load(map) == 1, "one extent loads");
    check(disk_extent_active() == 1, "table is active");

    unsigned char buf[8 * SECTOR];
    fill_from_disk(disk, 61, 8, buf);          /* sectors 61..68 */
    disk_extent_apply_read(61, 8, buf);
    check(is_store(buf + 0 * SECTOR, 61, 0), "sector 61 is the drive");
    check(is_store(buf + 1 * SECTOR, 62, 0), "sector 62 is the drive");
    check(is_store(buf + 2 * SECTOR, 0, 1000), "sector 63 is the firmware");
    check(is_store(buf + 3 * SECTOR, 1, 1000), "sector 64 is the firmware");
    check(is_store(buf + 5 * SECTOR, 3, 1000), "sector 66 is the firmware");
    check(is_store(buf + 6 * SECTOR, 67, 0), "sector 67 is the drive again");

    /* A read entirely outside the extent is left alone. */
    fill_from_disk(disk, 100, 2, buf);
    disk_extent_apply_read(100, 2, buf);
    check(is_store(buf, 100, 0) && is_store(buf + SECTOR, 101, 0),
          "an unmapped read keeps the drive's bytes");

    /* A write mirrors the covered sectors into the store, and reports how
     * many; the caller is the one that writes the drive. */
    unsigned char out[4 * SECTOR];
    memset(out, 0x5A, sizeof out);
    check(disk_extent_write(62, 4, out) == 3, "three of four written sectors are mapped");
    unsigned char got[SECTOR];
    check(read_file_sector(fw, 0, got) == 0 && got[0] == 0x5A && got[511] == 0x5A,
          "the store received the write at its own offset 0");
    check(read_file_sector(fw, 2, got) == 0 && got[0] == 0x5A,
          "the store received the last covered sector");
    fill_from_disk(disk, 62, 4, buf);
    disk_extent_apply_read(62, 4, buf);
    check(buf[1 * SECTOR] == 0x5A && buf[3 * SECTOR] == 0x5A,
          "the RAM copy of the store answers the mirrored write");

    /* Reload replaces the table: the previous map's sectors revert to the
     * drive and the missing store is skipped instead of aborting the load. */
    if (make_store(fw, 4, 1000) != 0) { perror("make_store"); return 1; }
    f = fopen(map, "w");
    fprintf(f, "63 4 %s 0\n1000 2 %s 0\n", missing, missing);
    fclose(f);
    check(disk_extent_load(map) == 0, "a map whose stores are all missing loads nothing");
    check(disk_extent_active() == 0, "no extent is active");
    fill_from_disk(disk, 63, 1, buf);
    disk_extent_apply_read(63, 1, buf);
    check(is_store(buf, 63, 0), "with no map the drive answers sector 63");

    /* A broken line and a valid one: the valid one still loads. */
    f = fopen(map, "w");
    fprintf(f, "not a map line\n63 2 %s 0\n", fw);
    fclose(f);
    check(disk_extent_load(map) == 1, "a broken line does not stop the rest");
    fill_from_disk(disk, 63, 2, buf);
    disk_extent_apply_read(63, 2, buf);
    check(is_store(buf, 0, 1000), "sector 63 comes from the store after a reload");

    disk_extent_close();
    check(disk_extent_active() == 0, "close empties the table");
    check(disk_extent_load(NULL) == 0, "no map path loads nothing");

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("extents: all cases pass\n");
    return 0;
}
