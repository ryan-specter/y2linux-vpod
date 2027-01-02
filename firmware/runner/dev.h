/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Device models of the PP502x machine: internal interface.
 *
 * Each model implements the registers the firmware uses, with the reason
 * for each register and constant at its definition.
 */
#ifndef DEV_H
#define DEV_H
#include <stdint.h>
#include <stdio.h>

/* interrupt lines of the PP502x interrupt controller */
#define IRQ_TIMER1   0
#define IRQ_TIMER2   1
#define IRQ_MAILBOX  4       /* the COP posted a message to CPU_QUEUE */
#define IRQ_IDE      23
#define IRQ_DMA_B    26
#define IRQ_DMA_A    27
#define IRQ_SER0     36      /* high bank, bit 4: the 30-pin connector's UART */
#define IRQ_I2C      40      /* high bank, bit 8: on this machine it is the click wheel */

/* ---- services of the machine (machine.c) ---- */

/* Device-state replay runs (QBOOT_MMIO): a device must not change guest
 * memory or the disk, and must not stop the core. */
extern int g_dev_replay;

/* Guest RAM by guest address, any alias. Returns 0, or -1 if the range is
 * not RAM. */
int mach_ram_read(uint32_t addr, void *buf, uint32_t len);
int mach_ram_write(uint32_t addr, const void *buf, uint32_t len);

/* Host pointer to guest RAM at addr for len bytes (any alias), or NULL when
 * the range is not RAM. A native function (hle.c) uses it to work on guest
 * buffers in place instead of a byte at a time through the bus. */
uint8_t *mach_ram_ptr(uint32_t addr, uint32_t len);

/* The firmware's remap unit put DRAM at address 0. */
void mach_remap_dram(void);

/* 1 when guest page 0 is mapped at address 0 and can be executed natively
 * (the kernel must allow mapping 0). When 0, page 0 runs interpreted. */
int mach_page0(void);

/* File descriptor of the disk image, or -1 */
int mach_disk_fd(void);
/* Flush dirty backing-disk writes to storage (no-op for virtual folder disks). */
void mach_disk_sync(void);
/* Handle guest hardware system reset (DEV_RS): syncs disk, drops snapshots, and exits 75. */
void mach_request_reboot(void);
/* Handle guest PMU standby/power-off (OOCC1 GOSTDBY): syncs disk and exits cleanly if requested or configured. */
void mach_request_poweroff(void);
/* The disk (machine.c): read n sectors (zeros on an error), the size in
 * sectors (0: unknown) */
void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf);
uint64_t mach_disk_sectors(void);

/* KEY_LOG=1: at a present, log the host time since the last key input that
 * no present answered yet (the input latency of the runner) */
void mach_key_log_present(void);

/* The firmware ticked the clicker (dev_soc.c, or Timer A on S5L8702).
 * Frameout value: pitch Hz << 16 | duration ms; pitch 0 = default tick. */
void mach_click(void);
void mach_click_tone(uint32_t hz, uint32_t dur_ms);
/* Front-end fallback for guests with no modelled clicker (Video). Never
 * called for S5L8702, where the guest's own Timer A piezo is the click. */
void mach_click_host(void);

/* The backlight (dev_backlight.c): GPIO B3 (driver on) and L7 (LED on),
 * the pulses of the unit at 0x7000c300 that step the level. The visible
 * level goes to mach_backlight(): 0 = dark, 1-32. */
void backlight_reset(void);
void backlight_pins(int enable, int led);
void backlight_pulse_length(uint32_t len);
void backlight_pulse(void);
void backlight_dim_pin(int level);     /* D7 as a plain GPIO (Rockbox) */
int backlight_dim_active(void);        /* a D7 pulse is being timed */
int backlight_level(void);
int backlight_snapshot(FILE *f, int save);
void mach_backlight(int level);

/* The codec's headphone volume changed (dev_i2c.c): the attenuation of each
 * channel in centibels (0 = full volume), or VOLUME_MUTE */
#define VOLUME_MUTE 0xffffu
void mach_volume(uint32_t left_cb, uint32_t right_cb);

/* The firmware's clicker preference (RepriseOS Preference_Clicker). The
 * values are the guest's own, so a hook can pass the word through unchanged. */
#define CLICKER_BOTH        0x608du
#define CLICKER_OFF         0x608eu
#define CLICKER_HEADPHONES  0x608fu
#define CLICKER_SPEAKER     0x6090u
void mach_clicker_route(uint32_t route);

/* Guest time in microseconds (cpu.c) */
uint64_t cpu_guest_time_us(void);
/* The same value, refreshed at the 64-instruction checks and each tick: see
 * cpu_refresh_guest_time(). */
uint64_t cpu_guest_time_us_cached(void);
void cpu_refresh_guest_time(void);
/* Credit interpreted guest code with the host time since the last credit and
 * refresh the cached guest time in one host-clock read (cpu.c). */
