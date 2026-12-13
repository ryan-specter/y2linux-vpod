/* Keep screen on (USB): the decision and the input it sends.
 *
 * A Classic guest turns its backlight off on its own idle timer and then sleeps,
 * so an automated run or a panel capture finds a dark screen. While the setting
 * is on and the player has external power, the front end sends one wheel nudge
 * per period.
 *
 * The nudge is a detent down followed by a detent up, not a still touch: a
 * measured host run of the production machine shows a still touch does not wake
 * the guest's backlight, while a detent does. The pair returns the wheel to the
 * same position, so the selection ends where it started.
 *
 * The unit is separate from the front end so a host test can drive the real
 * decision with a fake clock, a fake setting and a fake key sink, and count
 * exactly what it sends. Nothing here reads or polls the guest and nothing is
 * drawn: the only work per period is two bytes.
 */
#ifndef PODIUM_KEEP_AWAKE_H
#define PODIUM_KEEP_AWAKE_H

#define KEEP_AWAKE_FLAG "/data/podium/flags/manual/keep_awake_usb"
/* Debug/testing override: this file forces the nudges on battery too, so a
 * capture session never finds a sleeping guest. It is a file, not an env
 * var, so it applies to an already-running front end at the next period. */
#define KEEP_AWAKE_FORCE "/data/podium/keep-awake"
#define KEEP_AWAKE_S 20

/* How the unit reaches the world. The front end passes the real functions; the
 * test passes counters. `flag_present` is asked once per due period, so the
 * setting applies without a restart. */
struct keep_awake_io {
    int (*flag_present)(void);      /* 1 when KEEP_AWAKE_FLAG exists */
    /* Optional: 1 when KEEP_AWAKE_FORCE exists. Then the power condition is
     * skipped for test sessions; NULL means never forced. */
    int (*force_present)(void);
    void (*key)(char ch);           /* one wheel byte to the guest, as a hand does */
    /* When a person last pressed a key or turned the wheel, in the same clock
     * as now_s (0: never). Optional: NULL means "no input to account for". */
    long (*last_input_s)(void);
};

/* Decide and act for one tick.
 *
 * Sends exactly one nudge (a wheel detent down, then a detent up) when: the
 * period has elapsed, the setting is on, the platform reports external power
 * ('c' charging or 'f' powered/full), the guest is running, and no person
 * pressed a key in the last KEEP_AWAKE_S seconds. Sends nothing otherwise: a
 * person's own input already keeps the guest awake, and a nudge landing among
 * their detents moves the row they are on.
 *
 * `next_s` is the period clock, owned by the caller and advanced on every tick
 * that is due, so a tick that does not send does not shift the next period.
 * Returns 1 when a nudge was sent. */
int keep_awake_tick(const struct keep_awake_io *io, char power_state,
                    int guest_running, long now_s, long *next_s);

#endif
