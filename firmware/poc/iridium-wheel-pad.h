/*
 * iridium-wheel-pad.h: the click wheel as a touch surface, not only a spinner.
 *
 * The Y2's wheel controller (I2C 0x51) scans 15 capacitive pads round the ring.
 * Its stock picture reports rotation as step keys, which is all a menu needs:
 * one key per detent. Games are different. The iPod's games read the wheel as a
 * surface - bit 30 of the packet says "a finger is down" and the position says
 * where - and a game that asks for a tap ("touch the lower side") never sees a
 * detent at all if the thumb lands and lifts without turning.
 *
 * This header reads the pad mask from the controller and does what the stock
 * picture does not:
 *   - turns the mask into a ring position (half a pad, 30 a turn);
 *   - follows the thumb with a dead band, a lift delay and a jump limit, so a
 *     rocking finger does not move the list and a fast slide is not read as a
 *     second finger;
 *   - counts whole rows from the followed position (8 rows a turn: the same
 *     rate the stock step keys give);
 *   - reports the finger's absolute position while it is down, which the host
 *     turns into the guest's touch packet, and the lift when it goes.
 *
 * The controller reports the pad mask only in its test mode (register 5 = 2),
 * the mode the stock instrumented driver uses; the caller writes that one
 * register on open and 0 (normal mode) on close. Nothing else is written and no
 * firmware is changed. The chip sleeps when the ring is idle and the kernel's
 * driver wakes it on the touch interrupt, so an open that finds no frame is not
 * a failure: the caller keeps the bus open and treats the source as live only
 * after a frame arrives, which leaves the step keys in charge until then. The
 * mask is register 7/8 of the frame the controller answers at register 0
 * (0xAA 0x55, class, nav, scroll, ...). Bit i is pad i, clockwise, with the
 * 12 o'clock point at pad 4; the ring position turns clockwise from there.
 *
 * Header-only (a static copy per front end), like iridium-click.h, so the
 * static screens and the vPod front end share it without a library. Read-only:
 * the I2C bus is opened read/write because the kernel's i2c-dev requires it,
 * but only read transactions are made.
 */
#ifndef IRIDIUM_WHEEL_PAD_H
#define IRIDIUM_WHEEL_PAD_H

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../devices/device.h"

#if IR_DEV_HAS_WHEEL_I2C_PAD
#define IWP_ADDR        0x51    /* the wheel controller on I2C0 */
#define IWP_PADS        15      /* capacitive pads round the ring */
#define IWP_POSITIONS   (2 * IWP_PADS)  /* half a pad a position: 30 a turn */
#define IWP_TOP_PAD     4.0     /* measured on a Y2: a 12 o'clock tap centres on pad 4 */
#define IWP_ROW_POS     15      /* 15 quarter-positions a row: 8 rows a turn */
#else
/* Innioasis Y1 8-pad capacitive wheel via /proc/y1_wheel_pads.
 * Real Y1 layout (verified in liby1/src/y1_input.c):
 * pad 2 = 12 o'clock (MENU), pad 4 = 3 o'clock (RIGHT),
 * pad 6 = 6 o'clock (PLAY),  pad 0 = 9 o'clock (LEFT).
 * Using the 8 physical pads + 8 adjacent-pad in-betweens gives 16 positions. */
#define IWP_Y1_PROC     "/proc/y1_wheel_pads"
#define IWP_PADS        8       /* 8 capacitive pads round the Y1 ring */
#define IWP_POSITIONS   (2 * IWP_PADS)  /* 16 positions: 8 pads + 8 in-betweens */
#define IWP_TOP_PAD     2.0
#define IWP_ROW_POS     8       /* 8 quarter-positions (2 half-pads) a row: 8 rows a turn */
#define IWP_DEAD        0       /* expose every in-between half-pad step directly */
#endif
#define IWP_LIFT_MS     60      /* no pad this long: the thumb lifted */
#ifndef IWP_DEAD
#define IWP_DEAD        1       /* positions of dead band (half a pad) */
#endif
#define IWP_JUMP        4       /* a larger change is another finger */
#define IWP_MAX_TPS     4.0     /* the fastest thumb, turns a second */
#define IWP_ROW_SCALE   4       /* the accumulator's fixed point */