void cpu_credit_and_refresh(void);

/* The guest reads the microsecond clock (cpu.c): a wait loop on it lets
 * guest time make up its lag */
void cpu_clock_poll(void);

/* ---- device bus (dev_soc.c) ---- */

void dev_reset(void);
void arc_reset_state(void);
/* Cable out: drop the port and every transfer the guest still had armed, and
 * leave only the B-session-end status. See dev_arc.c for why the interrupt
 * status must be cleared too. */
void arc_disconnect(void);
void arc_irq_report(void);

/* 1 if addr is in a device address range (not RAM) */
int dev_decode(uint32_t addr);

/* One device access. size is 1, 2 or 4. A read sets *value. */
void dev_access(uint32_t addr, int is_write, uint32_t *value, int size);

/* count bytes to one device port in units of width (a DMA transfer), as
 * fast as the device allows. Returns 0 if the caller must make the single
 * writes: the device has no fast path, or the trace is on. */
int dev_write_burst(uint32_t addr, const uint8_t *data, uint32_t count, unsigned width);

/* Guest pc of the following accesses, for the trace */
void dev_set_access_pc(uint32_t pc);
/* The link register and stack pointer of the core at the access: the pc alone
 * cannot say who called the function that touched the register, and on this
 * firmware the caller is what tells a teardown path from a normal one. */
void dev_set_access_regs(uint32_t lr, uint32_t sp);
uint32_t dev_access_lr(void);
uint32_t dev_access_sp(void);
uint32_t dev_access_pc(void);

/* 1 after the firmware's remap unit put DRAM at address 0 */
int dev_remapped(void);

/* Save (save != 0) or load the state of all devices. Returns 0 on success. */
int dev_snapshot(FILE *f, int save);

/* Helper for the snapshot functions: write or read n bytes. */
int snap_rw(FILE *f, void *p, size_t n, int save);

/* interrupt controller */
void intc_set_irq(int line, int level);
int  intc_cpu_irq(void);            /* 1 if an enabled IRQ line is active */
int  intc_cop_irq(void);            /* the same for the COP's enable masks */
int  intc_cpu_fiq(void);            /* 1 if an enabled FIQ line is active (CPU_INT_PRIORITY) */
int  intc_cop_fiq(void);
/* Lowest active enabled line, for the per-line delivery counters that name an
 * interrupt storm in the runner log. -1 when none is active. */
int  intc_cpu_irq_line(void);
int  intc_cpu_fiq_line(void);
void intc_note_line(int line);      /* one delivery of this line */
void intc_line_report(void);        /* print and reset the per-line counts */
void dev_set_core(int core);        /* 0 = CPU, 1 = COP: the core of the next accesses */

/* timers */
void timers_tick(uint64_t now_us);
uint64_t timers_next_deadline_us(void);
/* The earliest armed deadline in guest microseconds, or 0 when unknown.
 * timers_tick_fast() lets the 64-instruction check skip a full tick without
 * paying timers_tick()'s register-saving prologue; the tick still checks its
 * own hint for direct callers. */
extern uint64_t timers_hint_us;
static inline void timers_tick_fast(uint64_t now_us) {
    if (now_us >= timers_hint_us) timers_tick(now_us);
}
/* 1 once since the last call if an enabled hardware timer's deadline passed.
 * A sleeping PP502x core wakes on the timer even when its interrupt is masked
 * in the interrupt controller, so the sleep loop needs this separate signal. */
int  timers_wake(void);
/* SLEEP_TRACE: print the timer and interrupt-controller state that decides
 * whether a sleeping core can wake. No effect on the guest. */
void timers_debug(const char *tag, uint64_t now_us);
void timers_resume(uint32_t usec_now);   /* after a capture or snapshot load: continue from this clock value */
uint32_t timers_usec(void);
int  timers_clock_was_read(void);

/* core sleep (CPU_CTL) */
int  proc_cpu_sleeping(void);
void proc_cpu_wake(void);
int  proc_cop_started(void);        /* the CPU woke the COP at least once */
int  proc_cop_sleeping(void);
void proc_cop_wake(void);

/* click wheel input: one character, see wheel_key() in dev_soc.c */
void wheel_key(char c);
/* the gesture of one wheel key: units, guest time per packet, pause before
 * the lift, units per packet (defaults, or WHEEL_UNITS, WHEEL_STEP_US,
 * WHEEL_LIFT_US, WHEEL_PACKET) */
void wheel_config(uint32_t units, uint32_t step_us, uint32_t lift_us, uint32_t per_packet);

/* The guest's accessory UART link (dev_soc.c): drain bytes the bridge on
 * /run/podium/uart-path has sent, for a guest polling the 16550. */
void serial_tick(void);
void serial_status(char *buf, int len);

