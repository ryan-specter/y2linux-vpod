/* S5L8702 machine model for the native ARMv7 Y2 runtime (runner-y2).
 *
 * Models the S5L8702 SoC memory map, ARM926EJ-S CP15 registers, dual PL192
 * VIC + EDGEIC, Timers A..H (12 MHz ECLK / 1 MHz TECNT), ClickWheel, LCD/DISP
 * 320x240 RGB565 frame pipeline, I2C0 + PCF50635 PMU + CS42L55 DAC, PL080 DMAC +
 * I2S0 real-time audio stream, CE-ATA storage via mach_disk_*, SPI0 NOR
 * bootflash, GPIO hold/sense, DWC2 USB stub, and 0x101 radio hypercalls.
 *
 * Memory map stays disjoint from Video PP502x; selection is a startup switch
 * (s5l8702_enabled()), so Video paths are untouched when Classic is inactive.
 */
#ifndef S5L8702_H
#define S5L8702_H

#include <stddef.h>
#include <stdint.h>
#include "armemu.h"

struct vcpu;   /* the live core, needed by the reset entry point below */

#define S5L_DRAM_BASE        0x08000000u
#define S5L_DRAM_DEFAULT_MB  64u
#define S5L_DRAM_MAX_MB      256u        /* stops at 0x18000000 below eapp game section & PV_BASE 0x21000000 */
#define S5L_DRAM_UNCACHED48  0x48000000u /* Rockbox MMU uncached DRAM mirror */
#define S5L_DRAM_UNCACHED88  0x88000000u /* S5L8702 uncached DRAM mirror */

#define S5L_IRAM_BASE        0x22000000u
#define S5L_IRAM_SIZE        0x00040000u /* 256 KiB (IRAM0 128K + IRAM1 128K) */
#define S5L_IRAM_UNCACHED40  0x40000000u /* Rockbox MMU uncached PA 0 mirror */
#define S5L_IRAM_UNCACHED62  0x62000000u /* S5L8702 uncached IRAM mirror */
#define S5L_NOR_BASE         0x20000000u
#define S5L_NOR_SIZE         0x00100000u /* 1 MiB NOR flash window */

/* Enable or query S5L8702 Classic mode (must be decided before mapping RAM). */
void s5l8702_select(int on);
int  s5l8702_enabled(void);

/* Inspect startup env / /data/podium/guest/identity / binary header at path to
 * decide whether Classic S5L8702 mode should be activated. Returns 1 if active. */
int  s5l8702_detect_at_startup(const char *image_path);

/* Check whether a guest address range overlaps any S5L8702 direct-mapped RAM
 * or IRAM window (used by main.c host mapping conflict check). */
void s5l8702_guest_ranges(const uint32_t **starts, const uint32_t **ends, size_t *count);

/* The DRAM size the machine is told to have, from VPOD_CLASSIC_RAM_MB with the
 * clamps the mapping applies. Safe before s5l8702_init_memory, so a diagnostic
 * that runs early reads the configured size and not a constant. */
uint32_t s5l8702_dram_bytes(void);

/* Reserve the peripheral window 0x38000000..0x40000000 with PROT_NONE so a
 * host mapping (in practice the upward-growing heap) can never make a native
 * guest MMIO access read or write host memory. Idempotent. Returns 0 on
 * success; on non-Linux host builds there is no native guest code, so it is a
 * no-op that returns 0. */
int  s5l8702_reserve_peripherals(void);

/* Allocate backing memfds and mmap all S5L8702 DRAM + IRAM + alias regions.
 * Reserves the peripheral window first. Sets *page0_mapped to 1 if VA
 * 0..0x2000 was mappable, else 0. Returns 0 on success. */
int  s5l8702_init_memory(int *page0_mapped);

/* The volume behind the drive, in the logical block the ATA model derives from
 * the partition table, and the unit's serial as the guest's SysInfo holds it.
 * The USB mass-storage function answers a host in exactly these units. */
uint32_t    s5l8702_disk_block_bytes(void);
uint64_t    s5l8702_disk_blocks(void);
void        s5l8702_disk_read(uint64_t lba, uint32_t n, void *buf);
void        s5l8702_disk_write(uint64_t lba, uint32_t n, const void *buf);
/* Mirror every dirty sector of the in-RAM write-back overlay to its store. */
void        s5l8702_disk_flush(void);
const char *s5l8702_serial(void);
/* The FireWire GUID as 16 hex digits; the USB iSerial string of a real unit. */
const char *s5l8702_guid(void);

/* Evaluate the PMU cable level and latch a rising edge. The PCF50635 does this
 * in hardware, so it must happen without the guest asking; the runner's
 * housekeeping calls it, because the guest stops polling after boot. */
