/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The PP502x IDE host adapter and one ATA disk.
 *
 * The adapter, and of an ATA disk only what the firmware uses: IDENTIFY
 * in PIO mode, SET FEATURES, the power commands, and READ/WRITE DMA (EXT).
 *
 * Adapter registers (offsets from 0xc3000000):
 *   0x028        IDE0_CFG: bit 3 is the INTRQ latch, a write of 1 clears it
 *   0x1e0-0x1fc  task file, 8 registers 4 bytes apart (data port first)
 *   0x3f8        device control / alternate status
 *   0x400        DMA control: bit 0 GO starts the transfer
 *   0x408/0x40c  DMA length (bytes - 4) and guest address
 * The other words of the 4 KB window are plain storage.
 *
 * The drive raises its interrupt line (IRQ 23) at the end of a command and
 * lowers it when the host reads STATUS or writes a command.
 *
 * Disk writes go to an overlay in memory, not to the image file: each run
 * starts from the same disk. Set DISK_WRITE=1 to write the image.
 */
#include "dev.h"
#include "machine.h"
#include "media.h"
#include "rb_root.h"
#include "vdisk.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define IDE_REGION_SIZE 0x1000
#define IDE0_CFG        0x028
#define IDE_TASKFILE    0x1e0
#define IDE_TASKFILE_SIZE 0x020
#define IDE_CONTROL     0x3f8
#define IDE_CONTROL_SIZE 0x008
#define IDE_DMA_CONTROL 0x400
#define IDE_DMA_LENGTH  0x408
#define IDE_DMA_ADDR    0x40c
#define IDE_CFG_INTRQ   (1u << 3)
#define IDE_DMA_GO      (1u << 0)
/* A DMA command completes this long after it starts: the status update and
 * the interrupt come later, as on the hardware, where the transfer takes
 * time. The guest depends on it: right after the command it does
 * a read-modify-write of IDE0_CFG, which would acknowledge an INTRQ latch
 * that was already set, and then it would never see the interrupt. */
#define IDE_DMA_LATENCY_US 200

/* status and error bits */
#define ERR_STAT    0x01
#define DRQ_STAT    0x08
#define SEEK_STAT   0x10
#define READY_STAT  0x40
#define BUSY_STAT   0x80
#define ABRT_ERR    0x04
/* device control bits */
#define CTRL_DISABLE_IRQ 0x02
#define CTRL_RESET       0x04
#define CTRL_HOB         0x80
#define DEV_ALWAYS_ON    0xa0
#define DEV_SELECT       0x10

enum { DMA_NONE, DMA_READ, DMA_WRITE };

/* PIO data transfers (READ/WRITE SECTORS and READ/WRITE MULTIPLE). Apple's
 * firmware uses DMA only; Rockbox uses PIO, in blocks of the size it sets
 * with SET MULTIPLE MODE. PIO_MAX_SECTORS is the largest block the drive
 * accepts (IDENTIFY word 47 says the same). */
#define PIO_MAX_SECTORS 16
enum { PIO_NONE, PIO_READ, PIO_WRITE };

static struct {
    uint32_t regs[IDE_REGION_SIZE / 4];
    uint32_t nsector;                   /* up to 65536 after the 48-bit transform */
    uint8_t feature, hob_feature, error;
    uint8_t hob_nsector, sector, hob_sector, lcyl, hob_lcyl, hcyl, hob_hcyl;
    uint8_t select, status, ctrl, unit, lba48, intrq, dma_cmd;
    uint32_t data_pos, data_end;        /* PIO data in io_buffer */
    uint32_t done_pending;              /* a DMA command waits for its completion time */
    uint64_t done_at;                   /* guest time of the completion */
    uint8_t io_buffer[PIO_MAX_SECTORS * 512];   /* IDENTIFY, and PIO data blocks */
    uint8_t pio_cmd;                    /* PIO_NONE, PIO_READ or PIO_WRITE */
    uint32_t pio_left;                  /* sectors of the PIO command not yet transferred */
    uint32_t pio_block;                 /* sectors per DRQ block of the PIO command */
    uint32_t multiple;                  /* SET MULTIPLE MODE block size, 0 = not set */
} ide;

static const uint16_t identify_data[256] = {
#include "identify_data.h"
};

/* ---------- disk with a write overlay ---------- */

