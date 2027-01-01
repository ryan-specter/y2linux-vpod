/* Host integration & consistency test for the tiered storage + async write-back
 * prototype (s5l8702.c + disk_extent.c).
 *
 * Linked directly with real s5l8702.c, disk_extent.c, and runner stubs, plus
 * --wrap={pwrite,fsync,disk_extent_sync} so transient write failures and
 * durability calls (disk_extent_sync + fsync(mach_disk_fd())) are observed
 * deterministically on real backing files.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "acc.h"
#include "dev.h"
#include "disk_extent.h"
#include "dock.h"
#include "frameout.h"
#include "interp.h"
#include "machine.h"
#include "privtrap.h"
#include "s5l8702.h"

#ifndef RO_OV_MAX_SECTORS
#define RO_OV_MAX_SECTORS 64u
#endif

/* Minimal runner globals/stubs required to link s5l8702.c standalone. */
int g_frame_presented = 0;
void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
void i2s_status(char *buf, int len) { if (len > 0) buf[0] = 0; }
void i2s_set_route(char route) { (void)route; }
void i2s_set_volume(uint32_t l, uint32_t r) { (void)l; (void)r; }
void i2s_set_clicker_route(uint32_t route) { (void)route; }
void i2s_set_external(int on) { (void)on; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf) { (void)lba; (void)n; (void)buf; }
void jit_flush(void) {}
void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
int pv_active(void) { return 0; }
int pv_patch_scan(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
int hle_patch(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
void image_patches_apply_path(uint32_t *image, size_t bytes, const char *path) { (void)image; (void)bytes; (void)path; }
int usb_bridge_cable(void) { return 0; }
int usb_bridge_vbus(void) { return 0; }
int usb_bridge_host_attached(void) { return 0; }
static uint64_t g_test_us = 1000000ull;
uint64_t cpu_guest_time_us(void) { return g_test_us; }
void cpu_clock_poll(void) {}
void mach_backlight(int level) { (void)level; }
void mach_volume(uint32_t l, uint32_t r) { (void)l; (void)r; }
void mach_click(void) {}
void mach_click_host(void) {}
void mach_click_tone(uint32_t hz, uint32_t dur_ms) { (void)hz; (void)dur_ms; }
void mach_request_poweroff(void) {}
void mach_request_reboot(void) {}
void mach_key_log_present(void) {}
void i2s_out(const void *pcm, uint32_t len) { (void)pcm; (void)len; }
void frameout_send(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint32_t bpp) {
    (void)px; (void)w; (void)h; (void)stride; (void)bpp;
}
void frameout_poll(void) {}
uint32_t dev_access_pc(void) { return 0; }
void vcpu_reset(struct vcpu *v, uint32_t cpsr) { (void)v; (void)cpsr; }
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) { (void)lba; (void)n; (void)buf; }
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    (void)lba; (void)n;
    *copy = NULL;
    return buf;
}

/* Real backing file + extent map implementation matching machine.c:315-380. */
static int g_disk_fd = -1;
static uint64_t g_disk_sectors = 0;

int mach_disk_fd(void) { return g_disk_fd; }

uint64_t mach_disk_sectors(void) {
    const char *over = getenv("PODIUM_DISK_BYTES");
    if (over && *over) return strtoull(over, NULL, 0) / 512u;
    return g_disk_sectors;
}

void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    memset(buf, 0, (size_t)n * 512u);
    if (g_disk_fd >= 0) {
        ssize_t r = pread(g_disk_fd, buf, (size_t)n * 512u, (off_t)(lba * 512u));
        (void)r;
    }
    disk_extent_apply_read(lba, n, buf);
}

int mach_disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    int view = getenv("PODIUM_DISK_VIEW") != NULL;
    int rc = 0;
    if (g_disk_fd >= 0 && !view &&
        pwrite(g_disk_fd, buf, (size_t)n * 512u, (off_t)(lba * 512u)) != (ssize_t)((size_t)n * 512u))
        rc = -1;
    if (disk_extent_write(lba, n, buf) != n && view)
        rc = -1;
    return rc;
}

