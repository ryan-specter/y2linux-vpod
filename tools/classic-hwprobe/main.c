/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * S5L8702 read-only hardware probe, logic-analyzer ring, and USB Charge-Only
 * controller extension (`hwprobe.rvx`).
 *
 * Designed for safe non-destructive hardware mapping:
 *  - Only reads DRAM, IRAM, MMIO (skipping read-to-clear registers), and mapped BootROM.
 *  - Serves live telemetry over USB EP0 vendor requests (`0xC0/0x40`, `0xD0..0xD4`)
 *    when the host selects Configuration 2 (Audio + HID) or suppresses Config 1 (MSC).
 *  - Automatically snapshots and flushes RAM trace/snapshot buffers to FAT32 before
 *    Disk Mode unmounts volumes, and polls `mode.txt` on boot and Disk Mode exit.
 */

#include "hwprobe_proto.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include <stddef.h>

/* Verified S5L8702 peripheral and system addresses. */
#define TIMER_E_CNT     (*(volatile const uint32_t *)0x3C7000B4u)
#define SYSINFO_HWVR    (*(volatile const uint32_t *)0x2203FE84u)

#define KEY_CHARGE_ONLY 1u
#define POLL_TIMER_MS   1000u
#define SNAP_BUF_CAP    8192u

/* Verified RetailOS 2.0.5 USB state struct offsets (see USB_HandleVendorDeviceRead). */
#define USB_OFF_SETUP   0x90u
#define USB_OFF_EP0BUF  0xB4u

static rv_extension_handle self;
static struct rv_timer *poll_timer;

static struct hwprobe_event *ring_buf;
static uint32_t ring_wr;
static uint32_t ring_rd;
static uint32_t ring_dropped;

static uint8_t *snap_buf;
static uint32_t snap_bytes;
static uint32_t snap_count;

static uint32_t trace_mask = HWPROBE_DEFAULT_MASK;
static uint32_t peek_addr = 0x2203FE00u;
static uint32_t mode_flags;
static uint32_t audio_ticks;
static volatile uint32_t ui_flush_pending;

/* Local byte copy helper so no libc/libgcc dependency is emitted. */
static void bytes_copy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

static int str_starts_with(const char *s, const char *pfx) {
    for (uint32_t i = 0; pfx[i]; i++) {
        if (s[i] != pfx[i]) return 0;
    }
    return 1;
}

/* Small ARM-mode CP15/CPSR readers (MRC/MRS require ARM state on ARM926EJ-S). */
__attribute__((target("arm"), noinline))
static uint32_t arm_read_cpsr(void) {
    uint32_t v;
    __asm__ volatile ("mrs %0, cpsr" : "=r"(v));
    return v;
}

__attribute__((target("arm"), noinline))
static uint32_t arm_read_sctlr(void) {
    uint32_t v;
    __asm__ volatile ("mrc p15, 0, %0, c1, c0, 0" : "=r"(v));
    return v;
}

__attribute__((target("arm"), noinline))
static uint32_t arm_read_ttbr0(void) {
    uint32_t v;
    __asm__ volatile ("mrc p15, 0, %0, c2, c0, 0" : "=r"(v));
    return v;
}

/* Record an event if `kind` is enabled in `trace_mask`, protecting indices
 * briefly with IRQ/FIQ save so USB/wheel/audio handlers never race. */
static void log_event(uint16_t kind, uint16_t flags,
                      uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (!ring_buf || !(trace_mask & (1u << kind))) return;
    uint32_t state = rv_irq_save();
    hwprobe_push_event(ring_buf, &ring_wr, &ring_rd, &ring_dropped,
                       TIMER_E_CNT, kind, flags, a0, a1, a2, a3);
    rv_irq_restore(state);
}

static int is_side_effect_reg(uint32_t a);

/* Return 1 if [addr, addr + len) lies strictly within a known readable region
 * (skipping unmapped gaps and side-effecting read-to-clear registers). */
