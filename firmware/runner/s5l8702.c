/* S5L8702 compatibility machine for the native ARMv7 Y2 runtime (runner-y2).
 *
 * All guest RAM (DRAM and IRAM) and their uncached mirrors are backed by
 * shared memfds mmap'd at exact S5L8702 guest addresses, so native ARMv7 code,
 * the JIT, and the interpreter share coherent host memory directly through
 * mach_direct[]. NOR flash (0x20000000) and MMIO (0x38000000..0x3DFFFFFF)
 * stay unmapped and dispatch cleanly through s5l8702_mem_{read,write}().
 *
 * Timers and I2S0/DMAC audio track real guest microseconds via
 * cpu_guest_time_us(), and ARM926 WFI (mcr p15, 0, r0, c7, c0, 4) yields to
 * the runner sleep loop so idle power stays low and playback matches 44.1 kHz.
 */
#define _GNU_SOURCE

/* The commit this binary was built from, printed with the trace control so the
 * evidence file names its own source. */
#ifndef PODIUM_BUILD_NOTE
#define PODIUM_BUILD_NOTE "unknown"
#endif

#include "pmu_cable.h"
#include "s5l8702.h"
#include "dev.h"
#include "dev_dwc2.h"
#include "usb_classic.h"
#include "frameout.h"
#include "hle.h"
#include "jit.h"
#include "machine.h"
#include "privtrap.h"
#include "pv.h"
#include "rb_root.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001u
#endif
#define PAGE0_END 0x2000u

/* ---------- S5L8702 MMIO window map ---------- */
#define SHA1_BASE       0x38000000u
#define SHA1_SIZE       0x00001000u
#define MIU_BASE        0x38100000u
#define MIU_SIZE        0x00001000u
#define DMAC0_BASE      0x38200000u
#define DMAC1_BASE      0x39900000u
#define DMAC_SIZE       0x00001000u
#define LCD_BASE        0x38300000u
#define LCD_SIZE        0x00001000u
#define USB_OTG_BASE    0x38400000u
#define USB_OTG_SIZE    0x00040000u
#define SM1_BASE        0x38500000u
#define SM1_SIZE        0x00002000u
#define ATA_BASE        0x38700000u
#define ATA_SIZE        0x00001000u

/* CE-ATA taskfile/DMA transfers always use standard 512-byte ATA logical
 * sectors (both RetailOS/Reprise and Rockbox ipod6g address CE-ATA LBAs in
 * 512-byte sectors), while USB mass-storage volume helpers inspect the
 * partition table to expose either 512-byte or 4096-byte volume blocks. */
#define ATA_SECTOR_BYTES  512u
#define ATA_SECTOR_MAX    4096u
#define DISP_BASE       0x38900000u
#define DISP_SIZE       0x00001000u
#define VIC0_BASE       0x38E00000u
#define VIC1_BASE       0x38E01000u
#define VIC_SIZE        0x00001000u
#define EDGEIC_BASE     0x38E02000u
#define EDGEIC_SIZE     0x00001000u
#define ADM_BASE        0x39000000u
#define ADM_SIZE        0x00001000u
#define LCD_WIN_BASE    0x39200000u
#define LCD_WIN_SIZE    0x00100000u
#define EIC_BASE        0x39A00000u
#define EIC_SIZE        0x00001000u
#define RNG_BASE        0x3C100000u
#define RNG_SIZE        0x00001000u
#define WHEEL_BASE      0x3C200000u
#define WHEEL_SIZE      0x00001000u
#define SPI0_BASE       0x3C300000u
#define SPI1_BASE       0x3CE00000u
#define SPI2_BASE       0x3D200000u
#define SPI_SIZE        0x00001000u
#define CLKCON_BASE     0x3C500000u
#define CLKCON_SIZE     0x00001000u
#define UPHY_BASE       0x3C400000u
#define UPHY_SIZE       0x00001000u
#define I2C0_BASE       0x3C600000u
#define I2C0_SIZE       0x00001000u
#define TIMER_BASE      0x3C700000u
#define TIMER_SIZE      0x00001000u
#define WDT_BASE        0x3C800000u
#define WDT_SIZE        0x00001000u
#define I2S0_BASE       0x3CA00000u
#define I2S0_SIZE       0x00001000u
#define UART0_BASE      0x3CC00000u
#define UART0_SIZE      0x00010000u
#define GPIO_BASE       0x3CF00000u
#define GPIO_SIZE       0x00001000u

/* VIC0 interrupt sources (PL192 primary controller) */
#define IRQ_TIMER_EFGH  7u
#define IRQ_TIMER_ABCD  8u
#define IRQ_LCD         14u
#define IRQ_DMAC0       16u
#define IRQ_DMAC1       17u
#define IRQ_USB_OTG     19u
#define IRQ_I2C0        21u
#define IRQ_WHEEL       23u
#define IRQ_ATA         29u
#define IRQ_VIC1_DAISY  31u

/* ARM926EJ-S identification registers returned by CP15 c0 */
#define ARM926_MAIN_ID     0x41069265u
#define ARM926_CACHE_TYPE  0x0f0f0f0fu

/* Retail OSOS/Reprise base size and CFW tail load target */
#define OSOS_STOCK_BODY_LEN   0x00a23d00u
#define CFW_PAYLOAD_LOAD_ADDR 0x08b3c000u
#define CFW_PAYLOAD_MAX_LEN   0x00100000u

#define ECLK_HZ               12000000ull
#define PANEL_W               320u
#define PANEL_H               240u
/* 100 kHz I2C byte transfer latency plus ARMv7 trap headroom (>5 MMIO traps
 * between the IICCON bit-4 write and the trailing IICSTAT2 clear / IICCON
 * read-modify-write so a freshly completed byte IRQ cannot be retired). */
#define I2C_BYTE_US           250ull

struct pl192_vic {
    uint32_t intenable;
    uint32_t intselect;
    uint32_t softint;
    uint32_t vectaddr[32];
    uint32_t vectprio[32];
    uint32_t address;
    int      latch;
};

struct s5l_timer_ch {
    uint32_t con;
    uint32_t cmd;
    uint32_t data0;
    uint32_t data1;
    uint32_t pre;
    uint32_t cnt;
    uint64_t last_us;
    uint64_t frac;
};

struct pl080_ch {
    uint32_t src;
    uint32_t dst;
    uint32_t lli;
    uint32_t ctl;
    uint32_t cfg;
};

struct s5l_spi {
    uint32_t ctrl;
    uint32_t setup;
    uint32_t status;
    uint32_t tx_data[8];
    uint8_t  rx_buf[512];
    uint32_t rx_head;
    uint32_t rx_tail;
    int      ce_active;
    uint32_t cmd_state;
    uint8_t  cmd_op;
    uint32_t flash_addr;
    uint32_t addr_bytes;
};

static struct {
    int enabled;
    int dram_fd;
    int iram_fd;
    int page0_mapped;
    uint32_t dram_size;
    uint8_t *dram;
    uint8_t *iram;
    uint8_t *nor;

    /* ARM926EJ-S system control coprocessor state (CP15) */
    uint32_t cp15_sctlr;
    uint32_t cp15_ttb;
    uint32_t cp15_dacr;
    uint32_t cp15_fsr[2];
    uint32_t cp15_far[2];
    uint32_t cp15_tcm;
    uint32_t cp15_fcse;
    uint32_t cp15_context;
    int      wfi_sleeping;

    /* Dual PL192 VIC + EDGEIC */
    struct pl192_vic vic[2];
    uint32_t vic_raw[2];
    uint32_t edgeic[64];
    uint64_t irq_counts[64];
    int      note_irq_pending;

    /* Timers A..H (0..3 -> 0x00..0x7f, 4..7 -> 0xA0..0x114) */
    struct s5l_timer_ch tim[8];
    uint32_t ticnt[2];
    uint32_t tstat;
    uint64_t last_tick_us;

    /* I2C0 + PCF50635 PMU (0x73) + CS42L55 DAC (0x4A) */
    uint32_t iiccon;
    uint32_t iicstat;
    uint32_t iicadd;
    uint32_t iicds;
    uint32_t iicstat2;
    uint32_t iicunk10, iicunk14, iicunk18;
    int      i2c_busy, i2c_addr_pending, i2c_reg_pending, i2c_read_mode, i2c_byte_done;
    int      i2c_armed, i2c_addr_ev, i2c_wrote_data;
    uint64_t i2c_due_us;
    uint8_t  i2c_dev, i2c_reg, i2c_reg_saved;
    uint8_t  pmu[256];
    uint8_t  codec[256];
    int      backlight_level;
    int      hold_on;
    int      batt_pct;
    char     batt_state;
    char     msg[6];
    unsigned msg_n;

    /* ClickWheel controller (0x3C200000, VIC0 IRQ 23) */
    uint32_t wheel_reg[32];
    uint32_t wheel_fifo[16];
    unsigned wheel_fhead;
    unsigned wheel_ftail;
    uint32_t wheel_pkt;
    int      wheel_pos;
    uint32_t wheel_scan;
    uint32_t wheel_btns;
    uint32_t wheel_held;
    uint32_t wheel_clicks;
    uint32_t wheel_release_wait;
    uint64_t wheel_release_at;
    int      wheel_move;
    int      wheel_queue;
    uint32_t wheel_cfg_units;
    uint32_t wheel_cfg_packet;
    uint32_t wheel_cfg_step_us;
    uint32_t wheel_cfg_lift_us;
    uint64_t wheel_next_us;
    uint64_t wheel_btn_next_us;
    uint64_t wheel_host_gate_us;
    int      wheel_btn_repeats;
    int      wheel_touching;

    /* LCD (0x38300000) + DISP (0x38900000) + LCD_WIN (0x39200000) */
    uint32_t lcd_reg[0x100 / 4];
    uint32_t disp_reg[0x400 / 4];
    uint32_t lcd_cmd;
    int      lcd_ramwr;
    uint32_t lcd_x0, lcd_x1, lcd_y0, lcd_y1;
    uint32_t lcd_cx, lcd_cy;
    uint8_t  lcd_par[8];
    uint32_t lcd_par_n;
    uint16_t fb[PANEL_W * PANEL_H];
    int      fb_dirty;
    uint64_t last_present_us;
    uint64_t presents;
    uint32_t lcd_frgo_count;

    /* PL080 DMAC0/1 (8 channels each) + I2S0 (0x3CA00000) */
    struct pl080_ch dmac[2][8];
    uint32_t dmac_int_tc[2];
    uint32_t dmac_cfg[2];
    uint64_t audio_dma_due_us[2][8];
    uint8_t  audio_dma_armed[2][8];
    uint32_t i2s_reg[0x100 / 4];
    uint32_t i2s_bytes_per_sec;
    uint64_t audio_active_until_us;

    /* CE-ATA (0x38700000, VIC0 IRQ 29) */
    uint32_t ata_reg[0x100 / 4];
    uint32_t ata_hob[0x100 / 4];         /* high-order byte shadow for LBA48 */
    uint8_t  ata_sec[ATA_SECTOR_MAX];    /* one logical sector of a PIO read */
    uint32_t ata_sec_len;                /* bytes live in ata_sec: 512 for IDENTIFY */
    uint32_t ata_pos;
    uint8_t  ata_out[ATA_SECTOR_MAX];
    uint32_t ata_outpos;
    uint32_t ata_pio_rdata;
    int      ata_pio_latched;
    int      ata_cmd_armed;
    int      ata_read, ata_drq, ata_irq;
    /* Guest traffic to the device controller window (0x38400000). A
     * controller nobody touches cannot enumerate, and "no host request was
     * answered" reads the same whether the guest never started its USB stack
     * or the model stalled it; these two counters tell the two apart. */
    unsigned usb_otg_rd, usb_otg_wr;
    uint64_t ata_lba;
    uint32_t ata_nsec;
    uint32_t ata_dma_reads;
    uint32_t ata_dma_writes;

    /* SPI0/1/2 + SHA1 + Crypto + Misc register banks */
    struct s5l_spi spi[3];
    uint32_t miu[64];
    uint32_t sm1[0x2000 / 4];
    uint32_t sha[0x100 / 4];
    uint32_t sha_h[5];
    uint32_t adm[0x400 / 4];
    uint32_t eic[0x400 / 4];
    uint32_t uphy[0x100 / 4];
    uint32_t clkcon[0x200 / 4];
    uint32_t uart0[0x100 / 4];
    uint32_t gpio[0x400 / 4];
    uint32_t rng_state;

    /* Trace throttles */
    uint32_t unknown_addrs[32];
    int      n_unknown;
    int      trace;
} s5l;

/* ---------- Helpers & Identity ---------- */

static uint32_t host_rd32(const void *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static void host_wr32(void *p, uint32_t v) {
    memcpy(p, &v, 4);
}

static uint32_t read_env_u32(const char *name, uint32_t def) {
    const char *e = getenv(name);
    if (!e || !*e) return def;
    return (uint32_t)strtoul(e, NULL, 0);
}

/* Read an uppercase alphanumeric identity field from /data/podium or real-identity. */
static int read_kv_field(const char *path, const char *key, char *out, size_t cap) {
    FILE *f = fopen(path, "r");
    char line[256];
    size_t klen = key ? strlen(key) : 0;
    out[0] = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        if (!key) {
            size_t k = 0;
            for (const char *p = line; *p && k + 1 < cap; p++) {
                char u = (char)toupper((unsigned char)*p);
                if (isalnum((unsigned char)u)) out[k++] = u;
            }
            out[k] = 0;
            fclose(f);
            return k > 0;
        }
        if (line[0] == '#') continue;
        if (!strncmp(line, key, klen) && line[klen] == '=') {
            const char *v = line + klen + 1;
            size_t len = strcspn(v, "\r\n");
            if (len >= cap) len = cap - 1;
            memcpy(out, v, len);
            out[len] = 0;
            fclose(f);
            return len > 0;
        }
    }
    fclose(f);
    return 0;
}

/* Open an anonymous memory file descriptor backed by RAM/tmpfs. */
static int create_mem_fd(const char *tag, uint32_t bytes) {
    int fd = -1;
#ifdef __NR_memfd_create
    fd = (int)syscall(__NR_memfd_create, tag, MFD_CLOEXEC);
#endif
    if (fd < 0) {
        char tmpl[128];
        snprintf(tmpl, sizeof tmpl, "/tmp/vpod-%s-XXXXXX", tag);
        fd = mkstemp(tmpl);
        if (fd >= 0) unlink(tmpl);
    }
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)bytes) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Track unmapped accesses without flooding stderr. */
static void note_unmapped(uint32_t addr, int is_write, uint32_t val) {
    uint32_t page = addr & ~0xfffu;
    /* This is the one place the machine has refused a guest access, so it is
     * where the ARM926's fault state belongs. DFAR (CP15 c6,c0) takes the
     * address, and DFSR (c5,c0) takes "translation fault, section" = 0b00101
     * with WnR (bit 11) set for a write. Without this the guest's panic screen
     * prints DFAR=0/DFSR=0, which real hardware never does, and the faulting
     * address is lost. It is written before the log dedup, because real
     * hardware updates DFAR/DFSR on every fault, including a repeat of one. */
    s5l.cp15_far[0] = addr;
    s5l.cp15_fsr[0] = is_write ? 0x00000805u : 0x00000005u;
    static int fault_shown = 0;
    if (fault_shown < 4) {
        fault_shown++;
        fprintf(stderr, "s5l8702: fault state DFAR 0x%08x DFSR 0x%08x (%s)\n",
                s5l.cp15_far[0], s5l.cp15_fsr[0], is_write ? "write" : "read");
    }
    for (int i = 0; i < s5l.n_unknown; i++) {
        if (s5l.unknown_addrs[i] == addr) return;
    }
    if (s5l.n_unknown < 32) s5l.unknown_addrs[s5l.n_unknown++] = addr;
    static uint32_t page_hits = 0;
    if (page_hits < 64 || s5l.trace) {
        page_hits++;
        fprintf(stderr, "s5l8702: unmapped %s 0x%08x (page 0x%08x) val=0x%08x pc 0x%08x\n",
                is_write ? "write" : "read", addr, page, val, dev_access_pc());
    }
}

/* ---------- Public Selection & Startup ---------- */

static uint64_t pmu_plug_us;         /* 0: cable from reset (the default) */
static int pmu_cable_state = -1;     /* last level, -1 until first read */
static uint64_t pmu_boot_us;         /* host monotonic time of the first PMU read */
static uint64_t pmu_unplug_us;       /* cable removed this long after it (0: never) */
static uint64_t pmu_replug_us;       /* and put back here (0: never) */
static int pmu_boot_clock;           /* the clock above has been taken */
static int pmu_vbus(void);           /* the one cable-state owner */
static void peripheral_reset(void);

void s5l8702_select(int on) {
    s5l.enabled = on ? 1 : 0;
    if (on && !s5l.pmu[0x00]) peripheral_reset();
}

int s5l8702_enabled(void) {
    return s5l.enabled;
}

int s5l8702_detect_at_startup(const char *image_path) {
    const char *env = getenv("VPOD_MACHINE");
    if (env && !strcmp(env, "classic")) { s5l.enabled = 1; return 1; }
    if (env && !strcmp(env, "video")) { s5l.enabled = 0; return 0; }

    /* Inspect file magic/vectors directly so Classic binaries launch reliably
     * even if invoked manually without VPOD_MACHINE set. */
    if (image_path && *image_path) {
        FILE *f = fopen(image_path, "rb");
        if (f) {
            uint8_t hdr[2064];
            size_t n = fread(hdr, 1, sizeof hdr, f);
            fclose(f);
            if (n >= 64) {
                /* Apple .ipod Rockbox header: 4-byte checksum + "ip6g" */
                if (!memcmp(hdr + 4, "ip6g", 4)) { s5l.enabled = 1; return 1; }
                uint32_t w0 = host_rd32(hdr);
                uint32_t w8 = host_rd32(hdr + 0x20);
                /* Raw Rockbox ipod6g image: crt0 vector jump 0xea00000d + S5L reset handler */
                if (w0 == 0xea00000du && (w8 & 0xff000000u) == 0x08000000u) {
                    s5l.enabled = 1;
                    return 1;
                }
                /* Raw RetailOS 2.0.5 / Reprise body: S5L scatter startup branch */
                if (w0 == 0xea002258u) { s5l.enabled = 1; return 1; }
                /* Container with 2048-byte IM3/8900/boot header before Reprise/OSOS body */
                if (n >= 2052 && host_rd32(hdr + 2048) == 0xea002258u) {
                    s5l.enabled = 1;
                    return 1;
                }
            }
        }
    }

    /* Fall back to presentation identity file only when image is ambiguous. */
    char id[32];
    if (read_kv_field("/data/podium/guest/identity", NULL, id, sizeof id) &&
        (!strncmp(id, "CLASSIC", 7) || !strcmp(id, "REAL"))) {
        /* Only switch if not booting an explicit PP502x "portalplayer" binary. */
        if (image_path && *image_path) {
            FILE *f = fopen(image_path, "rb");
            if (f) {
                uint8_t hdr[64];
                size_t n = fread(hdr, 1, sizeof hdr, f);
                fclose(f);
                if (n >= 48 && (!memcmp(hdr + 4, "ipod", 4) || !memcmp(hdr + 32, "portalplayer", 12)))
                    return 0;
            }
        }
        s5l.enabled = 1;
        return 1;
    }
    return 0;
}

uint32_t s5l8702_dram_bytes(void) {
    uint32_t ram_mb = read_env_u32("VPOD_CLASSIC_RAM_MB", S5L_DRAM_DEFAULT_MB);
    if (ram_mb < 32u) ram_mb = 32u;
    if (ram_mb > S5L_DRAM_MAX_MB) ram_mb = S5L_DRAM_MAX_MB;
    return ram_mb << 20;
}

void s5l8702_guest_ranges(const uint32_t **starts, const uint32_t **ends, size_t *count) {
    static uint32_t s_starts[7], s_ends[7];
    uint32_t ram_sz = s5l8702_dram_bytes();

    s_starts[0] = 0x00000000u;           s_ends[0] = S5L_IRAM_SIZE;
    s_starts[1] = S5L_DRAM_BASE;         s_ends[1] = S5L_DRAM_BASE + ram_sz;
    s_starts[2] = S5L_IRAM_BASE;         s_ends[2] = S5L_IRAM_BASE + S5L_IRAM_SIZE;
    s_starts[3] = S5L_IRAM_UNCACHED40;   s_ends[3] = S5L_IRAM_UNCACHED40 + S5L_IRAM_SIZE;
    s_starts[4] = S5L_DRAM_UNCACHED48;   s_ends[4] = S5L_DRAM_UNCACHED48 + ram_sz;
    s_starts[5] = S5L_IRAM_UNCACHED62;   s_ends[5] = S5L_IRAM_UNCACHED62 + S5L_IRAM_SIZE;
    s_starts[6] = S5L_DRAM_UNCACHED88;   s_ends[6] = S5L_DRAM_UNCACHED88 + ram_sz;
    *starts = s_starts;
    *ends = s_ends;
    *count = 7;
}

static int map_fixed(uint32_t va, uint32_t size, int fd, off_t off, const char *what) {
    void *p = mmap((void *)(uintptr_t)va, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_SHARED | MAP_FIXED, fd, off);
    if (p == MAP_FAILED) {
        fprintf(stderr, "s5l8702: mmap %s @ 0x%08x (+0x%x) failed: %s\n",
                what, va, size, strerror(errno));
        return -1;
    }
    return 0;
}