/* No finger. */
#define IWP_NONE        (-1)

/* The controller's bus, opened for reads. A source that could not be opened
 * has fd < 0 and every read fails, so the caller falls back to the keys. */
struct iwp_src {
    int fd;
};

/* Where the thumb is, over one touch. The fields are the follower's state and
 * are private to iwp_read(). */
struct iwp_follow {
    int touching;
    int raw;                /* the last position read, IWP_NONE with no thumb */
    int start;
    int raw_u;              /* the last position, unwrapped for this touch */
    int followed;           /* the followed position, unwrapped */
    int after_zero;         /* the last read had no thumb: a lift may follow */
    int step;               /* the move of the last read, in positions */
    long long last_seen_ms;
    long long last_read_ms;
    int acc;                /* quarter-positions since the last whole row */
    int dir;                /* the row accumulator's direction */
};

/* What one read means: whole rows to send, the ring position to hold (0..119,
 * -1 for none) and a lift. */
struct iwp_events {
    int rows;               /* signed whole rows */
    int pos;                /* guest wire position, 0..119, or IWP_NONE */
    int down;               /* a new touch began: the guest needs a fresh down edge */
    int lift;               /* the finger left the ring */
};

/* The eight compass sectors of the ring, clockwise from 12 o'clock. The four
 * cardinals are the button zones; each diagonal is the blended position of a
 * thumb between two neighbours (NE between the Menu and Next zones, and so
 * on). This is the one owner of the zone names: the touch position, the rows
 * and the guest packet all derive from the same pad mask. */
enum iwp_compass_dir {
    IWP_COMPASS_NONE = -1,
    IWP_COMPASS_N = 0,
    IWP_COMPASS_NE,
    IWP_COMPASS_E,
    IWP_COMPASS_SE,
    IWP_COMPASS_S,
    IWP_COMPASS_SW,
    IWP_COMPASS_W,
    IWP_COMPASS_NW,
};

/* Milliseconds on the monotonic clock. */
static __attribute__((unused)) long long iwp_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#if defined(__linux__) && IR_DEV_HAS_WHEEL_I2C_PAD
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int iwp_test_mode(struct iwp_src *src);

/* Open the controller's bus. Returns 1 when the bus opened, 0 when it did
 * not. A sleeping controller is not a failure: its frames start arriving when
 * a thumb wakes it, so the caller decides liveness from iwp_mask() and keeps
 * the step keys until then. Test mode is written now when the chip answers,
 * and again by the caller after every sleep. */
static int iwp_open(struct iwp_src *src, const char *path)
{
    src->fd = -1;
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return 0;
    /* FORCE: the kernel's own wheel driver is bound to this address, and
     * plain I2C_SLAVE refuses an address that a driver owns (EBUSY). Reads
     * and the one test-mode write are still only ours. */
    if (ioctl(fd, I2C_SLAVE_FORCE, IWP_ADDR) < 0) {
        close(fd);
        return 0;
    }
    src->fd = fd;
    iwp_test_mode(src);
    return 1;
}

/* The 15 pad bits of the controller's last frame, or -1 on a bus error or a
 * frame that is not the wheel's. Registers 7 and 8 carry the mask.
 *
 * One I2C_RDWR transaction with a repeated START, the same shape the kernel's
 * apt32f-wheel IRQ handler uses. Two separate write()/read() transfers put a
 * STOP between the register pointer and the frame; on the Y2 that left the
 * controller/adapter waiting in mtk_i2c_transfer for seconds at a time and
 * stalled the whole front end. */