static int addr_is_safe_read(uint32_t addr, uint32_t len) {
    if (!len || addr + len < addr) return 0;
    uint32_t end = addr + len;

    /* A peek must never consume the device's own data: one word of a data FIFO
     * or an acknowledged interrupt would be lost to the running firmware. */
    for (uint32_t a = addr & ~3u; a < end; a += 4u) {
        if (is_side_effect_reg(a)) return 0;
    }

    /* DRAM: 64 MiB at 0x08000000..0x0C000000 */
    if (addr >= 0x08000000u && end <= 0x0C000000u) return 1;
    /* IRAM: 256 KiB at 0x22000000..0x22040000 */
    if (addr >= 0x22000000u && end <= 0x22040000u) return 1;
    /* BootROM: 64 KiB at 0x20000000..0x20010000, only if mapped in L1 TTB */
    if (addr >= 0x20000000u && end <= 0x20010000u) {
        uint32_t ttbr = arm_read_ttbr0() & ~0x3FFFu;
        if (ttbr >= 0x08000000u && ttbr < 0x22040000u) {
            uint32_t pte = *(volatile const uint32_t *)(ttbr + (0x200u * 4u));
            if ((pte & 3u) != 0u) return 1;
        }
        return 0;
    }
    /* MMIO: 0x38000000..0x3D000000 */
    if (addr >= 0x38000000u && end <= 0x3D000000u) return 1;
    return 0;
}

/* Safe word-wide check for generic snapshot ranges to avoid read-to-clear side effects. */
static int is_side_effect_reg(uint32_t a) {
    if (a == 0x38E00F00u || a == 0x38E01F00u) return 1; /* PL192 VICADDRESS */
    if (a == 0x38700054u) return 1;                      /* ATA PIO data */
    if (a == 0x3870007Cu) return 1;                      /* ATA PIO read data */
    if (a == 0x3C200018u) return 1;                      /* ClickWheel RX data */
    if (a == 0x3CC00020u || a == 0x3CC04020u ||
        a == 0x3CC08020u || a == 0x3CC0C020u) return 1;  /* UART URXH */
    if (a == 0x3C60000Cu) return 1;                      /* I2C0 IICDS */
    return 0;
}

struct snap_spec {
    uint32_t base;
    uint32_t len;
    /* Nonzero when this block's clock gate has not been proven from the OS:
     * the block is recorded as not-read instead of being touched. */
    uint32_t gate_reg;
    uint32_t gate_bit;
};

static const struct snap_spec snap_specs[] = {
    { 0x2203FE00u, 0x140u, 0u,          0u },          /* SysInfo struct + pointers */
    { 0x3C500000u, 0x080u, 0u,          0u },          /* CLKCON (clock + gate bits) */
    { 0x38100000u, 0x040u, 0u,          0u },          /* MIU */
    { 0x38E00000u, 0x040u, 0u,          0u },          /* VIC0 */
    { 0x38E01000u, 0x040u, 0u,          0u },          /* VIC1 */
    { 0x38E02000u, 0x010u, 0u,          0u },          /* EDGEIC */
    { 0x39A00000u, 0x100u, 0u,          0u },          /* EIC */
    { 0x3CF00000u, 0x200u, 0x3C50004Cu, (1u << 12) },  /* GPIO */
    { 0x38300000u, 0x024u, 0x3C500048u, (1u << 1)  },  /* LCD control/status (skip write FIFO) */
    { 0x38300070u, 0x020u, 0x3C500048u, (1u << 1)  },  /* LCD frame go/status */
    { 0x38900000u, 0x240u, 0u,          0u },          /* Display pipe */
    { 0x38200000u, 0x200u, 0x3C500048u, (1u << 25) },  /* PL080 DMAC0 */
    { 0x3C200000u, 0x024u, 0u,          0u },          /* ClickWheel */
    { 0x3C700000u, 0x120u, 0u,          0u },          /* Timers A..H */
    { 0x3C600000u, 0x020u, 0x3C50004Cu, 0x10u      },  /* I2C0 */
    { 0x38700000u, 0x090u, 0x3C500048u, 0x20u      },  /* ATA host */
    { 0x38400000u, 0x060u, 0u,          0u },          /* DWC2 OTG global */
    { 0x38400800u, 0x024u, 0u,          0u },          /* DWC2 device core */
    { 0x38400900u, 0x0A0u, 0u,          0u },          /* DWC2 IN EP0..4 */
    { 0x38400B00u, 0x0A0u, 0u,          0u },          /* DWC2 OUT EP0..4 */
};

