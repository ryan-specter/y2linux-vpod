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
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "interp.h"
#include "privtrap.h"

#define KIB(x) ((uint32_t)(x) * 1024u)

/* --- S5L8702 map ------------------------------------------------------- */
#define DRAM_BASE      0x08000000u
#define DRAM_UNCACHED  0x88000000u
#define DRAM_SIZE      (64u << 20)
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
#define UART0_SIZE     0x1000u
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
#define RTC_BASE       0x3D200000u

#define ATA_BASE       0x38700000u
#define LCD_BASE       0x38300000u
#define LCD_WIN_BASE   0x39200000u
#define LCD_WIN_SIZE   (1u << 20)
#define DMAC0_BASE     0x38200000u
#define DMAC1_BASE     0x39900000u
#define DMAC_SIZE      0x1000u

/* PL192 VIC: 32 sources per controller here. */
#define VIC_NREGS      0x400u
#define VIC_VECTADDR   0x100u
#define VIC_VECTCNTL   0x200u

/* ATA controller register offsets (S5L8702). The block is not a task file at
 * +0: control is 0x00 (bit 0 enable, bit 1 clocked down), the soft reset is
 * 0x0c, the interrupt latch 0x10 (write one to clear, 0x14 its mask), and the
 * device registers start at 0x54. The boot writes exactly these (0x18 CFG,
 * 0x0c SWRST twice, 0x00 CONTROL) and nothing else happens, so a map that
 * puts the latch at 0x00 answers the driver's enable read with a zero and the
 * disk is never probed at all. */
#define ATA_CONTROL    0x00u
#define ATA_COMMAND    0x08u
#define ATA_SWRST      0x0Cu
#define ATA_IRQSTAT    0x10u
#define ATA_IRQMASK    0x14u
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

/* PCF50635 registers used before the display comes up. */
#define PMU_INT1       0x02u
#define PMU_INT6       0x85u
#define PMU_GPIOSTAT   0x87u
#define PMU_OOCSTAT    0x12u
#define PMU_MBCS1      0x4bu
#define PMU_ADCC1      0x54
#define PMU_ADCS1      0x55
#define PMU_ADCS2      0x56
#define PMU_ADCS3      0x57
#define PMU_ADC_BATTERY 844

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
    uint64_t wfi_sleeps;     /* WFI instructions the core slept through */
    uint64_t idle_cycles;    /* cycles the core slept, not instructions */
    uint32_t line_irqs[32];  /* interrupts taken per VIC0 line */

    /* I2C */
    uint32_t iiccon, iicstat, iicadd, iicds, iicstat2, iicunk14, iicunk18;
    int i2c_busy, i2c_addr_pending, i2c_reg_pending, i2c_read_mode;
    int i2c_byte_done;
    /* A started byte is not the same thing as a finished one; see i2c_arm. */
    int i2c_armed, i2c_addr_ev;
    uint8_t i2c_dev, i2c_reg;
    uint8_t pmu[256];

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
    int ata_irq;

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
        val = 0;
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
    return 1;
}

/* --- VIC (PL192 compatible) -------------------------------------------- */

static void vic_raise(struct classic *c, int which, unsigned line)
{
    if (line < 32) {
        c->raw[which] |= 1u << line;
    }
}

static uint32_t vic_status(struct classic *c, int which)
{
    uint32_t en = c->vic[which][0x10 / 4];
    uint32_t sel = c->vic[which][0x0C / 4];

    return c->raw[which] & en & ~sel;
}