int s5l8702_init_memory(int *page0_mapped) {
    s5l.dram_size = s5l8702_dram_bytes();
    uint32_t ram_mb = s5l.dram_size >> 20;      /* the two log lines below name it */
    s5l.dram_fd = create_mem_fd("s5l_dram", s5l.dram_size);
    s5l.iram_fd = create_mem_fd("s5l_iram", S5L_IRAM_SIZE);
    s5l.nor = calloc(1, S5L_NOR_SIZE);
    if (s5l.dram_fd < 0 || s5l.iram_fd < 0 || !s5l.nor) return -1;

    if (map_fixed(S5L_DRAM_BASE, s5l.dram_size, s5l.dram_fd, 0, "DRAM") < 0 ||
        map_fixed(S5L_DRAM_UNCACHED48, s5l.dram_size, s5l.dram_fd, 0, "DRAM48") < 0 ||
        map_fixed(S5L_DRAM_UNCACHED88, s5l.dram_size, s5l.dram_fd, 0, "DRAM88") < 0 ||
        map_fixed(S5L_IRAM_BASE, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM") < 0 ||
        map_fixed(S5L_IRAM_UNCACHED40, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM40") < 0 ||
        map_fixed(S5L_IRAM_UNCACHED62, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM62") < 0)
        return -1;

    s5l.dram = (uint8_t *)(uintptr_t)S5L_DRAM_BASE;
    s5l.iram = (uint8_t *)(uintptr_t)S5L_IRAM_BASE;

    /* Try mapping IRAM at VA 0; fall back to 0x2000..0x40000 if mmap_min_addr denies page 0. */
    void *p0 = mmap((void *)(uintptr_t)0x0u, S5L_IRAM_SIZE,
                    PROT_READ | PROT_WRITE | PROT_EXEC, MAP_SHARED | MAP_FIXED, s5l.iram_fd, 0);
    if (p0 != MAP_FAILED) {
        s5l.page0_mapped = 1;
        fprintf(stderr, "s5l8702: page 0 IRAM mapped natively (%u MB DRAM)\n", ram_mb);
    } else {
        s5l.page0_mapped = 0;
        if (map_fixed(PAGE0_END, S5L_IRAM_SIZE - PAGE0_END, s5l.iram_fd, PAGE0_END, "IRAM0_HI") < 0) {
#if defined(__arm__)
            return -1;
#else
            /* The host interpreter fetches IRAM through s5l8702_ram_ptr(); it
             * needs no fixed mapping above page 0 either. */
            fprintf(stderr, "s5l8702: host build cannot map IRAM at 0x2000 (%s); the interpreter uses the backing store\n",
                    strerror(errno));
#endif
        }
        fprintf(stderr, "s5l8702: page 0 not mappable (%s); page 0 runs interpreted (%u MB DRAM)\n",
                strerror(errno), ram_mb);
    }
    if (page0_mapped) *page0_mapped = s5l.page0_mapped;
    return 0;
}

static void mark_direct(uint8_t *direct, uint32_t start, uint32_t size) {
    uint32_t hi = start + size;
    for (uint32_t a = start & ~0xffffu; a < hi; a += 0x10000u)
        direct[a >> 16] = 1;
}

void s5l8702_update_direct(uint8_t *direct, int page0_mapped) {
    (void)page0_mapped;
    memset(direct, 0, 1u << 16);
    /* IRAM [0x2000, 0x40000) is always mmap'd at VA 0x2000..0x3ffff even when
     * mmap_min_addr denies page 0 (< 0x2000). Mark the whole 256 KiB IRAM window
     * direct; jit.c (is_direct/emit_check) and interp.c (is_direct) separately
     * guard [0, PAGE0_END) whenever page 0 is not mapped. The host interpreter
     * has no fixed mapping there at all: its accesses go through the backing
     * store, so no block is direct. */
#if defined(__arm__)
    mark_direct(direct, 0x0u, S5L_IRAM_SIZE);
#endif
    mark_direct(direct, S5L_DRAM_BASE, s5l.dram_size);
    mark_direct(direct, S5L_DRAM_UNCACHED48, s5l.dram_size);
    mark_direct(direct, S5L_DRAM_UNCACHED88, s5l.dram_size);
    mark_direct(direct, S5L_IRAM_BASE, S5L_IRAM_SIZE);
    mark_direct(direct, S5L_IRAM_UNCACHED40, S5L_IRAM_SIZE);
    mark_direct(direct, S5L_IRAM_UNCACHED62, S5L_IRAM_SIZE);
}

uint8_t *s5l8702_ram_ptr(uint32_t addr, uint32_t len) {
    if (!s5l.dram || !s5l.iram || len == 0) return NULL;
    if (addr < S5L_IRAM_SIZE && addr + len <= S5L_IRAM_SIZE)
        return s5l.iram + addr;
    if (addr >= S5L_IRAM_BASE && addr - S5L_IRAM_BASE + len <= S5L_IRAM_SIZE)
        return s5l.iram + (addr - S5L_IRAM_BASE);
    if (addr >= S5L_IRAM_UNCACHED40 && addr - S5L_IRAM_UNCACHED40 + len <= S5L_IRAM_SIZE)
        return s5l.iram + (addr - S5L_IRAM_UNCACHED40);
    if (addr >= S5L_IRAM_UNCACHED62 && addr - S5L_IRAM_UNCACHED62 + len <= S5L_IRAM_SIZE)
        return s5l.iram + (addr - S5L_IRAM_UNCACHED62);
    if (addr >= S5L_DRAM_BASE && addr - S5L_DRAM_BASE + len <= s5l.dram_size)
        return s5l.dram + (addr - S5L_DRAM_BASE);
    if (addr >= S5L_DRAM_UNCACHED48 && addr - S5L_DRAM_UNCACHED48 + len <= s5l.dram_size)
        return s5l.dram + (addr - S5L_DRAM_UNCACHED48);
    if (addr >= S5L_DRAM_UNCACHED88 && addr - S5L_DRAM_UNCACHED88 + len <= s5l.dram_size)
        return s5l.dram + (addr - S5L_DRAM_UNCACHED88);
    return NULL;
}

/* The core's DMA master: the transfer moves between the device and guest memory
 * at the address the guest programmed into DIEPDMA/DOEPDMA. The core's own
 * descriptor words say "internal DMA" (GHWCFG2 0x00002010), and the guest's
 * driver believes them: it programs DIEPDMA/DOEPDMA and never touches DFIFO, so
 * a port with no master here is a port that delivers no SETUP at all and leaves
 * the guest's stack waiting for a packet it cannot read.
 *
 * The classic model registered this and the production machine did not, which
 * is exactly the silence measured at 0c7b66f: SETUP issued, 0 bytes answered. */
static void otg_dma(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest)
{
    uint8_t *p = s5l8702_ram_ptr(addr, len);
    uint32_t i;
    if (p) {
        if (to_guest) memcpy(p, buf, len);
        else memcpy(buf, p, len);
        return;
    }
    /* A range that crosses a mapping is moved byte by byte through the same
     * view; a byte the machine does not serve reads as zero and the core says
     * so rather than inventing device bytes. */
    for (i = 0; i < len; i++) {
        uint8_t *q = s5l8702_ram_ptr(addr + i, 1u);
        if (to_guest) {
            if (q) *q = buf[i];
        } else {
            buf[i] = q ? *q : 0;
        }
    }
}


uint32_t s5l8702_exec_alias(uint32_t pc) {
    if (s5l.page0_mapped) return 0;
    return pc < PAGE0_END ? S5L_IRAM_BASE + pc : 0;
}

/* ---------- Identity, SysCfg NOR, & BootInfo ---------- */

/* This machine has no reset of its own and the body asks for one: at
 * 0x0835E934 it clears the watchdog (0x3C800000 <= 0), writes the 0xAA5 magic
 * to CLKCON + 0x50 (0x3C500050) and then loops (0x0835E94C: b 0x0835DF30),
 * because on silicon that write reboots the SoC and the loop is never run. So
 * the write itself is the reset: the request is latched here and applied
 * between guest blocks by s5l8702_take_reset(), which puts the core back at the
 * boot entry in the register state the image starts in. RAM, IRAM and the
 * machine's devices are left alone: a warm reset does not clear them, and the
 * boot code re-initialises every device it wants. A guest that keeps asking is
 * capped, so a boot loop reads as a boot loop instead of a hang. */
#define RESET_MAGIC_REG (CLKCON_BASE + 0x50u)
#define RESET_LIMIT     3
static int reset_pending;
static int reset_count;
static struct arm_cpu entry_state;      /* the registers s5l8702_load_image produced */

static void vic_update_levels(void);

/* Called between guest blocks with the live core; 1 if a reset was applied. */
int s5l8702_take_reset(struct arm_cpu *c, struct vcpu *v) {
    if (!reset_pending) return 0;
    reset_pending = 0;
    *c = entry_state;
    vcpu_reset(v, VCPU_SVC | VCPU_I | VCPU_F);
    /* Silicon reset returns VIC masks, CP15 MMU control, I2C state, and WFI to power-on idle. */
    s5l.vic[0].intenable = 0;
    s5l.vic[1].intenable = 0;
    s5l.vic_raw[0] = 0;
    s5l.vic_raw[1] = 0;
    s5l.cp15_sctlr = 0;
    s5l.wfi_sleeping = 0;
    s5l.i2c_armed = 0;
    vic_update_levels();
    fprintf(stderr, "s5l8702: reset %d applied: boot entry 0x%08x, RAM preserved\n",
            reset_count, S5L_DRAM_BASE);
    return 1;
}

static void note_software_reset(void) {
    reset_count++;
    if (reset_count > RESET_LIMIT) {
        if (reset_count == RESET_LIMIT + 1)
            fprintf(stderr, "s5l8702: reset %d requested; not rebooting again, the guest stays parked\n",
                    reset_count);
        return;
    }
    fprintf(stderr, "s5l8702: reset %d requested (watchdog cleared, 0x%08x <= 0xAA5)\n",
            reset_count, RESET_MAGIC_REG);
    reset_pending = 1;
}

/* The unit's serial number as the guest's SysInfo carries it; the USB function
 * reports the same string the host and the guest both see. */
static char g_serial[32] = "8M8371TA2C7";
const char *s5l8702_serial(void) { return g_serial; }

static void populate_identity(void) {
    char model[32] = "MB565", serial[32] = "8M8371TA2C7", guid[32] = "000A2700137F2820";
    char hwv_str[32] = "";
    uint32_t hwvr = 0x00130300u;
    uint32_t scfg_hwvr = 0x00130100u;

    read_kv_field("/data/podium/real-identity", "MODEL", model, sizeof model);
    if (!read_kv_field("/data/podium/real-identity", "SERIAL", serial, sizeof serial))
        read_kv_field("/data/podium/apple-serial", NULL, serial, sizeof serial);
    if (!read_kv_field("/data/podium/real-identity", "GUID", guid, sizeof guid))
        read_kv_field("/data/podium/firewire-guid", NULL, guid, sizeof guid);
    if (read_kv_field("/data/podium/real-identity", "HWV", hwv_str, sizeof hwv_str)) {
        scfg_hwvr = (uint32_t)strtoul(hwv_str, NULL, 0);
        /* BootROM SysInfo +0x84 requires HwVr >= 0x00130300 on OS 2.0.5 while SCfg
         * preserves the device's raw SysCfg revision word (typically 0x00130100). */
        if ((scfg_hwvr >> 16) != 0x13u || (scfg_hwvr & 0xffffu) >= 0x0300u)
            hwvr = scfg_hwvr;
    }
    hwvr = read_env_u32("IPOD_HWVR", hwvr);
    snprintf(g_serial, sizeof g_serial, "%s", serial);

    /* Boot ROM handoff block at IRAM1 top (0x2203FE00..0x2203FFFF). */
    uint8_t *sysinfo = s5l.iram + (0x2203fe00u - S5L_IRAM_BASE);
    memset(sysinfo, 0, 0x200);
    host_wr32(sysinfo + 0x84, hwvr);
    host_wr32(sysinfo + 0xe0, s5l.dram_size);
    host_wr32(sysinfo + 0xe4, S5L_DRAM_BASE);
    if (strlen(serial) < 32) memcpy(sysinfo + 0x18, serial, strlen(serial));
    if (strlen(model) < 16) memcpy(sysinfo + 0x98, model, strlen(model));
    memcpy(sysinfo + 0x08, "iPod P39", 8);
    if (strlen(guid) == 16) {
        uint64_t g = strtoull(guid, NULL, 16);
        host_wr32(sysinfo + 0x38, (uint32_t)g);
        host_wr32(sysinfo + 0x3c, (uint32_t)(g >> 32));
    }

    host_wr32(sysinfo + 0x100, 0x2d2d2d2du); /* "----" cold boot */
    host_wr32(sysinfo + 0x104, 0x2d2d2d2du);
    host_wr32(sysinfo + 0x118, 0x53797349u); /* "IsyS" */
    host_wr32(sysinfo + 0x11c, 0x2203fe00u); /* -> SysInfo */

    /* Write SCfg table into SPI NOR flash (both offset 0 and 0x4000 so
     * syscfg_read / Rockbox Debug->HW Info find the exact serial and GUID). */
    static const uint32_t scfg_offs[] = { 0x0u, 0x4000u };
    for (size_t i = 0; i < sizeof scfg_offs / sizeof scfg_offs[0]; i++) {
        uint8_t *sc = s5l.nor + scfg_offs[i];
        memset(sc, 0, 0x100);
        host_wr32(sc + 0x00, 0x53436667u); /* 'SCfg' */
        host_wr32(sc + 0x04, 0x18u + 4u * 20u);
        host_wr32(sc + 0x08, 0x200u);
        host_wr32(sc + 0x0c, 0x00010002u);
        host_wr32(sc + 0x14, 4u);
        /* Tag entries: 4-byte tag + 16-byte payload */
        uint8_t *e = sc + 0x18;
        host_wr32(e + 0, 0x53724e6du); memcpy(e + 4, serial, strlen(serial) < 16 ? strlen(serial) : 16); e += 20; /* SrNm */
        host_wr32(e + 0, 0x4d6f6423u); memcpy(e + 4, model, strlen(model) < 16 ? strlen(model) : 16); e += 20;    /* Mod# */
        host_wr32(e + 0, 0x48775672u); host_wr32(e + 4, scfg_hwvr); e += 20;                                      /* HwVr */
        host_wr32(e + 0, 0x46774964u);                                                                            /* FwId */
        if (strlen(guid) == 16) {
            uint64_t g = strtoull(guid, NULL, 16);
            host_wr32(e + 4, (uint32_t)g);
            host_wr32(e + 8, (uint32_t)(g >> 32));
        }
    }
    fprintf(stderr, "s5l8702: identity %s serial=%s guid=%s HwVr=0x%08x (SCfg 0x%08x)\n",
            model, serial, guid, hwvr, scfg_hwvr);
}

/* Refresh PCF50635 battery ADC (0x55..0x57) and charger status (0x4b) from batt_pct/state. */
static void pmu_update_battery(void) {
    int pct = s5l.batt_pct;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    uint32_t adc = (pmu_vbus() || pct >= 100)
                   ? 1023u : (750u + ((uint32_t)pct * 273u) / 100u);
    if (adc > 1023u) adc = 1023u;
    s5l.pmu[0x55] = (uint8_t)((adc >> 2) & 0xffu);
    s5l.pmu[0x56] = 0;
    s5l.pmu[0x57] = (uint8_t)(0x80u | (adc & 3u));
    /* Report USB power only (USBPRES|USBOK) rather than wall-adapter ADAPTOK,
     * which puts the retail power manager into a full-screen charging lock.
     * All three come from pmu_vbus() alone; MBCS1 is the stored copy, so the
     * edge refresh below is what keeps it equal to OOCSTAT after a change. */
    s5l.pmu[0x4b] = pmu_mbcs1(pmu_vbus()); /* MBCS1: USBPRES|USBOK */
}

/* In-RAM write overlay used when the Classic disk image is on a read-only
 * filesystem or DISK_WRITE is unset, so ATA writes read back consistently
 * during the session instead of falling back to another disk partition. */
#define RO_OV_SLOTS 2048u
static struct {
    int warned;
    uint32_t count;
    uint64_t lba[RO_OV_SLOTS];
    uint8_t  sec[RO_OV_SLOTS][512];
} ro_ov;

static void ro_ov_reset(void) {
    ro_ov.warned = 0;
    ro_ov.count = 0;
}

static int ro_ov_find(uint64_t lba) {
    for (uint32_t i = 0; i < ro_ov.count; i++) {
        if (ro_ov.lba[i] == lba)
            return (int)i;
    }
    return -1;
}

static void ro_ov_store_sectors(uint64_t lba, uint32_t n, const uint8_t *buf) {
    for (uint32_t i = 0; i < n; i++) {
        int slot = ro_ov_find(lba + i);
        if (slot < 0) {
            if (ro_ov.count >= RO_OV_SLOTS) {
                if (!ro_ov.warned) {
                    ro_ov.warned = 1;
                    fprintf(stderr, "s5l8702: in-RAM ATA write overlay full (%u sectors)\n",
                            RO_OV_SLOTS);
                }
                return;
            }
            slot = (int)ro_ov.count++;
            ro_ov.lba[slot] = lba + i;
        }
        memcpy(ro_ov.sec[slot], buf + (size_t)i * 512u, 512u);
    }
}

static void ro_ov_apply(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (ro_ov.count == 0u) return;
    for (uint32_t i = 0; i < n; i++) {
        int slot = ro_ov_find(lba + i);
        if (slot >= 0)
            memcpy(buf + (size_t)i * 512u, ro_ov.sec[slot], 512u);
    }
}

static void peripheral_reset(void) {
    ro_ov_reset();
    memset(&s5l.cp15_sctlr, 0, sizeof s5l - offsetof(typeof(s5l), cp15_sctlr));
    s5l.vic[0].latch = -1;
    s5l.vic[1].latch = -1;
    s5l.batt_pct = 100;
    s5l.batt_state = 'u';
    s5l.pmu[0x00] = 0x35;                /* PCF50635 device ID */
    s5l.pmu[0x12] = 0xe1u;               /* OOCSTAT: ONKEY|SYSOK|BATOK|TMPOK */
    s5l.pmu[0x87] = 0x02;                /* GPIOSTAT: hold switch off */
    pmu_plug_us = (uint64_t)read_env_u32("VPOD_USB_PLUG_AFTER_MS", 0u) * 1000u;
    pmu_unplug_us = (uint64_t)read_env_u32("VPOD_USB_UNPLUG_AFTER_MS", 0u) * 1000u;
    pmu_replug_us = (uint64_t)read_env_u32("VPOD_USB_REPLUG_AFTER_MS", 0u) * 1000u;
    pmu_boot_clock = 0;                  /* the boot clock is taken on the first read */
    pmu_update_battery();
    /* Positive control for the trace: the value the launcher set is visible
     * here, so a run without trace lines proves the guest did not read the
     * PMU, not that the environment failed to arrive. */
    fprintf(stderr, "s5l8702: pmu trace %s (PMU_TRACE) build %s\n",
            getenv("PMU_TRACE") ? "on" : "off", PODIUM_BUILD_NOTE);
    /* A cable already on the connector at power-on leaves EXT2ON2R latched,
     * as the chip does, and the guest finds it set at boot. This does not by
     * itself explain the 0x22003b70 wfi park: a build without it and a build
     * with it both park, on the same disk. */
    pmu_cable_state = pmu_vbus();
    s5l.pmu[0x03] = pmu_latch_next(s5l.pmu[0x03], 0, pmu_cable_state);
    fprintf(stderr, "pmu reset: 4b=%02x 12=%02x 03=%02x\n",
            s5l.pmu[0x4b], pmu_oocstat(pmu_cable_state), s5l.pmu[0x03]);
    s5l.pmu[0x28] = 0x20u;               /* initial panel brightness */
    s5l.pmu[0x29] = 0x01u;               /* backlight enable */
    /* BootROM leaves IICCON at 0x184 (CK_REG=4, ACK_GEN, byte IRQ enabled);
     * drivers read-modify-write bits rather than re-programming IRQ masks. */
    s5l.iiccon = 0x184u;
    s5l.codec[0x01] = 0x5au;             /* CS42L55 chip ID rev A */
    s5l.clkcon[0x54 / 4] = 1u;           /* RSTSR: hardware reset status */
    s5l.sm1[0xc80 / 4] = 0x004e7309u;    /* SM1 engine ID */
    s5l.lcd_reg[0x1c / 4] = 0x0106u;     /* LCD_STATUS: TX ready, not busy */
    /* Power-on window is the whole panel, as the controller leaves it. With
     * zeroes here a guest that streams a picture without a 0x2A/0x2B window
     * (Rockbox 6G does) wrote every pixel to (0,0): frames presented black. */
    s5l.lcd_x0 = 0; s5l.lcd_y0 = 0;
    s5l.lcd_x1 = PANEL_W - 1; s5l.lcd_y1 = PANEL_H - 1;
    s5l.lcd_cx = 0; s5l.lcd_cy = 0;
    s5l.disp_reg[0x214 / 4] = 0x013f00efu;
    s5l.spi[0].status = 0x3e00u;
    s5l.spi[1].status = 0x3e00u;
    s5l.spi[2].status = 0x3e00u;
    /* The USB core is a device: it carries setup packets, endpoint state and
     * packet FIFOs between the guest's USB stack and a host (dev_dwc2.c). Its
     * four description words are seeded there with the values a DesignWare
     * driver checks before it will touch USB: 9 device endpoints, internal DMA,
     * 0x820 FIFO words, dedicated TxFIFOs. */
    dwc2_reset();
    /* dwc2_reset() clears the core, callback included: the master goes back on
     * the port straight after it, or the guest's own driver's DMA never lands. */
    dwc2_set_dma(otg_dma);
    s5l.gpio[0x144 / 4] = (mach_disk_sectors() > 0) ? (1u << 6) : 0u; /* Pin 86: ATA media present */
    s5l.gpio[0x1c4 / 4] = 1u << 7;       /* PDAT14 bit 7: active-low hold/sense high */
    s5l.wheel_reg[0x10 / 4] = 1u;        /* ClickWheel RX interrupt unmasked */
    /* Pre-arm Timer E as a 1 MHz free-running microsecond clock (12 MHz / 12). */
    s5l.tim[4].con = (4u << 8) | (1u << 6);
    s5l.tim[4].pre = 11u;
    s5l.tim[4].data0 = 0xffffffffu;
    s5l.tim[4].cmd = 1u;
    s5l.tim[4].last_us = cpu_guest_time_us();
    s5l.sha_h[0] = 0x67452301u;
    s5l.sha_h[1] = 0xefcdab89u;
    s5l.sha_h[2] = 0x98badcfeu;
    s5l.sha_h[3] = 0x10325476u;
    s5l.sha_h[4] = 0xc3d2e1f0u;
    s5l.i2s_bytes_per_sec = I2S_BYTES_PER_SEC;
    s5l.rng_state = 0x13572468u;
    /* Default ClickWheel gesture: 8 ring units (4-unit touch settle plus
     * 4-unit scroll detent) sent 2 units per packet, 4 ms apart, followed by
     * a 30 ms lift pause. Front-ends override WHEEL_UNITS/WHEEL_LIFT_US per
     * guest contract (e.g. 4 units / 20 ms for quarter-turn drivers). */
    s5l.wheel_cfg_units = read_env_u32("WHEEL_UNITS", 8u);
    s5l.wheel_cfg_packet = read_env_u32("WHEEL_PACKET", 2u);
    if (!s5l.wheel_cfg_packet) s5l.wheel_cfg_packet = 1u;
    s5l.wheel_cfg_step_us = read_env_u32("WHEEL_STEP_US", 4000u);
    s5l.wheel_cfg_lift_us = read_env_u32("WHEEL_LIFT_US", 30000u);
    s5l.trace = getenv("VPOD_TRACE") != NULL;
}

int s5l8702_load_image(const char *path, struct arm_cpu *cpu) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t off = 0;

    if (!f) { perror(path); return -1; }
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);

    peripheral_reset();
    memset(s5l.dram, 0, s5l.dram_size);
    memset(s5l.iram, 0, S5L_IRAM_SIZE);
    memset(s5l.nor, 0xff, S5L_NOR_SIZE);
    populate_identity();

    size_t len = (size_t)sz;
    if (len >= 64 && !memcmp(buf + 4, "ip6g", 4)) {
        off = 8;
        len -= 8;
    } else if (len >= 2052 && host_rd32(buf + 2048) == 0xea002258u) {
        off = 2048;
        len -= 2048;
    }

    const uint8_t *body = buf + off;
    uint32_t w0 = len >= 4 ? host_rd32(body) : 0;
    uint32_t w8 = len >= 36 ? host_rd32(body + 0x20) : 0;
    int is_rb6g = (w0 == 0xea00000du && (w8 & 0xff000000u) == 0x08000000u);

    if (is_rb6g) {
        if (len > s5l.dram_size) { free(buf); return -1; }
        memcpy(s5l.dram, body, len);
        /* Redirect leaf CPSR IRQ helpers to native stubs before priv_patch() replaces
         * any remaining MRS/MSR instructions with trap UDFs. */
        int npv = pv_active() ? pv_patch_scan((uint32_t *)s5l.dram, len / 4) : 0;
        if (npv > 0)
            fprintf(stderr, "s5l8702: %d interrupt mask functions paravirtual\n", npv);
        /* Patch all privileged ARM instructions across the Rockbox image (safe for
         * crt0 copy to IRAM because trap encodings are position-independent UDFs). */
        size_t patched = priv_patch((uint32_t *)s5l.dram, len / 4);
        /* Firmware text in DRAM stays invariant (runtime hooks flush JIT via CP15 ICache). */
        jit_static_code(S5L_DRAM_BASE, S5L_DRAM_BASE + (uint32_t)(len & ~3u));
        memset(cpu, 0, sizeof *cpu);
        cpu->r[15] = S5L_DRAM_BASE;
        /* Rockbox crt0 invokes memory_init before setting mode stacks. */
        cpu->r[13] = 0x22020000u;
        cpu->cpsr = 0x10u;
        fprintf(stderr, "s5l8702: loaded Rockbox ipod6g (%zu B, %zu trap words, SP=0x22020000)\n",
                len, patched);
    } else {
        size_t main_len = len > OSOS_STOCK_BODY_LEN ? OSOS_STOCK_BODY_LEN : len;
        if (main_len > s5l.dram_size) { free(buf); return -1; }
        memcpy(s5l.dram, body, main_len);
        size_t tail = len > OSOS_STOCK_BODY_LEN ? len - OSOS_STOCK_BODY_LEN : 0;
        uint32_t cfw_off = CFW_PAYLOAD_LOAD_ADDR - S5L_DRAM_BASE;
        if (tail > 0) {
            if (tail > CFW_PAYLOAD_MAX_LEN) tail = CFW_PAYLOAD_MAX_LEN;
            if (cfw_off + tail <= s5l.dram_size) {
                memcpy(s5l.dram + cfw_off, body + OSOS_STOCK_BODY_LEN, tail);
                fprintf(stderr, "s5l8702: placed %zu CFW payload bytes at 0x%08x\n",
                        tail, CFW_PAYLOAD_LOAD_ADDR);
            }
        }
        /* Redirect leaf CPSR IRQ helpers to native stubs before priv_patch(). */
        int npv = 0;
        if (pv_active()) {
            npv += pv_patch_scan((uint32_t *)s5l.dram, main_len / 4);
            if (tail > 0 && cfw_off + tail <= s5l.dram_size)
                npv += pv_patch_scan((uint32_t *)(s5l.dram + cfw_off), tail / 4);
        }
        if (npv > 0)
            fprintf(stderr, "s5l8702: %d interrupt mask functions paravirtual\n", npv);
        /* Whole-function hooks, when HLE names them (hle.c). Before
         * priv_patch(), as the Video machine does, so the planted jump is not
         * mistaken for a privileged instruction. The table's Classic entries
         * are file offsets into the body, which is what memcpy() above placed
         * at dram offset 0, and each one is refused unless the three words it
         * expects are present — so a different build is reported, not
         * corrupted. */
        if (pv_active() && hle_patch((uint32_t *)s5l.dram, main_len / 4))
            fprintf(stderr, "s5l8702: hooks installed\n");
        /* Patch privileged instructions in the body and any appended CFW payload. */
        size_t patched = priv_patch((uint32_t *)s5l.dram, main_len / 4);
        if (tail > 0)
            patched += priv_patch((uint32_t *)(s5l.dram + cfw_off), tail / 4);

        /* Mark immutable guest text and extension payload static to skip per-epoch memcmp. */
        jit_static_code(S5L_DRAM_BASE, S5L_DRAM_BASE + (uint32_t)(main_len & ~3u));
        if (tail > 0 && cfw_off + tail <= s5l.dram_size)
            jit_static_code(CFW_PAYLOAD_LOAD_ADDR, CFW_PAYLOAD_LOAD_ADDR + (uint32_t)(tail & ~3u));

        memset(cpu, 0, sizeof *cpu);
        cpu->r[15] = S5L_DRAM_BASE;
        cpu->r[13] = 0;
        cpu->cpsr = 0x10u;
        entry_state = *cpu;
        fprintf(stderr, "s5l8702: loaded flat S5L8702 body (%zu B main, %zu B cfw, %zu trap words)\n",
                main_len, tail, patched);
    }

    free(buf);
    return 0;
}

/* ---------- VIC & Interrupts ---------- */

static void vic_update_levels(void) {
    uint32_t irq1 = (s5l.vic_raw[1] | s5l.vic[1].softint) & s5l.vic[1].intenable & ~s5l.vic[1].intselect;
    if (irq1) s5l.vic_raw[0] |= (1u << IRQ_VIC1_DAISY);
    else      s5l.vic_raw[0] &= ~(1u << IRQ_VIC1_DAISY);
    if ((s5l.vic_raw[0] & s5l.vic[0].intenable) || (s5l.vic_raw[1] & s5l.vic[1].intenable))
        s5l.wfi_sleeping = 0;
}

static void vic_raise(int which, int src, int level) {
    uint32_t mask = 1u << (unsigned)(src & 31);
    if (level) s5l.vic_raw[which] |= mask;
    else       s5l.vic_raw[which] &= ~mask;
    vic_update_levels();
}

/* Propagate enabled pending EIC external interrupt groups 0..3 onto VIC0 lines 0..3.
 * Register index follows `r = 6 - group` with pending at +0xA0+4*r and enable at +0xC0+4*r. */
static void eic_update_levels(void) {
    for (uint32_t g = 0; g < 4u; g++) {
        uint32_t r = 6u - g;
        uint32_t pend = s5l.eic[(0x0a0u + 4u * r) / 4u];
        uint32_t en   = s5l.eic[(0x0c0u + 4u * r) / 4u];
        vic_raise(0, (int)g, (pend & en) != 0u);
    }
}

int s5l8702_irq_pending(void) {
    uint32_t s0 = (s5l.vic_raw[0] | s5l.vic[0].softint) & s5l.vic[0].intenable & ~s5l.vic[0].intselect;
    uint32_t s1 = (s5l.vic_raw[1] | s5l.vic[1].softint) & s5l.vic[1].intenable & ~s5l.vic[1].intselect;
    return (s0 | s1) != 0;
}

int s5l8702_fiq_pending(void) {
    uint32_t s0 = (s5l.vic_raw[0] | s5l.vic[0].softint) & s5l.vic[0].intenable & s5l.vic[0].intselect;
    uint32_t s1 = (s5l.vic_raw[1] | s5l.vic[1].softint) & s5l.vic[1].intenable & s5l.vic[1].intselect;
    return (s0 | s1) != 0;
}

int s5l8702_irq_line(void) {
    uint32_t s0 = (s5l.vic_raw[0] | s5l.vic[0].softint) & s5l.vic[0].intenable & ~s5l.vic[0].intselect;
    if (s0) {
        int line = __builtin_ctz(s0);
        if (line != (int)IRQ_VIC1_DAISY) return line;
    }
    uint32_t s1 = (s5l.vic_raw[1] | s5l.vic[1].softint) & s5l.vic[1].intenable & ~s5l.vic[1].intselect;
    if (s1) return 32 + __builtin_ctz(s1);
    return -1;
}

void s5l8702_note_irq(int line) {
    if (line >= 0 && line < 64) s5l.irq_counts[line]++;
}

int s5l8702_sleeping(void) {
    return s5l.wfi_sleeping;
}

void s5l8702_wake(void) {
    s5l.wfi_sleeping = 0;
}

int s5l8702_backlight_level(void) {
    return s5l.backlight_level;
}

int s5l8702_audio_active(void) {
    return cpu_guest_time_us() < s5l.audio_active_until_us;
}

void s5l8702_set_hold(int on) {
    /* Hold switch state is exposed via PCF50635 GPIOSTAT (0x87 bit 1, active
     * low) and GPIO +0x1c4 bit 7, while transitions latch PMU INT6 (0x85 bit 1)
     * and S5L8702 EIC pin 123 (group 3, reg 3, bit 3 -> VIC0 line 3). Never
     * overwrite PDAT10 bit 6 (+0x144, pin 86). */
    int next = on ? 1 : 0;
    int changed = (s5l.hold_on != next);
    s5l.hold_on = next;
    if (s5l.hold_on) s5l.gpio[0x1c4 / 4] &= ~(1u << 7);
    else             s5l.gpio[0x1c4 / 4] |= (1u << 7);
    if (changed) {
        s5l.pmu[0x85] |= 0x02u;
        if (!(s5l.pmu[0x86] & 0x02u)) {
            s5l.eic[0x0acu / 4u] |= (1u << 3);
            eic_update_levels();
        }
    }
}

void s5l8702_irq_report(void) {
    uint64_t tot = 0;
    for (int i = 0; i < 64; i++) tot += s5l.irq_counts[i];
    if (!tot) return;
    fprintf(stderr, "irqs:");
    for (int i = 0; i < 64; i++) {
        if (s5l.irq_counts[i]) {
            fprintf(stderr, " L%d=%llu", i, (unsigned long long)s5l.irq_counts[i]);
            s5l.irq_counts[i] = 0;
        }
    }
    /* What the guest enables is the fact a pending line cannot show: a source
     * the machine raises but the guest never unmasks is serviced zero times
     * for a reason that lives in the guest, not in the model. */
    fprintf(stderr, "  vic0 en %08x raw %08x vic1 en %08x raw %08x\n",
            s5l.vic[0].intenable, s5l.vic_raw[0],
            s5l.vic[1].intenable, s5l.vic_raw[1]);
}

static uint32_t vic_read(int w, uint32_t off) {
    struct pl192_vic *v = &s5l.vic[w];
    uint32_t raw = s5l.vic_raw[w] | v->softint;
    switch (off) {
    case 0x000: return raw & v->intenable & ~v->intselect;
    case 0x004: return raw & v->intenable & v->intselect;
    case 0x008: return raw;
    case 0x00c: return v->intselect;
    case 0x010: return v->intenable;
    case 0x014: return v->intenable;
    case 0x018: return v->softint;
    case 0xf00: {
        uint32_t pending = raw & v->intenable & ~v->intselect;
        if (pending) {
            int bit = __builtin_ctz(pending);
            v->latch = bit;
            return v->vectaddr[bit] ? v->vectaddr[bit] : (uint32_t)bit;
        }
        return v->address;
    }
    default:
        if (off >= 0x100 && off < 0x180) return v->vectaddr[(off - 0x100) / 4];
        if (off >= 0x200 && off < 0x280) return v->vectprio[(off - 0x200) / 4];
        return 0;
    }
}

static void vic_write(int w, uint32_t off, uint32_t val) {
    struct pl192_vic *v = &s5l.vic[w];
    switch (off) {
    case 0x00c: v->intselect = val; break;
    case 0x010: v->intenable |= val; break;
    case 0x014: v->intenable &= ~val; break;
    case 0x018: v->softint |= val; break;
    case 0x01c: v->softint &= ~val; break;
    case 0xf00:
        /* PL192 VICADDRESS write signals end-of-interrupt priority drop ONLY;
         * peripheral level lines (vic_raw) remain asserted until their owner
         * register clears them so a re-armed ISR is never wiped. */
        v->latch = -1;
        v->address = val;
        break;
    default:
        if (off >= 0x100 && off < 0x180) v->vectaddr[(off - 0x100) / 4] = val;
        else if (off >= 0x200 && off < 0x280) v->vectprio[(off - 0x200) / 4] = val;
        break;
    }
    vic_update_levels();
}

/* ---------- CP15 (ARM926EJ-S) ---------- */

int s5l8702_cp15_op(void *ctx, struct arm_cpu *c, uint32_t insn) {
    (void)ctx;
    unsigned coproc = (insn >> 8) & 15u;
    unsigned op1    = (insn >> 21) & 7u;
    unsigned read   = (insn >> 20) & 1u;
    unsigned crn    = (insn >> 16) & 15u;
    unsigned rt     = (insn >> 12) & 15u;
    unsigned op2    = (insn >> 5) & 7u;
    unsigned crm    = insn & 15u;
    uint32_t *reg   = NULL;
    uint32_t val    = 0;
    int handled     = 0;

    if (coproc != 15u) return 0;

    switch (crn) {
    case 0:
        if (!read) return 1;
        if (op1 == 0 && op2 == 0) { val = ARM926_MAIN_ID; handled = 1; }
        else if (op1 == 0 && op2 == 1) { val = ARM926_CACHE_TYPE; handled = 1; }
        break;
    case 1: reg = &s5l.cp15_sctlr; break;
    case 2: reg = &s5l.cp15_ttb; break;
    case 3: reg = &s5l.cp15_dacr; break;
    case 5: reg = &s5l.cp15_fsr[op2 & 1u]; break;
    case 6: reg = &s5l.cp15_far[op2 & 1u]; break;
    case 7:
        /* Test-and-clean DCache writes Z=1 into CPSR when rt == 15 (APSR). */
        if (read && (crm == 10u || crm == 14u) && op2 == 3u && rt == 15u) {
            c->cpsr = (c->cpsr & ~0xf0000000u) | ARM_CPSR_Z;
            return 1;
        }
        /* Wait-For-Interrupt (mcr p15, 0, r0, c7, c0, 4). A guest that sleeps
         * for an interrupt this machine never raises looks identical to a
         * guest in a spin loop, so name the sleeping address once per site. */
        if (!read && crm == 0u && op2 == 4u) {
            if (!s5l8702_irq_pending() && !s5l8702_fiq_pending()) {
                if (s5l.trace) {
                    static uint32_t wfi_seen[24];
                    static int nwfi;
                    uint32_t wpc = dev_access_pc();
                    int known = 0;
                    for (int i = 0; i < nwfi; i++)
                        if (wfi_seen[i] == wpc) { known = 1; break; }
                    if (!known && nwfi < 24) {
                        wfi_seen[nwfi++] = wpc;
                        fprintf(stderr, "s5l8702 wfi pc 0x%08x\n", wpc);
                    }
                }
                s5l.wfi_sleeping = 1;
            }
            return 1;
        }
        /* ARM926EJ-S ICache / unified cache invalidation requires discarding stale translated blocks. */
        if (!read && (crm == 5u || crm == 7u)) {
            jit_flush();
            return 1;
        }
        val = 0;
        handled = 1;
        break;
    case 8:
        val = 0;
        handled = 1;
        break;
    case 9:
        if (crm == 1u) reg = &s5l.cp15_tcm;
        break;
    case 13:
        if (op2 == 0u) reg = &s5l.cp15_fcse;
        else if (op2 == 1u) reg = &s5l.cp15_context;
        break;
    case 15:
        val = 0;
        handled = 1;
        break;
    default:
        break;
    }

    if (reg) {
        handled = 1;
        if (read) {
            val = *reg;
        } else {
            *reg = (crn == 1u) ? (c->r[rt] & 0x0000ffffu) : c->r[rt];
            return 1;
        }
    }
    if (!handled) {
        fprintf(stderr, "s5l8702: unhandled CP15 %s c%u,c%u,%u (op1=%u) pc=0x%08x\n",
                read ? "MRC" : "MCR", crn, crm, op2, op1, c->r[15]);
        return 0;
    }
    if (read && rt != 15u) c->r[rt] = val;
    return 1;
}

/* ---------- Timers A..H (12 MHz ECLK -> real cpu_guest_time_us()) ---------- */

static void timer_recompute_irq(void) {
    int abcd = 0, efgh = 0;
    for (int i = 0; i < 8; i++) {
        uint32_t con = s5l.tim[i].con;
        uint32_t st = (i < 4) ? ((con >> 16) & 7u)
                              : ((s5l.tstat >> (24u - 8u * (uint32_t)(i - 4))) & 0xffu);
        if ((con & (1u << 12)) && st) {
            if (i < 4) abcd = 1;
            else efgh = 1;
        }
    }
    vic_raise(0, IRQ_TIMER_ABCD, abcd);
    vic_raise(0, IRQ_TIMER_EFGH, efgh);
}

/* Decode S5L8702 TxCON[10:8] (Tx_CS) clock source and TxPRE[7:0] prescaler. */
static void timer_rate(const struct s5l_timer_ch *t, uint64_t *hz_out, uint64_t *div_out) {
    static const uint64_t base_hz[8] = {
        ECLK_HZ / 2ull, ECLK_HZ / 4ull, ECLK_HZ / 16ull, ECLK_HZ / 64ull,
        ECLK_HZ, ECLK_HZ, 32768ull, 32768ull
    };
    *hz_out = base_hz[(t->con >> 8) & 7u];
    *div_out = (uint64_t)(t->pre & 0xffu) + 1ull;
}

static uint32_t timer_sync_ch(int ch, uint64_t now_us) {
    struct s5l_timer_ch *t = &s5l.tim[ch];
    if (now_us <= t->last_us) return t->cnt;
    uint64_t du = now_us - t->last_us;
    t->last_us = now_us;

    if (!(t->cmd & 1u)) return t->cnt;

    /* Scale elapsed microseconds by selected Tx_CS clock divided by (pre + 1).
     * When Timer E runs free with CS=4 (ECLK) and pre=11, this is 1 MHz. */
    uint64_t hz, div;
    timer_rate(t, &hz, &div);
    uint64_t num = du * hz + t->frac;
    uint64_t ticks = num / (1000000ull * div);
    t->frac = num % (1000000ull * div);
    if (!ticks) return t->cnt;

    uint64_t next = (uint64_t)t->cnt + ticks;
    uint32_t limit = t->data0;
    if (limit > 0 && next >= limit) {
        t->cnt = (uint32_t)(next % limit);
        if (ch < 4) t->con |= (1u << 16);
        else        s5l.tstat |= (1u << (24u - 8u * (uint32_t)(ch - 4)));
    } else {
        t->cnt = (uint32_t)next;
    }
    return t->cnt;
}

static uint32_t timer_read(uint32_t off) {
    uint64_t now_us = cpu_guest_time_us();
    if (off == 0x80u || off == 0x84u) return s5l.ticnt[(off - 0x80u) / 4u];
    if (off == 0x118u) return s5l.tstat;
    int ch = (off < 0x80u) ? (int)(off / 0x20u) :
             (off >= 0xa0u && off < 0x118u) ? (4 + (int)((off - 0xa0u) / 0x20u)) : -1;
    if (ch < 0 || ch >= 8) return 0;
    uint32_t reg = (off < 0x80u) ? (off & 0x1fu) : ((off - 0xa0u) & 0x1fu);
    struct s5l_timer_ch *t = &s5l.tim[ch];
    switch (reg) {
    case 0x00: return t->con;
    case 0x04: return t->cmd;
    case 0x08: return t->data0;
    case 0x0c: return t->data1;
    case 0x10: return t->pre;
    case 0x14:
        cpu_clock_poll();
        now_us = cpu_guest_time_us();
        if (ch == 4 && !(t->cmd & 1u)) {
            /* Monotonic microsecond fallback if guest polls TECNT before starting Timer E. */
            return (uint32_t)now_us;
        }
        return timer_sync_ch(ch, now_us);
    default: return 0;
    }
}

static void timer_write(uint32_t off, uint32_t val) {
    uint64_t now_us = cpu_guest_time_us();
    if (off == 0x80u || off == 0x84u) { s5l.ticnt[(off - 0x80u) / 4u] = val; return; }
    if (off == 0x118u) {
        s5l.tstat &= ~val;
        timer_recompute_irq();
        return;
    }
    int ch = (off < 0x80u) ? (int)(off / 0x20u) :
             (off >= 0xa0u && off < 0x118u) ? (4 + (int)((off - 0xa0u) / 0x20u)) : -1;
    if (ch < 0 || ch >= 8) return;
    uint32_t reg = (off < 0x80u) ? (off & 0x1fu) : ((off - 0xa0u) & 0x1fu);
    struct s5l_timer_ch *t = &s5l.tim[ch];
    timer_sync_ch(ch, now_us);
    switch (reg) {
    case 0x00: {
        uint32_t st = t->con & 0x000f0000u;
        st &= ~(val & 0x000f0000u);
        t->con = (val & ~0x000f0000u) | st;
        break;
    }
    case 0x04:
        t->cmd = val;
        t->last_us = now_us;
        if (val & 2u) { t->cnt = 0; t->frac = 0; }
        break;
    case 0x08: t->data0 = val; break;
    case 0x0c: t->data1 = val; break;
    case 0x10: t->pre = val; break;
    case 0x14: t->cnt = val; t->last_us = now_us; break;
    default: break;
    }
    timer_recompute_irq();
}

/* ---------- LCD & DISP Composer -> frameout_send ---------- */

enum disp_blend_mode {
    DISP_BLEND_OPAQUE = 0,
    DISP_BLEND_PIXEL  = 1,
    DISP_BLEND_GLOBAL = 2,
    DISP_BLEND_BOTH   = 3,
};

/* Division-free source-over blend of native RGB565 channels (5/6/5) with
 * 8-bit alpha a (0..255) onto destination pixel dp. */
static inline uint16_t disp_blend_rgb565(uint16_t dp, uint32_t sr5, uint32_t sg6,
                                         uint32_t sb5, uint32_t a) {
    uint32_t a_eff = a + (a >> 7);       /* map 255 -> 256 for exact shift-by-8 */
    uint32_t ia = 256u - a_eff;
    uint32_t dr5 = (dp >> 11) & 0x1fu;
    uint32_t dg6 = (dp >> 5) & 0x3fu;
    uint32_t db5 = dp & 0x1fu;
    uint32_t r5 = (sr5 * a_eff + dr5 * ia + 128u) >> 8;
    uint32_t g6 = (sg6 * a_eff + dg6 * ia + 128u) >> 8;
    uint32_t b5 = (sb5 * a_eff + db5 * ia + 128u) >> 8;
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

/* Fill composed[] (PANEL_W * PANEL_H RGB565 pixels, even count) with the
 * 24-bit RGB background colour programmed in DISP+0x024. */
static void disp_fill_bg(uint16_t *composed, uint32_t bg24) {
    uint16_t bg565 = (uint16_t)((((bg24 >> 16) & 0xf8u) << 8) |
                                (((bg24 >> 8) & 0xfcu) << 3) |
                                ((bg24 & 0xf8u) >> 3));
    uint32_t bg32 = (uint32_t)bg565 | ((uint32_t)bg565 << 16);
    uint32_t *w = (uint32_t *)composed;
    size_t nwords = (size_t)PANEL_W * PANEL_H / 2u;
    for (size_t i = 0; i < nwords; i++)
        w[i] = bg32;
}

/* Composite one UI layer k (0..4, registers at 0x058 + k*0x18) into composed[]
 * using the parent stage's blend mode and global alpha. */
static void disp_composite_ui_layer(uint16_t *composed, int k,
                                    enum disp_blend_mode bmode, uint32_t galpha) {
    uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
    uint32_t stride = s5l.disp_reg[b + 0];
    uint32_t fmtw   = s5l.disp_reg[b + 1];
    uint32_t src_a  = s5l.disp_reg[b + 2];
    uint32_t sizew  = s5l.disp_reg[b + 3];
    uint32_t posw   = s5l.disp_reg[b + 5];
    int32_t  w      = (int16_t)(sizew >> 16);
    int32_t  h      = (int16_t)(sizew & 0xffffu);
    int32_t  x0     = (int16_t)(posw >> 16);
    int32_t  y0     = (int16_t)(posw & 0xffffu);
    uint32_t fmt    = (fmtw >> 8) & 0xffu;
    uint32_t bpp    = (fmt == 6u || fmt == 7u) ? 4u : 2u;

    if (!src_a || w <= 0 || h <= 0) return;
    if (!stride) stride = (uint32_t)w * bpp;

    int32_t rx0 = x0 < 0 ? 0 : x0;
    int32_t ry0 = y0 < 0 ? 0 : y0;
    int32_t rx1 = x0 + w;
    int32_t ry1 = y0 + h;
    if (rx1 > (int32_t)PANEL_W) rx1 = (int32_t)PANEL_W;
    if (ry1 > (int32_t)PANEL_H) ry1 = (int32_t)PANEL_H;
    if (rx0 >= rx1 || ry0 >= ry1) return;

    int32_t span = rx1 - rx0;
    for (int32_t y = ry0; y < ry1; y++) {
        uint32_t row_off = (uint32_t)(y - y0) * stride + (uint32_t)(rx0 - x0) * bpp;
        const uint8_t *row = s5l8702_ram_ptr(src_a + row_off, (uint32_t)span * bpp);
        if (!row) continue;
        uint16_t *dst = composed + (uint32_t)y * PANEL_W + (uint32_t)rx0;

        /* Fast opaque copy for RGB565 (formats 2/3 and default 16bpp). */
        if ((fmt != 4u && fmt != 5u && bpp == 2u) &&
            (bmode == DISP_BLEND_OPAQUE || bmode == DISP_BLEND_PIXEL)) {
            memcpy(dst, row, (size_t)span * 2u);
            continue;
        }
        for (int32_t i = 0; i < span; i++) {
            uint32_t sr5, sg6, sb5, pa = 255u;
            if (bpp == 2u) {
                uint16_t sp;
                memcpy(&sp, row + (uint32_t)i * 2u, 2u);
                if (fmt == 4u) {
                    /* ARGB1555: bit 15 alpha, 5/5/5 RGB expanded to 5/6/5. */
                    pa = (sp & 0x8000u) ? 255u : 0u;
                    sr5 = (sp >> 10) & 0x1fu;
                    uint32_t g5 = (sp >> 5) & 0x1fu;
                    sg6 = (g5 << 1) | (g5 >> 4);
                    sb5 = sp & 0x1fu;
                } else if (fmt == 5u) {
                    /* ARGB4444: 4-bit alpha (* 17 -> 0..255), 4/4/4 RGB expanded. */
                    pa = ((sp >> 12) & 0xfu) * 17u;
                    uint32_t r4 = (sp >> 8) & 0xfu;
                    uint32_t g4 = (sp >> 4) & 0xfu;
                    uint32_t b4 = sp & 0xfu;
                    sr5 = (r4 << 1) | (r4 >> 3);
                    sg6 = (g4 << 2) | (g4 >> 2);
                    sb5 = (b4 << 1) | (b4 >> 3);
                } else {
                    sr5 = (sp >> 11) & 0x1fu;
                    sg6 = (sp >> 5) & 0x3fu;
                    sb5 = sp & 0x1fu;
                }
            } else {
                uint32_t c;
                memcpy(&c, row + (uint32_t)i * 4u, 4u);
                /* Format 6 (XRGB8888) ignores the top byte and is always opaque;
                 * format 7 (ARGB8888) carries 8-bit per-pixel alpha in bits 31..24. */
                pa = (fmt == 7u) ? ((c >> 24) & 0xffu) : 255u;
                sr5 = (c >> 19) & 0x1fu;
                sg6 = (c >> 10) & 0x3fu;
                sb5 = (c >> 3) & 0x1fu;
            }
            uint32_t eff_a;
            if (bmode == DISP_BLEND_OPAQUE) eff_a = 255u;
            else if (bmode == DISP_BLEND_GLOBAL) eff_a = galpha;
            else if (bmode == DISP_BLEND_BOTH) eff_a = (pa * (galpha + (galpha >> 7))) >> 8;
            else eff_a = pa;

            if (eff_a == 0u) continue;
            if (eff_a >= 255u)
                dst[i] = (uint16_t)((sr5 << 11) | (sg6 << 5) | sb5);
            else
                dst[i] = disp_blend_rgb565(dst[i], sr5, sg6, sb5, eff_a);
        }
    }
}

/* Composite active S5L8702 DISP layers back-to-front over DISP+0x024 background
 * using DISP+0x0D4 3-stage Z-order and DISP+0x0D8..0x0E8 stage blend settings.
 * Leaves s5l.fb untouched when no DISP UI layer is active (direct LCD/DMAC0 path). */
static void disp_compose(void) {
    /* Hardware Z-order permutation table selected by DISP+0x0D4[2:0] (6 valid entries).
     * Each entry orders groups back-to-front: 0 = UI0 (0x058), 1 = UI1..4 (0x070..0x0B8),
     * 2 = video layer (0x038). */
    static const uint8_t stage_map[6][3] = {
        { 1, 2, 0 }, { 2, 1, 0 }, { 0, 2, 1 },
        { 2, 0, 1 }, { 0, 1, 2 }, { 1, 0, 2 },
    };
    uint32_t ctl = s5l.disp_reg[0x008 / 4];
    /* static: 150 KB does not fit the guest thread's stack, and frame_poll is the only caller */
    static uint16_t composed[PANEL_W * PANEL_H];
    int any_valid = 0;

    for (int k = 0; k < 5; k++) {
        uint32_t en_bit = 1u << (unsigned)(6 - k);
        if (!(ctl & en_bit)) continue;
        uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
        uint32_t src_a = s5l.disp_reg[b + 2];
        uint32_t sizew = s5l.disp_reg[b + 3];
        if (src_a && (int16_t)(sizew >> 16) > 0 && (int16_t)(sizew & 0xffffu) > 0) {
            any_valid = 1;
            break;
        }
    }
    if (!any_valid) return;

    /* Initialise canvas with the hardware RGB24 background (e.g. 0x00FFFFFF white)
     * rather than black, preventing dark backdrop flicker behind animating icons. */
    disp_fill_bg(composed, s5l.disp_reg[0x024 / 4]);

    uint32_t order_idx = s5l.disp_reg[0x0D4 / 4] & 7u;
    if (order_idx >= 6u) order_idx = 0u;

    for (int stage = 0; stage < 3; stage++) {
        uint8_t grp = stage_map[order_idx][stage];
        if (grp == 2u) continue;         /* video YUV layer reserved until plane offsets verified */

        uint32_t blend = s5l.disp_reg[(0x0D8u + (uint32_t)stage * 8u) / 4u];
        uint32_t src_f = (blend >> 28) & 0xfu;
        uint32_t dst_f = (blend >> 12) & 0xfu;
        uint32_t galpha = blend & 0xffu;

        /* (src=0, dst=1) hides the stage completely. */
        if (blend != 0u && src_f == 0u && dst_f == 1u) continue;

        enum disp_blend_mode bmode = DISP_BLEND_PIXEL;
        if (blend == 0u) bmode = DISP_BLEND_OPAQUE; /* unprogrammed reset default unless fmt has alpha */
        else if (src_f == 1u && dst_f == 0u) bmode = DISP_BLEND_OPAQUE;
        else if (src_f == 5u && dst_f == 4u) bmode = DISP_BLEND_PIXEL;
        else if (src_f == 9u && dst_f == 8u) {
            if (galpha == 0u) continue;
            bmode = (galpha >= 255u) ? DISP_BLEND_OPAQUE : DISP_BLEND_GLOBAL;
        } else if (src_f == 11u && dst_f == 10u) {
            if (galpha == 0u) continue;
            bmode = (galpha >= 255u) ? DISP_BLEND_PIXEL : DISP_BLEND_BOTH;
        }

        if (grp == 0u) {
            if (ctl & (1u << 6)) {
                enum disp_blend_mode lb = bmode;
                if (blend == 0u) {
                    uint32_t fmt = (s5l.disp_reg[0x058u / 4u + 1u] >> 8) & 0xffu;
                    lb = (fmt == 4u || fmt == 5u || fmt == 7u) ? DISP_BLEND_PIXEL : DISP_BLEND_OPAQUE;
                }
                disp_composite_ui_layer(composed, 0, lb, galpha);
            }
        } else {
            /* Group 1 layers k=4..1 back-to-front so lower layer indices draw on top. */
            for (int k = 4; k >= 1; k--) {
                if (!(ctl & (1u << (unsigned)(6 - k)))) continue;
                enum disp_blend_mode lb = bmode;
                if (blend == 0u) {
                    uint32_t fmt = (s5l.disp_reg[(0x058u + (uint32_t)k * 0x18u) / 4u + 1u] >> 8) & 0xffu;
                    lb = (fmt == 4u || fmt == 5u || fmt == 7u) ? DISP_BLEND_PIXEL : DISP_BLEND_OPAQUE;
                }
                disp_composite_ui_layer(composed, k, lb, galpha);
            }
        }
    }

    if (memcmp(s5l.fb, composed, sizeof composed) != 0) {
        memcpy(s5l.fb, composed, sizeof composed);
        s5l.fb_dirty = 1;
    }
}

static void lcd_push_pixel16(uint16_t px) {
    if (!s5l.lcd_ramwr) return;
    if (s5l.lcd_cx < PANEL_W && s5l.lcd_cy < PANEL_H)
        s5l.fb[s5l.lcd_cy * PANEL_W + s5l.lcd_cx] = px;
    if (s5l.lcd_cx >= s5l.lcd_x1) {
        s5l.lcd_cx = s5l.lcd_x0;
        s5l.lcd_cy = (s5l.lcd_cy >= s5l.lcd_y1) ? s5l.lcd_y0 : (s5l.lcd_cy + 1u);
    } else {
        s5l.lcd_cx++;
    }
    s5l.fb_dirty = 1;
}

static void lcd_wdata_word(uint32_t val, int size) {
    if (!s5l.lcd_ramwr) {
        if (s5l.lcd_cmd == 0x2au || s5l.lcd_cmd == 0x2bu) {
            /* One parameter per write when the value is a single byte: Rockbox
             * 6G stores each window byte as a 32-bit write (0, 0, 1, 0x3f for
             * 0..319) and pairing two of those into a packed word made the
             * window x=0..0 y=0..0, so every frame presented black. */
            if (size == 4 && val > 0xffu) {
                /* Packed 4 bytes (big-endian hi/lo start, hi/lo end) */
                uint32_t a = ((val & 0xffu) << 8) | ((val >> 8) & 0xffu);
                uint32_t b = (((val >> 16) & 0xffu) << 8) | ((val >> 24) & 0xffu);
                if (s5l.lcd_cmd == 0x2au) {
                    s5l.lcd_x0 = a < PANEL_W ? a : 0;
                    s5l.lcd_x1 = b < PANEL_W ? b : PANEL_W - 1;
                    s5l.lcd_cx = s5l.lcd_x0;
                } else {
                    s5l.lcd_y0 = a < PANEL_H ? a : 0;
                    s5l.lcd_y1 = b < PANEL_H ? b : PANEL_H - 1;
                    s5l.lcd_cy = s5l.lcd_y0;
                }
            } else if (s5l.lcd_par_n < sizeof s5l.lcd_par) {
                s5l.lcd_par[s5l.lcd_par_n++] = (uint8_t)val;
                if (s5l.lcd_par_n == 4) {
                    uint32_t a = ((uint32_t)s5l.lcd_par[0] << 8) | s5l.lcd_par[1];
                    uint32_t b = ((uint32_t)s5l.lcd_par[2] << 8) | s5l.lcd_par[3];
                    if (s5l.lcd_cmd == 0x2au) {
                        s5l.lcd_x0 = a < PANEL_W ? a : 0;
                        s5l.lcd_x1 = b < PANEL_W ? b : PANEL_W - 1;
                        s5l.lcd_cx = s5l.lcd_x0;
                    } else {
                        s5l.lcd_y0 = a < PANEL_H ? a : 0;
                        s5l.lcd_y1 = b < PANEL_H ? b : PANEL_H - 1;
                        s5l.lcd_cy = s5l.lcd_y0;
                    }
                }
            }
        } else if (s5l.lcd_cmd == 0x210u) {
            s5l.lcd_x0 = val < PANEL_W ? val : 0; s5l.lcd_cx = s5l.lcd_x0;
        } else if (s5l.lcd_cmd == 0x211u) {
            s5l.lcd_x1 = val < PANEL_W ? val : PANEL_W - 1;
        } else if (s5l.lcd_cmd == 0x212u) {
            s5l.lcd_y0 = val < PANEL_H ? val : 0; s5l.lcd_cy = s5l.lcd_y0;
        } else if (s5l.lcd_cmd == 0x213u) {
            s5l.lcd_y1 = val < PANEL_H ? val : PANEL_H - 1;
        } else if (s5l.lcd_cmd == 0x200u) {
            s5l.lcd_cx = val < PANEL_W ? val : 0;
        } else if (s5l.lcd_cmd == 0x201u) {
            s5l.lcd_cy = val < PANEL_H ? val : 0;
        }
        return;
    }

    /* LCDCON (0x38300000) bit 20 selects single 16-bit pixel mode per 32-bit
     * WDATA store (clear = packed 2x16-bit pixels per word, set = 1 pixel in
     * the low halfword per word). */
    if (size == 4 && !(s5l.lcd_reg[0] & 0x00100000u)) {
        lcd_push_pixel16((uint16_t)val);
        lcd_push_pixel16((uint16_t)(val >> 16));
    } else {
        lcd_push_pixel16((uint16_t)val);
    }
}

static void lcd_write(uint32_t off, uint32_t val, int size) {
    if (off < sizeof s5l.lcd_reg) s5l.lcd_reg[off / 4u] = val;
    if (off == 0x04u) {
        s5l.lcd_cmd = val & 0xffffu;
        s5l.lcd_par_n = 0;
        s5l.lcd_ramwr = (s5l.lcd_cmd == 0x2cu || s5l.lcd_cmd == 0x202u);
        if (s5l.lcd_cmd == 0x2cu) {
            if (s5l.lcd_x1 < s5l.lcd_x0 || s5l.lcd_x1 >= PANEL_W) s5l.lcd_x1 = PANEL_W - 1;
            if (s5l.lcd_y1 < s5l.lcd_y0 || s5l.lcd_y1 >= PANEL_H) s5l.lcd_y1 = PANEL_H - 1;
            s5l.lcd_cx = s5l.lcd_x0;
            s5l.lcd_cy = s5l.lcd_y0;
        }
    } else if (off >= 0x40u && off <= 0x5cu) {
        lcd_wdata_word(val, size);
    } else if (off == 0x70u && (val & 1u)) {
        s5l.lcd_frgo_count++;
        disp_compose();
        s5l.lcd_reg[0x8cu / 4u] = 0u;
    }
}

/* --- a computer on the cable (VPOD_USB_HOST=1) ---
 *
 * Why this exists: the guest configures its device controller and then waits to
 * be addressed, and a host harness has no computer to address it, so the
 * recorded "0 of 11 host requests" was a measurement of our own absence rather
 * than of the guest. This drives the host side of the same core the guest's
 * stack expects - SETUP tokens in through dwc2_host_send_setup(), the guest's
 * own queued IN data out through dwc2_host_in_take() - one step per poll so the
 * guest's handler and its interrupt run between steps. Nothing is forced: every
 * byte reported below came from the guest's own endpoint FIFO.
 */
static struct {
    int      on, step, configured;
    uint8_t  buf[512];          /* the guest's data stage of the current request */
    uint32_t got;               /* bytes it returned */
    uint16_t total;             /* configuration descriptor wTotalLength */
    uint16_t block;             /* READ CAPACITY block size, from the guest */
    uint32_t tag;
    unsigned requests;          /* requests this host issued, one per step */
    unsigned answered;          /* requests that returned bytes or status */
    unsigned retries;           /* SETUP tokens re-issued after a timeout */
    unsigned wait;              /* polls spent waiting for the last one */
    unsigned reenum;            /* times the guest left the bus and came back */
    uint8_t  last[8];           /* the SETUP of the request in flight */
} hst;

/* READ CAPACITY(10), the first command block a host sends: lun 0, 8 bytes. */
static const uint8_t hst_cap[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

/* Log one SETUP the way a bus monitor shows it: direction, request, value,
 * index and length, so the sequence can be read without the code. */
static void hst_send(uint8_t type, uint8_t req, uint16_t val, uint16_t idx, uint16_t len)
{
    uint8_t s[8] = { type, req, (uint8_t)val, (uint8_t)(val >> 8),
                     (uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)len, (uint8_t)(len >> 8) };
    fprintf(stderr, "usb host: SETUP %02x %02x %04x %04x %04x\n", type, req, val, idx, len);
    memcpy(hst.last, s, sizeof s);
    hst.wait = 0;
    dwc2_host_send_setup(s);
    hst.requests++;
}

/* A bulk-only CBW. `len` is the transfer length and `dir_in` its direction. */
static void hst_cbw(const uint8_t cdb[10], uint32_t len, int dir_in)
{
    uint8_t cbw[31];
    memset(cbw, 0, sizeof cbw);
    memcpy(cbw, "USBC", 4);
    hst.tag++;
    memcpy(cbw + 4, &hst.tag, 4);
    cbw[8] = (uint8_t)len; cbw[9] = (uint8_t)(len >> 8);
    cbw[10] = (uint8_t)(len >> 16); cbw[11] = (uint8_t)(len >> 24);
    cbw[12] = dir_in ? 0x80 : 0x00;
    cbw[14] = 10;
    memcpy(cbw + 15, cdb, 10);
    dwc2_host_send_out(0x02, cbw, sizeof cbw);
}

/* 1 when the guest has queued data for this endpoint. A control transfer that
 * is still waiting is re-issued: a device NAKs a SETUP it is not ready for yet,
 * and a real host retries the token on its timeout instead of waiting for ever.
 * A bulk wait is not retried, because re-issuing a command block would re-run
 * the command; those steps report what they are waiting for instead. */
static int hst_wait_in(uint8_t ep)
{
    if (dwc2_host_in_pending(ep))
        return 1;
    if (ep == 0x80u && ++hst.wait >= 40u) {
        hst.wait = 0;
        if (hst.retries < 8u) {
            hst.retries++;
            dwc2_host_send_setup(hst.last);
        } else {
            /* A host does not wait for ever either: after its retries a real
             * one reports the transfer failed. Saying so here is the difference
             * between "the device refused" and a silent zero, and a stall the
             * guest put on the endpoint is a refusal it made on purpose. */
            fprintf(stderr, "usb host: %s after %u retries, "
                    "session summary: %u requests issued, %u answered, "
                    "%u setups delivered\n",
                    dwc2_host_stalled(0) ? "the device stalled the request"
                                         : "no data stage",
                    hst.retries, hst.requests, hst.answered,
                    dwc2_setups_delivered());
            hst.step = 99;
        }
    }
    return 0;
}

/* Run one step of the host's side of the cable. Called from the frame poll, so
 * it never blocks: each call issues at most one token and takes whatever the
 * guest had queued. */
static void usb_host_poll(void)
{
    /* Read the setting on the first poll: the peripheral reset runs before this
     * function exists in the file, and one read is all it needs. */
    static int inited;
    if (!inited) {
        inited = 1;
        hst.on = read_env_u32("VPOD_USB_HOST", 0u) != 0u;
    }
    if (!hst.on)
        return;
    /* The controller's interrupt line is the AND of its status and its mask -
     * the same view a read of GINTSTS returns - so the line is driven from
     * that one function and follows the guest's own acknowledgement down. The
     * firmware's mask 0xA01C1806 enables OEPINT (0x80000) and USBRST (0x1000);
     * a core whose line is never asserted leaves it polling for an interrupt
     * its mask says it will get. Level, not latched: a latched line stays up
     * after the guest clears the endpoint and the handler re-enters for ever. */
    vic_raise(0, (int)IRQ_USB_OTG, dwc2_irq_pending() != 0);
    switch (hst.step) {
    case 0:
        if (!dwc2_device_attached())
            return;
        /* A computer does not address a device it has not reset: the port is
         * powered, the bus is reset, and only then is the first request issued.
         * The guest's stack needs the reset event to finish its own init, and a
         * SETUP that arrives before it makes the stack tear the controller down
         * (DCTL 0x804 = 2, GINTMSK 0x018 = 0) instead of answering it. */
        dwc2_host_connect(1);
        dwc2_host_bus_reset();
        hst.got = 0;                             /* polls spent after the reset */
        hst.step = 10;
        return;
    case 10:
        /* Let the guest run its reset path before the first SETUP: a host that
         * requests a descriptor on the same token as the reset gets an answer
         * from whatever state the device happened to be in. */
        if (hst.got++ < 8u)
            return;
        fprintf(stderr, "usb host: device attached at address %d, bus reset done\n",
                dwc2_device_address());
        hst_send(0x80, 6, 0x0100, 0, 64);        /* GET_DESCRIPTOR(device) */
        hst.step = 1;
        return;
    case 1:
        /* The guest's stack takes the controller down after the reset it
         * answered (DCTL 0x804 = 2, GINTMSK 0x018 = 0) and its own init then
         * re-enables the port. A host on a real cable sees exactly that: the
         * device leaves the bus, reappears, and the host resets it again before
         * the first request. Sitting in the wait instead made the harness
         * report "0 answered" while the device was simply re-initialising.
         * shortcut: eight re-enumerations, then stop and say so; raise it only
         * with a trace that shows the guest cycling more than that. */
        if (dwc2_device_off_bus()) {
            if (++hst.reenum > 8u) {
                fprintf(stderr, "usb host: guest left the bus %u times, giving up "
                        "with %u of %u requests answered\n",
                        hst.reenum - 1u, hst.answered, hst.requests);
                hst.step = 99;
                return;
            }
            fprintf(stderr, "usb host: guest dropped off the bus (DCTL 0x804 = 2), "
                    "re-enumerating, pass %u\n", hst.reenum);
            hst.step = 0;
            return;
        }
        if (!hst_wait_in(0x80)) {
            /* Say what the endpoint looks like while the guest has not yet
             * queued the data stage: a silent wait cannot tell "the guest never
             * armed EP0" from "it armed it and the core owes us the copy". */
            static unsigned wait_polls;
            if (++wait_polls == 400u || wait_polls % 4000u == 0u)
                fprintf(stderr, "usb host: waiting for EP0 data after %u polls, "
                        "pending %u, ready %d, setups delivered %u acked %u\n",
                        wait_polls, dwc2_host_in_pending(0x80), dwc2_host_in_ready(0x80),
                        dwc2_setups_delivered(), dwc2_setups_acked());
            return;
        }
        hst.got = 0;
        dwc2_host_in_take(0x80, hst.buf, sizeof hst.buf, &hst.got);
        hst.answered++;
        fprintf(stderr, "usb host: device descriptor %u bytes: %02x %02x bcdUSB %02x%02x "
                "class %02x vid %02x%02x pid %02x%02x ep0 %u\n",
                hst.got, hst.buf[0], hst.buf[1], hst.buf[3], hst.buf[2], hst.buf[4],
                hst.buf[9], hst.buf[8], hst.buf[11], hst.buf[10], hst.buf[7]);
        dwc2_host_send_status();
        hst_send(0x00, 5, 1, 0, 0);              /* SET_ADDRESS(1) */
        hst.step = 2;
        return;
    case 2:
        hst_send(0x80, 6, 0x0200, 0, 9);         /* GET_DESCRIPTOR(config, 9) */
        hst.step = 3;
        return;
    case 3:
        if (!hst_wait_in(0x80))
            return;
        hst.got = 0;
        dwc2_host_in_take(0x80, hst.buf, sizeof hst.buf, &hst.got);
        hst.answered++;
        hst.total = (uint16_t)(hst.buf[2] | (hst.buf[3] << 8));
        fprintf(stderr, "usb host: configuration header %u bytes, wTotalLength %u, "
                "%u interface(s)\n", hst.got, hst.total, hst.buf[4]);
        dwc2_host_send_status();
        hst_send(0x80, 6, 0x0200, 0, hst.total); /* GET_DESCRIPTOR(config, full) */
        hst.step = 4;
        return;
    case 4: {
        uint32_t i;
        if (!hst_wait_in(0x80))
            return;
        hst.got = 0;
        dwc2_host_in_take(0x80, hst.buf, sizeof hst.buf, &hst.got);
        hst.answered++;
        fprintf(stderr, "usb host: configuration %u bytes:", hst.got);
        for (i = 0; i + 1 < hst.got && i < 64; i += hst.buf[i] ? hst.buf[i] : (uint32_t)hst.got)
            fprintf(stderr, " [%02x len %u]", hst.buf[i], hst.buf[i + 1]);
        fprintf(stderr, "\n");
        dwc2_host_send_status();
        hst_send(0x00, 9, 1, 0, 0);              /* SET_CONFIGURATION(1) */
        hst.step = 5;
        return;
    }
    case 5:
        /* SET_CONFIGURATION ends with a zero-length IN on endpoint 0, and the
         * guest arms its bulk endpoints from its own task right after it. The
         * status stage is retired inside the core, so the host sends the first
         * command block once the guest has had its turn; a NAK here is answered
         * by re-sending the token, which is what a NAK means. */
        if (hst.got++ < 16u)
            return;
        hst_cbw(hst_cap, 8, 1);
        hst.step = 6;
        return;
    case 6: {
        static unsigned polls;

        if (!dwc2_host_in_pending(0x81)) {
            if (++polls > 24u && polls < 24u * 13u) {
                hst_cbw(hst_cap, 8, 1);
                fprintf(stderr, "usb host: READ CAPACITY block re-sent "
                                "(the endpoint NAKed it, %u)\n", polls / 24u);
            }
            return;
        }
        polls = 0;
    }
        hst.got = 0;
        dwc2_host_in_take(0x81, hst.buf, sizeof hst.buf, &hst.got);
        if (hst.got >= 8) {
            hst.block = (uint16_t)(((hst.buf[4] << 24) | (hst.buf[5] << 16) |
                                    (hst.buf[6] << 8) | hst.buf[7]) & 0xffffu);
            fprintf(stderr, "usb host: READ CAPACITY block length %u, last LBA %02x%02x%02x%02x\n",
                    hst.block, hst.buf[0], hst.buf[1], hst.buf[2], hst.buf[3]);
        }
        hst.step = 7;   /* its CSW follows on the same endpoint */
        return;
    case 7:
        if (!dwc2_host_in_pending(0x81))
            return;
        hst.got = 0;
        dwc2_host_in_take(0x81, hst.buf, sizeof hst.buf, &hst.got);
        fprintf(stderr, "usb host: CSW %u bytes\n", hst.got);
        {
            uint8_t rd[10];
            memset(rd, 0, sizeof rd);
            rd[0] = 0x28;                            /* READ(10) */
            rd[7] = 0; rd[8] = 1;                    /* one block, LBA 0 */
            hst_cbw(rd, hst.block ? hst.block : 512u, 1);
        }
        hst.step = 8;
        return;
    case 8:
        if (!dwc2_host_in_pending(0x81))
            return;
        hst.got = 0;
        dwc2_host_in_take(0x81, hst.buf, sizeof hst.buf, &hst.got);
        if (!hst.got)
            return;
        fprintf(stderr, "usb host: READ(10) block 0, %u bytes, first 16: "
                "%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                hst.got, hst.buf[0], hst.buf[1], hst.buf[2], hst.buf[3], hst.buf[4],
                hst.buf[5], hst.buf[6], hst.buf[7], hst.buf[8], hst.buf[9], hst.buf[10],
                hst.buf[11], hst.buf[12], hst.buf[13], hst.buf[14], hst.buf[15]);
        hst.step = 9;
        return;
    case 9:
        /* Take the command status block the guest queued behind the data, then
         * say what the session did. A host that stops here without a line
         * leaves the next reader unable to tell a refusal from a silence. */
        if (dwc2_host_in_pending(0x81)) {
            hst.got = 0;
            dwc2_host_in_take(0x81, hst.buf, sizeof hst.buf, &hst.got);
        }
        fprintf(stderr, "usb host: session summary: %u requests issued, %u answered, "
                "%u retried\n", hst.requests, hst.answered, hst.retries);
        hst.step = 99;
        return;
    default:
        return;
    }
}

void s5l8702_frame_poll(uint64_t now_us) {
    /* A guest that writes pixels yet never presents is either not polled, or
     * polled with a clock that does not move; the trace names which. */
    static int polls;
    if (s5l.trace && polls < 12) {
        polls++;
        fprintf(stderr, "frame_poll: now=%llu last=%llu dirty=%d presents=%llu\n",
                (unsigned long long)now_us, (unsigned long long)s5l.last_present_us,
                s5l.fb_dirty, (unsigned long long)s5l.presents);
    }
    if (now_us - s5l.last_present_us >= 16000ull) {
        disp_compose();
        if (s5l.fb_dirty) {
            s5l.fb_dirty = 0;
            s5l.last_present_us = now_us;
            frameout_send((const uint8_t *)s5l.fb, PANEL_W, PANEL_H, PANEL_W * 2u, 2u);
            s5l.presents++;
            g_frame_presented = 1;
            mach_key_log_present();
        }
    }
    frameout_poll();
    usb_host_poll();
}

uint64_t s5l8702_presents(void) {
    return s5l.presents;
}

/* ---------- PL080 DMAC + I2S0 Audio ---------- */

static void dmac_drain_channel(int which, int ch, uint64_t now_us) {
    struct pl080_ch *c = &s5l.dmac[which][ch];
    int safety = 256;

    while ((c->cfg & 1u) && safety-- > 0) {
        uint32_t count = c->ctl & 0xfffu;
        if (!count) count = 1u;
        uint32_t swidth = 1u << ((c->ctl >> 18) & 3u);
        if (swidth > 4u) swidth = 4u;
        uint32_t bytes = count * swidth;
        int sinc = !!(c->ctl & (1u << 26));
        int dinc = !!(c->ctl & (1u << 27));

        /* Audio TX FIFO (I2S0 +0x10 or +0x08/FIFO) runs at real 44.1 kHz playback cadence. */
        if (c->dst >= I2S0_BASE && c->dst < I2S0_BASE + I2S0_SIZE) {
            const uint8_t *src = s5l8702_ram_ptr(c->src, bytes);
            uint8_t tmp[16384];
            if (!src && bytes <= sizeof tmp) {
                for (uint32_t i = 0; i < count; i++) {
                    uint32_t w = 0;
                    s5l8702_mem_read(c->src + (sinc ? i * swidth : 0u), (int)swidth, &w);
                    memcpy(tmp + i * swidth, &w, swidth);
                }
                src = tmp;
            }
            if (src) i2s_out(src, bytes);
            if (sinc) c->src += bytes;
            uint32_t rate = s5l.i2s_bytes_per_sec ? s5l.i2s_bytes_per_sec : I2S_BYTES_PER_SEC;
            uint64_t dur_us = (uint64_t)bytes * 1000000ull / rate;
            if (dur_us < 200u) dur_us = 200u;
            s5l.audio_dma_due_us[which][ch] = now_us + dur_us;
            s5l.audio_dma_armed[which][ch] = 1;
            s5l.audio_active_until_us = now_us + dur_us + 200000ull;
            return;
        }

        /* LCD GRAM WDATA burst (0x38300040): push directly to 320x240 framebuffer. */
        if (c->dst >= LCD_BASE + 0x40u && c->dst <= LCD_BASE + 0x5cu) {
            const uint8_t *src = s5l8702_ram_ptr(c->src, bytes);
            /* A picture the guest never sees is either a burst this branch
             * never ran or a source it could not read; the trace tells them
             * apart when a guest drives the panel over DMA. */
            if (s5l.trace)
                fprintf(stderr, "dmac%d ch%d: LCD burst %u px from 0x%08x%s ramwr=%d dirty=%d presents=%llu\n",
                        which, ch, (unsigned)(bytes / 2u), c->src,
                        src ? "" : " (source unmapped)", s5l.lcd_ramwr, s5l.fb_dirty,
                        (unsigned long long)s5l.presents);
            if (src) {
                uint32_t px_n = bytes / 2u;
                for (uint32_t i = 0; i < px_n; i++) {
                    uint16_t px;
                    memcpy(&px, src + i * 2u, 2);
                    lcd_push_pixel16(px);
                }
            }
            if (sinc) c->src += bytes;
        } else {
            for (uint32_t i = 0; i < count; i++) {
                uint32_t v = 0;
                uint32_t sa = c->src + (sinc ? i * swidth : 0u);
                uint32_t da = c->dst + (dinc ? i * swidth : 0u);
                s5l8702_mem_read(sa, (int)swidth, &v);
                s5l8702_mem_write(da, (int)swidth, v);
            }
            if (sinc) c->src += bytes;
            if (dinc) c->dst += bytes;
        }

        if (c->ctl & (1u << 31)) {
            s5l.dmac_int_tc[which] |= (1u << (unsigned)ch);
            vic_raise(0, which ? IRQ_DMAC1 : IRQ_DMAC0, 1);
        }

        if (c->lli) {
            uint32_t lli_addr = c->lli & ~3u;
            s5l8702_mem_read(lli_addr + 0x0u, 4, &c->src);
            s5l8702_mem_read(lli_addr + 0x4u, 4, &c->dst);
            s5l8702_mem_read(lli_addr + 0x8u, 4, &c->lli);
            s5l8702_mem_read(lli_addr + 0xcu, 4, &c->ctl);
        } else {
            c->cfg &= ~1u;
            break;
        }
    }
}

static uint32_t dmac_read(int w, uint32_t off) {
    if (off == 0x00u || off == 0x04u || off == 0x14u) return s5l.dmac_int_tc[w];
    if (off == 0x30u) return s5l.dmac_cfg[w];
    if (off == 0x1cu) {
        uint32_t en = 0;
        for (int i = 0; i < 8; i++)
            if (s5l.dmac[w][i].cfg & 1u) en |= (1u << (unsigned)i);
        return en;
    }
    if (off >= 0x100u && off < 0x200u) {
        int ch = (int)((off - 0x100u) / 0x20u);
        switch (off & 0x1fu) {
        case 0x00: return s5l.dmac[w][ch].src;
        case 0x04: return s5l.dmac[w][ch].dst;
        case 0x08: return s5l.dmac[w][ch].lli;
        case 0x0c: return s5l.dmac[w][ch].ctl;
        case 0x10: return s5l.dmac[w][ch].cfg;
        }
    }
    return 0;
}

static void dmac_write(int w, uint32_t off, uint32_t val) {
    if (off == 0x08u || off == 0x0cu) {
        s5l.dmac_int_tc[w] &= ~val;
        if (!s5l.dmac_int_tc[w]) vic_raise(0, w ? IRQ_DMAC1 : IRQ_DMAC0, 0);
        return;
    }
    if (off == 0x30u) { s5l.dmac_cfg[w] = val; return; }
    if (off >= 0x100u && off < 0x200u) {
        int ch = (int)((off - 0x100u) / 0x20u);
        struct pl080_ch *c = &s5l.dmac[w][ch];
        switch (off & 0x1fu) {
        case 0x00: c->src = val; break;
        case 0x04: c->dst = val; break;
        case 0x08: c->lli = val; break;
        case 0x0c: c->ctl = val; break;
        case 0x10:
            c->cfg = val;
            if ((val & 1u) && !(val & (1u << 18))) {
                s5l.audio_dma_armed[w][ch] = 0;
                dmac_drain_channel(w, ch, cpu_guest_time_us());
            } else if (!(val & 1u)) {
                s5l.audio_dma_armed[w][ch] = 0;
            }
            break;
        }
    }
}

/* ---------- ClickWheel (0x3C200000, IRQ 23) ---------- */

static int wheel_trace_on(void);          /* WHEEL_TRACE=1 diagnostics */
static uint64_t wheel_host_us(void);      /* monotonic host microseconds */

#define MIN_WHEEL_PRESS_US 60000ull

/* Packet word the guest's parse reads (guest 0x0805f684, 0x0805f6b4..0x0805f6e0):
 * bits 8-12 are the five-button mask, (pkt << 19) >> 27, stored at state+0x20
 * and compared against the previous mask to post button events (0x0807443c);
 * bits 16-25 are the ring position, ((pkt >> 16) & 0x3ff) | 0x40000000, stored
 * at state+0x24 while the wheel is touched, so a packet without the position
 * reads as "the ring did not move" whatever the buttons say. Its 0x023A answer
 * keeps the buttons in bits 16-20 instead, which is a different opcode. */
static uint32_t wheel_pkt_val(void) {
    uint32_t touch = s5l.wheel_touching ? 0x40000000u : 0u;
    uint32_t btn5 = (s5l.wheel_btns >> 8) & 0x1fu;
    /* The position field is the ring's scan count. The guest keeps
     * ((pkt >> 16) & 0x3ff) | 0x40000000 at wheel state +0x24 while touched
     * (0x0805f6cc..0x0805f6e0), reduces it to a phase with (119 - pos) * 8 mod 3
     * (0x080a7bec) and feeds that to its scroll state machine (0x080a7c14), so a
     * packet that leaves these bits zero reads as "the ring did not move". */
    uint32_t pos10 = s5l.wheel_scan & 0x3ffu;
    return (pos10 << 16) | (btn5 << 8) | touch | 0x8000001au;
}

static void wheel_update_irq(void) {
    int non_empty = (s5l.wheel_fhead != s5l.wheel_ftail);
    if (non_empty) {
        s5l.wheel_reg[0x0c / 4] |= 1u;
        s5l.wheel_reg[0x14 / 4] |= 1u;
        s5l.wheel_reg[0x18 / 4] = s5l.wheel_fifo[s5l.wheel_fhead];
    } else {
        s5l.wheel_reg[0x0c / 4] &= ~1u;
        s5l.wheel_reg[0x14 / 4] &= ~1u;
    }
    uint32_t active = s5l.wheel_reg[0x14 / 4] & s5l.wheel_reg[0x10 / 4] & 7u;
    if (wheel_trace_on()) {
        static uint32_t last;
        if (active != last) {
            fprintf(stderr, "wheel: irq=%u enable=%08x status=%08x t=%llu\n",
                    active ? 1u : 0u, s5l.wheel_reg[0x10 / 4],
                    s5l.wheel_reg[0x14 / 4], (unsigned long long)wheel_host_us());
            last = active;
        }
    }
    vic_raise(0, IRQ_WHEEL, active != 0u);
    if (wheel_trace_on()) {
        /* What the guest programmed in the VIC for line 23 decides delivery:
         * enabled for IRQ, enabled for FIQ, or masked. Printed so a packet that
         * waits while the CPU never takes the line is attributed, not guessed. */
        static unsigned prints;
        if (prints < 40) {
            prints++;
            fprintf(stderr, "wheel: vic23 raw=%u en=%u fiq=%u wfi=%d t=%llu\n",
                    (s5l.vic_raw[0] >> IRQ_WHEEL) & 1u,
                    (s5l.vic[0].intenable >> IRQ_WHEEL) & 1u,
                    (s5l.vic[0].intselect >> IRQ_WHEEL) & 1u,
                    s5l.wfi_sleeping, (unsigned long long)wheel_host_us());
        }
    }
}

/* WHEEL_TRACE=1 prints one line per key, emitted packet and packet the guest
 * pops, so a lost press can be placed on the model or on the guest. Off by
 * default and silent unless set. */
static int wheel_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("WHEEL_TRACE") != NULL;
    return on;
}

static uint64_t wheel_host_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

/* True while the 16-word FIFO has a free slot. A gesture step is emitted only
 * when it can be queued: overwriting an unread packet is what lost presses.
 * Requiring the FIFO to be empty instead was measured to starve the wheel while
 * the guest was busy (pos stuck at 0, presses piling up in the queue), so the
 * gate is "room", not "empty". */
/* Unread packets in the ring: a press may not start while any are left. */
static int wheel_unread(void) {
    return (int)((s5l.wheel_ftail + 16u - s5l.wheel_fhead) % 16u);
}

static int wheel_empty(void) {
    return s5l.wheel_fhead == s5l.wheel_ftail;
}

static void wheel_emit(uint32_t packet) {
    unsigned next = (s5l.wheel_ftail + 1u) % 16u;
    if (wheel_trace_on())
        fprintf(stderr, "wheel: emit %08x pos=%d touch=%d queue=%d\n",
                packet, s5l.wheel_pos, s5l.wheel_touching, s5l.wheel_queue);
    s5l.wheel_pkt = packet;
    if (next == s5l.wheel_fhead) {
        /* Overwrite oldest packet on full 16-word FIFO instead of stalling input. */
        s5l.wheel_fhead = (s5l.wheel_fhead + 1u) % 16u;
    }
    s5l.wheel_fifo[s5l.wheel_ftail] = packet;
    s5l.wheel_ftail = next;
    s5l.wheel_reg[0x1c / 4] = packet;
    wheel_update_irq();
}

static uint32_t wheel_pop(void) {
    uint32_t pkt = s5l.wheel_pkt;
    int had = (s5l.wheel_fhead != s5l.wheel_ftail);
    if (had) {
        pkt = s5l.wheel_fifo[s5l.wheel_fhead];
        s5l.wheel_fhead = (s5l.wheel_fhead + 1u) % 16u;
    }
    if (wheel_trace_on())
        fprintf(stderr, "wheel: read %s %08x pos=%d t=%llu\n",
                had ? "data" : "empty", pkt, s5l.wheel_pos,
                (unsigned long long)wheel_host_us());
    wheel_update_irq();
    return pkt;
}

static uint32_t wheel_hold_bit(char ch, int *is_release) {
    *is_release = 0;
    switch (ch) {
    case 'C': return 1u << 8;
    case 'c': *is_release = 1; return 1u << 8;
    case 'F': return 1u << 9;
    case 'f': *is_release = 1; return 1u << 9;
    case 'B': return 1u << 10;
    case 'b': *is_release = 1; return 1u << 10;
    case 'P': return 1u << 11;
    case 'p': *is_release = 1; return 1u << 11;
    case 'M': return 1u << 12;
    case 'm': *is_release = 1; return 1u << 12;
    default:  return 0;
    }
}

static uint32_t wheel_click_bit(char ch) {
    switch (ch) {
    case '\n': case '\r': case ' ': return 1u << 8;  /* Select */
    case 'd':                       return 1u << 9;  /* Right */
    case 'a':                       return 1u << 10; /* Left */
    case 's':                       return 1u << 11; /* Play */
    case 'w':                       return 1u << 12; /* Menu */
    default:                        return 0;
    }
}

static void wheel_sync_buttons(void) {
    uint32_t merged = s5l.wheel_held | s5l.wheel_clicks;
    if (merged == s5l.wheel_btns) return;
    if (s5l.wheel_touching) return;   /* deferred to the lift; keeps the detent clean */
    s5l.wheel_btns = merged;
    wheel_emit(wheel_pkt_val());
}

static void wheel_try_release(uint64_t now) {
    if (!s5l.wheel_release_wait || now < s5l.wheel_release_at) return;
    s5l.wheel_held &= ~s5l.wheel_release_wait;
    s5l.wheel_release_wait = 0;
    wheel_sync_buttons();
}

/* Parse the front end's 5-byte battery frame ("%NNNu"/"%NNNc"/"%NNNf"). */
static int wheel_input_msg(char c) {
    if (!s5l.msg_n) {
        if (c != '%') return 0;
        s5l.msg[s5l.msg_n++] = c;
        return 1;
    }
    if (!c) return 1;
    s5l.msg[s5l.msg_n++] = c;
    if (s5l.msg_n < 5u) return 1;
    s5l.msg_n = 0;
    if (s5l.msg[1] >= '0' && s5l.msg[1] <= '9' &&
        s5l.msg[2] >= '0' && s5l.msg[2] <= '9' &&
        s5l.msg[3] >= '0' && s5l.msg[3] <= '9' &&
        (s5l.msg[4] == 'u' || s5l.msg[4] == 'c' || s5l.msg[4] == 'f')) {
        s5l.batt_pct = (s5l.msg[1] - '0') * 100 + (s5l.msg[2] - '0') * 10 + (s5l.msg[3] - '0');
        s5l.batt_state = s5l.msg[4];
        pmu_update_battery();
    }
    return 1;
}

/* Begin one discrete wheel gesture: emit stationary touch anchor first and
 * schedule the first position delta after one step interval so guests anchor
 * their initial ring angle before computing movement. */
static void wheel_start_gesture(int dir, uint64_t now) {
    /* A press owns the stream: drop whatever the guest has not read yet, so no
     * stale packet from boot or an earlier gesture lands inside this detent.
     * Pending button clicks survive in wheel_clicks and ride the anchor.
     * shortcut: a click already built into a dropped packet is lost, upgrade to
     * a click counter the guest acks when a guest is shown to need it. */
    if (!wheel_empty() && wheel_trace_on())
        fprintf(stderr, "wheel: drop unread=%d queue=%d\n",
                wheel_unread(), s5l.wheel_queue);
    s5l.wheel_fhead = s5l.wheel_ftail = 0;
    s5l.wheel_touching = 1;
    s5l.wheel_move = dir * (int)s5l.wheel_cfg_units;
    s5l.wheel_next_us = now + s5l.wheel_cfg_step_us;
    s5l.wheel_host_gate_us = wheel_host_us() + s5l.wheel_cfg_step_us;
    wheel_emit(wheel_pkt_val());
}


/* Wake standby WFI when a user input arrives while IRQ_WHEEL is masked in VIC0. */
static void wheel_wake_standby(void) {
    if (!s5l.wfi_sleeping) return;
    if ((s5l.vic[0].intenable & (1u << IRQ_WHEEL)) == 0u) {
        if ((s5l.vic[0].intenable & 1u) && s5l.eic[0x0d8u / 4u]) {
            s5l.eic[0x0b8u / 4u] |= s5l.eic[0x0d8u / 4u];
            eic_update_levels();
        } else if (s5l.vic[0].intenable & (1u << 3)) {
            s5l.eic[0x0acu / 4u] |= (1u << 3);
            eic_update_levels();
        }
    }
    s5l.wfi_sleeping = 0;
}

/* Inject one control byte from the podium front end or e2e test harness. */
void s5l8702_wheel_key(char ch) {
    uint64_t now = wheel_host_us();
    int rel = 0;
    uint32_t hbit = wheel_hold_bit(ch, &rel);

    if (wheel_input_msg(ch)) return;
    if (ch == 'H' || ch == 'L' || ch == 'U') {
        s5l8702_set_hold(ch == 'H' ? !s5l.hold_on : (ch == 'L'));
        wheel_emit(wheel_pkt_val());
        wheel_wake_standby();
        return;
    }
    if (ch == 'T') {
        s5l.wheel_touching = 1;
        s5l.wheel_move = 0;
        s5l.wheel_next_us = now + s5l.wheel_cfg_lift_us;
        wheel_emit(wheel_pkt_val());
        wheel_wake_standby();
        return;
    }
    if (ch == 'e' || ch == 'q') {
        int dir = (ch == 'e') ? 1 : -1;
        if (s5l.wheel_touching || s5l.wheel_queue)
            s5l.wheel_queue += dir;
        else
            wheel_start_gesture(dir, now);
        if (wheel_trace_on())
            fprintf(stderr, "wheel: key %c touch=%d queue=%d move=%d unread=%d next=%llu now=%llu\n",
                    ch, s5l.wheel_touching, s5l.wheel_queue, s5l.wheel_move,
                    wheel_unread(), (unsigned long long)s5l.wheel_next_us,
                    (unsigned long long)now);

        wheel_wake_standby();
        return;
    }
    if (hbit) {
        if (!rel) {
            s5l.wheel_release_wait &= ~hbit;
            if (!(s5l.wheel_held & hbit)) {
                s5l.wheel_held |= hbit;
                s5l.wheel_release_at = now + MIN_WHEEL_PRESS_US;
                wheel_sync_buttons();
            }
            wheel_wake_standby();
        } else if (s5l.wheel_held & hbit) {
            s5l.wheel_release_wait |= hbit;
            wheel_try_release(now);
        }
        return;
    }
    if (ch == 0) {
        if (s5l.wheel_clicks) {
            s5l.wheel_clicks = 0;
            wheel_sync_buttons();
        }
        return;
    }
    uint32_t cbit = wheel_click_bit(ch);
    if (cbit) {
        s5l.wheel_clicks |= cbit;
        wheel_sync_buttons();
        wheel_wake_standby();
    }
}

/* Advance time-driven ClickWheel release, scroll detents, and lift packets. */
void s5l8702_wheel_poll(uint64_t now_us) {
    uint64_t host_now = wheel_host_us();
    wheel_try_release(now_us);
    /* The wire contract is 4 ms between step packets in real time. The guest
     * clock is neither wall time nor steady (it stops in wfi and runs slower
     * than the host), so the spacing comes from CLOCK_MONOTONIC, and a step is
     * held until the guest has read what is already queued. */
    int due = host_now >= s5l.wheel_host_gate_us;
    if ((s5l.wheel_touching || s5l.wheel_queue) && due) {
        if (!s5l.wheel_touching) {
            int dir = s5l.wheel_queue > 0 ? 1 : -1;
            s5l.wheel_queue -= dir;
            wheel_start_gesture(dir, now_us);
        } else if (s5l.wheel_move) {
            int dir = s5l.wheel_move > 0 ? 1 : -1;
            uint32_t rem = (uint32_t)(dir * s5l.wheel_move);
            uint32_t k = rem < s5l.wheel_cfg_packet ? rem : s5l.wheel_cfg_packet;
            s5l.wheel_pos = (s5l.wheel_pos + (dir > 0 ? (int)k : 96 - (int)k)) % 96;
            /* shortcut: two scan counts per wire unit is the best measured rate,
             * not the derived one. The guest's phase helper (0x080a7bec) says a
             * click is three counts per detent, and that rate moved the selection
             * never; 2 per unit (16 per detent) moved it most often. Upgrade
             * when the 0x080a7c14 state byte +0x44 and its +0x0c/+0x10 time pair
             * are decoded. */
            uint32_t step = k * 2u;
            s5l.wheel_scan += dir > 0 ? step : (uint32_t)(0u - step);

            s5l.wheel_move -= dir * (int)k;
            s5l.wheel_next_us = now_us + (s5l.wheel_move ? s5l.wheel_cfg_step_us : s5l.wheel_cfg_lift_us);
            wheel_emit(wheel_pkt_val());
            s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
        } else {
            s5l.wheel_touching = 0;
            s5l.wheel_next_us = now_us + s5l.wheel_cfg_step_us;
            wheel_emit(wheel_pkt_val());
            s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
            /* A button pressed during the gesture rides after its lift, never
             * between the anchor and the steps. */
            wheel_sync_buttons();
        }
    }
    if (s5l.wheel_btn_repeats > 0 && now_us >= s5l.wheel_btn_next_us) {
        s5l.wheel_btn_repeats--;
        s5l.wheel_btn_next_us = s5l.wheel_btn_repeats > 0 ? (now_us + 40000ull) : 0ull;
        wheel_emit(wheel_pkt_val());
    }
}

/* ---------- I2C0 + PCF50635 + CS42L55 ---------- */

static void pmu_write(uint8_t reg, uint8_t val) {
    /* Read-only PCF50635 status, interrupt-pending, ADC result, and hold GPIO
     * registers must never be clobbered by guest writes or stale bus bytes. */
    if ((reg >= 0x02u && reg <= 0x06u) || reg == 0x12u || reg == 0x4bu ||
        (reg >= 0x55u && reg <= 0x57u) || reg == 0x85u || reg == 0x87u)
        return;
    s5l.pmu[reg] = val;
    if (reg == 0x54u && (val & 1u)) {
        pmu_update_battery();
    } else if (reg == 0x28u || reg == 0x29u) {
        uint8_t en = s5l.pmu[0x29] & 1u;
        uint32_t br = s5l.pmu[0x28] & 0x3fu;
        s5l.backlight_level = en ? (int)((br * 32u + 31u) / 63u) : 0;
        mach_backlight(s5l.backlight_level);
    } else if (reg == 0x0cu && (val & 1u)) {
        mach_request_poweroff();
    }
}

/* True while the port has external power, i.e. a cable with a host or charger
 * on it. One source for it, because the guest reads the same fact from two
 * registers: MBCS1 (0x4b) USBPRES|USBOK and OOCSTAT (0x12) EXTON2, and its
 * power driver starts the USB stack from the second one.
 *
 * VPOD_USB_PLUG_AFTER_MS holds the cable off for that many host milliseconds
 * after the first PMU read and then plugs it in, which is the order a player sees in use: the machine
 * is running before someone connects it. A cable present from reset is read by
 * the power task before its application is listening for the event, so the
 * machine must be able to make the plug happen late and measure the result. */

static int pmu_vbus(void) {
    if (!pmu_boot_clock) { pmu_boot_us = wheel_host_us(); pmu_boot_clock = 1; }
    return pmu_cable_level(wheel_host_us() - pmu_boot_us, pmu_plug_us,
                           pmu_unplug_us, pmu_replug_us,
                           s5l.batt_state == 'c' || s5l.batt_state == 'f',
                           (int)read_env_u32("VPOD_USB_VBUS", 1u));
}

/* The cable's rising edge, latched into INT3.EXT2ON2R the way the PCF50635
 * latches it: the guest's power task turns that bit into usb_insert_int(). */
static void pmu_cable_edge(void) {
    int live = pmu_vbus();
    if (pmu_cable_state >= 0)
        s5l.pmu[0x03] = pmu_latch_next(s5l.pmu[0x03], pmu_cable_state, live);
    if (live != pmu_cable_state) {
        s5l.pmu[0x4b] = pmu_mbcs1(live);   /* the edge refreshes the stored byte */
        /* One sample per change, 0x4b before 0x12, the order the guest asks. */
        fprintf(stderr, "pmu edge %s: 4b=%02x 12=%02x 03=%02x\n",
                live ? "in" : "out", s5l.pmu[0x4b], pmu_oocstat(live),
                s5l.pmu[0x03]);
    }
    pmu_cable_state = live;
}

/* Called from housekeeping: the cable can change while the guest is idle,
 * and a later read must find the value the chip would have latched. */
void s5l8702_pmu_tick(void) { pmu_cable_edge(); }

static uint8_t pmu_read(uint8_t reg) {
    uint8_t rv;
    if (reg >= 0x59u && reg <= 0x5fu) {
        time_t now = time(NULL);
        struct tm tm;
        if (localtime_r(&now, &tm)) {
            int bcd = 0;
            switch (reg) {
            case 0x59: bcd = tm.tm_sec; break;
            case 0x5a: bcd = tm.tm_min; break;
            case 0x5b: bcd = tm.tm_hour; break;
            case 0x5c: bcd = tm.tm_wday; break;
            case 0x5d: bcd = tm.tm_mday; break;
            case 0x5e: bcd = tm.tm_mon + 1; break;
            case 0x5f: bcd = tm.tm_year % 100; break;
            }
            return (uint8_t)(((bcd / 10) << 4) | (bcd % 10));
        }
    }
    /* Synthesize healthy OOCSTAT (0x12: ONKEY|SYSOK|BATOK|TMPOK) and live hold
     * switch GPIOSTAT (0x87: bit 1 set when unheld) directly on every read. */
    /* ONKEY|SYSOK|BATOK|TMPOK, plus EXTON2 (bit 2) when a cable is present:
     * that bit is the guest power driver's whole cable report. */
    /* Refresh only on the registers that report the cable, so a read of an
     * unrelated register returns data and never rewrites MBCS1. The guest
     * reads 0x4b before 0x12, and both then come from the same level. */
    if (reg == 0x03u || reg == 0x12u || reg == 0x4bu) pmu_cable_edge();
    if (reg == 0x87u) rv = s5l.hold_on ? 0x00u : 0x02u;
    else rv = pmu_read_value(reg, pmu_vbus(), s5l.pmu);
    /* PCF50635 INT1..INT5 (0x02..0x06) and INT6 (0x85) are clear-on-read. */
    if ((reg >= 0x02u && reg <= 0x06u) || reg == 0x85u) s5l.pmu[reg] = 0;
    if (s5l.trace) {
        static int pr_n = 0;
        if (pr_n < 80) { pr_n++; fprintf(stderr, "s5l8702: pmu rd 0x%02x => 0x%02x\n", reg, rv); }
    }
    /* PMU_TRACE: which power-controller registers the guest asks for, in
     * order. A cable report nobody reads cannot start a USB stack, and this
     * is the measurement that separates "not told" from "not acted on". */
    {
        static int on = -1;
        static uint8_t seen[256];
        static int have[256];
        if (on < 0) on = getenv("PMU_TRACE") != NULL;
        if (on && (!have[reg] || seen[reg] != rv)) {
            have[reg] = 1; seen[reg] = rv;
            fprintf(stderr, "pmu read %02x -> %02x\n", reg, rv);
        }
    }
    return rv;
}

/* Write one CS42L55 register (7-bit MAP index) and update host DAC attenuation. */
static void codec_write(uint8_t reg, uint8_t val) {
    uint8_t r = reg & 0x7fu;
    s5l.codec[r] = val;
    if (r == 0x1au || r == 0x1bu || r == 0x0eu) {
        uint8_t la = s5l.codec[0x1au];
        uint8_t ra = s5l.codec[0x1bu];
        uint32_t lc = (la & 0x80u) ? VOLUME_MUTE : ((la & 0x40u) ? (128u - (la & 0x7fu)) * 10u : 0u);
        uint32_t rc = (ra & 0x80u) ? VOLUME_MUTE : ((ra & 0x40u) ? (128u - (ra & 0x7fu)) * 10u : 0u);
        mach_volume(lc, rc);
    }
}

/* Advance CS42L55 MAP address only when bit 7 (INCR auto-increment) is set. */
static uint8_t codec_next_reg(uint8_t map) {
    uint8_t r = map & 0x7fu;
    return (map & 0x80u) ? (uint8_t)(0x80u | ((r + 1u) & 0x7fu)) : r;
}

static void i2c_step(void) {
    uint8_t data = (uint8_t)(s5l.iicds & 0xffu);
    if (s5l.i2c_addr_pending) {
        s5l.i2c_dev = (uint8_t)(data >> 1);
        s5l.i2c_addr_pending = 0;
        s5l.i2c_reg_pending = !s5l.i2c_read_mode;
        s5l.i2c_wrote_data = 0;
        return;
    }
    if (!s5l.i2c_read_mode) {
        if (s5l.i2c_reg_pending) {
            s5l.i2c_reg_pending = 0;
            s5l.i2c_reg = data;
        } else {
            s5l.i2c_wrote_data = 1;
            if (s5l.i2c_dev == 0x73u) {
                if (s5l.trace && s5l.i2c_reg == 0x08u)
                    fprintf(stderr, "s5l8702: pmu wr 0x08 <= 0x%02x\n", data);
                pmu_write(s5l.i2c_reg++, data);
            } else if (s5l.i2c_dev == 0x4au) {
                codec_write(s5l.i2c_reg, data);
                s5l.i2c_reg = codec_next_reg(s5l.i2c_reg);
            }
        }
        return;
    }
    if (s5l.i2c_dev == 0x73u) {
        s5l.iicds = pmu_read(s5l.i2c_reg++);
    } else if (s5l.i2c_dev == 0x4au) {
        s5l.iicds = s5l.codec[s5l.i2c_reg & 0x7fu];
        s5l.i2c_reg = codec_next_reg(s5l.i2c_reg);
    } else {
        s5l.iicds = 0;
    }
}

/* Arm deferred byte completion (I2C_BYTE_US): ISR handlers write IICCON before
 * clearing IICSTAT2, so premature completion has its fresh IRQ wiped. */
static void i2c_arm(void) {
    s5l.i2c_armed = 1;
    s5l.i2c_due_us = cpu_guest_time_us() + I2C_BYTE_US;
}

/* IICCON[13:8] enables and IICSTAT2[13:8] reports, so the line is the AND and
 * is re-evaluated on every write to either: START and STOP are sources too. */
static void i2c_update_irq(void) {
    vic_raise(0, IRQ_I2C0, (s5l.iiccon & s5l.iicstat2 & 0x3f00u) != 0);
}

static void i2c_deliver(uint64_t now_us) {
    if (!s5l.i2c_armed || now_us < s5l.i2c_due_us)
        return;
    s5l.i2c_armed = 0;
    s5l.i2c_byte_done = 1;
    s5l.iicstat2 |= 0x0100u;
    if (s5l.i2c_addr_ev) {
        s5l.iicstat2 |= 0x1000u;
        s5l.i2c_addr_ev = 0;
    }
    i2c_update_irq();
}

static void i2c_write(uint32_t off, uint32_t val) {
    switch (off) {
    case 0x00:
        s5l.iiccon = val & ~0x10u;
        /* IICCON bit 4 (GO) retires the completed byte and clocks/starts the next.
         * Secondary IICCON writes without bit 4 (e.g. ACK_GEN updates) or before
         * byte completion must not advance the bus with stale IICDS. */
        if ((val & 0x10u) && s5l.i2c_busy && s5l.i2c_byte_done && !s5l.i2c_armed) {
            s5l.i2c_byte_done = 0;
            i2c_step();
            i2c_arm();
        }
        i2c_update_irq();
        break;
    case 0x04: {
        uint32_t mode = val & 0xf0u;
        s5l.iicstat = (s5l.iicstat & 0x0fu) | (val & 0xf0u);
        if (mode == 0xf0u || mode == 0xb0u) {
            if (mode == 0xf0u)
                s5l.i2c_reg_saved = s5l.i2c_reg;
            s5l.i2c_read_mode = (mode == 0xb0u);
            s5l.i2c_addr_pending = 1;
            s5l.i2c_busy = 1;
            s5l.i2c_byte_done = 0;
            s5l.i2c_wrote_data = 0;
            s5l.iicstat &= ~1u;
            s5l.iicstat2 &= ~0x2000u;
            i2c_step();
            s5l.i2c_addr_ev = 1;
            i2c_arm();
        } else if (!(val & 0x20u) || !(val & 0x10u)) {
            int was_busy = s5l.i2c_busy;
            if (was_busy && !s5l.i2c_read_mode && s5l.i2c_wrote_data) {
                /* Preserve PMU register pointer across interleaved writes vs
                 * write-index -> repeated-START/STOP read sequences. */
                s5l.i2c_reg = s5l.i2c_reg_saved;
            }
            s5l.i2c_busy = 0;
            s5l.i2c_armed = 0;
            s5l.i2c_byte_done = 0;
            s5l.iicstat &= ~0x20u;
            if (was_busy) s5l.iicstat2 |= 0x2000u;
        }
        i2c_update_irq();
        break;
    }
    case 0x08: s5l.iicadd = val; break;
    case 0x0c: s5l.iicds = val; break;
    case 0x10: s5l.iicunk10 = val; break;
    case 0x14: s5l.iicunk14 = val; break;
    case 0x18: s5l.iicunk18 = val; break;
    case 0x20:
        s5l.iicstat2 &= ~val;
        i2c_update_irq();
        break;
    default: break;
    }
}

/* ---------- CE-ATA Storage (mach_disk_*) ---------- */

/* Update VIC0 IRQ_ATA from the active CE-ATA W1C status & mask registers. */
static void ata_update_irq(void) {
    vic_raise(0, IRQ_ATA, ((uint32_t)s5l.ata_irq & s5l.ata_reg[0x14 / 4]) != 0);
}

/* Determine the USB mass-storage volume's logical block size (4096 bytes for
 * a 4K-unit partition table, else 512 bytes) from its partition entries. */
static uint32_t volume_block_bytes(void) {
    static uint32_t bytes;
    uint8_t mbr[512], boot[512];

    if (bytes) return bytes;
    bytes = 512u;
    mach_disk_read(0, 1, mbr);
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + i * 16;
        uint32_t lba;
        if (!e[4]) continue;                    /* unused partition entry */
        memcpy(&lba, e + 8, 4);
        if (!lba) continue;
        for (uint32_t candidate = 4096u; candidate >= 512u; candidate /= 8u) {
            mach_disk_read((uint64_t)lba * (candidate / 512u), 1u, boot);
            if ((boot[0] == 0xebu || boot[0] == 0xe9u) &&
                boot[510] == 0x55u && boot[511] == 0xaau) {
                bytes = candidate;
                return bytes;
            }
        }
    }
    return bytes;
}

/* VPOD_ATA_TRACE=1 logs every transfer the guest asks the drive for: the
 * direction, the first LBA and the sector count. The guest reads ahead in runs
 * of up to 64 sectors, so one line can cover several of its own block reads:
 * a volume whose first sector lies between the line's first and last sector
 * was read by that command. The trace is capped so a long run cannot flood a
 * log. */
static int ata_trace_on = -1, ata_trace_n;

static void ata_trace(const char *how, uint64_t lba, uint32_t n) {
    if (ata_trace_on < 0) ata_trace_on = getenv("VPOD_ATA_TRACE") != NULL;
    if (!ata_trace_on || ata_trace_n++ > 4000) return;
    fprintf(stderr, "ata: %s lba %llu count %u last %llu\n", how,
            (unsigned long long)lba, (unsigned)n,
            (unsigned long long)(n ? lba + n - 1 : lba));
}

/* Read n 512-byte ATA sectors from lba and apply in-RAM RO overlay + ROCKBOX_ROOT exchange. */
static void s5l_ata_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    ata_trace("read", lba, n);
    mach_disk_read(lba, n, buf);
    ro_ov_apply(lba, n, buf);
    rb_root_read(lba, n, buf);
}

/* Write n 512-byte ATA sectors to lba after undoing any ROCKBOX_ROOT exchange. */
static void s5l_ata_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    uint8_t *copy = NULL;

    ata_trace("write", lba, n);
    const uint8_t *out = rb_root_write(lba, n, buf, &copy);
    if (getenv("DISK_RO_OVERLAY") || mach_disk_write(lba, n, out) < 0)
        ro_ov_store_sectors(lba, n, out);
    free(copy);
}