#define OVERLAY_SLOTS 65536             /* 32 MB of written sectors (RAM) */
#define OVERLAY_BUCKETS 2048u           /* power of two: four slots per bucket on average */
/* Written sectors, chained by bucket. Open addressing was the obvious first
 * shape, but its probes run through the whole table once a workload fills it,
 * and a workload that fills it is exactly the one that matters: a firmware
 * writing its tag database. Every read of a sector that is NOT in the overlay
 * then cost a scan of thousands of empty slots, which is what made a Rockbox
 * database commit heat the board and stop the panel. A chain costs one step
 * per entry in its bucket whatever the load, and nothing is ever deleted, so
 * the chain never needs relinking. */
static struct { uint64_t key; uint8_t *data; uint32_t next; } overlay[OVERLAY_SLOTS];   /* key = lba + 1 */
static uint32_t overlay_bucket[OVERLAY_BUCKETS];   /* first slot + 1, 0 = empty */
static unsigned overlay_used;
static int disk_write_through = -1;
/* 1 once a sector was written since the overlay file was last saved. The file
 * is stale then: the guest's disk edits (a computer's plugin install over USB,
 * a settings change) live only in RAM, so machine.c saves them while a host
 * session runs instead of waiting for the guest to sleep. */
static int overlay_stale;
/* Set when a write could not be stored (the overlay is full or the disk
 * refused it). The command that wrote it then ends with an error, so the
 * guest reports a failed write to its user or to a computer over USB
 * instead of acknowledging data that was thrown away. */
static int write_failed;

static uint8_t *overlay_find(uint64_t lba, int create) {
    unsigned b = (unsigned)((lba * 2654435761u) >> 13) & (OVERLAY_BUCKETS - 1u);
    for (uint32_t s = overlay_bucket[b]; s; s = overlay[s - 1].next)
        if (overlay[s - 1].key == lba + 1) return overlay[s - 1].data;
    if (!create || overlay_used >= OVERLAY_SLOTS) return NULL;
    unsigned s = overlay_used;
    if ((overlay[s].data = malloc(512)) == NULL) return NULL;
    overlay[s].key = lba + 1;
    overlay[s].next = overlay_bucket[b];
    overlay_bucket[b] = s + 1;
    overlay_used++;
    return overlay[s].data;
}

/* host time in disk reads, and the sectors read: for the status line */
static uint64_t g_read_ns, g_read_sectors;

static uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

void ide_status(char *buf, int len) {
    snprintf(buf, (size_t)len, "disk=%llus/%llums", (unsigned long long)g_read_sectors,
             (unsigned long long)(g_read_ns / 1000000u));
}

static void disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    uint64_t t0 = mono_ns();
    mach_disk_read(lba, n, buf);
    g_read_ns += mono_ns() - t0;
    g_read_sectors += n;
    if (overlay_used)
        for (uint32_t i = 0; i < n; i++) {
            uint8_t *o = overlay_find(lba + i, 0);
            if (o) memcpy(buf + (size_t)i * 512, o, 512);
        }
    /* Last, so the guest's own .rockbox mapping also covers a sector the guest
     * wrote: the overlay keeps the disk's unswapped form of that sector. */
    rb_root_read(lba, n, buf);
    /* The movie service learns which movie the guest selected from the
     * folders and file clusters the guest itself reads (see media.c). */
    media_disk_read(lba, n, buf);
}

