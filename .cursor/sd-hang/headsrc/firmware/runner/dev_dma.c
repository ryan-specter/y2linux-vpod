/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The PP502x DMA engine.
 *
 * Two identical blocks: A (master 0x60008000, channels 0x60009000 + n*0x20,
 * IRQ 27) and B (0x6000a000 / 0x6000b000, IRQ 26). The firmware sends the
 * Broadcom chip's firmware image (about 200 KB) through block A.
 *
 * A transfer moves "count" bytes between RAM (the address walks) and a
 * peripheral port (the address stays), in units of the access width of the
 * peripheral descriptor. It starts on the rising edge of START in CMD and
 * is complete when the write returns.
 *
 * Exception: a transfer that waits for the request
 * of the I2S TX FIFO (WAIT_REQ, request 2) is audio. Its samples go to the
 * audio output at the start (dev_i2s.c). The channel is busy for the time
 * that the samples play, and at the end START clears and the interrupt
 * comes. The next transfer plays from the end of the last one when its
 * start write comes up to one buffer late (the FIQ comes late in the
 * runner), as the I2S clock runs on: else the stream lost 0.8% of its time.
 * A transfer also completes up to AUDIO_LEAD_US early (a deep FIFO), so a
 * guest that plays in small pieces is not starved by interrupt latency.
 */
#include "dev.h"
#include <stdlib.h>
#include <time.h>
#include <string.h>

#define DMA_NUM_CHANNELS    8
#define DMA_CHANNEL_BASE    0x1000
#define DMA_CHANNEL_STRIDE  0x20

/* master registers */
#define DMA_MASTER_CONTROL  0x00
#define DMA_MASTER_STATUS   0x04
#define DMA_REQ_STATUS      0x08
#define DMA_MASTER_STATUS_CH0 24

/* channel registers */
#define DMA_CMD         0x00
#define DMA_STATUS      0x04
#define DMA_RAM_ADDR    0x10
#define DMA_RAM_DESC    0x14
#define DMA_PER_ADDR    0x18
#define DMA_PER_DESC    0x1c

#define DMA_CMD_SIZE        0xfffcu         /* bytes - 4 */
#define DMA_CMD_REQ_SHIFT   16              /* request line of WAIT_REQ */
#define DMA_CMD_REQ_MASK    (0xfu << DMA_CMD_REQ_SHIFT)
#define DMA_CMD_WAIT_REQ    (1u << 24)
#define DMA_CMD_RAM_TO_PER  (1u << 27)
#define DMA_CMD_INTR        (1u << 30)
#define DMA_CMD_START       (1u << 31)
#define DMA_STATUS_INTR     (1u << 30)
#define DMA_STATUS_BUSY     (1u << 31)
#define DMA_DESC_WIDTH_SHIFT 28
#define DMA_DESC_WIDTH_MASK (0x7u << DMA_DESC_WIDTH_SHIFT)

struct dma_chan {
    uint32_t cmd, status, ram_addr, ram_desc, per_addr, per_desc;
};

static struct dma_block {
    uint32_t master_control, req_status;
    struct dma_chan chan[DMA_NUM_CHANNELS];
} dma[2];

static const int dma_irq[2] = { IRQ_DMA_A, IRQ_DMA_B };

/* the I2S transfers: end time per channel (0: none), and the end of the
 * last one. Not in the snapshot: a snapshot is taken before playback. */
static uint64_t g_audio_end[2][DMA_NUM_CHANNELS], g_audio_free_at;
static uint64_t g_audio_frac;               /* the part of a microsecond that the last end left: in 1/I2S_BYTES_PER_SEC us */
static uint64_t g_audio_next;               /* the first end, or 0 */

static void audio_update_next(void) {
    g_audio_next = 0;
    for (int b = 0; b < 2; b++)
        for (int n = 0; n < DMA_NUM_CHANNELS; n++)
            if (g_audio_end[b][n] && (!g_audio_next || g_audio_end[b][n] < g_audio_next))
                g_audio_next = g_audio_end[b][n];
}