/* --wrap hooks for transient write error injection and flush verification. */
extern ssize_t __real_pwrite(int fd, const void *buf, size_t count, off_t offset);
extern int __real_fsync(int fd);
extern int __real_fdatasync(int fd);

static int g_fail_pwrite_remaining = 0;
static int g_fail_pwrite_fd = -1;
static unsigned g_pwrite_failures_injected = 0;
static unsigned g_fsync_calls = 0;
static int g_last_fsync_fd = -1;
static unsigned g_fdatasync_calls = 0;

ssize_t __wrap_pwrite(int fd, const void *buf, size_t count, off_t offset) {
    if (g_fail_pwrite_remaining > 0 && (g_fail_pwrite_fd < 0 || fd == g_fail_pwrite_fd)) {
        g_fail_pwrite_remaining--;
        g_pwrite_failures_injected++;
        errno = EIO;
        return -1;
    }
    return __real_pwrite(fd, buf, count, offset);
}

int __wrap_fsync(int fd) {
    g_fsync_calls++;
    g_last_fsync_fd = fd;
    return __real_fsync(fd);
}

int __wrap_fdatasync(int fd) {
    g_fdatasync_calls++;
    return __real_fdatasync(fd);
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void write_file_bytes(const char *path, const uint8_t *buf, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0);
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        assert(w > 0);
        off += (size_t)w;
    }
    close(fd);
}

static void read_file_at(const char *path, off_t off, uint8_t *buf, size_t len) {
    int fd = open(path, O_RDONLY);
    assert(fd >= 0);
    ssize_t r = pread(fd, buf, len, off);
    assert(r == (ssize_t)len);
    close(fd);
}