static void disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    if (disk_write_through < 0) disk_write_through = getenv("DISK_WRITE") != NULL;
    /* A zeroed sector 0 is never a partition table.  The retail software
     * writes one when its disk driver initialises against this virtual
     * drive; after that the drive has no MBR, so the same software's USB
     * task answers every SCSI command with a failure, the computer resets
     * the port, and the guest's audio stutters under the reset loop.  Keep
     * the valid table that is already on the disk: boot code, the 0x55AA
     * signature and both partitions are the layout the computer and the
     * guest's own library use. */
    if (lba == 0 && n == 1 && !g_dev_replay) {
        static const uint8_t zero[512];
        int fd = mach_disk_fd();
        if ((fd >= 0 || vdisk_live()) && memcmp(buf, zero, sizeof zero) == 0) {
            uint8_t old[512];
            int ok = fd >= 0 ? pread(fd, old, sizeof old, 0) == (ssize_t)sizeof old
                             : mach_disk_read_raw(0, 1, old) == 0;
            if (ok && old[510] == 0x55 && old[511] == 0xaa) {
                static int said;
                if (!said) {
                    said = 1;
                    fprintf(stderr, "ide: ignored the guest's zeroed MBR write; "
                                    "the disk's partition table is kept\n");
                }
                return;
            }
        }
    }
    if (vdisk_live()) {
        uint8_t *copy;
        const uint8_t *out = rb_root_write(lba, n, buf, &copy);   /* undo the .rockbox exchange */
        if (vdisk_write(lba, n, out) != 0) {
            fprintf(stderr, "ide: folder disk write error at sector %llu\n", (unsigned long long)lba);
            write_failed = 1;
        }
        free(copy);
        return;
    }
    if (disk_write_through) {
        uint8_t *copy;
        const uint8_t *out = rb_root_write(lba, n, buf, &copy);   /* undo the .rockbox exchange */
        if (mach_disk_write(lba, n, out) < 0) {
            fprintf(stderr, "ide: write error at sector %llu\n", (unsigned long long)lba);
            write_failed = 1;
        }
        free(copy);
        return;
    }
    uint8_t *copy;
    const uint8_t *out = rb_root_write(lba, n, buf, &copy);   /* undo the .rockbox exchange */
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *o = overlay_find(lba + i, 1);
        if (o) memcpy(o, out + (size_t)i * 512, 512);
        else {
            static int said;
            if (!said++) fprintf(stderr, "ide: write overlay is full from sector %llu; the write fails\n",
                                 (unsigned long long)(lba + i));
            write_failed = 1;
        }
    }
    overlay_stale = 1;
    free(copy);
}

/* ---------- drive ---------- */

static void ide_set_irq(void) {
    if (ide.ctrl & CTRL_DISABLE_IRQ) return;
    ide.intrq = 1;                      /* the adapter latches the rising edge */
    intc_set_irq(IRQ_IDE, 1);
}

static void ide_lower_irq(void) {
    intc_set_irq(IRQ_IDE, 0);
}

static void ide_clear_hob(void) {
    ide.ctrl &= (uint8_t)~CTRL_HOB;
}

static void ide_transfer_stop(void) {
    ide.data_pos = ide.data_end = 0;
    ide.status &= (uint8_t)~DRQ_STAT;
}

static void ide_abort_command(void) {
    ide_transfer_stop();
    ide.status = READY_STAT | ERR_STAT;
    ide.error = ABRT_ERR;
}

static uint64_t ide_get_sector(void) {
    if (ide.lba48)
        return ((uint64_t)ide.hob_hcyl << 40) | ((uint64_t)ide.hob_lcyl << 32) | ((uint64_t)ide.hob_sector << 24) |
               ((uint64_t)ide.hcyl << 16) | ((uint64_t)ide.lcyl << 8) | ide.sector;
    return ((uint64_t)(ide.select & 0x0f) << 24) | ((uint64_t)ide.hcyl << 16) | ((uint64_t)ide.lcyl << 8) | ide.sector;
}

static void ide_set_sector(uint64_t n) {
    if (ide.lba48) {
        ide.sector = (uint8_t)n; ide.lcyl = (uint8_t)(n >> 8); ide.hcyl = (uint8_t)(n >> 16);
        ide.hob_sector = (uint8_t)(n >> 24); ide.hob_lcyl = (uint8_t)(n >> 32); ide.hob_hcyl = (uint8_t)(n >> 40);
    } else {
        ide.select = (uint8_t)((ide.select & 0xf0) | ((n >> 24) & 0x0f));
        ide.hcyl = (uint8_t)(n >> 16); ide.lcyl = (uint8_t)(n >> 8); ide.sector = (uint8_t)n;
    }
}

/* the sector count of a command: 0 means 256, or 65536 with 48-bit addresses */
static void ide_lba48_transform(int lba48) {
    ide.lba48 = (uint8_t)lba48;
    if (!lba48) {
        if (!ide.nsector) ide.nsector = 256;
    } else if (!ide.nsector && !ide.hob_nsector) {
        ide.nsector = 65536;
    } else {
        ide.nsector = ((uint32_t)ide.hob_nsector << 8) | (ide.nsector & 0xff);
    }
}