void s5l8702_pmu_tick(void);

/* Make the guest write its settings the way an owner would: external power
 * goes away and Play is held until the guest sleeps or switches off.
 * S5L_SAVE_SLEEP keeps the guest asleep afterwards and is skipped while music
 * plays, while the hold switch is on, or when no input came since the last
 * save; S5L_SAVE_EXIT always runs and lifts the hold switch;
 * S5L_SAVE_WAKE gives power back and wakes the guest. `now` is host
 * microseconds on the same clock for both calls. */
enum { S5L_SAVE_WAKE, S5L_SAVE_SLEEP, S5L_SAVE_EXIT };
void s5l8702_save_request(int what, uint64_t now);
/* Advance the sequence from housekeeping. Returns S5L_SAVE_SLEEP once when the
 * disk should be flushed, S5L_SAVE_EXIT when the runner should flush and exit
 * (also after the guest switched itself off), otherwise 0. */
int  s5l8702_save_poll(uint64_t now);

/* Populate runner mach_direct[] for S5L8702 DRAM and IRAM aliases. */
void s5l8702_update_direct(uint8_t *direct, int page0_mapped);

/* Return host pointer inside DRAM or IRAM for guest addr..addr+len, else NULL. */
uint8_t *s5l8702_ram_ptr(uint32_t addr, uint32_t len);
/* Host backing-store windows for the interpreter and JIT fast RAM path. */
struct interp_ram;
int s5l8702_ram_regions(struct interp_ram *out, int max);
/* Monotonic counter incremented whenever RAM windows or MMU section aliases change. */
uint32_t s5l8702_ram_gen(void);
/* Live MMU 1 MiB section aliases (for JIT g_ram_lut on hosts without fixed mmap). */
int s5l8702_alias_count(void);
int s5l8702_alias_get(int idx, uint32_t *va, uint8_t **host, uint32_t *size);
int s5l8702_vpu_on(void);       /* 1: the guest's own VPU decodes films (Video setting off or VPOD_VPU=1) */

/* The planar-YUV video plane the guest display controller has programmed.
 * A host decoder writes its Y/U/V frame into these guest buffers and the next
 * compose shows it beneath the guest's own UI. Zero when the guest has no
 * active format-8/9/10 layer. Geometry, stride and subsampling come from the
 * DISP registers, not from a per-firmware table. */
struct s5l_video_plane {
    uint8_t *y, *u, *v;
    int width, height;      /* luma source size */
    int y_stride, uv_stride;
    int subsample;          /* 420, 422 or 444 */
    int format;             /* descriptor format code 8, 9 or 10 */
};
int s5l8702_video_plane(struct s5l_video_plane *out);

/* Write one decoded RGB565 frame into that plane, scaling to the source
 * geometry the guest programmed. This is the decoder sink for firmware that
 * draws its own movie UI: the next compose shows the frame underneath it.
 * 1 wrote the frame, 0 not Classic mode, -1 Classic but no active plane,
 * -2 the guest repointed the decoder-owned plane (stop the decoder). */
int s5l8702_video_write_rgb565(const uint8_t *rgb, int width, int height);

/* Write one decoded planar YUV420 frame (Y, then U, then V, all tight) into
 * that plane. This is the fast path used by the host decoder; the same return
 * values as s5l8702_video_write_rgb565(). */
int s5l8702_video_write_yuv(const uint8_t *yuv, int width, int height);

/* Tell the composer a host decoder owns the Classic video plane (1) or has
 * released it (0). While owned, the video plane is composed only after a host
 * frame has been written into the current plane signature; stale guest YUV
 * buffers (menu backdrop art, Ken Burns cover) stay hidden until then. */
void s5l8702_video_set_decoder_active(int active);

/* 1 when the current video plane holds a host-written frame (or no host
 * decoder owns the plane); 0 when the decoder owns it but the guest points
 * the plane at a different buffer or layout without a host frame yet. */
int s5l8702_video_frame_valid(void);

/* 1 when the current plane still has the movie layout the host decoder owns. */
int s5l8702_video_layout_held(void);

/* Return alternate executable host address for guest VA 0..0x2000 when page 0
 * could not be mmap'd, else 0. */
uint32_t s5l8702_exec_alias(uint32_t pc);

/* Load a Classic OS image (Rockbox ipod6g .ipod/.bin, Apple osos-2.0.5, or
 * Reprise .bin/.body with appended tail payload), install SysCfg + BootInfo,
 * patch privileged instructions, and populate *cpu with entry PC/SP/CPSR.
 * Returns 0 on success, -1 on error. */
int  s5l8702_load_image(const char *path, struct arm_cpu *cpu);