static int iwp_mask(struct iwp_src *src)
{
    unsigned char reg = 0;
    unsigned char frame[9];
    struct i2c_msg msgs[2] = {
        { .addr = IWP_ADDR, .flags = 0, .len = 1, .buf = &reg },
        { .addr = IWP_ADDR, .flags = I2C_M_RD, .len = sizeof frame, .buf = frame },
    };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };

    if (src->fd < 0)
        return -1;
    if (ioctl(src->fd, I2C_RDWR, &xfer) != 2) {
        /* Host tests and other non-i2c fds do not support I2C_RDWR; keep the
         * old two-transfer shape there. A real bus timeout stays an error. */
        if (errno != ENOTTY && errno != EINVAL)
            return -1;
        if (write(src->fd, &reg, 1) != 1)
            return -1;
        if (read(src->fd, frame, sizeof frame) != (ssize_t)sizeof frame)
            return -1;
    }
    if (frame[0] != 0xaa || frame[1] != 0x55)
        return -1;
    return (frame[7] | (frame[8] << 8)) & ((1 << IWP_PADS) - 1);
}

/* Put the controller back in test mode. The kernel writes normal mode (0) when
 * it resumes the controller, so a session that spans a sleep cycle re-asserts
 * it; the caller only does this with no finger on the ring. Returns 1 on a
 * successful write. */
static int iwp_test_mode(struct iwp_src *src)
{
    unsigned char mode[2] = { 5, 2 };

    return src->fd >= 0 &&
           write(src->fd, mode, sizeof mode) == (ssize_t)sizeof mode;
}

/* Leave the controller's test mode and close the bus. The step keys work
 * again for whatever front end or screen runs next. */
static __attribute__((unused)) void iwp_close(struct iwp_src *src)
{
    if (src->fd >= 0) {
        unsigned char mode[2] = { 5, 0 };
        for (int tries = 0; tries < 3; tries++) {
            if (write(src->fd, mode, sizeof mode) == (ssize_t)sizeof mode)
                break;
            usleep(10000);
        }
        close(src->fd);
    }
    src->fd = -1;
}
#elif defined(__linux__)
#include <fcntl.h>
#include <unistd.h>

/* Innioasis Y1 procfs backend (/proc/y1_wheel_pads): avoids touching /dev/i2c-0
 * directly so userspace never contends with the kernel wheel driver. */
static __attribute__((unused)) int iwp_test_mode(struct iwp_src *src)
{
    if (src->fd < 0)
        return 0;
    lseek(src->fd, 0, SEEK_SET);
    return write(src->fd, "1\n", 2) == 2;
}

