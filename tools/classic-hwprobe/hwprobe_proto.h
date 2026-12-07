/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Shared wire and disk schema for S5L8702 hardware telemetry (`hwprobe.rvx`)
 * and the host probe CLI (`tools/classic-probe`).
 *
 * Pure POD structs and constants so both the thumb firmware extension and the
 * host Python/C test code share exact offsets and invariants.
 */
#ifndef HWPROBE_PROTO_H
#define HWPROBE_PROTO_H

#include <stdint.h>

#define HWPROBE_MAGIC_INFO 0x444F5056u /* "VPOD" little-endian */
#define HWPROBE_MAGIC_SNAP 0x53505748u /* "HWPS" little-endian */
#define HWPROBE_MAGIC_TRAC 0x52545748u /* "HWTR" little-endian */
#define HWPROBE_PROTO_VER  1u

/* USB EP0 vendor requests (`bmRequestType` 0xC0 IN / 0x40 OUT). Disjoint from
 * the stock Apple vendor command 0x40. */
enum {
    HWPROBE_REQ_PING       = 0xD0u, /* IN:  returns struct hwprobe_info (<= 64 B) */
    HWPROBE_REQ_SET_ADDR   = 0xD1u, /* OUT: sets 32-bit peek_addr = (wValue<<16)|wIndex */
    HWPROBE_REQ_PEEK       = 0xD2u, /* IN:  reads <= 64 B at peek_addr and advances */
    HWPROBE_REQ_DRAIN_RING = 0xD3u, /* IN:  drains up to 2 hwprobe_event records (48 B) */
    HWPROBE_REQ_CONTROL    = 0xD4u, /* OUT: control verb in wValue, arg in wIndex */
};

/* Control subcommands for HWPROBE_REQ_CONTROL (`wValue`). */
enum {
    HWPROBE_CTL_SNAPSHOT   = 1u, /* capture immediate MMIO/sys snapshot into buffer */
    HWPROBE_CTL_TRACE_MASK = 2u, /* set active event trace mask to wIndex */
    HWPROBE_CTL_CLEAR_RING = 3u, /* reset ring indices and drop counter */
    HWPROBE_CTL_CHARGE_ONLY = 4u, /* wIndex&1: reject SET_CONFIGURATION(1) (MSC) */
    HWPROBE_CTL_FLUSH_DISK = 5u, /* request timer/idle flush of snapshot+trace to FAT32 */
};

/* Info / trace mask / mode flags. */
enum {
    HWPROBE_FLAG_CHARGE_ONLY = (1u << 0),
    HWPROBE_FLAG_FLUSH_REQ   = (1u << 1),
    HWPROBE_FLAG_SNAP_VALID  = (1u << 2),
};

/* Event trace kinds (`hwprobe_event.kind`) and mask bits (`1u << kind`). */
enum {
    HWPROBE_EV_BOOT      = 0u,
    HWPROBE_EV_USB_SETUP = 1u,
    HWPROBE_EV_WHEEL     = 2u,
    HWPROBE_EV_UI_MSG    = 3u,
    HWPROBE_EV_DISP      = 4u,
    HWPROBE_EV_AUDIO     = 5u,
    HWPROBE_EV_PLAYER    = 6u,
    HWPROBE_EV_DISKMODE  = 7u,
    HWPROBE_EV_HOLD      = 8u,
    HWPROBE_EV_SNAP      = 9u,
    HWPROBE_EV_DRAW      = 10u, /* display layer commit / draw path */
};

#define     HWPROBE_DEFAULT_MASK ((1u << HWPROBE_EV_BOOT) | (1u << HWPROBE_EV_USB_SETUP) | \
                              (1u << HWPROBE_EV_WHEEL) | (1u << HWPROBE_EV_UI_MSG) | \
                              (1u << HWPROBE_EV_DISP) | (1u << HWPROBE_EV_PLAYER) | \
                              (1u << HWPROBE_EV_DISKMODE) | (1u << HWPROBE_EV_HOLD) | \
                              (1u << HWPROBE_EV_SNAP) | (1u << HWPROBE_EV_DRAW))

#define HWPROBE_RING_CAP 2048u /* power of two: 48 KiB DRAM ring */

/* On-disk trace segments. A flush writes the next segment and wraps, so the
 * disk keeps the last HWPROBE_TRACE_SEGS flushes instead of one overwritten
 * file. Must be a power of two; the host orders segments by `seq`. */
#define HWPROBE_TRACE_SEGS 8u

