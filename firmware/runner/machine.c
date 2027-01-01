/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* native-runner: the machine. Guest memory map, loader, capture and
 * snapshot loading. The devices are in dev_*.c, the CPU side in cpu.c.
 *
 * Guest DRAM is memory, mapped at the guest's own addresses: 0x10000000,
 * and after the firmware's remap also 0x0 and the alias addresses. Device
 * registers stay unmapped, so each access faults into cpu.c, which calls
 * the bus functions in this file.
 */
#define _GNU_SOURCE
#include "runner.h"
#include "machine.h"
#ifdef __linux__
#include <linux/fs.h>
#endif
#include <sys/ioctl.h>
#include "dev.h"
#include "disk_extent.h"
#include "dram_backing.h"
#include "frameout.h"
#include "hle.h"
#include "media.h"
#include "rb_root.h"
#include "usb_bridge.h"
#include "video.h"
#include "privtrap.h"
#include "image_patch.h"
#include "fwguard.h"
#include "pv.h"
#include "jit.h"
#include "vdisk.h"
#include "s5l8702.h"
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#else
#include <sys/statfs.h>
#endif
#include <sys/statvfs.h>

#ifndef RUNNER_TMP
#define RUNNER_TMP "/data/local/tmp/"
#endif

#define LOW_WINDOW  0x04000000u     /* after the remap, DRAM is also at 0x0-0x4000000 */
#define LOW_ALIAS   0x04000000u     /* bit-26 alias of the low window: the same DRAM */
#define PAGE0_END   0x2000u         /* the host cannot map guest page 0 */
#define ALIAS_BIT26 0x04000000u
#define ALIAS_UNCACHED 0x80000000u
#define IRAM_END    (GUEST_IRAM_BASE + GUEST_IRAM_SIZE)
#define NOR_SIZE    0x100000u
#define NOR_HW_REVISION_OFF 0x405c
#define NOR_MIRROR  0x20000000u     /* the flash again, after the remap too */
#define HW_REVISION 0x000b0005u     /* iPod video 5G; IPOD_HWVR changes it (0x000b0010: 5.5G) */
#define SNAP_MAGIC  0x32534e43u     /* "CNS2": with the COP state and the build stamp */
/* A snapshot fits only the runner build that saved it: the device state is
 * saved as raw structs. Another build ignores it and boots cold. */
static const char g_build[32] = __DATE__ " " __TIME__;

struct runner {
    int disk_fd;
};

struct gctx { uint32_t r[16], cpsr; };

static struct runner *g_r;
static int g_cold_boot;                 /* from reset: not from a capture or a snapshot */
static void probe_install(uint32_t *image);

static uint32_t hw_revision(void) {
    const char *e = getenv("IPOD_HWVR");
    return e ? (uint32_t)strtoul(e, NULL, 0) : HW_REVISION;
}
static int g_low_mapped;            /* the low window and the aliases are mapped */
static struct dram_backing g_dram = { .fd = -1 };   /* guest DRAM: see dram_backing.h */
static uint8_t nor_buf[NOR_SIZE];   /* NOR flash: the low window before the remap */
static int g_snap_saved;
static struct gctx g_snap_ctx;
static struct vcpu g_snap_vcpu;
static int g_have_snap;

static const char *rpath(const char *name) {
    static char buf[512];
    const char *e = getenv("RUNNER_TMP");
    snprintf(buf, sizeof buf, "%s%s", (e && *e) ? e : RUNNER_TMP, name);
    return buf;
}

/* ---------- guest memory ---------- */

/* host address of a guest DRAM address (any alias), or 0 */
static uint8_t *dram_ptr(uint32_t a) {
    if (a & 0x40000000u) return NULL;                   /* IRAM and others: not a DRAM alias */
    uint32_t c = a & ~(ALIAS_BIT26 | ALIAS_UNCACHED);
    if (dev_remapped() && c < LOW_WINDOW) return (uint8_t *)(uintptr_t)(GUEST_DRAM_BASE + c);
    if (c - GUEST_DRAM_BASE < GUEST_DRAM_SIZE) return (uint8_t *)(uintptr_t)c;
    return NULL;
}

/* host address of [addr, addr+size) of guest RAM, or 0 */
static uint8_t *ram_ptr(uint32_t addr, uint32_t size) {
    if (s5l8702_enabled()) return s5l8702_ram_ptr(addr, size);
    if (addr >= GUEST_IRAM_BASE && addr + size <= IRAM_END) return (uint8_t *)(uintptr_t)addr;
    uint8_t *first = dram_ptr(addr);
    if (!first || !dram_ptr(addr + size - 1)) return NULL;
    return first;
}

uint8_t *mach_ram_ptr(uint32_t addr, uint32_t len) {
    return len ? ram_ptr(addr, len) : NULL;
}

int mach_ram_read(uint32_t addr, void *buf, uint32_t len) {
    uint8_t *p = len ? ram_ptr(addr, len) : NULL;
    if (!p) return -1;
    memcpy(buf, p, len);
    return 0;
}

int mach_ram_write(uint32_t addr, const void *buf, uint32_t len) {
    uint8_t *p = len ? ram_ptr(addr, len) : NULL;
    if (!p) return -1;
    memcpy(p, buf, len);
    return 0;
}

/* 1 for each 64 KB block where the host has guest RAM at the same address */
uint8_t mach_direct[1u << 16];

static void direct_range(uint32_t base, uint32_t size) {
    for (uint32_t b = base >> 16; b < (base + size) >> 16; b++) mach_direct[b] = 1;
}

/* the host mappings changed: IRAM, DRAM, and after the remap the low window and the aliases */
static void update_direct(void) {
    memset(mach_direct, 0, sizeof mach_direct);
    direct_range(GUEST_IRAM_BASE, GUEST_IRAM_SIZE);
    direct_range(GUEST_DRAM_BASE, GUEST_DRAM_SIZE);
    if (!g_low_mapped) return;
    /* Only claim page 0 when it is really mapped there: a direct[] bit that
     * does not match the host mapping would let an emitted access fault. */
    if (mach_page0()) direct_range(0, LOW_WINDOW);
    else direct_range(PAGE0_END, LOW_WINDOW - PAGE0_END);
    direct_range(LOW_ALIAS, GUEST_DRAM_SIZE);
    direct_range(GUEST_DRAM_BASE | ALIAS_BIT26, GUEST_DRAM_SIZE);
    direct_range(GUEST_DRAM_BASE | ALIAS_UNCACHED, GUEST_DRAM_SIZE);
}

static void unmapped_access(uint32_t addr, int is_write) {
    static int n;
    if (n >= 20) return;
    n++;
    fprintf(stderr, "unmapped guest %s at %08x\n", is_write ? "write" : "read", addr);
}

int mach_mem_read(uint32_t addr, int size, uint32_t *val) {
    if (s5l8702_enabled()) return s5l8702_mem_read(addr, size, val);
    uint32_t v = 0;
    uint8_t *p;
    if (!dev_remapped() && addr < LOW_WINDOW) {         /* NOR flash */
        if (addr + (uint32_t)size <= NOR_SIZE) memcpy(&v, nor_buf + addr, (size_t)size);
    } else if (addr >= NOR_MIRROR && addr - NOR_MIRROR + (uint32_t)size <= NOR_SIZE) {
        /* The flash's permanent mirror: Rockbox reads its USB serial here. */
        memcpy(&v, nor_buf + (addr - NOR_MIRROR), (size_t)size);
    } else if (dev_decode(addr)) {
        dev_access(addr, 0, &v, size);
    } else if ((p = ram_ptr(addr, (uint32_t)size)) != NULL) {
        memcpy(&v, p, (size_t)size);
    } else {
        unmapped_access(addr, 0);
    }
    *val = v;
    return 0;
}

int mach_mem_write(uint32_t addr, int size, uint32_t val) {
    if (s5l8702_enabled()) return s5l8702_mem_write(addr, size, val);
    uint8_t *p;
    if (addr < 0x40u && dev_remapped()) {               /* the exception vectors: a NULL pointer write */
        static int n;
        if (n++ < 20) fprintf(stderr, "guest write to the vectors: %08x = %08x (%d bytes) at pc %08x\n",
                              addr, val, size, dev_access_pc());
    }
    if (!dev_remapped() && addr < LOW_WINDOW) return 0;                    /* NOR flash: no effect */
    if (dev_decode(addr)) dev_access(addr, 1, &val, size);
    else if ((p = ram_ptr(addr, (uint32_t)size)) != NULL) memcpy(p, &val, (size_t)size);
    else unmapped_access(addr, 1);
    return 0;
}

int mach_fetch(uint32_t pc, uint32_t *word) {
    if (s5l8702_enabled()) return s5l8702_fetch(pc & ~3u, word);
    uint8_t *p = ram_ptr(pc & ~3u, 4);
    if (!p) return 0;
    memcpy(word, p, 4);
    return 1;
}

/* 1 when guest page 0 (the exception vectors and whatever the firmware keeps
 * beside them) is mapped at address 0 and can be executed in place. The
 * kernel refuses to map address 0 unless vm.mmap_min_addr is 0; the runner
 * asks for that setting at start (main.c) and this flag records whether the
 * mapping succeeded. When it did not, page 0 runs through its alias and the
 * interpreter, which is much slower: an interpreted instruction costs several
 * times a compiled one. */
static int g_page0;
int mach_page0(void) { return g_page0; }

uint32_t mach_exec_alias(uint32_t pc) {
    if (s5l8702_enabled()) return s5l8702_exec_alias(pc);
    if (g_page0) return 0;                  /* page 0 is real: no alias needed */
    if (!dev_remapped())
        /* before the remap the firmware runs at the DRAM base: a low address is the same code */
        return (pc >= PAGE0_END && pc < LOW_WINDOW) ? GUEST_DRAM_BASE + pc : 0;
    return pc < PAGE0_END ? pc + LOW_ALIAS : 0;
}

/* The firmware's remap unit put DRAM at address 0: map the low window and
 * the aliases. Page 0 cannot be mapped on the target kernel: cpu.c runs
 * its code through the alias at LOW_ALIAS and emulates data accesses to it. */
void mach_remap_dram(void) {
    static const uint32_t alias[] = { LOW_ALIAS, GUEST_DRAM_BASE | ALIAS_BIT26, GUEST_DRAM_BASE | ALIAS_UNCACHED };
    /* The whole low window, page 0 included, when the kernel allows it: then
     * the vectors and the code beside them run natively (mach_page0). */
    errno = 0;
    void *p0 = mmap((void *)(uintptr_t)0x0, LOW_WINDOW, PROT_READ | PROT_WRITE | PROT_EXEC,
                    MAP_SHARED | MAP_FIXED, g_dram.fd, 0);
    int p0_errno = errno;               /* read now: a later success leaves it stale */
    if (p0 != MAP_FAILED) {
        g_page0 = 1;
        fprintf(stderr, "loader: page 0 mapped, its code runs natively\n");
    } else {
        /* Record what actually refused the map, not `errno` from a call that
         * worked. A one-page probe at the same address tells an address-level
         * refusal (permission) apart from a length or layout one. */
        int minaddr = -1;
        FILE *mf = fopen("/proc/sys/vm/mmap_min_addr", "r");
        if (mf) { if (fscanf(mf, "%d", &minaddr) != 1) minaddr = -1; fclose(mf); }
        errno = 0;
        void *probe = mmap((void *)(uintptr_t)0x0, 4096, PROT_READ | PROT_WRITE,
                           MAP_SHARED | MAP_FIXED, g_dram.fd, 0);
        int probe_errno = errno;
        int probe_ok = probe != MAP_FAILED;
        if (probe_ok) munmap(probe, 4096);
        fprintf(stderr, "loader: page 0 not mappable: window=%s page=%s "
                        "mmap_min_addr=%d uid=%d, its code runs interpreted\n",
                strerror(p0_errno), probe_ok ? "ok" : strerror(probe_errno),
                minaddr, (int)getuid());
        if (mmap((void *)(uintptr_t)PAGE0_END, LOW_WINDOW - PAGE0_END, PROT_READ | PROT_WRITE | PROT_EXEC,
                 MAP_SHARED | MAP_FIXED, g_dram.fd, PAGE0_END) == MAP_FAILED) {
            perror("map low window");
            exit(1);
        }
    }
    for (unsigned i = 0; i < sizeof alias / sizeof alias[0]; i++)
        if (mmap((void *)(uintptr_t)alias[i], GUEST_DRAM_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                 MAP_SHARED | MAP_FIXED, g_dram.fd, 0) == MAP_FAILED) {
            perror("map DRAM alias");
            exit(1);
        }
    g_low_mapped = 1;
    update_direct();
}

int mach_cold_boot(void) { return g_cold_boot; }

int mach_disk_fd(void) { return g_r ? g_r->disk_fd : -1; }