/* USB mass-storage volume helpers expose volume_block_bytes() blocks while
 * delegating storage reads/writes through the same disk + ROCKBOX_ROOT path. */
uint32_t s5l8702_disk_block_bytes(void) { return volume_block_bytes(); }
uint64_t s5l8702_disk_blocks(void) {
    return mach_disk_sectors() / (volume_block_bytes() / 512u);
}
void s5l8702_disk_read(uint64_t lba, uint32_t n, void *buf) {
    uint32_t mul = volume_block_bytes() / 512u;
    s5l_ata_read(lba * mul, n * mul, (uint8_t *)buf);
}
void s5l8702_disk_write(uint64_t lba, uint32_t n, const void *buf) {
    uint32_t mul = volume_block_bytes() / 512u;
    s5l_ata_write(lba * mul, n * mul, (const uint8_t *)buf);
}

/* Populate a 512-byte ATA IDENTIFY DEVICE payload reporting 512-byte logical
 * ATA sectors; OS drivers multiply 4 KiB partition LBAs by 8 internally. */
static void ata_identify_fill(void) {
    uint16_t *w = (uint16_t *)s5l.ata_sec;
    uint64_t sectors = mach_disk_sectors();
    uint32_t sec28 = (sectors > 0x0fffffffu) ? 0x0fffffffu : (uint32_t)sectors;
    const char *model = "APPLE HDD HTS541612J9SA00";
    size_t mlen = strlen(model);
    uint32_t sum = 0;

    memset(s5l.ata_sec, 0, sizeof s5l.ata_sec);
    for (size_t i = 0; i < 40 && i < mlen; i += 2) {
        uint8_t c0 = (uint8_t)model[i];
        uint8_t c1 = (i + 1 < mlen) ? (uint8_t)model[i + 1] : (uint8_t)' ';
        w[27 + i / 2] = (uint16_t)(((uint16_t)c0 << 8) | c1);
    }
    w[49] = 1u << 9;                     /* LBA supported */
    w[53] = 0x0006u;                     /* words 64-70 and 88 valid */
    w[60] = (uint16_t)sec28;
    w[61] = (uint16_t)(sec28 >> 16);
    w[63] = 0x0407u;                     /* MWDMA0..2 supported, MWDMA2 active */
    w[80] = 0x00feu;                     /* ATA/ATAPI-1..7 supported */
    w[83] = 0x4400u;                     /* 48-bit LBA supported */
    w[86] = 0x0400u;                     /* 48-bit LBA enabled */
    w[87] = 0x4000u;
    w[88] = 0x101fu;                     /* UDMA0..4 supported, UDMA4 active */
    w[100] = (uint16_t)sectors;
    w[101] = (uint16_t)(sectors >> 16);
    w[102] = (uint16_t)(sectors >> 32);
    w[103] = (uint16_t)(sectors >> 48);
    w[106] = 0x4000u;                    /* standard 512-byte logical sectors */
    w[117] = 256u;                       /* 256 16-bit words per logical sector */
    s5l.ata_sec[510] = 0xa5u;
    for (size_t i = 0; i < 511; i++) sum += s5l.ata_sec[i];
    s5l.ata_sec[511] = (uint8_t)((256u - (sum & 0xffu)) & 0xffu);
    s5l.ata_pos = 0;
    s5l.ata_sec_len = ATA_SECTOR_BYTES;
    s5l.ata_nsec = 1u;
    s5l.ata_read = 1;
    s5l.ata_drq = 1;
    s5l.ata_pio_latched = 0;
}