/* access width of a descriptor: 0 = 8 bit, 1 = 16, 2 = 32 */
static unsigned dma_width(uint32_t desc) {
    uint32_t code = (desc & DMA_DESC_WIDTH_MASK) >> DMA_DESC_WIDTH_SHIFT;
    return code == 0 ? 1 : code == 1 ? 2 : 4;
}

/* the interrupt line of a block is the OR of the latched channel interrupts */
static void dma_update_irq(int b) {
    int level = 0;
    for (int i = 0; i < DMA_NUM_CHANNELS; i++)
        if (dma[b].chan[i].status & DMA_STATUS_INTR) level = 1;
    intc_set_irq(dma_irq[b], level);
}

/* How far ahead of the playing samples the guest may be, in microseconds:
 * AUDIO_LEAD_US, default 40 ms (0 gives the exact hardware timing). 40 ms
 * covers four ticks of a 100 Hz kernel timer and stays well inside the
 * output pipe (64 KB, about 370 ms of audio). */
static uint64_t audio_lead_us(void) {
    static long lead = -1;
    if (lead < 0) {
        const char *e = getenv("AUDIO_LEAD_US");
        lead = e ? atol(e) : 40000;
        if (lead < 0) lead = 0;
    }
    return (uint64_t)lead;
}

/* How late a buffer may start and still continue the stream, in
 * microseconds: AUDIO_LATE_US, default 30 ms (see audio_start). */
static uint64_t audio_late_us(void) {
    static long late = -1;
    if (late < 0) {
        const char *e = getenv("AUDIO_LATE_US");
        late = e ? atol(e) : 30000;
        if (late < 0) late = 0;
    }
    return (uint64_t)late;
}

