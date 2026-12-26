/* vPod Classic: the S5L8702 machine, in vPod's own code.
 *
 * No emulator in the loop. The guest ARM image is loaded the way the S5L8702
 * boot ROM loads it (two scatter segments), then executed by interp.c. That
 * makes this build run on any host, so device bring-up can be measured here
 * instead of on the player.
 *
 * The device set is deliberately conservative: a register file for blocks
 * whose behaviour is not modelled yet, with every first touch logged. A boot
 * that stops is then a list of addresses to implement, not a black screen.
 *
 * Usage: vpod-classic <body> [--disk <img>] [--seconds N] [--max-insns N]
 *                      [--flat] [--bootinfo] [--servicemap] [--trace]
 *                      [--dump] [--devmap] [--selftest]
 *
 * --devmap lists the 0x100 blocks the firmware reached that this machine
 * cannot service, split at the first unmapped access (see the report).
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "interp.h"
#include "privtrap.h"
#include "dev_dwc2.h"
#include "s5l8702.h"
#include "usb_classic.h"

/* The OTG core's DMA side of the bus; the machine supplies guest memory. */
static void otg_dma(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest);
static int bus_read(void *ctx, uint32_t a, int size, uint32_t *val);

/* The host's side of the port: the enumeration it has in flight and what the
 * guest's stack has answered (see usb_host_step()). */
static struct {
    int issued;                  /* request has been put on the bus */
    int state;                   /* which request of the enumeration */
    int wait;                    /* batches spent waiting for the guest */
    int done;
    unsigned requests, bytes, total;
    uint64_t attach_insn;        /* when the device first attached */
    uint8_t dev[18];             /* the guest's device descriptor, once seen */
    int have_dev;
    uint8_t in[512];
    uint32_t got;
    /* The guest's configuration, kept from the GET_DESCRIPTOR that read it, and
     * what the host found in it: its mass-storage interface and the endpoints
     * its own descriptors name. */
    uint8_t cfg[256];
    unsigned cfg_len;
    int ms_ok, ms_ep_in, ms_ep_out;
    /* Bulk-only transport, after the control enumeration: which command, which
     * stage, and the bytes that came back. */
    int b_state, b_cmd, said;
    uint32_t b_wait, b_got;
    unsigned b_arms;             /* the arm the last command block went into */
    uint16_t b_need;
    uint8_t b_in[4096];
    uint32_t bulk_bytes;
    int bulk_match;
    /* The block length the guest declares in READ CAPACITY. It decides the
     * size of its own bulk transfer, so the host has to ask for that, not for
     * an assumed 512. */
    uint32_t blk_len;
    /* The HID function, if the guest's configuration declares one: its
     * interrupt IN endpoint, and how many IN tokens the host has offered. */
    int hid_ep, hid_tries, hid_reports, hid_state;
    int out_data;                /* the request on the bus carries OUT data */
} uh;

#define KIB(x) ((uint32_t)(x) * 1024u)

/* VPOD_WHEEL_TRACE prints the first 60 non-zero click-wheel register reads, so
 * "is the guest being told a button is down" is a measurement, not a guess. */
static int wheel_trace_n;
/* VPOD_USB_INSERT_AFTER=<insns> holds the cable off until that instruction
 * count and then plugs it in, which is the order a player sees in use: the
 * machine is running before someone connects it. A cable asserted from reset
 * instead reaches the guest while it is still booting, and nothing may be
 * listening for the insertion event yet -- a difference a run has to be able
 * to make and measure, not assume. */
static uint64_t usb_insert_after;

/* --- S5L8702 map ------------------------------------------------------- */
#define DRAM_BASE      0x08000000u
#define DRAM_UNCACHED  0x88000000u
/* The SoC answers the same DRAM again 0x40000000 above it, and code that must
 * not go through the data cache reads and writes through that mirror: the USB
 * driver keeps its endpoint-0 buffer there and hands the physical address to
 * the controller's DMA. Both forms must reach the same bytes, or the driver
 * reads a buffer the controller never wrote (all zeroes) and hands the USB
 * core a zeroed setup packet. */
#define DRAM_ALIAS     0x48000000u

/* The DRAM the machine puts behind 0x08000000. It is a setting, not a constant:
 * the real board ships with 64 MiB and this machine can offer 96, which is the
 * most that fits below the host page at 0x0F000000 (see docs/MEMORY-EXTENSION.md
 * for the second-window design that a larger size needs). Every region below is
 * sized from this one value and the boot information block carries it, so the
 * firmware and the machine cannot disagree about how much memory exists. */
static uint32_t classic_dram_bytes(void)
{
    static uint32_t sz;

    if (!sz) {
        uint32_t mb = 64u;
        const char *e = getenv("VPOD_CLASSIC_RAM_MB");

        if (e) mb = (uint32_t)strtoul(e, NULL, 0);
        if (mb < 32u) mb = 32u;
        if (mb > 96u) mb = 96u;
        sz = mb << 20;
    }
    return sz;
}
#define DRAM_SIZE      classic_dram_bytes()

/* One bit per 64 KiB guest block where the host holds guest RAM at the same
 * address. The interpreter's fast path asks for this mask; without it every
 * guest read and write goes through the bus function, which is the difference
 * between an interpreted guest and a usable one on the player. */
static uint8_t classic_direct[1u << 16];

/* Map guest DRAM where the guest expects to find it, so that a guest memory
 * access is a host memory access at the same address. Returns 1 when the
 * mapping is in place and the mask is filled. On a host where that address is
 * already taken the caller gets heap memory and the interpreter keeps its slow
 * path; no guest-visible behaviour differs between the two. */
static int classic_map_dram(uint8_t **dram)
{
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
    void *p = mmap((void *)(uintptr_t)DRAM_BASE, DRAM_SIZE,
                   PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);

    if (p != MAP_FAILED && p != (void *)(uintptr_t)DRAM_BASE) {
        munmap(p, DRAM_SIZE);
        p = MAP_FAILED;
    }
    if (p == MAP_FAILED) {
        /* Linux <4.17 lacks MAP_FIXED_NOREPLACE: verify /proc/self/maps first. */
        FILE *mf = fopen("/proc/self/maps", "r");
        int free_ok = 0;
        if (mf) {
            char line[256];
            free_ok = 1;
            while (fgets(line, sizeof line, mf)) {
                unsigned long a, b;
                if (sscanf(line, "%lx-%lx", &a, &b) == 2 &&
                    a < (unsigned long)(DRAM_BASE + DRAM_SIZE) &&
                    b > (unsigned long)DRAM_BASE) {
                    free_ok = 0;
                    break;
                }
            }
            fclose(mf);
        }
        if (free_ok) {
            p = mmap((void *)(uintptr_t)DRAM_BASE, DRAM_SIZE,
                     PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
        }
    }
    if (p == MAP_FAILED) {
        *dram = calloc(1, DRAM_SIZE);
        return 0;
    }
    *dram = p;
    for (uint32_t b = DRAM_BASE >> 16; b < (DRAM_BASE + DRAM_SIZE) >> 16; b++)
        classic_direct[b] = 1;
    return 1;
}
#define IRAM0_BASE     0x22000000u
#define IRAM1_BASE     0x22020000u
#define IRAM_SIZE      KIB(128)
#define NOR_BASE       0x20000000u

#define VIC0_BASE      0x38E00000u
#define VIC1_BASE      0x38E01000u
/* The interrupt-pending block behind the two controller pages. The guest's
 * IRQ path writes one bit per serviced source to +0x08 (for a VIC0 source) or
 * +0x0C (VIC1), which is a write-1-to-clear of that source: see the dispatcher
 * at IRAM 0x4e4c (`add r6,r4,#268` = +0x10C from 0x38E01F00) and 0x4e70
 * (`str r0,[r6]` with r0 = 1 << source). */
#define EDGEIC_BASE    0x38E02000u
#define EDGEIC_SIZE    0x1000u

#define TIMER_BASE     0x3C700000u
#define TIMER_STRIDE   0x20u
#define TIMER_MEM_SIZE 0x11Cu
#define TIMER_TSTAT    0x118u

/* The memory interface unit. The guest reaches one register in it, +0x00,
 * from live DRAM 0x082b3460: `ldr r2,[pc,#0x50]` (literal 0x38100000 at
 * 0x082b34b8), `ldr r1,[r2]`, `bic r1,r1,#7`, then `str r1,[r2]` with the low
 * three bits set to 1, 3 or 5 by the caller's argument. It is a read-modify-
 * write of a configuration word that preserves every other bit, so the only
 * behaviour the model has to provide is that the word reads back as written.
 * Nothing in the image tests a bit of it, so no other meaning is invented. */
#define MIU_BASE       0x38100000u
#define MIU_SIZE       0x1000u

/* The click-wheel controller, and the first input device the boot touches. The
 * driver's init at live DRAM 0x0806dc88 clears bits [15:0], [18:16], 19 and 22
 * of +0x00, writes 7 to +0x14, sets bit 0 of +0x10, writes 240000 to +0x08 and
 * sets bits 20 and 21 of +0x00; its event path at 0x08364514 writes
 * 0x80000000 | arg>>1 to +0x1C, sets bit 0 of +0x04 and then tests bit 3 of
 * +0x0C, returning when that bit is clear (`tst r0,#8; popeq` at 0x08364534).
 * So the machine the image describes is: the registers hold what was written
 * and no wheel event is pending until one is raised. Nothing here invents a
 * meaning for a bit; an event source (a real knob, or an injected one) is what
 * would set +0x0C's event bit later. */
#define WHEEL_BASE     0x3C200000u
#define WHEEL_SIZE     0x100u
/* The click-wheel controller's interrupt line. The guest's own enable write
 * proves it listens on line 23: 0x22004e14 stores 0x00800000 (1 << 23) to the
 * VIC0 int-enable, one bit per source, in the same pass that enables the timer
 * (bit 8) and the two DMA controllers (bits 16, 17). */
#define WHEEL_IRQ      23u

/* The serial port and the external interrupt controller, both named in the
 * SoC map this machine follows: 0x3cc00000 is the UART (`UARTC_BASE_ADDR`)
 * and 0x39a00000 is the EIC (`EIC_BASE` / `SYSALV_BASE`). The boot writes the
 * UART's control, config, interrupt, divisor and FIFO registers (+0x00 = 3,
 * +0x04 = 0x405, +0x0c = 1, +0x10 = 0x170, +0x28 = 0x0c, from live DRAM
 * 0x08364a64) and reads the EIC's status words (+0x8c, +0x98, +0xac, +0xcc,
 * +0xec, from live DRAM 0x08361fc4). Neither access in the image tests a bit
 * of what it reads, so both are modelled as registers that return what was
 * written; nothing about a bit's meaning is invented, and an access outside
 * these windows is still refused by name. */
/* The clock divider block at 0x38500000 (`SM1_BASE` in the SoC map). The boot
 * computes a divider and writes it to +0x1000 (IRAM 0x23b4 `str r0,[r1]`, r1
 * from the literal pool) right before it programs the GPIO pins that select
 * the same clock, and never reads it back: a register that returns what was
 * written is the whole of what the image asks of it. */
#define SM1_BASE       0x38500000u
#define SM1_SIZE       0x2000u   /* the divider lives at +0x1000, so the
                                  * window has to reach past it */

#define UART0_BASE     0x3CC00000u
/* Four ports sit 0x4000 apart: their receive registers are at 0x3CC00020,
 * 0x3CC04020, 0x3CC08020 and 0x3CC0C020, which is the stride the serial
 * bring-up writes to. A window of 0x1000 answered only the first port, so a
 * guest that also programs the debug port's second one (0x3CC04004, written by
 * the Rockbox 6G image at pc 0x080856d4) hit a window the machine lacked. */
#define UART0_SIZE     0x10000u
#define EIC_BASE       0x39A00000u
#define EIC_SIZE       0x1000u

#define CLK_BASE       0x3C500000u
#define I2C0_BASE      0x3C600000u
#define GPIO_BASE      0x3CF00000u
/* The board's media-present strap: GPIO pin 86 is group 10 (base +0x140),
 * PDAT bit 6 (+0x04). The OS's mount decision reads it at 0x080aeca4; with a
 * drive attached it must read 1 or the volume is never mounted and the user
 * interface never starts. What the pin is wired to on the real board is
 * undetermined; what the firmware requires is that it follow the drive. */
#define GPIO_MEDIA_ADDR (10u * 0x20u + 0x04u)
#define GPIO_MEDIA_BIT  6
/* The USB power controller's status pins. The retail power path polls these
 * instead of asking the PMU (33 reads of the two data registers in a 60 M
 * instruction run, and not one PMU status read): D3 is its "USB inserted"
 * input (PCON group 12 bits 12-15) and C4 is the charger's open-drain status
 * (PCON group 11 bits 16-19), low while it is charging. */
#define GPIO_USB_INS_ADDR (12u * 0x20u + 0x04u)
#define GPIO_USB_INS_BIT  3
#define GPIO_CHG_ADDR     (11u * 0x20u + 0x04u)
#define GPIO_CHG_BIT      4
#define RTC_BASE       0x3D200000u

#define ATA_BASE       0x38700000u
/* S5L8702 random number generator. The guest seeds it and reads it back; an
 * unmapped window here is a register the part answers, not noise. */
#define RNG_BASE       0x3C100000u
static uint32_t classic_rng_state = 0x13572468u;
#define DISP_BASE      0x38900000u   /* display pipeline: five layer descriptors */
#define DISP_SIZE      0x1000u
#define WDT_BASE       0x3C800000u   /* watchdog and reset control */
#define WDT_SIZE       0x100u
#define UPHY_BASE      0x3C400000u   /* USB PHY configuration */
#define UPHY_SIZE      0x1000u
#define I2S0_BASE      0x3CA00000u   /* audio transmit interface, DMA-fed */
#define I2S0_SIZE      0x100u
#define LCD_BASE       0x38300000u
#define LCD_WIN_BASE   0x39200000u
#define LCD_WIN_SIZE   (1u << 20)
#define DMAC0_BASE     0x38200000u
#define DMAC1_BASE     0x39900000u
#define DMAC_SIZE      0x1000u
/* The disk's logical sector: what the sector count register counts and what an
 * LBA step walks. Measured from the resident driver, which reads one 512-byte
 * sector per command and takes its partition LBAs in 512-byte units. */
#define ATA_SECTOR     512u
/* How many read commands keep their sector for the exit report: the disk
 * path's evidence that the guest ended up holding the image's bytes. */
#define DISK_WITNESS_MAX 16

/* PL192 VIC: 32 sources per controller here. */
#define VIC_NREGS      0x400u
#define VIC_VECTADDR   0x100u
#define VIC_VECTCNTL   0x200u

/* ATA controller register offsets (S5L8702). The block is not a task file at
 * +0: control is 0x00 (bit 0 enable, bit 1 clocked down), the soft reset is
 * 0x0c, the interrupt latch 0x10 (write one to clear, 0x14 its mask), and the
 * device registers start at 0x54, with the bridge's handshake at 0x78 and its
 * answer register at 0x7c. Measured on the 2.0.5 body: the boot's power-up
 * routine at `0x08362d80` reads 0x00, writes it enabled, writes it disabled,
 * runs the soft reset at 0x0c twice, writes 0x00 enabled again and finishes
 * with 0x18 = 0x40 -- eleven accesses in 120 M instructions and no task-file
 * cycle at all. A map that puts the latch at 0x00 answers the driver's enable
 * read with a zero, so the disk is never probed. */
#define ATA_CONTROL    0x00u
#define ATA_COMMAND    0x08u
#define ATA_SWRST      0x0Cu
#define ATA_IRQSTAT    0x10u
#define ATA_IRQMASK    0x14u
#define ATA_STATUS     0x1Cu
#define ATA_XFR_NUM    0x34u
#define ATA_TBUF_START 0x3Cu
#define ATA_PIO_DTR    0x54u
#define ATA_PIO_FED    0x58u
#define ATA_PIO_SCR    0x5Cu
#define ATA_PIO_LLR    0x60u
#define ATA_PIO_LMR    0x64u
#define ATA_PIO_LHR    0x68u
#define ATA_PIO_DVR    0x6Cu
#define ATA_PIO_CSD    0x70u
#define ATA_PIO_DAD    0x74u
#define ATA_PIO_READY  0x78u
#define ATA_PIO_RDATA  0x7Cu
#define ATA_CMD_START  0x01u
#define ATA_CMD_STOP   0x02u
/* PIO_READY: bit 1 says a cycle may start, bit 0 says an answer is waiting for
 * the guest to take from PIO_RDATA. The drivers on this machine (and Rockbox's
 * storage_ata-6g.c, which states the protocol out in full) wait on bit 1, read
 * the register, wait on bit 0, and only then read PIO_RDATA -- so bit 0 belongs
 * to every register read, not to sector data alone. */
#define ATA_READY_CYCLE 0x02u
#define ATA_READY_RDATA 0x01u

/* PCF50635 registers used before the display comes up. */
#define PMU_INT1       0x02u
#define PMU_INT6       0x85u
#define PMU_GPIOSTAT   0x87u
#define PMU_OOCSTAT    0x12u
#define PMU_MBCS1      0x4bu
#define PMU_MBCS2      0x4cu
#define PMU_MBCS3      0x4du
#define PMU_INT1M      0x07u
#define PMU_INT2M      0x08u
#define PMU_ADCC1      0x54
#define PMU_ADCS1      0x55
#define PMU_ADCS2      0x56
#define PMU_ADCS3      0x57

/* I2C controller registers. */
#define IICCON   0x00u
#define IICSTAT  0x04u
#define IICADD   0x08u
#define IICDS    0x0Cu
#define IICUNK10 0x10u
#define IICUNK14 0x14u
#define IICUNK18 0x18u
#define IICSTAT2 0x20u

#define MAX_REGS 4096

/* The ARM926EJ-S system-control registers, kept as a register file (see
 * cp15_op for what is modelled and what deliberately is not). */
struct cp15_state {
    uint32_t sctlr;     /* c1: control register (MMU, caches, alignment) */
    uint32_t ttb;       /* c2,c0: translation table base */
    uint32_t dacr;      /* c3,c0: domain access control */
    uint32_t fsr[2];    /* c5: data / instruction fault status */
    uint32_t far[2];    /* c6: data / instruction fault address */
    uint32_t tcm;       /* c9,c1: TCM configuration, kept for read-back */
    uint32_t fcse;      /* c13,c0: fast context switch PID */
    uint32_t context;   /* c13,c1: context ID */
};

struct reg {
    uint32_t addr;
    uint32_t val;
};

struct classic {
    uint8_t *dram;
    uint8_t *iram0;
    uint8_t *iram1;
    uint8_t *nor;

    int disk;
    uint64_t disk_size;
    uint64_t insn;

    /* VIC */
    uint32_t vic[2][VIC_NREGS / 4];
    uint32_t raw[2];

    /* timers */
    struct {
        uint32_t con, cmd, data0, data1, pre, cnt;
    } tim[9];   /* the block has at least nine channels: the guest's tick
                 * dispatcher at IRAM 0x26d4 builds each channel's control
                 * address as 0x3c700020 + n*0x20 for n = 4..7, and n = 7 is
                 * 0x3c700100, which is channel 8's CON. */
    uint32_t tstat;
    uint64_t timer_acc;      /* ECLK ticks, scaled */
    /* The microsecond counter behind timer E's counter register (0x3C7000B4).
     * It free-runs, so a delay loop that only ever reads it still makes
     * progress; see timer_read(). */
    uint64_t us_ticks, us_acc;
    uint64_t wfi_sleeps;     /* WFI instructions the core slept through */
    uint64_t idle_cycles;    /* cycles the core slept, not instructions */
    uint32_t line_irqs[32];  /* interrupts taken per VIC0 line */

    /* I2C */
    uint32_t iiccon, iicstat, iicadd, iicds, iicstat2, iicunk14, iicunk18;
    int i2c_busy, i2c_addr_pending, i2c_reg_pending, i2c_read_mode;
    int i2c_byte_done;
    /* A started byte is not the same thing as a finished one; see i2c_arm. */
    int i2c_armed, i2c_addr_ev;
    /* The register index of the current write, and whether data followed it.
     * A driver addresses a register with one write transfer and then reads it
     * with a repeated START; the pointer has to come back to the index, not
     * stay past the data it just wrote. */
    int i2c_wrote_data;
    uint8_t i2c_dev, i2c_reg, i2c_reg_saved;
    /* Set by every IICDS write and cleared when the byte is taken, so one
     * loaded byte is clocked once however many start-bit or retire writes
     * follow it. The power driver and its state machine both start a byte, and
     * stepping on both advanced the register pointer twice per byte. */
    int i2c_ds_fresh;
    /* A byte the guest loads and clocks while the engine is still holding
     * receive mode is the register index of the transfer it is about to
     * start, not a reply: the power driver loads IICDS, starts the byte, and
     * only then loads the device address and the transmit START. Held here and
     * latched as the register when that START arrives. */
    int i2c_hold_valid;
    uint8_t i2c_hold_byte;
    /* Counters that tell a driver waiting on the bus from a model that never
     * clocked the byte: a step refused while one was already in flight, and
     * bytes actually clocked. A transfer that times out with steps refused is
     * a model that swallowed the driver's byte; one that times out with none
     * refused is a driver waiting for something else. */
    uint32_t i2c_steps, i2c_refused;
    uint8_t pmu[256];
    int batt_pct;        /* modeled state of charge 0..100 */
    char batt_state;     /* 'u' battery, 'c' charging, 'f' full, 'r' external resting */

    /* ATA */
    uint32_t ata_reg[0x100 / 4];
    /* The Classic's disk has 4096-byte logical sectors: its partition table
     * counts them (the FAT32 volume begins at LBA 23381, byte 95,768,576).
     * IDENTIFY itself is still one 512-byte block, hence ata_len. */
    uint8_t ata_sec[4096];
    uint32_t ata_len;
    uint32_t ata_pos;
    uint8_t ata_out[4096];
    uint32_t ata_outpos;
    int ata_read, ata_drq;
    uint32_t ata_lba, ata_nsec;
    /* Bytes still owed to the guest for the command in flight. The sector
     * count register counts 512-byte units while the drive addresses 4096-byte
     * logical sectors (what IDENTIFY reports), so a command's length is
     * nsec * 512 bytes and a long transfer walks the drive's sectors. */
    uint32_t ata_left;
    /* SET MULTIPLE MODE count, in sectors per block for READ MULTIPLE. */
    uint32_t ata_multiple;
    /* The controller is a bridge, not a directly readable task file: a read of
     * one of the eight device registers is a bus cycle whose answer arrives in
     * PIO_RDATA, announced by bit 0 of PIO_READY. These hold the answer until
     * the guest takes it, so a driver that follows the documented sequence and
     * one that reads the register directly both see the same bytes. */
    uint32_t ata_cbr;
    int ata_cbr_valid;
    int ata_irq;
    /* Guest-side evidence counters: what the guest itself asked the disk for
     * and whether it ever reached the USB controller. They are reported so a
     * run can say "the guest did this", not "the machine would". */
    unsigned ata_cmds;
    /* Which commands, and how many data words each transfer actually moved:
     * "one command" on its own does not say whether the driver identified the
     * drive, read a sector, or gave up between the two. */
    unsigned ata_cmd_hist[256];
    unsigned ata_words;
    unsigned usb_hits;
    /* 1 while the machine has a host on its USB port (the state that puts Vbus
     * on the connector, before any guest driver is involved). */
    int usb_host;
    /* The first sector of the last read command the guest issued, and where
     * those bytes turned up in guest DRAM when the run ended: the disk path's
     * own end-to-end evidence, so a run can say the guest holds the disk's
     * bytes rather than the machine having served a register. */
    struct {
        uint32_t lba, nsec, cmd;
        uint8_t bytes[512];
    } disk_witness[DISK_WITNESS_MAX];
    unsigned disk_witness_n;
    /* Per-sector verification taken at the moment a transfer hands over the
     * sector's last word, while the driver's buffer still holds it. The exit
     * witness above can only see whatever survived in memory to the end, which
     * a cached sector does not. */
    uint32_t disk_live_ok, disk_live_bad, disk_live_shown;
    uint32_t ata_wit;               /* the current transfer is a read command */
    uint32_t ata_last_cmd;
    /* The last sector of a command is checked after the guest has stored its
     * final word, which is one cycle later than the port hands it over. */
    uint32_t ata_pend, ata_pend_lba;    /* a sector whose words all left the port */
    uint32_t ata_lz;                    /* the next sector is loaded on demand */

    /* DMAC */
    uint32_t dmac[2][DMAC_SIZE / 4];

    /* Everything not modelled yet: writes are kept, reads return them. */
    struct reg regs[MAX_REGS];
    int nregs;

    uint32_t unknown[64];
    int nunknown;
    /* The compatibility worklist (--devmap): one record per 0x100 block the
     * firmware reached that this machine cannot service, with the pc of the
     * first access. A block inside a modelled window is not recorded: the list
     * is what still has to be built, not what already works. */
    struct devmap_rec {
        uint32_t block;   /* the access address rounded down to its block */
        uint32_t pc;      /* the instruction that first reached it */
        uint32_t reads;
        uint32_t writes;
        uint32_t fetches; /* failed code fetches into the block */
        uint8_t before;   /* 1 when reached before the first unmapped access */
    } devmap[256];
    int ndevmap;
    uint32_t devmap_dropped; /* blocks past the table, so a cap cannot look like a total */
    int noise;      /* unmapped accesses seen, so the report can stay short */
    int trace;
    int devmap_on;            /* record the blocks this machine cannot service */

    /* ARM926 system control registers (see cp15_op) */
    struct cp15_state cp15;

    /* The last data abort the core raised. A guest that turns translation on
     * tells this machine its addresses are virtual; the model holds no table,
     * so a data access it cannot serve is the page the guest's own table never
     * mapped, and the truthful answer is a translation fault that names the
     * address in DFAR - not a silent zero that lets the guest act on garbage. */
    struct {
        uint32_t far;      /* faulting address, CP15 c6,c0 */
        uint32_t fsr;      /* fault status, CP15 c5,c0 (bit 11 = write) */
        uint32_t pc;       /* the instruction that made the access */
        int pending;       /* set by the bus, cleared when the core takes it */
        unsigned taken;    /* aborts delivered, for the run report */
    } abort;

    /* The display pipeline, the audio transmitter and the watchdog, kept as
     * the register files the part implements (see dev_read / dev_write). The
     * guest writes all three before it paints, so a window that answered "no"
     * used to turn a register write into a silent zero; the run of 2026-12-10
     * shows them as the only windows it reaches that the machine lacked. */
    uint32_t disp_reg[DISP_SIZE / 4];
    uint32_t i2s_reg[I2S0_SIZE / 4];
    uint32_t wdt_reg[WDT_SIZE / 4];
    uint32_t uphy_reg[UPHY_SIZE / 4];

    /* The source each controller handed out on the last read of its 0xF00
     * register, so the matching acknowledgement retires that line (-1: none
     * outstanding). */
    int vic_latch[2];

    /* The panel behind the LCD command port, kept as the image it has been
     * sent. See panel_cmd(). */
    struct {
        uint16_t fb[320 * 240];   /* RGB565, row major */
        int x0, y0, x1, y1;       /* window, inclusive */
        int cx, cy;               /* the cell the next pixel goes to */
        int phase;                /* 0 idle, 1 parameters, 2 pixels */
        uint8_t cmd, par[4];
        int npar, want;
        int display_on;
        unsigned frames, lit;
        char outdir[192];         /* VPOD_FRAMES: write each frame here */
    } panel;

    /* Per-region service map: every memory-mapped access the machine handled,
     * with the width, the direction, the pc that made it and how often. RAM is
     * served by definition and is not recorded; this is the device map. */
    struct svc_rec {
        uint32_t addr;    /* word-aligned address */
        uint32_t pc;      /* pc of the first access */
        uint32_t count;
        uint8_t width;    /* 1, 2 or 4 bytes */
        uint8_t write;
    } svc[192];
    int nsvc;
    uint32_t svc_dropped;
    int svc_on;
    int svc_quiet;      /* 1 while the machine reads for a write's merge */

    int nor_touched;
    uint32_t stop_pc;
    uint64_t irqs;              /* IRQs actually taken by the core */
    uint64_t unmapped_insn;     /* instruction count at the first unmapped access */
    int dump;          /* print the pc ring at the first unmapped access */
    int stopped;
    char stop_why[160];
};

static struct classic m;
static struct arm_cpu *cur_cpu;    /* for the fault dump only */

/* The access-context accessors `dev.h` declares, for this harness's own link.
 *
 * The production runner gets them from the two machines it links together:
 * `dev_access_pc` from the Video SoC and `dev_access_lr` from the S5L8702. This
 * file is an alternative implementation of the same machine - it has its own
 * `main()` and its own `s5l8702_disk_*` - so it can never be linked beside
 * either of them, and the shared device models it does link (`dev_dwc2.c`,
 * `interp.c`) still call all three. Defining them here is therefore the whole
 * fix and it cannot collide: no build compiles `classic.c` together with
 * `s5l8702.c` or `dev_soc.c`.
 *
 * They answer from the live core rather than returning 0, because `dev_dwc2.c`
 * prints the pc and lr as the guest instruction that touched a register and a
 * hard zero would put a false address into a trace we then quote as evidence. */
uint32_t dev_access_pc(void) { return cur_cpu ? cur_cpu->r[15] : 0; }
uint32_t dev_access_lr(void) { return cur_cpu ? cur_cpu->r[14] : 0; }

/* This machine serves the OTG window from its own register table and keeps no
 * DWC2 shadow to print, so the watch dump has nothing to say here. */
void s5l8702_usb_watch_dump(void) { }

/* --- small helpers ----------------------------------------------------- */

static void note(struct classic *c, const char *fmt, ...)
{
    va_list ap;

    if (c->stopped) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(c->stop_why, sizeof(c->stop_why), fmt, ap);
    va_end(ap);
    c->stopped = 1;
}

static struct reg *reg_slot(struct classic *c, uint32_t addr, int create)
{
    int i;

    for (i = 0; i < c->nregs; i++) {
        if (c->regs[i].addr == addr) {
            return &c->regs[i];
        }
    }
    if (!create || c->nregs == MAX_REGS) {
        return NULL;
    }
    c->regs[c->nregs].addr = addr;
    c->regs[c->nregs].val = 0;
    return &c->regs[c->nregs++];
}

/* The path that produced a bad pointer or a bad branch matters more than the
 * address: print the interpreted pcs that led here, oldest first (bit 0 of an
 * entry means the instruction ran in IRQ mode), then the register set. Only
 * meaningful when the pc ring is on, which is what --dump does. */
static void dump_pc_ring(const char *why)
{
    unsigned i;

    fprintf(stderr, "vpod: last %u pcs before %s:\n", 64u, why);
    for (i = INTERP_PC_RING - 64; i < INTERP_PC_RING; i++) {
        uint32_t pc = interp_pc_ring[(interp_pc_ring_i + i) % INTERP_PC_RING];

        if (!pc) {
            continue;
        }
        fprintf(stderr, "  %08" PRIx32 "%s", pc & ~1u, (pc & 1u) ? " (irq)" : "");
        if ((i % 4) == 3) {
            fputc('\n', stderr);
        }
    }
    fputc('\n', stderr);
    if (cur_cpu) {
        int k;

        fprintf(stderr, "  regs:");
        for (k = 0; k < 15; k++) {
            fprintf(stderr, " r%d=%08" PRIx32, k, cur_cpu->r[k]);
        }
        fprintf(stderr, "\n  next pc=%08" PRIx32 " cpsr=%08" PRIx32 "\n",
                cur_cpu->r[15], cur_cpu->cpsr);
    }
}

static void log_unknown(struct classic *c, uint32_t addr, int write, uint32_t val)
{
    int i;

    for (i = 0; i < c->nunknown; i++) {
        if (c->unknown[i] == (addr & ~3u)) {
            return;
        }
    }
    if (c->nunknown < (int)(sizeof(c->unknown) / sizeof(c->unknown[0]))) {
        c->unknown[c->nunknown++] = addr & ~3u;
    }
    if (c->nunknown == 1) {
        c->unmapped_insn = c->insn;
    }
    if (c->nunknown == 1 && c->dump) {
        dump_pc_ring("the first unmapped access");
    }
    /* A guest that walks off the end of a buffer produces a new address every
     * iteration, so cap the lines: the first few show the pattern, the report
     * carries the count. The addresses themselves stay in c->unknown. */
    if (c->noise < 32) {
        fprintf(stderr, "vpod: unmapped %s 0x%08" PRIx32 " = 0x%08" PRIx32
                " (pc 0x%08" PRIx32 ")\n", write ? "write" : "read", addr,
                val, cur_cpu ? cur_cpu->r[15] : 0);
    } else if (c->noise == 32) {
        fprintf(stderr, "vpod: further unmapped accesses not printed\n");
    }
    c->noise++;
}

/* --- memory ------------------------------------------------------------ */

static int ram_read(struct classic *c, uint32_t a, int size, uint32_t *out)
{
    const uint8_t *p = NULL;

    if (a >= DRAM_BASE && a < DRAM_BASE + DRAM_SIZE) {
        p = c->dram + (a - DRAM_BASE);
    } else if (a >= DRAM_UNCACHED && a < DRAM_UNCACHED + DRAM_SIZE) {
        p = c->dram + (a - DRAM_UNCACHED);
    } else if (a >= DRAM_ALIAS && a < DRAM_ALIAS + DRAM_SIZE) {
        p = c->dram + (a - DRAM_ALIAS);
    } else if (a >= IRAM0_BASE && a < IRAM0_BASE + IRAM_SIZE) {
        p = c->iram0 + (a - IRAM0_BASE);
    } else if (a < IRAM_SIZE) {
        p = c->iram0 + a;               /* page 0 is IRAM0 */
    } else if (a >= IRAM1_BASE && a < IRAM1_BASE + IRAM_SIZE) {
        p = c->iram1 + (a - IRAM1_BASE);
    } else if (a >= NOR_BASE && a < NOR_BASE + KIB(1024)) {
        p = c->nor + (a - NOR_BASE);
        if (!c->nor_touched) {
            c->nor_touched = 1;
            fprintf(stderr, "vpod: first NOR read 0x%08" PRIx32 " (pc 0x%08"
                    PRIx32 ")\n", a, cur_cpu ? cur_cpu->r[15] : 0);
        }
    }
    if (!p || (a & (size - 1))) {
        return -1;
    }
    *out = 0;
    memcpy(out, p, size);
    return 0;
}

static int ram_write(struct classic *c, uint32_t a, int size, uint32_t v)
{
    uint8_t *p = NULL;

    if (a >= DRAM_BASE && a < DRAM_BASE + DRAM_SIZE) {
        p = c->dram + (a - DRAM_BASE);
    } else if (a >= DRAM_UNCACHED && a < DRAM_UNCACHED + DRAM_SIZE) {
        p = c->dram + (a - DRAM_UNCACHED);
    } else if (a >= DRAM_ALIAS && a < DRAM_ALIAS + DRAM_SIZE) {
        p = c->dram + (a - DRAM_ALIAS);
    } else if (a >= IRAM0_BASE && a < IRAM0_BASE + IRAM_SIZE) {
        p = c->iram0 + (a - IRAM0_BASE);
    } else if (a < IRAM_SIZE) {
        p = c->iram0 + a;
    } else if (a >= IRAM1_BASE && a < IRAM1_BASE + IRAM_SIZE) {
        p = c->iram1 + (a - IRAM1_BASE);
    } else if (a >= NOR_BASE && a < NOR_BASE + KIB(1024)) {
        return 0;
    }
    if (!p || (a & (size - 1))) {
        return -1;
    }
    memcpy(p, &v, size);
    return 0;
}

/* --- CP15: the ARM926EJ-S system control registers ----------------------
 *
 * The boot code reads and writes the core's system registers before it does
 * anything else: the control register (c1) for MMU, caches and alignment, the
 * translation table base (c2), domain access control (c3), the fault status
 * and address (c5/c6), cache and TLB maintenance (c7/c8), the TCM setup (c9)
 * and the fast-context-switch PID and context ID (c13).
 *
 * This is a register file, not an MMU. Retail software runs with translation
 * off, so a table base is stored and read back and never walked, and a cache
 * maintenance write is accepted and has no effect. The reset value of the
 * control register is 0 (MMU off, both caches off), which is the state this
 * machine models; if the guest turns MMU or cache bits on, the value is kept
 * so the report can show that it asked, rather than silently behaving as if
 * memory were translated. A register this file does not know is not guessed:
 * the op returns 0 and the run stops naming the exact CRn/op1/op2/pc, which is
 * the next thing to model.
 */
/* ARM926EJ-S identification, as the core reports it through c0: implementer
 * 0x41 (ARM), architecture 6, part 0x926, revision 5. */
#define ARM926_MAIN_ID  0x41069265u
/* Cache type: 16 KiB 4-way set-associative instruction and data caches, the
 * S5L8702 core's configuration. */
#define ARM926_CACHE_TYPE 0x0f0f0f0fu

/* One MCR/MRC. Returns 1 when the instruction executed, 0 when this machine
 * has no model for that coprocessor or register (the interpreter then stops
 * and the caller reports the instruction and its pc). */
static uint32_t vic_irq(struct classic *c);
static void timer_advance(struct classic *c, uint32_t insns);
static void i2c_deliver(struct classic *c);
static void wfi_sleep(struct classic *c);
static void trace_summary(void);   /* the read-trace totals, printed at the park or at exit */

static int cp15_op(void *ctx, struct arm_cpu *c, uint32_t insn)
{
    struct classic *cl = ctx;
    unsigned coproc = (insn >> 8) & 15u;
    unsigned op1 = (insn >> 21) & 7u;
    unsigned read = (insn >> 20) & 1u;
    unsigned crn = (insn >> 16) & 15u;
    unsigned rt = (insn >> 12) & 15u;
    unsigned op2 = (insn >> 5) & 7u;
    unsigned crm = insn & 15u;
    uint32_t *reg = NULL;
    uint32_t val = 0;
    int handled = 0;

    if (coproc != 15u) {
        return 0;               /* only CP15 is modelled here */
    }
    switch (crn) {
    case 0:                     /* identification space: read only */
        if (!read) {
            return 1;           /* a write to the ID space is ignored */
        }
        if (op1 == 0 && op2 == 0) {
            val = ARM926_MAIN_ID;
            handled = 1;
        } else if (op1 == 0 && op2 == 1) {
            val = ARM926_CACHE_TYPE;
            handled = 1;
        }
        break;
    case 1: reg = &cl->cp15.sctlr; break;
    case 2: reg = &cl->cp15.ttb; break;
    case 3: reg = &cl->cp15.dacr; break;
    case 5: reg = &cl->cp15.fsr[op2 & 1u]; break;
    case 6: reg = &cl->cp15.far[op2 & 1u]; break;
    case 7:                     /* cache maintenance, and WFI */
        if (!read && op1 == 0 && op2 == 4 && crm == 0) {
            wfi_sleep(cl);
            handled = 1;
            break;
        }
        /* "Test and clean D cache" (c7,c10,3) reports its verdict in the flags
         * when Rd is the flags register: the Z flag means there is no dirty
         * data left. Startup code polls it as `mrc p15,0,APSR_nzcv,c7,c10,3 /
         * bne`, so a read that leaves Z clear loops for ever. This core has no
         * data cache (a maintenance write is accepted and has no effect), so
         * there is never dirty data and the answer is always "complete". */
        val = (crm == 10u && op2 == 3u) ? 0x40000000u : 0u;
        handled = 1;
        break;
    case 8:                     /* TLB maintenance: accepted, no effect */
        val = 0;
        handled = 1;
        break;
    case 9:
        if (crm == 1u) {
            reg = &cl->cp15.tcm;
        }
        break;
    case 13:
        if (op2 == 0) {
            reg = &cl->cp15.fcse;
        } else if (op2 == 1) {
            reg = &cl->cp15.context;
        }
        break;
    case 15:                    /* test registers: reads are zero */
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
            /* c1 bits 16-31 are SBZ on this core: keeping them would make a
             * read-back claim a mode the core cannot enter. */
            *reg = c->r[rt] & (crn == 1u ? 0x0000ffffu : 0xffffffffu);
            return 1;
        }
    }
    if (!handled) {
        /* A register this file does not know is not guessed at: the run stops
         * and names the exact operation and pc, which is the next thing to
         * model rather than a plausible zero that hides the gap. */
        fprintf(stderr, "vpod: unmodelled CP15 %s c%u,c%u,%u (op1 %u) "
                "at pc 0x%08" PRIx32 "\n", read ? "read" : "write", crn,
                crm, op2, op1, cur_cpu ? cur_cpu->r[15] : 0);
        return 0;
    }
    if (read && rt != 15u) {
        c->r[rt] = val;
    }
    if (read && rt == 15u && getenv("VPOD_CP15_FLAGS")) {
        fprintf(stderr, "vpod: cp15 flags mrc c%u,c%u,%u val 0x%08" PRIx32
                " pc 0x%08" PRIx32 " cpsr 0x%08" PRIx32 "\n", crn, crm, op2,
                val, cur_cpu ? cur_cpu->r[15] : 0, c->cpsr);
    }
    if (read && rt == 15u) {
        /* MRC with Rd = APSR_nzcv moves bits 31:28 of the value into NZCV; no
         * general register is written. Core cache-maintenance polling depends
         * on it ("test and clean D cache" reads c7,c10,3 and loops while bit
         * 31 says work remains), so a read that leaves the flags alone makes
         * that poll unending. */
        c->cpsr = (c->cpsr & ~0xf0000000u) | (val & 0xf0000000u);
        if (getenv("VPOD_CP15_FLAGS")) {
            fprintf(stderr, "vpod: cp15 flags set cpsr 0x%08" PRIx32 "\n",
                    c->cpsr);
        }
    }
    return 1;
}

/* --- VIC (PL192 compatible) -------------------------------------------- */

/* Every line the machine has ever raised, for the report: a line the guest
 * enabled and the machine never raised is an interrupt whose handler is
 * installed and whose source is silent, which is what a boot blocked on an
 * event looks like from the device side. */
static uint32_t raw_ever[2];
static uint32_t raw_n[2][32];

static void vic_raise(struct classic *c, int which, unsigned line)
{
    if (line < 32) {
        c->raw[which] |= 1u << line;
        raw_ever[which] |= 1u << line;
        raw_n[which][line]++;
    }
}

/* The OTG core's interrupt line, re-evaluated after every access to it: the
 * core drives IRQ_USB_FUNC (VIC0 source 19) while GINTSTS under GINTMSK is
 * non-zero, and drops the line when the guest clears the last pending bit.
 * Nothing here invents arrival: the guest's own handler is what has to run. */
static void dwc2_irq_sync(struct classic *c)
{
    if (dwc2_irq_pending()) {
        vic_raise(c, 0, 19);
    } else {
        c->raw[0] &= ~(1u << 19);
    }
}

/* --- External interrupt controller (0x39A00000) ------------------------ */

/* Four banks of seven words: INTLEVEL at +0x80, INTSTAT at +0xA0, INTEN at
 * +0xC0, INTTYPE at +0xE0, word g holding the 32 pins of group g. Group g is
 * wired to EINT(6-g), which is VIC0 line 6-g. The mapping is not invented
 * here: it is what the Classic's own power driver programs when it arms the PMU
 * pin (group 3, bit 3, level, low) and what a working firmware on this
 * hardware relies on. */
#define EIC_INTLEVEL(g) (EIC_BASE + 0x80u + 4u * (uint32_t)(g))
#define EIC_INTSTAT(g)  (EIC_BASE + 0xA0u + 4u * (uint32_t)(g))
#define EIC_INTEN(g)    (EIC_BASE + 0xC0u + 4u * (uint32_t)(g))
#define EIC_INTTYPE(g)  (EIC_BASE + 0xE0u + 4u * (uint32_t)(g))
#define EIC_NGROUPS    7

/* The pin the power chip's interrupt output is wired to on this board is group
 * 3 bit 3 (GPIO 123). VPOD_PMU_PIN=<group>:<bit> moves it, and it is a probe,
 * not a model: if the firmware's own board wiring puts that output on another
 * line, every handler the machine wakes belongs to some other pin and the power
 * path stays asleep while the machine reports success. */
static int eic_pmu_group = 3;
static int eic_pmu_bit = 3;

/* Assert or release one pin's status bit, and carry the result to the VIC line
 * the group is wired to. A level source stays asserted until the guest clears
 * its own status bit: that is what the PMU's interrupt output does, and a model
 * that raises the line once would leave the guest waiting for the second half
 * of a handshake it never had to do. */
static int pmu_pending(struct classic *c)
{
    return (((uint32_t)c->pmu[PMU_INT1] & ~(uint32_t)c->pmu[PMU_INT1M]) |
            ((uint32_t)c->pmu[0x03]     & ~(uint32_t)c->pmu[PMU_INT2M])) != 0;
}

static void eic_sync(struct classic *c, int group)
{
    struct reg *st, *en;
    int line;

    if (group < 0 || group >= EIC_NGROUPS) {
        return;
    }
    line = 6 - group;
    if (line < 0 || line > 31) {
        return;
    }
    st = reg_slot(c, EIC_INTSTAT(group), 1);
    en = reg_slot(c, EIC_INTEN(group), 1);
    /* A level source is the wire, not a latch: retiring the status bit while
     * the source is still asserting it re-asserts at once, and only reading the
     * source (which clears it inside the PMU) releases the line. A model that
     * honours the guest's clear instead turns the device's one interrupt into a
     * single event the guest can drop by accident. */
    if (st && group == eic_pmu_group) {
        if (pmu_pending(c)) st->val |= 1u << eic_pmu_bit;
        else                st->val &= ~(1u << eic_pmu_bit);
    }
    if (st && en && (st->val & en->val)) {
        vic_raise(c, 0, (unsigned)line);
    } else {
        c->raw[0] &= ~(1u << line);
    }
}

/* The PMU's interrupt output is the OR of its unmasked status bits. On this
 * board it is wired to EIC group 3 bit 3 (GPIO 123), level, active low. The
 * cable is the only source this machine has to report. */
static void pmu_irq_sync(struct classic *c)
{
    /* The status latch is set the first time the cable is reported, not at
     * reset: a pin asserted before the guest's power driver has armed it is an
     * interrupt the driver finds nothing behind, and the driver answers that by
     * disabling the pin for the rest of the boot. VPOD_USB_INSERT_AFTER moves
     * the arrival, which is how the window the driver is ready is measured. */
    static int latched;

    if (!latched && c->usb_host && c->insn >= usb_insert_after) {
        c->pmu[PMU_INT1] |= 0x04u;
        c->pmu[0x03] |= 0x10u;
        latched = 1;
    }
    eic_sync(c, eic_pmu_group);
}

static uint32_t vic_status(struct classic *c, int which)
{
    uint32_t en = c->vic[which][0x10 / 4];
    uint32_t sel = c->vic[which][0x0C / 4];

    return c->raw[which] & en & ~sel;
}

static uint32_t vic_irq(struct classic *c)
{
    /* The PMU's line is wire state, not a latch. The guest retires a source by
     * writing the VIC, and that write must not be able to silence a source that
     * is still asserting: re-derive the line from the controller here, before
     * the dispatch decides what is pending. */
    eic_sync(c, eic_pmu_group);

    /* VIC1 is an input to VIC0, line 31. */
    if (vic_status(c, 1)) {
        vic_raise(c, 0, 31);
    }
    return vic_status(c, 0);
}

/* The interpreter asks this before it runs the rest of a batch past a
 * privileged instruction. While the core sleeps at WFI the pending line is the
 * reason to stop: the batch ends there and the main loop takes the interrupt,
 * instead of executing the idle loop's nops first and delaying the wakeup. */
static int irq_ready_cb(void *ctx)
{
    (void)ctx;
    return vic_irq(&m) != 0;
}

/* Highest-priority enabled source with a vector programmed, or -1. */
static int vic_best(struct classic *c, int which)
{
    uint32_t en = c->vic[which][0x10 / 4];
    uint32_t raw = c->raw[which] & en;
    int i, best = -1;
    unsigned pri = 32;

    for (i = 0; i < 32; i++) {
        uint32_t cntl = c->vic[which][VIC_VECTCNTL / 4 + i];

        if (!(raw & (1u << i)) || !(cntl & 0x20)) {
            continue;
        }
        if ((unsigned)(cntl & 0x1f) < pri) {
            pri = cntl & 0x1f;
            best = i;
        }
    }
    return best;
}

/* The source the core is servicing now: the highest-priority enabled and
 * asserted line, or 32 when none is pending (past the last of the 32 lines).
 *
 * This is what the register at VIC+0xF00 must return on this SoC, and the
 * guest's own code is the proof: the IRQ dispatcher shifts 1 by the value
 * (`lsl r0,r0,r5` at IRAM 0x4e6c) and indexes a four-byte-per-entry table with
 * it (`add r0,r0,r5,lsl #2` at 0x4e54, `ldr r1,[r0,#8]`, `blxne r1`). It also
 * writes zero to every per-source vector address (0x38e00100 onward, at
 * 0x4ec0..0x4eec), so an address could not survive to be returned anyway. A
 * machine that answers this read with a vector address gives a shift of a
 * harmless zero and an index of a wild address.
 *
 * Priority is the low five bits of the source's VECTCNTL when that register is
 * armed (bit 5), lower value first; unarmed sources sort after armed ones, by
 * line number, which is the deterministic order when nothing sets priority. */
static int vic_current_source(struct classic *c, int which)
{
    uint32_t pend = c->raw[which] & c->vic[which][0x10 / 4];
    unsigned best_pri = 33;
    int i, best = -1;

    if (!pend) {
        return 32;
    }
    for (i = 0; i < 32; i++) {
        uint32_t cntl = c->vic[which][VIC_VECTCNTL / 4 + i];
        unsigned pri = (cntl & 0x20u) ? (cntl & 0x1fu) : 32u;

        if (!(pend & (1u << i))) {
            continue;
        }
        if (pri < best_pri) {
            best_pri = pri;
            best = i;
        }
    }
    return best;
}

static uint32_t vic_vectaddr(struct classic *c, int which)
{
    int best = vic_best(c, which);

    if (best < 0) {
        return c->vic[which][0x34 / 4];
    }
    return c->vic[which][VIC_VECTADDR / 4 + best];
}

static uint32_t vic_read(struct classic *c, int which, uint32_t off, int *handled)
{
    uint32_t *v = c->vic[which];

    *handled = 1;
    switch (off) {
    case 0x00: return vic_status(c, which);
    case 0x04: return 0;
    case 0x08: return c->raw[which];
    case 0x0C: return v[0x0C / 4];
    case 0x10: return v[0x10 / 4];
    case 0x14: return v[0x10 / 4];
    case 0x18: return v[0x18 / 4];
    case 0x1C: return v[0x18 / 4];
    case 0x20: return v[0x20 / 4];
    case 0x30:
        /* PL192: a read returns the serviced vector and has no side effect;
         * the write retires it. */
        return vic_vectaddr(c, which);
    case 0xF00:
        /* The register at VIC+0xF00: reading it returns the source being
         * serviced and latches it, so the acknowledgement below retires the
         * line that was actually serviced even if another asserts meanwhile. */
        c->vic_latch[which] = vic_current_source(c, which);
        return c->vic_latch[which] < 32 ? (uint32_t)c->vic_latch[which] : 32u;
    case 0x34: return v[0x34 / 4];
    default:
        if (off >= VIC_VECTADDR && off < VIC_VECTCNTL) {
            return v[off / 4];
        }
        if (off >= VIC_VECTCNTL && off < 0x280) {
            return v[off / 4];
        }
        *handled = 0;
        return 0;
    }
}

static void vic_write(struct classic *c, int which, uint32_t off, uint32_t val,
                      int *handled)
{
    uint32_t *v = c->vic[which];

    *handled = 1;
    switch (off) {
    case 0x0C: v[0x0C / 4] = val; break;
    case 0x10: v[0x10 / 4] |= val; break;
    case 0x14: v[0x10 / 4] &= ~val; break;
    case 0x18: v[0x18 / 4] |= val; c->raw[which] |= val; break;
    case 0x1C: v[0x18 / 4] &= ~val; c->raw[which] &= ~val; break;
    case 0x20: v[0x20 / 4] = val; break;
    case 0x30: {
        int source = vic_best(c, which);
        if (source >= 0) {
            c->raw[which] &= ~(1u << source);
        }
        break;
    }
    case 0x34: v[0x34 / 4] = val; break;
    case 0xF00:
        /* Write-to-acknowledge. The guest writes 0x01010101 here immediately
         * after the service it read above (IRAM 0x4e74/0x4e78); the value is
         * not used, and the latched source is what gets retired. */
        if (c->vic_latch[which] >= 0 && c->vic_latch[which] < 32) {
            c->raw[which] &= ~(1u << c->vic_latch[which]);
            c->vic_latch[which] = -1;
        }
        break;
    default:
        if (off >= VIC_VECTADDR && off < 0x280) {
            v[off / 4] = val;
        } else {
            *handled = 0;
        }
        break;
    }
}

/* --- timers ------------------------------------------------------------- */

static void timer_advance(struct classic *c, uint32_t insns)
{
    i2c_deliver(c);
    /* Timer E's counter is the source of microsecond delays, and a guest polls
     * it without starting anything, so it has to run whether or not any
     * channel is enabled. The core is modelled at 80 MHz here (see the ECLK
     * scaling below), so 80 instructions are one microsecond. */
    c->us_acc += insns;
    if (c->us_acc >= 80u) {
        c->us_ticks += c->us_acc / 80u;
        c->us_acc %= 80u;
    }
    /* One guest instruction is one CPU cycle. Treat the core as 80 MHz and
     * the timer ECLK as 12 MHz: 3 timer ticks per 20 instructions, kept as a
     * fraction so short batches do not lose time. */
    uint64_t scaled = c->timer_acc + (uint64_t)insns * 3u;
    uint64_t ticks = scaled / 20u;
    int i;

    c->timer_acc = scaled % 20u;
    if (!ticks) {
        goto levels;
    }
    for (i = 0; i < 8; i++) {
        uint32_t cmd = c->tim[i].cmd;
        uint32_t limit = c->tim[i].data0;
        uint64_t step;

        if (!(cmd & 1) || limit == 0) {
            continue;
        }
        step = (uint64_t)ticks / ((c->tim[i].pre & 0xff) + 1);
        if (!step) {
            continue;
        }
        c->tim[i].cnt += (uint32_t)step;
        if (c->tim[i].cnt < limit) {
            continue;
        }
        c->tim[i].cnt %= limit;
        /* The counter keeps running whether or not the interrupt is enabled;
         * INT_EN only decides whether the match is signalled. */
        if (i < 4) {
            c->tim[i].con |= 1u << 16;
        } else {
            c->tstat |= 1u << (24u - 8u * (uint32_t)(i - 4));
        }

    }
    levels:
    /* Level lines, recomputed after every advance: a cleared channel status
     * (or a disabled interrupt) drops the VIC line instead of leaving it
     * asserted for ever. */
    c->raw[0] &= ~((1u << 8) | (1u << 7));
    for (i = 0; i < 8; i++) {
        uint32_t con = c->tim[i].con;
        uint32_t stat = (i < 4) ? ((con >> 16) & 7u)
                                : ((c->tstat >> (24u - 8u * (uint32_t)(i - 4))) & 0xffu);

        if ((con & (1u << 12)) && stat) {
            vic_raise(c, 0, i < 4 ? 8 : 7);
        }
    }
}

/* WFI (mcr p15,0,Rd,c7,c0,4): the core stops until an interrupt. Real silicon
 * retires no instructions while it waits, so the timers are advanced here and
 * the instruction budget is not charged; the guest's own time still passes,
 * which is what makes thousands of ticks reachable instead of the idle loop
 * consuming the run. Bounded per call so a guest parked with every timer
 * stopped still returns to a deliverable state. */
/* VPOD_STOP_AT_PARK: end the run on the park condition the device showed - the
 * core at WFI with pc 0x22003b70 - instead of on an instruction budget, and
 * print what the run had reached there. A trace that ends at a cap cannot be
 * called "reset to the park", and this is how the difference is made visible:
 * the summary line names the pc, the instruction count, the IRQ count and what
 * each trace printed and dropped. Silent and inert unless the variable is set. */
static void park_stop_if_due(struct classic *c)
{
    static int on = -1;

    if (on < 0) on = getenv("VPOD_STOP_AT_PARK") != NULL;
    if (!on || c->stopped) return;
    if (!cur_cpu || cur_cpu->r[15] != 0x22003b70u) return;
    fprintf(stderr, "park: pc 0x%08x insns %" PRIu64 " irqs %" PRIu64
            " wfi %" PRIu64 "\n", cur_cpu->r[15], m.insn, m.irqs, c->wfi_sleeps);
    trace_summary();
    c->stopped = 1;
}

static void wfi_sleep(struct classic *c)
{
    int i, pass;

    c->wfi_sleeps++;
    park_stop_if_due(c);
    if (c->stopped) return;
    for (pass = 0; pass < 64 && !vic_irq(c); pass++) {
        uint64_t soonest = 0, step;

        for (i = 0; i < 8; i++) {
            uint32_t limit = c->tim[i].data0;
            uint64_t ticks;

            if (!(c->tim[i].cmd & 1) || limit == 0) {
                continue;
            }
            ticks = limit > c->tim[i].cnt ? limit - c->tim[i].cnt : 1;
            step = ticks * (uint64_t)((c->tim[i].pre & 0xff) + 1) * 20u / 3u;
            if (!step) {
                step = 1;
            }
            if (!soonest || step < soonest) {
                soonest = step;
            }
        }
        if (!soonest) {
            soonest = 20;       /* no channel running: one ECLK tick */
        }
        /* A sleeping core still costs time, and the guest measures its own
         * timeouts against it: advancing a whole 400 000-instruction jump per
         * WFI let a 100-unit wait_event request expire before the machine had
         * done any work, which is why the byte-step engine's wait on event 0x3D
         * returned 5 at 0x08362438 even though the bytes were on their way.
         * Bounded to one interpreter batch, which is the granularity at which
         * the timers and the I2C engine are advanced anyway. */
        if (soonest > 4096u) {
            soonest = 4096u;
        }
        c->idle_cycles += soonest;
        timer_advance(c, (uint32_t)soonest);
    }
}

static uint32_t timer_read(struct classic *c, uint32_t off, int *handled)
{
    int ch = (int)(off / TIMER_STRIDE);

    *handled = 1;
    if (off == TIMER_TSTAT) {
        return c->tstat;
    }
    if (ch > 8) {
        *handled = 0;
        return 0;
    }
    switch (off % TIMER_STRIDE) {
    case 0x00: return c->tim[ch].con;
    case 0x04: return c->tim[ch].cmd;
    case 0x08: return c->tim[ch].data0;
    case 0x0C: return c->tim[ch].data1;
    case 0x10: return c->tim[ch].pre;
    case 0x14:
        /* Timer E's counter reads the free-running microsecond clock unless
         * the guest has started the channel itself: delay loops read it
         * without touching the control register, and a counter that only moves
         * while a channel is enabled would make those loops endless. */
        if (ch == 5 && !(c->tim[ch].cmd & 1u)) {
            return (uint32_t)c->us_ticks;
        }
        return c->tim[ch].cnt;
    default: *handled = 0; return 0;
    }
}

static void timer_write(struct classic *c, uint32_t off, uint32_t val,
                        int *handled)
{
    int ch = (int)(off / TIMER_STRIDE);

    *handled = 1;
    if (off == TIMER_TSTAT) {
        c->tstat &= ~val;
        return;
    }
    if (ch > 8) {
        *handled = 0;
        return;
    }
    switch (off % TIMER_STRIDE) {
    case 0x00: {
        uint32_t stat = c->tim[ch].con & 0x000f0000u;

        c->tim[ch].con = (val & ~0x000f0000u) | stat;
        if (val & (1u << 16)) {
            c->tim[ch].con &= ~(val & (1u << 16));
        }
        break;
    }
    case 0x04:
        c->tim[ch].cmd = val;
        if (val & 2) {
            c->tim[ch].cnt = 0;
        }
        break;
    case 0x08: c->tim[ch].data0 = val; break;
    case 0x0C: c->tim[ch].data1 = val; break;
    case 0x10: c->tim[ch].pre = val; break;
    case 0x14: c->tim[ch].cnt = val; break;
    default: *handled = 0; break;
    }
}

/* --- I2C and the PMU ---------------------------------------------------- */

static void i2c_byte(struct classic *c);

static uint32_t pmu_rc[256], pmu_wc[256];

/* VPOD_PMU_TRACE names transfers to the power controller and the pc that
 * issued them: a boot that stalls on this device is otherwise only a register
 * count, with no address to put a watch on.
 *
 * Two windows, because one is not enough to see the stall that matters. The
 * controller's own init fills any small window within the first few million
 * instructions, and the transfer a boot actually waits on is the ADC poll that
 * comes later: a timestamp read starts a conversion (0x52..0x54), then spins on
 * the ready bit (0x57), and a model that never raises it is invisible in a
 * trace that stopped printing before the boot got there. So the ADC window is
 * always printed (a bounded number of lines) and the general window stays as it
 * was. */
static void pmu_trace(const char *what, uint8_t reg, uint8_t val)
{
    static int on = -1, n, adc_n;

    if (on < 0) {
        on = getenv("VPOD_PMU_TRACE") != NULL;
    }
    if (!on) {
        return;
    }
    /* 0x52 channel/control, 0x53 conversion control, 0x54 channel+start,
     * 0x55/0x56 result, 0x57 result low bits and the ready bit. */
    if (reg >= 0x52 && reg <= 0x57 && adc_n < 96) {
        if (adc_n < 96) {
            adc_n++;
        }
        fprintf(stderr, "vpod: pmu: %s 0x%02x = 0x%02x at pc 0x%08" PRIx32 "\n",
                what, reg, val, cur_cpu ? cur_cpu->r[15] : 0);
        return;
    }
    if (n < 64) {
        fprintf(stderr, "vpod: pmu: %s 0x%02x = 0x%02x at pc 0x%08" PRIx32 "\n",
                what, reg, val, cur_cpu ? cur_cpu->r[15] : 0);
        n++;
    }
}

/* The same cell curve as the live runner: it follows the Classic OS's own
 * gauge table, with the low-battery knee between 2 % and 3 %. */
static uint32_t classic_cell_mv(int pct)
{
    static const struct { int pct; int mv; } curve[] = {
        {0, 3500}, {2, 3580}, {3, 3620}, {7, 3620}, {13, 3659},
        {20, 3681}, {27, 3716}, {33, 3737}, {40, 3753}, {47, 3767},
        {53, 3782}, {60, 3798}, {67, 3815}, {73, 3862}, {80, 3905},
        {87, 3941}, {93, 3964}, {100, 4011},
    };
    if (pct <= 0) return (uint32_t)curve[0].mv;
    for (size_t i = 1; i < sizeof curve / sizeof curve[0]; i++) {
        if (pct <= curve[i].pct) {
            int p0 = curve[i - 1].pct, v0 = curve[i - 1].mv;
            int p1 = curve[i].pct, v1 = curve[i].mv;
            return (uint32_t)(v0 + (v1 - v0) * (pct - p0) / (p1 - p0));
        }
    }
    return (uint32_t)curve[sizeof curve / sizeof curve[0] - 1].mv;
}

static uint32_t classic_adc_sample(const struct classic *c, unsigned ch)
{
    if (ch == 7u) return 1023u;          /* open accessory line */
    if (ch == 2u) return 0u;             /* no charger ID voltage */
    uint32_t mv = classic_cell_mv(c->batt_pct);
    uint32_t adc = mv > 2250u ? ((mv - 2250u) * 1023u + 1999u) / 2000u : 0u;
    return adc > 1023u ? 1023u : adc;
}

static int classic_external(const struct classic *c)
{
    return c->usb_host && c->insn >= usb_insert_after;
}

static void pmu_write(struct classic *c, uint8_t reg, uint8_t val)
{
    pmu_wc[reg]++;
    pmu_trace("write", reg, val);
    c->pmu[reg] = val;
    /* A mask write is how a driver arms the pin: re-evaluate it here. */
    pmu_irq_sync(c);
    if (reg == PMU_ADCC1 && (val & 1)) {
        uint32_t adc = classic_adc_sample(c, (unsigned)((val >> 4) & 7u));
        c->pmu[PMU_ADCS1] = (uint8_t)((adc >> 2) & 0xffu);
        c->pmu[PMU_ADCS2] = 0;
        c->pmu[PMU_ADCS3] = (uint8_t)(0x80u | (adc & 3u));
    }
}

/* What a PMU register reads as. The chip's interrupt status registers clear
 * when read (that is what drops its interrupt line), the hold switch reads
 * open, and the on/off-controller status reads healthy: Apple's power manager
 * polls 0x12 and software-resets the machine when BATOK/SYSOK are clear, so a
 * plain register file boot-loops. Values from the PCF5063x register map. */
static uint8_t pmu_read(struct classic *c, uint8_t reg)
{
    pmu_rc[reg]++;
    uint8_t v = c->pmu[reg];
    int external = classic_external(c);

    switch (reg) {
    case PMU_INT1:
        /* USBINS, latched at power-on while a host is on the port. Reading it
         * clears it, as the chip's status registers do, and that clear is what
         * drops the chip's interrupt output. */
        v = c->pmu[reg];
        c->pmu[reg] = 0;
        break;
    case 0x03:
        /* EXT2ON2R: the cable's rising edge, the interrupt a power driver
         * unmasks for the USB input. Latched and cleared the same way. */
        v = c->pmu[reg];
        c->pmu[reg] = 0;
        break;
    case 0x04: case 0x05: case 0x06: case PMU_INT6: case 0x86:
        c->pmu[reg] = 0;
        break;
    case PMU_GPIOSTAT:
        v = 0x02;                    /* GPIO2: hold switch open */
        break;
    case PMU_OOCSTAT:
        /* ONKEY|SYSOK|BATOK|TMPOK, plus EXTON2 = USB Vbus (high when present).
         * That one bit is this machine's whole cable report: pmu_read_inputs_ooc()
         * turns it into usb_insert_int(), and without it the USB stack is never
         * started (the guest only powers the controller down again). */
        v = 0xe1 | ((c->usb_host && c->insn >= usb_insert_after) ? 0x04 : 0x00);
        break;
    case PMU_MBCS1:
        /* Bit 0 is USB present and bit 1 is USB ok. Bit 2 is what the power
         * task's first predicate tests (0x082dbe0c: and #4, lsr #2), so it is
         * the bit the guest reads as "the cable is on this port" and it has to
         * follow Vbus or the task can never report a cable. Bit 2's name on
         * the chip is not established; the consumer is what is measured. */
        v = external ? 0x07 : 0x00;
        break;
    case PMU_MBCS2:
        /* Charger state machine: BAT_FULL (0x2a) when full, USB_FAST (0x23)
         * while charging, HALT (0x2b) when external power rests, PLAY (0x00)
         * on battery. The guest derives Charging and Charged from this and
         * the charger-status pin. */
        if (!external) v = 0x00;
        else if (c->batt_state == 'f') v = 0x2au;
        else if (c->batt_state == 'c') v = 0x23u;
        else v = 0x2bu;
        break;
    case PMU_MBCS3:
        /* VRES|VBATSTAT with VLIM at full, ILIM while charging, neither on
         * battery or external resting. */
        if (!external) v = 0xc0u;
        else if (c->batt_state == 'f') v = 0xe0u;
        else if (c->batt_state == 'c') v = 0xd0u;
        else v = 0xc0u;
        break;
    }
    /* Which registers the guest polls is the measurement: a power task that
     * never asks for the charger state cannot report a cable, and one that asks
     * tells us which register carries it. */
    pmu_trace("read", reg, v);
    pmu_irq_sync(c);
    return v;
}

/* A byte on the wire takes time, and that is not cosmetic: both drivers write
 * IICDS, start the byte with IICCON bit 4, and only then retire the previous
 * interrupt by writing IICSTAT2. A byte that finished the instant it started
 * has that fresh interrupt wiped by the driver's own acknowledge and the
 * transfer stops for ever. So the event lands at the next timer tick, after
 * the batch that started it. */
static void i2c_arm(struct classic *c)
{
    c->i2c_armed = 1;
}

static int i2c_arm_n;   /* VPOD_I2C_ARM_TRACE lines printed, capped */

/* The line is IICCON[13:8] AND IICSTAT2[13:8], re-evaluated on every write to
 * either -- START and STOP are interrupt sources too, and a driver that waits
 * for the STOP interrupt never wakes if only byte events raise it. */
/* -1 keeps the controller on its own line; VPOD_I2C_LINE moves it (probe). */
static int i2c_line_probe = -1;

static void i2c_update_irq(struct classic *c)
{
    if (c->iiccon & c->iicstat2 & 0x3f00u) {
        if (i2c_line_probe < 0) {
            vic_raise(c, 0, 21);
        } else {
            /* VPOD_I2C_LINE moves the controller's interrupt to another VIC0
             * line. It is a probe, not a model: if the guest's I2C handler is
             * installed on a line other than the one this machine raises, every
             * byte event reaches a handler that has nothing to do with the
             * driver, and the driver waits for ever on a mailbox only its own
             * handler posts. */
            vic_raise(c, 0, (unsigned)i2c_line_probe);
        }
    }
}

static void i2c_deliver(struct classic *c)
{

    if (!c->i2c_armed) {
        return;
    }
    c->i2c_armed = 0;
    /* The driver retires a byte by clearing IICCON bit 4. That answer is taken
     * before this tick marks the new byte, because it is what decides whether
     * master receive may clock the next one. */
    c->i2c_byte_done = 1;
    c->iicstat2 |= 0x100;            /* byte transferred */
    if (c->i2c_addr_ev) {
        c->iicstat2 |= 0x1000;       /* START went out */
        c->i2c_addr_ev = 0;
        /* This tick carried the address byte; the receive data byte is clocked
         * by the driver's next IICCON write, not armed here. Arming here makes
         * that write land while a byte is already in flight, so it is refused,
         * no data byte is ever shifted in, and a driver that polls IICDS for a
         * register value reads the address byte back instead. */
    }
    /* VPOD_I2C_TRACE also names each delivered byte with the two registers that
     * decide whether it interrupts: an engine whose transfer clocks bytes and
     * never wakes is one where the enable and the status no longer meet. */
    if (getenv("VPOD_I2C_TRACE") != NULL) {
        static int dn, on = -1;
        static uint64_t after;

        if (on < 0) {
            const char *a = getenv("VPOD_I2C_TRACE_AFTER");
            after = a ? strtoull(a, NULL, 0) : 0;
            on = 1;
        }
        if (m.insn >= after && dn < 4000) {
            dn++;
            fprintf(stderr, "vpod: i2c deliver dev 0x%02x reg 0x%02x"
                    " iiccon 0x%04" PRIx32 " iicstat2 0x%04" PRIx32
                    " irq %u\n",
                    c->i2c_dev, c->i2c_reg, c->iiccon, c->iicstat2,
                    (unsigned)((c->iiccon & c->iicstat2 & 0x3f00u) != 0));
        }
    }
    i2c_update_irq(c);
}

static void i2c_start(struct classic *c, int read)
{
    c->i2c_read_mode = read;
    c->i2c_addr_pending = 1;
    c->i2c_busy = 1;
    c->i2c_byte_done = 0;
    c->i2c_wrote_data = 0;
    c->iicstat &= ~1u;                  /* ACK */
    c->iicstat2 &= ~0x2000u;            /* the previous STOP is retired by START */
    i2c_byte(c);                        /* the address is clocked on START */
    c->i2c_addr_ev = 1;
    /* A transmit that was preceded by a held byte is the one that names a
     * register: the held byte is its index, and every read of this transfer is
     * served from it until the guest names another. */
    if (!read && c->i2c_hold_valid) {
        c->i2c_reg = c->i2c_hold_byte;
        c->i2c_reg_saved = c->i2c_hold_byte;
        c->i2c_reg_pending = 0;
        c->i2c_hold_valid = 0;
    }
    i2c_arm(c);
    /* Measured 2026-12-11: leaving the transmit slot unarmed so the driver's
     * own IICCON bit 4 clocks the register index makes every byte read as an
     * address and the transfers restart, so the arm stays and the dropped
     * index is the known defect (docs/RETAIL-CABLE-PATH.md). */
}

/* End of transfer. The register pointer is restored for a write-only
 * transfer: the driver named register N, wrote data from N up, and the next
 * transfer is expected to start at N again (the read of the byte it polled for
 * follows a write index, not the data). Without this the read after a write
 * lands one or more registers past the one asked for, which reads as valid
 * data from the wrong place and desynchronises the driver's state machine
 * rather than failing visibly. */
static void i2c_stop(struct classic *c)
{
    int was_busy = c->i2c_busy;

    if (!c->i2c_read_mode && c->i2c_busy) {
        if (c->i2c_wrote_data) c->i2c_reg = c->i2c_reg_saved;
        else                   c->i2c_reg_saved = c->i2c_reg;
    }
    c->i2c_busy = 0;
    c->i2c_armed = 0;
    c->i2c_byte_done = 0;
    c->iicstat &= ~0x20u;
    if (was_busy) c->iicstat2 |= 0x2000;   /* STOP went out */
    i2c_update_irq(c);
}

static int i2c_state_n;
static int eic_trace_n;

/* One byte clocked by the guest: IICDS is the byte. VPOD_I2C_TRACE prints the
 * first 48 of them with the phase the model thinks it is in, which is how a
 * pointer that has slipped is told from a driver that sends something else. */
static void i2c_trace_byte(struct classic *c, uint8_t data, const char *phase)
{
    static int on = -1, n, adc_n;
    /* 0, not the maximum: VPOD_I2C_TRACE alone has to trace from the start.
     * Left at the maximum it printed nothing unless the second variable was
     * also set, which reads as "the driver never clocked a byte". */
    static uint64_t after, seen;

    if (on < 0) {
        on = getenv("VPOD_I2C_TRACE") != NULL;
        after = getenv("VPOD_I2C_TRACE_AFTER")
                    ? strtoull(getenv("VPOD_I2C_TRACE_AFTER"), NULL, 0) : 0;
    }
    if (!on) {
        return;
    }
    /* VPOD_I2C_TRACE_AFTER keeps the trace to the window after a given
     * instruction count, which is how the transfers a parked kernel keeps
     * issuing are seen at all: the boot's own ones fill a fixed prefix. */
    if (m.insn < after) {
        return;
    }
    if (++seen > 4000) {
        return;
    }
    /* The ADC block (0x50..0x5f) is traced outside the small general window:
     * it is clocked long after the boot's init transfers, so a captured prefix
     * of the bus never contains the one sequence a stalled timestamp is waiting
     * on, and the phases of that sequence (index byte, data, repeated start,
     * read) are what tell a model bug from a driver that asks for something
     * else. */
    if (c->i2c_reg >= 0x50 && adc_n < 96) {
        adc_n++;
        fprintf(stderr, "vpod: i2c adc: %s 0x%02x (dev 0x%02x reg 0x%02x)\n",
                phase, data, c->i2c_dev, c->i2c_reg);
        return;
    }
    if (n < 48) {
        fprintf(stderr, "vpod: i2c: %s 0x%02x (dev 0x%02x reg 0x%02x)\n",
                phase, data, c->i2c_dev, c->i2c_reg);
        n++;
    }
}

static void i2c_byte(struct classic *c)
{
    uint8_t data = (uint8_t)c->iicds;

    c->i2c_ds_fresh = 0;            /* taken: the next byte needs a new IICDS */
    /* The framing question: which register the model used, and what the phase
     * flags were when the byte arrived. VPOD_I2C_STATE prints one line per
     * byte with both, because the delivery trace alone cannot say whether a
     * driver's register index was read as an index or as data. */
    int rm0 = c->i2c_read_mode, ap0 = c->i2c_addr_pending;
    int reg0 = c->i2c_reg;
    uint8_t dev0 = c->i2c_dev;
    uint32_t pc0 = cur_cpu ? cur_cpu->r[15] : 0;

    c->i2c_steps++;
    /* A read byte is decided before it is traced: IICDS holds the register
     * value the device shifts out, so tracing first printed the address byte
     * still sitting in IICDS and every logged read value was the one before
     * the reply. The guest has already been handed the reply by the time it
     * polls IICCON, so this is what it observes. */
    if (c->i2c_read_mode && !c->i2c_addr_pending) {
        /* VPOD_I2C_READS names every read byte the engine serves, with the
         * device and register the model actually used: a driver that selects a
         * register and then reads it is verified here, not by the delivery
         * trace, which also prints the register-pointer writes. */
        if (getenv("VPOD_I2C_READS") != NULL) {
            fprintf(stderr, "vpod: i2c serve dev 0x%02x reg 0x%02x mode %d\n",
                    c->i2c_dev, c->i2c_reg, c->i2c_read_mode);
        }
        if (c->i2c_dev == 0x73) {
            c->iicds = pmu_read(c, c->i2c_reg);
            pmu_trace("read ", c->i2c_reg, (uint8_t)c->iicds);
            c->i2c_reg++;
        } else {
            c->iicds = 0;
        }
        data = (uint8_t)c->iicds;
    }
    i2c_trace_byte(c, data, c->i2c_addr_pending ? "addr" :
                   (c->i2c_read_mode ? "read" : "data"));

    if (getenv("VPOD_I2C_STATE") && i2c_state_n < 80) {
        i2c_state_n++;
        fprintf(stderr, "vpod: i2cb pc %08" PRIx32 " data %02x rdiv %d ap %d"
                " dev %02x reg %02x\n", pc0, data, rm0, ap0, dev0, reg0);
    }

    if (c->i2c_addr_pending) {
        c->i2c_dev = (uint8_t)(data >> 1);
        c->i2c_addr_pending = 0;
        c->i2c_reg_pending = !c->i2c_read_mode;
        return;
    }
    if (!c->i2c_read_mode) {
        if (c->i2c_reg_pending) {
            /* First byte after a write address: the register index. It is kept
             * so a following repeated-START read can address it again. */
            c->i2c_reg_pending = 0;
            c->i2c_reg = data;
            c->i2c_reg_saved = data;
            c->i2c_wrote_data = 0;
            return;
        }
        c->i2c_wrote_data = 1;
        if (c->i2c_dev == 0x73) {
            pmu_write(c, c->i2c_reg, data);
            c->i2c_reg++;
        }
        /* the codec accepts writes; nothing in it is modelled yet */
        return;
    }
}

static uint32_t i2c_read(struct classic *c, uint32_t off)
{
    /* VPOD_I2C_REG_TRACE also names every read of the block with the pc that
     * made it: the write trace alone cannot tell a driver that asks for each
     * byte apart from one that starts a transfer and then only polls. */
    if (getenv("VPOD_I2C_REG_TRACE") != NULL) {
        fprintf(stderr, "vpod: i2c rd 0x%08" PRIx32 " pc 0x%08" PRIx32 "\n",
                off, cur_cpu ? cur_cpu->r[15] : 0);
    }
    switch (off) {
    case IICCON:
        /* bit 4 reads as "the byte clocked out/in", which is what every
         * driver polls after setting it to go. */
        return c->iiccon | (c->i2c_byte_done ? 0x10u : 0u);
    case IICSTAT: return c->iicstat;
    case IICADD: return c->iicadd;
    case IICDS:
        /* Plain data register: the byte is taken by reading it, and the next one
         * is clocked when the driver retires this one with IICCON bit 4. Doing
         * the clock here as well as on the retire shifted two bytes for one
         * retire, which is visible in the byte trace as a register pointer
         * running on past the end of a burst with repeated STARTs behind it. */
        return c->iicds;
    case IICUNK10: return 0;
    case IICUNK14: return c->iicunk14;
    case IICUNK18: return c->iicunk18;
    case IICSTAT2: return c->iicstat2;
    default: return 0;
    }
}

static void i2c_write(struct classic *c, uint32_t off, uint32_t val)
{
    /* VPOD_I2C_REG_TRACE prints every register the driver touches with the pc
     * that touched it. The byte-level trace says what went over the bus; this
     * one says what the driver asked the controller for, which is what tells
     * a driver that never arms a byte from a model that drops the arming. */
    if (getenv("VPOD_I2C_REG_TRACE") != NULL) {
        static int n;
        static const char *nm[] = { "IICCON", "IICSTAT", "IICADD", "IICDS",
                                    "IICUNK10", "IICUNK14", "IICUNK18",
                                    "IICUNK1C", "IICSTAT2" };

        if (n < 4000) {
            n++;
            fprintf(stderr, "vpod: i2c reg %-8s <- 0x%04" PRIx32
                    " pc 0x%08" PRIx32 " @%" PRIu64 "\n",
                    off / 4 < sizeof nm / sizeof *nm ? nm[off / 4] : "?",
                    val, cur_cpu ? cur_cpu->r[15] : 0u, m.insn);
        }
    }
    switch (off) {
    case IICCON:
        c->iiccon = val & ~0x10u;
        /* Bit 4 is the byte event for both directions: a driver clears it to
         * retire the byte it just took, and that retirement is what lets the
         * controller clock the next one in master receive. In write mode the
         * same write starts the next byte, so it is also where the byte is
         * stepped; handlers that rewrite IICCON inside a transfer (clock
         * changes, cleanup) must not step a byte they did not start, and a
         * write while one is already armed is refused rather than queued. */
        /* Two ways to start a byte. A driver retired by the byte event clears
         * bit 4; the power driver starts each byte with bit 7 (the start bit)
         * after loading IICDS, and never touches bit 4 during a transfer. Both
         * are a start, and both are refused when IICDS has not changed since
         * the last byte, so a rewritten clock does not step the engine. */
        if (val & (0x10u | 0x80u)) {
            c->i2c_byte_done = 0;
            /* The byte is clocked here, in both directions: in transmit the
             * driver has just stored IICDS, in receive the controller shifts
             * the next register value in. Arming instead of clocking and
             * letting the tick do it delivers a receive byte before the driver
             * retires the previous one, so its retire always finds a byte in
             * flight, is refused, and the transfer stalls one byte in - which is
             * exactly the park this machine was in. */
            /* The address byte is clocked by START (IICSTAT), and the power
             * driver sets the start bit before it loads IICDS, so a step here
             * while an address is still pending would take the previous
             * transfer's last byte as the device address - which loses both
             * the device and the register that follows it. */
            /* VPOD_I2C_ARM_TRACE names every start write with the state that
             * decides it, so a byte that is loaded and never clocked is told
             * from one that is never loaded. */
            if (getenv("VPOD_I2C_ARM_TRACE") && i2c_arm_n < 60) {
                i2c_arm_n++;
                fprintf(stderr, "vpod: arm pc %08" PRIx32 " val %04" PRIx32
                        " ds %02" PRIx32 " reg %02x busy %d armed %d fresh %d ap %d\n",
                        cur_cpu ? cur_cpu->r[15] : 0u, val, c->iicds, c->i2c_reg,
                        c->i2c_busy, c->i2c_armed, c->i2c_ds_fresh,
                        c->i2c_addr_pending);
            }
            if (c->i2c_busy && !c->i2c_addr_pending &&
                (!c->i2c_armed || c->i2c_ds_fresh)) {
                if (c->i2c_read_mode && c->i2c_ds_fresh) {
                    c->i2c_hold_valid = 1;
                    c->i2c_hold_byte = (uint8_t)c->iicds;
                    c->i2c_ds_fresh = 0;
                    i2c_arm(c);
                } else {
                    i2c_byte(c);
                    i2c_arm(c);
                }
            } else if (c->i2c_busy) {
                c->i2c_refused++;
            }
        }
        i2c_update_irq(c);
        break;
    case IICSTAT: {
        uint32_t mode = val & 0xf0u;

        c->iicstat = (c->iicstat & 0x0fu) | (val & 0xf0u);
        if (!(val & 0x10)) {
            if (c->i2c_busy) {
                i2c_stop(c);
            }
            i2c_update_irq(c);
            break;
        }
        switch (mode) {
        case 0xf0: i2c_start(c, 0); break;
        case 0xb0: i2c_start(c, 1); break;
        case 0xd0:
        case 0x90: i2c_stop(c); break;
        default: break;
        }
        break;
    }
    case IICADD: c->iicadd = val; break;
    case IICDS: c->iicds = val; c->i2c_ds_fresh = 1; break;
    case IICSTAT2:
        /* Write one to clear, as the controller does: a driver that polls a
         * status bit must be able to retire it, and the line is the AND of
         * this register and the enable mask, so the clear must re-evaluate
         * it -- a driver that retires the byte interrupt before writing
         * IICCON sends that interrupt again otherwise. */
        c->iicstat2 &= ~val;
        /* Publishing "byte transferred" raises the controller's line by itself.
         * The byte engine's tail sets that bit to hand the byte it just took to
         * the next step and then immediately acknowledges 0x3F00 -- which
         * includes the bit it just set -- so the interrupt has to be latched
         * when it is published, not derived from the status register
         * afterwards. Without this the final byte of a burst is only ever taken
         * by the polling call site, which passes 0 and therefore cannot signal
         * the event the waiting thread needs, and the engine stays at state 22.
         */
        /* The engine publishes a byte with bit 8 alone (0x0832358) and
         * acknowledges with all of 0x3F00 at once (0x083621C4), which also
         * contains bit 8; only the first is a publication. Raising once here
         * is what the run measures as 460 line-21 takes, and the guest's own
         * handler at 0x08362600 consumes each byte with r0=1. Latching this
         * and re-asserting it at the VIC acknowledge was measured inert (461
         * takes against 460, no state change), so it is not here. */
        if ((val & 0x3f00u) == 0x100u) {
            vic_raise(c, 0, 21);
        }
        i2c_update_irq(c);
        break;
    case IICUNK14: c->iicunk14 = val; break;
    case IICUNK18: c->iicunk18 = val; break;
    default: break;
    }
}

/* --- ATA ---------------------------------------------------------------- */

/* VPOD_ATA_TRACE names the control-path register values and every command, so
 * a probe that stops before any command can be read back as the sequence it
 * was. One owner: the cached switch is also used by the register handlers. */
static int ata_tr(void)
{
    static int on = -1;

    if (on < 0) {
        on = getenv("VPOD_ATA_TRACE") != NULL;
    }
    return on;
}

/* The controller's line is asserted while an unmasked source is latched:
 * completion sets bit 0 of IRQSTAT, the guest clears it through the same
 * register, and IRQMASK decides whether either is visible on VIC0 29. */
static void ata_update_irq(struct classic *c)
{
    if (c->ata_reg[ATA_IRQSTAT / 4] & c->ata_reg[ATA_IRQMASK / 4]) {
        c->ata_irq = 1;
        vic_raise(c, 0, 29);
    } else {
        c->ata_irq = 0;
        c->raw[0] &= ~(1u << 29);
    }
}

static void ata_irq_set(struct classic *c)
{
    c->ata_reg[ATA_IRQSTAT / 4] |= 1u;   /* command-complete latch */
    ata_update_irq(c);
}

static void ata_status(struct classic *c, uint32_t *st)
{
    *st = 0x40;                          /* DRDY */
    if (c->ata_drq) {
        *st |= 0x08;                     /* DRQ */
    }
}

/* Load the 512-byte sector a task-file LBA names. The drive the guest drives
 * through the ATA task file counts in 512-byte sectors (IDENTIFY words 60/61
 * report the count in that unit), so the byte offset is lba * 512; the image's
 * own 4096-byte layout is the disk layer's business, not this port's. */
static void ata_load_sector(struct classic *c)
{
    off_t off = (off_t)c->ata_lba * ATA_SECTOR;

    c->ata_len = ATA_SECTOR;
    memset(c->ata_sec, 0, sizeof(c->ata_sec));
    if (c->disk >= 0 && off >= 0 &&
        (uint64_t)off + ATA_SECTOR <= c->disk_size) {
        if (pread(c->disk, c->ata_sec, ATA_SECTOR, off) != ATA_SECTOR) {
            memset(c->ata_sec, 0, sizeof(c->ata_sec));
        }
    }
    c->ata_pos = 0;
}

static void ata_identify(struct classic *c)
{
    uint16_t *w = (uint16_t *)c->ata_sec;
    uint32_t sectors = (uint32_t)(c->disk_size / ATA_SECTOR);
    const char *model = "vPod Classic Disk";
    int i;

    c->ata_len = 512;               /* IDENTIFY is one 512-byte block */
    memset(c->ata_sec, 0, sizeof(c->ata_sec));
    for (i = 0; i < 20 && model[i]; i += 2) {
        w[27 + i / 2] = (uint16_t)model[i] |
                        (uint16_t)((model[i + 1] ? model[i + 1] : ' ') << 8);
    }
    /* General configuration: bit 6 means a fixed (non-removable) ATA device.
     * A zero word says "no device" to a driver that checks it first. */
    w[0] = 0x0040;
    w[49] = 1 << 9;                      /* LBA supported */
    w[60] = (uint16_t)sectors;
    w[61] = (uint16_t)(sectors >> 16);
    /* ATA presents 512-byte logical sectors, so neither the >256-word field
     * (word 106) nor the words-per-sector field (word 117) may claim a larger
     * unit: the guest sizes its buffers and its mount arithmetic from these,
     * and a 4096-byte claim here makes every read land at lba * 4096. */
    /* ATA presents 512-byte logical sectors -- the unit the volume's own BPB
     * declares and the guest's default -- so neither the >256-word field (word
     * 106) nor the words-per-sector field (word 117) may claim a larger one. */
    w[106] = 0;
    w[117] = 256;                       /* 16-bit words in a 512-byte sector */
    /* shortcut: 28-bit LBA only; add LBA48 (word 83 bit 14) together with
     * the high task-file registers, when an image above 128 GiB matters. */
    c->ata_pos = 0;
    /* IDENTIFY DEVICE is 256 words (512 bytes) whatever the drive's logical
     * sector size is: the block ends when the 256th word is taken, and a driver
     * that reads exactly that block must see DRQ drop. Serving a full 4 KiB
     * sector here leaves DRQ set after the standard 512-byte read. */
    c->ata_left = 512;
    c->ata_nsec = 1;                    /* one block, so DRQ drops when it ends */
    c->ata_drq = 1;
    c->ata_read = 1;
}

/* Record the sector a read command starts on, re-read from the disk image
 * rather than copied from the transfer buffer: the exit report then compares
 * guest memory against the image file itself. */
static void ata_witness(struct classic *c, uint32_t cmd)
{
    off_t off = (off_t)c->ata_lba * ATA_SECTOR;
    unsigned n = c->disk_witness_n;

    if (n >= DISK_WITNESS_MAX) {
        return;
    }
    c->disk_witness[n].lba = c->ata_lba;
    c->disk_witness[n].nsec = c->ata_nsec;
    c->disk_witness[n].cmd = cmd;
    memset(c->disk_witness[n].bytes, 0, sizeof(c->disk_witness[n].bytes));
    if (c->disk >= 0 && off >= 0 && (uint64_t)off + 512 <= c->disk_size &&
        pread(c->disk, c->disk_witness[n].bytes, 512, off) != 512) {
        return;                 /* a failed read is not evidence of anything */
    }
    c->disk_witness_n = n + 1;
    /* Arm the live check for this transfer: every sector is then compared
     * against guest memory as its last word leaves the port. */
    c->ata_wit = 1;
}

static void ata_verify_live_at(struct classic *c, uint32_t lba);

/* Settle the sector a finished transfer left in hand. It is called when the
 * next command starts and when the run ends, by which time the guest has
 * stored the final word of that sector. */
static void ata_flush_pending(struct classic *c)
{
    if (c->ata_pend) {
        c->ata_pend = 0;
        ata_verify_live_at(c, c->ata_pend_lba);
        c->ata_wit = 0;
    }
    c->ata_lz = 0;
}

/* A data-port cycle: settle the sector whose last word the previous cycle
 * returned, then load the one that follows it. The comparison has to wait for
 * this cycle because the guest stores the word after the cycle that hands it
 * over: checking inside that cycle compares the sector before its final word
 * has landed, which finds nothing (or, worse, an older copy of the same sector
 * that an earlier read left in the buffer, and calls it a match). A driver that
 * takes no further word ends its transfer, and ata_flush_pending() settles the
 * sector for it. */
static void ata_prepare_word(struct classic *c)
{
    if (c->ata_pend) {
        c->ata_pend = 0;
        ata_verify_live_at(c, c->ata_pend_lba);
    }
    if (c->ata_lz) {
        c->ata_lz = 0;
        ata_load_sector(c);
    }
}

static void ata_command(struct classic *c, uint32_t cmd)
{
    ata_flush_pending(c);
    /* A new read command arriving while the previous transfer still has words
     * in hand says the driver stopped short of the block it asked for: the
     * count it wanted and the count it took are then both on record. */
    if (c->ata_drq && c->ata_read && ata_tr()) {
        fprintf(stderr, "ata: abandoned lba %u count %u pos %u of %u words %u\n",
                c->ata_lba, c->ata_nsec, c->ata_pos, c->ata_len, c->ata_words);
    }
    c->ata_cmds++;
    c->ata_cmd_hist[cmd & 0xffu]++;
    c->ata_last_cmd = cmd & 0xffu;
    c->ata_wit = 0;                 /* re-armed by a read command below */

    c->ata_lba = (c->ata_reg[ATA_PIO_LLR / 4] & 0xff) |
                 ((c->ata_reg[ATA_PIO_LMR / 4] & 0xff) << 8) |
                 ((c->ata_reg[ATA_PIO_LHR / 4] & 0xff) << 16) |
                 ((c->ata_reg[ATA_PIO_DVR / 4] & 0x0f) << 24);
    c->ata_nsec = c->ata_reg[ATA_PIO_SCR / 4] & 0xff;
    if (c->ata_nsec == 0) {
        c->ata_nsec = 256;
    }
    if (ata_tr()) {
        /* The pc that issued the command is what identifies the caller: the
         * firmware reads several volumes and the lba alone does not say which
         * one it meant. */
        fprintf(stderr, "ata: command %02" PRIx32 " lba %u count %u pc 0x%08" PRIx32
                " lr 0x%08" PRIx32 " insn %" PRIu64 "\n",
                cmd, c->ata_lba, c->ata_nsec, cur_cpu ? cur_cpu->r[15] : 0u,
                cur_cpu ? cur_cpu->r[14] : 0u, c->insn);
    } else if (cmd != 0xec && cmd != 0x20 && cmd != 0x30 && c->trace) {
        fprintf(stderr, "vpod: ata command 0x%02" PRIx32 " lba %u\n", cmd,
                c->ata_lba);
    }
    switch (cmd) {
    case 0xEC:
        ata_identify(c);
        break;
    case 0x20:
    case 0x24:
        c->ata_read = 1;
        c->ata_drq = 1;
        c->ata_left = c->ata_nsec * 512;
        ata_load_sector(c);
        ata_witness(c, cmd);
        break;
    case 0xC4:
    case 0xC5:
        /* READ MULTIPLE: the sector-count register holds a number of blocks of
         * the size SET MULTIPLE MODE last selected, so the transfer spans
         * blocks * multiple sectors. A driver that never set a multiple (or
         * set one) gets exactly that many sectors from the disk. */
        c->ata_read = 1;
        c->ata_drq = 1;
        c->ata_nsec *= (c->ata_multiple ? c->ata_multiple : 1u);
        c->ata_left = c->ata_nsec * 512;
        ata_load_sector(c);
        ata_witness(c, cmd);
        break;
    case 0xC6:
        /* SET MULTIPLE MODE: the argument is in the sector-count register. */
        c->ata_multiple = c->ata_nsec;
        c->ata_drq = 0;
        break;
    case 0x30:
    case 0x34:
        c->ata_read = 0;
        c->ata_outpos = 0;
        c->ata_drq = 1;
        break;
    case 0xE7:
    case 0xEA:
    case 0xE0:
    case 0xE1:
    case 0xEF:
    case 0x91:
        c->ata_drq = 0;
        break;
    default:
        c->ata_drq = 0;
        if (c->trace) {
            fprintf(stderr, "vpod: ata command 0x%02" PRIx32 " not modelled\n", cmd);
        }
        break;
    }
    ata_irq_set(c);
}

/* Check a read sector against guest memory at the instant its last word has
 * been handed over. The driver stores each word as it takes it, so the sector
 * is complete in its buffer then, and that buffer has not been reused yet: a
 * match here is evidence about this transfer, not about whatever the address
 * happened to hold when the guest stopped. */
static void ata_verify_live_at(struct classic *c, uint32_t lba)
{
    const uint8_t *want = c->ata_sec;
    int i, at = -1;

    if (!c->ata_wit) {
        return;
    }
    for (i = 0; i + 512 <= (int)DRAM_SIZE && at < 0; i += 2) {
        if (memcmp(c->dram + i, want, 512) == 0) {
            at = i;
        }
    }
    if (at >= 0) {
        c->disk_live_ok++;
    } else {
        c->disk_live_bad++;
    }
    if (c->disk_live_shown < 12) {
        c->disk_live_shown++;
        printf("vpod-classic: disk read lba %" PRIu32 " cmd 0x%02" PRIx32
               " image bytes %02x %02x %02x %02x .. %02x%02x -> ",
               lba, c->ata_last_cmd, want[0], want[1], want[2], want[3],
               want[510], want[511]);
        if (at >= 0) {
            printf("guest dram 0x%08" PRIx32 " match\n",
                   DRAM_BASE + (uint32_t)at);
        } else {
            printf("not in guest dram\n");
        }
    }
}

/* The next data word, advancing the sector window. The data register is 16
 * bits wide, so every access takes one word (a 32-bit access takes two). */
static uint16_t ata_next_word(struct classic *c)
{
    uint16_t w = (uint16_t)(c->ata_sec[c->ata_pos] |
                            ((uint16_t)c->ata_sec[c->ata_pos + 1] << 8));

    c->ata_words++;
    c->ata_pos += 2;
    if (c->ata_pos >= c->ata_len) {
        /* This cycle's word is the sector's last, and it has not been returned
         * yet, so nothing can be compared now: the sector is left pending and
         * settled by the next data-port cycle (or by the transfer's end). The
         * slot is always empty here, because ata_prepare_word() settles a
         * pending sector before it loads the one that follows it. */
        c->ata_pend = 1;
        c->ata_pend_lba = c->ata_lba;
        if (--c->ata_nsec == 0) {
            c->ata_drq = 0;
        } else {
            /* DRQ stays asserted across the sectors of one command, because
             * that is what the command promises: the drive has the requested
             * data and is not busy. A block driver that checks the status
             * before each sector then sees DRQ for the whole transfer. An
             * invented pause every four sectors read as "neither DRQ nor
             * BSY", which one mount treats as a dead transfer (89) and no
             * real task file ever reports. */
            c->ata_lba++;
            c->ata_lz = 1;
        }
        /* The drive interrupts at every sector boundary of a PIO read, not once
         * per command. The OS block driver writes the next step to 0x38700014
         * and then waits for that interrupt before it takes the next sector's
         * words (0x83638b4 -> 0x804bab0). With one latch raised at command
         * issue, the second wait had nothing to wake it: its 64-sector read of
         * the volume's first 32 KB ended after one sector and the boot parked
         * with 63 sectors still pending. */
        ata_irq_set(c);
    }
    return w;
}

/* Latch a register read's answer and return it, so the guest can take it
 * either from the read itself or from PIO_RDATA after waiting on PIO_READY
 * bit 0. Calling this for the read is what makes the wait terminate. */
static uint32_t ata_cbr_answer(struct classic *c, uint32_t v)
{
    c->ata_cbr = v;
    c->ata_cbr_valid = 1;
    return v;
}

static uint32_t ata_read_reg(struct classic *c, uint32_t off, int size)
{
    uint32_t st, v;

    /* The read side of the trace: a driver that stops part way through a data
     * transfer can be told from one that never asked for the next word only by
     * seeing which register it stopped asking for. */
    if (ata_tr()) {
        uint32_t rv;

        switch (off) {
        case ATA_PIO_RDATA: rv = 0xdead0000u; break;
        default: rv = 0; break;
        }
        fprintf(stderr, "ata: rd +0x%02" PRIx32 " (%d) pc 0x%08" PRIx32 " lr 0x%08" PRIx32 "\n",
                off, size, cur_cpu ? cur_cpu->r[15] : 0u,
                cur_cpu ? cur_cpu->r[14] : 0u);
        (void)rv;
    }

    switch (off) {
    case ATA_CONTROL:
        /* Bit 1 is the clock-down status: it reads set as soon as the block is
         * disabled, which is the condition a power-down loop spins on. */
        v = (c->ata_reg[0] & 1u) ? (c->ata_reg[0] & ~2u)
                                : (c->ata_reg[0] | 2u);
        if (ata_tr()) {
            fprintf(stderr, "ata: rd +0x00 = 0x%08" PRIx32 "\n", v);
        }
        return v;
    case ATA_IRQSTAT: return c->ata_reg[ATA_IRQSTAT / 4];
    case ATA_IRQMASK: return c->ata_reg[ATA_IRQMASK / 4];
    case ATA_STATUS:
        /* +0x1c carries the same word the PIO registers report, and it is a
         * task-file cycle like any other: the block driver's register reader
         * (0x80b07e4) reads the byte here, then takes the answer from +0x7c.
         * Answering the direct read only left +0x7c empty, so every mount read
         * decoded 0 instead of the status and returned 89. */
        ata_status(c, &st);
        return ata_cbr_answer(c, st);
    case ATA_PIO_FED:
        return ata_cbr_answer(c, 0);
    case ATA_PIO_CSD:
    case ATA_PIO_DAD:
        ata_status(c, &st);
        if (ata_tr()) {
            fprintf(stderr, "ata: rd status = 0x%02" PRIx32 " (drq %d)\n", st,
                    c->ata_drq);
        }
        return ata_cbr_answer(c, st);
    case ATA_PIO_DTR:
        /* +0x54 is the task file's data register, and it is the PIO data port:
         * during a read transfer one cycle here returns the next 16-bit word of
         * the sector. The register is 16 bits wide with 31:16 reserved, so a
         * 32-bit cycle still takes exactly one word: the resident driver reads
         * one 32-bit word per IDENTIFY slot and stores the low halfword, which
         * only lands the block's words in order if a cycle takes one word.
         * Serving two per cycle shifts every stored word by one and the driver
         * sizes the whole drive from the result. The guest takes the word from
         * the read itself or from +0x7c (see the answer port below), so both
         * paths see the same word. */
        /* A burst pause clears DRQ without ending the transfer: a data-port
         * cycle resumes it, so the driver's next read after the burst boundary
         * continues the same command instead of reading a dead register. */
        if (c->ata_read && !c->ata_drq && c->ata_nsec > 0) {
            c->ata_drq = 1;
        }
        if (c->ata_read && c->ata_drq) {
            ata_prepare_word(c);
            return ata_cbr_answer(c, ata_next_word(c));
        }
        return ata_cbr_answer(c, c->ata_reg[off / 4]);
    case ATA_PIO_SCR:
    case ATA_PIO_LLR:
    case ATA_PIO_LMR:
    case ATA_PIO_LHR:
    case ATA_PIO_DVR:
        return ata_cbr_answer(c, c->ata_reg[off / 4]);
    case ATA_PIO_READY:
        /* Bit 1: a cycle may always start, because the model completes inside
         * the access that begins it. Bit 0: an answer is waiting at +0x7c,
         * either the register answer the last cycle published or the word a
         * transfer still has to give. */
        v = ATA_READY_CYCLE |
            (((c->ata_read && c->ata_drq) || c->ata_cbr_valid)
                 ? ATA_READY_RDATA : 0u);
        if (ata_tr()) {
            fprintf(stderr, "ata: rd ready = 0x%02" PRIx32 " (cbr %d drq %d)\n",
                    v, c->ata_cbr_valid, c->ata_drq);
        }
        return v;
    case ATA_PIO_RDATA: {
        /* +0x7c is the answer port: every task-file cycle publishes its result
         * here, whether the cycle read a register (CSD/DAD/DVR) or a data
         * word (+0x54). Both resident drivers wait on PIO_READY bit 0 and take
         * the value from here; a driver that takes it from the cycle read
         * itself sees the same word. Reading consumes the answer, so a second
         * read does not report a stale value as a fresh event.
         *
         * A driver that polls READY and then takes the word from this port never
         * touches +0x54 at all, so a live transfer has to serve its next word
         * here as well: publishing words only on a +0x54 cycle left such a
         * driver spinning on READY.rdata with the answer port returning zero,
         * which is a completion it can never observe. */
        if (!c->ata_cbr_valid) {
            return 0;
        }
        c->ata_cbr_valid = 0;
        return c->ata_cbr;
    }
    default:
        return c->ata_reg[off / 4];
    }
}

/* Append one data write to the sector buffer, never running past its end: a
 * torn 32-bit access at position 4094 stores the two bytes that fit. Returns
 * the number of bytes stored, which is what a test at the boundary asserts. */
static int ata_push(struct classic *c, uint32_t val, int size)
{
    int n = (size >= 4) ? 4 : 2;
    int i;

    if (c->ata_outpos + n > ATA_SECTOR) {
        n = (int)ATA_SECTOR - (int)c->ata_outpos;
    }
    for (i = 0; i < n; i++) {
        c->ata_out[c->ata_outpos++] = (uint8_t)(val >> (8 * i));
    }
    return n;
}

static void ata_write_reg(struct classic *c, uint32_t off, uint32_t val, int size)
{

    if (ata_tr()) {
        fprintf(stderr, "ata: wr +0x%02" PRIx32 " = 0x%08" PRIx32 "\n", off,
                val);
    }
    switch (off) {
    case ATA_CONTROL:
        c->ata_reg[0] = val & 3u;
        if (!(val & 1u)) {
            c->ata_drq = 0;             /* disabled: no data window */
        }
        break;
    case ATA_SWRST:
        c->ata_reg[ATA_SWRST / 4] = val;
        if (val & 1u) {
            c->ata_drq = 0;
            c->ata_read = 0;
            c->ata_cbr_valid = 0;      /* a reset discards a pending answer */
            c->ata_reg[ATA_IRQSTAT / 4] = 0;
            c->raw[0] &= ~(1u << 29);
        }
        break;
    case ATA_IRQSTAT:
        c->ata_reg[ATA_IRQSTAT / 4] &= ~val;
        ata_update_irq(c);
        break;
    case ATA_IRQMASK:
        c->ata_reg[off / 4] = val;
        break;
    case ATA_COMMAND:
        c->ata_reg[off / 4] = val;
        c->ata_cbr_valid = 0;          /* a new cycle supersedes the old answer */
        if (val & ATA_CMD_START) {
            /* DMA is not modelled yet: record it so the trace names it. */
            c->ata_reg[off / 4] &= ~ATA_CMD_START;
            if (c->trace) {
                fprintf(stderr, "vpod: ata dma start xfr=%u dst=0x%08" PRIx32
                        "\n", c->ata_reg[ATA_XFR_NUM / 4],
                        c->ata_reg[ATA_TBUF_START / 4]);
            }
        }
        if (val & ATA_CMD_STOP) {
            c->ata_reg[off / 4] &= ~ATA_CMD_STOP;
        }
        break;
    case ATA_PIO_DTR: {
        if (c->ata_read || !c->ata_drq) {
            break;
        }
        ata_push(c, val, size);
        if (c->ata_outpos >= ATA_SECTOR) {
            off_t o = (off_t)c->ata_lba * ATA_SECTOR;

            if (c->disk >= 0 && (uint64_t)o + ATA_SECTOR <= c->disk_size) {
                if (ata_tr()) {
                    /* What a guest writes is the only way to tell a mounted
                     * volume's metadata update from a fresh format. */
                    fprintf(stderr, "ata: write lba %u bytes %02x %02x %02x %02x"
                            " %02x %02x %02x %02x %s\n", c->ata_lba,
                            c->ata_out[0], c->ata_out[1], c->ata_out[2],
                            c->ata_out[3], c->ata_out[4], c->ata_out[5],
                            c->ata_out[6], c->ata_out[7],
                            memcmp(c->ata_out, "\xeb", 1) == 0 ? "(boot-jump)" : "");
                }
                if (pwrite(c->disk, c->ata_out, ATA_SECTOR, o) != ATA_SECTOR) {
                    fprintf(stderr, "vpod: disk write failed: %s\n",
                            strerror(errno));
                }
            }
            c->ata_outpos = 0;
            if (--c->ata_nsec == 0) {
                c->ata_drq = 0;
            } else {
                c->ata_lba++;
            }
            /* Same contract on a write: one interrupt per sector, so a driver
             * that waits for it before writing the next sector's words is woken
             * instead of stalling with the command still in flight. */
            ata_irq_set(c);
        }
        break;
    }
    case ATA_PIO_CSD:
        c->ata_reg[off / 4] = val;
        ata_command(c, val & 0xff);
        break;
    case ATA_PIO_LLR:
    case ATA_PIO_LMR:
    case ATA_PIO_LHR:
    case ATA_PIO_DVR:
    case ATA_PIO_SCR:
    case ATA_PIO_FED:
    case ATA_PIO_DAD:
        c->ata_reg[off / 4] = val;
        break;
    default:
        c->ata_reg[off / 4] = val;
        break;
    }
}

/* --- PL080 DMA ---------------------------------------------------------- */

static void dma_run(struct classic *c, int which, int ch)
{
    uint32_t base = 0x100u + (uint32_t)ch * 0x20u;
    uint32_t src = c->dmac[which][(base + 0x00) / 4];
    uint32_t dst = c->dmac[which][(base + 0x04) / 4];
    uint32_t ctl = c->dmac[which][(base + 0x0C) / 4];
    uint32_t len = (ctl & 0xfff) + 1;
    uint32_t i;
    int src_inc = !!(ctl & (1u << 26));
    int dst_inc = !!(ctl & (1u << 27));

    for (i = 0; i < len; i++) {
        uint32_t v = 0;

        if (ram_read(c, src, 1, &v) != 0) {
            v = 0;
        }
        if (ram_write(c, dst, 1, v & 0xff) != 0) {
            break;
        }
        if (src_inc) {
            src++;
        }
        if (dst_inc) {
            dst++;
        }
    }
    c->dmac[which][(base + 0x10) / 4] &= ~1u;
    c->dmac[which][0x04 / 4] |= 1u << ch;   /* INTTCSTATUS */
    c->dmac[which][0x00 / 4] |= 1u << ch;   /* IRQSTATUS */
    vic_raise(c, 0, which == 0 ? 16 : 17);
}

/* --- the panel behind the LCD command port ------------------------------ */

/* The panel is an ILI934x-family part on an MPU/8080-style port: a command
 * byte goes to LCD_BASE+0x04 and its parameters and pixel stream to
 * +0x40..+0x5C. The window comes from 0x2A (column start/end) and 0x2B (page
 * start/end), 0x2C starts a memory write that fills it, and 0x29/0x28 turn the
 * display on and off. That is the panel's command set: the image has not yet
 * written a command byte, so this is the part's contract and not an observed
 * stream, and the self test drives the same entry points so the image path is
 * checked without a guest. A frame is complete when the last cell of its window has been
 * written; it is counted, announced, and with VPOD_FRAMES set also written as
 * a PPM, which is what a host can look at.
 *
 * What this deliberately does not do: it does not invent commands the driver
 * does not use. An unknown command swallows its parameters, which is the safe
 * reading of a part whose parameter count is unknown, rather than mistaking
 * them for pixels. */
#define PANEL_W 320
#define PANEL_H 240

static void panel_reset(struct classic *c)
{
    memset(c->panel.fb, 0, sizeof c->panel.fb);
    c->panel.x0 = 0;
    c->panel.y0 = 0;
    c->panel.x1 = PANEL_W - 1;
    c->panel.y1 = PANEL_H - 1;
    c->panel.cx = 0;
    c->panel.cy = 0;
    c->panel.phase = 0;
    c->panel.npar = 0;
    c->panel.want = 0;
    c->panel.display_on = 0;
    c->panel.frames = 0;
    c->panel.lit = 0;
}

/* Write the panel's image as a binary PPM, the simplest format a host can read
 * and convert without a library. 320x240 RGB565 expands at 8/6/5 bits. */
static void panel_ppm(struct classic *c)
{
    static uint8_t rgb[PANEL_W * PANEL_H * 3];
    char path[256];
    FILE *f;
    int i;

    snprintf(path, sizeof path, "%s/frame-%04u.ppm", c->panel.outdir,
             c->panel.frames);
    for (i = 0; i < PANEL_W * PANEL_H; i++) {
        uint16_t p = c->panel.fb[i];

        rgb[i * 3 + 0] = (uint8_t)(((p >> 11) & 0x1fu) * 255 / 31);
        rgb[i * 3 + 1] = (uint8_t)(((p >> 5) & 0x3fu) * 255 / 63);
        rgb[i * 3 + 2] = (uint8_t)((p & 0x1fu) * 255 / 31);
    }
    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "panel: %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", PANEL_W, PANEL_H);
    fwrite(rgb, 1, sizeof rgb, f);
    fclose(f);
}

/* Count the frame the last pixel of a window completed, and announce it. */
static void panel_frame(struct classic *c)
{
    c->panel.frames++;
    if (c->panel.frames == 1 || c->panel.frames % 60 == 0) {
        printf("panel: frame %u %dx%d window %d,%d..%d,%d lit %u%s\n",
               c->panel.frames, PANEL_W, PANEL_H, c->panel.x0, c->panel.y0,
               c->panel.x1, c->panel.y1, c->panel.lit,
               c->panel.outdir[0] ? " written" : "");
    }
    if (c->panel.outdir[0]) {
        panel_ppm(c);
    }
}

/* The four window bytes, big-endian pairs, as 0x2A/0x2B carry them. */
static void panel_params(struct classic *c)
{
    uint16_t a = (uint16_t)((c->panel.par[0] << 8) | c->panel.par[1]);
    uint16_t b = (uint16_t)((c->panel.par[2] << 8) | c->panel.par[3]);
    uint16_t t;

    if (a > b) {
        t = a;
        a = b;
        b = t;
    }
    if (c->panel.cmd == 0x2au) {
        c->panel.x0 = a < PANEL_W ? a : PANEL_W - 1;
        c->panel.x1 = b < PANEL_W ? b : PANEL_W - 1;
    } else {
        c->panel.y0 = a < PANEL_H ? a : PANEL_H - 1;
        c->panel.y1 = b < PANEL_H ? b : PANEL_H - 1;
    }
    c->panel.phase = 0;
}

static uint64_t panel_cmds, panel_pixels;

static void panel_cmd(struct classic *c, uint8_t cmd)
{
    panel_cmds++;
    c->panel.cmd = cmd;
    c->panel.npar = 0;

    switch (cmd) {
    case 0x2au:                 /* column address set */
    case 0x2bu:                 /* page address set */
        c->panel.phase = 1;
        c->panel.want = 4;
        break;
    case 0x2cu:                 /* memory write */
        c->panel.phase = 2;
        c->panel.cx = c->panel.x0;
        c->panel.cy = c->panel.y0;
        break;
    case 0x28u:                 /* display off */
        c->panel.display_on = 0;
        c->panel.phase = 0;
        break;
    case 0x29u:                 /* display on */
        c->panel.display_on = 1;
        c->panel.phase = 0;
        break;
    default:
        c->panel.phase = 1;     /* swallow parameters we cannot count */
        c->panel.want = 0;
        break;
    }
}

static void panel_data(struct classic *c, uint32_t val)
{
    panel_pixels++;
    if (c->panel.phase == 1) {
        if (c->panel.npar < c->panel.want) {
            c->panel.par[c->panel.npar++] = (uint8_t)(val & 0xffu);
            if (c->panel.npar == c->panel.want) {
                panel_params(c);
            }
        }
        return;
    }
    if (c->panel.phase != 2) {
        return;
    }

    /* One pixel per access once 0x2C has been sent, and a wider store carries
     * it in its low half. The image has not selected a frame mode, so 16-bit
     * pixels are this model's choice and not a measured one. */
    if (c->panel.cx < PANEL_W && c->panel.cy < PANEL_H) {
        uint16_t *cell = &c->panel.fb[c->panel.cy * PANEL_W + c->panel.cx];
        uint16_t px = (uint16_t)(val & 0xffffu);

        if (!*cell && px) {
            c->panel.lit++;
        } else if (*cell && !px) {
            c->panel.lit--;
        }
        *cell = px;
    }
    if (c->panel.cx >= c->panel.x1) {
        c->panel.cx = c->panel.x0;
        if (c->panel.cy >= c->panel.y1) {
            panel_frame(c);
            c->panel.cy = c->panel.y0;
        } else {
            c->panel.cy++;
        }
    } else {
        c->panel.cx++;
    }
}

/* --- device dispatch ---------------------------------------------------- */

static void svc_hit(uint32_t a, int size, int write);

/* Record a data access this machine cannot serve, so the core raises the fault
 * the guest's own handler expects.
 *
 * The guest is what decides whether a missing responder is a fault: with SCTLR
 * bit 0 clear (translation off) the address is physical, a part that is not
 * there does not exist on the bus and the load simply returns junk, which is
 * how the silicon behaves and why this returns without a fault in that state.
 * With translation on, the address is virtual and it is the guest's own table
 * that maps it; the model holds no table, so an address it cannot serve is a
 * page the guest never mapped, and the status is a translation fault.
 *
 * DFAR gets the exact address the instruction named, not the aligned word.
 * DFSR 0b00101 is the ARM926 section translation fault, with bit 11 set for a
 * write. The fault is delivered at the next interpreter boundary (see the main
 * loop), because the access has already returned by the time this runs; the
 * handler is still entered with LR = faulting instruction + 8, which is what
 * the abort vector's SUBS PC, LR, #8 relies on. */
static void data_abort(struct classic *c, uint32_t addr, int write)
{
    /* VPOD_ABORT=1 is the fidelity switch. The fault this raises is the one the
     * core would raise: DFAR is the address the instruction named and DFSR is
     * a section translation fault, bit 11 set for a write. It is not the
     * default because the device map still has holes a guest walks through:
     * with it on, the Rockbox 6G image dies at instruction 2,480,325 on a read
     * of 0x7000c100 (pc 0x080783ec, r3 = 0x7000c000), an address this SoC map
     * has no window for, and that same guest completes its boot, claims the
     * USB core and reads the disk when the access reads zero. Raising the
     * abort there would turn a hole in the model into a guest crash. With the
     * switch on, a guest panic names its fault (2026-12-10: DFAR 0xea00002a at
     * pc 0x0817b444, which is the PC on the 2026-12-08 panic photograph). */
    if (!getenv("VPOD_ABORT")) {
        return;
    }
    if (!(c->cp15.sctlr & 1u)) {
        return;
    }
    if (!c->abort.pending) {
        c->abort.pending = 1;
        c->abort.far = addr;
        c->abort.fsr = 0x5u | (write ? 0x800u : 0u);
        c->abort.pc = cur_cpu ? cur_cpu->r[15] : 0;
    }
}

static int dev_read(uint32_t a, int size, uint32_t *out)
{
    uint32_t off, v = 0;
    int handled = 0;
    struct reg *r;

    svc_hit(a, size, 0);
    if (a >= VIC0_BASE && a < VIC0_BASE + 0x1000) {
        v = vic_read(&m, 0, a - VIC0_BASE, &handled);
    } else if (a >= VIC1_BASE && a < VIC1_BASE + 0x1000) {
        v = vic_read(&m, 1, a - VIC1_BASE, &handled);
        /* Case 0xF00 sets a latch; the edge block's clear below relies on it. */
    } else if (a >= EDGEIC_BASE && a < EDGEIC_BASE + EDGEIC_SIZE) {
        /* Interrupt-pending block: the pending bits are cleared by writing
         * 1s to +0x08 / +0x0C, so a read-back is only the last value written. */
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= MIU_BASE && a < MIU_BASE + MIU_SIZE) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= WHEEL_BASE && a < WHEEL_BASE + WHEEL_SIZE) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        if (v && getenv("VPOD_WHEEL_TRACE") && wheel_trace_n < 60) {
            wheel_trace_n++;
            fprintf(stderr, "wheel rd +0x%02" PRIx32 " = 0x%08" PRIx32
                    " pc 0x%08" PRIx32 "\n", a - WHEEL_BASE, v,
                    cur_cpu ? cur_cpu->r[15] : 0);
        }
        handled = 1;
    } else if (a >= SM1_BASE && a < SM1_BASE + SM1_SIZE) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= UART0_BASE && a < UART0_BASE + UART0_SIZE) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= EIC_BASE && a < EIC_BASE + EIC_SIZE) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        if (getenv("VPOD_EIC_TRACE") && eic_trace_n < 80) {
            eic_trace_n++;
            fprintf(stderr, "vpod: eic rd +0x%02" PRIx32 " = %08" PRIx32
                    " pc %08" PRIx32 "\n", a - EIC_BASE, v,
                    cur_cpu ? cur_cpu->r[15] : 0);
        }
        handled = 1;
    } else if (a >= TIMER_BASE && a < TIMER_BASE + TIMER_MEM_SIZE) {
        v = timer_read(&m, a - TIMER_BASE, &handled);
    } else if (a >= I2C0_BASE && a < I2C0_BASE + 0x1000) {
        v = i2c_read(&m, a - I2C0_BASE);
        handled = 1;
    } else if (a >= ATA_BASE && a < ATA_BASE + 0x100) {
        v = ata_read_reg(&m, a - ATA_BASE, size);
        handled = 1;
    } else if (a >= DMAC0_BASE && a < DMAC0_BASE + DMAC_SIZE) {
        off = a - DMAC0_BASE;
        v = m.dmac[0][off / 4];
        handled = 1;
    } else if (a >= DMAC1_BASE && a < DMAC1_BASE + DMAC_SIZE) {
        off = a - DMAC1_BASE;
        v = m.dmac[1][off / 4];
        handled = 1;
    } else if (a >= DWC2_BASE && a < DWC2_BASE + DWC2_SIZE) {
        /* The USB 2.0 OTG core is the guest's own controller: its stack reads
         * and writes these registers directly, and the core answers with what
         * it holds. Nothing here decides what the guest sends. */
        m.usb_hits++;
        dwc2_mem_read(a - DWC2_BASE, &v);
        dwc2_irq_sync(&m);
        if (getenv("VPOD_OTG_TRACE")) {
            fprintf(stderr, "otg rd +0x%03" PRIx32 " = 0x%08" PRIx32
                    " pc 0x%08" PRIx32 "\n", a - DWC2_BASE, v,
                    cur_cpu ? cur_cpu->r[15] : 0);
        }
        handled = 1;
    } else if (a >= RNG_BASE && a < RNG_BASE + 0x1000) {
        /* A read returns the next value of the generator's state, the same
         * contract the other machine model in this tree implements: the guest
         * seeds with a write and takes numbers with reads. */
        classic_rng_state = classic_rng_state * 1664525u + 1013904223u;
        v = classic_rng_state;
        handled = 1;
    } else if (a >= LCD_BASE && a < LCD_BASE + 0x1000) {
        /* The panel's status port (+0x1C) reports idle (bit 1), data valid
         * (bit 0) and a clear write FIFO (bit 4) as 0x0106, the reset value.
         * Answering 0xffff made bit 4 read as permanently set, which no part
         * does; that is corrected here. What is *not* observed is this guest
         * polling the port: over 4.0 billion instructions its only panel
         * accesses are four writes. +0x8C is the frame-transfer status and its
         * low two bits read zero, as the part's reset state. */
        off = a - LCD_BASE;
        if (off == 0x8cu) {
            v = 0;
        } else if (off == 0x1cu) {
            v = 0x0106u;
        } else {
            v = reg_slot(&m, a, 1) ? reg_slot(&m, a, 1)->val : 0;
        }
        handled = 1;
    } else if (a >= LCD_WIN_BASE && a < LCD_WIN_BASE + LCD_WIN_SIZE) {
        v = 0;
        handled = 1;
    } else if (a >= CLK_BASE && a < CLK_BASE + 0x1000) {
        off = a - CLK_BASE;
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= GPIO_BASE && a < GPIO_BASE + 0x1000) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        if (a - GPIO_BASE == GPIO_MEDIA_ADDR && m.disk >= 0) {
            v |= 1u << GPIO_MEDIA_BIT;
        }
        if (a - GPIO_BASE == GPIO_USB_INS_ADDR) {
            if (m.usb_host) v |= 1u << GPIO_USB_INS_BIT;
        }
        if (a - GPIO_BASE == GPIO_CHG_ADDR) {
            /* C4 is the charger's open-drain status, low only while the
             * modeled cell is charging; USB presence is GPIO 12.3. */
            if (classic_external(&m) && m.batt_state == 'c')
                v &= ~(1u << GPIO_CHG_BIT);
            else
                v |= 1u << GPIO_CHG_BIT;
        }
        handled = 1;
    } else if (a >= RTC_BASE && a < RTC_BASE + 0x1000) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    } else if (a >= DISP_BASE && a < DISP_BASE + DISP_SIZE) {
        v = m.disp_reg[(a - DISP_BASE) / 4u];
        handled = 1;
    } else if (a >= I2S0_BASE && a < I2S0_BASE + I2S0_SIZE) {
        v = m.i2s_reg[(a - I2S0_BASE) / 4u];
        /* IISCON bit 1 is TX FIFO ready. The boot's first sample path at
         * 0x22008948 polls it (`ldr r0,[r4]; tst r0,#2`) with r4 the I2S
         * base; a plain register file answers 0 and the guest spins. */
        if (a == I2S0_BASE) v |= 0x2u;
        handled = 1;
    } else if (a >= WDT_BASE && a < WDT_BASE + WDT_SIZE) {
        v = m.wdt_reg[(a - WDT_BASE) / 4u];
        handled = 1;
    } else if (a >= UPHY_BASE && a < UPHY_BASE + UPHY_SIZE) {
        v = m.uphy_reg[(a - UPHY_BASE) / 4u];
        handled = 1;
    }

    if (!handled) {
        log_unknown(&m, a, 0, 0);
        data_abort(&m, a, 0);
        *out = 0;
        return 0;
    }
    if (size < 4) {
        v >>= (a & 3u) * 8u;
        v &= (size == 1) ? 0xffu : 0xffffu;
    }
    *out = v;
    return 0;
}

static int dev_write(uint32_t a, int size, uint32_t val)
{
    uint32_t off;
    int handled = 0;
    struct reg *r;

    if (size < 4) {
        uint32_t cur = 0;
        uint32_t shift = (a & 3u) * 8u;
        uint32_t mask = (size == 1) ? 0xffu : 0xffffu;

        /* The merge read is the machine's own, not the guest's: keep it out of
         * the service map so a byte store is not also counted as a read. */
        m.svc_quiet = 1;
        dev_read(a & ~3u, 4, &cur);
        m.svc_quiet = 0;
        val = (cur & ~(mask << shift)) | ((val & mask) << shift);
        a &= ~3u;
    }
    svc_hit(a, size, 1);

    if (a >= VIC0_BASE && a < VIC0_BASE + 0x1000) {
        vic_write(&m, 0, a - VIC0_BASE, val, &handled);
    } else if (a >= VIC1_BASE && a < VIC1_BASE + 0x1000) {
        vic_write(&m, 1, a - VIC1_BASE, val, &handled);
    } else if (a >= EDGEIC_BASE && a < EDGEIC_BASE + EDGEIC_SIZE) {
        /* Write-1-to-clear of source bits: +0x08 retires VIC0 sources, +0x0C
         * VIC1. The guest does this once per serviced interrupt, with the bit
         * the source number selects (IRAM 0x4e70 / 0x4e78), so it is the
         * second half of the acknowledgement the controller expects. */
        off = a - EDGEIC_BASE;
        if ((off == 0x08u || off == 0x0Cu) && val) {
            int which = off == 0x0Cu;
            int i;

            for (i = 0; i < 32; i++) {
                if (val & (1u << i)) {
                    m.raw[which] &= ~(1u << i);
                }
            }
            if (m.vic_latch[which] >= 0 && (val & (1u << m.vic_latch[which]))) {
                m.vic_latch[which] = -1;
            }
        }
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if (a >= MIU_BASE && a < MIU_BASE + MIU_SIZE) {
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if (a >= EIC_INTSTAT(0) && a < EIC_INTSTAT(0) + 4u * EIC_NGROUPS) {
        /* Write-1-to-clear: these are the pin latches the guest retires after
         * it has serviced the source. A plain store would leave the bit set for
         * ever and the line asserted under it, which reads as an interrupt the
         * guest can never answer. */
        int g = (int)((a - EIC_INTSTAT(0)) / 4u);
        struct reg *st = reg_slot(&m, a, 1);

        /* Status and enable writes are rare and they are the whole question
         * when a guest stops answering a source, so they are traced without the
         * read trace's prefix limit. */
        if (getenv("VPOD_EIC_TRACE")) {
            fprintf(stderr, "vpod: eic wr stat g%d = %08" PRIx32 " pc %08" PRIx32 "\n",
                    g, val, cur_cpu ? cur_cpu->r[15] : 0);
        }
        if (st) {
            st->val &= ~val;
        }
        eic_sync(&m, g);
        handled = 1;
    } else if (a >= EIC_INTEN(0) && a < EIC_INTEN(0) + 4u * EIC_NGROUPS) {
        int g = (int)((a - EIC_INTEN(0)) / 4u);
        struct reg *en = reg_slot(&m, a, 1);

        if (getenv("VPOD_EIC_TRACE")) {
            fprintf(stderr, "vpod: eic wr en g%d = %08" PRIx32 " pc %08" PRIx32 "\n",
                    g, val, cur_cpu ? cur_cpu->r[15] : 0);
        }
        if (en) {
            en->val = val;
        }
        eic_sync(&m, g);
        handled = 1;
    } else if (a >= EIC_BASE && a < EIC_BASE + EIC_SIZE &&
               getenv("VPOD_EIC_TRACE") && eic_trace_n < 80) {
        eic_trace_n++;
        fprintf(stderr, "vpod: eic wr +0x%02" PRIx32 " = %08" PRIx32 " pc %08" PRIx32 "\n",
                a - EIC_BASE, val, cur_cpu ? cur_cpu->r[15] : 0);
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if ((a >= UART0_BASE && a < UART0_BASE + UART0_SIZE) ||
               (a >= EIC_BASE && a < EIC_BASE + EIC_SIZE) ||
               (a >= SM1_BASE && a < SM1_BASE + SM1_SIZE)) {
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if (a >= WHEEL_BASE && a < WHEEL_BASE + WHEEL_SIZE) {
        /* The scan handshake the driver waits on. It writes bit 0 of +0x14 to
         * start a scan (0x08364338/0x08364368) and then polls bit 0 of +0x14
         * for the controller to clear it (0x08364350) and bit 0 of +0x0C for a
         * result (0x0836435c) before reading the position from +0x18. A
         * controller that accepts the start and never reports back is not a
         * machine the image can drive: it spins there for ever. So a started
         * scan completes at once with no movement, which is what a wheel with
         * nothing on it reports, and +0x0C bit 0 is the ready that goes with
         * it. The event path's command (+0x04 bit 0, 0x08364520) completes the
         * same way, with bit 3 of +0x0C, which is the bit that path tests at
         * 0x08364534. Position (+0x18) stays 0: no touch has happened, and an
         * injected event later is what would set it. */
        struct reg *busy, *stat;

        off = a - WHEEL_BASE;
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        if (off == 0x14u && (val & 1u)) {
            busy = reg_slot(&m, WHEEL_BASE + 0x14u, 1);
            stat = reg_slot(&m, WHEEL_BASE + 0x0Cu, 1);
            if (busy) {
                busy->val = val & ~1u;
            }
            if (stat) {
                stat->val |= 1u;
            }
            /* The scan the guest just started has finished (a wheel with
             * nothing on it reads the same position again), and a completed
             * scan is what the controller asserts its line for. The guest
             * chose to enable line 23 for this device; the driver also polls
             * the result, which is why the line can be serviced and the poll
             * path both be live. */
            vic_raise(&m, 0, WHEEL_IRQ);
        } else if (off == 0x04u && (val & 1u)) {
            stat = reg_slot(&m, WHEEL_BASE + 0x0Cu, 1);
            if (stat) {
                stat->val |= 8u;
            }
            /* The command just clocked out (the driver wrote the packet to
             * +0x1C and set +0x04 bit 0 to send it), so the controller has a
             * packet to hand back and asserts its line. That is the device's
             * own condition, reached from a transfer the guest started, not a
             * cadence imposed on it: no command, no interrupt. */
            vic_raise(&m, 0, WHEEL_IRQ);
        }
        handled = 1;
    } else if (a >= TIMER_BASE && a < TIMER_BASE + TIMER_MEM_SIZE) {
        timer_write(&m, a - TIMER_BASE, val, &handled);
    } else if (a >= I2C0_BASE && a < I2C0_BASE + 0x1000) {
        i2c_write(&m, a - I2C0_BASE, val);
        handled = 1;
    } else if (a >= ATA_BASE && a < ATA_BASE + 0x100) {
        ata_write_reg(&m, a - ATA_BASE, val, size);
        handled = 1;
    } else if (a >= DMAC0_BASE && a < DMAC0_BASE + DMAC_SIZE) {
        off = a - DMAC0_BASE;
        m.dmac[0][off / 4] = val;
        if (off >= 0x100 && (off & 0x1f) == 0x10 && (val & 1)) {
            dma_run(&m, 0, (int)((off - 0x100) / 0x20));
        }
        if (off == 0x08) {
            m.dmac[0][0x04 / 4] &= ~val;
            m.dmac[0][0x00 / 4] &= ~val;
            if (!m.dmac[0][0x04 / 4]) {
                m.raw[0] &= ~(1u << 16);
            }
        }
        handled = 1;
    } else if (a >= DMAC1_BASE && a < DMAC1_BASE + DMAC_SIZE) {
        off = a - DMAC1_BASE;
        m.dmac[1][off / 4] = val;
        if (off >= 0x100 && (off & 0x1f) == 0x10 && (val & 1)) {
            dma_run(&m, 1, (int)((off - 0x100) / 0x20));
        }
        if (off == 0x08) {
            m.dmac[1][0x04 / 4] &= ~val;
            m.dmac[1][0x00 / 4] &= ~val;
            if (!m.dmac[1][0x04 / 4]) {
                m.raw[0] &= ~(1u << 17);
            }
        }
        handled = 1;
    } else if (a >= DWC2_BASE && a < DWC2_BASE + DWC2_SIZE) {
        /* The device's side of the OTG core. The guest's stack owns it: this
         * only carries its register and FIFO traffic, and yields the moment the
         * guest enables an endpoint (dwc2_guest_claimed). */
        m.usb_hits++;
        if (getenv("VPOD_OTG_TRACE")) {
            fprintf(stderr, "otg wr +0x%03" PRIx32 " <= 0x%08" PRIx32
                    " (%d bytes) pc 0x%08" PRIx32 "\n", a - DWC2_BASE, val,
                    size, cur_cpu ? cur_cpu->r[15] : 0);
        }
        dwc2_mem_write(a - DWC2_BASE, val, size);
        dwc2_irq_sync(&m);
        if (getenv("VPOD_SETUP_DUMP") && a - DWC2_BASE == 0xb08) {
            /* What the guest finds in the buffer it armed: the setup bytes the
             * core's DMA put there, read back out of guest memory. */
            uint32_t buf = dwc2_last_setup_dma();
            uint32_t i, v2;

            fprintf(stderr, "setup dma 0x%08" PRIx32 ":", buf);
            for (i = 0; i < 8; i++) {
                v2 = 0;
                bus_read(&m, buf + i, 1, &v2);
                fprintf(stderr, " %02" PRIx32, v2);
            }
            fprintf(stderr, "\n");
        }
        handled = 1;
    } else if (a >= RNG_BASE && a < RNG_BASE + 0x1000) {
        /* A write seeds the generator by mixing into its state. */
        if (val) {
            classic_rng_state ^= val;
        }
        handled = 1;
    } else if (a >= LCD_BASE && a < LCD_BASE + 0x1000) {
        /* VPOD_LCD_TRACE names the first register writes to the panel's block.
         * Which offset carries a command is what says whether the model is
         * listening on the port this build actually uses. */
        static int lcd_tr = -1, lcd_n;

        if (lcd_tr < 0) {
            lcd_tr = getenv("VPOD_LCD_TRACE") != NULL;
        }
        if (lcd_tr && lcd_n < 32) {
            fprintf(stderr, "vpod: lcd: write +0x%02" PRIx32 " = 0x%08" PRIx32
                    " at pc 0x%08" PRIx32 " insn %" PRIu64 "\n", a - LCD_BASE, val,
                    cur_cpu ? cur_cpu->r[15] : 0, m.insn);
            lcd_n++;
        }
        off = a - LCD_BASE;
        if (off == 0x04u) {
            panel_cmd(&m, (uint8_t)(val & 0xffu));
        } else if (off >= 0x40u && off <= 0x5cu) {
            panel_data(&m, val);
        }
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if (a >= LCD_WIN_BASE && a < LCD_WIN_BASE + LCD_WIN_SIZE) {
        /* VPOD_DISP_TRACE names the first writes to the display engine: the
         * panel's command port is one path to the screen, this register block
         * is the other, and a boot that uses only this one paints nothing in a
         * model that captures only the first. */
        static int disp_tr = -1, disp_n;

        if (disp_tr < 0) {
            disp_tr = getenv("VPOD_DISP_TRACE") != NULL;
        }
        if (disp_tr && disp_n < 24) {
            fprintf(stderr, "vpod: disp: write 0x%08" PRIx32 " = 0x%08" PRIx32
                    " at pc 0x%08" PRIx32 "\n", a, val,
                    cur_cpu ? cur_cpu->r[15] : 0);
            disp_n++;
        }
        handled = 1;
    } else if ((a >= CLK_BASE && a < CLK_BASE + 0x1000) ||
               (a >= GPIO_BASE && a < GPIO_BASE + 0x1000) ||
               (a >= RTC_BASE && a < RTC_BASE + 0x1000)) {
        r = reg_slot(&m, a, 1);
        if (r) {
            r->val = val;
        }
        handled = 1;
    } else if (a >= DISP_BASE && a < DISP_BASE + DISP_SIZE) {
        /* The composer's own registers: control (+0x08) enables the five
         * layers, and each layer's descriptor block starts at +0x58 with a
         * 0x18 stride, which is what the guest programs before a frame. The
         * machine keeps them as a register file; composing them into the panel
         * is the front end's job, not this window's. */
        m.disp_reg[(a - DISP_BASE) / 4u] = val;
        handled = 1;
    } else if (a >= I2S0_BASE && a < I2S0_BASE + I2S0_SIZE) {
        /* The audio transmitter's control and FIFO registers. A register file
         * is the honest minimum: the guest's own clock setup has to read back,
         * and the FIFO writes go nowhere until the codec gate exists. */
        m.i2s_reg[(a - I2S0_BASE) / 4u] = val;
        handled = 1;
    } else if (a >= WDT_BASE && a < WDT_BASE + WDT_SIZE) {
        /* The watchdog and reset control. +0x00 bit 20 asks the SoC to reset,
         * which this machine accepts and stores; it does not reboot the guest,
         * because a guest that asks for a reset at this point is the payload's
         * software-reset request, not a request for a fresh boot. */
        m.wdt_reg[(a - WDT_BASE) / 4u] = val;
        handled = 1;
    } else if (a >= UPHY_BASE && a < UPHY_BASE + UPHY_SIZE) {
        /* The USB PHY's configuration registers, written by the driver before
         * it starts the core (0x3C400000, +0x04, +0x08, +0x18, +0x1C and
         * +0x44, in that order, from the 6G image's own bring-up at
         * 0x08079d70). They are held as written; the PHY's tuning is not
         * modelled, and nothing in the image reads one back expecting a bit. */
        m.uphy_reg[(a - UPHY_BASE) / 4u] = val;
        handled = 1;
    }

    if (!handled) {
        log_unknown(&m, a, 1, val);
        data_abort(&m, a, 1);
        return 0;
    }
    return 0;
}

/* --- CPU plumbing ------------------------------------------------------- */

static int watch_on;

/* Bring-up probes. VPOD_STORE_WATCH is a comma-separated list of addresses;
 * a store to one logs the writer's PC and a stack scan. VPOD_BT is a PC; the
 * first few executions there log the register set and the same stack scan.
 * Both are evidence tools for the boot, not part of the machine's contract. */
static uint32_t store_watch[8];
static int store_watch_n;
/* VPOD_DUMP=addr:len dumps live memory as little-endian words when the run
 * ends. The guest decompresses and relocates its own code into DRAM, so the
 * bytes it executes are not the bytes at the same file offset: reading the
 * machine against the image needs the machine's memory, not the file's. */
static uint32_t dump_addr, dump_len;
/* VPOD_PC_SAMPLE=n prints the pc every n instructions: a boot trace you can
 * read, for telling a guest that is working from one that has walked off. */
static uint64_t pc_sample, pc_sample_last;
/* VPOD_STORE_RANGE=addr:len reports the first store into a range with its pc.
 * A single word cannot answer "did anything ever fill this megabyte"; this
 * can, which is how an unloaded region is told apart from one the guest fills
 * at a moment the budget never reaches. */
static uint64_t svc_after;   /* VPOD_SERVICEMAP_AFTER: record after this insn */
/* VPOD_IRQ_POKE=<line>:<insn> raises one VIC0 line once, after that many
 * instructions. It is a probe for a boot that sleeps waiting on a source this
 * machine never raises: if the guest wakes and runs new code, that line was
 * the missing event; if nothing changes, it was not. It is not a model. */
static unsigned poke_line = 64, poke_done;
static uint64_t poke_after;
static uint32_t store_range_addr, store_range_len;
static int store_range_hit;
/* VPOD_STORE_HIST=addr:len histogram of every store into a range, keyed by
 * address and value, with the pc that last wrote each pair. The first-store
 * probe answers "does anything ever write here"; this answers "which values
 * does the state machine step through here, and how often", which is what tells
 * a transfer that completes from one that stops at a state. */
#define STORE_HIST_N 64
static uint32_t store_hist_addr, store_hist_len;
static struct { uint32_t addr, val, pc; unsigned n; } store_hist[STORE_HIST_N];
static int store_hist_used;
static uint32_t bt_pc;
static int bt_hits;
/* VPOD_COUNT_PC=<pc>[:<after>] counts entries at a pc from an instruction count
 * on. VPOD_BT stops logging after three hits and only fires on a translation
 * block, so it cannot answer "does this handler still run at 16 M" - which is
 * the question that separates an interrupt that never arrives from one that
 * arrives at a handler which stopped calling this code. */
static uint32_t count_pc;
static uint64_t count_after, count_hits;
static int wild_hit;   /* the zero-instruction report has fired */

/* VPOD_EVENT_TRACE=<wait_pc>:<signal_pc> names the RTXC kernel's own event
 * primitives and tallies every distinct (caller, event id) pair for each of
 * them. A guest that parks with no pending interrupt is waiting on an event
 * that nothing posts; the pair that has waits and no matching signal is the
 * missing dependency, and the caller address names the task that waits.
 * Silent unless the variable is set; at most 256 distinct pairs are kept. */
#define EV_N 256
static uint32_t ev_wait_pc, ev_signal_pc;
static uint64_t ev_after;
static struct {
    char kind;
    uint32_t id, caller;
    uint32_t frame[4];      /* saved registers on the caller's stack */
    unsigned long n;
} ev_tab[EV_N];
static int ev_used, ev_dropped;

/* VPOD_SAMPLE=<pc>[,<pc>...][@<insn>] prints the first four hits at each named
 * address with the argument and return registers and lr. It exists to read a
 * call's return code and its caller out of the guest instead of inferring
 * them: an installer chain that is entered but whose calls fail looks exactly
 * like an installer chain that is never entered unless its return codes are
 * taken at the instruction after each call. */
#define SAMPLE_N 16
static uint32_t sample_pc[SAMPLE_N];
static int sample_used;
static unsigned sample_hits[SAMPLE_N];
static uint64_t sample_after;

/* Record one entry of an event primitive: 'W' wait, 'S' signal. The first four
 * words of the caller's stack frame are kept because the immediate caller is
 * often a one-line wrapper; a saved lr inside those words is the task's own
 * code, which is what names the waiting task. */
static void ev_note(char kind, uint32_t id, uint32_t caller)
{
    int i, k;

    for (i = 0; i < ev_used; i++) {
        if (ev_tab[i].kind == kind && ev_tab[i].id == id && ev_tab[i].caller == caller) {
            ev_tab[i].n++;
            return;
        }
    }
    if (ev_used >= EV_N) {
        ev_dropped++;
        return;
    }
    ev_tab[ev_used].kind = kind;
    ev_tab[ev_used].id = id;
    ev_tab[ev_used].caller = caller;
    ev_tab[ev_used].n = 1;
    for (k = 0; k < 4; k++) {
        uint32_t v = 0;

        ev_tab[ev_used].frame[k] =
            cur_cpu && ram_read(&m, cur_cpu->r[13] + (uint32_t)k * 4u, 4, &v) == 0 ? v : 0;
    }
    ev_used++;
}

static void stack_scan(struct arm_cpu *c)
{
    uint32_t sp = c->r[13];
    int i;

    fprintf(stderr, "  bt:");
    for (i = 0; i < 64; i++) {
        uint32_t v = 0;

        if (ram_read(&m, sp + (uint32_t)i * 4u, 4, &v) != 0) {
            break;
        }
        /* Return addresses in this image live in both DRAM and IRAM; a scan
         * that accepts only DRAM returns nothing on the boot path. */
        if ((v >= DRAM_BASE && v < DRAM_BASE + DRAM_SIZE) ||
            (v >= 0x22000000u && v < 0x22040000u)) {
            fprintf(stderr, " %08" PRIx32, v);
        }
    }
    fputc('\n', stderr);
}

static void dump_state(const char *why)
{
    int r;

    fprintf(stderr, "  %s:", why);
    for (r = 0; r < 15; r++) {
        fprintf(stderr, " r%d=%08" PRIx32, r, cur_cpu->r[r]);
    }
    /* CPSR is printed with the state it decides: T is bit 5, and a pc
     * disassembled as ARM is only ARM if T is clear here. Guessing the state
     * from the bytes is how a decoder reads the wrong instruction set and
     * follows control flow the guest never took. */
    fprintf(stderr, "\n  cpsr=%08" PRIx32 " ("
            "T=%d %s, I=%d F=%d, mode=%u)\n",
            cur_cpu->cpsr, (int)((cur_cpu->cpsr >> 5) & 1),
            ((cur_cpu->cpsr >> 5) & 1) ? "Thumb" : "ARM",
            (int)((cur_cpu->cpsr >> 7) & 1), (int)((cur_cpu->cpsr >> 6) & 1),
            (unsigned)(cur_cpu->cpsr & 0x1fu));
    stack_scan(cur_cpu);
}

static void store_hit(uint32_t addr, int size, uint32_t val)
{
    uint32_t old = 0;
    int i;

    for (i = 0; i < store_watch_n; i++) {
        /* Any store that touches the watched word counts, not just a
         * full-width one: a strb/strh is exactly the store worth seeing. */
        if (addr + (uint32_t)size <= store_watch[i] ||
            store_watch[i] + 4u <= addr) {
            continue;
        }
        ram_read(&m, store_watch[i], 4, &old);
        fprintf(stderr, "vpod: store %d@0x%08" PRIx32 " = 0x%08" PRIx32
                " (word was 0x%08" PRIx32 ") at pc 0x%08" PRIx32 "\n",
                size, addr, val, old, cur_cpu ? cur_cpu->r[15] : 0);
        if (cur_cpu) {
            dump_state("regs");
        }
        return;
    }
}

/* Bring-up probe (VPOD_WATCH=1): name the load that produces a pointer into
 * the RTXC data block, which is how the first bad object pointer is built. */
static void watch_load(uint32_t addr, uint32_t val)
{
    if (watch_on && ((val >= 0x22008900u && val < 0x22008a00u) ||
                     (addr >= 0x22008900u && addr < 0x22008a00u))) {
        fprintf(stderr, "vpod: watch: load 0x%08" PRIx32 " from 0x%08" PRIx32
                " at pc 0x%08" PRIx32 "\n", val, addr,
                cur_cpu ? cur_cpu->r[15] : 0);
    }
}

static int is_device(uint32_t a);

/* Record one access the machine could not service in the device-access
 * profile. Blocks are 0x100 apart, which is the smallest window any
 * peripheral on this SoC uses, so a record names a window rather than one
 * register. An access inside a modelled peripheral is not recorded: the
 * profile is the compatibility layer's worklist, not a list of everything. */
enum devmap_kind { DEVMAP_READ, DEVMAP_WRITE, DEVMAP_FETCH };

static void devmap_hit_kind(uint32_t addr, enum devmap_kind kind)
{
    uint32_t block = addr & ~0xffu;
    int i;

    for (i = 0; i < m.ndevmap; i++) {
        if (m.devmap[i].block == block) {
            if (kind == DEVMAP_WRITE) {
                m.devmap[i].writes++;
            } else if (kind == DEVMAP_FETCH) {
                m.devmap[i].fetches++;
            } else {
                m.devmap[i].reads++;
            }
            return;
        }
    }
    if (m.ndevmap >= (int)(sizeof(m.devmap) / sizeof(m.devmap[0]))) {
        m.devmap_dropped++;
        return;
    }
    m.devmap[m.ndevmap].block = block;
    m.devmap[m.ndevmap].pc = cur_cpu ? cur_cpu->r[15] : 0;
    m.devmap[m.ndevmap].reads = kind == DEVMAP_READ ? 1 : 0;
    m.devmap[m.ndevmap].writes = kind == DEVMAP_WRITE ? 1 : 0;
    m.devmap[m.ndevmap].fetches = kind == DEVMAP_FETCH ? 1 : 0;
    /* What was reached before the first unserviced access is the machine's
     * gap; what comes after is the guest walking a pointer built from data the
     * image does not contain, and those blocks are noise. */
    m.devmap[m.ndevmap].before = m.nunknown == 0 ? 1 : 0;
    m.ndevmap++;
}


/* VPOD_FLASH_TRACE: log every guest read in the flash windows
 * 0x20000000..0x37ffffff - the NOR decode and whatever the guest addresses as
 * NAND or a second flash part - with the pc that asked, the address, the width
 * and the value the machine returned. A zero there is not by itself a fault:
 * the retail body probes these windows on purpose. The trace exists to separate
 * a probe from a load whose result steers control flow. Silent unless the
 * variable is set; capped so a run stays readable. */
static unsigned g_flash_trace_n, g_flash_trace_dropped;
static unsigned g_unserved_n, g_unserved_dropped;

/* Print how much each trace had to drop, and how far the run got, when the
 * process exits. A capped trace that says nothing looks exactly like a window
 * with no accesses, so the counters are reported even when they are zero. */
static int g_flash_trace_on, g_unserved_trace_on;
static unsigned g_watch_n, g_watch_dropped;
static int g_watch_on;
#define WATCH_MAX 8
static uint32_t g_watch_addrs[WATCH_MAX];
/* Exclusive end of each watched interval. A plain address watches four bytes
 * (one word) from it; "A-B" watches the whole half-open range, which is how a
 * record region is traced without listing every byte. */
static uint32_t g_watch_ends[WATCH_MAX];
static unsigned g_watch_hits[WATCH_MAX];
static int g_watch_count;
/* 1 while guest DRAM is mapped into the host at its own guest addresses. Then
 * the interpreter reads and stores it directly and never calls the bus, so a
 * DRAM watch reports nothing whatever happens to the field. Set once in main(). */
static int g_dram_direct;
/* IRQ count per VIC0 line per 10,000,000-instruction window; see the take
 * site in the run loop. Printed by cap_evidence() so a capped run reports the
 * same kind of picture a park would. */
static uint32_t g_irq_bucket[64][32];

/* Print the per-10M IRQ mix: for each window, the lines that fired and how
 * often, with the dominant line named first. Silent for windows with no
 * interrupts, and prints the current pc region so the reader can see where the
 * guest was when the budget ran out. */
/* PC sample histogram: the pc is bucketed once per interpreter batch (every
 * 4096 instructions), which over a 200 M run is ~48 800 samples - a
 * distribution, not the single coarse sample a cap-time pc alone gives. The
 * buckets separate the exception vectors, the retail body, the patched payload,
 * IRAM (where the kernel and its dispatcher live) and the retail tick-handler
 * region, so "what was the guest doing" is answered by shares rather than by
 * one address that may be a vector in flight. */
static uint64_t g_pc_bucket[6];

static void pc_bucket_sample(uint32_t pc)
{
    if (pc < 0x40u) g_pc_bucket[0]++;
    else if (pc >= 0x08380000u && pc < 0x083a0000u) g_pc_bucket[5]++;
    else if (pc >= 0x08000000u && pc < 0x08b3c000u) g_pc_bucket[1]++;
    else if (pc >= 0x08b3c000u && pc < 0x08b40000u) g_pc_bucket[2]++;
    else if (pc >= 0x22000000u && pc < 0x22020000u) g_pc_bucket[3]++;
    else g_pc_bucket[4]++;
}

static void cap_evidence(uint32_t pc)
{
    unsigned b;
    uint64_t tot = 0;
    static const char *names[6] = {
        "exception vectors", "retail body", "payload", "IRAM kernel",
        "other", "retail tick region"
    };

    for (b = 0; b < 64; b++) {
        int i, top = -1;
        uint32_t total = 0;

        for (i = 0; i < 32; i++) {
            total += g_irq_bucket[b][i];
            if (top < 0 || g_irq_bucket[b][i] > g_irq_bucket[b][top]) top = i;
        }
        if (!total) continue;
        fprintf(stderr, "irq window %u0M: total %u", b, total);
        for (i = 0; i < 32; i++) {
            if (g_irq_bucket[b][i])
                fprintf(stderr, " L%d=%u", i, g_irq_bucket[b][i]);
        }
        fprintf(stderr, " (dominant L%d)\n", top);
    }
    for (b = 0; b < 6; b++) tot += g_pc_bucket[b];
    for (b = 0; b < 6; b++)
        if (g_pc_bucket[b])
            fprintf(stderr, "pc sample %-20s %8" PRIu64 " (%5.2f%%)\n",
                    names[b], g_pc_bucket[b],
                    tot ? 100.0 * (double)g_pc_bucket[b] / (double)tot : 0.0);
    fprintf(stderr, "cap pc 0x%08x (last batch boundary, %" PRIu64 " samples)\n",
            pc, tot);
}

static void trace_summary(void)
{
    /* Printed even when both counts are zero: a trace that says nothing must
     * not be mistakable for a trace that saw nothing. */
    if (g_flash_trace_on)
        fprintf(stderr, "flash trace: printed %u, dropped %u\n",
                g_flash_trace_n, g_flash_trace_dropped);
    if (g_unserved_trace_on)
        fprintf(stderr, "unserved trace: printed %u, dropped %u\n",
                g_unserved_n, g_unserved_dropped);
    if (g_watch_on) {
        int i;

        fprintf(stderr, "watch trace: printed %u, dropped %u\n",
                g_watch_n, g_watch_dropped);
        for (i = 0; i < g_watch_count; i++)
            fprintf(stderr, "watch range 0x%08x..0x%08x: %u hits\n",
                    g_watch_addrs[i], g_watch_ends[i] - 1, g_watch_hits[i]);
    }
}

/* VPOD_UNSERVED_TRACE: log every guest read the machine has no window for
 * (bus_read found no decode), with the pc, address, width and the value handed
 * back. Those are the only reads whose answer the guest invents, so they are
 * where an absent device reply would show up. Silent unless the variable is
 * set; capped, and the cap is reported at exit. */
static void unserved_trace(uint32_t a, int size, uint32_t val)
{
    static int on = -1;

    if (on < 0) {
        on = getenv("VPOD_UNSERVED_TRACE") != NULL;
        g_unserved_trace_on = on;
    }
    /* Counted whether or not printing is enabled: the count is the fact, and
     * a check that asserts it must not depend on this variable. */
    if (g_unserved_n >= 4000) { g_unserved_dropped++; return; }
    g_unserved_n++;
    if (!on) return;
    fprintf(stderr, "unserved rd pc 0x%08x addr 0x%08x size %d -> 0x%08x\n",
            cur_cpu ? cur_cpu->r[15] : 0u, a, size, val);
}

/* VPOD_WATCH=0xADDR[,0xADDR...]: log every read and write of up to eight
 * addresses with the pc, the width and the value, so a field's use can be
 * observed rather than inferred. A field that is never touched is a real
 * answer - measured absence - and the summary prints per-address printed and
 * dropped totals either way, so a candidate that came back empty says so by
 * name. Silent unless set. */
static void watch_trace(uint32_t a, int size, uint32_t val, int is_write)
{
    static int init;
    int i;

    if (!init) {
        const char *v = getenv("VPOD_WATCH");

        init = 1;
        if (v) {
            char buf[256];
            char *p;

            snprintf(buf, sizeof buf, "%s", v);
            for (p = strtok(buf, ","); p && g_watch_count < WATCH_MAX;
                 p = strtok(NULL, ",")) {
                char *dash = strchr(p, '-');
                uint32_t lo = (uint32_t)strtoul(p, NULL, 0);
                uint32_t hi;

                if (dash)
                    hi = (uint32_t)strtoul(dash + 1, NULL, 0) + 1;
                else
                    hi = lo + 4;
                g_watch_addrs[g_watch_count] = lo;
                g_watch_ends[g_watch_count] = hi > lo ? hi : lo + 4;
                g_watch_count++;
            }
            g_watch_on = g_watch_count > 0;
            if (g_watch_on && g_dram_direct)
                fprintf(stderr, "vpod: watch: guest DRAM is host-mapped in this "
                        "run, so only bus accesses are traced and a DRAM field "
                        "will report zero hits whatever happens to it. Set "
                        "VPOD_NO_DIRECT=1 to watch DRAM: that run reached the "
                        "same guest state and showed 134 hits on a worked "
                        "example where the default path showed none.\n");
            if (g_watch_on) atexit(trace_summary);
        }
    }
    if (!g_watch_on) return;
    for (i = 0; i < g_watch_count; i++) {
        if (a < g_watch_addrs[i] || a >= g_watch_ends[i]) continue;
        if (g_watch_n >= 4000) { g_watch_dropped++; return; }
        g_watch_n++;
        g_watch_hits[i]++;
        /* The instruction count stamps the line, so a store can be ordered
         * against a read of the same address in one run instead of across two. */
        fprintf(stderr, "watch %s pc 0x%08x addr 0x%08x size %d -> 0x%08x"
                " at insn %llu\n",
                is_write ? "wr" : "rd", cur_cpu ? cur_cpu->r[15] : 0u, a, size,
                val, (unsigned long long)m.insn);
        return;
    }
}

/* VPOD_SYSCALL_TRACE counters. The kernel is guest code, so a capped trace is
 * the only way to see a task's request and the scheduler's choice; the summary
 * says when the cap was hit so a short log is not read as a quiet one. */
static unsigned g_syscall_n, g_syscall_dropped;
static void syscall_summary(void)
{
    fprintf(stderr, "syscall trace: printed %u, dropped %u\n",
            g_syscall_n, g_syscall_dropped);
}

static void flash_trace(uint32_t a, int size, uint32_t val, int rc)
{
    static int on = -1;
    static int registered;

    if (on < 0) {
        on = getenv("VPOD_FLASH_TRACE") != NULL;
        g_flash_trace_on = on;
        if (on && !registered) { registered = 1; atexit(trace_summary); }
    }
    /* NOR window (0x2000_0000) and the NAND window (0x2400_0000), not IRAM:
     * IRAM sits at 0x2200_0000 inside the same 0x2... range and is by far the
     * busiest region, so a plain range test would spend the whole cap on it. */
    if (!on || !((a >= 0x20000000u && a < 0x22000000u) ||
                 (a >= 0x24000000u && a < 0x28000000u))) return;
    if (g_flash_trace_n >= 4000) { g_flash_trace_dropped++; return; }
    g_flash_trace_n++;
    fprintf(stderr, "flash rd pc 0x%08x addr 0x%08x size %d rc %d -> 0x%08x\n",
            cur_cpu ? cur_cpu->r[15] : 0u, a, size, rc, val);
}

static int bus_read(void *ctx, uint32_t a, int size, uint32_t *val)
{
    int rc;

    (void)ctx;
    /* ARMv5 answers an unaligned LDR by loading the aligned word and rotating
     * it right by the byte offset; it is not an abort on this core. The payload
     * walks string and table entries at +1, so refusing those as unmapped made
     * the machine report a gap the silicon does not have and handed the guest
     * zeros instead of its own bytes. */
    if (size == 4 && (a & 3u)) {
        uint32_t aligned = a & ~3u;
        unsigned rot = (a & 3u) * 8u;

        if (ram_read(&m, aligned, 4, val) == 0) {
            *val = (*val >> rot) | (*val << (32u - rot));
            watch_load(a, *val);
            return 0;
        }
    }
    rc = ram_read(&m, a, size, val);
    if (rc != 0) {
        /* Recorded before dev_read, because dev_read logs the first access and
         * that would file this access under "after" itself. dev_read
         * serves every block through the register fallback, so a data access
         * only counts as unserviced when the address names no modelled window
         * at all: that is the compatibility layer's gap, not a hit. */
        if (!is_device(a) && m.devmap_on) {
            devmap_hit_kind(a, DEVMAP_READ);
        }
        /* dev_read serves every block through its register fallback, so waiting
         * for its failure made this trace unreachable and its zero meaningless.
         * The gap is an address that names no modelled window at all. */
        if (!is_device(a)) {
            unserved_trace(a, size, *val);
        }
        rc = dev_read(a, size, val);
    }
    if (rc == 0 && size == 4) {
        watch_load(a, *val);
    }
    flash_trace(a, size, *val, rc);
    watch_trace(a, size, *val, 0);
    return rc;
}

static int bus_write(void *ctx, uint32_t a, int size, uint32_t val)
{
    (void)ctx;
    watch_trace(a, size, val, 1);
    if (store_hist_len && a >= store_hist_addr &&
        a < store_hist_addr + store_hist_len) {
        int i;

        for (i = 0; i < store_hist_used; i++) {
            if (store_hist[i].addr == a && store_hist[i].val == val) {
                store_hist[i].n++;
                store_hist[i].pc = cur_cpu ? cur_cpu->r[15] : 0;
                break;
            }
        }
        if (i == store_hist_used && store_hist_used < STORE_HIST_N) {
            store_hist[i].addr = a;
            store_hist[i].val = val;
            store_hist[i].pc = cur_cpu ? cur_cpu->r[15] : 0;
            store_hist[i].n = 1;
            store_hist_used++;
        }
    }
    if (store_range_len && !store_range_hit && a >= store_range_addr &&
        a < store_range_addr + store_range_len) {
        store_range_hit = 1;
        fprintf(stderr, "vpod: first store into 0x%08" PRIx32 "..0x%08" PRIx32
                ": 0x%08" PRIx32 " = 0x%08" PRIx32 " at pc 0x%08" PRIx32
                " after %" PRIu64 " instructions\n", store_range_addr,
                store_range_addr + store_range_len, a, val,
                cur_cpu ? cur_cpu->r[15] : 0, m.insn);
    }
    if (store_watch_n) {
        store_hit(a, size, val);
    }
    if (ram_write(&m, a, size, val) == 0) {
        return 0;
    }
    {
        if (!is_device(a) && m.devmap_on) {
            devmap_hit_kind(a, DEVMAP_WRITE);   /* before dev_write logs it */
        }
        return dev_write(a, size, val);
    }
}

/* Record one device access in the service map. Keyed by address, width and
 * direction, so a byte read of a register and a word write of it are separate
 * facts; the pc is the first one that reached it. */
static void svc_hit(uint32_t a, int size, int write)
{
    int i;
    uint32_t addr = a & ~3u;

    if (!m.svc_on || m.svc_quiet) {
        return;
    }
    /* VPOD_SERVICEMAP_AFTER=<insns> records only the accesses made after that
     * instruction, which is how the parked window's own traffic is read apart
     * from the boot's. */
    if (svc_after && m.insn < svc_after) {
        return;
    }
    for (i = 0; i < m.nsvc; i++) {
        if (m.svc[i].addr == addr && m.svc[i].width == (uint8_t)size &&
            m.svc[i].write == (uint8_t)write) {
            m.svc[i].count++;
            return;
        }
    }
    if (m.nsvc >= (int)(sizeof(m.svc) / sizeof(m.svc[0]))) {
        m.svc_dropped++;
        return;
    }
    m.svc[m.nsvc].addr = addr;
    m.svc[m.nsvc].pc = cur_cpu ? cur_cpu->r[15] : 0;
    m.svc[m.nsvc].count = 1;
    m.svc[m.nsvc].width = (uint8_t)size;
    m.svc[m.nsvc].write = (uint8_t)write;
    m.nsvc++;
}

static int is_device(uint32_t a)
{
    return (a >= VIC0_BASE && a < VIC0_BASE + 0x2000) ||
           (a >= EDGEIC_BASE && a < EDGEIC_BASE + EDGEIC_SIZE) ||
           (a >= MIU_BASE && a < MIU_BASE + MIU_SIZE) ||
           (a >= WHEEL_BASE && a < WHEEL_BASE + WHEEL_SIZE) ||
           (a >= SM1_BASE && a < SM1_BASE + SM1_SIZE) ||
           (a >= UART0_BASE && a < UART0_BASE + UART0_SIZE) ||
           (a >= EIC_BASE && a < EIC_BASE + EIC_SIZE) ||
           (a >= TIMER_BASE && a < TIMER_BASE + TIMER_MEM_SIZE) ||
           (a >= I2C0_BASE && a < I2C0_BASE + 0x1000) ||
           (a >= ATA_BASE && a < ATA_BASE + 0x100) ||
           (a >= DMAC0_BASE && a < DMAC0_BASE + DMAC_SIZE) ||
           (a >= DMAC1_BASE && a < DMAC1_BASE + DMAC_SIZE) ||
           (a >= DWC2_BASE && a < DWC2_BASE + DWC2_SIZE) ||
           (a >= RNG_BASE && a < RNG_BASE + 0x1000) ||
           (a >= LCD_BASE && a < LCD_BASE + 0x1000) ||
           (a >= LCD_WIN_BASE && a < LCD_WIN_BASE + LCD_WIN_SIZE) ||
           (a >= CLK_BASE && a < CLK_BASE + 0x1000) ||
           (a >= GPIO_BASE && a < GPIO_BASE + 0x1000) ||
           (a >= RTC_BASE && a < RTC_BASE + 0x1000) ||
           (a >= DISP_BASE && a < DISP_BASE + DISP_SIZE) ||
           (a >= I2S0_BASE && a < I2S0_BASE + I2S0_SIZE) ||
           (a >= WDT_BASE && a < WDT_BASE + WDT_SIZE) ||
           (a >= UPHY_BASE && a < UPHY_BASE + UPHY_SIZE);
}

/* Executed-code coverage, 4 KiB pages of the 0x0800_0000 image. A boot that is
 * spinning re-executes the same pages; a boot that is moving executes new ones.
 * One OR per fetch, and only inside the image window. */
static uint8_t cov_page[4096];

/* VPOD_HOT=1 counts how often each pc is executed, and VPOD_HOT_AFTER=<insns>
 * starts counting only after that instruction, so the histogram can be limited
 * to the window in which a boot has stopped advancing. A parked kernel is
 * either asleep (one idle loop and the tick handler) or polling something; the
 * hot pcs say which, and a poll's own load names the register or the RAM word
 * it waits on. Entries are a fixed open-addressed table: a pc that cannot be
 * inserted is counted as dropped rather than overwriting another. */
#define HOT_N 8192
static struct hot_ent { uint32_t pc, n; } hot[HOT_N];
static int hot_on = -1;
static uint64_t hot_after, hot_total;
static unsigned hot_dropped;

static void hot_hit(uint32_t pc)
{
    uint32_t i = (pc >> 2) & (HOT_N - 1);
    unsigned probe;

    if (hot_on < 0) {
        hot_on = getenv("VPOD_HOT") != NULL;
        if (getenv("VPOD_HOT_AFTER")) {
            hot_after = strtoull(getenv("VPOD_HOT_AFTER"), NULL, 0);
        }
    }
    if (!hot_on || m.insn < hot_after) {
        return;
    }
    hot_total++;
    for (probe = 0; probe < 32; probe++) {
        struct hot_ent *e = &hot[(i + probe) & (HOT_N - 1)];

        if (e->pc == pc) {
            e->n++;
            return;
        }
        if (!e->pc) {
            e->pc = pc;
            e->n = 1;
            return;
        }
    }
    hot_dropped++;
}

/* Print the hottest pcs, most executed first: the shape of the parked code. */
static void hot_report(void)
{
    int i, shown;

    if (!hot_on) {
        return;
    }
    printf("vpod-classic: hot pcs after %" PRIu64 " insns (%" PRIu64
           " counted, %u dropped)\n", hot_after, hot_total, hot_dropped);
    for (shown = 0; shown < 24; shown++) {
        struct hot_ent *best = NULL;

        for (i = 0; i < HOT_N; i++) {
            if (hot[i].pc && (!best || hot[i].n > best->n)) {
                best = &hot[i];
            }
        }
        if (!best || !best->n) {
            break;
        }
        printf("  pc 0x%08" PRIx32 "  %" PRIu32 " times\n", best->pc,
               best->n);
        best->pc = 0;
    }
}

/* Read one guest word for the debug probes (VPOD_PEEK and VPOD_PC_DUMP): DRAM
 * through its three aliases and both IRAM windows. The boot relocates code into
 * IRAM, so a loop that matters can live outside DRAM and still be readable. An
 * address that is not RAM reads as zero. */
static uint32_t dbg_word(struct classic *c, uint32_t a)
{
    const uint8_t *p = NULL;
    uint32_t w = 0;

    if (a >= DRAM_BASE && a < DRAM_BASE + DRAM_SIZE) {
        p = c->dram + (a - DRAM_BASE);
    } else if (a >= DRAM_UNCACHED && a < DRAM_UNCACHED + DRAM_SIZE) {
        p = c->dram + (a - DRAM_UNCACHED);
    } else if (a >= DRAM_ALIAS && a < DRAM_ALIAS + DRAM_SIZE) {
        p = c->dram + (a - DRAM_ALIAS);
    } else if (a >= IRAM0_BASE && a < IRAM0_BASE + IRAM_SIZE) {
        p = c->iram0 + (a - IRAM0_BASE);
    } else if (a >= IRAM1_BASE && a < IRAM1_BASE + IRAM_SIZE) {
        p = c->iram1 + (a - IRAM1_BASE);
    }
    if (p) {
        memcpy(&w, p, 4);
    }
    return w;
}

static int fetch(void *ctx, uint32_t pc, uint32_t *word)
{
    hot_hit(pc);
    if (pc >= 0x08000000u && pc < 0x09000000u) {
        /* VPOD_COVER_LOG names the first time each 4 KiB image page is
         * executed, with the instruction count and pc. Coverage alone says
         * where the guest goes; the order says where it stopped going
         * anywhere new, which is the frontier a stalled boot has to be read
         * from. Bounded so a long run cannot flood the log. */
        static int cov_log = -1, cov_n;
        uint32_t page = (pc - 0x08000000u) >> 12;

        if (cov_log < 0) {
            cov_log = getenv("VPOD_COVER_LOG") != NULL;
        }
        if (!cov_page[page] && cov_log && cov_n < 4096) {
            cov_n++;
            fprintf(stderr, "cov: page 0x%08" PRIx32 " first at %" PRIu64
                    " insns, pc 0x%08" PRIx32 "\n",
                    0x08000000u + (page << 12), m.insn, pc);
        }
        cov_page[page] = 1;
    }
    uint32_t v = 0;

    (void)ctx;
    /* VPOD_REGS_AT=<pc>[@<insn>] prints the CPU's registers the first time the
     * guest reaches pc, or the first time it does so at or after <insn>. The
     * gate exists because a boot path and a mount path can share one address,
     * and the state that matters is the later one. An instrument only: it reads
     * state and changes nothing. */
    {
        static int ra_on = -1, ra_n;
        static uint32_t ra_pc;
        static uint64_t ra_at;

        if (ra_on < 0) {
            const char *e = getenv("VPOD_REGS_AT");

            ra_on = e ? 1 : 0;
            if (e) {
                char *q = NULL;

                ra_pc = (uint32_t)strtoul(e, &q, 0);
                if (q && *q == '@') {
                    ra_at = strtoull(q + 1, NULL, 0);
                }
            }
        }
        if (ra_on && ra_n < 1 && pc == ra_pc && cur_cpu && m.insn >= ra_at) {
            int k;

            ra_n++;
            fprintf(stderr, "vpod-classic: regs at pc 0x%08" PRIx32
                    " cpsr 0x%08" PRIx32 "\n", pc, cur_cpu->cpsr);
            for (k = 0; k < 16; k++) {
                fprintf(stderr, "  r%-2d 0x%08" PRIx32 "%s", k,
                        cur_cpu->r[k], (k % 4 == 3) ? "\n" : "");
            }
        }
    }
    /* VPOD_MEM_AT=<pc>[@<insn>]:<reg>:<len>[;...] prints <len> bytes of guest
     * memory at the address held in register <reg>, the first time the guest
     * reaches <pc> at or after <insn>. VPOD_PC_DUMP reads a fixed address; a
     * caller's stack buffer moves with the mount, so the base has to come from
     * the register that holds it. Reads state only, changes nothing. */
    {
        struct mem_at {
            uint32_t pc, reg, len;
            uint64_t at;
            int done;
        };
        static struct mem_at ma[4];
        static int ma_n = -1;

        if (ma_n < 0) {
            const char *e = getenv("VPOD_MEM_AT");

            ma_n = 0;
            while (e && *e && ma_n < 4) {
                char *q = NULL;
                uint32_t pc = (uint32_t)strtoul(e, &q, 0);

                if (q == NULL || *q != '@') break;
                ma[ma_n].at = strtoull(q + 1, &q, 0);
                if (q == NULL || *q != ':') break;
                ma[ma_n].reg = (uint32_t)strtoul(q + 1, &q, 0);
                if (q == NULL || *q != ':') break;
                ma[ma_n].len = (uint32_t)strtoul(q + 1, &q, 0);
                ma[ma_n].pc = pc;
                ma[ma_n].done = 0;
                ma_n++;
                e = (q != NULL && *q == ';') ? q + 1 : NULL;
            }
        }
        for (int i = 0; i < ma_n; i++) {
            if (ma[i].done || !cur_cpu || pc != ma[i].pc || m.insn < ma[i].at) continue;
            uint32_t base = cur_cpu->r[ma[i].reg & 15u];
            ma[i].done = 1;
            fprintf(stderr, "vpod-classic: mem at pc 0x%08" PRIx32 " insn %" PRIu64
                    " r%u=0x%08" PRIx32 " len 0x%x\n",
                    pc, m.insn, ma[i].reg, base, ma[i].len);
            for (uint32_t o = 0; o < ma[i].len; o += 16) {
                char hex[80];
                int n = 0;

                for (uint32_t k = 0; k < 16 && o + k < ma[i].len; k++) {
                    uint32_t v = 0;

                    ram_read(&m, base + o + k, 1, &v);
                    n += snprintf(hex + n, sizeof hex - (size_t)n, "%02x ", v & 0xffu);
                }
                fprintf(stderr, "  %08" PRIx32 "  %s\n", base + o, hex);
            }
        }
    }
    /* VPOD_PC_DUMP=<pc>:<addr>:<len> prints DRAM words at addr the first time
     * the guest reaches pc. A driver that returns an error before it issues
     * anything leaves its own decision in its state; this reads that state at
     * the moment it decides, and stays out of the machine's behaviour. */
    {
        static int pd_on = -1, pd_n;
        static uint32_t pd_pc, pd_addr, pd_len;

        if (pd_on < 0) {
            const char *e = getenv("VPOD_PC_DUMP");

            pd_on = 0;
            if (e) {
                char *q = NULL;

                pd_pc = (uint32_t)strtoul(e, &q, 0);
                if (q && *q == ':') {
                    pd_addr = (uint32_t)strtoul(q + 1, &q, 0);
                    if (q && *q == ':') {
                        pd_len = (uint32_t)strtoul(q + 1, NULL, 0);
                        pd_on = 1;
                    }
                }
            }
        }
        if (pd_on && pd_n < 1 && pc == pd_pc) {
            uint32_t i;

            pd_n++;
            fprintf(stderr, "pc 0x%08" PRIx32 " at %" PRIu64
                    " insns, memory from 0x%08" PRIx32 ":\n",
                    pc, m.insn, pd_addr);
            for (i = 0; i + 4 <= pd_len; i += 4) {
                fprintf(stderr, "  %08" PRIx32 ": %08" PRIx32 "\n",
                        pd_addr + i, dbg_word(&m, pd_addr + i));
            }
        }
    }
    if (count_pc && pc == count_pc && m.insn >= count_after) {
        count_hits++;
    }
    if (sample_used && cur_cpu && m.insn >= sample_after) {
        int s;

        for (s = 0; s < sample_used; s++) {
            if (pc == sample_pc[s] && sample_hits[s] < 4) {
                sample_hits[s]++;
                fprintf(stderr, "vpod: sample pc 0x%08" PRIx32 " insn %" PRIu64
                        " r0 %08" PRIx32 " r1 %08" PRIx32 " r2 %08" PRIx32
                        " r3 %08" PRIx32 " lr %08" PRIx32 "\n", pc, m.insn,
                        cur_cpu->r[0], cur_cpu->r[1], cur_cpu->r[2],
                        cur_cpu->r[3], cur_cpu->r[14]);
            }
        }
    }
    if (ev_wait_pc && cur_cpu && m.insn >= ev_after) {
        /* The kernel's request block is {op, result, event, timeout} at the
         * caller's stack. The wait wrapper fills it from r0/r1 and the signal
         * wrapper from r0/r1 too, but the signal's event lands at block+8 from
         * r1, so reading r0 there reports the result field and hides the id. */
        if (pc == ev_wait_pc) {
            ev_note('W', cur_cpu->r[0], cur_cpu->r[14]);
        } else if (pc == ev_signal_pc) {
            ev_note('S', cur_cpu->r[1], cur_cpu->r[14]);
        }
    }
    /* VPOD_SYSCALL_TRACE: log every RTXC system call and every context switch.
     * The call entry at 0x0802dca8 receives the request block in r0, laid out
     * {op, result, arg0, arg1}; the switch point at 0x0802dcd8 receives in r0
     * the stack pointer of the task the scheduler picked. Together they say
     * which task asked for what and which task ran next, which no register or
     * memory watch can show. */
    {
        static int st_on = -1;

        if (st_on < 0) {
            st_on = getenv("VPOD_SYSCALL_TRACE") != NULL;
            if (st_on) atexit(syscall_summary);
        }
        if (st_on && cur_cpu) {
            if (pc == 0x0802dca8u) {
                uint32_t blk = cur_cpu->r[0], op = 0, a0 = 0, a1 = 0;

                if (ram_read(&m, blk, 4, &op) == 0 &&
                    ram_read(&m, blk + 8, 4, &a0) == 0 &&
                    ram_read(&m, blk + 12, 4, &a1) == 0) {
                    if (g_syscall_n >= 4000) g_syscall_dropped++;
                    else {
                        g_syscall_n++;
                        fprintf(stderr, "syscall op 0x%02" PRIx32
                                " a0 0x%08" PRIx32 " a1 0x%08" PRIx32
                                " sp 0x%08" PRIx32 " at insn %" PRIu64 "\n",
                                op, a0, a1, cur_cpu->r[13], m.insn);
                    }
                }
            } else if (pc == 0x0802dcd8u) {
                if (g_syscall_n >= 4000) g_syscall_dropped++;
                else {
                    g_syscall_n++;
                    fprintf(stderr, "switch to sp 0x%08" PRIx32
                            " at insn %" PRIu64 "\n",
                            cur_cpu->r[0], m.insn);
                }
            }
        }
    }
    if (bt_pc && cur_cpu && pc == bt_pc && bt_hits < 3) {
        bt_hits++;
        fprintf(stderr, "vpod: bt at pc 0x%08" PRIx32 " after %" PRIu64
                " instructions\n", bt_pc, m.insn);
        dump_state("regs");
    }
    if (ram_read(&m, pc, 4, word) == 0) {
        /* A zero instruction word in RAM is unloaded memory: every encoding
         * the firmware ships is non-zero, and the assembler's padding is
         * `mov r0,r0`. Executing one means a branch went somewhere the image
         * never wrote, so with --dump the ring is printed once, which names
         * the transfer that got here. */
        if (m.dump && !wild_hit && *word == 0 && pc >= DRAM_BASE &&
            pc < DRAM_BASE + DRAM_SIZE) {
            wild_hit = 1;
            fprintf(stderr, "vpod: first zero instruction at pc 0x%08" PRIx32
                    " after %" PRIu64 " instructions\n", pc, m.insn);
            dump_pc_ring("the first zero instruction");
        }
        return 1;
    }
    if (is_device(pc) && dev_read(pc, 4, &v) == 0) {
        *word = v;
        return 1;
    }
    /* A jump into unmapped memory must be reported, not executed as zeroes.
     * It is also the first entry of the device profile: the firmware reached
     * for a window the machine has no model for, which is exactly what the
     * compatibility layer has to grow next. */
    if (m.devmap_on) {
        devmap_hit_kind(pc, DEVMAP_FETCH);
    }
    log_unknown(&m, pc, 0, 0);
    return 0;
}

static uint32_t guest_str(uint32_t addr, char *buf, size_t n)
{
    size_t i;

    for (i = 0; i + 1 < n; i++) {
        uint32_t ch = 0;

        if (ram_read(&m, addr + (uint32_t)i, 1, &ch) != 0) {
            break;
        }
        buf[i] = (char)ch;
        if (!ch) {
            break;
        }
    }
    buf[n - 1] = 0;
    return (uint32_t)i;
}

/* Run the radio control script and copy its answer into out. The guest's
 * arguments reach the tool as separate argv entries, never through a shell, so
 * an SSID or address from guest memory cannot become a command. A tool that
 * hangs is killed after three seconds: the guest asked for a synchronous
 * answer, and blocking its UI forever is worse than a failed query. Returns the
 * length copied, or -1 when the tool could not be run. */
#define RADIO_CTL_DEFAULT "/usr/bin/podium-radio-ctl"
#define YOUTUBE_CTL_DEFAULT "/usr/bin/iridium-youtube-ctl"
static int run_radio_ctl(const char *env, const char *fallback, char *const argv[],
                         char *out, size_t cap, int timeout_ms, const char *input)
{
    const char *tool = env ? getenv(env) : NULL;
    int fds[2], in[2] = { -1, -1 }, status = 0, n = 0, timed_out = 1, code;
    size_t used = 0;
    pid_t pid;
    struct pollfd pfd;
    struct timespec t0, tn;
    long remain;

    if (!tool || !*tool) {
        tool = fallback;
    }
    if (pipe(fds) != 0) {
        return -1;
    }
    if (input && pipe(in) != 0) {
        close(fds[0]); close(fds[1]);
        return -1;
    }
    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        if (input) { close(in[0]); close(in[1]); }
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0);                  /* so the deadline also kills a helper */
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
    for (;;) {                          /* one deadline for the whole answer */
        if (used + 1 >= cap) {
            break;
        }
        clock_gettime(CLOCK_MONOTONIC, &tn);
        remain = (long)timeout_ms - (long)((tn.tv_sec - t0.tv_sec) * 1000) -
                 (long)((tn.tv_nsec - t0.tv_nsec) / 1000000);
        if (remain <= 0 || poll(&pfd, 1, (int)remain) <= 0) {
            break;
        }
        n = (int)read(fds[0], out + used, cap - 1 - used);
        if (n <= 0) {
            timed_out = 0;
            break;
        }
        used += (size_t)n;
    }
    close(fds[0]);
    if (timed_out) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        return -3;                      /* the tool outlasted its deadline */
    }
    waitpid(pid, &status, 0);
    out[used] = 0;
    if (!WIFEXITED(status)) {
        return -1;
    }
    code = WEXITSTATUS(status);
    if (code == 127) {
        return -1;
    }
    /* A tool that failed without a word to say would otherwise read as an
     * empty but successful answer, which a menu shows as "no devices". */
    if (code != 0 && used == 0) {
        return -2;
    }
    return (int)used;
}

/* Copy an answer into the guest's reply buffer, byte by byte through the bus
 * so the write goes wherever guest memory is mapped. */
static void reply_write(uint32_t ptr, const char *buf, int len)
{
    int i;

    for (i = 0; i < len; i++) {
        bus_write(&m, ptr + (uint32_t)i, 1, (uint32_t)(unsigned char)buf[i]);
    }
}

/* Guest call 0x101: ask Linux for radio data, the contract every guest Wi-Fi
 * and Bluetooth menu uses (docs/GUEST-MENUS.md). The parameter block in guest
 * RAM is {op, request, request_len, reply, reply_size, ticket}; r0 returns the
 * reply length, -1 for an operation this machine does not answer. The answer
 * is the control tool's own tab-separated lines, so the guest menus and the
 * Linux menu read one implementation. Pair, join and the text entry operations
 * are deliberately absent: joining needs a passphrase, and that always goes
 * through the Linux entry screen so a password never sits in guest memory. */
#define PV_CALL_RADIO_DATA 0x101u
/* Validate a YouTube video id before it reaches an argv entry. */
static int yt_id_ok(const char *id)
{
    size_t n = 0;
    if (!id)
        return 0;
    for (; id[n]; n++) {
        char c = id[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return 0;
    }
    return n > 0 && n <= 64;
}

/* Queue one YouTube Music download; the guest does not wait for it. */
static int yt_download_async(const char *req, uint32_t ptr, uint32_t room)
{
    const char *tool = getenv("VPOD_YOUTUBE_CTL");
    const char *msg;
    char buf[280], *id = buf, *title = (char *)"", *artist = (char *)"", *tab;
    int fd, len;
    pid_t pid;

    if (!tool || !*tool)
        tool = YOUTUBE_CTL_DEFAULT;
    snprintf(buf, sizeof buf, "%s", req);
    if ((tab = strchr(buf, '\t')) != NULL) {
        *tab++ = 0;
        title = tab;
        if ((tab = strchr(title, '\t')) != NULL) {
            *tab++ = 0;
            artist = tab;
        }
    }
    if (!yt_id_ok(id))
        msg = "error\tInvalid video id\n";
    else if (access(tool, X_OK) != 0)
        msg = "error\tno radio control\n";
    else {
        pid = fork();
        if (pid < 0)
            msg = "error\tCould not start download\n";
        else if (pid == 0) {
            char *const args[] = { "iridium-youtube-ctl", "download", id,
                                   title[0] ? title : NULL,
                                   artist[0] ? artist : NULL, NULL };
            pid_t worker = fork();
            if (worker != 0) _exit(0);       /* the runner reaps this first child */
            setsid();
            fd = open("/dev/null", O_RDWR);
            if (fd >= 0) {
                dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
                if (fd > 2) close(fd);
            }
            execv(tool, args);
            _exit(127);
        } else {
            int st;
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            msg = "ok\tqueued\n";
        }
    }
    len = (int)strlen(msg);
    if ((uint32_t)len >= room)
        len = (int)room - 1;
    reply_write(ptr, msg, len);
    return len;
}

static int32_t radio_data(uint32_t block)
{
    uint32_t w[6] = { 0, 0, 0, 0, 0, 0 };
    char req[1024], out[4096], secs[12];
    const char *tool_env = "VPOD_RADIO_CTL", *fallback = RADIO_CTL_DEFAULT, *input = NULL;
    size_t cap;
    int i, len, timeout = 3000;
    char *args[4];

    for (i = 0; i < 6; i++) {
        if (ram_read(&m, block + (uint32_t)i * 4u, 4, &w[i]) != 0) {
            return -1;
        }
    }
    cap = w[4] < sizeof(out) ? w[4] : sizeof(out) - 1;
    if (cap == 0) {
        return -1;
    }
    req[0] = 0;
    if (w[1] && w[2]) {
        for (i = 0; i < (int)sizeof(req) - 1 && (uint32_t)i < w[2]; i++) {
            uint32_t ch = 0;

            if (ram_read(&m, w[1] + (uint32_t)i, 1, &ch) != 0 || ch == 0) {
                break;
            }
            req[i] = (char)ch;
        }
        req[i] = 0;
    }
    args[0] = (char *)"podium-radio-ctl";
    args[1] = NULL;
    args[2] = NULL;
    args[3] = NULL;
    switch (w[0]) {
    case 1: args[1] = (char *)"features"; break;
    case 2: args[1] = (char *)"bt-state"; break;
    case 3: {
            /* The seconds are the request text, not a register: the contract
             * carries the scan length in the request buffer. */
            unsigned s = (unsigned)atoi(req);

            if (s == 0) {
                s = 10;
            }
            if (s > 60) {
                s = 60;
            }
            snprintf(secs, sizeof(secs), "%u", s);
            args[1] = (char *)"bt-scan";
            args[2] = secs;
            timeout = (int)s * 1000 + 4000;   /* a scan needs its own time */
            break;
        }
    case 4: args[1] = (char *)"bt-pair"; timeout = 15000; break;
    case 5: args[1] = (char *)"bt-connect"; timeout = 12000; break;
    case 6: args[1] = (char *)"bt-forget"; break;
    case 7: args[1] = (char *)"wifi-state"; break;
    case 8: args[1] = (char *)"wifi-scan"; timeout = 10000; break;
    case 9: args[1] = (char *)"wifi-join"; timeout = 20000; break;
    case 10: args[1] = (char *)"audio-routes"; break;
    case 11: args[1] = (char *)"audio-route"; break;
    case 13: args[1] = (char *)"bt-list"; break;
    case 14: args[1] = (char *)"bt-disconnect"; break;
    case 15: args[1] = (char *)"bt-power"; break;
    case 16: args[1] = (char *)"wifi-power"; break;
    case 17: args[1] = (char *)"wifi-saved"; break;
    case 18: args[1] = (char *)"wifi-forget"; break;
    case 19: args[1] = (char *)"auth-state"; goto youtube;
    case 20: args[1] = (char *)"auth-begin"; timeout = 20000; goto youtube;
    case 21: args[1] = (char *)"auth-poll"; timeout = 20000; goto youtube;
    case 22: args[1] = (char *)"auth-logout"; goto youtube;
    case 23:
        tool_env = "VPOD_YOUTUBE_CTL";
        fallback = YOUTUBE_CTL_DEFAULT;
        args[0] = (char *)"iridium-youtube-ctl";
        args[1] = (char *)"playlist";
        args[2] = (char *)"LM";
        timeout = 20000;
        goto youtube_run;
    case 24: args[1] = (char *)"playlists"; timeout = 20000; goto youtube;
    case 25: args[1] = (char *)"playlist"; timeout = 20000; goto youtube;
    case 26: return yt_download_async(req, w[3], w[4]);
    case 27: args[1] = (char *)"search"; timeout = 20000; goto youtube;
    case 39: args[1] = (char *)"system-poweroff"; timeout = 5000; break;
    default: return -1;
    }
    /* Radio ops 1-18 and 39 keep podium-radio-ctl. A C label does not skip
     * the code under it, so falling through youtube: would retarget every
     * radio verb (including Power Off) to iridium-youtube-ctl. */
    goto youtube_run;

youtube:
    tool_env = "VPOD_YOUTUBE_CTL";
    fallback = YOUTUBE_CTL_DEFAULT;
    args[0] = (char *)"iridium-youtube-ctl";
youtube_run:
    /* A request that carries two fields (an address and a mode, or an SSID
     * and a key) reaches the control tool as argv[2] and argv[3]. The Wi-Fi
     * key is different: podium-radio-ctl reads it from stdin, so it never
     * appears in the process list. */
    if (args[1] && req[0] && !strchr(req, '\n')) {
        char *tab = strchr(req, '\t');
        if (tab) {
            *tab++ = 0;
            if (w[0] == 9)
                input = tab;
            else
                args[3] = tab;
        }
        args[2] = req;
    }
    len = run_radio_ctl(tool_env, fallback, args, out, cap, timeout, input);
    if (len < 0) {
        const char *err = len == -1 ? "error\tno radio control\n"
                        : len == -2 ? "error\tradio control failed\n"
                                    : "error\tradio control timed out\n";

        len = (int)strlen(err);
        if ((uint32_t)len > w[4]) {
            len = (int)w[4];
        }
        reply_write(w[3], err, len);
        return len;
    }
    reply_write(w[3], out, len);
    return len;
}

static void semihost(void *ctx, struct arm_cpu *c)
{
    uint32_t op = c->r[0];

    (void)ctx;
    switch (op) {
    case 0x03: {                        /* SYS_WRITEC */
        char ch[2] = { 0, 0 };

        guest_str(c->r[1], ch, sizeof(ch));
        fputc(ch[0], stderr);
        break;
    }
    case 0x04: {                        /* SYS_WRITE0 */
        char buf[512];

        guest_str(c->r[1], buf, sizeof(buf));
        fprintf(stderr, "guest: %s", buf);
        break;
    }
    case 0x05: {                        /* SYS_WRITE */
        char buf[256];
        uint32_t len = c->r[3] < sizeof(buf) - 1 ? c->r[3] : sizeof(buf) - 1;
        uint32_t i;

        for (i = 0; i < len; i++) {
            uint32_t ch = 0;

            ram_read(&m, c->r[2] + i, 1, &ch);
            buf[i] = (char)ch;
        }
        buf[len] = 0;
        fprintf(stderr, "%s", buf);
        c->r[0] = len;
        break;
    }
    case 0x18:                          /* SYS_EXIT */
        note(&m, "guest exit %" PRIu32, c->r[1]);
        break;
    case PV_CALL_RADIO_DATA:
        c->r[0] = (uint32_t)radio_data(c->r[1]);
        break;
    default:
        if (m.trace) {
            fprintf(stderr, "vpod: semihost op 0x%" PRIx32 "\n", op);
        }
        break;
    }
}

static const struct arm_bus bus = {
    .read = bus_read,
    .write = bus_write,
    .ctx = &m,
};

/* mach_* is the runner's PP502x page-0 hook; this machine has no page 0
 * remap, so the interpreter must never treat page 0 as direct. */
/* Weak: the PP502x runner's machine.c provides the real one, and a build that
 * links both must not fail. */
__attribute__((weak)) int mach_page0(void)
{
    return 0;
}

/* --- image loading ------------------------------------------------------ */

/* The shared interpreter asks the production machine to explain a panic site.
 * This standalone machine has no such table, so the answer is "no explanation"
 * and the link succeeds whether or not the production machine is linked in: its
 * strong definition wins wherever both are present. */
__attribute__((weak)) const char *s5l8702_panic_site_check(uint32_t site_word,
                                                          uint32_t slot_value)
{
    (void)site_word;
    (void)slot_value;
    return NULL;
}

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *p;

    if (!f) {
        fprintf(stderr, "vpod: %s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return p;
}

/* The boot information block the ROM leaves for the firmware, at the top of
 * IRAM1: a 0x100-byte SysInfo at 0x2203fe00 (HwVr at +0x84, DRAM size at +0xe0,
 * DRAM base at +0xe4), a warm-boot tag word at 0x2203ff00 that reads "--------"
 * after a cold boot and is rewritten by the firmware per boot mode, "IsyS" at
 * 0x2203ff18 and a pointer to the SysInfo at 0x2203ff1c. vPod does not run the
 * ROM, so nothing wrote this block and the firmware saw zeros; --bootinfo
 * supplies the cold-boot block so a run can tell whether that state is the
 * difference. The HwVr is 0x00130300 (family 0x13, revision 0x0300), the value
 * the startup gate at 0x082b32e4 requires; whether the real unit reports it is
 * open (its SysCfg HwVr is a different field and cannot be read over DFU). */
static void write_bootinfo(void)
{
    uint8_t *sysinfo = m.iram1 + (0x2203fe00u - IRAM1_BASE);
    /* SysInfo+0x84: HwVr, family 0x13. The revision is an assumption (no unit
     * of this project has been read from DFU yet), so VPOD_HWVR can supply a
     * value without a rebuild while the boot's use of it is being measured. */
    const char *hwvr = getenv("VPOD_HWVR");
    uint32_t pw = hwvr ? (uint32_t)strtoul(hwvr, NULL, 0) : 0x00130300u;
    uint32_t dram_size = DRAM_SIZE;     /* SysInfo+0xe0: bytes of DRAM */
    uint32_t dram_base = DRAM_BASE;     /* SysInfo+0xe4: where it starts */

    memset(sysinfo, 0, 0x100);
    memcpy(sysinfo + 0x84, &pw, 4);
    memcpy(sysinfo + 0xe0, &dram_size, 4);
    memcpy(sysinfo + 0xe4, &dram_base, 4);
    ram_write(&m, 0x2203ff00u, 4, 0x2d2d2d2du);  /* "----" */
    ram_write(&m, 0x2203ff04u, 4, 0x2d2d2d2du);  /* "----" */
    ram_write(&m, 0x2203ff18u, 4, 0x53797349u);  /* "IsyS" */
    ram_write(&m, 0x2203ff1cu, 4, 0x2203fe00u);  /* -> SysInfo */
}

/* The OSOS body is scatter-loaded: the first 0xAE48 bytes go to IRAM0 at
 * 0x22000000, the rest to DRAM at 0x08000000. This is what the boot ROM does
 * with an IMG1 body before it jumps to it, and it is the model every run in
 * docs/CLASSIC-6G.md used until --flat.
 *
 * --flat is the other load model: the whole body goes to DRAM at 0x08000000
 * and nothing is written to IRAM. It exists because a second model of this
 * device reaches the startup gate with exactly that layout, and the two
 * layouts are different programs: the flat one starts at body offset 0, the
 * scatter one at body offset 0xAE48. Comparing them is how the load model
 * stops being an assumption. */
static int load_body(const uint8_t *body, size_t len)
{
    const size_t split = 0xAE48;

    if (len < split) {
        fprintf(stderr, "vpod: body too short (%zu)\n", len);
        return -1;
    }
    memcpy(m.iram0, body, split);
    if (len - split > DRAM_SIZE) {
        fprintf(stderr, "vpod: body too large (%zu)\n", len);
        return -1;
    }
    memcpy(m.dram, body + split, len - split);
    return 0;
}

/* The CFW payload, and where the loader puts it. The packaged body carries it
 * appended: the container is a 0x800-byte header plus the stock OSOS image,
 * and anything past that image is payload. In the body that boundary is
 * 0xa24500 - 0x800 = 0xa23d00, which is exactly the stock image's length, so a
 * body no longer than that carries none. The payload links at 0x08b3c000,
 * above the OS's BSS end 0x08b3b1b0, and the OS calls into it by absolute
 * address (the first is `bl 0x08b3d788` at 0x0817a88c).
 *
 * Loading the body flat without this step is what left 0x08b3c000 zero and
 * sent the run into the fill at 18.9 M instructions: the region is not part of
 * the OS image and not device memory, it is a second segment the loader copies
 * before the jump, so modelling the loader means copying it here. */
#define CFW_PAYLOAD_BASE        0x08b3c000u
#define CFW_PAYLOAD_BODY_OFFSET 0xa23d00u
#define CFW_PAYLOAD_BYTES       0x000f0000u  /* the payload's reserved maximum */

/* Copy the appended payload out of a body into the region it links at. Reports
 * what it placed, so a run says whether a payload was present and how much of
 * it fit. Leaves 0x08b3c000 untouched for a body that carries none. */
static void place_cfw_payload(const uint8_t *body, size_t len)
{
    size_t n = len > CFW_PAYLOAD_BODY_OFFSET ? len - CFW_PAYLOAD_BODY_OFFSET : 0;
    uint32_t at = CFW_PAYLOAD_BASE - DRAM_BASE;

    if (n > CFW_PAYLOAD_BYTES) {
        n = CFW_PAYLOAD_BYTES;
    }
    if (at >= DRAM_SIZE) {
        fprintf(stderr, "vpod: CFW payload base 0x%08x is outside DRAM\n",
                CFW_PAYLOAD_BASE);
        return;
    }
    if (n == 0) {
        fprintf(stderr, "vpod: body carries no CFW payload (%zu bytes)\n", len);
        return;
    }
    if (at + n > DRAM_SIZE) {
        n = DRAM_SIZE - at;
    }
    memcpy(m.dram + at, body + CFW_PAYLOAD_BODY_OFFSET, n);
    fprintf(stderr, "vpod: placed %zu CFW payload bytes at 0x%08x\n", n,
            CFW_PAYLOAD_BASE);
}

/* Flat load: the body at DRAM base, IRAM left as the allocation made it, and
 * the appended CFW payload at its link address. */
static int load_body_flat(const uint8_t *body, size_t len)
{
    if (len > DRAM_SIZE) {
        fprintf(stderr, "vpod: body too large (%zu)\n", len);
        return -1;
    }
    memcpy(m.dram, body, len);
    /* The image reports its boot on the ROM's debug channel through
     * `svc 0x123456`; leaving those as real SWIs sends them to the guest's own
     * vector, where nothing prints. Trap them so the log reaches this host. */
    printf("vpod-classic: %zu semihosting traps\n",
           priv_patch_semihost((uint32_t *)m.dram, len / 4));
    place_cfw_payload(body, len);
    return 0;
}

/* --- device self-test ---------------------------------------------------
 * Drives the blocks through the same entry points the guest uses, so their
 * contracts are checked without a guest. This is what the boot window does
 * not reach yet. Returns the number of failed checks. */
static int self_fail;

/* Self-test shim: the checks drive 32-bit accesses unless a check says
 * otherwise, so the width is written once here and not at every call. */
static void ata_sw(struct classic *c, uint32_t off, uint32_t val)
{
    ata_write_reg(c, off, val, 4);
}

static void check(const char *what, int ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        self_fail++;
    }
}

static int selftest(void)
{
    uint8_t got[512];
    uint32_t i, v;
    int handled = 0;

    /* ATA: IDENTIFY through the task file, read back through RDATA. */
    m.ata_reg[ATA_PIO_SCR / 4] = 1;
    ata_sw(&m, ATA_PIO_CSD, 0xEC);
    check("ata: IDENTIFY asserts DRQ", m.ata_drq == 1);
    for (i = 0; i < 512; i += 2) {
        v = ata_read_reg(&m, ATA_PIO_DTR, 2);
        got[i] = (uint8_t)v;
        got[i + 1] = (uint8_t)(v >> 8);
    }
    check("ata: IDENTIFY completes after one 512-byte block", m.ata_drq == 0);
    check("ata: IDENTIFY word 49 has LBA support (0x0200)",
          got[98] == 0x00 && got[99] == 0x02);
    check("ata: IDENTIFY word 60 counts logical sectors",
          got[120] == (uint8_t)((m.disk_size / ATA_SECTOR) & 0xff) &&
          got[121] == (uint8_t)((m.disk_size / ATA_SECTOR) >> 8));
    /* The guest sizes its buffers and its mount arithmetic from these two: word
     * 106 with the 0x5000 marker means "the size is in words 117/118", and 117
     * counts 16-bit words in the sector, so 2048 is a 4096-byte sector. */
    check("ata: IDENTIFY leaves the 512-byte logical sector (word 106 = 0)",
          got[212] == 0x00 && got[213] == 0x00);
    check("ata: IDENTIFY counts 256 words per sector (word 117)",
          got[234] == 0x00 && got[235] == 0x01);

    /* The bridge handshake, in the order every driver on this machine uses it:
     * wait for bit 1, read the register, wait for bit 0, take the answer from
     * +0x7c. A status read is a cycle like any other, so leaving bit 0 to
     * sector data alone would spin the first status read for ever. Each of the
     * four steps is asserted, and the last one checks the answer is taken once
     * rather than reported as a fresh event on every poll. */
    {
        uint32_t st, seen, spins;

        spins = 0;
        while (!(ata_read_reg(&m, ATA_PIO_READY, 4) & ATA_READY_CYCLE) &&
               spins++ < 4) {
        }
        check("ata: PIO_READY bit 1 says a cycle may start",
              spins < 4);
        ata_status(&m, &st);
        seen = ata_read_reg(&m, ATA_PIO_CSD, 4);
        check("ata: a register read answers with the status word", seen == st);
        check("ata: the read leaves an answer waiting (PIO_READY bit 0)",
              (ata_read_reg(&m, ATA_PIO_READY, 4) & ATA_READY_RDATA) != 0);
        check("ata: +0x7c delivers the register's answer",
              ata_read_reg(&m, ATA_PIO_RDATA, 4) == st);
        check("ata: the answer is taken once (bit 0 clears)",
              (ata_read_reg(&m, ATA_PIO_READY, 4) & ATA_READY_RDATA) == 0);
    }

    /* The retail block driver polls the status word at +0x1c instead of going
     * through the PIO handshake: it reads DRQ (0x08) there as "the sector is in
     * hand". It is the same word the task file reports, so both states must
     * agree; answering zero here was what every mount read timed out on. */
    {
        uint32_t st2;

        ata_status(&m, &st2);
        check("ata: +0x1c carries the task-file status word",
              ata_read_reg(&m, ATA_STATUS, 2) == st2);
    }
    ata_sw(&m, ATA_PIO_SCR, 1);
    ata_sw(&m, ATA_PIO_CSD, 0x20);
    check("ata: +0x1c reports DRQ once a read is armed",
          (ata_read_reg(&m, ATA_STATUS, 2) & 0x08u) != 0);
    /* An 8-sector read keeps DRQ asserted between its sectors: a driver that
     * checks the status before each sector must not be told the transfer is
     * dead half way through the command. */
    ata_sw(&m, ATA_PIO_SCR, 8);
    ata_sw(&m, ATA_PIO_CSD, 0x20);
    for (i = 0; i < 256; i++) {
        (void)ata_read_reg(&m, ATA_PIO_DTR, 2);
    }
    check("ata: DRQ is held across the sectors of one read command",
          m.ata_drq == 1 && m.ata_nsec == 7);

    /* A sector boundary re-arms the interrupt latch, not only the command issue:
     * the OS block driver waits for that interrupt before it takes the next
     * sector, so one latch per command stalled its 64-sector read after the
     * first sector. */
    m.ata_reg[ATA_IRQSTAT / 4] = 0;
    for (i = 0; i < 256; i++) {
        (void)ata_read_reg(&m, ATA_PIO_DTR, 2);
    }
    check("ata: a sector boundary re-arms the interrupt latch",
          (m.ata_reg[ATA_IRQSTAT / 4] & 1u) != 0 && m.ata_nsec == 6);

    /* The debug probes must read RAM outside DRAM: the boot relocates code into
     * IRAM, and a loop that runs there is invisible to a DRAM-only probe. */
    {
        uint32_t saved = dbg_word(&m, IRAM0_BASE + 0x40);

        m.iram0[0x40] = 0xa5;
        m.iram0[0x41] = 0x5a;
        m.iram0[0x42] = 0x00;
        m.iram0[0x43] = 0x00;
        check("probe: the memory probe reads IRAM, not only DRAM",
              dbg_word(&m, IRAM0_BASE + 0x40) == 0x00005aa5u);
        memcpy(m.iram0 + 0x40, &saved, 4);
    }

    if (m.disk >= 0 && m.disk_size >= (uint64_t)(187048 + 1) * ATA_SECTOR) {
        /* LBA 187048 x 512 (byte 95,768,576) is the FAT32 volume's boot
         * sector. Reading it through the task file proves the translation the
         * guest's mount depends on. */
        static uint8_t sec4[512];
        uint32_t w0, w1, w2;

        ata_sw(&m, ATA_PIO_LLR, 187048 & 0xff);
        ata_sw(&m, ATA_PIO_LMR, (187048 >> 8) & 0xff);
        ata_sw(&m, ATA_PIO_LHR, (187048 >> 16) & 0xff);
        ata_sw(&m, ATA_PIO_DVR, 0);
        ata_sw(&m, ATA_PIO_SCR, 1);
        ata_sw(&m, ATA_PIO_CSD, 0x20);
        for (i = 0; i < ATA_SECTOR; i += 2) {
            v = ata_read_reg(&m, ATA_PIO_DTR, 2);
            sec4[i] = (uint8_t)v;
            sec4[i + 1] = (uint8_t)(v >> 8);
        }
        check("ata: LBA 187048 x 512 is the FAT32 boot sector",
              sec4[510] == 0x55 && sec4[511] == 0xaa &&
              memcmp(sec4 + 0x52, "FAT32   ", 8) == 0);

        /* The data register is 16 bits wide with the upper half reserved, so
         * every cycle advances exactly one word whatever the access width: the
         * resident driver reads a 32-bit word per IDENTIFY slot and stores the
         * low halfword, which only lands the block's words in order if a 32-bit
         * read takes one word. The expected values are words of the sector the
         * read above took, so this checks the width, not the media. */
        w0 = (uint32_t)(sec4[0] | (sec4[1] << 8));
        w1 = (uint32_t)(sec4[2] | (sec4[3] << 8));
        w2 = (uint32_t)(sec4[4] | (sec4[5] << 8));
        ata_sw(&m, ATA_PIO_SCR, 1);
        ata_sw(&m, ATA_PIO_CSD, 0x20);
        v = ata_read_reg(&m, ATA_PIO_DTR, 2);
        check("ata: a 16-bit data read takes one word", v == w0);
        v = ata_read_reg(&m, ATA_PIO_DTR, 2);
        check("ata: the next 16-bit read takes the next word", v == w1);
        v = ata_read_reg(&m, ATA_PIO_DTR, 4);
        check("ata: a 32-bit data read still takes one 16-bit word", v == w2);
        check("ata: the answer port hands back the same data word",
              ata_read_reg(&m, ATA_PIO_RDATA, 4) == w2);

        ata_sw(&m, ATA_PIO_CSD, 0x30);          /* write sectors */
        m.ata_outpos = 0;
        ata_write_reg(&m, ATA_PIO_DTR, 0xbeef, 2);
        check("ata: a 16-bit data write stores one word",
              m.ata_outpos == 2 && m.ata_out[0] == 0xef &&
              m.ata_out[1] == 0xbe);
        ata_write_reg(&m, ATA_PIO_DTR, 0x12345678, 4);
        check("ata: a 32-bit data write stores two words",
              m.ata_outpos == 6 && m.ata_out[2] == 0x78 &&
              m.ata_out[5] == 0x12);
        m.ata_outpos = 0;

        /* The last word of a sector and the first of the next: a two-sector
         * read walks one LBA step and the data continues, which is what a
         * guest's multi-sector transfer relies on. */
        {
            uint8_t raw[2];
            uint32_t word, hi;
            int ok;

            ata_sw(&m, ATA_PIO_SCR, 2);
            ata_sw(&m, ATA_PIO_CSD, 0x20);
            m.ata_pos = ATA_SECTOR - 2;
            word = ata_read_reg(&m, ATA_PIO_DTR, 2);
            ok = pread(m.disk, raw, sizeof raw,
                       (off_t)187048 * ATA_SECTOR + ATA_SECTOR - 2) ==
                 (ssize_t)sizeof raw;
            word = ata_read_reg(&m, ATA_PIO_DTR, 2);
            ok = ok && pread(m.disk, raw, sizeof raw,
                             (off_t)187049 * ATA_SECTOR) == (ssize_t)sizeof raw;
            hi = ok ? (uint32_t)(raw[0] | (raw[1] << 8)) : 0;
            check("ata: a multi-sector read walks into the next sector",
                  ok && word == hi);
        }

        /* A 32-bit write that would run past the sector buffer stores only the
         * bytes that fit. The return value is asserted, so removing the clamp
         * (four bytes stored at the last two) fails this check. */
        {
            int stored;

            m.ata_outpos = ATA_SECTOR - 2;
            stored = ata_push(&m, 0xaabbccdd, 4);
            check("ata: a 32-bit write stops at the sector buffer's end",
                  stored == 2 && m.ata_out[ATA_SECTOR - 2] == 0xdd &&
                  m.ata_out[ATA_SECTOR - 1] == 0xcc);
            m.ata_outpos = 0;
        }
    }

    /* I2C: write the PMU hold-switch register, then read it back. The address
     * is clocked by START, as on the controller; IICDS is loaded first. The
     * byte's completion is an event, not part of the write that starts it: the
     * two drivers retire the previous interrupt after starting the next byte,
     * so a transfer that finished on the write would be wiped by that
     * acknowledge. timer_advance() is where the event lands. */
    check("i2c: IICCON inherits the bootrom's 0x184",
          (i2c_read(&m, IICCON) & ~0x10u) == 0x184);
    i2c_write(&m, IICDS, 0x73 << 1);
    i2c_write(&m, IICSTAT, 0xf0);        /* START, transmit */
    check("i2c: a started byte is not done before the tick",
          (i2c_read(&m, IICCON) & 0x10) == 0);
    timer_advance(&m, 0);
    check("i2c: the address byte reports done", (i2c_read(&m, IICCON) & 0x10) != 0);
    check("i2c: the byte interrupt reaches VIC0 line 21",
          (i2c_read(&m, IICSTAT2) & 0x100) != 0 && (m.raw[0] & (1u << 21)) != 0);
    i2c_write(&m, IICDS, 0x87);
    i2c_write(&m, IICCON, 0x10);         /* register index */
    timer_advance(&m, 0);
    i2c_write(&m, IICDS, 0x02);
    i2c_write(&m, IICCON, 0x10);         /* data */
    timer_advance(&m, 0);
    check("i2c: PMU register 0x87 takes the write", m.pmu[0x87] == 0x02);
    i2c_write(&m, IICSTAT2, 0x100);
    check("i2c: IICSTAT2 acknowledges the clear",
          (i2c_read(&m, IICSTAT2) & 0x100) == 0);
    i2c_write(&m, IICSTAT, 0xd0);        /* STOP */
    i2c_write(&m, IICDS, 0x73 << 1);     /* select the register again */
    i2c_write(&m, IICSTAT, 0xf0);
    timer_advance(&m, 0);
    i2c_write(&m, IICDS, 0x87);
    i2c_write(&m, IICCON, 0x10);
    timer_advance(&m, 0);
    i2c_write(&m, IICSTAT, 0xd0);
    i2c_write(&m, IICDS, (0x73 << 1) | 1);
    i2c_write(&m, IICSTAT, 0xb0);        /* START, receive */
    timer_advance(&m, 0);                /* address byte lands */
    i2c_write(&m, IICCON, 0x10);         /* retire it: master receive clocks */
    timer_advance(&m, 0);                /* the data byte, reply loaded */
    check("i2c: PMU register 0x87 reads back", i2c_read(&m, IICDS) == 0x02);
    i2c_write(&m, IICSTAT, 0x90);        /* STOP */

    /* A transfer ends with the register pointer on the register the driver
     * named, so the read that follows a repeated START lands there without the
     * driver re-sending the index. The engine that the power manager and the
     * timestamp path use sends the index once and then reads; a pointer left
     * past the data reads the register after it, which is valid data from the
     * wrong place and desynchronises that engine instead of failing visibly. */
    /* Register 0x88 is a plain one: 0x87 is the GPIOSTAT the model answers
     * from the hold switch, so it cannot show that the pointer came back. */
    i2c_write(&m, IICDS, 0x73 << 1);
    i2c_write(&m, IICSTAT, 0xf0);        /* START, transmit */
    timer_advance(&m, 0);
    i2c_write(&m, IICDS, 0x88);
    i2c_write(&m, IICCON, 0x10);         /* register index */
    timer_advance(&m, 0);
    i2c_write(&m, IICDS, 0x5a);
    i2c_write(&m, IICCON, 0x10);         /* data: 0x88 = 0x5a, pointer -> 0x89 */
    timer_advance(&m, 0);
    i2c_write(&m, IICSTAT, 0xd0);        /* STOP */
    check("i2c: a write leaves the pointer on the register it named",
          m.i2c_reg == 0x88);
    i2c_write(&m, IICDS, (0x73 << 1) | 1);
    i2c_write(&m, IICSTAT, 0xb0);        /* START, receive */
    timer_advance(&m, 0);                /* address byte lands */
    i2c_write(&m, IICCON, 0x10);         /* retire it: master receive clocks */
    timer_advance(&m, 0);                /* the data byte, reply loaded */
    check("i2c: the read after a write index reads that register",
          i2c_read(&m, IICDS) == 0x5a);
    i2c_write(&m, IICSTAT, 0x90);        /* STOP */

    /* A second IICCON write while a byte is already in flight clocks nothing:
     * handlers rewrite IICCON inside a transfer (clock changes, cleanup), and
     * stepping on those writes advances the pointer twice for one byte. */
    i2c_write(&m, IICDS, 0x73 << 1);
    i2c_write(&m, IICSTAT, 0xf0);
    timer_advance(&m, 0);                /* the address byte lands, nothing armed */
    uint32_t steps_before = m.i2c_steps;
    i2c_write(&m, IICCON, 0x10);         /* a byte starts ... */
    i2c_write(&m, IICCON, 0x10);         /* ... and this must not start another */
    check("i2c: an IICCON write while a byte is in flight clocks nothing",
          m.i2c_steps == steps_before + 1);
    timer_advance(&m, 0);
    i2c_write(&m, IICSTAT, 0xd0);        /* STOP */

    /* The power driver a retail boot uses is polled: it starts a byte and sends
     * the next IICDS before any timer tick retires the one before it. A model
     * that refuses that write drops the register index the driver sends, and
     * the read that follows answers whatever the pointer was left on - which
     * is how a cable register ends up never being asked for. The step is
     * therefore gated on IICDS having changed, not on the tick. */
    i2c_write(&m, IICDS, 0x73 << 1);
    i2c_write(&m, IICSTAT, 0xf0);        /* START, transmit */
    i2c_write(&m, IICDS, 0x4b);          /* register index, before any tick */
    i2c_write(&m, IICCON, 0x80);         /* the power driver's start bit */
    check("i2c: the start bit in IICCON clocks the loaded register index",
          m.i2c_reg == 0x4b);
    timer_advance(&m, 0);
    i2c_write(&m, IICSTAT, 0xd0);        /* STOP */
    i2c_write(&m, IICDS, (0x73 << 1) | 1);
    i2c_write(&m, IICSTAT, 0xb0);        /* START, receive */
    timer_advance(&m, 0);                /* the address byte lands */
    i2c_write(&m, IICCON, 0x10);         /* retire it: the register is served */
    timer_advance(&m, 0);
    check("i2c: the read after a latched index serves that register",
          m.i2c_reg == 0x4c);
    i2c_write(&m, IICSTAT, 0x90);        /* STOP */

    /* Timer B: count, match, assert VIC8, clear, deassert. */
    memset(&m.tim[1], 0, sizeof(m.tim[1]));
    m.tim[1].con = 1u << 12;
    m.tim[1].cmd = 1;
    m.tim[1].data0 = 100;
    m.timer_acc = 0;
    timer_advance(&m, 2000);
    check("timer: DATA0 match sets INT0", (m.tim[1].con & (1u << 16)) != 0);
    check("timer: match raises VIC0 line 8", (m.raw[0] & (1u << 8)) != 0);
    m.tim[1].con &= ~(1u << 16);
    timer_advance(&m, 20);
    check("timer: cleared status drops VIC0 line 8", (m.raw[0] & (1u << 8)) == 0);
    m.tim[1].cmd = 0;

    /* PL080: channel copy, terminal count, clear. The source holds a pattern,
     * so a copy that does not run cannot pass on two zero buffers. */
    memset(m.dmac[0], 0, sizeof(m.dmac[0]));
    m.dram[0x1000] = 0x11;
    m.dram[0x1001] = 0x22;
    m.dram[0x1002] = 0x33;
    m.dram[0x1003] = 0x44;
    memset(&m.dram[0x2000], 0, 4);
    m.dmac[0][0x100 / 4] = DRAM_BASE + 0x1000;   /* source */
    m.dmac[0][0x104 / 4] = DRAM_BASE + 0x2000;   /* destination */
    m.dmac[0][0x10C / 4] = 3 | (1u << 26) | (1u << 27);  /* four bytes, both
                                                          * addresses increment */
    m.dmac[0][0x110 / 4] = 1;                    /* enable */
    dma_run(&m, 0, 0);
    check("dma: four bytes copied",
          m.dram[0x2000] == 0x11 && m.dram[0x2001] == 0x22 &&
          m.dram[0x2002] == 0x33 && m.dram[0x2003] == 0x44);
    check("dma: terminal count set", (m.dmac[0][0x04 / 4] & 1u) != 0);
    check("dma: IRQSTATUS set and VIC0 line 16 raised",
          (m.dmac[0][0x00 / 4] & 1u) != 0 && (m.raw[0] & (1u << 16)) != 0);
    dev_write(DMAC0_BASE + 0x08, 4, 1);          /* INTTCCLEAR */
    check("dma: clear drops the status and the line",
          (m.dmac[0][0x04 / 4] & 1u) == 0 && (m.raw[0] & (1u << 16)) == 0);

    /* VIC: a read of VECTADDR retires nothing; the write does. */
    m.vic[0][VIC_VECTCNTL / 4 + 9] = 0x28;       /* enable, priority 8 */
    m.vic[0][VIC_VECTADDR / 4 + 9] = 0xdeadbeef;
    m.vic[0][0x10 / 4] |= 1u << 9;
    m.raw[0] |= 1u << 9;
    check("vic: VECTADDR returns the programmed vector",
          vic_vectaddr(&m, 0) == 0xdeadbeef);
    check("vic: a read leaves the line asserted", (m.raw[0] & (1u << 9)) != 0);
    vic_write(&m, 0, 0x30, 0, &handled);
    check("vic: the VECTADDR write retires the line", (m.raw[0] & (1u << 9)) == 0);
    m.vic[0][0x10 / 4] &= ~(1u << 9);

    /* The radio data call (0x101): a parameter block in guest DRAM, answered
     * from the control tool's own output. */
    {
        const uint32_t blk = DRAM_BASE + 0x3000, rep = DRAM_BASE + 0x3400;
        const char *err = "error\tno radio control\n";
        int32_t got;

        ram_write(&m, blk, 4, 99);                   /* unknown operation */
        ram_write(&m, blk + 12, 4, rep);             /* reply pointer */
        ram_write(&m, blk + 16, 4, 64);              /* reply size */
        check("radio: an unknown operation returns -1", radio_data(blk) == -1);

        ram_write(&m, blk, 4, 2);                    /* BT_STATE */
        setenv("VPOD_RADIO_CTL", "/nonexistent/radio-ctl", 1);
        got = radio_data(blk);
        check("radio: a missing tool answers with an error line",
              got == (int32_t)strlen(err) &&
              memcmp(m.dram + 0x3400, err, strlen(err)) == 0);
        unsetenv("VPOD_RADIO_CTL");

        /* A tool that echoes its arguments proves the mapping: the checks
         * above pass for any verb, so this is what catches a wrong one. */
        {
            const char *fake = "/tmp/vpod-radio-selftest.sh";
            FILE *f = fopen(fake, "w");

            check("radio: a temporary tool is writable", f != NULL);
            if (f) {
                fprintf(f, "#!/bin/sh\necho \"$@\"\n");
                fclose(f);
                chmod(fake, 0755);
                setenv("VPOD_RADIO_CTL", fake, 1);
                got = radio_data(blk);
                check("radio: BT_STATE runs bt-state",
                      got == 9 && memcmp(m.dram + 0x3400, "bt-state", 8) == 0);
                ram_write(&m, blk, 4, 39);           /* SYSTEM_POWEROFF */
                got = radio_data(blk);
                check("radio: SYSTEM_POWEROFF runs system-poweroff",
                      got >= 15 && memcmp(m.dram + 0x3400, "system-poweroff", 15) == 0);
                ram_write(&m, blk, 4, 3);            /* BT_SCAN, request "7" */
                ram_write(&m, blk + 4, 4, DRAM_BASE + 0x3500);
                ram_write(&m, blk + 8, 4, 1);
                ram_write(&m, DRAM_BASE + 0x3500, 1, '7');
                got = radio_data(blk);
                check("radio: BT_SCAN passes the requested seconds",
                      got == 10 && memcmp(m.dram + 0x3400, "bt-scan 7", 9) == 0);

                /* A tool that fails, and one that hangs: the guest must be
                 * able to tell either from a tool that is not installed. */
                f = fopen(fake, "w");
                if (f) {
                    const char *msg = "error\tradio control failed\n";

                    fprintf(f, "#!/bin/sh\nexit 1\n");
                    fclose(f);
                    ram_write(&m, blk, 4, 2);        /* BT_STATE */
                    got = radio_data(blk);
                    check("radio: a tool that fails with no answer says so",
                          got == (int32_t)strlen(msg) &&
                          memcmp(m.dram + 0x3400, msg, strlen(msg)) == 0);
                }
                f = fopen(fake, "w");
                if (f) {
                    const char *msg = "error\tradio control timed out\n";

                    fprintf(f, "#!/bin/sh\nsleep 5\n");
                    fclose(f);
                    got = radio_data(blk);
                    check("radio: a tool that hangs is killed at the deadline",
                          got == (int32_t)strlen(msg) &&
                          memcmp(m.dram + 0x3400, msg, strlen(msg)) == 0);
                }
                unsetenv("VPOD_RADIO_CTL");
                remove(fake);
            }
        }
    }

    /* The profile, through the real bus paths: a modelled window must not be
     * recorded, an unmodelled one must, and the kinds must stay apart. */
    memset(m.devmap, 0, sizeof m.devmap);
    m.ndevmap = 0;
    m.devmap_dropped = 0;
    m.devmap_on = 1;
    m.nunknown = 0;                      /* this case starts before any fault */
    m.unmapped_insn = 0;                    /* no fault recorded yet */
    {
        uint32_t ignored = 0;

        (void)bus_read(&m, GPIO_BASE + 4, 4, &ignored);   /* modelled: silent */
        (void)bus_write(&m, GPIO_BASE + 8, 4, 1);
        (void)bus_read(&m, 0x31205300u, 4, &ignored);     /* no window: recorded */
        (void)bus_write(&m, 0x31205304u, 4, 0);
        devmap_hit_kind(0x31205344u, DEVMAP_FETCH);       /* a jump into the hole */
        check("devmap: only unserviced blocks are recorded", m.ndevmap == 1);
        check("devmap: reads, writes and fetches stay apart",
              m.devmap[0].reads == 1 && m.devmap[0].writes == 1 &&
              m.devmap[0].fetches == 1);
        check("devmap: the address is rounded to its 0x100 block",
              m.devmap[0].block == 0x31205300u);
        /* The split has to be driven through a real fault: m.insn is 0 here,
         * so log_unknown would store unmapped_insn 0 and the flag would read 1
         * whatever happened. Give the machine an instruction count first. */
        m.insn = 100;
        /* log_unknown only stamps unmapped_insn on the first unknown, which the
         * reads above already spent, so this case starts its own count. */
        m.nunknown = 0;
        m.unmapped_insn = 0;
        (void)bus_read(&m, 0x31300000u, 4, &ignored);     /* this one faults */
        (void)bus_read(&m, 0x31400000u, 4, &ignored);     /* and this one is after */
        /* By block, not by index: the faulting access is recorded before it is
         * logged, so its own block still reads as before the fault. */
        check("devmap: a block reached before the fault is marked so",
              m.ndevmap == 3 && m.devmap[0].block == 0x31205300u &&
              m.devmap[0].before == 1 && m.devmap[1].block == 0x31300000u &&
              m.devmap[1].before == 1);
        check("devmap: a block reached after the fault is marked so",
              m.devmap[2].block == 0x31400000u && m.devmap[2].before == 0);
        m.insn = 0;
    }
    /* A full table must say what it dropped, not pass a cap off as a total. */
    {
        uint32_t i;

        memset(m.devmap, 0, sizeof m.devmap);
        m.ndevmap = (int)(sizeof(m.devmap) / sizeof(m.devmap[0]));
        m.devmap_dropped = 0;
        for (i = 0; i < 5; i++) {
            devmap_hit_kind(0x40000000u + i * 0x100u, DEVMAP_READ);
        }
        check("devmap: a full table counts what it dropped", m.devmap_dropped == 5);
    }
    m.devmap_on = 0;
    m.ndevmap = 0;
    m.devmap_dropped = 0;

    /* CP15: what the core reports and what it keeps. These are the system
     * registers the boot path reads before anything else, so they are checked
     * through the same entry point the guest uses. */
    {
        struct arm_cpu cc;

        memset(&cc, 0, sizeof cc);
        check("cp15: c0,c0,0 reads the ARM926EJ-S main ID",
              cp15_op(&m, &cc, 0xee100f10u) && cc.r[0] == ARM926_MAIN_ID);
        cc.r[1] = 0x00001005u;  /* MMU, D cache, I cache */
        /* mcr p15, 0, r1, c1, c0, 0: Rt is bits 15:12, so the word carries 1. */
        check("cp15: c1 accepts a control write",
              cp15_op(&m, &cc, 0xee011f10u) && m.cp15.sctlr == 0x00001005u);
        memset(&cc, 0, sizeof cc);
        check("cp15: c1 reads back what was written",
              cp15_op(&m, &cc, 0xee110f10u) && cc.r[0] == 0x00001005u);
        memset(&cc, 0, sizeof cc);
        check("cp15: an unmodelled register is refused, not zeroed",
              cp15_op(&m, &cc, 0xee140f10u) == 0);
        check("cp15: cache maintenance is accepted with no effect",
              cp15_op(&m, &cc, 0xee070f15u) == 1);
        /* "Test and clean D cache" with Rd = APSR_nzcv: startup code branches
         * on Z, so the read has to report "complete" through the flags rather
         * than only returning a value. */
        memset(&cc, 0, sizeof cc);
        check("cp15: test-and-clean D cache sets Z so the poll exits",
              cp15_op(&m, &cc, 0xee17ff7au) == 1 &&
              (cc.cpsr & (1u << 30)) != 0);
        m.cp15.sctlr = 0;
    }

    /* Timer E's counter is the microsecond clock a boot's delay loops read
     * without starting the channel, so it has to advance on its own. */
    {
        int th = 0;

        memset(&m.tim[5], 0, sizeof m.tim[5]);
        m.us_ticks = 0;
        m.us_acc = 0;
        timer_advance(&m, 800);          /* 80 MHz: ten microseconds */
        check("timer E: the microsecond counter runs with no channel started",
              timer_read(&m, 0x5u * TIMER_STRIDE + 0x14u, &th) >= 10u && th);
    }

    /* The boot information block (--bootinfo): what the ROM would leave. */
    memset(m.iram1, 0xaa, IRAM_SIZE);
    write_bootinfo();
    ram_read(&m, 0x2203fe84u, 4, &v);
    check("bootinfo: SysInfo+0x84 is HwVr 0x00130300", v == 0x00130300u);
    ram_read(&m, 0x2203fee0u, 4, &v);
    check("bootinfo: SysInfo+0xe0 is the DRAM size", v == DRAM_SIZE);
    ram_read(&m, 0x2203fee4u, 4, &v);
    check("bootinfo: SysInfo+0xe4 is the DRAM base", v == DRAM_BASE);
    ram_read(&m, 0x2203ff00u, 4, &v);
    check("bootinfo: the cold warm-boot tag reads \"----\"", v == 0x2d2d2d2du);
    ram_read(&m, 0x2203ff18u, 4, &v);
    check("bootinfo: \"IsyS\" sits at 0x2203ff18", v == 0x53797349u);
    ram_read(&m, 0x2203ff1cu, 4, &v);
    check("bootinfo: 0x2203ff1c points at SysInfo", v == 0x2203fe00u);

    /* The three windows the flat run of 2026-12-10 showed the guest reaching
     * that the machine did not serve: the display pipeline, the audio
     * transmitter and the watchdog. Each answers as a register file, so a
     * write reads back instead of becoming a silent zero. */
    {
        uint32_t out = 0;

        check("disp: a layer descriptor writes and reads back",
              bus_write(&m, DISP_BASE + 0x58, 4, 0x08900000u) == 0 &&
              bus_read(&m, DISP_BASE + 0x58, 4, &out) == 0 &&
              out == 0x08900000u);
        check("i2s0: the control register reads back with TX ready",
              bus_write(&m, I2S0_BASE, 4, 0x00000001u) == 0 &&
              bus_read(&m, I2S0_BASE, 4, &out) == 0 && (out & ~2u) == 1u && (out & 2u));
        check("wdt: the reset control register reads back",
              bus_write(&m, WDT_BASE, 4, 0x00100000u) == 0 &&
              bus_read(&m, WDT_BASE, 4, &out) == 0 && out == 0x00100000u);
        m.usb_host = 1;
        m.insn = usb_insert_after;
        m.batt_state = 'f';
        check("pmu: the full cell reports BAT_FULL on USB",
              pmu_read(&m, PMU_MBCS2) == 0x2au &&
              pmu_read(&m, PMU_MBCS3) == 0xe0u);
        m.batt_state = 'c';
        check("pmu: the charging cell reports USB fast charge",
              pmu_read(&m, PMU_MBCS2) == 0x23u &&
              pmu_read(&m, PMU_MBCS3) == 0xd0u);
        m.batt_state = 'r';
        check("pmu: external resting reports HALT",
              pmu_read(&m, PMU_MBCS2) == 0x2bu &&
              pmu_read(&m, PMU_MBCS3) == 0xc0u);
        m.usb_host = 0;
        check("pmu: battery power reports PLAY",
              pmu_read(&m, PMU_MBCS2) == 0x00u &&
              pmu_read(&m, PMU_MBCS3) == 0xc0u);
        m.batt_pct = 80;
        pmu_write(&m, PMU_ADCC1, 0x11u);
        check("pmu: ADC channel 1 follows the cell curve",
              m.pmu[PMU_ADCS1] == (uint8_t)((847u >> 2) & 0xffu) &&
              m.pmu[PMU_ADCS3] == (uint8_t)(0x80u | (847u & 3u)));
        m.batt_state = 'c';
    }

    /* The data abort: an unserved access with the MMU on must raise the fault
     * the core would raise, with DFAR naming the address and DFSR saying
     * section translation fault (bit 11 for a write). With the MMU off there
     * is no table to fault on, so the access must stay silent. */
    {
        uint32_t saw_sctlr = m.cp15.sctlr;
        uint32_t ignored = 0;

        m.abort.pending = 0;
        m.abort.taken = 0;
        m.abort.far = 0;
        m.abort.fsr = 0;
        setenv("VPOD_ABORT", "1", 1);
        m.cp15.sctlr = saw_sctlr & ~1u;
        (void)bus_write(&m, 0x3f000000u, 4, 0x1234u);
        check("abort: no MMU, an unserved write raises nothing",
              m.abort.pending == 0);
        m.cp15.sctlr = saw_sctlr | 1u;
        m.nunknown = 0;
        (void)bus_read(&m, 0x3f000004u, 4, &ignored);
        check("abort: an unserved read latches one pending abort",
              m.abort.pending == 1);
        check("abort: DFAR names the address the instruction asked for",
              m.abort.far == 0x3f000004u);
        check("abort: DFSR is a section translation fault, not a write",
              m.abort.fsr == 0x00000005u);
        m.abort.pending = 0;
        (void)bus_write(&m, 0x3f000008u, 4, 1u);
        check("abort: a write sets bit 11 in DFSR",
              m.abort.pending == 1 && m.abort.fsr == 0x00000805u &&
              m.abort.far == 0x3f000008u);
        m.abort.pending = 0;
        m.cp15.sctlr = saw_sctlr;
        unsetenv("VPOD_ABORT");
    }

    /* The unserved trace must count a read taken through the same bus entry the
     * guest uses. Until this increment is seen, a zero from that trace cannot
     * be told apart from a trace that never fired. */
    {
        uint32_t ignored = 0;
        unsigned before = g_unserved_n;

        (void)bus_read(&m, 0x5f000000u, 4, &ignored);
        check("unserved trace: a read with no window increments the counter",
              g_unserved_n == before + 1);
    }

    printf("selftest: %s (%d failed)\n", self_fail ? "FAIL" : "PASS", self_fail);
    /* The media strap: a machine with a drive attached must answer the mount
     * decision's pin as present, and one without as absent. */
    bus_read(&m, GPIO_BASE + GPIO_MEDIA_ADDR, 4, &v);
    check("gpio: media-present follows the drive",
          ((v >> GPIO_MEDIA_BIT) & 1u) == (m.disk >= 0 ? 1u : 0u));

    /* The panel: a 2x2 window driven through the same command and data ports
     * the retail driver uses must land in the image and complete a frame.
     * The status ports are checked with it, because a busy bit that never
     * clears is what stopped the guest from sending a pixel at all. */
    {
        unsigned frames = m.panel.frames;
        uint32_t st = 0;
        static const uint8_t win[4] = { 0, 0, 0, 1 };   /* 0..1, twice */
        int i;

        panel_reset(&m);
        bus_write(&m, LCD_BASE + 0x04, 1, 0x2au);
        for (i = 0; i < 4; i++) {
            bus_write(&m, LCD_BASE + 0x40, 1, win[i]);
        }
        bus_write(&m, LCD_BASE + 0x04, 1, 0x2bu);
        for (i = 0; i < 4; i++) {
            bus_write(&m, LCD_BASE + 0x40, 1, win[i]);
        }
        bus_write(&m, LCD_BASE + 0x04, 1, 0x2cu);
        bus_write(&m, LCD_BASE + 0x40, 2, 0xf800u);
        bus_write(&m, LCD_BASE + 0x44, 2, 0x07e0u);
        bus_write(&m, LCD_BASE + 0x40, 2, 0x001fu);
        bus_write(&m, LCD_BASE + 0x44, 2, 0xffffu);
        check("panel: a written window lands in the image",
              m.panel.fb[0] == 0xf800u && m.panel.fb[1] == 0x07e0u &&
              m.panel.fb[PANEL_W] == 0x001fu &&
              m.panel.fb[PANEL_W + 1] == 0xffffu);
        check("panel: a full window completes one frame",
              m.panel.frames == frames + 1 && m.panel.lit == 4);
        check("panel: status reads 0x0106 (idle, write FIFO clear)",
              bus_read(&m, LCD_BASE + 0x1c, 4, &st) == 0 && st == 0x0106u);
        check("panel: frame-transfer status low bits read zero",
              bus_read(&m, LCD_BASE + 0x8c, 4, &st) == 0 && (st & 3u) == 0);
        panel_reset(&m);
    }

    /* USB: the OTG core's device path, driven the way the guest's stack drives
     * it -- a setup packet reaching guest memory through the core's DMA, its
     * completion appearing in DOEPINT/DAINT/GINTSTS, and the summary bit
     * dropping when the guest acknowledges it. */
    {
        uint8_t setup[8] = { 0x80, 6, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00 };
        uint32_t dma_buf = DRAM_BASE;

        dwc2_reset();
        dwc2_set_dma(otg_dma);
        dwc2_host_connect(1);
        /* A wire is not a device. The machine carries the Classic's own
         * mass-storage function (usb_classic.c), but a host on the port only
         * sees a device once the guest's stack claims the core and arms the
         * control endpoint: the function is what the firmware declares, not
         * something the model may put on the bus on its own. A guest that
         * never starts its stack (a retail body parked in its kernel) therefore
         * presents nothing, and the port's answer for it is the daemon's disk
         * mode with the guest's identity, not a device the guest never
         * declared. */
        check("usb: a connected core with no guest claim is not a device on the bus",
              !dwc2_device_attached() && !dwc2_guest_claimed());
        dwc2_mem_write(0x814, 9, 4);             /* DOEPMSK */
        v = 0;
        dwc2_mem_read(0x810, &v);
        check("usb: the endpoint masks sit at the core's own offsets",
              v == 0 && (dwc2_mem_read(0x814, &v), v) == 9);
        dwc2_mem_write(0x008, 0x2b, 4);          /* GAHBCFG: DMA on */
        dwc2_mem_write(0x810, 9, 4);             /* DIEPMSK: IN completions */
        dwc2_mem_write(0x81c, 0xffffffffu, 4);   /* DAINTMSK */
        dwc2_mem_write(0xb14, dma_buf, 4);       /* DOEPDMA */
        dwc2_mem_write(0xb10, 0x20080040u, 4);   /* 1 setup packet, 64 bytes */
        dwc2_mem_write(0xb00, 0x88000000u, 4);   /* EPENA */
        check("usb: the guest arming its control endpoint claims the core",
              dwc2_guest_claimed() && dwc2_device_attached());
        dwc2_host_send_setup(setup);
        check("usb: the setup packet is handed to the guest's own buffer",
              dwc2_setups_delivered() == 1 &&
              dwc2_last_setup_dma() == dma_buf);
        dwc2_mem_read(0x818, &v);
        check("usb: DAINT names the OUT endpoint whose setup completed",
              v == 0x10000u);
        dwc2_mem_read(0x014, &v);
        check("usb: GINTSTS raises OEPINT for that completion",
              (v & 0x00080000u) != 0);
        dwc2_mem_write(0xb08, 8, 4);             /* ack the setup completion */
        dwc2_mem_read(0x014, &v);
        check("usb: OEPINT is a level, so the ack drops it",
              (v & 0x00080000u) == 0);
        /* The endpoint-0 buffer a driver hands to the core is allocated in the
         * uncached mirror; if that mirror is not the same DRAM, every setup
         * the core delivers is read back as zeroes. */
        bus_write(&m, DRAM_ALIAS + 0x4000, 4, 0x5a5a5a5au);
        bus_read(&m, DRAM_BASE + 0x4000, 4, &v);
        check("dram: the uncached mirror at 0x48000000 is the same bytes",
              v == 0x5a5a5a5au);
        bus_write(&m, DRAM_BASE + 0x4000, 4, 0);

        /* The setup stage is not an endpoint transfer: a driver that shuts ep0
         * down between transfers still receives the next setup. */
        dwc2_mem_write(0xb00, 0x0c000000u, 4);   /* SNAK|CNAK, no EPENA */
        dwc2_host_send_setup(setup);
        check("usb: a setup reaches the guest with its control endpoint shut",
              dwc2_setups_delivered() == 2);

        /* The data stage: the core reads the bytes the guest left in the
         * buffer its DMA address names, and the host takes those bytes. */
        bus_write(&m, DRAM_BASE + 0x2000, 4, 0x44434241u);
        dwc2_mem_write(0x914, DRAM_BASE + 0x2000, 4);    /* DIEPDMA */
        dwc2_mem_write(0x910, 0x00080004u, 4);           /* 1 packet, 4 bytes */
        dwc2_mem_write(0x900, 0x8c000000u, 4);           /* EPENA */
        {
            uint8_t in[8];
            uint32_t n = 0;

            memset(in, 0, sizeof in);
            dwc2_host_in_take(0, in, sizeof in, &n);
            check("usb: the host reads the guest's own buffer back out",
                  n == 4 && in[0] == 'A' && in[3] == 'D');
            dwc2_mem_read(0x014, &v);
            check("usb: the IN completion reaches the guest as IEPINT",
                  (v & 0x00040000u) != 0);
            dwc2_mem_write(0x908, 1, 4);                 /* ack XFERCOMP */
            dwc2_mem_read(0x014, &v);
            check("usb: the interrupt line drops with the endpoint acked",
                  (v & 0x00040000u) == 0);
        }

        /* A stall is the stack refusing a request, which the host must read as
         * an answer; the next setup clears it. */
        dwc2_mem_write(0x900, 0x0c200000u, 4);           /* SNAK|CNAK|STALL */
        check("usb: a stall on the control endpoint is visible to the host",
              dwc2_host_stalled(0));
        dwc2_host_send_setup(setup);
        check("usb: a new setup clears that stall",
              !dwc2_host_stalled(0));
        /* The core's description words have to describe a core its driver can
         * use. Dedicated transmit FIFOs are a count, and a count of zero is a
         * core that cannot exist: the driver divides its FIFO memory into them,
         * so zero leaves every IN endpoint unconfigured and the class driver
         * disables itself. Three of them is what the target's own FIFO plan
         * (0x360 receive, 0x40 non-periodic, 3 x 0x180 in 0x820 words) leaves. */
        dwc2_mem_read(0x050, &v);                 /* GHWCFG4 */
        check("usb: the core reports dedicated transmit FIFOs",
              (v & (1u << 25)) != 0 && ((v >> 26) & 0xf) == 3);

        /* A bulk IN transfer is finished by the host's token that takes its
         * last byte: the core subtracts what left from DIEPTSIZ, raises
         * XFERCOMP and disables the endpoint. A core that only fills the FIFO
         * leaves the guest's driver waiting for a completion for ever. */
        bus_write(&m, DRAM_BASE + 0x3000, 4, 0x44434241u);
        dwc2_mem_write(0x934, DRAM_BASE + 0x3000, 4);   /* DIEPDMA1 */
        dwc2_mem_write(0x930, 4, 4);                    /* DIEPTSIZ1: 4 bytes */
        dwc2_mem_write(0x920, 0x8c000000u, 4);          /* DIEPCTL1: EPENA */
        {
            uint8_t in[8];
            uint32_t n = 0;

            memset(in, 0, sizeof in);
            dwc2_host_bulk_in(1, in, sizeof in, &n);
            dwc2_mem_read(0x928, &v);                    /* DIEPINT1 */
            check("usb: a bulk IN completes when the host takes its last byte",
                  n == 4 && in[0] == 'A' && (v & 1u) != 0);
            dwc2_mem_write(0x928, 1, 4);                 /* ack XFERCOMP */
        }
        /* A transfer bigger than one packet is served packet by packet: the
         * core sends one packet per IN token, keeps the remainder in DIEPTSIZ
         * and completes only when the last byte has left. Rewriting DIEPTSIZ
         * to a single packet told a guest its 1024-byte read was finished after
         * 512 bytes, which truncates a bulk read on the wire and is invisible
         * to a command that only checks the block count. */
        {
            uint8_t src[1024];
            uint8_t first[512], second[512];
            uint32_t n1 = 0, n2 = 0, ts = 0, i;

            for (i = 0; i < 1024u; i++)
                src[i] = (uint8_t)(i * 7u + 1u);
            for (i = 0; i < 1024u; i += 4)
                bus_write(&m, DRAM_BASE + 0x4000 + i, 4,
                          (uint32_t)src[i] | ((uint32_t)src[i + 1] << 8) |
                          ((uint32_t)src[i + 2] << 16) |
                          ((uint32_t)src[i + 3] << 24));
            dwc2_mem_write(0x934, DRAM_BASE + 0x4000, 4);  /* DIEPDMA1 */
            dwc2_mem_write(0x930, 1024, 4);                /* DIEPTSIZ1: 1024 */
            dwc2_mem_write(0x920, 0x8c000000u, 4);         /* DIEPCTL1: EPENA */
            dwc2_host_bulk_in(1, first, sizeof first, &n1);
            dwc2_mem_read(0x928, &v);                      /* DIEPINT1 */
            dwc2_mem_read(0x930, &ts);                     /* DIEPTSIZ1 */
            check("usb: a 1024-byte IN sends one packet and keeps its size",
                  n1 == 512 && memcmp(first, src, 512) == 0 &&
                  (v & 1u) == 0 && (ts & 0x7ffffu) == 512u);
            dwc2_host_bulk_in(1, second, sizeof second, &n2);
            dwc2_mem_read(0x928, &v);
            check("usb: the rest follows and the transfer completes on its last byte",
                  n2 == 512 && memcmp(second, src + 512, 512) == 0 &&
                  (v & 1u) != 0);
            dwc2_mem_write(0x928, 1, 4);
        }
        /* A zero-length transfer needs no bytes on the bus, so the core
         * completes it as soon as the endpoint is enabled; without that the
         * device that queued an empty reply waits for ever and the status block
         * behind it never goes out. */
        dwc2_mem_write(0x930, 0, 4);                    /* DIEPTSIZ1: no bytes */
        dwc2_mem_write(0x920, 0x8c000000u, 4);          /* DIEPCTL1: EPENA */
        dwc2_mem_read(0x928, &v);
        check("usb: a zero-length IN transfer completes when it is armed",
              (v & 1u) != 0);
        dwc2_mem_write(0x928, 1, 4);

        /* An OUT packet offered before the device armed the endpoint is NAKed
         * and offered again; dropping it into the receive FIFO would hide it
         * from a DMA-mode driver that never reads that FIFO. */
        {
            uint8_t cbw[31];

            memset(cbw, 0, sizeof cbw);
            check("usb: an OUT packet to an unarmed endpoint is NAKed",
                  dwc2_host_bulk_out(2, cbw, sizeof cbw) == -1);
            dwc2_mem_write(0xb54, DRAM_BASE + 0x3400, 4);  /* DOEPDMA2 */
            dwc2_mem_write(0xb50, 31, 4);                  /* DOEPTSIZ2 */
            dwc2_mem_write(0xb40, 0x8c000000u, 4);         /* DOEPCTL2: EPENA */
            check("usb: the same packet is accepted once the guest arms it",
                  dwc2_host_bulk_out(2, cbw, sizeof cbw) == 1 &&
                  dwc2_device_out_dma(2) == DRAM_BASE + 0x3400);
        }
        /* A store instrument has to be calibrated before a zero from it means
         * anything: it must fire on an access that really happens, and stay
         * quiet outside its range. The routing is the part that was wrong once
         * -- with DRAM host-mapped the interpreter never calls the bus, so the
         * watch saw nothing and the zero looked like proof; the init now says
         * so and VPOD_NO_DIRECT=1 puts DRAM back on the bus. */
        {
            unsigned before = g_watch_hits[0];

            g_watch_addrs[0] = 0x08000018u;
            g_watch_ends[0] = 0x0800001cu;
            g_watch_count = 1;
            g_watch_on = 1;
            g_watch_n = 0;
            watch_trace(0x08000018u, 4, 0x1234u, 1);
            check("watch: a store to a watched word is counted",
                  g_watch_hits[0] == before + 1 && g_watch_n == 1);
            watch_trace(0x08000020u, 4, 0x1234u, 1);
            check("watch: a store outside the range is not counted",
                  g_watch_n == 1);
            g_watch_on = 0;
            g_watch_count = 0;
        }
        dwc2_mem_write(0x804, 2, 4);             /* soft disconnect */
        dwc2_mem_write(0x804, 0, 4);             /* connect */
        dwc2_mem_read(0x014, &v);
        check("usb: connecting makes the host drive a bus reset",
              (v & 0x1000u) != 0);
        dwc2_reset();
    }

    return self_fail ? 1 : 0;
}



/* --- main --------------------------------------------------------------- */

/* Where the guest's own mapping points. When the MMU is off this prints
 * nothing. When it is on, the windows this machine models are only being
 * exercised with the addresses the guest meant if their first-level
 * descriptors are identity sections; a descriptor of any other kind means
 * every access below the gate is at the wrong address and the run must not be
 * read as firmware behaviour. Each probe is the 1 MiB section the model cares
 * about: DRAM, NOR, IRAM0, and the peripheral windows the boot path reached. */
static void mmu_summary(void)
{
    static const uint32_t probes[] = {
        DRAM_BASE, NOR_BASE, IRAM0_BASE, LCD_BASE, 0x38100000u,
        ATA_BASE, VIC0_BASE, DMAC1_BASE, 0x39a00000u,
    };
    unsigned i;

    if (!(m.cp15.sctlr & 1u)) {
        return;
    }
    printf("vpod-classic: first-level descriptors, TTB 0x%08" PRIx32 ":\n",
           m.cp15.ttb);
    for (i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
        uint32_t desc = 0;
        uint32_t va = probes[i] & 0xfff00000u;

        if (ram_read(&m, m.cp15.ttb + (va >> 20) * 4u, 4, &desc) != 0) {
            printf("  0x%08" PRIx32 "  (no descriptor: TTB is not in memory)\n", va);
            continue;
        }
        switch (desc & 3u) {
        case 2:                 /* section: 1 MiB, physical base in bits 31:20 */
            printf("  0x%08" PRIx32 " -> section 0x%08" PRIx32 "%s\n", va,
                   desc & 0xfff00000u,
                   (desc & 0xfff00000u) == va ? " (identity)" : "");
            break;
        case 1:                 /* coarse page table: 4 KiB pages */
            printf("  0x%08" PRIx32 " -> coarse table 0x%08" PRIx32 "\n", va,
                   desc & 0xfffffc00u);
            break;
        default:
            printf("  0x%08" PRIx32 " -> fault (descriptor 0x%08" PRIx32 ")\n",
                   va, desc);
            break;
        }
    }
}

/* VPOD_TIMERS=1 prints the interrupt path at the end of a run. A guest parked
 * in a wait-for-interrupt loop looks the same whether a source this machine
 * never raises is missing, the guest stopped its own timer, or the core has
 * IRQs masked, and the three need different fixes. */
static void dump_irq_state(void)
{
    int i;

    if (!getenv("VPOD_TIMERS")) {
        return;
    }
    fprintf(stderr, "vpod: cpsr 0x%08" PRIx32 " I=%d F=%d\n",
            cur_cpu ? cur_cpu->cpsr : 0,
            cur_cpu ? (int)((cur_cpu->cpsr >> 7) & 1) : 0,
            cur_cpu ? (int)((cur_cpu->cpsr >> 6) & 1) : 0);
    fprintf(stderr, "vpod: vic0 raw 0x%08" PRIx32 " enable 0x%08" PRIx32
            " select 0x%08" PRIx32 "\n", m.raw[0], m.vic[0][0x10 / 4],
            m.vic[0][0x0C / 4]);
    fprintf(stderr, "vpod: vic1 raw 0x%08" PRIx32 " enable 0x%08" PRIx32 "\n",
            m.raw[1], m.vic[1][0x10 / 4]);
    for (i = 0; i < 8; i++) {
        fprintf(stderr, "vpod: timer%d con 0x%08" PRIx32 " cmd %" PRIu32
                " data0 %" PRIu32 " pre %" PRIu32 " cnt %" PRIu32 "\n", i,
                m.tim[i].con, m.tim[i].cmd, m.tim[i].data0,
                m.tim[i].pre & 0xff, m.tim[i].cnt);
    }
}

/* The ATA block's own interrupt contract, printed so a driver that arms it and
 * then waits can be told apart from one that never armed it: IRQSTAT is the
 * latch the source sets, IRQMASK decides whether it reaches VIC0 29, and
 * CONF is the register the power-up sequence writes last. */
static void ata_report(void)
{
    int i;

    /* The USB path's own end-to-end evidence: what the guest's stack did with
     * the cable, and what the host on the other end got back out of guest
     * memory. */
    printf("vpod-classic: usb host %u requests, %u descriptor bytes; core "
           "claimed %d, %u setups delivered, %u acked by the guest, host "
           "requests answered %u of %u\n", uh.requests, uh.bytes,
           dwc2_guest_claimed(), dwc2_setups_delivered(), dwc2_setups_acked(),
           uh.requests, uh.total);
    printf("vpod-classic: guest ata commands %u, usb window accesses %u, "
           "panel commands %u, pixel writes %u\n",
           m.ata_cmds, m.usb_hits, (unsigned)panel_cmds,
           (unsigned)panel_pixels);
    /* The I2C engine's own tally: bytes clocked and steps refused because one
     * was already in flight. A power-up that stalls on a timestamp read can
     * then be told from a controller that swallowed the driver's byte. */
    printf("vpod-classic: i2c bytes %u, steps refused while one was in flight %u\n",
           (unsigned)m.i2c_steps, (unsigned)m.i2c_refused);
    {
        /* The power-controller registers the guest actually reads, most polled
         * first: the cable state can only be reported from one it asks for. */
        unsigned k;
        int shown = 0;

        for (k = 0; k < 256 && shown < 8; k++) {
            unsigned best = 0, i;

            for (i = 1; i < 256; i++) {
                if (pmu_rc[i] > pmu_rc[best]) {
                    best = i;
                }
            }
            if (!pmu_rc[best]) {
                break;
            }
            printf("vpod-classic: pmu read 0x%02x x%u\n", best, pmu_rc[best]);
            pmu_rc[best] = 0;
            shown++;
        }
    }
    {
        int k;

        printf("vpod-classic: ata data words %u\n", m.ata_words);
        for (k = 0; k < 256; k++) {
            if (m.ata_cmd_hist[k]) {
                printf("vpod-classic: ata cmd 0x%02x x%u\n", k,
                       m.ata_cmd_hist[k]);
            }
        }
    }
    {
        unsigned k, matched = 0;

        for (k = 0; k < m.disk_witness_n; k++) {
            int i, at = -1;
            const uint8_t *want = m.disk_witness[k].bytes;

            for (i = 0; i + 512 <= (int)DRAM_SIZE && at < 0; i += 2) {
                if (memcmp(m.dram + i, want, 512) == 0) {
                    at = i;
                }
            }
            printf("vpod-classic: disk witness %u: cmd 0x%02" PRIx32
                   " lba %" PRIu32 " sectors %" PRIu32 " image bytes", k,
                   m.disk_witness[k].cmd, m.disk_witness[k].lba,
                   m.disk_witness[k].nsec);
            for (i = 0; i < 8; i++) {
                printf(" %02x", want[i]);
            }
            printf(" .. %02x%02x", want[510], want[511]);
            if (at >= 0) {
                matched++;
                printf(" -> guest dram 0x%08" PRIx32 " match\n",
                       DRAM_BASE + (uint32_t)at);
            } else {
                printf(" -> not in guest dram\n");
            }
        }
        if (m.disk_witness_n) {
            printf("vpod-classic: disk witness %u of %u read sectors verified "
                   "in guest memory\n", matched, m.disk_witness_n);
        }
        ata_flush_pending(&m);
        if (m.disk_live_ok || m.disk_live_bad) {
            printf("vpod-classic: disk live %" PRIu32 " of %" PRIu32
                   " sectors matched guest memory as they landed\n",
                   m.disk_live_ok, m.disk_live_ok + m.disk_live_bad);
        }
    }
    {
        /* The disk power-up waiter the boot spins on: reported so a run says
         * whether the guest left it released, not merely that some command
         * completed. */
        const uint32_t wa = 0x082b3754u;

        if (wa >= DRAM_BASE && wa + 4 <= DRAM_BASE + DRAM_SIZE) {
            uint32_t w = 0;

            memcpy(&w, m.dram + (wa - DRAM_BASE), 4);
            printf("vpod-classic: power-up waiter 0x%08" PRIx32 " = 0x%08"
                   PRIx32 "\n", wa, w);
        }
    }
    {
        /* VPOD_PEEK=addr[,addr...] prints guest words at the end of the run, so
         * a framework object (a registry head, a volume table entry) can be read
         * on a machine where no memory dump is possible. Debug only. */
        const char *peek = getenv("VPOD_PEEK");

        if (peek) {
            char buf[256];

            snprintf(buf, sizeof buf, "%s", peek);
            for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
                uint32_t a = (uint32_t)strtoul(tok, NULL, 0), w = 0;

                w = dbg_word(&m, a);
                printf("vpod-classic: peek 0x%08" PRIx32 " = 0x%08" PRIx32
                       "\n", a, w);
            }
        }
    }
    for (i = 0; i < store_hist_used; i++) {
        printf("vpod-classic: store hist 0x%08" PRIx32 " = 0x%08" PRIx32
               " x%u last pc 0x%08" PRIx32 "\n", store_hist[i].addr,
               store_hist[i].val, store_hist[i].n, store_hist[i].pc);
    }
    printf("vpod-classic: ata irqstat 0x%08" PRIx32 " irqmask 0x%08" PRIx32
           " conf 0x%08" PRIx32 " ctrl 0x%08" PRIx32 "\n",
           m.ata_reg[ATA_IRQSTAT / 4], m.ata_reg[ATA_IRQMASK / 4],
           m.ata_reg[0x18 / 4], m.ata_reg[ATA_CONTROL / 4]);
}

static void report(void)
{
    printf("vpod-classic: %" PRIu64 " instructions (%.1f M)\n",
           m.insn, (double)m.insn / 1e6);
    if (m.abort.taken) {
        printf("vpod-classic: data aborts taken %u, last DFAR 0x%08" PRIx32
               " DFSR 0x%08" PRIx32 "\n", m.abort.taken, m.abort.far,
               m.abort.fsr);
    }
    if (m.wfi_sleeps) {
        printf("vpod-classic: WFI sleeps %" PRIu64 ", idle cycles %" PRIu64
               " (cycles the core slept, not instructions)\n",
               m.wfi_sleeps, m.idle_cycles);
    }
    /* VPOD_DUMP_MEM=dir: write the guest's RAM out, so an IRAM dispatcher or a
     * handler the guest installed can be disassembled after the run instead of
     * guessed at. */
    if (getenv("VPOD_DUMP_MEM")) {
        const char *d = getenv("VPOD_DUMP_MEM");
        char p[256];
        FILE *f;

        snprintf(p, sizeof p, "%s/iram0.bin", d);
        if ((f = fopen(p, "wb")) != NULL) {
            fwrite(m.iram0, 1, IRAM_SIZE, f);
            fclose(f);
        }
        snprintf(p, sizeof p, "%s/iram1.bin", d);
        if ((f = fopen(p, "wb")) != NULL) {
            fwrite(m.iram1, 1, IRAM_SIZE, f);
            fclose(f);
        }
        snprintf(p, sizeof p, "%s/dram.bin", d);
        if ((f = fopen(p, "wb")) != NULL) {
            fwrite(m.dram, 1, DRAM_SIZE, f);
            fclose(f);
        }
    }
    {
        int i, n = 0;

        for (i = 0; i < 32; i++) {
            if (!m.line_irqs[i]) {
                continue;
            }
            printf("vpod-classic: IRQ line %d%s %" PRIu32 "\n", i,
                   n++ == 0 ? " (VIC0)" : "", m.line_irqs[i]);
        }
        /* VPOD_IRQ_MAP names the handler the guest installed on each VIC line.
         * A peripheral interrupt that is raised on a line whose handler is not
         * the driver waiting for it looks exactly like an interrupt that never
         * arrived, so the vector table has to be readable. */
        if (count_pc) {
            printf("vpod-classic: entries at pc 0x%08" PRIx32 " after %" PRIu64
                   ": %" PRIu64 "\n", count_pc, count_after, count_hits);
        }
        if (ev_used) {
            int i;

            for (i = 0; i < ev_used; i++) {
                printf("vpod-classic: event %c id 0x%02" PRIx32 " from 0x%08" PRIx32
                       " x%lu frame %08" PRIx32 " %08" PRIx32 " %08" PRIx32
                       " %08" PRIx32 "\n", ev_tab[i].kind, ev_tab[i].id,
                       ev_tab[i].caller, ev_tab[i].n, ev_tab[i].frame[0],
                       ev_tab[i].frame[1], ev_tab[i].frame[2], ev_tab[i].frame[3]);
            }
            if (ev_dropped) {
                printf("vpod-classic: event trace dropped %d pairs\n", ev_dropped);
            }
        }
        if (getenv("VPOD_IRQ_MAP") != NULL) {
            int w;

            for (w = 0; w < 2; w++) {
                for (i = 0; i < 32; i++) {
                    uint32_t v = m.vic[w][VIC_VECTADDR / 4 + i];

                    if (v != 0) {
                        printf("vpod-classic: vic%d line %2d vector 0x%08"
                               PRIx32 "\n", w, i, v);
                    }
                }
            }
        }
    }
    if (m.nunknown) {
        printf("vpod-classic: first unmapped access at instruction %" PRIu64 "\n",
               m.unmapped_insn);
    }
    /* Not a stop: this machine answers an unmapped read with 0, so an accessor
     * can null-check it and run on. Say where the budget ended either way, so
     * the two facts cannot be read as one. */
    printf("vpod-classic: budget ended at pc 0x%08" PRIx32 "\n", m.stop_pc);
    /* How many IRQs the core actually took. A second model of this device
     * reports thousands in the same window on the same image, so the count is
     * the first number that tells whether the two are running the same boot
     * path; it is reported whether or not the guest gets far. */
    printf("vpod-classic: IRQs taken %" PRIu64 "\n", m.irqs);
    /* Did the guest ever address the panel at all? A boot that never sends a
     * command is not the same failure as one that draws into a pipe we do not
     * capture, and the counts separate the two. */
    printf("vpod-classic: panel %" PRIu64 " commands, %" PRIu64 " pixel writes\n",
           panel_cmds, panel_pixels);
    {
        /* The region table as this run produced it: the memory the machine puts
         * behind the DRAM window, and the part of it the firmware actually
         * wrote. "Touched" is a read of the guest's own DRAM after the run, one
         * megabyte at a time: it is what the firmware used, not a claim about
         * what the machine offers. */
        uint32_t sz = DRAM_SIZE, mb, run_start = 0, nused = 0;
        int in_run = 0;

        printf("vpod-classic: dram %" PRIu32 " MiB at 0x%08" PRIx32
               ", alias 0x%08" PRIx32 ", uncached 0x%08" PRIx32
               "; iram 256 KiB at 0x%08" PRIx32 "\n",
               sz >> 20, DRAM_BASE, DRAM_ALIAS, DRAM_UNCACHED, IRAM0_BASE);
        for (mb = 0; mb < (sz >> 20); mb++) {
            const uint8_t *p = m.dram + (size_t)mb * (1u << 20);
            uint32_t i;
            int used = 0;

            for (i = 0; i < (1u << 20) && !used; i++) {
                used = p[i] != 0;
            }
            nused += (uint32_t)used;
            if (used && !in_run) {
                in_run = 1;
                run_start = mb;
            } else if (!used && in_run) {
                printf("vpod-classic: dram used 0x%08" PRIx32 "..0x%08" PRIx32
                       " (%" PRIu32 " MiB)\n",
                       DRAM_BASE + (run_start << 20),
                       DRAM_BASE + (mb << 20), mb - run_start);
                in_run = 0;
            }
        }
        if (in_run) {
            printf("vpod-classic: dram used 0x%08" PRIx32 "..0x%08" PRIx32
                   " (%" PRIu32 " MiB)\n", DRAM_BASE + (run_start << 20),
                   DRAM_BASE + sz, (sz >> 20) - run_start);
        }
        printf("vpod-classic: dram touched %" PRIu32 " of %" PRIu32 " MiB\n",
               nused, sz >> 20);
    }
    {
        int i, pass;
        /* The top-register loop below clears the counters it prints, so the
         * cable line takes its own copy first. Without this, a register that
         * happens to be the busiest in the run is reported as zero on the very
         * next line, which is how two runs of this machine at different
         * instruction budgets appeared to disagree about the cable. */
        uint32_t cab[6] = { pmu_rc[PMU_INT1], pmu_wc[PMU_INT1],
                            pmu_rc[PMU_OOCSTAT], pmu_wc[PMU_OOCSTAT],
                            pmu_rc[PMU_MBCS1], pmu_wc[PMU_MBCS1] };

        /* Which PMU registers the boot actually polls, most first. */
        for (pass = 0; pass < 8; pass++) {
            int best = -1;
            uint32_t bestn = 0;

            for (i = 0; i < 256; i++) {
                if (pmu_rc[i] + pmu_wc[i] > bestn) {
                    bestn = pmu_rc[i] + pmu_wc[i];
                    best = i;
                }
            }
            if (best < 0) {
                break;
            }
            printf("vpod-classic: pmu 0x%02x %" PRIu32 " reads, %" PRIu32
                   " writes\n", best, pmu_rc[best], pmu_wc[best]);
            pmu_rc[best] = pmu_wc[best] = 0;
        }
        /* The three registers that carry this machine's cable report (INT1,
         * OOCSTAT, MBCS1). A boot that never reads one of them is not being
         * refused by this device, and the count is what separates a power task
         * that never asked from one that asked and got "no cable". */
        printf("vpod-classic: cable int1 0x02 %" PRIu32 "/%" PRIu32
               ", oocstat 0x12 %" PRIu32 "/%" PRIu32
               ", mbcs1 0x4b %" PRIu32 "/%" PRIu32 " (reads/writes)\n",
               cab[0], cab[1], cab[2], cab[3], cab[4], cab[5]);
    }
    {
        int w, i, shown = 0;

        for (w = 0; w < 2; w++) {
            uint32_t en = m.vic[w][0x10 / 4];

            for (i = 0; i < 32; i++) {
                if ((en & (1u << i)) && !(raw_ever[w] & (1u << i))) {
                    if (!shown) {
                        printf("vpod-classic: enabled but never raised:");
                    }
                    printf(" vic%d.%d", w, i);
                    shown++;
                }
            }
        }
        if (shown) {
            printf("\n");
        }
        /* The other half of the same fact: what the machine did assert. A boot
         * that takes only the timer is a boot with no device event at all. */
        for (w = 0; w < 2; w++) {
            for (i = 0; i < 32; i++) {
                if (raw_n[w][i]) {
                    printf("vpod-classic: vic%d.%d raised %" PRIu32 " times\n",
                           w, i, raw_n[w][i]);
                }
            }
        }
    }
    {
        /* The external interrupt controller is a plain register file here, so
         * a line the guest enabled in it is a source this machine has to drive
         * by hand. Print every non-zero register it holds at the end: that is
         * the list of candidates. */
        int i2;

        for (i2 = 0; i2 < (int)(EIC_SIZE / 4); i2++) {
            struct reg *r = reg_slot(&m, EIC_BASE + (uint32_t)i2 * 4u, 1);

            if (r && r->val) {
                printf("vpod-classic: eic +0x%02x = %08" PRIx32 "\n",
                       i2 * 4, r->val);
            }
        }
    }
    {
        /* The four GPIO groups that feed VIC0 lines 0-3, as the guest left
         * them: a pin with an interrupt enabled and no status is a source the
         * guest armed and the machine never drove. Offsets are the group's
         * PCON (+0x00), INT enable (+0x0C) and INTSTAT (+0x10). */
        int g;

        for (g = 0; g < 4; g++) {
            struct reg *pc = reg_slot(&m, GPIO_BASE + (uint32_t)g * 0x20u + 0x00u, 1);
            struct reg *ie = reg_slot(&m, GPIO_BASE + (uint32_t)g * 0x20u + 0x0cu, 1);
            struct reg *st = reg_slot(&m, GPIO_BASE + (uint32_t)g * 0x20u + 0x10u, 1);

            printf("vpod-classic: gpio%d pcon %08" PRIx32 " int %08" PRIx32
                   " intstat %08" PRIx32 "\n", g, pc ? pc->val : 0,
                   ie ? ie->val : 0, st ? st->val : 0);
        }
    }
    {
        int i, n = 0, last = -1;

        for (i = 0; i < 4096; i++) {
            if (cov_page[i]) {
                n++;
                last = i;
            }
        }
        printf("vpod-classic: code coverage %d of 4096 pages (16 MiB window), highest 0x%08x\n",
               n, last < 0 ? 0 : 0x08000000 + last * 0x1000);
    }
    /* What the guest asked the core for. Translation base 0 with control bit 0
     * clear means it never enabled the MMU, which is what retail software
     * does and why this machine can model memory without a page walker. */
    printf("vpod-classic: CP15 SCTLR 0x%08" PRIx32 " TTB 0x%08" PRIx32
           " (MMU %s)\n", m.cp15.sctlr, m.cp15.ttb,
           (m.cp15.sctlr & 1u) ? "on" : "off");
    mmu_summary();
    if (m.stopped) {
        printf("vpod-classic: stopped: %s\n", m.stop_why);
    } else {
        printf("vpod-classic: still running\n");
    }
    if (m.noise > 32) {
        /* c->noise counts accesses, not distinct addresses: a guest walking
         * off a buffer produces a new address per iteration, and one that
         * reuses a block produces many accesses to it. */
        printf("vpod-classic: %d unmapped accesses (%d not printed)\n",
               m.noise, m.noise - 32);
    }
    if (dump_len) {
        uint32_t o;

        fprintf(stderr, "vpod: live memory 0x%08" PRIx32 "..0x%08" PRIx32
                " (little-endian words):\n", dump_addr, dump_addr + dump_len);
        for (o = 0; o < dump_len; o += 4) {
            uint32_t w = 0;

            if (ram_read(&m, dump_addr + o, 4, &w) != 0) {
                fprintf(stderr, "  %08" PRIx32 "  --------\n", dump_addr + o);
                continue;
            }
            fprintf(stderr, "  %08" PRIx32 "  %08" PRIx32 "\n",
                    dump_addr + o, w);
        }
    }
    if (m.svc_on) {
        int i;

        printf("vpod-classic: service map: %d region(s), one per address, width and direction:\n",
               m.nsvc);
        for (i = 0; i < m.nsvc; i++) {
            printf("  0x%08" PRIx32 "  %uB %s  %8" PRIu32 "  first pc 0x%08" PRIx32 "\n",
                   m.svc[i].addr, (unsigned)m.svc[i].width,
                   m.svc[i].write ? "write" : "read ", m.svc[i].count,
                   m.svc[i].pc);
        }
        if (m.svc_dropped) {
            printf("vpod-classic: %" PRIu32 " further regions not listed (table full)\n",
                   m.svc_dropped);
        }
    }
    if (m.ndevmap) {
        int i, pass;

        /* Two lists, because they answer different questions. Before the first
         * unmapped access is the machine's real gap: what it must have to get
         * further. After it, the guest is walking a bad pointer and the blocks
         * it names are noise. */
        for (pass = 1; pass >= 0; pass--) {
            int shown = 0;

            for (i = 0; i < m.ndevmap; i++) {
                if (m.devmap[i].before == pass) {
                    shown++;
                }
            }
            if (!shown) {
                continue;
            }
            printf("vpod-classic: unserviced blocks %s the first unmapped access (%d):\n",
                   pass ? "before" : "after", shown);
            for (i = 0; i < m.ndevmap; i++) {
                if (m.devmap[i].before != pass) {
                    continue;
                }
                printf("  0x%08" PRIx32 "  %6" PRIu32 " read  %6" PRIu32 " write  %6" PRIu32 " fetch  first at pc 0x%08" PRIx32 "\n",
                       m.devmap[i].block, m.devmap[i].reads, m.devmap[i].writes,
                       m.devmap[i].fetches, m.devmap[i].pc);
            }
        }
        if (m.devmap_dropped) {
            printf("vpod-classic: %" PRIu32 " further blocks not listed (table full)\n",
                   m.devmap_dropped);
        }
    }
    if (m.nunknown) {
        int i;

        printf("vpod-classic: first unmapped accesses:\n");
        for (i = 0; i < m.nunknown; i++) {
            printf("  0x%08" PRIx32 "\n", m.unknown[i]);
        }
    }
}

/* --- the USB presentation over this machine's own disk ------------------ */

/* The mass-storage function and the DWC2 core are shared with the player's
 * runner (dev_dwc2.c, usb_classic.c); they reach the disk through these five
 * hooks, so the volume a host reads here is the volume this machine's ATA model
 * serves. The sector size is the 4096 bytes the Classic's partition table
 * states, the same unit ata_load_sector() uses. */
/* The mass-storage function presents the drive's own logical sector size, so a
 * host's LBA is the same LBA the guest's ATA driver uses and the partition
 * table in the image reads correctly from both sides. */
uint32_t s5l8702_disk_block_bytes(void)
{
    return ATA_SECTOR;
}

uint64_t s5l8702_disk_blocks(void)
{
    return m.disk_size / ATA_SECTOR;
}

void s5l8702_disk_read(uint64_t lba, uint32_t n, void *buf)
{
    uint8_t *p = buf;
    uint32_t i;

    for (i = 0; i < n; i++) {
        off_t off = (off_t)(lba + i) * ATA_SECTOR;

        if (m.disk < 0 || (uint64_t)off + ATA_SECTOR > m.disk_size ||
            pread(m.disk, p + (size_t)i * ATA_SECTOR, ATA_SECTOR, off) !=
                (ssize_t)ATA_SECTOR) {
            memset(p + (size_t)i * ATA_SECTOR, 0, ATA_SECTOR);
        }
    }
}

void s5l8702_disk_write(uint64_t lba, uint32_t n, const void *buf)
{
    const uint8_t *p = buf;
    uint32_t i;

    for (i = 0; i < n; i++) {
        off_t off = (off_t)(lba + i) * ATA_SECTOR;

        if (m.disk < 0 || (uint64_t)off + ATA_SECTOR > m.disk_size) {
            continue;
        }
        if (pwrite(m.disk, p + (size_t)i * ATA_SECTOR, ATA_SECTOR, off) !=
            (ssize_t)ATA_SECTOR) {
            fprintf(stderr, "usb: write LBA %" PRIu64 ": %s\n",
                    (uint64_t)(lba + i), strerror(errno));
        }
    }
}

/* The serial number a host sees. It is the device's own stored identity, not a
 * property of the machine, so the capture supplies it through VPOD_SERIAL and
 * the default only keeps the string descriptor well formed. */
const char *s5l8702_serial(void)
{
    const char *s = getenv("PODIUM_SERIAL");
    if (s && *s) return s;
    s = getenv("VPOD_SERIAL");

    return (s && *s) ? s : "000000000000";
}

/* The USB serial string a host sees: a real unit reports its FireWire GUID
 * there. Like the serial it is stored identity, supplied through VPOD_GUID. */
const char *s5l8702_guid(void)
{
    const char *s = getenv("PODIUM_GUID");
    if (s && *s) return s;
    s = getenv("VPOD_GUID");

    return (s && *s) ? s : "0000000000000000";
}

/* Print one descriptor as hex, so a reader can check the bytes a host got. */
static void usb_hex(const char *label, const uint8_t *b, int n)
{
    int i;

    printf("%s", label);
    for (i = 0; i < n; i++) {
        printf("%s%02x", i ? " " : "", b[i]);
    }
    printf("\n");
}

/* Walk the core as a host would -- bus reset, descriptors, configuration, the
 * LUN's own capacity -- and print what came back, decoded. This is the same
 * dwc2_host_* contract the player's test uses, driven here against this
 * machine's disk so the Classic presentation is measured, not assumed. A LUN
 * whose first block is the volume's FAT32 boot sector is the proof that the
 * bytes a host reads come from the image this run was given. */
static int usb_host_report(void)
{
    static uint8_t buf[256];
    static uint8_t sec[4096];
    uint8_t lun = 0xff;
    int n;

    dwc2_reset();
    dwc2_set_dma(otg_dma);
    dwc2_host_connect(1);
    dwc2_host_bus_reset();

    n = dwc2_host_control(0x80, 6, 0x0100, 0, 18, NULL, 0, buf, 18);
    if (n != 18) {
        fprintf(stderr, "usb: no device descriptor (%d)\n", n);
        return 1;
    }
    usb_hex("usb: devdesc ", buf, 18);
    printf("usb: idVendor 0x%04x idProduct 0x%04x bcdDevice 0x%04x "
           "strings %u/%u/%u configs %u\n",
           buf[8] | buf[9] << 8, buf[10] | buf[11] << 8, buf[12] | buf[13] << 8,
           buf[14], buf[15], buf[16], buf[17]);

    dwc2_host_control(0x00, 5, 5, 0, 0, NULL, 0, NULL, 0);   /* SET_ADDRESS */

    n = dwc2_host_control(0x80, 6, 0x0200, 0, 32, NULL, 0, buf, 32);
    if (n != 32) {
        fprintf(stderr, "usb: no config descriptor (%d)\n", n);
        return 1;
    }
    usb_hex("usb: cfgdesc  ", buf, 32);
    printf("usb: bmAttributes 0x%02x bMaxPower %u mA interface %u class %u/%u/%u "
           "endpoints 0x%02x(%u B)/0x%02x(%u B)\n",
           buf[7], buf[8] * 2u, buf[9 + 2], buf[9 + 5], buf[9 + 6], buf[9 + 7],
           buf[20], buf[22] | buf[23] << 8, buf[27], buf[29] | buf[30] << 8);

    if (dwc2_host_control(0x00, 9, 1, 0, 0, NULL, 0, NULL, 0) != 0 ||
        !dwc2_host_configured()) {
        fprintf(stderr, "usb: SET_CONFIGURATION(1) refused\n");
        return 1;
    }
    if (dwc2_host_control(0xa1, 0xfe, 0, 0, 1, NULL, 0, &lun, 1) != 1) {
        fprintf(stderr, "usb: no Get Max LUN answer\n");
        return 1;
    }
    printf("usb: max LUN %u, %u-byte blocks, %u blocks\n",
           lun, usb_classic_block_bytes(), usb_classic_blocks());

    /* The LUN's blocks are the drive's own 512-byte logical sectors, so the
     * volume's start is read from the MBR in those units: the table is what the
     * guest's own driver follows, and a fixed LBA here would report a passing
     * tag for a volume the guest cannot find. The first partition whose first
     * block names a FAT32 volume is the one the guest will mount. */
    {
        static uint8_t mbr[512];
        uint32_t start = 0;
        int i;

        s5l8702_disk_read(0, 1, mbr);
        for (i = 0; i < 4 && !start; i++) {
            const uint8_t *e = mbr + 0x1be + i * 16;
            uint32_t at = e[8] | (uint32_t)e[9] << 8 | (uint32_t)e[10] << 16 |
                          (uint32_t)e[11] << 24;

            if (e[4] == 0 || e[4] == 0x05 || e[4] == 0x0f) {
                continue;
            }
            s5l8702_disk_read(at, 1, sec);
            if (memcmp(sec + 0x52, "FAT32", 5) == 0) {
                start = at;
            }
        }
        if (!start) {
            /* No partition names a FAT32 volume: say so instead of printing a
             * tag from a block the table never pointed at. */
            printf("usb: no FAT32 volume in the partition table\n");
            return 0;
        }
        usb_hex("usb: volume block", sec, 8);
        printf("usb: LBA %" PRIu32 " volume tag %.8s\n", start,
               (const char *)(sec + 0x52));
    }
    return 0;
}


/* --- the host on the port ---
 *
 * The guest's stack is the device; this is the PC on the other end of the
 * cable. A real host waits for the device, so each request goes out once and
 * its answer is collected whenever the guest's own interrupt handler and
 * driver produce it -- nothing is answered here on the guest's behalf. What
 * comes back is the guest's descriptor bytes out of the guest's own FIFO
 * writes, which is the evidence that an enumeration happened at all.
 */
/* --- the host's bulk side ---
 *
 * A configuration with a class 8 interface says the guest composed a
 * mass-storage function; a command block it executes says the function works.
 * After SET_CONFIGURATION the host therefore speaks USB bulk-only transport to
 * the endpoints the guest's own configuration names: 31-byte command blocks
 * out, the data stage and the 13-byte status block back. Everything on both
 * sides is the guest's: the CBW is executed by the guest's SCSI code, which
 * reaches its disk through its own ATA driver, and the block that comes back is
 * compared with the same block of the image this machine booted from. A host
 * that stopped at the descriptor would not have mounted anything.
 */
static void usb_host_bulk_step(struct classic *c)
{
    static const struct {
        const char *name;
        uint8_t op;
        int read10;
        int alloc_at;    /* CDB byte that carries the allocation length, 0 = none */
        uint32_t len;
    } bcmd[] = {
        { "READ CAPACITY(10)", 0x25, 0, 8, 8 },
        { "INQUIRY",           0x12, 0, 4, 36 },
        { "READ(10) block 0",  0x28, 1, 0, 512 },
    };
    const unsigned ncmd = (unsigned)(sizeof bcmd / sizeof bcmd[0]);
    uint8_t cbw[31];
    uint32_t n = 0;

    if (!uh.ms_ok) {
        printf("vpod-classic: usb host: no mass-storage interface in the "
               "guest's configuration, so there is nothing to mount\n");
        uh.done = 1;
        return;
    }
    if (uh.b_cmd >= (int)ncmd) {
        if (uh.bulk_match) {
            printf("vpod-classic: usb host: block 0 read through the guest's "
                   "own SCSI path matches the image, 512 of 512 bytes\n");
        } else {
            printf("vpod-classic: usb host: block 0 read through the guest "
                   "differs from the image\n");
        }
        uh.done = 1;
        return;
    }
    if (uh.b_state == 0) {
        uint32_t len = bcmd[uh.b_cmd].len;

        if (bcmd[uh.b_cmd].read10 && uh.blk_len) {
            /* One block of what the guest says a block is. */
            len = uh.blk_len;
        }
        memset(cbw, 0, sizeof cbw);
        cbw[0] = 0x55; cbw[1] = 0x53; cbw[2] = 0x42; cbw[3] = 0x43;  /* USBC */
        cbw[4] = (uint8_t)(0x40u + (unsigned)uh.b_cmd);
        cbw[8]  = (uint8_t)len;
        cbw[9]  = (uint8_t)(len >> 8);
        cbw[10] = (uint8_t)(len >> 16);
        cbw[11] = (uint8_t)(len >> 24);
        cbw[12] = 0x80;                       /* data stage is device to host */
        cbw[13] = 0;                          /* LUN 0 */
        cbw[14] = 10;                         /* CBWCB length */
        cbw[15] = bcmd[uh.b_cmd].op;
        if (bcmd[uh.b_cmd].alloc_at) {
            /* The guest caps the data stage at the CDB's allocation length -- a
             * zero there is a request for zero bytes, which it answers with an
             * empty data stage (INQUIRY: byte 4, READ CAPACITY: byte 8). */
            cbw[15 + bcmd[uh.b_cmd].alloc_at] = (uint8_t)bcmd[uh.b_cmd].len;
        }
        if (bcmd[uh.b_cmd].read10) {
            /* READ(10): LBA 0 in bytes 2-5, one block in bytes 7-8, all of it
             * big-endian, which is what the SCSI code on the other end reads. */
            cbw[22] = 0;
            cbw[23] = 1;
        }
        /* The device must have armed a fresh receive buffer since the last
         * command: a command block offered into the buffer of the transfer that
         * has just finished is a command the device is not yet listening for. */
        if (dwc2_device_out_arms((uint8_t)uh.ms_ep_out) == uh.b_arms) {
            if (++uh.b_wait > 400000) {
                printf("vpod-classic: usb host: %s -> the guest never armed "
                       "another command buffer\n", bcmd[uh.b_cmd].name);
                uh.done = 1;
            }
            return;
        }
        uh.b_arms = dwc2_device_out_arms((uint8_t)uh.ms_ep_out);
        if (getenv("VPOD_USB_BULK_TRACE")) {
            fprintf(stderr, "bulk: %s into guest buffer 0x%08x (arm %u)\n",
                    bcmd[uh.b_cmd].name,
                    dwc2_device_out_dma((uint8_t)uh.ms_ep_out), uh.b_arms);
        }
        n = (uint32_t)dwc2_host_bulk_out((uint8_t)uh.ms_ep_out, cbw,
                                         sizeof cbw);
        if (n == 0) {
            printf("vpod-classic: usb host: %s -> the guest stalled the command "
                   "block\n", bcmd[uh.b_cmd].name);
            uh.done = 1;
            return;
        }
        if (n == (uint32_t)-1) {
            /* NAK: the guest has not armed the endpoint for the next command
             * yet, so the host keeps its packet and offers it again. */
            if (++uh.b_wait > 400000) {
                printf("vpod-classic: usb host: %s -> the guest never accepted "
                       "the command block\n", bcmd[uh.b_cmd].name);
                uh.done = 1;
            }
            return;
        }
        uh.b_state = 1;
        uh.b_got = 0;
        uh.b_need = (uint16_t)len;
        uh.b_wait = 0;
        return;
    }
    if (uh.b_state == 1) {
        dwc2_host_bulk_in((uint8_t)uh.ms_ep_in, uh.b_in + uh.b_got,
                          (uint32_t)uh.b_need - uh.b_got, &n);
        if (n) {
            uh.b_got += n;
            uh.bulk_bytes += n;
            uh.b_wait = 0;
        }
        if (uh.b_got >= uh.b_need) {
            printf("vpod-classic: usb host: %s -> %u bytes from the guest: "
                   "%02x %02x %02x %02x %02x %02x %02x %02x ...\n",
                   bcmd[uh.b_cmd].name, (unsigned)uh.b_got, uh.b_in[0],
                   uh.b_in[1], uh.b_in[2], uh.b_in[3], uh.b_in[4], uh.b_in[5],
                   uh.b_in[6], uh.b_in[7]);
            if (uh.b_cmd == 0) {
                /* READ CAPACITY: last LBA in bytes 0-3, block length in 4-7,
                 * both big-endian. A length the host cannot hold, or one the
                 * guest does not describe, leaves the 512-byte default. */
                uint32_t bl = ((uint32_t)uh.b_in[4] << 24) |
                              ((uint32_t)uh.b_in[5] << 16) |
                              ((uint32_t)uh.b_in[6] << 8) |
                              (uint32_t)uh.b_in[7];

                uh.blk_len = (bl >= 512u && bl <= (uint32_t)sizeof uh.b_in)
                             ? bl : 512u;
                printf("vpod-classic: usb host: the guest declares %u-byte "
                       "blocks, so the read asks for one of those\n",
                       (unsigned)uh.blk_len);
            }
            if (uh.b_cmd == (int)ncmd - 1) {
                static uint8_t ref[512];

                s5l8702_disk_read(0, 1, ref);
                uh.bulk_match = uh.b_got >= 512 && memcmp(ref, uh.b_in, 512) == 0;
            }
            if (uh.b_in[0] == 0x55 && uh.b_in[1] == 0x53 &&
                uh.b_in[2] == 0x42 && uh.b_in[3] == 0x53 &&
                uh.b_got < 13) {
                /* The guest answered the data phase with its status block: a
                 * phase error, and the status byte says why. Read the rest of
                 * the block so the report names the reason, not the symptom. */
                uint32_t rest = 0;

                dwc2_host_bulk_in((uint8_t)uh.ms_ep_in, uh.b_in + uh.b_got,
                                  (uint32_t)(13 - (int)uh.b_got), &rest);
                uh.b_got += rest;
                if (uh.b_got >= 13)
                    printf("vpod-classic: usb host: %s -> the guest sent no "
                           "data and refused it: status %u, residue %u\n",
                           bcmd[uh.b_cmd].name, uh.b_in[12],
                           (unsigned)(uh.b_in[8] | (unsigned)uh.b_in[9] << 8 |
                                      (unsigned)uh.b_in[10] << 16 |
                                      (unsigned)uh.b_in[11] << 24));
            }
            uh.b_state = 2;
            uh.b_got = 0;
            uh.b_wait = 0;
            return;
        }
        if (++uh.b_wait > 400000) {
            printf("vpod-classic: usb host: %s -> the data stage never came "
                   "(%u of %u bytes)\n", bcmd[uh.b_cmd].name,
                   (unsigned)uh.b_got, (unsigned)uh.b_need);
            uh.done = 1;
        }
        return;
    }
    /* The status stage: 13 bytes, and the only place the guest says whether it
     * executed the command at all. */
    n = 0;
    dwc2_host_bulk_in((uint8_t)uh.ms_ep_in, uh.b_in + uh.b_got, 13 - uh.b_got,
                      &n);
    if (n) {
        uh.b_got += n;
        uh.b_wait = 0;
    }
    if (uh.b_got >= 13) {
        const uint8_t *csw = uh.b_in;

        printf("vpod-classic: usb host: %s -> command status %u, residue %u\n",
               bcmd[uh.b_cmd].name, csw[12],
               (unsigned)(csw[8] | (unsigned)csw[9] << 8 |
                          (unsigned)csw[10] << 16 |
                          (unsigned)csw[11] << 24));
        uh.b_cmd++;
        uh.b_state = 0;
        uh.b_got = 0;
        uh.b_wait = 0;
        return;
    }
    if (++uh.b_wait > 400000) {
        printf("vpod-classic: usb host: %s -> no status block\n",
               bcmd[uh.b_cmd].name);
        uh.done = 1;
    }
}

/* What the guest's configuration says about its mass-storage function: the
 * interface with class 8, and the bulk endpoints that follow it. Reading this
 * from the guest's own bytes is the point -- the host is told nothing the
 * device did not declare. */
static void usb_host_read_config(void)
{
    unsigned i = 0;

    uh.ms_ok = 0;
    uh.ms_ep_in = uh.ms_ep_out = 1;
    /* The HID function is declared after the mass-storage one, and the scan
     * below returns when it finds that first interface; so the second
     * interface is read here, in its own pass. */
    for (i = 0; i + 2 <= uh.cfg_len;) {
        unsigned len = uh.cfg[i], type = uh.cfg[i + 1];
        unsigned j;

        if (len < 2 || i + len > uh.cfg_len) {
            break;
        }
        if (type == 4 && len >= 9 && uh.cfg[i + 5] == 3) {
            /* The interface's descriptors run until the next interface one;
             * a HID descriptor (type 0x21) sits between the interface and its
             * endpoint, so only type 0x05 entries are endpoint numbers. */
            for (j = i + len; j + 2 <= uh.cfg_len && uh.cfg[j + 1] != 4;
                 j += uh.cfg[j] ? uh.cfg[j] : 1u) {
                unsigned addr;

                if (uh.cfg[j + 1] != 5 || uh.cfg[j] < 7) {
                    continue;
                }
                addr = uh.cfg[j + 2];
                if (addr & 0x80) {
                    uh.hid_ep = (int)(addr & 0x0f);
                }
            }
            printf("vpod-classic: usb host: HID interface %u (class 3, subclass "
                   "%u, protocol %u), interrupt IN ep %d\n", uh.cfg[i + 2],
                   uh.cfg[i + 6], uh.cfg[i + 7], uh.hid_ep);
        }
        i += len;
    }
    i = 0;
    while (i + 2 <= uh.cfg_len) {
        unsigned len = uh.cfg[i], type = uh.cfg[i + 1];

        if (len < 2 || i + len > uh.cfg_len) {
            break;
        }
        if (type == 4 && len >= 9 && uh.cfg[i + 5] == 8) {
            unsigned j = i + len;

            uh.ms_ok = 1;
            while (j + 2 <= uh.cfg_len && uh.cfg[j + 1] == 5 && uh.cfg[j] >= 7) {
                unsigned addr = uh.cfg[j + 2];

                if (addr & 0x80) {
                    uh.ms_ep_in = (int)(addr & 0x0f);
                } else {
                    uh.ms_ep_out = (int)(addr & 0x0f);
                }
                j += uh.cfg[j];
            }
            printf("vpod-classic: usb host: mass-storage interface %u, "
                   "bNumInterfaces %u, bulk IN ep %d, bulk OUT ep %d\n",
                   uh.cfg[i + 2], uh.cfg[4], uh.ms_ep_in, uh.ms_ep_out);
            return;
        }
        i += len;
    }
    printf("vpod-classic: usb host: configuration %u bytes, no mass-storage "
           "interface in it\n", uh.cfg_len);
}

/* The guest's configuration can declare a HID boot keyboard beside its
 * mass-storage function, and nothing moves on that interface until a host
 * offers an IN token to its interrupt endpoint. This offers one per batch,
 * prints the report the guest queues, and stops after a fixed number of tokens
 * so a keyboard that never sends cannot poll for ever. */
#define HID_TOKENS 4000
static void usb_host_hid_step(void)
{
    uint8_t rep[64];
    uint32_t got = 0;

    if (uh.hid_ep <= 0 || uh.hid_tries >= HID_TOKENS) {
        return;
    }
    /* One SET_REPORT with an eight-byte LED report, offered the way a host
     * offers it: setup, then the payload, then the device's status stage. It
     * runs after the bulk session so a function that refuses the request (a
     * boot keyboard declares no output report) cannot disturb the disk. */
    if (uh.hid_state == 0) {
        static const uint8_t leds[8];        /* every indicator off */
        uint8_t setup[8] = { 0x21, 0x09, 0x00, 0x02, 1, 0, 8, 0 };

        dwc2_host_send_setup(setup);
        dwc2_host_send_out(0, leds, (uint32_t)sizeof leds);
        uh.hid_state = 1;
        uh.wait = 0;
        return;
    }
    if (uh.hid_state == 1) {
        if (dwc2_host_stalled(0)) {
            printf("vpod-classic: usb host: SET_REPORT(output, report 0) -> the "
                   "guest refused it (STALL), its report descriptor declares "
                   "no output report\n");
            dwc2_host_send_status();
        } else if (dwc2_host_in_ready(0)) {
            dwc2_host_in_take(0, uh.in, (uint32_t)sizeof uh.in, &got);
            printf("vpod-classic: usb host: SET_REPORT(output, report 0) -> the "
                   "guest accepted it (status stage)\n");
        } else if (++uh.wait > 20000) {
            printf("vpod-classic: usb host: SET_REPORT(output, report 0) -> "
                   "unanswered\n");
        } else {
            return;
        }
        uh.hid_state = 2;
        return;
    }
    dwc2_host_bulk_in((uint8_t)uh.hid_ep, rep, (uint32_t)sizeof rep, &got);
    if (got) {
        unsigned i, show = got < 16 ? got : 16;

        printf("vpod-classic: usb host: HID interrupt IN ep 0x%02x -> %u "
               "byte%s:", (unsigned)(0x80 | uh.hid_ep), (unsigned)got,
               got == 1 ? "" : "s");
        for (i = 0; i < show; i++) {
            printf(" %02x", rep[i]);
        }
        printf("%s\n", got > show ? " ..." : "");
        uh.hid_reports++;
    }
    if (++uh.hid_tries == HID_TOKENS) {
        printf("vpod-classic: usb host: HID interrupt IN: %u report%s in %d IN "
               "tokens\n", uh.hid_reports, uh.hid_reports == 1 ? "" : "s",
               HID_TOKENS);
    }
}

static void usb_host_step(struct classic *c)
{
    static const struct {
        uint8_t rt, req;
        uint16_t val, idx, len;
        const char *name;
    } rq[] = {
        { 0x80, 6, 0x0100, 0,  18, "GET_DESCRIPTOR(device)" },
        { 0x00, 5, 0x0001, 0,   0, "SET_ADDRESS(1)" },
        { 0x80, 6, 0x0100, 0,  18, "GET_DESCRIPTOR(device, addressed)" },
        { 0x80, 6, 0x0200, 0,   9, "GET_DESCRIPTOR(config, header)" },
        { 0x80, 6, 0x0200, 0, 255, "GET_DESCRIPTOR(config, all)" },
        { 0x80, 6, 0x0300, 0, 255, "GET_DESCRIPTOR(string 0)" },
        { 0x80, 6, 0x0301, 0x0409, 255, "GET_DESCRIPTOR(string 1)" },
        { 0x80, 6, 0x0302, 0x0409, 255, "GET_DESCRIPTOR(string 2)" },
        { 0x80, 2, 0x0000, 0,   2, "GET_STATUS(device)" },
        { 0x00, 9, 0x0001, 0,   0, "SET_CONFIGURATION(1)" },
        /* A host's first HID request. The guest's stack answers it, which is
         * what shows the function is live and not merely declared. */
        { 0x21, 0x0a, 0x0000, 1, 0, "SET_IDLE(interface 1)" },
    };
    const unsigned nrq = (unsigned)(sizeof rq / sizeof rq[0]);
    uint32_t got = 0;

    uh.total = nrq;

    if (!c->usb_host) {
        return;
    }
    /* The enumeration and the bulk session are over: what is left to exercise
     * is the function the guest declared beside mass storage. */
    if (uh.done) {
        usb_host_hid_step();
        return;
    }
    /* The core's interrupt line is level-driven by its own status: traffic the
     * host puts on the bus raises it without the guest having touched the core,
     * so it is re-evaluated here as well as on every guest access. */
    dwc2_irq_sync(c);
    /* Before the guest's stack has programmed its address there is no device
     * on the bus to talk to; a real host sees the same and keeps waiting. */
    if (!dwc2_device_attached()) {
        uh.wait = 0;
        uh.attach_insn = 0;
        return;
    }
    if (!uh.attach_insn) {
        char *d = getenv("VPOD_USB_DELAY");
        uh.attach_insn = c->insn + (d ? strtoull(d, NULL, 0) : 0);
    }
    if (c->insn < uh.attach_insn) {
        return;
    }
    if (uh.state >= (int)nrq) {
        if (!uh.said) {
            uh.said = 1;
            if (uh.have_dev) {
                printf("vpod-classic: usb host: guest enumerated 0x%04x:0x%04x, "
                       "%u requests, %u descriptor bytes from guest memory\n",
                       uh.dev[8] | (unsigned)uh.dev[9] << 8,
                       uh.dev[10] | (unsigned)uh.dev[11] << 8,
                       uh.requests, uh.bytes);
            } else {
                printf("vpod-classic: usb host: %u requests answered, no device "
                       "descriptor from the guest (%u bytes)\n",
                       uh.requests, uh.bytes);
            }
        }
        /* The port is configured: what a desktop does next is talk to the
         * function the device just declared. */
        usb_host_bulk_step(c);
        return;
    }
    if (!uh.issued) {
        uint8_t setup[8];

        setup[0] = rq[uh.state].rt;
        setup[1] = rq[uh.state].req;
        setup[2] = (uint8_t)rq[uh.state].val;
        setup[3] = (uint8_t)(rq[uh.state].val >> 8);
        setup[4] = (uint8_t)rq[uh.state].idx;
        setup[5] = (uint8_t)(rq[uh.state].idx >> 8);
        setup[6] = (uint8_t)rq[uh.state].len;
        setup[7] = (uint8_t)(rq[uh.state].len >> 8);
        dwc2_host_send_setup(setup);
        uh.issued = 1;
        uh.wait = 0;
        uh.got = 0;
        /* A host-to-device data stage follows the setup packet on the bus; the
         * device answers it with the status stage (an IN), not with data. */
        if (!(rq[uh.state].rt & 0x80) && rq[uh.state].len > 0) {
            static const uint8_t leds[8];   /* all indicators off */

            dwc2_host_send_out(0, leds, rq[uh.state].len);
            uh.out_data = 1;
        }
        return;
    }
    if (++uh.wait > 20000) {
        printf("vpod-classic: usb host: %s unanswered after %d batches "
               "(vic0 en 0x%08x raw 0x%08x, vic1 en 0x%08x raw 0x%08x)\n",
               rq[uh.state].name, uh.wait, c->vic[0][4], c->raw[0],
               c->vic[1][4], c->raw[1]);
        uh.done = 1;
        return;
    }
    /* A request with a data stage is answered only by bytes the guest itself
     * put in the FIFO or in the buffer its DMA address names. An enabled
     * endpoint with nothing in it is a device that has not replied yet, not a
     * zero-length reply; taking that as the answer moves the host on to the
     * next request while the guest is still preparing this one. */
    /* A stall is the guest's answer too: its stack refuses a request it does
     * not implement by setting STALL on the control endpoint, and a host ends
     * the request there instead of timing out. */
    if (dwc2_host_stalled(0)) {
        printf("vpod-classic: usb host: %s -> the guest refused it (STALL)\n",
               rq[uh.state].name);
        dwc2_host_send_status();
        uh.requests++;
        uh.state++;
        uh.issued = 0;
        return;
    }
    if (uh.out_data) {
        /* The device's status stage is a zero-length IN: taking it is what
         * retires a request whose data went the other way. */
        if (!dwc2_host_in_ready(0)) {
            return;
        }
        dwc2_host_in_take(0, uh.in, (uint32_t)sizeof uh.in, &got);
        printf("vpod-classic: usb host: %s -> the guest completed it%s\n",
               rq[uh.state].name, got ? " with data" : " (status stage)");
        uh.requests++;
        uh.state++;
        uh.issued = 0;
        uh.out_data = 0;
        return;
    }
    if (rq[uh.state].len > 0) {
        if (!dwc2_host_in_pending(0)) {
            return;
        }
    } else if (!dwc2_host_in_ready(0)) {
        return;
    }
    dwc2_host_in_take(0, uh.in + uh.got,
                      (uint32_t)sizeof uh.in - uh.got, &got);
    uh.got += got;
    /* A full-sized packet means the transfer has more packets behind it; a
     * short one is the end of the data stage. */
    if (got == DWC2_CTRL_MPS && uh.got < rq[uh.state].len) {
        return;
    }
    dwc2_host_send_status();
    if (uh.state == 0 && uh.got >= 18 && !uh.have_dev) {
        memcpy(uh.dev, uh.in, 18);
        uh.have_dev = 1;
    }
    /* The configuration the guest composed is kept as the guest wrote it: the
     * bulk side below reads its interface and endpoints from these bytes. */
    if (rq[uh.state].req == 6 && (rq[uh.state].val >> 8) == 2 && uh.got > 9) {
        uh.cfg_len = uh.got < sizeof uh.cfg ? uh.got : (unsigned)sizeof uh.cfg;
        memcpy(uh.cfg, uh.in, uh.cfg_len);
        usb_host_read_config();
    }
    {
        /* Up to 64 bytes, so a whole configuration descriptor is on the
         * record: the interface a guest declares after its first one (HID,
         * for instance) is inside that window and nowhere else. */
        unsigned i, show = uh.got < 64 ? uh.got : 64;

        printf("vpod-classic: usb host: %s -> %u byte%s from the guest:",
               rq[uh.state].name, uh.got, uh.got == 1 ? "" : "s");
        for (i = 0; i < show; i++) {
            printf(" %02x", uh.in[i]);
        }
        printf("%s\n", uh.got > show ? " ..." : "");
    }
    uh.requests++;
    uh.bytes += uh.got;
    uh.state++;
    uh.issued = 0;
}

/* The OTG core's internal DMA reads and writes guest DRAM through this: the
 * machine's own bus, one byte at a time, in the guest's address space. The
 * driver names the buffer in DIEPDMA/DOEPDMA and the core is what moves the
 * bytes, so this is the only place the two sides meet. */
static void otg_dma(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest)
{
    uint32_t i;

    if (getenv("VPOD_DMA_TRACE")) {
        fprintf(stderr, "usb dma %s 0x%08" PRIx32 " %" PRIu32 " bytes\n",
                to_guest ? "to guest" : "from guest", addr, len);
    }

    for (i = 0; i < len; i++) {
        if (to_guest) {
            bus_write(&m, addr + i, 1, (uint32_t)buf[i]);
        } else {
            uint32_t v = 0;

            /* bus_read answers 0 for a byte the bus decoded: anything else is
             * an address this machine does not serve, and the core reads a
             * zero there -- and says so, rather than inventing device bytes. */
            if (bus_read(&m, addr + i, 1, &v) == 0) {
                buf[i] = (uint8_t)v;
            } else {
                buf[i] = 0;
            }
        }
    }
}

int main(int argc, char **argv)
{
    const char *body = NULL, *disk = NULL;
    double seconds = 5.0;
    uint64_t max_insns = 0;
    int flat = 0;
    struct arm_cpu cpu;
    struct vcpu v;
    size_t len = 0;
    uint8_t *img;
    int i, selftest_only = 0, bootinfo = 0, usb_host = 0;

    memset(&m, 0, sizeof(m));
    /* The retailOS never enables the I2C byte interrupt itself: it
     * read-modify-writes whatever the block already holds, so an IICCON of
     * zero leaves the interrupt masked and the boot blocks on its first PMU
     * transfer for ever. The bootrom is what leaves 0x184 (CK_REG 4, ACK_GEN,
     * byte-transferred interrupt enabled) behind. */
    m.iiccon = 0x184;
    m.disk = -1;
    m.vic_latch[0] = m.vic_latch[1] = -1;
    watch_on = getenv("VPOD_WATCH") != NULL;
    /* Arm the unserved summary now, not on the first hit: a run that records
     * none must print "printed 0" so it cannot be read as a trace that never
     * ran. */
    if (getenv("VPOD_UNSERVED_TRACE")) {
        g_unserved_trace_on = 1;
        atexit(trace_summary);
    }
    if (getenv("VPOD_STORE_WATCH")) {
        char *copy = strdup(getenv("VPOD_STORE_WATCH"));
        char *tok = strtok(copy, ",");

        while (tok && store_watch_n < (int)(sizeof(store_watch) / sizeof(*store_watch))) {
            store_watch[store_watch_n++] = (uint32_t)strtoul(tok, NULL, 0);
            tok = strtok(NULL, ",");
        }
    }
    if (getenv("VPOD_BT")) {
        bt_pc = (uint32_t)strtoul(getenv("VPOD_BT"), NULL, 0);
    }
    if (getenv("VPOD_I2C_LINE")) {
        i2c_line_probe = (int)strtol(getenv("VPOD_I2C_LINE"), NULL, 0);
    }
    if (getenv("VPOD_USB_INSERT_AFTER")) {
        usb_insert_after = strtoull(getenv("VPOD_USB_INSERT_AFTER"), NULL, 0);
    }
    if (getenv("VPOD_SAMPLE")) {
        char *s = strdup(getenv("VPOD_SAMPLE"));
        char *at = strchr(s, '@');
        char *tok;

        if (at) {
            *at = 0;
            sample_after = strtoull(at + 1, NULL, 0);
        }
        for (tok = strtok(s, ","); tok && sample_used < SAMPLE_N;
             tok = strtok(NULL, ",")) {
            sample_pc[sample_used++] = (uint32_t)strtoul(tok, NULL, 0);
        }
        free(s);
    }
    if (getenv("VPOD_EVENT_TRACE")) {
        char *s = strdup(getenv("VPOD_EVENT_TRACE"));
        char *sep = strchr(s, ':');
        char *sep2 = NULL;

        if (sep) {
            sep2 = strchr(sep + 1, ':');
        }
        ev_wait_pc = (uint32_t)strtoul(s, NULL, 0);
        if (sep) {
            ev_signal_pc = (uint32_t)strtoul(sep + 1, NULL, 0);
        }
        if (sep2) {
            ev_after = strtoull(sep2 + 1, NULL, 0);
        }
        free(s);
    }
    if (getenv("VPOD_COUNT_PC")) {
        char *s = getenv("VPOD_COUNT_PC");
        char *sep = strchr(s, ':');

        count_pc = (uint32_t)strtoul(s, NULL, 0);
        if (sep) {
            count_after = strtoull(sep + 1, NULL, 0);
        }
    }
    if (getenv("VPOD_STORE_HIST")) {
        char *sep = strchr(getenv("VPOD_STORE_HIST"), ':');

        store_hist_addr = (uint32_t)strtoul(getenv("VPOD_STORE_HIST"), NULL, 0);
        store_hist_len = sep ? (uint32_t)strtoul(sep + 1, NULL, 0) : 4;
    }
    if (getenv("VPOD_STORE_RANGE")) {
        char *sep = strchr(getenv("VPOD_STORE_RANGE"), ':');

        store_range_addr = (uint32_t)strtoul(getenv("VPOD_STORE_RANGE"), NULL, 0);
        if (sep) {
            store_range_len = (uint32_t)strtoul(sep + 1, NULL, 0);
        }
    }
    if (getenv("VPOD_IRQ_POKE")) {
        const char *p = getenv("VPOD_IRQ_POKE");
        char *end;

        poke_line = (unsigned)strtoul(p, &end, 0);
        if (*end == ':') {
            poke_after = strtoull(end + 1, NULL, 0);
        }
    }
    if (getenv("VPOD_SERVICEMAP_AFTER")) {
        svc_after = strtoull(getenv("VPOD_SERVICEMAP_AFTER"), NULL, 0);
    }
    if (getenv("VPOD_PC_SAMPLE")) {
        pc_sample = strtoull(getenv("VPOD_PC_SAMPLE"), NULL, 0);
    }
    if (getenv("VPOD_DUMP")) {
        char *sep = strchr(getenv("VPOD_DUMP"), ':');

        dump_addr = (uint32_t)strtoul(getenv("VPOD_DUMP"), NULL, 0);
        if (sep) {
            dump_len = (uint32_t)strtoul(sep + 1, NULL, 0);
        }
    }

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--disk") && i + 1 < argc) {
            disk = argv[++i];
        } else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--max-insns") && i + 1 < argc) {
            max_insns = strtoull(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--trace")) {
            m.trace = 1;
        } else if (!strcmp(argv[i], "--devmap")) {
            m.devmap_on = 1;
        } else if (!strcmp(argv[i], "--dump")) {
            m.dump = 1;
        } else if (!strcmp(argv[i], "--bootinfo")) {
            bootinfo = 1;
        } else if (!strcmp(argv[i], "--servicemap")) {
            m.svc_on = 1;
        } else if (!strcmp(argv[i], "--flat")) {
            flat = 1;
        } else if (!strcmp(argv[i], "--selftest")) {
            selftest_only = 1;
        } else if (!strcmp(argv[i], "--usb-host")) {
            usb_host = 1;
        } else if (argv[i][0] != '-') {
            body = argv[i];
        } else {
            fprintf(stderr, "vpod: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (!body && !selftest_only && !usb_host) {
        fprintf(stderr, "usage: vpod-classic <body> [--disk img] "
                "[--seconds N] [--max-insns N] [--flat] [--bootinfo] "
                "[--servicemap] [--trace] [--dump] [--devmap]\n"
                "       vpod-classic --selftest [--disk img]\n"
                "       vpod-classic --usb-host --disk img\n"
                "environment: VPOD_NO_DIRECT=1 keeps guest RAM on the heap and\n"
                "       turns the direct memory path off, for an A/B of the two\n");
        return 2;
    }

    /* VPOD_NO_DIRECT=1 forces the heap path, so the fast and slow memory
     * paths can be measured against each other on one host. */
    int dram_direct = classic_map_dram(&m.dram);
    if (getenv("VPOD_NO_DIRECT"))
        dram_direct = 0;
    g_dram_direct = dram_direct;
    m.iram0 = calloc(1, IRAM_SIZE);
    m.iram1 = calloc(1, IRAM_SIZE);
    m.nor = calloc(1, KIB(1024));
    if (!m.dram || !m.iram0 || !m.iram1 || !m.nor) {
        fprintf(stderr, "vpod: out of memory\n");
        return 1;
    }
    if (getenv("VPOD_NOR_FF")) {
        memset(m.nor, 0xff, KIB(1024));
    }
    panel_reset(&m);
    dwc2_reset();
    dwc2_set_dma(otg_dma);
    if (getenv("VPOD_FRAMES")) {
        snprintf(m.panel.outdir, sizeof m.panel.outdir, "%s",
                 getenv("VPOD_FRAMES"));
    }
    m.pmu[PMU_GPIOSTAT] = 0x02;         /* hold switch off: input allowed */
    m.batt_pct = 80;
    m.batt_state = 'c';
    /* The ADC result registers hold the last conversion from reset: the power
     * manager starts a conversion and then reads 0x55..0x57 out of the
     * 23-byte class-2 supply burst (pointer 0x50..0x66) to learn the battery
     * rail, so a register file that answers zero there reports 0 V. Values are
     * the 10-bit result split the way the chip lays it out: ADCS1 holds bits
     * 9:2, ADCS2 is reserved, ADCS3 carries bits 1:0 in the low bits with the
     * conversion-done flag in bit 7 - which is why the power manager's own
     * polls of 0x57 see 0x80 when the result is ready. */
    {
        uint32_t adc = classic_adc_sample(&m, 1u);
        m.pmu[PMU_ADCS1] = (uint8_t)((adc >> 2) & 0xffu);
        m.pmu[PMU_ADCS2] = 0;
        m.pmu[PMU_ADCS3] = (uint8_t)(0x80u | (adc & 3u));
    }

    if (disk && (m.disk = open(disk, O_RDWR)) >= 0) {
        struct stat st;

        if (fstat(m.disk, &st) == 0) {
            m.disk_size = (uint64_t)st.st_size;
        }
    } else if (disk) {
        /* A disk the caller named but the machine cannot open is fatal: with no
         * size the drive reports no sectors, every read fails and the guest
         * refuses every command, which reads exactly like a firmware wall. */
        fprintf(stderr, "vpod: %s: %s\n", disk, strerror(errno));
        return 1;
    }

    if (usb_host) {
        return usb_host_report();
    }

    if (selftest_only) {
        return selftest();
    }

    img = read_file(body, &len);
    if (!img) {
        return 1;
    }
    if ((flat ? load_body_flat(img, len) : load_body(img, len)) != 0) {
        free(img);
        return 1;
    }
    free(img);

    if (bootinfo) {
        write_bootinfo();
    }

    /* The port has a host on it for the whole guest run: that is the state a
     * plugged-in iPod is in, it is what puts Vbus on the connector (PMU
     * EXTON2, the cable report the guest's power driver reads) and it is what
     * issues the bus reset the guest's stack enumerates against. */
    m.usb_host = 1;
    if (getenv("VPOD_PMU_PIN")) {
        int g = 3, b = 3;

        if (sscanf(getenv("VPOD_PMU_PIN"), "%d:%d", &g, &b) == 2 &&
            g >= 0 && g < EIC_NGROUPS && b >= 0 && b < 32) {
            eic_pmu_group = g;
            eic_pmu_bit = b;
        }
    }
    /* Latch the chip's cable status and put the PMU's interrupt output on the
     * pin the guest expects it. The latch itself is set by pmu_irq_sync() when
     * the insert window opens, so VPOD_USB_INSERT_AFTER moves the event as a
     * whole rather than only its value. */
    pmu_irq_sync(&m);
    dwc2_host_connect(1);
    dwc2_host_bus_reset();

    memset(&cpu, 0, sizeof(cpu));
    cur_cpu = &cpu;
    interp_pc_ring_on = m.dump;
    vcpu_reset(&v, VCPU_SVC | VCPU_I | VCPU_F);
    if (flat) {
        /* The reset state a raw body is started from: pc at the DRAM base,
         * every other register including sp zero, IRQ and FIQ masked, SVC. */
        cpu.r[15] = DRAM_BASE;
        cpu.r[13] = 0;
    } else {
        cpu.r[15] = IRAM0_BASE;
        cpu.r[13] = IRAM0_BASE + IRAM_SIZE;
    }
    /* VPOD_SP=<addr> gives the payload a stack. A bare binary that starts by
     * calling into itself (a self-contained operating system image rather than
     * the boot ROM's IMG1 container) pushes to the stack before it has set one
     * up, and a zero sp sends those pushes to address 0, which is not where the
     * image expects to be writing. The loader decides this value, so the runner
     * has to be able to be told it; it changes no machine behaviour. */
    if (getenv("VPOD_SP")) {
        cpu.r[13] = (uint32_t)strtoul(getenv("VPOD_SP"), NULL, 0);
    }

    {
        struct interp_env env = {
            .bus = &bus,
            .fetch = fetch,
            .semihost = semihost,
            .coprocessor = cp15_op,
            .ctx = &m,
            .direct = dram_direct ? classic_direct : NULL,
            .need_stop = NULL,
            .page0_alias = 0,
            .irq_ready = irq_ready_cb,
        };
        struct timespec t0, t1;
        double elapsed;
        int irq_tr = -1, irq_tr_n = 0, irq_tr_src = -1;

        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (getenv("VPOD_IRQ_TRACE")) {
            irq_tr = (int)strtol(getenv("VPOD_IRQ_TRACE"), NULL, 0);
        }
        for (;;) {
            struct interp_run run = { .budget = 4096 };
            int r;

            m.stop_pc = cpu.r[15];
            pc_bucket_sample(cpu.r[15]);
            if (m.stopped) {
                break;
            }
            if (max_insns && m.insn >= max_insns) {
                note(&m, "instruction limit");
                /* The instruction-budgeted run is the one the harness and the
                 * direct runs both measure now, so its ring is as worth keeping
                 * as the wall-clock one: it names where the guest was living
                 * when the budget ran out (here, inside the payload's timer
                 * dispatch). */
                if (m.dump) {
                    dump_pc_ring("the instruction limit");
                }
                cap_evidence(cpu.r[15]);
                trace_summary();
                break;
            }
            if (!poke_done && poke_line < 32 && m.insn >= poke_after) {
                poke_done = 1;
                fprintf(stderr, "vpod: raising VIC0 line %u once at %" PRIu64
                        " insns\n", poke_line, m.insn);
                vic_raise(&m, 0, poke_line);
            }
            r = interp_run(&v, &cpu, &env, &run);
            m.insn += run.n;
            /* A data access the machine could not serve raises the abort the
             * core would raise (see data_abort). It is taken here, between
             * translation blocks, so the guest's own handler runs with DFAR and
             * DFSR already holding the fault instead of the zeros a guest that
             * never set them reads. */
            if (m.abort.pending) {
                m.abort.pending = 0;
                if (m.abort.taken < 8) {
                    uint32_t iw = 0;

                    fetch(&m, m.abort.pc, &iw);
                    fprintf(stderr, "vpod: data abort DFAR 0x%08" PRIx32
                            " DFSR 0x%08" PRIx32 " from pc 0x%08" PRIx32
                            " insn 0x%08" PRIx32 " r0 %08" PRIx32
                            " r1 %08" PRIx32 " r2 %08" PRIx32
                            " r3 %08" PRIx32 " r4 %08" PRIx32 "\n",
                            m.abort.far, m.abort.fsr, m.abort.pc, iw,
                            cpu.r[0], cpu.r[1], cpu.r[2], cpu.r[3], cpu.r[4]);
                }
                m.cp15.far[0] = m.abort.far;
                m.cp15.fsr[0] = m.abort.fsr;
                vcpu_take_data_abort(&v, &cpu, m.abort.pc + 8);
                m.abort.taken++;
            }
            if (pc_sample && m.insn / pc_sample != pc_sample_last) {
                pc_sample_last = m.insn / pc_sample;
                fprintf(stderr, "vpod: sample %" PRIu64 " insn pc 0x%08" PRIx32
                        "\n", m.insn, cpu.r[15]);
            }
            timer_advance(&m, run.n);
            /* A completed byte raises the controller's line (IICSTAT2 bit 8,
             * "byte transferred"), and the model raises it at delivery. The
             * guest takes interrupts only between translation blocks and never
             * inside its own handler, so a raise made while the driver is
             * arming the next byte is acknowledged away by that same handler
             * before anything can take it -- measured: every line-21 take
             * carries an engine word of 0x00000A00 (state 10) or 0x00001400
             * (state 20), never 0x00001600 (state 22). Silicon keeps the line
             * asserted until the CPU accepts it; the engine's state byte says
             * whether the driver is parked on the byte it has not copied out
             * yet, so assert it whenever a completed byte is still in the
             * engine and the state reads 10 or 22. The driver takes the byte by
             * writing IICCON bit 4, which retires i2c_byte_done, so this
             * cannot outlive the exchange. */
            if (m.i2c_byte_done) {
                uint32_t st = 0;

                /* State 22 is the receive park; state 10 is the write arm the
                 * PMU write helper parks on between its wait_event and its
                 * verdict. Both are windows where the driver is between two
                 * steps of one transfer and a published byte is waiting to be
                 * copied out, so both need the line held. With only 22 held,
                 * the write helper's per-byte wait times out and stores state
                 * 11 at 0x08362674 instead of reaching state 12, and the boot
                 * never issues the ATA commands that follow the PMU. Holding
                 * both reaches state 12, the guest's own ATA commands and a
                 * real read of lba 0..7, which is the point of the run. */
                if (ram_read(&m, 0x089d2fedu, 1, &st) == 0 &&
                    ((st & 0xffu) == 0x0au || (st & 0xffu) == 0x16u)) {
                    vic_raise(&m, 0, 21);
                }
            }
            usb_host_step(&m);
            if (r == INTERP_STOP) {
                uint32_t insn = 0;

                fetch(&m, cpu.r[15], &insn);
                note(&m, "unemulated instruction 0x%08" PRIx32 " at 0x%08"
                     PRIx32, insn, cpu.r[15]);
                /* How the guest arrived decides whether the missing piece is
                 * this instruction or the branch into it. */
                if (m.dump) {
                    dump_pc_ring("the unemulated instruction");
                }
                break;
            }
            if (r == INTERP_ERROR) {
                note(&m, "invalid instruction at 0x%08" PRIx32, cpu.r[15]);
                break;
            }
            if (vic_irq(&m) && vcpu_irq_enabled(&v)) {
                /* VPOD_IRQ_TRACE=<line> names the vector entry the machine
                 * actually delivers for that line: the pc and lr the guest
                 * handler begins at, with r0. A re-assert is only useful if it
                 * reaches the handler that consumes the byte, and this is the
                 * only place that answers the question. */
                irq_tr_src = (irq_tr >= 0) ? vic_current_source(&m, 0) : -1;
                /* The line stays asserted until the guest acks it through
                 * VECTADDR or clears the peripheral's own status. */
                {
                    int src = vic_current_source(&m, 0);

                    if (src >= 0 && src < 32) {
                        m.line_irqs[src]++;
                        /* Per-10M-instruction IRQ mix, taken at the same point.
                         * A run that ends on an instruction cap has to say what
                         * the guest was doing, and which lines were driving it,
                         * window by window - otherwise "stopped" says nothing
                         * about whether the guest was idling, waiting on a disk
                         * or spinning. Bounded at 64 windows (640M). */
                        {
                            unsigned b = (unsigned)(m.insn / 10000000ull);

                            if (b < 64) g_irq_bucket[b][src]++;
                        }
                    }
                }
                {
                    uint32_t was = cpu.r[15];

                    vcpu_take_irq(&v, &cpu);
                    if (irq_tr >= 0 && irq_tr_src == irq_tr && irq_tr_n < 40) {
                        /* The engine's state byte is the value the step's
                         * dispatch will compare at 0x083622E0, so printing it
                         * at the take says whether the interrupt that the
                         * publish raised lands inside the state-22 window. */
                        uint32_t st = 0xffffffffu;

                        ram_read(&m, 0x089d2fecu, 4, &st);
                        irq_tr_n++;
                        fprintf(stderr, "vpod: irq %d from 0x%08" PRIx32
                                " entry pc 0x%08" PRIx32 " lr 0x%08" PRIx32
                                " r0 0x%08" PRIx32 " engine 0x%08" PRIx32 "\n",
                                irq_tr, was, cpu.r[15], cpu.r[14], cpu.r[0], st);
                    }
                }
                m.irqs++;
            }
            clock_gettime(CLOCK_MONOTONIC, &t1);
            elapsed = (double)(t1.tv_sec - t0.tv_sec) +
                      (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
            /* An instruction budget is the budget: a run asked for a count of
             * instructions must not be cut short because the host was busy or
             * because the guest retried a timeout, or two runs of the same
             * image measure different things. The wall clock stays as the only
             * limit for a run that did not ask for a count. */
            if (!max_insns && elapsed >= seconds) {
                note(&m, "time limit");
                /* A time-limited run is now the useful one (the guest sleeps
                 * through its idle loop), so the ring is worth dumping for it
                 * as well and not only for an unemulated instruction. */
                if (m.dump) {
                    dump_pc_ring("the time limit");
                }
                break;
            }
        }
    }

    dump_irq_state();
    report();
    ata_report();
    hot_report();
    return 0;
}