/* The transfer of a DMA command. It runs when the command and the GO bit
 * of the adapter are both there. */
static void ide_dma_run(void) {
    uint32_t bytes = ide.nsector * 512, addr = ide.regs[IDE_DMA_ADDR / 4];
    uint64_t left = (uint64_t)ide.regs[IDE_DMA_LENGTH / 4] + 4, lba = ide_get_sector();
    int cmd = ide.dma_cmd;

    ide.dma_cmd = DMA_NONE;
    if (left < bytes) {
        /* the programmed length is too short: the drive stops, with no interrupt */
        fprintf(stderr, "ide: DMA length %llu is less than the command's %u bytes\n",
                (unsigned long long)left, bytes);
        ide.status = READY_STAT | SEEK_STAT;
        return;
    }
    if (!g_dev_replay) {
        uint8_t *buf = malloc(bytes);
        if (!buf) { perror("ide: alloc"); exit(1); }
        if (cmd == DMA_READ) {
            disk_read(lba, ide.nsector, buf);
            if (mach_ram_write(addr, buf, bytes))
                fprintf(stderr, "ide: DMA read to %08x: not guest RAM\n", addr);
        } else {
            if (mach_ram_read(addr, buf, bytes))
                fprintf(stderr, "ide: DMA write from %08x: not guest RAM\n", addr);
            else
                disk_write(lba, ide.nsector, buf);
        }
        free(buf);
    }
    ide_set_sector(lba + ide.nsector);
    ide.nsector = 0;
    if (g_dev_replay) {                 /* the replay has no time: complete now */
        ide.status = READY_STAT | SEEK_STAT;
        ide_set_irq();
        return;
    }
    ide.done_pending = 1;
    ide.done_at = cpu_guest_time_us() + IDE_DMA_LATENCY_US;
}

void ide_tick(uint64_t now_us) {
    if (!ide.done_pending || now_us < ide.done_at) return;
    ide.done_pending = 0;
    ide.status = READY_STAT | SEEK_STAT;
    if (write_failed) { write_failed = 0; ide.status = READY_STAT | ERR_STAT; ide.error = ABRT_ERR; }
    ide_set_irq();
}

uint64_t ide_next_deadline_us(void) {
    return ide.done_pending ? ide.done_at : 0;
}

static void ide_start_dma(int cmd, int lba48) {
    ide_lba48_transform(lba48);
    ide.status = READY_STAT | SEEK_STAT | DRQ_STAT;
    ide.dma_cmd = (uint8_t)cmd;
    /* if the firmware set GO first, there is nothing more to wait for */
    if (ide.regs[IDE_DMA_CONTROL / 4] & IDE_DMA_GO) ide_dma_run();
}

/* Load the next PIO read block into io_buffer and raise DRQ and the
 * interrupt, as the drive does for each block of a data-in command. */
static void pio_read_block(void) {
    uint32_t n = ide.pio_left < ide.pio_block ? ide.pio_left : ide.pio_block;
    uint64_t lba = ide_get_sector();
    if (!g_dev_replay) disk_read(lba, n, ide.io_buffer);
    ide_set_sector(lba + n);
    ide.pio_left -= n;
    ide.data_pos = 0;
    ide.data_end = n * 512;
    ide.status = READY_STAT | SEEK_STAT | DRQ_STAT;
    ide_set_irq();
}

/* Open the next PIO write block: DRQ only. The interrupt comes after the
 * host has filled a block (pio_write_done), never before the first one. */
static void pio_write_block(void) {
    uint32_t n = ide.pio_left < ide.pio_block ? ide.pio_left : ide.pio_block;
    ide.data_pos = 0;
    ide.data_end = n * 512;
    ide.status = READY_STAT | SEEK_STAT | DRQ_STAT;
}

/* The host filled a write block: store it, then open the next block or end
 * the command. Each finished block raises the interrupt. */
static void pio_write_done(void) {
    uint32_t n = ide.data_end / 512;
    uint64_t lba = ide_get_sector();
    if (!g_dev_replay) disk_write(lba, n, ide.io_buffer);
    ide_set_sector(lba + n);
    ide.pio_left -= n;
    if (ide.pio_left) {
        pio_write_block();
    } else {
        ide.pio_cmd = PIO_NONE;
        ide.data_pos = ide.data_end = 0;
        ide.status = READY_STAT | SEEK_STAT;
        if (write_failed) { write_failed = 0; ide.status = READY_STAT | ERR_STAT; ide.error = ABRT_ERR; }
    }
    ide_set_irq();
}