static void ata_load_taskfile(int lba48) {
    if (lba48) {
        s5l.ata_lba =
            ((uint64_t)(s5l.ata_reg[0x60 / 4] & 0xffu)) |
            ((uint64_t)(s5l.ata_reg[0x64 / 4] & 0xffu) << 8) |
            ((uint64_t)(s5l.ata_reg[0x68 / 4] & 0xffu) << 16) |
            ((uint64_t)(s5l.ata_hob[0x60 / 4] & 0xffu) << 24) |
            ((uint64_t)(s5l.ata_hob[0x64 / 4] & 0xffu) << 32) |
            ((uint64_t)(s5l.ata_hob[0x68 / 4] & 0xffu) << 40);
        s5l.ata_nsec = (s5l.ata_reg[0x5c / 4] & 0xffu) |
                       ((s5l.ata_hob[0x5c / 4] & 0xffu) << 8);
        if (s5l.ata_nsec == 0) s5l.ata_nsec = 65536u;
    } else {
        s5l.ata_lba =
            ((uint64_t)(s5l.ata_reg[0x60 / 4] & 0xffu)) |
            ((uint64_t)(s5l.ata_reg[0x64 / 4] & 0xffu) << 8) |
            ((uint64_t)(s5l.ata_reg[0x68 / 4] & 0xffu) << 16) |
            ((uint64_t)(s5l.ata_reg[0x6c / 4] & 0x0fu) << 24);
        s5l.ata_nsec = s5l.ata_reg[0x5c / 4] & 0xffu;
        if (s5l.ata_nsec == 0) s5l.ata_nsec = 256u;
    }
}