/* Load the disk's extent map once, at the first read: DISK_EXTENTS=<file>
 * names sectors that come from another store (the firmware partition from the
 * internal MMC while the library stays on the card, see disk_extent.h). A
 * guest without the variable, or with a map that names nothing usable, reads
 * and writes the disk exactly as before. */
static void extent_map_once(void) {
    static int loaded;
    if (loaded) return;
    loaded = 1;
    disk_extent_load(getenv("DISK_EXTENTS"));
}

/* Read sectors as they are on the disk, with no swap of the Rockbox folders:
 * 0 on success. Both disk kinds serve it, so the Rockbox folder exchange
 * (rb_root) can read the root directory of a folder disk too. */
int mach_disk_read_raw(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (vdisk_active()) {
        if (lba >= vdisk_sectors()) return -1;
        vdisk_read(lba, n, buf);
        return 0;
    }
    extent_map_once();
    int fd = mach_disk_fd();
    /* Bounded by the disk, not by the image file: in a view the file is only
     * the table block and every later sector comes from an extent, so a
     * short read past the file is zeros that the extents then fill. */
    if (fd < 0 || lba + n > mach_disk_sectors())
        return -1;
    memset(buf, 0, (size_t)n * 512);
    if (pread(fd, buf, (size_t)n * 512, (off_t)(lba * 512)) < 0)
        return -1;
    disk_extent_apply_read(lba, n, buf);
    return 0;
}

/* The disk as it is stored. The guest's own /.rockbox mapping (rb_root) is
 * NOT applied here: the IDE model applies it after its write overlay, because
 * a sector the guest wrote is held in the overlay in the disk's unswapped
 * form and would otherwise undo the mapping on the next read. */
void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    static int log = -1;                                /* DISK_LOG=1: each read of the firmware */
    if (log < 0) log = getenv("DISK_LOG") != NULL;
    if (log) fprintf(stderr, "disk: read %llu +%u\n", (unsigned long long)lba, n);
    if (vdisk_active()) {
        vdisk_read(lba, n, buf);
        return;
    }
    extent_map_once();
    int fd = mach_disk_fd();
    memset(buf, 0, (size_t)n * 512);
    if (fd >= 0 && pread(fd, buf, (size_t)n * 512, (off_t)(lba * 512)) < 0)
        fprintf(stderr, "ide: read error at sector %llu\n", (unsigned long long)lba);
    disk_extent_apply_read(lba, n, buf);
}

/* Write sectors through to the drive, then mirror the ones an extent maps
 * into that extent's store. The disk is written first and always: a store is
 * a stand-in for those bytes, not a replacement for the drive, so a host that
 * writes the firmware partition still leaves the card consistent. Returns 0
 * on success; a write the kernel refused is reported by the caller. */
int mach_disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    static fwguard_range fw_guard;
    static int fw_guard_ready;
    int view = getenv("PODIUM_DISK_VIEW") != NULL;
    if (vdisk_active()) {
        if (!vdisk_live()) return 0;                    /* old read-only folder disk */
        if (lba >= vdisk_sectors() || n > vdisk_sectors() - lba) return -1;
        return vdisk_write(lba, n, buf) == 0 ? 0 : -1;
    }
    extent_map_once();
    int fd = mach_disk_fd();
    int rc = 0;
    /* The guest's USB stack also writes through this path. Keep the firmware
     * partition out of reach here too; a host MAC/PC erase may replace the
     * media but not the OS that is running it. */
    if (fd >= 0 && !view) {
        if (!fw_guard_ready) {
            fwguard_detect(fd, &fw_guard);
            fw_guard_ready = 1;
        }
        if (fwguard_overlaps(&fw_guard, lba, n)) return -1;
    }
    /* In a view the small MBR file is not the authority: every data sector is
     * written to the real card partition through its extent.  Writing the
     * base file first would grow it into a second copy of the library. */
    if (fd >= 0 && !view && pwrite(fd, buf, (size_t)n * 512, (off_t)(lba * 512)) < 0)
        rc = -1;
    /* In a view the extents are the only place a write can land. A sector no
     * writable extent took (the MBR block, the read-only firmware, the gap
     * before the data volume, a refused pwrite) is reported as not written,
     * so the caller keeps it in its in-RAM overlay and the guest reads back
     * what it wrote, instead of the write vanishing. */
    if (disk_extent_write(lba, n, buf) != n && view)
        rc = -1;
    return rc;
}

uint64_t mach_disk_sectors(void) {
    struct stat st;
    /* A block view can be a small MBR file whose sectors come from extents;
     * the real disk's byte size is then the capacity, not the file's size. */
    const char *over = getenv("PODIUM_DISK_BYTES");
    if (over && *over)
        return strtoull(over, NULL, 0) / 512u;
    if (vdisk_active()) return vdisk_sectors();
    if (mach_disk_fd() >= 0 && fstat(mach_disk_fd(), &st) == 0) {
        /* A partition or whole disk (the vPod drive on the microSD) has no
         * file size; the block layer reports its byte size instead. */
#ifdef __linux__
        if (S_ISBLK(st.st_mode)) {
            uint64_t bytes = 0;
            if (ioctl(mach_disk_fd(), BLKGETSIZE64, &bytes) == 0) return bytes / 512;
            return 0;
        }
#endif
        return (uint64_t)st.st_size / 512;
    }
    return 0;
}

/* ---------- the virtual disk ----------
 * VDISK=<folder> builds the disk from a folder (vdisk.c), with
 * VDISK_FIRMWARE=<file> (the firmware partition) and VDISK_MANIFEST=<file>
 * (more files). The size and the free space are those of the folder's file
 * system, or VDISK_SIZE_MB and VDISK_FREE_MB. VDISK_OVERLAY=<file> keeps
 * the written sectors from one hibernate to the next cold boot, while the
 * layout stays the same. */
#define OVERLAY_MAGIC 0x31564f56u           /* "VOV1" */

int runner_open_vdisk(struct runner *r) {
    (void)r;
    const char *root = getenv("VDISK");
#ifndef _WIN32
    struct statfs fs;
#endif
    struct vdisk_config cfg = { root, getenv("VDISK_FIRMWARE"), getenv("VDISK_MANIFEST"),
                                getenv("VDISK_MANIFEST_EXTRA"), 0, 0, 0 };
    if (!root) return -1;
    if (s5l8702_enabled() && !getenv("VDISK_SECTOR_SIZE"))
        cfg.sector_size = 4096;
    const char *env_size = getenv("VDISK_SIZE_MB");
    uint64_t req_mb = (env_size && *env_size) ? strtoull(env_size, NULL, 0) : 0;
    if (req_mb > 0) {
        const char *env_free = getenv("VDISK_FREE_MB");
        cfg.size_bytes = req_mb << 20;
        cfg.free_bytes = (env_free && *env_free) ? strtoull(env_free, NULL, 0) << 20 : cfg.size_bytes / 2;
    } else {
#ifdef _WIN32
        ULARGE_INTEGER avail = {0}, total = {0};
        if (GetDiskFreeSpaceExA(root, &avail, &total, NULL)) {
            cfg.size_bytes = (uint64_t)total.QuadPart;
            cfg.free_bytes = (uint64_t)avail.QuadPart;
        }
#else
        if (statfs(root, &fs) == 0) {
            cfg.size_bytes = (uint64_t)fs.f_blocks * (uint64_t)fs.f_bsize;
            cfg.free_bytes = (uint64_t)fs.f_bavail * (uint64_t)fs.f_bsize;
        }
#endif
    }
    if (vdisk_open(&cfg)) return -1;
    fprintf(stderr, "vdisk: %s, %llu MB, %llu MB free, layout %08x\n", root,
            (unsigned long long)(vdisk_sectors() >> 11),
            (unsigned long long)(cfg.free_bytes >> 20), vdisk_layout_id());
    /* A Rockbox build keeps its own folder (.rockbox-<id>) on the disk and
     * must see it as /.rockbox. The exchange reads through the folder disk as
     * well (mach_disk_read_raw), so a fork on a player without a drive still
     * gets its own folder. A missing folder is reported, never shared. */
    if (rb_root_init() == RB_ROOT_MISSING) return RUNNER_EXIT_FORK_ROOT;
    return 0;
}

/* Load (save=0) or save (save=1) the written sectors to the overlay file.
 * 1 when the file was read or written, 0 when there is nothing to do or the
 * file could not be: the caller's log must say what happened, not what was
 * intended (a folder disk or an image has no overlay file, and a full or
 * unwritable /data must not read as a save). */
static int overlay_file(int save) {
    const char *path = getenv("VDISK_OVERLAY");
    uint32_t head[2] = { OVERLAY_MAGIC, vdisk_layout_id() }, got[2];
    if (!path || !vdisk_active()) return 0;
    if (save) {
        char tmp[512];
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        FILE *f = fopen(tmp, "wb");
        if (!f) return 0;
        int bad = snap_rw(f, head, sizeof head, 1) || ide_overlay_snapshot(f, 1);
        /* The file is the guest disk's edits: a host that installs a plugin
         * over USB must not lose them to a power cut just after the save. */
        if (fdatasync(fileno(f)) != 0) bad = 1;
        if (fclose(f) != 0) bad = 1;
        if (bad) return 0;
        return rename(tmp, path) == 0;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (!snap_rw(f, got, sizeof got, 0) && got[0] == head[0] && got[1] == head[1] && !ide_overlay_snapshot(f, 0))
        fprintf(stderr, "vdisk: the written sectors of %s\n", path);
    else
        fprintf(stderr, "vdisk: %s is for another layout, ignored\n", path);
    fclose(f);
    return 1;
}

/* ---------- snapshot ----------
 * guest-dram.bin has DRAM, snap.bin the rest: CPU state, IRAM and the device
 * state. If snap.bin is there at the start, the runner continues from it.
 * With DRAM in RAM, the snapshot copies DRAM to and from the file. */

/* Remove every part of a snapshot. A partial write must never be left next
 * to another file that it would be resumed with. */
static void snap_remove(void) {
    unlink(rpath("snap.bin"));
    unlink(rpath("snap.bin.tmp"));
    unlink(rpath("guest-dram.bin"));
    unlink(rpath("guest-dram.bin.tmp"));
}

/* Bytes free where the snapshot goes, 0 when it cannot be asked. A snapshot
 * that cannot fit must be skipped rather than attempted: see snapshot_save. */
static uint64_t snap_free_bytes(void) {
    struct statvfs st;
    const char *tmp = getenv("RUNNER_TMP");
    if (!tmp || !*tmp || statvfs(tmp, &st) != 0) return 0;
    return (uint64_t)st.f_bavail * (uint64_t)st.f_frsize;
}

/* The space snap.bin needs beside the DRAM copy: IRAM, the device state and
 * the COP. 4.4 MB measured on the 64 MB guest; 8 MB bounds it. */
#define SNAP_SIDE_MAX (8u << 20)

/* save != 0: DRAM to guest-dram.bin, else back. Returns 0 on success. A save
 * goes through a temporary name and is renamed when complete, so a short
 * write cannot replace the file an older snap.bin is paired with. */
static int dram_copy(int save) {
    FILE *f = fopen(rpath(save ? "guest-dram.bin.tmp" : "guest-dram.bin"), save ? "wb" : "rb");
    if (!f) return -1;
    int bad = snap_rw(f, (void *)(uintptr_t)GUEST_DRAM_BASE, GUEST_DRAM_SIZE, save);
    if (fclose(f) != 0) bad = 1;
    if (save && !bad && rename(rpath("guest-dram.bin.tmp"), rpath("guest-dram.bin")) != 0) bad = 1;
    return bad ? -1 : 0;
}

static void snapshot_save(const struct arm_cpu *c, const struct vcpu *v) {
#ifndef _WIN32
    struct statfs fs;
#endif
    const char *dir = getenv("RUNNER_TMP");
    const char *base = (dir && *dir) ? dir : RUNNER_TMP;
    if (!strncmp(base, "/run/", 5)) {
        fprintf(stderr, "snapshot: skipped on tmpfs %s\n", base);
        snap_remove();
        return;
    }
    if (statfs(base, &fs) == 0 && (uint64_t)fs.f_bavail * (uint64_t)fs.f_bsize < (96ULL << 20)) {
        fprintf(stderr, "snapshot: skipped (under 96 MB free at %s)\n", base);
        return;
    }
    struct gctx ctx;
    uint32_t magic = SNAP_MAGIC;
    FILE *f;
    g_snap_saved = 1;
    /* The DRAM copy is the whole guest RAM (64 MB here). /data is a 753 MB
     * partition that also holds the guest images, the mode file and the
     * settings that never reached the vPod drive; a snapshot that cannot
     * fit does not merely fail, it fills it, and the next start cannot
     * write its mode or its logs. Check first and cold boot instead: the
     * disk is the state that matters. */
    uint64_t need = (uint64_t)GUEST_DRAM_SIZE + SNAP_SIDE_MAX;
    uint64_t free_bytes = snap_free_bytes();
    if (free_bytes < need) {
        fprintf(stderr, "snapshot: needs %llu MB, %llu MB free: cold boot next start\n",
                (unsigned long long)(need >> 20), (unsigned long long)(free_bytes >> 20));
        snap_remove();
        return;
    }
    for (int i = 0; i < 16; i++) ctx.r[i] = c->r[i];
    ctx.cpsr = c->cpsr;
    if (!(f = fopen(rpath("snap.bin.tmp"), "wb"))) {
        snap_remove();
        return;
    }
    struct vcpu vv = *v;
    char build[sizeof g_build];
    uint64_t guest_us = cpu_guest_time_us();
    uint32_t layout = vdisk_layout_id();
    memcpy(build, g_build, sizeof build);
    int bad = snap_rw(f, &magic, sizeof magic, 1) || snap_rw(f, build, sizeof build, 1) ||
              snap_rw(f, &guest_us, sizeof guest_us, 1) || snap_rw(f, &layout, sizeof layout, 1) ||
              snap_rw(f, &ctx, sizeof ctx, 1) || snap_rw(f, &vv, sizeof vv, 1) ||
              snap_rw(f, (void *)(uintptr_t)GUEST_IRAM_BASE, GUEST_IRAM_SIZE, 1) || dev_snapshot(f, 1) ||
              cpu_cop_snapshot(f, 1);
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) bad = 1;
    fclose(f);
    if (!bad) {
        if (g_dram.ram) bad = dram_copy(1);
        else fsync(g_dram.fd);
    }
    if (bad) {
        fprintf(stderr, "snapshot: write error\n");
        snap_remove();
        return;
    }
    /* snap.bin is the marker: it is renamed last, after the DRAM file it
     * describes is in place under its final name. */
    if (rename(rpath("snap.bin.tmp"), rpath("snap.bin")) != 0) {
        fprintf(stderr, "snapshot: write error\n");
        snap_remove();
        return;
    }
    fprintf(stderr, "snapshot saved (pc=%08x cpsr=%08x)\n", c->r[15], vcpu_cpsr(v, c));
}