/* Start a PIO data command. multiple: READ/WRITE MULTIPLE, whose block is
 * the SET MULTIPLE MODE size (aborted when that was never set). */
static void ide_start_pio(int dir, int lba48, int multiple) {
    if (multiple && !ide.multiple) {
        ide_abort_command();
        ide_set_irq();
        return;
    }
    ide_lba48_transform(lba48);
    ide.pio_cmd = (uint8_t)dir;
    ide.pio_left = ide.nsector;
    ide.pio_block = multiple ? ide.multiple : 1;
    if (dir == PIO_READ) pio_read_block();
    else pio_write_block();
}

/* SET FEATURES: returns 0 if the drive does not know the feature */
static int ide_set_features(void) {
    switch (ide.feature) {
    case 0x02: case 0x82:               /* write cache on / off */
    case 0xcc: case 0x66:               /* power-on defaults */
    case 0xaa: case 0x55:               /* read look-ahead */
    case 0x05: case 0x85:               /* advanced power management */
    case 0x69: case 0x67: case 0x96: case 0x9a:
    case 0x42: case 0xc2:               /* acoustic mode */
        return 1;
    case 0x03:                          /* transfer mode */
        switch ((ide.nsector & 0xff) >> 3) {
        case 0x00: case 0x01: case 0x02: case 0x04: case 0x08: return 1;
        default: return 0;
        }
    default:
        return 0;
    }
}

/* The size words of IDENTIFY (60-61: 28-bit, 100-103: 48-bit sectors) for
 * the disk: the data is from a real drive of 2,200,000 sectors. */
static void identify_size(uint64_t sectors) {
    if (!sectors) return;
    uint32_t s28 = sectors > 0x0fffffffu ? 0x0fffffffu : (uint32_t)sectors;
    for (int i = 0; i < 2; i++) { ide.io_buffer[120 + 2 * i] = (uint8_t)(s28 >> (16 * i)); ide.io_buffer[121 + 2 * i] = (uint8_t)(s28 >> (16 * i + 8)); }
    for (int i = 0; i < 4; i++) { ide.io_buffer[200 + 2 * i] = (uint8_t)(sectors >> (16 * i)); ide.io_buffer[201 + 2 * i] = (uint8_t)(sectors >> (16 * i + 8)); }
}