/* Pop one 16-bit halfword from the active PIO read sector buffer. */
static uint32_t ata_pio_pop16(void) {
    if (!s5l.ata_read || !s5l.ata_drq) return 0;
    uint32_t v = (uint32_t)s5l.ata_sec[s5l.ata_pos] |
                 ((uint32_t)s5l.ata_sec[s5l.ata_pos + 1u] << 8);
    s5l.ata_pos += 2u;
    if (s5l.ata_pos >= s5l.ata_sec_len) {
        if (--s5l.ata_nsec == 0) {
            s5l.ata_drq = 0;
        } else {
            s5l.ata_lba++;
            s5l_ata_read(s5l.ata_lba, 1u, s5l.ata_sec);
            s5l.ata_pos = 0;
            if (!(s5l.ata_reg[0x74 / 4] & 2u)) {
                s5l.ata_irq |= 0x04u;
                ata_update_irq();
            }
        }
    }
    return v;
}

static uint32_t ata_read(uint32_t off) {
    switch (off) {
    case 0x00: return (s5l.ata_reg[0] & 1u) ? (s5l.ata_reg[0] & ~2u) : (s5l.ata_reg[0] | 2u);
    case 0x10: return (uint32_t)s5l.ata_irq;
    case 0x54:
        /* S5L8702 reads PIO_DTR first to trigger fetch, then collects via +0x7c (PIO_RDATA). */
        s5l.ata_pio_rdata = ata_pio_pop16();
        s5l.ata_pio_latched = 1;
        return s5l.ata_pio_rdata;
    case 0x58:
    case 0x5c:
    case 0x60:
    case 0x64:
    case 0x68:
    case 0x6c:
        s5l.ata_pio_rdata = s5l.ata_reg[off / 4u] & 0xffu;
        s5l.ata_pio_latched = 1;
        return s5l.ata_pio_rdata;
    case 0x70:
    case 0x74:
        /* DRDY (bit 6) | DSC (bit 4) | optional DRQ (bit 3). */
        s5l.ata_pio_rdata = 0x50u | (s5l.ata_drq ? 0x08u : 0u);
        s5l.ata_pio_latched = 1;
        return s5l.ata_pio_rdata;
    case 0x78:
        /* Bit 1 = PIO write/cmd ready, Bit 0 = PIO_RDATA ready. */
        return 0x03u;
    case 0x7c:
        if (s5l.ata_pio_latched) {
            s5l.ata_pio_latched = 0;
            return s5l.ata_pio_rdata;
        }
        /* Direct +0x7c read fallback for tests that bypass the +0x54 read strobe. */
        if (s5l.ata_read && s5l.ata_drq)
            s5l.ata_pio_rdata = ata_pio_pop16();
        return s5l.ata_pio_rdata;
    default: return (off < sizeof s5l.ata_reg) ? s5l.ata_reg[off / 4u] : 0u;
    }
}