static __attribute__((unused)) int iwp_open(struct iwp_src *src, const char *path)
{
    (void)path;
    src->fd = -1;
    int fd = open(IWP_Y1_PROC, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return 0;
    src->fd = fd;
    (void)iwp_test_mode(src);
    return 1;
}

static __attribute__((unused)) int iwp_mask(struct iwp_src *src)
{
    char buf[32];
    if (src->fd < 0)
        return -1;
    ssize_t n = pread(src->fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    if (strncmp(buf, "off", 3) == 0)
        return -1;
    char *end = NULL;
    long v = strtol(buf, &end, 0);
    if (end == buf || v < 0)
        return -1;
    return (int)(v & ((1 << IWP_PADS) - 1));
}

static __attribute__((unused)) void iwp_close(struct iwp_src *src)
{
    if (src->fd >= 0) {
        lseek(src->fd, 0, SEEK_SET);
        if (write(src->fd, "0\n", 2) < 0) { /* best effort */ }
        close(src->fd);
    }
    src->fd = -1;
}
#else
/* A build host has no wheel controller: the source opens as unavailable. */
static __attribute__((unused)) int iwp_open(struct iwp_src *src, const char *path)
{
    (void)path;
    src->fd = -1;
    return 0;
}
static __attribute__((unused)) int iwp_mask(struct iwp_src *src) { (void)src; return -1; }
static __attribute__((unused)) int iwp_test_mode(struct iwp_src *src) { (void)src; return 0; }
static __attribute__((unused)) void iwp_close(struct iwp_src *src) { src->fd = -1; }
#endif

/* [turns] into [0, 1). */
static double iwp_wrap(double turns)
{
    return turns - floor(turns);
}

/* The shortest way from position [from] to [to] on a ring of [per] positions,
 * within -per/2+1..per/2. */
static int iwp_shortest(int from, int to, int per)
{
    int d = (to - from) % per;
    if (d < 0)
        d += per;
    return d > per / 2 ? d - per : d;
}

/* Where the thumb rests, in turns clockwise from 12 o'clock, or -1 for no pad.
 * The centre of the covered pads: one finger covers a run of neighbouring pads,
 * so their circular mean is its centre. Two separate fingers average to a point
 * between them; the wheel is small enough that this is a diagnostic case, not
 * an input the menus produce. The controller numbers its pads clockwise with pad 4 at 12 o'clock, so the
 * measured mask angle minus that offset is the position, increasing
 * clockwise. A right-zone mask (pads 7+8) is the Next side, and the same
 * positions drive both a game's absolute touch and a menu's scroll delta.
 * No separate left-right mirror is applied after this map. */
static double iwp_turns(int mask)
{
    double x = 0.0, y = 0.0;

    mask &= (1 << IWP_PADS) - 1;
    if (!mask)
        return -1.0;
    for (int pad = 0; pad < IWP_PADS; pad++) {
        if (!((mask >> pad) & 1))
            continue;
        double a = 2.0 * M_PI * (double)pad / (double)IWP_PADS;
        x += cos(a);
        y += sin(a);
    }
    if (hypot(x, y) < 1e-6)
        return -1.0;
    return iwp_wrap((atan2(y, x) / (2.0 * M_PI) * IWP_PADS - IWP_TOP_PAD) /
                    IWP_PADS);
}

/* The followed position of [mask] (0..29, 0 at 12 o'clock), or IWP_NONE. */
static int iwp_position(int mask)
{
    double turns = iwp_turns(mask);

    if (turns < 0.0)
        return IWP_NONE;
    return (int)floor(turns * IWP_POSITIONS + 0.5 + 1e-9) % IWP_POSITIONS;
}

/* The compass sector of [mask]: one of the eight enum values, with the two
 * pads that straddle a diagonal averaging to that diagonal (the circular mean
 * in iwp_turns). Returns IWP_COMPASS_NONE with no thumb. */
static int iwp_compass(int mask)
{
    double turns = iwp_turns(mask);

    if (turns < 0.0)
        return IWP_COMPASS_NONE;
    return (int)floor(iwp_wrap(turns) * 8.0 + 0.5 + 1e-9) % 8;
}

/* A short name for a compass sector, for the trace and the tests. */
static __attribute__((unused)) const char *iwp_compass_name(int dir)
{
    static const char *names[8] = {
        "N", "NE", "E", "SE", "S", "SW", "W", "NW",
    };

    return dir >= 0 && dir < 8 ? names[dir] : "none";
}

/* The position the front end's touch message carries for [turns]: 0..119 a
 * turn, increasing clockwise from 12 o'clock (top 0, right 30, bottom 60,
 * left 90). The guest's own converter (InputWheel_ConvertPosition, 0x080a7bec)
 * reads its raw packet position the same way: (119 - raw) * 8 / 3 gives
 * Up=64, Right=0, Down=192, Left=128, so raw 0 is Up, 24 Right, 48 Down and
 * 72 Left. The runner scales this 0..119 message to the guest's 0..95 raw
 * count. Keeping the same origin and direction here is what makes a finger on
 * the Next zone report Right, Previous Left, Play Down and Menu Up, with the
 * diagonals between them. */
static int iwp_guest_position(double turns)
{
    int pos;

    if (turns < 0.0)
        return IWP_NONE;
    pos = (int)floor(iwp_wrap(turns) * 120.0 + 0.5 + 1e-9) % 120;
    if (pos < 0)
        pos += 120;
    return pos;
}

/* Reset a follower for a new session (a front end start). */
static void iwp_prepare(struct iwp_follow *f)
{
    memset(f, 0, sizeof *f);
    f->raw = IWP_NONE;
}

/* One read of the followed position at [now_ms]. Fills [ev] and returns 1 when
 * anything changed (a row, a new touch position, a lift), 0 when it did not.
 *
 * The rules are the wheel's: a read with no thumb is not a lift until the pads
 * have been empty for IWP_LIFT_MS (a fast thumb can leave the ring between
 * scans); a change larger than IWP_JUMP positions after a gap is another
 * finger, and the follow restarts there without a move; the followed position
 * stays one position behind the thumb so a rocking thumb moves nothing. */
static int iwp_read(struct iwp_follow *f, int pos, long long now_ms,
                    struct iwp_events *ev)
{
    long long gap = now_ms - f->last_read_ms;
    int moved = 0;

    memset(ev, 0, sizeof *ev);
    ev->pos = IWP_NONE;
    f->last_read_ms = now_ms;
    f->step = 0;

    if (pos == IWP_NONE) {
        if (!f->touching)
            return 0;
        f->after_zero = 1;
        if (now_ms - f->last_seen_ms < IWP_LIFT_MS)
            return 0;
        f->touching = 0;
        f->raw = IWP_NONE;
        f->acc = 0;
        ev->lift = 1;
        return 1;
    }

    f->last_seen_ms = now_ms;
    int after_zero = f->after_zero;
    f->after_zero = 0;

    if (!f->touching) {
        f->touching = 1;
        f->raw = f->start = pos;
        f->raw_u = f->followed = 0;
        f->acc = 0;
        f->dir = 0;
        ev->pos = iwp_guest_position((double)pos / IWP_POSITIONS);
        ev->down = 1;
        return 1;
    }

    int d = iwp_shortest(f->raw, pos, IWP_POSITIONS);
    int limit = after_zero ? IWP_JUMP
                           : (int)(IWP_MAX_TPS * IWP_POSITIONS *
                                   (double)gap / 1000.0);
    if (limit < IWP_JUMP)
        limit = IWP_JUMP;
    if (d > limit || d < -limit) {
        /* Another finger, or a mask that jumped a long way: restart the
         * follow, and give the guest a fresh touch-down at the new place. A
         * bare position packet made the guest read the jump as movement and
         * move the volume by the whole distance (measured against the
         * shim: a 14-position jump moved six volume counts). The lift and the
         * new anchor re-base the guest's own taken mark, so the jump is a new
         * touch and moves nothing. */
        f->raw = pos;
        f->raw_u = f->followed = 0;
        f->acc = 0;
        f->dir = 0;
        ev->pos = iwp_guest_position((double)pos / IWP_POSITIONS);
        ev->down = 1;
        return 1;
    }

    f->raw = pos;
    f->raw_u += d;
    int diff = f->raw_u - f->followed;
    /* Apply the dead band in both directions: one pad of reverse is sensor
     * jitter, and a deliberate reverse needs the same travel as a forward
     * row before it moves the focus. */
    if (diff > IWP_DEAD || diff < -IWP_DEAD) {
        int sign = diff > 0 ? 1 : -1;
        f->step = diff - sign * IWP_DEAD;
        f->followed += f->step;
        /* Whole rows: 15 quarter-positions (3.75 positions) make one row, the
         * same eight rows a turn the stock step keys give. A reversal starts
         * its own count from zero. */
        int sign_step = f->step > 0 ? 1 : -1;
        if (sign_step != f->dir) {
            f->acc = 0;
            f->dir = sign_step;
        }
        f->acc += f->step * IWP_ROW_SCALE;
        ev->rows = f->acc / IWP_ROW_POS;
        f->acc -= ev->rows * IWP_ROW_POS;
        moved = 1;
        /* The resting finger's position moves with it: the guest keeps its
         * touch bit and reads the new place, as the stock wheel reports it. */
        ev->pos = iwp_guest_position((double)pos / IWP_POSITIONS);
        moved = 1;
    }
    return moved;
}

#endif