static uint32_t vic_irq(struct classic *c)
{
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
static void wfi_sleep(struct classic *c)
{
    int i, pass;

    c->wfi_sleeps++;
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
        if (soonest > 400000u) {
            soonest = 400000u;  /* a 0xffffffff compare is not a wakeup */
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
    case 0x14: return c->tim[ch].cnt;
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

/* VPOD_PMU_TRACE names the first transfers to the power controller and the pc
 * that issued them: a boot that stalls on this device is otherwise only a
 * register count, with no address to put a watch on. */
static void pmu_trace(const char *what, uint8_t reg, uint8_t val)
{
    static int on = -1, n;

    if (on < 0) {
        on = getenv("VPOD_PMU_TRACE") != NULL;
    }
    if (on && n < 64) {
        fprintf(stderr, "vpod: pmu: %s 0x%02x = 0x%02x at pc 0x%08" PRIx32 "\n",
                what, reg, val, cur_cpu ? cur_cpu->r[15] : 0);
        n++;
    }
}

static void pmu_write(struct classic *c, uint8_t reg, uint8_t val)
{
    pmu_wc[reg]++;
    pmu_trace("write", reg, val);
    c->pmu[reg] = val;
    if (reg == PMU_ADCC1 && (val & 1)) {
        c->pmu[PMU_ADCS1] = (PMU_ADC_BATTERY >> 2) & 0xff;
        c->pmu[PMU_ADCS2] = 0;
        c->pmu[PMU_ADCS3] = 0x80 | (PMU_ADC_BATTERY & 3);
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

    switch (reg) {
    case PMU_INT1: case 0x03: case 0x04: case 0x05: case 0x06:
    case PMU_INT6: case 0x86:
        c->pmu[reg] = 0;
        break;
    case PMU_GPIOSTAT:
        v = 0x02;                    /* GPIO2: hold switch open */
        break;
    case PMU_OOCSTAT:
        v = 0xe1;                    /* ONKEY|SYSOK|BATOK|TMPOK */
        break;
    case PMU_MBCS1:
        v = 0x00;                    /* on battery, no charger */
        break;
    }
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

/* The line is IICCON[13:8] AND IICSTAT2[13:8], re-evaluated on every write to
 * either -- START and STOP are interrupt sources too, and a driver that waits
 * for the STOP interrupt never wakes if only byte events raise it. */
static void i2c_update_irq(struct classic *c)
{
    if (c->iiccon & c->iicstat2 & 0x3f00u) {
        vic_raise(c, 0, 21);
    }
}

static void i2c_deliver(struct classic *c)
{
    if (!c->i2c_armed) {
        return;
    }
    c->i2c_armed = 0;
    c->i2c_byte_done = 1;
    c->iicstat2 |= 0x100;            /* byte transferred */
    if (c->i2c_addr_ev) {
        c->iicstat2 |= 0x1000;       /* START went out */
        c->i2c_addr_ev = 0;
    }
    i2c_update_irq(c);
}

static void i2c_start(struct classic *c, int read)
{
    c->i2c_read_mode = read;
    c->i2c_addr_pending = 1;
    c->i2c_busy = 1;
    c->i2c_byte_done = 0;
    c->iicstat &= ~1u;                  /* ACK */
    i2c_byte(c);                        /* the address is clocked on START */
    c->i2c_addr_ev = 1;
    i2c_arm(c);
}

static void i2c_stop(struct classic *c)
{
    c->i2c_busy = 0;
    c->i2c_armed = 0;
    c->iicstat &= ~0x20u;
    c->iicstat2 |= 0x2000;              /* STOP */
    c->i2c_byte_done = 0;
}

/* One byte clocked by the guest: IICDS is the byte. VPOD_I2C_TRACE prints the
 * first 48 of them with the phase the model thinks it is in, which is how a
 * pointer that has slipped is told from a driver that sends something else. */
static void i2c_trace_byte(struct classic *c, uint8_t data, const char *phase)
{
    static int on = -1, n;

    if (on < 0) {
        on = getenv("VPOD_I2C_TRACE") != NULL;
    }
    if (on && n < 48) {
        fprintf(stderr, "vpod: i2c: %s 0x%02x (dev 0x%02x reg 0x%02x)\n",
                phase, data, c->i2c_dev, c->i2c_reg);
        n++;
    }
}

static void i2c_byte(struct classic *c)
{
    uint8_t data = (uint8_t)c->iicds;

    i2c_trace_byte(c, data, c->i2c_addr_pending ? "addr" :
                   (c->i2c_read_mode ? "read" : "data"));

    if (c->i2c_addr_pending) {
        c->i2c_dev = (uint8_t)(data >> 1);
        c->i2c_addr_pending = 0;
        c->i2c_reg_pending = !c->i2c_read_mode;
        return;
    }
    if (!c->i2c_read_mode) {
        if (c->i2c_reg_pending) {
            /* first byte after a write address: the register index */
            c->i2c_reg_pending = 0;
            c->i2c_reg = data;
            return;
        }
        if (c->i2c_dev == 0x73) {
            pmu_write(c, c->i2c_reg, data);
            c->i2c_reg++;
        }
        /* the codec accepts writes; nothing in it is modelled yet */
        return;
    }
    if (c->i2c_dev == 0x73) {
        c->iicds = pmu_read(c, c->i2c_reg);
        pmu_trace("read ", (uint8_t)c->i2c_reg, (uint8_t)c->iicds);
        c->i2c_reg++;
    } else {
        c->iicds = 0;
    }
}

static uint32_t i2c_read(struct classic *c, uint32_t off)
{
    switch (off) {
    case IICCON:
        /* bit 4 reads as "the byte clocked out/in", which is what every
         * driver polls after setting it to go. */
        return c->iiccon | (c->i2c_byte_done ? 0x10u : 0u);
    case IICSTAT: return c->iicstat;
    case IICADD: return c->iicadd;
    case IICDS: return c->iicds;
    case IICUNK10: return 0;
    case IICUNK14: return c->iicunk14;
    case IICUNK18: return c->iicunk18;
    case IICSTAT2: return c->iicstat2;
    default: return 0;
    }
}

static void i2c_write(struct classic *c, uint32_t off, uint32_t val)
{
    switch (off) {
    case IICCON:
        c->iiccon = val & ~0x10u;
        if (val & 0x10) {
            c->i2c_byte_done = 0;
            i2c_byte(c);
            i2c_arm(c);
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
    case IICDS: c->iicds = val; break;
    case IICSTAT2:
        /* Write one to clear, as the controller does: a driver that polls a
         * status bit must be able to retire it. */
        c->iicstat2 &= ~val;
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

static void ata_load_sector(struct classic *c)
{
    off_t off = (off_t)c->ata_lba * 4096;

    c->ata_len = 4096;
    memset(c->ata_sec, 0, sizeof(c->ata_sec));
    if (c->disk >= 0 && off >= 0 && (uint64_t)off + 4096 <= c->disk_size) {
        if (pread(c->disk, c->ata_sec, 4096, off) != 4096) {
            memset(c->ata_sec, 0, sizeof(c->ata_sec));
        }
    }
    c->ata_pos = 0;
}

static void ata_identify(struct classic *c)
{
    uint16_t *w = (uint16_t *)c->ata_sec;
    uint32_t sectors = (uint32_t)(c->disk_size / 4096);
    const char *model = "vPod Classic Disk";
    int i;

    c->ata_len = 512;               /* IDENTIFY is one 512-byte block */
    memset(c->ata_sec, 0, sizeof(c->ata_sec));
    for (i = 0; i < 20 && model[i]; i += 2) {
        w[27 + i / 2] = (uint16_t)model[i] |
                        (uint16_t)((model[i + 1] ? model[i + 1] : ' ') << 8);
    }
    w[49] = 1 << 9;                      /* LBA supported */
    w[60] = (uint16_t)sectors;
    w[61] = (uint16_t)(sectors >> 16);
    /* 4096-byte logical sectors: word 106 bits 14:13 (multiple logical
     * sectors per physical sector, size above 256 words) and the size in
     * words at 117, the pairing a 4K-native ATA device reports. */
    w[106] = 0x6000;
    w[117] = 4096 / 2;
    /* shortcut: 28-bit LBA only; add LBA48 (word 83 bit 14) together with
     * the high task-file registers, when an image above 128 GiB matters. */
    c->ata_pos = 0;
    c->ata_drq = 1;
    c->ata_read = 1;
}

static void ata_command(struct classic *c, uint32_t cmd)
{

    c->ata_lba = (c->ata_reg[ATA_PIO_LLR / 4] & 0xff) |
                 ((c->ata_reg[ATA_PIO_LMR / 4] & 0xff) << 8) |
                 ((c->ata_reg[ATA_PIO_LHR / 4] & 0xff) << 16) |
                 ((c->ata_reg[ATA_PIO_DVR / 4] & 0x0f) << 24);
    c->ata_nsec = c->ata_reg[ATA_PIO_SCR / 4] & 0xff;
    if (c->ata_nsec == 0) {
        c->ata_nsec = 256;
    }
    if (ata_tr()) {
        fprintf(stderr, "ata: command %02" PRIx32 " lba %u count %u\n",
                cmd, c->ata_lba, c->ata_nsec);
    }
    switch (cmd) {
    case 0xEC:
        ata_identify(c);
        break;
    case 0x20:
    case 0x24:
        c->ata_read = 1;
        c->ata_drq = 1;
        ata_load_sector(c);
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

/* The next data word, advancing the sector window. The data register is 16
 * bits wide, so every access takes one word (a 32-bit access takes two). */
static uint16_t ata_next_word(struct classic *c)
{
    uint16_t w = (uint16_t)(c->ata_sec[c->ata_pos] |
                            ((uint16_t)c->ata_sec[c->ata_pos + 1] << 8));

    c->ata_pos += 2;
    if (c->ata_pos >= c->ata_len) {
        if (--c->ata_nsec == 0) {
            c->ata_drq = 0;
        } else {
            c->ata_lba++;
            ata_load_sector(c);
        }
    }
    return w;
}

static uint32_t ata_read_reg(struct classic *c, uint32_t off, int size)
{
    uint32_t st, v;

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
    case ATA_PIO_FED: return 0;
    case ATA_PIO_CSD:
    case ATA_PIO_DAD:
        ata_status(c, &st);
        return st;
    case ATA_PIO_READY:
        /* Bit 1: a cycle may always start, because the model completes inside
         * the access that begins it. Bit 0: a data word is waiting. */
        return 2u | ((c->ata_read && c->ata_drq) ? 1u : 0u);
    case ATA_PIO_RDATA: {
        uint32_t v = 0;

        if (!c->ata_read || !c->ata_drq) {
            return 0;
        }
        v = ata_next_word(c);
        if (size >= 4 && c->ata_drq) {
            v |= (uint32_t)ata_next_word(c) << 16;
        }
        return v;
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

    if (c->ata_outpos + n > 4096) {
        n = 4096 - (int)c->ata_outpos;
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
        ata_update_irq(c);
        break;
    case ATA_COMMAND:
        c->ata_reg[off / 4] = val;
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
        if (c->ata_outpos >= 4096) {
            off_t o = (off_t)c->ata_lba * 4096;

            if (c->disk >= 0 && (uint64_t)o + 4096 <= c->disk_size) {
                if (pwrite(c->disk, c->ata_out, 4096, o) != 4096) {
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
        handled = 1;
    } else if (a >= RTC_BASE && a < RTC_BASE + 0x1000) {
        r = reg_slot(&m, a, 1);
        v = r ? r->val : 0;
        handled = 1;
    }

    if (!handled) {
        log_unknown(&m, a, 0, 0);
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
                    " at pc 0x%08" PRIx32 "\n", a - LCD_BASE, val,
                    cur_cpu ? cur_cpu->r[15] : 0);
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
    }

    if (!handled) {
        log_unknown(&m, a, 1, val);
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
static uint32_t store_range_addr, store_range_len;
static int store_range_hit;
static uint32_t bt_pc;
static int bt_hits;
static int wild_hit;   /* the zero-instruction report has fired */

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
        if ((v >= 0x08000000u && v < 0x09000000u) ||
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
    fputc('\n', stderr);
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
        rc = dev_read(a, size, val);
    }
    if (rc == 0 && size == 4) {
        watch_load(a, *val);
    }
    return rc;
}

static int bus_write(void *ctx, uint32_t a, int size, uint32_t val)
{
    (void)ctx;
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
           (a >= LCD_BASE && a < LCD_BASE + 0x1000) ||
           (a >= LCD_WIN_BASE && a < LCD_WIN_BASE + LCD_WIN_SIZE) ||
           (a >= CLK_BASE && a < CLK_BASE + 0x1000) ||
           (a >= GPIO_BASE && a < GPIO_BASE + 0x1000) ||
           (a >= RTC_BASE && a < RTC_BASE + 0x1000);
}

/* Executed-code coverage, 4 KiB pages of the 0x0800_0000 image. A boot that is
 * spinning re-executes the same pages; a boot that is moving executes new ones.
 * One OR per fetch, and only inside the image window. */
static uint8_t cov_page[4096];

static int fetch(void *ctx, uint32_t pc, uint32_t *word)
{
    if (pc >= 0x08000000u && pc < 0x09000000u) {
        cov_page[(pc - 0x08000000u) >> 12] = 1;
    }
    uint32_t v = 0;

    (void)ctx;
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
static int run_radio_ctl(char *const argv[], char *out, size_t cap, int timeout_ms)
{
    const char *tool = getenv("VPOD_RADIO_CTL");
    int fds[2], status = 0, n = 0, timed_out = 1, code;
    size_t used = 0;
    pid_t pid;
    struct pollfd pfd;
    struct timespec t0, tn;
    long remain;

    if (!tool) {
        tool = RADIO_CTL_DEFAULT;
    }
    if (pipe(fds) != 0) {
        return -1;
    }
    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0);                  /* so the deadline also kills a helper */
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
static int32_t radio_data(uint32_t block)
{
    uint32_t w[6] = { 0, 0, 0, 0, 0, 0 };
    char req[128], out[4096], secs[12];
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
    case 4: case 5:
            if (!req[0] || strchr(req, '\n')) {
                return -1;
            }
            args[1] = (char *)"bt-connect"; args[2] = req; break;
    case 6: if (!req[0] || strchr(req, '\n')) {
                return -1;
            }
            args[1] = (char *)"bt-forget"; args[2] = req; break;
    case 7: args[1] = (char *)"wifi-state"; break;
    case 8: args[1] = (char *)"wifi-scan"; break;
    default: return -1;
    }
    len = run_radio_ctl(args, out, cap, timeout);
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
    for (i = 0; i < 512; i += 4) {
        v = ata_read_reg(&m, ATA_PIO_RDATA, 4);
        got[i] = (uint8_t)v;
        got[i + 1] = (uint8_t)(v >> 8);
        got[i + 2] = (uint8_t)(v >> 16);
        got[i + 3] = (uint8_t)(v >> 24);
    }
    check("ata: IDENTIFY completes after one 512-byte block", m.ata_drq == 0);
    check("ata: IDENTIFY word 49 has LBA support (0x0200)",
          got[98] == 0x00 && got[99] == 0x02);
    check("ata: IDENTIFY word 60 counts 4 KiB sectors",
          got[120] == (uint8_t)((m.disk_size / 4096) & 0xff) &&
          got[121] == (uint8_t)((m.disk_size / 4096) >> 8));

    if (m.disk >= 0 && m.disk_size >= (uint64_t)23382 * 4096) {
        /* The Classic's partition table addresses 4096-byte sectors: LBA
         * 23381 is the FAT32 volume's boot sector. Reading it through the
         * task file proves the translation the guest's mount depends on. */
        ata_sw(&m, ATA_PIO_LLR, 23381 & 0xff);
        ata_sw(&m, ATA_PIO_LMR, (23381 >> 8) & 0xff);
        ata_sw(&m, ATA_PIO_LHR, (23381 >> 16) & 0xff);
        ata_sw(&m, ATA_PIO_DVR, 0);
        ata_sw(&m, ATA_PIO_SCR, 1);
        ata_sw(&m, ATA_PIO_CSD, 0x20);
        for (i = 0; i < 512; i += 4) {
            v = ata_read_reg(&m, ATA_PIO_RDATA, 4);
            got[i] = (uint8_t)v;
            got[i + 1] = (uint8_t)(v >> 8);
            got[i + 2] = (uint8_t)(v >> 16);
            got[i + 3] = (uint8_t)(v >> 24);
        }
        check("ata: LBA 23381 x 4 KiB is the FAT32 boot sector",
              got[510] == 0x55 && got[511] == 0xaa &&
              memcmp(got + 0x52, "FAT32   ", 8) == 0);

        /* The same boot sector one word at a time. The data register is 16
         * bits wide, so a halfword read advances exactly one word; a 32-bit
         * read takes two. The expected values are the words of the bytes the
         * 32-bit read above took, so this checks the width, not the media. */
        ata_sw(&m, ATA_PIO_SCR, 1);
        ata_sw(&m, ATA_PIO_CSD, 0x20);
        v = ata_read_reg(&m, ATA_PIO_RDATA, 2);
        check("ata: a 16-bit data read takes one word",
              v == (uint32_t)(got[0] | (got[1] << 8)));
        v = ata_read_reg(&m, ATA_PIO_RDATA, 2);
        check("ata: the next 16-bit read takes the next word",
              v == (uint32_t)(got[2] | (got[3] << 8)));
        v = ata_read_reg(&m, ATA_PIO_RDATA, 4);
        check("ata: a 32-bit data read takes two words",
              v == (uint32_t)(got[4] | (got[5] << 8) | (got[6] << 16) |
                              ((uint32_t)got[7] << 24)));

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

        /* A 32-bit read whose first word is the last of a sector takes the
         * next sector's first word for its high half. */
        {
            uint8_t raw[4];
            uint32_t lo, hi;
            int ok;

            ata_sw(&m, ATA_PIO_SCR, 2);
            ata_sw(&m, ATA_PIO_CSD, 0x20);
            m.ata_pos = 4094;
            v = ata_read_reg(&m, ATA_PIO_RDATA, 4);
            ok = pread(m.disk, raw, sizeof raw,
                       (off_t)23381 * 4096 + 4094) == (ssize_t)sizeof raw;
            lo = ok ? (uint32_t)(raw[0] | (raw[1] << 8)) : 0;
            hi = ok ? (uint32_t)(raw[2] | (raw[3] << 8)) : 0;
            check("ata: a 32-bit read spans into the next sector",
                  ok && v == (lo | (hi << 16)));
        }

        /* A 32-bit write that would run past the sector buffer stores only the
         * bytes that fit. The return value is asserted, so removing the clamp
         * (four bytes stored at 4094) fails this check. */
        {
            int stored;

            m.ata_outpos = 4094;
            stored = ata_push(&m, 0xaabbccdd, 4);
            check("ata: a 32-bit write stops at the sector buffer's end",
                  stored == 2 && m.ata_out[4094] == 0xdd &&
                  m.ata_out[4095] == 0xcc);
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
    timer_advance(&m, 0);
    i2c_write(&m, IICCON, 0x10);         /* clock the data byte out */
    timer_advance(&m, 0);
    check("i2c: PMU register 0x87 reads back", i2c_read(&m, IICDS) == 0x02);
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
        m.cp15.sctlr = 0;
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

static void report(void)
{
    printf("vpod-classic: %" PRIu64 " instructions (%.1f M)\n",
           m.insn, (double)m.insn / 1e6);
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
        int i, pass;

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
    int i, selftest_only = 0, bootinfo = 0;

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
    if (getenv("VPOD_STORE_RANGE")) {
        char *sep = strchr(getenv("VPOD_STORE_RANGE"), ':');

        store_range_addr = (uint32_t)strtoul(getenv("VPOD_STORE_RANGE"), NULL, 0);
        if (sep) {
            store_range_len = (uint32_t)strtoul(sep + 1, NULL, 0);
        }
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
        } else if (argv[i][0] != '-') {
            body = argv[i];
        } else {
            fprintf(stderr, "vpod: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (!body && !selftest_only) {
        fprintf(stderr, "usage: vpod-classic <body> [--disk img] "
                "[--seconds N] [--max-insns N] [--flat] [--bootinfo] "
                "[--servicemap] [--trace] [--dump] [--devmap]\n"
                "       vpod-classic --selftest [--disk img]\n");
        return 2;
    }

    m.dram = calloc(1, DRAM_SIZE);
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
    if (getenv("VPOD_FRAMES")) {
        snprintf(m.panel.outdir, sizeof m.panel.outdir, "%s",
                 getenv("VPOD_FRAMES"));
    }
    m.pmu[PMU_GPIOSTAT] = 0x02;         /* hold switch off: input allowed */
    m.pmu[PMU_ADCS1] = (PMU_ADC_BATTERY >> 2) & 0xff;
    m.pmu[PMU_ADCS3] = 0x80 | (PMU_ADC_BATTERY & 3);

    if (disk && (m.disk = open(disk, O_RDWR)) >= 0) {
        struct stat st;

        if (fstat(m.disk, &st) == 0) {
            m.disk_size = (uint64_t)st.st_size;
        }
    } else if (disk) {
        fprintf(stderr, "vpod: %s: %s\n", disk, strerror(errno));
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

    {
        struct interp_env env = {
            .bus = &bus,
            .fetch = fetch,
            .semihost = semihost,
            .coprocessor = cp15_op,
            .ctx = &m,
            .direct = NULL,
            .need_stop = NULL,
            .page0_alias = 0,
            .irq_ready = irq_ready_cb,
        };
        struct timespec t0, t1;
        double elapsed;

        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (;;) {
            struct interp_run run = { .budget = 4096 };
            int r;

            m.stop_pc = cpu.r[15];
            if (m.stopped) {
                break;
            }
            if (max_insns && m.insn >= max_insns) {
                note(&m, "instruction limit");
                break;
            }
            r = interp_run(&v, &cpu, &env, &run);
            m.insn += run.n;
            if (pc_sample && m.insn / pc_sample != pc_sample_last) {
                pc_sample_last = m.insn / pc_sample;
                fprintf(stderr, "vpod: sample %" PRIu64 " insn pc 0x%08" PRIx32
                        "\n", m.insn, cpu.r[15]);
            }
            timer_advance(&m, run.n);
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
                /* The line stays asserted until the guest acks it through
                 * VECTADDR or clears the peripheral's own status. */
                {
                    int src = vic_current_source(&m, 0);

                    if (src >= 0 && src < 32) {
                        m.line_irqs[src]++;
                    }
                }
                vcpu_take_irq(&v, &cpu);
                m.irqs++;
            }
            clock_gettime(CLOCK_MONOTONIC, &t1);
            elapsed = (double)(t1.tv_sec - t0.tv_sec) +
                      (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
            if (elapsed >= seconds) {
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
    return 0;
}
