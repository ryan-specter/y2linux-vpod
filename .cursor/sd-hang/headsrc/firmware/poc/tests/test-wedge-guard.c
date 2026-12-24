/* Host test for the wedge guard's guest-time signal.
 *
 * The guard used to require a stale runner log. A wedged guest keeps the log
 * live, so this covers the replacement: parse gt= from the status tail and
 * decide whether a busy guest is advancing its own clock. */
#include <assert.h>
#include <stdio.h>

#include "wedge_guard.h"

int main(void)
{
    const char *tail =
        "presents 1\n"
        "st pc=0f000880 cpsr=60000093 traps=17578 sleep=2269 gt=26433ms irq=17868\n"
        "presents 1\n";
    assert(wedge_guest_ms(tail) == 26433);

    assert(wedge_guest_ms("no status here") == -1);
    assert(wedge_guest_ms("gt=12 irq=5") == -1);          /* needs the ms unit */
    assert(wedge_guest_ms("gt=100ms x\ngt=250ms y") == 250); /* newest wins */
    assert(wedge_guest_ms("gt=26433ms") == 26433);

    assert(wedge_clock_stalled(0, 2000));        /* fully frozen */
    assert(wedge_clock_stalled(9, 2000));        /* the measured 0.45 % crawl */
    assert(!wedge_clock_stalled(1990, 2000));    /* healthy guest */
    assert(!wedge_clock_stalled(200, 2000));     /* exactly 10 % is progress */
    assert(!wedge_clock_stalled(0, 0));          /* no window, no verdict */

    /* Only presses that ask for a redraw arm the deaf check; releases and
     * hold-switch state bytes must not, or an idle screen restarts 26 s later. */
    assert(wedge_key_expects_frame('M'));
    assert(!wedge_key_expects_frame('B'));
    assert(!wedge_key_expects_frame('F'));
    assert(!wedge_key_expects_frame('P'));
    assert(!wedge_key_expects_frame('C'));
    assert(wedge_key_expects_frame('\n'));
    assert(!wedge_key_expects_frame('q'));
    assert(!wedge_key_expects_frame('e'));
    assert(!wedge_key_expects_frame('m'));
    assert(!wedge_key_expects_frame('c'));
    assert(!wedge_key_expects_frame('p'));
    assert(!wedge_key_expects_frame(0));
    assert(!wedge_key_expects_frame('L'));
    assert(!wedge_key_expects_frame('U'));
    assert(!wedge_key_expects_frame('&'));

    /* A key with no frame after it. Times are monotonic milliseconds. */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES - 1, 5000, 4000, 26000, 20000, 0));  /* Menu in the main menu */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES, 0, 0, 30000, 20000, 0));        /* no key yet */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES, 5000, 6000, 30000, 20000, 0));  /* drew after it */
    assert(wedge_input_ignored(WEDGE_DEAF_PRESSES, 5000, 4000, 26000, 20000, 0));   /* 21 s of silence */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES, 5000, 4000, 24000, 20000, 0));  /* 19 s, not yet */
    assert(wedge_input_ignored(WEDGE_DEAF_PRESSES, 5000, 4000, 25000, 20000, 0));   /* exactly the bound */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES, 9000, 4000, 26000, 20000, 0));  /* 17 s since the key */
    assert(!wedge_input_ignored(WEDGE_DEAF_PRESSES, 5000, 4000, 30000, 20000, 1));  /* USB Connected ignores keys */

    /* A guest that reads its disk is at work, whatever its screen does: the
     * newest count of the tail, reads and writes together. */
    assert(wedge_guest_disk("s5l8702 frgo=3 ata=940/1 blr=1\ns5l8702 frgo=3 ata=955/2 blr=1\n") == 957);
    assert(wedge_guest_disk("frgo=3 ata=940/1 blr=1\nfrgo=3 ata=95") == 941);   /* a line half written */
    assert(wedge_guest_disk("no status yet") == -1);
    assert(wedge_guest_disk("") == -1);

    /* Live bridge traffic keeps the USB grace alive through a long sync. */
    assert(wedge_usb_active(1000, 1000, 20));
    assert(wedge_usb_active(1000, 1020, 20));
    assert(!wedge_usb_active(1000, 1021, 20));
    assert(!wedge_usb_active(0, 1000, 20));
    assert(!wedge_usb_active(2000, 1000, 20));

    /* Four warm restarts in the window earn one boot from reset; a stalled
     * guest after that is stopped, not restarted again. */
    assert(!wedge_needs_cold_boot(1, 0));
    assert(!wedge_needs_cold_boot(3, 0));   /* the third restart is still warm */
    assert(wedge_needs_cold_boot(4, 0));    /* the 20:07 case: cold boot */
    assert(!wedge_needs_cold_boot(4, 1));   /* already done once */
    assert(!wedge_needs_cold_boot(9, 1));

    puts("test-wedge-guard: PASS");
    return 0;
}
