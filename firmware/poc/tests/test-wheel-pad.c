/*
 * Host test for iridium-wheel-pad.h: the pad mask as a ring position, a row
 * counter and a touch.
 *
 * The controller is not present; only the arithmetic and the follower are
 * exercised, with the masks a thumb makes round the ring. A mask is a run of
 * 1-5 neighbouring pads, so the centre of pads p and p+1 is the boundary
 * between them, half a pad (one position) away from either pad's centre.
 *
 * The ring's geometry comes from the device profile: the Y2's 15 pads with pad
 * 4 at 12 o'clock and 30 positions a turn, the Y1's 8 pads with pad 2 at 12
 * o'clock and 16 positions a turn. Both give the same eight rows a turn and
 * the same guest wire positions (0..119, top 0, right 30, bottom 60, left 90),
 * which is what the contract bytes and the guest's own wheel decoder read.
 */
#include "iridium-wheel-pad.h"
#include <assert.h>
#include <stdio.h>

#define PAD(p) (1 << ((p) % IWP_PADS))
#define TOP ((int)IWP_TOP_PAD)

int main(void)
{
    struct iwp_events ev;
    struct iwp_follow f;

    /* The ring turns a whole number of pads, clockwise, with the top pad at
     * 12 o'clock. One pad is two positions, so the pad a quarter turn on is
     * one quarter of the ring away in the guest's wire count. */
    assert(iwp_position(PAD(TOP)) == 0);
    assert(iwp_position(PAD(TOP + 1)) == 2);
    assert(iwp_position(PAD(TOP - 1)) == IWP_POSITIONS - 2);
    assert(iwp_position(PAD(TOP) | PAD(TOP + 1)) == 1);
    assert(iwp_position(PAD(TOP - 1) | PAD(TOP)) == IWP_POSITIONS - 1);
    assert(iwp_position(0) == IWP_NONE);
    /* All the pads have no centre. */
    assert(iwp_position((1 << IWP_PADS) - 1) == IWP_NONE);

    /* The top pad is the guest's 0. The four cardinal zones land on the guest's
     * wire positions (top 0, right 30, bottom 60, left 90) where the ring's
     * pad count divides by four; the Y2's 15 pads straddle the cardinals and
     * its measured zones are asserted below. */
    assert(iwp_guest_position((double)iwp_position(PAD(TOP)) / IWP_POSITIONS) == 0);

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
     * are the button zones; each diagonal is the blended position between two
     * neighbours (Menu+Next = NE, Menu+Previous = NW, and so on). */
    assert(iwp_compass(PAD(TOP)) == IWP_COMPASS_N);
    assert(iwp_compass(PAD(TOP + IWP_PADS / 8)) == IWP_COMPASS_NE);
    assert(iwp_compass(PAD(TOP + IWP_PADS / 4)) == IWP_COMPASS_E);
    assert(iwp_compass(PAD(TOP + 3 * IWP_PADS / 8)) == IWP_COMPASS_SE);
    assert(iwp_compass(PAD(TOP + IWP_PADS / 2)) == IWP_COMPASS_S);
    assert(iwp_compass(PAD(TOP + 5 * IWP_PADS / 8)) == IWP_COMPASS_SW);
    assert(iwp_compass(PAD(TOP + 3 * IWP_PADS / 4)) == IWP_COMPASS_W);
    assert(iwp_compass(PAD(TOP + 7 * IWP_PADS / 8)) == IWP_COMPASS_NW);
    assert(iwp_compass(0) == IWP_COMPASS_NONE);
    assert(!strcmp(iwp_compass_name(IWP_COMPASS_NE), "NE"));

#if IWP_PADS == 15
    /* Measured on a Y2: a 12 o'clock tap centres on pad 4. The pad order is
     * clockwise round the ring, so pads 4 and 5 average to position 1 and
     * pads 3 and 4 to position 29. The Next (right) zone is pads 7+8, the
     * Play (bottom) zone pads 11+12 and the Previous (left) zone pads 0+1. */
    assert(iwp_position(PAD(4)) == 0);
    assert(iwp_position(PAD(4) | PAD(5)) == 1);
    assert(iwp_position(PAD(3) | PAD(4)) == 29);
    assert(iwp_compass(PAD(4)) == IWP_COMPASS_N);
    assert(iwp_compass(PAD(5) | PAD(6)) == IWP_COMPASS_NE);
    assert(iwp_compass(PAD(7) | PAD(8)) == IWP_COMPASS_E);
    assert(iwp_compass(PAD(9) | PAD(10)) == IWP_COMPASS_SE);
    assert(iwp_compass(PAD(11) | PAD(12)) == IWP_COMPASS_S);
    assert(iwp_compass(PAD(13) | PAD(14)) == IWP_COMPASS_SW);
    assert(iwp_compass(PAD(0) | PAD(1)) == IWP_COMPASS_W);
    assert(iwp_compass(PAD(2) | PAD(3)) == IWP_COMPASS_NW);
    assert(iwp_guest_position((double)iwp_position(PAD(7) | PAD(8)) /
                              IWP_POSITIONS) == 28);   /* Next: right */
    assert(iwp_guest_position((double)iwp_position(PAD(11) | PAD(12)) /
                              IWP_POSITIONS) == 60);   /* Play: bottom */
    assert(iwp_guest_position((double)iwp_position(PAD(0) | PAD(1)) /
                              IWP_POSITIONS) == 92);   /* Previous: left */
#elif IWP_PADS == 8
    /* Measured on a Y1: 8 pads with the Menu zone centred on pad 2 (pads
     * 1,2,3 are the top), 16 positions a turn and 8 rows a turn. The Next
     * (right) zone is pad 4, the Play (bottom) zone pad 6 and the Previous
     * (left) zone pad 0. */
    assert(IWP_POSITIONS == 16);
    assert(iwp_position(PAD(2)) == 0);
    assert(iwp_position(PAD(2) | PAD(3)) == 1);
    assert(iwp_position(PAD(1) | PAD(2)) == 15);
    assert(iwp_position(PAD(3)) == 2);
    assert(iwp_position(PAD(4)) == 4);
    assert(iwp_position(PAD(6)) == 8);
    assert(iwp_position(PAD(0)) == 12);
    assert(iwp_compass(PAD(2)) == IWP_COMPASS_N);
    assert(iwp_compass(PAD(3)) == IWP_COMPASS_NE);
    assert(iwp_compass(PAD(4)) == IWP_COMPASS_E);
    assert(iwp_compass(PAD(5)) == IWP_COMPASS_SE);
    assert(iwp_compass(PAD(6)) == IWP_COMPASS_S);
    assert(iwp_compass(PAD(7)) == IWP_COMPASS_SW);
    assert(iwp_compass(PAD(0)) == IWP_COMPASS_W);
    assert(iwp_compass(PAD(1)) == IWP_COMPASS_NW);
    assert(iwp_guest_position(iwp_position(PAD(4)) / (double)IWP_POSITIONS) == 30);
    assert(iwp_guest_position(iwp_position(PAD(6)) / (double)IWP_POSITIONS) == 60);
    assert(iwp_guest_position(iwp_position(PAD(0)) / (double)IWP_POSITIONS) == 90);
#else
    /* A geometry with no measured layout cannot be signed off. */
    assert(!"unknown wheel geometry");
#endif

    /* The production follower sends the right-zone position unchanged. */
    iwp_prepare(&f);
    int right = iwp_position(PAD(TOP + IWP_PADS / 4));
    assert(iwp_read(&f, right, 900, &ev) == 1);
    assert(ev.pos == iwp_guest_position((double)right / IWP_POSITIONS) && ev.down);

    /* A touch: the first read reports the finger, later reads report moves. */
    iwp_prepare(&f);
    int pos = iwp_position(PAD(TOP));      /* the top */
    assert(pos == 0);
    assert(iwp_read(&f, pos, 1000, &ev) == 1);
    assert(ev.pos == 0 && ev.down && !ev.lift && ev.rows == 0);
    assert(f.touching);

    /* A turn round the ring, one position every 40 ms: the follower eats the
     * dead band and counts whole rows. The stock step keys give eight rows a
     * turn on both wheels, so the dead band leaves seven whole rows in a
     * full turn on either geometry. */
    int rows = 0, last = 0;
    long long t = 1000;
    for (int i = 1; i <= IWP_POSITIONS; i++) {
        t += 40;
        assert(iwp_read(&f, i % IWP_POSITIONS, t, &ev) >= 0);
        rows += ev.rows;
        if (ev.pos != IWP_NONE)
            last = ev.pos;
    }
    assert(rows == (IWP_POSITIONS - IWP_DEAD) * IWP_ROW_SCALE / IWP_ROW_POS);
    assert(last == 0);                       /* back at the top */

    /* A jump is another finger: no row, and the follow restarts at the place
     * the read reported. A move larger than the jump limit in one gap is
     * beyond the fastest thumb over it. */
    int far = IWP_JUMP + 2;
    long long jt = t + 20;              /* a gap too short for that much travel */
    assert(iwp_read(&f, far, jt, &ev) == 1);
    assert(ev.rows == 0);
    assert(ev.down);                    /* a jump is a fresh touch, not movement */
    assert(ev.pos == iwp_guest_position((double)far / IWP_POSITIONS));

    /* A tap: no thumb for less than the lift delay is not a lift; after it,
     * the lift comes once. */
    assert(iwp_read(&f, IWP_NONE, jt + 40, &ev) == 0);
    assert(!ev.lift);
    assert(iwp_read(&f, IWP_NONE, jt + 40 + IWP_LIFT_MS + 20, &ev) == 1);
    assert(ev.lift && !f.touching);
    assert(iwp_read(&f, IWP_NONE, jt + 40 + IWP_LIFT_MS + 100, &ev) == 0);

    /* The reverse direction counts its own rows from zero. */
    iwp_prepare(&f);
    assert(iwp_read(&f, 0, 2000, &ev) == 1);
    assert(ev.down);
    rows = 0;
    for (int i = 1; i <= IWP_POSITIONS; i++) {
        t = 2000 + (long long)i * 40;
        assert(iwp_read(&f, (IWP_POSITIONS - i) % IWP_POSITIONS, t, &ev) >= 0);
        rows += ev.rows;
    }
    assert(rows == -((IWP_POSITIONS - IWP_DEAD) * IWP_ROW_SCALE / IWP_ROW_POS));

    /* A fast, sustained swipe (two full turns at four and a half turns a
     * second) keeps one touch, wraps the ring, and accumulates enough rows for
     * QuickScroll's alphabet jump without being reset as another finger. */
    iwp_prepare(&f);
    assert(iwp_read(&f, 0, 4000, &ev) == 1 && ev.down);
    rows = 0;
    int downs = 0;
    for (int i = 1; i <= 2 * IWP_POSITIONS; i++) {
        int p = i % IWP_POSITIONS;
        assert(iwp_read(&f, p, 4000 + (long long)i * 4, &ev) >= 0);
        rows += ev.rows;
        if (ev.down) downs++;
    }
    assert(downs == 0);
    assert(rows == (2 * IWP_POSITIONS - IWP_DEAD) * IWP_ROW_SCALE / IWP_ROW_POS);
    assert(rows >= 15);

    /* A one-position reverse while scrolling is sensor jitter: it must not
     * emit a row in the opposite direction. */
    iwp_prepare(&f);
    int step = IWP_JUMP - 1;
    assert(iwp_read(&f, 1, 3000, &ev) == 1 && ev.down);
    assert(iwp_read(&f, 1 + step, 3040, &ev) >= 0);
    assert(iwp_read(&f, 1 + 2 * step, 3080, &ev) >= 0);
    assert(ev.rows == 1);
    assert(iwp_read(&f, 2 * step, 3120, &ev) >= 0);
    assert(ev.rows == 0);

    printf("test-wheel-pad: ok (geo: %d pads, %d positions, top pad %d, %d rows a turn)\n",
           IWP_PADS, IWP_POSITIONS, TOP, 8);
    return 0;
}