void dev_status(char *buf, int len);
uint64_t bcm_presents(void);        /* surfaces presented so far */
void ide_status(char *buf, int len);     /* disk sectors read and the host time for them */

/* ---- the other device files ---- */

void dma_reset(void);
void dma_access(int block, uint32_t off, int is_write, uint32_t *value);
void dma_tick(uint64_t now_us);             /* complete the I2S transfers whose time came */
uint64_t dma_next_deadline_us(void);        /* 0 if nothing is pending */
int  dma_snapshot(FILE *f, int save);

/* I2S unit and audio output (dev_i2s.c) */
#define DMA_REQ_I2S        2                /* DMA request line of the I2S TX FIFO */
#define I2S_BYTES_PER_SEC  176400u          /* 44.1 kHz, 16 bit, stereo */
void i2s_reset(void);
void i2s_access(uint32_t off, int is_write, uint32_t *value, int size);
void i2s_out(const void *pcm, uint32_t len);    /* samples to the audio output */
/* The guest volume is applied here, after the clicker is kept separate from
 * it. Routing it in the runner (not ALSA Master) is what lets a click stay at
 * its own level when the music is quiet, muted, or sent to a headset. */
void i2s_set_volume(uint32_t left_cb, uint32_t right_cb);
/* The path the player is on now: 's' speaker, 'h' headphones, 'b' Bluetooth.
 * A click is not sent to Bluetooth; it follows the route otherwise. */
void i2s_set_route(char route);
void i2s_set_external(int on);                 /* 1: the FM relay owns the audio pipe */
int  i2s_guest_playing(void);                  /* 1 while guest PCM has non-silent samples */
int  i2s_volume_muted(void);                   /* 1 when both channels are attenuated to silence */
/* The firmware's clicker preference: Off, Speaker, Headphones or Both. */
void i2s_set_clicker_route(uint32_t route);
int i2s_click(void);                            /* the piezo ticked: 1 when PCM started */
int i2s_click_feedback(void);                   /* 1 when a piezo pulse should rumble */
int i2s_clicker_active(void);                   /* 1 when the guest's piezo clicker is on (route not Off) */
int i2s_click_host(void);                       /* the front end saw a key: 1 unless off or the guest also reported it */
void i2s_status(char *buf, int len);
int  i2s_snapshot(FILE *f, int save);

/* GPIO ports A-L and their interrupt lines 32-34 (dev_gpio.c). reg is the
 * offset in the GPIO page. gpio_set_input(): an input pin reads level
 * (1 = high, the default). Port 0 is A. */
uint32_t gpio_read(uint32_t reg);
void gpio_write(uint32_t reg, uint32_t v);
void gpio_set_input(unsigned port, unsigned bit, int level);
void gpio_toggle_hold(void);
void gpio_set_hold(int on);         /* absolute hold switch state: 1 = hold on */

/* The Y1's battery (dev_i2c.c): level in percent, state 'u' (no external
 * power), 'c' (charging) or 'f' (power, not charging) */
void power_set(unsigned percent, char state);
/* Refresh the guest's battery state from the host battery (sysfs) when due;
 * now_us is guest time in microseconds. Side effects: PMU ADC value and the
 * external-power pin levels. */
void power_tick(uint64_t now_us);
uint64_t power_next_deadline_us(void);   /* 0 before the first poll */
void power_resume(void);                /* a clock jump: poll on the next tick */
void gpio_reset(void);
int  gpio_snapshot(FILE *f, int save);

void i2c_reset(void);
void i2c_access(uint32_t off, int is_write, uint32_t *value, int size);
int  i2c_snapshot(FILE *f, int save);

/* The USB device controller registers the guests use (dev_usb.c). The model
 * is a register file with a READY bit; it does not move endpoint data. */
int  usb_owns(uint32_t off);
void usb_reset(void);
void usb_access(uint32_t off, int is_write, uint32_t *value, int size);
int  usb_snapshot(FILE *f, int save);

void ide_reset(void);
void ide_access(uint32_t off, int is_write, uint32_t *value, int size);
void ide_tick(uint64_t now_us);             /* complete a DMA command whose time came */
uint64_t ide_next_deadline_us(void);        /* 0 if nothing is pending */
int  ide_snapshot(FILE *f, int save);
int  ide_overlay_snapshot(FILE *f, int save);
int  ide_overlay_dirty(void);   /* written sectors changed since the last save */

void bcm_reset(void);
int  bcm_access(uint32_t addr, int is_write, uint32_t *value, int size);
int  bcm_write_burst(uint32_t addr, const uint8_t *data, uint32_t count, unsigned width);
void bcm_frame_poll(uint64_t now_us);    /* write frame.ppm if the display changed */
int  bcm_snapshot_save(FILE *f);
int  bcm_snapshot_load(FILE *f);
extern int g_frame_presented;            /* 1 after the first frame file */

#endif