/* IRAM must be mapped. Returns 1 if the snapshot was loaded. */
static int snapshot_load(void) {
    uint32_t magic;
    FILE *f = fopen(rpath("snap.bin"), "rb");
    if (!f) return 0;
    char build[sizeof g_build];
    uint64_t guest_us = 0;
    uint32_t layout = 0;
    int ok = !snap_rw(f, &magic, sizeof magic, 0) && magic == SNAP_MAGIC &&
             !snap_rw(f, build, sizeof build, 0) && !memcmp(build, g_build, sizeof build) &&
             !snap_rw(f, &guest_us, sizeof guest_us, 0) && (cpu_set_guest_time_us(guest_us), 1) &&
             !snap_rw(f, &layout, sizeof layout, 0) && layout == vdisk_layout_id() &&
             !snap_rw(f, &g_snap_ctx, sizeof g_snap_ctx, 0) && !snap_rw(f, &g_snap_vcpu, sizeof g_snap_vcpu, 0) &&
             !snap_rw(f, (void *)(uintptr_t)GUEST_IRAM_BASE, GUEST_IRAM_SIZE, 0) && !dev_snapshot(f, 0) &&
             !cpu_cop_snapshot(f, 0);
    fclose(f);
    if (ok && g_dram.ram && dram_copy(0)) ok = 0;
    if (!ok) {
        fprintf(stderr, "snapshot: snap.bin is not usable, ignored\n");
        snap_remove();
    }
    return ok;
}

/* ---------- load ---------- */

/* Address ranges of the firmware image that hold code (retailOS 5G, the osos
 * build of 2013): the text segment and the load image of the IRAM code.
 * Source: the executed-code coverage measured during bring-up. The loader replaces privileged instructions only in
 * these ranges: outside them a word that looks like one is data (an
 * example is at 0x5b5634). */
/* The default ranges fit the retailOS image. Another guest image (Rockbox)
 * sets CODE_RANGES: "start-end,start-end" in hexadecimal, or "image" for the
 * whole loaded file. code_ranges_init() applies it when the image is loaded. */
#define MAX_CODE_RANGES 8
static struct { uint32_t start, end; } code_ranges[MAX_CODE_RANGES] = {
    { 0x000000, 0x300000 },
    { 0x716000, 0x735a00 },
};
static unsigned g_n_code_ranges = 2;

/* Replace the default code ranges from CODE_RANGES, if set. image_bytes is
 * the size of the loaded image, used by "image". Malformed input keeps the
 * defaults and is logged. */
static void code_ranges_init(size_t image_bytes) {
    const char *e = getenv("CODE_RANGES");
    unsigned n = 0;
    if (!e || !*e) return;
    if (!strcmp(e, "image")) {
        code_ranges[0].start = 0;
        code_ranges[0].end = (uint32_t)(image_bytes & ~3u);
        g_n_code_ranges = 1;
    } else {
        while (*e && n < MAX_CODE_RANGES) {
            char *end;
            unsigned long a = strtoul(e, &end, 16), b;
            if (*end != '-') break;
            b = strtoul(end + 1, &end, 16);
            if (b <= a) break;
            code_ranges[n].start = (uint32_t)a;
            code_ranges[n].end = (uint32_t)b;
            n++;
            e = *end == ',' ? end + 1 : end;
        }
        if (*e || !n) {
            fprintf(stderr, "loader: CODE_RANGES not understood; using the defaults\n");
            return;
        }
        g_n_code_ranges = n;
    }
    fprintf(stderr, "loader: %u code range(s), first %#x-%#x\n", g_n_code_ranges,
            code_ranges[0].start, code_ranges[0].end);
}

/* The loader patched the code ranges once (privtrap.c, pv.c), so native
 * execution already relies on this: the firmware does not change its code.
 * The JIT then need not compare its blocks there in each new epoch. The
 * same DRAM is at the DRAM base (before the remap), at 0 and at the
 * aliases. Page 0 is left out: the exception vectors can change. */
static void static_code_ranges(void) {
    static const uint32_t base[] = { 0, LOW_ALIAS, GUEST_DRAM_BASE, GUEST_DRAM_BASE | ALIAS_BIT26,
                                     GUEST_DRAM_BASE | ALIAS_UNCACHED };
    for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++)
        for (unsigned i = 0; i < g_n_code_ranges; i++) {
            uint32_t lo = code_ranges[i].start < PAGE0_END ? PAGE0_END : code_ranges[i].start;
            jit_static_code(base[b] + lo, base[b] + code_ranges[i].end);
        }
}

struct runner *runner_create(void) {
    struct runner *r = calloc(1, sizeof *r);
    if (!r) { perror("alloc"); exit(1); }
    r->disk_fd = -1;
    g_r = r;
    dev_reset();
    return r;
}

/* ---------- image patches ----------
 * IMAGE_PATCHES=<file>: word patches applied to the copy of the guest image
 * in DRAM when it is loaded, before the paravirtual and trap rewriting. This
 * is how host features hook into a firmware without changing the image file:
 * the player's installed firmware is never written.
 *
 * The set is all-or-nothing (image_patch.c): a word that does not match the
 * firmware actually installed refuses the whole set, so a retail revision, a
 * re-signed distribution or another model boots exactly as its maker shipped
 * it instead of half-patched. A snapshot resume does not re-apply patches;
 * the saved memory already contains them. */
void image_patches_apply_path(uint32_t *image, size_t bytes, const char *path) {
    char why[IMAGE_PATCH_WHY], applied[256] = {0};
    struct stat st;
    int count;

    if (!path || !*path) return;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        /* A directory holds one set per firmware build (image_patch.h). The
         * one that matches is applied; a build with no set boots unmodified,
         * which is how a modified or retail distribution behaves. */
        count = image_patch_apply_dir(path, image, bytes, applied, sizeof applied, why, sizeof why);
        if (count < 0) {
            fprintf(stderr, "patches: %s; none applied\n", why);
            return;
        }
        if (count > 0)
            fprintf(stderr, "patches: %d applied from %s/%s\n", count, path, applied);
        else
            fprintf(stderr, "patches: %s; the firmware boots unmodified\n", why);
        return;
    }
    count = image_patch_apply(image, bytes, path, why, sizeof why);
    if (count < 0) {
        fprintf(stderr, "patches: %s; none applied (another firmware build?)\n", why);
        return;
    }
    if (count > 0)
        fprintf(stderr, "patches: %d applied from %s\n", count, path);
}

static size_t identity_line(const char *path, char *out, size_t n);

/* Put the player's FireWire GUID where the flash holds it (low word, then
 * high, at 0x4034 on the Video). Rockbox builds its USB serial from exactly
 * these 8 bytes; with a blank flash it presented "3000...0", so a computer saw
 * a different iPod under Rockbox than under the retail OS and Linux. A
 * nor.bin dumped from a real iPod keeps its own value. */
static void nor_identity(void) {
    char guid[20];
    uint32_t w[2];
    memcpy(w, nor_buf + 0x4034, 8);
    if (w[0] || w[1]) return;
    if (identity_line("/data/podium/firewire-guid", guid, sizeof guid) != 16) return;
    uint64_t g = strtoull(guid, NULL, 16);
    w[0] = (uint32_t)g;
    w[1] = (uint32_t)(g >> 32);
    memcpy(nor_buf + 0x4034, w, 8);
}

static struct arm_cpu g_s5l_entry;
static int g_s5l_ready;

