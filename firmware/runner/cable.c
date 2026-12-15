/* The 30-pin role machine: see cable.h. */
#include "cable.h"

#include <stdio.h>
#include <string.h>

/* Two polls of quiet between the accessory's removal and the USB insertion.
 * The accessory's identification and any frame in flight finish far inside
 * one poll at the machine's tick, so two is enough for the guest to see the
 * removal and still fast enough that a real computer's reset is not delayed
 * in a way it can notice. */
#define CABLE_QUIET_POLLS 2u

static struct {
    int wanted, vbus, host;
    int present, usb_ok, host_seen;
    int link_idle;
    unsigned quiet;             /* polls since the accessory was withdrawn */
    unsigned since_eject;       /* polls since the host left */
    unsigned attaches, detaches;
    int ordering_kept;
    char event[128];
} cbl;

void cable_reset(void)
{
    memset(&cbl, 0, sizeof cbl);
    cbl.link_idle = 1;
    cbl.ordering_kept = 1;
    snprintf(cbl.event, sizeof cbl.event, "connector idle");
}

static void note(const char *what)
{
    snprintf(cbl.event, sizeof cbl.event, "%s", what);
}

void cable_inputs(int accessory_wanted, int vbus, int host_data)
{
    cbl.wanted = accessory_wanted != 0;
    cbl.vbus = vbus != 0;
    cbl.host = host_data != 0;
}

void cable_link_idle(int idle)
{
    cbl.link_idle = idle != 0;
}

static void advance(void)
{
    if (cbl.host) {
        if (!cbl.host_seen) {
            cbl.host_seen = 1;
            cbl.quiet = 0;
            cbl.usb_ok = 0;
            if (cbl.present) {
                cbl.present = 0;
                cbl.detaches++;
                note("accessory detached (host attach)");
            } else {
                note("host attach, accessory already away");
            }
        } else if (cbl.present) {
            /* Never hold both roles: a host that arrives while the accessory
             * is still attached takes it away here, at the same poll. */
            cbl.present = 0;
            cbl.detaches++;
            cbl.quiet = 0;
            note("accessory detached (host attach)");
        } else {
            cbl.quiet++;
        }
        if (!cbl.present && cbl.link_idle && cbl.quiet >= CABLE_QUIET_POLLS) {
            if (!cbl.usb_ok) {
                cbl.usb_ok = 1;
                note("usb insert allowed (accessory withdrawn, link idle)");
            }
        } else {
            cbl.usb_ok = 0;
        }
    } else {
        if (cbl.host_seen) {
            cbl.host_seen = 0;
            cbl.usb_ok = 0;
            cbl.since_eject = 0;
            note("usb detach");
        } else {
            cbl.since_eject++;
        }
        /* The accessory returns only after the USB session has gone: the same
         * law, in the other direction. */
        if (cbl.wanted && !cbl.usb_ok && cbl.since_eject >= 1u &&
            !cbl.present) {
            cbl.present = 1;
            cbl.attaches++;
            cbl.quiet = 0;
            note("accessory attached (jack or FM row)");
        }
        if (!cbl.wanted && cbl.present) {
            cbl.present = 0;
            cbl.detaches++;
            cbl.quiet = 0;
            note("accessory detached (jack out, FM row off)");
        }
    }
    /* The law, checked every poll rather than trusted. */
    if (cbl.present && cbl.usb_ok) {
        cbl.ordering_kept = 0;
    }
}

void cable_poll(void)
{
    advance();
}

int cable_accessory_present(void)
{
    return cbl.present;
}

int cable_usb_insert_allowed(void)
{
    return cbl.usb_ok;
}

enum cable_role cable_role(void)
{
    if (cbl.host) {
        return cbl.usb_ok ? CABLE_ROLE_HOST : CABLE_ROLE_NONE;
    }
    if (cbl.present) {
        /* A charger with the accessory is still the accessory's port: the
         * remote stays and the guest gets Vbus through the PMU. */
        return cbl.vbus ? CABLE_ROLE_CHARGER : CABLE_ROLE_ACCESSORY;
    }
    return cbl.vbus ? CABLE_ROLE_CHARGER : CABLE_ROLE_NONE;
}

const char *cable_last_event(void)
{
    return cbl.event;
}

unsigned cable_attaches(void)
{
    return cbl.attaches;
}

unsigned cable_detaches(void)
{
    return cbl.detaches;
}

int cable_ordering_kept(void)
{
    return cbl.ordering_kept;
}