static void ata_write(uint32_t off, uint32_t val) {
    if (off == 0x10u) {
        /* ATA_IRQ: write-1-to-clear status register. */
        s5l.ata_irq &= ~(int)val;
        ata_update_irq();
        return;
    }
    if (off == 0x14u) {
        s5l.ata_reg[0x14 / 4] = val;
        ata_update_irq();
        return;
    }
    if (off >= 0x58u && off <= 0x6cu && off / 4u < sizeof s5l.ata_hob / 4u)
        s5l.ata_hob[off / 4u] = s5l.ata_reg[off / 4u];
    if (off < sizeof s5l.ata_reg) s5l.ata_reg[off / 4u] = val;
    if (off == 0x00u) return;
    if (off == 0x0cu) {
        if (val & 1u) {
            s5l.ata_drq = 0;
            s5l.ata_irq = 0;
            s5l.ata_pio_latched = 0;
            s5l.ata_reg[0x5c / 4] = 1u;
            s5l.ata_reg[0x60 / 4] = 1u;
            s5l.ata_reg[0x64 / 4] = 0u;
            s5l.ata_reg[0x68 / 4] = 0u;
            ata_update_irq();
        }
        return;
    }
    if (off == 0x74u) {
        if (val & 4u) {
            /* Device Control SRST: restore PATA signature. */
            s5l.ata_reg[0x5c / 4] = 1u;
            s5l.ata_reg[0x60 / 4] = 1u;
            s5l.ata_reg[0x64 / 4] = 0u;
            s5l.ata_reg[0x68 / 4] = 0u;
            s5l.ata_drq = 0;
        }
        return;
    }
    if (off == 0x08u) {
        if (val & 2u) {
            s5l.ata_reg[0x08 / 4] &= ~3u;
            return;
        }
        if (val & 1u) {
            /* ATA DMA transfer via SBUF (+0x88 when CFG bit 12 is set), INBUF/OUTBUF
             * (+0x44/+0x48 or +0x3c/+0x40), or legacy descriptor slot + XFR_NUM (+0x34). */
            int is_write = (s5l.ata_reg[0x18 / 4] & 0x10u) != 0;
            uint32_t xfr = s5l.ata_reg[0x34 / 4] ? (s5l.ata_reg[0x34 / 4] + 1u) : 0u;
            uint32_t buf, len;
            if (s5l.ata_reg[0x18 / 4] & 0x1000u) {
                buf = s5l.ata_reg[0x88 / 4];
                len = xfr;
            } else {
                buf = is_write ? s5l.ata_reg[0x44 / 4] : s5l.ata_reg[0x3c / 4];
                len = is_write ? s5l.ata_reg[0x48 / 4] : s5l.ata_reg[0x40 / 4];
                if (!buf && !len) {
                    buf = s5l.ata_reg[0x20 / 4] ? s5l.ata_reg[0x20 / 4] : s5l.ata_reg[0x28 / 4];
                    len = s5l.ata_reg[0x24 / 4];
                }
            }
            if (!s5l.ata_cmd_armed && s5l.ata_nsec == 0) ata_load_taskfile(0);
            s5l.ata_cmd_armed = 0;
            uint32_t bytes = (xfr && (!len || xfr <= len)) ? xfr : len;
            uint32_t nsec = bytes / ATA_SECTOR_BYTES;
            s5l.ata_reg[0x38 / 4] = 0u;
            if (nsec > 0 && buf) {
                uint8_t *dst = s5l8702_ram_ptr(buf, nsec * ATA_SECTOR_BYTES);
                /* VPOD_STORE_DUMP prints every DMA transfer the guest makes, with
                 * its LBA, length and the first bytes of the buffer on both sides,
                 * so a read that returns no data is visible as bytes, not inferred. */
                static int store_dump = -1;
                if (store_dump < 0) store_dump = getenv("VPOD_STORE_DUMP") != NULL;
                if (store_dump && dst)
                    fprintf(stderr, "store %s lba %llu nsec %u buf %08x before %02x %02x %02x %02x %02x %02x %02x %02x\n",
                            is_write ? "wr" : "rd", (unsigned long long)s5l.ata_lba,
                            (unsigned)nsec, (unsigned)buf, dst[0], dst[1], dst[2], dst[3],
                            dst[4], dst[5], dst[6], dst[7]);
                if (dst && is_write) {
                    s5l_ata_write(s5l.ata_lba, nsec, dst);
                    s5l.ata_dma_writes++;
                } else if (dst) {
                    s5l_ata_read(s5l.ata_lba, nsec, dst);
                    s5l.ata_dma_reads++;
                }
                if (store_dump && dst)
                    fprintf(stderr, "store %s lba %llu nsec %u after  %02x %02x %02x %02x %02x %02x %02x %02x pt %02x %02x %02x %02x sig %02x %02x\n",
                            is_write ? "wr" : "rd", (unsigned long long)s5l.ata_lba,
                            (unsigned)nsec, dst[0], dst[1], dst[2], dst[3],
                            dst[4], dst[5], dst[6], dst[7],
                            /* A sector's partition entry is at 0x1BE and its
                             * signature at 0x1FE; eight leading zero bytes say
                             * nothing about either, which a reader needs to see. */
                            nsec ? dst[446] : 0u, nsec ? dst[447] : 0u,
                            nsec ? dst[474] : 0u, nsec ? dst[475] : 0u,
                            nsec ? dst[510] : 0u, nsec ? dst[511] : 0u);
                if (dst) s5l.ata_reg[0x38 / 4] = nsec * ATA_SECTOR_BYTES; /* ATA_XFR_CNT */
                s5l.ata_lba += nsec;
                s5l.ata_nsec = (s5l.ata_nsec > nsec) ? (s5l.ata_nsec - nsec) : 0u;
            }
            s5l.ata_reg[0x08 / 4] &= ~1u;
            s5l.ata_drq = 0;
            s5l.ata_irq |= 0x01u;        /* BIT(0): DMA/transfer complete */
            ata_update_irq();
        }
        return;
    }
    if (off == 0x54u && !s5l.ata_read && s5l.ata_drq) {
        /* PIO WDATA is 16 bits wide per transfer. */
        s5l.ata_out[s5l.ata_outpos]      = (uint8_t)(val & 0xffu);
        s5l.ata_out[s5l.ata_outpos + 1u] = (uint8_t)((val >> 8) & 0xffu);
        s5l.ata_outpos += 2u;
        if (s5l.ata_outpos >= ATA_SECTOR_BYTES) {
            s5l_ata_write(s5l.ata_lba, 1u, s5l.ata_out);
            s5l.ata_outpos = 0;
            if (--s5l.ata_nsec == 0) s5l.ata_drq = 0;
            else s5l.ata_lba++;
            if (!(s5l.ata_reg[0x74 / 4] & 2u)) {
                s5l.ata_irq |= 0x04u;
                ata_update_irq();
            }
        }
    } else if (off == 0x70u) {
        uint32_t cmd = val & 0xffu;
        int lba48 = (cmd == 0x24u || cmd == 0x25u || cmd == 0x29u ||
                     cmd == 0x34u || cmd == 0x35u || cmd == 0x39u);
        ata_load_taskfile(lba48);
        s5l.ata_cmd_armed = 1;
        if (s5l.trace) {
            static int acmd_n = 0;
            if (acmd_n < 40) {
                acmd_n++;
                fprintf(stderr, "s5l8702: ata cmd 0x%02x lba=%llu nsec=%u\n",
                        cmd, (unsigned long long)s5l.ata_lba, s5l.ata_nsec);
            }
        }
        switch (cmd) {
        case 0xEC: ata_identify_fill(); break;
        case 0x20: case 0x24: case 0x29: case 0xC4:
            s5l.ata_read = 1; s5l.ata_drq = 1; s5l.ata_pos = 0; s5l.ata_pio_latched = 0;
            s5l.ata_sec_len = ATA_SECTOR_BYTES;
            s5l_ata_read(s5l.ata_lba, 1u, s5l.ata_sec);
            break;
        case 0xC8: case 0x25:
            s5l.ata_read = 1; s5l.ata_drq = 1; s5l.ata_pos = 0; s5l.ata_pio_latched = 0;
            s5l.ata_sec_len = ATA_SECTOR_BYTES;
            break;
        case 0x30: case 0x34: case 0x39: case 0xC5:
        case 0xCA: case 0x35:
            s5l.ata_read = 0; s5l.ata_outpos = 0; s5l.ata_drq = 1;
            break;
        default:
            if (cmd == 0xE5u) s5l.ata_reg[0x5c / 4] = 0xffu;
            s5l.ata_drq = 0;
            break;
        }
        if (!(s5l.ata_reg[0x74 / 4] & 2u)) {
            s5l.ata_irq |= 0x05u;        /* BIT(0)|BIT(2): command complete + ATA INTRQ */
            ata_update_irq();
        }
    }
}