static void ide_exec_cmd(uint8_t cmd) {
    int set_dsc = 0;
    if (ide.unit) return;                               /* no second drive */
    if (ide.status & (BUSY_STAT | DRQ_STAT)) return;    /* a command is in progress */
    ide.status = READY_STAT | BUSY_STAT;
    ide.error = 0;
    switch (cmd) {
    case 0xec:                          /* IDENTIFY DEVICE: 512 bytes, PIO */
        memcpy(ide.io_buffer, identify_data, sizeof identify_data);   /* 512 bytes */
        identify_size(mach_disk_sectors());
        /* Word 217, the nominal media rotation rate: 1 says the drive does
         * not rotate. This disk is flash, and a firmware that reads the word
         * can skip the spin-up and spin-down waits it would apply to a hard
         * drive - which is the one place a guest's power management is a bad
         * fit for the card. Every other word stays a real iPod drive's,
         * because the software also checks the model string and the geometry. */
        ide.io_buffer[434] = 1;
        ide.io_buffer[435] = 0;
        ide.status = READY_STAT | SEEK_STAT | DRQ_STAT;
        ide.data_pos = 0;
        ide.data_end = sizeof identify_data;
        ide_set_irq();
        return;
    case 0x20: case 0x21: ide_start_pio(PIO_READ, 0, 0); return;   /* READ SECTORS */
    case 0x24: ide_start_pio(PIO_READ, 1, 0); return;              /* READ SECTORS EXT */
    case 0xc4: ide_start_pio(PIO_READ, 0, 1); return;              /* READ MULTIPLE */
    case 0x29: ide_start_pio(PIO_READ, 1, 1); return;              /* READ MULTIPLE EXT */
    case 0x30: case 0x31: ide_start_pio(PIO_WRITE, 0, 0); return;  /* WRITE SECTORS */
    case 0x34: ide_start_pio(PIO_WRITE, 1, 0); return;             /* WRITE SECTORS EXT */
    case 0xc5: ide_start_pio(PIO_WRITE, 0, 1); return;             /* WRITE MULTIPLE */
    case 0x39: ide_start_pio(PIO_WRITE, 1, 1); return;             /* WRITE MULTIPLE EXT */
    case 0xc6:                          /* SET MULTIPLE MODE: block size, a power of two */
        if (ide.nsector == 0 || ide.nsector > PIO_MAX_SECTORS || (ide.nsector & (ide.nsector - 1)))
            ide_abort_command();
        else
            ide.multiple = ide.nsector;
        set_dsc = 1;
        break;
    case 0x25: ide_start_dma(DMA_READ, 1); return;      /* READ DMA EXT */
    case 0xc8: ide_start_dma(DMA_READ, 0); return;      /* READ DMA */
    case 0x35: ide_start_dma(DMA_WRITE, 1); return;     /* WRITE DMA EXT */
    case 0xca: ide_start_dma(DMA_WRITE, 0); return;     /* WRITE DMA */
    case 0xef:                          /* SET FEATURES */
        if (!ide_set_features()) ide_abort_command();
        set_dsc = 1;
        break;
    case 0xe0: case 0xe2: case 0xe6:         /* standby immediate, standby, sleep */
        if (!g_dev_replay && (disk_write_through > 0 || vdisk_live())) mach_disk_sync();
        break;
    case 0xe1:                          /* idle immediate */
        break;
    case 0xe3: case 0xe7: case 0xea:    /* IDLE, FLUSH CACHE (EXT) */
        if (!g_dev_replay && (disk_write_through > 0 || vdisk_live())) mach_disk_sync();
        set_dsc = 1;
        break;
    case 0xe5:                          /* CHECK POWER MODE: active */
        ide.nsector = 0xff;
        set_dsc = 1;
        break;
    default:
        fprintf(stderr, "ide: command %02x is not implemented\n", cmd);
        ide_abort_command();
        break;
    }
    ide.status &= (uint8_t)~BUSY_STAT;
    if (set_dsc && !ide.error) ide.status |= SEEK_STAT;
    ide_set_irq();
}

/* the state of the drive after power-on or a software reset */
static void ide_drive_reset(void) {
    ide.status = READY_STAT | SEEK_STAT;
    ide.error = 0x01;
    ide.nsector = 1;
    ide.sector = 1;
    ide.lcyl = ide.hcyl = 0;
    ide.select = DEV_ALWAYS_ON;
    ide.unit = 0;
    ide.dma_cmd = DMA_NONE;
    ide.data_pos = ide.data_end = 0;
    ide.pio_cmd = PIO_NONE;
    ide.pio_left = 0;
}

static uint32_t ide_taskfile_read(unsigned reg) {
    int hob = ide.ctrl & CTRL_HOB;
    if (reg == 0) {                                     /* data port */
        if (!(ide.status & DRQ_STAT) || ide.data_pos + 2 > ide.data_end) return 0;
        uint32_t v = ide.io_buffer[ide.data_pos] | ((uint32_t)ide.io_buffer[ide.data_pos + 1] << 8);
        ide.data_pos += 2;
        if (ide.data_pos >= ide.data_end) {
            if (ide.pio_cmd == PIO_READ && ide.pio_left) pio_read_block();
            else { ide.pio_cmd = PIO_NONE; ide_transfer_stop(); }
        }
        return v;
    }
    if (ide.unit) return 0;                             /* no second drive */
    switch (reg) {
    case 1: return hob ? ide.hob_feature : ide.error;
    case 2: return hob ? ide.hob_nsector : ide.nsector & 0xff;
    case 3: return hob ? ide.hob_sector : ide.sector;
    case 4: return hob ? ide.hob_lcyl : ide.lcyl;
    case 5: return hob ? ide.hob_hcyl : ide.hcyl;
    case 6: return ide.select;
    default:
        ide_lower_irq();
        return ide.status;
    }
}