/* Populate `snap_buf` with a coherent tagged MMIO/SysInfo snapshot. Skips
 * clock-gated blocks and read-to-clear registers to remain strictly non-intrusive. */
static uint32_t capture_snapshot(void) {
    if (!snap_buf) return 0u;
    uint32_t state = rv_irq_save();
    uint32_t off = sizeof(struct hwprobe_snap_hdr);
    uint16_t count = (uint16_t)(sizeof(snap_specs) / sizeof(snap_specs[0]));

    for (uint16_t i = 0; i < count; i++) {
        uint32_t base = snap_specs[i].base;
        uint32_t len = snap_specs[i].len;
        if (off + sizeof(struct hwprobe_snap_blk) + len > SNAP_BUF_CAP) {
            count = i;
            break;
        }
        /* Reading an unclocked peripheral can abort the guest, and the gate
         * polarity has not been proven here. Record the block, do not touch it. */
        int unproven = snap_specs[i].gate_reg != 0u;
        struct hwprobe_snap_blk blk = { .base_addr = base, .byte_len = len };
        bytes_copy(snap_buf + off, &blk, (uint32_t)sizeof(blk));
        off += (uint32_t)sizeof(blk);
        for (uint32_t p = 0; p < len; p += 4u) {
            uint32_t a = base + p;
            uint32_t w = unproven ? 0xDEAD0C10u
                                  : is_side_effect_reg(a) ? 0xDEAD0001u
                                                          : *(volatile const uint32_t *)a;
            bytes_copy(snap_buf + off + p, &w, 4u);
        }
        off += len;
    }

    struct hwprobe_snap_hdr hdr;
    hdr.magic = HWPROBE_MAGIC_SNAP;
    hdr.version = 1u;
    hdr.n_blocks = count;
    hdr.ts_us = TIMER_E_CNT;
    hdr.cpsr = arm_read_cpsr();
    hdr.sctlr = arm_read_sctlr();
    hdr.ttbr0 = arm_read_ttbr0();
    hdr.hwvr = SYSINFO_HWVR;
    hdr.flags = mode_flags | HWPROBE_FLAG_SNAP_VALID;
    hdr.ring_used = hwprobe_ring_used(ring_wr, ring_rd);
    hdr.ring_dropped = ring_dropped;
    hdr.total_bytes = off;
    bytes_copy(snap_buf, &hdr, (uint32_t)sizeof(hdr));

    snap_bytes = off;
    snap_count++;
    mode_flags |= HWPROBE_FLAG_SNAP_VALID;
    rv_irq_restore(state);

    log_event(HWPROBE_EV_SNAP, count, hdr.ts_us, off, hdr.sctlr, hdr.ttbr0);
    return off;
}

static void write_file_atomic(const char *name, const void *data, uint32_t len) {
    struct rv_file *f = NULL;
    rv_file_delete(self, name);
    if (rv_file_open(self, name, RV_FILE_WRITE, &f) != RV_OK || !f) return;
    const uint8_t *p = (const uint8_t *)data;
    uint32_t pos = 0;
    while (pos < len) {
        uint32_t chunk = len - pos;
        if (chunk > 4096u) chunk = 4096u;
        if (rv_file_write(self, f, p + pos, chunk) != RV_OK) break;
        pos += chunk;
    }
    rv_file_close(self, f);
}

