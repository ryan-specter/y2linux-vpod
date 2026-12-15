/* The 30-pin role: who owns the connector this moment.
 *
 * This is one owner for the rule the product rests on (docs/FM-RADIO.md
 * "Presentation and ownership"):
 *
 *   jack plug        the radio remote is the accessory (its headphones are the
 *                    antenna), so the guest's Radio menu can open
 *   host data        the guest's own USB stack owns the port instead
 *   Vbus only        charging: the accessory stays and the guest still gets
 *                    the charger and the battery
 *
 * The law is the order, not only the choice: a host attach takes the accessory
 * away first and only then lets the USB reset through, and an eject ends the
 * USB session before the accessory returns. The guest must never see both
 * roles at once, and must never see a USB insertion before the accessory's
 * removal.
 *
 * The module holds no device state and reads no files: the caller passes the
 * three facts it observed (accessory wanted, Vbus, host traffic) and this is
 * the only place that decides what the connector is. That is what "one owner"
 * means in the plan (P.1).
 */
#ifndef CABLE_H
#define CABLE_H

enum cable_role {
    CABLE_ROLE_NONE = 0,    /* nothing on the connector */
    CABLE_ROLE_ACCESSORY,   /* the FM radio remote */
    CABLE_ROLE_HOST,        /* a computer: the guest's USB stack */
    CABLE_ROLE_CHARGER      /* Vbus with no host traffic */
};

void cable_reset(void);

/* The three observations, as often as they change. `accessory_wanted` is the
 * plug in the jack or the owner's FM row; `vbus` is power on the connector;
 * `host_data` is a computer that has started a USB session. */
void cable_inputs(int accessory_wanted, int vbus, int host_data);

/* The accessory link's own state: 1 while it has nothing left to send and has
 * seen no byte for a poll. The detach is only complete when the link is idle,
 * so a frame cannot land in a USB-owned port. */
void cable_link_idle(int idle);

/* Advance one poll. Called from the machine's tick. */
void cable_poll(void);

int cable_accessory_present(void);

/* 1 only after the accessory has been withdrawn and the link has gone idle.
 * The USB insertion event (Vbus report, bus reset, enumeration) is gated on
 * this, which is the ordering law in code. */
int cable_usb_insert_allowed(void);

enum cable_role cable_role(void);

/* The last transition, for the log and the coverage report:
 * "accessory detached (host attach)", "usb insert allowed", ... */
const char *cable_last_event(void);

unsigned cable_attaches(void);
unsigned cable_detaches(void);

/* 1 when no poll ever had the accessory and the USB insertion allowed at the
 * same time. The run report fails if this is 0. */
int cable_ordering_kept(void);

#endif /* CABLE_H */