/* EP0 PING reply (`<= 64` bytes to fit Apple's EP0 control DMA buffer). */
struct hwprobe_info {
    uint32_t magic;       /* HWPROBE_MAGIC_INFO */
    uint16_t proto_ver;   /* HWPROBE_PROTO_VER */
    uint16_t flags;       /* HWPROBE_FLAG_* */
    uint32_t ts_us;       /* 1 MHz Timer E (0x3C7000B4) */
    uint32_t ring_used;   /* events currently readable in ring */
    uint32_t ring_dropped;/* events overwritten since last clear */
    uint32_t trace_mask;  /* active event bitmask */
    uint32_t peek_addr;   /* current auto-incrementing PEEK cursor */
    uint32_t snap_addr;   /* DRAM base address of latest snapshot */
    uint32_t snap_bytes;  /* byte length of latest snapshot */
    uint32_t snap_count;  /* total snapshots captured */
    uint32_t reserved;    /* zero; the record is 44 bytes */
};

/* One 24-byte logic-analyzer event in the lock-free DRAM ring. */
struct hwprobe_event {
    uint32_t ts_us;
    uint16_t kind;
    uint16_t flags;
    uint32_t a0;
    uint32_t a1;
    uint32_t a2;
    uint32_t a3;
};

/* Tagged MMIO / system snapshot file or DRAM image (`HWPS` v1). */
struct hwprobe_snap_hdr {
    uint32_t magic;       /* HWPROBE_MAGIC_SNAP */
    uint16_t version;     /* 1 */
    uint16_t n_blocks;    /* number of hwprobe_snap_blk records following */
    uint32_t ts_us;
    uint32_t cpsr;
    uint32_t sctlr;
    uint32_t ttbr0;
    uint32_t hwvr;        /* *(uint32_t *)(0x2203FE84) */
    uint32_t flags;
    uint32_t ring_used;
    uint32_t ring_dropped;
    uint32_t total_bytes; /* header + all blocks + payloads */
};

struct hwprobe_snap_blk {
    uint32_t base_addr;
    uint32_t byte_len;    /* followed immediately by byte_len/4 uint32_t words */
};

/* On-disk trace segment header (`trace.N.bin`, followed by count events).
 * Version 2 adds the rotation sequence and the first event's timestamp; a
 * version 1 header (20 bytes) is still decoded by the host. */
struct hwprobe_trace_hdr {
    uint32_t magic;       /* HWPROBE_MAGIC_TRAC */
    uint16_t version;     /* 2 */
    uint16_t reserved;
    uint32_t ts_us;       /* flush time */
    uint32_t count;
    uint32_t dropped;
    uint32_t seq;         /* monotonic flush sequence, resets at boot */
    uint32_t first_ts;    /* timestamp of the first event in this segment */
};

/* Pure inline ring and range helpers shared between firmware and host tests. */
static inline uint32_t hwprobe_ring_used(uint32_t wr, uint32_t rd) {
    return wr - rd;
}

static inline int hwprobe_push_event(struct hwprobe_event *ring,
                                     uint32_t *wr, uint32_t *rd,
                                     uint32_t *dropped,
                                     uint32_t ts_us, uint16_t kind,
                                     uint16_t flags,
                                     uint32_t a0, uint32_t a1,
                                     uint32_t a2, uint32_t a3) {
    if (!ring) return 0;
    if (*wr - *rd >= HWPROBE_RING_CAP) {
        *rd = *wr - HWPROBE_RING_CAP + 1u;
        (*dropped)++;
    }
    struct hwprobe_event *e = &ring[*wr & (HWPROBE_RING_CAP - 1u)];
    e->ts_us = ts_us;
    e->kind = kind;
    e->flags = flags;
    e->a0 = a0;
    e->a1 = a1;
    e->a2 = a2;
    e->a3 = a3;
    (*wr)++;
    return 1;
}

/* Commit a flush's read cursor only if neither a full-ring push nor a
 * DRAIN_RING consumer advanced it since the flush started. Call with
 * interrupts off; returns 1 when the cursor moved. */
static inline int hwprobe_commit_read(uint32_t *rd, uint32_t start, uint32_t end) {
    if (*rd != start) return 0;
    *rd = end;
    return 1;
}

/* A CLEAR_RING bumps a generation; a flush that began before the clear must
 * not commit its now-stale cursor. */
static inline int hwprobe_commit_read_gen(uint32_t *rd, uint32_t start, uint32_t end,
                                          uint32_t gen_now, uint32_t gen_start) {
    if (gen_now != gen_start) return 0;
    return hwprobe_commit_read(rd, start, end);
}

static inline uint32_t hwprobe_drain_events(const struct hwprobe_event *ring,
                                          uint32_t wr, uint32_t *rd,
                                          struct hwprobe_event *out,
                                          uint32_t max_out) {
    uint32_t n = 0;
    if (!ring || !out) return 0;
    while (n < max_out && *rd != wr) {
        out[n++] = ring[*rd & (HWPROBE_RING_CAP - 1u)];
        (*rd)++;
    }
    return n;
}

#endif /* HWPROBE_PROTO_H */