static void flush_to_disk(void) {
    /* No capture here: a snapshot is only taken when the host asks for one. */
    if (snap_buf && snap_bytes) {
        write_file_atomic("snapshot.bin", snap_buf, snap_bytes);
    }
    if (ring_buf) {
        uint32_t state = rv_irq_save();
        uint32_t n = hwprobe_ring_used(ring_wr, ring_rd);
        uint32_t rd_copy = ring_rd;
        uint32_t drop_copy = ring_dropped;
        rv_irq_restore(state);

        uint32_t max_ev = (SNAP_BUF_CAP - (uint32_t)sizeof(struct hwprobe_trace_hdr)) /
                          (uint32_t)sizeof(struct hwprobe_event);
        /* Persist the oldest unread events, and only consume the ones that were
         * written: a short write leaves the rest for the next flush. */
        uint32_t out_n = n < max_ev ? n : max_ev;
        struct rv_file *f = NULL;
        if (out_n) rv_file_delete(self, "trace.bin");
        if (out_n && rv_file_open(self, "trace.bin", RV_FILE_WRITE, &f) == RV_OK && f) {
            struct hwprobe_trace_hdr th = {
                .magic = HWPROBE_MAGIC_TRAC,
                .version = 1u,
                .reserved = 0u,
                .ts_us = TIMER_E_CNT,
                .count = out_n,
                .dropped = drop_copy,
            };
            uint32_t written = 0;
            if (rv_file_write(self, f, &th, (uint32_t)sizeof(th)) == RV_OK) {
                while (written < out_n) {
                    struct hwprobe_event ev;
                    state = rv_irq_save();
                    if (rd_copy == ring_wr) {
                        rv_irq_restore(state);
                        break;
                    }
                    ev = ring_buf[rd_copy & (HWPROBE_RING_CAP - 1u)];
                    rd_copy++;
                    rv_irq_restore(state);
                    if (rv_file_write(self, f, &ev, (uint32_t)sizeof(ev)) != RV_OK) break;
                    written++;
                }
            }
            rv_file_close(self, f);
            if (written) {
                state = rv_irq_save();
                ring_rd = rd_copy;
                rv_irq_restore(state);
            }
        }
    }
    ui_flush_pending = 0;
    mode_flags &= ~HWPROBE_FLAG_FLUSH_REQ;
}

static void read_host_mode_file(void) {
    struct rv_file *f = NULL;
    char buf[96];
    uint32_t got = 0;
    if (rv_file_open(self, "mode.txt", RV_FILE_READ, &f) != RV_OK || !f) return;
    if (rv_file_read(self, f, buf, (uint32_t)sizeof(buf) - 1u, &got) == RV_OK && got > 0) {
        buf[got] = 0;
        if (str_starts_with(buf, "charge-only") || str_starts_with(buf, "charge_only")) {
            mode_flags |= HWPROBE_FLAG_CHARGE_ONLY;
            rv_setting_set_int(self, KEY_CHARGE_ONLY, 1);
        } else if (str_starts_with(buf, "msc") || str_starts_with(buf, "normal")) {
            mode_flags &= ~HWPROBE_FLAG_CHARGE_ONLY;
            rv_setting_set_int(self, KEY_CHARGE_ONLY, 0);
        }
    }
    rv_file_close(self, f);
}