int runner_load_osos(struct runner *r, const char *path) {
    if (s5l8702_enabled()) {
        (void)r;
        if (s5l8702_init_memory(&g_page0) != 0) return -1;
        s5l8702_update_direct(mach_direct, g_page0);
        if (!getenv("PODIUM_NO_PV") && pv_init())
            fprintf(stderr, "loader: no paravirtual page at %#x\n", PV_BASE);
        if (s5l8702_load_image(path, &g_s5l_entry) != 0) return -1;
        /* The Y2's USB port reaches this machine's DWC2 core, not the ARC. */
        usb_bridge_dwc2_install();
        g_s5l_ready = 1;
        return 0;
    }
    const char *qd = getenv("QBOOT_DRAM");              /* a recorded DRAM capture, not the osos image */
    FILE *f;
    (void)r;
    if (qd) path = qd;
    if ((f = fopen(rpath("nor.bin"), "rb")) != NULL) {
        size_t got = fread(nor_buf, 1, sizeof nor_buf, f);
        fclose(f);
        (void)got;
    }
    uint32_t rev = hw_revision();
    memcpy(nor_buf + NOR_HW_REVISION_OFF, &rev, 4);
    nor_identity();

    /* main() made sure that no host mapping uses a guest address range */
    if (mmap((void *)(uintptr_t)GUEST_IRAM_BASE, GUEST_IRAM_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return -1;
    if (dram_backing_open(&g_dram, GUEST_DRAM_SIZE, rpath("guest-dram.bin")) < 0) return -1;
    void *p = mmap((void *)(uintptr_t)GUEST_DRAM_BASE, GUEST_DRAM_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_SHARED | MAP_FIXED, g_dram.fd, 0);
    if (p == MAP_FAILED) return -1;
    update_direct();
    static_code_ranges();
    if (pv_init()) fprintf(stderr, "loader: no paravirtual page at %#x\n", PV_BASE);

    if (snapshot_load()) {
        g_have_snap = 1;
        return 0;
    }
    dev_reset();                                        /* a snapshot that failed to load left partial state */
    if (!(f = fopen(path, "rb"))) return -1;
    size_t n = fread(p, 1, GUEST_DRAM_SIZE, f);
    fclose(f);
    image_patches_apply_path((uint32_t *)p, n, getenv("IMAGE_PATCHES"));
    /* The firmware's interrupt mask functions run natively (pv.c) */
    if (pv_active() && !(getenv("PV") && !atoi(getenv("PV"))))
        fprintf(stderr, "loader: %d interrupt mask functions paravirtual\n", pv_patch((uint32_t *)p, n / 4));
    /* Whole-function hooks, when HLE names them (hle.c) */
    if (pv_active() && hle_patch((uint32_t *)p, n / 4))
        fprintf(stderr, "loader: hooks installed\n");
    /* Replace the privileged instructions of the firmware with trap words (privtrap.h) */
    size_t count = 0;
    code_ranges_init(n);
    for (unsigned i = 0; i < g_n_code_ranges; i++)
        if (code_ranges[i].end <= n)
            count += priv_patch((uint32_t *)p + code_ranges[i].start / 4,
                                (code_ranges[i].end - code_ranges[i].start) / 4);
    fprintf(stderr, "loader: %zu bytes, %zu privileged instructions replaced with trap words\n", n, count);
    probe_install((uint32_t *)p);
    return n > 0 ? 0 : -1;
}

/* ---------- probes ----------
 * PROBE=addr,addr,...: the loader puts an undefined instruction at each
 * guest code address. The first time the guest gets there, the runner logs
 * it with the guest time, puts the original word back and continues. A
 * debug aid: it shows if and when the guest runs a function. */

#define MAX_PROBES 16
#define PROBE_WORD 0xe7fdeffeu              /* UDF #0xdefe: not a trap word */
static struct { uint32_t addr, word; } g_probe[MAX_PROBES];
static int g_n_probe;

static void probe_install(uint32_t *image) {
    const char *e = getenv("PROBE");
    char *end;
    while (e && *e && g_n_probe < MAX_PROBES) {
        uint32_t a = (uint32_t)strtoul(e, &end, 0) & ~3u;
        if (end == e) break;
        if (a < 0x300000u) {
            g_probe[g_n_probe].addr = a;
            g_probe[g_n_probe].word = image[a / 4];
            image[a / 4] = PROBE_WORD;
            g_n_probe++;
        }
        e = *end == ',' ? end + 1 : end;
    }
    if (g_n_probe) fprintf(stderr, "probe: %d addresses\n", g_n_probe);
}

int mach_probe_hit(uint32_t pc, uint32_t lr) {
    uint32_t a = pc & 0x03ffffffu;                      /* any alias of the low window */
    if (a >= GUEST_DRAM_BASE) a -= GUEST_DRAM_BASE;
    for (int i = 0; i < g_n_probe; i++) {
        if (g_probe[i].addr != a || !g_probe[i].word) continue;
        uint32_t *w = (uint32_t *)(uintptr_t)(GUEST_DRAM_BASE + a);
        *w = g_probe[i].word;
        __builtin___clear_cache((char *)w, (char *)(w + 1));
        g_probe[i].word = 0;
        fprintf(stderr, "probe: guest at %08x, lr %08x (guest time %llu ms)\n", a, lr,
                (unsigned long long)(cpu_guest_time_us() / 1000));
        return 1;
    }
    return 0;
}

/* Say once, at open, when the disk names no firmware image.
 *
 * The OS mounts resource volume 4 (the fonts) from the firmware partition the
 * disk's own MBR names: the first entry whose type is 0x00 or 0x3F, whose
 * start and size are counted in 4096-byte blocks, and whose first block must
 * carry `]ih[` at +0x100 (find_image, 0x806ec1c). With no header the mount
 * fails, the font registry stays empty, the font lookup returns NULL and the
 * guest panics through that null face (PC 0x0817b444). The guest cannot say
 * any of that from its screen, so the layer says it here, once. It is a report
 * about the disk, not a knob: the disk is repaired with tools/classic-disk-repair.
 */
static void firmware_partition_report(void) {
    unsigned char mbr[512], blk[512];
    /* Read the disk the guest reads, not the bare image: with a view
     * (DISK_EXTENTS) the MBR block and the firmware partition live in the
     * extents, and the raw image is only the 4 KiB MBR block. */
    mach_disk_read(0, 1, mbr);
    if (mbr[0] == 'E' && mbr[1] == 'R') return;          /* an Apple Partition Map */
    if (mbr[510] != 0x55 || mbr[511] != 0xaa) return;    /* no MBR to read */
    for (int i = 0; i < 4; i++) {
        const unsigned char *e = mbr + 446 + i * 16;
        uint32_t start = (uint32_t)e[8] | ((uint32_t)e[9] << 8) |
                         ((uint32_t)e[10] << 16) | ((uint32_t)e[11] << 24);
        if ((e[4] != 0x00 && e[4] != 0x3f) || !start) continue;
        for (uint32_t unit = 4096; unit >= 512u; unit /= 8u) {
            mach_disk_read((uint64_t)start * (unit / 512u), 1, blk);
            if (blk[0x100] == 0x5d && blk[0x101] == 0x69 &&
                blk[0x102] == 0x68 && blk[0x103] == 0x5b) return;   /* ']ih[' */
        }
    }
    fprintf(stderr, "disk: no partition carries a firmware image header (']ih[' at +0x100); the "
                    "resource volume cannot mount and a retail/RepriseOS guest panics through a "
                    "null font - repair the disk with tools/classic-disk-repair\n");
}

int runner_load_disk(struct runner *r, const char *path) {
    r->disk_fd = open(path, O_RDWR);
    if (r->disk_fd < 0 && (errno == EROFS || errno == EACCES || !getenv("DISK_WRITE"))) {
        /* Keep booting with the Classic image (backed by the in-RAM sector overlay
         * when writes cannot reach storage) instead of failing or switching images. */
        r->disk_fd = open(path, O_RDONLY);
        if (r->disk_fd >= 0)
            fprintf(stderr, "disk: opened %s read-only\n", path);
    }
    if (r->disk_fd < 0) return -1;
    /* ROCKBOX_ROOT: a Rockbox build's own folder. A build whose folder is not
     * on the disk must not start on the stock one; the front end turns this
     * exit code into a message instead of a silently shared /.rockbox. */
    if (rb_root_init() == RB_ROOT_MISSING) return RUNNER_EXIT_FORK_ROOT;
    firmware_partition_report();
    return 0;
}

/* ---------- a recorded machine capture (qboot) ---------- */

/* Rebuild the device state of a recorded capture: replay the device
 * accesses logged before the capture point. Line format: "<addr> R|W <value> <size>". A read of USEC_TIMER
 * gives the timer value at the capture point. Returns the number of read
 * values that differ from the recorded values, or -1. */
static long qboot_replay(const char *path, uint32_t *usec) {
    FILE *f = fopen(path, "r");
    char line[128];
    unsigned long n = 0;
    long mismatch = 0;
    if (!f) return -1;
    g_dev_replay = 1;
    dev_set_access_pc(0);
    while (fgets(line, sizeof line, f)) {
        unsigned addr, val, size;
        char rw;
        if (sscanf(line, "%x %c %x %u", &addr, &rw, &val, &size) != 4) continue;
        if (addr == 0x60005010 && rw == 'R') { *usec = val; continue; }
        uint32_t v = val, mask = size >= 4 ? 0xffffffffu : (1u << (8 * size)) - 1;
        n++;
        if (rw == 'W') { dev_access(addr, 1, &v, (int)size); continue; }
        v = 0;
        dev_access(addr, 0, &v, (int)size);
        if ((v ^ val) & mask) {
            if (mismatch < 20)
                fprintf(stderr, "qboot: replay line %lu: read %08x gives %08x, the capture had %08x\n",
                        n, addr, v & mask, val & mask);
            mismatch++;
        }
    }
    fclose(f);
    g_dev_replay = 0;
    fprintf(stderr, "qboot: replayed %lu device accesses, %ld read values differ from the capture\n", n, mismatch);
    return mismatch;
}

/* QBOOT_CTX (r0-r15, cpsr), QBOOT_BANK (sp/lr of each CPU mode),
 * QBOOT_IRAM (IRAM dump), QBOOT_MMIO (device accesses before the capture).
 * QBOOT_DRAM made runner_load_osos load the DRAM dump. Returns 1 if the
 * capture was loaded. */
static int qboot_load(struct arm_cpu *cpu, struct vcpu *v) {
    static const char *const names[VCPU_BANKS] = { "usr", "fiq", "irq", "svc", "abt", "und" };
    const char *path = getenv("QBOOT_CTX");
    unsigned w[17];
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return 0;
    for (int i = 0; i < 17; i++)
        if (fscanf(f, "%x", &w[i]) != 1) { fclose(f); fprintf(stderr, "qboot: bad context file\n"); exit(1); }
    fclose(f);
    for (int i = 0; i < 16; i++) cpu->r[i] = w[i];
    cpu->cpsr = w[16] & VCPU_HOST_MASK;
    vcpu_reset(v, w[16]);

    if ((path = getenv("QBOOT_BANK")) != NULL && (f = fopen(path, "r")) != NULL) {
        char name[8];
        unsigned sp, lr;
        while (fscanf(f, "%7s %x %x", name, &sp, &lr) == 3)
            for (int b = 0; b < VCPU_BANKS; b++)
                if (!strcmp(name, names[b]) && b != vcpu_bank(v->mode)) { v->sp[b] = sp; v->lr[b] = lr; }
        fclose(f);
    } else {
        fprintf(stderr, "qboot: no QBOOT_BANK: the stack pointers of the other CPU modes are zero\n");
    }
    if ((path = getenv("QBOOT_IRAM")) != NULL && (f = fopen(path, "rb")) != NULL) {
        uint32_t *iram = (uint32_t *)(uintptr_t)GUEST_IRAM_BASE;
        size_t n = fread(iram, 1, GUEST_IRAM_SIZE, f);
        fclose(f);
        fprintf(stderr, "qboot: iram %zu bytes, %zu trap words\n", n, priv_patch(iram, n / 4));
    }
    uint32_t usec = 0;
    if ((path = getenv("QBOOT_MMIO")) == NULL || qboot_replay(path, &usec) < 0)
        fprintf(stderr, "qboot: no QBOOT_MMIO: the devices are in their reset state\n");
    if (!dev_remapped()) {
        fprintf(stderr, "qboot: the capture has no DRAM remap in its device accesses\n");
        exit(1);
    }
    mach_remap_dram();
    timers_resume(usec);
    fprintf(stderr, "qboot: resume pc=%08x cpsr=%08x sp=%08x usec=%08x\n", w[15], w[16], w[13], usec);
    return 1;
}

/* Read the first line of a /data/podium identity file into out, keeping only
 * the characters allowed in it (upper-case letters and digits). Returns the
 * length kept, 0 when the file is missing or empty. */
static size_t identity_line(const char *path, char *out, size_t n) {
    char raw[64];
    size_t k = 0;
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (!f) return 0;
    if (fgets(raw, sizeof raw, f)) {
        for (const char *c = raw; *c && k + 1 < n; c++) {
            char u = (*c >= 'a' && *c <= 'z') ? (char)(*c - 32) : *c;
            if ((u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z')) out[k++] = u;
        }
    }
    out[k] = 0;
    fclose(f);
    return k;
}

/* Put the player's identity into the boot ROM's handoff block, the way a real
 * iPod's ROM copies it out of its own flash. The firmware reads its serial
 * (+0x18), its FireWire GUID (+0x38, low word then high) and its model number
 * (+0x98) from here: the GUID becomes the USB iSerialNumber and the
 * FireWireGUID that iTunes, Finder and libgpod key an iPod on, and the serial
 * and model fill its SysInfoExtended. Left zero, the guest presented
 * "0000000000000000", which a Mac does not take for a usable iPod. The values
 * come from the same files Linux's own iPod presentation uses, so the guest's
 * USB and Linux's alternative sync mode are one iPod to a computer. */
static void handoff_identity(uint8_t *blk) {
    char serial[16], guid[20], model[16];
    const char *board = "iPod M25";                     /* the Video family's boot ROM name */
    memcpy(blk + 0x08, board, strlen(board));
    if (identity_line("/data/podium/apple-serial", serial, sizeof serial) >= 11)
        memcpy(blk + 0x18, serial, strlen(serial));
    if (identity_line("/data/podium/firewire-guid", guid, sizeof guid) == 16) {
        uint64_t g = strtoull(guid, NULL, 16);
        uint32_t lo = (uint32_t)g, hi = (uint32_t)(g >> 32);
        memcpy(blk + 0x38, &lo, 4);
        memcpy(blk + 0x3c, &hi, 4);
    } else {
        fprintf(stderr, "identity: no FireWire GUID in /data/podium/firewire-guid; the guest's USB serial is zero\n");
    }
    /* The same model numbers Linux's identity profiles report for the Video. */
    snprintf(model, sizeof model, "%s", hw_revision() == 0x000b0010u ? "MA450" : "MA002");
    memcpy(blk + 0x98, model, strlen(model));
    memcpy(blk + 0x88, "1.00    ", 8);                  /* measured on hardware, meaning unknown */
    fprintf(stderr, "identity: serial %s guid %s model %s\n", serial[0] ? serial : "-",
            guid[0] ? guid : "-", model);
}

/* cold boot: what the boot ROM leaves in IRAM for the firmware */
static void cold_boot_iram(void) {
    uint32_t *iw = (uint32_t *)(uintptr_t)GUEST_IRAM_BASE, *gw = (uint32_t *)(uintptr_t)GUEST_DRAM_BASE;
    uint32_t blk = 0x4001fe00 - GUEST_IRAM_BASE;
    for (uint32_t d = 0x40018000; d < 0x40020000; d += 4) {
        uint32_t src = d - 0x3cea234;
        if (src + 4 <= 0x735a00) iw[(d - GUEST_IRAM_BASE) / 4] = gw[src / 4];
    }
    iw[blk / 4 + 0x04 / 4] = 0x100;                       /* SysInfo length */
    iw[blk / 4 + 0x84 / 4] = hw_revision();
    handoff_identity((uint8_t *)iw + blk);
    iw[blk / 4 + 0xe0 / 4] = GUEST_DRAM_SIZE;             /* SDRAM size */
    iw[(0x4001ff18 - GUEST_IRAM_BASE) / 4] = 0x53797349;  /* "IsyS" */
    iw[(0x4001ff1c - GUEST_IRAM_BASE) / 4] = 0x4001fe00;  /* pointer to the block */
}

static void on_term(int sig);
static void on_shutdown(int sig);

void runner_run(struct runner *r) {
    struct arm_cpu cpu;
    struct vcpu v;
    struct sigaction sa;
    (void)r;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sa.sa_flags = SA_ONSTACK | SA_RESTART;              /* it can come while guest code runs natively */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sa.sa_handler = on_shutdown;
    sigaction(SIGUSR2, &sa, NULL);
    memset(&cpu, 0, sizeof cpu);
    if (s5l8702_enabled() && g_s5l_ready) {
        cpu = g_s5l_entry;
        vcpu_reset(&v, VCPU_SVC | VCPU_I | VCPU_F);
        fprintf(stderr, "runner: S5L8702 cold boot at %08x (sp %08x)\n", cpu.r[15], cpu.r[13]);
        cpu_run(&cpu, &v);
        return;
    }
    if (g_have_snap) {
        for (int i = 0; i < 16; i++) cpu.r[i] = g_snap_ctx.r[i];
        cpu.cpsr = g_snap_ctx.cpsr & VCPU_HOST_MASK;
        v = g_snap_vcpu;
        if (dev_remapped()) mach_remap_dram();
        fprintf(stderr, "runner: resume from snapshot pc=%08x\n", cpu.r[15]);
    } else if (qboot_load(&cpu, &v)) {
        /* qboot_load set the state */
    } else {
        cold_boot_iram();
        g_cold_boot = 1;
        overlay_file(0);
        cpu.r[15] = GUEST_DRAM_BASE;                    /* reset state of the core, at the image start */
        vcpu_reset(&v, VCPU_SVC | VCPU_I | VCPU_F);
        timers_resume(0);
        fprintf(stderr, "runner: cold boot at %08x\n", cpu.r[15]);
    }
    cpu_run(&cpu, &v);
}

/* Remove any saved hibernation snapshot so the next start cold-boots from
 * the freshly committed disk state rather than restoring stale RAM. */
static void drop_snapshots(void) {
    snap_remove();
}

void mach_disk_sync(void) {
    if (s5l8702_enabled()) s5l8702_disk_flush();
    if (vdisk_live()) vdisk_flush();
    disk_extent_sync();
    if (g_r && g_r->disk_fd >= 0)
        fdatasync(g_r->disk_fd);
}

void runner_destroy(struct runner *r) {
    mach_disk_sync();
    if (r->disk_fd >= 0) close(r->disk_fd);
    free(r);
}

/* ---------- housekeeping ---------- */

/* Key input from stdin and from the file "keys" (the UI front end writes
 * there): see wheel_key() for the characters. */
/* KEY_LOG=1: the time from a key to the next present */
static int g_key_log = -1;
static uint64_t g_key_ns;                               /* the host time of a key that no present answered */
/* Set by poll_input() when a key arrives, consumed by the sleep loop. */
static volatile int g_key_wake;

static uint64_t host_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* The clicker ticked. The value is the length of the click in the
 * firmware's audio: 11.4 ms (502 samples at 44.1 kHz, measured). The click
 * is heard through the audio output (dev_i2s.c, i2s_click); the event stays
 * for a front end that also wants to vibrate. It is sent only when a tick
 * really started: Clicker Off and CLICKER=0 must be silent on the motor too.
 * hz 0 is the default tick (Video's piezo GPIO, or a legacy caller). */

void mach_click_tone(uint32_t hz, uint32_t dur_ms) {
    if (g_dev_replay) return;
    i2s_click();
    if (i2s_click_feedback())
        frameout_event(FRAMEOUT_EVENT_CLICK,
                       ((hz & 0xffffu) << 16) | (dur_ms & 0xffffu));
}

void mach_click(void) { mach_click_tone(0, 0); }

/* Front-end fallback for a guest with no modelled piezo (Video). S5L8702
 * guests drive Timer A themselves, so they never come here. */
void mach_click_host(void) {
    if (g_dev_replay) return;
    if (i2s_click_host())
        frameout_event(FRAMEOUT_EVENT_CLICK, 0);
}

/* The headphone volume of the codec: the app applies it to its audio track,
 * at once. A scale of the samples here would come as late as the app's
 * audio buffer (0.5 s or more). */
void mach_volume(uint32_t left_cb, uint32_t right_cb) {
    fprintf(stderr, "codec: volume %u/%u cB\n", left_cb, right_cb);
    i2s_set_volume(left_cb, right_cb);
    if (!g_dev_replay) frameout_state(FRAMEOUT_EVENT_VOLUME, (left_cb & 0xffffu) | (right_cb & 0xffffu) << 16);
}

/* The firmware's clicker preference, from the route hook when it is present. */
void mach_clicker_route(uint32_t route) {
    i2s_set_clicker_route(route);
}

/* The backlight (dev_backlight.c): the app sets the screen brightness. A
 * state of the frame stream: a new reader gets the last level. */
void mach_backlight(int level) {
    if (level == 0 || level == 32) fprintf(stderr, "backlight: level %d\n", level);
    if (!g_dev_replay) frameout_state(FRAMEOUT_EVENT_BACKLIGHT, (uint32_t)level);
}

void mach_key_log_present(void) {
    if (!g_key_ns) return;
    fprintf(stderr, "key: present %llu ms after the key\n", (unsigned long long)((host_ns() - g_key_ns) / 1000000u));
    g_key_ns = 0;
}

/* Hibernate: save a snapshot and exit, as a sleeping iPod keeps its state.
 * The next start resumes from it (snapshot_load()). SIGTERM asks for it,
 * as does the input byte 'Z', and with HIBERNATE_ON_EOF=1 the end of stdin.
 * The app uses SIGTERM: su kept the stdin of a runner open for about two
 * minutes after its app was gone. */
static volatile sig_atomic_t g_hibernate;
static volatile sig_atomic_t g_shutdown_requested;

static void on_term(int sig) {
    (void)sig;
    g_hibernate = 1;                                    /* the next housekeeping saves and exits */
}

static void on_shutdown(int sig) {
    (void)sig;
    g_shutdown_requested = 1;                           /* next PMU GOSTDBY exits after syncing disk */
}

void mach_request_reboot(void) {
    overlay_file(1);
    mach_disk_sync();
    drop_snapshots();
    fprintf(stderr, "runner: guest requested reboot\n");
    fflush(stderr);
    _exit(75);
}

void mach_request_poweroff(void) {
    static time_t last_log;
    const char *env = getenv("EXIT_ON_POWEROFF");
    int allow_exit = g_shutdown_requested || (env && atoi(env) != 0);

    overlay_file(1);
    mach_disk_sync();
    if (allow_exit) {
        drop_snapshots();
        fprintf(stderr, "runner: guest powered off cleanly\n");
        fflush(stderr);
        _exit(0);
    }
    time_t now = time(NULL);
    if (now - last_log >= 10) {
        last_log = now;
        fprintf(stderr, "pmu: OOCC1 GOSTDBY (guest standby/poweroff)\n");
    }
}

/* The keys that make one click: a wheel detent, a button press, or Select.
 * The lowercase releases (c/m/b/f/p) and 0 are not presses. */
static int click_key(char c) {
    return c == 'e' || c == 'q' || c == 'C' || c == 'M' || c == 'B' ||
           c == 'F' || c == 'P' || c == '\n' || c == '\r' || c == ' ';
}

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
/* The web front end stages control bytes in a JS queue; the page sends the
 * same bytes the native app writes into the "keys" file (wheel frames,
 * hold presses and releases, detents). */
EM_JS(int, vpod_web_poll_keys, (char *buf, int max), {
    var q = Module._vpodKeys || (Module._vpodKeys = []);
    if (!q.length) return 0;
    var take = Math.min(q.length, max);
    for (var i = 0; i < take; i++) HEAPU8[buf + i] = q[i] & 0xff;
    q.splice(0, take);
    return take;
});
/* One beat a second: guest microseconds against wall milliseconds, so the
 * page can show emulation speed without the worker answering messages while
 * the guest loop runs. */
EM_JS(void, vpod_web_beat, (uint64_t guest_us, uint64_t wall_ms), {
    var post = typeof postMessage === "function" ? postMessage : (globalThis && globalThis.postMessage ? globalThis.postMessage.bind(globalThis) : null);
    if (post) post({ type: "beat", guest_us: guest_us, wall_ms: wall_ms });
});
#endif

static void key_dispatch(char c) {
    if (s5l8702_enabled()) s5l8702_wheel_key(c);
    else wheel_key(c);
    if (click_key(c) && !s5l8702_enabled())
        mach_click_host();
}

static int is_hex_byte(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static void poll_input(void) {
    static int nonblock, pressed, on_eof = -1, keys_fd = -1;
    static char frame_kind;
    static int frame_need;
    if (on_eof < 0) on_eof = getenv("HIBERNATE_ON_EOF") && atoi(getenv("HIBERNATE_ON_EOF"));
    if (g_key_log < 0) g_key_log = getenv("KEY_LOG") != NULL;
    char buf[64];
    ssize_t n;
#ifdef __EMSCRIPTEN__
    /* Web: the page posts the same control bytes the front end writes into
     * the keys file (wheel frames, hold presses, detents); the queue is
     * drained here on every housekeeping tick. */
    n = vpod_web_poll_keys(buf, sizeof buf);
    if (n > 0) {
        fprintf(stderr, "keys: %zd web bytes\n", n);
        g_key_wake = 1;
        if (g_key_log && !g_key_ns) g_key_ns = host_ns();
        goto parse_bytes;
    }
    /* A beat a second keeps the page's speed meter alive while the guest
     * loop occupies this worker. */
    {
        static uint64_t next_beat_ns;
        uint64_t now = host_ns();
        if (now >= next_beat_ns) {
            next_beat_ns = now + 1000000000ull;
            vpod_web_beat(cpu_guest_time_us(), now / 1000000ull);
        }
    }
    return;
#endif
    if (!nonblock) {
        int fl = fcntl(0, F_GETFL, 0);
        if (fl >= 0) fcntl(0, F_SETFL, fl | O_NONBLOCK);
        nonblock = 1;
    }
    if (pressed && !frame_kind) { key_dispatch(0); pressed = 0; } /* release the button of the last call */
    if (usb_bridge_take_touch()) { key_dispatch('T'); g_key_wake = 1; }
    n = read(0, buf, sizeof buf);
    if (n == 0 && on_eof) g_hibernate = 1;
    if (n <= 0) {
        /* Keep the key FIFO open: this runs every housekeeping tick (100/s),
         * and reopening it each time was 100 open/close pairs a second for the
         * whole session. A stale descriptor is closed once and retried. */
        if (keys_fd < 0) keys_fd = open(rpath("keys"), O_RDONLY | O_NONBLOCK);
        if (keys_fd < 0) return;
        n = read(keys_fd, buf, sizeof buf);
        if (n < 0 && errno != EAGAIN && errno != EINTR) {
            close(keys_fd);
            keys_fd = -1;
        }
    }
parse_bytes: ;
    for (ssize_t i = 0; i < n; i++) {
        char ch = buf[i];
        if (frame_kind) {
            if (!ch) continue;
            if (frame_kind == '@' && !is_hex_byte(ch)) {
                frame_kind = 0;
                frame_need = 0;
            } else {
                if (s5l8702_enabled()) s5l8702_wheel_key(ch);
                else wheel_key(ch);
                if (--frame_need <= 0) frame_kind = 0;
                continue;
            }
        }
        if (ch == 'Z') { g_hibernate = 1; continue; }
        if (ch == '@' || ch == '~' || ch == '%') {
            if (s5l8702_enabled()) s5l8702_wheel_key(ch);
            else wheel_key(ch);
            frame_kind = ch;
            frame_need = (ch == '@') ? 2 : (ch == '%') ? 4 : 1;
            continue;
        }
        key_dispatch(ch);
        pressed = 1;
    }
    if (n > 0) g_key_wake = 1;
    if (n > 0 && g_key_log && !g_key_ns) g_key_ns = host_ns();
}

#ifdef __EMSCRIPTEN__
int cpu_web_step(void);
int cpu_web_active(void);
/* Called by the web worker pump between event-loop turns: drain queued page
 * input first, then run one cooperative guest slice. */
EMSCRIPTEN_KEEPALIVE int vpod_web_step(void) {
    poll_input();
    return cpu_web_step();
}
EMSCRIPTEN_KEEPALIVE int vpod_web_active(void) {
    return cpu_web_active();
}
#endif

/* Export /run/podium/guest-power ("booting", "active", "screen-off-playing",
 * or "idle") at most once per second and only when the state changes so radio
 * powerlink reacts without polling overhead. A guest that has not lit its
 * panel yet is starting, not asleep: both show a zero backlight, and calling
 * boot a sleep made the front end blank the boot screen. */
static void guest_power_poll(void) {
    static uint64_t next_check_ms, silent_since_ms, boot_ms;
    static char last_state[32];
    static int lit_once;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
    if (now_ms < next_check_ms) return;
    next_check_ms = now_ms + 1000ULL;
    if (boot_ms == 0) boot_ms = now_ms;

    int bl = s5l8702_enabled() ? s5l8702_backlight_level() : backlight_level();
    int playing = s5l8702_enabled() ? s5l8702_audio_active() : (dma_next_deadline_us() != 0);
    const char *state;
    if (bl > 0) lit_once = 1;
    if (!lit_once && now_ms - boot_ms < 60000ULL) {
        state = "booting";
    } else if (bl > 0) {
        state = "active";
        silent_since_ms = now_ms;
    } else if (playing) {
        state = "screen-off-playing";
        silent_since_ms = now_ms;
    } else {
        if (silent_since_ms == 0) silent_since_ms = now_ms;
        state = (now_ms - silent_since_ms >= 60000ULL) ? "idle" : "screen-off-playing";
    }
    if (strcmp(state, last_state) == 0) return;

    (void)mkdir("/run/podium", 0755);
    int fd = open("/run/podium/.guest-power.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char buf[40];
        int n = snprintf(buf, sizeof(buf), "%s\n", state);
        if (n > 0) {
            ssize_t w = write(fd, buf, (size_t)n);
            (void)w;
        }
        close(fd);
        (void)rename("/run/podium/.guest-power.tmp", "/run/podium/guest-power");
    }
    snprintf(last_state, sizeof(last_state), "%s", state);
}

/* Now Playing for the host: the track the guest opened (media.c follows the
 * guest's own disk reads) and whether the guest's audio is playing. Both are
 * frameout states, so a new reader gets them again; the track's volume path
 * goes to $RUNNER_TMP/nowplaying (line 1 path, line 2 serial) for the host to
 * resolve metadata from the drive's own iTunesDB, never touching the guest.
 * The track is announced when the path changes: the guest re-reads a file's
 * first cluster while streaming it, which is the same track. Playing is
 * reported after two seconds of continuous audio, so a UI beep is not
 * mistaken for playback. */
static char np_track_path[256];
static int np_track_serial = -1, np_playing = -1;
static int np_play_polls;
static uint64_t np_next_us;

static void nowplaying_poll(void) {
    uint64_t now = host_ns() / 1000u;
    if (now < np_next_us) return;
    np_next_us = now + 200000u;
    int serial = media_track_serial();
    if (serial != np_track_serial) {
        np_track_serial = serial;
        char path[256];
        path[0] = 0;
        if (serial > 0 && media_track_path(path, sizeof path) == 0 &&
            strcmp(path, np_track_path) != 0) {
            snprintf(np_track_path, sizeof np_track_path, "%s", path);
            char tmp[600], dst[600];
            snprintf(tmp, sizeof tmp, "%s", rpath("nowplaying.tmp"));
            snprintf(dst, sizeof dst, "%s", rpath("nowplaying"));
            FILE *f = fopen(tmp, "w");
            if (f) {
                fprintf(f, "%s\n%d\n", path, serial);
                fclose(f);
                if (rename(tmp, dst) != 0) remove(tmp);
            }
            fprintf(stderr, "nowplaying: %s\n", path);
            if (!g_dev_replay) frameout_state(FRAMEOUT_EVENT_TRACK, (uint32_t)serial);
        }
    }
    int playing = s5l8702_enabled()
        ? (s5l8702_audio_active() && i2s_guest_playing())
        : (dma_next_deadline_us() != 0 && i2s_guest_playing());
    if (playing) {
        if (np_play_polls < 12) np_play_polls++;
    } else {
        np_play_polls = 0;
    }
    int stable = np_play_polls >= 10;
    if (stable != np_playing) {
        np_playing = stable;
        if (!g_dev_replay) frameout_state(FRAMEOUT_EVENT_PLAYSTATE, (uint32_t)stable);
    }
}

/* 1 once since the last call if a key arrived while the core was asleep. */
int mach_key_wake(void) {
    int r = g_key_wake;
    g_key_wake = 0;
    return r;
}

/* The guest's disk writes live in the RAM overlay until it sleeps: a Rockbox
 * plugin installed over USB, a settings file, the tag database. Save them at
 * most every 30 s and only when a sector changed, so an install is on flash
 * soon after the computer has written it and a player that loses power (or a
 * guest that never sleeps) does not drop it. The save is a file write of the
 * sectors that changed, never of the disk; overlay_file() stores the volume's
 * layout id with them, so a stale file is never replayed onto another volume.
 * A quiet guest writes nothing, so playback does not arm this at all. */
static void overlay_checkpoint(void) {
    static unsigned long long next_ms, next_folder_ms;
    int folder_dirty = vdisk_live() && vdisk_dirty();
    int overlay_dirty = getenv("VDISK_OVERLAY") && ide_overlay_dirty();
    if (!folder_dirty && !overlay_dirty) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    unsigned long long now = (unsigned long long)ts.tv_sec * 1000ULL +
                             (unsigned long long)ts.tv_nsec / 1000000ULL;
    if (folder_dirty && now >= next_folder_ms) {
        next_folder_ms = now + 5000ULL;
        if (vdisk_flush() == 0 && getenv("VDISK_LOG"))
            fprintf(stderr, "vdisk: folder changes saved\n");
    }
    if (!overlay_dirty || now < next_ms) return;
    next_ms = now + 30000ULL;
    if (overlay_file(1))
        fprintf(stderr, "vdisk: the written sectors are saved\n");
}

/* ---------- Gaming Extras: pause, save states and rewind ----------
 * Contract: docs/GAMING-EXTRAS.md. The host owns the user's setting and the
 * persistent slot folder: VPOD_GAMING_EXTRAS=1 turns the feature on,
 * VPOD_GAMING_DIR is where a save state lives and VPOD_GAMING_GAME names the
 * guest it belongs to. Commands arrive one per file: the host writes
 * $RUNNER_TMP/gx.cmd.tmp and renames it to $RUNNER_TMP/gx.cmd, so the runner
 * never reads half a command. The runner answers in $RUNNER_TMP/gx.state,
 * rewritten atomically whenever something changed.
 *
 * A save state holds what a hibernation snapshot holds, in the runner's own
 * build: CPU registers, the machine's registers, IRAM and DRAM. Only the
 * Classic machine (s5l8702) carries a restorable register file here. The
 * rewind ring keeps up to GX_MAX_FRAMES of those states in memory, page by
 * page, sharing every 4 KB page that did not change, under a byte cap. */

#define GX_MAGIC      0x31534756u      /* "VGS1" */
#define GX_VERSION    1u
#define GX_PAGE       4096u
#define GX_GAME_MAX   64
#define GX_MAX_FRAMES 64
#define GX_HOLD_STEP_MS 70u
#define GX_HT_SIZE    8192

struct gx_hdr {
    uint32_t magic, version;
    char     build[32];
    uint64_t guest_us;
    uint32_t layout;
    uint32_t cpu_len, side_len, iram_len, dram_len;
    char     game[GX_GAME_MAX];
};

struct gx_cpu_state {
    uint32_t r[16];
    uint32_t cpsr;
    struct vcpu v;
};

struct gx_region { uint8_t *p; size_t len, first, pages; };

struct gx_page { uint8_t *p; uint64_t hash; uint32_t refs; uint16_t len; };

struct gx_frame {
    uint32_t *refs;                 /* page -> pool slot + 1, 0 = all zero */
    struct gx_cpu_state cpu;
    uint64_t guest_us;
    size_t bytes;
};

static int gx_on = -1;              /* -1 not asked yet, 0 off, 1 on */
static char gx_dir[512];
static char gx_game[GX_GAME_MAX] = "classic";
static unsigned gx_interval_ms = 1000;
static size_t gx_cap_bytes = 48u << 20;
static struct gx_cpu_state gx_cpu;
static uint8_t *gx_side;
static size_t gx_side_len;
static struct gx_region gx_reg[4];
static size_t gx_npages;

static struct gx_frame gx_ring[GX_MAX_FRAMES];
static int gx_ring_n;
static size_t gx_ring_bytes;
static int gx_cursor = -1;          /* frame shown while rewound; -1 = live */
static int gx_paused, gx_hold, gx_step_pending;
static uint64_t gx_pause_us, gx_next_cap_ns, gx_hold_next_ns, gx_step_until_ns;
static unsigned gx_seq_last;
static char gx_last[160] = "ready";
static unsigned gx_last_cap_us;
static int gx_state_dirty = 1;

static struct gx_page *gx_pool;
static size_t gx_pool_cap, gx_pool_live, gx_pool_bytes;
static uint32_t *gx_free;
static size_t gx_free_n, gx_free_cap;
static int32_t gx_ht[GX_HT_SIZE];

static const char *gx_tmpdir(void) {
    const char *e = getenv("RUNNER_TMP");
    return (e && *e) ? e : RUNNER_TMP;
}

static void gx_path(const char *name, char *out, size_t n) {
    snprintf(out, n, "%s%s", gx_tmpdir(), name);
}

static void gx_set_last(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(gx_last, sizeof gx_last, fmt, ap);
    va_end(ap);
    gx_state_dirty = 1;
}

static size_t gx_pages_of(size_t len) { return (len + GX_PAGE - 1) / GX_PAGE; }

static void gx_set_regions(void) {
    size_t first = 0;
    gx_reg[0].p = (uint8_t *)&gx_cpu; gx_reg[0].len = sizeof gx_cpu;
    gx_reg[1].p = gx_side;            gx_reg[1].len = gx_side_len;
    gx_reg[2].p = s5l8702_iram_ptr(); gx_reg[2].len = s5l8702_iram_len();
    gx_reg[3].p = s5l8702_dram_ptr(); gx_reg[3].len = s5l8702_dram_len();
    for (int k = 0; k < 4; k++) {
        gx_reg[k].first = first;
        gx_reg[k].pages = gx_reg[k].p ? gx_pages_of(gx_reg[k].len) : 0;
        first += gx_reg[k].pages;
    }
    gx_npages = first;
}

static uint8_t *gx_page_ptr(size_t i, size_t *len) {
    for (int k = 0; k < 4; k++) {
        if (i >= gx_reg[k].first && i < gx_reg[k].first + gx_reg[k].pages) {
            size_t off = (i - gx_reg[k].first) * GX_PAGE;
            size_t n = gx_reg[k].len - off;
            *len = n > GX_PAGE ? GX_PAGE : n;
            return gx_reg[k].p + off;
        }
    }
    *len = 0;
    return NULL;
}

static uint64_t gx_hash(const uint8_t *p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static void gx_ht_put(int slot) {
    uint64_t h = gx_pool[slot].hash;
    uint32_t k = (uint32_t)(h ^ (h >> 32)) & (GX_HT_SIZE - 1);
    for (unsigned probe = 0; probe < GX_HT_SIZE; probe++) {
        uint32_t j = (k + probe) & (GX_HT_SIZE - 1);
        if (!gx_ht[j]) { gx_ht[j] = (int32_t)slot + 1; return; }
    }
}

static void gx_pool_rebuild_ht(void) {
    memset(gx_ht, 0, sizeof gx_ht);
    for (size_t i = 0; i < gx_pool_live; i++)
        if (gx_pool[i].p) gx_ht_put((int)i);
}

static int gx_pool_find(const uint8_t *p, size_t n, uint64_t h) {
    uint32_t k = (uint32_t)(h ^ (h >> 32)) & (GX_HT_SIZE - 1);
    for (unsigned probe = 0; probe < 24; probe++) {
        uint32_t j = (k + probe) & (GX_HT_SIZE - 1);
        int32_t s = gx_ht[j];
        if (!s) return -1;
        struct gx_page *pg = &gx_pool[s - 1];
        if (pg->p && pg->hash == h && pg->len == (uint16_t)n && !memcmp(pg->p, p, n)) return s - 1;
    }
    return -1;
}

static int gx_pool_add(const uint8_t *p, size_t n, uint64_t h) {
    size_t slot;
    if (gx_free_n) slot = gx_free[--gx_free_n];
    else {
        if (gx_pool_live >= GX_HT_SIZE - 1) return -1;   /* refs stay inside the table */
        if (gx_pool_live >= gx_pool_cap) {
            size_t nc = gx_pool_cap ? gx_pool_cap * 2 : 256;
            struct gx_page *np = realloc(gx_pool, nc * sizeof *np);
            if (!np) return -1;
            gx_pool = np;
            gx_pool_cap = nc;
        }
        slot = gx_pool_live++;
    }
    uint8_t *cp = malloc(n);
    if (!cp) return -1;
    memcpy(cp, p, n);
    gx_pool[slot].p = cp;
    gx_pool[slot].hash = h;
    gx_pool[slot].len = (uint16_t)n;
    gx_pool[slot].refs = 1;
    gx_pool_bytes += n;
    return (int)slot;
}

static void gx_frame_release(struct gx_frame *f) {
    if (!f || !f->refs) return;
    for (size_t i = 0; i < gx_npages; i++) {
        uint32_t r = f->refs[i];
        if (!r) continue;
        struct gx_page *pg = &gx_pool[r - 1];
        if (pg->refs && --pg->refs == 0) {
            gx_pool_bytes -= pg->len;
            free(pg->p);
            pg->p = NULL;
            if (gx_free_n >= gx_free_cap) {
                size_t nc = gx_free_cap ? gx_free_cap * 2 : 256;
                uint32_t *nf = realloc(gx_free, nc * sizeof *nf);
                if (nf) { gx_free = nf; gx_free_cap = nc; }
            }
            if (gx_free_n < gx_free_cap) gx_free[gx_free_n++] = r - 1;
        }
    }
    free(f->refs);
    f->refs = NULL;
}

static void gx_clear_ring(void) {
    for (int i = 0; i < gx_ring_n; i++) gx_frame_release(&gx_ring[i]);
    gx_ring_n = 0;
    gx_ring_bytes = 0;
    gx_cursor = -1;
    gx_state_dirty = 1;
}

static void gx_drop_oldest(void) {
    if (!gx_ring_n) return;
    gx_ring_bytes -= gx_ring[0].bytes;
    gx_frame_release(&gx_ring[0]);
    memmove(&gx_ring[0], &gx_ring[1], (size_t)(gx_ring_n - 1) * sizeof gx_ring[0]);
    gx_ring_n--;
    if (gx_cursor > 0) gx_cursor--;
}

static void gx_drop_newest(void) {
    if (!gx_ring_n) return;
    gx_ring_n--;
    gx_ring_bytes -= gx_ring[gx_ring_n].bytes;
    gx_frame_release(&gx_ring[gx_ring_n]);
}

static int gx_capture(const struct arm_cpu *c, const struct vcpu *v) {
    if (gx_on != 1 || !gx_side) return -1;
    for (int i = 0; i < 16; i++) gx_cpu.r[i] = c->r[i];
    gx_cpu.cpsr = c->cpsr;
    gx_cpu.v = *v;
    if (s5l8702_state_save(gx_side, gx_side_len) != 0) return -1;
    gx_set_regions();
    struct gx_frame f;
    memset(&f, 0, sizeof f);
    f.refs = calloc(gx_npages, sizeof *f.refs);
    if (!f.refs) return -1;
    f.cpu = gx_cpu;
    f.guest_us = cpu_guest_time_us();
    gx_pool_rebuild_ht();
    const struct gx_frame *prev = gx_ring_n ? &gx_ring[gx_ring_n - 1] : NULL;
    uint64_t t0 = host_ns();
    size_t pool_before = gx_pool_bytes;
    for (size_t i = 0; i < gx_npages; i++) {
        size_t n;
        uint8_t *p = gx_page_ptr(i, &n);
        if (!p || !n) continue;
        if (prev && prev->refs[i]) {
            struct gx_page *pg = &gx_pool[prev->refs[i] - 1];
            if (pg->p && pg->len == n && !memcmp(pg->p, p, n)) {
                pg->refs++;
                f.refs[i] = prev->refs[i];
                continue;
            }
        }
        size_t j = 0;
        while (j < n && p[j] == 0) j++;
        if (j == n) continue;                       /* all zero: no pool page */
        uint64_t h = gx_hash(p, n);
        int slot = gx_pool_find(p, n, h);
        if (slot >= 0) {
            gx_pool[slot].refs++;
            f.refs[i] = (uint32_t)slot + 1;
            continue;
        }
        slot = gx_pool_add(p, n, h);
        if (slot < 0) { gx_frame_release(&f); gx_set_last("rewind capture failed: out of memory"); return -1; }
        gx_ht_put(slot);
        f.refs[i] = (uint32_t)slot + 1;
    }
    gx_last_cap_us = (unsigned)((host_ns() - t0) / 1000ull);
    f.bytes = gx_npages * sizeof *f.refs + (gx_pool_bytes - pool_before);
    if (gx_ring_n == GX_MAX_FRAMES) gx_drop_oldest();
    gx_ring[gx_ring_n++] = f;
    gx_ring_bytes += f.bytes;
    while (gx_ring_bytes > gx_cap_bytes && gx_ring_n > 1) gx_drop_oldest();
    gx_state_dirty = 1;
    return 0;
}

static int gx_apply_frame(int idx, struct arm_cpu *c, struct vcpu *v) {
    if (idx < 0 || idx >= gx_ring_n) return -1;
    struct gx_frame *f = &gx_ring[idx];
    gx_set_regions();
    for (size_t i = 0; i < gx_npages; i++) {
        size_t n;
        uint8_t *p = gx_page_ptr(i, &n);
        if (!p) continue;
        uint32_t r = f->refs[i];
        if (!r) { if (n) memset(p, 0, n); }
        else if (gx_pool[r - 1].p) memcpy(p, gx_pool[r - 1].p, n);
    }
    for (int i = 0; i < 16; i++) c->r[i] = f->cpu.r[i];
    c->cpsr = f->cpu.cpsr & VCPU_HOST_MASK;
    *v = f->cpu.v;
    if (s5l8702_state_load(gx_side, gx_side_len) != 0) return -1;
    cpu_set_guest_time_us(f->guest_us);
    gx_pause_us = f->guest_us;
    if (s5l8702_enabled()) s5l8702_frame_poll(f->guest_us + 20000ull);
    gx_state_dirty = 1;
    return 0;
}

/* ---- save state slots ---- */

static int gx_slot_path(const char *slot, char *out, size_t n) {
    size_t k = 0;
    if (!slot || !*slot) return -1;
    for (const char *p = slot; *p; p++, k++) {
        char ch = *p;
        int ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
        if (!ok || k >= 24) return -1;
    }
    snprintf(out, n, "%s/%s.vgs", gx_dir, slot);
    return 0;
}

static int gx_space_ok(uint64_t need) {
    struct statvfs st;
    if (statvfs(gx_dir, &st) != 0) return 0;
    return (uint64_t)st.f_bavail * (uint64_t)st.f_frsize >= need;
}

static int gx_write_slot(const char *slot, const struct arm_cpu *c, const struct vcpu *v) {
    char path[768], tmp[800];
    if (gx_slot_path(slot, path, sizeof path) != 0) { gx_set_last("save failed: bad slot name"); return -1; }
    if (s5l8702_state_save(gx_side, gx_side_len) != 0) { gx_set_last("save failed: no state"); return -1; }
    size_t iram_len = s5l8702_iram_len(), dram_len = s5l8702_dram_len();
    uint64_t need = (uint64_t)sizeof(struct gx_hdr) + sizeof gx_cpu + gx_side_len + iram_len + dram_len;
    if (!gx_space_ok(need + (8ull << 20))) { gx_set_last("save failed: %llu MB free", (unsigned long long)(need >> 20)); return -1; }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { gx_set_last("save failed: cannot write %s", gx_dir); return -1; }
    struct gx_cpu_state cpu;
    memset(&cpu, 0, sizeof cpu);
    for (int i = 0; i < 16; i++) cpu.r[i] = c->r[i];
    cpu.cpsr = c->cpsr;
    cpu.v = *v;
    struct gx_hdr h;
    memset(&h, 0, sizeof h);
    h.magic = GX_MAGIC;
    h.version = GX_VERSION;
    memcpy(h.build, g_build, sizeof h.build);
    h.guest_us = cpu_guest_time_us();
    h.layout = vdisk_sectors();
    h.cpu_len = (uint32_t)sizeof cpu;
    h.side_len = (uint32_t)gx_side_len;
    h.iram_len = (uint32_t)iram_len;
    h.dram_len = (uint32_t)dram_len;
    snprintf(h.game, sizeof h.game, "%s", gx_game);
    int bad = fwrite(&h, sizeof h, 1, f) != 1 ||
              fwrite(&cpu, sizeof cpu, 1, f) != 1 ||
              fwrite(gx_side, 1, gx_side_len, f) != gx_side_len ||
              fwrite(s5l8702_iram_ptr(), 1, iram_len, f) != iram_len ||
              fwrite(s5l8702_dram_ptr(), 1, dram_len, f) != dram_len;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) bad = 1;
    if (fclose(f) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) { unlink(tmp); gx_set_last("save failed: write error"); return -1; }
    gx_set_last("saved %s", slot);
    return 0;
}

static int gx_read_slot(const char *slot, struct arm_cpu *c, struct vcpu *v) {
    char path[768];
    if (gx_slot_path(slot, path, sizeof path) != 0) { gx_set_last("load failed: bad slot name"); return -1; }
    FILE *f = fopen(path, "rb");
    if (!f) { gx_set_last("load failed: no slot %s", slot); return -1; }
    struct gx_hdr h;
    if (fread(&h, sizeof h, 1, f) != 1 || h.magic != GX_MAGIC) { fclose(f); gx_set_last("load failed: not a save state"); return -1; }
    if (h.version != GX_VERSION) { fclose(f); gx_set_last("load failed: state version %u, this is %u", h.version, GX_VERSION); return -1; }
    if (memcmp(h.build, g_build, sizeof h.build) != 0) { fclose(f); gx_set_last("load failed: saved by another runner build"); return -1; }
    if (h.layout != vdisk_sectors()) { fclose(f); gx_set_last("load failed: saved for another drive"); return -1; }
    if (strncmp(h.game, gx_game, GX_GAME_MAX) != 0) { fclose(f); gx_set_last("load failed: saved for another guest"); return -1; }
    size_t iram_len = s5l8702_iram_len(), dram_len = s5l8702_dram_len();
    if (h.cpu_len != sizeof(struct gx_cpu_state) || h.side_len != gx_side_len ||
        h.iram_len != iram_len || h.dram_len != dram_len) {
        fclose(f);
        gx_set_last("load failed: state size differs from this runner");
        return -1;
    }
    struct gx_cpu_state cpu;
    int bad = fread(&cpu, sizeof cpu, 1, f) != 1 ||
              fread(gx_side, 1, gx_side_len, f) != gx_side_len ||
              fread(s5l8702_iram_ptr(), 1, iram_len, f) != iram_len ||
              fread(s5l8702_dram_ptr(), 1, dram_len, f) != dram_len;
    fclose(f);
    if (bad) { gx_set_last("load failed: truncated state"); return -1; }
    for (int i = 0; i < 16; i++) c->r[i] = cpu.r[i];
    c->cpsr = cpu.cpsr & VCPU_HOST_MASK;
    *v = cpu.v;
    if (s5l8702_state_load(gx_side, gx_side_len) != 0) { gx_set_last("load failed: state not usable"); return -1; }
    gx_clear_ring();
    cpu_set_guest_time_us(h.guest_us);
    gx_pause_us = h.guest_us;
    if (s5l8702_enabled()) s5l8702_frame_poll(h.guest_us + 20000ull);
    gx_set_last("loaded %s", slot);
    return 0;
}

/* ---- commands, state file, pause loop ---- */

static void gx_slots_list(char *out, size_t n) {
    DIR *d = opendir(gx_dir);
    out[0] = 0;
    if (!d) return;
    char names[9][25];
    int cn = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && cn < 9) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, ".vgs") != 0 || l - 4 > 24) continue;
        snprintf(names[cn], sizeof names[cn], "%.*s", (int)(l - 4), e->d_name);
        cn++;
    }
    closedir(d);
    for (int i = 1; i < cn; i++) {
        char t[25];
        memcpy(t, names[i], sizeof t);
        int j = i - 1;
        while (j >= 0 && strcmp(names[j], t) > 0) { memcpy(names[j + 1], names[j], sizeof t); j--; }
        memcpy(names[j + 1], t, sizeof t);
    }
    size_t off = 0;
    for (int i = 0; i < cn && off + 26 < n; i++)
        off += (size_t)snprintf(out + off, n - off, "%s%s", i ? "," : "", names[i]);
}

static void gx_write_state(void) {
    gx_state_dirty = 0;
    char tmp[700], dst[700], slots[256];
    gx_path("gx.state.tmp", tmp, sizeof tmp);
    gx_path("gx.state", dst, sizeof dst);
    gx_slots_list(slots, sizeof slots);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "enabled=1\npaused=%d\nseq=%u\nlast=%s\ngame=%s\ninterval_ms=%u\n"
               "rewind_frames=%d\nrewind_bytes=%zu\nrewind_span_ms=%d\ncapture_us=%u\n"
               "guest_us=%llu\npause_us=%llu\nslots=%s\n",
            gx_paused ? 1 : 0, gx_seq_last, gx_last, gx_game, gx_interval_ms,
            gx_ring_n, gx_ring_bytes, gx_ring_n * (int)gx_interval_ms, gx_last_cap_us,
            (unsigned long long)cpu_guest_time_us(), (unsigned long long)gx_pause_us, slots);
    fclose(f);
    if (rename(tmp, dst) != 0) unlink(tmp);
}

static void gx_pause_now(struct arm_cpu *c, struct vcpu *v) {
    (void)c; (void)v;
    if (gx_paused) return;
    gx_pause_us = cpu_guest_time_us();
    gx_paused = 1;
    gx_hold = 0;
    gx_cursor = -1;
    gx_set_last("paused");
}

static void gx_resume(struct arm_cpu *c, struct vcpu *v) {
    (void)c; (void)v;
    if (!gx_paused) return;
    if (gx_cursor >= 0) {
        while (gx_ring_n > gx_cursor + 1) gx_drop_newest();
        gx_cursor = -1;
    }
    cpu_set_guest_time_us(gx_pause_us);
    gx_paused = 0;
    gx_hold = 0;
    gx_step_pending = 0;
    gx_next_cap_ns = host_ns() + (uint64_t)gx_interval_ms * 1000000ull;
    gx_set_last("resumed");
}

static void gx_step_back(struct arm_cpu *c, struct vcpu *v) {
    if (!gx_paused) {
        gx_pause_now(c, v);
        gx_capture(c, v);
        gx_cursor = gx_ring_n - 1;
    }
    if (gx_cursor < 0) gx_cursor = gx_ring_n - 1;
    if (gx_cursor <= 0) { gx_set_last("rewind: at oldest"); return; }
    gx_cursor--;
    if (gx_apply_frame(gx_cursor, c, v) == 0) gx_set_last("rewind");
}

static void gx_step_fwd(struct arm_cpu *c, struct vcpu *v) {
    if (!gx_paused) { gx_set_last("step: not paused"); return; }
    if (gx_cursor >= 0 && gx_cursor < gx_ring_n - 1) {
        gx_cursor++;
        if (gx_apply_frame(gx_cursor, c, v) == 0) gx_set_last("rewind fwd");
        return;
    }
    gx_cursor = -1;
    cpu_set_guest_time_us(gx_pause_us);
    gx_paused = 0;
    gx_hold = 0;
    gx_step_pending = 1;
    gx_step_until_ns = host_ns() + (uint64_t)gx_interval_ms * 1000000ull;
    gx_next_cap_ns = gx_step_until_ns;
    gx_set_last("step");
}

static void gx_command(char *line, struct arm_cpu *c, struct vcpu *v) {
    char *p = line;
    unsigned long seq = strtoul(p, &p, 10);
    if (seq && seq <= (unsigned long)gx_seq_last) return;
    gx_seq_last = (unsigned)(seq ? seq : (unsigned long)gx_seq_last + 1);
    while (*p == ' ' || *p == '\t') p++;
    char verb[24] = "", arg[64] = "";
    int n = sscanf(p, "%23s %63s", verb, arg);
    if (n < 1) return;
    if (!strcmp(verb, "pause")) gx_pause_now(c, v);
    else if (!strcmp(verb, "resume")) gx_resume(c, v);
    else if (!strcmp(verb, "save")) gx_write_slot(arg, c, v);
    else if (!strcmp(verb, "load")) gx_read_slot(arg, c, v);
    else if (!strcmp(verb, "delete")) {
        char path[768];
        if (gx_slot_path(arg, path, sizeof path) == 0 && unlink(path) == 0) gx_set_last("deleted %s", arg);
        else gx_set_last("delete failed: no slot %s", arg);
    } else if (!strcmp(verb, "rewind")) {
        if (!strcmp(arg, "on")) {
            if (!gx_paused) { gx_pause_now(c, v); gx_capture(c, v); gx_cursor = gx_ring_n - 1; }
            gx_hold = 1;
            gx_hold_next_ns = host_ns();
            gx_set_last("rewinding");
        } else if (!strcmp(arg, "off")) {
            if (gx_hold) gx_set_last("rewound");
            gx_hold = 0;
        } else if (!strcmp(arg, "back")) gx_step_back(c, v);
        else if (!strcmp(arg, "fwd")) gx_step_fwd(c, v);
    }
    gx_state_dirty = 1;
}

static void gx_read_cmd(struct arm_cpu *c, struct vcpu *v) {
    char path[600];
    gx_path("gx.cmd", path, sizeof path);
    struct stat st;
    if (stat(path, &st) != 0) return;
    char line[160];
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    unlink(path);
    if (line[0]) gx_command(line, c, v);
}

static void gx_pause_loop(const struct arm_cpu *c0, const struct vcpu *v0) {
    struct arm_cpu *c = (struct arm_cpu *)c0;
    struct vcpu *v = (struct vcpu *)v0;
    gx_next_cap_ns = 0;
    while (gx_paused && !g_hibernate) {
        gx_read_cmd(c, v);
        if (!gx_paused) break;
        if (gx_hold) {
            uint64_t now = host_ns();
            if (now >= gx_hold_next_ns) {
                gx_hold_next_ns = now + (uint64_t)GX_HOLD_STEP_MS * 1000000ull;
                if (gx_cursor > 0) { gx_cursor--; gx_apply_frame(gx_cursor, c, v); }
                else if (gx_cursor == 0) gx_set_last("rewind: at oldest");
            }
        }
        if (gx_state_dirty) gx_write_state();
        usleep(2000);
    }
    if (gx_state_dirty) gx_write_state();
}

static int gx_init(void) {
    if (gx_on >= 0) return gx_on;
    gx_on = 0;
    const char *e = getenv("VPOD_GAMING_EXTRAS");
    if (!e || !atoi(e)) return 0;
    if (!s5l8702_enabled()) return 0;       /* only the Classic machine restores its registers */
    const char *d = getenv("VPOD_GAMING_DIR");
    if (!d || !*d) return 0;
    snprintf(gx_dir, sizeof gx_dir, "%s", d);
    const char *g = getenv("VPOD_GAMING_GAME");
    if (g && *g) snprintf(gx_game, sizeof gx_game, "%s", g);
    const char *iv = getenv("VPOD_REWIND_INTERVAL_MS");
    if (iv && atoi(iv) >= 100) gx_interval_ms = (unsigned)atoi(iv);
    const char *mb = getenv("VPOD_REWIND_MB");
    if (mb && atoi(mb) > 0) gx_cap_bytes = (size_t)atoi(mb) << 20;
    gx_side_len = s5l8702_state_size();
    gx_side = malloc(gx_side_len);
    if (!gx_side) return 0;
    gx_set_regions();
    gx_on = 1;
    fprintf(stderr, "gaming: on (dir %s, game %s, rewind %u ms, cap %zu MB)\n",
            gx_dir, gx_game, gx_interval_ms, gx_cap_bytes >> 20);
    gx_state_dirty = 1;
    return 1;
}

static void gx_poll(const struct arm_cpu *c0, const struct vcpu *v0) {
    struct arm_cpu *c = (struct arm_cpu *)c0;
    struct vcpu *v = (struct vcpu *)v0;
    gx_read_cmd(c, v);
    if (gx_paused) gx_pause_loop(c, v);
    if (!gx_paused) {
        uint64_t now = host_ns();
        if (gx_step_pending) {
            if (now >= gx_step_until_ns) {
                gx_step_pending = 0;
                gx_pause_now(c, v);
                gx_capture(c, v);
                gx_pause_loop(c, v);
            }
        } else if (now >= gx_next_cap_ns) {
            gx_capture(c, v);
            gx_next_cap_ns = now + (uint64_t)gx_interval_ms * 1000000ull;
        }
    }
    if (gx_state_dirty) gx_write_state();
}

/* HOUSE_PROF=1: where mach_housekeeping() spends host time. Unlike
 * TICK_PROF's single house figure this splits the calls so the hot one is
 * named. Off by default; one clock read costs ~0.5 us here. */
extern uint64_t s5l_hp_hash_ns, s5l_hp_compose_ns, s5l_hp_frameout_ns, s5l_hp_usb_ns;
extern uint64_t s5l_hp_hash_n, s5l_hp_compose_n;
static uint64_t house_prof_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
void mach_housekeeping(const struct arm_cpu *c, const struct vcpu *v) {
    static int hprof = -1;
    static uint64_t acc[10], calls, last_print;
    static const char *names[10] = { "poll", "serial", "usb", "overlay", "video",
                                     "frame", "wheel", "volume", "power", "other" };
    uint64_t ht0 = 0, ht = 0;
    if (gx_init()) gx_poll(c, v);
    if (hprof < 0) hprof = getenv("HOUSE_PROF") != NULL;
    if (hprof) ht = ht0 = house_prof_ns();
    poll_input();
    if (hprof) { uint64_t n = house_prof_ns(); acc[0] += n - ht; ht = n; }
    serial_tick();              /* the accessory UART link, when a bridge is up */
    if (hprof) { uint64_t n = house_prof_ns(); acc[1] += n - ht; ht = n; }
    usb_bridge_poll();          /* the guest's USB controller, when the port is ours */
    if (hprof) { uint64_t n = house_prof_ns(); acc[2] += n - ht; ht = n; }
    overlay_checkpoint();       /* the disk edits, saved while the guest runs */
    if (hprof) { uint64_t n = house_prof_ns(); acc[3] += n - ht; ht = n; }
    if (s5l8702_enabled()) {
        struct s5l_video_plane vp;
        int plane_active = s5l8702_video_plane(&vp);
        int plane_valid = s5l8702_video_frame_valid();
        video_classic_tick(plane_active, plane_valid, s5l8702_dsp_jobs()); /* host movie -> guest plane */
        s5l8702_set_movie_audio_rate((unsigned)video_audio_rate());
        if (hprof) { uint64_t n = house_prof_ns(); acc[4] += n - ht; ht = n; }
        s5l8702_frame_poll(cpu_guest_time_us());
        if (hprof) { uint64_t n = house_prof_ns(); acc[5] += n - ht; ht = n; }
        s5l8702_wheel_poll(host_ns() / 1000u);
        if (hprof) { uint64_t n = house_prof_ns(); acc[6] += n - ht; ht = n; }
        s5l8702_volume_poll(host_ns() / 1000u);
        if (hprof) { uint64_t n = house_prof_ns(); acc[7] += n - ht; ht = n; }
    } else {
        bcm_frame_poll(cpu_guest_time_us());
    }
    guest_power_poll();
    nowplaying_poll();
    if (hprof) {
        uint64_t n = house_prof_ns();
        acc[8] += n - ht;
        calls++;
        if (n - last_print >= 2000000000ull) {
            last_print = n;
            uint64_t total = 0;
            for (int i = 0; i < 9; i++) total += acc[i];
            fprintf(stderr, "house: calls %llu total %llu us",
                    (unsigned long long)calls, (unsigned long long)(total / 1000));
            for (int i = 0; i < 9; i++)
                fprintf(stderr, " %s %llu", names[i], (unsigned long long)(acc[i] / 1000));
            fprintf(stderr, " | frame: hash %llu us/%llu compose %llu us/%llu out %llu us usb %llu us\n",
                    (unsigned long long)(s5l_hp_hash_ns / 1000), (unsigned long long)s5l_hp_hash_n,
                    (unsigned long long)(s5l_hp_compose_ns / 1000), (unsigned long long)s5l_hp_compose_n,
                    (unsigned long long)(s5l_hp_frameout_ns / 1000), (unsigned long long)(s5l_hp_usb_ns / 1000));
            memset(acc, 0, sizeof acc);
            calls = 0;
            s5l_hp_hash_ns = s5l_hp_compose_ns = s5l_hp_frameout_ns = s5l_hp_usb_ns = 0;
            s5l_hp_hash_n = s5l_hp_compose_n = 0;
        }
    }
    if (!s5l8702_enabled() && !g_snap_saved && g_frame_presented && getenv("SNAPSHOT"))
        snapshot_save(c, v);
    if (g_hibernate) {
        if (!s5l8702_enabled() && g_frame_presented) { /* not during the boot: a cold boot is as good */
            snapshot_save(c, v);
            overlay_file(1);
        } else if (s5l8702_enabled()) {
            overlay_file(1);
        }
        mach_disk_sync();
        /* Prefix every run-ending line with "stop:" so a status tail cannot
         * drop the reason and leave an unexplained truncation behind. */
        fprintf(stderr, "stop: hibernated (input asked for it)\n");
        exit(0);
    }
}