/* Guest memory and MMIO read/write entry points (`size` in {1, 2, 4}). */
int  s5l8702_mem_read(uint32_t addr, int size, uint32_t *val);
int  s5l8702_mem_write(uint32_t addr, int size, uint32_t val);

/* Instruction fetch fallback for non-direct ranges (e.g., page 0 when unmapped). */
int  s5l8702_fetch(uint32_t pc, uint32_t *word);

/* ARM926EJ-S CP15 MCR/MRC handler for interp_env.coprocessor. Returns 1 if handled. */
int  s5l8702_cp15_op(void *ctx, struct arm_cpu *c, uint32_t insn);

/* Interrupt, timer, sleep/WFI, input, display, and status integration hooks. */
int  s5l8702_irq_pending(void);
int  s5l8702_fiq_pending(void);
int  s5l8702_irq_line(void);
void s5l8702_note_irq(int line);
int  s5l8702_sleeping(void);
void s5l8702_wake(void);
int  s5l8702_backlight_level(void);
int  s5l8702_audio_active(void);
uint64_t s5l8702_dsp_jobs(void);
void s5l8702_set_movie_audio_rate(unsigned rate);
void s5l8702_dsp_decoded_rate(unsigned hz);

void s5l8702_tick(uint64_t now_us);
uint64_t s5l8702_next_deadline_us(void);

void s5l8702_wheel_key(char ch);
void s5l8702_wheel_poll(uint64_t now_us);
/* Re-read the WHEEL_* gesture settings from the environment (init does this
 * once). Changes the shape of later keys only; a key already in flight keeps
 * going. */
void s5l8702_wheel_config(void);
void s5l8702_volume_poll(uint64_t now_us);
/* An HLE hook now reports the guest volume; the snapshot poll stands down. */
void s5l8702_volume_hooked(void);
void s5l8702_frame_poll(uint64_t now_us);
uint64_t s5l8702_presents(void);

/* The pc of the instruction whose access this machine last refused, or 0 when
 * nothing is pending. The caller takes the guest's data abort; DFAR/DFSR are
 * already written. */
uint32_t s5l8702_pending_abort_pc(void);
void s5l8702_clear_pending_abort(void);
void s5l8702_set_hold(int on);
/* 1 while the guest's hold switch is on. Input is blocked while it is set. */
int s5l8702_hold_on(void);

/* Set the host wall clock from the 12-byte SCSI WRITE BUFFER calendar iTunes
 * sends during a sync. Returns 1 when the payload was valid and the clock was
 * set; also asks hwclock to save it to the RTC and starts the network time
 * helper to resync, both in the background. */
int s5l8702_clock_from_write_buffer(const uint8_t payload[12]);

/* ---- Gaming Extras: machine state capture (docs/GAMING-EXTRAS.md) ----
 * The Classic machine's registers, timers, PMU/codec, clickwheel, LCD/DISP,
 * DMAC/I2S and the guest's decoder tables, without DRAM and IRAM (the caller
 * copies those, page by page for rewind). s5l8702_state_load() puts the
 * restored registers back, invalidates translated code and makes the next
 * frame poll present the restored picture. Returns 0 on success. */
size_t s5l8702_state_size(void);
int    s5l8702_state_save(void *buf, size_t n);
int    s5l8702_state_load(const void *buf, size_t n);
uint8_t *s5l8702_dram_ptr(void);
size_t   s5l8702_dram_len(void);
uint8_t *s5l8702_iram_ptr(void);
size_t   s5l8702_iram_len(void);

/* Save the host clock to the hardware RTC (hwclock -w -u) and ask the network
 * time helper to resync ntpd. Both double-fork, so the caller never waits on
 * the child and no descriptor leaks into the daemon. Shared by the PMU clock
 * set paths of both machine models (s5l8702.c and dev_i2c.c). */
void host_clock_save_rtc(void);
void host_time_sync_request(void);

void s5l8702_status(char *buf, int len);
/* Guest accesses to the DWC2 window since reset: 0 = reads, non-zero = writes.
 * A guest that never touches its controller cannot enumerate. */
unsigned s5l8702_usb_window_accesses(int write);
/* The DWC2 endpoint registers, printed for a watched pc (VPOD_PC_HIT). */
void s5l8702_usb_watch_dump(void);
void s5l8702_irq_report(void);

/* Execute a 0x101 radio hypercall block from guest RAM (`arg` = guest addr). */
int32_t s5l8702_radio_data(uint32_t block_addr);

/* The address whose load produced the 2026-12-08 panic photograph, and the
 * guard that keeps a run from reaching that abort unnoticed. */
#define S5L_PANIC_SITE_PC 0x0817b444u
const char *s5l8702_panic_site_check(uint32_t site_word, uint32_t slot_value);

#endif