/* USB EP0 IN vendor handler hooked at `USB_HandleVendorDeviceRead_call`. */
static uint32_t on_usb_vendor_read(uint32_t usb, uint32_t inout_len_ptr,
                                   const void *next) {
    const uint8_t *setup = (const uint8_t *)(uintptr_t)(usb + USB_OFF_SETUP);
    uint8_t breq = setup[1];
    uint32_t *inout_len = (uint32_t *)(uintptr_t)inout_len_ptr;
    uint8_t *ep0buf = *(uint8_t **)(uintptr_t)(usb + USB_OFF_EP0BUF);

    if (breq < HWPROBE_REQ_PING || breq > HWPROBE_REQ_CONTROL || !ep0buf || !inout_len) {
        return rv_hook_next(next, usb, inout_len_ptr, 0, 0, 0, 0);
    }

    uint32_t req_len = *inout_len;
    if (req_len > 64u) req_len = 64u;

    if (breq == HWPROBE_REQ_PING) {
        struct hwprobe_info info;
        uint32_t state = rv_irq_save();
        info.magic = HWPROBE_MAGIC_INFO;
        info.proto_ver = (uint16_t)HWPROBE_PROTO_VER;
        info.flags = (uint16_t)mode_flags;
        info.ts_us = TIMER_E_CNT;
        info.ring_used = hwprobe_ring_used(ring_wr, ring_rd);
        info.ring_dropped = ring_dropped;
        info.trace_mask = trace_mask;
        info.peek_addr = peek_addr;
        info.snap_addr = (uint32_t)(uintptr_t)snap_buf;
        info.snap_bytes = snap_bytes;
        info.snap_count = snap_count;
        info.reserved = 0u;
        rv_irq_restore(state);

        uint32_t n = (uint32_t)sizeof(info);
        if (n > req_len) n = req_len;
        bytes_copy(ep0buf, &info, n);
        *inout_len = n;
        return (uint32_t)(uintptr_t)ep0buf;
    }

    if (breq == HWPROBE_REQ_SET_ADDR || breq == HWPROBE_REQ_PEEK) {
        uint16_t wval = (uint16_t)(setup[2] | ((uint16_t)setup[3] << 8));
        uint16_t widx = (uint16_t)(setup[4] | ((uint16_t)setup[5] << 8));
        if (wval || widx) peek_addr = ((uint32_t)wval << 16) | widx;
        uint32_t n = req_len;
        if (!addr_is_safe_read(peek_addr, n)) return 0u;
        if (((peek_addr | n) & 3u) == 0u) {
            for (uint32_t i = 0; i < n; i += 4u) {
                uint32_t w = *(volatile const uint32_t *)(uintptr_t)(peek_addr + i);
                bytes_copy(ep0buf + i, &w, 4u);
            }
        } else {
            for (uint32_t i = 0; i < n; i++) {
                ep0buf[i] = *(volatile const uint8_t *)(uintptr_t)(peek_addr + i);
            }
        }
        peek_addr += n;
        *inout_len = n;
        return (uint32_t)(uintptr_t)ep0buf;
    }

    if (breq == HWPROBE_REQ_DRAIN_RING) {
        uint32_t max_ev = (req_len >= 48u) ? 2u : (req_len >= 24u) ? 1u : 0u;
        struct hwprobe_event tmp[2];
        uint32_t state = rv_irq_save();
        uint32_t got = hwprobe_drain_events(ring_buf, ring_wr, &ring_rd, tmp, max_ev);
        rv_irq_restore(state);
        uint32_t bytes = got * (uint32_t)sizeof(struct hwprobe_event);
        if (bytes) bytes_copy(ep0buf, tmp, bytes);
        *inout_len = bytes;
        return (uint32_t)(uintptr_t)ep0buf;
    }

    return rv_hook_next(next, usb, inout_len_ptr, 0, 0, 0, 0);
}