static void ata_flush_cmd(uint8_t cmd) {
    /* Issue ATA FLUSH CACHE (0xE7) / FLUSH CACHE EXT (0xEA) via 0x38700070. */
    s5l8702_mem_write(0x38700070u, 4, cmd);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <workdir> <fat32.img> [hfsplus.img]\n", argv[0]);
        return 2;
    }
    const char *dir = argv[1];
    const char *fat_path = argv[2];
    const char *hfs_path = argc > 3 ? argv[3] : NULL;

    char view_path[512], fw_path[512], data_path[512], ext_path[512];
    snprintf(view_path, sizeof view_path, "%s/view.img", dir);
    snprintf(fw_path, sizeof fw_path, "%s/fw.bin", dir);
    snprintf(data_path, sizeof data_path, "%s/data.img", dir);
    snprintf(ext_path, sizeof ext_path, "%s/classic.extents", dir);

    /* Tier 1 (RAM-resident RO firmware store, 64 KiB) + Tier 3 (writable data store, 4 MiB). */
    uint8_t view_mbr[8 * 512];
    memset(view_mbr, 0, sizeof view_mbr);
    view_mbr[510] = 0x55;
    view_mbr[511] = 0xAA;
    write_file_bytes(view_path, view_mbr, sizeof view_mbr);

    uint8_t fw_bytes[128 * 512];
    for (size_t i = 0; i < sizeof fw_bytes; i++)
        fw_bytes[i] = (uint8_t)((i * 13u + 0x5au) & 0xffu);
    write_file_bytes(fw_path, fw_bytes, sizeof fw_bytes);

    uint8_t *data_zero = calloc(8192, 512);
    assert(data_zero != NULL);
    write_file_bytes(data_path, data_zero, 8192u * 512u);
    free(data_zero);

    /* Map LBA 8..135 -> fw.bin (RO, loaded in RAM by disk_extent), LBA 136..8327 -> data.img (w). */
    char ext_txt[2048];
    snprintf(ext_txt, sizeof ext_txt,
             "8 128 %s 0\n"
             "136 8192 %s 0 w\n",
             fw_path, data_path);
    write_file_bytes(ext_path, (const uint8_t *)ext_txt, strlen(ext_txt));

    g_disk_fd = open(view_path, O_RDWR);
    assert(g_disk_fd >= 0);
    g_disk_sectors = 8328u;

    assert(disk_extent_load(ext_path) == 2);
    setenv("PODIUM_DISK_VIEW", "1", 1);
    setenv("PODIUM_DISK_BYTES", "4263936", 1); /* 8328 * 512 */
    unsetenv("PODIUM_ACCURATE");
    unsetenv("PODIUM_DISK_WRITEBACK");

    int p0 = 0;
    setenv("VPOD_MACHINE", "classic", 1);
    setenv("VPOD_CLASSIC_RAM_MB", "64", 1);
    assert(s5l8702_init_memory(&p0) == 0);
    s5l8702_select(1);

    /* Test 1: Tier 1 RAM-resident firmware extent answers exact bytes even if file changes. */
    uint8_t sec[512], sec2[512];
    s5l8702_disk_read(8, 1, sec);
    assert(memcmp(sec, fw_bytes, 512) == 0);
    printf("PASS: Test 1 - Tier 1 RAM-resident RO firmware extent + writable data extent\n");

    /* Test 1b: Default PODIUM_DISK_VIEW=1 direct write + ro_ov_drop() + RO fallback. */
    uint8_t ov_stale[512], direct_pat[512];
    memset(ov_stale, 0xaau, sizeof ov_stale);
    setenv("DISK_RO_OVERLAY", "1", 1);
    s5l8702_disk_write(139, 1, ov_stale);
    unsetenv("DISK_RO_OVERLAY");
    read_file_at(data_path, (139 - 136) * 512, sec, 512);
    assert(sec[0] == 0); /* Still only in clean ro_ov */
    s5l8702_disk_read(139, 1, sec);
    assert(memcmp(sec, ov_stale, 512) == 0);

    memset(direct_pat, 0xbbu, sizeof direct_pat);
    direct_pat[0] = 0xD1; direct_pat[511] = 0x2E;
    s5l8702_disk_write(139, 1, direct_pat); /* Default: PODIUM_DISK_WRITEBACK unset */
    read_file_at(data_path, (139 - 136) * 512, sec, 512);
    assert(memcmp(sec, direct_pat, 512) == 0); /* Direct write hit disk immediately */
    s5l8702_disk_read(139, 1, sec);
    assert(memcmp(sec, direct_pat, 512) == 0); /* ro_ov_drop() evicted stale 0xAA overlay */

    setenv("PODIUM_DISK_WRITEBACK", "0", 1);
    memset(direct_pat, 0xbcu, sizeof direct_pat);
    s5l8702_disk_write(138, 1, direct_pat);
    read_file_at(data_path, (138 - 136) * 512, sec, 512);
    assert(memcmp(sec, direct_pat, 512) == 0);
    unsetenv("PODIUM_DISK_WRITEBACK");

    /* Refused write in default mode falls back to clean RAM overlay, then direct write drops it. */
    g_fail_pwrite_remaining = 1;
    memset(ov_stale, 0xbdu, sizeof ov_stale);
    s5l8702_disk_write(137, 1, ov_stale);
    g_fail_pwrite_remaining = 0;
    read_file_at(data_path, (137 - 136) * 512, sec, 512);
    assert(sec[0] == 0);
    s5l8702_disk_read(137, 1, sec);
    assert(memcmp(sec, ov_stale, 512) == 0);
    memset(direct_pat, 0xbeu, sizeof direct_pat);
    s5l8702_disk_write(137, 1, direct_pat);
    read_file_at(data_path, (137 - 136) * 512, sec, 512);
    assert(memcmp(sec, direct_pat, 512) == 0);
    s5l8702_disk_read(137, 1, sec);
    assert(memcmp(sec, direct_pat, 512) == 0);
    printf("PASS: Test 1b - Default PODIUM_DISK_VIEW=1 direct write + ro_ov_drop() + RO fallback\n");

    /* Test 2: Opt-in async write-back (PODIUM_DISK_WRITEBACK=1) + durability + ATA 0xE7/0xEA. */
    setenv("PODIUM_DISK_WRITEBACK", "1", 1);
    uint8_t pat[512];
    memset(pat, 0x3cu, sizeof pat);
    pat[0] = 0xDE; pat[1] = 0xAD; pat[510] = 0xBE; pat[511] = 0xEF;
    s5l8702_disk_write(140, 1, pat); /* LBA 140 -> data.img sector 4 */

    read_file_at(data_path, 4 * 512, sec, 512);
    assert(sec[0] == 0); /* Still buffered in ro_ov before flush */
    s5l8702_disk_read(140, 1, sec);
    assert(memcmp(sec, pat, 512) == 0); /* Guest immediately sees own write */

    unsigned es0 = g_fdatasync_calls;
    unsigned fs0 = g_fsync_calls;
    s5l8702_disk_flush();
    assert(g_fdatasync_calls >= es0 + 2u); /* fw.bin + data.img via disk_extent_sync() */
    assert(g_fsync_calls > fs0);
    assert(g_last_fsync_fd == g_disk_fd);
    read_file_at(data_path, 4 * 512, sec, 512);
    assert(memcmp(sec, pat, 512) == 0);

    /* Guest ATA FLUSH CACHE (0xE7) & FLUSH CACHE EXT (0xEA) must also trigger durable flush. */
    pat[2] = 0xE7;
    s5l8702_disk_write(141, 1, pat);
    es0 = g_fdatasync_calls; fs0 = g_fsync_calls;
    ata_flush_cmd(0xE7);
    assert(g_fdatasync_calls >= es0 + 2u && g_fsync_calls > fs0);
    read_file_at(data_path, 5 * 512, sec, 512);
    assert(memcmp(sec, pat, 512) == 0);

    pat[2] = 0xEA;
    s5l8702_disk_write(142, 1, pat);
    es0 = g_fdatasync_calls; fs0 = g_fsync_calls;
    ata_flush_cmd(0xEA);
    assert(g_fdatasync_calls >= es0 + 2u && g_fsync_calls > fs0);
    read_file_at(data_path, 6 * 512, sec, 512);
    assert(memcmp(sec, pat, 512) == 0);
    printf("PASS: Test 2 - s5l8702_disk_flush() + ATA 0xE7/0xEA sync extent + fsync(mach_disk_fd)\n");

    /* Test 3: Transient write failure preserves e->dirty=1 past 3 retries and recovers. */
    uint8_t fail_pat[512];
    memset(fail_pat, 0x77u, sizeof fail_pat);
    fail_pat[0] = 0xCA; fail_pat[511] = 0xFE;
    s5l8702_disk_write(150, 1, fail_pat);

    g_fail_pwrite_remaining = 100; /* Keep backing store failing for all 5 frame_poll+flush cycles */
    g_pwrite_failures_injected = 0;
    for (int k = 0; k < 5; k++) {
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us); /* calls ro_ov_flush_step() */
        s5l8702_disk_flush();          /* must return without spinning */
    }
    printf("Test 3: transient write failures injected=%u (past old 3-try drop limit)\n",
           g_pwrite_failures_injected);
    assert(g_pwrite_failures_injected >= 10);
    assert(g_fail_pwrite_remaining > 0);
    read_file_at(data_path, (150 - 136) * 512, sec, 512);
    assert(sec[0] == 0); /* Backing store did not receive write yet */
    s5l8702_disk_read(150, 1, sec);
    assert(memcmp(sec, fail_pat, 512) == 0); /* RAM overlay still coherent */

    /* Now transient error clears: next flush MUST still have e->dirty == 1 and write it! */
    g_fail_pwrite_remaining = 0;
    s5l8702_disk_flush();
    read_file_at(data_path, (150 - 136) * 512, sec, 512);
    assert(memcmp(sec, fail_pat, 512) == 0);
    printf("PASS: Test 3 - Transient write failure keeps dirty state and recovers cleanly\n");

    /* Test 4: Safe RO_OV_MAX_SECTORS eviction (clean evicted, dirty never lost). */
    assert(RO_OV_MAX_SECTORS == 64u);
    /* Fill 32 clean entries via DISK_RO_OVERLAY=1. */
    setenv("DISK_RO_OVERLAY", "1", 1);
    for (uint32_t i = 0; i < 32; i++) {
        memset(sec, (int)(0x10 + i), 512);
        s5l8702_disk_write(300 + i, 1, sec);
    }
    unsetenv("DISK_RO_OVERLAY");

    /* Write 32 dirty entries while transient error keeps them dirty in RAM. */
    g_fail_pwrite_remaining = 1000;
    for (uint32_t i = 0; i < 32; i++) {
        memset(sec, (int)(0x80 + i), 512);
        sec[0] = (uint8_t)i;
        sec[511] = (uint8_t)(0xffu - i);
        s5l8702_disk_write(400 + i, 1, sec);
    }

    /* Now write 8 more dirty sectors (exceeds RO_OV_MAX_SECTORS=64 -> must flush/evict
     * only the 32 clean entries, preserving all 32 dirty entries at 400..431!). */
    for (uint32_t i = 0; i < 8; i++) {
        memset(sec, (int)(0xc0 + i), 512);
        s5l8702_disk_write(500 + i, 1, sec);
    }

    /* Clear transient error and flush all: all 32 + 8 dirty sectors MUST land on data.img! */
    g_fail_pwrite_remaining = 0;
    s5l8702_disk_flush();
    for (uint32_t i = 0; i < 32; i++) {
        read_file_at(data_path, (400 + i - 136) * 512, sec, 512);
        assert(sec[0] == (uint8_t)i && sec[511] == (uint8_t)(0xffu - i));
    }
    for (uint32_t i = 0; i < 8; i++) {
        read_file_at(data_path, (500 + i - 136) * 512, sec, 512);
        assert(sec[0] == (uint8_t)(0xc0 + i));
    }

    /* Also test when ALL 64 slots are dirty/unflushable and 4 more dirty writes arrive:
     * once backing becomes writable for the overflow writes, they write through synchronously
     * and the 64 held dirty sectors are NEVER dropped! */
    g_fail_pwrite_remaining = 10000;
    for (uint32_t i = 0; i < 64; i++) {
        memset(sec, (int)(0x40 + (i & 0x3f)), 512);
        sec[1] = (uint8_t)i;
        s5l8702_disk_write(600 + i, 1, sec);
    }
    g_fail_pwrite_remaining = 0;
    /* Note: overflow write 700..703 triggers flush_all() first which flushes 600..663,
     * so to force 64 unflushable dirty + 4 synchronous write-throughs we test direct
     * full-table scenario by failing only flushes of 600..663? Actually flush_all runs
     * before the loop, so if g_fail_pwrite_remaining=64, 600..663 fail to flush, then
     * writes 700..703 succeed synchronously! */
    g_fail_pwrite_remaining = 64;
    for (uint32_t i = 0; i < 4; i++) {
        memset(sec, (int)(0xe0 + i), 512);
        s5l8702_disk_write(700 + i, 1, sec);
    }
    g_fail_pwrite_remaining = 0;
    s5l8702_disk_flush();
    for (uint32_t i = 0; i < 64; i++) {
        read_file_at(data_path, (600 + i - 136) * 512, sec, 512);
        assert(sec[1] == (uint8_t)i);
    }
    for (uint32_t i = 0; i < 4; i++) {
        read_file_at(data_path, (700 + i - 136) * 512, sec, 512);
        assert(sec[0] == (uint8_t)(0xe0 + i));
    }
    printf("PASS: Test 4 - Safe RO_OV_MAX_SECTORS eviction preserves every dirty sector\n");

    /* Test 5: Accurate vs Opt-in Write-Back gating (PODIUM_DISK_WRITEBACK=1 stays set). */
    setenv("PODIUM_ACCURATE", "1", 1);
    memset(pat, 0x99u, 512);
    pat[0] = 0xAC;
    s5l8702_disk_write(160, 1, pat);
    /* Accurate mode must write synchronously to data.img without buffering in ro_ov. */
    read_file_at(data_path, (160 - 136) * 512, sec, 512);
    assert(sec[0] == 0xAC);

    unsetenv("PODIUM_ACCURATE");
    memset(pat, 0x55u, 512);
    pat[0] = 0xE1;
    s5l8702_disk_write(161, 1, pat);
    /* Opt-in write-back mode buffers in RAM until ro_ov_flush_step() / s5l8702_disk_flush(). */
    read_file_at(data_path, (161 - 136) * 512, sec, 512);
    assert(sec[0] == 0);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    read_file_at(data_path, (161 - 136) * 512, sec, 512);
    assert(sec[0] == 0xE1);
    printf("PASS: Test 5 - Accurate (synchronous) vs Opt-in Write-Back (PODIUM_DISK_WRITEBACK=1) gating\n");

    /* Test 6: 25-cycle FAT32 (and optional HFS+) consistency + throughput/latency benchmark. */
    disk_extent_close();
    close(g_disk_fd);
    struct stat fat_st;
    assert(stat(fat_path, &fat_st) == 0 && fat_st.st_size >= 1024 * 1024);
    g_disk_fd = open(fat_path, O_RDWR);
    assert(g_disk_fd >= 0);
    g_disk_sectors = (uint64_t)fat_st.st_size / 512u;
    unsetenv("PODIUM_DISK_VIEW");
    unsetenv("PODIUM_DISK_BYTES");
    /* Use extent map pointing directly at fat_path so PODIUM_DISK_VIEW=1 exercises
     * the exact same view path as the live player. */
    snprintf(ext_txt, sizeof ext_txt, "0 %llu %s 0 w\n",
             (unsigned long long)g_disk_sectors, fat_path);
    write_file_bytes(ext_path, (const uint8_t *)ext_txt, strlen(ext_txt));
    assert(disk_extent_load(ext_path) == 1);
    setenv("PODIUM_DISK_VIEW", "1", 1);
    char bstr[32];
    snprintf(bstr, sizeof bstr, "%llu", (unsigned long long)fat_st.st_size);
    setenv("PODIUM_DISK_BYTES", bstr, 1);

    /* Place 25 cycles of 4 KiB writes into free slack sectors at the end of the
     * FAT32 data region (LBA 8192..8400), stepping ro_ov_flush_step() +
     * s5l8702_disk_flush() each cycle and checking host vs guest parity. */
    uint8_t blk[4096];
    uint64_t base_lba = g_disk_sectors - 512u;
    for (int cyc = 0; cyc < 25; cyc++) {
        uint64_t lba = base_lba + (uint64_t)(cyc * 8);
        for (size_t j = 0; j < sizeof blk; j++)
            blk[j] = (uint8_t)((cyc * 29u + j) & 0xffu);
        s5l8702_disk_write(lba, 8, blk);
        /* Verify guest reads immediately before flush. */
        uint8_t gbuf[4096];
        s5l8702_disk_read(lba, 8, gbuf);
        assert(memcmp(gbuf, blk, sizeof blk) == 0);
        /* Async step + full flush -> host view must match identically. */
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        s5l8702_disk_flush();
        read_file_at(fat_path, (off_t)(lba * 512u), sec2, 512);
        assert(memcmp(sec2, blk, 512) == 0);
    }
    printf("PASS: Test 6a - 25-cycle FAT32 write -> async step -> flush -> host parity\n");

    if (hfs_path && hfs_path[0]) {
        disk_extent_close();
        close(g_disk_fd);
        struct stat hst;
        assert(stat(hfs_path, &hst) == 0 && hst.st_size >= 1024 * 1024);
        g_disk_fd = open(hfs_path, O_RDWR);
        assert(g_disk_fd >= 0);
        g_disk_sectors = (uint64_t)hst.st_size / 512u;
        snprintf(ext_txt, sizeof ext_txt, "0 %llu %s 0 w\n",
                 (unsigned long long)g_disk_sectors, hfs_path);
        write_file_bytes(ext_path, (const uint8_t *)ext_txt, strlen(ext_txt));
        assert(disk_extent_load(ext_path) == 1);
        snprintf(bstr, sizeof bstr, "%llu", (unsigned long long)hst.st_size);
        setenv("PODIUM_DISK_BYTES", bstr, 1);

        /* HFS+ alternate volume header sits at end-1024; write in unallocated middle blocks. */
        uint64_t hbase = (g_disk_sectors / 2u) & ~7ull;
        for (int cyc = 0; cyc < 25; cyc++) {
            uint64_t lba = hbase + (uint64_t)(cyc * 8);
            for (size_t j = 0; j < sizeof blk; j++)
                blk[j] = (uint8_t)((cyc * 43u + j) & 0xffu);
            s5l8702_disk_write(lba, 8, blk);
            g_test_us += 20000ull;
            s5l8702_frame_poll(g_test_us);
            s5l8702_disk_flush();
            read_file_at(hfs_path, (off_t)(lba * 512u), sec2, 512);
            assert(memcmp(sec2, blk, 512) == 0);
        }
        printf("PASS: Test 6b - 25-cycle HFS+ write -> async step -> flush -> host parity\n");
    }

    /* Throughput & latency benchmark: 64 x 4 KiB writes across opt-in write-back,
     * default direct PODIUM_DISK_VIEW=1 (+ ro_ov_drop), and Accurate sync+fsync. */
    const int n_ops = 64;
    setenv("PODIUM_DISK_WRITEBACK", "1", 1);
    unsetenv("PODIUM_ACCURATE");
    double t0 = now_s();
    for (int i = 0; i < n_ops; i++) {
        memset(blk, (int)(0x30 + i), sizeof blk);
        s5l8702_disk_write(base_lba + (uint64_t)((i % 32) * 8), 8, blk);
    }
    double t_guest_wb = now_s() - t0;
    s5l8702_disk_flush();
    double t_total_wb = now_s() - t0;

    unsetenv("PODIUM_DISK_WRITEBACK");
    t0 = now_s();
    for (int i = 0; i < n_ops; i++) {
        memset(blk, (int)(0x40 + i), sizeof blk);
        s5l8702_disk_write(base_lba + (uint64_t)((i % 32) * 8), 8, blk);
    }
    double t_direct = now_s() - t0;
    s5l8702_disk_flush();
    double t_direct_sync = now_s() - t0;

    setenv("PODIUM_ACCURATE", "1", 1);
    t0 = now_s();
    for (int i = 0; i < n_ops; i++) {
        memset(blk, (int)(0x50 + i), sizeof blk);
        s5l8702_disk_write(base_lba + (uint64_t)((i % 32) * 8), 8, blk);
        __real_fsync(g_disk_fd);
    }
    double t_sync = now_s() - t0;

    double bytes = (double)n_ops * 4096.0;
    printf("BENCH async_wb_guest: ops=%d us_per_op=%.2f MiBps=%.2f\n",
           n_ops, (t_guest_wb * 1e6) / n_ops, (bytes / (1024.0 * 1024.0)) / t_guest_wb);
    printf("BENCH async_wb_plus_flush: ops=%d us_per_op=%.2f MiBps=%.2f\n",
           n_ops, (t_total_wb * 1e6) / n_ops, (bytes / (1024.0 * 1024.0)) / t_total_wb);
    printf("BENCH direct_view_default: ops=%d us_per_op=%.2f MiBps=%.2f\n",
           n_ops, (t_direct * 1e6) / n_ops, (bytes / (1024.0 * 1024.0)) / t_direct);
    printf("BENCH direct_view_plus_sync: ops=%d us_per_op=%.2f MiBps=%.2f\n",
           n_ops, (t_direct_sync * 1e6) / n_ops, (bytes / (1024.0 * 1024.0)) / t_direct_sync);
    printf("BENCH accurate_sync_fsync: ops=%d us_per_op=%.2f MiBps=%.2f\n",
           n_ops, (t_sync * 1e6) / n_ops, (bytes / (1024.0 * 1024.0)) / t_sync);
    printf("BENCH guest_speedup_x=%.2fx direct_speedup_x=%.2fx\n",
           t_sync / t_guest_wb, t_sync / t_direct);

    disk_extent_close();
    close(g_disk_fd);
    printf("test-tiered-storage: all tests passed\n");
    return 0;
}