static void audio_start(int b, int n, uint32_t count) {
    struct dma_chan *c = &dma[b].chan[n];
    static uint8_t buf[0x10000];
    if (count > sizeof buf) count = sizeof buf;
    uint64_t now = cpu_guest_time_us();
    uint64_t play = ((uint64_t)count * 1000000u + g_audio_frac) / I2S_BYTES_PER_SEC;
    /* The I2S clock runs on: a buffer that the firmware starts up to one
     * buffer late (its FIQ came late) plays from the end of the last one. */
    uint64_t start = now;
    /* AUDIO_TRACE=1: log buffer starts that came more than 2 ms after the
     * previous buffer ended (the stream had a gap), plus every 200th start as
     * a heartbeat with the host time, at most 400 lines. Off by default. */
    {
        static int trace = -1, lines;
        static unsigned long starts;
        if (trace < 0) trace = getenv("AUDIO_TRACE") != NULL;
        long long late = g_audio_free_at ? (long long)now - (long long)g_audio_free_at : -1LL;
        starts++;
        if (trace && lines < 400 && (late > 2000 || starts % 200 == 0)) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            lines++;
            fprintf(stderr, "audio: #%lu ch %d.%d count %u play %llu us late %lld us guest %llu ms host %lld ms\n",
                    starts, b, n, count, (unsigned long long)play, late,
                    (unsigned long long)(now / 1000), (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
        }
    }
    /* A start that comes a little late still continues the stream: the
     * samples of the previous buffer are already in the host's output
     * buffer (about 370 ms), so nothing is missing, and the timeline must
     * not lose the late time. Rockbox plays in 2-4 ms pieces and its next
     * start came 5-8 ms after the end every ~50 ms: with the old rule (late
     * by less than one buffer) each of those restarted the stream and the
     * output ran at 93% of real time. Later than AUDIO_LATE_US (30 ms) it
     * is a new start, as before. */
    if (g_audio_free_at && now < g_audio_free_at + (play > audio_late_us() ? play : audio_late_us()))
        start = g_audio_free_at;
    else g_audio_frac = 0;                              /* the stream stopped: a new start */
    g_audio_frac = ((uint64_t)count * 1000000u + g_audio_frac) % I2S_BYTES_PER_SEC;
    if (mach_ram_read(c->ram_addr, buf, count)) memset(buf, 0, count);
    /* AUDIO_DUMP=1: one line per audio start, at most 80, with the RAM the
     * transfer reads and how much of it is not zero. This separates the two
     * ways a guest can be silent: the decoder never filled the buffer (a zero
     * count), or the transfer reads the wrong address (an address that does
     * not move, or one that never held audio). Off by default. */
    {
        static int dump = -1, lines;
        if (dump < 0) dump = getenv("AUDIO_DUMP") != NULL;
        if (dump && lines < 80) {
            unsigned nz = 0;
            for (uint32_t i = 0; i < count; i++) nz += buf[i] != 0;
            lines++;
            fprintf(stderr, "audio: start %d.%d ram %08x count %u nonzero %u guest %llu ms\n",
                    b, n, c->ram_addr, count, nz, (unsigned long long)(now / 1000));
        }
    }
    i2s_out(buf, count);
    g_audio_free_at = start + play;
    /* The transfer completes audio_lead_us() before its samples finish
     * playing, as if the I2S FIFO were that deep. A guest that feeds the
     * FIFO in pieces of 2 to 4 ms (one per DMA interrupt) then stays that far
     * ahead, and the late delivery of an interrupt (up to a timer tick, or
     * more while the runner is busy) no longer leaves a gap in the stream:
     * gaps are what made the output sound like static. The samples already
     * went to the output, so the host side holds the lead. */
    {
        uint64_t lead = audio_lead_us();
        uint64_t done = g_audio_free_at > lead ? g_audio_free_at - lead : 0;
        g_audio_end[b][n] = done > now ? done : now;
        if (!g_audio_end[b][n]) g_audio_end[b][n] = 1;      /* 0 means "no transfer" */
    }
    c->status = DMA_STATUS_BUSY;
    audio_update_next();
}

/* the firmware cleared START of a busy channel: the transfer stops */
static void audio_stop(int b, int n) {
    if (!g_audio_end[b][n]) return;
    g_audio_end[b][n] = 0;
    dma[b].chan[n].status = 0;
    g_audio_free_at = 0;
    audio_update_next();
}

/* Bytes a transfer moves. On the PP502x, I2S DMA lengths are 32-bit word
 * aligned (bits [1:0] of DMA_CMD[15:0] are cleared in dma_access() when an
 * I2S transfer is armed), so both the guest FIQ's read-back of DMA_CMD and
 * the DMA engine itself advance by the same 4-byte stereo frame multiple
 * (for Rockbox, 688 + 336 = 1024 instead of 689 + 335). That prevents
 * partial-frame pipe writes or EAGAIN drops from shifting S16_LE alignment
 * into static noise while keeping the guest buffer pointer exact. */
static uint32_t dma_bytes(const struct dma_chan *c) {
    return (c->cmd & DMA_CMD_SIZE) + 4;
}

void dma_tick(uint64_t now_us) {
    if (!g_audio_next || now_us < g_audio_next) return;
    for (int b = 0; b < 2; b++)
        for (int n = 0; n < DMA_NUM_CHANNELS; n++) {
            struct dma_chan *c = &dma[b].chan[n];
            if (!g_audio_end[b][n] || now_us < g_audio_end[b][n]) continue;
            g_audio_end[b][n] = 0;
            /* AUDIO_DUMP=1: the same buffer again when the transfer ends. If
             * the guest fills the buffer while it plays, this count is much
             * larger than the one at the start, and the model has to stream
             * the memory instead of copying it once at the start. */
            {
                static int dump = -1, lines;
                static uint8_t endbuf[0x10000];
                if (dump < 0) dump = getenv("AUDIO_DUMP") != NULL;
                if (dump && lines < 400) {
                    uint32_t count = dma_bytes(c);
                    if (count <= sizeof endbuf && !mach_ram_read(c->ram_addr, endbuf, count)) {
                        unsigned nz = 0;
                        for (uint32_t i = 0; i < count; i++) nz += endbuf[i] != 0;
                        lines++;
                        fprintf(stderr, "audio: end   %d.%d ram %08x count %u nonzero %u\n", b, n,
                                c->ram_addr, count, nz);
                    }
                }
            }
            c->cmd &= ~DMA_CMD_START;
            c->status = DMA_STATUS_INTR;
            if (c->cmd & DMA_CMD_INTR) dma_update_irq(b);
        }
    audio_update_next();
}

uint64_t dma_next_deadline_us(void) {
    return g_audio_next;
}

static void dma_run(int b, int n) {
    struct dma_chan *c = &dma[b].chan[n];
    uint32_t count = dma_bytes(c);
    unsigned width = dma_width(c->per_desc);
    static uint8_t buf[0x10000];

    if (c->cmd & DMA_CMD_WAIT_REQ) {
        /* only the I2S FIFO raises a request line here */
        if ((c->cmd & DMA_CMD_REQ_MASK) >> DMA_CMD_REQ_SHIFT == DMA_REQ_I2S) audio_start(b, n, count);
        return;
    }

    if (c->cmd & DMA_CMD_RAM_TO_PER) {
        /* DMA_TRACE=1: log memory-to-device transfers (block, channel, RAM
         * source, device address, bytes) whose RAM source was not seen
         * before, at most 40 distinct sources. This shows where the firmware
         * keeps the pixels it sends to the video chip, including buffers it
         * switches to later. Off by default. */
        {
            static int trace = -1, lines;
            static uint32_t seen[40];
            int known = 0;
            if (trace < 0) trace = getenv("DMA_TRACE") != NULL;
            for (int k = 0; trace && k < lines; k++) known |= seen[k] == c->ram_addr;
            if (trace && !known && lines < 40) {
                seen[lines++] = c->ram_addr;
                fprintf(stderr, "dma: %d.%d ram %08x -> %08x %u bytes\n", b, n, c->ram_addr, c->per_addr, count);
            }
        }
        memset(buf, 0, count);
        if (!g_dev_replay) mach_ram_read(c->ram_addr, buf, count);
        for (uint32_t off = dev_write_burst(c->per_addr, buf, count, width) ? count : 0; off + width <= count;
             off += width) {
            uint32_t v = 0;
            memcpy(&v, buf + off, width);
            dev_access(c->per_addr, 1, &v, (int)width);
        }
    } else {
        /* The PP502x also copies memory to memory: the "peripheral" address
         * of such a transfer is DRAM, and the firmware uses it to move a
         * decoded buffer into the staging buffer the audio DMA plays from.
         * Reading the source with mach_ram_read (which knows guest DRAM) and
         * device pages) is what makes that copy carry data; reading it as a
         * device register returns zeros and the staging buffer stays empty.
         * A RAM-target transfer is logged once per distinct pair so the use
         * is visible in a run (DMA_TRACE=1). */
        {
            static int trace = -1, lines;
            static uint32_t seen_a[16], seen_b[16];
            int known = 0;
            if (trace < 0) trace = getenv("DMA_TRACE") != NULL;
            for (int k = 0; trace && k < lines; k++) known |= seen_a[k] == c->ram_addr && seen_b[k] == c->per_addr;
            if (trace && !known && lines < 16) {
                seen_a[lines] = c->ram_addr; seen_b[lines] = c->per_addr; lines++;
                fprintf(stderr, "dma: mem-to-mem %08x -> %08x %u bytes\n", c->per_addr, c->ram_addr, count);
            }
        }
        for (uint32_t off = 0; off + width <= count; off += width) {
            uint32_t v = 0;
            if (mach_ram_read(c->per_addr + off, &v, width) < 0)
                dev_access(c->per_addr, 0, &v, (int)width);
            memcpy(buf + off, &v, width);
        }
        if (!g_dev_replay) mach_ram_write(c->ram_addr, buf, count);
    }
    /* START stays set: the firmware clears it itself */
    c->status = DMA_STATUS_INTR;
    if (c->cmd & DMA_CMD_INTR) dma_update_irq(b);
}

void dma_reset(void) {
    memset(dma, 0, sizeof dma);
    memset(g_audio_end, 0, sizeof g_audio_end);
    g_audio_free_at = 0;
    g_audio_frac = 0;
    g_audio_next = 0;
}

void dma_access(int b, uint32_t off, int is_write, uint32_t *value) {
    struct dma_block *s = &dma[b];
    if (off < DMA_CHANNEL_BASE) {
        if (is_write) {
            if (off == DMA_MASTER_CONTROL) s->master_control = *value;
            else if (off == DMA_REQ_STATUS) s->req_status = *value;
            return;
        }
        *value = 0;
        if (off == DMA_MASTER_CONTROL) {
            *value = s->master_control;
        } else if (off == DMA_MASTER_STATUS) {
            for (int i = 0; i < DMA_NUM_CHANNELS; i++)
                if (s->chan[i].status & DMA_STATUS_BUSY) *value |= 1u << (DMA_MASTER_STATUS_CH0 + i);
        } else if (off == DMA_REQ_STATUS) {
            *value = s->req_status;
        }
        return;
    }
    unsigned n = (off - DMA_CHANNEL_BASE) / DMA_CHANNEL_STRIDE;
    if (n >= DMA_NUM_CHANNELS) {                    /* no such channel */
        if (!is_write) *value = 0;
        return;
    }
    struct dma_chan *c = &s->chan[n];
    uint32_t reg = off % DMA_CHANNEL_STRIDE;
    if (is_write) {
        switch (reg) {
        case DMA_CMD: {
            uint32_t prev = c->cmd;
            uint32_t v = *value;
            if ((v & DMA_CMD_WAIT_REQ) &&
                ((v & DMA_CMD_REQ_MASK) >> DMA_CMD_REQ_SHIFT) == DMA_REQ_I2S)
                v &= ~3u; /* Hardware I2S DMA moves 32-bit stereo frames; mask bits [1:0] on write so guest read-back matches. */
            c->cmd = v;
            if ((v & DMA_CMD_START) && !(prev & DMA_CMD_START)) dma_run(b, (int)n);
            else if (!(v & DMA_CMD_START)) audio_stop(b, (int)n);
            break;
        }
        case DMA_RAM_ADDR: c->ram_addr = *value; break;
        case DMA_RAM_DESC: c->ram_desc = *value; break;
        case DMA_PER_ADDR: c->per_addr = *value; break;
        case DMA_PER_DESC: c->per_desc = *value; break;
        default: break;                             /* STATUS is read-only */
        }
        return;
    }
    switch (reg) {
    case DMA_CMD: *value = c->cmd; break;
    case DMA_STATUS:                                /* a read acknowledges the interrupt */
        *value = c->status;
        c->status &= ~DMA_STATUS_INTR;
        dma_update_irq(b);
        break;
    case DMA_RAM_ADDR: *value = c->ram_addr; break;
    case DMA_RAM_DESC: *value = c->ram_desc; break;
    case DMA_PER_ADDR: *value = c->per_addr; break;
    case DMA_PER_DESC: *value = c->per_desc; break;
    default: *value = 0; break;
    }
}

int dma_snapshot(FILE *f, int save) {
    return snap_rw(f, dma, sizeof dma, save) || snap_rw(f, g_audio_end, sizeof g_audio_end, save) ||
           snap_rw(f, &g_audio_free_at, sizeof g_audio_free_at, save) ||
           snap_rw(f, &g_audio_frac, sizeof g_audio_frac, save) || snap_rw(f, &g_audio_next, sizeof g_audio_next, save);
}