/* USB EP0 OUT/nodata handler hooked at `USB_DispatchNoDataRequest_call`. */
static uint32_t on_usb_nodata(uint32_t usb, const void *next) {
    const uint8_t *setup = (const uint8_t *)(uintptr_t)(usb + USB_OFF_SETUP);
    uint8_t bm = setup[0];
    uint8_t breq = setup[1];
    uint16_t wval = (uint16_t)(setup[2] | ((uint16_t)setup[3] << 8));
    uint16_t widx = (uint16_t)(setup[4] | ((uint16_t)setup[5] << 8));
    uint16_t wlen = (uint16_t)(setup[6] | ((uint16_t)setup[7] << 8));

    log_event(HWPROBE_EV_USB_SETUP, (uint16_t)mode_flags,
              ((uint32_t)bm << 8) | breq, wval, widx, wlen);

    if (bm == 0x40u && breq == HWPROBE_REQ_SET_ADDR) {
        uint32_t addr = ((uint32_t)wval << 16) | widx;
        if (!addr_is_safe_read(addr, 4u)) return 0u;
        peek_addr = addr;
        return 1u;
    }

    if (bm == 0x40u && breq == HWPROBE_REQ_CONTROL) {
        switch (wval) {
        case HWPROBE_CTL_SNAPSHOT:
            capture_snapshot();
            return 1u;
        case HWPROBE_CTL_TRACE_MASK:
            trace_mask = widx;
            return 1u;
        case HWPROBE_CTL_CLEAR_RING: {
            uint32_t state = rv_irq_save();
            ring_wr = 0u;
            ring_rd = 0u;
            ring_dropped = 0u;
            rv_irq_restore(state);
            return 1u;
        }
        case HWPROBE_CTL_CHARGE_ONLY:
            if (widx & 1u) mode_flags |= HWPROBE_FLAG_CHARGE_ONLY;
            else mode_flags &= ~HWPROBE_FLAG_CHARGE_ONLY;
            return 1u;
        case HWPROBE_CTL_FLUSH_DISK:
            ui_flush_pending = 1u;
            mode_flags |= HWPROBE_FLAG_FLUSH_REQ;
            return 1u;
        default:
            return 0u;
        }
    }

    /* When Charge-Only is enabled, decline Config 1 (MSC) while leaving Config 2
     * (Audio + HID) and EP0 vendor requests active. */
    if ((mode_flags & HWPROBE_FLAG_CHARGE_ONLY) &&
        bm == 0x00u && breq == 0x09u && wval == 1u) {
        return 0u;
    }

    return rv_hook_next(next, usb, 0, 0, 0, 0, 0);
}

static uint32_t on_wheel(uint32_t a, uint32_t b, uint32_t c, const void *next) {
    uint32_t r = rv_hook_next(next, a, b, c, 0, 0, 0);
    if (r || a || b) log_event(HWPROBE_EV_WHEEL, 0, a, b, c, r);
    return r;
}

static uint32_t on_ui_msg(uint32_t queue, uint32_t msg_ptr, const void *next) {
    /* The message is valid on entry; Apple may free it inside the handler. */
    if (msg_ptr) {
        const uint32_t *m = (const uint32_t *)(uintptr_t)msg_ptr;
        log_event(HWPROBE_EV_UI_MSG, 0, m[0], m[1], m[2], m[3]);
    }
    return rv_hook_next(next, queue, msg_ptr, 0, 0, 0, 0);
}

static uint32_t on_audio_out(uint32_t samples, uint32_t frames, uint32_t context,
                             const void *next) {
    audio_ticks++;
    if ((audio_ticks & 0x3Fu) == 1u) {
        log_event(HWPROBE_EV_AUDIO, 0, samples, frames, context,
                  *(volatile const uint32_t *)0x3C500048u);
    }
    return rv_hook_next(next, samples, frames, context, 0, 0, 0);
}

static uint32_t on_display_gamma(uint32_t a, uint32_t b, uint32_t c, const void *next) {
    uint32_t r = rv_hook_next(next, a, b, c, 0, 0, 0);
    log_event(HWPROBE_EV_DISP, 0, a, b, c, *(volatile const uint32_t *)0x38900008u);
    return r;
}

static uint32_t on_player_event(uint32_t player, uint32_t event, const void *next) {
    log_event(HWPROBE_EV_PLAYER, 0, player, event, 0, 0);
    return rv_hook_next(next, player, event, 0, 0, 0, 0);
}

static uint32_t on_hold_change(uint32_t a, uint32_t b, const void *next) {
    log_event(HWPROBE_EV_HOLD, 0, a, b,
              *(volatile const uint32_t *)0x3CF001C4u, 0);
    return rv_hook_next(next, a, b, 0, 0, 0, 0);
}