/* ---------- SPI0/1/2 (NOR Bootflash Proxy on Port 0) ---------- */

static void spi_rx_push(struct s5l_spi *sp, uint8_t b) {
    uint32_t next = (sp->rx_tail + 1u) % sizeof sp->rx_buf;
    if (next != sp->rx_head) {
        sp->rx_buf[sp->rx_tail] = b;
        sp->rx_tail = next;
    }
}

static uint32_t spi_read(int port, uint32_t off) {
    struct s5l_spi *sp = &s5l.spi[port];
    switch (off) {
    case 0x00: return sp->ctrl;
    case 0x04: return sp->setup;
    case 0x08: {
        uint32_t cnt = (sp->rx_tail - sp->rx_head) % sizeof sp->rx_buf;
        /* Bits [13:9] = FIFO empty/ready (0x3e00 expected by Rockbox spi_wait). */
        return 0x3e00u | ((cnt & 0xffu) << 8);
    }
    case 0x10:
        if (sp->rx_head != sp->rx_tail) {
            uint8_t b = sp->rx_buf[sp->rx_head];
            sp->rx_head = (sp->rx_head + 1u) % sizeof sp->rx_buf;
            return b;
        }
        return 0xffu;
    default: return 0;
    }
}

static void spi_write(int port, uint32_t off, uint32_t val) {
    struct s5l_spi *sp = &s5l.spi[port];
    if (off == 0x00u) sp->ctrl = val;
    else if (off == 0x04u) sp->setup = val;
    else if (off == 0x20u && port == 0) {
        uint8_t b = (uint8_t)(val & 0xffu);
        if (sp->cmd_state == 0) {
            sp->cmd_op = b;
            sp->addr_bytes = 0;
            sp->flash_addr = 0;
            if (b == 0x05u) { spi_rx_push(sp, 0x00u); }
            else if (b == 0x9fu) { spi_rx_push(sp, 0xbfu); spi_rx_push(sp, 0x25u); spi_rx_push(sp, 0x8eu); }
            else if (b == 0x03u || b == 0x0bu) { sp->cmd_state = 1; spi_rx_push(sp, 0xffu); }
            else { spi_rx_push(sp, 0xffu); }
        } else if (sp->cmd_state == 1) {
            sp->flash_addr = (sp->flash_addr << 8) | b;
            sp->addr_bytes++;
            spi_rx_push(sp, 0xffu);
            if (sp->addr_bytes == 3u) sp->cmd_state = 2;
        } else {
            uint8_t out = (sp->flash_addr < S5L_NOR_SIZE) ? s5l.nor[sp->flash_addr] : 0xffu;
            sp->flash_addr++;
            spi_rx_push(sp, out);
        }
    }
}

/* ---------- Tick, Deadlines & Status ---------- */

void s5l8702_tick(uint64_t now_us) {
    s5l.last_tick_us = now_us;
    i2c_deliver(now_us);
    for (int ch = 0; ch < 8; ch++) timer_sync_ch(ch, now_us);
    timer_recompute_irq();

    for (int w = 0; w < 2; w++) {
        for (int ch = 0; ch < 8; ch++) {
            if (!s5l.audio_dma_armed[w][ch] || now_us < s5l.audio_dma_due_us[w][ch])
                continue;
            s5l.audio_dma_armed[w][ch] = 0;
            struct pl080_ch *c = &s5l.dmac[w][ch];
            if (c->ctl & (1u << 31)) {
                s5l.dmac_int_tc[w] |= (1u << (unsigned)ch);
                vic_raise(0, w ? IRQ_DMAC1 : IRQ_DMAC0, 1);
            }
            if (c->lli) {
                uint32_t lli_addr = c->lli & ~3u;
                s5l8702_mem_read(lli_addr + 0x0u, 4, &c->src);
                s5l8702_mem_read(lli_addr + 0x4u, 4, &c->dst);
                s5l8702_mem_read(lli_addr + 0x8u, 4, &c->lli);
                s5l8702_mem_read(lli_addr + 0xcu, 4, &c->ctl);
                dmac_drain_channel(w, ch, now_us);
            } else {
                c->cfg &= ~1u;
            }
        }
    }
    s5l8702_wheel_poll(now_us);
}

uint64_t s5l8702_next_deadline_us(void) {
    uint64_t earliest = 0;
    uint64_t now = s5l.last_tick_us;

    for (int ch = 0; ch < 8; ch++) {
        struct s5l_timer_ch *t = &s5l.tim[ch];
        if (!(t->cmd & 1u) || !(t->con & (1u << 12)) || t->data0 == 0 || t->cnt >= t->data0)
            continue;
        uint64_t rem = (uint64_t)(t->data0 - t->cnt);
        uint64_t hz, div;
        timer_rate(t, &hz, &div);
        uint64_t us = (rem * div * 1000000ull + hz - 1ull) / hz;
        uint64_t d = now + (us ? us : 50ull);
        if (!earliest || d < earliest) earliest = d;
    }
    if (s5l.i2c_armed && (!earliest || s5l.i2c_due_us < earliest))
        earliest = s5l.i2c_due_us;
    for (int w = 0; w < 2; w++)
        for (int ch = 0; ch < 8; ch++)
            if (s5l.audio_dma_armed[w][ch] && (!earliest || s5l.audio_dma_due_us[w][ch] < earliest))
                earliest = s5l.audio_dma_due_us[w][ch];
    if ((s5l.wheel_touching || s5l.wheel_queue) && (!earliest || s5l.wheel_next_us < earliest))
        earliest = s5l.wheel_next_us;
    if (s5l.wheel_release_wait && (!earliest || s5l.wheel_release_at < earliest))
        earliest = s5l.wheel_release_at;
    if (s5l.wheel_btn_repeats > 0 && (!earliest || s5l.wheel_btn_next_us < earliest))
        earliest = s5l.wheel_btn_next_us;
    return earliest;
}

/* Guest accesses to the DWC2 window, read and written. The unit test uses it
 * to prove the counter follows the bus, not that a guest exists. */
/* The USB endpoint state at a watched pc (VPOD_PC_HIT): what the guest's own
 * controller registers hold when its code reaches the watched address. Read
 * through the model's raw register path, so a read that would clear a flag in
 * the guest does not clear it here. */
static int dev_read32_hw(uint32_t a, uint32_t *out);

void s5l8702_usb_watch_dump(void)
{
    static const struct { const char *name; uint32_t off; } regs[] = {
        { "DIEPCTL1", 0x920u }, { "DIEPTSIZ1", 0x930u }, { "DIEPDMA1", 0x934u },
        { "DOEPCTL2", 0xb40u }, { "DOEPTSIZ2", 0xb50u }, { "DAINT", 0x818u },
        { "DIEPINT1", 0x928u }, { "GINTSTS", 0x014u },
    };
    size_t i;

    fprintf(stderr, "pc hit:");
    for (i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        uint32_t v = 0;

        dev_read32_hw(0x38400000u + regs[i].off, &v);
        fprintf(stderr, " %s=%08x", regs[i].name, v);
    }
    fprintf(stderr, "\n");
}

unsigned s5l8702_usb_window_accesses(int write)
{
    return write ? s5l.usb_otg_wr : s5l.usb_otg_rd;
}

void s5l8702_status(char *buf, int len) {
    snprintf(buf, (size_t)len,
             "s5l8702 vic0=%08x/%08x vic1=%08x bl=%d hold=%d wfi=%d sctlr=%04x ttb=%08x dctl=%08x resets=%d/%d l0=%08x frgo=%u ata=%u/%u blr=%02x/%02x usb=%u/%u",
             s5l.vic_raw[0], s5l.vic[0].intenable, s5l.vic_raw[1],
             s5l.backlight_level, s5l.hold_on, s5l.wfi_sleeping,
             s5l.cp15_sctlr, s5l.cp15_ttb, s5l.disp_reg[0x008 / 4],
             reset_count, RESET_LIMIT, s5l.disp_reg[0x060 / 4],
             s5l.lcd_frgo_count, s5l.ata_dma_reads, s5l.ata_dma_writes,
             s5l.pmu[0x28], s5l.pmu[0x29],
             s5l.usb_otg_rd, s5l.usb_otg_wr);
}

/* ---------- MMIO Bus Read/Write ---------- */
/* VPOD_OTG_TRACE=1: every guest access to the core's endpoint registers and its
 * interrupt/control words, as offset and value. This is what tells "the guest
 * never armed EP0" from "it armed it and the model did not answer", and it caps
 * itself so one run stays readable. */
static int otg_trace_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("VPOD_OTG_TRACE") != NULL;
    return on;
}

static unsigned otg_trace_lines;

/* The caller of the function that touched a register. The pc alone is the last
 * retired address, so it names the value that arrived, not the code that asked
 * for it; the link register names the caller and is what separates a shutdown
 * path from a normal one. */
static uint32_t s5l_access_lr, s5l_access_sp;
void dev_set_access_regs(uint32_t lr, uint32_t sp) { s5l_access_lr = lr; s5l_access_sp = sp; }
uint32_t dev_access_lr(void) { return s5l_access_lr; }
uint32_t dev_access_sp(void) { return s5l_access_sp; }

static void otg_trace(const char *what, uint32_t off, uint32_t val)
{
    /* The guest's own pc is stamped on every line: a register read that a task
     * repeats for ever is identifiable from the code that reads it, and no
     * amount of summary counters says which loop is spinning. */
    if (!otg_trace_on() || off >= 0x1000u || otg_trace_lines >= 4000u)
        return;
    otg_trace_lines++;
    /* Control writes carry the caller too: the pc is the last retired address,
     * so a write shows which value reached the core, and lr shows which
     * function asked for it. */
    if (off == 0x804u || off == 0x804u - 0u || off == 0x018u || off == 0x010u ||
        off == 0x800u || off == 0x000u)
        fprintf(stderr, "otg %s %03x = %08x pc %08x lr %08x sp %08x\n", what, off, val,
                dev_access_pc(), dev_access_lr(), dev_access_sp());
    else
        fprintf(stderr, "otg %s %03x = %08x pc %08x\n", what, off, val, dev_access_pc());
}


static int dev_read32_hw(uint32_t a, uint32_t *out) {
    if (a - VIC0_BASE < VIC_SIZE) { *out = vic_read(0, a - VIC0_BASE); return 0; }
    if (a - VIC1_BASE < VIC_SIZE) { *out = vic_read(1, a - VIC1_BASE); return 0; }
    if (a - EDGEIC_BASE < EDGEIC_SIZE) {
        uint32_t o = (a - EDGEIC_BASE) / 4u;
        *out = (o < 64u) ? s5l.edgeic[o] : 0;
        return 0;
    }
    if (a - TIMER_BASE < TIMER_SIZE) { *out = timer_read(a - TIMER_BASE); return 0; }
    if (a - DMAC0_BASE < DMAC_SIZE)  { *out = dmac_read(0, a - DMAC0_BASE); return 0; }
    if (a - DMAC1_BASE < DMAC_SIZE)  { *out = dmac_read(1, a - DMAC1_BASE); return 0; }
    if (a - ATA_BASE < ATA_SIZE)     { *out = ata_read(a - ATA_BASE); return 0; }
    if (a - SPI0_BASE < SPI_SIZE)    { *out = spi_read(0, a - SPI0_BASE); return 0; }
    if (a - SPI1_BASE < SPI_SIZE)    { *out = spi_read(1, a - SPI1_BASE); return 0; }
    if (a - SPI2_BASE < SPI_SIZE)    { *out = spi_read(2, a - SPI2_BASE); return 0; }
    if (a - LCD_BASE < LCD_SIZE) {
        uint32_t o = a - LCD_BASE;
        if (o == 0x1cu) *out = 0x0106u;
        else *out = (o < sizeof s5l.lcd_reg) ? s5l.lcd_reg[o / 4u] : 0;
        return 0;
    }
    if (a - DISP_BASE < DISP_SIZE) {
        uint32_t o = (a - DISP_BASE) / 4u;
        *out = (o < sizeof s5l.disp_reg / 4u) ? s5l.disp_reg[o] : 0;
        return 0;
    }
    if (a - LCD_WIN_BASE < LCD_WIN_SIZE) { *out = 0; return 0; }
    if (a - I2C0_BASE < I2C0_SIZE) {
        switch (a - I2C0_BASE) {
        case 0x00:
            i2c_deliver(cpu_guest_time_us());
            *out = s5l.iiccon | (s5l.i2c_byte_done ? 0x10u : 0u);
            return 0;
        case 0x04: *out = (s5l.iicstat & ~0x20u) | (s5l.i2c_busy ? 0x20u : 0u); return 0;
        case 0x08: *out = s5l.iicadd; return 0;
        case 0x0c: *out = s5l.iicds; return 0;
        case 0x10: *out = 0u; return 0;
        case 0x14: *out = s5l.iicunk14; return 0;
        case 0x18: *out = s5l.iicunk18; return 0;
        case 0x20:
            i2c_deliver(cpu_guest_time_us());
            *out = s5l.iicstat2;
            return 0;
        default:   *out = 0; return 0;
        }
    }
    if (a - WHEEL_BASE < WHEEL_SIZE) {
        uint32_t off = a - WHEEL_BASE;
        if (off == 0x18u) {
            *out = wheel_pop();
            return 0;
        }
        uint32_t o = off / 4u;
        *out = (o < sizeof s5l.wheel_reg / 4u) ? s5l.wheel_reg[o] : 0;
        return 0;
    }
    if (a - I2S0_BASE < I2S0_SIZE) {
        uint32_t o = (a - I2S0_BASE) / 4u;
        *out = (o < sizeof s5l.i2s_reg / 4u) ? s5l.i2s_reg[o] : 0;
        return 0;
    }
    if (a - USB_OTG_BASE < USB_OTG_SIZE) {
        s5l.usb_otg_rd++;
        /* dwc2_reset() clears the core, its DMA master included, and this
         * machine resets the core more than once during a boot: the master is
         * put back before any access can act on a core that has none. */
        dwc2_set_dma(otg_dma);
        dwc2_mem_read(a - USB_OTG_BASE, out);
        otg_trace("rd", a - USB_OTG_BASE, *out);
        return 0;
    }
    if (a - MIU_BASE < MIU_SIZE) {
        uint32_t o = (a - MIU_BASE) / 4u;
        *out = (o < sizeof s5l.miu / 4u) ? s5l.miu[o] : 0;
        return 0;
    }
    if (a - SM1_BASE < SM1_SIZE) {
        uint32_t o = (a - SM1_BASE) / 4u;
        *out = (o < sizeof s5l.sm1 / 4u) ? s5l.sm1[o] : 0;
        return 0;
    }
    if (a - SHA1_BASE < SHA1_SIZE) {
        uint32_t o = (a - SHA1_BASE) / 4u;
        *out = (o < sizeof s5l.sha / 4u) ? s5l.sha[o] : 0;
        return 0;
    }
    if (a - ADM_BASE < ADM_SIZE) {
        uint32_t o = (a - ADM_BASE) / 4u;
        *out = (o < sizeof s5l.adm / 4u) ? s5l.adm[o] : 0;
        return 0;
    }
    if (a - EIC_BASE < EIC_SIZE) {
        uint32_t o = (a - EIC_BASE) / 4u;
        *out = (o < sizeof s5l.eic / 4u) ? s5l.eic[o] : 0;
        return 0;
    }
    if (a - UPHY_BASE < UPHY_SIZE) {
        uint32_t o = (a - UPHY_BASE) / 4u;
        *out = (o < sizeof s5l.uphy / 4u) ? s5l.uphy[o] : 0;
        /* +0x28 bit 0 is the PHY's own report that VBUS is on the port. The
         * guest's USB stack asks for it by name at 0x08364b9c (`ldr r0,[r0,#0x28]`
         * / `and r0,r0,#1`) as the second half of "the session is valid", the
         * first being GOTGCTL's B-session-valid bit; the machine held this word
         * as written, the guest never writes it, so it always read 0 and the
         * stack stopped its own controller (DCTL 0x804 <- 2 at pc 0x080fd470).
         * VBUS comes from the cable, so it reports the cable: no VBUS, no
         * session, and the stack stays off by its own decision. */
        if (o == 0x28u / 4u)
            *out = (*out & ~1u) | (pmu_vbus() ? 1u : 0u);
        otg_trace("phy rd", a - UPHY_BASE, *out);
        return 0;
    }
    if (a - CLKCON_BASE < CLKCON_SIZE) {
        uint32_t o = (a - CLKCON_BASE) / 4u;
        if (o == 0x40u / 4u) {
            /* PLLLOCK: every enabled PLL in PLLCON (+0x44) reports locked immediately. */
            uint32_t pllcon = s5l.clkcon[0x44 / 4];
            uint32_t lock = 0;
            for (unsigned n = 0; n < 4u; n++)
                if (pllcon & (1u << n)) lock |= (1u << n) | (1u << (4u + n));
            *out = lock;
            return 0;
        }
        *out = (o < sizeof s5l.clkcon / 4u) ? s5l.clkcon[o] : 0;
        return 0;
    }
    if (a - UART0_BASE < UART0_SIZE) {
        uint32_t o = (a - UART0_BASE) & 0xffu;
        if (o == 0x10u || o == 0x18u) *out = 0x16u; /* TX ready / FIFO empty */
        else *out = (o / 4u < sizeof s5l.uart0 / 4u) ? s5l.uart0[o / 4u] : 0;
        return 0;
    }
    if (a - GPIO_BASE < GPIO_SIZE) {
        uint32_t o = (a - GPIO_BASE) / 4u;
        if (o == 0x144u / 4u)
            s5l.gpio[o] = (s5l.gpio[o] & ~(1u << 6)) | (mach_disk_sectors() > 0 ? (1u << 6) : 0u);
        *out = (o < sizeof s5l.gpio / 4u) ? s5l.gpio[o] : 0;
        return 0;
    }
    if (a - RNG_BASE < RNG_SIZE) {
        s5l.rng_state = s5l.rng_state * 1664525u + 1013904223u;
        *out = s5l.rng_state;
        return 0;
    }
    if (a - WDT_BASE < WDT_SIZE) { *out = 0; return 0; }
    *out = 0;
    return -1;
}

