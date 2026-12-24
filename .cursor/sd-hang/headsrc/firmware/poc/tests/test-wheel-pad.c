/*
 * Host test for iridium-wheel-pad.h: the pad mask as a ring position, a row
 * counter and a touch.
 *
 * The controller is not present; only the arithmetic and the follower are
 * exercised, with the masks a thumb makes on the Y2's 15 pads. A mask is a run
 * of 1-5 neighbouring pads, so the centre of pads p and p+1 is the boundary
 * between them, half a pad (one position) away from either pad's centre.
 */
#include "iridium-wheel-pad.h"
#include <assert.h>
#include <stdio.h>

#define PAD(p) (1 << (p))

int main(void)
{
    struct iwp_events ev;
    struct iwp_follow f;

    /* Measured on a Y2: a 12 o'clock tap centres on pad 4. The pad order is
     * clockwise round the ring, so pads 4 and 5 average to position 1 and
     * pads 3 and 4 to position 29. */
    assert(iwp_position(PAD(4)) == 0);
    assert(iwp_position(PAD(4) | PAD(5)) == 1);
    assert(iwp_position(PAD(3) | PAD(4)) == 29);
    assert(iwp_position(0) == IWP_NONE);
    /* All 15 pads have no centre. */
    assert(iwp_position((1 << IWP_PADS) - 1) == IWP_NONE);

    /* The guest's raw ring position counts clockwise from 12 o'clock:
     * top 0, right 24, bottom 48, left 72 (96 positions a turn). The front
     * end's touch message uses the same origin at 120 positions a turn, so
     * the runner's pos * 96 / 120 lands on the guest's count. */
    assert(iwp_guest_position(0.0) == 0);    /* 12 o'clock: top */
    assert(iwp_guest_position(0.25) == 30);  /* 3 o'clock: right */
    assert(iwp_guest_position(0.5) == 60);   /* 6 o'clock: bottom */
    assert(iwp_guest_position(0.75) == 90);  /* 9 o'clock: left */
    /* The four diagonals: NE 15, SE 45, SW 75, NW 105. The guest's button
     * zones sit on these: Next+Menu is NE, Next+Play is SE, Previous+Play is
     * SW, Previous+Menu is NW. */
    assert(iwp_guest_position(0.125) == 15);
    assert(iwp_guest_position(0.375) == 45);
    assert(iwp_guest_position(0.625) == 75);
    assert(iwp_guest_position(0.875) == 105);

    /* The eight compass sectors, one owner for the zone names. The cardinals
     * are the button zones; each diagonal is the two pads that straddle it
     * (Menu+Next = NE, Menu+Previous = NW, and so on). */
    assert(iwp_compass(PAD(4)) == IWP_COMPASS_N);
    assert(iwp_compass(PAD(5) | PAD(6)) == IWP_COMPASS_NE);
    assert(iwp_compass(PAD(7) | PAD(8)) == IWP_COMPASS_E);
    assert(iwp_compass(PAD(9) | PAD(10)) == IWP_COMPASS_SE);
    assert(iwp_compass(PAD(11) | PAD(12)) == IWP_COMPASS_S);
    assert(iwp_compass(PAD(13) | PAD(14)) == IWP_COMPASS_SW);
    assert(iwp_compass(PAD(0) | PAD(1)) == IWP_COMPASS_W);
    assert(iwp_compass(PAD(2) | PAD(3)) == IWP_COMPASS_NW);
    assert(iwp_compass(0) == IWP_COMPASS_NONE);
    assert(!strcmp(iwp_compass_name(IWP_COMPASS_NE), "NE"));

    /* The 15 pads are numbered clockwise with pad 4 at 12 o'clock. The Next
     * (right) zone is pads 7+8, the Play (bottom) zone pads 11+12 and the
     * Previous (left) zone pads 0+1. The touch message must keep those sides
     * as they are: a game reads the absolute position, and the menu reads the
     * same positions as a delta. */
    assert(iwp_guest_position((double)iwp_position(PAD(7) | PAD(8)) /
                              IWP_POSITIONS) == 28);   /* Next: right */
    assert(iwp_guest_position((double)iwp_position(PAD(11) | PAD(12)) /
                              IWP_POSITIONS) == 60);   /* Play: bottom */
    assert(iwp_guest_position((double)iwp_position(PAD(0) | PAD(1)) /
                              IWP_POSITIONS) == 92);   /* Previous: left */

    /* The production follower sends the right-zone position unchanged. */
    iwp_prepare(&f);
    assert(iwp_read(&f, iwp_position(PAD(7) | PAD(8)), 900, &ev) == 1);
    assert(ev.pos == 28 && ev.down);

    /* A touch: the first read reports the finger, later reads report moves. */
    iwp_prepare(&f);
    int pos = iwp_position(PAD(4));      /* 0: the top */
    assert(pos == 0);
    assert(iwp_read(&f, pos, 1000, &ev) == 1);
    assert(ev.pos == 0 && ev.down && !ev.lift && ev.rows == 0);
    assert(f.touching);

    /* Four positions clockwise move one row (3.75 positions a row), and each
     * move reports the new place. The dead band eats the first position of
     * each move, so five reads of one position make four positions of travel. */
    int rows = 0, last = 0;
    for (int i = 1; i <= 6; i++) {
        assert(iwp_read(&f, i, 1000 + i * 4, &ev) >= 0);
        rows += ev.rows;
        if (ev.pos != IWP_NONE)
            last = ev.pos;
    }
    assert(rows == 1);
    assert(last == iwp_guest_position(6.0 / IWP_POSITIONS));

    /* A jump is another finger: no row, and the follow restarts at the place
     * the read reported. Fourteen positions in one gap is beyond the fastest
     * thumb over it. */
    assert(iwp_read(&f, 20, 1100, &ev) == 1);
    assert(ev.rows == 0);
    assert(ev.down);                    /* a jump is a fresh touch, not movement */
    assert(ev.pos == iwp_guest_position(20.0 / IWP_POSITIONS));

    /* A tap: no thumb for less than the lift delay is not a lift; after it,
     * the lift comes once. */
    assert(iwp_read(&f, IWP_NONE, 1140, &ev) == 0);
    assert(!ev.lift);
    assert(iwp_read(&f, IWP_NONE, 1220, &ev) == 1);
    assert(ev.lift && !f.touching);
    assert(iwp_read(&f, IWP_NONE, 1300, &ev) == 0);

    /* The reverse direction counts its own rows from zero. */
    iwp_prepare(&f);
    assert(iwp_read(&f, 10, 2000, &ev) == 1);
    assert(ev.down);
    rows = 0;
    for (int i = 9; i >= 4; i--) {
        assert(iwp_read(&f, i, 2000 + (10 - i) * 4, &ev) >= 0);
        rows += ev.rows;
    }
    assert(rows == -1);

    /* A fast, sustained swipe (two full turns at four and a half turns a
     * second) keeps one touch, wraps the ring, and accumulates enough rows for
     * QuickScroll's alphabet jump without being reset as another finger. */
    iwp_prepare(&f);
    assert(iwp_read(&f, 0, 4000, &ev) == 1 && ev.down);
    rows = 0;
    int downs = 0;
    for (int i = 1; i <= 64; i++) {
        int p = i % IWP_POSITIONS;
        assert(iwp_read(&f, p, 4000 + (long long)i * 4, &ev) >= 0);
        rows += ev.rows;
        if (ev.down) downs++;
    }
    assert(downs == 0);
    assert(rows >= 16);

    /* A one-position reverse while scrolling is sensor jitter: it must not
     * emit a row in the opposite direction. */
    iwp_prepare(&f);
    assert(iwp_read(&f, 5, 3000, &ev) == 1 && ev.down);
    assert(iwp_read(&f, 9, 3040, &ev) >= 0);
    assert(iwp_read(&f, 13, 3080, &ev) >= 0);
    assert(ev.rows == 1);
    assert(iwp_read(&f, 12, 3120, &ev) >= 0);
    assert(ev.rows == 0);

    puts("test-wheel-pad: ok");
    return 0;
}
