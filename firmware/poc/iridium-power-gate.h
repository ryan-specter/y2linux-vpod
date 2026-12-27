/* SPDX-License-Identifier: GPL-2.0-only */
/* Power-on hold gate for the initramfs.
 *
 * LK turns the player on as soon as it sees a Power press, before Linux can
 * measure it.  The first userspace program (/sbin/y2-offline-charge, run by
 * /init before the splash and storage changes) keeps a normal boot dark until
 * Power has been held for at least IR_POWER_ON_HOLD_MS.  The caller measures
 * against Linux monotonic time, which starts at boot and therefore after the
 * physical press: a key still down at 1.5 s of uptime, or released at or
 * after that point, completes the gate.  A key already up at the first look
 * (a press released before userspace could see it) or released earlier fails
 * and powers back off.  Holding past the threshold starts the player without
 * waiting for release.  The charging screen (loader mode 8/9) keeps its own
 * hold and hint. */
#ifndef IRIDIUM_POWER_GATE_H
#define IRIDIUM_POWER_GATE_H
#include <stdbool.h>
#include <stdint.h>

#define IR_POWER_ON_HOLD_MS 1500u

/* A normal boot waits for the hold only when the loader reason is a user
 * power-on: 0 (cold Power press), 1 (power-on at plug-in) or 3 (charger reset
 * with Power held).  Software restarts (4: OTA, Restart, watchdog), forced
 * reason 6, alarm/META and other unknown reasons, and recovery images
 * (recovery_image=1) start at once. */
static inline bool ir_power_on_gate_needed(int reason, bool recovery_image)
{
    if (recovery_image) return false;
    return reason == 0 || reason == 1 || reason == 3;
}

enum ir_power_gate_state {
    IR_POWER_GATE_HOLDING = 0,
    IR_POWER_GATE_DONE,
    IR_POWER_GATE_FAILED,
};

struct ir_power_gate {
    enum ir_power_gate_state state;
    uint64_t down_ms;
};

/* Start from the key state at the first look.  now_ms is the clock origin
 * for the hold: the caller passes 0 to count from Linux boot, so the elapsed
 * time is the uptime and cannot be shorter than the physical press.  A key
 * already up was pressed and released before userspace could see it: a short
 * press that must not boot. */
static inline void ir_power_gate_start(struct ir_power_gate *g, bool down, uint64_t now_ms)
{
    g->down_ms = now_ms;
    g->state = down ? IR_POWER_GATE_HOLDING : IR_POWER_GATE_FAILED;
}

/* Apply the key's current state at now_ms.  The gate completes once Power has
 * stayed down for IR_POWER_ON_HOLD_MS, with the key still held or released at
 * or after that moment.  An earlier release fails it for good. */
static inline enum ir_power_gate_state ir_power_gate_step(struct ir_power_gate *g, bool down, uint64_t now_ms)
{
    if (g->state == IR_POWER_GATE_DONE || g->state == IR_POWER_GATE_FAILED)
        return g->state;
    if (!down) {
        g->state = (now_ms >= g->down_ms && now_ms - g->down_ms >= IR_POWER_ON_HOLD_MS)
                       ? IR_POWER_GATE_DONE : IR_POWER_GATE_FAILED;
        return g->state;
    }
    if (now_ms >= g->down_ms && now_ms - g->down_ms >= IR_POWER_ON_HOLD_MS)
        g->state = IR_POWER_GATE_DONE;
    return g->state;
}
#endif