/* The write trace names what the guest programs. A boot that stops because it
 * asked a device for a state the device never reported leaves no trace at all
 * unless the read is named too, so this logs one line per distinct peripheral
 * address with the value the machine answered: a `(not modelled)` line is a
 * register the guest reads and this machine does not implement. Bounded and
 * VPOD_TRACE-only, like the write trace, so a long run cannot flood a log. */
#define RD_TRACE_MAX 320
static int dev_read32(uint32_t a, uint32_t *out) {
    int r = dev_read32_hw(a, out);
    if (s5l.trace && a >= 0x38000000u && a < 0x40000000u) {
        static uint32_t seen[RD_TRACE_MAX];
        static int nseen;
        int before = 0;
        for (int i = 0; i < nseen; i++)
            if (seen[i] == a) { before = 1; break; }
        if (!before && nseen < RD_TRACE_MAX) {
            seen[nseen++] = a;
            fprintf(stderr, "s5l8702 rd 0x%08x -> 0x%08x pc 0x%08x%s\n", a, *out,
                    dev_access_pc(), r == 0 ? "" : " (not modelled)");
        }
    }
    return r;
}

/* Rotate left 32-bit word for SHA-1 message schedule and compression. */
static inline uint32_t sha_rol32(uint32_t x, int n) {
    return (x << n) | (x >> (32 - n));
}

/* Compress one 64-byte big-endian message block into SHA-1 state h[5]. */
static void sha1_compress(uint32_t h[5], const uint8_t blk[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)blk[i * 4 + 0] << 24) | ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] << 8)  | (uint32_t)blk[i * 4 + 3];
    }
    for (int i = 16; i < 80; i++)
        w[i] = sha_rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | ((~b) & d);             k = 0x5a827999u; }
        else if (i < 40) { f = b ^ c ^ d;                        k = 0x6ed9eba1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d);      k = 0x8f1bbcdcu; }
        else             { f = b ^ c ^ d;                        k = 0xca62c1d6u; }
        uint32_t t = sha_rol32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = sha_rol32(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

/* Handle writes to S5L8702 SHA-1 engine (FIFO +0x40..0x7c or memory DMA +0x80..0x8c). */
static void sha1_write(uint32_t off, uint32_t val) {
    if (off / 4u < sizeof s5l.sha / 4u)
        s5l.sha[off / 4u] = val;
    if (off == 0x04u && (val & 1u)) {
        s5l.sha_h[0] = 0x67452301u;
        s5l.sha_h[1] = 0xefcdab89u;
        s5l.sha_h[2] = 0x98badcfeu;
        s5l.sha_h[3] = 0x10325476u;
        s5l.sha_h[4] = 0xc3d2e1f0u;
        memset(&s5l.sha[0x20 / 4], 0, 20u);
        return;
    }
    if (off == 0x00u && (val & 2u)) {
        if (!(val & 8u)) {
            s5l.sha_h[0] = 0x67452301u;
            s5l.sha_h[1] = 0xefcdab89u;
            s5l.sha_h[2] = 0x98badcfeu;
            s5l.sha_h[3] = 0x10325476u;
            s5l.sha_h[4] = 0xc3d2e1f0u;
        }
        if (s5l.sha[0x80 / 4] & 1u) {
            uint32_t addr = s5l.sha[0x84 / 4];
            uint32_t sz   = s5l.sha[0x8c / 4];
            for (uint32_t pos = 0; pos + 64u <= sz; pos += 64u) {
                const uint8_t *blk = s5l8702_ram_ptr(addr + pos, 64u);
                if (!blk) break;
                sha1_compress(s5l.sha_h, blk);
            }
        } else {
            sha1_compress(s5l.sha_h, (const uint8_t *)&s5l.sha[0x40 / 4]);
        }
        for (int i = 0; i < 5; i++) {
            uint32_t h = s5l.sha_h[i];
            s5l.sha[0x20 / 4 + i] = ((h & 0xffu) << 24) | ((h & 0xff00u) << 8) |
                                    ((h >> 8) & 0xff00u) | ((h >> 24) & 0xffu);
        }
        s5l.sha[0] &= ~3u; /* busy=0, start=0; bit 3 (chain) preserved for next chunk */
    }
}

static int dev_write32(uint32_t a, uint32_t val, int orig_size) {
    if (s5l.trace) {
        static uint32_t wlog = 0;
        int is_interesting = (a - LCD_BASE < LCD_SIZE) || (a - DISP_BASE < DISP_SIZE) ||
                             (a - ATA_BASE < ATA_SIZE) || (a - DMAC0_BASE < DMAC_SIZE) ||
                             (a - DMAC1_BASE < DMAC_SIZE) || (a - WHEEL_BASE < WHEEL_SIZE) ||
                             (a == WDT_BASE) || (a == CLKCON_BASE + 0x50u);
        if (is_interesting && wlog < 300) {
            wlog++;
            fprintf(stderr, "s5l8702 wr 0x%08x <= 0x%08x (%d)\n", a, val, orig_size);
        }
    }
    if (a - VIC0_BASE < VIC_SIZE) { vic_write(0, a - VIC0_BASE, val); return 0; }
    if (a - VIC1_BASE < VIC_SIZE) { vic_write(1, a - VIC1_BASE, val); return 0; }
    if (a - EDGEIC_BASE < EDGEIC_SIZE) {
        uint32_t o = a - EDGEIC_BASE;
        if ((o == 0x08u || o == 0x0cu) && val) {
            int which = (o == 0x0cu);
            s5l.vic_raw[which] &= ~val;
            vic_update_levels();
        }
        if (o / 4u < 64u) s5l.edgeic[o / 4u] = val;
        return 0;
    }
    if (a - TIMER_BASE < TIMER_SIZE) { timer_write(a - TIMER_BASE, val); return 0; }
    if (a - DMAC0_BASE < DMAC_SIZE)  { dmac_write(0, a - DMAC0_BASE, val); return 0; }
    if (a - DMAC1_BASE < DMAC_SIZE)  { dmac_write(1, a - DMAC1_BASE, val); return 0; }
    if (a - ATA_BASE < ATA_SIZE)     { ata_write(a - ATA_BASE, val); return 0; }
    if (a - SPI0_BASE < SPI_SIZE)    { spi_write(0, a - SPI0_BASE, val); return 0; }
    if (a - SPI1_BASE < SPI_SIZE)    { spi_write(1, a - SPI1_BASE, val); return 0; }
    if (a - SPI2_BASE < SPI_SIZE)    { spi_write(2, a - SPI2_BASE, val); return 0; }
    if (a - LCD_BASE < LCD_SIZE)     { lcd_write(a - LCD_BASE, val, orig_size); return 0; }
    if (a - DISP_BASE < DISP_SIZE) {
        uint32_t o = (a - DISP_BASE) / 4u;
        if (o < sizeof s5l.disp_reg / 4u) s5l.disp_reg[o] = val;
        return 0;
    }
    if (a - LCD_WIN_BASE < LCD_WIN_SIZE) return 0;
    if (a - I2C0_BASE < I2C0_SIZE) { i2c_write(a - I2C0_BASE, val); return 0; }
    if (a - WHEEL_BASE < WHEEL_SIZE) {
        uint32_t o = a - WHEEL_BASE;
        if (o / 4u < sizeof s5l.wheel_reg / 4u && o != 0x14u && o != 0x0cu)
            s5l.wheel_reg[o / 4u] = val;
        if (o == 0x14u) {
            /* Clear RX status bits unless a queued packet still waits in the FIFO,
             * supporting both pre-read (ack then +0x18) and post-read drivers. */
            s5l.wheel_reg[0x14 / 4] &= ~(val & 7u);
            wheel_update_irq();
        } else if (o == 0x10u) {
            wheel_update_irq();
        } else if (o == 0x04u && (val & 1u)) {
            /* Decode TX packet: bit 30 selects 1-bit right-shifted vs unshifted format. */
            uint32_t tx = s5l.wheel_reg[0x1c / 4];
            uint32_t cmd = (tx & 0x40000000u) ? ((tx & 0x3fffffffu) << 1) : (tx & 0x7fffffffu);
            uint32_t op = cmd & 0xffffu;
            uint32_t pkt = 0;
            if (op == 0x023au) {
                uint32_t btn5 = (s5l.wheel_btns >> 8) & 0x1fu;
                uint32_t touch = s5l.wheel_touching ? 0x40000000u : 0u;
                pkt = 0x8000023au | touch | (btn5 << 16);
            } else if (op == 0x063au) {
                /* The driver parses this answer as (pkt << 1) >> 17, i.e. bits
                 * 16-30 are the ring position (guest 0x0836488..0x0836494).
                 * A constant answer reads as "position unchanged" for ever, so
                 * the position must ride every answer. */
                pkt = 0x8000063au | ((uint32_t)s5l.wheel_pos << 16);
            } else if (op != 0u && op != 0x062au) {
                /* 0x062a is the controller's RX ACK command; stay silent for it. */
                pkt = 0x80000000u | op;
            }
            s5l.wheel_reg[0x0c / 4] &= ~8u; /* TXDONE (BUSY=0) */
            if (wheel_trace_on())
                fprintf(stderr, "wheel: cmd %08x -> %08x t=%llu\n", op, pkt,
                        (unsigned long long)wheel_host_us());
            if (pkt) wheel_emit(pkt);
        }
        return 0;
    }
    if (a - I2S0_BASE < I2S0_SIZE) {
        uint32_t o = a - I2S0_BASE;
        if (o / 4u < sizeof s5l.i2s_reg / 4u) s5l.i2s_reg[o / 4u] = val;
        if (o == 0x10u) {
            i2s_out(&val, (uint32_t)orig_size);
        } else if (o == 0x40u && val > 0) {
            /* Direct clock divisor on 12 MHz / 256*fs or 12 MHz / div */
            uint32_t fs = (val >= 200u && val <= 400u) ? (12000000u / val) : 44100u;
            if (fs >= 8000u && fs <= 96000u) s5l.i2s_bytes_per_sec = fs * 4u;
        }
        return 0;
    }
    if (a - USB_OTG_BASE < USB_OTG_SIZE) {
        /* The core's registers and FIFOs; its reset/flush bits complete at
         * once instead of staying set, which the guest polls for. */
        s5l.usb_otg_wr++;
        dwc2_set_dma(otg_dma);
        otg_trace("wr", a - USB_OTG_BASE, val);
        dwc2_mem_write(a - USB_OTG_BASE, val, (int)orig_size);
        return 0;
    }
    if (a - MIU_BASE < MIU_SIZE) {
        uint32_t o = (a - MIU_BASE) / 4u;
        if (o < sizeof s5l.miu / 4u) s5l.miu[o] = val;
        return 0;
    }
    if (a - SM1_BASE < SM1_SIZE) {
        uint32_t o = (a - SM1_BASE) / 4u;
        if (o < sizeof s5l.sm1 / 4u) s5l.sm1[o] = val;
        return 0;
    }
    if (a - SHA1_BASE < SHA1_SIZE) {
        sha1_write(a - SHA1_BASE, val);
        return 0;
    }
    if (a - ADM_BASE < ADM_SIZE) {
        uint32_t o = (a - ADM_BASE) / 4u;
        if (o < sizeof s5l.adm / 4u) s5l.adm[o] = val;
        return 0;
    }
    if (a - EIC_BASE < EIC_SIZE) {
        uint32_t o = (a - EIC_BASE) / 4u;
        if (o >= 0x0a0u / 4u && o < 0x0c0u / 4u) {
            /* EIC pending registers (0x0A0..0x0BC): write-1-to-clear. */
            s5l.eic[o] &= ~val;
            eic_update_levels();
        } else if (o < sizeof s5l.eic / 4u) {
            s5l.eic[o] = val;
            if (o >= 0x0c0u / 4u && o < 0x0e0u / 4u)
                eic_update_levels();
        }
        return 0;
    }
    if (a - UPHY_BASE < UPHY_SIZE) {
        uint32_t o = (a - UPHY_BASE) / 4u;
        if (o < sizeof s5l.uphy / 4u) s5l.uphy[o] = val;
        otg_trace("phy wr", a - UPHY_BASE, val);
        return 0;
    }
    if (a - CLKCON_BASE < CLKCON_SIZE) {
        uint32_t o = (a - CLKCON_BASE) / 4u;
        if (o == 0x54u / 4u) {
            /* RSTSR: write-1-to-clear reset status bits. */
            s5l.clkcon[o] &= ~val;
            return 0;
        }
        if (o < sizeof s5l.clkcon / 4u) s5l.clkcon[o] = val;
        if (a == RESET_MAGIC_REG && val == 0xaa5u)
            note_software_reset();
        return 0;
    }
    if (a - RNG_BASE < RNG_SIZE) {
        if (val) s5l.rng_state ^= val;
        return 0;
    }
    if (a - UART0_BASE < UART0_SIZE) {
        uint32_t o = (a - UART0_BASE) & 0xffu;
        if (s5l.trace && (o == 0x20u || o == 0x24u)) {
            uint8_t ch = (uint8_t)(val & 0xffu);
            if (ch == '\n' || (ch >= 0x20u && ch < 0x7fu)) {
                fprintf(stderr, "uart0: %c (0x%02x @ +0x%x)\n", ch, ch, o);
            }
        }
        if (o / 4u < sizeof s5l.uart0 / 4u) s5l.uart0[o / 4u] = val;
        return 0;
    }
    if (a - GPIO_BASE < GPIO_SIZE) {
        uint32_t o = (a - GPIO_BASE) / 4u;
        if (o == 0x144u / 4u || o == 0x1c4u / 4u) return 0; /* preserve hold inputs */
        if (o < sizeof s5l.gpio / 4u) s5l.gpio[o] = val;
        if (o * 4u == 0x200u) spi_write(0, 0, val);
        return 0;
    }
    if (a - WDT_BASE < WDT_SIZE) {
        if ((a == WDT_BASE) && (val & 0x100000u)) mach_request_reboot();
        return 0;
    }
    return -1;
}

/* VPOD_FLASH_TRACE: log every guest read in the flash windows
 * 0x20000000..0x37ffffff (the NOR decode, and whatever the guest addresses as
 * NAND or a second flash part) with the pc that asked, the address, the width
 * and the value this model returned. A read there that comes back zero is not
 * by itself a fault - the retail body probes these windows on purpose - so the
 * trace exists to separate a probe from a load whose result steers control
 * flow. Silent unless the variable is set; capped so a run stays readable. */
static void flash_trace(uint32_t addr, int size, uint32_t val) {
    static int on = -1;
    static unsigned n;
    if (on < 0) on = getenv("VPOD_FLASH_TRACE") != NULL;
    if (!on || addr < 0x20000000u || addr >= 0x38000000u) return;
    if (n >= 4000) return;
    n++;
    fprintf(stderr, "flash rd pc 0x%08x addr 0x%08x size %d -> 0x%08x\n",
            dev_access_pc(), addr, size, val);
}

int s5l8702_mem_read(uint32_t addr, int size, uint32_t *val) {
    uint8_t *p = s5l8702_ram_ptr(addr, (uint32_t)size);
    uint32_t v = 0;

    if (p) {
        memcpy(&v, p, (size_t)size);
        *val = v;
        return 0;
    }
    if (addr >= S5L_NOR_BASE && addr - S5L_NOR_BASE + (uint32_t)size <= S5L_NOR_SIZE) {
        memcpy(&v, s5l.nor + (addr - S5L_NOR_BASE), (size_t)size);
        *val = v;
        flash_trace(addr, size, v);
        return 0;
    }
    if (dev_read32(addr & ~3u, &v) == 0) {
        if (size < 4) {
            v >>= (addr & 3u) * 8u;
            v &= (size == 1) ? 0xffu : 0xffffu;
        }
        *val = v;
        flash_trace(addr, size, v);
        return 0;
    }
    note_unmapped(addr, 0, 0);
    *val = 0;
    flash_trace(addr, size, 0);
    /* Refused, not served. A read with no device behind it is a data abort on
     * this SoC; returning success handed the guest a zero it then dereferenced,
     * which is how a null pointer reaches code that never has one on hardware. */
    return -1;
}

int s5l8702_mem_write(uint32_t addr, int size, uint32_t val) {
    uint8_t *p = s5l8702_ram_ptr(addr, (uint32_t)size);
    if (p) {
        memcpy(p, &val, (size_t)size);
        return 0;
    }
    if (addr >= S5L_NOR_BASE && addr - S5L_NOR_BASE < S5L_NOR_SIZE)
        return 0;

    /* Preserve direct halfword/word pixel width when writing LCD WDATA directly. */
    if (addr >= LCD_BASE + 0x40u && addr <= LCD_BASE + 0x5cu) {
        lcd_wdata_word(val, size);
        return 0;
    }
    /* Word-aligned ATA taskfile/data registers write directly without RMW ata_read().
     * The task file is byte wide, so these stores never reach the word-level
     * trace; log them here or a driver that probes the controller and stops
     * looks exactly like one that never spoke to it. */
    if (addr - ATA_BASE < ATA_SIZE) {
        if (s5l.trace) {
            static uint32_t alog;
            if (alog < 240) {
                alog++;
                fprintf(stderr, "s5l8702 ata wr +0x%02x <= 0x%02x (%d) pc 0x%08x\n",
                        addr - ATA_BASE, val & 0xffu, size, dev_access_pc());
            }
        }
        ata_write(addr - ATA_BASE, val);
        return 0;
    }
    uint32_t wval = val;
    if (size < 4) {
        uint32_t cur = 0;
        uint32_t shift = (addr & 3u) * 8u;
        uint32_t mask = (size == 1) ? 0xffu : 0xffffu;
        dev_read32(addr & ~3u, &cur);
        wval = (cur & ~(mask << shift)) | ((val & mask) << shift);
    }
    if (dev_write32(addr & ~3u, wval, size) != 0) {
        note_unmapped(addr, 1, val);
        return -1;   /* refused write: a data abort, as above */
    }
    return 0;
}

int s5l8702_fetch(uint32_t pc, uint32_t *word) {
    const uint8_t *p = s5l8702_ram_ptr(pc, 4u);
    if (p) {
        memcpy(word, p, 4u);
        return 1;
    }
    return 0;
}

/* ---------- 0x101 Radio Hypercall Bridge ---------- */

static int run_radio_ctl(char *const argv[], char *out, size_t cap, int timeout_ms) {
    const char *tool = getenv("VPOD_RADIO_CTL");
    int fds[2], status = 0;
    size_t used = 0;
    pid_t pid;
    struct pollfd pfd;
    struct timespec t0, tn;
    int timed_out = 1;

    if (!tool || !*tool) tool = "/usr/bin/podium-radio-ctl";
    if (pipe(fds) != 0) return -1;
    pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        close(fds[0]);
        dup2(fds[1], 1);
        close(fds[1]);
        execv(tool, argv);
        _exit(127);
    }
    close(fds[1]);
    pfd.fd = fds[0];
    pfd.events = POLLIN;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        if (used + 1u >= cap) { timed_out = 0; break; }
        clock_gettime(CLOCK_MONOTONIC, &tn);
        long remain = (long)timeout_ms - (long)((tn.tv_sec - t0.tv_sec) * 1000) -
                      (long)((tn.tv_nsec - t0.tv_nsec) / 1000000);
        if (remain <= 0 || poll(&pfd, 1, (int)remain) <= 0) break;
        ssize_t n = read(fds[0], out + used, cap - 1u - used);
        if (n <= 0) { timed_out = 0; break; }
        used += (size_t)n;
    }
    close(fds[0]);
    if (timed_out) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        return -3;
    }
    waitpid(pid, &status, 0);
    out[used] = 0;
    if (!WIFEXITED(status) || WEXITSTATUS(status) == 127) return -1;
    return WEXITSTATUS(status) == 0 ? 0 : -2;
}

static void guest_str(uint32_t addr, char *buf, size_t cap) {
    size_t i;
    for (i = 0; i + 1 < cap; i++) {
        uint32_t ch = 0;
        if (!addr || s5l8702_mem_read(addr + (uint32_t)i, 1, &ch) != 0 || !ch) break;
        buf[i] = (char)ch;
    }
    buf[i] = 0;
}

int32_t s5l8702_radio_data(uint32_t block_addr) {
    uint32_t hdr[6];
    char req[256] = "", out[8192] = "";
    const char *cmd = NULL;
    char *argv[6] = { "podium-radio-ctl", NULL, NULL, NULL, NULL, NULL };
    int timeout_ms = 3000;

    for (int i = 0; i < 6; i++)
        s5l8702_mem_read(block_addr + 4u * (uint32_t)i, 4, &hdr[i]);
    uint32_t op = hdr[0], req_ptr = hdr[1], reply_ptr = hdr[3], reply_cap = hdr[4];
    if (!reply_ptr || reply_cap < 2u) return -2;
    if (req_ptr) guest_str(req_ptr, req, sizeof req);

    switch (op) {
    case 1:  cmd = "features"; break;
    case 2:  cmd = "bt-state"; break;
    case 3:  cmd = "bt-scan"; timeout_ms = 10000; break;
    case 4:  cmd = "bt-pair"; timeout_ms = 15000; break;
    case 5:  cmd = "bt-connect"; timeout_ms = 12000; break;
    case 6:  cmd = "bt-forget"; break;
    case 7:  cmd = "wifi-state"; break;
    case 8:  cmd = "wifi-scan"; timeout_ms = 10000; break;
    case 9:  cmd = "wifi-join"; timeout_ms = 20000; break;
    case 10: cmd = "audio-routes"; break;
    case 11: cmd = "audio-route"; break;
    case 12:
        /* Synchronous text ask not applicable natively without modal; empty string. */
        s5l8702_mem_write(reply_ptr, 1, 0);
        return 0;
    case 13: cmd = "bt-list"; break;
    case 14: cmd = "bt-disconnect"; break;
    case 15: cmd = "bt-power"; break;
    case 16: cmd = "wifi-power"; break;
    case 17: cmd = "wifi-saved"; break;
    case 18: cmd = "wifi-forget"; break;
    default: return -2;
    }

    argv[1] = (char *)cmd;
    if (req[0]) {
        char *tab = strchr(req, '\t');
        if (tab) {
            *tab++ = 0;
            argv[2] = req;
            argv[3] = tab;
        } else {
            argv[2] = req;
        }
    }
    int rc = run_radio_ctl(argv, out, sizeof out, timeout_ms);
    if (rc != 0) {
        s5l8702_mem_write(reply_ptr, 1, 0);
        return rc;
    }
    size_t n = strlen(out);
    if (n >= reply_cap) n = reply_cap - 1u;
    for (size_t i = 0; i < n; i++) s5l8702_mem_write(reply_ptr + (uint32_t)i, 1, (uint8_t)out[i]);
    s5l8702_mem_write(reply_ptr + (uint32_t)n, 1, 0);
    return 0;
}

/* The panic site's contract, checked instead of remembered. The photographed
 * abort came from S5L_PANIC_SITE_PC executing `ldr r1,[r1,#40]` with r1 holding
 * 0xea000002 - a branch encoding used as a pointer - so a sound run has that
 * load at the site and a mapped guest address in the slot it reads. Returns
 * NULL when the observation is sound, or a static reason when it is not. */
const char *s5l8702_panic_site_check(uint32_t site_word, uint32_t slot_value) {
    if (site_word != 0xe5911028u)
        return "the site word is not ldr r1,[r1,#40]";
    /* B and BL share bits 27:25 = 101; the photographed value was 0xea000002. */
    if ((slot_value & 0x0e000000u) == 0x0a000000u)
        return "the slot holds a branch encoding, not a pointer";
    /* Page 0 is IRAM and maps, so the window is DRAM, not "any mapped page". */
    if (slot_value < S5L_DRAM_BASE || slot_value - S5L_DRAM_BASE + 4u > s5l8702_dram_bytes())
        return "the slot is not a DRAM address in the guest's range";
    return NULL;
}
