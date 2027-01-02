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
#include "battery_anchor.h"
#include "host_battery.h"
#include "vpu.h"
#include "interp.h"
#include "s5l8702.h"
#include "video_yuv.h"
#include "dev.h"
#include "dev_dwc2.h"
#include "usb_bridge.h"
#include "usb_role.h"
#include "host_clock.h"
#include "usb_classic.h"
#include "uartc.h"
#include "dock.h"
#include "acc.h"
#include "frameout.h"
#include "hle.h"
#include "image_patch.h"
#include "media.h"
#include "video.h"
#include "video_mode.h"
#include "jit.h"
#include "machine.h"
#include "privtrap.h"
#include "pv.h"
#include "rb_root.h"

#ifdef S5L8702_TEST_AAC
/* The host unit test links this file without the device state or front end. */
int g_dev_replay;
void frameout_event(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
#endif

#include <ctype.h>
#include <math.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The MPEG audio decoder that stands in for the DSP program (licence in
 * licenses/minimp3.LICENSE). Layer III only: the iPod formats are MP3 and AAC. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"
#include "alac.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "fd_cloexec.h"
#include "jobs.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001u
#endif
#define PAGE0_END 0x2000u

/* ---------- S5L8702 MMIO window map ---------- */
#define SHA1_BASE       0x38000000u
#define SHA1_SIZE       0x00001000u
#define AES_BASE        0x38C00000u   /* AES-128 engine; see aes_engine_go() */
#define AES_SIZE        0x00001000u
#define MIU_BASE        0x38100000u
#define MIU_SIZE        0x00001000u
#define VPU_BASE        0x39800000u
#define VPU_SIZE        0x00001000u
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
/* Two 1 MiB windows: the guest's display sleep path writes 0x39300280
 * (second window), and an unmapped page there is a data abort that ends in
 * the RepriseOS crash screen. */
#define LCD_WIN_SIZE    0x00200000u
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
#define IRQ_DSP         18u   /* audio DSP at 0x38500000: +0xA98 & +0xA8C (the OS's IRAM setup creates its interrupt object on 18 and installs 0x0802EB20) */
#define IRQ_USB_OTG     19u
#define IRQ_I2C0        21u
#define IRQ_WHEEL       23u
#define IRQ_UART0       24u
#define IRQ_ATA         29u
#define IRQ_VIC1_DAISY  31u
#define IRQ_VPU         3u   /* VIC1 bit 3 = IRQ 35 (EDGEIC source 3) */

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

static struct s5l_state {
    int enabled;
    int dram_fd;
    int iram_fd;
    int page0_mapped;
    uint32_t dram_size;
    uint8_t *dram;
    uint8_t *iram;
    uint8_t *nor;

    /* The guest's own 1 MB section mappings onto DRAM outside the fixed
     * windows (see mmu_section_ptr): virtual section base, physical section
     * base, and whether the host has the alias mapped at the virtual address
     * (then the section is in the direct table and its code is compiled). */
    struct { uint32_t va, pa; int native; } alias[16];
    int n_alias;
    uint32_t ram_gen;           /* bumped on RAM init and MMU section alias changes */
    uint8_t *direct;            /* the machine's direct table (s5l8702_update_direct) */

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
    uint32_t vic_level[2];   /* lines a source currently drives high (vic_raise) */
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
    int      codec_adc_on;
    int      codec_adc_seen;            /* guest has powered the codec ADC */
    uint16_t cap_hold[2][8];           /* a 16-bit sample waiting for its pair */
    uint8_t  cap_hold_valid[2][8];
    /* Mikey headphone remote controller (I2C0 7-bit 0x39, 8-bit 0x72). */
    uint8_t  mikey[8];
    uint8_t  mikey_evt_bits;           /* reg5 channel bits with a timed clear */
    uint64_t mikey_evt_until_us;
    uint8_t  mikey6_evt_bits;          /* reg6 center bits with a timed clear */
    uint64_t mikey6_evt_until_us;
    int      codec_rate_set;             /* CLKCTL2 named a rate: it owns pacing */
    int      backlight_level;
    int      hold_on;
    int      batt_pct;
    char     batt_state;
    char     charge_last;                /* previous state for INT3 events */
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
    uint32_t wheel_read_pos;        /* ring position the guest last read */
    uint32_t wheel_held;
    uint32_t wheel_clicks;
    uint32_t wheel_release_wait;
    uint64_t wheel_release_at;
    uint64_t wheel_click_until;     /* minimum Select pulse the guest can sample */
    int      wheel_click_pending;
    int      wheel_move;
    int      wheel_queue;
    uint32_t wheel_cfg_units;
    uint32_t wheel_cfg_packet;
    uint32_t wheel_cfg_scale;       /* position counts per wire unit */
    uint32_t wheel_cfg_step_us;
    uint32_t wheel_cfg_lift_us;
    uint64_t wheel_next_us;
    uint64_t wheel_btn_next_us;
    uint32_t wheel_cfg_anchor_us;    /* touch anchor before a detent's first step */
    uint32_t wheel_cfg_quiet_us;     /* finger stays down this long after a detent */
    uint32_t wheel_cfg_settle;       /* counts of a touch's first, discarded movement */
    uint32_t wheel_settle;           /* settle counts this touch has still to send */
    uint64_t wheel_quiet_until_us;   /* host time the resting finger lifts */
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
    uint64_t last_compose_us;
    uint64_t presents;
    uint32_t lcd_frgo_count;
    uint32_t composed_frgo;      /* lcd_frgo_count at the last real compose */
    int      disp_dirty;         /* a DISP register changed since the last compose */
    uint64_t layer_hash;         /* visible UI layer pixels at the last compose */
    int      layer_hash_valid;   /* 0 when the video layer or a deferred frame needs a compose */
    uint64_t disp_write_us;      /* guest timestamp of the most recent DISP write */
    uint64_t panel_sync_us;      /* guest time of the panel's next frame-sync edge */

    /* PL080 DMAC0/1 (8 channels each) + I2S0 (0x3CA00000) */
    struct pl080_ch dmac[2][8];
    uint32_t dmac_int_tc[2];
    uint32_t dmac_cfg[2];
    uint64_t audio_dma_due_us[2][8];
    uint64_t audio_dma_tc_us[2][8];   /* when the tick last raised the channel's terminal count */
    uint32_t audio_dma_frac[2][8];    /* remainder in 1/i2s_bytes_per_sec us for 0-ppm cadence */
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
    uint32_t miu[0x400 / 4];
    uint32_t vpu[0x140 / 4];
    uint32_t sm1[0x2000 / 4];
    uint32_t sha[0x100 / 4];
    uint32_t sha_h[5];
    uint32_t sha_h_written;              /* +0x20..+0x33 bytes the guest wrote since the last block */
    /* AES engine register file (0x38C00000..+0x100); word 3 is the status
     * register, the rest hold what the guest wrote. See aes_engine_go(). */
    uint32_t aes[0x100 / 4];
    uint32_t adm[0x400 / 4];
    uint32_t eic[0x400 / 4];
    uint32_t uphy[0x100 / 4];
    uint32_t clkcon[0x200 / 4];
    uint32_t uart0[0x100 / 4];
    uint32_t gpio[0x400 / 4];
    uint32_t rng_state;

    /* JPEG IDCT engine (0x39600000): the photo viewer feeds DCT
     * coefficients and reads back staged Y/Cb/Cr planes. */
    uint32_t jpeg_qtable1[64];
    uint32_t jpeg_qtable2[64];
    uint32_t jpeg_coeff_blocks;
    uint32_t jpeg_out_y, jpeg_out_cb, jpeg_out_cr;
    unsigned jpeg_triggers;
    int      jpeg_valid;
    uint8_t  jpeg_y[320 * 240];
    uint8_t  jpeg_cb[160 * 120];
    uint8_t  jpeg_cr[160 * 120];

    /* Trace throttles */
    uint32_t unknown_addrs[32];
    int      n_unknown;
    int      trace;

    /* The pc of the instruction whose access this machine refused, so the
     * handler can enter the guest's own data abort instead of ending the
     * runner. Zero when no refusal is pending. */
    uint32_t abort_pc;
} s5l;

/* VPOD_VIDEO_TRACE=1: a compact trace around VPU-B triggers: the DISP video
 * registers at each trigger, the DISP writes since the last trigger, VIC
 * enable changes and the ATA reads in the seconds after a trigger. Stays
 * silent unless set, and is capped so a long film cannot flood the log. */
static int vtrace_on = -1;
static int vtrace_enabled(void) {
    if (vtrace_on < 0) vtrace_on = getenv("VPOD_VIDEO_TRACE") != NULL;
    return vtrace_on;
}
struct vt_disp_wr { uint16_t off; uint32_t val, pc; uint64_t us; };
static struct vt_disp_wr vt_ring[64];
static unsigned vt_ring_n, vt_ring_shown, vt_triggers, vt_ata_n, vt_frgo_n;
static uint64_t vt_last_us;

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
    if (!f || cap == 0) {
        if (f) fclose(f);
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        if (!key) {
            char val[256];
            size_t k = 0, lim = cap < sizeof val ? cap : sizeof val;
            for (const char *p = line; *p && k + 1 < lim; p++) {
                char u = (char)toupper((unsigned char)*p);
                if (isalnum((unsigned char)u)) val[k++] = u;
            }
            val[k] = 0;
            if (k > 0) memcpy(out, val, k + 1);
            fclose(f);
            return k > 0;
        }
        if (line[0] == '#') continue;
        if (!strncmp(line, key, klen) && line[klen] == '=') {
            const char *v = line + klen + 1;
            size_t len = strcspn(v, "\r\n");
            if (len == 0) break;
            if (len >= cap) len = cap - 1;
            memcpy(out, v, len);
            out[len] = 0;
            fclose(f);
            return 1;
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
    /* Remember which instruction was refused, so the handler can enter the
     * guest's data abort instead of ending the runner (see
     * s5l8702_take_pending_abort). Set before the dedup below, because a repeat
     * of the same address still faults on hardware and still owns DFAR. */
    s5l.abort_pc = dev_access_pc();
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

/* SM1_TRACE=1: log every guest access to the block at 0x38500000 (the OS's
 * device 0 in its table at 0x08B37CA0; see the playback wait at 0x0809ADAC)
 * as "sm1: rd|wr +OFF VALUE pc PC". A run of identical accesses from one pc (a
 * poll) is folded into one "(xN more)" line. Capped at 20000 lines so a stuck
 * poll cannot fill /data. Off by default; costs one branch per access. */
static void sm1_trace(int is_write, uint32_t off, uint32_t val) {
    static int on = -1;
    static unsigned lines, repeat;
    static uint32_t last_off = ~0u, last_val, last_pc;
    static int last_write = -1;
    if (on < 0) on = getenv("SM1_TRACE") != NULL;
    if (!on || lines >= 20000u) return;
    uint32_t pc = dev_access_pc();
    if (is_write == last_write && off == last_off && val == last_val && pc == last_pc) {
        repeat++;
        return;
    }
    if (repeat) fprintf(stderr, "sm1: (x%u more)\n", repeat);
    repeat = 0;
    last_write = is_write; last_off = off; last_val = val; last_pc = pc;
    lines++;
    fprintf(stderr, "sm1: %s +0x%03x %08x pc %08x\n", is_write ? "wr" : "rd", off, val, pc);
}

/* The pc of the instruction whose access this machine refused, or 0.
 *
 * A refused access is a data abort on an ARM926, not a runner failure: the
 * firmware's own abort vector decides what happens next, exactly as it would on
 * the device. The caller takes the abort (cpu.c holds the CPU's exception code),
 * so this file keeps no dependency on it; DFAR/DFSR are already written by
 * note_unmapped(). Returns 0 when no refusal is pending. */
uint32_t s5l8702_pending_abort_pc(void) { return s5l.abort_pc; }

/* Forget the pending refusal once its abort has been taken. */
void s5l8702_clear_pending_abort(void) { s5l.abort_pc = 0; }

/* ---------- Public Selection & Startup ---------- */

static uint64_t pmu_plug_us;         /* 0: cable from reset (the default) */
static int pmu_cable_state = -1;     /* last level, -1 until first read */
static uint64_t pmu_boot_us;         /* host monotonic time of the first PMU read */
static uint64_t pmu_unplug_us;       /* cable removed this long after it (0: never) */
static uint64_t pmu_replug_us;       /* and put back here (0: never) */
static int pmu_boot_clock;           /* the clock above has been taken */
static int pmu_vbus(void);           /* the one cable-state owner */

/* The save sequence (s5l8702_save_request): external power is taken away and
 * Play is held until the guest sleeps or switches off, which is when guests
 * write their settings. Times are host microseconds. */
enum { SAVE_IDLE, SAVE_LISTEN, SAVE_UNPLUG, SAVE_HOLD, SAVE_QUIET, SAVE_DONE, SAVE_OFF };
static struct {
    int phase, exiting, pressed, touched;
    uint32_t disk_ops, disk_seen;        /* ATA transfers so far, and at the last poll */
    uint64_t start_us, at_us;            /* when the sequence and its phase began */
} save;
static int save_input(char ch);
static void jack_reset(void);
static void jack_tick(void);
static void fm_audio_stop(void);
static void fm_audio_guard(void);
static void volume_reset_state(void);
static int jack_plugged;             /* -1 until the first reset */
static uint64_t jack_plug_at_us;
static int jack_trace;
static int pmu_charge_power(void);   /* external power, USB session or not */
static uint8_t pmu_mbcs1_power(void); /* MBCS1 for both external sources */
static void pmu_cable_edge(void);     /* latch and announce an external-power edge */
static void pmu_int_pin_update(void); /* the shared PMU interrupt pin, EIC g3 b3 */
static uint64_t wheel_host_us(void);
static void uart0_tx_sink(void *ctx, uint8_t b);
static void uart0_pump(void);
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
    static uint32_t s_starts[8], s_ends[8];
    uint32_t ram_sz = s5l8702_dram_bytes();

    s_starts[0] = 0x00000000u;           s_ends[0] = S5L_IRAM_SIZE;
    s_starts[1] = S5L_DRAM_BASE;         s_ends[1] = S5L_DRAM_BASE + ram_sz;
    s_starts[2] = S5L_IRAM_BASE;         s_ends[2] = S5L_IRAM_BASE + S5L_IRAM_SIZE;
    s_starts[3] = 0x38000000u;           s_ends[3] = 0x40000000u;
    s_starts[4] = S5L_IRAM_UNCACHED40;   s_ends[4] = S5L_IRAM_UNCACHED40 + S5L_IRAM_SIZE;
    s_starts[5] = S5L_DRAM_UNCACHED48;   s_ends[5] = S5L_DRAM_UNCACHED48 + ram_sz;
    s_starts[6] = S5L_IRAM_UNCACHED62;   s_ends[6] = S5L_IRAM_UNCACHED62 + S5L_IRAM_SIZE;
    s_starts[7] = S5L_DRAM_UNCACHED88;   s_ends[7] = S5L_DRAM_UNCACHED88 + ram_sz;
    *starts = s_starts;
    *ends = s_ends;
    *count = 8;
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

/* Keep the guest's peripheral window empty in this process. Native guest code
 * loads and stores a device register (0x38000000..0x3fffffff) and reaches the
 * device models only because the page is unmapped and the fault handler runs
 * the access. The heap grows up from just above the runner binary linked at
 * 0x30000000: after about 90 MB of malloc during a Finder sync it reached
 * 0x38400000, so a native DOEPCTL load read heap bytes instead of the DWC2
 * register and the guest divided by the zero MPS it saw. Reserve the whole
 * window PROT_NONE; the heap stops below it, and malloc's larger requests
 * fall back to mmap, which the kernel places outside the guest window. */
int s5l8702_reserve_peripherals(void) {
#if defined(__linux__)
    static int reserved;
    if (reserved) return 0;
#ifdef MAP_FIXED_NOREPLACE
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE;
#else
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE;
#endif
    void *p = mmap((void *)(uintptr_t)0x38000000u, 0x08000000u, PROT_NONE, flags, -1, 0);
    if (p == MAP_FAILED) {
        fprintf(stderr, "s5l8702: cannot reserve peripheral window 0x38000000..0x40000000: %s\n",
                strerror(errno));
        return -1;
    }
    reserved = 1;
#endif
    return 0;
}

int s5l8702_init_memory(int *page0_mapped) {
    if (s5l8702_reserve_peripherals() != 0) return -1;
    s5l.dram_size = s5l8702_dram_bytes();
    uint32_t ram_mb = s5l.dram_size >> 20;      /* the two log lines below name it */
    s5l.dram_fd = create_mem_fd("s5l_dram", s5l.dram_size);
    s5l.iram_fd = create_mem_fd("s5l_iram", S5L_IRAM_SIZE);
    s5l.nor = calloc(1, S5L_NOR_SIZE);
    if (s5l.dram_fd < 0 || s5l.iram_fd < 0 || !s5l.nor) return -1;

    int fixed = 0;
#ifndef __ANDROID__
    fixed = map_fixed(S5L_DRAM_BASE, s5l.dram_size, s5l.dram_fd, 0, "DRAM") == 0 &&
            map_fixed(S5L_DRAM_UNCACHED48, s5l.dram_size, s5l.dram_fd, 0, "DRAM48") == 0 &&
            map_fixed(S5L_DRAM_UNCACHED88, s5l.dram_size, s5l.dram_fd, 0, "DRAM88") == 0 &&
            map_fixed(S5L_IRAM_BASE, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM") == 0 &&
            map_fixed(S5L_IRAM_UNCACHED40, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM40") == 0 &&
            map_fixed(S5L_IRAM_UNCACHED62, S5L_IRAM_SIZE, s5l.iram_fd, 0, "IRAM62") == 0;
#endif
    if (fixed) {
        s5l.dram = (uint8_t *)(uintptr_t)S5L_DRAM_BASE;
        s5l.iram = (uint8_t *)(uintptr_t)S5L_IRAM_BASE;
    } else {
#if defined(__arm__) && !defined(VPOD_HOST_INTERP)
        return -1;
#else
        /* macOS 27 denies fixed mappings below 4 GiB. The host interpreter
         * reaches memory through s5l8702_ram_ptr(), so a heap mapping is
         * enough for the host tests; the device keeps the fixed layout. */
        s5l.dram = mmap(NULL, s5l.dram_size, PROT_READ | PROT_WRITE,
                        MAP_SHARED, s5l.dram_fd, 0);
        s5l.iram = mmap(NULL, S5L_IRAM_SIZE, PROT_READ | PROT_WRITE,
                        MAP_SHARED, s5l.iram_fd, 0);
        if (s5l.dram == MAP_FAILED || s5l.iram == MAP_FAILED) return -1;
        fprintf(stderr, "s5l8702: host fixed mappings unavailable; using backing store\n");
#endif
    }

    /* Try mapping IRAM at VA 0; skip fixed PROT_EXEC low-address mappings on Android. */
#ifdef __ANDROID__
    s5l.page0_mapped = 0;
    fprintf(stderr, "s5l8702: android host skips fixed page 0 mapping; page 0 runs interpreted (%u MB DRAM)\n",
            ram_mb);
#else
    void *p0 = mmap((void *)(uintptr_t)0x0u, S5L_IRAM_SIZE,
                    PROT_READ | PROT_WRITE | PROT_EXEC, MAP_SHARED | MAP_FIXED, s5l.iram_fd, 0);
    if (p0 != MAP_FAILED) {
        s5l.page0_mapped = 1;
        fprintf(stderr, "s5l8702: page 0 IRAM mapped natively (%u MB DRAM)\n", ram_mb);
    } else {
        s5l.page0_mapped = 0;
        if (map_fixed(PAGE0_END, S5L_IRAM_SIZE - PAGE0_END, s5l.iram_fd, PAGE0_END, "IRAM0_HI") < 0) {
#if defined(__arm__) && !defined(VPOD_HOST_INTERP)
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
#endif
    if (page0_mapped) *page0_mapped = s5l.page0_mapped;
    s5l.ram_gen++;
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
    /* The host can access guest RAM at the same address only when the fixed
     * mappings below 4 GiB succeeded. A host that falls back to movable
     * backing store (e.g. Android, or macOS) must send every access through
     * ram_ptr(). */
    int fixed_dram = s5l.dram == (uint8_t *)(uintptr_t)S5L_DRAM_BASE;
    int fixed_iram = s5l.iram == (uint8_t *)(uintptr_t)S5L_IRAM_BASE;
#if defined(__arm__) && !defined(VPOD_HOST_INTERP)
    mark_direct(direct, 0x0u, S5L_IRAM_SIZE);
#endif
    if (fixed_dram) {
        mark_direct(direct, S5L_DRAM_BASE, s5l.dram_size);
        mark_direct(direct, S5L_DRAM_UNCACHED48, s5l.dram_size);
        mark_direct(direct, S5L_DRAM_UNCACHED88, s5l.dram_size);
    }
    if (fixed_iram) {
        mark_direct(direct, S5L_IRAM_BASE, S5L_IRAM_SIZE);
        mark_direct(direct, S5L_IRAM_UNCACHED40, S5L_IRAM_SIZE);
        mark_direct(direct, S5L_IRAM_UNCACHED62, S5L_IRAM_SIZE);
    }
    s5l.direct = direct;
    if (fixed_dram)
        for (int i = 0; i < s5l.n_alias; i++)
            if (s5l.alias[i].native) mark_direct(direct, s5l.alias[i].va, 0x100000u);
}

/* Whether a 1 MB virtual section overlaps a window this machine always maps
 * (IRAM, DRAM and their aliases) or the peripheral space. Those never need a
 * section alias, and a guest descriptor for them must not move them. */
static int fixed_section(uint32_t va) {
    const uint32_t *st, *en;
    size_t n;
    if (va >= 0x38000000u && va < 0x40000000u) return 1;    /* peripherals */
    if ((PV_BASE & 0xfff00000u) == va) return 1;            /* the runner's paravirtual page */
    s5l8702_guest_ranges(&st, &en, &n);
    for (size_t i = 0; i < n; i++)
        if (va < en[i] && va + 0x100000u > st[i]) return 1;
    return 0;
}

/* Host memory behind guest virtual address va, through the guest's own
 * first-level page table, or NULL.
 *
 * The fixed windows cover the identity map the OS builds at boot. A loaded
 * game is the one thing that lives elsewhere: the 2.0.5 OS maps virtual
 * 0x18000000 as a section onto the top of DRAM (descriptor 0x0BF00C1E at
 * TTB+0x600, read live 2026-12-12), decrypts the game's `eapp` image into it
 * and checks the header there (0x080E91F8 compares [0x18000000] with 'eapp'
 * and [+4] with 0x10001000). Reading zeroes there is what made a purchased
 * game say "This version of the game is no longer supported."
 *
 * Only section descriptors (type 0b10) whose physical megabyte lies in DRAM
 * are honoured; anything else stays unmapped, so the access still faults the
 * way the device would for a page this model does not carry. On the first
 * touch the megabyte is also mapped at va on the host (MAP_FIXED_NOREPLACE,
 * never over the runner's own memory) and marked direct, so the translator
 * compiles code that runs there instead of stepping it. Side effects: may add
 * an alias and change the direct table. Not handled: coarse/fine page tables
 * (the OS uses sections here), and more than 16 live sections. */
static uint8_t *mmu_section_ptr(uint32_t va, uint32_t len) {
    static int depth;
    uint32_t sec = va & 0xfff00000u, off = va & 0x000fffffu, desc = 0, pa;
    uint8_t *d;
    int i;

    if (!(s5l.cp15_sctlr & 1u) || depth || off + len > 0x100000u) return NULL;
    for (i = 0; i < s5l.n_alias; i++)
        if (s5l.alias[i].va == sec)
            return s5l.dram + (s5l.alias[i].pa - S5L_DRAM_BASE) + off;
    if (fixed_section(sec) || s5l.n_alias >= (int)(sizeof s5l.alias / sizeof s5l.alias[0]))
        return NULL;
    depth = 1;                                   /* the table itself is in a fixed window */
    d = s5l8702_ram_ptr((s5l.cp15_ttb & 0xffffc000u) + (sec >> 20) * 4u, 4u);
    depth = 0;
    if (!d) return NULL;
    memcpy(&desc, d, 4);
    pa = desc & 0xfff00000u;
    if ((desc & 3u) != 2u || pa < S5L_DRAM_BASE || pa - S5L_DRAM_BASE >= s5l.dram_size)
        return NULL;
    i = s5l.n_alias++;
    s5l.alias[i].va = sec;
    s5l.alias[i].pa = pa;
    s5l.alias[i].native = 0;
    /* The Classic OS maps a launched click-wheel game's decrypted image at
     * virtual 0x18000000: report its start; revalidation reports its end. */
    if (sec == 0x18000000u && !g_dev_replay)
        frameout_event(FRAMEOUT_EVENT_GAME_LIFE, 1);
#ifdef MAP_FIXED_NOREPLACE
    if (mmap((void *)(uintptr_t)sec, 0x100000u, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_SHARED | MAP_FIXED_NOREPLACE, s5l.dram_fd, (off_t)(pa - S5L_DRAM_BASE))
        == (void *)(uintptr_t)sec) {
        s5l.alias[i].native = 1;
        if (s5l.direct) mark_direct(s5l.direct, sec, 0x100000u);
    }
#endif
    fprintf(stderr, "s5l8702: guest section 0x%08x -> DRAM 0x%08x (%s)\n",
            sec, pa, s5l.alias[i].native ? "native" : "through the bus");
    s5l.ram_gen++;
    return s5l.dram + (pa - S5L_DRAM_BASE) + off;
}

/* A TLB invalidate (CP15 c8): the guest may have changed a descriptor. Each
 * alias is checked against its descriptor again; one that now points at
 * another DRAM megabyte is moved there, one that no longer maps DRAM is
 * dropped from the direct table and the alias list (its host mapping stays
 * but nothing reaches it any more). Translated code is discarded whenever an
 * alias changes, because code at that address is now different memory. */
static void mmu_section_revalidate(void) {
    int changed = 0;
    for (int i = 0; i < s5l.n_alias; i++) {
        uint32_t desc = 0, sec = s5l.alias[i].va;
        uint8_t *d = s5l8702_ram_ptr((s5l.cp15_ttb & 0xffffc000u) + (sec >> 20) * 4u, 4u);
        if (d) memcpy(&desc, d, 4);
        uint32_t pa = desc & 0xfff00000u;
        int dram = (desc & 3u) == 2u && pa >= S5L_DRAM_BASE && pa - S5L_DRAM_BASE < s5l.dram_size;
        if ((s5l.cp15_sctlr & 1u) && dram && pa == s5l.alias[i].pa) continue;
        changed = 1;
        if ((s5l.cp15_sctlr & 1u) && dram && s5l.alias[i].native &&
            map_fixed(sec, 0x100000u, s5l.dram_fd, (off_t)(pa - S5L_DRAM_BASE), "section") == 0) {
            s5l.alias[i].pa = pa;
            continue;
        }
        if (s5l.direct && s5l.alias[i].native)
            memset(s5l.direct + (sec >> 16), 0, 0x100000u >> 16);
        if (sec == 0x18000000u && !g_dev_replay)
            frameout_event(FRAMEOUT_EVENT_GAME_LIFE, 0);   /* the game left: back to the guest menu */
        s5l.alias[i--] = s5l.alias[--s5l.n_alias];
    }
    if (changed) {
        s5l.ram_gen++;
        jit_flush();
    }
}

uint32_t s5l8702_ram_gen(void) {
    return s5l.ram_gen;
}

int s5l8702_alias_count(void) {
    return s5l.n_alias;
}

int s5l8702_alias_get(int idx, uint32_t *va, uint8_t **host, uint32_t *size) {
    if (idx < 0 || idx >= s5l.n_alias || !s5l.dram) return 0;
    uint32_t pa = s5l.alias[idx].pa;
    if (pa < S5L_DRAM_BASE || pa - S5L_DRAM_BASE >= s5l.dram_size) return 0;
    uint32_t avail = s5l.dram_size - (pa - S5L_DRAM_BASE);
    uint32_t len = avail < 0x100000u ? avail : 0x100000u;
    if (va) *va = s5l.alias[idx].va;
    if (host) *host = s5l.dram + (pa - S5L_DRAM_BASE);
    if (size) *size = len;
    return 1;
}

int s5l8702_ram_regions(struct interp_ram *out, int max) {
    struct interp_ram r[24];
    int n = 0;
    if (!s5l.dram || !s5l.iram) return 0;
    r[n++] = (struct interp_ram){ s5l.dram, S5L_DRAM_BASE, s5l.dram_size };
    r[n++] = (struct interp_ram){ s5l.dram, S5L_DRAM_UNCACHED48, s5l.dram_size };
    r[n++] = (struct interp_ram){ s5l.dram, S5L_DRAM_UNCACHED88, s5l.dram_size };
    r[n++] = (struct interp_ram){ s5l.iram, S5L_IRAM_BASE, S5L_IRAM_SIZE };
    r[n++] = (struct interp_ram){ s5l.iram, S5L_IRAM_UNCACHED40, S5L_IRAM_SIZE };
    r[n++] = (struct interp_ram){ s5l.iram, S5L_IRAM_UNCACHED62, S5L_IRAM_SIZE };
    /* Low IRAM view: s5l8702_ram_ptr() serves page 0 from IRAM even when the
     * host cannot map it at address 0. */
    r[n++] = (struct interp_ram){ s5l.iram, 0u, S5L_IRAM_SIZE };
    /* Active 1 MiB MMU section aliases (e.g. Click-Wheel games at 0x18000000). */
    for (int i = 0; i < s5l.n_alias && n < 24; i++) {
        uint32_t pa_off = s5l.alias[i].pa - S5L_DRAM_BASE;
        if (pa_off + 0x100000u <= s5l.dram_size)
            r[n++] = (struct interp_ram){ s5l.dram + pa_off, s5l.alias[i].va, 0x100000u };
    }
    if (n > max) n = max;
    for (int i = 0; i < n; i++) out[i] = r[i];
    return n;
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
    return mmu_section_ptr(addr, len);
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


/* The core's interrupt output, VIC0 line 19 (defined after vic_raise). */
static void otg_irq(int level);

uint32_t s5l8702_exec_alias(uint32_t pc) {
    if (s5l.page0_mapped) return 0;
    return pc < PAGE0_END ? S5L_IRAM_BASE + pc : 0;
}

/* ---------- Identity, SysCfg NOR, & BootInfo ---------- */

/* This machine has no reset line of its own and the body asks for one: at
 * 0x0835E934 it clears the watchdog (0x3C800000 <= 0), writes the 0xAA5 magic
 * to CLKCON + 0x50 (0x3C500050) and then loops (0x0835E94C), because on
 * silicon that write reboots the SoC. Seven paths branch to it (0x08039320,
 * 0x080EEFB8, 0x0812FE90, 0x081DC210, 0x082513B8, 0x083603CC, 0x083899D4).
 *
 * A reboot on the device runs the boot ROM and the bootloader again, and they
 * load the OS image from the disk over whatever DRAM held. Jumping back to the
 * entry with RAM preserved is not that: the run has changed the image's
 * initialised data, and the restarted OS faulted at 0x0802DD40 writing
 * 0xFFFFFFC8 with interrupts off (player, 2026-12-12). So the write asks the
 * front end for a cold restart through mach_request_reboot() (disk overlay
 * saved, snapshot dropped, exit status 75), exactly as the watchdog bit does. */
#define RESET_MAGIC_REG (CLKCON_BASE + 0x50u)

static void vic_update_levels(void);

/* The guest wrote the reset magic: report it and reboot the machine. Returns
 * only where mach_request_reboot() is a test stub. */
static void note_software_reset(void) {
    /* The store that asks for the reboot: its own pc, the link register of the
     * code that made it, and the stack pointer say which of the reset paths
     * ran. The seven branch sites are listed above, so the lr names the caller
     * and the pc names the store. Kept on stderr with the rest of the runner's
     * boot and exit lines. */
    fprintf(stderr, "s5l8702: software reset requested (watchdog cleared, "
                    "0x%08x <= 0xAA5) pc=%08x lr=%08x sp=%08x\n",
            RESET_MAGIC_REG, dev_access_pc(), dev_access_lr(), dev_access_sp());
    fflush(stderr);
    mach_request_reboot();
}

/* The unit's serial number as the guest's SysInfo carries it; the USB function
 * reports the same string the host and the guest both see. */
static char g_serial[32] = "8M8371TA2C7";
const char *s5l8702_serial(void) {
    const char *o = getenv("PODIUM_SERIAL");
    return (o && *o) ? o : g_serial;
}
/* The host-visible USB serial is the FireWire GUID, as on the real unit
 * (ioreg 2026-12-11: iPod 05ac:1261, USB Serial Number 000A2700137F2820). */
static char g_guid[32] = "000A2700137F2820";
const char *s5l8702_guid(void) {
    const char *o = getenv("PODIUM_GUID");
    return (o && *o) ? o : g_guid;
}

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
    /* A debug identity wins over the stored copy. The front end sets
     * PODIUM_GUID from /data/podium/flags/manual/debug_serial, and that is
     * what lets the vPod sit on the same bus as the real unit with a serial
     * a host can tell apart: SysInfo+0x38 is where the guest reads it. Only a
     * value the guest can format (16 hex digits) is accepted, the same rule
     * the write below applies. */
    {
        const char *o = getenv("PODIUM_GUID");
        if (o && strlen(o) == 16 && strspn(o, "0123456789abcdefABCDEF") == 16)
            snprintf(guid, sizeof guid, "%s", o);
    }
    if (read_kv_field("/data/podium/real-identity", "HWV", hwv_str, sizeof hwv_str)) {
        scfg_hwvr = (uint32_t)strtoul(hwv_str, NULL, 0);
        /* BootROM SysInfo +0x84 requires HwVr >= 0x00130300 on OS 2.0.5 while SCfg
         * preserves the device's raw SysCfg revision word (typically 0x00130100). */
        if ((scfg_hwvr >> 16) != 0x13u || (scfg_hwvr & 0xffffu) >= 0x0300u)
            hwvr = scfg_hwvr;
    }
    hwvr = read_env_u32("IPOD_HWVR", hwvr);
    snprintf(g_serial, sizeof g_serial, "%s", serial);
    snprintf(g_guid, sizeof g_guid, "%s", guid);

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

/* Open-circuit voltage of one Li-ion cell at a state of charge, in mV.
 *
 * Input: pct, clamped to 0..100. Output: millivolts interpolated from a raw
 * PCF50635 ADC value. No side effects.
 *
 * The Classic OS gauge (0x082b2f9c) does not use raw millivolts: it counts
 * how many of the 15 raw ADC thresholds at 0x089d34da are <= the reading,
 * giving 16 levels (index 0..15; the UI shows index*100/15 %). Driving a
 * smooth mV curve from those thresholds as if they were 0..100 % points left
 * the guest about one level (~7 %) low between 80 % and 98 %. Instead, map
 * each host percentage to the ADC range of the bucket that displays the
 * nearest level, clamped inside that bucket; the guest then shows 80 % at
 * host 77-83 %, 87 % at 84-90 %, 93 % at 91-96 % and 100 % at 97-100 %.
 * The knee stays between 2 % and 3 %, so 0-2 % reads under 3600 mV and 3 %
 * reads over it: 3600 mV is where the Classic OS treats a cell as empty
 * (0x082b2ee0) and holds "Low Battery / Connect to Power" (0x082b3754). */
static uint32_t pmu_cell_mv(int pct) {
    static const struct { int pct; int raw; } curve[] = {
        {0, 640}, {2, 674}, {3, 692}, {10, 718}, {11, 722}, {16, 730},
        {17, 733}, {23, 748}, {24, 751}, {30, 759}, {31, 762}, {36, 767},
        {37, 770}, {43, 774}, {44, 777}, {50, 782}, {51, 785}, {56, 790},
        {57, 793}, {63, 799}, {64, 802}, {70, 823}, {71, 826}, {76, 845},
        {77, 848}, {83, 863}, {84, 866}, {90, 875}, {91, 878}, {96, 899},
        {97, 901}, {100, 901},
    };
    int raw;
    if (pct <= 0) {
        raw = curve[0].raw;
    } else {
        raw = curve[sizeof curve / sizeof curve[0] - 1].raw;
        for (size_t i = 1; i < sizeof curve / sizeof curve[0]; i++) {
            if (pct <= curve[i].pct) {
                int p0 = curve[i - 1].pct, r0 = curve[i - 1].raw;
                int p1 = curve[i].pct, r1 = curve[i].raw;
                raw = r0 + (r1 - r0) * (pct - p0) / (p1 - p0);
                break;
            }
        }
    }
    return 2250u + (uint32_t)raw * 2000u / 1023u;
}

/* The 10-bit result of one PCF50635 ADC conversion on mux channel ch
 * (ADCC1 0x54 bits 7:4, as the guest wrote them before setting bit 0).
 *
 * Output: 0..1023. An 8-bit conversion (ADCC1 bit 1) reads ADCS1 alone, which
 * holds the top eight bits of this value, so one number serves both widths.
 *
 * The guest asks the chip about three different inputs, and each has its own
 * physical answer (Classic OS ADC read 0x08363c94, its only caller 0x082dc208):
 *  - channel 1, the battery through the subtractor: 2250 mV + adc * 2000 / 1023
 *    (the OS's conversion at 0x082dbf80). It follows the cell curve above on
 *    and off a cable without a clamp: the guest's own low-battery check
 *    decides when the cell is empty.
 *  - channel 7, the dock's accessory-ID line with the chip's current source
 *    on (8-bit). An open line sits at full scale: the OS keeps bits 7:4 of
 *    the 8-bit result and reads 15 as "nothing attached" (0x080d08f0 returns
 *    100 for it, the poller at 0x080bed40 starts from 100). A dock accessory
 *    contact pulls it down to 860 (13 in bits 7:4).
 *  - channel 2, the charger-identification input, measured only while the OS
 *    classifies a USB charger (0x080c8ef8, x6000/1023 mV). No charger is
 *    driving it here, so it reads 0 V.
 * Any other channel keeps the battery reading so a firmware that reads the
 * battery on another channel is unchanged. */
static uint32_t pmu_adc_sample(unsigned ch) {
    if (ch == 7u) {
        /* The microphone accessory closes the connector's detect contact like
         * a dock or FM remote, but only while no USB host owns the port. */
        int accessory = dock_presented() ||
                        (acc_present() && !usb_bridge_host_attached() && !usb_bridge_vbus());
        if (accessory && (s5l.pmu[0x52] & 1u)) return 860u;
        return 1023u;
    }
    if (ch == 2u) return 0u;
    uint32_t mv = pmu_cell_mv(s5l.batt_pct);
    uint32_t adc = mv > 2250u ? ((mv - 2250u) * 1023u + 1999u) / 2000u : 0u;
    return adc > 1023u ? 1023u : adc;
}

/* Refresh MBCS2/MBCS3 (0x4c/0x4d) from the modeled battery and charger.
 * Charging reports USB fast charge with ILIM, full reports BAT_FULL with
 * VLIM, external resting reports HALT, and no external power reports playing
 * with neither limit. */
static void pmu_refresh_mbcs23(void) {
    int external = pmu_charge_power();
    int full = s5l.batt_state == 'f';
    int charging = s5l.batt_state == 'c';
    if (external && full) {
        s5l.pmu[0x4c] = 0x2au;                 /* BAT_FULL | CHGS_USB */
        s5l.pmu[0x4d] = 0xe0u;                 /* VRES | VBATSTAT | VLIM */
    } else if (external && charging) {
        s5l.pmu[0x4c] = 0x23u;                 /* USB_FAST | CHGS_USB */
        s5l.pmu[0x4d] = 0xd0u;                 /* VRES | VBATSTAT | ILIM */
    } else {
        s5l.pmu[0x4c] = external ? 0x2bu : 0x00u; /* HALT when powered but resting */
        s5l.pmu[0x4d] = 0xc0u;                 /* VRES | VBATSTAT */
    }
}

/* ---------- live host battery ----------
 * The Y2 platform publishes its calibrated gauge in /run/y2/power.json, and a
 * general-purpose host publishes its own battery in the same JSON contract
 * (docs/BATTERY-PASSTHROUGH.md: has_battery, external_power, charging,
 * enabled). RepriseOS and RetailOS run on this S5L8702 machine, so the guest's
 * battery and charger state must follow that file here, not only when the
 * front end sends a battery frame. A saved "Charging" cannot outlive an unplug,
 * and a wall adapter has no USB data session. host_battery_parse() owns the
 * decision; this function reads the file and supplies the live cable switch
 * and the finish mark. Returns 0 when a host source gave a reading, -1 when
 * none is available (the front end's %NNNc/f/u frames remain the fallback). */

static void pmu_update_battery(void);

static int s5l_small_read(const char *path, char *buf, size_t len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0) return -1;
    n = read(fd, buf, len - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    return (int)n;
}

/* 1 while the last JSON reading came from the generic host contract
 * (external_power, has_battery or enabled). That JSON owns external power, so
 * the live cable switch must not force a re-read every housekeeping tick. */
static int s5l_host_contract;

static int pmu_live_cable(void);     /* the cable, sampled every PMU_CABLE_POLL_US */

static int s5l_host_battery(int *percent, char *state) {
    static char json[4096];
    char buf[64];
    const char *path = getenv("PODIUM_POWER_JSON");
    int test_path = path && *path;
    /* The same sample OOCSTAT answers from. With a fresher one the edge ran
     * ahead of the level by up to PMU_CABLE_POLL_US: a guest that reads
     * OOCSTAT on the edge saw the old level, took a replug for "still out"
     * and never started its USB again. */
    int cable = pmu_live_cable();

    if (!test_path) path = "/run/y2/power.json";
    if (s5l_small_read(path, json, sizeof json) > 0) {
        const char *mark = getenv("PODIUM_CHARGED_MARK");
        int mark_on = mark && *mark ? access(mark, F_OK) == 0
                                    : !test_path && access("/run/podium/charged", F_OK) == 0;
        struct host_battery_reading r;

        if (host_battery_parse(json, cable, mark_on, &r) == 0) {
            s5l_host_contract = r.contract;
            *percent = r.percent;
            *state = r.state;
            return 0;
        }
    }
    s5l_host_contract = 0;
    if (test_path)
        return -1;                  /* hermetic unit test: no host sysfs fallback */
    if (s5l_small_read("/sys/class/power_supply/BAT0/capacity", buf, sizeof buf) > 0) {
        int pct = atoi(buf);
        if (pct >= 0 && pct <= 100) {
            *percent = pct;
            *state = !cable ? 'u' : (pct >= 99 ? 'f' : 'c');
            return 0;
        }
    }
    if (!cable) {                   /* the cable switch alone proves no external power */
        *percent = s5l.batt_pct;
        *state = 'u';
        return 0;
    }
    return -1;
}

static int s5l_host_power_sync(void) {
    int pct;
    char st;

    if (s5l_host_battery(&pct, &st) != 0) {
        /* No gauge: the level stays as it is, but a cable that came back is
         * external power again. Without this edge the guest's USB driver
         * never learns of the replug and keeps its ejected disk. */
        if (s5l.batt_state != 'u' || !pmu_live_cable())
            return 0;
        pct = s5l.batt_pct;
        st = pct >= 99 ? 'f' : 'c';
    }
    if (pct == s5l.batt_pct && st == s5l.batt_state)
        return 0;
    s5l.batt_pct = pct;
    s5l.batt_state = st;
    fprintf(stderr, "power: host battery %d %%, %s\n", pct,
            st == 'c' ? "charging" : st == 'f' ? "full" :
            st == 'r' ? "external, not charging" : "on battery");
    return 1;
}

static void s5l_host_power_poll(void) {
    if (s5l_host_power_sync())
        pmu_update_battery();
}

/* Refresh PCF50635 battery ADC (0x55..0x57), MBCS1 (0x4b), MBCS2/3 and INT3 charger latches from batt_pct/state. */
static void pmu_update_battery(void) {
    uint32_t adc = pmu_adc_sample((unsigned)(s5l.pmu[0x54] >> 4));
    s5l.pmu[0x55] = (uint8_t)((adc >> 2) & 0xffu);
    s5l.pmu[0x56] = 0;
    s5l.pmu[0x57] = (uint8_t)(0x80u | (adc & 3u));
    /* MBCS1 is USBPRES|USBOK plus bit 2. The guest's cable predicate at
     * 0x082dbe0c tests bit 2; with only 0x03 the status bar never reads the
     * charger pin (0x08085b10 / 0x080498c0), so percent can track while the
     * bolt never appears. ADAPTOK stays clear so the retail manager does not
     * enter a full-screen charging lock. OOCSTAT still owns the USB session. */
    s5l.pmu[0x4b] = pmu_mbcs1_power();
    /* MBCS2/MBCS3 carry the charger state machine: charging is USB_FAST with
     * ILIM, full is BAT_FULL with VLIM, and battery power is PLAY. External
     * power is the charge letter, not pmu_vbus: a wall adapter has no USB data
     * session. The guest derives the Charged/Charging state itself. */
    pmu_refresh_mbcs23();
    /* PCF50635 INT3 (0x04) latches the charger events the guest reads on its
     * PMU interrupt: BATFULL bit 0 when charging reaches full, CHGHALT bit 1
     * when charging stops with external power present. The INT pin is shared
     * with the cable and hold latches, so assert it for these too. */
    if (s5l.charge_last != s5l.batt_state) {
        char prev = s5l.charge_last;
        if (s5l.batt_state == 'f')
            s5l.pmu[0x04] |= 0x01u;    /* INT3.BATFULL */
        else if (s5l.batt_state == 'r' && (prev == 'c' || prev == 'f'))
            s5l.pmu[0x04] |= 0x02u;    /* INT3.CHGHALT */
        else if (s5l.batt_state == 'c' && (prev == 'r' || prev == 'f'))
            s5l.pmu[0x04] |= 0x10u;    /* INT3.USBLIMON: charge (re)started */
        s5l.charge_last = s5l.batt_state;
        if (s5l.pmu[0x04] & 0x13u)
            pmu_int_pin_update();
    }
    /* The guest power task re-reads MBCS1 only on the PMU edge. A wall adapter
     * changes external power with no USB cable, so announce that transition
     * here; OOCSTAT still gets the live USB cable alone. */
    pmu_cable_edge();
}

/* In-RAM write-back overlay for the Classic disk. Guest writes land in a
 * sector hash table in RAM, reads are answered from it, and dirty sectors are
 * mirrored to their backing store (the view's extents or the disk image)
 * while the guest runs and in full before reset, sleep or power off. A sector
 * whose backing store is read-only stays in RAM and is logged once. The
 * 128 MiB cap holds the whole ~96 MB firmware image in the Y2's 1 GB RAM.
 * DISK_RO_OVERLAY keeps the read-only test overlay: cached, never mirrored. */
#define RO_OV_BUCKETS 8192u
#define RO_OV_MAX_SECTORS 262144u

struct ro_ov_ent {
    uint64_t lba;
    struct ro_ov_ent *hnext;
    struct ro_ov_ent *dprev, *dnext;
    uint8_t sec[512];
    uint8_t dirty;
    uint8_t tries;
};

static struct ro_ov_ent *ro_ov_bucket[RO_OV_BUCKETS];
static struct ro_ov_ent *ro_ov_dirty_head, *ro_ov_dirty_tail;
static uint32_t ro_ov_count;
static uint32_t ro_ov_unbacked;

static uint32_t ro_ov_hash(uint64_t lba) {
    lba ^= lba >> 33;
    lba *= 0xff51afd7ed558ccdULL;
    lba ^= lba >> 33;
    return (uint32_t)lba & (RO_OV_BUCKETS - 1u);
}

static struct ro_ov_ent *ro_ov_find(uint64_t lba) {
    for (struct ro_ov_ent *e = ro_ov_bucket[ro_ov_hash(lba)]; e; e = e->hnext)
        if (e->lba == lba) return e;
    return NULL;
}

static void ro_ov_dirty_unlink(struct ro_ov_ent *e) {
    if (e->dprev) e->dprev->dnext = e->dnext; else ro_ov_dirty_head = e->dnext;
    if (e->dnext) e->dnext->dprev = e->dprev; else ro_ov_dirty_tail = e->dprev;
    e->dprev = e->dnext = NULL;
}

static void ro_ov_dirty_link(struct ro_ov_ent *e) {
    e->dprev = ro_ov_dirty_tail;
    e->dnext = NULL;
    if (ro_ov_dirty_tail) ro_ov_dirty_tail->dnext = e; else ro_ov_dirty_head = e;
    ro_ov_dirty_tail = e;
}

/* Mirror one dirty sector. A store that refuses a write is retried twice,
 * then kept in RAM with one log line so a read-only map cannot spin. */
static int ro_ov_flush_one(struct ro_ov_ent *e) {
    if (!e->dirty) return 0;
    if (mach_disk_write(e->lba, 1, e->sec) == 0) {
        e->dirty = 0;
        e->tries = 0;
        return 0;
    }
    if (++e->tries < 3) return -1;
    e->dirty = 0;
    e->tries = 0;
    if (ro_ov_unbacked++ < 8)
        fprintf(stderr, "s5l8702: sector %llu has no writable backing store; kept in RAM\n",
                (unsigned long long)e->lba);
    else if (ro_ov_unbacked == 9)
        fprintf(stderr, "s5l8702: more sectors have no writable backing store; further lines suppressed\n");
    return 0;
}

static void ro_ov_flush_all(void) {
    while (ro_ov_dirty_head) {
        struct ro_ov_ent *e = ro_ov_dirty_head;
        ro_ov_dirty_unlink(e);
        if (ro_ov_flush_one(e) != 0)
            ro_ov_dirty_link(e);
    }
}

/* Mirror a bounded batch while the guest runs, so USB syncs and settings do
 * not block the guest on flash writes and still reach storage promptly. */
static void ro_ov_flush_step(void) {
    if (!ro_ov_dirty_head) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t start = (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
    for (unsigned done = 0; ro_ov_dirty_head && done < 256; done++) {
        struct ro_ov_ent *e = ro_ov_dirty_head;
        ro_ov_dirty_unlink(e);
        if (ro_ov_flush_one(e) != 0)
            ro_ov_dirty_link(e);
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now = (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
        if (now - start >= 2000ULL) break;
    }
}

static void ro_ov_clear(void) {
    for (uint32_t b = 0; b < RO_OV_BUCKETS; b++) {
        struct ro_ov_ent *e = ro_ov_bucket[b];
        while (e) {
            struct ro_ov_ent *next = e->hnext;
            free(e);
            e = next;
        }
        ro_ov_bucket[b] = NULL;
    }
    ro_ov_dirty_head = ro_ov_dirty_tail = NULL;
    ro_ov_count = 0;
}

/* Drop cached overlay sectors without writing them back: a direct write to
 * the same LBA range has already reached the backing store and must not be
 * hidden by an older read-only or deferred entry. */
static void ro_ov_drop(uint64_t lba, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        struct ro_ov_ent **pp = &ro_ov_bucket[ro_ov_hash(lba + i)];
        while (*pp) {
            struct ro_ov_ent *e = *pp;
            if (e->lba != lba + i) {
                pp = &e->hnext;
                continue;
            }
            *pp = e->hnext;
            if (e->dirty) ro_ov_dirty_unlink(e);
            free(e);
            if (ro_ov_count) ro_ov_count--;
        }
    }
}

static void ro_ov_reset(void) {
    ro_ov_flush_all();
    ro_ov_clear();
    ro_ov_unbacked = 0;
}

/* Flush every dirty sector now (guest sleep, reboot, power off, shutdown). */
void s5l8702_disk_flush(void) {
    ro_ov_flush_all();
}

static void ro_ov_put(uint64_t lba, uint32_t n, const uint8_t *buf, int dirty) {
    if (ro_ov_count + n > RO_OV_MAX_SECTORS) {
        ro_ov_flush_all();
        ro_ov_clear();
        fprintf(stderr, "s5l8702: in-RAM ATA cache reached %u sectors; flushed and cleared\n",
                RO_OV_MAX_SECTORS);
    }
    for (uint32_t i = 0; i < n; i++) {
        struct ro_ov_ent *e = ro_ov_find(lba + i);
        if (!e) {
            e = malloc(sizeof *e);
            if (!e) {
                fprintf(stderr, "s5l8702: in-RAM ATA cache out of memory\n");
                return;
            }
            e->lba = lba + i;
            e->dirty = 0;
            e->tries = 0;
            e->dprev = e->dnext = NULL;
            uint32_t h = ro_ov_hash(e->lba);
            e->hnext = ro_ov_bucket[h];
            ro_ov_bucket[h] = e;
            ro_ov_count++;
        }
        memcpy(e->sec, buf + (size_t)i * 512u, 512u);
        if (dirty) {
            e->tries = 0;
            if (!e->dirty) {
                e->dirty = 1;
                ro_ov_dirty_link(e);
            }
        } else if (e->dirty) {
            ro_ov_dirty_unlink(e);
            e->dirty = 0;
        }
    }
}

static void ro_ov_apply(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (ro_ov_count == 0u) return;
    for (uint32_t i = 0; i < n; i++) {
        struct ro_ov_ent *e = ro_ov_find(lba + i);
        if (e)
            memcpy(buf + (size_t)i * 512u, e->sec, 512u);
    }
}

#define GUEST_HOLD_PATH "/run/podium/guest-hold"

static void wheel_cancel_input(void);

/* Publish the guest's hold switch for the front end: it gates its own input
 * and wakes a dark panel when the switch is released. The replace is atomic so
 * the front end never reads a half-written value. */
static void hold_export(int on) {
    int fd = open(GUEST_HOLD_PATH ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    char text[2] = { on ? '1' : '0', '\n' };
    ssize_t n = write(fd, text, sizeof text);
    if (n != (ssize_t)sizeof text || close(fd) != 0) {
        unlink(GUEST_HOLD_PATH ".tmp");
        return;
    }
    if (rename(GUEST_HOLD_PATH ".tmp", GUEST_HOLD_PATH) != 0)
        unlink(GUEST_HOLD_PATH ".tmp");
}

static void peripheral_reset(void) {
    ro_ov_reset();
    memset(&s5l.cp15_sctlr, 0, sizeof s5l - offsetof(typeof(s5l), cp15_sctlr));
    s5l.vic[0].latch = -1;
    s5l.vic[1].latch = -1;
    s5l.batt_pct = 100;
    s5l.batt_state = 'u';
    /* Learn the host gauge before the boot cable edge is latched: a cable
     * already connected at power-on must report charging, not a resting PMU
     * whose INT2 edge the guest consumes before the first 1 s poll. */
    (void)s5l_host_power_sync();
    pmu_cable_state = -1;
    s5l.pmu[0x00] = 0x35;                /* PCF50635 device ID */
    s5l.pmu[0x12] = 0xe1u;               /* OOCSTAT: ONKEY|SYSOK|BATOK|TMPOK */
    s5l.pmu[0x87] = 0x02;                /* GPIOSTAT: hold switch off */
    pmu_plug_us = (uint64_t)read_env_u32("VPOD_USB_PLUG_AFTER_MS", 0u) * 1000u;
    pmu_unplug_us = (uint64_t)read_env_u32("VPOD_USB_UNPLUG_AFTER_MS", 0u) * 1000u;
    pmu_replug_us = (uint64_t)read_env_u32("VPOD_USB_REPLUG_AFTER_MS", 0u) * 1000u;
    pmu_boot_clock = 0;                  /* the boot clock is taken on the first read */
    memset(&save, 0, sizeof save);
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
    pmu_cable_state = pmu_charge_power();
    s5l.pmu[0x03] = pmu_latch_next(s5l.pmu[0x03], 0, pmu_cable_state);
    pmu_int_pin_update();
    fprintf(stderr, "pmu reset: 4b=%02x 12=%02x 03=%02x\n",
            s5l.pmu[0x4b], pmu_oocstat(pmu_cable_state), s5l.pmu[0x03]);
    s5l.pmu[0x28] = 0x20u;               /* initial panel brightness */
    s5l.pmu[0x29] = 0x01u;               /* backlight enable */
    /* BootROM leaves IICCON at 0x184 (CK_REG=4, ACK_GEN, byte IRQ enabled);
     * drivers read-modify-write bits rather than re-programming IRQ masks. */
    s5l.iiccon = 0x184u;
    uartc_reset();
    uartc_set_sink(0, uart0_tx_sink, NULL);
    dock_reset();
    acc_reset();
    fm_audio_stop();
    volume_reset_state();
    s5l.codec[0x01] = 0x5au;             /* CS42L55 chip ID rev A */
    s5l.codec[0x02] = 0x0fu;             /* PWRCTL1: ADC sections down after reset */
    s5l.codec[0x0a] = 0x03u;             /* ADCCTL: ADCA/ADCB muted after reset */
    s5l.mikey[0] = 0x05u;                /* Mikey mode off after reset */
    s5l.mikey[4] = 0x44u;                /* headset: inline remote ID 2 + mic */
    s5l.mikey[6] = 0x28u;                /* accessory ID present, remote keys armed */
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
    /* With a computer on the cable the core drives its own line at once; the
     * frame poll alone would leave the guest re-entering a handler it has
     * already satisfied until the next poll (dev_dwc2.c irq_sync()). */
    dwc2_set_irq(otg_irq);
    s5l.gpio[0x144 / 4] = 0;             /* Pin 86: top-plug detect, unplugged at first */
    jack_reset();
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
    s5l.codec_rate_set = 0;
    s5l.codec_adc_on = 0;
    s5l.codec_adc_seen = 0;
    frameout_state(FRAMEOUT_EVENT_AUDIO_RATE, 44100u);
    frameout_state(FRAMEOUT_EVENT_CLICKER, (uint32_t)i2s_clicker_active());
    s5l.rng_state = 0x13572468u;
    s5l8702_wheel_config();
    hold_export(0);
    s5l.trace = getenv("VPOD_TRACE") != NULL;
}

/* Read the ClickWheel gesture settings (WHEEL_* environment) into the model.
 * Init calls it once; a test may change the environment and call it again.
 * It changes only the settings, never a gesture in flight.
 *
 * Default gesture: one key is one ring click of eight position counts, sent
 * as four packets of two counts. What the 2.0.5 OS does with them (static
 * reads of the shipped body):
 * - Volume moves two levels per count (0x081ed7a4: lsl r4, r1, #1), so one
 *   8-count packet was a 16-level jump; two-count packets move it 4 levels at
 *   a time, the way a finger on the real ring feeds it.
 * - Lists and Cover Flow go through the stock OS's own WheelAccumulator
 *   (0x081b0d4c): it keeps the leftover counts, accelerates while fast wheel
 *   events keep arriving up to the screen's max multiplier, and returns the
 *   move count that also triggers QuickScroll's alphabet on long lists
 *   (0x0827d958, needs abs(moves) >= 16 and IsFastTurn).
 * - Each touch starts with a dead zone (0x0805f6c4 sets a 6-count threshold
 *   on every lift). Slower counts are collected, and once four are held they
 *   are discarded and the threshold drops to 0 (0x080937c0..0x080937d0).
 *   WHEEL_SETTLE (4) is that first movement of a finger: one packet sent
 *   after the touch anchor, which the OS throws away, so the key's own eight
 *   counts all count. A packet of 6 or more skips the dead zone, which is why
 *   the old one-packet shape (WHEEL_PACKET=8) needs WHEEL_SETTLE=0.
 * Front-ends override these per guest contract: Rockbox reads the position
 * as one count per detent, so its front end sets 4 units at scale 1, one
 * packet, and no settle movement. Keeping that override separate is what makes
 * Rockbox audio and video keep their own one-click wheel. */
void s5l8702_wheel_config(void) {
    s5l.wheel_cfg_units = read_env_u32("WHEEL_UNITS", 8u);
    s5l.wheel_cfg_packet = read_env_u32("WHEEL_PACKET", 2u);
    if (!s5l.wheel_cfg_packet) s5l.wheel_cfg_packet = 1u;
    s5l.wheel_cfg_settle = read_env_u32("WHEEL_SETTLE", 4u);
    s5l.wheel_cfg_scale = read_env_u32("WHEEL_SCALE", 1u);
    if (!s5l.wheel_cfg_scale) s5l.wheel_cfg_scale = 1u;
    s5l.wheel_cfg_step_us = read_env_u32("WHEEL_STEP_US", 4000u);
    s5l.wheel_cfg_lift_us = read_env_u32("WHEEL_LIFT_US", 30000u);
    /* One 8-count packet needs a much shorter settling anchor than the old
     * four-packet gesture. 20 ms was measured on the real Classic guest with
     * five keys 50 ms apart: every key still moved exactly one row, and a burst
     * that used to wait 100 ms per detent now keeps up with the finger. */
    s5l.wheel_cfg_anchor_us = read_env_u32("WHEEL_ANCHOR_US", 20000u);
    /* The finger rests on the ring between detents: a turn of several keys is
     * one touch, as on the player. The stock OS re-bases its UI delta at each
     * touch-down (0x08093748 stores the position into its "taken" mark), so a
     * lift and a fresh touch between quick keys threw away movement its UI
     * had not fetched yet: seven keys 180 ms apart moved one row. */
    s5l.wheel_cfg_quiet_us = read_env_u32("WHEEL_QUIET_US", 250000u);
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
    /* A brand-new memfd is already zeroed lazily by the kernel. Skipping the
     * eager memset avoids faulting all 64-256 MiB up front, cutting cold-start
     * time and host RAM pressure until the guest actually writes each page. */
    static int dram_dirty;
    if (dram_dirty)
        memset(s5l.dram, 0, s5l.dram_size);
    dram_dirty = 1;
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
        /* Per-build compatibility patches for the flat body, before the
         * paravirtual and trap rewriting below. IMAGE_PATCHES overrides the
         * player's default directory; a set only applies to its own build. */
        const char *patches = getenv("IMAGE_PATCHES");
        if (!patches || !*patches) patches = "/data/podium/guest/classic/image-patches";
        if (access(patches, F_OK) == 0)
            image_patches_apply_path((uint32_t *)s5l.dram, main_len, patches);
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

/* Drive one VIC input line from its source. Every source in this machine is a
 * level: it holds the line while its own status is set and lowers it when the
 * guest clears that status. vic_level records what each source is driving, so
 * an edge-latch clear (EDGEIC +0x08/+0x0C) cannot drop a line its source still
 * holds. */
static void vic_raise(int which, int src, int level) {
    uint32_t mask = 1u << (unsigned)(src & 31);
    if (level) { s5l.vic_raw[which] |= mask;  s5l.vic_level[which] |= mask; }
    else       { s5l.vic_raw[which] &= ~mask; s5l.vic_level[which] &= ~mask; }
    vic_update_levels();
}

/* dwc2_set_irq() callback: the OTG core's level on VIC0 line 19. */
static void otg_irq(int level) { vic_raise(0, (int)IRQ_USB_OTG, level); }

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

/* The PCF50635's INT output is one pin on this board: EIC group 3 bit 3
 * (GPIO 123, level, active low). It stays asserted while a latched status bit
 * the guest has not consumed is set, so the cable's edge latch
 * (INT2.EXT2ON2R/EXT2ON2F), the INT3 charger latches (BATFULL/CHGHALT) and the hold
 * switch (INT6) share it. Mask registers are not modeled. Without this the
 * latch is set and the guest is never told, so it never re-reads the cable or
 * charger registers. */
static void pmu_int_pin_update(void) {
    int hold  = (s5l.pmu[0x85] & 0x02u) && !(s5l.pmu[0x86] & 0x02u);
    int cable = (s5l.pmu[0x03] & pmu_int2_any()) != 0u;
    int charge = (s5l.pmu[0x04] & 0x13u) != 0u;   /* BATFULL|CHGHALT|USBLIMON */
    if (hold || cable || charge)
        s5l.eic[0x0acu / 4u] |= (1u << 3);
    else
        s5l.eic[0x0acu / 4u] &= ~(1u << 3);
    eic_update_levels();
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

/* Weak default so host tests that link this file without video.c still
 * resolve the movie audio clock hook; video.c supplies the strong symbol. */
__attribute__((weak)) void video_note_aac(const uint8_t *data, uint32_t len)
{
    (void)data; (void)len;
}
__attribute__((weak)) void video_note_decoded(unsigned frames, const void *pcm)
{
    (void)frames; (void)pcm;
}
__attribute__((weak)) void video_note_audio_out(const void *pcm, unsigned frames, unsigned rate)
{
    (void)pcm; (void)frames; (void)rate;
}
__attribute__((weak)) void video_note_vpu(void) { }
/* Hosts that do not link video.c have no host decoder helper: the guest's
 * VPU decodes the film itself. */
__attribute__((weak)) int video_host_helper_available(void) { return 0; }
/* Tests that link this file without vpu.c get a block that is always busy. */
__attribute__((weak)) int vpu_submit(const struct vpu_job *job) { (void)job; return -1; }
__attribute__((weak)) int vpu_finished(int *bad) { (void)bad; return 0; }
__attribute__((weak)) void vpu_abort(void) { }
__attribute__((weak)) void hle_classic_volume_sync(uint32_t cb) { (void)cb; }
__attribute__((weak)) int i2s_guest_playing(void) { return 0; }
__attribute__((weak)) int i2s_volume_muted(void) { return 0; }
/* Tests that link this file without frameout.c (test-aac-songs) get a silent
 * state event; frameout.c supplies the strong symbol. */
__attribute__((weak)) void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }

/* The Iridium Video setting decides the film path: the default (alternative
 * on) has video.c play the film on the host into the guest's video plane,
 * under the guest's own OSD and controls. Only an explicit off setting (or
 * VPOD_VPU=1) lets the guest's own video block decode the film. A host with
 * no podium-video helper has nothing to run the alternative path, so the
 * guest's VPU decodes there. */
int s5l8702_vpu_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *mode = getenv("VPOD_EMU_MODE");
        if (mode && !strcmp(mode, "accurate")) on = 1;
        else on = video_guest_vpu_auto(getenv("VPOD_VPU"), video_alt_enabled(),
                                       video_host_helper_available());
    }
    return on;
}

static int vpu_busy;                    /* a picture is with the decoder's thread */

/* The picture whose three plane addresses stand at r. .y is NULL when any
 * of them is not RAM. */
static struct vpu_planes vpu_planes_at(const uint32_t *r, const struct vpu_job *j) {
    uint32_t lines = (uint32_t)j->mb_h * 8u;
    struct vpu_planes p = {
        s5l8702_ram_ptr(r[0] & 0x0fffffffu, (uint32_t)j->y_stride * lines * 2u),
        s5l8702_ram_ptr(r[1] & 0x0fffffffu, (uint32_t)j->c_stride * lines),
        s5l8702_ram_ptr(r[2] & 0x0fffffffu, (uint32_t)j->c_stride * lines),
    };
    if (!p.cb || !p.cr) p.y = NULL;
    return p;
}

/* Hand the picture the driver has described in the block's registers to the
 * decoder. ctrl is the trigger word (slice count in bits 16..26). Returns 0
 * when it is being decoded, -1 when the description makes no sense. */
static int vpu_start(uint32_t ctrl) {
    const uint32_t *r = s5l.vpu;
    struct vpu_job j = {
        .mb_w = (int)(r[0xe0u / 4u] & 0xffu), .mb_h = (int)(r[0xe0u / 4u] >> 8 & 0xffu),
        .y_stride = (int)(r[0xe4u / 4u] & 0xffffu), .c_stride = (int)(r[0xe4u / 4u] >> 16),
        .n_slices = (int)(ctrl >> 16 & 0x7ffu),
    };
    const uint8_t *desc;

    if (!j.mb_w || !j.mb_h || j.y_stride < j.mb_w * 16 || j.c_stride < j.mb_w * 8 ||
        j.n_slices < 1 || j.n_slices > VPU_MAX_SLICES)
        return -1;
    j.out[0] = vpu_planes_at(r + 0xccu / 4u, &j);
    if (r[0x12cu / 4u] == 1u) j.out[1] = vpu_planes_at(r + 0x120u / 4u, &j);
    desc = s5l8702_ram_ptr(r[0xdcu / 4u] & 0x0fffffffu, (uint32_t)j.n_slices * 32u);
    if (!j.out[0].y || !desc) return -1;
    /* Entries past the list hold old addresses: any picture will do there. */
    for (int i = 0; i < VPU_MAX_REFS; i++) {
        j.ref[i] = vpu_planes_at(r + 3 * i, &j);
        if (!j.ref[i].y) j.ref[i] = i ? j.ref[0] : j.out[0];
    }
    for (int i = 0; i < j.n_slices; i++) {
        uint32_t w[8];
        memcpy(w, desc + 32 * i, sizeof w);
        if (w[6] <= w[4] / 8u) return -1;
        j.slice[i] = (struct vpu_slice){
            .data = s5l8702_ram_ptr((w[5] & 0x0fffffffu) + w[4] / 8u, w[6] - w[4] / 8u),
            .len = w[6] - w[4] / 8u, .bit = w[4] & 7u, .w0 = w[0], .w1 = w[1],
        };
        if (!j.slice[i].data) return -1;
    }
    return vpu_submit(&j);
}

/* The block has finished its picture: status (bit 0: decoded) and interrupt 35. */
static void vpu_raise(uint32_t status) {
    s5l.vpu[0xf0u / 4u] = status;
    s5l.vpu[0xf4u / 4u] = 0u;
    if (s5l.edgeic[1] & (1u << IRQ_VPU)) s5l.vic_raw[1] |= 1u << IRQ_VPU;
    vic_update_levels();
}

/* Count of jobs the guest has posted to the audio DSP; the movie player
 * stops posting while its Play/Pause key has paused the film. */
static uint64_t g_dsp_jobs;
uint64_t s5l8702_dsp_jobs(void) {
    return g_dsp_jobs;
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
        if (next)
            wheel_cancel_input();
        s5l.pmu[0x85] |= 0x02u;
        pmu_int_pin_update();
        hold_export(next);
    }
}

int s5l8702_hold_on(void) {
    return s5l.hold_on;
}

/* Persist the host clock to the hardware RTC without delaying the guest's
 * USB transfer: double-fork so no zombie is left and the runner keeps
 * servicing SCSI while hwclock runs. */
void host_clock_save_rtc(void) {
    pid_t p = fork();
    if (p == 0) {
        setsid();
        pid_t q = fork();
        if (q == 0) {
            cloexec_from(3);   /* see host_time_sync_request */
            execl("/sbin/hwclock", "hwclock", "-w", "-u", (char *)NULL);
            execl("/usr/sbin/hwclock", "hwclock", "-w", "-u", (char *)NULL);
            _exit(0);
        }
        _exit(0);
    }
    if (p > 0) {
        int st;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) { }
    }
}

/* Ask the network time helper to resync after an iTunes clock set. Fresh
 * BusyBox ntpd steps at once from its first reply; double-fork so the USB
 * transfer is not delayed and no zombie is left. */
void host_time_sync_request(void) {
    if (access("/usr/bin/iridium-time-sync", X_OK) != 0)
        return;
    pid_t p = fork();
    if (p == 0) {
        setsid();
        pid_t q = fork();
        if (q == 0) {
            /* The helper restarts ntpd, a daemon that outlives the runner.
             * Every descriptor the runner holds (disk, frame FIFO, raw
             * gadget) would otherwise pass into it and stay open after the
             * runner exits: on 2026-12-21 an ntpd started this way kept a
             * bound raw gadget and blocked the guest's USB for over an hour.
             * Mark everything above stderr close-on-exec in each child. */
            cloexec_from(3);
            execl("/usr/bin/iridium-time-sync", "iridium-time-sync", (char *)NULL);
            execl("/bin/sh", "sh", "/usr/bin/iridium-time-sync", (char *)NULL);
            _exit(0);
        }
        _exit(0);
    }
    if (p > 0) {
        int st;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) { }
    }
}

int s5l8702_clock_from_write_buffer(const uint8_t payload[12]) {
    time_t epoch = 0;
    if (!host_clock_from_write_buffer(payload, &epoch))
        return 0;
    struct timespec ts = { .tv_sec = epoch, .tv_nsec = 0 };
    if (clock_settime(CLOCK_REALTIME, &ts) != 0) {
        fprintf(stderr, "s5l8702: could not set the host clock from iTunes: %s\n", strerror(errno));
        return 0;
    }
    unsigned year = ((unsigned)payload[0] << 8) | payload[1];
    unsigned doy = ((unsigned)payload[2] << 8) | payload[3];
    fprintf(stderr, "s5l8702: host clock set from iTunes WRITE BUFFER: %04u doy %u %02u:%02u:%02u offset %+d qh DST %u -> UTC %lld\n",
            year, doy, payload[5], payload[6], payload[7], (int)(int8_t)payload[4],
            payload[8], (long long)epoch);
    host_clock_save_rtc();
    host_time_sync_request();
    return 1;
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
    fprintf(stderr, " dspjobs=%llu", (unsigned long long)g_dsp_jobs);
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
    uint32_t vt_old = (off == 0x010 || off == 0x014) ? v->intenable
                      : (off == 0x018 || off == 0x01c) ? v->softint : 0;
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
    if (vtrace_enabled() && (off == 0x010 || off == 0x014 || off == 0x018 || off == 0x01c)) {
        uint32_t vt_new = (off == 0x010 || off == 0x014) ? v->intenable : v->softint;
        if (vt_new != vt_old)
            fprintf(stderr, "vt: vic%d %s %08x -> %08x pc %08x t_us %llu\n", w,
                    (off == 0x010 || off == 0x014) ? "inten" : "softint", vt_old, vt_new,
                    dev_access_pc(), (unsigned long long)cpu_guest_time_us());
    }
    vic_update_levels();
}

/* ---------- CP15 (ARM926EJ-S) ---------- */

/* Program code the guest has written since its last instruction-cache
 * invalidation: address ranges in 32-byte lines. The host's instruction fetch
 * does not see new code before its data-cache lines are cleaned and its
 * instruction cache is invalidated at the address the code runs from. Without
 * that, a new extension, hook or game can run stale words, which shows only on
 * the player: a computer's translator reads guest code as data. */
#define NEW_CODE_RANGES 16u
static struct { uint32_t lo, hi; } s_new_code[NEW_CODE_RANGES];
static unsigned s_new_codes;                    /* above NEW_CODE_RANGES: too many to list */

/* Note the cleaned line at mva; neighbouring lines grow one range. */
static void new_code_line(uint32_t mva) {
    uint32_t lo = mva & ~31u, hi = lo + 32u;
    unsigned n = s_new_codes;
    if (n > NEW_CODE_RANGES) return;
    if (n && lo >= s_new_code[n - 1u].lo && lo <= s_new_code[n - 1u].hi) {
        if (hi > s_new_code[n - 1u].hi) s_new_code[n - 1u].hi = hi;
        return;
    }
    if (n < NEW_CODE_RANGES) {
        s_new_code[n].lo = lo;
        s_new_code[n].hi = hi;
    }
    s_new_codes = n + 1u;
}

#if defined(__arm__) && !defined(VPOD_HOST_INTERP)
/* One kernel call per 64 KB, so an address without memory ends only its own. */
static void host_code_sync(uint32_t lo, uint32_t hi) {
    while (lo < hi) {
        uint32_t end = (lo | 0xffffu) + 1u;
        if (end > hi || end == 0u) end = hi;
        __builtin___clear_cache((char *)(uintptr_t)lo, (char *)(uintptr_t)end);
        lo = end;
    }
}

/* Synchronise the memory behind guest addresses lo..hi at every address the
 * guest can run it from: the cached window and the live sections for DRAM,
 * both windows for IRAM. lo..hi must be contiguous in memory. */
static void guest_code_sync(uint32_t lo, uint32_t hi) {
    const uint8_t *p = s5l8702_ram_ptr(lo, 4u);
    uint32_t len = hi - lo, off;
    if (!p) return;
    if (p >= s5l.iram && p < s5l.iram + S5L_IRAM_SIZE) {
        off = (uint32_t)(p - s5l.iram);
        host_code_sync(off, off + len);
        host_code_sync(S5L_IRAM_BASE + off, S5L_IRAM_BASE + off + len);
        return;
    }
    off = (uint32_t)(p - s5l.dram);
    host_code_sync(S5L_DRAM_BASE + off, S5L_DRAM_BASE + off + len);
    for (int i = 0; i < s5l.n_alias; i++) {
        uint32_t at = s5l.alias[i].pa - S5L_DRAM_BASE;
        uint32_t from = off > at ? off - at : 0u;
        uint32_t to = off + len - at < 0x100000u ? off + len - at : 0x100000u;
        if (s5l.alias[i].native && at < off + len && from < 0x100000u)
            host_code_sync(s5l.alias[i].va + from, s5l.alias[i].va + to);
    }
}
#endif

/* The guest invalidated its instruction cache. Hands the lines it cleaned to
 * the host; a guest that cleaned its whole data cache named no line, so all of
 * its memory is handed over. The first calls of each kind are logged with
 * their cost, because the whole-memory case is the expensive one. */
static void new_code_publish(void) {
#if defined(__arm__) && !defined(VPOD_HOST_INTERP)
    static unsigned lines_seen, all_seen;
    struct timespec a, b;
    int all = s_new_codes == 0u || s_new_codes > NEW_CODE_RANGES;
    clock_gettime(CLOCK_MONOTONIC, &a);
    if (all) {
        guest_code_sync(S5L_DRAM_BASE, S5L_DRAM_BASE + s5l.dram_size);
        guest_code_sync(S5L_IRAM_BASE, S5L_IRAM_BASE + S5L_IRAM_SIZE);
    } else {
        for (unsigned i = 0; i < s_new_codes; i++)
            for (uint32_t lo = s_new_code[i].lo, end; lo < s_new_code[i].hi; lo = end) {
                end = (lo | 0xfffffu) + 1u;     /* sections need not be neighbours in DRAM */
                if (end > s_new_code[i].hi || end == 0u) end = s_new_code[i].hi;
                guest_code_sync(lo, end);
            }
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    unsigned *seen = all ? &all_seen : &lines_seen;
    if (++*seen <= 6u || (*seen & (*seen - 1u)) == 0u)
        fprintf(stderr, "s5l8702: new guest code %s 0x%08x-0x%08x, %u us (time %u)\n",
                all ? "anywhere in" : "at", all ? S5L_DRAM_BASE : s_new_code[0].lo,
                all ? S5L_DRAM_BASE + s5l.dram_size : s_new_code[s_new_codes - 1u].hi,
                (unsigned)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000), *seen);
#endif
    s_new_codes = 0;
}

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
        if (!read && (arm_cleans_line(insn) || ((crm == 5u || crm == 7u) && op2 == 1u)))
            new_code_line(c->r[rt]);
        /* ARM926EJ-S ICache / unified cache invalidation: new code reaches the
         * host's instruction fetch, and stale translated blocks are discarded. */
        if (!read && (crm == 5u || crm == 7u)) {
            new_code_publish();
            jit_flush();
            return 1;
        }
        val = 0;
        handled = 1;
        break;
    case 8:
        /* TLB maintenance: a changed descriptor takes effect now. */
        if (!read && s5l.n_alias) mmu_section_revalidate();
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

/* TSTAT carries one status bit per timer E..H at bit 2 of each byte:
 * E = bit 10, F = bit 18, G = bit 26, H = bit 2. The guest's IRAM timer
 * dispatcher (0x22002608) tests exactly these bits; the old 24/16/8/0
 * mapping left the runner's status bit set after the guest cleared the bit
 * it expected, so IRQ_TIMER_EFGH stayed asserted and the guest wedged in an
 * interrupt storm. */
static uint32_t timer_tstat_bit(int ch) {
    static const uint32_t bits[4] = { 1u << 10, 1u << 18, 1u << 26, 1u << 2 };
    return bits[(ch - 4) & 3];
}

static void timer_recompute_irq(void) {
    int abcd = 0, efgh = 0;
    for (int i = 0; i < 8; i++) {
        uint32_t con = s5l.tim[i].con;
        uint32_t st = (i < 4) ? ((con >> 16) & 7u)
                              : ((s5l.tstat & timer_tstat_bit(i)) ? 1u : 0u);
        uint32_t en = con & ((1u << 12) | (1u << 13) | (1u << 14));
        if (en && st) {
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
        if (ch < 4) {
            /* Match status bits 16/17/18 correspond to the three handler
             * enables 12/13/14. Set the bit for each enabled handler so the
             * guest dispatcher calls the handler the firmware registered. */
            if (t->con & (1u << 12)) t->con |= (1u << 16);
            if (t->con & (1u << 13)) t->con |= (1u << 17);
            if (t->con & (1u << 14)) t->con |= (1u << 18);
        } else {
            s5l.tstat |= timer_tstat_bit(ch);
        }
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
        if (ch == 0 && (val & 1u) && (t->con & (1u << 4)) &&
            ((s5l.gpio[0] >> 24) == 0x53u)) {
            static uint64_t last_piezo_us;
            uint64_t hnow = wheel_host_us();
            if (hnow - last_piezo_us >= 25000ull) {
                last_piezo_us = hnow;
                /* Timer A piezo: pitch = clock / ((PRE + 1) * period). The
                 * stock trace has ECLK/4, PRE=29, DATA1=80 -> 1250 Hz. */
                uint64_t clk_hz, div;
                timer_rate(t, &clk_hz, &div);
                uint32_t period = t->data1 ? t->data1 : t->data0;
                uint64_t hz = 0;
                if (period && div) hz = clk_hz / (div * (uint64_t)period);
                if (hz < 1) hz = 1;
                if (hz > 65535) hz = 65535;
                mach_click_tone((uint32_t)hz, 0);
            }
        }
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
 * 24-bit RGB background colour programmed in DISP+0x024.
 *
 * The retail OS programs white (0x00FFFFFF) and relies on its background
 * bitmap to cover it. While that bitmap loads, the white shows through as a
 * flash. The stock backdrop is the Classic dark blue-grey gradient, so use it
 * in place of white; any other programmed colour is honoured as written. */
static void disp_fill_bg(uint16_t *composed, uint32_t bg24) {
    if ((bg24 & 0x00ffffffu) == 0x00ffffffu) {
        static uint16_t grad_lut[PANEL_H];
        static int grad_init = 0;
        if (!grad_init) {
            static const int top[3] = { 0x28, 0x2c, 0x30 };  /* #282c30 */
            static const int bottom[3] = { 0x0a, 0x0b, 0x0c }; /* #0a0b0c */
            for (uint32_t y = 0; y < PANEL_H; y++) {
                uint32_t t = y * 255u / (PANEL_H - 1u);
                uint32_t c[3];
                for (int i = 0; i < 3; i++)
                    c[i] = (uint32_t)((top[i] * (255u - t) + bottom[i] * t + 127u) / 255u);
                grad_lut[y] = (uint16_t)(((c[0] & 0xf8u) << 8) |
                                         ((c[1] & 0xfcu) << 3) |
                                         (c[2] >> 3));
            }
            grad_init = 1;
        }
        for (uint32_t y = 0; y < PANEL_H; y++) {
            uint16_t px = grad_lut[y];
            uint16_t *row = composed + y * PANEL_W;
#ifdef __ARM_NEON
            uint16x8_t vpx = vdupq_n_u16(px);
            for (uint32_t x = 0; x < PANEL_W; x += 8)
                vst1q_u16(row + x, vpx);
#else
            uint32_t px32 = (uint32_t)px | ((uint32_t)px << 16);
            uint32_t *w = (uint32_t *)row;
            for (uint32_t x = 0; x < PANEL_W / 2u; x++)
                w[x] = px32;
#endif
        }
        return;
    }
    uint16_t bg565 = (uint16_t)((((bg24 >> 16) & 0xf8u) << 8) |
                                (((bg24 >> 8) & 0xfcu) << 3) |
                                ((bg24 & 0xf8u) >> 3));
#ifdef __ARM_NEON
    uint16x8_t vbg = vdupq_n_u16(bg565);
    for (uint32_t i = 0; i < PANEL_W * PANEL_H; i += 8)
        vst1q_u16(composed + i, vbg);
#else
    uint32_t bg32 = (uint32_t)bg565 | ((uint32_t)bg565 << 16);
    uint32_t *w = (uint32_t *)composed;
    size_t nwords = (size_t)PANEL_W * PANEL_H / 2u;
    for (size_t i = 0; i < nwords; i++)
        w[i] = bg32;
#endif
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

    if (fmt >= 8u) return;      /* planar YUV: disp_video_blit owns it */
    if (!src_a || w <= 0 || h <= 0) return;
    if ((bmode == DISP_BLEND_GLOBAL || bmode == DISP_BLEND_BOTH) && galpha == 0u) return;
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
        int32_t i = 0;

        /* Fast opaque copy for RGB565 (formats 2/3 and default 16bpp). */
        if ((fmt != 4u && fmt != 5u && bpp == 2u) &&
            (bmode == DISP_BLEND_OPAQUE || bmode == DISP_BLEND_PIXEL)) {
            memcpy(dst, row, (size_t)span * 2u);
            continue;
        }
#ifdef __ARM_NEON
        if (bpp == 2u && fmt != 4u && fmt != 5u && bmode == DISP_BLEND_GLOBAL) {
            uint32_t a_eff_s = galpha + (galpha >> 7);
            uint16x8_t va = vdupq_n_u16((uint16_t)a_eff_s);
            uint16x8_t via = vdupq_n_u16((uint16_t)(256u - a_eff_s));
            uint16x8_t vhalf = vdupq_n_u16(128u);
            uint16x8_t m5 = vdupq_n_u16(0x1fu);
            uint16x8_t m6 = vdupq_n_u16(0x3fu);
            for (; i + 8 <= span; i += 8) {
                uint16x8_t sp = vreinterpretq_u16_u8(vld1q_u8(row + (uint32_t)i * 2u));
                uint16x8_t dp = vreinterpretq_u16_u8(vld1q_u8((const uint8_t *)(dst + i)));
                uint16x8_t sr5 = vshrq_n_u16(sp, 11);
                uint16x8_t sg6 = vandq_u16(vshrq_n_u16(sp, 5), m6);
                uint16x8_t sb5 = vandq_u16(sp, m5);
                uint16x8_t dr5 = vshrq_n_u16(dp, 11);
                uint16x8_t dg6 = vandq_u16(vshrq_n_u16(dp, 5), m6);
                uint16x8_t db5 = vandq_u16(dp, m5);
                uint16x8_t r5 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sr5, va), vmulq_u16(dr5, via)), vhalf), 8);
                uint16x8_t g6 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sg6, va), vmulq_u16(dg6, via)), vhalf), 8);
                uint16x8_t b5 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sb5, va), vmulq_u16(db5, via)), vhalf), 8);
                vst1q_u8((uint8_t *)(dst + i),
                         vreinterpretq_u8_u16(vorrq_u16(vorrq_u16(vshlq_n_u16(r5, 11), vshlq_n_u16(g6, 5)), b5)));
            }
        } else if (bpp == 4u && (bmode == DISP_BLEND_OPAQUE || (fmt == 6u && bmode == DISP_BLEND_PIXEL))) {
            for (; i + 8 <= span; i += 8) {
                uint8x8x4_t v = vld4_u8(row + (uint32_t)i * 4u);
                uint16x8_t r = vshlq_n_u16(vmovl_u8(vshr_n_u8(v.val[2], 3)), 11);
                uint16x8_t g = vshlq_n_u16(vmovl_u8(vshr_n_u8(v.val[1], 2)), 5);
                uint16x8_t b5 = vmovl_u8(vshr_n_u8(v.val[0], 3));
                vst1q_u8((uint8_t *)(dst + i), vreinterpretq_u8_u16(vorrq_u16(vorrq_u16(r, g), b5)));
            }
        } else if (bpp == 4u) {
            uint16x8_t vga = vdupq_n_u16((uint16_t)(galpha + (galpha >> 7)));
            uint16x8_t v256 = vdupq_n_u16(256u);
            uint16x8_t vhalf = vdupq_n_u16(128u);
            uint16x8_t m5 = vdupq_n_u16(0x1fu);
            uint16x8_t m6 = vdupq_n_u16(0x3fu);
            for (; i + 8 <= span; i += 8) {
                uint8x8x4_t v = vld4_u8(row + (uint32_t)i * 4u);
                uint16x8_t eff;
                if (bmode == DISP_BLEND_GLOBAL) {
                    eff = vdupq_n_u16((uint16_t)galpha);
                } else {
                    uint16x8_t pa16 = (fmt == 7u) ? vmovl_u8(v.val[3]) : vdupq_n_u16(255u);
                    eff = (bmode == DISP_BLEND_BOTH) ? vshrq_n_u16(vmulq_u16(pa16, vga), 8) : pa16;
                }
                uint16x8_t a_eff = vaddq_u16(eff, vshrq_n_u16(eff, 7));
                uint16x8_t ia = vsubq_u16(v256, a_eff);
                uint16x8_t dp = vreinterpretq_u16_u8(vld1q_u8((const uint8_t *)(dst + i)));
                uint16x8_t sr5 = vmovl_u8(vshr_n_u8(v.val[2], 3));
                uint16x8_t sg6 = vmovl_u8(vshr_n_u8(v.val[1], 2));
                uint16x8_t sb5 = vmovl_u8(vshr_n_u8(v.val[0], 3));
                uint16x8_t dr5 = vshrq_n_u16(dp, 11);
                uint16x8_t dg6 = vandq_u16(vshrq_n_u16(dp, 5), m6);
                uint16x8_t db5 = vandq_u16(dp, m5);
                uint16x8_t r5 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sr5, a_eff), vmulq_u16(dr5, ia)), vhalf), 8);
                uint16x8_t g6 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sg6, a_eff), vmulq_u16(dg6, ia)), vhalf), 8);
                uint16x8_t b5 = vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(sb5, a_eff), vmulq_u16(db5, ia)), vhalf), 8);
                vst1q_u8((uint8_t *)(dst + i),
                         vreinterpretq_u8_u16(vorrq_u16(vorrq_u16(vshlq_n_u16(r5, 11), vshlq_n_u16(g6, 5)), b5)));
            }
        }
#endif
        for (; i < span; i++) {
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

/* The Classic video layer. A layer descriptor whose format is 8..10 selects the
 * planar source at DISP+0x038 (Y), +0x03C (U), +0x040 (V), written together by
 * the firmware's blit at 0x081276dc. Everything below is read from that state;
 * the fallbacks are the source size when the planes are not one allocation and
 * the chroma layout when U and V are not adjacent. The format code then picks
 * 4:2:0/4:2:2/4:4:4 until a trace of the case-5 format argument settles it. */
struct disp_video {
    int valid, fmt, sx, sy, sw, sh, rw, rh, dw, dh, dx, dy, cw, ch;
    int y_stride, uv_stride, sub;
    uint32_t y, u, v;
};

/* Hardware Z-order permutation table selected by DISP+0x0D4[2:0] (6 valid
 * entries). Each entry orders groups back-to-front: 0 = UI0 (0x058),
 * 1 = UI1..4 (0x070..0x0B8), 2 = video layer (0x038). */
static const uint8_t disp_stage_map[6][3] = {
    { 1, 2, 0 }, { 2, 1, 0 }, { 0, 2, 1 },
    { 2, 0, 1 }, { 0, 1, 2 }, { 1, 0, 2 },
};

static int disp_stage_for_group(int grp) {
    uint32_t zi = s5l.disp_reg[0x0D4 / 4] & 7u;
    if (zi >= 6u) zi = 0u;
    for (int s = 0; s < 3; s++)
        if (disp_stage_map[zi][s] == grp) return s;
    return -1;
}

/* A stage whose blend function discards the source (or whose global alpha is
 * zero) does not show the group at all, so its video plane must not count as
 * active and must not receive or expose host frames. */
static int disp_stage_hidden(uint32_t blend) {
    if (blend == 0u) return 0;
    uint32_t src_f = (blend >> 28) & 0xfu;
    uint32_t dst_f = (blend >> 12) & 0xfu;
    uint32_t galpha = blend & 0xffu;
    if (src_f == 0u && dst_f == 1u) return 1;
    if ((src_f == 9u && dst_f == 8u) || (src_f == 11u && dst_f == 10u))
        if (galpha == 0u) return 1;
    return 0;
}

/* Host-written frame validity for the current plane signature. While a host
 * decoder owns the video plane, the guest's own YUV buffer contents are not
 * trusted: the guest reuses those buffers for menu backdrops and Ken Burns
 * art, and showing them full-screen before the decoder's first frame is the
 * rainbow/stale-picture bug. Only a frame written to this exact signature is
 * composed; when no decoder is active the guest plane composes normally. */
static int disp_video_host_active, disp_video_host_valid;
static struct disp_video disp_video_host_sig;
/* Last decoded planar YUV frame for the movie plane. A seek reallocates or
 * double-buffers the guest's plane with the same layout; writing this frame
 * into the new buffer at once keeps the old picture up while the restarted
 * helper decodes its first frame, instead of the guest's cleared buffer
 * showing green/black for the gap. Freed when the decoder releases the plane. */
static uint8_t *disp_host_frame;
static int disp_host_frame_w, disp_host_frame_h;

/* Source dimensions are not in the layer descriptor: that word is the
 * destination size. While Y, U and V are one allocation the source is
 * recoverable: U-Y is stride*height, and V-U is chroma_stride*chroma_height.
 * The candidate whose width matches the Y stride wins. Separate allocations
 * leave the frame size to the decoder, which DISP does not carry; then fall
 * back to 1:1 and make it exact with a trace of the scaler setup at
 * 0x08127d8c/0x08127e20 or the decoder's buffer handoff. */
static int disp_video_source(struct disp_video *v) {
    /* +0x02C carries the strides: low 16 = luma stride, high 16 = chroma
     * stride. When the firmware also sets the destination size (+0x054),
     * +0x030 (x0<<16|y0) and +0x034 (x1<<16|y1) carry the exact source
     * rectangle (0x0814f7ec), so never guess height from malloc gaps: separate
     * V/U/Y allocations produce bogus heights (60, 888, ~2100) that read heap
     * bytes into the backdrop. */
    uint32_t sr = s5l.disp_reg[0x02c / 4];
    int ys = (int)(sr & 0xffffu);
    int uvs = (int)((sr >> 16) & 0xffffu);
    if (ys <= 0) ys = v->y_stride;
    if (uvs <= 0) uvs = v->uv_stride;
    if (ys <= 0) return 0;

    if (sr != 0u && uvs > 0 && s5l.disp_reg[0x054 / 4] != 0u) {
        uint32_t r0 = s5l.disp_reg[0x030 / 4];
        uint32_t r1 = s5l.disp_reg[0x034 / 4];
        int sx0 = (int16_t)(r0 >> 16), sy0 = (int16_t)(r0 & 0xffffu);
        int sx1 = (int16_t)(r1 >> 16), sy1 = (int16_t)(r1 & 0xffffu);
        int w = sx1 - sx0, h = sy1 - sy0;
        if (sx0 >= 0 && sy0 >= 0 && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
            if (sx0 + w > ys) w = ys - sx0;
            if (w <= 0) return 0;
            /* The buffer the decoder fills is the whole luma plane, not the
             * display window. A movie (320x240, 4:3 SAR) asks DISP to show
             * source x=40..280 scaled to 320 wide; the host frame still goes
             * into the full 320-wide plane, and only the blit crops. */
            v->sw = ys;
            v->sh = sy0 + h;
            if (v->sh < v->dh) v->sh = v->dh;
            v->sx = sx0; v->sy = sy0;
            v->rw = w; v->rh = h;
            v->sub = 420;
            v->y_stride = ys; v->uv_stride = uvs;
            return 1;
        }
        uint32_t sc = s5l.disp_reg[0x04c / 4];
        int hsc = (int)((sc >> 16) & 0xffffu), vsc = (int)(sc & 0xffffu);
        if (hsc > 0 && vsc > 0 && v->dw > 0 && v->dh > 0) {
            w = (int)(((uint64_t)(uint32_t)v->dw * (uint32_t)hsc + 2048u) >> 12);
            h = (int)(((uint64_t)(uint32_t)v->dh * (uint32_t)vsc + 2048u) >> 12);
            if (w > ys) w = ys;
            if (w > 0 && h > 0 && w <= 4096 && h <= 4096) {
                v->sw = w; v->sh = h; v->rw = w; v->rh = h;
                v->sub = 420;
                v->y_stride = ys; v->uv_stride = uvs;
                return 1;
            }
        }
    }

    /* Find the gap between Y and U (the luma allocation) and between the two
     * chroma planes. The measured format-8 layout is V < U < Y, each chroma
     * plane followed by an 8-byte header; the older layout is Y < U < V. */
    uint32_t ygap = (v->u > v->y) ? v->u - v->y : (v->y > v->u ? v->y - v->u : 0);
    uint32_t gap = (v->u > v->v) ? v->u - v->v : (v->v > v->u ? v->v - v->u : 0);
    int h = 0;
    if (uvs > 0 && gap > 0) {
        if (gap > 8u && (gap - 8u) % (uint32_t)uvs == 0u)
            h = (int)((gap - 8u) / (uint32_t)uvs) * 2;
        else if (gap % (uint32_t)uvs == 0u)
            h = (int)(gap / (uint32_t)uvs) * 2;
    }
    if (h <= 0 && ygap > 0) {
        if (ygap % (uint32_t)ys == 0u)
            h = (int)(ygap / (uint32_t)ys);
        else if (ygap > 8u && (ygap - 8u) % (uint32_t)ys == 0u)
            h = (int)((ygap - 8u) / (uint32_t)ys);
    }
    if (h <= 0 || h > 4096) h = v->dh;
    if (h <= 0 || h > 4096) return 0;
    if (uvs <= 0 && gap > 0) {
        int chh = (h + 1) / 2;
        if (chh > 0 && gap % (uint32_t)chh == 0u)
            uvs = (int)(gap / (uint32_t)chh);
        else if (chh > 0 && gap > 8u && (gap - 8u) % (uint32_t)chh == 0u)
            uvs = (int)((gap - 8u) / (uint32_t)chh);
    }
    if (uvs <= 0) return 0;
    int w = uvs * 2;                /* 4:2:0 chroma stride is half the width */
    if (w > ys) w = ys;             /* a padded luma stride may exceed width */
    if (w <= 0 || w > 4096) return 0;
    v->sw = w; v->sh = h; v->rw = w; v->rh = h;
    v->sub = 420;
    v->y_stride = ys; v->uv_stride = uvs;
    return 1;
}

static int disp_video_find_mode(struct disp_video *v, int ignore_stage) {
    memset(v, 0, sizeof *v);
    uint32_t ctl = s5l.disp_reg[0x008 / 4];
    uint32_t py = s5l.disp_reg[0x038 / 4];
    uint32_t pu = s5l.disp_reg[0x03c / 4];
    uint32_t pv = s5l.disp_reg[0x040 / 4];
    uint32_t pv2 = s5l.disp_reg[0x044 / 4];
    /* Format 8 (the transition/backdrop path) leaves +0x040 zero and puts V
     * at +0x044. Format 10 puts V at +0x040. */
    if (!pv && pv2) pv = pv2;
    if (!py || !pu || !pv) return 0;
    /* Rotated video has no measured mapping yet; leave the direct path intact. */
    if (s5l.disp_reg[0x3ac / 4] & 1u) return 0;
    int vstage = disp_stage_for_group(2);
    if (!ignore_stage && vstage >= 0 &&
        disp_stage_hidden(s5l.disp_reg[(0x0D8u + (uint32_t)vstage * 8u) / 4u]))
        return 0;

    /* Destination size and offset. +0x054 is (width<<16)|height and +0x050 is
     * (x | y<<16) for the measured format-8 path; +0x030/+0x034 carry the
     * same rectangle as (x<<16)|y and (x<<16)|y. +0x04C is a fixed scaler
     * word (0x10001000), not a size. */
    uint32_t clip = s5l.disp_reg[0x054 / 4];
    int cw = (int16_t)(clip >> 16);
    int ch = (int16_t)(clip & 0xffffu);
    uint32_t offw = s5l.disp_reg[0x050 / 4];
    int ox = (int16_t)(offw & 0xffffu);
    int oy = (int16_t)(offw >> 16);
    uint32_t rect0 = s5l.disp_reg[0x030 / 4];
    uint32_t rect1 = s5l.disp_reg[0x034 / 4];
    int r0x = (int16_t)(rect0 >> 16), r0y = (int16_t)(rect0 & 0xffffu);
    int r1x = (int16_t)(rect1 >> 16), r1y = (int16_t)(rect1 & 0xffffu);
    int dw = cw, dh = ch;
    if (dw <= 0 || dh <= 0) {
        if (r1x > r0x && r1y > r0y) {
            dw = r1x - r0x; dh = r1y - r0y;
            ox = r0x; oy = r0y;
        } else {
            uint32_t ds = s5l.disp_reg[0x04c / 4];
            int dsw = (int16_t)(ds & 0xffffu);
            int dsh = (int16_t)(ds >> 16);
            if (dsw > 0 && dsh > 0 && dsw <= 4096 && dsh <= 4096) {
                dw = dsw; dh = dsh;
            }
        }
    }
    if (dw <= 0 || dh <= 0) return 0;

    /* Layer descriptors with format 8..10 are the other video path. */
    for (int k = 0; k < 5; k++) {
        if (k < 3 && !(ctl & (1u << (unsigned)(6 - k)))) continue;
        uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
        uint32_t sizew = s5l.disp_reg[b + 3];
        uint32_t fmt = (s5l.disp_reg[b + 1] >> 8) & 0xffu;
        int lw = (int16_t)(sizew >> 16);
        int lh = (int16_t)(sizew & 0xffffu);
        if (fmt < 8u || fmt > 10u || lw <= 0 || lh <= 0) continue;
        int stride = (int)s5l.disp_reg[b + 0];
        if (stride <= 0) stride = lw;
        uint32_t posw = s5l.disp_reg[b + 5];
        v->y = py; v->u = pu; v->v = pv;
        v->fmt = (int)fmt; v->y_stride = stride;
        v->dw = lw; v->dh = lh;
        v->dx = (int16_t)(posw >> 16);
        v->dy = (int16_t)(posw & 0xffffu);
        /* +0x054 crops the scaled picture without rescaling it. */
        int clipw = (int16_t)(s5l.disp_reg[0x054 / 4] >> 16);
        int cliph = (int16_t)(s5l.disp_reg[0x054 / 4] & 0xffffu);
        v->cw = (clipw > 0 && clipw < lw) ? clipw : lw;
        v->ch = (cliph > 0 && cliph < lh) ? cliph : lh;
        if (!disp_video_source(v)) {
            v->sw = v->rw = lw > stride ? stride : lw;
            v->sh = v->rh = lh;
            v->sub = (fmt == 9u) ? 422 : (fmt == 10u) ? 444 : 420;
            v->uv_stride = (v->sub == 444) ? v->sw : (v->sw + 1) / 2;
        }
        v->valid = 1;
        return 1;
    }

    /* No format-8/9/10 layer descriptor: the video layer is the separate
     * backdrop plane enabled by ctl bit 7. A zero control word is the legacy
     * three-plane fallback (Y/U/V + +0x04C); a non-video layer gate without
     * bit 7 means the backdrop plane is off even if its registers still hold
     * an old pointer. */
    if (!(ctl & 0x80u) && (ctl & 0x7fu)) return 0;
    v->y = py; v->u = pu; v->v = pv;
    v->fmt = 8;
    v->dw = dw; v->dh = dh;
    v->dx = ox; v->dy = oy;
    v->cw = dw; v->ch = dh;
    if (!disp_video_source(v)) {
        v->sw = v->rw = dw; v->sh = v->rh = dh;
        v->sub = 420;
        v->y_stride = dw;
        v->uv_stride = (dw + 1) / 2;
    }
    v->valid = 1;
    return 1;
}

static int disp_video_find(struct disp_video *v) {
    return disp_video_find_mode(v, 0);
}

/* Frame validity is tied to the buffer and layout, not to destination/clip
 * geometry: moving or cropping the same decoded picture keeps the frame. */
static int disp_video_same(const struct disp_video *a, const struct disp_video *b) {
    return a->fmt == b->fmt && a->sw == b->sw && a->sh == b->sh &&
           a->y_stride == b->y_stride && a->uv_stride == b->uv_stride &&
           a->sub == b->sub && a->y == b->y && a->u == b->u && a->v == b->v;
}

/* The same movie layout on new buffers. The movie player reallocates or
 * double-buffers its planar YUV buffer when it restarts or seeks; that keeps
 * the picture valid and only moves where host frames must be written. */
static int disp_video_same_layout(const struct disp_video *a, const struct disp_video *b) {
    return a->fmt == b->fmt && a->sw == b->sw && a->sh == b->sh &&
           a->y_stride == b->y_stride && a->uv_stride == b->uv_stride &&
           a->sub == b->sub;
}

/* Refill a moved movie plane with the last host frame when the guest moved to
 * a new buffer with the same layout (seek / double-buffer flip). The picture
 * stays valid until the restarted decoder writes its next frame; a different
 * layout is the guest leaving the player and is never written. */
static void disp_video_restore_held(void) {
    if (!disp_video_host_active || !disp_video_host_valid || !disp_host_frame ||
        disp_host_frame_w <= 0 || disp_host_frame_h <= 0)
        return;
    struct disp_video v;
    if (!disp_video_find(&v)) return;
    if (disp_video_same(&v, &disp_video_host_sig)) return;
    if (!disp_video_same_layout(&v, &disp_video_host_sig)) return;
    int uh = (v.sub == 420) ? (v.sh + 1) / 2 : v.sh;
    uint8_t *yp = s5l8702_ram_ptr(v.y, (uint32_t)(v.y_stride * v.sh));
    uint8_t *up = s5l8702_ram_ptr(v.u, (uint32_t)(v.uv_stride * uh));
    uint8_t *vp = s5l8702_ram_ptr(v.v, (uint32_t)(v.uv_stride * uh));
    if (!yp || !up || !vp) return;
    struct s5l_video_plane p;
    p.y = yp; p.u = up; p.v = vp;
    p.width = v.sw; p.height = v.sh;
    p.y_stride = v.y_stride; p.uv_stride = v.uv_stride;
    p.subsample = v.sub; p.format = v.fmt;
    s5l8702_yuv420_to_plane(&p, disp_host_frame, disp_host_frame_w, disp_host_frame_h);
    disp_video_host_sig = v;
    disp_video_host_valid = 1;
}

static int disp_video_visible_find(struct disp_video *v) {
    if (!disp_video_find(v)) return 0;
    if (disp_video_host_active &&
        (!disp_video_host_valid || !disp_video_same(v, &disp_video_host_sig))) {
        disp_video_restore_held();
        if (disp_video_host_valid && disp_video_same(v, &disp_video_host_sig))
            return 1;
        v->valid = 0;
        return 0;
    }
    return 1;
}

void s5l8702_video_set_decoder_active(int active) {
    active = active ? 1 : 0;
    if (active == disp_video_host_active) return;
    disp_video_host_active = active;
    disp_video_host_valid = 0;
    if (!active) {
        free(disp_host_frame);
        disp_host_frame = NULL;
        disp_host_frame_w = disp_host_frame_h = 0;
    }
}

int s5l8702_video_frame_valid(void) {
    if (!disp_video_host_active) return 1;
    disp_video_restore_held();
    struct disp_video v;
    if (!disp_video_find(&v)) return 0;
    return disp_video_host_valid && disp_video_same(&v, &disp_video_host_sig);
}

/* 1 when the guest still programs the movie plane layout the host last wrote,
 * even if the Y/U/V addresses moved (seek / double-buffer). A layout change is
 * the guest leaving the movie for art or a menu. */
int s5l8702_video_layout_held(void) {
    if (!disp_video_host_active || !disp_video_host_valid) return 0;
    struct disp_video v;
    if (!disp_video_find(&v)) return 0;
    return disp_video_same_layout(&v, &disp_video_host_sig);
}

/* BT.601 limited-range YUV to RGB565, the SD video matrix the firmware's
 * H.264 path uses. The per-pixel alpha is the stage's global alpha: planar YUV
 * has no alpha channel of its own. */
static void disp_video_blit(uint16_t *composed, const struct disp_video *v,
                            enum disp_blend_mode bmode, uint32_t galpha) {
    if (!v->valid || v->dw <= 0 || v->dh <= 0) return;
    int rw = v->rw > 0 ? v->rw : v->sw;
    int rh = v->rh > 0 ? v->rh : v->sh;
    int y_end = v->sy + rh;
    int uh = (v->sub == 420) ? (y_end + 1) / 2 : y_end;
    int uvsz = v->uv_stride * uh;
    const uint8_t *yp = s5l8702_ram_ptr(v->y, (uint32_t)(v->y_stride * y_end));
    const uint8_t *up = s5l8702_ram_ptr(v->u, (uint32_t)uvsz);
    const uint8_t *vp = s5l8702_ram_ptr(v->v, (uint32_t)uvsz);
    if (!yp || !up || !vp) return;

    int eff_a = 255;
    if (bmode == DISP_BLEND_GLOBAL || bmode == DISP_BLEND_BOTH) eff_a = (int)galpha;
    if (eff_a <= 0) return;

    int rx0 = v->dx < 0 ? 0 : v->dx;
    int ry0 = v->dy < 0 ? 0 : v->dy;
    int rx1 = v->dx + v->cw;
    int ry1 = v->dy + v->ch;
    if (rx1 > (int)PANEL_W) rx1 = (int)PANEL_W;
    if (ry1 > (int)PANEL_H) ry1 = (int)PANEL_H;
    if (rx0 >= rx1 || ry0 >= ry1) return;

    int sx_tab[PANEL_W];
    int ux_tab[PANEL_W];
    int span = rx1 - rx0;
    int div_u = (v->sub == 444) ? 1 : 2;
    for (int i = 0; i < span; i++) {
        int sx = v->sx + (int)(((long long)(rx0 + i - v->dx) * rw) / v->dw);
        sx_tab[i] = sx;
        ux_tab[i] = sx / div_u;
    }

    int can_neon_1to1 = (v->sx == 0 && rw == v->dw && v->sub == 420 && eff_a >= 255 && ((rx0 - v->dx) & 1) == 0);
    (void)can_neon_1to1;

    for (int dy = ry0; dy < ry1; dy++) {
        int sy = v->sy + (int)(((long long)(dy - v->dy) * rh) / v->dh);
        int uy = sy / (v->sub == 420 ? 2 : 1);
        const uint8_t *yrow = yp + sy * v->y_stride;
        const uint8_t *urow = up + uy * v->uv_stride;
        const uint8_t *vrow = vp + uy * v->uv_stride;
        uint16_t *dst = composed + (uint32_t)dy * PANEL_W + (uint32_t)rx0;
        int i = 0;
#ifdef __ARM_NEON
        if (can_neon_1to1) {
            int sx0 = rx0 - v->dx;
            int ux0 = sx0 >> 1;
            int32x4_t v16 = vdupq_n_s32(16);
            int32x4_t v128 = vdupq_n_s32(128);
            int32x4_t v0 = vdupq_n_s32(0);
            int32x4_t v255 = vdupq_n_s32(255);
            for (; i + 4 <= span; i += 4) {
                const uint8_t *ys = yrow + sx0 + i;
                int ux = ux0 + (i >> 1);
                int32_t u0 = (int32_t)urow[ux] - 128, u1 = (int32_t)urow[ux + 1] - 128;
                int32_t v0s = (int32_t)vrow[ux] - 128, v1s = (int32_t)vrow[ux + 1] - 128;
                int32_t c_arr[4] = { (int32_t)ys[0], (int32_t)ys[1], (int32_t)ys[2], (int32_t)ys[3] };
                int32_t d_arr[4] = { u0, u0, u1, u1 };
                int32_t e_arr[4] = { v0s, v0s, v1s, v1s };
                int32x4_t c = vsubq_s32(vld1q_s32(c_arr), v16);
                int32x4_t d = vld1q_s32(d_arr);
                int32x4_t e = vld1q_s32(e_arr);
                int32x4_t y298 = vaddq_s32(vmulq_n_s32(c, 298), v128);
                int32x4_t r = vshrq_n_s32(vaddq_s32(y298, vmulq_n_s32(e, 409)), 8);
                int32x4_t g = vshrq_n_s32(vsubq_s32(vsubq_s32(y298, vmulq_n_s32(d, 100)), vmulq_n_s32(e, 208)), 8);
                int32x4_t b = vshrq_n_s32(vaddq_s32(y298, vmulq_n_s32(d, 516)), 8);
                r = vminq_s32(vmaxq_s32(r, v0), v255);
                g = vminq_s32(vmaxq_s32(g, v0), v255);
                b = vminq_s32(vmaxq_s32(b, v0), v255);
                int32x4_t px = vorrq_s32(vorrq_s32(vshlq_n_s32(vshrq_n_s32(r, 3), 11),
                                                   vshlq_n_s32(vshrq_n_s32(g, 2), 5)),
                                         vshrq_n_s32(b, 3));
                uint16x4_t px16 = vmovn_u32(vreinterpretq_u32_s32(px));
                vst1_u8((uint8_t *)(dst + i), vreinterpret_u8_u16(px16));
            }
        }
#endif
        for (; i < span; i++) {
            int c = (int)yrow[sx_tab[i]] - 16;
            int d = (int)urow[ux_tab[i]] - 128;
            int e = (int)vrow[ux_tab[i]] - 128;
            int r = (298 * c + 409 * e + 128) >> 8;
            int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
            int b = (298 * c + 516 * d + 128) >> 8;
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            uint32_t r5 = (uint32_t)r >> 3, g6 = (uint32_t)g >> 2, b5 = (uint32_t)b >> 3;
            uint16_t px = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
            dst[i] = (eff_a >= 255) ? px : disp_blend_rgb565(dst[i], r5, g6, b5, (uint32_t)eff_a);
        }
    }
}

int s5l8702_video_plane(struct s5l_video_plane *out) {
    struct disp_video v;
    if (!out || !disp_video_find(&v)) return 0;
    int uh = (v.sub == 420) ? (v.sh + 1) / 2 : v.sh;
    uint8_t *yp = s5l8702_ram_ptr(v.y, (uint32_t)(v.y_stride * v.sh));
    uint8_t *up = s5l8702_ram_ptr(v.u, (uint32_t)(v.uv_stride * uh));
    uint8_t *vp = s5l8702_ram_ptr(v.v, (uint32_t)(v.uv_stride * uh));
    if (!yp || !up || !vp) return 0;
    out->y = yp; out->u = up; out->v = vp;
    out->width = v.sw; out->height = v.sh;
    out->y_stride = v.y_stride; out->uv_stride = v.uv_stride;
    out->subsample = v.sub; out->format = v.fmt;
    return 1;
}

int s5l8702_video_write_rgb565(const uint8_t *rgb, int width, int height) {
    if (!s5l.enabled) return 0;
    struct disp_video v;
    if (!rgb || width <= 0 || height <= 0 || !disp_video_find(&v)) return -1;
    /* Once the decoder owns a plane, a changed plane signature is the guest
     * leaving the movie screen (menu backdrop, Ken Burns art). Never paint
     * movie frames into that buffer; tell the caller to stop the decoder.
     * A new buffer allocation with the same movie layout is a seek/restart:
     * follow it instead of rejecting every frame (which left the panel on the
     * guest's uninitialised YUV buffer, green or black). */
    if (disp_video_host_active && disp_video_host_valid &&
        !disp_video_same(&v, &disp_video_host_sig)) {
        if (!disp_video_same_layout(&v, &disp_video_host_sig))
            return -2;
        disp_video_host_sig = v;
    }
    int uh = (v.sub == 420) ? (v.sh + 1) / 2 : v.sh;
    uint8_t *yp = s5l8702_ram_ptr(v.y, (uint32_t)(v.y_stride * v.sh));
    uint8_t *up = s5l8702_ram_ptr(v.u, (uint32_t)(v.uv_stride * uh));
    uint8_t *vp = s5l8702_ram_ptr(v.v, (uint32_t)(v.uv_stride * uh));
    if (!yp || !up || !vp) return -1;
    struct s5l_video_plane p;
    p.y = yp; p.u = up; p.v = vp;
    p.width = v.sw; p.height = v.sh;
    p.y_stride = v.y_stride; p.uv_stride = v.uv_stride;
    p.subsample = v.sub; p.format = v.fmt;
    s5l8702_rgb565_to_plane(&p, rgb, width, height);
    disp_video_host_sig = v;
    disp_video_host_valid = 1;
    return 1;
}

/* The same sink for a planar YUV420 frame from the host decoder: the helper's
 * sws_scale already outputs Y/U/V, so this writes the guest's own plane with
 * no RGB565 colour round trip. Same return values as the RGB565 sink. */
int s5l8702_video_write_yuv(const uint8_t *yuv, int width, int height) {
    if (!s5l.enabled) return 0;
    struct disp_video v;
    if (!yuv || width <= 0 || height <= 0 || (width & 1) || (height & 1) ||
        !disp_video_find(&v))
        return -1;
    if (disp_video_host_active && disp_video_host_valid &&
        !disp_video_same(&v, &disp_video_host_sig)) {
        if (!disp_video_same_layout(&v, &disp_video_host_sig))
            return -2;
        disp_video_host_sig = v;
    }
    int uh = (v.sub == 420) ? (v.sh + 1) / 2 : v.sh;
    uint8_t *yp = s5l8702_ram_ptr(v.y, (uint32_t)(v.y_stride * v.sh));
    uint8_t *up = s5l8702_ram_ptr(v.u, (uint32_t)(v.uv_stride * uh));
    uint8_t *vp = s5l8702_ram_ptr(v.v, (uint32_t)(v.uv_stride * uh));
    if (!yp || !up || !vp) return -1;
    struct s5l_video_plane p;
    p.y = yp; p.u = up; p.v = vp;
    p.width = v.sw; p.height = v.sh;
    p.y_stride = v.y_stride; p.uv_stride = v.uv_stride;
    p.subsample = v.sub; p.format = v.fmt;
    s5l8702_yuv420_to_plane(&p, yuv, width, height);
    /* Remember this frame so a seek's plane move can keep the picture up. */
    if (disp_host_frame_w != width || disp_host_frame_h != height) {
        size_t n = (size_t)width * (size_t)height * 3u / 2u;
        uint8_t *nb = realloc(disp_host_frame, n);
        if (nb) {
            disp_host_frame = nb;
            disp_host_frame_w = width;
            disp_host_frame_h = height;
        } else {
            disp_host_frame_w = disp_host_frame_h = 0;
        }
    }
    if (disp_host_frame && disp_host_frame_w == width && disp_host_frame_h == height)
        memcpy(disp_host_frame, yuv, (size_t)width * (size_t)height * 3u / 2u);
    disp_video_host_sig = v;
    disp_video_host_valid = 1;
    return 1;
}

/* ---------- short deferral for a staged push backdrop ----------
 * RepriseOS starts a push transition before the destination screen's backdrop
 * is drawn (the Clocks world map: the incoming layer holds the header and
 * clock over a black body, and the map arrives 160-200 ms after the slide
 * ends). Hold the last finished frame only while that push is on screen, and
 * only for a short bounded window. Never hold a full-screen frame and never
 * replay a slide: both added hundreds of milliseconds to every menu and made
 * the About/backplane images look frozen or glitched. As soon as the
 * destination is painted, show the guest's own frame at once. */
#define DISP_DEFER_MAX_US   600000ull
#define DISP_DEFER_GRACE_US 250000ull

static struct {
    int holding;
    uint64_t hold_start_us;
    int push_ended;
    uint64_t grace_start_us;
} disp_defer;

static uint64_t disp_host_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static int disp_layer_win(int k, uint32_t ctl, int *x, int *y, int *w, int *h) {
    if (!(ctl & (1u << (unsigned)(6 - k)))) return 0;
    uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
    uint32_t sizew = s5l.disp_reg[b + 3];
    uint32_t posw = s5l.disp_reg[b + 5];
    *w = (int16_t)(sizew >> 16);
    *h = (int16_t)(sizew & 0xffffu);
    *x = (int16_t)(posw >> 16);
    *y = (int16_t)(posw & 0xffffu);
    return 1;
}

/* The guest's right-to-left push: l0 enters from the right, l1 leaves left. */
static int disp_l0_push(uint32_t ctl) {
    int x0, y0, w0, h0, x1, y1, w1, h1;
    if (!disp_layer_win(0, ctl, &x0, &y0, &w0, &h0)) return 0;
    if (!disp_layer_win(1, ctl, &x1, &y1, &w1, &h1)) return 0;
    if (h0 != PANEL_H || y0 != 0 || h1 != PANEL_H || y1 != 0) return 0;
    if (x1 != 0 || w0 < 0 || w0 > (int)PANEL_W || x0 != (int)PANEL_W - w0) return 0;
    return w1 == (int)PANEL_W - w0;
}

/* 1 when the layer's own window is a black body under a drawn header: the
 * placeholder RepriseOS shows before its background is painted. The window,
 * not the whole panel, is what makes this correct during a push: layer 0 then
 * covers only the incoming part of the screen, so sampling from x=0 read stale
 * memory and the black test was unreliable exactly when it mattered. */
static int disp_layer_black_stage(int k, unsigned *top_mean) {
    int x, y, w, h;
    if (!disp_layer_win(k, s5l.disp_reg[0x008 / 4], &x, &y, &w, &h)) return 0;
    if (w <= 0 || h <= 0) return 0;
    uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
    uint32_t fmt = (s5l.disp_reg[b + 1] >> 8) & 0xffu;
    uint32_t stride = s5l.disp_reg[b];
    uint32_t src = s5l.disp_reg[b + 2];
    if ((fmt != 6u && fmt != 7u) || !src) return 0;
    if (!stride) stride = PANEL_W * 4u;
    int header = h < 96 ? h : 96;
    int argb = fmt == 7u;
    unsigned tsum = 0, tcnt = 0, tmax = 0, btot = 0, unpainted = 0;
    for (int yy = 0; yy < h; yy += 8) {
        const uint8_t *row = s5l8702_ram_ptr(src + (uint32_t)yy * stride, (uint32_t)w * 4u);
        if (!row) return 0;
        for (int xx = 0; xx < w; xx += 8) {
            uint32_t px;
            memcpy(&px, row + (uint32_t)xx * 4u, 4u);
            unsigned r = (px >> 16) & 0xffu, g = (px >> 8) & 0xffu, bl = px & 0xffu;
            unsigned lum = (r * 77u + g * 150u + bl * 29u) >> 8;
            if (yy < header) {
                tsum += lum;
                tcnt++;
                if (lum > tmax) tmax = lum;
            } else {
                btot++;
                if (argb) {
                    /* ARGB8888: a transparent pixel shows whatever is beneath
                     * it. A body mostly made of those is the About/Legal
                     * placeholder before its backdrop is painted, even when
                     * the transparent RGB bytes are black and the old RGB
                     * test called it a finished black body. */
                    if ((px >> 24) < 16u) unpainted++;
                } else if (r < 20 && g < 20 && bl < 20) {
                    unpainted++;
                }
            }
        }
    }
    *top_mean = tcnt ? tsum / tcnt : 0;
    /* A dark header with white text is still a drawn header. The mean alone
     * missed the Clocks header (dark blue, sparse white text), so the black
     * body under it was shown instead of held. An ARGB body may keep some
     * opaque text and still be mostly transparent, so its threshold is lower
     * than the XRGB black body's. Once the backdrop is opaque its alpha
     * clears the test even when the backdrop itself is dark. */
    unsigned need = argb ? 60u : 95u;
    return btot && unpainted * 100u >= btot * need &&
           (*top_mean >= 50u || tmax >= 120u);
}

/* Ring of recent DISP register writes, printed on the next changed frame. */
struct disp_wlog_ent { uint16_t off; uint32_t val; uint32_t pc; };
static struct disp_wlog_ent disp_wlog[512];
static unsigned disp_wlog_n, disp_wlog_shown;

/* DISP_TRACE=1: log each changed candidate frame and each present with the
 * active layer descriptors, so a missing backdrop can be traced to a layer,
 * its source buffer, or the guest's draw order. Silent unless set. */
static int disp_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("DISP_TRACE") != NULL;
    return on;
}

static void disp_trace_log(const char *tag, uint64_t now_us) {
    if (!disp_trace_on()) return;
    static unsigned n;
    if (n >= 4000u) return;
    n++;
    uint32_t ctl = s5l.disp_reg[0x008 / 4];
    unsigned top = 0;
    int black = disp_layer_black_stage(0, &top);
    int push = disp_l0_push(ctl);
        fprintf(stderr, "disp: %s#%u t=%llu ctl=%08x bg=%06x z=%u d8=%08x e0=%08x e8=%08x "
                    "frgo=%u presents=%llu black=%d top=%u push=%d holding=%d\n", tag, n,
            (unsigned long long)now_us, ctl,
            s5l.disp_reg[0x024 / 4] & 0xffffffu, s5l.disp_reg[0x0d4 / 4] & 7u,
            s5l.disp_reg[0x0d8 / 4], s5l.disp_reg[0x0e0 / 4], s5l.disp_reg[0x0e8 / 4],
            s5l.lcd_frgo_count, (unsigned long long)s5l.presents, black, top, push,
            disp_defer.holding);
    while (disp_wlog_shown != disp_wlog_n) {
        struct disp_wlog_ent *e = &disp_wlog[disp_wlog_shown++ % 512u];
        fprintf(stderr, "  W +0x%03x=%08x pc=%08x\n", e->off, e->val, e->pc);
    }
    for (int k = 0; k < 5; k++) {
        uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
        uint32_t sizew = s5l.disp_reg[b + 3];
        uint32_t posw = s5l.disp_reg[b + 5];
        int x = (int16_t)(posw >> 16), y = (int16_t)(posw & 0xffffu);
        int w = (int16_t)(sizew >> 16), h = (int16_t)(sizew & 0xffffu);
        int en = (ctl & (1u << (unsigned)(6 - k))) != 0;
        uint32_t fmt = (s5l.disp_reg[b + 1] >> 8) & 0xffu;
        uint32_t stride = s5l.disp_reg[b];
        uint32_t src = s5l.disp_reg[b + 2];
        uint32_t px = 0;
        int have = 0;
        if (src && w > 0 && h > 0) {
            int bpp = (fmt == 6u || fmt == 7u) ? 4 : 2;
            uint32_t off = (uint32_t)(h / 2) * stride + (uint32_t)(w / 2) * bpp;
            const uint8_t *p = s5l8702_ram_ptr(src + off, (uint32_t)bpp);
            if (p) {
                if (bpp == 4) memcpy(&px, p, 4u);
                else { uint16_t v; memcpy(&v, p, 2u); px = v; }
                have = 1;
            }
        }
        fprintf(stderr, "  D%d %c x=%d y=%d w=%d h=%d fmt=%u stride=%u src=%08x mid=%s%08x\n",
                k, en ? 'E' : '-', x, y, w, h, fmt, stride, src, have ? "" : "?", px);
    }
    struct disp_video vid;
    if (disp_video_find(&vid))
        fprintf(stderr, "  video fmt=%u y=%08x u=%08x v=%08x sw=%d sh=%d dw=%d dh=%d dx=%d dy=%d cw=%d ch=%d sub=%d ys=%d uvs=%d\n",
                vid.fmt, vid.y, vid.u, vid.v, vid.sw, vid.sh, vid.dw, vid.dh,
                vid.dx, vid.dy, vid.cw, vid.ch, vid.sub, vid.y_stride, vid.uv_stride);
    fprintf(stderr, "  V +0x028=%08x +0x02c=%08x +0x038=%08x +0x03c=%08x +0x040=%08x +0x044=%08x +0x04c=%08x +0x050=%08x +0x054=%08x\n",
            s5l.disp_reg[0x028 / 4], s5l.disp_reg[0x02c / 4], s5l.disp_reg[0x038 / 4],
            s5l.disp_reg[0x03c / 4], s5l.disp_reg[0x040 / 4], s5l.disp_reg[0x044 / 4],
            s5l.disp_reg[0x04c / 4], s5l.disp_reg[0x050 / 4], s5l.disp_reg[0x054 / 4]);
}

/* DISP_DUMP=DIR: write each changed composed RGB565 frame and the raw visible
 * pixels of every active layer crop to DIR, with one index line per frame.
 * Diagnostic only (for host-side visual comparison); capped at 160 frames. */
static void disp_dump_frame(const uint8_t *cand_bytes, uint32_t ctl, uint64_t now_us) {
    static int on = -1;
    static unsigned n;
    if (on < 0) {
        const char *d = getenv("DISP_DUMP");
        on = d && *d;
        if (on && mkdir(d, 0755) < 0 && errno != EEXIST) on = 0;
    }
    if (!on || n >= 160u) return;
    const char *dir = getenv("DISP_DUMP");
    char path[160];
    unsigned id = n++;
    snprintf(path, sizeof path, "%s/f%03u.fb", dir, id);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(cand_bytes, 1u, PANEL_W * PANEL_H * 2u, f); fclose(f); }
    snprintf(path, sizeof path, "%s/index.txt", dir);
    FILE *ix = fopen(path, "a");
    if (ix) {
        fprintf(ix, "#%u t=%llu ctl=%08x z=%u bg=%06x d8=%08x e0=%08x e8=%08x\n", id,
                (unsigned long long)now_us, ctl, s5l.disp_reg[0x0d4 / 4] & 7u,
                s5l.disp_reg[0x024 / 4] & 0xffffffu, s5l.disp_reg[0x0d8 / 4],
                s5l.disp_reg[0x0e0 / 4], s5l.disp_reg[0x0e8 / 4]);
        for (int k = 0; k < 5; k++) {
            uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
            uint32_t sizew = s5l.disp_reg[b + 3];
            uint32_t posw = s5l.disp_reg[b + 5];
            int x = (int16_t)(posw >> 16), y = (int16_t)(posw & 0xffffu);
            int w = (int16_t)(sizew >> 16), h = (int16_t)(sizew & 0xffffu);
            int en = (ctl & (1u << (unsigned)(6 - k))) != 0;
            uint32_t fmt = (s5l.disp_reg[b + 1] >> 8) & 0xffu;
            uint32_t stride = s5l.disp_reg[b];
            uint32_t src = s5l.disp_reg[b + 2];
            if (!en && !src) continue;
            int bpp = (fmt == 6u || fmt == 7u) ? 4 : 2;
            if (!stride) stride = (uint32_t)(w > 0 ? w : 0) * (uint32_t)bpp;
            fprintf(ix, "L%d %c x=%d y=%d w=%d h=%d fmt=%u stride=%u src=%08x\n",
                    k, en ? 'E' : '-', x, y, w, h, fmt, stride, src);
            if (!src || w <= 0 || h <= 0 || fmt >= 8u) continue;
            snprintf(path, sizeof path, "%s/f%03u.L%d", dir, id, k);
            FILE *lf = fopen(path, "wb");
            if (!lf) continue;
            for (int yy = 0; yy < h; yy++) {
                const uint8_t *row = s5l8702_ram_ptr(src + (uint32_t)yy * stride,
                                                       (uint32_t)w * (uint32_t)bpp);
                if (row) fwrite(row, 1u, (size_t)w * (size_t)bpp, lf);
                else {
                    static const uint8_t zero[64] = { 0 };
                    for (int left = w * bpp; left > 0; ) {
                        int chunk = left > (int)sizeof zero ? (int)sizeof zero : left;
                        fwrite(zero, 1u, (size_t)chunk, lf);
                        left -= chunk;
                    }
                }
            }
            fclose(lf);
        }
        fclose(ix);
    }
    if ((ctl & 0x80u) && s5l.disp_reg[0x038 / 4] && s5l.disp_reg[0x044 / 4]) {
        static unsigned vdumped;
        if (vdumped < 4u) {
            uint32_t planes[3] = { s5l.disp_reg[0x038 / 4], s5l.disp_reg[0x03c / 4], s5l.disp_reg[0x044 / 4] };
            for (int k = 0; k < 3; k++) {
                const uint8_t *p = s5l8702_ram_ptr(planes[k], 0x10000u);
                if (!p) continue;
                snprintf(path, sizeof path, "%s/f%03u.vid%d", dir, id, k);
                FILE *vf = fopen(path, "wb");
                if (vf) { fwrite(p, 1u, 0x10000u, vf); fclose(vf); }
            }
            vdumped++;
        }
    }
}

/* Returns 1 when the candidate frame must not replace s5l.fb yet. */
static int disp_defer_handle(uint64_t now_us, const uint8_t *cand_bytes, uint32_t ctl) {
    (void)now_us;
    (void)cand_bytes;
    uint64_t hnow = disp_host_us();
    int push = disp_l0_push(ctl);
    unsigned top = 0;
    int black = disp_layer_black_stage(0, &top);
    if (disp_defer.holding) {
        if (!black) {               /* destination painted: show it at once */
            disp_defer.holding = 0;
            return 0;
        }
        if (push && hnow - disp_defer.hold_start_us <= DISP_DEFER_MAX_US)
            return 1;
        if (!push) {
            if (!disp_defer.push_ended) {
                disp_defer.push_ended = 1;
                disp_defer.grace_start_us = hnow;
            }
            if (hnow - disp_defer.grace_start_us <= DISP_DEFER_GRACE_US &&
                hnow - disp_defer.hold_start_us <= DISP_DEFER_MAX_US)
                return 1;
        }
        disp_defer.holding = 0;
        return 0;
    }
    if (push && black && s5l.presents > 0) {
        disp_defer.holding = 1;
        disp_defer.hold_start_us = hnow;
        disp_defer.push_ended = 0;
        disp_defer.grace_start_us = 0;
        return 1;
    }
    return 0;
}

/* Hash the visible pixels and composition registers of the UI layers. The
 * periodic 16 ms fallback poll recomposes even when the guest changed a layer
 * in place without a DISP register write or FRGO; this lets it skip the full
 * compose when nothing changed. */
/* One 32-bit multiply per vector lane over 16 bytes is ~30x faster than the
 * old 64-bit FNV loop over 8 bytes (measured 3.4 ms per call on the Y2, and
 * this runs every 16 ms in frame_poll: 420 ms of every 2 s of host CPU even
 * while the guest was asleep). The 128-bit lane state is mixed each block and
 * folded to 64 bits, so any changed pixel still changes the hash. */
static uint64_t disp_ui_hash(void) {
    uint64_t h = 1469598103934665603ull;
    uint32_t ctl = s5l.disp_reg[0x008 / 4];
    uint32_t cfg[7] = { ctl, s5l.disp_reg[0x0D4 / 4], s5l.disp_reg[0x024 / 4],
                        s5l.disp_reg[0x0D8 / 4], s5l.disp_reg[0x0E0 / 4],
                        s5l.disp_reg[0x0E8 / 4], 0 };
    for (int i = 0; i < 7; i++) h = (h ^ cfg[i]) * 1099511628211ull;
    for (int k = 0; k < 5; k++) {
        if (!(ctl & (1u << (unsigned)(6 - k)))) continue;
        uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
        uint32_t stride = s5l.disp_reg[b + 0];
        uint32_t fmtw = s5l.disp_reg[b + 1];
        uint32_t src_a = s5l.disp_reg[b + 2];
        uint32_t sizew = s5l.disp_reg[b + 3];
        uint32_t posw = s5l.disp_reg[b + 5];
        int32_t w = (int16_t)(sizew >> 16), hh = (int16_t)(sizew & 0xffffu);
        int32_t x0 = (int16_t)(posw >> 16), y0 = (int16_t)(posw & 0xffffu);
        uint32_t fmt = (fmtw >> 8) & 0xffu;
        uint32_t bpp = (fmt == 6u || fmt == 7u) ? 4u : 2u;
        if (fmt >= 8u || !src_a || w <= 0 || hh <= 0) continue;
        if (!stride) stride = (uint32_t)w * bpp;
        int32_t rx0 = x0 < 0 ? 0 : x0, ry0 = y0 < 0 ? 0 : y0;
        int32_t rx1 = x0 + w, ry1 = y0 + hh;
        if (rx1 > (int32_t)PANEL_W) rx1 = (int32_t)PANEL_W;
        if (ry1 > (int32_t)PANEL_H) ry1 = (int32_t)PANEL_H;
        if (rx0 >= rx1 || ry0 >= ry1) continue;
        uint32_t hdr[6] = { (uint32_t)k, src_a, stride, fmt, sizew, posw };
        for (int i = 0; i < 6; i++) h = (h ^ hdr[i]) * 1099511628211ull;
        int32_t span = rx1 - rx0;
        for (int32_t y = ry0; y < ry1; y++) {
            uint32_t off = (uint32_t)(y - y0) * stride + (uint32_t)(rx0 - x0) * bpp;
            const uint8_t *row = s5l8702_ram_ptr(src_a + off, (uint32_t)span * bpp);
            if (!row) continue;
            size_t n = (size_t)span * (size_t)bpp;
#ifdef __ARM_NEON
            /* Every step below is a bijection of the 128-bit state (xor, odd
             * multiply, xorshift, lane rotation), so a block can never erase
             * what came before it. The old mix xored each lane with its
             * neighbour, which zeroes a state whose four lanes are equal: a
             * row of one solid colour then hashed the same whatever the
             * colour, and the 16 ms poll kept a stale frame when the guest
             * repainted a flat body in place (s5l8702 host test 9a2). */
            static const uint32_t lane_salt[4] = { 0u, 0x9e3779b9u, 0x3c6ef372u, 0xdaa66d2bu };
            uint32x4_t acc = vaddq_u32(vdupq_n_u32((uint32_t)h ^ (uint32_t)(h >> 32)),
                                       vld1q_u32(lane_salt));
            const uint32x4_t prime = vdupq_n_u32(0x01000193u);
            size_t i = 0;
            for (; i + 16 <= n; i += 16) {
                uint32x4_t v = vreinterpretq_u32_u8(vld1q_u8(row + i));
                acc = veorq_u32(acc, v);
                acc = vmulq_u32(acc, prime);
                acc = veorq_u32(acc, vshrq_n_u32(acc, 15));
                acc = vextq_u32(acc, acc, 1);
            }
            uint32_t lane[4];
            vst1q_u32(lane, acc);
            h ^= ((uint64_t)lane[0] << 32) | lane[1];
            h *= 1099511628211ull;
            h ^= ((uint64_t)lane[2] << 32) | lane[3];
            row += i; n -= i;
#else
            size_t i = 0;
            for (; i + 4 <= n; i += 4) {
                uint32_t word;
                memcpy(&word, row + i, 4);
                h = (h ^ word) * 16777619u;
            }
            row += i; n -= i;
#endif
            while (n--) h = (h ^ *row++) * 1099511628211ull;
        }
    }
    return h;
}

static void disp_store_layer_hash(void) {
    struct disp_video vid;
    s5l.layer_hash_valid = !disp_video_visible_find(&vid);
    if (s5l.layer_hash_valid) s5l.layer_hash = disp_ui_hash();
}

/* Composite active S5L8702 DISP layers back-to-front over DISP+0x024 background
 * using DISP+0x0D4 3-stage Z-order and DISP+0x0D8..0x0E8 stage blend settings.
 * Leaves s5l.fb untouched when no DISP UI layer is active (direct LCD/DMAC0 path).
 *
 * from_frgo=1 indicates an explicit LCD FRGO (+0x70) frame commit, which always
 * snapshots DRAM immediately and clears composed_frgo so periodic frame_poll
 * never re-samples a half-overwritten next frame. */
static void disp_compose(uint64_t now_us, int from_frgo) {
    (void)from_frgo;             /* blank frames are held on both paths */
    s5l.last_compose_us = now_us;
    s5l.disp_dirty = 0;

    uint32_t ctl = s5l.disp_reg[0x008 / 4];
    /* static: 150 KB does not fit the guest thread's stack; aligned for NEON/word fills */
    static uint16_t composed[PANEL_W * PANEL_H] __attribute__((aligned(16)));
    struct disp_video vid, rawvid;
    int any_valid = disp_video_visible_find(&vid);
    /* A hidden video plane still owns the display path: paint the background
     * rather than leaving the previous frame frozen when no UI layer is up. */
    if (!any_valid && (disp_video_find(&rawvid) ||
                       disp_video_find_mode(&rawvid, 1)))
        any_valid = 1;   /* hidden by blend/alpha/validity: still paint bg */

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
    if (!any_valid) {
        s5l.layer_hash_valid = 0;
        s5l.composed_frgo = s5l.lcd_frgo_count;   /* nothing to draw */
        return;
    }

    uint32_t order_idx = s5l.disp_reg[0x0D4 / 4] & 7u;
    if (order_idx >= 6u) order_idx = 0u;

    /* Inspect active stages to detect full-screen opaque coverage (allowing
     * disp_fill_bg() to be skipped) and single-layer contiguous RGB565 fast path. */
    enum disp_blend_mode stage_bmode[3];
    uint32_t stage_galpha[3];
    int stage_skip[3];
    int active_layers = 0;
    int full_opaque_covered = 0;
    const uint8_t *single_src = NULL;

    for (int stage = 0; stage < 3; stage++) {
        uint8_t grp = disp_stage_map[order_idx][stage];
        uint32_t blend = s5l.disp_reg[(0x0D8u + (uint32_t)stage * 8u) / 4u];
        uint32_t src_f = (blend >> 28) & 0xfu;
        uint32_t dst_f = (blend >> 12) & 0xfu;
        uint32_t galpha = blend & 0xffu;

        stage_skip[stage] = 0;
        stage_galpha[stage] = galpha;

        if (blend != 0u && src_f == 0u && dst_f == 1u) {
            stage_skip[stage] = 1;
            continue;
        }
        enum disp_blend_mode bmode = DISP_BLEND_PIXEL;
        if (blend == 0u) bmode = DISP_BLEND_OPAQUE;
        else if (src_f == 1u && dst_f == 0u) bmode = DISP_BLEND_OPAQUE;
        else if (src_f == 5u && dst_f == 4u) bmode = DISP_BLEND_PIXEL;
        else if (src_f == 9u && dst_f == 8u) {
            if (galpha == 0u) { stage_skip[stage] = 1; continue; }
            bmode = (galpha >= 255u) ? DISP_BLEND_OPAQUE : DISP_BLEND_GLOBAL;
        } else if (src_f == 11u && dst_f == 10u) {
            if (galpha == 0u) { stage_skip[stage] = 1; continue; }
            bmode = (galpha >= 255u) ? DISP_BLEND_PIXEL : DISP_BLEND_BOTH;
        }
        stage_bmode[stage] = bmode;

        if (grp == 2u) {
            if (vid.valid) {
                active_layers++;
                single_src = NULL;
                if ((bmode == DISP_BLEND_OPAQUE || bmode == DISP_BLEND_PIXEL) &&
                    vid.dx <= 0 && vid.dy <= 0 &&
                    vid.dx + vid.cw >= (int)PANEL_W && vid.dy + vid.ch >= (int)PANEL_H) {
                    int y_end = vid.sy + vid.sh;
                    int uh = (vid.sub == 420) ? (y_end + 1) / 2 : y_end;
                    if (s5l8702_ram_ptr(vid.y, (uint32_t)(vid.y_stride * y_end)) &&
                        s5l8702_ram_ptr(vid.u, (uint32_t)(vid.uv_stride * uh)) &&
                        s5l8702_ram_ptr(vid.v, (uint32_t)(vid.uv_stride * uh)))
                        full_opaque_covered = 1;
                }
            }
            continue;
        }

        int k_start = (grp == 0u) ? 0 : 4;
        int k_end = (grp == 0u) ? 0 : 1;
        for (int k = k_start; k >= k_end; k--) {
            if (!(ctl & (1u << (unsigned)(6 - k)))) continue;
            uint32_t b = (0x058u + (uint32_t)k * 0x18u) / 4u;
            uint32_t stride = s5l.disp_reg[b + 0];
            uint32_t fmt = (s5l.disp_reg[b + 1] >> 8) & 0xffu;
            uint32_t src_a = s5l.disp_reg[b + 2];
            uint32_t sizew = s5l.disp_reg[b + 3];
            uint32_t posw = s5l.disp_reg[b + 5];
            int32_t w = (int16_t)(sizew >> 16);
            int32_t h = (int16_t)(sizew & 0xffffu);
            int32_t x0 = (int16_t)(posw >> 16);
            int32_t y0 = (int16_t)(posw & 0xffffu);
            if (fmt >= 8u || !src_a || w <= 0 || h <= 0) continue;

            enum disp_blend_mode lb = bmode;
            if (blend == 0u)
                lb = (fmt == 4u || fmt == 5u || fmt == 7u) ? DISP_BLEND_PIXEL : DISP_BLEND_OPAQUE;

            active_layers++;
            uint32_t bpp = (fmt == 6u || fmt == 7u) ? 4u : 2u;
            uint32_t eff_stride = stride ? stride : (uint32_t)w * bpp;
            int is_opaque_fmt = (lb == DISP_BLEND_OPAQUE) ||
                                (lb == DISP_BLEND_PIXEL && fmt != 4u && fmt != 5u && fmt != 7u);
            if (is_opaque_fmt && x0 == 0 && y0 == 0 &&
                w >= (int32_t)PANEL_W && h >= (int32_t)PANEL_H) {
                uint32_t req = (PANEL_H - 1u) * eff_stride + PANEL_W * bpp;
                const uint8_t *p = s5l8702_ram_ptr(src_a, req);
                if (p) {
                    full_opaque_covered = 1;
                    if (active_layers == 1 && fmt != 4u && fmt != 5u && bpp == 2u &&
                        eff_stride == PANEL_W * 2u) {
                        single_src = p;
                    } else {
                        single_src = NULL;
                    }
                } else {
                    single_src = NULL;
                }
            } else {
                single_src = NULL;
            }
        }
    }

    const uint8_t *cand_bytes = single_src;
    if (!cand_bytes) {
        if (!full_opaque_covered) {
            /* Initialise canvas with the hardware RGB24 background, or the Classic
             * backdrop when the OS asks for white. See disp_fill_bg(). */
            disp_fill_bg(composed, s5l.disp_reg[0x024 / 4]);
        }

        for (int stage = 0; stage < 3; stage++) {
            if (stage_skip[stage]) continue;
            uint8_t grp = disp_stage_map[order_idx][stage];
            enum disp_blend_mode bmode = stage_bmode[stage];
            uint32_t galpha = stage_galpha[stage];
            uint32_t blend = s5l.disp_reg[(0x0D8u + (uint32_t)stage * 8u) / 4u];

            if (grp == 2u) {
                disp_video_blit(composed, &vid, bmode, galpha);
                continue;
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
        cand_bytes = (const uint8_t *)composed;
    }

    if (memcmp(s5l.fb, cand_bytes, sizeof composed) != 0) {
        disp_trace_log("diff", now_us);
        disp_dump_frame(cand_bytes, ctl, now_us);
        if (!vid.valid && disp_defer_handle(now_us, cand_bytes, ctl)) {
            disp_trace_log("hold", now_us);
            s5l.layer_hash_valid = 0;
            s5l.composed_frgo = s5l.lcd_frgo_count;
            return;
        }
        memcpy(s5l.fb, cand_bytes, sizeof composed);
        s5l.fb_dirty = 1;
    }
    s5l.composed_frgo = s5l.lcd_frgo_count;
    disp_store_layer_hash();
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
    if (off == 0x70u && (val & 1u) && vtrace_enabled() && vt_last_us) {
        uint64_t vt_now = cpu_guest_time_us();
        if (vt_now <= vt_last_us + 3000000ull && (vt_frgo_n++ % 15u) == 0u) {
            struct disp_video vid;
            int have = disp_video_find(&vid);
            fprintf(stderr, "vt: frgo %u t_us=%llu ctl=%08x video=%d%s y=%08x u=%08x v=%08x sw=%d sh=%d dw=%d dh=%d dx=%d dy=%d fmt=%d\n",
                    s5l.lcd_frgo_count, (unsigned long long)vt_now, s5l.disp_reg[0x008 / 4u], have,
                    have ? "" : "-", have ? vid.y : 0u, have ? vid.u : 0u, have ? vid.v : 0u,
                    have ? vid.sw : 0, have ? vid.sh : 0,
                    have ? vid.dw : 0, have ? vid.dh : 0, have ? vid.dx : 0, have ? vid.dy : 0,
                    have ? vid.fmt : 0);
        }
    }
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
        uint64_t now_us = cpu_guest_time_us();
        s5l.lcd_frgo_count++;
        disp_compose(now_us, 1);
        s5l.lcd_reg[0x8cu / 4u] = 0u;
        if (s5l.fb_dirty && now_us - s5l.last_present_us >= 15500ull) {
            s5l.fb_dirty = 0;
            s5l.last_present_us = now_us;
            frameout_send((const uint8_t *)s5l.fb, PANEL_W, PANEL_H, PANEL_W * 2u, 2u);
            s5l.presents++;
            g_frame_presented = 1;
            mach_key_log_present();
        }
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
    uint32_t last_lba;          /* READ CAPACITY last LBA, from the guest */
    uint32_t in_need, in_got;   /* READ(10) data stage left and taken */
    uint8_t  in_first[16];      /* first bytes of the block, for the log */
    int      write_blocks;      /* VPOD_USB_HOST_WRITE: blocks to write, 0 = off */
    uint32_t wr_total, wr_sent, wr_lba;
    uint8_t *wr_buf;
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
        hst.write_blocks = (int)read_env_u32("VPOD_USB_HOST_WRITE", 0u);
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
        hst.step = 50;
        return;
    }
    case 50:
        /* A computer asks the mass-storage function for its LUN count before
         * it sends the first command block. */
        hst_send(0xa1, 0xfe, 0, 0, 1);           /* GET_MAX_LUN */
        hst.step = 51;
        return;
    case 51:
        if (!hst_wait_in(0x80))
            return;
        hst.got = 0;
        dwc2_host_in_take(0x80, hst.buf, sizeof hst.buf, &hst.got);
        hst.answered++;
        fprintf(stderr, "usb host: GET_MAX_LUN %u byte: %u\n", hst.got, hst.got ? hst.buf[0] : 0);
        dwc2_host_send_status();
        hst.got = 0;
        hst.step = 5;
        return;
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
    case 6:
        /* The guest processes the first command block at its own pace; a host
         * waits for the data stage instead of sending a second CBW that the
         * guest would also take once its read loop re-arms. */
        if (!dwc2_host_in_pending(0x83))
            return;
        hst.got = 0;
        dwc2_host_bulk_in(0x83, hst.buf, sizeof hst.buf, &hst.got);
        if (hst.got >= 8) {
            hst.block = (uint16_t)(((hst.buf[4] << 24) | (hst.buf[5] << 16) |
                                    (hst.buf[6] << 8) | hst.buf[7]) & 0xffffu);
            hst.last_lba = ((uint32_t)hst.buf[0] << 24) | ((uint32_t)hst.buf[1] << 16) |
                           ((uint32_t)hst.buf[2] << 8) | hst.buf[3];
            fprintf(stderr, "usb host: READ CAPACITY block length %u, last LBA %02x%02x%02x%02x\n",
                    hst.block, hst.buf[0], hst.buf[1], hst.buf[2], hst.buf[3]);
        }
        hst.step = 7;   /* its CSW follows on the same endpoint */
        return;
    case 7:
        if (!dwc2_host_in_pending(0x83))
            return;
        hst.got = 0;
        dwc2_host_bulk_in(0x83, hst.buf, sizeof hst.buf, &hst.got);
        fprintf(stderr, "usb host: CSW %u bytes\n", hst.got);
        hst.step = 70;
        return;
    case 70:
        /* The guest re-arms OUT 2 for the next command block after its status
         * block is taken; a CBW sent before that is NAKed and dropped. */
        if (dwc2_bridge_out_room(2) < 31u)
            return;
        {
            uint8_t rd[10];
            memset(rd, 0, sizeof rd);
            rd[0] = 0x28;                            /* READ(10) */
            rd[7] = 0; rd[8] = 1;                    /* one block, LBA 0 */
            hst.in_need = hst.block ? hst.block : 512u;
            hst.in_got = 0;
            hst_cbw(rd, hst.in_need, 1);
        }
        hst.step = 8;
        return;
    case 8:
        while (hst.in_need) {
            uint32_t i, n, got = 0;

            if (!dwc2_host_in_pending(0x83))
                return;
            n = hst.in_need < 512u ? hst.in_need : 512u;
            dwc2_host_bulk_in(0x83, hst.buf, n, &got);
            if (!got)
                return;
            for (i = 0; i < got && hst.in_got + i < sizeof hst.in_first; i++)
                hst.in_first[hst.in_got + i] = hst.buf[i];
            hst.in_got += got;
            hst.in_need -= got;
        }
        fprintf(stderr, "usb host: READ(10) block 0, %u bytes, first 16: "
                "%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                hst.in_got, hst.in_first[0], hst.in_first[1], hst.in_first[2], hst.in_first[3],
                hst.in_first[4], hst.in_first[5], hst.in_first[6], hst.in_first[7],
                hst.in_first[8], hst.in_first[9], hst.in_first[10], hst.in_first[11],
                hst.in_first[12], hst.in_first[13], hst.in_first[14], hst.in_first[15]);
        hst.step = 9;
        return;
    case 9:
        /* Take the command status block the guest queued behind the data, then
         * say what the session did. A host that stops here without a line
         * leaves the next reader unable to tell a refusal from a silence. */
        if (hst.write_blocks > 0 && !hst.wr_buf) {
            uint32_t bs, blocks, i;
            uint8_t wr[10];

            if (!dwc2_host_in_pending(0x83))
                return;
            hst.got = 0;
            dwc2_host_bulk_in(0x83, hst.buf, sizeof hst.buf, &hst.got);
            bs = hst.block ? hst.block : 512u;
            blocks = (uint32_t)hst.write_blocks;
            if (blocks > 64u)
                blocks = 64u;
            hst.wr_total = blocks * bs;
            hst.wr_buf = malloc(hst.wr_total);
            if (!hst.wr_buf) {
                fprintf(stderr, "usb host: no memory for WRITE(10) data\n");
                hst.step = 99;
                return;
            }
            for (i = 0; i < hst.wr_total; i++)
                hst.wr_buf[i] = (uint8_t)(i * 7u + 3u);
            hst.wr_lba = hst.last_lba > blocks ? hst.last_lba - blocks : 0u;
            hst.wr_sent = 0;
            memset(wr, 0, sizeof wr);
            wr[0] = 0x2a;                            /* WRITE(10) */
            wr[2] = (uint8_t)(hst.wr_lba >> 24); wr[3] = (uint8_t)(hst.wr_lba >> 16);
            wr[4] = (uint8_t)(hst.wr_lba >> 8);  wr[5] = (uint8_t)hst.wr_lba;
            wr[7] = (uint8_t)(blocks >> 8);      wr[8] = (uint8_t)blocks;
            fprintf(stderr, "usb host: WRITE(10) lba %u blocks %u (%u bytes)\n",
                    hst.wr_lba, blocks, hst.wr_total);
            hst.step = 90;
            return;
        }
        if (dwc2_host_in_pending(0x83)) {
            hst.got = 0;
            dwc2_host_bulk_in(0x83, hst.buf, sizeof hst.buf, &hst.got);
        }
        fprintf(stderr, "usb host: session summary: %u requests issued, %u answered, "
                "%u retried\n", hst.requests, hst.answered, hst.retries);
        hst.step = 99;
        return;
    case 90: {
        uint8_t wr[10];
        uint32_t blocks = (uint32_t)hst.write_blocks > 64u ? 64u : (uint32_t)hst.write_blocks;

        if (dwc2_bridge_out_room(2) < 31u)
            return;
        memset(wr, 0, sizeof wr);
        wr[0] = 0x2a;                                /* WRITE(10) */
        wr[2] = (uint8_t)(hst.wr_lba >> 24); wr[3] = (uint8_t)(hst.wr_lba >> 16);
        wr[4] = (uint8_t)(hst.wr_lba >> 8);  wr[5] = (uint8_t)hst.wr_lba;
        wr[7] = (uint8_t)(blocks >> 8);      wr[8] = (uint8_t)blocks;
        hst_cbw(wr, hst.wr_total, 0);
        hst.step = 20;
        return;
    }
    case 20: {
        /* The guest's read loop arms OUT 2 for the data stage; fill whatever
         * room it offers, then let it run and arm the next buffer. */
        uint32_t room = dwc2_bridge_out_room(2);
        uint32_t rem, n;

        if (!room) {
            if (++hst.wait > 4000u) {
                fprintf(stderr, "usb host: WRITE(10) timed out waiting for OUT 2 room\n");
                hst.step = 99;
            }
            return;
        }
        hst.wait = 0;
        rem = hst.wr_total - hst.wr_sent;
        n = room < rem ? room : rem;
        dwc2_host_send_out(0x02, hst.wr_buf + hst.wr_sent, n);
        hst.wr_sent += n;
        if (hst.wr_sent >= hst.wr_total) {
            fprintf(stderr, "usb host: WRITE(10) data sent, %u bytes\n", hst.wr_sent);
            hst.step = 21;
        }
        return;
    }
    case 21:
        if (!dwc2_host_in_pending(0x83)) {
            if (++hst.wait > 8000u) {
                fprintf(stderr, "usb host: WRITE(10) timed out waiting for CSW\n");
                hst.step = 99;
            }
            return;
        }
        hst.wait = 0;
        hst.got = 0;
        dwc2_host_bulk_in(0x83, hst.buf, sizeof hst.buf, &hst.got);
        fprintf(stderr, "usb host: WRITE(10) CSW %u bytes: %02x %02x %02x %02x status %02x\n",
                hst.got, hst.got > 0 ? hst.buf[0] : 0, hst.got > 1 ? hst.buf[1] : 0,
                hst.got > 2 ? hst.buf[2] : 0, hst.got > 3 ? hst.buf[3] : 0,
                hst.got > 12 ? hst.buf[12] : 0xff);
        hst.step = 99;
        return;
    default:
        return;
    }
}

uint64_t s5l_hp_hash_ns, s5l_hp_compose_ns, s5l_hp_frameout_ns, s5l_hp_usb_ns;
uint64_t s5l_hp_hash_n, s5l_hp_compose_n;
static int house_prof_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("HOUSE_PROF") != NULL;
    return on;
}
static uint64_t hp_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void s5l8702_frame_poll(uint64_t now_us) {
    /* A guest that writes pixels yet never presents is either not polled, or
     * polled with a clock that does not move; the trace names which. */
    static int polls;
    /* The present gate below only moves last_present_us when the composed
     * frame differs, so on a still screen it stays open. disp_compose() itself
     * refuses a second compose within one 16 ms panel frame, whichever caller
     * asks. Measured with TICK_PROF on the player: a still Classic screen fell
     * from about 1.03 s of every 2 s of host CPU to 0.23-0.39 s (0.39 s while
     * the menu animates).
     *
     * The poll now composes only when the guest flipped a layer since the last
     * real compose, or every 33 ms for an animation that changes a layer in
     * place. The 33 ms (30 fps) fallback replaces a 100 ms cap that made menu
     * slides run at 10 fps; the 16 ms guard in disp_compose still prevents a
     * second compose in one panel frame. A 16 ms experiment on 2026-12-13
     * measured the main menu at 13.4-15.5 fps with the guest itself at
     * ~1.95 s of handlers per 2 s, so the cap was not the limit and was
     * reverted. */
    if (s5l.trace && polls < 12) {
        polls++;
        fprintf(stderr, "frame_poll: now=%llu last=%llu dirty=%d presents=%llu\n",
                (unsigned long long)now_us, (unsigned long long)s5l.last_present_us,
                s5l.fb_dirty, (unsigned long long)s5l.presents);
    }
    /* Burst-stabilization: defer DISP register-dirty compositing for 1 ms after
     * the last DISP write so a multi-word register sequence settles atomically.
     * Periodic refresh runs every 16 ms (~60 Hz) when not settling. */
    int disp_settling = s5l.disp_dirty && (now_us >= s5l.disp_write_us) &&
                        (now_us - s5l.disp_write_us < 1000ull);
    int redraw = s5l.disp_dirty || s5l.lcd_frgo_count != s5l.composed_frgo;
    int periodic = now_us - s5l.last_compose_us >= 16000ull;
    if (!redraw && periodic && s5l.layer_hash_valid) {
        struct disp_video vid;
        uint64_t hp0 = house_prof_on() ? hp_ns() : 0;
        int same = !disp_video_visible_find(&vid) && disp_ui_hash() == s5l.layer_hash;
        if (house_prof_on()) { s5l_hp_hash_ns += hp_ns() - hp0; s5l_hp_hash_n++; }
        if (same) {
            s5l.last_compose_us = now_us;   /* checked: no layer pixel changed */
            periodic = 0;
        }
    }
    if (!disp_settling && (redraw || periodic) &&
        now_us - s5l.last_present_us >= 15500ull &&
        now_us - s5l.last_compose_us >= 15500ull) {
        uint64_t hp0 = house_prof_on() ? hp_ns() : 0;
        disp_compose(now_us, 0);
        if (house_prof_on()) { s5l_hp_compose_ns += hp_ns() - hp0; s5l_hp_compose_n++; }
    }
    if (s5l.fb_dirty && now_us - s5l.last_present_us >= 15500ull) {
        uint64_t hp0 = house_prof_on() ? hp_ns() : 0;
        s5l.fb_dirty = 0;
        s5l.last_present_us = now_us;
        disp_trace_log("send", now_us);
        frameout_send((const uint8_t *)s5l.fb, PANEL_W, PANEL_H, PANEL_W * 2u, 2u);
        s5l.presents++;
        g_frame_presented = 1;
        mach_key_log_present();
        if (house_prof_on()) s5l_hp_frameout_ns += hp_ns() - hp0;
    }
    ro_ov_flush_step();
    frameout_poll();
    {
        uint64_t hp0 = house_prof_on() ? hp_ns() : 0;
        usb_host_poll();
        if (house_prof_on()) s5l_hp_usb_ns += hp_ns() - hp0;
    }
}

uint64_t s5l8702_presents(void) {
    return s5l.presents;
}

/* ---------- PL080 DMAC + I2S0 Audio ---------- */

/* The FIFO window is the only audio endpoint on DMAC0. */
static int dmac_audio_dest(const struct pl080_ch *c) {
    return c->dst >= I2S0_BASE && c->dst < I2S0_BASE + I2S0_SIZE;
}

static int dmac_audio_src(const struct pl080_ch *c) {
    return dmac_audio_dest(c) == 0 && c->src >= I2S0_BASE && c->src < I2S0_BASE + I2S0_SIZE;
}

static int capture_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("AUDIO_CAP_TRACE") != NULL;
    return on;
}

static int i2s_rx_running(void) {
    return (s5l.i2s_reg[0x34u / 4u] & 0x4u) != 0;
}

/* The stock Classic OS never powers the CS42L55 ADC for recording: its Voice
 * Memos record 22.05 kHz mono through the codec's power-on input path. A
 * guest that powers the ADC (Rockbox) owns the ADC power, CLKCTL2 rate and
 * I2S clock. Touching playback registers (volume, DAC power) must not switch
 * the capture path to guest mode: only an actual ADC power-up counts. The
 * host's accessory state decides presentation; Mikey bias is not required
 * because Rockbox never programs the Mikey chip. */
#define CAPTURE_DEFAULT_HZ 22050u

static int capture_codec_on(void) {
    return !s5l.codec_adc_seen || s5l.codec_adc_on;
}

static uint32_t capture_word_rate(void) {
    if (!s5l.codec_adc_seen)
        return CAPTURE_DEFAULT_HZ * 4u;
    return s5l.i2s_bytes_per_sec ? s5l.i2s_bytes_per_sec : I2S_BYTES_PER_SEC;
}

static uint32_t capture_word(void) {
    int16_t frame[2], extra[2];
    uint32_t w = 0;
    int rx = i2s_rx_running(), adc = capture_codec_on(), got = 0;

    if (rx && adc) {
        /* The stock OS default ADC path is 22.05 kHz mono: consume two host
         * 44.1 kHz frames per guest word so pitch and recording length match.
         * A guest that powered the ADC (Rockbox) supplies its own rate. */
        int decimate = !s5l.codec_adc_seen;
        if (acc_capture_frame(frame)) {
            got = 1;
            if (decimate && acc_capture_frame(extra)) {
                frame[0] = (int16_t)(((int32_t)frame[0] + (int32_t)extra[0]) / 2);
                frame[1] = (int16_t)(((int32_t)frame[1] + (int32_t)extra[1]) / 2);
            }
            w = (uint32_t)(uint16_t)frame[0] | ((uint32_t)(uint16_t)frame[1] << 16);
        }
    }
    if (capture_trace_on()) {
        static unsigned n;
        if (n++ < 12u)
            fprintf(stderr, "capture word: rx=%d adc=%d seen=%d got=%d src=%s active=%d rate=%u -> 0x%08x\n",
                    rx, adc, s5l.codec_adc_seen, got, acc_source_name(),
                    acc_capture_active(), capture_word_rate(), w);
    }
    return w;
}

static uint32_t dmac_audio_dur_rate(int which, int ch, uint32_t bytes, uint32_t rate) {
    uint64_t num = (uint64_t)bytes * 1000000ull + s5l.audio_dma_frac[which][ch];
    uint64_t dur_us = num / rate;
    s5l.audio_dma_frac[which][ch] = (uint32_t)(num % rate);
    return dur_us < 200u ? 200u : (uint32_t)dur_us;
}

static uint32_t dmac_audio_dur(int which, int ch, uint32_t bytes) {
    uint32_t rate = s5l.i2s_bytes_per_sec ? s5l.i2s_bytes_per_sec : I2S_BYTES_PER_SEC;
    return dmac_audio_dur_rate(which, ch, bytes, rate);
}

static uint32_t dmac_capture_dur(int which, int ch, uint32_t bytes) {
    return dmac_audio_dur_rate(which, ch, bytes, capture_word_rate());
}

static void dmac_capture_fill(int which, int ch) {
    struct pl080_ch *c = &s5l.dmac[which][ch];
    uint32_t count = c->ctl & 0xfffu;
    if (!count) count = 1u;
    uint32_t swidth = 1u << ((c->ctl >> 18) & 3u);
    if (swidth > 4u) swidth = 4u;
    int dinc = !!(c->ctl & (1u << 27));
    if (capture_trace_on()) {
        static unsigned fills;
        if (fills++ < 24u)
            fprintf(stderr, "capture dma%d ch%d: src 0x%08x dst 0x%08x count %u width %u ctl 0x%08x lli 0x%08x\n",
                    which, ch, c->src, c->dst, count, swidth, c->ctl, c->lli);
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t v = 0;
        if (swidth == 4u) {
            v = capture_word();
        } else if (swidth == 2u) {
            /* L in the low half of the FIFO word, R in the high half. */
            if (!s5l.cap_hold_valid[which][ch]) {
                uint32_t w = capture_word();
                s5l.cap_hold[which][ch] = (uint16_t)(w >> 16);
                s5l.cap_hold_valid[which][ch] = 1;
                v = w & 0xffffu;
            } else {
                v = s5l.cap_hold[which][ch];
                s5l.cap_hold_valid[which][ch] = 0;
            }
        }
        uint32_t da = c->dst + (dinc ? i * swidth : 0u);
        if (swidth) s5l8702_mem_write(da, (int)swidth, v);
    }
    if (dinc) c->dst += count * swidth;
}

/* Load one linked-list item into the channel's live registers. The PL080
 * fetches src/dst/link/control from these four words; a guest that writes only
 * DMACCxLLI (Rockbox does) would otherwise run the transfer from zeroed
 * registers. Building the next link is the caller's business. */
static void dmac_load_lli(int which, int ch, uint32_t link) {
    struct pl080_ch *c = &s5l.dmac[which][ch];
    uint32_t a = link & ~3u;

    s5l8702_mem_read(a + 0x0u, 4, &c->src);
    s5l8702_mem_read(a + 0x4u, 4, &c->dst);
    s5l8702_mem_read(a + 0x8u, 4, &c->lli);
    s5l8702_mem_read(a + 0xcu, 4, &c->ctl);
}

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
            /* AUDIO_TRACE=1: the first 400 audio transfers with source, size and
             * the next link, so a repeated or skipped buffer shows by address. */
            static int atrace = -1, an;
            if (atrace < 0) atrace = getenv("AUDIO_TRACE") != NULL;
            if (atrace && an < 400) {
                an++;
                fprintf(stderr, "audio dma%d ch%d: src 0x%08x %u bytes ctl 0x%08x lli 0x%08x t %llu\n",
                        which, ch, c->src, bytes, c->ctl, c->lli, (unsigned long long)now_us);
            }
            uint8_t tmp[16384];
            if (!src && bytes <= sizeof tmp) {
                for (uint32_t i = 0; i < count; i++) {
                    uint32_t w = 0;
                    s5l8702_mem_read(c->src + (sinc ? i * swidth : 0u), (int)swidth, &w);
                    memcpy(tmp + i * swidth, &w, swidth);
                }
                src = tmp;
            }
            video_note_audio_out(src, bytes / 4u, s5l.i2s_bytes_per_sec / 4u);
            if (src) i2s_out(src, bytes);
            if (sinc) c->src += bytes;
            uint32_t dur_us = dmac_audio_dur(which, ch, bytes);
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
            /* Plain RAM-to-RAM copy: use one memcpy when both ends resolve to
             * RAM and neither guest nor host ranges overlap. */
            int copied = 0;
            if (sinc && dinc) {
                const uint8_t *src = s5l8702_ram_ptr(c->src, bytes);
                uint8_t *dst = s5l8702_ram_ptr(c->dst, bytes);
                if (src && dst &&
                    ((uint64_t)c->dst + bytes <= c->src ||
                     (uint64_t)c->src + bytes <= c->dst) &&
                    ((uintptr_t)dst + bytes <= (uintptr_t)src ||
                     (uintptr_t)src + bytes <= (uintptr_t)dst)) {
                    memcpy(dst, src, bytes);
                    copied = 1;
                }
            }
            if (!copied) {
                for (uint32_t i = 0; i < count; i++) {
                    uint32_t v = 0;
                    uint32_t sa = c->src + (sinc ? i * swidth : 0u);
                    uint32_t da = c->dst + (dinc ? i * swidth : 0u);
                    s5l8702_mem_read(sa, (int)swidth, &v);
                    s5l8702_mem_write(da, (int)swidth, v);
                }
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
        case 0x08:
            if (capture_trace_on())
                fprintf(stderr, "capture: dmac%d ch%d LLI <= 0x%08x (cfg 0x%08x)\n", w, ch, val, c->cfg);
            /* The link register names the item the channel fetches when its
             * current transfer ends; writing it never touches SRC, DST or
             * CONTROL. A driver starting a task on a stopped channel copies a
             * whole item over +0x00..+0x0C (measured on the rig: Rockbox's
             * every non-zero link lands on a stopped channel right after SRC
             * and DST), so loading the linked item here made every multi-item
             * task skip its first item, and the screen lost the first 4095
             * pixels of each frame. A channel enabled with nothing programmed
             * fetches its link at the start (CONF below). The one load here
             * is an audio channel the model has already played to its
             * terminal item while CONF.E stays set: that transfer is over, so
             * the new link is the item it fetches now, and a playback item goes
             * out at once. Arming it as already due raised its terminal count
             * at the next tick and followed its link without sending it, so a
             * driver that extends a stopped chain (Rockbox, refilling after its
             * interrupt ran late) lost every item it added that way. */
            if (val) {
                if ((c->cfg & 1u) &&
                    (dmac_audio_dest(c) || dmac_audio_src(c)) && !s5l.audio_dma_armed[w][ch]) {
                    uint64_t now = cpu_guest_time_us();
                    uint64_t prev_due = s5l.audio_dma_due_us[w][ch];
                    dmac_load_lli(w, ch, val);
                    uint32_t count = c->ctl & 0xfffu;
                    if (!count) count = 1u;
                    uint32_t swidth = 1u << ((c->ctl >> 18) & 3u);
                    if (swidth > 4u) swidth = 4u;
                    uint32_t rate = dmac_audio_src(c) ? capture_word_rate() :
                        (s5l.i2s_bytes_per_sec ? s5l.i2s_bytes_per_sec : I2S_BYTES_PER_SEC);
                    uint64_t est_dur = (uint64_t)(count * swidth) * 1000000ull / rate;
                    /* Anchor ISR-extended chains (Rockbox) to the previous deadline
                     * when the refill lands within the new item's play window,
                     * avoiding per-buffer ISR latency drift without letting an
                     * underrun refill finish its new item in the past. */
                    uint64_t base = (prev_due && now >= prev_due &&
                                     now - prev_due < est_dur &&
                                     now - prev_due <= 100000ull) ? prev_due : now;
                    if ((c->cfg & 1u) && dmac_audio_dest(c) && !s5l.audio_dma_armed[w][ch]) {
                        dmac_drain_channel(w, ch, base);
                    } else if ((c->cfg & 1u) && dmac_audio_src(c) && !s5l.audio_dma_armed[w][ch]) {
                        s5l.cap_hold_valid[w][ch] = 0;
                        s5l.audio_dma_due_us[w][ch] = base + dmac_capture_dur(w, ch, count * swidth);
                        s5l.audio_dma_armed[w][ch] = 1;
                    }
                } else {
                    c->lli = val;
                }
            } else {
                c->lli = 0;
            }
            break;
        case 0x0c: c->ctl = val; break;
        case 0x10: {
            uint32_t was = c->cfg;
            if (capture_trace_on() && (val & 1u) && !(was & 1u))
                fprintf(stderr, "capture: dmac%d ch%d CONF <= 0x%08x (src 0x%08x ctl 0x%08x)\n",
                        w, ch, val, c->src, c->ctl);
            c->cfg = val;
            if ((val & 1u) && !(was & 1u) && !(val & (1u << 18))) {
                /* Only a real 0->1 transition starts a task. Rockbox's
                 * lock/unlock helpers rewrite CONF with E already set; a
                 * drain on that write would replay the last audio buffer. */
                s5l.audio_dma_armed[w][ch] = 0;
                s5l.audio_dma_frac[w][ch] = 0;
                /* A zero transfer count is no current item: the channel goes
                 * straight to its link, so a driver may start a chain by
                 * writing only the link register. */
                if (!(c->ctl & 0xfffu) && c->lli)
                    dmac_load_lli(w, ch, c->lli);
                if (dmac_audio_src(c)) {
                    uint64_t now = cpu_guest_time_us();
                    uint32_t count = c->ctl & 0xfffu;
                    if (!count) count = 1u;
                    uint32_t swidth = 1u << ((c->ctl >> 18) & 3u);
                    if (swidth > 4u) swidth = 4u;
                    s5l.cap_hold_valid[w][ch] = 0;
                    s5l.audio_dma_due_us[w][ch] = now + dmac_capture_dur(w, ch, count * swidth);
                    s5l.audio_dma_armed[w][ch] = 1;
                } else {
                    dmac_drain_channel(w, ch, cpu_guest_time_us());
                }
            } else if (!(val & 1u)) {
                s5l.audio_dma_armed[w][ch] = 0;
            }
            break;
        }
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
    if (on < 0)
        on = getenv("WHEEL_TRACE") != NULL ||
             access("/run/podium/wheel-trace", F_OK) == 0;
    return on;
}

static uint64_t wheel_host_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

/* Unread packets in the ring. The poll and the button path wait for room
 * (fewer than 15) instead of overwriting an unread packet, which lost
 * presses. Requiring the ring to be empty starved the wheel while the guest
 * was busy, so the gate is "room", not "empty". */
static int wheel_unread(void) {
    return (int)((s5l.wheel_ftail + 16u - s5l.wheel_fhead) % 16u);
}

static void wheel_emit(uint32_t packet) {
    unsigned next = (s5l.wheel_ftail + 1u) % 16u;
    if (wheel_trace_on())
        fprintf(stderr, "wheel: emit %08x pos=%d touch=%d queue=%d\n",
                packet, s5l.wheel_pos, s5l.wheel_touching, s5l.wheel_queue);
    s5l.wheel_pkt = packet;
    if (next == s5l.wheel_fhead) {
        /* Last resort only: the poll and buttons wait for room, so a full
         * ring here means a packet was emitted outside those paths. */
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
        s5l.wheel_read_pos = (pkt >> 16) & 0x3ffu;
        s5l.wheel_fhead = (s5l.wheel_fhead + 1u) % 16u;
    }
    if (wheel_trace_on()) {
        fprintf(stderr, "wheel: read %s %08x pos=%d t=%llu\n",
                had ? "data" : "empty", pkt, s5l.wheel_pos,
                (unsigned long long)wheel_host_us());
        /* WHEEL_TRACE_PEEK=addr prints ten guest words at addr with each read:
         * the firmware's own wheel state as it stood after the previous
         * packet, so what the guest made of a gesture (dead zone, position,
         * what its UI took) is read off the trace instead of guessed from the
         * panel. Diagnostic only; the address is the operator's. */
        static int peek_init;
        static uint32_t peek_addr;
        if (!peek_init) {
            const char *e = getenv("WHEEL_TRACE_PEEK");
            peek_addr = e ? (uint32_t)strtoul(e, NULL, 0) : 0u;
            peek_init = 1;
        }
        const uint8_t *pw = peek_addr ? s5l8702_ram_ptr(peek_addr, 40u) : NULL;
        if (pw) {
            uint32_t w[10];
            memcpy(w, pw, sizeof w);
            fprintf(stderr, "wheel: peek %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",
                    w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
        }
    }
    /* Reading +0x18 pops the packet; the RX-ready flag is re-derived from the
     * FIFO, not from a scan that +0x14 started (there is no such scan: +0x14 is
     * write-one-to-clear status). */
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

/* Button packet: carry the button edge without inventing a ring movement.
 * When the ring is touched, keep the touch bit and repeat the last emitted
 * ring position (wheel_scan), so the guest sees the button change on the
 * same touch instead of a lift and a fresh touch-down. Without a touch,
 * repeat the position the guest last read and leave the touch bit clear;
 * zero (or the live scan) made the stock parser see a jump and scroll the
 * list on every Select. */
static uint32_t wheel_btn_pkt_val(void) {
    uint32_t btn5 = (s5l.wheel_btns >> 8) & 0x1fu;
    uint32_t touch = s5l.wheel_touching ? 0x40000000u : 0u;
    uint32_t pos = s5l.wheel_touching ? (uint32_t)(s5l.wheel_scan & 0x3ffu)
                                      : (s5l.wheel_read_pos & 0x3ffu);
    return (pos << 16) | (btn5 << 8) | touch | 0x8000001au;
}

/* A button packet while the ring is untouched is also a lift packet (touch
 * clear), so an unread stationary lift before it carries nothing the button
 * packet does not carry. The stock wheel thread takes one packet per
 * interrupt: a stale lift at the head swallowed the press interrupt, and the
 * press then waited for the next packet (the release) before the guest read
 * it. A single click therefore arrived as two reads 250 ms apart. Measured on
 * the player: press emitted, lift read, release emitted, press read 250 ms
 * later. */
static void wheel_drop_stale_lifts(void) {
    while (s5l.wheel_fhead != s5l.wheel_ftail) {
        uint32_t pkt = s5l.wheel_fifo[s5l.wheel_fhead];
        if ((pkt & 0x40000000u) || ((pkt >> 8) & 0x1fu)) break;   /* touched or a button: keep */
        s5l.wheel_fhead = (s5l.wheel_fhead + 1u) % 16u;
    }
}

static void wheel_sync_buttons(void) {
    uint32_t merged = s5l.wheel_held | s5l.wheel_clicks;
    if (merged == s5l.wheel_btns) return;
    /* Send button edges immediately, even while the ring is touched. The
     * button packet keeps the touch state and ring position, so it does not
     * split a gesture. Deferring until the lift kept a released button down
     * for as long as the finger stayed on the wheel. */
    if (wheel_unread() >= 15) return; /* the poll retries when there is room */
    uint32_t prev = s5l.wheel_btns;
    uint64_t host_now = wheel_host_us();
    s5l.wheel_btns = merged;
    /* While touched, an earlier lift may still be queued ahead of the new
     * touch packet; keep it so the guest starts the new touch cleanly. */
    if (!s5l.wheel_touching)
        wheel_drop_stale_lifts();
    wheel_emit(wheel_btn_pkt_val());
    /* A hold button must stay down MIN_WHEEL_PRESS_US from the moment the
     * guest actually gets the press, not from when the key arrived while the
     * FIFO was full. */
    if ((merged & ~prev) & ~0x100u)
        s5l.wheel_release_at = host_now + MIN_WHEEL_PRESS_US;
    /* Start the 250 ms hold when the press reaches the queue, not when the
     * key arrived: with a full FIFO the old deadline expired before the
     * press was ever sent and the click was lost. */
    if (s5l.wheel_click_pending && (merged & 0x100u) && !(prev & 0x100u))
        s5l.wheel_click_until = host_now + 250000ull;
}

static void wheel_try_release(uint64_t now) {
    /* Release only bits the guest has actually received. A press that waited
     * in a full FIFO keeps its held bit until it is sent, so a quick press
     * and release never disappears. */
    uint32_t sent = s5l.wheel_release_wait & s5l.wheel_btns;
    if (!sent || now < s5l.wheel_release_at) return;
    s5l.wheel_held &= ~sent;
    s5l.wheel_release_wait &= ~sent;
    wheel_sync_buttons();
}

static void wheel_touch_at(unsigned pos);
static void wheel_wake_standby(void);
static void mikey_volume_event(int up, int press);
static void mikey_center_event(int press);

static int wheel_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse the front end's control frames: a 5-byte battery frame
 * ("%NNNu"/"%NNNc"/"%NNNf"), "~" and one output route letter ('s'
 * speaker, 'h' headphones, 'b' Bluetooth), or "@xx" (two printable hex digits)
 * for a finger resting on the wheel at 0..119. */
static int wheel_input_msg(char c) {
    if (!s5l.msg_n) {
        if (c != '%' && c != '~' && c != '@') return 0;
        s5l.msg[s5l.msg_n++] = c;
        return 1;
    }
    if (s5l.msg[0] == '@') {
        if (!c) return 1;
        if (wheel_hex_nibble(c) < 0) {
            s5l.msg_n = 0;
            return 0;
        }
        s5l.msg[s5l.msg_n++] = c;
        if (s5l.msg_n < 3u) return 1;
        int hi = wheel_hex_nibble(s5l.msg[1]), lo = wheel_hex_nibble(s5l.msg[2]);
        s5l.msg_n = 0;
        if (hi >= 0 && lo >= 0)
            wheel_touch_at((unsigned)((hi << 4) | lo));
        return 1;
    }
    if (s5l.msg[0] == '~') {
        if (!c) return 1;
        if (c == 's' || c == 'h' || c == 'b') i2s_set_route(c);
        s5l.msg_n = 0;
        return 1;
    }
    if (!c) return 1;
    s5l.msg[s5l.msg_n++] = c;
    if (s5l.msg_n < 5u) return 1;
    s5l.msg_n = 0;
    if (s5l.msg[1] >= '0' && s5l.msg[1] <= '9' &&
        s5l.msg[2] >= '0' && s5l.msg[2] <= '9' &&
        s5l.msg[3] >= '0' && s5l.msg[3] <= '9' &&
        (s5l.msg[4] == 'u' || s5l.msg[4] == 'c' || s5l.msg[4] == 'f' ||
         s5l.msg[4] == 'r')) {
        /* The runner's live host-battery poll is authoritative when a host
         * gauge is readable; a frame from the front end is only the fallback
         * so a stale Charging letter cannot overwrite an unplug. */
        int host_pct;
        char host_state;
        if (s5l_host_battery(&host_pct, &host_state) != 0) {
            s5l.batt_pct = (s5l.msg[1] - '0') * 100 + (s5l.msg[2] - '0') * 10 + (s5l.msg[3] - '0');
            s5l.batt_state = s5l.msg[4];
            pmu_update_battery();
        }
    }
    return 1;
}

/* A finger resting on the wheel, from the front end's pad source: one packet
 * with the touch bit and the ring position it reports. The stock wheel sends
 * this on every packet while a thumb is down, even when it does not move, and
 * a game that asks for a tap reads the touch bit and the position from its
 * poll. The position is 0..119 a turn, the same scale as the wire scan.
 *
 * The touch is held until the front end's lift ('&'), or five seconds if the
 * front end stops: a touch that never lifts would keep the guest thinking a
 * finger is down. Nothing is sent while the packet ring is full; a tap is not
 * worth losing a queued press over. */
static void wheel_touch_at(unsigned pos) {
    if (s5l.hold_on || save_input('T')) return;
    if (wheel_unread() >= 15) return;
    /* The front end's message is 0..119 clockwise from 12 o'clock; the
     * guest's raw ring count is 0..95 clockwise from the same point
     * (InputWheel_ConvertPosition, 0x080a7bec). Scale once here and put the
     * scaled count in the packet: wheel_pkt_val() sends wheel_scan, so
     * leaving it at 0..119 made a finger at the top read as another zone and
     * reversed the scroll. */
    unsigned raw = (pos % 120u) * 96u / 120u;
    if (s5l.wheel_touching) {
        /* A pad movement feeds the guest's own dead zone; no settle owed. */
        if (raw != (s5l.wheel_scan & 0x3ffu)) s5l.wheel_settle = 0;
    } else {
        s5l.wheel_settle = s5l.wheel_cfg_settle;
    }
    if (wheel_trace_on()) {
        fprintf(stderr, "wheel: touch wire %u raw %u\n", pos % 120u, raw);
        fflush(stderr);   /* the check reads the trace while the runner runs */
    }
    s5l.wheel_touching = 1;
    s5l.wheel_move = 0;
    s5l.wheel_queue = 0;
    s5l.wheel_scan = raw;
    s5l.wheel_pos = (int)raw;
    s5l.wheel_quiet_until_us = wheel_host_us() + 5000000ull;
    s5l.wheel_next_us = wheel_host_us() + 5000000ull;
    wheel_emit(wheel_pkt_val());
    wheel_wake_standby();
}

/* The front end's finger left the ring: send the lift packet now, so a tap is
 * one touch-down and one lift, as on the stock wheel. */
static void wheel_touch_lift(void) {
    if (!s5l.wheel_touching) return;
    if (wheel_trace_on()) {
        fprintf(stderr, "wheel: touch lift\n");
        fflush(stderr);
    }
    s5l.wheel_touching = 0;
    s5l.wheel_move = 0;
    s5l.wheel_queue = 0;
    s5l.wheel_quiet_until_us = 0;
    s5l.wheel_next_us = wheel_host_us() + s5l.wheel_cfg_lift_us;
    s5l.wheel_host_gate_us = wheel_host_us() + s5l.wheel_cfg_lift_us;
    wheel_emit(wheel_pkt_val());
    wheel_sync_buttons();
}

/* Drop input already in flight when the hold switch turns on: release a held
 * touch and buttons to the guest, clear queued detents and clicks, and let the
 * poll drain the release packet if the ring was full. */
static void wheel_cancel_input(void) {
    if (s5l.wheel_touching)
        wheel_touch_lift();
    s5l.wheel_move = 0;
    s5l.wheel_queue = 0;
    s5l.wheel_settle = 0;
    s5l.wheel_quiet_until_us = 0;
    s5l.wheel_click_pending = 0;
    s5l.wheel_click_until = 0;
    s5l.wheel_clicks = 0;
    s5l.wheel_held = 0;
    s5l.wheel_release_wait = 0;
    s5l.wheel_btn_repeats = 0;
    wheel_sync_buttons();
}

/* Begin one discrete wheel gesture: emit stationary touch anchor first and
 * schedule the first position delta after one step interval so guests anchor
 * their initial ring angle before computing movement. */
static void wheel_start_gesture(int dir, uint64_t now) {
    /* Never clear unread packets here: the previous detent's lift may still be
     * in the FIFO, and dropping it merged two detents into one fast gesture
     * (measured as random list jumps). The callers wait for room instead. */
    s5l.wheel_touching = 1;
    s5l.wheel_move = dir * (int)s5l.wheel_cfg_units;
    s5l.wheel_settle = s5l.wheel_cfg_settle;   /* a fresh touch starts in the dead zone */
    /* The stock touch sensor settles before the finger moves: give the guest
     * a WHEEL_ANCHOR_US anchor (default 20 ms) before the first step. That was
     * measured with the one-packet gesture; the old 100 ms value belonged to
     * four-subpacket gestures and made a burst feel paced. */
    s5l.wheel_next_us = now + s5l.wheel_cfg_anchor_us;
    s5l.wheel_host_gate_us = wheel_host_us() + s5l.wheel_cfg_anchor_us;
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
        /* The OS masks the wheel line when it blanks the display and expects
         * the PMU wake line to carry the press. The Y2 has no PMU key, so put
         * the wheel line back for this user press; otherwise every button
         * wakes WFI but the firmware never sees the event and the screen
         * stays dark. */
        s5l.vic[0].intenable |= 1u << IRQ_WHEEL;
        vic_update_levels();
    }
    s5l.wfi_sleeping = 0;
}

/* Inject one control byte from the podium front end or e2e test harness. */
void s5l8702_wheel_key(char ch) {
    uint64_t now = wheel_host_us();
    int rel = 0;
    uint32_t hbit = wheel_hold_bit(ch, &rel);

    if (wheel_input_msg(ch)) return;
    if (save_input(ch)) return;
    if (ch == '&') {
        wheel_touch_lift();
        return;
    }
    if (ch == 'H' || ch == 'L' || ch == 'U') {
        s5l8702_set_hold(ch == 'H' ? !s5l.hold_on : (ch == 'L'));
        wheel_emit(wheel_pkt_val());
        wheel_wake_standby();
        return;
    }
    /* The guest's hold switch is enforced here as well as in the front end:
     * a locked wheel, button, touch, remote volume key, or host tap must not
     * reach the guest or wake its standby. Hold commands, touch lift, and the
     * internal route/battery frames above still pass. */
    if (s5l.hold_on) return;
    /* Hardware volume keys arrive as the iPod inline remote's Mikey volume
     * events, so the guest handles them on every screen, not only Now
     * Playing. V/v = vol+ press/release, N/n = vol- press/release. */
    if (ch == 'V' || ch == 'v' || ch == 'N' || ch == 'n') {
        int up = (ch == 'V' || ch == 'v');
        int press = (ch == 'V' || ch == 'N');
        mikey_volume_event(up, press);
        wheel_wake_standby();
        return;
    }
    /* Inline-remote center button: R/r press/release, K a complete click. */
    if (ch == 'R' || ch == 'r' || ch == 'K') {
        if (ch == 'K') {
            mikey_center_event(1);
            mikey_center_event(0);
        } else {
            mikey_center_event(ch == 'R');
        }
        wheel_wake_standby();
        return;
    }
    /* A deliberate button press takes priority over a wheel detent still in
     * flight, but leaves the ring touch itself alone: the button packet
     * carries the touched position, so the finger stays down until its own
     * lift. Dropping the pending detent cannot look like movement. Keep a
     * settle packet this touch still owes: the guest's dead zone is armed
     * until that movement arrives, so the next detent must send it first. */
    if ((hbit && !rel) || wheel_click_bit(ch)) {
        s5l.wheel_move = 0;
        s5l.wheel_queue = 0;
    }
    if (ch == 'T') {
        if (!s5l.wheel_touching) s5l.wheel_settle = s5l.wheel_cfg_settle;
        s5l.wheel_touching = 1;
        s5l.wheel_move = 0;
        s5l.wheel_next_us = now + s5l.wheel_cfg_lift_us;
        wheel_emit(wheel_pkt_val());
        wheel_wake_standby();
        return;
    }
    if (ch == 'e' || ch == 'q') {
        int dir = (ch == 'e') ? 1 : -1;
        if (s5l.wheel_touching || s5l.wheel_queue || wheel_unread() >= 15)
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
        /* The release arrives early: the front end's click is 60 ms and the
         * guest ignored it, so two clicks were needed for one action. Keep the
         * bit down for the minimum width; the poll clears it. */
        if (s5l.wheel_clicks && s5l.wheel_click_until &&
            now >= s5l.wheel_click_until) {
            s5l.wheel_clicks = 0;
            s5l.wheel_click_pending = 0;
            wheel_sync_buttons();
        }
        return;
    }
    uint32_t cbit = wheel_click_bit(ch);
    if (cbit) {
        /* 250 ms: a 150 ms pulse was read by the guest (trace) but ignored,
         * while a 200 ms hold selected. The stock debounces near 200 ms, so a
         * 60 ms click needed two presses and a single press did nothing.
         * A repeated press while the bit is already down must keep that
         * deadline: clearing it made wheel_sync_buttons() see no edge and
         * left Select latched down until the runner restarted. */
        if (!(s5l.wheel_clicks & cbit)) {
            s5l.wheel_clicks |= cbit;
            s5l.wheel_click_until = 0;  /* set when the press is queued */
        }
        s5l.wheel_click_pending = 1;
        wheel_sync_buttons();
        wheel_wake_standby();
    }
}

/* Advance time-driven ClickWheel release, scroll detents, and lift packets. */
void s5l8702_wheel_poll(uint64_t now_us) {
    (void)now_us;
    uint64_t host_now = wheel_host_us();
    if (s5l.hold_on) {
        if (wheel_unread() < 15)
            wheel_sync_buttons();
        return;
    }
    wheel_try_release(host_now);
    /* End a Select click only after the guest has had time to sample it. */
    if (s5l.wheel_click_pending && s5l.wheel_click_until &&
        host_now >= s5l.wheel_click_until) {
        s5l.wheel_click_pending = 0;
        s5l.wheel_clicks = 0;
        wheel_sync_buttons();
    }
    /* A button pressed while the FIFO was full waits here, not in a lost
     * packet: the Select press must never be overwritten. */
    if (wheel_unread() < 15)
        wheel_sync_buttons();
    /* The wire contract is 4 ms between step packets in real time. The guest
     * clock is neither wall time nor steady (it stops in wfi and runs slower
     * than the host), so the spacing comes from CLOCK_MONOTONIC, and a step is
     * held until the guest has read what is already queued. */
    int due = host_now >= s5l.wheel_host_gate_us;
    if ((s5l.wheel_touching || s5l.wheel_queue) && due) {
        /* Backpressure: a full guest FIFO means the guest has not read the
         * previous packet yet. Wait for it instead of overwriting, so every
         * detent lands in order. */
        if (wheel_unread() >= 15)
            return;
        if (!s5l.wheel_touching) {
            int dir = s5l.wheel_queue > 0 ? 1 : -1;
            s5l.wheel_queue -= dir;
            wheel_start_gesture(dir, host_now);
        } else if (s5l.wheel_move && s5l.wheel_settle) {
            /* The touch's first movement, in one packet below the OS's 6-count
             * threshold: it fills the dead zone and is discarded there
             * (0x080937c0), so the detent's own counts that follow all count. */
            int dir = s5l.wheel_move > 0 ? 1 : -1;
            uint32_t k = s5l.wheel_settle % 96u;
            s5l.wheel_settle = 0;
            s5l.wheel_pos = (s5l.wheel_pos + (dir > 0 ? (int)k : 96 - (int)k)) % 96;
            uint32_t step = (k * s5l.wheel_cfg_scale) % 96u;
            s5l.wheel_scan = dir > 0 ? (s5l.wheel_scan + step) % 96u
                                     : (s5l.wheel_scan + 96u - step) % 96u;
            s5l.wheel_next_us = host_now + s5l.wheel_cfg_step_us;
            wheel_emit(wheel_pkt_val());
            s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
        } else if (s5l.wheel_move) {
            int dir = s5l.wheel_move > 0 ? 1 : -1;
            uint32_t rem = (uint32_t)(dir * s5l.wheel_move);
            /* Small packets while the finger keeps up; each key already waiting
             * widens the packet by one more step, so a fast spin drains as
             * fast as it arrives instead of lagging behind the hand. */
            int backlog = s5l.wheel_queue < 0 ? -s5l.wheel_queue : s5l.wheel_queue;
            uint32_t cap = s5l.wheel_cfg_packet * (1u + (uint32_t)backlog);
            uint32_t k = rem < cap ? rem : cap;
            s5l.wheel_pos = (s5l.wheel_pos + (dir > 0 ? (int)k : 96 - (int)k)) % 96;
            /* One wire unit is one position count unless the guest asks for the
             * stock's doubled shape (WHEEL_SCALE). */
            uint32_t step = (k * s5l.wheel_cfg_scale) % 96u;
            s5l.wheel_scan = dir > 0 ? (s5l.wheel_scan + step) % 96u
                                     : (s5l.wheel_scan + 96u - step) % 96u;

            s5l.wheel_move -= dir * (int)k;
            if (s5l.wheel_move == 0 && s5l.wheel_queue) {
                /* The finger stays on the wheel between detents, as on the
                 * stock player: continue the same touch. A lift per detent
                 * made the guest ignore the next touch (five detents moved
                 * one row). */
                int nd = s5l.wheel_queue > 0 ? 1 : -1;
                s5l.wheel_queue -= nd;
                s5l.wheel_move = nd * (int)s5l.wheel_cfg_units;
                /* The next detent continues the same touch but gets the same
                 * settle anchor before its step. */
                s5l.wheel_next_us = host_now + s5l.wheel_cfg_anchor_us;
                s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_anchor_us;
                wheel_emit(wheel_pkt_val());
            } else {
                /* Lift only after a quiet period, so a slow turn keeps one
                 * touch across its detents. The quiet is measured on the
                 * host clock the poll is gated on. */
                s5l.wheel_next_us = host_now + (s5l.wheel_move ? s5l.wheel_cfg_step_us : 250000ull);
                if (!s5l.wheel_move)
                    s5l.wheel_quiet_until_us = host_now + s5l.wheel_cfg_quiet_us;
                wheel_emit(wheel_pkt_val());
                s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
            }
        } else if (s5l.wheel_queue) {
            /* A key arrived while the finger rested: the next detent moves on
             * in the same touch, so the guest keeps its baseline. */
            int nd = s5l.wheel_queue > 0 ? 1 : -1;
            s5l.wheel_queue -= nd;
            s5l.wheel_move = nd * (int)s5l.wheel_cfg_units;
            s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
        } else if (host_now < s5l.wheel_quiet_until_us) {
            /* The finger is still resting on the ring; nothing to send. */
        } else {
            s5l.wheel_touching = 0;
            s5l.wheel_quiet_until_us = 0;
            s5l.wheel_next_us = host_now + s5l.wheel_cfg_step_us;
            wheel_emit(wheel_pkt_val());
            s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_step_us;
            /* A queued detent starts after a real gap, not 4 ms after the
             * lift: the guest needs the lift-to-touch gap to end the gesture
             * and start a new one. */
            if (s5l.wheel_queue) s5l.wheel_host_gate_us = host_now + s5l.wheel_cfg_lift_us;
            /* Send any button edge that was waiting for FIFO room now. */
            wheel_sync_buttons();
        }
    }
    if (s5l.wheel_btn_repeats > 0 && host_now >= s5l.wheel_btn_next_us) {
        s5l.wheel_btn_repeats--;
        s5l.wheel_btn_next_us = s5l.wheel_btn_repeats > 0 ? (host_now + 40000ull) : 0ull;
        wheel_emit(wheel_pkt_val());
    }
}

/* ---------- I2C0 + PCF50635 + CS42L55 ---------- */

/* A guest sets the PCF50635 calendar by writing the seven registers
 * 0x59..0x5f, with the year last (0x5f). Rockbox, RepriseOS and the Apple
 * power driver all read and write this window. Treat the completed write as
 * a real clock set: update the host clock, save it to the hardware RTC and
 * ask the network time helper to resync ntpd. Reads return host local time,
 * so the guest sees the new clock at once and follows a later NTP step. */
static void pmu_rtc_write(uint8_t reg, uint8_t val) {
    s5l.pmu[reg] = val;
    if (reg != 0x5fu)
        return;
    time_t epoch = 0;
    if (!host_clock_pmu_local_epoch(&s5l.pmu[0x59], &epoch)) {
        fprintf(stderr, "s5l8702: guest RTC write ignored: invalid calendar\n");
        return;
    }
    struct timespec ts = { .tv_sec = epoch, .tv_nsec = 0 };
    if (clock_settime(CLOCK_REALTIME, &ts) != 0) {
        fprintf(stderr, "s5l8702: guest RTC could not set host clock: %s\n",
                strerror(errno));
        return;
    }
    struct tm tm;
    if (localtime_r(&epoch, &tm))
        fprintf(stderr, "s5l8702: host clock set from guest RTC: "
                "%04d-%02d-%02d %02d:%02d:%02d local -> UTC %lld\n",
                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec, (long long)epoch);
    host_clock_save_rtc();
    host_time_sync_request();
}

static void pmu_write(uint8_t reg, uint8_t val) {
    /* Read-only PCF50635 status, interrupt-pending, ADC result, and hold GPIO
     * registers must never be clobbered by guest writes or stale bus bytes. */
    if ((reg >= 0x02u && reg <= 0x06u) || reg == 0x12u || reg == 0x4bu ||
        reg == 0x4cu || reg == 0x4du ||
        (reg >= 0x55u && reg <= 0x57u) || reg == 0x85u || reg == 0x87u)
        return;
    if (reg >= 0x59u && reg <= 0x5fu) {
        pmu_rtc_write(reg, val);
        return;
    }
    s5l.pmu[reg] = val;
    if (reg == 0x54u && (val & 1u)) {
        pmu_update_battery();
    } else if (reg == 0x28u || reg == 0x29u) {
        uint8_t en = s5l.pmu[0x29] & 1u;
        uint32_t br = s5l.pmu[0x28] & 0x3fu;
        s5l.backlight_level = en ? (int)((br * 32u + 31u) / 63u) : 0;
        mach_backlight(s5l.backlight_level);
    } else if (reg == 0x0cu && (val & 1u)) {
        /* A guest that switched off during a save cannot be woken again. */
        if (save.phase >= SAVE_UNPLUG && save.phase <= SAVE_DONE) save.phase = SAVE_OFF;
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

/* How often the live cable switch is re-read, in host microseconds. It reads
 * sysfs, and the PMU asks on every 5 ms housekeeping tick, every cable-register
 * read and every PHY status read; four reads a second is the cadence the
 * Video machine's bridge uses for the same switch. */
#define PMU_CABLE_POLL_US 250000u

/* The cable as the player sees it right now: usb_bridge_cable(), the switch
 * the Video machine's power pins read (the kernel's USB supply, or the
 * /run/podium/usb-cable-sim test switch). Cached for PMU_CABLE_POLL_US. */
static int pmu_live_cable(void) {
    static int cached = -1;
    static uint64_t next_us;
    uint64_t now = wheel_host_us();
    if (cached < 0 || now >= next_us) {
        cached = usb_bridge_cable();
        next_us = now + PMU_CABLE_POLL_US;
    }
    return cached;
}

static int pmu_vbus(void) {
    if (!pmu_boot_clock) { pmu_boot_us = wheel_host_us(); pmu_boot_clock = 1; }
    if (save.phase >= SAVE_UNPLUG && save.phase <= SAVE_DONE) return 0;
    /* VPOD_USB_VBUS pins the level for a test, with the front end's charge
     * letter able to raise it as before. Otherwise the cable is the live
     * switch, never that letter: 'u' means "not charging", which is also a
     * cable that is in with a full or resting battery, and with the old
     * default of 1 behind it an unplug could never reach the guest. */
    const char *pin = getenv("VPOD_USB_VBUS");
    return pmu_cable_level(wheel_host_us() - pmu_boot_us, pmu_plug_us,
                           pmu_unplug_us, pmu_replug_us,
                           pin && (s5l.batt_state == 'c' || s5l.batt_state == 'f' ||
                                  s5l.batt_state == 'r'),
                           pin ? atoi(pin) != 0 : pmu_live_cable());
}

/* Charging power that is not a USB data session: a wall adapter. MBCS1 still
 * reports USBPRES|USBOK|bit2 so the guest cable predicate can see charge
 * power; OOCSTAT and the USB-inserted pin stay off, because the guest
 * power driver starts its USB stack from OOCSTAT.EXTON2, not from MBCS1. */
static int pmu_charge_power(void) {
    /* The PMU's external-power state follows the known host charge letter,
     * not the raw live cable: on a charge-only cable the cable can appear
     * before the kernel reports Charging. If the PMU latched EXT2ON2R in that
     * window, the guest woke to a resting charger (MBCS2 HALT, pin high) and
     * missed the charging state that arrived a moment later. OOCSTAT and the
     * USB PHY still use pmu_vbus() directly, so host enumeration and sync are
     * unaffected. A test may force external power with VPOD_USB_VBUS. */
    if (save.phase >= SAVE_UNPLUG && save.phase <= SAVE_DONE) return 0;
    if (s5l.batt_state == 'c' || s5l.batt_state == 'f' ||
        s5l.batt_state == 'r')
        return 1;
    return getenv("VPOD_USB_VBUS") && pmu_vbus() != 0;
}

static uint8_t pmu_mbcs1_power(void) {
    /* USBPRES|USBOK|bit2 on any external power. Bit 2 is the cable predicate
     * the guest uses before it draws Charging; OOCSTAT still follows the USB
     * session so a wall adapter can charge without starting the USB stack. */
    return pmu_charge_power() ? 0x07u : 0x00u;
}

/* The cable's edges, latched into INT2.EXT2ON2R on a rise and EXT2ON2F on a
 * fall the way the PCF50635 latches them: the guest's power task wakes on
 * either and reads OOCSTAT/MBCS1 to learn which edge it was. */
static void pmu_cable_edge(void) {
    /* External power, not just a USB host: the guest power task takes MBCS1
     * as the charger state, and a wall adapter has no OOCSTAT cable bit. */
    int live;
    if (pmu_cable_state < 0)
        return;                     /* peripheral_reset() latches the boot edge */
    live = pmu_charge_power();
    s5l.pmu[0x03] = pmu_latch_next(s5l.pmu[0x03], pmu_cable_state, live);
    if (live != pmu_cable_state) {
        s5l.pmu[0x4b] = pmu_mbcs1_power(); /* the edge refreshes the stored byte */
        pmu_refresh_mbcs23();               /* charger state follows the same edge */
        /* One sample per change, 0x4b before 0x12, the order the guest asks. */
        fprintf(stderr, "pmu edge %s: 4b=%02x 12=%02x 03=%02x\n",
                live ? "in" : "out", s5l.pmu[0x4b], pmu_oocstat(pmu_vbus()),
                s5l.pmu[0x03]);
        /* Whether the pin this edge asserts can reach the guest at all: EIC
         * group 3 pending and enable, VIC0 enable, and the WFI park. */
        if (getenv("PMU_TRACE"))
            fprintf(stderr, "pmu pin: eic pend=%08x en=%08x vic0en=%08x wfi=%d\n",
                    s5l.eic[0x0acu / 4u], s5l.eic[0x0ccu / 4u],
                    s5l.vic[0].intenable, s5l.wfi_sleeping);
        /* The chip asserts its INT output on the latch, which is the only way
         * a running guest learns the cable moved; it re-reads on that. */
        pmu_int_pin_update();
    }
    pmu_cable_state = live;
}

/* UART_TRACE=1: UART0 register writes and received bytes, for a guest that
 * seems not to hear or answer the accessory. Off by default. */
static int uart_trace(void) {
    static int on = -1;
    if (on < 0) on = getenv("UART_TRACE") != NULL;
    return on;
}

static void uart0_tx_sink(void *ctx, uint8_t b) {
    (void)ctx;
    if (uart_trace()) fprintf(stderr, "uart0 tx %02x\n", b);
    dock_guest_byte(b);
}

static void uart0_pump(void) {
    dock_poll();
    /* Do not take a byte from the accessory unless the FIFO has room: the
     * UART drops the newest byte when full, and a packet longer than the
     * 16-byte FIFO (the 18-byte IdentifyDeviceLingoes) would lose its tail
     * and leave the guest waiting for the rest of a frame it cannot parse. */
    while (!uartc_rx_full(0) && dock_guest_available()) {
        uint8_t c;
        if (!dock_guest_read(&c)) break;
        if (!uartc_push(0, c)) break;
        if (uart_trace())
            fprintf(stderr, "uart0 push %02x (dock %u left)\n", c, dock_guest_pending());
    }
    vic_raise(0, (int)IRQ_UART0, uartc_irq(0));
}

/* The word watch: up to eight guest words printed whenever one of them
 * changes, with the guest's own clock, so the guest's state (a media
 * arbiter's owner and pending client, a readiness flag, a unit's fields) is
 * read off the run instead of guessed from the panel or implied by a picture.
 *
 * The list comes from /run/podium/word-watch (hex addresses separated by
 * commas or newlines; the environment variable VPOD_WORD_WATCH is used when
 * the file is absent). Reading the list from a tmpfs file, not only from the
 * start's environment, is what lets an operator watch a *different* set for
 * the attach and the detach of one session: a supervisor can start this
 * process with its own environment, and then an environment variable set on
 * the start command never arrives. Change-triggered, so a run leaves a short
 * trail, and the first print states the values it started from. Diagnostic
 * only: nothing reads this back, and no file means no prints. */
#define WORD_WATCH_MAX 8
#define WORD_WATCH_FILE "/run/podium/word-watch"
static void word_watch_tick(void) {
    static uint32_t addr[WORD_WATCH_MAX], last[WORD_WATCH_MAX];
    static int n;
    static uint64_t last_us, last_load_us;
    static char text[256];

    if (last_us && cpu_guest_time_us() - last_us < 1000)
        return;                    /* one sample per guest millisecond */
    last_us = cpu_guest_time_us();
    if (last_us - last_load_us > 250000) {
        char buf[256] = "";
        int fd = open(WORD_WATCH_FILE, O_RDONLY);
        if (fd >= 0) {
            ssize_t got = read(fd, buf, sizeof buf - 1);
            close(fd);
            if (got > 0) buf[got] = 0;
        } else {
            const char *e = getenv("VPOD_WORD_WATCH");
            if (e) snprintf(buf, sizeof buf, "%s", e);
        }
        last_load_us = last_us;
        if (strcmp(buf, text) != 0) {
            snprintf(text, sizeof text, "%s", buf);
            n = 0;
            for (char *p = buf; *p && n < WORD_WATCH_MAX; ) {
                char *end = NULL;
                uint32_t a = (uint32_t)strtoul(p, &end, 0);
                if (!end || end == p) { p++; continue; }
                if (a) addr[n++] = a;
                p = end;
            }
            for (int i = 0; i < n; i++) last[i] = ~addr[i];   /* prints at once */
        }
    }
    if (n <= 0) return;
    uint64_t now = last_us;
    uint32_t w[WORD_WATCH_MAX];
    int changed = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *p = s5l8702_ram_ptr(addr[i], 4u);
        w[i] = p ? (uint32_t)p[0] | (uint32_t)p[1] << 8 |
                   (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0u;
        if (w[i] != last[i]) changed = 1;
    }
    if (!changed) return;
    fprintf(stderr, "word watch: gt=%llums", (unsigned long long)(now / 1000));
    for (int i = 0; i < n; i++) {
        fprintf(stderr, " %08x=%08x%s", addr[i], w[i],
                w[i] != last[i] ? "*" : "");
        last[i] = w[i];
    }
    fprintf(stderr, "\n");
}

/* ---------- Saving the guest's settings ----------
 * Guests keep changed settings in RAM and write them when they go to sleep or
 * switch off, and holding Play does neither while external power is present.
 * This sequence does what an owner does: pull the cable, hold Play, wait. It
 * reads only hardware state, so it serves every guest. All times are host
 * microseconds. */
#define SAVE_LISTEN_US   1500000ull  /* a click's sound ends within 1 s, music does not */
#define SAVE_UNPLUG_US    500000ull  /* the guest's power task takes in the lost cable */
#define SAVE_HOLD_US     5000000ull  /* longest Play hold; guests react after 2 to 4 s */
#define SAVE_QUIET_US     500000ull  /* no disk transfer for this long ends the save */
#define SAVE_LIMIT_US    8000000ull  /* the whole sequence, whatever the guest does */

/* Standby: backlight off with the system tick and the wheel masked in VIC0.
 * A booting guest also has its backlight off, but its tick runs. */
static int save_asleep(void) {
    return !s5l.backlight_level &&
           !(s5l.vic[0].intenable & ((1u << IRQ_TIMER_ABCD) | (1u << IRQ_WHEEL)));
}

/* Enter a phase at `now`. */
static void save_enter(int phase, uint64_t now) {
    save.phase = phase;
    save.at_us = now;
}

/* Press or release Play below the hold switch and the input gate. Play stays
 * down while the guest sleeps, because its release wakes the guest. */
static void save_play(int down) {
    const uint32_t bit = 1u << 11;       /* Play on the wheel's wire */
    if (save.pressed == down) return;
    save.pressed = down;
    if (down) s5l.wheel_held |= bit;
    else      s5l.wheel_held &= ~bit;
    wheel_sync_buttons();
    wheel_wake_standby();
}

/* Take external power away and start waiting. A guest that is asleep already
 * or does not listen to the wheel yet (still booting) goes straight to the end. */
static void save_begin(uint64_t now) {
    save.start_us = now;
    save.disk_seen = save.disk_ops;
    if (!(s5l.vic[0].intenable & (1u << IRQ_WHEEL))) {
        save_enter(SAVE_QUIET, now);
        return;
    }
    int powered = pmu_charge_power() || pmu_vbus();
    wheel_cancel_input();
    int locked = s5l.hold_on;            /* only an exit gets here locked */
    if (locked) s5l8702_set_hold(0);
    save_enter(SAVE_UNPLUG, powered || locked ? now : now - SAVE_UNPLUG_US);
    pmu_cable_edge();
}

/* End the sequence: release Play, which wakes a sleeping guest, and give
 * external power back. */
static void save_wake(void) {
    save.phase = SAVE_IDLE;
    save_play(0);
    pmu_cable_edge();
}

/* Gate for host input. Returns 1 when the byte is swallowed because a save
 * runs. A press after a finished save wakes the guest and is passed on. */
static int save_input(char ch) {
    int rel;
    if (!ch) return 0;
    if (save.phase >= SAVE_UNPLUG && save.phase <= SAVE_QUIET) return 1;
    if (ch == '&' || (wheel_hold_bit(ch, &rel) && rel)) return 0;
    if (save.phase == SAVE_DONE) {
        if (save.exiting) return 1;
        save_wake();
    }
    save.touched = 1;
    return 0;
}

void s5l8702_save_request(int what, uint64_t now) {
    if (save.exiting || save.phase == SAVE_OFF) return;
    if (what == S5L_SAVE_WAKE) {
        if (save.phase != SAVE_IDLE) save_wake();
        return;
    }
    save.exiting = what == S5L_SAVE_EXIT;
    if (save.phase >= SAVE_UNPLUG) return;       /* the running save serves both */
    if (!save.exiting) {
        /* shortcut: no background save while the hold switch is on, because
         * putting it back right after the wake sends the guest to sleep again;
         * the exit save still runs. Revisit with a delayed relock if needed. */
        if (!save.touched || s5l.hold_on || !(s5l.vic[0].intenable & (1u << IRQ_WHEEL))) return;
        if (s5l8702_audio_active() && i2s_guest_playing()) {
            save_enter(SAVE_LISTEN, now);
            return;
        }
    }
    save_begin(now);
}

int s5l8702_save_poll(uint64_t now) {
    uint64_t in_phase = now > save.at_us ? now - save.at_us : 0;
    switch (save.phase) {
    case SAVE_OFF:
        return S5L_SAVE_EXIT;
    case SAVE_DONE:
        return save.exiting ? S5L_SAVE_EXIT : 0;
    case SAVE_LISTEN:
        if (!s5l8702_audio_active() || !i2s_guest_playing()) save_begin(now);
        else if (in_phase >= SAVE_LISTEN_US) {
            fprintf(stderr, "save: skipped, the guest is playing\n");
            save.phase = SAVE_IDLE;
        }
        break;
    case SAVE_UNPLUG:
        if (in_phase < SAVE_UNPLUG_US) break;
        save_play(1);
        save_enter(SAVE_HOLD, now);
        break;
    case SAVE_HOLD:
        if (save_asleep()) {
            save_enter(SAVE_QUIET, now);
        } else if (in_phase >= SAVE_HOLD_US) {
            fprintf(stderr, "save: the guest did not sleep\n");
            save_play(0);
            save_enter(SAVE_QUIET, now);
        }
        break;
    case SAVE_QUIET:
        if (save.disk_ops != save.disk_seen) {
            save.disk_seen = save.disk_ops;
            save.at_us = now;
            in_phase = 0;
        }
        if (in_phase < SAVE_QUIET_US && now - save.start_us < SAVE_LIMIT_US) break;
        fprintf(stderr, "save: done after %llu ms\n", (unsigned long long)((now - save.start_us) / 1000u));
        if (save_asleep()) save.touched = 0;
        save_enter(SAVE_DONE, now);
        return save.exiting ? S5L_SAVE_EXIT : S5L_SAVE_SLEEP;
    }
    return 0;
}

/* Called from housekeeping: the cable and 30-pin dock can change while idle,
 * and pending dock bytes must reach UART0 with its IRQ line updated. */
void s5l8702_pmu_tick(void) {
    jack_tick();
    static unsigned power_poll_ticks = 49;   /* ~1 s at 100 housekeeping ticks/s */

    /* A moved cable does not wait for the next gauge reading: a quick pull and
     * replug between two readings would be no edge at all for the guest. A
     * host that reports external_power in its JSON owns that state, so its 1 s
     * poll is enough and the cable switch cannot force a read every tick. */
    if (++power_poll_ticks >= 50u ||
        (!s5l_host_contract && pmu_live_cable() != (s5l.batt_state != 'u'))) {
        power_poll_ticks = 0;
        s5l_host_power_poll();
    }
    pmu_cable_edge();
    uart0_pump();
    word_watch_tick();

    /* Keep network time correcting the host (and through the host clock, the
     * guest) while a guest runs. The helper restarts busybox ntpd when the
     * network is Online, so a fresh daemon steps at once and a daemon that
     * exited is replaced; it stops ntpd when Offline and lets the platform
     * start it at the next Online change. One minute after start, then every
     * 15 minutes. */
    static uint64_t next_time_sync_us;
    uint64_t time_now = wheel_host_us();
    if (next_time_sync_us == 0) {
        next_time_sync_us = time_now + 60ull * 1000000ull;
    } else if (time_now >= next_time_sync_us) {
        next_time_sync_us = time_now + 900ull * 1000000ull;
        host_time_sync_request();
    }
}

static uint8_t pmu_read(uint8_t reg) {
    uint8_t rv;
    /* The PCF50635 clock lives at 0x0a..0x10; Rockbox and the Apple power
     * driver read the same seven values at 0x59..0x5f. Serve host local time
     * on every read so the guest RTC follows both the iTunes WRITE BUFFER
     * clock and a later network time step. */
    if (reg >= 0x59u && reg <= 0x5fu) {
        uint8_t bcd;
        if (host_clock_pmu_bcd(time(NULL), (int)(reg - 0x59u), &bcd))
            return bcd;
    }
    /* Synthesize healthy OOCSTAT (0x12: ONKEY|SYSOK|BATOK|TMPOK) and live hold
     * switch GPIOSTAT (0x87: bit 1 set when unheld) directly on every read. */
    /* ONKEY|SYSOK|BATOK|TMPOK, plus EXTON2 (bit 2) when a cable is present:
     * that bit is the guest power driver's whole cable report. */
    /* Refresh only on the registers that report the cable, so a read of an
     * unrelated register returns data and never rewrites MBCS1. The guest
     * reads 0x4b before 0x12, and both then come from the same level. */
    if (reg == 0x03u || reg == 0x12u || reg == 0x4bu) pmu_cable_edge();
    if (reg == 0x4cu || reg == 0x4du) pmu_refresh_mbcs23();
    /* Reading the cable report consumes the edge event: the guest has seen it
     * and the chip drops INT2.EXT2ON2R/EXT2ON2F, so the pin is released here.
     * Without this the level pin would stay asserted after one cable change. */
    if (reg == 0x4bu && (s5l.pmu[0x03] & pmu_int2_any())) {
        s5l.pmu[0x03] &= (uint8_t)~pmu_int2_any();
        pmu_int_pin_update();
    }
    if (reg == 0x87u) rv = s5l.hold_on ? 0x00u : 0x02u;
    else rv = pmu_read_value(reg, pmu_vbus(), s5l.pmu);
    /* PCF50635 INT1..INT5 (0x02..0x06) and INT6 (0x85) are clear-on-read. */
    if ((reg >= 0x02u && reg <= 0x06u) || reg == 0x85u) {
        s5l.pmu[reg] = 0;
        pmu_int_pin_update();          /* clear-on-read releases the shared pin */
    }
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

/* Decode one CS42L55 headphone-volume register (0x1a/0x1b) to cB.
 * HPxMUTE is bit 7. HPxVOL[6:0] is signed in 1 dB steps: 0x00 = 0 dB,
 * 0x7f = -1 dB and 0x40 = -60 dB. Positive gain above +12 dB is clamped
 * to 0 attenuation because the host cannot add gain without clipping. */
/* The OSOS volume object stores the applied 0..256 level here. The value was
 * found by changing the guest volume and diffing two 64 MiB DRAM snapshots:
 * this word went 15 -> 0 with the bar, while the codec registers did not
 * change. The address is part of the fixed runtime image, not the heap. */
#define OSOS_VOLUME_WORD 0x08b70688u
/* CS42L55 Playback Control 1: master mute bits. The codec powers the DSP
 * down by default, but the DAC still passes PCM; only these two bits mute
 * the playback path. */
#define CS42L55_PLAYCTL 0x0fu

static uint32_t volume_poll_last = 0xffffffffu;
static uint64_t volume_poll_next_us;
static int volume_from_hook;    /* an output-level hook reports the volume */

/* Called by the classic-output hook (hle.c) after it reported a level. The
 * hook sees the level after the guest's volume limit; the word polled below
 * is the requested level before it, so once the hook speaks the poll stops. */
void s5l8702_volume_hooked(void) { volume_from_hook = 1; }

static uint32_t volume_cb(uint32_t level) {
    if (!level) return VOLUME_MUTE;
    if (level >= 256u) return 0;
    double db = 20.0 * log10((double)level / 256.0);
    if (db <= -57.0) return VOLUME_MUTE;
    return (uint32_t)(-db * 100.0 + 0.5);
}

static void volume_reset_state(void) {
    volume_poll_last = 0xffffffffu;
    volume_poll_next_us = 0;
    volume_from_hook = 0;
    hle_classic_volume_sync(0xffffffffu);
}

void s5l8702_volume_poll(uint64_t now_us) {
    uint32_t level;
    const uint8_t *p;

    if (!s5l8702_audio_active() || now_us < volume_poll_next_us) return;
    volume_poll_next_us = now_us + 100000u;
    p = s5l8702_ram_ptr(OSOS_VOLUME_WORD, 4u);
    if (!p) return;
    memcpy(&level, p, sizeof level);
    if (level > 256u) return;             /* not the volume object */
    if (volume_from_hook) {
        /* Voice Memos mutes channel 0 via Audio_SetOutputLevel(0, 0) while
         * recording without zeroing the saved volume word. Once recording stops
         * and non-silent playback resumes, restore the listener's gain. */
        if (i2s_volume_muted() && i2s_guest_playing() && !i2s_rx_running() && level > 0u) {
            uint32_t cb = volume_cb(level);
            fprintf(stderr, "classic: restored output level %u/256 -> host %u cB after mute\n",
                    level, cb);
            hle_classic_volume_sync(cb);
            mach_volume(cb, cb);
        }
        return;
    }
    if (volume_poll_last == 0xffffffffu) { /* seed: do not override boot level */
        volume_poll_last = level;
        return;
    }
    if (level == volume_poll_last) return;
    volume_poll_last = level;
    mach_volume(volume_cb(level), volume_cb(level));
}

static uint32_t codec_hp_cb(uint8_t v) {
    if (v & 0x80u) return VOLUME_MUTE;
    int db = v & 0x7f;
    if (db & 0x40) db -= 0x80;
    if (db > 12) db = 12;
    if (db < -60) db = -60;
    return db < 0 ? (uint32_t)(-db) * 100u : 0u;
}

/* Decode one CS42L55 master-volume register (0x18/0x19) to cB. The value is
 * signed in 0.5 dB steps: 0x00 = 0 dB, 0xff = -0.5 dB, 0x18 = +12 dB.
 * Values 0x19..0x7f are the datasheet's -102 dB step, which is a mute. */
static uint32_t codec_master_cb(uint8_t v) {
    if (v > 0x18u && v < 0x80u) return VOLUME_MUTE;
    int db2 = (v <= 0x18u) ? (int)v : (int)v - 256;
    return db2 < 0 ? (uint32_t)(-db2) * 50u : 0u;
}

/* Decode one CS42L55 PCM-mixer register (0x12/0x13) to cB. PMIXxVOL[6:0]
 * is signed in 0.5 dB steps: 0x00 = 0 dB, 0x7f = -0.5 dB, 0x40 = the
 * -51.5 dB bottom step. This is the stage the stock Classic moves when its
 * on-screen volume bar changes on some builds. */
static uint32_t codec_pcm_cb(uint8_t v) {
    if (v & 0x80u) return VOLUME_MUTE;   /* PMIXxMUTE */
    int db2 = v & 0x7f;
    if (db2 & 0x40) db2 -= 0x80;
    if (db2 > 24) db2 = 24;
    if (db2 < -103) db2 = -103;
    return db2 < 0 ? (uint32_t)(-db2) * 50u : 0u;
}

/* The codec applies PCM mixer, master and headphone attenuation in series;
 * report the sum so the host reproduces the level the guest's volume UI shows. */
static uint32_t codec_play_cb(uint8_t hp, uint8_t master, uint8_t pcm) {
    /* PLAYCTL bits 0/1 mute both DAC channels before the headphone stage. */
    if (s5l.codec[CS42L55_PLAYCTL] & 0x03u) return VOLUME_MUTE;
    uint32_t h = codec_hp_cb(hp), m = codec_master_cb(master), p = codec_pcm_cb(pcm);
    if (h == VOLUME_MUTE || m == VOLUME_MUTE || p == VOLUME_MUTE) return VOLUME_MUTE;
    return h + m + p;
}

/* Write one CS42L55 register (7-bit MAP index) and report the playback volume.
 * The Classic guest changes master volume (0x18/0x19) when the wheel moves on
 * Now Playing; its headphone volume (0x1a/0x1b) is usually set once at boot.
 * Watching only the headphone pair was why the on-screen volume bar moved but
 * the host output stayed at full scale. */
/* CS42L55 CLKCTL2 values, from the codec's sample-rate table. */
static uint32_t codec_rate(uint8_t v) {
    switch (v) {
    case 0x1du: return 8000u;
    case 0x1bu: return 11025u;
    case 0x19u: return 12000u;
    case 0x15u: return 16000u;
    case 0x13u: return 22050u;
    case 0x11u: return 24000u;
    case 0x0du: return 32000u;
    case 0x0bu: return 44100u;
    case 0x09u: return 48000u;
    default: return 0u;
    }
}

/* Non-zero while a host movie owns the I2S clock. The guest movie player
 * leaves CLKCTL2 at the music rate, and a later codec or CLKDIV write must
 * not pull the DAC off the film's AAC rate: that re-inits the decoder at
 * the wrong Hz and the picture clock walks away from the audio. */
static unsigned g_movie_hz;

/* The rate of the stream the guest's DSP is decoding (0: none). The real
 * codec clock follows the DSP's output — the film's AAC decodes at its own
 * rate while CLKCTL2 keeps the music rate (measured) — so the I2S/DMA pacing
 * and the host sink follow the decoded rate while that stream plays, and go
 * back to the codec's rate when it ends. */
static unsigned g_dsp_hz;

/* The guest's DSP decoded a stream at hz; hz 0 ends it and restores the
 * codec's rate. Game and SFX streams reach the DSP already mixed and arrive
 * as PCM jobs, so they never call this. */
void s5l8702_dsp_decoded_rate(unsigned hz) {
    if (hz && (hz < 8000u || hz > 96000u)) return;
    g_dsp_hz = hz;
    uint32_t fs = hz;
    if (!fs) fs = codec_rate(s5l.codec[0x05u]);
    if (fs < 8000u || fs > 96000u) fs = 44100u;
    if (fs == s5l.i2s_bytes_per_sec / 4u) return;
    fprintf(stderr, "audio: output rate %u Hz (dsp decode)\n", fs);
    s5l.i2s_bytes_per_sec = fs * 4u;
    frameout_state(FRAMEOUT_EVENT_AUDIO_RATE, fs);
}

/* The movie player sends its AAC frames to the DSP without changing CLKCTL2,
 * so while a host movie runs, pace the I2S/DMA and decode at the film's own
 * audio rate; back to the codec's rate when the movie stops. A rate the
 * guest's own DSP decode owns wins while it plays. */
void s5l8702_set_movie_audio_rate(unsigned rate) {
    g_movie_hz = rate;
    uint32_t fs = rate;
    if (!fs) fs = g_dsp_hz ? g_dsp_hz : codec_rate(s5l.codec[0x05u]);
    if (fs < 8000u || fs > 96000u) fs = 44100u;
    if (fs == s5l.i2s_bytes_per_sec / 4u) return;
    fprintf(stderr, "audio: output rate %u Hz%s\n", fs, rate ? " (movie)" : "");
    s5l.i2s_bytes_per_sec = fs * 4u;
    frameout_state(FRAMEOUT_EVENT_AUDIO_RATE, fs);
}

static void codec_write(uint8_t reg, uint8_t val) {
    uint8_t r = reg & 0x7fu;
    static int trace = -1;
    if (trace < 0) trace = getenv("CODEC_TRACE") != NULL;
    /* CODEC_TRACE: every register write that changes the DAC, so a guest volume
     * change can be matched to the register that carries it. */
    if (trace && s5l.codec[r] != val) fprintf(stderr, "codec: %02x <= %02x\n", r, val);
    s5l.codec[r] = val;
    if (r == 0x02u || r == 0x0au) {
        uint8_t pwr = s5l.codec[0x02], adc = s5l.codec[0x0a];
        int a = !(pwr & 0x02u) && !(adc & 0x01u);
        int b = !(pwr & 0x04u) && !(adc & 0x02u);
        s5l.codec_adc_on = a || b;
        if (s5l.codec_adc_on) s5l.codec_adc_seen = 1;
    }
    if (capture_trace_on() &&
        (r == 0x02u || r == 0x03u || r == 0x0au || r == 0x0bu || r == 0x0cu ||
         r == 0x0du || r == 0x0eu || r == 0x08u))
        fprintf(stderr, "capture: codec %02x <= %02x (adc_on=%d)\n", r, val, s5l.codec_adc_on);
    if (r == 0x05u) {                     /* CLKCTL2: the codec's sample rate */
        uint32_t rate = codec_rate(val);
        if (rate) {
            s5l.codec_rate_set = 1;
            /* Movie playback keeps the film rate; remember CLKCTL2 for when it stops. */
            if (!g_movie_hz) {
                if (rate != s5l.i2s_bytes_per_sec / 4u)
                    fprintf(stderr, "codec: rate %u -> %u Hz (CLKCTL2 0x%02x)\n",
                            s5l.i2s_bytes_per_sec / 4u, rate, val);
                s5l.i2s_bytes_per_sec = rate * 4u;
                frameout_state(FRAMEOUT_EVENT_AUDIO_RATE, rate);
            }
        }
    }
    if (!volume_from_hook && (r == CS42L55_PLAYCTL || r == 0x12u || r == 0x13u ||
                              r == 0x18u || r == 0x19u || r == 0x1au || r == 0x1bu)) {
        uint32_t lc = codec_play_cb(s5l.codec[0x1au], s5l.codec[0x18], s5l.codec[0x12]);
        uint32_t rc = codec_play_cb(s5l.codec[0x1bu], s5l.codec[0x19], s5l.codec[0x13]);
        mach_volume(lc, rc);
    }
}

/* Advance CS42L55 MAP address only when bit 7 (INCR auto-increment) is set. */
static uint8_t codec_next_reg(uint8_t map) {
    uint8_t r = map & 0x7fu;
    return (map & 0x80u) ? (uint8_t)(0x80u | ((r + 1u) & 0x7fu)) : r;
}

/* Mikey headphone remote controller (I2C0 7-bit 0x39, 8-bit 0x72).
 * The guest's MikeyTask reads reg6 for accessory presence and center-button
 * state, reg4 for identification, and reg5 for the two button channels:
 * channel 1 (vol-) is bits 0-1 and channel 2 (vol+) is bits 2-3. A press
 * latches bit 0 of the channel pair (0x01 / 0x04) while the key is held; a
 * release sets bit 1 as well (0x03 / 0x0c) so a press and release between two
 * polls reads as a click. Release bits clear after about 100 ms, back to the
 * idle 0. Center (channel 0, reg6 bits 0-1) uses the same encoding. */
static int mikey_trace = -1;

/* Top-plug detect is GPIO group 10 bit 6 (pin 86, GPIODAT 0x3CF00144).
 * The guest TopPlugTask watches this line; a change posts event 7 to
 * HPhoneDetTask, which starts Mikey accessory detection. The headset is
 * always presented, but it appears as a real insertion after the guest first
 * samples the line, so the guest sees the plug edge it expects. */
#define JACK_GPIO_OFF   (0x144u / 4u)
#define JACK_GPIO_BIT   6u
static int jack_plugged = -1;
static uint64_t jack_plug_at_us;
static int jack_trace = -1;

static void jack_reset(void) {
    jack_plugged = 0;
    jack_plug_at_us = 0;
}

/* Pin 86 is EIC group word 6-(86>>5)=4, bit (86&7)+((3-((86>>3)&3))*8)=14.
 * Word 4 reaches VIC0 line 2. The guest arms this pin (INTEN +0xD0 bit 14)
 * and registers an event callback from TopPlugTask's watcher; the rising edge
 * must raise the EIC latch so the guest gets the interrupt. */
static void jack_raise_eic(void) {
    s5l.eic[0x0b0u / 4u] |= 1u << 14;
    eic_update_levels();
}

static void jack_tick(void) {
    if (jack_trace < 0) jack_trace = getenv("JACK_TRACE") != NULL;
    if (jack_plugged < 0) jack_reset();
    if (!jack_plugged && jack_plug_at_us && cpu_guest_time_us() >= jack_plug_at_us) {
        jack_plugged = 1;
        s5l.gpio[JACK_GPIO_OFF] |= 1u << JACK_GPIO_BIT;
        jack_raise_eic();
        if (jack_trace)
            fprintf(stderr, "jack: pin 86 -> 1 at guest %llu ms (eic intstat %08x inten %08x vic0 %08x)\n",
                    (unsigned long long)(cpu_guest_time_us() / 1000u),
                    s5l.eic[0x0b0u / 4u], s5l.eic[0x0d0u / 4u], s5l.vic[0].intenable);
    }
}

static void mikey_reset(void) {
    memset(s5l.mikey, 0, sizeof s5l.mikey);
    s5l.mikey[0] = 0x05u;                /* mode off after reset */
    s5l.mikey[4] = 0x44u;                /* headset: inline remote ID 2 + mic */
    s5l.mikey[6] = 0x28u;                /* accessory ID present, remote keys armed */
    s5l.mikey_evt_bits = 0;
    s5l.mikey_evt_until_us = 0;
    s5l.mikey6_evt_bits = 0;
    s5l.mikey6_evt_until_us = 0;
}

static void mikey_expire(uint64_t now_us) {
    if (s5l.mikey_evt_bits && now_us >= s5l.mikey_evt_until_us) {
        s5l.mikey[5] &= (uint8_t)~s5l.mikey_evt_bits;
        s5l.mikey_evt_bits = 0;
    }
    if (s5l.mikey6_evt_bits && now_us >= s5l.mikey6_evt_until_us) {
        s5l.mikey[6] &= (uint8_t)~s5l.mikey6_evt_bits;
        s5l.mikey6_evt_bits = 0;
    }
}

static uint8_t mikey_read_reg(uint8_t reg) {
    reg &= 7u;
    mikey_expire(cpu_guest_time_us());
    if (mikey_trace < 0) mikey_trace = getenv("MIKEY_TRACE") != NULL;
    if (mikey_trace) fprintf(stderr, "mikey: rd %u -> %02x\n", reg, s5l.mikey[reg]);
    return s5l.mikey[reg];
}

/* Mikey's IRQ output is GPIO E6 (pin 118, EIC group 3 word +0x0AC bit 14,
 * VIC0 line 3). Guest MikeyTask registers a pin-118 handler (0x80833e4) that
 * signals event 0x3f; case 0x3f then runs the accessory detection (0x8079718).
 * The chip asserts the line once its mode is armed with a remote/mic headset
 * present, which is the final reg0 write (0xAD -> 0xAF -> (val & 0x77)==0x27)
 * at the end of the guest's Mikey init (0x80e9d9c). */
static void mikey_raise_irq(void) {
    s5l.eic[0x0acu / 4u] |= 1u << 14;
    eic_update_levels();
    if (mikey_trace) fprintf(stderr, "mikey: irq E6 (pin 118) raised\n");
}

static void mikey_write_reg(uint8_t reg, uint8_t val) {
    reg &= 7u;
    if (reg == 1u && (val & 0x80u)) {
        mikey_reset();
        return;
    }
    if (mikey_trace < 0) mikey_trace = getenv("MIKEY_TRACE") != NULL;
    if (mikey_trace) fprintf(stderr, "mikey: wr %u <= %02x\n", reg, val);
    s5l.mikey[reg] = val;
    if (reg == 0u && (val & 0x77u) == 0x27u && jack_plugged > 0)
        mikey_raise_irq();
}

static void mikey_volume_event(int up, int press) {
    uint8_t field = up ? 0x0cu : 0x03u;  /* channel 2 (vol+), channel 1 (vol-) */
    uint8_t pbit = up ? 0x04u : 0x01u;
    uint8_t rbit = up ? 0x08u : 0x02u;
    uint64_t now = cpu_guest_time_us();

    mikey_expire(now);
    if (press) {
        s5l.mikey_evt_bits &= (uint8_t)~field;
        s5l.mikey[5] = (uint8_t)((s5l.mikey[5] & ~field) | pbit);
    } else {
        s5l.mikey[5] |= rbit;
        s5l.mikey_evt_bits |= field;
        s5l.mikey_evt_until_us = now + 100000ull;
    }
    mikey_raise_irq();
}

/* Inline-remote center button: reg6 bits 0-1 use the same press, click and
 * release states as the volume channels. An explicit press stays latched
 * until the release; a click sets both bits so a short tap between polls is
 * still delivered. */
static void mikey_center_event(int press) {
    uint64_t now = cpu_guest_time_us();

    mikey_expire(now);
    if (press) {
        s5l.mikey6_evt_bits &= (uint8_t)~0x03u;
        s5l.mikey[6] = (uint8_t)((s5l.mikey[6] & ~0x03u) | 0x01u);
    } else {
        s5l.mikey[6] |= 0x02u;
        s5l.mikey6_evt_bits |= 0x03u;
        s5l.mikey6_evt_until_us = now + 100000ull;
    }
    mikey_raise_irq();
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
            } else if (s5l.i2c_dev == 0x39u) {
                mikey_write_reg(s5l.i2c_reg, data);
                s5l.i2c_reg++;
            }
        }
        return;
    }
    if (s5l.i2c_dev == 0x73u) {
        s5l.iicds = pmu_read(s5l.i2c_reg++);
    } else if (s5l.i2c_dev == 0x4au) {
        s5l.iicds = s5l.codec[s5l.i2c_reg & 0x7fu];
        s5l.i2c_reg = codec_next_reg(s5l.i2c_reg);
    } else if (s5l.i2c_dev == 0x39u) {
        s5l.iicds = mikey_read_reg(s5l.i2c_reg++);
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
    if (vtrace_enabled() && vt_last_us && vt_ata_n < 80u) {
        uint64_t vt_now = cpu_guest_time_us();
        if (vt_now <= vt_last_us + 10000000ull) {
            vt_ata_n++;
            fprintf(stderr, "vt: ata %s lba %llu count %u t_us %llu\n", how,
                    (unsigned long long)lba, (unsigned)n, (unsigned long long)vt_now);
        }
    }
    if (!ata_trace_on || ata_trace_n++ > 4000) return;
    fprintf(stderr, "ata: %s lba %llu count %u last %llu pc %08x lr %08x calls", how,
            (unsigned long long)lba, (unsigned)n,
            (unsigned long long)(n ? lba + n - 1 : lba), dev_access_pc(), dev_access_lr());
    /* The command is issued deep inside the guest's disk driver, so pc and lr
     * only name the driver. The callers that asked for the transfer are the
     * return addresses on the guest's stack: a word inside the OS image whose
     * preceding instruction is an ARM BL (cond 0xE, bits 27:24 = 0xB) or a
     * BLX register (0xE12FFF3x). Stale words can pass that test too, so the
     * list is a candidate call chain, innermost first, not a proven one. */
    uint32_t sp = dev_access_sp(), shown = 0;
    const uint8_t *st = s5l8702_ram_ptr(sp & ~3u, 256u * 4u);
    for (uint32_t i = 0; st && i < 256u && shown < 24u; i++) {
        uint32_t ra;
        memcpy(&ra, st + 4u * i, 4);
        if (ra < 0x08000004u || ra >= 0x08c00000u || (ra & 3u)) continue;
        const uint8_t *ip = s5l8702_ram_ptr(ra - 4u, 4u);
        uint32_t insn;
        if (!ip) continue;
        memcpy(&insn, ip, 4);
        if ((insn & 0xff000000u) == 0xeb000000u || (insn & 0xfffffff0u) == 0xe12fff30u) {
            fprintf(stderr, " %08x", ra);
            shown++;
        }
    }
    fputc('\n', stderr);
}

/* Read n 512-byte ATA sectors from lba and apply in-RAM RO overlay + ROCKBOX_ROOT exchange. */
static void s5l_ata_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    ata_trace("read", lba, n);
    save.disk_ops++;
    mach_disk_read(lba, n, buf);
    /* The movie identity tap is the same on both machines. Without it a
     * Classic/Rockbox movie never reaches the host decoder, because those
     * guests read the disk through this ATA model, not dev_ide.c. */
    media_disk_read(lba, n, buf);
    ro_ov_apply(lba, n, buf);
    rb_root_read(lba, n, buf);
}

/* Write n 512-byte ATA sectors to lba after undoing any ROCKBOX_ROOT exchange. */
static void s5l_ata_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    uint8_t *copy = NULL;

    ata_trace("write", lba, n);
    save.disk_ops++;
    const uint8_t *out = rb_root_write(lba, n, buf, &copy);
    if (getenv("DISK_RO_OVERLAY"))
        ro_ov_put(lba, n, out, 0);
    else if (getenv("PODIUM_DISK_VIEW")) {
        /* Write directly into the view's writable extents. A write-back
         * cache here filled 128 MiB and then mirrored its 262,144 sectors one
         * 512-byte pwrite at a time on the guest thread, holding a USB sync
         * near 4 MB/s. A sector with no writable store stays in RAM so the
         * guest still reads back what it wrote. */
        if (mach_disk_write(lba, n, out) != 0)
            ro_ov_put(lba, n, out, 0);
        else
            ro_ov_drop(lba, n);
    } else {
        mach_disk_write(lba, n, out);
        ro_ov_put(lba, n, out, 0);
    }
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

/* Longest a finished playback item waits for the driver to acknowledge the
 * channel's previous terminal count, in microseconds (see s5l8702_tick). Long
 * enough for a guest interrupt that runs late on a loaded host, short against
 * any playback buffer a driver keeps queued. */
#define AUDIO_TC_HOLD_US 20000ull

/* The panel's frame-sync output, one edge per refresh, on GPIO pin 55: external
 * interrupt word 6 - (55 >> 5) = 5, bit (55 & 7) + (3 - ((55 >> 3) & 3)) * 8 = 15,
 * which reaches VIC0 line 1. A display driver sends the picture to the panel
 * from this interrupt, and a film player retires the picture on screen and
 * shows the next one from it: without the edge a film stops at its first
 * picture. The period is a 60 Hz refresh; the panel's own rate was not measured. */
#define PANEL_SYNC_STAT  (0x0b4u / 4u)
#define PANEL_SYNC_EN    (0x0d4u / 4u)
#define PANEL_SYNC_BIT   (1u << 15)
#define PANEL_SYNC_US    16667u

/* Latch the edge that is due. Edges a late tick missed are dropped, as the
 * latch holds one, and a guest that has not armed the pin gets none. */
static void panel_sync_tick(uint64_t now_us) {
    if (!(s5l.eic[PANEL_SYNC_EN] & PANEL_SYNC_BIT) || now_us < s5l.panel_sync_us)
        return;
    s5l.panel_sync_us += PANEL_SYNC_US;
    if (s5l.panel_sync_us <= now_us)
        s5l.panel_sync_us = now_us + PANEL_SYNC_US;
    s5l.eic[PANEL_SYNC_STAT] |= PANEL_SYNC_BIT;
    eic_update_levels();
}

void s5l8702_tick(uint64_t now_us) {
    static uint64_t fm_guard_us;
    s5l.last_tick_us = now_us;
    i2c_deliver(now_us);
    panel_sync_tick(now_us);
    if (now_us - fm_guard_us >= 200000ull) {
        fm_guard_us = now_us;
        fm_audio_guard();
        acc_jack_guard();
        dock_jack_guard();
    }
    if (vpu_busy) {
        int bad;
        if (vpu_finished(&bad)) {
            vpu_busy = 0;
            if (bad) fprintf(stderr, "vpu: %d macroblocks not decoded\n", bad);
            vpu_raise(1u);
        }
    }
    for (int ch = 0; ch < 8; ch++) {
        if (s5l.tim[ch].cmd & 1u)
            timer_sync_ch(ch, now_us);
    }
    timer_recompute_irq();

    for (int w = 0; w < 2; w++) {
        for (int ch = 0; ch < 8; ch++) {
            if (!s5l.audio_dma_armed[w][ch] || now_us < s5l.audio_dma_due_us[w][ch])
                continue;
            struct pl080_ch *c = &s5l.dmac[w][ch];
            /* On the device a playback item takes its whole playing time, so
             * the driver's interrupt always runs between two terminal counts,
             * and a driver may count one finished task per interrupt (Rockbox
             * does). A tick that runs late here would finish the next item
             * microseconds after the last; both counts then share one
             * interrupt, the driver counts one, and it waits forever for a
             * completion the stopped channel never raises. So an item that
             * raises a count waits while this channel's previous count is
             * unacknowledged, for at most AUDIO_TC_HOLD_US after that count was
             * raised, so a driver that never acknowledges still plays. The
             * hold counts from the count, not from the item's end: after a
             * long stall every queued item is past its end, and timing from
             * there let three items finish in one burst. */
            if (dmac_audio_dest(c) && (c->ctl & (1u << 31)) &&
                (s5l.dmac_int_tc[w] & (1u << (unsigned)ch)) &&
                now_us - s5l.audio_dma_tc_us[w][ch] < AUDIO_TC_HOLD_US)
                continue;
            s5l.audio_dma_armed[w][ch] = 0;
            if (dmac_audio_src(c)) {
                uint64_t due = s5l.audio_dma_due_us[w][ch];
                if (now_us - due > 100000ull) due = now_us;
                dmac_capture_fill(w, ch);
                if (c->ctl & (1u << 31)) {
                    s5l.dmac_int_tc[w] |= (1u << (unsigned)ch);
                    vic_raise(0, w ? IRQ_DMAC1 : IRQ_DMAC0, 1);
                }
                if (c->lli) {
                    uint32_t lli_addr = c->lli & ~3u;
                    dmac_load_lli(w, ch, lli_addr);
                    if ((c->cfg & 1u) && dmac_audio_src(c)) {
                        uint32_t count = c->ctl & 0xfffu;
                        if (!count) count = 1u;
                        uint32_t swidth = 1u << ((c->ctl >> 18) & 3u);
                        if (swidth > 4u) swidth = 4u;
                        s5l.audio_dma_due_us[w][ch] = due + dmac_capture_dur(w, ch, count * swidth);
                        s5l.audio_dma_armed[w][ch] = 1;
                    }
                } else {
                    c->cfg &= ~1u;
                }
                continue;
            }
            if (c->ctl & (1u << 31)) {
                s5l.dmac_int_tc[w] |= (1u << (unsigned)ch);
                s5l.audio_dma_tc_us[w][ch] = now_us;
                vic_raise(0, w ? IRQ_DMAC1 : IRQ_DMAC0, 1);
            }
            if (c->lli) {
                uint32_t lli_addr = c->lli & ~3u;
                /* The next buffer starts where the last one ended, not when this
                 * tick noticed: timing from now_us added each tick's lateness
                 * to every 23 ms buffer, and the stream ran ~0.6 % slow, which
                 * aplay heard as an underrun every ~11 s. A deadline more than
                 * 100 ms old (the guest stalled) restarts from now. */
                uint64_t due = s5l.audio_dma_due_us[w][ch];
                if (now_us - due > 100000ull) due = now_us;
                dmac_load_lli(w, ch, lli_addr);
                dmac_drain_channel(w, ch, due);
            } else if (!dmac_audio_dest(c)) {
                c->cfg &= ~1u;
            }
            /* An audio channel at the terminal link keeps CONF.E set. Rockbox
             * extends the chain from its terminal-count ISR and panics if E is
             * already clear; the next LLI write rearms the tick above. */
        }
    }
}

uint64_t s5l8702_next_deadline_us(void) {
    uint64_t earliest = 0;
    uint64_t now = s5l.last_tick_us;
    int need_host_now = (s5l.wheel_touching || s5l.wheel_queue ||
                         s5l.wheel_release_wait || s5l.wheel_btn_repeats > 0);
    uint64_t host_now = need_host_now ? wheel_host_us() : 0;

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
    if (vpu_busy && (!earliest || now + 1000u < earliest))
        earliest = now + 1000u;         /* ask the decoder's thread again */
    if ((s5l.eic[PANEL_SYNC_EN] & PANEL_SYNC_BIT) &&
        (!earliest || s5l.panel_sync_us < earliest))
        earliest = s5l.panel_sync_us;
    for (int w = 0; w < 2; w++)
        for (int ch = 0; ch < 8; ch++)
            if (s5l.audio_dma_armed[w][ch] && (!earliest || s5l.audio_dma_due_us[w][ch] < earliest))
                earliest = s5l.audio_dma_due_us[w][ch];
    if (s5l.wheel_touching || s5l.wheel_queue) {
        uint64_t delta = (s5l.wheel_next_us > host_now) ? (s5l.wheel_next_us - host_now) : 50ull;
        uint64_t d = now + delta;
        if (!earliest || d < earliest) earliest = d;
    }
    if (s5l.wheel_release_wait) {
        uint64_t delta = (s5l.wheel_release_at > host_now) ? (s5l.wheel_release_at - host_now) : 50ull;
        uint64_t d = now + delta;
        if (!earliest || d < earliest) earliest = d;
    }
    if (s5l.wheel_btn_repeats > 0) {
        uint64_t delta = (s5l.wheel_btn_next_us > host_now) ? (s5l.wheel_btn_next_us - host_now) : 50ull;
        uint64_t d = now + delta;
        if (!earliest || d < earliest) earliest = d;
    }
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
    char audio[96];
    i2s_status(audio, sizeof audio);
    snprintf(buf, (size_t)len,
             "s5l8702 vic0=%08x/%08x vic1=%08x bl=%d hold=%d wfi=%d sctlr=%04x ttb=%08x dctl=%08x l0=%08x frgo=%u ata=%u/%u blr=%02x/%02x usb=%u/%u %s",
             s5l.vic_raw[0], s5l.vic[0].intenable, s5l.vic_raw[1],
             s5l.backlight_level, s5l.hold_on, s5l.wfi_sleeping,
             s5l.cp15_sctlr, s5l.cp15_ttb, s5l.disp_reg[0x008 / 4],
             s5l.disp_reg[0x060 / 4],
             s5l.lcd_frgo_count, s5l.ata_dma_reads, s5l.ata_dma_writes,
             s5l.pmu[0x28], s5l.pmu[0x29],
             s5l.usb_otg_rd, s5l.usb_otg_wr, audio);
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


/* ---------- S5L8702 JPEG IDCT engine (0x39600000) ----------
 * The photo viewer Huffman-decodes a JPEG in software and uses this block as
 * an IDCT accelerator: 64-entry quantization tables and 300 4:2:0 MCUs of
 * coefficients in guest RAM, a CTRL write, then per-MCU reads of the staged
 * Y/Cb/Cr buffers and its own YUV->RGB conversion. Register layout, IDCT
 * scaling, byte order and staging follow the freemyipod QEMU s5l8702-jpeg
 * device, which was matched against this guest. */
#define JPEG_BASE             0x39600000u
#define JPEG_SIZE             0x00100000u
#define JPEG_REG_QTABLE1      0x41200u
#define JPEG_REG_QTABLE2      0x41300u
#define JPEG_REG_CTRL         0x5000Cu
#define JPEG_REG_COEFF_BLOCKS 0x60018u
#define JPEG_REG_OUT_YPLANE   0x6002Cu
#define JPEG_REG_OUT_CBPLANE  0x6003Cu
#define JPEG_REG_OUT_CRPLANE  0x6004Cu
#define JPEG_UNK1             0x60000u
#define JPEG_MCU_COUNT        300u

typedef struct { uint32_t coeff[0x40]; } jpeg_block;
typedef struct { jpeg_block lum[4], chromb, chromr; } jpeg_mcu;
typedef struct {
    double yplane[16][16];
    double crplane[16][16];
    double cbplane[16][16];
} jpeg_decoded_mcu;

static const uint8_t jpeg_zigzag[64] = {
     0,  1,  5,  6, 14, 15, 27, 28,
     2,  4,  7, 13, 16, 26, 29, 42,
     3,  8, 12, 17, 25, 30, 41, 43,
     9, 11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54,
    20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61,
    35, 36, 48, 49, 57, 58, 62, 63
};

static double jpeg_idct_lookup[8][8][8][8];
static int jpeg_idct_ready;

static uint8_t jpeg_clamp(double x) {
    if (x < 0) return 0;
    if (x > 255) return 255;
    return (uint8_t)x;
}

static int jpeg_guest_read(uint32_t addr, void *dst, uint32_t len) {
    uint8_t *p = s5l8702_ram_ptr(addr, len);
    if (p) { memcpy(dst, p, len); return 0; }
    uint8_t *d = dst;
    for (uint32_t i = 0; i < len; i++) {
        uint8_t *q = s5l8702_ram_ptr(addr + i, 1u);
        if (!q) return -1;
        d[i] = *q;
    }
    return 0;
}

static int jpeg_guest_write(uint32_t addr, const void *src, uint32_t len) {
    uint8_t *p = s5l8702_ram_ptr(addr, len);
    if (p) { memcpy(p, src, len); return 0; }
    const uint8_t *s = src;
    for (uint32_t i = 0; i < len; i++) {
        uint8_t *q = s5l8702_ram_ptr(addr + i, 1u);
        if (!q) return -1;
        *q = s[i];
    }
    return 0;
}

static void jpeg_idct_init(void) {
    if (jpeg_idct_ready) return;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            for (int u = 0; u < 8; u++)
                for (int v = 0; v < 8; v++) {
                    double cu = (u == 0) ? (1.0 / sqrt(2.0)) : 1.0;
                    double cv = (v == 0) ? (1.0 / sqrt(2.0)) : 1.0;
                    jpeg_idct_lookup[y][x][u][v] =
                        cu * cv * cos(((2 * x + 1) * u * M_PI) / 16.0) *
                        cos(((2 * y + 1) * v * M_PI) / 16.0);
                }
    jpeg_idct_ready = 1;
}

static int jpeg_decode(void) {
    uint32_t coeff_addr = s5l.jpeg_coeff_blocks;
    jpeg_mcu *mcu = malloc(sizeof(jpeg_mcu) * JPEG_MCU_COUNT);
    if (!mcu) return -1;
    if (jpeg_guest_read(coeff_addr, mcu, sizeof(jpeg_mcu) * JPEG_MCU_COUNT) != 0) {
        free(mcu);
        return -1;
    }
    jpeg_idct_init();

    for (unsigned i = 0; i < JPEG_MCU_COUNT; i++) {
        jpeg_decoded_mcu dm;
        int32_t dct_matrix[8][8];

        /* Luminance: four 8x8 blocks, 2x2 per MCU. */
        for (int du_row = 0; du_row < 2; du_row++) {
            for (int du_col = 0; du_col < 2; du_col++) {
                const jpeg_block *blk = &mcu[i].lum[du_row * 2 + du_col];
                for (int l = 0; l < 0x40; l++)
                    dct_matrix[l / 8][l % 8] =
                        (int32_t)(__builtin_bswap32(blk->coeff[jpeg_zigzag[l]]) *
                                  s5l.jpeg_qtable1[l]);
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        double sum = 0;
                        for (int u = 0; u < 8; u++)
                            for (int v = 0; v < 8; v++)
                                sum += jpeg_idct_lookup[y][x][u][v] * dct_matrix[u][v];
                        dm.yplane[du_col * 8 + y][du_row * 8 + x] = round(sum / 4 + 128);
                    }
                }
            }
        }

        /* Chrominance: one 8x8 Cb and one 8x8 Cr block. */
        for (int l = 0; l < 0x40; l++)
            dct_matrix[l / 8][l % 8] =
                (int32_t)(__builtin_bswap32(mcu[i].chromb.coeff[jpeg_zigzag[l]]) *
                          s5l.jpeg_qtable2[l]);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                double sum = 0;
                for (int u = 0; u < 8; u++)
                    for (int v = 0; v < 8; v++)
                        sum += jpeg_idct_lookup[y][x][u][v] * dct_matrix[u][v];
                dm.cbplane[y][x] = round(sum / 4 + 128);
            }
        for (int l = 0; l < 0x40; l++)
            dct_matrix[l / 8][l % 8] =
                (int32_t)(__builtin_bswap32(mcu[i].chromr.coeff[jpeg_zigzag[l]]) *
                          s5l.jpeg_qtable2[l]);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                double sum = 0;
                for (int u = 0; u < 8; u++)
                    for (int v = 0; v < 8; v++)
                        sum += jpeg_idct_lookup[y][x][u][v] * dct_matrix[u][v];
                dm.crplane[y][x] = round(sum / 4 + 128);
            }

        /* Scatter into the full 320x240 Y and 160x120 Cb/Cr planes. */
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                s5l.jpeg_y[(i % 20) * 16 + (i / 20) * 16 * 320 + (unsigned)y * 320 + (unsigned)x] =
                    jpeg_clamp(dm.yplane[x][y]);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                unsigned off = (i % 20) * 8 + (i / 20) * 8 * 160 + (unsigned)y * 160 + (unsigned)x;
                s5l.jpeg_cb[off] = jpeg_clamp(dm.cbplane[x][y]);
                s5l.jpeg_cr[off] = jpeg_clamp(dm.crplane[x][y]);
            }
    }
    free(mcu);

    /* The hardware returns each 4-pixel group in reverse byte order. */
    for (unsigned i = 0; i < 320 * 240; i += 4) {
        uint8_t a = s5l.jpeg_y[i], b = s5l.jpeg_y[i + 1];
        s5l.jpeg_y[i] = s5l.jpeg_y[i + 3];
        s5l.jpeg_y[i + 3] = a;
        s5l.jpeg_y[i + 1] = s5l.jpeg_y[i + 2];
        s5l.jpeg_y[i + 2] = b;
    }
    for (unsigned i = 0; i < 160 * 120; i += 4) {
        uint8_t a = s5l.jpeg_cb[i], b = s5l.jpeg_cb[i + 1];
        s5l.jpeg_cb[i] = s5l.jpeg_cb[i + 3];
        s5l.jpeg_cb[i + 3] = a;
        s5l.jpeg_cb[i + 1] = s5l.jpeg_cb[i + 2];
        s5l.jpeg_cb[i + 2] = b;
        a = s5l.jpeg_cr[i]; b = s5l.jpeg_cr[i + 1];
        s5l.jpeg_cr[i] = s5l.jpeg_cr[i + 3];
        s5l.jpeg_cr[i + 3] = a;
        s5l.jpeg_cr[i + 1] = s5l.jpeg_cr[i + 2];
        s5l.jpeg_cr[i + 2] = b;
    }
    return 0;
}

static void jpeg_trigger(void) {
    if (!s5l.jpeg_valid) {
        if (jpeg_decode() != 0) return;
        s5l.jpeg_valid = 1;
        /* Full planes for the guest's software YUV conversion buffers. */
        uint32_t base = s5l.jpeg_out_cr + 0x10000u;
        jpeg_guest_write(base, s5l.jpeg_y, 320 * 240);
        jpeg_guest_write(base + 0x12C00u, s5l.jpeg_cb, 160 * 120);
        jpeg_guest_write(base + 0x12C00u + 0x4B00u, s5l.jpeg_cr, 160 * 120);
    }

    unsigned mcu_idx = s5l.jpeg_triggers / 3u;
    if (mcu_idx >= JPEG_MCU_COUNT) mcu_idx = JPEG_MCU_COUNT - 1u;
    unsigned mc_col = mcu_idx % 20u;
    unsigned mc_row = mcu_idx / 20u;

    uint8_t y_stage[8 * 32], cb_stage[8 * 32], cr_stage[8 * 32];
    memset(y_stage, 0, sizeof y_stage);
    memset(cb_stage, 0, sizeof cb_stage);
    memset(cr_stage, 0, sizeof cr_stage);
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 16; c++) {
            y_stage[r * 32 + c] =
                s5l.jpeg_y[(mc_row * 16 + (unsigned)r) * 320 + mc_col * 16 + (unsigned)c];
            cb_stage[r * 32 + c] =
                s5l.jpeg_y[(mc_row * 16 + 8 + (unsigned)r) * 320 + mc_col * 16 + (unsigned)c];
        }
        for (int c = 0; c < 8; c++) {
            cr_stage[r * 32 + c] =
                s5l.jpeg_cb[(mc_row * 8 + (unsigned)r) * 160 + mc_col * 8 + (unsigned)c];
            cr_stage[r * 32 + 8 + c] =
                s5l.jpeg_cr[(mc_row * 8 + (unsigned)r) * 160 + mc_col * 8 + (unsigned)c];
        }
    }
    jpeg_guest_write(s5l.jpeg_out_y, y_stage, sizeof y_stage);
    jpeg_guest_write(s5l.jpeg_out_cb, cb_stage, sizeof cb_stage);
    jpeg_guest_write(s5l.jpeg_out_cr, cr_stage, sizeof cr_stage);

    s5l.jpeg_triggers++;
    if (s5l.jpeg_triggers >= JPEG_MCU_COUNT * 3u) {
        s5l.jpeg_triggers = 0;
        s5l.jpeg_valid = 0;
    }
}

static uint32_t jpeg_read(uint32_t off) {
    if (off == JPEG_UNK1) return 0xffffffffu;
    return 0;
}

static void jpeg_write(uint32_t off, uint32_t val) {
    static int trace = -1;
    static unsigned trace_lines;
    if (trace < 0) trace = getenv("VPOD_JPEG_TRACE") != NULL;
    if (trace && trace_lines < 400u) {
        trace_lines++;
        fprintf(stderr, "jpeg wr 0x%05x <= 0x%08x pc 0x%08x\n", off, val, dev_access_pc());
    }
    if (off >= JPEG_REG_QTABLE1 && off < JPEG_REG_QTABLE1 + 0x100u) {
        s5l.jpeg_qtable1[(off - JPEG_REG_QTABLE1) / 4u] = val;
    } else if (off >= JPEG_REG_QTABLE2 && off < JPEG_REG_QTABLE2 + 0x100u) {
        s5l.jpeg_qtable2[(off - JPEG_REG_QTABLE2) / 4u] = val;
    } else if (off == JPEG_REG_CTRL) {
        jpeg_trigger();
    } else if (off == JPEG_REG_COEFF_BLOCKS) {
        s5l.jpeg_coeff_blocks = val;
    } else if (off == JPEG_REG_OUT_YPLANE) {
        s5l.jpeg_out_y = val;
    } else if (off == JPEG_REG_OUT_CBPLANE) {
        s5l.jpeg_out_cb = val;
    } else if (off == JPEG_REG_OUT_CRPLANE) {
        s5l.jpeg_out_cr = val;
    }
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
        uint32_t off = a - I2S0_BASE;
        uint32_t o = off / 4u;
        if (off == 0x38u) {
            *out = capture_word();
            if (capture_trace_on()) {
                static unsigned n;
                if (n++ < 8u)
                    fprintf(stderr, "capture: i2s RXDB -> 0x%08x\n", *out);
            }
            return 0;
        }
        *out = (o < sizeof s5l.i2s_reg / 4u) ? s5l.i2s_reg[o] : 0;
        /* IISCON bit 1 is TX FIFO ready. The boot's first-sample path at
         * 0x22008948 polls it (`ldr r0,[r4]; tst r0,#2`) with r4 the I2S
         * base before any FIFO or DMA write; a bare register file never
         * sets it and the guest parks there. */
        if (off == 0) *out |= 0x2u;
        if (off == 0x3cu && i2s_rx_running()) *out |= 0x1u;
        if (capture_trace_on() && off == 0x3cu) {
            static unsigned n;
            if (n++ < 8u)
                fprintf(stderr, "capture: i2s STATUS -> 0x%08x\n", *out);
        }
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
    if (a - VPU_BASE < VPU_SIZE) {
        uint32_t o = (a - VPU_BASE) / 4u;
        *out = (o < sizeof s5l.vpu / 4u) ? s5l.vpu[o] : 0;
        return 0;
    }
    if (a - SM1_BASE < SM1_SIZE) {
        uint32_t o = (a - SM1_BASE) / 4u;
        *out = (o < sizeof s5l.sm1 / 4u) ? s5l.sm1[o] : 0;
        sm1_trace(0, a - SM1_BASE, *out);
        return 0;
    }
    if (a - SHA1_BASE < SHA1_SIZE) {
        uint32_t o = (a - SHA1_BASE) / 4u;
        *out = (o < sizeof s5l.sha / 4u) ? s5l.sha[o] : 0;
        return 0;
    }
    if (a - AES_BASE < AES_SIZE) {
        uint32_t o = (a - AES_BASE) / 4u;
        *out = (o < sizeof s5l.aes / 4u) ? s5l.aes[o] : 0;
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
        int port = (int)((a - UART0_BASE) / 0x4000u);
        uint32_t o = (a - UART0_BASE) & 0xffu;
        *out = uartc_read(port, o);
        if (port == 0 && uart_trace()) {
            if (o == UARTC_URXH)
                fprintf(stderr, "uart0 rx %02x pc=%08x\n", *out & 0xffu, dev_access_pc());
            else if (o == UARTC_UTRSTAT && *out)
                fprintf(stderr, "uart0 status %08x\n", *out);
        }
        /* The guest drains the FIFO one byte at a time; refill it after each
         * receive so a packet longer than the FIFO arrives in one read loop. */
        if (port == 0 && o == UARTC_URXH)
            uart0_pump();
        if (port >= 0 && port < 4)
            vic_raise(0, (int)(IRQ_UART0 + (unsigned)port), uartc_irq(port));
        return 0;
    }
    if (a - GPIO_BASE < GPIO_SIZE) {
        uint32_t o = (a - GPIO_BASE) / 4u;
        if (o == 0x144u / 4u) {
            if (jack_plugged < 0) jack_reset();
            if (jack_trace < 0) jack_trace = getenv("JACK_TRACE") != NULL;
            if (!jack_plugged && !jack_plug_at_us)
                jack_plug_at_us = cpu_guest_time_us() + 300000ull;
            jack_tick();
            s5l.gpio[o] = (s5l.gpio[o] & ~(1u << JACK_GPIO_BIT)) |
                          (jack_plugged ? (1u << JACK_GPIO_BIT) : 0u);
            if (jack_trace) {
                static int reads;
                if (reads < 16) {
                    reads++;
                    fprintf(stderr, "jack: pin 86 read %d pc %08x -> %d gt=%llu ms\n",
                            reads, dev_access_pc(), jack_plugged,
                            (unsigned long long)(cpu_guest_time_us() / 1000u));
                }
            }
        }
        /* The retail power path reads two board inputs beside the PMU: group 12
         * PDAT bit 3 (0x3CF00184), "USB inserted", high with a USB host; and
         * group 11 PDAT bit 4 (0x3CF00164), the charger's open-drain status, low
         * while it charges. A wall adapter has no USB host but does pull the
         * charger low, so the charge letter alone drives bit 4. */
        if (o == 0x184u / 4u)
            s5l.gpio[o] = (s5l.gpio[o] & ~(1u << 3)) | (pmu_vbus() ? (1u << 3) : 0u);
        if (o == 0x164u / 4u)
            s5l.gpio[o] = (s5l.gpio[o] & ~(1u << 4)) |
                          (s5l.batt_state == 'c' ? 0u : (1u << 4));
        *out = (o < sizeof s5l.gpio / 4u) ? s5l.gpio[o] : 0;
        return 0;
    }
    if (a - RNG_BASE < RNG_SIZE) {
        s5l.rng_state = s5l.rng_state * 1664525u + 1013904223u;
        *out = s5l.rng_state;
        return 0;
    }
    if (a - WDT_BASE < WDT_SIZE) { *out = 0; return 0; }
    if (a - JPEG_BASE < JPEG_SIZE) {
        *out = jpeg_read(a - JPEG_BASE);
        return 0;
    }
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

/* Handle writes to S5L8702 SHA-1 engine (FIFO +0x40..0x7c or memory DMA +0x80..0x8c).
 *
 * The hash registers +0x20..+0x30 hold the state as five byte-swapped words
 * (the digest in byte order). The OS keeps one engine for many hash contexts:
 * it saves a context by reading those registers (0x08087528) and restores it
 * by writing them back (0x08091c60) before a chained start (control 10, bit 3
 * set, issued by 0x0808171c). A chained start therefore continues from what
 * the registers hold. Continuing from the engine's last internal state
 * instead hands the second of two interleaved contexts the first one's state:
 * the HMAC that signs the iTunesDB (its inner and outer hashes interleave)
 * then never verifies, and the OS shows an empty library (measured
 * 2026-12-12: JOHNJ's database read whole, "No Music"). A chained start with
 * no register write in between keeps the internal state, which is the same
 * value the registers were last given. */
static void sha1_write(uint32_t off, uint32_t val) {
    if (off / 4u < sizeof s5l.sha / 4u)
        s5l.sha[off / 4u] = val;
    if (off >= 0x20u && off < 0x34u)
        s5l.sha_h_written = 1;
    if (off == 0x04u && (val & 1u)) {
        s5l.sha_h[0] = 0x67452301u;
        s5l.sha_h[1] = 0xefcdab89u;
        s5l.sha_h[2] = 0x98badcfeu;
        s5l.sha_h[3] = 0x10325476u;
        s5l.sha_h[4] = 0xc3d2e1f0u;
        memset(&s5l.sha[0x20 / 4], 0, 20u);
        s5l.sha_h_written = 0;
        return;
    }
    if (off == 0x00u && (val & 2u)) {
        if (getenv("SHA1TRACE")) {
            uint32_t addr = (s5l.sha[0x80 / 4] & 1u) ? s5l.sha[0x84 / 4] : 0;
            uint32_t sz = (s5l.sha[0x80 / 4] & 1u) ? s5l.sha[0x8c / 4] : 64;
            const uint8_t *p = s5l8702_ram_ptr(addr, 4);
            fprintf(stderr, "sha1: start chain=%u memdma=%u addr=0x%08x size=%u first=%02x%02x%02x%02x\n",
                    (val & 8u) != 0, (s5l.sha[0x80 / 4] & 1u) != 0, addr, sz,
                    p ? p[0] : 0, p ? p[1] : 0, p ? p[2] : 0, p ? p[3] : 0);
            /* The HMAC key block (fixed 18 bytes + GUID-derived 16) is the one
             * 64-byte chained start; dump it so the GUID the guest used is
             * visible, not inferred. */
            if ((val & 8u) && sz == 64 && addr) {
                const uint8_t *k = s5l8702_ram_ptr(addr, 64);
                if (k) {
                    fprintf(stderr, "sha1: key ");
                    for (int i = 0; i < 64; i++) fprintf(stderr, "%02x", k[i]);
                    fprintf(stderr, "\n");
                }
            }
        }
        if (!(val & 8u)) {
            s5l.sha_h[0] = 0x67452301u;
            s5l.sha_h[1] = 0xefcdab89u;
            s5l.sha_h[2] = 0x98badcfeu;
            s5l.sha_h[3] = 0x10325476u;
            s5l.sha_h[4] = 0xc3d2e1f0u;
        } else if (s5l.sha_h_written) {
            /* A restored context: undo the byte swap the registers carry. */
            for (int i = 0; i < 5; i++) {
                uint32_t r = s5l.sha[0x20 / 4 + i];
                s5l.sha_h[i] = ((r & 0xffu) << 24) | ((r & 0xff00u) << 8) |
                               ((r >> 8) & 0xff00u) | ((r >> 24) & 0xffu);
            }
        }
        s5l.sha_h_written = 0;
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
        if (getenv("SHA1TRACE")) {
            /* The guest's own digest after this chain, over the bytes at addr
             * for size bytes. The last line of an HMAC run is the hash58 the
             * guest compares with the database's stored field. */
            uint32_t addr = (s5l.sha[0x80 / 4] & 1u) ? s5l.sha[0x84 / 4] : 0;
            uint32_t sz = (s5l.sha[0x80 / 4] & 1u) ? s5l.sha[0x8c / 4] : 64;
            fprintf(stderr, "sha1: digest chain=%u addr=0x%08x size=%u d=%08x%08x%08x%08x%08x\n",
                    (val & 8u) != 0, addr, sz,
                    s5l.sha_h[0], s5l.sha_h[1], s5l.sha_h[2], s5l.sha_h[3], s5l.sha_h[4]);
        }
        s5l.sha[0] &= ~3u; /* busy=0, start=0; bit 3 (chain) preserved for next chunk */
    }
}

/* ---------- AES engine (0x38C00000) ----------
 *
 * The SoC's AES-128 block. The OS drives it from one routine (guest
 * 0x0802e87c in the 2.0.5 body, reached through 0x0802ea90), and that routine
 * is the whole contract modelled here:
 *
 *   +0x6C  key select: 0 = the key in +0x5C..+0x68; any other value names a
 *          key held inside the silicon, which this machine does not have
 *   +0x5C..+0x68  the 128-bit key, four big-endian words (key byte 0 is the
 *          most significant byte of +0x5C)
 *   +0x74..+0x80  the CBC IV, four big-endian words (zero when the caller
 *          passes none)
 *   +0x14  bit 0 = 1 to encrypt, 0 to decrypt; bits 3:1 = 7 is the only mode
 *          the OS selects (chained, AES-128)
 *   +0x28 / +0x24  input address / size in bytes (the OS also mirrors the
 *          size into +0x18, +0x2C, +0x34 and the input address into +0x30)
 *   +0x20  output address
 *   +0x0C  status: bit 0 = the operation finished; writing a 1 clears a bit
 *          (the OS writes 7 before starting)
 *   +0x04  writing 1 starts the operation; the OS then polls +0x0C bit 0
 *
 * The operation completes inside the write to +0x04, so the guest's poll sees
 * it at once. A request this machine cannot carry out faithfully (a silicon
 * key, another mode, a size that is not whole blocks, memory it does not map)
 * still finishes, leaves the output untouched and says so once on stderr:
 * inventing bytes for a key we do not have would hand the guest garbage that
 * looks like data. No interrupt is raised; the OS polls. */

static uint8_t aes_sbox[256], aes_isbox[256];

/* Multiply by x in GF(2^8) with the AES polynomial x^8+x^4+x^3+x+1. */
static uint8_t aes_xtime(uint8_t x) {
    return (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0u));
}

/* General GF(2^8) product, for the inverse column mix. */
static uint8_t aes_mul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    while (b) {
        if (b & 1u) p ^= a;
        a = aes_xtime(a);
        b >>= 1;
    }
    return p;
}

/* Build the S-box and its inverse once: walk the multiplicative group with
 * generator 3 and its inverse, then apply the AES affine map. Computing the
 * table avoids 512 hand-copied constants; the known-answer test proves it. */
static void aes_tables(void) {
    uint8_t p = 1, q = 1;
    if (aes_sbox[0] == 0x63u) return;
    do {
        p = (uint8_t)(p ^ aes_xtime(p));          /* p *= 3 */
        q ^= (uint8_t)(q << 1);                   /* q /= 3 */
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80u) q ^= 0x09u;
        uint8_t x = (uint8_t)(q ^ (uint8_t)((q << 1) | (q >> 7)) ^
                              (uint8_t)((q << 2) | (q >> 6)) ^
                              (uint8_t)((q << 3) | (q >> 5)) ^
                              (uint8_t)((q << 4) | (q >> 4)));
        aes_sbox[p] = (uint8_t)(x ^ 0x63u);
    } while (p != 1);
    aes_sbox[0] = 0x63u;
    for (int i = 0; i < 256; i++) aes_isbox[aes_sbox[i]] = (uint8_t)i;
}

/* Expand a 128-bit key into the 11 round keys (176 bytes). */
static void aes128_expand(const uint8_t key[16], uint8_t rk[176]) {
    uint8_t rcon = 1;
    memcpy(rk, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4] = { rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1] };
        if (i % 16 == 0) {                         /* RotWord, SubWord, Rcon */
            uint8_t u = t[0];
            t[0] = (uint8_t)(aes_sbox[t[1]] ^ rcon);
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[u];
            rcon = aes_xtime(rcon);
        }
        for (int j = 0; j < 4; j++) rk[i + j] = (uint8_t)(rk[i - 16 + j] ^ t[j]);
    }
}

/* One block. The state is the 16 bytes in memory order: byte i sits in row
 * i % 4, column i / 4, as the standard defines it. */
static void aes128_block(const uint8_t rk[176], uint8_t s[16], int encrypt) {
    uint8_t t[16];
    if (encrypt) {
        for (int i = 0; i < 16; i++) s[i] ^= rk[i];
        for (int r = 1; r <= 10; r++) {
            for (int i = 0; i < 16; i++)           /* SubBytes + ShiftRows */
                t[i] = aes_sbox[s[((i / 4 + i % 4) % 4) * 4 + i % 4]];
            if (r != 10) {                         /* MixColumns */
                for (int c = 0; c < 4; c++) {
                    uint8_t *a = &t[c * 4], all = (uint8_t)(a[0] ^ a[1] ^ a[2] ^ a[3]);
                    uint8_t a0 = a[0];
                    a[0] ^= (uint8_t)(all ^ aes_xtime((uint8_t)(a[0] ^ a[1])));
                    a[1] ^= (uint8_t)(all ^ aes_xtime((uint8_t)(a[1] ^ a[2])));
                    a[2] ^= (uint8_t)(all ^ aes_xtime((uint8_t)(a[2] ^ a[3])));
                    a[3] ^= (uint8_t)(all ^ aes_xtime((uint8_t)(a[3] ^ a0)));
                }
            }
            for (int i = 0; i < 16; i++) s[i] = (uint8_t)(t[i] ^ rk[r * 16 + i]);
        }
    } else {
        for (int i = 0; i < 16; i++) s[i] ^= rk[160 + i];
        for (int r = 9; r >= 0; r--) {
            for (int i = 0; i < 16; i++)           /* InvShiftRows + InvSubBytes */
                t[i] = aes_isbox[s[((i / 4 - i % 4 + 4) % 4) * 4 + i % 4]];
            for (int i = 0; i < 16; i++) t[i] ^= rk[r * 16 + i];
            if (r) {                               /* InvMixColumns */
                for (int c = 0; c < 4; c++) {
                    uint8_t *a = &t[c * 4];
                    uint8_t b0 = a[0], b1 = a[1], b2 = a[2], b3 = a[3];
                    a[0] = (uint8_t)(aes_mul(b0, 14) ^ aes_mul(b1, 11) ^ aes_mul(b2, 13) ^ aes_mul(b3, 9));
                    a[1] = (uint8_t)(aes_mul(b0, 9) ^ aes_mul(b1, 14) ^ aes_mul(b2, 11) ^ aes_mul(b3, 13));
                    a[2] = (uint8_t)(aes_mul(b0, 13) ^ aes_mul(b1, 9) ^ aes_mul(b2, 14) ^ aes_mul(b3, 11));
                    a[3] = (uint8_t)(aes_mul(b0, 11) ^ aes_mul(b1, 13) ^ aes_mul(b2, 9) ^ aes_mul(b3, 14));
                }
            }
            memcpy(s, t, 16);
        }
    }
}

/* The four big-endian key or IV words at register offset off, as bytes. */
static void aes_reg_bytes(uint32_t off, uint8_t out[16]) {
    for (int w = 0; w < 4; w++) {
        uint32_t v = s5l.aes[off / 4u + (uint32_t)w];
        out[w * 4 + 0] = (uint8_t)(v >> 24);
        out[w * 4 + 1] = (uint8_t)(v >> 16);
        out[w * 4 + 2] = (uint8_t)(v >> 8);
        out[w * 4 + 3] = (uint8_t)v;
    }
}

/* Report an unmodelled request once per kind, so a game launch that needs it
 * names the reason instead of failing silently. */
static void aes_refuse(int kind, const char *why, uint32_t a, uint32_t b) {
    static unsigned said;
    if (said & (1u << kind)) return;
    said |= 1u << kind;
    fprintf(stderr, "s5l8702: aes engine: %s (0x%x 0x%x); output left untouched\n", why, a, b);
}

/* +0x04 bit 0: run one operation over guest memory and mark it finished. */
static void aes_engine_go(void) {
    uint32_t ctl = s5l.aes[0x14 / 4], sel = s5l.aes[0x6c / 4];
    uint32_t in = s5l.aes[0x28 / 4], out = s5l.aes[0x20 / 4], len = s5l.aes[0x24 / 4];
    uint8_t key[16], iv[16], rk[176], blk[16], prev[16];
    uint8_t *src, *dst;

    if (sel != 0) {
        aes_refuse(0, "a key held in the silicon was selected", sel, 0);
    } else if (((ctl >> 1) & 7u) != 7u) {
        aes_refuse(1, "a mode the OS never selects", ctl, 0);
    } else if (len == 0 || (len & 15u)) {
        aes_refuse(2, "a size that is not whole 16-byte blocks", len, 0);
    } else if (!(src = s5l8702_ram_ptr(in, len)) || !(dst = s5l8702_ram_ptr(out, len))) {
        aes_refuse(3, "an address outside guest memory", in, out);
    } else {
        aes_tables();
        aes_reg_bytes(0x5c, key);
        aes_reg_bytes(0x74, iv);
        aes128_expand(key, rk);
        for (uint32_t pos = 0; pos < len; pos += 16u) {
            memcpy(blk, src + pos, 16);            /* in and out may overlap */
            if (ctl & 1u) {                        /* CBC encrypt */
                for (int i = 0; i < 16; i++) blk[i] ^= iv[i];
                aes128_block(rk, blk, 1);
                memcpy(iv, blk, 16);
            } else {                               /* CBC decrypt */
                memcpy(prev, blk, 16);
                aes128_block(rk, blk, 0);
                for (int i = 0; i < 16; i++) blk[i] ^= iv[i];
                memcpy(iv, prev, 16);
            }
            memcpy(dst + pos, blk, 16);
        }
    }
    s5l.aes[0x0c / 4] |= 1u;                       /* finished */
}

/* A guest write to the AES window: +0x0C clears status bits, +0x04 bit 0
 * starts, everything else is stored for the next operation. */
static void aes_engine_write(uint32_t off, uint32_t val) {
    if (off / 4u >= sizeof s5l.aes / 4u) return;
    if (off == 0x0cu) {
        s5l.aes[0x0c / 4] &= ~val;
        return;
    }
    s5l.aes[off / 4u] = val;
    if (off == 0x04u && (val & 1u)) aes_engine_go();
}

/* The guest word at addr, or 0 when the address is not guest RAM. */
static uint32_t ram_word(uint32_t addr) {
    const uint8_t *p = s5l8702_ram_ptr(addr, 4u);
    uint32_t w = 0;
    if (p) memcpy(&w, p, 4u);
    return w;
}

/* SM1_TRACE: log one DSP job as the OS posts it to the mailbox (+0x100), and
 * the playback state block at 0x08A172B4 the OS keeps for the DSP (0x0809A898
 * fills it, 0x080BDDA8 reads the decoded frame back through it). posted is the
 * address the OS wrote: bit 0 set means an SDRAM descriptor (0x080CD0F0). Each
 * descriptor is {next, control | length << 16, source, word 3}. Read-only. */
static void dsp_job_trace(uint32_t posted) {
    static int on = -1;
    static unsigned n;
    if (on < 0) on = getenv("SM1_TRACE") != NULL;
    if (!on || n >= 400u) return;
    n++;
    uint32_t S = 0x08a172b4u;
    fprintf(stderr, "dsp: job %08x S:", posted);
    for (unsigned i = 0; i < 12u; i++) fprintf(stderr, " %08x", ram_word(S + 4u * i));
    fputc('\n', stderr);
    uint32_t d = posted & ~3u;
    for (int k = 0; k < 4 && d && (posted & 1u); k++) {
        uint32_t nx = ram_word(d), ctl = ram_word(d + 4u), src = ram_word(d + 8u), w3 = ram_word(d + 12u);
        uint32_t len = ctl >> 16;
        const uint8_t *b = s5l8702_ram_ptr(src, len ? (len < 16u ? len : 16u) : 1u);
        fprintf(stderr, "dsp:  desc %08x next %08x ctl %04x len %u src %08x w3 %08x data", d, nx, ctl & 0xffffu, len, src, w3);
        for (unsigned i = 0; b && i < (len < 16u ? len : 16u); i++) fprintf(stderr, " %02x", b[i]);
        fputc('\n', stderr);
        d = nx & ~3u;
        if (!(nx & 1u)) break;
    }
    uint32_t st = ram_word(S + 4u), ring = ram_word(S + 12u);
    fprintf(stderr, "dsp:  status %08x: %08x %08x ring %08x: %08x %08x %08x %08x\n",
            st, ram_word(st), ram_word(st + 4u), ring, ram_word(ring), ram_word(ring + 4u),
            ram_word(ring + 8u), ram_word(ring + 12u));
}

/* ---------- Audio DSP output (0x38500000) ----------
 * Every DSP program the OS loads shares one layout in the DSP's IRAM window,
 * fixed in the OS's playback state at 0x08A172B4:
 *   - status block 0x2203FF28: +0 flags (bit 0, or bit 1 for one codec, means a
 *     decoded frame is ready), +2 an error code (0 for none), +4 the slot size
 *     again (no reader of this copy has been traced; the slot reader uses the
 *     ring's);
 *   - output ring 0x22038000: +2 the slot count, +4 the slot size in 16-bit
 *     samples (the OS reads the slot address as base + index * [ring+4] * 2 at
 *     0x080BDDFC; left at 0 every read lands on slot 0, so each seventh frame
 *     plays seven times); slot i's ready flag at +10+4i and its count of 16-bit
 *     samples at +12+4i, counted in the song's own channels: a slot always holds
 *     stereo pairs, and the OS copies count / channels * 4 bytes of it (0x22006430).
 *     Counting a mono song as stereo makes it read twice the slot: each frame
 *     lasts twice its time and slot 6 runs off the end of the SRAM, a data abort;
 *   - the slots, from 0x22038100 up to the status area at 0x2203FF00.
 * Per job the OS takes one slot (0x080BDDA8), clears its ready flag and copies
 * its samples into its own output queue, which its DMA sends to I2S
 * (0x0820250C/0x08202564). A job with no slot ends the track. The OS's read
 * index starts at 0 on the same open that starts the program (0x0809B378).
 * Each job is one compressed frame; the jobs traced on the player carry one
 * MPEG audio frame each. The program itself is not run: an MPEG audio frame is
 * decoded natively here and its stereo 16-bit samples go into the next slot.
 * Any other stream gets no slot, so the OS moves on as it does today. */
#define DSP_PARAM    0x2203ff00u  /* what the OS tells the program about the song; AAC: +6 its rate (0x0809b0a0) */
#define DSP_STATUS   0x2203ff28u
#define DSP_RING     0x22038000u
#define DSP_PCM      0x22038100u
#define DSP_PCM_END  0x2203ff00u
#define DSP_STRIDE   2304u        /* 16-bit samples per slot: 1152 stereo frames */
#define DSP_SLOTS    ((DSP_PCM_END - DSP_PCM) / (DSP_STRIDE * 2u))   /* 7 */

#define DSP_IN_MAX   (65536u + 8u)  /* the largest packet the OS posts (an ALAC frame) */
#define DSP_PCM_FRAMES 4096u        /* stereo frames the model can hold: one ALAC frame */

static struct {
    mp3dec_t mp3;
    vpod_alac_t alac;
    int mode;                     /* codec mode the program was loaded for (0 AAC, 1 MP3, 3 ALAC, 5 Audible, -1 unknown) */
    unsigned wr;                  /* next output slot since the program started */
    int warned;                   /* the "no decoder" line was printed */
    int primed;                   /* the "AAC priming" line was printed */
    uint8_t in[DSP_IN_MAX];       /* one frame plus a copy of its header */
    int16_t pcm[DSP_PCM_FRAMES * 2u]; /* stereo pairs; MINIMP3 and FAAD write here too */
} dsp;

static void dsp_put16(uint32_t addr, uint32_t v) {
    uint8_t *p = s5l8702_ram_ptr(addr, 2u);
    uint16_t h = (uint16_t)v;
    if (p) memcpy(p, &h, 2u);
}

static uint32_t dsp_get16(uint32_t addr) {
    const uint8_t *p = s5l8702_ram_ptr(addr, 2u);
    uint16_t h = 0;
    if (p) memcpy(&h, p, 2u);
    return h;
}

/* The program starts (+0x984): a fresh decoder, an empty ring of DSP_SLOTS
 * slots, and a status block that says nothing is ready yet. */
static void aac_reset(void);

/* Codec mode the OS loaded the DSP program for, from the parameter block it
 * writes at 0x2203FF00 before the first packet (0x0809b8a0-0x0809baa0):
 * AAC sets bits 0..2 (7), MP3 and the uncompressed modes bit 0 (1), Audible
 * bit 1 (3), ALAC and raw PCM bits 0..4 (0x1f). ALAC names pb/kb/mb in the
 * block, raw PCM leaves those words zero. */
static int dsp_param_mode(void) {
    unsigned p0 = dsp_get16(DSP_PARAM) & 0x1fu;
    if (p0 == 0x07u) return 0;
    if (p0 == 0x01u) return 1;
    if (p0 == 0x1fu) return (dsp_get16(DSP_PARAM + 8u) || dsp_get16(DSP_PARAM + 10u)) ? 3 : 6;
    if (p0 == 0x03u) return 5;
    return -1;
}

static void dsp_start(void) {
    mp3dec_init(&dsp.mp3);
    aac_reset();
    if (dsp.alac.ready) vpod_alac_close(&dsp.alac);
    /* The OS writes +0x984 to arm the program before it writes the parameter
     * block (0x2203FF00), so the codec mode is read from the block at the
     * first job, not here. */
    dsp.mode = -2;
    /* A new DSP program ends the previous decode stream: the output rate is
     * the codec's again until the first decoded frame says otherwise. */
    s5l8702_dsp_decoded_rate(0);
    dsp.wr = 0;
    dsp.warned = 0;               /* one "no decoder" line per program, not per process */
    dsp.primed = 0;
    dsp_put16(DSP_RING + 2u, DSP_SLOTS);
    dsp_put16(DSP_RING + 4u, DSP_STRIDE);
    for (unsigned i = 0; i < DSP_SLOTS; i++) {
        dsp_put16(DSP_RING + 10u + 4u * i, 0u);
        dsp_put16(DSP_RING + 12u + 4u * i, 0u);
    }
    dsp_put16(DSP_STATUS, 0u);
    dsp_put16(DSP_STATUS + 2u, 0u);
    dsp_put16(DSP_STATUS + 4u, DSP_STRIDE);
}

static unsigned dsp_slot_units(void) { return dsp.mode == 3 ? 0x2000u : DSP_STRIDE; }
static unsigned dsp_slot_frames(void) { return dsp.mode == 3 ? 4096u : DSP_STRIDE / 2u; }

/* Samples per channel in the MPEG audio frame whose header starts at h, or 0
 * when the bytes are not a Layer III frame header. */
static unsigned mpeg_frame_samples(const uint8_t *h, uint32_t len) {
    if (len < 4u || h[0] != 0xffu || (h[1] & 0xe0u) != 0xe0u) return 0;
    if (((h[1] >> 1) & 3u) != 1u) return 0;          /* Layer III only */
    return (h[1] & 0x08u) ? 1152u : 576u;            /* MPEG-1, or MPEG-2/2.5 */
}

/* Channels of an AAC song, from the first audio element of a frame: 3 bits say its
 * kind (0 = one channel). An encoder may put filler (6) or its own data (4) before it. */
static int aac_channels(const uint8_t *in, uint32_t n) {
    uint32_t bit = 0, end = n * 8u;
    while (bit + 24u <= end) {
        uint32_t o = bit >> 3, v = (uint32_t)in[o] << 24 | (uint32_t)in[o + 1u] << 16 | (uint32_t)in[o + 2u] << 8 |
                     (o + 3u < n ? in[o + 3u] : 0u);
        v <<= bit & 7u;
        uint32_t kind = v >> 29;
        if (kind == 6u) {                        /* 4 bits of length in bytes, 15 = 8 bits more */
            uint32_t len = v >> 25 & 15u;
            bit += 7u;
            if (len == 15u) { len += (v >> 17 & 255u) - 1u; bit += 8u; }
            bit += len * 8u;
        } else if (kind == 4u) {                 /* a 4-bit tag, "byte aligned", 8 bits of length, 255 = 8 more */
            uint32_t aligned = v >> 24 & 1u, len = v >> 16 & 255u;
            bit += 16u;
            if (len == 255u && bit + 8u <= end) { len += (v >> 8) & 255u; bit += 8u; }
            if (aligned) bit = (bit + 7u) & ~7u;
            bit += len * 8u;
        } else
            return kind ? 2 : 1;
    }
    return 2;
}

/* AAC-LC is the other codec the Classic sends to its DSP. FAAD2 is linked from
 * firmware/runner/faad (ARM, no runtime decoder library). The guest sends raw
 * access units; the decoder gets the song's rate from the program's own block.
 * The unit test takes the seam below on any host, ARM included, because it
 * links without the FAAD objects. Those objects are hard-float and the
 * Android build does not link them; it uses the system's decoder below. */
#if !defined(S5L8702_TEST_AAC) && \
    ((defined(__arm__) || defined(VPOD_HOST_FAAD)) || defined(VPOD_HOST_AUDIOTOOLBOX))
static unsigned aac_index_hz(unsigned idx) {
    static const unsigned hz[12] = { 96000u, 88200u, 64000u, 48000u, 44100u,
                                     32000u, 24000u, 22050u, 16000u, 12000u,
                                     11025u, 8000u };
    return idx <= 11u ? hz[idx] : 44100u;
}
#endif
#if ((defined(__arm__) && !defined(__ANDROID__)) || defined(VPOD_HOST_FAAD)) && !defined(S5L8702_TEST_AAC)
#ifdef VPOD_HOST_FAAD
#include <neaacdec.h>
typedef NeAACDecHandle aac_handle;
typedef NeAACDecFrameInfo aac_info;
#else
typedef void *aac_handle;
typedef struct {
    unsigned long bytesconsumed, samples;
    unsigned char channels, error;
    unsigned long samplerate;
    unsigned char sbr, object_type, header_type;
    unsigned char num_front_channels, num_side_channels, num_back_channels, num_lfe_channels;
    unsigned char channel_position[8];
    unsigned char ps;
} aac_info;
typedef struct {
    unsigned char object_type;
    unsigned long rate;
    unsigned char format, down_matrix, old_adts, dontUpSampleImplicitSBR;
} aac_config;
extern aac_handle NeAACDecOpen(void);                    /* one decoder, made new by every call */
extern aac_config *NeAACDecGetCurrentConfiguration(aac_handle);
extern char NeAACDecInit2(aac_handle, unsigned char *, unsigned long, unsigned long *, unsigned char *);
extern void *NeAACDecDecode(aac_handle, aac_info *, unsigned char *, unsigned long);
#endif
static aac_handle g_aac;                                 /* the decoder of this song, NULL before its first frame */
static unsigned g_aac_rate;                              /* the rate it was opened for, as AAC numbers them */
static int g_aac_logged;

/* Every song gets a new decoder. NeAACDecInit2 alone keeps what the last stream left
 * behind: a game's 22.05 kHz music turned every song after it into noise. */
static void aac_reset(void) {
#ifdef VPOD_HOST_FAAD
    if (g_aac) NeAACDecClose(g_aac);
#endif
    g_aac = NULL;
    g_aac_logged = 0;
}

/* The song's rate as AAC numbers them (0 = 96 kHz .. 11 = 8 kHz, 4 = 44.1 kHz). The OS
 * writes it for the program. The I2S rate is no substitute: the OS mixes a game's
 * 22.05 kHz music into 44.1 kHz. */
static unsigned aac_rate(void) {
    unsigned idx = dsp_get16(DSP_PARAM + 6u);
    return idx <= 11u ? idx : 4u;
}

/* Open a decoder for raw stereo AAC-LC at the song's rate. */
static int aac_open(void) {
    unsigned char asc[2], ch = 0;
    unsigned long sr = 0;
    g_aac_rate = aac_rate();
    unsigned v = 2u << 11 | g_aac_rate << 7 | 2u << 3;
    asc[0] = (unsigned char)(v >> 8);
    asc[1] = (unsigned char)v;
    if (!(g_aac = NeAACDecOpen())) return 0;
    /* A frame is 1024 samples, as the DSP makes it: up to 24 kHz FAAD would double them. */
#ifdef VPOD_HOST_FAAD
    NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(g_aac);
    cfg->outputFormat = FAAD_FMT_16BIT;
    cfg->downMatrix = 1;
    cfg->dontUpSampleImplicitSBR = 1;
    NeAACDecSetConfiguration(g_aac, cfg);
#else
    NeAACDecGetCurrentConfiguration(g_aac)->dontUpSampleImplicitSBR = 1;
#endif
    if (NeAACDecInit2(g_aac, asc, 2u, &sr, &ch) == 0) {
        /* The I2S/DMA pacing and the host sink follow the decoded rate: a
         * 48 kHz film's AAC drained through a 44.1 kHz pipe and played
         * ~8.8 % slow (runner log 2026-12-30, decoder 48000, no rate event). */
        s5l8702_dsp_decoded_rate(sr >= 8000u && sr <= 96000u ? (unsigned)sr
                                                             : aac_index_hz(g_aac_rate));
        return 1;
    }
    aac_reset();
    return 0;
}

/* Returns the stereo frames written, 0 for a job that is not AAC, or -1 for a
 * valid AAC frame with no output yet (the first frame of a stream). */
static int aac_decode(const uint8_t *in, uint32_t n, int16_t *pcm, unsigned max) {
    if (!n) return 0;
    if (g_aac && g_aac_rate != aac_rate()) aac_reset();
    if (!g_aac && !aac_open()) {
        if (!dsp.primed++) fprintf(stderr, "dsp: no AAC decoder for rate %u, %u bytes (%02x %02x)\n",
                                   aac_rate(), n, in[0], n > 1u ? in[1] : 0u);
        return 0;
    }
    union { aac_info i; unsigned char pad[512]; } info;
    memset(&info, 0, sizeof info);
    void *out = NeAACDecDecode(g_aac, &info.i, (unsigned char *)in, n);
    if (!out || !info.i.samples) return -1;
    int ch = info.i.channels ? info.i.channels : 2;
    unsigned frames = (unsigned)(info.i.samples / (unsigned)ch);
    if (frames > max) frames = max;
    if (!frames) return -1;
#ifdef VPOD_HOST_FAAD
    /* Host FAAD2 already wrote interleaved 16-bit samples. */
    {
        const int16_t *s = (const int16_t *)out;
        unsigned nch = ch > 1 ? 2u : 1u;
        for (unsigned i = 0; i < frames; i++) {
            pcm[2u * i] = s[nch * i];
            pcm[2u * i + 1u] = nch > 1 ? s[nch * i + 1u] : s[nch * i];
        }
    }
#else
    /* Rockbox's libfaad is fixed-point: the decoded PCM is 29-bit s15.14
     * int32_t in per-channel buffers whose pointers sit at time_out[0..1]
     * (NeAACDecStruct + 0x24 / + 0x28), not the int16_t block the generic
     * FAAD2 returns. Convert to 16-bit stereo here. */
    const int32_t *const *time_out = (const int32_t *const *)((const uint8_t *)g_aac + 0x24);
    const int32_t *c0 = time_out[0];
    const int32_t *c1 = ch > 1 ? time_out[1] : c0;
    if (!c0 || !c1) return -1;
    for (unsigned i = 0; i < frames; i++) {
        int32_t l = (c0[i] + (1 << 13)) >> 14;
        int32_t r = (c1[i] + (1 << 13)) >> 14;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
        pcm[2u * i] = (int16_t)l;
        pcm[2u * i + 1u] = (int16_t)r;
    }
#endif
    if (!g_aac_logged) {
        g_aac_logged = 1;
        fprintf(stderr, "dsp: AAC frame -> %u frames, %d channel(s), %lu Hz\n",
                frames, ch, info.i.samplerate);
    }
    return (int)frames;
}
#elif defined(S5L8702_TEST_AAC)
/* Host test seam: dispatch and slot accounting only; the real FAAD decoder is
 * the ARM object build above. */
static int aac_first = 1;
static void aac_reset(void) { aac_first = 1; }
static int aac_decode(const uint8_t *in, uint32_t n, int16_t *pcm, unsigned max) {
    (void)in;
    if (!n) return 0;
    if (aac_first) { aac_first = 0; return -1; }
    unsigned frames = max < 64u ? max : 64u;
    for (unsigned i = 0; i < frames; i++) {
        pcm[2u * i] = 0x1234;
        pcm[2u * i + 1u] = 0x1234;
    }
    return (int)frames;
}
#elif defined(__ANDROID__)
/* Android hosts decode AAC-LC with the system's MediaCodec, so the build
 * needs no FAAD2 library. Same contract as the FAAD2 decoder above. The codec
 * runs in another process, so a few frames stay in flight and a job collects
 * the samples of an earlier one without waiting for the round trip. */
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
static AMediaCodec *g_aac;                               /* the decoder of this song, NULL before its first frame */
static unsigned g_aac_rate;                              /* the rate it was opened for, as AAC numbers them */
static int32_t g_aac_ch, g_aac_out_hz;                   /* layout of the samples it returns */
static unsigned g_aac_misses;                            /* jobs in a row that gave no samples */
static unsigned g_aac_flight;                            /* frames queued whose samples were not taken */
static int g_aac_failed;                                 /* opening failed for this song */
static uint64_t g_aac_pts;
static const int32_t aac_hz[12] = { 96000, 88200, 64000, 48000, 44100, 32000,
                                    24000, 22050, 16000, 12000, 11025, 8000 };

/* Close this song's decoder; the next frame opens a new one. */
static void aac_reset(void) {
    if (g_aac) {
        AMediaCodec_stop(g_aac);
        AMediaCodec_delete(g_aac);
    }
    g_aac = NULL;
    g_aac_misses = 0;
    g_aac_failed = 0;
}

/* Open a decoder for raw stereo AAC-LC at rate index idx. Returns 1 on success. */
static int aac_open(unsigned idx) {
    /* AudioSpecificConfig: object type 2 (LC), rate index, 2 channels, then
     * the sync extension 0x2b7 saying "no SBR", so that songs up to 24 kHz
     * keep 1024 samples a frame at their own rate. */
    uint64_t v = (uint64_t)(2u << 11 | idx << 7 | 2u << 3) << 24 | 0x2b7u << 13 | 5u << 8;
    uint8_t asc[5];
    for (int i = 0; i < 5; i++) asc[i] = (uint8_t)(v >> (32 - 8 * i));
    AMediaFormat *f = AMediaFormat_new();
    AMediaFormat_setString(f, "mime", "audio/mp4a-latm");
    AMediaFormat_setInt32(f, "sample-rate", aac_hz[idx]);
    AMediaFormat_setInt32(f, "channel-count", 2);
    AMediaFormat_setInt32(f, "max-input-size", 8192);
    AMediaFormat_setInt32(f, "aac-max-output-channel_count", 2);
    AMediaFormat_setBuffer(f, "csd-0", asc, sizeof asc);
    g_aac = AMediaCodec_createDecoderByType("audio/mp4a-latm");
    int ok = g_aac && AMediaCodec_configure(g_aac, f, NULL, NULL, 0) == AMEDIA_OK &&
             AMediaCodec_start(g_aac) == AMEDIA_OK;
    AMediaFormat_delete(f);
    if (!ok) {
        if (g_aac) AMediaCodec_delete(g_aac);
        g_aac = NULL;
        return 0;
    }
    g_aac_rate = idx;
    g_aac_ch = 2;
    g_aac_out_hz = aac_hz[idx];
    /* The I2S/DMA pacing and the host sink follow the decoded rate (Fix A). */
    s5l8702_dsp_decoded_rate((unsigned)aac_hz[idx]);
    g_aac_pts = 0;
    g_aac_flight = 0;
    fprintf(stderr, "dsp: AAC decoder opened, %d Hz\n", (int)aac_hz[idx]);
    return 1;
}

/* Returns the stereo frames written to pcm, 0 for an empty job or no decoder,
 * or -1 for a frame that gave no samples yet. */
static int aac_decode(const uint8_t *in, uint32_t n, int16_t *pcm, unsigned max) {
    if (!n || g_aac_failed) return 0;
    unsigned idx = dsp_get16(DSP_PARAM + 6u);
    if (idx > 11u) idx = 4u;                             /* 44.1 kHz, as aac_rate() above */
    if (g_aac && g_aac_rate != idx) aac_reset();
    if (!g_aac && !aac_open(idx)) {
        g_aac_failed = 1;
        fprintf(stderr, "dsp: no AAC decoder for rate %u\n", idx);
        return 0;
    }
    size_t cap = 0;
    ssize_t i = AMediaCodec_dequeueInputBuffer(g_aac, g_aac_misses < 8u ? 20000 : 0);
    if (i >= 0) {
        uint8_t *b = AMediaCodec_getInputBuffer(g_aac, (size_t)i, &cap);
        uint32_t len = b && n <= cap ? n : 0u;
        if (len) memcpy(b, in, len);
        AMediaCodec_queueInputBuffer(g_aac, (size_t)i, 0, len, g_aac_pts, 0);
        g_aac_pts += 1024u * 1000000ull / (uint64_t)aac_hz[idx];
        g_aac_flight++;
    }
    /* Three frames (70 ms) in flight cover the round trip. After eight misses
     * in a row the codec is not answering; waiting would stall the guest. */
    int64_t wait = g_aac_flight > 3u && g_aac_misses < 8u ? 20000 : 0;
    for (;;) {
        AMediaCodecBufferInfo info;
        ssize_t o = AMediaCodec_dequeueOutputBuffer(g_aac, &info, wait);
        if (o == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            AMediaFormat *f = AMediaCodec_getOutputFormat(g_aac);
            AMediaFormat_getInt32(f, "channel-count", &g_aac_ch);
            AMediaFormat_getInt32(f, "sample-rate", &g_aac_out_hz);
            AMediaFormat_delete(f);
            if (g_aac_ch < 1) g_aac_ch = 1;
            fprintf(stderr, "dsp: AAC output %d channel(s), %d Hz\n", (int)g_aac_ch, (int)g_aac_out_hz);
            continue;
        }
        if (o < 0) break;
        const uint8_t *b = AMediaCodec_getOutputBuffer(g_aac, (size_t)o, &cap);
        /* A decoder that doubled the rate anyway is brought back by taking every other frame. */
        unsigned step = g_aac_out_hz == 2 * aac_hz[idx] ? 2u : 1u, ch = (unsigned)g_aac_ch;
        unsigned frames = b && info.size > 0 ? (unsigned)info.size / (2u * ch * step) : 0u;
        if (frames > max) frames = max;
        for (unsigned k = 0; k < frames; k++) {
            int16_t lr[2];
            memcpy(lr, b + info.offset + (size_t)k * step * ch * 2u, ch > 1u ? 4u : 2u);
            pcm[2u * k] = lr[0];
            pcm[2u * k + 1u] = ch > 1u ? lr[1] : lr[0];
        }
        AMediaCodec_releaseOutputBuffer(g_aac, (size_t)o, false);
        if (!frames) continue;
        g_aac_misses = 0;
        if (g_aac_flight) g_aac_flight--;
        return (int)frames;
    }
    g_aac_misses++;
    return -1;
}
#else
static void aac_reset(void) { }
static int aac_decode(const uint8_t *in, uint32_t n, int16_t *pcm, unsigned max) {
    (void)in; (void)n; (void)pcm; (void)max;
    return 0;
}
#endif

/* PCM WAVE in a DSP job: 8- or 16-bit, mono or stereo. Returns stereo frames
 * written to pcm as interleaved L/R, 0 if the container is not playable PCM. */
static int wav_pcm_frames(const uint8_t *in, uint32_t n, int16_t *pcm,
                          unsigned max, int *song) {
    uint32_t off = 12, data_off = 0, data_len = 0;
    unsigned ch = 0, bits = 0, fmt = 0;
    if (n < 44u) return 0;
    while (off + 8u <= n) {
        uint32_t sz = (uint32_t)in[off + 4] | ((uint32_t)in[off + 5] << 8) |
                      ((uint32_t)in[off + 6] << 16) | ((uint32_t)in[off + 7] << 24);
        if (off + 8u + sz > n) break;
        if (!memcmp(in + off, "fmt ", 4) && sz >= 16u) {
            fmt = (unsigned)in[off + 8] | ((unsigned)in[off + 9] << 8);
            ch = (unsigned)in[off + 10] | ((unsigned)in[off + 11] << 8);
            bits = (unsigned)in[off + 22] | ((unsigned)in[off + 23] << 8);
        } else if (!memcmp(in + off, "data", 4)) {
            data_off = off + 8u;
            data_len = sz;
            break;
        }
        off += 8u + sz + (sz & 1u);
    }
    if (fmt != 1u || (ch != 1u && ch != 2u) || (bits != 8u && bits != 16u) || !data_len)
        return 0;
    unsigned bpf = ch * (bits / 8u);
    unsigned frames = data_len / bpf;
    if (frames > max) frames = max;
    for (unsigned i = 0; i < frames; i++) {
        const uint8_t *s = in + data_off + i * bpf;
        int16_t l, r;
        if (bits == 16u) {
            l = (int16_t)((unsigned)s[0] | ((unsigned)s[1] << 8));
            r = ch == 2u ? (int16_t)((unsigned)s[2] | ((unsigned)s[3] << 8)) : l;
        } else {
            l = (int16_t)(((int)s[0] - 128) << 8);
            r = ch == 2u ? (int16_t)(((int)s[1] - 128) << 8) : l;
        }
        pcm[2u * i] = l;
        pcm[2u * i + 1u] = r;
    }
    *song = ch == 1u ? 1 : 2;
    return (int)frames;
}

/* Run one job posted to the mailbox: gather its frame from the SDRAM
 * descriptor list (bit 0 of each link marks SDRAM, 0x080CD0F0), decode it and
 * fill the next slot. Returns the stereo frames written, 0 for none. */
static unsigned dsp_job(uint32_t posted) {
    g_dsp_jobs++;
    if (dsp.mode == -2) {
        dsp.mode = dsp_param_mode();
        if (dsp.mode == 3) {
            /* Apple's ALAC program publishes one slot of 0x2000 16-bit samples
             * (4096 stereo frames) and the OS never releases or advances it
             * (0x080be638: modes 2, 3, 4 and 6 leave the index alone). */
            dsp_put16(DSP_RING + 2u, 1u);
            dsp_put16(DSP_RING + 4u, 0x2000u);
            dsp_put16(DSP_RING + 10u, 0u);
            dsp_put16(DSP_RING + 12u, 0u);
            dsp_put16(DSP_STATUS + 4u, 0x2000u);
        }
    }
    uint32_t n = 0, d = posted & ~3u;
    for (int k = 0; k < 8 && (posted & 1u) && d; k++) {
        uint32_t ctl = ram_word(d + 4u), len = ctl >> 16, nx = ram_word(d);
        const uint8_t *b = s5l8702_ram_ptr(ram_word(d + 8u), len ? len : 1u);
        if (!b || n + len > sizeof dsp.in - 4u) return 0;
        memcpy(dsp.in + n, b, len);
        n += len;
        if (!(nx & 1u)) break;
        d = nx & ~3u;
    }
    unsigned want = dsp.mode == 3 ? 0u : mpeg_frame_samples(dsp.in, n);
    unsigned got;
    int ch = 2;                                  /* channels laid out in dsp.pcm */
    int song = aac_channels(dsp.in, n);          /* channels of the song; an MPEG header says its own below */
    if (dsp.mode == 3) {
        /* ALAC (codec mode 3): the OS posts one ALAC packet per job and reads
         * count * 2 bytes from slot 0. The parameter block carries the bit
         * depth, pb, kb and mb the stream's magic cookie named. */
        if (song != 1 && song != 2) song = 2;
        if (!dsp.alac.ready) {
            unsigned bd = dsp_get16(DSP_PARAM + 4u);
            if (bd != 16u && bd != 24u) bd = 16u;
            if (!vpod_alac_open(&dsp.alac, bd, dsp_get16(DSP_PARAM + 6u),
                                dsp_get16(DSP_PARAM + 10u), dsp_get16(DSP_PARAM + 8u),
                                (unsigned)song, 4096u)) {
                if (!dsp.warned++) fprintf(stderr, "dsp: no ALAC decoder for %u-bit, %d channel(s)\n", bd, song);
                return 0;
            }
            fprintf(stderr, "dsp: ALAC decoder opened, %u-bit, pb %u mb %u kb %u, %d channel(s)\n",
                    bd, dsp_get16(DSP_PARAM + 6u), dsp_get16(DSP_PARAM + 10u),
                    dsp_get16(DSP_PARAM + 8u), song);
        }
        int16_t abuf[DSP_PCM_FRAMES * 2u];
        unsigned frames = vpod_alac_decode(&dsp.alac, dsp.in, n, abuf, DSP_PCM_FRAMES);
        if (!frames) {
            if (!dsp.warned++) fprintf(stderr, "dsp: ALAC packet %u bytes did not decode\n", n);
            return 0;
        }
        for (unsigned i = 0; i < frames; i++) {
            int16_t l = abuf[i * (unsigned)song];
            int16_t r = song == 1 ? l : abuf[i * 2u + 1u];
            dsp.pcm[2u * i] = l;
            dsp.pcm[2u * i + 1u] = r;
        }
        got = frames;
        ch = 2;
        goto dsp_slot;
    }
    if (!want) {
        /* A mailbox job that is a RIFF/WAVE file is PCM, not AAC. Game SFX
         * files are 1-512 KiB and the OS reads them as 0x7d4-byte chunks
         * (osos 0x08274e3c); this branch only helps if a job carries the
         * header. Unverified on the player. */
        if (n >= 12u && !memcmp(dsp.in, "RIFF", 4) && !memcmp(dsp.in + 8, "WAVE", 4)) {
            int wav = wav_pcm_frames(dsp.in, n, (int16_t *)dsp.pcm, DSP_STRIDE / 2u, &song);
            if (wav <= 0) {
                if (!dsp.warned++)
                    fprintf(stderr, "dsp: WAVE job %u bytes had no PCM frames\n", n);
                return 0;
            }
            got = (unsigned)wav;
            ch = 2;
            goto dsp_slot;
        }
        /* The movie service matches the guest's AAC access unit to the file's
         * sample table, so the host picture follows the guest's own clock and
         * seeks. A weak stub below keeps the host AAC seam test linkable. */
        if (n) video_note_aac(dsp.in, n);
        int aac = aac_decode(dsp.in, n, (int16_t *)dsp.pcm, DSP_STRIDE / 2u);
        if (aac < 0) {
            /* The first frame of an AAC stream primes FAAD and decodes to no
             * samples. Give the OS its slot so the track does not end, and
             * keep time with one frame of silence. */
            got = 1024;
            memset(dsp.pcm, 0, sizeof dsp.pcm);
            if (!dsp.primed++) fprintf(stderr, "dsp: AAC priming -> silent slot\n");
        } else if (!aac) {
            if (!dsp.warned++) fprintf(stderr, "dsp: a %u-byte job is not an MPEG or AAC frame (%02x %02x); no output\n",
                                       n, n ? dsp.in[0] : 0u, n > 1u ? dsp.in[1] : 0u);
            video_note_decoded(0, NULL);
            return 0;
        } else {
            got = (unsigned)aac;
        }
        video_note_decoded(got, dsp.pcm);
    } else {
        /* The decoder accepts a frame only when the next frame's header follows it,
         * and a job carries one frame, so its own header is repeated behind it. */
        memcpy(dsp.in + n, dsp.in, 4u);
        mp3dec_frame_info_t info;
        memset(&info, 0, sizeof info);
        int frames = mp3dec_decode_frame(&dsp.mp3, dsp.in, (int)(n + 4u), dsp.pcm, &info);
        ch = info.channels == 1 ? 1 : 2;
        song = dsp.in[3] >> 6 == 3 ? 1 : 2;
        /* An MPEG stream decodes at its own rate; the I2S/host rate follows
         * it, as it does for AAC (48 kHz MP3s played ~8.8 % slow before). */
        if (info.hz) s5l8702_dsp_decoded_rate((unsigned)info.hz);
        if (frames <= 0) {
            /* A frame whose bit reservoir is not there yet (a stream's start, a seek)
             * decodes to nothing; it still covers its own length of time. */
            frames = (int)want;
            ch = 2;
            memset(dsp.pcm, 0, sizeof dsp.pcm);
        }
        got = (unsigned)frames;
    }
dsp_slot:
    if (got > dsp_slot_frames()) got = dsp_slot_frames();
    if (dsp.mode == 3) dsp.wr = 0;      /* the OS never advances the slot index for ALAC */
    uint8_t *out = s5l8702_ram_ptr(DSP_PCM + dsp.wr * dsp_slot_units() * 2u, dsp_slot_units() * 2u);
    if (!out) return 0;
    if (song == 1) {
        /* A mono song's slot carries its samples once, two bytes each: the OS
         * reads count * 2 bytes (0x080be60c) and expands them to stereo
         * itself. Writing stereo pairs here made it take half of every frame
         * and repeat each sample (the mono track played at half speed with
         * gaps). */
        for (unsigned i = 0; i < got; i++) {
            int16_t m = dsp.pcm[i * ch];
            memcpy(out + 2 * i, &m, 2u);
        }
    } else {
        for (unsigned i = 0; i < got; i++) {
            int16_t lr[2] = { dsp.pcm[i * ch], dsp.pcm[i * ch + ch - 1] };
            memcpy(out + 4 * i, lr, 4u);
        }
    }
    /* DSP_TEE=FILE: every decoded slot as written, to set against AUDIO_TEE
     * (what left the guest) when the two disagree. */
    static FILE *tee;
    static int tee_init;
    if (!tee_init++ && getenv("DSP_TEE")) tee = fopen(getenv("DSP_TEE"), "wb");
    if (tee) {
        for (unsigned i = 0; i < got; i++) {
            int16_t lr[2] = { dsp.pcm[i * ch], dsp.pcm[i * ch + ch - 1] };
            fwrite(lr, 4u, 1u, tee);
        }
    }
    dsp_put16(DSP_RING + 10u + 4u * dsp.wr, 1u);
    dsp_put16(DSP_RING + 12u + 4u * dsp.wr, (uint32_t)got * (uint32_t)song);
    dsp.wr = dsp.mode == 3 ? 0u : (dsp.wr + 1u) % DSP_SLOTS;
    /* shortcut: both "ready" bits are set because the OS tests bit 1 for one
     * codec index and bit 0 for the rest (0x080BDDCC); revisit if a reader is
     * found that gives bit 1 another meaning. */
    dsp_put16(DSP_STATUS, dsp_get16(DSP_STATUS) | 3u);
    dsp_put16(DSP_STATUS + 2u, 0u);
    return (unsigned)got;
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
            /* An edge-latch clear. The guest's interrupt dispatcher writes the
             * serviced line here after its handler returns, so it clears only
             * an edge latch: a level the source still drives stays asserted,
             * as on the silicon. Clearing it anyway dropped the click wheel's
             * line while a packet was still queued (the handler at 0x0805f688
             * takes one packet per entry and acknowledges +0x14 first, which
             * re-raised the line just before this write lowered it), so every
             * packet was read one late and the lift that ends a detent waited
             * for the next turn: steps merged or vanished (measured on the
             * player 2026-12-12, WHEEL_TRACE: active 1 since boot while VIC0
             * raw read 0, seven detents moved one row). */
            int which = (o == 0x0cu);
            s5l.vic_raw[which] &= ~(val & ~s5l.vic_level[which]);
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
        if (o < sizeof s5l.disp_reg / 4u) {
            s5l.disp_reg[o] = val;
            if (vtrace_enabled() && vt_ring_n - vt_ring_shown < 64u)
                vt_ring[vt_ring_n++ % 64u] = (struct vt_disp_wr){ (uint16_t)(o * 4u), val,
                                                               dev_access_pc(), cpu_guest_time_us() };
            if (disp_wlog_n - disp_wlog_shown < 512u)
                disp_wlog[disp_wlog_n++ % 512u] = (struct disp_wlog_ent){ (uint16_t)(o * 4u), val, dev_access_pc() };
            s5l.disp_dirty = 1;   /* compose on the next settled panel frame */
            s5l.disp_write_us = cpu_guest_time_us();
        }
        return 0;
    }
    if (a - LCD_WIN_BASE < LCD_WIN_SIZE) return 0;
    if (a - I2C0_BASE < I2C0_SIZE) { i2c_write(a - I2C0_BASE, val); return 0; }
    if (a - WHEEL_BASE < WHEEL_SIZE) {
        uint32_t o = a - WHEEL_BASE;
        if (o / 4u < sizeof s5l.wheel_reg / 4u && o != 0x14u && o != 0x0cu)
            s5l.wheel_reg[o / 4u] = val;
        if (o == 0x0cu) {
            /* +0x0C bit 0 is RX-ready; bit 3 is TX-busy. Writing either back
             * acknowledges it (write-one-to-clear). RX-ready is re-derived from
             * the FIFO by wheel_update_irq(), so clearing it cannot hide a
             * queued packet. */
            s5l.wheel_reg[0x0c / 4] &= ~(val & 9u);
            wheel_update_irq();
        } else if (o == 0x14u) {
            /* +0x14 bits 0..2 are the controller's three interrupt flags and
             * are write-one-to-clear. In particular, a write of 1 from an ISR
             * is an acknowledgement, never a request for another scan: the
             * Rockbox 6G handler writes each asserted bit back separately
             * (`if (events & 4) WHEELINT = 4; ...`), so treating value 1 as a
             * scan start made its own acknowledgement queue a fresh packet and
             * re-raise the line: the measured ~45,000 interrupts/s storm that
             * stopped the guest before it reached ATA or USB. */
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
            /* The command transfer is busy while it clocks out, then the
             * answer waits in the RX FIFO. The retail send path polls this bit
             * and returns only when it is clear (0x08364530: `ldr r0,[r5,#0x0c];
             * tst r0,#8; popeq`). The model used to do the opposite (clear at
             * the start, set after the answer), which parked the guest in that
             * loop for 600 s of guest time on the player. Set it for the
             * transfer and clear it once the answer is queued. */
            s5l.wheel_reg[0x0c / 4] |= 8u;
            if (wheel_trace_on())
                fprintf(stderr, "wheel: cmd %08x -> %08x t=%llu\n", op, pkt,
                        (unsigned long long)wheel_host_us());
            if (pkt)
                wheel_emit(pkt);
            s5l.wheel_reg[0x0c / 4] &= ~8u;
        }
        return 0;
    }
    if (a - I2S0_BASE < I2S0_SIZE) {
        uint32_t o = a - I2S0_BASE;
        if (capture_trace_on() && (o == 0u || o == 0x30u || o == 0x34u || o == 0x40u))
            fprintf(stderr, "capture: i2s %02x <= %08x\n", o, val);
        if (o / 4u < sizeof s5l.i2s_reg / 4u) s5l.i2s_reg[o / 4u] = val;
        if (o == 0x10u) {
            video_note_audio_out(&val, (uint32_t)orig_size / 4u, s5l.i2s_bytes_per_sec / 4u);
            i2s_out(&val, (uint32_t)orig_size);
        } else if (o == 0x40u && val > 0) {
            /* I2SCLKDIV = MCLK / rate. It is only a fallback: the 32 kHz
             * path runs the codec at 48 kHz with an 8 MHz MCLK, so CLKCTL2
             * names the real rate and stays authoritative once written. */
            uint32_t fs = val >= 200u ? 12000000u / val : 44100u;
            /* Integer division gives 44117 for the 44.1 kHz divider (12 MHz /
             * 272), but the codec runs at the table rate. A nonstandard rate
             * makes ALSA's plug layer resample every period, so snap to the
             * nearest standard rate within 1%. */
            static const uint32_t std_rates[] = { 8000u, 11025u, 12000u, 16000u,
                                                  22050u, 24000u, 32000u, 44100u,
                                                  48000u, 96000u };
            for (unsigned i = 0; i < sizeof std_rates / sizeof std_rates[0]; i++)
                if (fs * 100u >= std_rates[i] * 99u && fs * 100u <= std_rates[i] * 101u) {
                    fs = std_rates[i];
                    break;
                }
            if (fs >= 8000u && fs <= 96000u && fs != s5l.i2s_bytes_per_sec / 4u) {
                fprintf(stderr, "i2s: CLKDIV 0x%08x gives %u Hz%s\n", val, fs,
                        (s5l.codec_rate_set || g_movie_hz) ? " (CLKCTL2 owns the rate; ignored)" : "");
                if (!s5l.codec_rate_set && !g_movie_hz) {
                    s5l.i2s_bytes_per_sec = fs * 4u;
                    frameout_state(FRAMEOUT_EVENT_AUDIO_RATE, fs);
                }
            }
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
    if (a - VPU_BASE < VPU_SIZE) {
        uint32_t o = a - VPU_BASE;
        uint32_t i = o / 4u;
        uint32_t old = i < sizeof s5l.vpu / 4u ? s5l.vpu[i] : 0u;
        if (i < sizeof s5l.vpu / 4u) s5l.vpu[i] = val;
        static int trace = -1;
        static int triggers;
        if (trace < 0) trace = getenv("VPU_TRACE") != NULL;
        if (trace) fprintf(stderr, "vpu wr 0x%03x <= 0x%08x pc 0x%08x\n", o, val, dev_access_pc());
        if (o == 0xe8u && (val & 0x88000000u) && !(old & 0x88000000u)) {
            triggers++;
            if (vtrace_enabled()) {
                uint64_t vt_now = cpu_guest_time_us();
                struct s5l_video_plane vp;
                int pa;
                vt_triggers++;
                vt_last_us = vt_now;
                vt_ata_n = 0;
                vt_frgo_n = 0;
                pa = s5l8702_video_plane(&vp);
                fprintf(stderr, "vt: trigger %u t_us=%llu disp ctl=%08x bg=%06x mode=%08x strides=%08x p0=%08x p1=%08x p2=%08x p3=%08x pos=%08x size=%08x scale=%08x d8=%08x e0=%08x e8=%08x\n",
                        vt_triggers, (unsigned long long)vt_now, s5l.disp_reg[0x008 / 4u],
                        s5l.disp_reg[0x024 / 4u] & 0xffffffu, s5l.disp_reg[0x028 / 4u],
                        s5l.disp_reg[0x02c / 4u], s5l.disp_reg[0x038 / 4u], s5l.disp_reg[0x03c / 4u],
                        s5l.disp_reg[0x040 / 4u], s5l.disp_reg[0x044 / 4u], s5l.disp_reg[0x050 / 4u],
                        s5l.disp_reg[0x054 / 4u], s5l.disp_reg[0x04c / 4u], s5l.disp_reg[0x0d8 / 4u],
                        s5l.disp_reg[0x0e0 / 4u], s5l.disp_reg[0x0e8 / 4u]);
                fprintf(stderr, "vt: plane=%d%s %dx%d ys=%d uvs=%d sub=%d fmt=%d vic0 en=%08x raw=%08x lcd_frgo=%u\n",
                        pa, pa ? "" : "-", pa ? vp.width : 0, pa ? vp.height : 0,
                        pa ? vp.y_stride : 0, pa ? vp.uv_stride : 0, pa ? vp.subsample : 0,
                        pa ? vp.format : 0, s5l.vic[0].intenable, s5l.vic_raw[0], s5l.lcd_frgo_count);
                while (vt_ring_shown != vt_ring_n) {
                    const struct vt_disp_wr *e = &vt_ring[vt_ring_shown++ % 64u];
                    fprintf(stderr, "vt: disp +0x%03x <= %08x pc %08x since %llu us\n",
                            e->off, e->val, e->pc, (unsigned long long)(vt_now - e->us));
                }
            }
            uint32_t desc = s5l.vpu[0xdc / 4u];
            const uint8_t *dp = s5l8702_ram_ptr(desc & 0x0fffffffu, 32u);
            if (trace || triggers <= 8) {
                fprintf(stderr, "vpu trigger %d ctrl=%08x dims=%08x strides=%08x cfg=%08x y=%08x cb=%08x cr=%08x desc=%08x edge=%08x vic1=%08x/%08x slices=%u\n",
                        triggers, val, s5l.vpu[0xe0 / 4u], s5l.vpu[0xe4 / 4u], s5l.vpu[0x118 / 4u],
                        s5l.vpu[0xcc / 4u], s5l.vpu[0xd0 / 4u], s5l.vpu[0xd4 / 4u], desc,
                        s5l.edgeic[1], s5l.vic[1].intenable, s5l.vic_raw[1], (val >> 16) & 0x7ffu);
            }
            if ((trace || triggers <= 4) && dp) {
                uint32_t w[8];
                memcpy(w, dp, sizeof w);
                fprintf(stderr, "vpu slice0 %08x %08x %08x %08x %08x %08x %08x %08x\n",
                        w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
                const uint8_t *bs = s5l8702_ram_ptr(w[5] & 0x0fffffffu, w[6] > 16u ? 16u : w[6]);
                if (bs) fprintf(stderr, "vpu bs %02x %02x %02x %02x %02x %02x %02x %02x (len %u)\n",
                               bs[0], bs[1], bs[2], bs[3], bs[4], bs[5], bs[6], bs[7], w[6]);
            }
            video_note_vpu();
            s5l.vpu[0xf0 / 4u] = 0u;
            if (s5l8702_vpu_on() && vpu_start(val) == 0) vpu_busy = 1;
            else vpu_raise(0u);
        } else if (o == 0xecu && (val & 1u) && vpu_busy) {
            vpu_abort();                /* the driver gave up on the picture */
            vpu_busy = 0;
        }
        return 0;
    }
    if (a - SM1_BASE < SM1_SIZE) {
        uint32_t o = (a - SM1_BASE) / 4u;
        sm1_trace(1, a - SM1_BASE, val);
        if (o < sizeof s5l.sm1 / 4u) s5l.sm1[o] = val;
        /* The block is the audio DSP. The OS uploads a program into its window
         * (IRAM 0x22020000, the word at 0x08927968), writes +0x984 to start it
         * (0x080d76f0) and polls +0xA98 bit 2 until the program reports it is
         * running (0x0809ADAC -> 0x080c1818), then writes 4 to +0xC48 to clear
         * that bit (0x080c1860). The program is not executed here, so the start
         * itself raises the ready bit; +0xC48 clears the bits written to it.
         * A job is posted by writing its DSP-space address to the mailbox +0x100
         * (0x0808ECEC); the program halts with bit 2 when it is done, and with
         * +0xA8C bit 2 enabled (0x0802EB0C) that is line 18, whose handler
         * (0x0802EB20) stops the clock and posts the job semaphore 0x22008DA8 the
         * decode loop waits on (0x080A4814, 500 ticks). */
        if (o == 0x984u / 4u) dsp_start();
        if (o == 0x100u / 4u) { dsp_job_trace(val); dsp_job(val); }
        if (o == 0x984u / 4u || o == 0x100u / 4u) s5l.sm1[0xa98u / 4u] |= 4u;
        if (o == 0xc48u / 4u) s5l.sm1[0xa98u / 4u] &= ~val;
        vic_raise(0, (int)IRQ_DSP, (s5l.sm1[0xa98u / 4u] & s5l.sm1[0xa8cu / 4u] & 0x07ffffffu) != 0);
        return 0;
    }
    if (a - SHA1_BASE < SHA1_SIZE) {
        sha1_write(a - SHA1_BASE, val);
        return 0;
    }
    if (a - AES_BASE < AES_SIZE) {
        aes_engine_write(a - AES_BASE, val);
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
        int port = (int)((a - UART0_BASE) / 0x4000u);
        uint32_t o = (a - UART0_BASE) & 0xffu;
        if (s5l.trace && (o == 0x20u || o == 0x24u)) {
            uint8_t ch = (uint8_t)(val & 0xffu);
            if (ch == '\n' || (ch >= 0x20u && ch < 0x7fu)) {
                fprintf(stderr, "uart%d: %c (0x%02x @ +0x%x)\n", port, ch, ch, o);
            }
        }
        if (port == 0 && uart_trace())
            fprintf(stderr, "uart0 write +%02x=%08x pc=%08x\n", o, val, dev_access_pc());
        uartc_write(port, o, val);
        if (port == 0 && o == UARTC_UCON && (val & UARTC_UCON_RX_INT))
            dock_guest_configured();
        if (port == 0)
            uart0_pump();
        else if (port > 0 && port < 4)
            vic_raise(0, (int)(IRQ_UART0 + (unsigned)port), uartc_irq(port));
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
    if (a - JPEG_BASE < JPEG_SIZE) {
        jpeg_write(a - JPEG_BASE, val);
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

static int run_radio_ctl(const char *env, const char *fallback, char *const argv[],
                         char *out, size_t cap, int timeout_ms, const char *input) {
    const char *tool = env ? getenv(env) : NULL;
    int fds[2], in[2] = { -1, -1 }, status = 0;
    size_t used = 0;
    pid_t pid;
    struct pollfd pfd;
    struct timespec t0, tn;
    int timed_out = 1;

    if (!tool || !*tool) tool = fallback;
    if (pipe(fds) != 0) return -1;
    if (input && pipe(in) != 0) { close(fds[0]); close(fds[1]); return -1; }
    pid = fork();
    if (pid < 0) {
        close(fds[0]); close(fds[1]);
        if (input) { close(in[0]); close(in[1]); }
        return -1;
    }
    if (pid == 0) {
        cloexec_from(3);   /* see host_time_sync_request */
        setpgid(0, 0);
        close(fds[0]);
        dup2(fds[1], 1);
        close(fds[1]);
        if (input) {
            close(in[1]);
            dup2(in[0], 0);
            close(in[0]);
        }
        execv(tool, argv);
        _exit(127);
    }
    close(fds[1]);
    if (input) {
        /* A passphrase is under PIPE_BUF and the reader starts at exec, so
         * this one write cannot block. It is never on the process list. */
        size_t n = strlen(input);
        char *line = malloc(n + 2);
        close(in[0]);
        if (line) {
            memcpy(line, input, n);
            line[n] = '\n';
            (void)!write(in[1], line, n + 1);
            free(line);
        }
        close(in[1]);
    }
    pfd.fd = fds[0];
    pfd.events = POLLIN;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        if (used + 1u >= cap) { timed_out = 0; break; }
        clock_gettime(CLOCK_MONOTONIC, &tn);
        long remain = (long)timeout_ms - (long)((tn.tv_sec - t0.tv_sec) * 1000) -
                      (long)((tn.tv_nsec - t0.tv_nsec) / 1000000);
        if (remain <= 0) break;
        int pr = poll(&pfd, 1, (int)remain);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) break;
        ssize_t n = read(fds[0], out + used, cap - 1u - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { timed_out = 0; break; }
        used += (size_t)n;
    }
    close(fds[0]);
    if (timed_out) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        return -3;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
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

/* Validate a YouTube video id before it reaches an argv entry. */
static int yt_id_ok(const char *id) {
    size_t n = 0;
    for (; id[n]; n++) {
        char c = id[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return 0;
    }
    return n > 0 && n <= 64;
}

/* Put text in the guest's reply buffer, cut after the last whole line that fits. */
static void guest_reply(uint32_t ptr, uint32_t cap, const char *text) {
    size_t n = strlen(text);
    if (n >= cap) {
        n = cap - 1u;
        for (size_t k = n; k > 0; k--)
            if (text[k - 1u] == '\n') { n = k; break; }
    }
    for (size_t i = 0; i < n; i++)
        s5l8702_mem_write(ptr + (uint32_t)i, 1, (uint8_t)text[i]);
    s5l8702_mem_write(ptr + (uint32_t)n, 1, 0);
}

/* ---------- FM radio audio relay and RDS for the theme GUI ----------
 *
 * The goal is a Rockbox screen that stays in the guest while Y2 hardware plays
 * the tuner. The existing Iridium FM player stops the guest and owns the whole
 * panel; a Rockbox plugin cannot use that. Operations 51..55 run the same
 * podium-radio-ctl tuner verbs, while 56 relays the FM capture PCM to the
 * active ALSA output and 57 returns the platform's RDS text.
 *
 * Under podium-emulator the guest runtime's stdout is the guest PCM pipe, and
 * the front end keeps one aplay sink open on the Y2's only playback PCM. A
 * second aplay on the same card is refused with EBUSY, so when AUDIO_OUT is
 * "-" the relay's arecord writes straight into that same pipe and the
 * runtime's own i2s_out samples are dropped (i2s_set_external) until the
 * relay stops. Elsewhere (tests, standalone runner) the old arecord | aplay
 * pair plays to the route's ALSA output. */
static pid_t fm_audio_cap, fm_audio_play;
static int fm_audio_atexit;
static int fm_audio_pipe;       /* the arecord child writes into the guest PCM pipe */

static void fm_audio_stop(void);
static int fm_audio_running(void);

static int fm_audio_pipe_mode(void) {
    const char *out = getenv("AUDIO_OUT");

    return out && !strcmp(out, "-");
}

static int fm_audio_pipe_start(const char *capdev) {
    pid_t cap;

    fm_audio_stop();
    cap = fork();
    if (cap < 0) return -1;
    if (cap == 0) {
        int nul, w;
        cloexec_from(3);
        signal(SIGPIPE, SIG_DFL);
        /* A fresh description of the pipe for the child: blocking writes, no
         * O_NONBLOCK inherited from the runtime's own stdout. */
        w = open("/proc/self/fd/1", O_WRONLY);
        if (w >= 0) {
            dup2(w, STDOUT_FILENO);
            if (w > 2) close(w);
        }
        nul = open("/dev/null", O_RDWR);
        if (nul >= 0) {
            dup2(nul, STDIN_FILENO);
            dup2(nul, STDERR_FILENO);
            if (nul > 2) close(nul);
        }
        /* The emulator's sink runs at the guest's 44.1 kHz rate; plughw
         * resamples the MT6627's 48 kHz capture to it. */
        execlp("arecord", "arecord", "-q", "-t", "raw", "-f", "S16_LE",
               "-r", "44100", "-c", "2", "-D", capdev, (char *)NULL);
        _exit(127);
    }
    fm_audio_cap = cap;
    fm_audio_play = 0;
    fm_audio_pipe = 1;
    i2s_set_external(1);
    if (!fm_audio_atexit) {
        atexit(fm_audio_stop);
        fm_audio_atexit = 1;
    }
    return 0;
}

static void fm_audio_stop(void) {
    pid_t p[2];
    int n = 0;

    if (fm_audio_cap > 0) p[n++] = fm_audio_cap;
    if (fm_audio_play > 0) p[n++] = fm_audio_play;
    fm_audio_cap = 0;
    fm_audio_play = 0;
    for (int i = 0; i < n; i++) (void)kill(p[i], SIGTERM);
    for (int t = 0; t < 10; t++) {
        int left = 0;
        for (int i = 0; i < n; i++) {
            if (p[i] <= 0) continue;
            pid_t r = waitpid(p[i], NULL, WNOHANG);
            if (r == p[i] || (r < 0 && errno == ECHILD)) p[i] = 0;
            else left++;
        }
        if (!left) break;
        usleep(20000);
    }
    for (int i = 0; i < n; i++) {
        if (p[i] <= 0) continue;
        (void)kill(p[i], SIGKILL);
        while (waitpid(p[i], NULL, 0) < 0 && errno == EINTR) { }
    }
    /* Release the PCM pipe only after arecord is dead so the two writers can
     * never interleave and break 4-byte stereo frame alignment. */
    if (fm_audio_pipe) {
        fm_audio_pipe = 0;
        i2s_set_external(0);
    }
}

static int fm_audio_running(void);

/* The 3.5 mm plug is the FM antenna and its removal is the Radio Remote
 * disconnecting: stop any guest relay still playing FM, whatever the guest
 * does. Also reap a crashed arecord child while the plug is in so g_external
 * never stays latched and silences guest playback. */
static void fm_audio_guard(void) {
    if (fm_audio_cap <= 0 && fm_audio_play <= 0 && !fm_audio_pipe)
        return;
    if (!dock_jack()) {
        fm_audio_stop();
        fprintf(stderr, "fm: audio relay off (jack out)\n");
        return;
    }
    (void)fm_audio_running();
}

static int fm_audio_running(void) {
    int cap_alive = 0, play_alive = 0;

    if (fm_audio_cap > 0) {
        pid_t r = waitpid(fm_audio_cap, NULL, WNOHANG);
        if (r == fm_audio_cap || (r < 0 && errno == ECHILD)) fm_audio_cap = 0;
        else if (r == 0) cap_alive = 1;
    }
    if (fm_audio_play > 0) {
        pid_t r = waitpid(fm_audio_play, NULL, WNOHANG);
        if (r == fm_audio_play || (r < 0 && errno == ECHILD)) fm_audio_play = 0;
        else if (r == 0) play_alive = 1;
    }
    if (fm_audio_pipe) {
        if (cap_alive) return 1;
        fm_audio_pipe = 0;              /* arecord ended: give the pipe back */
        i2s_set_external(0);
        return 0;
    }
    if (!cap_alive || !play_alive) {
        if (fm_audio_cap > 0 || fm_audio_play > 0) fm_audio_stop();
        return 0;
    }
    return 1;
}

static int fm_audio_start(const char *capdev, const char *outdev) {
    int pfd[2];
    pid_t cap, play;

    if (fm_audio_pipe_mode())
        return fm_audio_pipe_start(capdev);
    fm_audio_stop();
    if (pipe(pfd) != 0) return -1;
    cap = fork();
    if (cap < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (cap == 0) {
        int nul;
        cloexec_from(3);
        signal(SIGPIPE, SIG_DFL);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        nul = open("/dev/null", O_RDWR);
        if (nul >= 0) {
            dup2(nul, STDIN_FILENO);
            dup2(nul, STDERR_FILENO);
            if (nul > 2) close(nul);
        }
        execlp("arecord", "arecord", "-q", "-t", "raw", "-f", "S16_LE",
               "-r", "48000", "-c", "2", "-D", capdev, (char *)NULL);
        _exit(127);
    }
    play = fork();
    if (play < 0) {
        close(pfd[0]); close(pfd[1]);
        kill(cap, SIGTERM);
        while (waitpid(cap, NULL, 0) < 0 && errno == EINTR) { }
        return -1;
    }
    if (play == 0) {
        int nul;
        cloexec_from(3);
        signal(SIGPIPE, SIG_DFL);
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        nul = open("/dev/null", O_RDWR);
        if (nul >= 0) {
            dup2(nul, STDOUT_FILENO);
            dup2(nul, STDERR_FILENO);
            if (nul > 2) close(nul);
        }
        execlp("aplay", "aplay", "-q", "-t", "raw", "-f", "S16_LE",
               "-r", "48000", "-c", "2", "-B", "120000", "-D", outdev,
               (char *)NULL);
        _exit(127);
    }
    close(pfd[0]);
    close(pfd[1]);
    fm_audio_cap = cap;
    fm_audio_play = play;
    if (!fm_audio_atexit) {
        atexit(fm_audio_stop);
        fm_audio_atexit = 1;
    }
    return 0;
}

/* Follow the active fork's audio route for the FM relay. Bluetooth and
 * wireless senders use their named ALSA PCM; speaker and headphones use the
 * card's default PCM (podium-emulator owns the pin switches). */
static void fm_audio_output(char *out, size_t cap) {
    const char *env = getenv("VPOD_FM_OUTPUT");
    char line[256] = "";

    if (env && *env) { snprintf(out, cap, "%s", env); return; }
    char *argv[] = { (char *)"podium-radio-ctl", (char *)"route", NULL };
    if (run_radio_ctl("VPOD_RADIO_CTL", "/usr/bin/podium-radio-ctl", argv,
                      line, sizeof line, 2000, NULL) == 0) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "bluealsa", 8) || !strncmp(line, "wireless", 8)) {
            snprintf(out, cap, "%s", line);
            return;
        }
    }
    snprintf(out, cap, "default");
}

static int32_t radio_fm_audio(const char *req, uint32_t reply_ptr, uint32_t reply_cap) {
    if (!strcmp(req, "off")) {
        fm_audio_stop();
        fprintf(stderr, "fm: audio relay off\n");
        guest_reply(reply_ptr, reply_cap, "ok\n");
        return 0;
    }
    if (!strcmp(req, "status")) {
        guest_reply(reply_ptr, reply_cap,
                    fm_audio_running() ? "state\trunning\n" : "state\tstopped\n");
        return 0;
    }
    if (!strncmp(req, "on", 2) && (req[2] == 0 || req[2] == '\t')) {
        char capdev[128], outdev[200];
        const char *given = req[2] == '\t' ? req + 3 : "";
        const char *env_cap = getenv("VPOD_FM_CAPTURE");

        if (*given) snprintf(capdev, sizeof capdev, "%.*s", (int)sizeof capdev - 1, given);
        else if (env_cap && *env_cap) snprintf(capdev, sizeof capdev, "%.*s", (int)sizeof capdev - 1, env_cap);
        else snprintf(capdev, sizeof capdev, "%s", "plughw:0,2");
        capdev[strcspn(capdev, "\r\n")] = 0;
        if (fm_audio_pipe_mode()) outdev[0] = 0;
        else fm_audio_output(outdev, sizeof outdev);
        if (fm_audio_start(capdev, outdev) != 0) {
            fprintf(stderr, "fm: audio relay failed on %s\n", capdev);
            guest_reply(reply_ptr, reply_cap, "error\tCould not start FM audio\n");
            return 0;
        }
        fprintf(stderr, "fm: audio relay on %s via %s\n", capdev,
                fm_audio_pipe_mode() ? "guest PCM pipe" : outdev);
        guest_reply(reply_ptr, reply_cap, "ok\n");
        return 0;
    }
    guest_reply(reply_ptr, reply_cap, "error\tUsage: on|off|status\n");
    return 0;
}

/* Read the platform's RDS file shared with podium-radio's accessory path. */
static void fm_rds_read(char *psn, size_t psn_cap, char *rt, size_t rt_cap) {
    const char *path = getenv("PODIUM_RDS_FILE");
    char line[256];
    FILE *f;

    if (psn && psn_cap) psn[0] = 0;
    if (rt && rt_cap) rt[0] = 0;
    if (!path || !*path) path = "/data/podium/accessory/rds";
    f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (psn && psn_cap && !strncmp(line, "psn", 3) &&
            (line[3] == ' ' || line[3] == '\t'))
            snprintf(psn, psn_cap, "%.*s", (int)psn_cap - 1, line + 4);
        else if (rt && rt_cap && !strncmp(line, "rt", 2) &&
                 (line[2] == ' ' || line[2] == '\t'))
            snprintf(rt, rt_cap, "%.*s", (int)rt_cap - 1, line + 3);
    }
    fclose(f);
    for (char *p = psn; p && *p; p++) if (*p == '\t') *p = ' ';
    for (char *p = rt; p && *p; p++) if (*p == '\t') *p = ' ';
}

/* The chip's RDS fields travel with fm-state too, so the Rockbox GUI gets
 * station name and RadioText on the same poll as signal and stereo. */
static void fm_rds_state_append(char *out, size_t cap) {
    char psn[96], rt[192], extra[320];
    size_t used = strlen(out);

    if (used + 1u >= cap) return;
    fm_rds_read(psn, sizeof psn, rt, sizeof rt);
    if (!psn[0] && !rt[0]) return;
    extra[0] = 0;
    if (psn[0]) snprintf(extra, sizeof extra, "rds_ps\t%s\n", psn);
    if (rt[0]) {
        size_t at = strlen(extra);
        snprintf(extra + at, sizeof extra - at, "rds_rt\t%s\n", rt);
    }
    snprintf(out + used, cap - used, "%s", extra);
}

static int32_t radio_fm_rds(uint32_t reply_ptr, uint32_t reply_cap) {
    char psn[96], rt[192], out[512];

    fm_rds_read(psn, sizeof psn, rt, sizeof rt);
    snprintf(out, sizeof out, "psn\t%s\nrt\t%s\n", psn, rt);
    guest_reply(reply_ptr, reply_cap, out);
    return 0;
}

static const char *s5l_env_or(const char *name, const char *fallback) {
    const char *v = getenv(name);
    return (v && *v) ? v : fallback;
}

/* Read first line of a small state file, stripping spaces/tabs/CR/LF. */
static int s5l_read_first_trim(const char *path, char *out, size_t cap) {
    char raw[256];
    size_t j = 0;
    if (!out || !cap) return -1;
    out[0] = 0;
    if (s5l_small_read(path, raw, sizeof raw) <= 0) return -1;
    for (size_t i = 0; raw[i] && raw[i] != '\n' && j + 1 < cap; i++) {
        if (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r') continue;
        out[j++] = raw[i];
    }
    out[j] = 0;
    return 0;
}

/* Parse /proc/asound/pcm (or PODIUM_ASOUND_PCM in tests) for an "FM Capture"
 * PCM without forking `arecord -l`. Returns 1 and writes "plughw:C,D" on match. */
static int fm_find_capture_pcm(char *out, size_t cap) {
    const char *path = s5l_env_or("PODIUM_ASOUND_PCM", "/proc/asound/pcm");
    FILE *f = fopen(path, "r");
    char line[256];
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        if (!strstr(line, "FM Capture")) continue;
        unsigned card = 0, dev = 0;
        if (sscanf(line, "%u-%u:", &card, &dev) == 2) {
            fclose(f);
            snprintf(out, cap, "plughw:%u,%u", card, dev);
            return 1;
        }
    }
    fclose(f);
    return 0;
}

/* Native zero-fork answer for op 49 (usb-cable-state), matching
 * podium-radio-ctl:usb-cable-state. Keeps usb-sync-charge's 1 s poll from
 * stalling guest audio DMA. */
static int32_t radio_usb_cable_state_fast(uint32_t reply_ptr, uint32_t reply_cap) {
    int ask = access(s5l_env_or("PODIUM_USB_CABLE_ASK", "/run/podium/usb-cable-ask"), F_OK) == 0 ? 1 : 0;
    const char *pref = "guest";
    if (access(s5l_env_or("PODIUM_USB_MTP_FILE", "/data/podium/usb-mtp"), F_OK) == 0)
        pref = "mtp";
    else if (access(s5l_env_or("PODIUM_USB_PREF_FILE", "/data/podium/usb-linux-disk"), F_OK) == 0)
        pref = "linux";

    char ans[64] = "", phase_buf[32] = "", prog_buf[32] = "";
    (void)s5l_read_first_trim(s5l_env_or("PODIUM_USB_CABLE_ANSWER", "/run/podium/usb-cable-answer"),
                              ans, sizeof ans);
    (void)s5l_read_first_trim(s5l_env_or("PODIUM_USB_GUEST_PHASE", "/run/podium/usb-guest-phase"),
                              phase_buf, sizeof phase_buf);
    const char *phase = (!strcmp(phase_buf, "connected") || !strcmp(phase_buf, "syncing") ||
                         !strcmp(phase_buf, "ejecting")) ? phase_buf : "idle";

    int progress = 0;
    if (s5l_read_first_trim(s5l_env_or("PODIUM_USB_GUEST_PROGRESS", "/run/podium/usb-guest-progress"),
                            prog_buf, sizeof prog_buf) == 0 && prog_buf[0]) {
        size_t len = strlen(prog_buf);
        if (len <= 3u && strspn(prog_buf, "0123456789") == len) {
            progress = atoi(prog_buf);
            if (progress > 100) progress = 100;
        }
    }

    int battery = -1;
    char json[4096];
    if (s5l_small_read(s5l_env_or("PODIUM_POWER_JSON", "/run/y2/power.json"),
                       json, sizeof json) > 0) {
        const char *p = strstr(json, "\"percent\"");
        if (p) {
            p += 9;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (*p == ':') {
                p++;
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
                size_t d = strspn(p, "0123456789");
                if (d > 0 && d <= 4u) {
                    battery = atoi(p);
                    if (battery > 100) battery = 100;
                }
            }
        }
    }

    char out[256];
    snprintf(out, sizeof out,
             "ask\t%d\npref\t%s\nanswer\t%s\nphase\t%s\nprogress\t%d\nbattery\t%d\n",
             ask, pref, ans, phase, progress, battery);
    guest_reply(reply_ptr, reply_cap, out);
    return 0;
}

/* Native zero-fork answer for op 46 (fm-state) in steady state, matching
 * podium-radio-ctl:fm_state_print. Keeps y2-radio's 1.5 s poll from stalling
 * guest audio DMA for 220-244 ms on every tick. Returns -1 when a reconcile
 * or jack-removal power-down edge needs podium-radio-ctl once. */
static int radio_fm_state_fast(uint32_t reply_ptr, uint32_t reply_cap, const char *ctl_tool) {
    const char *acc_dir = s5l_env_or("PODIUM_ACCESSORY_DIR", "/data/podium/accessory");
    const char *fm_sysfs = s5l_env_or("PODIUM_FM_SYSFS", "/sys/devices/platform/18070000.connectivity/fm");
    const char *fm_mode_file = s5l_env_or("PODIUM_FM_MODE_FILE", "/data/podium/fm-mode");
    const char *fm_cap_env = getenv("PODIUM_FM_CAPTURE");
    char mode_raw[32] = "", guest_mode[32] = "", capdev[64] = "plughw:0,2";
    char path[256], have[32] = "", pwr_buf[16] = "0", khz_buf[32] = "0";
    struct stat st;

    const char *mode = NULL;
    if (s5l_read_first_trim(fm_mode_file, mode_raw, sizeof mode_raw) == 0 && mode_raw[0]) {
        if (!strcmp(mode_raw, "off")) mode = "off";
        else if (!strcmp(mode_raw, "on") || !strcmp(mode_raw, "native")) mode = "on";
        else if (!strcmp(mode_raw, "alt") || !strcmp(mode_raw, "iridium")) mode = "alt";
    }
    if (!mode) {
        const char *gm = getenv("PODIUM_MODE");
        if (!gm || !*gm) {
            (void)s5l_read_first_trim("/data/podium/mode", guest_mode, sizeof guest_mode);
            gm = guest_mode;
        }
        mode = (!strcmp(gm, "rockbox") || !strncmp(gm, "rockbox:", 8)) ? "alt" : "on";
    }

    int jack = dock_jack();
    int pcm_found = fm_find_capture_pcm(capdev, sizeof capdev);
    int avail = 0;
    if (fm_cap_env && *fm_cap_env) avail = 1;
    if (!avail) {
        snprintf(path, sizeof path, "%s/fm.pcm", acc_dir);
        if (stat(path, &st) == 0 && st.st_size > 0) avail = 1;
    }
    snprintf(path, sizeof path, "%s/power", fm_sysfs);
    int sysfs_power_exists = (access(path, F_OK) == 0);
    if (sysfs_power_exists) avail = 1;
    if (pcm_found) avail = 1;

    int powered = 0;
    if (avail && sysfs_power_exists) {
        if (s5l_read_first_trim(path, pwr_buf, sizeof pwr_buf) == 0 && pwr_buf[0])
            powered = !strcmp(pwr_buf, "1");
        else
            snprintf(pwr_buf, sizeof pwr_buf, "0");
    }

    /* Delegate once to podium-radio-ctl on an edge that mutates state:
     * acc/fm attach/detach reconcile, or unplugging while tuner/relay is on. */
    snprintf(path, sizeof path, "%s/fm", acc_dir);
    (void)s5l_read_first_trim(path, have, sizeof have);
    int want_on = (!strcmp(mode, "on") && jack && avail);
    int reconcile_needed = want_on ? (strcmp(have, "on") != 0) : (strcmp(have, "off") != 0);
    int unplug_needed = !jack && (powered || fm_audio_cap > 0 || fm_audio_play > 0 || fm_audio_pipe);
    if ((reconcile_needed || unplug_needed) && ctl_tool && access(ctl_tool, X_OK) == 0)
        return -1;

    char out[1024];
    int n = snprintf(out, sizeof out, "available\t%d\njack\t%d\nmode\t%s\n", avail, jack, mode);
    if (n < 0) return -1;
    if (avail) {
        snprintf(path, sizeof path, "%s/frequency", fm_sysfs);
        if (s5l_read_first_trim(path, khz_buf, sizeof khz_buf) != 0 || !khz_buf[0])
            snprintf(khz_buf, sizeof khz_buf, "0");
        n += snprintf(out + n, sizeof out - (size_t)n, "powered\t%s\nkhz\t%s\n",
                      pwr_buf[0] ? pwr_buf : "0", khz_buf);
        if (powered) {
            char sig[128];
            snprintf(path, sizeof path, "%s/signal", fm_sysfs);
            if (s5l_small_read(path, sig, sizeof sig) > 0 && !strncmp(sig, "rssi_dbm=", 9)) {
                sig[strcspn(sig, "\r\n")] = 0;
                const char *dbm = sig + 9;
                const char *sp = strchr(dbm, ' ');
                const char *st_pos = strstr(sig, "stereo=");
                if (sp && st_pos) {
                    n += snprintf(out + n, sizeof out - (size_t)n,
                                  "signal\t%.*s\nstereo\t%s\n",
                                  (int)(sp - dbm), dbm, st_pos + 7);
                }
            }
        }
    }
    snprintf(out + n, sizeof out - (size_t)n, "capture\t%s\n", capdev);
    fm_rds_state_append(out, sizeof out);
    guest_reply(reply_ptr, reply_cap, out);
    return 0;
}

/* One operation of the data call that a program answers. */
struct radio_cmd {
    const char *env, *tool;     /* the program: a test's own one, else this path */
    char *argv[6];
    const char *input;          /* a line for its standard input */
    int timeout_ms;             /* how long the guest is held for it at most */
    const char *folder_env;     /* it makes a file (jobs.h); only as a job */
};

/* Which program answers operation op, and how to start it. req is cut at its
 * tabs into the arguments. Returns 0, or -2 for an operation without one. */
static int radio_cmd(uint32_t op, char *req, struct radio_cmd *c) {
    static const struct { uint8_t op, tool; const char *verb; int timeout_ms; } table[] = {
        /* tool 0: radio and sound, 1: YouTube Music, 2: games, apps, extensions, 3: the music library,
         * 4: Rockbox themes */
        { 1, 0, "features", 3000 },        { 2, 0, "bt-state", 3000 },
        { 3, 0, "bt-scan", 10000 },        { 4, 0, "bt-pair", 15000 },
        { 5, 0, "bt-connect", 35000 },     { 6, 0, "bt-forget", 3000 },
        { 7, 0, "wifi-state", 3000 },      { 8, 0, "wifi-scan", 10000 },
        { 9, 0, "wifi-join", 25000 },      { 10, 0, "audio-routes", 3000 },
        { 11, 0, "audio-route", 3000 },    { 13, 0, "bt-list", 3000 },
        { 14, 0, "bt-disconnect", 3000 },  { 15, 0, "bt-power", 3000 },
        { 16, 0, "wifi-power", 10000 },    { 17, 0, "wifi-saved", 3000 },
        { 18, 0, "wifi-forget", 3000 },    { 19, 1, "auth-state", 3000 },
        { 20, 1, "auth-begin", 20000 },    { 21, 1, "auth-poll", 20000 },
        { 22, 1, "auth-logout", 3000 },    { 23, 1, "playlist", 20000 },
        { 24, 1, "playlists", 20000 },     { 25, 1, "playlist", 20000 },
        { 26, 1, "download", 120000 },     { 27, 1, "search", 20000 },
        { 34, 2, "--list", 10000 },        { 35, 2, "--info", 10000 },
        { 36, 2, "--stage", 300000 },       { 37, 2, "--remove", 10000 },
        { 40, 2, "--update-all", 300000 },
        { 38, 0, "wifi-online", 15000 },
        { 39, 0, "system-poweroff", 5000 }, { 41, 3, "beside", 60000 },
        { 42, 4, "list", 10000 },          { 43, 4, "info", 10000 },
        { 44, 4, "preview", 60000 },       { 45, 4, "get", 120000 },
        { 46, 0, "fm-state", 3000 },        { 47, 0, "fm-mode", 3000 },
        { 48, 0, "fm-open", 3000 },
        { 49, 0, "usb-cable-state", 3000 }, { 50, 0, "usb-cable-answer", 3000 },
        { 51, 0, "fm-power", 3000 },        { 52, 0, "fm-tune", 3000 },
        { 53, 0, "fm-seek", 6000 },         { 54, 0, "fm-scan", 30000 },
        { 55, 0, "fm-stations", 3000 },
    };
    static const char *const envs[] = {
        "VPOD_RADIO_CTL", "VPOD_YOUTUBE_CTL", "VPOD_INSTALL_CTL", "VPOD_LIBRARY_CTL",
        "VPOD_THEMES_CTL"
    };
    static const char *const tools[] = {
        "/usr/bin/podium-radio-ctl", "/usr/bin/iridium-youtube-ctl", "/usr/bin/iridium-install",
        "/usr/bin/iridium-library", "/usr/bin/iridium-themes"
    };
    size_t i = 0;
    int n = 2;

    while (i < sizeof table / sizeof table[0] && table[i].op != op) i++;
    if (i == sizeof table / sizeof table[0]) return -2;
    memset(c, 0, sizeof *c);
    c->env = envs[table[i].tool];
    c->tool = tools[table[i].tool];
    c->timeout_ms = table[i].timeout_ms;
    c->argv[0] = (char *)strrchr(c->tool, '/') + 1;
    c->argv[1] = (char *)table[i].verb;
    if (op == 23) {
        c->argv[2] = (char *)"LM";          /* the list of liked songs */
        return 0;
    }
    if (op == 26) c->folder_env = "IRIDIUM_YT_OUTDIR";
    if (op == 41) c->folder_env = "IRIDIUM_LIBRARY_OUT";
    if (op == 44 || op == 45) c->folder_env = "IRIDIUM_THEMES_OUT";
    while (req && *req && n < 5) {
        char *tab = strchr(req, '\t');
        if (tab) *tab++ = 0;
        c->argv[n++] = req;
        if (op == 9) {
            c->input = tab;                 /* the passphrase: never an argument */
            break;
        }
        req = tab;
    }
    if (op == 26 && !yt_id_ok(c->argv[2] ? c->argv[2] : "")) return -2;
    return 0;
}

/* Operations 29 to 32: the same programs as jobs, so the guest runs on while
 * they work (jobs.h). Returns what the call returns to the guest. */
static int32_t radio_job(uint32_t op, char *req, uint32_t reply_ptr, uint32_t reply_cap) {
    static uint8_t piece[65536];
    char text[8192];
    char *rest = strchr(req, '\t');
    struct radio_cmd c;
    struct job_spec spec;
    const char *why = "This is not part of this build.", *tool;
    int id = atoi(req);

    if (rest) *rest++ = 0;
    if (op == 30) {
        job_look(id, text, sizeof text);
    } else if (op == 31) {
        job_stop(id);
        snprintf(text, sizeof text, "ok\n");
    } else if (op == 32) {
        uint32_t want = reply_cap < sizeof piece ? reply_cap : (uint32_t)sizeof piece;
        long got = job_read(id, rest ? strtoul(rest, NULL, 10) : 0, piece, want);
        /* Not read straight into the guest's memory: a system call fails on a
         * page the translator has write-protected, a copy is let through. */
        uint8_t *to = got > 0 ? s5l8702_ram_ptr(reply_ptr, (uint32_t)got) : NULL;
        if (to) memcpy(to, piece, (size_t)got);
        else for (long i = 0; i < got; i++)
            s5l8702_mem_write(reply_ptr + (uint32_t)i, 1, piece[i]);
        return got < 0 ? -2 : (int32_t)got;
    } else {
        id = 0;
        if (atoi(req) == 41) s5l8702_disk_flush();      /* it reads the songs from the card */
        if (radio_cmd((uint32_t)atoi(req), rest, &c) == 0) {
            tool = getenv(c.env);
            spec = (struct job_spec){ tool && *tool ? tool : c.tool, c.argv, c.input,
                                      c.timeout_ms * 2, c.folder_env };
            id = job_start(&spec, &why);
        }
        if (id) snprintf(text, sizeof text, "ok\t%d\n", id);
        else snprintf(text, sizeof text, "error\t%s\n", why);
    }
    guest_reply(reply_ptr, reply_cap, text);
    return 0;
}

int32_t s5l8702_radio_data(uint32_t block_addr) {
    uint32_t hdr[6] = { 0 };
    char req[1024] = "", out[8192] = "";
    struct radio_cmd c;
    int rc;

    for (int i = 0; i < 6; i++)
        s5l8702_mem_read(block_addr + 4u * (uint32_t)i, 4, &hdr[i]);
    uint32_t op = hdr[0], req_ptr = hdr[1], reply_ptr = hdr[3], reply_cap = hdr[4];
    if (!reply_ptr || reply_cap < 2u) return -2;
    if (req_ptr) guest_str(req_ptr, req, sizeof req);

    switch (op) {
    case 12:
        /* Synchronous text ask not applicable natively without modal; empty string. */
        s5l8702_mem_write(reply_ptr, 1, 0);
        return 0;
    case 28:
        /* Open Iridium's own Wi-Fi page over the guest. */
        if (!g_dev_replay) frameout_event(FRAMEOUT_EVENT_RADIO, 2);
        s5l8702_mem_write(reply_ptr, 1, 0);
        return 0;
    case 29: case 30: case 31: case 32:
        return radio_job(op, req, reply_ptr, reply_cap);
    case 33:
        /* Stop the guest, put in place what jobs have fetched, start it again. */
        if (!g_dev_replay) frameout_event(FRAMEOUT_EVENT_GAME, 1);
        guest_reply(reply_ptr, reply_cap, "ok\n");
        return 0;
    case 56:
        return radio_fm_audio(req, reply_ptr, reply_cap);
    case 57:
        return radio_fm_rds(reply_ptr, reply_cap);
    case 36: case 38: case 41: case 44: case 45:
        return -2;              /* longer than a menu may stand still: only as a job */
    }
    if (radio_cmd(op, req, &c) != 0) return -2;
    /* Answer periodic background polls (fm-state, usb-cable-state) natively in
     * C when VPOD_RADIO_CTL is not overridden, avoiding 200+ ms synchronous
     * shell/arecord forks on the guest CPU thread during audio playback. */
    if ((op == 46 || op == 49) && (!c.env || !getenv(c.env) || !*getenv(c.env))) {
        if (op == 49) return radio_usb_cable_state_fast(reply_ptr, reply_cap);
        if (radio_fm_state_fast(reply_ptr, reply_cap, c.tool) == 0) return 0;
    }
    /* Legacy 26 has no job reader. Persist only the request in this call;
     * 29/26 still streams the result to the guest through 30 and 32. */
    if (op == 26) {
        c.argv[1] = "queue";
        c.timeout_ms = 3000;
    }
    rc = run_radio_ctl(c.env, c.tool, c.argv, out, sizeof out, c.timeout_ms, c.input);
    if (op == 46 && rc == 0) fm_rds_state_append(out, sizeof out);
    /* Copy the tool's own lines even on a failure: its "error\t..." line is
     * the only explanation the guest can show. */
    guest_reply(reply_ptr, reply_cap, out);
    return rc == 0 ? 0 : rc;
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

/* ---------- Gaming Extras: machine state (docs/GAMING-EXTRAS.md) ----------
 * A save state and a rewind snapshot both need the whole Classic machine:
 * the register file s5l (VIC, timers, PMU/codec, clickwheel, LCD/DISP,
 * DMAC/I2S, ATA, SPI/AES and the CP15 core registers), the guest decoder
 * table dsp and its output rate. DRAM and IRAM are the caller's: it copies
 * them page by page so the rewind ring can share unchanged pages. The bytes
 * are only valid for the runner build that saved them (the caller puts the
 * build stamp in its own header), because they are the structs as compiled. */
size_t s5l8702_state_size(void) {
    return sizeof(struct s5l_state) + sizeof(dsp) + sizeof(g_dsp_hz);
}

/* The host's own pointers and descriptors are never part of the state: the
 * caller's live ones stay in place across a load. */
int s5l8702_state_save(void *buf, size_t n) {
    if (!buf || n < s5l8702_state_size()) return -1;
    struct s5l_state c = s5l;
    c.dram = NULL;
    c.iram = NULL;
    c.nor = NULL;
    c.direct = NULL;
    c.dram_fd = -1;
    c.iram_fd = -1;
    uint8_t *p = buf;
    memcpy(p, &c, sizeof c);
    p += sizeof c;
    memcpy(p, &dsp, sizeof dsp);
    p += sizeof dsp;
    memcpy(p, &g_dsp_hz, sizeof g_dsp_hz);
    return 0;
}

int s5l8702_state_load(const void *buf, size_t n) {
    if (!buf || n < s5l8702_state_size()) return -1;
    struct s5l_state c;
    const uint8_t *p = buf;
    memcpy(&c, p, sizeof c);
    p += sizeof c;
    if (c.dram_size != s5l.dram_size) return -1;
    uint8_t *dram = s5l.dram, *iram = s5l.iram, *nor = s5l.nor, *direct = s5l.direct;
    int dram_fd = s5l.dram_fd, iram_fd = s5l.iram_fd;
    s5l = c;
    s5l.dram = dram;
    s5l.iram = iram;
    s5l.nor = nor;
    s5l.direct = direct;
    s5l.dram_fd = dram_fd;
    s5l.iram_fd = iram_fd;
    /* An MMU section alias is a host mapping of this process; the guest's
     * page table (restored with the rest of CP15/DRAM) recreates it on the
     * first touch, so every alias starts as "through the bus". */
    for (int i = 0; i < s5l.n_alias; i++) s5l.alias[i].native = 0;
    memcpy(&dsp, p, sizeof dsp);
    p += sizeof dsp;
    memcpy(&g_dsp_hz, p, sizeof g_dsp_hz);
    /* Guest code and page tables may now differ from the translated blocks. */
    s5l.ram_gen++;
    jit_flush();
    /* Make the next frame poll present the restored picture instead of the
     * one that was on the panel a moment ago. */
    s5l.disp_dirty = 1;
    s5l.fb_dirty = 1;
    s5l.layer_hash_valid = 0;
    s5l.last_compose_us = 0;
    s5l.last_present_us = 0;
    return 0;
}

uint8_t *s5l8702_dram_ptr(void) { return s5l.dram; }
size_t s5l8702_dram_len(void) { return s5l.dram_size; }
uint8_t *s5l8702_iram_ptr(void) { return s5l.iram; }
size_t s5l8702_iram_len(void) { return S5L_IRAM_SIZE; }
