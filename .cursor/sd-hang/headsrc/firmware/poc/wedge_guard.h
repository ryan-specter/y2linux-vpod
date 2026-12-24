#ifndef WEDGE_GUARD_H
#define WEDGE_GUARD_H

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Signals for the front end's wedge guard.
 *
 * A guest wedged at the paravirtual restore stub keeps interrupts masked, so
 * its own clock (gt= in the runner status line) crawls while the runner still
 * writes a line every 2 s. A stale log therefore cannot find it; guest time
 * can. These helpers are small and pure so the host test can drive them. */

/* The newest guest time (gt=NNNms) in a status tail, or -1 when there is none. */
static inline long long wedge_guest_ms(const char *tail)
{
    long long gt = -1;
    const char *p = tail;
    while ((p = strstr(p, "gt=")) != NULL) {
        char *end = NULL;
        long long v = strtoll(p + 3, &end, 10);
        if (end != p + 3 && end[0] == 'm' && end[1] == 's')
            gt = v;
        p += 3;
    }
    return gt;
}

/* Disk transfers the guest has asked for so far (ata=READS/WRITES in the newest
 * status line of the tail), or -1 when there is none. A guest whose count moves
 * is at work: RepriseOS shows one still page while it reads the song list and
 * every new file, and a key pressed meanwhile draws nothing. Taking that for a
 * dead screen restarted it in the middle of an import (Y2, 2026-12-23). */
static inline long long wedge_guest_disk(const char *tail)
{
    long long disk = -1;
    const char *p = tail;
    while ((p = strstr(p, "ata=")) != NULL) {
        char *end = NULL;
        long long reads = strtoll(p + 4, &end, 10);
        if (end != p + 4 && end[0] == '/' && end[1] >= '0' && end[1] <= '9')
            disk = reads + strtoll(end + 1, NULL, 10);
        p += 4;
    }
    return disk;
}

/* 1 when a busy guest that has not drawn is not advancing its own clock.
 * A healthy guest tracks wall time; the restore stub runs under 1 %. The 10 %
 * floor leaves room for a slow but real workload (tag database, decode). */
static inline int wedge_clock_stalled(long long delta_ms, long long wall_ms)
{
    return wall_ms > 0 && delta_ms * 10 < wall_ms;
}

/* 1 for a press that a live iPod answers with a new picture almost everywhere:
 * Menu goes back, the centre button opens. The wheel draws nothing at the end
 * of a list, Next and Previous nothing without a song, and neither do releases
 * or the hold switch. Counting the wheel restarted a healthy RepriseOS 25 s
 * after it was turned in a list with one row (Y2, 2026-12-23 13:52). */
static inline int wedge_key_expects_frame(unsigned char key)
{
    return key == 'M' || key == '\n';
}

/* Presses in a row without a picture that count as a dead screen. Fewer can
 * meet a page with nothing to do, such as Menu in the main menu; somebody in
 * front of a frozen player presses more. */
#define WEDGE_DEAF_PRESSES 5

/* 1 when WEDGE_DEAF_PRESSES presses in a row went to the guest and no frame
 * came back for silent_ms after the last.
 *
 * This is the signal the clock and log rules cannot see. On 2026-12-14 at
 * 20:07 the guest parked at pc 0x0be16e7a with cpsr 0x33, its panel frozen at
 * presents 1562, and every wheel byte ignored for three minutes, while guest
 * time advanced at wall speed and the runner wrote a status line every 2 s.
 * It held ~15 % of a core, so the busy-spin rule did not fire either.
 *
 * A live guest answers one of several presses with a redraw, so a row of them
 * followed by silence means the UI task stopped. An idle screen never sends a
 * key, which is why this cannot fire while nobody is pressing anything. All times are
 * milliseconds on the same monotonic clock; 0 means "never". */
/* 1 when the USB bridge wrote its log within fresh_s seconds: the host is
 * issuing SCSI commands, so a busy guest is serving a real transfer rather
 * than stalled on a dead UI. */
static inline int wedge_usb_active(time_t mtime, time_t now, int fresh_s)
{
    return mtime > 0 && now >= mtime && now - mtime <= fresh_s;
}

static inline int wedge_input_ignored(int presses,
                                      long long last_input_ms,
                                      long long last_frame_ms,
                                      long long now_ms, int silent_ms,
                                      int working)
{
    if (presses < WEDGE_DEAF_PRESSES || last_input_ms <= 0)
        return 0;                       /* too few keys to answer */
    if (last_frame_ms >= last_input_ms)
        return 0;                       /* the guest drew after the key */
    if (working)
        return 0;                       /* a USB session, or its disk is busy */
    return now_ms - last_input_ms >= silent_ms;
}

/* 1 when the restarts have run out but the guest deserves one boot without
 * its snapshot instead of being stopped.
 *
 * A warm restart resumes the RAM the stall froze in, so the same stall comes
 * straight back. On 2026-12-14 at 20:07 four warm restarts in ten minutes
 * ended with the guest stopped and the panel on a splash until a person
 * rebooted the player. `cold_tried` makes that one reset boot happen once per
 * front-end run: a stall after it is a real fault, and stopping the guest is
 * then the honest answer. `restarts_in_window` is the count the caller keeps
 * for its ten-minute window; the bound is the fourth restart. */
static inline int wedge_needs_cold_boot(int restarts_in_window, int cold_tried)
{
    return restarts_in_window > 3 && !cold_tried;
}

#endif
