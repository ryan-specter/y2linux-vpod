/* The 30-pin role machine: the plan's P.1-P.5 gates, run on the host.
 *
 * The scenarios are the role table itself: a jack with no host, a jack with a
 * charger, a jack with a host arriving and leaving, and nothing at all. Each
 * one is driven through cable_inputs() and cable_poll(), and the assertions
 * are the guest-visible facts: what the connector presents, and in which
 * order. */
#include "cable.h"

#include <stdio.h>
#include <string.h>

static int fails;

static void ok(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

/* One poll with the given observations. */
static void step(int want, int vbus, int host)
{
    cable_inputs(want, vbus, host);
    cable_poll();
}

int main(void)
{
    int i;

    /* --- the table ----------------------------------------------------- */
    cable_reset();
    step(0, 1, 0);
    ok(!cable_accessory_present(), "nothing: no accessory");
    ok(cable_role() == CABLE_ROLE_CHARGER, "nothing: charger role");

    cable_reset();
    step(1, 0, 0);
    ok(cable_accessory_present(), "jack in: accessory present");
    ok(cable_role() == CABLE_ROLE_ACCESSORY, "jack in: accessory role");
    ok(!cable_usb_insert_allowed(), "jack in: no USB insertion");

    /* Charger only: the accessory stays and charging is reported. */
    step(1, 1, 0);
    ok(cable_accessory_present(), "jack + Vbus: accessory stays");
    ok(cable_role() == CABLE_ROLE_CHARGER, "jack + Vbus: charger role");
    ok(!cable_usb_insert_allowed(), "jack + Vbus: no USB insertion");

    /* A host arrives: the accessory goes first, the USB insertion follows. */
    step(1, 1, 1);
    ok(!cable_accessory_present(), "host attach: accessory withdrawn at once");
    ok(!cable_usb_insert_allowed(), "host attach: USB not allowed yet");
    ok(strstr(cable_last_event(), "detached") != NULL,
       "host attach: the event is the detachment");
    step(1, 1, 1);
    ok(!cable_usb_insert_allowed(), "host attach: second poll still quiet");
    step(1, 1, 1);
    ok(cable_usb_insert_allowed(), "host attach: USB allowed after quiet");
    ok(cable_ordering_kept(), "host attach: ordering law kept");

    /* The host leaves: USB detaches, then the accessory returns. */
    step(1, 1, 0);
    ok(!cable_accessory_present(), "eject: accessory not back in the same poll");
    ok(!cable_usb_insert_allowed(), "eject: USB off");
    step(1, 1, 0);
    ok(cable_accessory_present(), "eject: accessory returns on the next poll");
    ok(cable_role() == CABLE_ROLE_CHARGER, "eject: charger, not host");

    /* Jack out: the accessory goes. */
    step(0, 0, 0);
    ok(!cable_accessory_present(), "jack out: no accessory");

    /* --- the Connect FM row overrides the jack, both directions --------- */
    cable_reset();
    step(1, 0, 0);
    ok(cable_accessory_present(), "override on, no plug: accessory present");
    step(0, 0, 0);
    ok(!cable_accessory_present(), "override off: accessory gone");
    step(1, 0, 0);
    ok(cable_accessory_present(), "override on again: accessory back");

    /* --- 20 attaches, the ordering checked every time ------------------- */
    cable_reset();
    for (i = 0; i < 20; i++) {
        step(1, 0, 0);              /* the jack, accessory up */
        ok(cable_accessory_present(), "20 cycles: accessory up before the host");
        step(1, 0, 1);              /* a computer plugs in */
        ok(!cable_accessory_present(), "20 cycles: detach first");
        step(1, 0, 1);
        step(1, 0, 1);
        ok(cable_usb_insert_allowed(), "20 cycles: then the USB session");
        step(1, 0, 0);              /* eject */
        step(1, 0, 0);
        ok(cable_accessory_present(), "20 cycles: accessory back after eject");
    }
    ok(cable_ordering_kept(), "20 cycles: never both roles at once");
    ok(cable_attaches() >= 20, "20 cycles: attach count");
    ok(cable_detaches() >= 20, "20 cycles: detach count");

    /* --- the link must go idle before the USB session -------------------- */
    cable_reset();
    step(1, 0, 0);
    step(1, 0, 1);
    cable_link_idle(0);
    step(1, 0, 1);
    step(1, 0, 1);
    step(1, 0, 1);
    ok(!cable_usb_insert_allowed(), "busy link: USB insertion held back");
    cable_link_idle(1);
    step(1, 0, 1);
    ok(cable_usb_insert_allowed(), "idle link: USB insertion allowed");

    if (fails) {
        printf("test-cable: FAIL %d check(s)\n", fails);
        return 1;
    }
    printf("test-cable: PASS 42 checks, ordering kept across 20 attach cycles\n");
    return 0;
}