static void ide_taskfile_write(unsigned reg, uint16_t val16) {
    uint8_t val = (uint8_t)val16;
    switch (reg) {
    case 0:                                             /* data port: 16 bits of a PIO write */
        if (ide.pio_cmd != PIO_WRITE || !(ide.status & DRQ_STAT) || ide.data_pos + 2 > ide.data_end) break;
        ide.io_buffer[ide.data_pos] = (uint8_t)val16;
        ide.io_buffer[ide.data_pos + 1] = (uint8_t)(val16 >> 8);
        ide.data_pos += 2;
        if (ide.data_pos >= ide.data_end) pio_write_done();
        break;
    case 1: ide_clear_hob(); ide.hob_feature = ide.feature; ide.feature = val; break;
    case 2: ide_clear_hob(); ide.hob_nsector = (uint8_t)ide.nsector; ide.nsector = val; break;
    case 3: ide_clear_hob(); ide.hob_sector = ide.sector; ide.sector = val; break;
    case 4: ide_clear_hob(); ide.hob_lcyl = ide.lcyl; ide.lcyl = val; break;
    case 5: ide_clear_hob(); ide.hob_hcyl = ide.hcyl; ide.hcyl = val; break;
    case 6:
        ide_clear_hob();
        ide.select = val | DEV_ALWAYS_ON;
        ide.unit = (val & DEV_SELECT) ? 1 : 0;
        break;
    default:
        ide_clear_hob();
        ide_lower_irq();
        ide_exec_cmd(val);
        break;
    }
}

/* ---------- adapter ---------- */

void ide_reset(void) {
    memset(&ide, 0, sizeof ide);
    ide_drive_reset();
}

void ide_access(uint32_t off, int is_write, uint32_t *value, int size) {
    (void)size;
    if (off >= IDE_REGION_SIZE) { if (!is_write) *value = 0; return; }
    if (off >= IDE_TASKFILE && off < IDE_TASKFILE + IDE_TASKFILE_SIZE) {
        unsigned reg = (off - IDE_TASKFILE) >> 2;
        if (is_write) ide_taskfile_write(reg, (uint16_t)*value);
        else *value = ide_taskfile_read(reg);
        return;
    }
    if (off >= IDE_CONTROL && off < IDE_CONTROL + IDE_CONTROL_SIZE) {
        if (!is_write) {
            *value = ide.unit ? 0 : ide.status;         /* alternate status: the line stays */
        } else {
            if (!(ide.ctrl & CTRL_RESET) && (*value & CTRL_RESET)) ide_drive_reset();
            ide.ctrl = (uint8_t)*value;
        }
        return;
    }
    if (!is_write) {
        *value = ide.regs[off / 4];
        if (off == IDE0_CFG && ide.intrq) *value |= IDE_CFG_INTRQ;
        return;
    }
    if (off == IDE0_CFG) {
        if (*value & IDE_CFG_INTRQ) ide.intrq = 0;      /* a 1 acknowledges INTRQ */
        ide.regs[off / 4] = *value & ~IDE_CFG_INTRQ;
    } else if (off == IDE_DMA_CONTROL) {
        uint32_t prev = ide.regs[off / 4];
        ide.regs[off / 4] = *value;
        if ((*value & IDE_DMA_GO) && !(prev & IDE_DMA_GO) && ide.dma_cmd != DMA_NONE) ide_dma_run();
    } else {
        ide.regs[off / 4] = *value;
    }
}

int ide_snapshot(FILE *f, int save) {
    if (snap_rw(f, &ide, sizeof ide, save)) return -1;
    return ide_overlay_snapshot(f, save);
}

/* the written sectors alone: in the snapshot, and in the overlay file of
 * the virtual disk (machine.c) */
int ide_overlay_snapshot(FILE *f, int save) {
    uint32_t n = overlay_used;
    if (snap_rw(f, &n, sizeof n, save)) return -1;
    if (save) {
        for (unsigned i = 0; i < OVERLAY_SLOTS; i++)
            if (overlay[i].key && (snap_rw(f, &overlay[i].key, sizeof overlay[i].key, 1) ||
                                   snap_rw(f, overlay[i].data, 512, 1))) return -1;
        overlay_stale = 0;
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint64_t key;
        uint8_t sector[512];
        if (snap_rw(f, &key, sizeof key, 0) || snap_rw(f, sector, sizeof sector, 0) || !key) return -1;
        uint8_t *o = overlay_find(key - 1, 1);
        if (o) memcpy(o, sector, 512);
    }
    return 0;
}

int ide_overlay_dirty(void) { return overlay_stale; }