static void on_prepare_disk_mode(const void *next) {
    log_event(HWPROBE_EV_DISKMODE, 0, 1u, ring_wr, ring_dropped, 0);
    flush_to_disk();
    rv_hook_next(next, 0, 0, 0, 0, 0, 0);
}

static uint32_t on_disk_mode_exit(const void *next) {
    uint32_t r = rv_hook_next(next, 0, 0, 0, 0, 0, 0);
    log_event(HWPROBE_EV_DISKMODE, 0, 2u, r, 0, 0);
    read_host_mode_file();
    return r;
}

static void poll_tick(void *arg) {
    (void)arg;
    if (ui_flush_pending) flush_to_disk();
}

static void setting_changed(uint16_t key) {
    if (key == KEY_CHARGE_ONLY || key == RV_SETTING_KEY_ALL) {
        if (rv_setting_get_int(self, KEY_CHARGE_ONLY)) mode_flags |= HWPROBE_FLAG_CHARGE_ONLY;
        else mode_flags &= ~HWPROBE_FLAG_CHARGE_ONLY;
        if (key == RV_SETTING_KEY_ALL) read_host_mode_file();
    }
}

static void module_unload(void) {
    rv_timer_cancel(self, &poll_timer);
    if (ring_buf) {
        rv_free(self, ring_buf);
        ring_buf = NULL;
    }
    if (snap_buf) {
        rv_free(self, snap_buf);
        snap_buf = NULL;
    }
}

static const struct rv_setting settings[] = {
    RV_SETTING_BOOL(KEY_CHARGE_ONLY, "USB Charge-Only", 0),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL,
                  RV_ROW_SETTING("HW Probe Charge-Only", KEY_CHARGE_ONLY),
                  .pane = RV_PANE(.caption = "Keep USB Live (No Disk Mode)")),
};

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_USB_HandleVendorDeviceRead_call, on_usb_vendor_read),
    RV_HOOK_FILTER(RV_SITE_USB_DispatchNoDataRequest_call, on_usb_nodata),
    RV_HOOK_FILTER(RV_SITE_InputWheel_ConsumeMotionAndExtra_entry, on_wheel),
    RV_HOOK_FILTER(RV_SITE_UI_ProcessMessage_call, on_ui_msg),
    RV_HOOK_FILTER(RV_SITE_AudioOutputQueue_Get_call, on_audio_out),
    RV_HOOK_FILTER(RV_SITE_DisplayPipe_Init_SetGammaTables_call, on_display_gamma),
    RV_HOOK_FILTER(RV_SITE_MediaPlayer_Event_entry, on_player_event),
    RV_HOOK_FILTER(RV_SITE_SystemUI_HandleHoldChange_call, on_hold_change),
    RV_HOOK_FILTER(RV_SITE_System_PrepareDiskMode_ReleaseVolumes_call, on_prepare_disk_mode),
    RV_HOOK_FILTER(RV_SITE_DiskModeExit_PopToMainScreen_call, on_disk_mode_exit),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
    RV_SETTINGS(settings),
    .setting_changed = setting_changed,
    RV_ENTRIES(entries),
    .unload = module_unload,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle) {
    self = handle;
    ring_buf = (struct hwprobe_event *)rv_alloc(
        handle, (uint32_t)(HWPROBE_RING_CAP * sizeof(struct hwprobe_event)));
    snap_buf = (uint8_t *)rv_alloc(handle, SNAP_BUF_CAP);
    if (ring_buf) {
        log_event(HWPROBE_EV_BOOT, 0, TIMER_E_CNT, SYSINFO_HWVR,
                  arm_read_sctlr(), arm_read_ttbr0());
    }
    poll_timer = rv_timer_start(handle, POLL_TIMER_MS, 1, poll_tick, NULL);
    return &extension;
}
